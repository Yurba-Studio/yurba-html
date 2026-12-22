#include "el_svg_internal.h"
#include "attr_key.h"
#include "document_container.h"
#include "css_parser.h"
#include "web_color.h"
#include <cstdio>
#include <cstring>
#include <map>

namespace yurba::html
{
	namespace el_svg_detail
	{
		std::string format_number(float value)
		{
			char buf[32];
			snprintf(buf, sizeof(buf), "%g", value);
			return buf;
		}

		void escape_attribute(const std::string& str, std::string& out)
		{
			for(char ch : str)
			{
				switch(ch)
				{
				case '&':
					out += "&amp;";
					break;

				case '<':
					out += "&lt;";
					break;

				case '"':
					out += "&quot;";
					break;

				default:
					out += ch;
				}
			}
		}

		bool is_foreign_object(const element::ptr& el)
		{
			const char* tag = el->get_tagName();
			return tag && lowcase(tag) == "foreignobject";
		}

		void number_svg(const element::ptr& el, size_t& next, std::vector<std::pair<size_t, std::weak_ptr<element>>>* foreign,
		                std::vector<std::weak_ptr<element>>* order)
		{
			if(el->is_text() || el->is_comment()) return;

			const size_t index = next++;
			if(order) order->push_back(el);

			if(is_foreign_object(el))
			{
				if(foreign) foreign->emplace_back(index, el);
				return;
			}

			for(const auto& child : el->children())
				number_svg(child, next, foreign, order);
		}

		bool svg_definitions(const element::ptr& el)
		{
			static const char* names[] = {"defs",   "style",  "lineargradient", "radialgradient", "clippath", "mask",    "pattern",
			                              "filter", "symbol", "marker",         "title",          "desc",     "metadata"};

			if(el->is_text() || el->is_comment()) return true;

			const std::string name = lowcase(el->get_tagName());
			return std::any_of(std::begin(names), std::end(names), [&](const char* n) { return name == n; });
		}
	} // namespace el_svg_detail

	const char* el_svg::svg_name(const std::string& name)
	{
		static const std::map<std::string, const char*> names = []
		{
			static const char* cased[] = {
				// elements
				"altGlyph", "altGlyphDef", "altGlyphItem", "animateColor", "animateMotion", "animateTransform", "clipPath", "feBlend",
				"feColorMatrix", "feComponentTransfer", "feComposite", "feConvolveMatrix", "feDiffuseLighting", "feDisplacementMap",
				"feDistantLight", "feDropShadow", "feFlood", "feFuncA", "feFuncB", "feFuncG", "feFuncR", "feGaussianBlur", "feImage",
				"feMerge", "feMergeNode", "feMorphology", "feOffset", "fePointLight", "feSpecularLighting", "feSpotLight", "feTile",
				"feTurbulence", "foreignObject", "glyphRef", "linearGradient", "radialGradient", "textPath",
				// attributes
				"attributeName", "attributeType", "baseFrequency", "baseProfile", "calcMode", "clipPathUnits", "diffuseConstant",
				"edgeMode", "filterUnits", "gradientTransform", "gradientUnits", "kernelMatrix", "kernelUnitLength", "keyPoints",
				"keySplines", "keyTimes", "lengthAdjust", "limitingConeAngle", "markerHeight", "markerUnits", "markerWidth",
				"maskContentUnits", "maskUnits", "numOctaves", "pathLength", "patternContentUnits", "patternTransform", "patternUnits",
				"pointsAtX", "pointsAtY", "pointsAtZ", "preserveAlpha", "preserveAspectRatio", "primitiveUnits", "refX", "refY",
				"repeatCount", "repeatDur", "requiredExtensions", "requiredFeatures", "specularConstant", "specularExponent",
				"spreadMethod", "startOffset", "stdDeviation", "stitchTiles", "surfaceScale", "systemLanguage", "tableValues", "targetX",
				"targetY", "textLength", "viewBox", "viewTarget", "xChannelSelector", "yChannelSelector", "zoomAndPan"};

			std::map<std::string, const char*> ret;
			for(const char* name : cased)
			{
				ret[lowcase(name)] = name;
			}

			return ret;
		}();

		auto it = names.find(name);
		return it == names.end() ? name.c_str() : it->second;
	}

	static void escape_text(const std::string& str, std::string& out)
	{
		for(char ch : str)
		{
			switch(ch)
			{
			case '&':
				out += "&amp;";
				break;

			case '<':
				out += "&lt;";
				break;

			case '>':
				out += "&gt;";
				break;

			default:
				out += ch;
			}
		}
	}

	// a paint property's value as the SVG renderer reads it; false if there is none to write
	template<class Tag>
	static bool svg_value_text(const element::ptr& el, const Tag& tag, const property_value& v, std::string& text)
	{
		if(v.is<std::string>())
			text = v.get<std::string>();
		else if(v.is<css_token_vector>())
			text = get_repr(v.get<css_token_vector>());
		else
			return false;

		std::string lower = lowcase(text);
		if(text.empty() || lower == "inherit" || lower == "initial" || lower == "unset" || lower == "revert") return false;

		// functions and currentcolor are resolved; the SVG renderer doesn't know them
		if(lower.contains('(') || lower == "currentcolor")
		{
			css_token_vector tokens = normalize(text, f_componentize | f_remove_whitespace);
			web_color color;
			if(tokens.size() == 1 && parse_color(tokens[0], color, el->get_document() ? el->get_document()->container() : nullptr))
			{
				color = color.is_current_color ? tag->css().get_color() : color.for_scheme(tag->css().is_dark_scheme());

				char buf[64];
				snprintf(buf, sizeof(buf), "rgba(%d,%d,%d,%s)", color.red, color.green, color.blue,
				         format_number(color.alpha / 255.0f).c_str());
				text = buf;
			}
		}

		return true;
	}

	static const char* const svg_paint_names[] = {
		"fill",           "fill-opacity",    "fill-rule",         "stroke",           "stroke-width",      "stroke-opacity",
		"stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "stroke-dasharray", "stroke-dashoffset", "stop-color",
		"stop-opacity"};

	// A presentation attribute is a declaration, so var() in it is substituted as in a style rule (fill="var(--bg)").
	// False if the value is invalid then: the attribute is left out, as if it wasn't set.
	static bool svg_attribute_value(const element::ptr& el, const std::string& name, const std::string& value, std::string& out)
	{
		auto tag = el->as_html_tag();
		if(!tag) return false;

		const string_id id = _id(name);
		style decl;
		decl.add_property(id, value, "", false, el->get_document() ? el->get_document()->container() : nullptr);
		decl.subst_vars(&*tag);

		return svg_value_text(el, tag, decl.get_property(id), out) && !out.contains("var(");
	}

	// The other presentation attributes take var() too (LinkedIn's logo has a light and a dark path with
	// display="var(--svgDisplayLight)" and "var(--svgDisplayDark)"); the SVG renderer doesn't know var(), so it drew
	// both. Substituted as a custom property's value, which keeps the tokens for the renderer to parse.
	static const char* const svg_other_presentation_names[] = {"alignment-baseline",
	                                                           "baseline-shift",
	                                                           "clip-path",
	                                                           "clip-rule",
	                                                           "color",
	                                                           "color-interpolation",
	                                                           "color-interpolation-filters",
	                                                           "cursor",
	                                                           "direction",
	                                                           "display",
	                                                           "dominant-baseline",
	                                                           "filter",
	                                                           "flood-color",
	                                                           "flood-opacity",
	                                                           "font-family",
	                                                           "font-size",
	                                                           "font-size-adjust",
	                                                           "font-stretch",
	                                                           "font-style",
	                                                           "font-variant",
	                                                           "font-weight",
	                                                           "image-rendering",
	                                                           "letter-spacing",
	                                                           "lighting-color",
	                                                           "marker-end",
	                                                           "marker-mid",
	                                                           "marker-start",
	                                                           "mask",
	                                                           "mask-type",
	                                                           "opacity",
	                                                           "overflow",
	                                                           "paint-order",
	                                                           "pointer-events",
	                                                           "shape-rendering",
	                                                           "text-anchor",
	                                                           "text-decoration",
	                                                           "text-rendering",
	                                                           "unicode-bidi",
	                                                           "vector-effect",
	                                                           "visibility",
	                                                           "white-space",
	                                                           "word-spacing",
	                                                           "writing-mode"};

	namespace el_svg_detail
	{
		bool svg_var_attribute(const element::ptr& el, const std::string& name, const std::string& value, std::string& out)
		{
			out.clear();
			if(!value.contains("var(")) return false;

			if(std::any_of(std::begin(svg_paint_names), std::end(svg_paint_names), [&](const char* n) { return name == n; }))
			{
				if(!svg_attribute_value(el, name, value, out)) out.clear();
				return true;
			}

			if(std::none_of(std::begin(svg_other_presentation_names), std::end(svg_other_presentation_names),
			                [&](const char* n) { return name == n; }))
			{
				return false;
			}

			auto tag = el->as_html_tag();
			if(!tag) return false;

			const string_id id = _id("--yh-svg-attribute");
			style decl;
			decl.add_property(id, value, "", false, el->get_document() ? el->get_document()->container() : nullptr);
			decl.subst_vars(&*tag);

			const property_value& v = decl.get_property(id);
			if(v.is<css_token_vector>()) out = trim(get_repr(v.get<css_token_vector>()));
			if(out.contains("var(")) out.clear();

			return true;
		}

		std::string svg_css_declarations(const element::ptr& el)
		{
			auto tag = el->as_html_tag();
			if(!tag) return {};

			std::string decls;
			for(const char* name : svg_paint_names)
			{
				std::string text;
				if(!svg_value_text(el, tag, tag->get_declared_property(_id(name)), text)) continue;

				decls += std::string(name) + ":" + text + ";";
			}

			if(!tag->get_declared_property(_font_size_).is<invalid>())
			{
				decls += "font-size:" + format_number((float) tag->css().get_font_size()) + "px;";
			}

			if(!tag->get_declared_property(_font_weight_).is<invalid>())
			{
				decls += "font-weight:" + std::to_string((int) tag->css().get_font_weight().val()) + ";";
			}

			const property_value& opacity = tag->get_declared_property(_opacity_);
			if(opacity.is<float>()) decls += "opacity:" + format_number(opacity.get<float>()) + ";";

			// never-drawn elements are hidden by the UA sheet; don't write that out
			const property_value& display = tag->get_declared_property(_display_);
			string_id tag_id = el->tag();
			if(display.is<int>() && display.get<int>() == display_none && tag_id != _title_ && tag_id != _style_ && tag_id != _script_ &&
			   strcmp(el->get_tagName(), "desc") != 0 && strcmp(el->get_tagName(), "metadata") != 0)
			{
				decls += "display:none;";
			}

			const property_value& visibility = tag->get_declared_property(_visibility_);
			if(visibility.is<int>() && visibility.get<int>() != visibility_visible) decls += "visibility:hidden;";

			// for the shape under the pointer (content_at); the order is that of pointer_events_strings
			const property_value& events = tag->get_declared_property(_pointer_events_);
			if(events.is<int>())
			{
				static const char* const names[] = {"auto",    "none", "visiblePainted", "visibleFill", "visibleStroke", "visible",
				                                    "painted", "fill", "stroke",         "all",         "bounding-box"};
				const int value = events.get<int>();
				if(value >= 0 && value < (int) std::size(names)) decls += std::string("pointer-events:") + names[value] + ";";
			}

			return decls;
		}
	} // namespace el_svg_detail

	std::string el_svg::paint_value(const element::ptr& el, const char* name)
	{
		const bool inherited = strcmp(name, "stop-color") != 0 && strcmp(name, "stop-opacity") != 0;

		for(element::ptr e = el; e; e = e->parent())
		{
			auto tag = e->as_html_tag();
			if(!tag) break;

			std::string text;
			if(svg_value_text(e, tag, tag->get_declared_property(_id(name)), text)) return text;

			const char* attr = e->get_attr(name);
			if(attr && svg_attribute_value(e, name, attr, text)) return text;

			if(!inherited) break;
		}

		return {};
	}

	namespace el_svg_detail
	{
		const std::string& svg_attribute_name(const std::string& key, std::string& buf)
		{
			if(!attr_key::encoded(key)) return key;

			if(key[1] == attr_key::k_other || key[1] == attr_key::k_cased)
			{
				buf.clear();
				return buf;
			}

			std::string made;
			buf = std::string(attr_key::markup_name(key, made));
			return buf;
		}

		void serialize_svg_element(const element::ptr& el, std::string& out, std::set<std::string>& ids, document* doc, bool root,
		                           std::vector<std::pair<size_t, element*>>* starts)
		{
			if(el->is_comment()) return;

			if(el->is_text())
			{
				std::string text;
				el->get_text(text);
				escape_text(text, out);
				return;
			}

			size_t start = out.size();
			if(!root)
			{
				if(starts) starts->emplace_back(start, el.get());
				out += '<';
				out += el_svg::svg_name(el->get_tagName());
			}

			std::string css = root ? std::string() : svg_css_declarations(el);
			std::string name_buf;
			for(const auto& attr : el->attributes())
			{
				const std::string& name = svg_attribute_name(attr.first, name_buf);
				if(name.empty()) continue;

				if(root && std::any_of(std::begin(svg_root_skip), std::end(svg_root_skip), [&](const char* skip) { return name == skip; }))
				{
					continue;
				}

				if(!css.empty() && name == "style")
				{
					css += attr.second;
					continue;
				}

				std::string resolved;
				const std::string* value = &attr.second;
				if(!root && svg_var_attribute(el, name, attr.second, resolved))
				{
					if(resolved.empty()) continue;
					value = &resolved;
				}

				out += ' ';
				out += el_svg::svg_name(name);
				out += "=\"";
				escape_attribute(*value, out);
				out += '"';
			}

			if(root) return;

			if(!css.empty())
			{
				out += " style=\"";
				escape_attribute(css, out);
				out += '"';
			}

			// the HTML of a foreignObject is laid out and drawn by render_item_svg
			if(el->children().empty() || is_foreign_object(el))
			{
				out += "/>";
			}
			else
			{
				out += '>';
				for(const auto& child : el->children())
				{
					serialize_svg_element(child, out, ids, doc, false, starts);
				}

				out += "</";
				out += el_svg::svg_name(el->get_tagName());
				out += '>';
			}

			if(const char* id = el->get_attr("id"))
			{
				ids.insert(id);
				if(doc) doc->add_svg_definition(id, start, out.size() - start, el);
			}
		}
	} // namespace el_svg_detail
} // namespace yurba::html
