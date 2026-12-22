#include "style.h"
#include "css_parser.h"
#include "html.h"
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	// TODO: list-style-image is kept as a url string, not an image like background-image.
	bool style::parse_list_style_image(const css_token& tok, std::string& url)
	{
		if(tok.ident() == "none")
		{
			url = "";
			return true;
		}

		return parse_url(tok, url);
	}

	void style::parse_list_style(const css_token_vector& tokens, const std::string& baseurl, bool important)
	{
		int type = list_style_type_disc;
		int position = list_style_position_outside;
		std::string image = "";

		bool type_found = false;
		bool position_found = false;
		bool image_found = false;
		std::optional<std::string> marker; // list-style-type: <string>
		css_token_vector counter_style;
		int none_count = 0;

		for(const auto& token : tokens)
		{
			// none goes to whichever of image and type isn't otherwise set
			if(token.ident() == "none")
			{
				none_count++;
				continue;
			}

			if(!type_found && parse_keyword(token, type, list_style_type_strings))
			{
				type_found = true;
			}
			else if(!position_found && parse_keyword(token, position, list_style_position_strings))
			{
				position_found = true;
			}
			else if(!image_found && parse_list_style_image(token, image))
			{
				image_found = true;
			}
			else if(!type_found && is_counter_style(token))
			{
				counter_style = {token};
				type_found = true;
			}
			else if(!type_found && token.type == STRING)
			{
				marker = token.str();
				type_found = true;
			}
			else
			{
				return; // syntax error
			}
		}

		switch(none_count)
		{
		case 0:
			break;

		case 1:
			if(type_found && image_found)
			{
				return;
			}
			if(!type_found)
			{
				type = list_style_type_none;
			}

			break;

		case 2:
			if(type_found || image_found)
			{
				return;
			}

			type = list_style_type_none;
			break;

		default:
			return; // syntax error
		}

		if(marker)
			add_parsed_property(_list_style_type_, property_value(*marker, important));
		else if(!counter_style.empty())
			add_parsed_property(_list_style_type_, property_value(counter_style, important));
		else
			add_parsed_property(_list_style_type_, property_value(type, important));

		add_parsed_property(_list_style_position_, property_value(position, important));
		add_parsed_property(_list_style_image_, property_value(image, important));
		add_parsed_property(_list_style_image_baseurl_, property_value(baseurl, important));
	}

	// a list-style-type this engine has no list of its own for: a counter style's name or symbols()
	bool is_counter_style(const css_token& tok)
	{
		if(tok.type == CV_FUNCTION) return lowcase(tok.name()) == "symbols" && !tok.value.empty();
		return tok.type == IDENT && tok.ident() != "default" && !css_values(list_style_type_strings).has(tok.ident());
	}

	// the text-decoration-line bits of tokens, -1 if they are not a valid value: "none" alone, or each line at most
	// once ("blink" is accepted and draws nothing, as in Chrome)
	static int text_decoration_line_bits(const css_token_vector& tokens)
	{
		int val = 0;
		bool none = false;
		bool blink = false;
		for(const auto& token : tokens)
		{
			if(token.type == WHITESPACE) continue;
			if(token.type != IDENT) return -1;

			if(token.ident() == "blink")
			{
				if(blink) return -1;
				blink = true;
				continue;
			}

			auto idx = css_values(style_text_decoration_line_strings).value_index(token.ident());
			if(!idx.has_value()) return -1;

			if(idx.value() == 0)
			{
				if(none) return -1;
				none = true;
				continue;
			}

			int bit = 1 << (idx.value() - 1);
			if(val & bit) return -1;

			val |= bit;
		}

		if(none && (val || blink)) return -1;
		if(!none && !val && !blink) return -1;

		return val | (blink ? text_decoration_line_blink : 0);
	}

	void style::parse_text_decoration(const css_token_vector& tokens, bool important, document_container* container)
	{
		// a value with anything that is not a color, a thickness, a style or a line keyword is dropped whole
		{
			int colors = 0;
			int lengths = 0;
			int styles = 0;
			css_token_vector lines;
			for(const auto& token : tokens)
			{
				if(token.type == WHITESPACE) continue;

				web_color c;
				css_length l;

				if(parse_color(token, c, container) ||
				   (token.type == IDENT && (token.ident() == "currentcolor" || token.ident() == "auto")))
					colors++;
				else if(parse_length(token, l, f_length_percentage | f_positive, style_text_decoration_thickness_strings))
					lengths++;
				else if(token.type == IDENT && css_values(style_text_decoration_style_strings).value_index(token.ident()).has_value())
					styles++;
				else
					lines.push_back(token);
			}

			if(colors > 1 || lengths > 1 || styles > 1 || (!lines.empty() && text_decoration_line_bits(lines) < 0)) return;
		}

		// every longhand is set: one the value doesn't mention goes back to its initial value
		css_length thickness = css_length::predef_value(text_decoration_thickness_auto);
		web_color color = web_color::current_color;
		int line = text_decoration_line_none;
		int style = text_decoration_style_solid;
		css_token_vector line_tokens;

		for(const auto& token : tokens)
		{
			web_color c;
			css_length l;

			if(parse_color(token, c, container))
				color = c;
			else if(token.ident() == "currentcolor")
				color = web_color::current_color;
			else if(parse_length(token, l, f_length_percentage | f_positive, style_text_decoration_thickness_strings))
				thickness = l;
			else if(auto s = css_values(style_text_decoration_style_strings).value_index(token.ident()); token.type == IDENT && s)
				style = *s;
			else
				line_tokens.push_back(token);
		}

		if(!line_tokens.empty()) line = text_decoration_line_bits(line_tokens);

		add_parsed_property(_text_decoration_line_, property_value(line, important));
		add_parsed_property(_text_decoration_thickness_, property_value(thickness, important));
		add_parsed_property(_text_decoration_style_, property_value(style, important));
		add_parsed_property(_text_decoration_color_, property_value(color, important));
	}

	bool style::parse_text_decoration_color(const css_token& token, bool important, document_container* container)
	{
		web_color _color;
		if(parse_color(token, _color, container))
		{
			add_parsed_property(_text_decoration_color_, property_value(_color, important));
			return true;
		}

		constexpr auto allowed_values = split_css_values<2>("auto;currentcolor");
		if(token.type == IDENT && css_values(allowed_values).has(token.ident()))
		{
			add_parsed_property(_text_decoration_color_, property_value(web_color::current_color, important));
			return true;
		}

		return false;
	}

	void style::parse_text_decoration_line(const css_token_vector& tokens, bool important)
	{
		int val = text_decoration_line_bits(tokens);
		if(val >= 0) add_parsed_property(_text_decoration_line_, property_value(val, important));
	}

	void style::parse_text_emphasis(const css_token_vector& tokens, bool important, document_container* container)
	{
		std::string style;
		for(const auto& token : std::vector(tokens.rbegin(), tokens.rend()))
		{
			if(parse_text_emphasis_color(token, important, container))
			{
				continue;
			}

			style.insert(0, token.str() + " ");
		}

		style = trim(style);
		if(!style.empty())
		{
			add_parsed_property(_text_emphasis_style_, property_value(style, important));
		}
	}

	bool style::parse_text_emphasis_color(const css_token& token, bool important, document_container* container)
	{
		web_color _color;
		if(parse_color(token, _color, container))
		{
			add_parsed_property(_text_emphasis_color_, property_value(_color, important));
			return true;
		}

		constexpr auto allowed_values = split_css_values<2>("auto;currentcolor");
		if(token.type == IDENT && css_values(allowed_values).has(token.ident()))
		{
			add_parsed_property(_text_emphasis_color_, property_value(web_color::current_color, important));
			return true;
		}

		return false;
	}

	void style::parse_text_emphasis_position(const css_token_vector& tokens, bool important)
	{
		int val = 0;
		for(const auto& token : tokens)
		{
			if(token.type == IDENT)
			{
				auto idx = css_values(style_text_emphasis_position_strings).value_index(token.ident());
				if(idx.has_value() && idx.value() > 0) // over is index 0 and sets no bit
				{
					val |= 1 << (idx.value() - 1);
				}
			}
		}

		add_parsed_property(_text_emphasis_position_, property_value(val, important));
	}

	void style::parse_white_space(const css_token_vector& value, bool important)
	{
		int collapse = -1;
		int mode = -1;

		if(value.size() == 1)
		{
			static const struct
			{
					const char* name;
					int collapse;
					int mode;
			} legacy[] = {{"normal", 0, 0}, {"pre", 2, 1}, {"pre-wrap", 2, 0}, {"pre-line", 3, 0}, {"nowrap", 0, 1}};

			for(const auto& l : legacy)
			{
				if(value[0].ident() == l.name)
				{
					collapse = l.collapse;
					mode = l.mode;
				}
			}
		}

		if(collapse < 0)
		{
			if(value.size() > 2) return;

			for(const auto& tok : value)
			{
				auto c = css_values(white_space_collapse_strings).value_index(tok.ident());
				auto m = css_values(text_wrap_mode_strings).value_index(tok.ident());

				if(c && collapse < 0)
					collapse = *c;
				else if(m && mode < 0)
					mode = *m;
				else
				{
					collapse = mode = -2;
					break;
				}
			}

			if(collapse == -2) return;
			if(collapse < 0) collapse = 0;
			if(mode < 0) mode = 0;
		}

		add_parsed_property(_white_space_collapse_, property_value(collapse, important));
		add_parsed_property(_text_wrap_mode_, property_value(mode, important));
	}

	// the style is kept as a text_wrap keyword, wrap meaning auto
	void style::parse_text_wrap(string_id name, const css_token_vector& value, bool important)
	{
		int mode = -1;
		int wrap_style = -1;

		if(value.empty() || value.size() > (name == _text_wrap_ ? 2u : 1u)) return;

		for(const auto& tok : value)
		{
			std::string id = tok.ident();
			auto m = name == _text_wrap_ ? css_values(text_wrap_mode_strings).value_index(id) : std::nullopt;
			if(m && mode < 0)
			{
				mode = *m;
				continue;
			}

			int st = id == "auto"      ? text_wrap_wrap
			         : id == "balance" ? text_wrap_balance
			         : id == "pretty"  ? text_wrap_pretty
			         : id == "stable"  ? text_wrap_stable
			                           : -1;

			if(st < 0 || wrap_style >= 0)
			{
				mode = wrap_style = -2;
				break;
			}

			wrap_style = st;
		}

		if(mode == -2) return;

		if(name == _text_wrap_) add_parsed_property(_text_wrap_mode_, property_value(mode < 0 ? 0 : mode, important));
		if(name == _text_wrap_style_ || wrap_style >= 0 || mode >= 0)
		{
			add_parsed_property(_text_wrap_style_, property_value(wrap_style < 0 ? (int) text_wrap_wrap : wrap_style, important));
		}
	}

	bool style::add_text(const declaration& d)
	{
		std::string str;

		switch(d.name)
		{
		case _tab_size_:
			add_length_property(d.name, d.val, css_values(), f_number | f_length | f_positive, d.important);
			break;

		case _orphans_:
		case _widows_:
			add_length_property(d.name, d.val, css_values(), f_integer | f_positive, d.important);
			break;

		case _text_indent_:
			add_length_property(d.name, d.val, css_values(), f_length_percentage, d.important);
			break;

		case _word_spacing_:
		case _letter_spacing_:
		{
			constexpr auto normal_val = split_css_values<1>("normal");
			add_length_property(d.name, d.val, normal_val, f_length_percentage, d.important);
			break;
		}

		case _line_height_:
		{
			constexpr auto normal_val = split_css_values<1>("normal");
			add_length_property(d.name, d.val, normal_val, f_number | f_length_percentage | f_positive, d.important);
			break;
		}

		// auto is stored as the empty string
		case _hyphenate_character_:
			if(d.value.size() == 1 && d.value[0].type == STRING)
			{
				add_parsed_property(d.name, property_value(d.value[0].str(), d.important));
			}
			else if(d.value.size() == 1 && d.value[0].ident() == "auto")
			{
				add_parsed_property(d.name, property_value(std::string(), d.important));
			}

			break;

		case _list_style_image_:
			if(std::string url; parse_list_style_image(d.val, url))
			{
				add_parsed_property(_list_style_image_, property_value(url, d.important));
				add_parsed_property(_list_style_image_baseurl_, property_value(d.baseurl, d.important));
			}

			break;

		case _list_style_:
			parse_list_style(d.value, d.baseurl, d.important);
			break;

		case _text_shadow_:
		{
			std::vector<css_text_shadow> shadows;
			if(parse_text_shadows(d.value, d.container, shadows))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
			}
		}

		break;

		// -webkit-text-stroke: a width and a colour in either order
		case _text_stroke_:
		{
			css_length width(0, css_units_px);
			web_color color = web_color::current_color;
			bool has_width = false;
			bool has_color = false;
			bool ok = !d.value.empty() && d.value.size() <= 2;

			for(const auto& t : d.value)
			{
				if(!has_width && parse_border_width(t, width))
					has_width = true;
				else if(!has_color && parse_color(t, color, d.container))
					has_color = true;
				else
					ok = false;
			}

			if(ok)
			{
				add_parsed_property(_text_stroke_width_, property_value(width, d.important));
				add_parsed_property(_text_stroke_color_, property_value(color, d.important));
			}
		}

		break;

		case _counter_increment_:
		case _counter_reset_:
		{
			// TODO: parse it properly here
			string_vector strings;
			for(const auto& tok : d.value)
			{
				strings.push_back(tok.get_repr(true));
			}

			add_parsed_property(d.name, property_value(strings, d.important));
			break;
		}

		case _content_:
			// TODO: parse it properly here
			str = get_repr(d.value, 0, -1, true);
			add_parsed_property(d.name, property_value(str, d.important));
			break;

		case _white_space_:
			parse_white_space(d.value, d.important);
			break;

		case _text_wrap_:
		case _text_wrap_style_:
			parse_text_wrap(d.name, d.value, d.important);
			break;

		// only kept for getComputedStyle
		case _text_size_adjust_:
			if(is_one_of(d.ident, "none", "auto") || (d.val.type == PERCENTAGE && d.val.n.number >= 0))
			{
				add_parsed_property(d.name, property_value(lowcase(get_repr(d.value, 0, -1, true)), d.important));
			}

			break;

		// stored as \x1f-separated strings, or "auto" or "none"
		case _quotes_:
			if(d.value.size() == 1 && (d.ident == "none" || d.ident == "auto"))
			{
				add_parsed_property(d.name, property_value(d.ident, d.important));
			}
			else if(!d.value.empty() && d.value.size() % 2 == 0 &&
			        std::all_of(d.value.begin(), d.value.end(), [](const css_token& t) { return t.type == STRING; }))
			{
				std::string list;
				for(const auto& tok : d.value)
					list += tok.str() + '\x1f';

				add_parsed_property(d.name, property_value(list, d.important));
			}

			break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_text_decoration(const declaration& d)
	{
		std::string str;

		switch(d.name)
		{
		case _text_decoration_:
			parse_text_decoration(d.value, d.important, d.container);
			break;

		case _text_decoration_thickness_:
			add_length_property(d.name, d.val, style_text_decoration_thickness_strings, f_length_percentage | f_positive, d.important);
			break;

		case _text_decoration_color_:
			parse_text_decoration_color(d.val, d.important, d.container);
			break;

		case _text_decoration_line_:
			parse_text_decoration_line(d.value, d.important);
			break;

		case _text_emphasis_:
			parse_text_emphasis(d.value, d.important, d.container);
			break;

		case _text_emphasis_style_:
			str = get_repr(d.value, 0, -1, true);
			add_parsed_property(d.name, property_value(str, d.important));
			break;

		case _text_emphasis_color_:
			parse_text_emphasis_color(d.val, d.important, d.container);
			break;

		case _text_emphasis_position_:
			parse_text_emphasis_position(d.value, d.important);
			break;

		// percentages are of 1em
		case _text_underline_offset_:
		{
			constexpr auto auto_val = split_css_values<1>("auto");
			add_length_property(d.name, d.val, auto_val, f_length_percentage, d.important);
			break;
		}

		// bits: 1 under, 2 left, 4 right, 8 from-font
		case _text_underline_position_:
		{
			int bits = 0;
			bool ok = !d.value.empty() && d.value.size() <= 2;

			if(ok && d.value.size() == 1 && (d.ident == "auto" || d.ident == "from-font"))
			{
				bits = d.ident == "auto" ? 0 : 8;
			}
			else
			{
				for(const auto& tok : d.value)
				{
					std::string t = tok.ident();

					if(t == "under" && !(bits & 1))
						bits |= 1;
					else if((t == "left" || t == "right") && !(bits & 6))
						bits |= t == "left" ? 2 : 4;
					else
						ok = false;
				}
			}

			if(ok) add_parsed_property(d.name, property_value(bits, d.important));
		}

		break;

		default:
			return false;
		}

		return true;
	}
} // namespace yurba::html
