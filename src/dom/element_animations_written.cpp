#include "html.h"
#include "element_animations.h"
#include "element_animations_internal.h"
#include "html_tag.h"
#include "document.h"
#include "document_container.h"
#include "css_parser.h"
#include "style_same.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <unordered_map>

namespace yurba::html
{
	namespace
	{
		bool transition_matches(const std::string& name, int prop)
		{
			if(name == "all") return true;

			switch(prop)
			{
			case ap_width:
				return name == "width" || name == "inline-size";
			case ap_height:
				return name == "height" || name == "block-size";
			case ap_min_width:
				return name == "min-width" || name == "min-inline-size";
			case ap_min_height:
				return name == "min-height" || name == "min-block-size";
			case ap_max_width:
				return name == "max-width" || name == "max-inline-size";
			case ap_max_height:
				return name == "max-height" || name == "max-block-size";
			case ap_left:
				return name == "left" || name == "inset";
			case ap_right:
				return name == "right" || name == "inset";
			case ap_top:
				return name == "top" || name == "inset";
			case ap_bottom:
				return name == "bottom" || name == "inset";
			case ap_margin_left:
				return name == "margin-left" || name == "margin";
			case ap_margin_right:
				return name == "margin-right" || name == "margin";
			case ap_margin_top:
				return name == "margin-top" || name == "margin";
			case ap_margin_bottom:
				return name == "margin-bottom" || name == "margin";
			case ap_padding_left:
				return name == "padding-left" || name == "padding";
			case ap_padding_right:
				return name == "padding-right" || name == "padding";
			case ap_padding_top:
				return name == "padding-top" || name == "padding";
			case ap_padding_bottom:
				return name == "padding-bottom" || name == "padding";
			case ap_row_gap:
				return name == "row-gap" || name == "gap";
			case ap_column_gap:
				return name == "column-gap" || name == "gap";
			case ap_opacity:
				return name == "opacity";
			case ap_transform:
				return name == "transform" || name == "translate" || name == "rotate" || name == "scale";
			case ap_color:
				return name == "color";
			case ap_background_color:
				return name == "background-color" || name == "background";
			case ap_box_shadow:
				return name == "box-shadow";
			case ap_visibility:
				return name == "visibility";
			case ap_flex_basis:
				return name == "flex-basis" || name == "flex";
			case ap_flex_grow:
				return name == "flex-grow" || name == "flex";
			case ap_flex_shrink:
				return name == "flex-shrink" || name == "flex";
			default:
			{
				static const char* sides[] = {"top", "right", "bottom", "left"};
				std::string side = sides[prop - ap_border_top_color];
				return name == "border" || name == "border-color" || name == "border-" + side || name == "border-" + side + "-color";
			}
			}
		}
	} // namespace

	namespace animation_detail
	{
		// The properties a transition-property name covers, one bit each (transition_matches): style_changed asked
		// transition_matches for each property and each transition of every restyled element, a map's markers too.
		uint64_t transition_mask(const std::string& name)
		{
			thread_local std::unordered_map<std::string, uint64_t> cache;
			if(auto it = cache.find(name); it != cache.end()) return it->second;

			uint64_t mask = 0;
			for(int p = 0; p < ap_count; p++)
			{
				if(transition_matches(name, p)) mask |= uint64_t(1) << p;
			}

			if(cache.size() >= 256) cache.clear();
			cache.emplace(name, mask);
			return mask;
		}

		// other keyframe properties go to html_tag::m_animated_props
		bool animated_as_value(const std::string& name)
		{
			if(name == "background" || name == "border" || name == "border-top" || name == "border-right" || name == "border-bottom" ||
			   name == "border-left")
				return false;

			for(int p = 0; p < ap_count; p++)
			{
				if(transition_matches(name, p)) return true;
			}

			return false;
		}

		bool not_animatable(const std::string& name)
		{
			static const char* names[] = {
				"interpolate-size", "contain",     "direction",    "text-combine-upright",      "text-orientation",
				"unicode-bidi",     "will-change", "writing-mode", "animation-timing-function", "animation-composition"};

			if(name.starts_with("--") || name.starts_with("animation") || name.starts_with("transition")) return true;

			for(const char* n : names)
			{
				if(name == n) return true;
			}

			return false;
		}
	} // namespace animation_detail

	namespace
	{
		struct written_number
		{
				double value = 0;
				std::string unit;
		};

		// The value with its numbers replaced by \x01, and the numbers. Text with a \x01 of its own gives neither.
		std::string scan_numbers(const std::string& s, std::vector<written_number>& nums)
		{
			if(s.contains('\x01')) return std::string();

			std::string skeleton;
			size_t i = 0;

			auto ident = [](char c)
			{
				return isalnum((unsigned char) c) || c == '-' || c == '_' || (unsigned char) c >= 0x80;
			};

			while(i < s.size())
			{
				char c = s[i];
				if(c == '"' || c == '\'')
				{
					size_t end = i + 1;
					while(end < s.size() && s[end] != c)
						end += s[end] == '\\' ? 2 : 1;
					end = std::min(end + 1, s.size());

					skeleton.append(s, i, end - i);
					i = end;
					continue;
				}

				const bool sign =
					(c == '-' || c == '+') && i + 1 < s.size() &&
					(isdigit((unsigned char) s[i + 1]) || (s[i + 1] == '.' && i + 2 < s.size() && isdigit((unsigned char) s[i + 2])));
				const bool digit = isdigit((unsigned char) c) || (c == '.' && i + 1 < s.size() && isdigit((unsigned char) s[i + 1]));
				if(sign || digit)
				{
					size_t j = i + (sign ? 1 : 0);
					while(j < s.size() && isdigit((unsigned char) s[j]))
						j++;

					if(j < s.size() && s[j] == '.' && j + 1 < s.size() && isdigit((unsigned char) s[j + 1]))
					{
						j++;
						while(j < s.size() && isdigit((unsigned char) s[j]))
							j++;
					}

					if(j + 1 < s.size() && (s[j] == 'e' || s[j] == 'E'))
					{
						size_t k = j + 1;
						if(k < s.size() && (s[k] == '-' || s[k] == '+')) k++;
						if(k < s.size() && isdigit((unsigned char) s[k]))
						{
							while(k < s.size() && isdigit((unsigned char) s[k]))
								k++;
							j = k;
						}
					}

					written_number n;
					n.value = atof(s.substr(i, j - i).c_str());

					size_t u = j;
					if(u < s.size() && s[u] == '%')
						u++;
					else
						while(u < s.size() && isalpha((unsigned char) s[u]))
							u++;

					n.unit = s.substr(j, u - j);
					for(auto& ch : n.unit)
						ch = (char) tolower((unsigned char) ch);

					nums.push_back(n);
					skeleton += '\x01';
					i = u;
					continue;
				}

				if(ident(c) || c == '#')
				{
					size_t j = i + 1;
					while(j < s.size() && ident(s[j]))
						j++;

					skeleton.append(s, i, j - i);
					i = j;
					continue;
				}

				skeleton += c;
				i++;
			}

			return skeleton;
		}

		// as printf's %.6g (to_chars with a precision is specified so), without the locale and format parsing
		std::string number_text(double v)
		{
			char buf[64];
			auto r = std::to_chars(buf, buf + sizeof(buf), std::abs(v) < 1e-9 ? 0.0 : v, std::chars_format::general, 6);
			return std::string(buf, r.ptr);
		}

		bool written_color(const std::string& value, document_container* container, web_color& out)
		{
			css_token_vector tokens = normalize(value, f_componentize);
			const css_token* tok = nullptr;

			for(const auto& t : tokens)
			{
				if(t.type == WHITESPACE) continue;
				if(tok) return false;

				tok = &t;
			}

			return tok && parse_color(*tok, out, container) && !out.is_current_color;
		}

		const char* initial_text(const std::string& name)
		{
			static const std::map<std::string, const char*> values = {{"word-spacing", "0px"},
			                                                          {"letter-spacing", "0px"},
			                                                          {"text-indent", "0px"},
			                                                          {"order", "0"},
			                                                          {"border-image-width", "1"},
			                                                          {"border-image-outset", "0"},
			                                                          {"border-image-slice", "100%"},
			                                                          {"font-size", "16px"},
			                                                          {"tab-size", "8"},
			                                                          {"border-top-width", "3px"},
			                                                          {"border-right-width", "3px"},
			                                                          {"border-bottom-width", "3px"},
			                                                          {"border-left-width", "3px"},
			                                                          {"outline-width", "3px"},
			                                                          {"outline-offset", "0px"},
			                                                          {"column-rule-width", "3px"},
			                                                          {"background-position", "0% 0%"},
			                                                          {"background-position-x", "0%"},
			                                                          {"background-position-y", "0%"},
			                                                          {"transform-origin", "50% 50%"},
			                                                          {"perspective-origin", "50% 50%"},
			                                                          {"stroke-dashoffset", "0px"},
			                                                          {"stroke-width", "1px"},
			                                                          {"fill-opacity", "1"},
			                                                          {"stroke-opacity", "1"},
			                                                          {"flood-opacity", "1"},
			                                                          {"stop-opacity", "1"},
			                                                          {"font-weight", "400"},
			                                                          {"font-stretch", "100%"},
			                                                          {"border-top-left-radius", "0px"},
			                                                          {"border-top-right-radius", "0px"},
			                                                          {"border-bottom-right-radius", "0px"},
			                                                          {"border-bottom-left-radius", "0px"},
			                                                          {"border-radius", "0px"},
			                                                          {"shape-margin", "0px"},
			                                                          {"text-underline-offset", "auto"},
			                                                          {"vertical-align", "baseline"},
			                                                          {"z-index", "auto"},
			                                                          {"column-count", "auto"},
			                                                          {"column-width", "auto"},
			                                                          {"perspective", "none"},
			                                                          {"line-height", "normal"},
			                                                          {"background-size", "auto"},
			                                                          {"text-shadow", "none"},
			                                                          {"filter", "none"},
			                                                          {"backdrop-filter", "none"},
			                                                          {"clip-path", "none"},
			                                                          {"r", "0px"},
			                                                          {"cx", "0px"},
			                                                          {"cy", "0px"},
			                                                          {"x", "0px"},
			                                                          {"y", "0px"},
			                                                          {"rx", "auto"},
			                                                          {"ry", "auto"}};

			auto it = values.find(name);
			return it == values.end() ? nullptr : it->second;
		}

		bool inherited_property(const std::string& name)
		{
			static const char* names[] = {"word-spacing",
			                              "letter-spacing",
			                              "text-indent",
			                              "font-size",
			                              "line-height",
			                              "tab-size",
			                              "font-weight",
			                              "font-stretch",
			                              "text-shadow",
			                              "fill-opacity",
			                              "stroke-opacity",
			                              "stroke-width",
			                              "stroke-dashoffset",
			                              "fill",
			                              "stroke",
			                              "orphans",
			                              "widows",
			                              "text-underline-offset",
			                              "font-variation-settings",
			                              "text-emphasis-color",
			                              "caret-color",
			                              "-webkit-text-stroke-color",
			                              "-webkit-text-fill-color",
			                              "font-size-adjust",
			                              "quotes",
			                              "text-align"};

			for(const char* n : names)
			{
				if(name == n) return true;
			}

			return false;
		}

		std::string underlying_text(const html_tag* el, string_id name);

		// v as written for name on el; empty if unknown here
		std::string value_text(const html_tag* el, string_id name, const property_value* v)
		{
			if(!v) return "";

			if(v->is<invalid>() || v->is<inherit>() || v->is<unset>() || v->is<initial>())
			{
				const std::string& n = _s(name);
				if(!v->is<initial>() && (v->is<inherit>() || inherited_property(n)))
				{
					for(auto p = el->parent(); p; p = p->parent())
					{
						auto tag = p->as_html_tag();
						if(!tag) continue;

						const property_value* pv = tag->underlying_property(name);
						if(pv && !pv->is<invalid>() && !pv->is<inherit>() && !pv->is<unset>()) return underlying_text(&*tag, name);
					}
				}

				const char* init = initial_text(n);
				return init ? init : "";
			}

			auto length = [](const css_length& l) -> std::string
			{
				if(l.is_predefined()) return "";
				if(l.calc()) return "calc" + l.calc()->to_string();
				return number_text(l.val()) +
				       (l.units() == css_units_none ? std::string() : std::string(css_values(css_units_strings).value_by_index(l.units())));
			};

			if(v->is<css_length>()) return length(v->get<css_length>());
			if(v->is<float>()) return number_text(v->get<float>());
			if(v->is<length_vector>())
			{
				std::string out;
				for(const auto& l : v->get<length_vector>())
				{
					std::string s = length(l);
					if(s.empty()) return "";

					out += (out.empty() ? "" : " ") + s;
				}

				return out;
			}

			if(v->is<web_color>())
			{
				const web_color& c = v->get<web_color>();
				if(c.is_current_color) return "";

				return "rgba(" + std::to_string(c.red) + ", " + std::to_string(c.green) + ", " + std::to_string(c.blue) + ", " +
				       number_text(c.alpha / 255.0) + ")";
			}

			// the declaration lost its spaces: "1 2 3 4" was "1234"
			if(v->is<css_token_vector>()) return trim(get_repr(v->get<css_token_vector>(), 0, -1, true));

			const std::string& n = _s(name);
			if(v->is<int>() && (n == "order" || n == "column-count" || n == "orphans" || n == "widows"))
				return std::to_string(v->get<int>());

			return "";
		}

		// rgb()/rgba() normalized so they interpolate number by number
		std::string canonical_rgb(const std::string& s)
		{
			std::vector<written_number> nums;
			std::string sk = scan_numbers(s, nums);

			std::erase(sk, ' ');
			for(auto& c : sk)
				c = (char) tolower((unsigned char) c);

			const bool rgb3 = sk == "rgb(,,)" || sk == "rgba(,,)";
			const bool rgb4 = sk == "rgb(,,,)" || sk == "rgba(,,,)";
			if(!rgb3 && !rgb4) return s;

			for(int i = 0; i < 3; i++)
			{
				if(!nums[i].unit.empty()) return s;
			}

			double alpha = rgb4 ? nums[3].value / (nums[3].unit == "%" ? 100.0 : 1.0) : 1.0;
			return "rgba(" + number_text(nums[0].value) + ", " + number_text(nums[1].value) + ", " + number_text(nums[2].value) + ", " +
			       number_text(alpha) + ")";
		}

		// numbers in the same places interpolate, colors mix, the rest flips at the midpoint
		std::string mix_written(const std::string& name, const std::string& a0, const std::string& b0, double t,
		                        document_container* container)
		{
			if(a0 == b0) return a0;

			const std::string a = canonical_rgb(a0);
			const std::string b = canonical_rgb(b0);

			std::vector<written_number> na;
			std::vector<written_number> nb;
			const std::string sa = scan_numbers(a, na);
			const std::string sb = scan_numbers(b, nb);

			if(sa != sb || na.size() != nb.size() || na.empty())
			{
				web_color ca;
				web_color cb;
				if(written_color(a, container, ca) && written_color(b, container, cb))
				{
					auto ch = [&](int x, int y)
					{
						return number_text(std::max(0.0, std::min(255.0, std::round(lerp(x, y, t)))));
					};

					return "rgba(" + ch(ca.red, cb.red) + ", " + ch(ca.green, cb.green) + ", " + ch(ca.blue, cb.blue) + ", " +
					       number_text(std::max(0.0, std::min(1.0, lerp(ca.alpha / 255.0, cb.alpha / 255.0, t)))) + ")";
				}

				return t < 0.5 ? a0 : b0;
			}

			static const char* non_negative[] = {"font-size",         "line-height",         "outline-width",       "column-width",
			                                     "column-rule-width", "stroke-width",        "perspective",         "background-size",
			                                     "tab-size",          "border-image-outset", "border-image-width",  "border-width",
			                                     "border-top-width",  "border-right-width",  "border-bottom-width", "border-left-width",
			                                     "flex-grow",         "flex-shrink"};
			bool positive = name.contains("radius");
			for(const char* n : non_negative)
				positive = positive || name == n;

			const bool integer = name == "z-index" || name == "order" || name == "column-count" || name == "orphans" || name == "widows";
			const bool rgb = sa.starts_with("rgb(") || sa.starts_with("rgba(");

			std::string out;
			size_t n = 0;
			for(char c : sa)
			{
				if(c != '\x01')
				{
					out += c;
					continue;
				}

				const written_number& x = na[n];
				const written_number& y = nb[n];
				std::string unit = x.unit == y.unit                 ? x.unit
				                   : x.unit.empty() && x.value == 0 ? y.unit
				                   : y.unit.empty() && y.value == 0 ? x.unit
				                                                    : "";

				if(x.unit != y.unit && unit.empty())
				{
					// different units mix in calc(); a number and a dimension don't
					if(x.unit.empty() || y.unit.empty()) return t < 0.5 ? a0 : b0;

					out += "calc(" + number_text(x.value * (1 - t)) + x.unit + " + " + number_text(y.value * t) + y.unit + ")";
					n++;
					continue;
				}

				double v = lerp(x.value, y.value, t);
				if(positive) v = std::max(0.0, v);
				if(integer) v = std::round(v);
				if(rgb && n < 3 && unit.empty()) v = std::max(0.0, std::min(255.0, std::round(v)));
				if(rgb && n == 3 && unit.empty()) v = std::max(0.0, std::min(1.0, v));

				out += number_text(v) + unit;
				n++;
			}

			return out;
		}

		// "a b" -> "a b a b": the four sides of a box value; other text as it is
		std::string four_sides(const std::string& text)
		{
			std::vector<std::string> items;
			int depth = 0;
			std::string cur;

			for(char c : text)
			{
				if(c == '(')
					depth++;
				else if(c == ')')
					depth--;

				if(c == ' ' && depth == 0)
				{
					if(!cur.empty()) items.push_back(cur);
					cur.clear();
				}
				else
					cur += c;
			}

			if(!cur.empty()) items.push_back(cur);

			if(items.empty() || items.size() > 3) return text;

			if(items.size() == 1) items.push_back(items[0]);
			if(items.size() == 2) items.push_back(items[0]);
			items.push_back(items[1]);

			return items[0] + " " + items[1] + " " + items[2] + " " + items[3];
		}

		// The value added to the underlying one, number by number where both have the same form; the value alone where
		// they don't, or for a color
		std::string add_written(const std::string& value, const std::string& underlying)
		{
			std::vector<written_number> na;
			std::vector<written_number> nb;
			const std::string sa = scan_numbers(value, na);
			const std::string sb = scan_numbers(underlying, nb);
			if(sa != sb || na.size() != nb.size() || na.empty() || sa.starts_with("rgb") || sa.contains('#')) return value;

			std::string out;
			size_t n = 0;
			for(char c : sa)
			{
				if(c != '\x01')
				{
					out += c;
					continue;
				}

				const written_number& x = na[n];
				const written_number& y = nb[n];
				if(x.unit != y.unit && !(x.value == 0 && x.unit.empty()) && !(y.value == 0 && y.unit.empty())) return value;

				out += number_text(x.value + y.value) + (x.unit.empty() ? y.unit : x.unit);
				n++;
			}

			return out;
		}

		// not_animatable() || animated_as_value() per name, ~40 string compares: snapshot_written asks it for every
		// declared property of every element with a transition at each restyle (Leaflet's tiles and markers, ~440 of
		// them restyled per zoom step). string_ids are dense indexes.
		bool not_written(string_id name)
		{
			thread_local std::vector<uint8_t> known; // 0: not asked yet, 1: written, 2: not
			const size_t i = static_cast<size_t>(name);

			if(i >= known.size()) known.resize(i + 256, 0);

			if(!known[i])
			{
				const std::string& n = _s(name);
				known[i] = not_animatable(n) || animated_as_value(n) ? 2 : 1;
			}

			return known[i] == 2;
		}

		// the value without the animation; empty if unknown here
		std::string underlying_text(const html_tag* el, string_id name)
		{
			return value_text(el, name, el->underlying_property(name));
		}

		bool transition_covers(const std::string& p, const std::string& name)
		{
			if(p == "all" || p == name) return true;
			if(name.size() > p.size() && name[p.size()] == '-' && name.compare(0, p.size(), p) == 0) return true;
			if(p == "border-radius") return name.contains("radius");
			if(p == "border-width")
				return name.starts_with("border-") && name.size() > 6 && name.compare(name.size() - 6, 6, "-width") == 0;
			if(p == "border") return name.starts_with("border-") && !name.contains("radius") && !name.contains("image");
			if(p == "columns") return name == "column-width" || name == "column-count";

			return false;
		}

		// the names of transition-property's that go the written way, asked once per name
		class covered_names
		{
				const std::string& m_property;
				std::vector<uint8_t>& m_known; // 0: not asked yet, 1: covered, 2: not

				static std::vector<uint8_t>& known_of(const std::string& property)
				{
					thread_local std::unordered_map<std::string, std::vector<uint8_t>> cache;
					if(cache.size() >= 32 && !cache.contains(property)) cache.clear();
					return cache[property];
				}

			public:
				explicit covered_names(const std::string& property) : m_property(property), m_known(known_of(property)) {}

				bool contains(string_id name)
				{
					const size_t i = static_cast<size_t>(name);
					if(i >= m_known.size()) m_known.resize(i + 256, 0);
					if(!m_known[i]) m_known[i] = !not_written(name) && transition_covers(m_property, _s(name)) ? 1 : 2;
					return m_known[i] == 1;
				}
		};
	} // namespace

	bool element_animations::starts_nothing(const html_tag* el, const css_properties& old_css, const props_map* written)
	{
		const css_properties& css = el->css();
		if(css.get_display() == display_none) return true;

		t_size_keywords = css.extra().interpolate_size == 1;

		uint64_t covered = 0;
		for(const auto& def : css.get_transitions())
			covered |= transition_mask(def.property);

		anim_value was;
		anim_value is;
		for(int p = 0; p < ap_count; p++)
		{
			if(!(covered >> p & 1)) continue;

			get_value(old_css, p, was);
			get_value(css, p, is);
			if(!values_equal(p, was, is)) return false;
		}

		if(!written || written == el->m_style.shared_props().get()) return true;

		for(const auto& def : css.get_transitions())
		{
			covered_names names(def.property);

			for(const auto& [name, value] : *written)
			{
				if(!names.contains(name)) continue;

				const property_value* now = el->underlying_property(name);
				if(!now || !same_declared(value, *now)) return false;
			}

			for(const auto& [name, value] : el->m_style.properties())
			{
				if(names.contains(name) && written->find(name) == written->end()) return false;
			}
		}

		return true;
	}

	void element_animations::written_transitions_changed(html_tag* el, const props_map* old, double now)
	{
		// the declarations it had: nothing to start, and nothing runs
		if(m_written_transitions.empty() && old && old == el->m_style.shared_props().get()) return;

		const auto& defs = el->css().get_transitions();
		auto doc = el->get_document();

		// the names declared before or now that a transition covers, and the running ones
		std::vector<string_id> names;
		for(const auto& d : defs)
		{
			covered_names covered(d.property);

			for(const auto& [name, v] : el->m_style.properties())
			{
				if(covered.contains(name)) names.push_back(name);
			}

			if(!old) continue;

			for(const auto& [name, v] : *old)
			{
				if(covered.contains(name)) names.push_back(name);
			}
		}

		for(const auto& tr : m_written_transitions)
			names.push_back(tr.name);

		std::sort(names.begin(), names.end());
		names.erase(std::unique(names.begin(), names.end()), names.end());

		for(string_id name : names)
		{
			const std::string& n = _s(name);
			const css_transition* def = nullptr;
			for(const auto& d : defs)
			{
				if(transition_covers(d.property, n)) def = &d;
			}

			auto running = std::find_if(m_written_transitions.begin(), m_written_transitions.end(),
			                            [&](const written_transition& tr) { return tr.name == name; });

			// no transition starts or stops: the texts below are most of the cost
			if(!def && running == m_written_transitions.end()) continue;

			if(old && running == m_written_transitions.end())
			{
				auto o = old->find(name);
				const property_value* value = o != old->end() ? el->underlying_property(name) : nullptr;
				if(value && same_declared(o->second, *value)) continue;
			}

			std::string to = underlying_text(el, name);
			std::string from;
			if(old)
			{
				auto o = old->find(name);
				// an animated value: the one under it is only known as it is now
				if(o != old->end() && o->second.m_cascade != cascade_animation) from = value_text(el, name, &o->second);
			}

			if(from.empty()) from = to;

			// still running to the same value; one no transition covers any more stops (transition: none)
			if(running != m_written_transitions.end() && running->to == to && def) continue;

			if(from == to || from.empty() || to.empty() || !def || def->duration + std::max(0.0, def->delay) <= 0)
			{
				if(running != m_written_transitions.end() && (!def || from != to)) m_written_transitions.erase(running);
				continue;
			}

			// Start from the value shown now.
			if(running != m_written_transitions.end())
			{
				double t = std::isnan(running->start) ? 0 : now - running->start - running->delay;
				double p = running->duration > 0 ? std::max(0.0, std::min(1.0, t / running->duration)) : 1;
				from = mix_written(n, running->from, running->to, running->easing.apply(p), doc ? doc->container() : nullptr);
			}

			if(!def->allow_discrete && mix_written(n, from, to, 0.25, doc ? doc->container() : nullptr) == from &&
			   mix_written(n, from, to, 0.75, doc ? doc->container() : nullptr) == to)
			{
				if(running != m_written_transitions.end()) m_written_transitions.erase(running);
				continue;
			}

			written_transition tr;
			tr.name = name;
			tr.from = from;
			tr.to = to;
			tr.duration = def->duration;
			tr.delay = def->delay;
			tr.easing = def->easing;
			tr.start = now;

			if(running != m_written_transitions.end())
				*running = tr;
			else
				m_written_transitions.push_back(tr);
		}
	}

	void element_animations::written_animations(html_tag* el, double now, document_container* container,
	                                            std::map<string_id, std::string>& props) const
	{
		std::map<string_id, std::string> underlying;
		auto under = [&](string_id name) -> const std::string&
		{
			auto it = underlying.find(name);
			if(it == underlying.end()) it = underlying.emplace(name, underlying_text(el, name)).first;
			return it->second;
		};

		auto resolve = [&](string_id name, const std::string& value) -> std::string
		{
			const bool unset = equal_i(value, "unset");
			if(equal_i(value, "initial") || (unset && !inherited_property(_s(name))))
			{
				const char* init = initial_text(_s(name));
				return init ? init : value;
			}

			if(!equal_i(value, "inherit") && !unset) return value;

			for(auto p = el->parent(); p; p = p->parent())
			{
				auto tag = p->as_html_tag();
				if(!tag) continue;

				std::string s = underlying_text(&*tag, name);
				if(!s.empty()) return s;
			}

			return value;
		};

		for(const auto& anim : m_animations)
		{
			if(anim.written_tracks.empty()) continue;

			double progress;
			if(!animation_progress(anim, now, progress)) continue;

			for(const auto& [name, keyframes] : anim.written_tracks)
			{
				if(keyframes.empty()) continue;

				std::vector<written_point> track;
				if(keyframes.front().offset > 0) track.push_back({0, under(name), anim.def.easing});
				track.insert(track.end(), keyframes.begin(), keyframes.end());
				if(track.back().offset < 1) track.push_back({1, under(name), anim.def.easing});
				if(track.size() < 2) track.push_back(track.back());

				size_t i = 0;
				while(i + 2 < track.size() && track[i + 1].offset <= progress)
					i++;

				const written_point& k1 = track[i];
				const written_point& k2 = track[i + 1];
				double span = k2.offset - k1.offset;
				double t = k1.easing.apply(span > 0 ? (progress - k1.offset) / span : 1);

				std::string value;
				std::string v1 = resolve(name, k1.value);
				std::string v2 = resolve(name, k2.value);

				// a box of one to three values is written out to four, so that sides add and mix with sides
				const bool box = name == _border_image_width_ || name == _border_image_outset_;
				if(box)
				{
					v1 = four_sides(v1);
					v2 = four_sides(v2);
				}

				if(k1.composite) v1 = add_written(v1, box ? four_sides(under(name)) : under(name));
				if(k2.composite) v2 = add_written(v2, box ? four_sides(under(name)) : under(name));

				if(v1.empty() || v2.empty())
					value = t < 0.5 ? v1 : v2;
				else
					value = mix_written(_s(name), v1, v2, t, container);

				if(!value.empty()) props[name] = value;
			}
		}
	}

	void element_animations::run_written_transitions(html_tag* el, double now, document_container* container,
	                                                 std::map<string_id, std::string>& props)
	{
		for(auto& tr : m_written_transitions)
		{
			double t = std::isnan(tr.start) ? 0 : now - tr.start - tr.delay;

			if(!tr.run_sent && !std::isnan(tr.start))
			{
				tr.run_sent = true;
				add_animation_event(el, "transitionrun", _s(tr.name), 0);
			}

			if(!tr.start_sent && !std::isnan(tr.start) && t >= 0)
			{
				tr.start_sent = true;
				add_animation_event(el, "transitionstart", _s(tr.name), 0);
			}

			if(t >= tr.duration && !std::isnan(tr.start))
			{
				tr.finished = true;
				add_animation_event(el, "transitionend", _s(tr.name), tr.duration);
				continue;
			}

			const double p = t <= 0 || tr.duration <= 0 ? 0 : t / tr.duration;
			props[tr.name] = mix_written(_s(tr.name), tr.from, tr.to, tr.easing.apply(p), container);
		}

		std::erase_if(m_written_transitions, [](const written_transition& tr) { return tr.finished; });
	}

	void element_animations::apply_written(html_tag* el, double now)
	{
		std::map<string_id, std::string> props;

		auto doc = el->get_document();
		document_container* container = doc ? doc->container() : nullptr;

		written_animations(el, now, container, props);

		// Transitions apply over animations.
		run_written_transitions(el, now, container, props);

		if(props != el->animated_props().get())
		{
			for(const auto& [name, value] : el->animated_props())
			{
				if(!props.contains(name)) m_props_removed = true;
			}

			el->animated_props_w() = std::move(props);
			m_props_changed = true;
		}
	}
} // namespace yurba::html
