#include "style.h"
#include "css_parser.h"
#include "html.h"
#include "css_border_image.h"
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	void style::parse_border_radius(const css_token_vector& tokens, bool important)
	{
		int i;
		for(i = 0; i < static_cast<int>(tokens.size()) && tokens[i].ch != '/'; i++)
		{
		}

		if(i == static_cast<int>(tokens.size()))
		{
			css_length len[4];
			if(int n = parse_1234_lengths(tokens, len, f_length_percentage | f_positive))
			{
				add_four_properties(_border_top_left_radius_x_, len, n, important);
				add_four_properties(_border_top_left_radius_y_, len, n, important);
			}
		}
		else
		{
			auto radius_x = slice(tokens, 0, i);
			auto radius_y = slice(tokens, i + 1);

			css_length rx[4];
			css_length ry[4];
			int n = parse_1234_lengths(radius_x, rx, f_length_percentage | f_positive);
			int m = parse_1234_lengths(radius_y, ry, f_length_percentage | f_positive);

			if(n && m)
			{
				add_four_properties(_border_top_left_radius_x_, rx, n, important);
				add_four_properties(_border_top_left_radius_y_, ry, m, important);
			}
		}
	}

	bool parse_border_width(const css_token& token, css_length& w)
	{
		css_length width;
		if(!width.from_token(token, f_length | f_positive, border_width_strings))
		{
			return false;
		}

		if(width.is_predefined())
		{
			width.set_value(border_width_values[width.predef()], css_units_px);
		}

		w = width;
		return true;
	}

	bool parse_border_helper(const css_token_vector& tokens, document_container* container, css_length& width, border_style& style,
	                         web_color& color)
	{
		css_length _width = border_width_medium_value;
		border_style _style = border_style_none;
		web_color _color = web_color::current_color;

		bool width_found = false;
		bool style_found = false;
		bool color_found = false;

		for(const auto& token : tokens)
		{
			if(!width_found && parse_border_width(token, _width))
			{
				width_found = true;
			}
			else if(!style_found && parse_keyword(token, _style, border_style_strings))
			{
				style_found = true;
			}
			else if(!color_found && parse_color(token, _color, container))
			{
				color_found = true;
			}
			else
			{
				return false;
			}
		}

		width = _width;
		style = _style;
		color = _color;
		return true;
	}

	void style::parse_outline(const css_token_vector& tokens, bool important, document_container* container)
	{
		css_length width;
		border_style style;
		web_color color;

		css_token_vector rest;
		bool ring_style = false;
		bool ring_color = false;

		for(const auto& tok : tokens)
		{
			if(tok.ident() == "auto" && !ring_style)
				ring_style = true;
			else if(tok.ident() == "-webkit-focus-ring-color" && !ring_color)
				ring_color = true;
			else
				rest.push_back(tok);
		}

		if(!parse_border_helper(rest, container, width, style, color))
		{
			return;
		}

		if(ring_style && style != border_style_none) return; // two styles
		if(ring_color) color = web_color(16, 16, 16);

		if(ring_color && std::any_of(rest.begin(), rest.end(),
		                             [&](const css_token& t)
		                             {
										 web_color c;
										 return parse_color(t, c, container);
									 }))
		{
			return; // two colors
		}

		add_parsed_property(_outline_width_, property_value(width, important));
		add_parsed_property(_outline_style_, property_value(ring_style ? outline_style_auto : (int) style, important));
		add_parsed_property(_outline_color_, property_value(color, important));
	}

	void style::parse_border(const css_token_vector& tokens, bool important, document_container* container)
	{
		css_length width;
		border_style style;
		web_color color;

		if(!parse_border_helper(tokens, container, width, style, color))
		{
			return;
		}

		for(auto name : {_border_left_width_, _border_right_width_, _border_top_width_, _border_bottom_width_})
		{
			add_parsed_property(name, property_value(width, important));
		}

		for(auto name : {_border_left_style_, _border_right_style_, _border_top_style_, _border_bottom_style_})
		{
			add_parsed_property(name, property_value(style, important));
		}

		for(auto name : {_border_left_color_, _border_right_color_, _border_top_color_, _border_bottom_color_})
		{
			add_parsed_property(name, property_value(color, important));
		}

		// border resets border-image as well
		for(auto name : {_border_image_source_, _border_image_slice_, _border_image_width_, _border_image_outset_, _border_image_repeat_})
		{
			add_parsed_property(name, property_value(initial(), important));
		}
	}

	void style::parse_border_side(string_id name, const css_token_vector& tokens, bool important, document_container* container)
	{
		css_length width;
		border_style style;
		web_color color;

		if(!parse_border_helper(tokens, container, width, style, color))
		{
			return;
		}

		add_parsed_property(_id(_s(name) + "-width"), property_value(width, important));
		add_parsed_property(_id(_s(name) + "-style"), property_value(style, important));
		add_parsed_property(_id(_s(name) + "-color"), property_value(color, important));
	}

	bool style::add_border(const declaration& d)
	{
		css_length len[4];
		web_color clr[4];
		int idx[4];

		switch(d.name)
		{
		case _border_inline_:
			parse_border_side(_border_left_, d.value, d.important, d.container);
			parse_border_side(_border_right_, d.value, d.important, d.container);
			break;

		case _border_block_:
			parse_border_side(_border_top_, d.value, d.important, d.container);
			parse_border_side(_border_bottom_, d.value, d.important, d.container);
			break;

		case _border_:
			parse_border(d.value, d.important, d.container);
			break;

		case _border_left_:
		case _border_right_:
		case _border_top_:
		case _border_bottom_:
			parse_border_side(d.name, d.value, d.important, d.container);
			break;

		case _border_width_:
			if(int n = parse_1234_values(d.value, len, parse_border_width))
			{
				add_four_properties(_border_top_width_, len, n, d.important);
			}

			break;

		case _border_style_:
			if(int n = parse_1234_values(d.value, idx, parse_keyword, css_values(border_style_strings), 0))
			{
				add_four_properties(_border_top_style_, idx, n, d.important);
			}

			break;

		case _border_color_:
			if(int n = parse_1234_values(d.value, clr, parse_color, d.container))
			{
				add_four_properties(_border_top_color_, clr, n, d.important);
			}

			break;

		case _text_stroke_width_:
		case _outline_width_:
		case _column_rule_width_:
		case _border_top_width_:
		case _border_bottom_width_:
		case _border_left_width_:
		case _border_right_width_:
			if(parse_border_width(d.val, *len))
			{
				add_parsed_property(d.name, property_value(*len, d.important));
			}

			break;

		case _border_bottom_left_radius_:
		case _border_bottom_right_radius_:
		case _border_top_right_radius_:
		case _border_top_left_radius_:
			if(parse_two_lengths(d.value, len, f_length_percentage | f_positive))
			{
				add_parsed_property(_id(_s(d.name) + "-x"), property_value(len[0], d.important));
				add_parsed_property(_id(_s(d.name) + "-y"), property_value(len[1], d.important));
			}

			break;

		case _border_radius_x_:
		case _border_radius_y_:
		{
			string_id top_left = d.name == _border_radius_x_ ? _border_top_left_radius_x_ : _border_top_left_radius_y_;

			if(int n = parse_1234_lengths(d.value, len, f_length_percentage | f_positive))
			{
				add_four_properties(top_left, len, n, d.important);
			}

			break;
		}

		case _border_radius_:
			parse_border_radius(d.value, d.important);
			break;

		case _border_spacing_:
			if(parse_two_lengths(d.value, len, f_length | f_positive))
			{
				add_parsed_property(__yurbahtml_border_spacing_x_, property_value(len[0], d.important));
				add_parsed_property(__yurbahtml_border_spacing_y_, property_value(len[1], d.important));
			}

			break;

		case __yurbahtml_border_spacing_x_:
		case __yurbahtml_border_spacing_y_:
			add_length_property(d.name, d.val, css_values(), f_length | f_positive, d.important);
			break;

		case _column_rule_:
		{
			css_length width;
			border_style style;
			web_color color;

			if(parse_border_helper(d.value, d.container, width, style, color))
			{
				add_parsed_property(_column_rule_width_, property_value(width, d.important));
				add_parsed_property(_column_rule_style_, property_value(style, d.important));
				add_parsed_property(_column_rule_color_, property_value(color, d.important));
			}
		}

		break;

		case _outline_:
			parse_outline(d.value, d.important, d.container);
			break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_logical_border(const declaration& d)
	{
		css_length len[4];
		web_color clr[4];
		int idx[4];

		switch(d.name)
		{
		case _border_start_start_radius_:
		case _border_start_end_radius_:
		case _border_end_start_radius_:
		case _border_end_end_radius_:
			if(parse_two_lengths(d.value, len, f_length_percentage | f_positive))
			{
				string_id x = d.name == _border_start_start_radius_ ? _border_start_start_radius_x_
				              : d.name == _border_start_end_radius_ ? _border_start_end_radius_x_
				              : d.name == _border_end_start_radius_ ? _border_end_start_radius_x_
				                                                    : _border_end_end_radius_x_;

				add_parsed_property(x, property_value(len[0], d.important));
				add_parsed_property(string_id(x + 4), property_value(len[1], d.important)); // -y ids follow the four -x ones
			}

			break;

		case _border_inline_width_:
		case _border_block_width_:
		{
			int n = parse_1234_values(d.value, len, parse_border_width);
			if(n == 1 || n == 2)
			{
				bool inl = d.name == _border_inline_width_;

				add_parsed_property(inl ? _border_left_width_ : _border_top_width_, property_value(len[0], d.important));
				add_parsed_property(inl ? _border_right_width_ : _border_bottom_width_, property_value(len[n - 1], d.important));
			}
		}

		break;

		case _border_inline_style_:
		case _border_block_style_:
		{
			int n = parse_1234_values(d.value, idx, parse_keyword, css_values(border_style_strings), 0);
			if(n == 1 || n == 2)
			{
				bool inl = d.name == _border_inline_style_;

				add_parsed_property(inl ? _border_left_style_ : _border_top_style_, property_value(idx[0], d.important));
				add_parsed_property(inl ? _border_right_style_ : _border_bottom_style_, property_value(idx[n - 1], d.important));
			}
		}

		break;

		case _border_inline_color_:
		case _border_block_color_:
		{
			int n = parse_1234_values(d.value, clr, parse_color, d.container);
			if(n == 1 || n == 2)
			{
				bool inl = d.name == _border_inline_color_;

				add_parsed_property(inl ? _border_left_color_ : _border_top_color_, property_value(clr[0], d.important));
				add_parsed_property(inl ? _border_right_color_ : _border_bottom_color_, property_value(clr[n - 1], d.important));
			}
		}

		break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_border_image(const declaration& d)
	{
		switch(d.name)
		{
		case _border_image_:
		{
			css_token_vector parts[5];
			if(split_border_image(d.value, parts, d.container))
			{
				const string_id ids[5] = {_border_image_source_, _border_image_slice_, _border_image_width_, _border_image_outset_,
				                          _border_image_repeat_};

				for(int i = 0; i < 5; i++)
				{
					if(parts[i].empty())
						add_parsed_property(ids[i], property_value(initial(), d.important));
					else
						add_parsed_property(ids[i], property_value(parts[i], d.important));
				}

				add_parsed_property(_border_image_baseurl_, property_value(d.baseurl, d.important));
			}
		}

		break;

		case _border_image_source_:
		{
			image img;
			if(parse_border_image_source(d.value, img, d.container))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
				add_parsed_property(_border_image_baseurl_, property_value(d.baseurl, d.important));
			}
		}

		break;

		case _border_image_slice_:
		{
			css_length l[4];
			bool fill;
			if(parse_border_image_slice(d.value, l, fill)) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		case _border_image_width_:
		{
			css_length l[4];
			if(parse_border_image_width(d.value, l)) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		case _border_image_outset_:
		{
			css_length l[4];
			if(parse_border_image_outset(d.value, l)) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		case _border_image_repeat_:
		{
			int r[2];
			if(parse_border_image_repeat(d.value, r)) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		default:
			return false;
		}

		return true;
	}
} // namespace yurba::html
