#include "el_svg_internal.h"
#include "render_image.h"
#include "document_container.h"
#include "css_parser.h"
#include "web_color.h"
#include "render_item.h"
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace yurba::html
{
	// the longest length Chrome lays out
	static constexpr float max_svg_length = 33554431.0f;

	static bool parse_absolute_length(const char* str, float& value)
	{
		value = 0;
		if(!str) return false;

		char* end = nullptr;
		float v = std::strtof(str, &end);
		if(end == str || !std::isfinite(v) || v <= 0) return false;

		while(*end == ' ')
			end++;
		if(end[0] == 'p' && end[1] == 'x') end += 2;
		while(*end == ' ')
			end++;

		if(*end != 0) return false;

		value = std::min(v, max_svg_length);
		return true;
	}

	el_svg::el_svg(const document::ptr& doc) : html_tag(doc)
	{
		m_css->set_display(display_inline_block);
	}

	el_svg::~el_svg()
	{
		if(m_urls.empty()) return;

		if(auto doc = get_document())
		{
			for(const auto& url : m_urls)
				doc->container()->release_image(url);
		}
	}

	void el_svg::set_source(std::string root_attrs, std::string content, std::set<std::string> ids)
	{
		m_root_attrs = std::move(root_attrs);
		m_content = std::move(content);
		m_ids = std::move(ids);

		m_url_stale = true;
		m_parts.clear();
		m_pictures_stale = true;
		m_shapes_alone = 0;
		m_source_version++;
	}

	static bool holds_html(const element& from)
	{
		static const string_id names[] = {_id("foreignobject"), _id("foreignObject")};
		return std::ranges::any_of(from.children(),
		                           [](const element::ptr& child)
		                           {
									   if(child->is_text() || child->is_comment()) return false;
									   return child->tag() == names[0] || child->tag() == names[1] || holds_html(*child);
								   });
	}

	bool el_svg::has_html() const
	{
		return !m_foreign.empty() || holds_html(*this);
	}

	bool el_svg::is_replaced() const
	{
		return true;
	}

	void el_svg::compute_styles(bool recursive)
	{
		html_tag::compute_styles(recursive);
		if(recursive && !m_waiting) refresh_source();
	}

	bool el_svg::refresh_source()
	{
		if(m_source_dirty)
		{
			update_source();
			return true;
		}

		bool has_elements =
			std::any_of(m_children.begin(), m_children.end(), [](const element::ptr& c) { return c->as_html_tag() != nullptr; });
		if(!has_elements) return false;

		std::string content;
		std::set<std::string> ids;
		for(const auto& child : m_children)
		{
			serialize_svg_element(child, content, ids, nullptr, false);
		}

		// the parser's markup has no parts and its definitions no elements
		if(content == m_content && !m_parts.empty()) return false;

		update_source();
		return true;
	}

	// a shape got another style (:hover, a changed style sheet): the picture is made again
	void el_svg::descendant_styles_changed(const std::function<void(const position&)>& redraw_box)
	{
		m_restyled = false;
		if(m_waiting) return;

		// the HTML of a foreignObject is drawn with the SVG, not as boxes of the page
		if(!refresh_source() && m_foreign.empty()) return;

		for(const auto& weak_ri : render_items())
		{
			if(auto ri = weak_ri.lock()) ri->get_rendering_boxes(redraw_box);
		}
	}

	void el_svg::update_source()
	{
		m_source_dirty = false;
		m_waiting = false;

		std::string root_attrs;
		std::string content;
		std::set<std::string> ids;

		serialize_svg_element(shared_from_this(), root_attrs, ids, nullptr, true);

		std::vector<part> parts;
		parts.reserve(m_children.size());

		std::vector<std::pair<size_t, std::weak_ptr<element>>> foreign;
		size_t next = 0;

		for(const auto& child : m_children)
		{
			part p;
			p.el = child.get();
			p.begin = content.size();
			p.definitions = svg_definitions(child);
			serialize_svg_element(child, content, p.ids, get_document().get(), false);
			p.end = content.size();

			p.first = next;
			number_svg(child, next, &foreign, nullptr);
			p.last = next;

			ids.insert(p.ids.begin(), p.ids.end());

			// A child that changed in most of the recent serializations is one a script animates. One that changed
			// once or twice (a style sheet arrived, the window was resized) goes back to the still ones.
			auto was = std::find_if(m_parts.begin(), m_parts.end(), [&](const part& o) { return o.el == p.el; });
			if(was != m_parts.end())
			{
				const bool changed = was->end - was->begin != p.end - p.begin ||
				                     m_content.compare(was->begin, was->end - was->begin, content, p.begin, p.end - p.begin) != 0;
				p.score = changed ? std::min(was->score + 2, 8) : std::max(was->score - 1, 0);
				p.changing = was->changing ? p.score > 1 : p.score >= 4;
			}

			parts.push_back(std::move(p));
		}

		if(auto doc = get_document()) doc->commit_svg_definitions(content);
		set_source(std::move(root_attrs), std::move(content), std::move(ids));

		const bool had_foreign = !m_foreign.empty();
		m_parts = std::move(parts);
		m_foreign = std::move(foreign);
		m_element_count = next;

		// The size and place of a foreignObject's HTML are set when the SVG is laid out. Its own box may be the same, and
		// then its kept layout was used: the HTML stayed as wide as before.
		if((had_foreign || !m_foreign.empty()) && get_render_item())
		{
			if(auto doc = get_document()) doc->mark_layout_dirty(shared_from_this());
		}
	}

	void el_svg::parse_attributes()
	{
		// A script changed an attribute of a styled element (a background that follows the window's size): the
		// declarations go to the hints, which the caller's style refresh applies. Written into m_style they were
		// dropped by that refresh, and the SVG kept its old size.
		const bool styled = m_attributes_changed && styles_computed();
		if(styled) clear_presentational_hints();

		auto hint = [&](string_id prop, const std::string& value)
		{
			if(styled)
				update_presentational_hint(prop, value);
			else
				m_style.add_property(prop, value);
		};

		for(auto [name, prop] : {std::pair{"width", _width_}, std::pair{"height", _height_}})
		{
			const char* str = get_attr(name);
			if(!str || !*str) continue;

			float value;
			if(parse_absolute_length(str, value))
			{
				hint(prop, format_number(value) + "px");
			}
			else
			{
				hint(prop, str);
			}
		}

		// root paint attributes go through the cascade so CSS can override them
		static const std::pair<const char*, string_id> paint_attrs[] = {
			{"fill", _fill_},
			{"fill-opacity", _fill_opacity_},
			{"fill-rule", _fill_rule_},
			{"stroke", _stroke_},
			{"stroke-width", _stroke_width_},
			{"stroke-opacity", _stroke_opacity_},
			{"stroke-linecap", _stroke_linecap_},
			{"stroke-linejoin", _stroke_linejoin_},
			{"stroke-miterlimit", _stroke_miterlimit_},
			{"stroke-dasharray", _stroke_dasharray_},
			{"stroke-dashoffset", _stroke_dashoffset_},
		};

		for(const auto& attr : paint_attrs)
		{
			if(const char* str = get_attr(attr.first))
			{
				hint(attr.second, str);
			}
		}

		if(const char* str = get_attr("color"))
		{
			if(styled)
				update_presentational_hint(_color_, str);
			else
				m_style.add_property(_color_, str, "", false, get_document()->container());
		}

		m_viewbox_width = 0;
		m_viewbox_height = 0;
		if(const char* str = get_attr("viewbox"))
		{
			float values[4] = {};
			int count = 0;
			for(const char* p = str; *p && count < 4;)
			{
				char* end = nullptr;
				float value = std::strtof(p, &end);
				if(end == p)
				{
					p++;
					continue;
				}

				values[count++] = value;
				p = end;
			}

			if(count == 4 && values[2] > 0 && values[3] > 0 && std::isfinite(values[2]) && std::isfinite(values[3]))
			{
				m_viewbox_width = values[2];
				m_viewbox_height = values[3];
			}
		}

		html_tag::parse_attributes();
	}

	void el_svg::get_content_size(size& sz, pixel_t max_width)
	{
		float width = 0;
		float height = 0;
		bool has_width = parse_absolute_length(get_attr("width"), width);
		bool has_height = parse_absolute_length(get_attr("height"), height);

		float ratio = 0;
		if(m_viewbox_width > 0)
		{
			ratio = m_viewbox_width / m_viewbox_height;
		}
		else if(has_width && has_height)
		{
			ratio = width / height;
		}

		if(!has_width && !has_height && ratio > 0)
		{
			// no natural size: fill the available width
			float available = (float) max_width;
			width = available > 0 && available < 100000 ? available : 300;
		}

		if(!has_width && ratio > 0 && has_height) width = height * ratio;
		if(!has_height && ratio > 0 && width > 0) height = width / ratio;

		if(width <= 0) width = 300;
		if(height <= 0) height = 150;

		sz.width = std::min(width, max_svg_length);
		sz.height = std::min(height, max_svg_length);
	}

	bool el_svg::has_natural_ratio()
	{
		float width = 0;
		float height = 0;
		return m_viewbox_width > 0 ||
		       (parse_absolute_length(get_attr("width"), width) && parse_absolute_length(get_attr("height"), height));
	}

	// One body: the whole content. Several: the content as layers, bottom first, each with the definitions.
	void el_svg::layer_bodies(pixel_t width, pixel_t height, std::vector<std::string>& bodies) const
	{
		bodies.clear();
		auto whole = [&]
		{
			bodies.assign(1, m_content);
		};

		// small images are cheap to make again
		if(m_parts.size() < 2 || (float) width * (float) height < 250000 ||
		   std::none_of(m_parts.begin(), m_parts.end(), [](const part& p) { return p.changing; }))
		{
			return whole();
		}

		// Layers put one over another are the same picture only if nothing applies to the children as a group.
		for(const char* effect : {" opacity=", " filter=", " mask=", " clip-path="})
		{
			if(m_root_attrs.contains(effect)) return whole();
		}

		if(m_content.contains("mix-blend-mode")) return whole();

		struct group
		{
				bool changing = false;
				std::string xml;
				std::set<std::string> ids;
		};

		std::string shared;
		std::vector<group> groups;
		for(const auto& p : m_parts)
		{
			if(p.definitions)
			{
				shared.append(m_content, p.begin, p.end - p.begin);
				continue;
			}

			const bool changing = p.changing;
			if(groups.empty() || groups.back().changing != changing)
			{
				groups.emplace_back();
				groups.back().changing = changing;
			}

			groups.back().xml.append(m_content, p.begin, p.end - p.begin);
			groups.back().ids.insert(p.ids.begin(), p.ids.end());
		}

		// each layer is an image as large as the SVG
		if(groups.size() < 2 || groups.size() > 3) return whole();

		// a layer can't use what another one draws
		std::vector<std::string> refs;
		collect_references(shared, refs);
		for(const auto& g : groups)
		{
			for(const auto& id : refs)
			{
				if(g.ids.contains(id)) return whole();
			}
		}

		for(size_t i = 0; i < groups.size(); i++)
		{
			refs.clear();
			collect_references(groups[i].xml, refs);
			for(size_t k = 0; k < groups.size(); k++)
			{
				if(k == i) continue;

				for(const auto& id : refs)
				{
					if(groups[k].ids.contains(id)) return whole();
				}
			}
		}

		for(const auto& g : groups)
		{
			// an empty group draws nothing: no image for it
			if(g.changing && g.xml.starts_with("<g") && g.xml.rfind('<') == 0) continue;

			bodies.push_back(shared + g.xml);
		}

		if(bodies.empty()) whole();
	}

	const std::vector<std::string>& el_svg::get_urls(pixel_t width, pixel_t height)
	{
		web_color color = css().get_color();
		const std::string& paint = css().get_svg_paint();
		uint64_t definitions = get_document()->svg_definitions_version();

		if(!m_url_stale && width == m_url_width && height == m_url_height && color == m_url_color && paint == m_url_paint &&
		   definitions == m_url_definitions)
		{
			return m_urls;
		}

		m_url_stale = false;
		m_url_definitions = definitions;
		m_url_width = width;
		m_url_height = height;
		m_url_color = color;
		m_url_paint = paint;

		std::vector<std::string> bodies;
		std::vector<std::string> urls;

		layer_bodies(width, height, bodies);
		urls.reserve(bodies.size());

		for(const auto& body : bodies)
			urls.push_back(build_url(body, width, height, color, paint));

		// a scripted animation makes a new image every frame: release the old one or they pile up
		auto container = get_document()->container();
		for(const auto& url : urls)
		{
			if(!std::ranges::contains(m_urls, url)) container->load_image(url.c_str(), nullptr, true);
		}

		for(const auto& url : m_urls)
		{
			if(!std::ranges::contains(urls, url)) container->release_image(url);
		}

		m_urls = std::move(urls);
		return m_urls;
	}

	std::string el_svg::build_xml(const std::string& body, pixel_t width, pixel_t height, const web_color& color, const std::string& paint,
	                              size_t* body_offset)
	{
		std::string xml = "<svg" + m_root_attrs;
		xml += " width=\"" + format_number((float) width) + "\" height=\"" + format_number((float) height) + "\"";

		std::string color_str = "rgba(" + std::to_string(color.red) + "," + std::to_string(color.green) + "," + std::to_string(color.blue) +
		                        "," + format_number(color.alpha / 255.0f) + ")";
		xml += " color=\"" + color_str + "\"";

		if(!paint.empty())
		{
			// YurbaSVG may resolve the root's currentColor before its color attribute
			std::string declarations = paint.substr(1);
			for(size_t pos = declarations.find("currentColor"); pos != std::string::npos;
			    pos = declarations.find("currentColor", pos + color_str.size()))
			{
				declarations.replace(pos, 12, color_str);
			}

			xml += " style=\"";
			escape_attribute(declarations, xml);
			xml += "\"";
		}

		xml += ">";
		if(body_offset) *body_offset = xml.size();
		xml += body;

		// elements referenced from other inline SVGs
		std::vector<std::string> refs;
		collect_references(body, refs);
		std::set<std::string> added;
		std::string defs;
		for(size_t i = 0; i < refs.size(); i++)
		{
			std::string id = refs[i];
			if(m_ids.contains(id) || !added.insert(id).second) continue;

			std::string def = get_document()->get_svg_definition(id);
			if(!def.empty())
			{
				defs += def;
				collect_references(def, refs);
			}
		}

		if(!defs.empty())
		{
			xml += "<defs>" + defs + "</defs>";
		}

		xml += "</svg>";
		return xml;
	}

	std::string el_svg::build_url(const std::string& body, pixel_t width, pixel_t height, const web_color& color, const std::string& paint)
	{
		const std::string xml = build_xml(body, width, height, color, paint);

		std::string url = "data:image/svg+xml,";
		url.reserve(url.size() + xml.size() + 16);
		for(char ch : xml)
		{
			switch(ch)
			{
			case '%':
				url += "%25";
				break;

			case '#':
				url += "%23";
				break;

			default:
				url += ch;
			}
		}

		return url;
	}

	void el_svg::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri)
	{
		if(get_document()->text_mask_mode()) return;

		html_tag::draw(hdc, x, y, clip, ri);

		position pos = ri->pos();

		// The image is made for the box's own size. The size between the rounded edges depends on where this draw
		// puts the box: with a fractional offset a 1016.5 px box is 1016 px wide in one tile and 1017 px in the next,
		// and each was a new image, parsed and rasterized again (100 ms a frame for a grid behind a playing video).
		const pixel_t image_width = std::max(1_px, pixel_t(std::round(static_cast<float>(pos.width))));
		const pixel_t image_height = std::max(1_px, pixel_t(std::round(static_cast<float>(pos.height))));

		pos.x += x;
		pos.y += y;
		pos.round(device_pixel_ratio());

		if(!pos.does_intersect(clip) || pos.width <= 0_px || pos.height <= 0_px || m_content.empty())
		{
			return;
		}

		background_layer layer;
		layer.clip_box = pos;
		layer.origin_box = pos;

		position border_box = pos;
		border_box += ri->get_paddings();
		border_box += ri->get_borders();
		layer.border_radius = css().get_borders().radius.calc_percents(border_box.width, border_box.height);
		layer.border_radius -= ri->get_borders();

		layer.border_box = pos;
		layer.border_box += ri->get_paddings();
		layer.repeat = background_repeat_no_repeat;

		document_container* container = get_document()->container();
		if(!container->can_draw_svg())
		{
			for(const auto& url : get_urls(image_width, image_height))
				container->draw_image(hdc, layer, url, {});
			return;
		}

		pictures* pics = get_pictures(image_width, image_height);
		if(!pics) return;

		// the foreignObjects between the pictures
		auto svg_ri = std::dynamic_pointer_cast<render_item_svg>(ri);
		const size_t foreign = svg_ri ? svg_ri->foreigns().size() : 0;
		size_t next = 0;
		const pixel_t ox = ri->pos().x + x;
		const pixel_t oy = ri->pos().y + y;

		for(const auto& s : pics->slices)
		{
			for(; next < foreign && svg_ri->foreigns()[next].index < s.lo; next++)
				svg_ri->draw_foreign(hdc, next, ox, oy);

			if(s.draws) container->draw_svg(hdc, s.picture, layer);
		}

		for(; next < foreign; next++)
			svg_ri->draw_foreign(hdc, next, ox, oy);
	}

	std::string el_svg::dump_get_name()
	{
		return "svg";
	}

	std::shared_ptr<render_item> el_svg::create_render_item(const std::shared_ptr<render_item>& parent_ri)
	{
		auto ret = new_render<render_item_svg>(shared_from_this());
		ret->parent(parent_ri);
		return ret;
	}

	void el_svg::collect_references(const std::string& xml, std::vector<std::string>& refs)
	{
		auto add = [&](size_t start, const char* terminators)
		{
			size_t end = xml.find_first_of(terminators, start);
			if(end != std::string::npos && end > start)
			{
				refs.push_back(xml.substr(start, end - start));
			}
		};

		for(size_t pos = xml.find("href=\"#"); pos != std::string::npos; pos = xml.find("href=\"#", pos + 7))
		{
			add(pos + 7, "\"");
		}

		for(size_t pos = xml.find("url("); pos != std::string::npos; pos = xml.find("url(", pos + 4))
		{
			size_t start = pos + 4;
			while(start < xml.size() && (xml[start] == '\'' || xml[start] == ' '))
				start++;

			if(xml.compare(start, 6, "&quot;") == 0) start += 6;

			if(start < xml.size() && xml[start] == '#')
			{
				add(start + 1, "'\")& ");
			}
		}
	}
} // namespace yurba::html
