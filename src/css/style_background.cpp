#include "style.h"
#include "css_parser.h"
#include "gradient.h"
#include "html.h"
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	int parse_mask_composite(const std::string& ident)
	{
		std::string v = lowcase(ident);
		if(auto op = css_values(mask_composite_strings).value_index(v)) return *op;

		auto legacy = css_values(mask_composite_legacy_strings).value_index(v);
		if(!legacy) return -1;

		const int op = v == "source-out"  ? mask_composite_subtract
		               : v == "source-in" ? mask_composite_intersect
		               : v == "xor"       ? mask_composite_exclude
		                                  : mask_composite_add;

		return op | (*legacy + 1) << 4;
	}

	void style::parse_background(const css_token_vector& tokens, const std::string& baseurl, bool important, document_container* container,
	                             bool mask)
	{
		auto layers = parse_comma_separated_list(tokens);
		if(std::ranges::any_of(layers, [](const css_token_vector& layer) { return layer.empty(); })) return;

		int_vector composites;
		int_vector modes;
		if(mask)
		{
			// the engine masks by alpha whatever the <masking-mode>
			for(auto& layer : layers)
			{
				std::optional<int> op;
				std::optional<int> mode;

				for(const auto& tok : layer)
				{
					const std::string word = tok.ident();
					if(auto m = css_values(mask_mode_strings).value_index(word))
					{
						if(mode) return;
						mode = *m;
					}
					else if(auto c = css_values(mask_composite_strings).value_index(word))
					{
						if(op) return;
						op = *c;
					}
				}

				composites.push_back(op.value_or(mask_composite_add));
				modes.push_back(mode.value_or(0));

				std::erase_if(
					layer, [](const css_token& tok)
					{ return css_values(mask_mode_strings).has(tok.ident()) || css_values(mask_composite_strings).has(tok.ident()); });
			}
		}

		if(layers.empty())
		{
			return;
		}

		web_color color;
		std::vector<image> images;
		length_vector x_positions;
		length_vector y_positions;
		size_vector sizes;
		int_vector repeats;
		int_vector attachments;
		int_vector origins;
		int_vector clips;

		for(size_t i = 0; i < layers.size(); i++)
		{
			background bg;
			if(!parse_bg_layer(layers[i], container, bg, !mask && i == layers.size() - 1, mask))
			{
				return;
			}

			color = bg.m_color;
			images.push_back(bg.m_image[0]);
			x_positions.push_back(bg.m_position_x[0]);
			y_positions.push_back(bg.m_position_y[0]);
			sizes.push_back(bg.m_size[0]);
			repeats.push_back(bg.m_repeat[0]);
			attachments.push_back(bg.m_attachment[0]);
			origins.push_back(bg.m_origin[0]);
			clips.push_back(bg.m_clip[0]);
		}

		if(mask)
		{
			add_parsed_property(_mask_image_, property_value(images, important));
			add_parsed_property(_mask_image_baseurl_, property_value(baseurl, important));
			add_parsed_property(_mask_position_x_, property_value(x_positions, important));
			add_parsed_property(_mask_position_y_, property_value(y_positions, important));
			add_parsed_property(_mask_size_, property_value(sizes, important));
			add_parsed_property(_mask_repeat_, property_value(repeats, important));
			add_parsed_property(_mask_origin_, property_value(origins, important));
			add_parsed_property(_mask_clip_, property_value(clips, important));
			add_parsed_property(_mask_composite_, property_value(composites, important));
			add_parsed_property(_mask_mode_, property_value(modes, important));
			return;
		}

		add_parsed_property(_background_color_, property_value(color, important));
		add_parsed_property(_background_image_, property_value(images, important));
		add_parsed_property(_background_image_baseurl_, property_value(baseurl, important));
		add_parsed_property(_background_position_x_, property_value(x_positions, important));
		add_parsed_property(_background_position_y_, property_value(y_positions, important));
		add_parsed_property(_background_size_, property_value(sizes, important));
		add_parsed_property(_background_repeat_, property_value(repeats, important));
		add_parsed_property(_background_attachment_, property_value(attachments, important));
		add_parsed_property(_background_origin_, property_value(origins, important));
		add_parsed_property(_background_clip_, property_value(clips, important));
	}

	bool style::parse_bg_layer(const css_token_vector& tokens, document_container* container, background& bg, bool final_layer, bool mask)
	{
		const css_values boxes = mask ? css_values(mask_box_strings) : css_values(background_box_strings);

		bg.m_color = web_color::transparent;
		bg.m_image = {image()};
		bg.m_position_x = {css_length(0, css_units_percentage)};
		bg.m_position_y = {css_length(0, css_units_percentage)};
		bg.m_size = {css_size(css_length::predef_value(background_size_auto), css_length::predef_value(background_size_auto))};
		bg.m_repeat = {background_repeat_repeat};
		bg.m_attachment = {background_attachment_scroll};
		bg.m_origin = {mask ? background_box_border : background_box_padding};
		bg.m_clip = {background_box_border};

		bool color_found = false;
		bool image_found = false;
		bool position_found = false;
		bool repeat_found = false;
		bool attachment_found = false;
		bool origin_found = false;
		bool clip_found = false;

		for(int i = 0; i < static_cast<int>(tokens.size()); i++)
		{
			if(!color_found && final_layer && parse_color(tokens[i], bg.m_color, container))
			{
				color_found = true;
			}
			else if(!image_found && parse_bg_image(tokens[i], bg.m_image[0], container))
			{
				image_found = true;
			}
			else if(!position_found && parse_bg_position_size(tokens, i, bg.m_position_x[0], bg.m_position_y[0], bg.m_size[0]))
			{
				position_found = true;
				i--;
			}
			else if(!repeat_found && parse_repeat_style(tokens, i, bg.m_repeat[0]))
			{
				repeat_found = true;
				i--;
			}
			else if(!attachment_found && parse_keyword(tokens[i], bg.m_attachment[0], background_attachment_strings))
			{
				attachment_found = true;
			}
			// one <visual-box> sets both origin and clip; with two, the second is the clip. text and no-clip are only
			// clips.
			else if(!clip_found && tokens[i].ident() == (mask ? "no-clip" : "text"))
			{
				clip_found = true;
				bg.m_clip[0] = mask ? (int) mask_box_no_clip : (int) background_box_text;
			}
			else if(!origin_found && tokens[i].ident() != "text" && parse_keyword(tokens[i], bg.m_origin[0], boxes))
			{
				origin_found = true;
				if(!clip_found) bg.m_clip[0] = bg.m_origin[0];
			}
			else if(!clip_found && tokens[i].ident() != "text" && parse_keyword(tokens[i], bg.m_clip[0], boxes))
			{
				clip_found = true;
			}
			else
			{
				return false;
			}
		}

		return true;
	}

	bool parse_bg_position_size(const css_token_vector& tokens, int& index, css_length& x, css_length& y, css_size& size)
	{
		if(!parse_bg_position(tokens, index, x, y, true))
		{
			return false;
		}

		if(at(tokens, index).ch != '/')
		{
			return true;
		}

		if(!parse_bg_size(tokens, ++index, size))
		{
			index--; // back to the '/'
			return false;
		}

		return true;
	}

	bool parse_bg_size(const css_token_vector& tokens, int& index, css_size& size)
	{
		css_length a;
		css_length b;

		if(!a.from_token(at(tokens, index), f_length_percentage | f_positive, background_size_strings))
		{
			return false;
		}

		if(a.is_predefined() && a.predef() != background_size_auto)
		{
			size.width = size.height = a;
			index++;
			return true;
		}

		constexpr auto auto_val = split_css_values<1>("auto");
		if(b.from_token(at(tokens, index + 1), f_length_percentage | f_positive, auto_val))
		{
			index += 2;
		}
		else
		{
			b.predef(background_size_auto);
			index++;
		}

		size.width = a;
		size.height = b;
		return true;
	}

	bool is_one_of_predef(const css_length& x, int idx1, int idx2)
	{
		return x.is_predefined() && is_one_of(x.predef(), idx1, idx2);
	}

	static bool length_from_far_edge(const css_token& offset, css_length& out)
	{
		// A zero needs no calc(): "right 0" has no unit, and calc(100% - (0)) mixes a percentage with a number, which
		// is invalid and dropped the whole declaration.
		css_length plain;
		if(plain.from_token(offset, f_length_percentage) && !plain.is_predefined() && !plain.calc() && plain.val() == 0)
		{
			out.set_value(100, css_units_percentage);
			return true;
		}

		css_token_vector t = normalize("calc(100% - (" + offset.get_repr(true) + "))", f_componentize | f_remove_whitespace);
		return t.size() == 1 && out.from_token(t[0], f_length_percentage);
	}

	// 3- and 4-value <position>, like right 8px center
	static bool parse_edge_position(const css_token_vector& tokens, int& index, css_length& x, css_length& y)
	{
		struct group
		{
				std::string kw;
				const css_token* off = nullptr;
		} g[2];

		int i = index;
		int count = 0;
		for(auto& gr : g)
		{
			std::string kw = at(tokens, i).ident();
			if(!is_one_of(kw, "left", "right", "top", "bottom", "center")) return false;

			gr.kw = kw;
			i++;
			count++;

			css_length probe;
			if(kw != "center" && at(tokens, i).type != IDENT && probe.from_token(at(tokens, i), f_length_percentage))
			{
				gr.off = &tokens[i];
				i++;
				count++;
			}
		}

		if(count < 3) return false;

		auto horizontal = [](const std::string& k)
		{
			return k == "left" || k == "right";
		};

		auto vertical = [](const std::string& k)
		{
			return k == "top" || k == "bottom";
		};

		int h = horizontal(g[0].kw) || vertical(g[1].kw) ? 0 : horizontal(g[1].kw) || vertical(g[0].kw) ? 1 : -1;
		if(h < 0) return false;

		const group& gh = g[h];
		const group& gv = g[1 - h];
		if(!(horizontal(gh.kw) || gh.kw == "center") || !(vertical(gv.kw) || gv.kw == "center")) return false;

		auto resolve = [](const group& gr, bool far, css_length& out)
		{
			if(gr.kw == "center")
			{
				out.set_value(50, css_units_percentage);
				return true;
			}
			if(!gr.off)
			{
				out.set_value(far ? 100.0f : 0.0f, css_units_percentage);
				return true;
			}

			return far ? length_from_far_edge(*gr.off, out) : out.from_token(*gr.off, f_length_percentage);
		};

		css_length rx;
		css_length ry;
		if(!resolve(gh, gh.kw == "right", rx) || !resolve(gv, gv.kw == "bottom", ry)) return false;

		x = rx;
		y = ry;
		index = i;
		return true;
	}

	bool parse_position_axis(const css_token_vector& tokens, bool x_axis, css_length& out)
	{
		const char* near_kw = x_axis ? "left" : "top";
		const char* far_kw = x_axis ? "right" : "bottom";
		std::string kw = at(tokens, 0).ident();
		if(kw == (x_axis ? "x-start" : "y-start")) kw = near_kw;
		if(kw == (x_axis ? "x-end" : "y-end")) kw = far_kw;

		if(tokens.size() == 1)
		{
			if(kw == "center")
				out.set_value(50, css_units_percentage);
			else if(kw == near_kw)
				out.set_value(0, css_units_percentage);
			else if(kw == far_kw)
				out.set_value(100, css_units_percentage);
			else
				return out.from_token(tokens[0], f_length_percentage);

			return true;
		}

		if(tokens.size() != 2 || tokens[1].type == IDENT) return false;
		if(kw == near_kw) return out.from_token(tokens[1], f_length_percentage);
		if(kw == far_kw) return length_from_far_edge(tokens[1], out);

		return false;
	}

	// repeat-x | repeat-y | [ repeat | space | round | no-repeat ]{1,2} from tokens[index] on; index goes past it
	bool parse_repeat_style(const css_token_vector& tokens, int& index, int& out)
	{
		if(parse_keyword(at(tokens, index), out, background_repeat_strings) &&
		   is_one_of(out, background_repeat_repeat_x, background_repeat_repeat_y))
		{
			index++;
			return true;
		}

		const css_values pair(background_repeat_pair_strings);
		auto x = pair.value_index(at(tokens, index).ident());
		if(!x) return false;

		auto y = pair.value_index(at(tokens, index + 1).ident());
		index += y ? 2 : 1;
		if(!y) y = x;

		const bool none_x = *x == 3;
		const bool none_y = *y == 3;
		out = none_x ? (none_y ? background_repeat_no_repeat : background_repeat_repeat_y)
		             : (none_y ? background_repeat_repeat_x : background_repeat_repeat);

		// space and round are drawn as repeat
		if(is_one_of(*x, 1, 2) || is_one_of(*y, 1, 2)) out |= (*x + 1) << 4 | (*y + 1) << 8;

		return true;
	}

	bool parse_bg_position(const css_token_vector& tokens, int& index, css_length& x, css_length& y, bool convert_keywords_to_percents)
	{
		enum
		{
			left = background_position_left,
			right = background_position_right,
			top = background_position_top,
			bottom = background_position_bottom,
			center = background_position_center
		};

		if(parse_edge_position(tokens, index, x, y))
		{
			return true;
		}

		css_length a;
		css_length b;

		if(!a.from_token(at(tokens, index), f_length_percentage, background_position_strings))
		{
			return false;
		}

		if(!b.from_token(at(tokens, index + 1), f_length_percentage, background_position_strings))
		{
			b.predef(center);

			if(is_one_of_predef(a, top, bottom))
			{
				std::swap(a, b);
			}

			index++;
		}
		else
		{
			// a pair of keywords can be reordered, a keyword with a length can't
			if((is_one_of_predef(a, top, bottom) && b.is_predefined()) || (a.is_predefined() && is_one_of_predef(b, left, right)))
			{
				std::swap(a, b);
			}

			if(is_one_of_predef(a, top, bottom) || is_one_of_predef(b, left, right))
			{
				return false;
			}

			index += 2;
		}

		if(convert_keywords_to_percents)
		{
			if(a.is_predefined())
			{
				a.set_value(background_position_percentages[a.predef()], css_units_percentage);
			}
			if(b.is_predefined())
			{
				b.set_value(background_position_percentages[b.predef()], css_units_percentage);
			}
		}

		x = a;
		y = b;
		return true;
	}

	void style::parse_background_image(const css_token_vector& tokens, const std::string& baseurl, bool important,
	                                   document_container* container, bool mask)
	{
		auto layers = parse_comma_separated_list(tokens);
		if(layers.empty())
		{
			return;
		}

		std::vector<image> images;

		for(const auto& layer : layers)
		{
			image image;

			if(layer.size() != 1)
			{
				return;
			}
			if(!parse_bg_image(layer[0], image, container))
			{
				return;
			}

			images.push_back(image);
		}

		add_parsed_property(mask ? _mask_image_ : _background_image_, property_value(images, important));
		add_parsed_property(mask ? _mask_image_baseurl_ : _background_image_baseurl_, property_value(baseurl, important));
	}

	bool parse_bg_image(const css_token& tok, image& bg_image, document_container* container)
	{
		if(tok.ident() == "none")
		{
			bg_image.type = image::type_none;
			return true;
		}

		std::string url;
		if(parse_url(tok, url))
		{
			bg_image.type = image::type_url;
			bg_image.url = url;
			return true;
		}

		if(parse_gradient(tok, bg_image.m_gradient, container))
		{
			bg_image.type = image::type_gradient;
			bg_image.source = std::make_shared<const std::string>(tok.get_repr(true));
			return true;
		}

		// image-set(): the same picture at several densities, of which the one for this screen is taken: the
		// least dense that is dense enough, or the densest there is. A candidate in a format the page names with
		// type() and this engine cannot decode is passed over.
		if(tok.type == CV_FUNCTION && is_one_of(lowcase(tok.name()), "image-set", "-webkit-image-set"))
		{
			float want = 1;
			if(container)
			{
				media_features screen;
				container->get_media_features(screen);
				if(screen.resolution > 0_px) want = static_cast<float>(screen.resolution) / 96;
			}

			image best;
			float best_density = 0;
			bool found = false;

			for(const auto& item : parse_comma_separated_list(tok.value))
			{
				if(item.empty()) return false;

				float density = 1;
				bool readable = true;

				for(size_t i = 1; i < item.size(); i++)
				{
					const css_token& t = item[i];
					if(t.type == DIMENSION)
					{
						const std::string unit = lowcase(t.unit());
						if(unit == "x" || unit == "dppx")
							density = t.n.number;
						else if(unit == "dpi")
							density = t.n.number / 96;
						else if(unit == "dpcm")
							density = t.n.number * 2.54f / 96;
						else
							return false;
					}
					else if(t.type == CV_FUNCTION && lowcase(t.name()) == "type" && t.value.size() == 1 && t.value[0].type == STRING)
					{
						readable = is_one_of(lowcase(trim(t.value[0].str())), "image/png", "image/jpeg", "image/gif", "image/webp",
						                     "image/svg+xml", "image/bmp", "image/x-icon");
					}
					else
					{
						return false;
					}
				}

				image candidate;
				if(item[0].type == STRING)
				{
					candidate.type = image::type_url;
					candidate.url = trim(item[0].str());
				}
				else if(is_one_of(lowcase(item[0].name()), "image-set", "-webkit-image-set") ||
				        !parse_bg_image(item[0], candidate, container) || candidate.type == image::type_none)
				{
					return false;
				}

				if(!readable || density <= 0) continue;

				const bool better = !found || (best_density < want ? density > best_density : density >= want && density < best_density);
				if(better)
				{
					best = candidate;
					best_density = density;
					found = true;
				}
			}

			if(!found) return false;

			bg_image = best;
			bg_image.source = std::make_shared<const std::string>(tok.get_repr(true));
			return true;
		}

		return false;
	}

	void style::parse_keyword_comma_list(string_id name, const css_token_vector& tokens, bool important)
	{
		auto layers = parse_comma_separated_list(tokens);
		if(layers.empty())
		{
			return;
		}

		int_vector vec;

		for(const auto& layer : layers)
		{
			int idx;

			if(layer.size() != 1)
			{
				return;
			}
			if(!parse_keyword(layer[0], idx, m_valid_values.at(name)))
			{
				return;
			}

			// only clips take these
			if((name == _background_origin_ && idx == background_box_text) ||
			   (name == _mask_origin_ && is_one_of(idx, background_box_text, mask_box_no_clip)) ||
			   (name == _mask_clip_ && idx == background_box_text && !s_webkit_mask))
			{
				return;
			}

			vec.push_back(idx);
		}

		add_parsed_property(name, property_value(vec, important));
	}

	void style::parse_background_position(const css_token_vector& tokens, bool important, bool mask)
	{
		auto layers = parse_comma_separated_list(tokens);
		if(layers.empty())
		{
			return;
		}

		length_vector x_positions;
		length_vector y_positions;

		for(const auto& layer : layers)
		{
			css_length x;
			css_length y;
			int index = 0;
			if(!parse_bg_position(layer, index, x, y, true) || index != static_cast<int>(layer.size()))
			{
				return;
			}

			x_positions.push_back(x);
			y_positions.push_back(y);
		}

		add_parsed_property(mask ? _mask_position_x_ : _background_position_x_, property_value(x_positions, important));
		add_parsed_property(mask ? _mask_position_y_ : _background_position_y_, property_value(y_positions, important));
	}

	void style::parse_background_size(const css_token_vector& tokens, bool important, bool mask)
	{
		auto layers = parse_comma_separated_list(tokens);
		if(layers.empty())
		{
			return;
		}

		size_vector sizes;

		for(const auto& layer : layers)
		{
			css_size size;
			int index = 0;
			if(!parse_bg_size(layer, index, size) || index != static_cast<int>(layer.size()))
			{
				return;
			}

			sizes.push_back(size);
		}

		add_parsed_property(mask ? _mask_size_ : _background_size_, property_value(sizes, important));
	}

	bool style::add_background(const declaration& d)
	{
		switch(d.name)
		{
		case _background_:
			parse_background(d.value, d.baseurl, d.important, d.container);
			break;

		case _background_image_:
			parse_background_image(d.value, d.baseurl, d.important, d.container);
			break;

		case _background_position_:
			parse_background_position(d.value, d.important);
			break;

		case _background_size_:
			parse_background_size(d.value, d.important);
			break;

		case _background_repeat_:
		case _mask_repeat_:
		{
			int_vector repeats;
			for(const auto& layer : parse_comma_separated_list(d.value))
			{
				int index = 0;
				int repeat = 0;
				if(!parse_repeat_style(layer, index, repeat) || index != static_cast<int>(layer.size())) return true;

				repeats.push_back(repeat);
			}

			if(!repeats.empty()) add_parsed_property(d.name, property_value(repeats, d.important));
		}

		break;

		case _background_attachment_:
		case _background_origin_:
		case _background_clip_:
		case _background_blend_mode_:
		case _mask_origin_:
		case _mask_clip_:
		case _mask_mode_:
			parse_keyword_comma_list(d.name, d.value, d.important);
			break;

		case _mask_:
			parse_background(d.value, d.baseurl, d.important, d.container, true);
			break;

		case _mask_image_:
			parse_background_image(d.value, d.baseurl, d.important, d.container, true);
			break;

		case _mask_composite_:
		{
			int_vector composites;
			for(const auto& layer : parse_comma_separated_list(d.value))
			{
				int op = layer.size() == 1 ? parse_mask_composite(layer[0].ident()) : -1;
				if(op < 0) return true;

				composites.push_back(op);
			}

			if(!composites.empty()) add_parsed_property(d.name, property_value(composites, d.important));
		}

		break;

		case _mask_position_:
			parse_background_position(d.value, d.important, true);
			break;

		case _mask_size_:
			parse_background_size(d.value, d.important, true);
			break;

		case _background_position_x_:
		case _background_position_y_:
		{
			const bool x = d.name == _background_position_x_;
			auto layers = parse_comma_separated_list(d.value);
			if(layers.empty()) break;

			length_vector out;
			for(const auto& layer : layers)
			{
				css_length l;
				if(!parse_position_axis(layer, x, l))
				{
					out.clear();
					break;
				}

				out.push_back(l);
			}

			if(!out.empty()) add_parsed_property(d.name, property_value(out, d.important));
		}

		break;

		default:
			return false;
		}

		return true;
	}
} // namespace yurba::html
