#include "html.h"
#include "css_properties.h"
#include <cstring>

namespace yurba::html
{
	namespace
	{
		struct sig_hash
		{
				uint64_t h = 1469598103934665603ull;

				void add(uint64_t v)
				{
					h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
					h *= 1099511628211ull;
				}

				void add_f(float f)
				{
					uint32_t u = 0;
					std::memcpy(&u, &f, sizeof(u));
					add(u);
				}

				void add_s(const std::string& str) { add(std::hash<std::string>()(str)); }

				void add_len(const css_length& l)
				{
					if(l.calc())
					{
						add_s(l.to_string());
						return;
					}

					add(l.is_predefined() ? 1 : 2);
					if(l.is_predefined())
						add((uint64_t) (int64_t) l.predef());
					else
					{
						add_f(l.val());
						add((uint64_t) l.units());
					}
				}

				void add_tokens(const css_token_vector& t)
				{
					add(t.size());
					if(!t.empty()) add_s(get_repr(t));
				}

				void add_margins(const css_margins& m)
				{
					add_len(m.left);
					add_len(m.right);
					add_len(m.top);
					add_len(m.bottom);
				}

				void add_border(const css_border& b)
				{
					add_len(b.width);
					add((uint64_t) b.style);
				}
		};
	} // namespace

	// The element's own box: geometry its children never read, unless one of them inherits it explicitly.
	// Without transform and z-index: elements that share a near style cache entry (html_tag::compute_styles) take its
	// signature.
	uint64_t css_properties::box_signature() const
	{
		sig_hash s;
		s.add(m_el_position);
		s.add(m_float);
		s.add(m_clear);
		s.add_margins(g_box().m_css_margins);
		s.add_margins(g_box().m_css_padding);
		s.add_border(g_box().m_css_borders.left);
		s.add_border(g_box().m_css_borders.right);
		s.add_border(g_box().m_css_borders.top);
		s.add_border(g_box().m_css_borders.bottom);
		s.add((uint64_t) g_rare().m_position_visibility);
		s.add((uint64_t) g_rare().m_position_area_x);
		s.add((uint64_t) g_rare().m_position_area_y);
		s.add_s(g_rare().m_position_anchor);

		// hash the calc-size() expressions, since width: auto and calc-size(auto, size / 2) store the same length
		if(g_box().m_has_calc_size)
		{
			for(const auto& l : g_box().m_calc_size)
				s.add((uint64_t) std::hash<std::string>()(l.is_calc_size() ? l.to_string() : std::string()));

			if(!g_box().m_calc_size[0].is_calc_size()) s.add_len(g_box().m_css_width);
			if(!g_box().m_calc_size[1].is_calc_size()) s.add_len(g_box().m_css_height);
		}
		else
		{
			s.add_len(g_box().m_css_width);
			s.add_len(g_box().m_css_height);
		}

		s.add_len(g_box().m_css_min_width);
		s.add_len(g_box().m_css_min_height);
		s.add_len(g_box().m_css_max_width);
		s.add_len(g_box().m_css_max_height);
		s.add_len(g_box().m_css_offsets.left);
		s.add_len(g_box().m_css_offsets.right);
		s.add_len(g_box().m_css_offsets.top);
		s.add_len(g_box().m_css_offsets.bottom);
		s.add_f(g_box().m_aspect_ratio_auto ? -g_box().m_aspect_ratio : g_box().m_aspect_ratio);
		s.add(m_field_sizing);
		s.add(m_inline_origin); // affects an absolutely positioned box's static position
		s.add(m_overflow);
		s.add(m_overflow_clip_x);
		s.add(m_overflow_clip_y);
		s.add(m_overflow_clip_both);
		s.add(m_overflow_clip_axes);
		s.add((uint64_t) g_box().m_cis_auto_width);
		s.add((uint64_t) g_box().m_cis_auto_height);
		s.add_len(g_box().m_contain_intrinsic_width);
		s.add_len(g_box().m_contain_intrinsic_height);
		s.add((uint64_t) m_scrollbar_width);
		s.add((uint64_t) m_scrollbar_gutter);
		s.add((uint64_t) m_overflow_x);
		s.add((uint64_t) m_overflow_y);
		s.add_f(m_flex_grow);
		s.add_f(m_flex_shrink);
		s.add_len(m_flex_basis);
		s.add(m_flex_align_self);
		s.add(g_grid().m_justify_self);
		s.add((uint64_t) (int64_t) m_order);
		s.add_tokens(g_grid().m_grid_row_start);
		s.add_tokens(g_grid().m_grid_row_end);
		s.add_tokens(g_grid().m_grid_column_start);
		s.add_tokens(g_grid().m_grid_column_end);
		return s.h;
	}

	// the rest of what lays the element out: what its children can read as well
	uint64_t css_properties::flow_signature() const
	{
		sig_hash s;

		// not in the box group: "* { box-sizing: inherit }" is common and would make every child read the box
		s.add(m_box_sizing);
		s.add(m_display);
		s.add(m_flow_root);
		s.add((uint64_t) m_appearance | ((uint64_t) m_native_look << 8) | ((uint64_t) m_fitted_width << 9));
		s.add(g_text().m_visibility);
		s.add(g_text().m_writing_mode);
		s.add(g_text().m_direction);
		s.add(m_box_orient);
		s.add((uint64_t) m_legacy_box | ((uint64_t) m_box_pack << 1) | ((uint64_t) m_box_align << 4) |
		      ((uint64_t) g_text().m_box_direction << 8));
		s.add((uint64_t) (int64_t) m_line_clamp);
		s.add(m_line_clamp_std);
		s.add(m_container_type);
		for(const auto& n : g_rare().m_container_names)
			s.add_s(n);

		s.add((uint64_t) m_contain);
		s.add(m_paint_clip);
		s.add((uint64_t) m_content_visibility);
		s.add(m_skip_contents);
		s.add((uint64_t) g_text().m_font);
		s.add_len(g_text().m_font_size);
		s.add((uint64_t) (g_text().m_font_size_kind + 2));
		s.add_s(g_text().m_font_family);
		s.add_len(g_text().m_font_weight);
		s.add(g_text().m_font_style);
		s.add_s(g_text().m_font_variation_settings);
		s.add_len(g_text().m_line_height.css_value);
		s.add_len(g_text().m_css_text_indent);
		s.add_len(g_text().m_letter_spacing);
		s.add_len(g_text().m_word_spacing);
		s.add_len(g_text().m_tab_size);
		s.add_len(g_text().m_orphans);
		s.add_len(g_text().m_widows);
		s.add(g_text().m_text_align);
		s.add(g_text().m_white_space);
		s.add((uint64_t) g_text().m_ws_collapse);
		s.add((uint64_t) g_text().m_text_wrap_mode);
		s.add_len(m_va_shift);
		s.add_s(g_ext().m_extra.font_features);
		s.add_f(g_ext().m_extra.font_stretch);
		s.add((uint64_t) extra_containing_block());
		s.add((uint64_t) extra_stacking_context());
		s.add((uint64_t) g_ext().m_extra.backface_skip);
		s.add(g_text().m_text_transform);
		s.add(m_vertical_align);
		s.add((uint64_t) g_text().m_text_wrap);
		s.add((uint64_t) g_text().m_word_break);
		s.add((uint64_t) g_text().m_line_break);
		s.add((uint64_t) g_text().m_overflow_wrap);
		s.add((uint64_t) g_text().m_hyphens);
		s.add_s(g_text().m_hyphenate_character);
		s.add_s(g_text().m_text_emphasis_style);
		s.add_s(g_paint().m_content);
		s.add(g_text().m_list_style_type);
		s.add_s(g_paint().m_list_marker);
		s.add(g_text().m_list_style_position);
		s.add_s(g_text().m_list_style_image);
		s.add(g_text().m_border_collapse);
		s.add_len(g_text().m_css_border_spacing_x);
		s.add_len(g_text().m_css_border_spacing_y);
		s.add(g_text().m_caption_side);
		s.add((uint64_t) m_table_layout);
		s.add(m_flex_direction);
		s.add(m_flex_wrap);
		s.add(m_flex_justify_content);
		s.add(m_justify_content_safe + m_align_content_safe * 2);
		s.add(m_flex_align_items);
		s.add(m_flex_align_content);
		s.add(g_grid().m_justify_items);
		s.add_len(m_row_gap);
		s.add_len(m_column_gap);
		s.add(m_row_gap_normal);
		s.add(m_column_gap_normal);
		s.add_len(g_rare().m_column_count_value);
		s.add((uint64_t) (int64_t) g_rare().m_column_count);
		s.add_len(g_rare().m_column_width);
		s.add((uint64_t) g_rare().m_column_fill);
		s.add((uint64_t) g_rare().m_column_span);
		s.add((uint64_t) g_rare().m_break_inside);
		s.add((uint64_t) g_rare().m_break_before);
		s.add((uint64_t) g_rare().m_break_after);
		s.add_len(g_rare().m_multicol_gap);
		s.add_tokens(g_grid().m_grid_template_columns);
		s.add_tokens(g_grid().m_grid_template_rows);
		s.add_tokens(g_grid().m_grid_template_areas);
		s.add_tokens(g_grid().m_grid_auto_columns);
		s.add_tokens(g_grid().m_grid_auto_rows);
		s.add((uint64_t) g_grid().m_grid_auto_flow);
		return s.h;
	}

	uint64_t css_properties::layout_signature() const
	{
		sig_hash s;
		s.add(flow_signature());
		s.add(box_signature());
		s.add(viewport_overflow_signature());
		return s.h;
	}

	// Not in flow_signature, which children's restyles compare: only <body> reads it, from the root (see
	// html_tag::children_style_signature). YouTube's menus lock the page with body { overflow: hidden }, and every
	// element under <body> was restyled on each open and close.
	uint64_t css_properties::viewport_overflow_signature() const
	{
		sig_hash s;
		s.add((uint64_t) (int64_t) m_viewport_overflow);
		s.add((uint64_t) (int64_t) m_viewport_overflow_x);
		s.add((uint64_t) (int64_t) m_viewport_overflow_y);
		return s.h;
	}

	uint64_t css_properties::inherit_signature() const
	{
		return inherited_signature(layout_signature(), true);
	}

	std::pair<uint64_t, uint64_t> css_properties::inherit_signatures() const
	{
		const uint64_t flow = flow_signature();

		sig_hash s;
		s.add(flow);
		s.add(box_signature());
		s.add(viewport_overflow_signature());
		return {inherited_signature(s.h, true), inherited_signature(flow, false)};
	}

	uint64_t css_properties::child_signature() const
	{
		return inherited_signature(flow_signature(), false);
	}

	uint64_t css_properties::inherited_signature(uint64_t h, bool own_box) const
	{
		auto add = [&h](uint64_t v)
		{
			h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
			h *= 1099511628211ull;
		};

		auto add_color = [&](const web_color& c)
		{
			add(((uint64_t) c.red << 24) | ((uint64_t) c.green << 16) | ((uint64_t) c.blue << 8) | c.alpha);
			add((uint64_t) c.is_current_color | ((uint64_t) c.has_dark << 1));
		};

		auto add_s = [&](const std::string& s)
		{
			add(std::hash<std::string>()(s));
		};

		auto add_f_bits = [&](float f)
		{
			uint32_t u = 0;
			std::memcpy(&u, &f, sizeof(u));
			add(u);
		};

		add_color(g_text().m_color);
		add_color(g_text().m_text_fill_color);
		add_color(g_text().m_text_stroke_color);
		add((uint64_t) (g_text().m_text_stroke_width.val() * 64));
		add_color(g_text().m_accent_color);
		add_color(g_text().m_scrollbar_thumb);
		add_color(g_text().m_scrollbar_track);
		add_color(g_text().m_text_emphasis_color);
		if(own_box)
		{
			add_color(g_paint().m_bg.m_color);
			add_color(g_box().m_css_borders.left.color);
			add_color(g_box().m_css_borders.right.color);
			add_color(g_box().m_css_borders.top.color);
			add_color(g_box().m_css_borders.bottom.color);
		}

		add(g_text().m_visibility);
		add_s(g_text().m_cursor);
		add((uint64_t) g_text().m_pointer_events);
		add((uint64_t) g_text().m_user_select);
		add((uint64_t) g_text().m_color_scheme);
		add(g_text().m_dark_scheme);
		add((uint64_t) g_text().m_image_rendering);
		add((uint64_t) g_text().m_print_color_adjust);
		add((uint64_t) (m_zoom * 1000));
		add(text_decorations_print(g_paint().m_text_decorations));
		add((uint64_t) g_text().m_text_emphasis_position);
		add_s(g_text().m_svg_paint);
		{
			const css_extra& x = g_ext().m_extra;
			add((uint64_t) x.text_align_last | ((uint64_t) x.text_underline_position << 8) | ((uint64_t) x.skip_ink << 16) |
			    ((uint64_t) x.text_rendering << 24) | ((uint64_t) x.font_smoothing << 32) | ((uint64_t) x.forced_color_adjust << 40) |
			    ((uint64_t) x.speak << 48) | ((uint64_t) x.interpolate_size << 56));
			add_f_bits(x.text_underline_offset.is_predefined() ? -1e9f : x.text_underline_offset.val());
			add_s(x.text_size_adjust);
			add_color(x.tap_highlight);
			add_color(x.caret_color);
			add_s(x.quotes);
			add_s(x.font_feature_settings + "|" + x.font_variant_alternates);
			add((uint64_t) x.font_variant_ligatures | ((uint64_t) x.font_variant_numeric << 10) |
			    ((uint64_t) x.font_variant_east_asian << 20) | ((uint64_t) x.font_variant_caps << 28) |
			    ((uint64_t) x.font_variant_position << 32) | ((uint64_t) x.font_variant_emoji << 36) | ((uint64_t) x.font_kerning << 40) |
			    ((uint64_t) x.font_optical_sizing << 44) | ((uint64_t) x.font_synthesis_weight << 48) |
			    ((uint64_t) x.font_synthesis_style << 50) | ((uint64_t) x.font_synthesis_small_caps << 52));
		}

		add(g_text().m_text_shadow_tokens.size());
		if(!g_text().m_text_shadow_tokens.empty()) add_s(get_repr(g_text().m_text_shadow_tokens));
		if(own_box) add(g_paint().m_box_shadow_tokens.size());
		return h;
	}
} // namespace yurba::html
