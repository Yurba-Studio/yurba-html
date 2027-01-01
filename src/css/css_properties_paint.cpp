#include "html.h"
#include "css_properties.h"
#include "document.h"
#include "html_tag.h"
#include "document_container.h"
#include <algorithm>
#include <cstring>
#include "css_properties_internal.h"
#include "web_color_internal.h"
#include "css_parser.h"

namespace yurba::html
{
	void css_properties::set_color(web_color color)
	{
		g_text().m_color = color;

		const web_color current = color.followed();
		auto stale = [&](const web_color& c)
		{
			return c.follows_color && c != current;
		};
		auto any_stale = [&](const auto& shadows)
		{
			return std::ranges::any_of(shadows, [&](const auto& sh) { return stale(sh.color); });
		};
		auto update = [&](web_color& c)
		{
			if(c.follows_color) c = current;
		};

		// read first: a write copies a group shared with other elements
		const css_properties& now = *this;

		const css_borders& borders = now.g_box().m_css_borders;
		if(stale(borders.left.color) || stale(borders.top.color) || stale(borders.right.color) || stale(borders.bottom.color))
		{
			css_borders& own = g_box().m_css_borders;
			update(own.left.color);
			update(own.top.color);
			update(own.right.color);
			update(own.bottom.color);
		}

		if(stale(now.g_paint().m_bg.m_color)) g_paint().m_bg.m_color = current;

		if(any_stale(now.g_paint().m_box_shadows))
		{
			for(auto& sh : g_paint().m_box_shadows)
				update(sh.color);
		}

		update(g_text().m_text_emphasis_color);
		for(auto& sh : g_text().m_text_shadows)
			update(sh.color);
	}

	void css_properties::compute_shadows(const html_tag* el, const document::ptr& doc)
	{
		static const css_token_vector none;

		g_paint().m_box_shadow_tokens = el->get_property<css_token_vector>(_box_shadow_, false, none, goffset(paint, m_box_shadow_tokens));
		g_paint().m_box_shadows.clear();
		if(!g_paint().m_box_shadow_tokens.empty() &&
		   parse_box_shadows(g_paint().m_box_shadow_tokens, doc->container(), g_paint().m_box_shadows))
		{
			for(auto& sh : g_paint().m_box_shadows)
			{
				doc->cvt_units(sh.x, g_text().m_font_metrics, 0_px);
				doc->cvt_units(sh.y, g_text().m_font_metrics, 0_px);
				doc->cvt_units(sh.blur, g_text().m_font_metrics, 0_px);
				doc->cvt_units(sh.spread, g_text().m_font_metrics, 0_px);
				if(sh.color.is_current_color) sh.color = g_text().m_color.followed();
			}
		}

		g_text().m_text_shadow_tokens = el->get_property<css_token_vector>(_text_shadow_, true, none, goffset(text, m_text_shadow_tokens));
		g_text().m_text_shadows.clear();
		if(!g_text().m_text_shadow_tokens.empty() &&
		   parse_text_shadows(g_text().m_text_shadow_tokens, doc->container(), g_text().m_text_shadows))
		{
			for(auto& sh : g_text().m_text_shadows)
			{
				doc->cvt_units(sh.x, g_text().m_font_metrics, 0_px);
				doc->cvt_units(sh.y, g_text().m_font_metrics, 0_px);
				doc->cvt_units(sh.blur, g_text().m_font_metrics, 0_px);
				if(sh.color.is_current_color) sh.color = g_text().m_color.followed();
			}
		}
	}

	bool parse_box_shadows(const css_token_vector& tokens, document_container* container, std::vector<css_box_shadow>& out)
	{
		out.clear();
		if(tokens.size() == 1 && tokens[0].ident() == "none")
		{
			return true;
		}

		css_box_shadow shadow;
		int lengths = 0;
		bool has_color = false;

		auto finish = [&]()
		{
			if(lengths < 2) return false;

			out.push_back(shadow);
			shadow = css_box_shadow();
			lengths = 0;
			has_color = false;
			return true;
		};

		for(const auto& tok : tokens)
		{
			if(tok.type == COMMA)
			{
				if(!finish()) return false;
				continue;
			}
			if(tok.ident() == "inset")
			{
				if(shadow.inset) return false;
				shadow.inset = true;
				continue;
			}

			css_length len;
			if(lengths < 4 && len.from_token(tok, f_length))
			{
				css_length* dst[] = {&shadow.x, &shadow.y, &shadow.blur, &shadow.spread};
				if(lengths == 2 && len.val() < 0) return false; // negative blur

				*dst[lengths++] = len;
				continue;
			}

			web_color color;
			if(!has_color && parse_color(tok, color, container))
			{
				shadow.color = color;
				has_color = true;
				continue;
			}

			return false;
		}

		return finish();
	}

	bool parse_text_shadows(const css_token_vector& tokens, document_container* container, std::vector<css_text_shadow>& out)
	{
		out.clear();
		if(tokens.size() == 1 && tokens[0].ident() == "none")
		{
			return true;
		}

		css_text_shadow shadow;
		int lengths = 0;
		bool has_color = false;

		auto finish = [&]()
		{
			if(lengths < 2) return false;

			out.push_back(shadow);
			shadow = css_text_shadow();
			lengths = 0;
			has_color = false;
			return true;
		};

		for(const auto& tok : tokens)
		{
			if(tok.type == COMMA)
			{
				if(!finish()) return false;
				continue;
			}

			css_length len;
			if(lengths < 3 && len.from_token(tok, f_length))
			{
				css_length* dst[] = {&shadow.x, &shadow.y, &shadow.blur};
				if(lengths == 2 && len.val() < 0) return false; // negative blur

				*dst[lengths++] = len;
				continue;
			}

			web_color color;
			if(!has_color && parse_color(tok, color, container))
			{
				shadow.color = color;
				has_color = true;
				continue;
			}

			return false;
		}

		return finish();
	}

	void css_properties::compute_filters(const html_tag* el, const document::ptr& doc)
	{
		static const css_token_vector none;

		g_rare().m_filter_tokens = el->get_property<css_token_vector>(_filter_, false, none, goffset(rare, m_filter_tokens));
		g_rare().m_filter.clear();
		if(!g_rare().m_filter_tokens.empty() && parse_filter(g_rare().m_filter_tokens, g_rare().m_filter, doc->container()))
		{
			for(auto& fn : g_rare().m_filter)
			{
				doc->cvt_units(fn.x, g_text().m_font_metrics, 0_px);
				doc->cvt_units(fn.y, g_text().m_font_metrics, 0_px);
				doc->cvt_units(fn.blur, g_text().m_font_metrics, 0_px);
				if(fn.color.is_current_color) fn.color = g_text().m_color;
			}
		}
		else
		{
			g_rare().m_filter.clear();
		}

		g_rare().m_backdrop_filter_tokens =
			el->get_property<css_token_vector>(_backdrop_filter_, false, none, goffset(rare, m_backdrop_filter_tokens));
		g_rare().m_backdrop_filter.clear();
		if(!g_rare().m_backdrop_filter_tokens.empty() &&
		   parse_filter(g_rare().m_backdrop_filter_tokens, g_rare().m_backdrop_filter, doc->container()))
		{
			doc->note_backdrop_filter();
			for(auto& fn : g_rare().m_backdrop_filter)
			{
				doc->cvt_units(fn.x, g_text().m_font_metrics, 0_px);
				doc->cvt_units(fn.y, g_text().m_font_metrics, 0_px);
				doc->cvt_units(fn.blur, g_text().m_font_metrics, 0_px);
				if(fn.color.is_current_color) fn.color = g_text().m_color;
			}
		}
		else
		{
			g_rare().m_backdrop_filter.clear();
		}
	}

	void css_properties::compute_clip_path(const html_tag* el, const document::ptr& doc)
	{
		static const css_token_vector none;

		g_rare().m_clip_path_tokens = el->get_property<css_token_vector>(_clip_path_, false, none, goffset(rare, m_clip_path_tokens));
		if(g_rare().m_clip_path_tokens.empty() || !parse_clip_path(g_rare().m_clip_path_tokens, g_rare().m_clip_path))
		{
			g_rare().m_clip_path = css_clip_path();
		}
		else
		{
			g_rare().m_clip_path.for_each_length([&](css_length& l) { doc->cvt_units(l, g_text().m_font_metrics, 0_px); });
		}
	}

	// an invalid longhand falls back to the initial value
	void css_properties::compute_border_image(const html_tag* el, const document::ptr& doc)
	{
		static const css_token_vector initial;

		g_rare().m_border_image_source_tokens =
			el->get_property<css_token_vector>(_border_image_source_, false, initial, goffset(rare, m_border_image_source_tokens));

		g_rare().m_border_image = css_border_image();
		if(!g_rare().m_border_image_source_tokens.empty() &&
		   parse_border_image_source(g_rare().m_border_image_source_tokens, g_rare().m_border_image.source, doc->container()) &&
		   g_rare().m_border_image.is_set())
		{
			g_rare().m_border_image_baseurl =
				el->get_property<std::string>(_border_image_baseurl_, false, "", goffset(rare, m_border_image_baseurl));
			g_rare().m_border_image.baseurl = g_rare().m_border_image_baseurl;
			g_rare().m_border_image_slice_tokens =
				el->get_property<css_token_vector>(_border_image_slice_, false, initial, goffset(rare, m_border_image_slice_tokens));
			g_rare().m_border_image_width_tokens =
				el->get_property<css_token_vector>(_border_image_width_, false, initial, goffset(rare, m_border_image_width_tokens));
			g_rare().m_border_image_outset_tokens =
				el->get_property<css_token_vector>(_border_image_outset_, false, initial, goffset(rare, m_border_image_outset_tokens));
			g_rare().m_border_image_repeat_tokens =
				el->get_property<css_token_vector>(_border_image_repeat_, false, initial, goffset(rare, m_border_image_repeat_tokens));

			css_border_image& bi = g_rare().m_border_image;
			css_length l4[4];
			bool fill = false;

			if(!g_rare().m_border_image_slice_tokens.empty() && parse_border_image_slice(g_rare().m_border_image_slice_tokens, l4, fill))
			{
				std::copy(l4, l4 + 4, bi.slice);
				bi.fill = fill;
			}

			if(!g_rare().m_border_image_width_tokens.empty() && parse_border_image_width(g_rare().m_border_image_width_tokens, l4))
			{
				std::copy(l4, l4 + 4, bi.width);
			}
			if(!g_rare().m_border_image_outset_tokens.empty() && parse_border_image_outset(g_rare().m_border_image_outset_tokens, l4))
			{
				std::copy(l4, l4 + 4, bi.outset);
			}
			if(!g_rare().m_border_image_repeat_tokens.empty()) parse_border_image_repeat(g_rare().m_border_image_repeat_tokens, bi.repeat);

			for(int i = 0; i < 4; i++)
			{
				if(!bi.width[i].is_predefined() && bi.width[i].units() != css_units_none)
				{
					doc->cvt_units(bi.width[i], g_text().m_font_metrics, 0_px);
				}

				if(bi.outset[i].units() != css_units_none) doc->cvt_units(bi.outset[i], g_text().m_font_metrics, 0_px);
			}

			if(bi.source.type == image::type_url)
			{
				doc->container()->load_image(bi.source.url.c_str(), bi.baseurl.c_str(), true);
			}
		}
		else
		{
			g_rare().m_border_image = css_border_image();
		}
	}

	void css_properties::compute_background(const html_tag* el, const document::ptr& doc)
	{
		g_paint().m_bg.m_color = get_color_property(el, _background_color_, false, web_color::transparent, goffset(paint, m_bg.m_color));

		const css_size auto_auto(css_length::predef_value(background_size_auto), css_length::predef_value(background_size_auto));
		g_paint().m_bg.m_position_x = el->get_property<length_vector>(_background_position_x_, false, {css_length(0, css_units_percentage)},
		                                                              goffset(paint, m_bg.m_position_x));
		g_paint().m_bg.m_position_y = el->get_property<length_vector>(_background_position_y_, false, {css_length(0, css_units_percentage)},
		                                                              goffset(paint, m_bg.m_position_y));
		g_paint().m_bg.m_size = el->get_property<size_vector>(_background_size_, false, {auto_auto}, goffset(paint, m_bg.m_size));

		for(auto& x : g_paint().m_bg.m_position_x)
		{
			doc->cvt_units(x, g_text().m_font_metrics, 0_px);
		}

		for(auto& y : g_paint().m_bg.m_position_y)
		{
			doc->cvt_units(y, g_text().m_font_metrics, 0_px);
		}

		for(auto& size : g_paint().m_bg.m_size)
		{
			doc->cvt_units(size.width, g_text().m_font_metrics, 0_px);
			doc->cvt_units(size.height, g_text().m_font_metrics, 0_px);
		}

		g_paint().m_bg.m_attachment =
			el->get_property<int_vector>(_background_attachment_, false, {background_attachment_scroll}, goffset(paint, m_bg.m_attachment));
		g_paint().m_bg.m_repeat =
			el->get_property<int_vector>(_background_repeat_, false, {background_repeat_repeat}, goffset(paint, m_bg.m_repeat));
		for(auto& v : g_paint().m_bg.m_repeat)
			v &= background_repeat_drawn;

		g_paint().m_bg.m_clip =
			el->get_property<int_vector>(_background_clip_, false, {background_box_border}, goffset(paint, m_bg.m_clip));
		g_paint().m_bg.m_origin =
			el->get_property<int_vector>(_background_origin_, false, {background_box_padding}, goffset(paint, m_bg.m_origin));

		g_paint().m_bg.m_image = el->get_property<std::vector<image>>(_background_image_, false, {image()}, goffset(paint, m_bg.m_image));
		g_paint().m_bg.m_baseurl = el->get_property<std::string>(_background_image_baseurl_, false, "", goffset(paint, m_bg.m_baseurl));

		for(auto& image : g_paint().m_bg.m_image)
		{
			switch(image.type)
			{
			case image::type_none:
				break;

			case image::type_url:
				if(!image.url.empty())
				{
					doc->container()->load_image(image.url.c_str(), g_paint().m_bg.m_baseurl.c_str(), true);
				}

				break;

			case image::type_gradient:
				for(auto& item : image.m_gradient.m_colors)
				{
					if(item.length)
					{
						doc->cvt_units(*item.length, g_text().m_font_metrics, 0_px);
					}

					// the element's own color, as in Chrome (Google's rating stars are currentcolor under a star mask)
					if(!item.is_color_hint && item.color.is_current_color) item.color = g_text().m_color;
				}

				break;
			}
		}
	}

	void css_properties::compute_mask(const html_tag* el, const document::ptr& doc)
	{
		g_rare().m_mask.m_color = web_color::transparent;
		g_rare().m_mask.m_image = el->get_property<std::vector<image>>(_mask_image_, false, {image()}, goffset(rare, m_mask.m_image));
		if(!has_mask())
		{
			return;
		}

		g_rare().m_mask.m_baseurl = el->get_property<std::string>(_mask_image_baseurl_, false, "", goffset(rare, m_mask.m_baseurl));

		const css_size auto_auto(css_length::predef_value(background_size_auto), css_length::predef_value(background_size_auto));
		g_rare().m_mask.m_position_x = el->get_property<length_vector>(_mask_position_x_, false, {css_length(0, css_units_percentage)},
		                                                               goffset(rare, m_mask.m_position_x));
		g_rare().m_mask.m_position_y = el->get_property<length_vector>(_mask_position_y_, false, {css_length(0, css_units_percentage)},
		                                                               goffset(rare, m_mask.m_position_y));
		g_rare().m_mask.m_size = el->get_property<size_vector>(_mask_size_, false, {auto_auto}, goffset(rare, m_mask.m_size));

		for(auto& x : g_rare().m_mask.m_position_x)
		{
			doc->cvt_units(x, g_text().m_font_metrics, 0_px);
		}

		for(auto& y : g_rare().m_mask.m_position_y)
		{
			doc->cvt_units(y, g_text().m_font_metrics, 0_px);
		}

		for(auto& size : g_rare().m_mask.m_size)
		{
			doc->cvt_units(size.width, g_text().m_font_metrics, 0_px);
			doc->cvt_units(size.height, g_text().m_font_metrics, 0_px);
		}

		g_rare().m_mask.m_attachment = {background_attachment_scroll};
		g_rare().m_mask.m_repeat =
			el->get_property<int_vector>(_mask_repeat_, false, {background_repeat_repeat}, goffset(rare, m_mask.m_repeat));
		g_rare().m_mask.m_clip = el->get_property<int_vector>(_mask_clip_, false, {background_box_border}, goffset(rare, m_mask.m_clip));
		g_rare().m_mask_composite =
			el->get_property<int_vector>(_mask_composite_, false, {mask_composite_add}, goffset(rare, m_mask_composite));
		g_rare().m_mask.m_origin =
			el->get_property<int_vector>(_mask_origin_, false, {background_box_border}, goffset(rare, m_mask.m_origin));

		// what they are drawn as: the rest of a value is for scripts, which read it from the cascade
		for(auto& v : g_rare().m_mask.m_repeat)
			v &= background_repeat_drawn;
		for(auto& v : g_rare().m_mask_composite)
			v &= mask_composite_drawn;

		for(auto* boxes : {&g_rare().m_mask.m_clip, &g_rare().m_mask.m_origin})
		{
			for(auto& v : *boxes)
			{
				if(v == mask_box_fill)
					v = background_box_content;
				else if(v >= mask_box_no_clip)
					v = background_box_border;
			}
		}

		for(auto& image : g_rare().m_mask.m_image)
		{
			if(image.type == image::type_url && !image.url.empty())
			{
				doc->container()->load_image(image.url.c_str(), g_rare().m_mask.m_baseurl.c_str(), true);
			}
			else if(image.type == image::type_gradient)
			{
				for(auto& item : image.m_gradient.m_colors)
				{
					if(item.length)
					{
						doc->cvt_units(*item.length, g_text().m_font_metrics, 0_px);
					}

					// the element's own color, as in Chrome (Google's rating stars are currentcolor under a star mask)
					if(!item.is_color_hint && item.color.is_current_color) item.color = g_text().m_color;
				}
			}
		}
	}

	namespace
	{
		// the same tokens, as far as cheaply known (shared blocks)
		bool same_tokens(const css_token_vector& a, const css_token_vector& b)
		{
			if(a.size() != b.size()) return false;

			for(size_t i = 0; i < a.size(); i++)
			{
				if(!a[i].identical(b[i])) return false;
			}

			return true;
		}

		// no unit that depends on the font or the viewport: the computed functions are the same for the same tokens
		bool absolute_units(const css_token_vector& v)
		{
			for(const auto& t : v)
			{
				if(t.type == DIMENSION)
				{
					const std::string u = t.unit();
					const char* s = u.c_str();

					if(t_strcasecmp(s, "px") && t_strcasecmp(s, "deg") && t_strcasecmp(s, "rad") && t_strcasecmp(s, "grad") &&
					   t_strcasecmp(s, "turn"))
					{
						return false;
					}
				}
				else if(t.type == CV_FUNCTION && !absolute_units(t.value.get()))
				{
					return false;
				}
			}

			return true;
		}
	} // namespace

	// translate, rotate, scale and transform into m_transform, and the linear 3D part through preserve-3d parents
	void css_properties::compute_transform(const html_tag* el, const document::ptr& doc, const css_properties* prev)
	{
		static const css_token_vector none;
		const auto& transform = el->get_property<css_token_vector>(_transform_, false, none, goffset(xform, m_transform_tokens));
		const auto& translate = el->get_property<css_token_vector>(_translate_, false, none, goffset(xform, m_translate_tokens));
		const auto& rotate = el->get_property<css_token_vector>(_rotate_, false, none, goffset(xform, m_rotate_tokens));
		const auto& scale = el->get_property<css_token_vector>(_scale_, false, none, goffset(xform, m_scale_tokens));

		// A map's markers keep their transform while a class on the map restyles them all: the element's last values
		// are taken over, without parsing the functions again
		const style_xform* last = prev ? &prev->g_xform() : nullptr;
		const bool reuse = last && same_tokens(last->m_transform_tokens, transform) && same_tokens(last->m_translate_tokens, translate) &&
		                   same_tokens(last->m_rotate_tokens, rotate) && same_tokens(last->m_scale_tokens, scale) &&
		                   absolute_units(transform) && absolute_units(translate) && absolute_units(rotate) && absolute_units(scale);

		// written only when they differ: the group stays shared
		const auto put = [this](css_token_vector style_xform::* field, const css_token_vector& v)
		{
			if(!same_tokens(std::as_const(*this).g_xform().*field, v)) g_xform().*field = v;
		};

		put(&style_xform::m_transform_tokens, transform);
		put(&style_xform::m_translate_tokens, translate);
		put(&style_xform::m_rotate_tokens, rotate);
		put(&style_xform::m_scale_tokens, scale);

		// translate * rotate * scale * transform
		css_token_vector all;
		const bool transform_none = transform.size() == 1 && transform[0].ident() == "none";
		if(!reuse || !last->m_transform.empty())
		{
			all = translate;
			all.insert(all.end(), rotate.begin(), rotate.end());
			all.insert(all.end(), scale.begin(), scale.end());
			if(!transform_none) all.insert(all.end(), transform.begin(), transform.end());
		}

		if(reuse)
		{
			g_xform().m_transform = last->m_transform;
		}
		else
		{
			g_xform().m_transform.clear();
			if(!all.empty() && parse_transform(all, g_xform().m_transform))
			{
				// read through const: g_text() would copy the text group of a style shared with others
				const font_metrics& fm = std::as_const(*this).g_text().m_font_metrics;
				for(auto& fn : g_xform().m_transform)
				{
					doc->cvt_units(fn.tx, fm, 0_px);
					doc->cvt_units(fn.ty, fm, 0_px);
				}
			}
		}

		// linear 3D part accumulated through preserve-3d parents, for backface-visibility
		{
			float own[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

			// translations have none (a map's panes and markers)
			bool moves_only = true;
			for(const auto& fn : std::as_const(*this).g_xform().m_transform)
				moves_only = moves_only && fn.kind == css_transform_function::k_translate;

			if(!moves_only) transform_linear_3d(all, own);

			float m3d[9];
			auto parent = el->parent();
			if(parent && parent->css().g_ext().m_extra.transform_style == 1)
			{
				const float* a = parent->css().g_ext().m_extra.m3d;
				for(int i = 0; i < 3; i++)
				{
					for(int j = 0; j < 3; j++)
					{
						m3d[i * 3 + j] = a[i * 3] * own[j] + a[i * 3 + 1] * own[3 + j] + a[i * 3 + 2] * own[6 + j];
					}
				}
			}
			else
			{
				std::copy(own, own + 9, m3d);
			}

			// written only when it differs: the group stays shared
			if(memcmp(m3d, std::as_const(*this).g_ext().m_extra.m3d, sizeof(m3d)) != 0) std::copy(m3d, m3d + 9, g_ext().m_extra.m3d);
		}
	}

	css_transform css_properties::rule_transform(const document::ptr& doc) const
	{
		const style_xform& x = g_xform();
		css_token_vector all = x.m_translate_tokens;
		all.insert(all.end(), x.m_rotate_tokens.begin(), x.m_rotate_tokens.end());
		all.insert(all.end(), x.m_scale_tokens.begin(), x.m_scale_tokens.end());

		const auto& transform = x.m_transform_tokens;
		const bool none = transform.size() == 1 && transform[0].ident() == "none";
		if(!none) all.insert(all.end(), transform.begin(), transform.end());

		css_transform ret;
		if(all.empty() || !parse_transform(all, ret)) return {};

		for(auto& fn : ret)
		{
			doc->cvt_units(fn.tx, g_text().m_font_metrics, 0_px);
			doc->cvt_units(fn.ty, g_text().m_font_metrics, 0_px);
		}

		return ret;
	}

	void css_properties::compute_transform_origin(const html_tag* el, const document::ptr& doc)
	{
		// an animation can add a transform (read through const: the groups stay shared)
		const css_properties& self = *this;
		if(!self.g_xform().m_transform.empty() || !self.g_anim().m_animations.empty() || !self.g_anim().m_transitions.empty())
		{
			static const length_vector default_origin = {css_length(50, css_units_percentage), css_length(50, css_units_percentage)};
			const length_vector& origin =
				el->get_property<length_vector>(_transform_origin_, false, default_origin, goffset(xform, m_transform_origin));

			// written only when it differs: the group stays shared
			if(!style_same(self.g_xform().m_transform_origin, origin)) g_xform().m_transform_origin = origin;

			if(origin.size() >= 2)
			{
				css_length x = origin[0];
				css_length y = origin[1];
				doc->cvt_units(x, self.g_text().m_font_metrics, 0_px);
				doc->cvt_units(y, self.g_text().m_font_metrics, 0_px);

				if(!style_same(self.g_xform().m_transform_origin_x, x)) g_xform().m_transform_origin_x = x;
				if(!style_same(self.g_xform().m_transform_origin_y, y)) g_xform().m_transform_origin_y = y;
			}
		}
	}

	void css_properties::compute_transform_and_z(const html_tag* el, const document::ptr& doc, const css_properties* prev)
	{
		compute_transform(el, doc, prev);
		compute_transform_origin(el, doc);
		m_z_index = el->get_property<css_length>(_z_index_, false, css_length::predef_value(0), offset(m_z_index));
	}

	void resolve_svg_color(std::string& text, const web_color& current, bool dark, document_container* container)
	{
		css_token_vector tokens = normalize(text, f_componentize | f_remove_whitespace);
		web_color color;
		if(tokens.size() != 1 || !parse_color(tokens[0], color, container)) return;

		color = color.is_current_color ? current : color.for_scheme(dark);

		char alpha[32];
		snprintf(alpha, sizeof(alpha), "%g", color.alpha / 255.0);
		text =
			"rgba(" + std::to_string(color.red) + "," + std::to_string(color.green) + "," + std::to_string(color.blue) + "," + alpha + ")";
	}

	// inherited SVG paint as ";name:value" declarations for the SVG renderer
	void css_properties::compute_svg_paint(const html_tag* el)
	{
		static const string_id ids[] = {
			_fill_,           _fill_opacity_,    _fill_rule_,         _stroke_,           _stroke_width_,     _stroke_opacity_,
			_stroke_linecap_, _stroke_linejoin_, _stroke_miterlimit_, _stroke_dasharray_, _stroke_dashoffset_};

		auto parent = el->parent();
		g_text().m_svg_paint = parent ? parent->css().g_text().m_svg_paint : std::string();

		for(string_id id : ids)
		{
			const property_value& value = el->get_declared_property(id);
			std::string val;
			if(value.is<std::string>())
				val = value.get<std::string>();
			else if(value.is<css_token_vector>())
				val = get_repr(value.get<css_token_vector>());
			else
				continue; // not set, or inherit

			std::string decl = ";" + _s(id) + ":";

			auto pos = g_text().m_svg_paint.find(decl);
			if(pos != std::string::npos)
			{
				auto end = g_text().m_svg_paint.find(';', pos + 1);
				g_text().m_svg_paint.erase(pos, end == std::string::npos ? std::string::npos : end - pos);
			}

			if(val.contains('('))
			{
				auto doc = el->get_document();
				resolve_svg_color(val, get_color(), is_dark_scheme(), doc ? doc->container() : nullptr);
			}

			std::string lower_val = lowcase(val);

			if(lower_val == "initial" || lower_val == "unset" || lower_val == "revert" || val.empty())
			{
				continue;
			}

			// the SVG renderer only knows this spelling
			for(auto p = lower_val.find("currentcolor"); p != std::string::npos; p = lower_val.find("currentcolor", p + 1))
			{
				val.replace(p, 12, "currentColor");
			}

			g_text().m_svg_paint += decl + val;
		}
	}

	namespace
	{
		// a declaration of any of these by the author turns the native look off
		bool turns_native_off(const std::string& name)
		{
			if(name.starts_with("background-")) return !name.starts_with("background-repeat") && name != "background-blend-mode";

			return name.starts_with("border-") && name != "border-collapse" && !name.starts_with("border-spacing");
		}
	} // namespace

	void css_properties::compute_native_look(const html_tag* el)
	{
		m_native_look = false;
		if(m_appearance == appearance_none || !el->has_native_look()) return;

		// also the rules of a shadow tree, which rank below the document's
		constexpr int author = 2 * cascade_origin_author * cascade_origin_span;

		const auto by_author = [el](string_id name, const property_value* value)
		{
			// an animated value says nothing about the rules
			if(value->m_cascade == cascade_animation) value = el->underlying_property(name);

			return value && value->m_cascade >= author && !value->m_revert;
		};

		// the initial value is none in Chrome
		const property_value& declared = el->cascaded_property(_appearance_);
		if((declared.is<initial>() || declared.is<unset>()) && by_author(_appearance_, &declared)) return;

		for(const auto& [name, value] : el->cascaded_properties())
		{
			if(by_author(name, &value) && turns_native_off(_s(name))) return;
		}

		m_native_look = true;
	}
} // namespace yurba::html
