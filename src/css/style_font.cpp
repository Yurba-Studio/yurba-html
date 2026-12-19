#include "style.h"
#include "css_parser.h"
#include "html.h"
#include <map>
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	// <font-width-css3>, font-stretch's keywords and the only widths the font shorthand takes
	std::optional<float> font_width_keyword(const std::string& ident)
	{
		static const std::pair<const char*, float> keywords[] = {
			{"normal", 100.0f},   {"ultra-condensed", 50.0f}, {"extra-condensed", 62.5f},
			{"condensed", 75.0f}, {"semi-condensed", 87.5f},  {"semi-expanded", 112.5f},
			{"expanded", 125.0f}, {"extra-expanded", 150.0f}, {"ultra-expanded", 200.0f}};
		for(const auto& k : keywords)
		{
			if(ident == k.first) return k.second;
		}

		return std::nullopt;
	}

	// bits in name order, ligature none is 256; east-asian variants are 1..6 in the low 3 bits. -1 if invalid
	int parse_font_variant_bits(string_id name, const css_token_vector& tokens)
	{
		if(tokens.empty()) return -1;
		if(tokens.size() == 1 && tokens[0].ident() == "normal") return 0;
		if(name == _font_variant_ligatures_ && tokens.size() == 1 && tokens[0].ident() == "none") return 256;

		int bits = 0;
		for(const auto& tok : tokens)
		{
			std::string k = tok.ident();
			int bit = 0;
			int group = 0;
			if(name == _font_variant_ligatures_)
			{
				static const char* names[] = {"common-ligatures",
				                              "no-common-ligatures",
				                              "discretionary-ligatures",
				                              "no-discretionary-ligatures",
				                              "historical-ligatures",
				                              "no-historical-ligatures",
				                              "contextual",
				                              "no-contextual"};
				for(int i = 0; i < 8; i++)
				{
					if(k == names[i])
					{
						bit = 1 << i;
						group = 3 << (i & ~1);
					}
				}
			}
			else if(name == _font_variant_numeric_)
			{
				static const char* names[] = {"lining-nums",        "oldstyle-nums",     "proportional-nums", "tabular-nums",
				                              "diagonal-fractions", "stacked-fractions", "ordinal",           "slashed-zero"};
				for(int i = 0; i < 8; i++)
				{
					if(k == names[i])
					{
						bit = 1 << i;
						group = i < 6 ? 3 << (i & ~1) : bit;
					}
				}
			}
			else
			{
				static const char* variants[] = {"jis78", "jis83", "jis90", "jis04", "simplified", "traditional"};
				for(int i = 0; i < 6; i++)
				{
					if(k == variants[i])
					{
						bit = i + 1;
						group = 7;
					}
				}

				if(k == "full-width" || k == "proportional-width")
				{
					bit = k == "full-width" ? 8 : 16;
					group = 24;
				}
				if(k == "ruby") bit = group = 32;
			}

			if(!bit || (bits & group)) return -1;

			bits |= bit;
		}

		return bits;
	}

	// small-caps is also kept in font-variant, as the font shorthand does
	void style::parse_font_variant(const css_token_vector& tokens, bool important)
	{
		if(tokens.empty()) return;

		css_token_vector lig;
		css_token_vector num;
		css_token_vector east;
		int caps = 0;
		int position = 0;
		int emoji = 0;
		bool historical = false;

		const bool none = tokens.size() == 1 && tokens[0].ident() == "none";
		if(!(tokens.size() == 1 && (tokens[0].ident() == "normal" || none)))
		{
			for(const auto& tok : tokens)
			{
				std::string k = tok.ident();
				css_token_vector one{tok};
				if(k.empty()) return;
				if(parse_font_variant_bits(_font_variant_ligatures_, one) > 0)
					lig.push_back(tok);
				else if(parse_font_variant_bits(_font_variant_numeric_, one) > 0)
					num.push_back(tok);
				else if(parse_font_variant_bits(_font_variant_east_asian_, one) > 0)
					east.push_back(tok);
				else if(auto c = css_values(font_variant_caps_strings).value_index(k); c && *c > 0 && !caps)
					caps = *c;
				else if(auto p = css_values(font_variant_position_strings).value_index(k); p && *p > 0 && !position)
					position = *p;
				else if(auto e = css_values(font_variant_emoji_strings).value_index(k); e && *e > 0 && !emoji)
					emoji = *e;
				else if(k == "historical-forms" && !historical)
					historical = true;
				else
					return;
			}
		}

		int lig_bits = none ? 256 : lig.empty() ? 0 : parse_font_variant_bits(_font_variant_ligatures_, lig);
		int num_bits = num.empty() ? 0 : parse_font_variant_bits(_font_variant_numeric_, num);
		int east_bits = east.empty() ? 0 : parse_font_variant_bits(_font_variant_east_asian_, east);
		if(lig_bits < 0 || num_bits < 0 || east_bits < 0) return;

		add_parsed_property(_font_variant_,
		                    property_value(caps == 1 ? (int) font_variant_small_caps : (int) font_variant_normal, important));
		add_parsed_property(_font_variant_ligatures_, property_value(lig_bits, important));
		add_parsed_property(_font_variant_numeric_, property_value(num_bits, important));
		add_parsed_property(_font_variant_east_asian_, property_value(east_bits, important));
		add_parsed_property(_font_variant_caps_, property_value(caps, important));
		add_parsed_property(_font_variant_position_, property_value(position, important));
		add_parsed_property(_font_variant_emoji_, property_value(emoji, important));
		add_parsed_property(_font_variant_alternates_, property_value(std::string(historical ? "historical-forms" : "normal"), important));
	}

	bool parse_font_weight(const css_token& tok, css_length& weight)
	{
		if(auto idx = css_values(font_weight_strings).value_index(tok.ident()); idx.has_value())
		{
			weight.predef(idx.value());
			return true;
		}

		if(tok.type == NUMBER && tok.n.number >= 1 && tok.n.number <= 1000)
		{
			weight.set_value(static_cast<float>(tok.n.number), css_units_none);
			return true;
		}

		return false;
	}

	// oblique is italic, as DirectWrite matches oblique faces; at 0deg it is normal. Returns the tokens taken, 0 if not valid
	static int parse_oblique(const css_token_vector& tokens, int at, int& style)
	{
		if(at >= static_cast<int>(tokens.size()) || tokens[at].ident() != "oblique") return 0;
		if(at + 1 < static_cast<int>(tokens.size()) && tokens[at + 1].type == DIMENSION && lowcase(tokens[at + 1].unit()) == "deg")
		{
			const float angle = tokens[at + 1].n.number;
			if(std::abs(angle) > 90) return 0;

			style = angle == 0 ? font_style_normal : font_style_italic;
			return 2;
		}

		style = font_style_italic;
		return 1;
	}

	// can't eat a <font-size>: a weight number is >= 1, and font's size takes only 0
	bool parse_font_style_variant_weight(const css_token_vector& tokens, int& index, int& style, int& variant, css_length& weight,
	                                     float& width)
	{
		bool style_found = false;
		bool variant_found = false;
		bool weight_found = false;
		bool width_found = false;
		bool res = false;

		int i = index;
		int count = 0;
		while(i < static_cast<int>(tokens.size()) && count++ < 4)
		{
			const auto& tok = tokens[i++];
			if(tok.ident() == "normal")
			{
				index++;
				res = true;
			}
			else if(const int len = style_found ? 0 : parse_oblique(tokens, i - 1, style))
			{
				style_found = true;
				index += len;
				i += len - 1;
				res = true;
			}
			else if(auto w = font_width_keyword(tok.ident()); w && !width_found)
			{
				width = *w;
				width_found = true;
				index++;
				res = true;
			}
			else if(!style_found && parse_keyword(tok, style, font_style_strings))
			{
				style_found = true;
				index++;
				res = true;
			}
			else if(!variant_found && parse_keyword(tok, variant, font_variant_strings))
			{
				variant_found = true;
				index++;
				res = true;
			}
			else if(!weight_found && parse_font_weight(tok, weight))
			{
				weight_found = true;
				index++;
				res = true;
			}
			else
			{
				break;
			}
		}

		return res;
	}

	bool is_custom_ident(const css_token& tok)
	{
		if(tok.type != IDENT)
		{
			return false;
		}

		return !is_one_of(lowcase(tok.name()), "default", "initial", "inherit", "unset");
	}

	bool parse_font_family(const css_token_vector& tokens, std::string& font_family)
	{
		auto list = parse_comma_separated_list(tokens);
		if(list.empty())
		{
			return false;
		}

		std::string result;
		for(const auto& name : list)
		{
			if(name.size() == 1 && name[0].type == STRING)
			{
				result += name[0].str() + ',';
				continue;
			}

			// generic( <custom-ident>+ ) isn't supported
			std::string str;
			for(const auto& tok : name)
			{
				if(!is_custom_ident(tok))
				{
					return false;
				}

				str += tok.name() + ' ';
			}

			result += trim(str) + ',';
		}

		result.resize(result.size() - 1);
		font_family = result;
		return true;
	}

	void style::parse_font(css_token_vector tokens, bool important)
	{
		int style = font_style_normal;
		int variant = font_variant_normal;
		css_length weight = css_length::predef_value(font_weight_normal);
		float width = 100.0f;
		css_length size = css_length::predef_value(font_size_medium);
		css_length line_height = css_length::predef_value(line_height_normal);
		std::string font_family;

		if(tokens.size() == 1 && (tokens[0].type == STRING || tokens[0].type == IDENT) &&
		   css_values(font_system_family_name_strings).has(tokens[0].str()))
		{
			// A system font, as Chrome on Windows gives them: menu, small-caption and status-bar are 12px
			// "Segoe UI", caption, icon and message-box 16px Arial. Kept as the keyword, the family was not a font
			// at all and the text was drawn with the default serif one.
			if(tokens[0].type != IDENT) return;

			const bool small = is_one_of(lowcase(tokens[0].str()), "menu", "small-caption", "status-bar");
			font_family = small ? "Segoe UI" : "Arial";
			size = css_length(small ? 12 : 16, css_units_px);
		}
		else
		{
			int index = 0;
			parse_font_style_variant_weight(tokens, index, style, variant, weight, width);

			if(!size.from_token(at(tokens, index), f_length_percentage | f_positive, font_size_strings))
			{
				return;
			}

			index++;

			if(at(tokens, index).ch == '/')
			{
				index++;
				if(!line_height.from_token(at(tokens, index), f_number | f_length_percentage, line_height_strings))
				{
					return;
				}

				index++;
			}

			remove(tokens, 0, index);
			if(!parse_font_family(tokens, font_family))
			{
				return;
			}
		}

		add_parsed_property(_font_style_, property_value(style, important));
		add_parsed_property(_font_variant_, property_value(variant, important));
		add_parsed_property(_font_variant_caps_, property_value(variant == font_variant_small_caps ? 1 : 0, important));
		for(string_id id : {_font_variant_ligatures_, _font_variant_numeric_, _font_variant_east_asian_, _font_variant_position_,
		                    _font_variant_emoji_, _font_kerning_, _font_optical_sizing_})
		{
			add_parsed_property(id, property_value(0, important));
		}

		add_parsed_property(_font_variant_alternates_, property_value(std::string("normal"), important));
		add_parsed_property(_font_feature_settings_, property_value(std::string(), important));
		add_parsed_property(_font_stretch_, property_value(width, important));
		add_parsed_property(_font_weight_, property_value(weight, important));
		add_parsed_property(_font_size_, property_value(size, important));
		add_parsed_property(_line_height_, property_value(line_height, important));
		add_parsed_property(_font_family_, property_value(font_family, important));
	}

	// stored as "TAG=value,..."
	void style::parse_font_variation_settings(const css_token_vector& value, bool important)
	{
		std::string out;
		bool valid = true;
		if(!(value.size() == 1 && value[0].ident() == "normal"))
		{
			std::string tag;
			for(const auto& tok : value)
			{
				if(tok.type == WHITESPACE) continue;
				if(tok.type == STRING && tag.empty() && tok.str().size() == 4)
				{
					tag = tok.str();
				}
				else if(tok.type == NUMBER && !tag.empty())
				{
					if(!out.empty()) out += ",";
					out += tag + "=" + std::to_string(tok.n.number);
					tag.clear();
				}
				else if(tok.type == COMMA && tag.empty())
				{
				}
				else
				{
					valid = false;
					break;
				}
			}

			if(!tag.empty() || out.empty()) valid = false;
		}

		if(valid) add_parsed_property(_font_variation_settings_, property_value(out, important));
	}

	// stored as "tag=value,..."
	void style::parse_font_feature_settings(const css_token_vector& value, bool important)
	{
		if(value.size() == 1 && value[0].ident() == "normal")
		{
			add_parsed_property(_font_feature_settings_, property_value(std::string(), important));
			return;
		}

		std::string out;
		std::map<std::string, int> tags;
		bool ok = true;
		for(const auto& layer : parse_comma_separated_list(value))
		{
			if(layer.empty() || layer.size() > 2 || layer[0].type != STRING || layer[0].str().size() != 4 ||
			   !std::all_of(layer[0].str().begin(), layer[0].str().end(), [](char c) { return c >= 0x20 && c <= 0x7e; }))
			{
				ok = false;
				break;
			}

			int v = 1;
			if(layer.size() == 2)
			{
				const css_token& t = layer[1];
				if(t.type == NUMBER && t.n.number_type == css_number_integer && t.n.number >= 0)
					v = (int) std::min(t.n.number, 2147483520.f);
				else if(t.ident() == "on")
					v = 1;
				else if(t.ident() == "off")
					v = 0;
				else
				{
					ok = false;
					break;
				}
			}

			tags[layer[0].str()] = v;
		}

		// Serialized sorted by tag, the last of each tag winning.
		for(const auto& [tag, v] : tags)
			out += (out.empty() ? "" : ",") + tag + "=" + std::to_string(v);
		if(ok) add_parsed_property(_font_feature_settings_, property_value(out, important));
	}

	bool style::add_font(const declaration& d)
	{
		css_length len[4];
		std::string str;

		switch(d.name)
		{
		case _font_size_:
			add_length_property(d.name, d.val, font_size_strings, f_length_percentage | f_positive, d.important);
			break;

		case _font_:
			parse_font(d.value, d.important);
			break;

		case _font_family_:
			if(parse_font_family(d.value, str))
			{
				add_parsed_property(d.name, property_value(str, d.important));
			}

			break;

		case _font_weight_:
			if(parse_font_weight(d.val, *len))
			{
				add_parsed_property(d.name, property_value(*len, d.important));
			}

			break;

		case _font_variation_settings_:
			parse_font_variation_settings(d.value, d.important);
			break;

		case _font_feature_settings_:
			parse_font_feature_settings(d.value, d.important);
			break;

		case _font_variant_ligatures_:
		case _font_variant_numeric_:
		case _font_variant_east_asian_:
		{
			int bits = parse_font_variant_bits(d.name, d.value);
			if(bits >= 0) add_parsed_property(d.name, property_value(bits, d.important));
		}

		break;

		// kept as written; @font-feature-values isn't supported, so the functions do nothing
		case _font_variant_alternates_:
			if(d.ident == "normal" || d.ident == "historical-forms" ||
			   std::all_of(d.value.begin(), d.value.end(),
			               [](const css_token& t) { return t.type == CV_FUNCTION || t.ident() == "historical-forms"; }))
			{
				add_parsed_property(d.name, property_value(lowcase(get_repr(d.value, 0, -1, true)), d.important));
			}

			break;

		case _font_variant_:
			parse_font_variant(d.value, d.important);
			break;

		case _font_synthesis_:
		{
			int on = 0;
			bool ok = !d.value.empty();
			if(!(d.value.size() == 1 && d.ident == "none"))
			{
				for(const auto& tok : d.value)
				{
					std::string t = tok.ident();
					int b = t == "weight" ? 1 : t == "style" ? 2 : t == "small-caps" ? 4 : t == "position" ? 8 : 0;
					if(!b || (on & b)) ok = false;
					on |= b;
				}
			}

			if(!ok) break;

			// longhands: 0 auto, 1 none
			add_parsed_property(_font_synthesis_weight_, property_value((on & 1) ? 0 : 1, d.important));
			add_parsed_property(_font_synthesis_style_, property_value((on & 2) ? 0 : 1, d.important));
			add_parsed_property(_font_synthesis_small_caps_, property_value((on & 4) ? 0 : 1, d.important));
		}

		break;

		// stored as the percentage
		case _font_stretch_:
		{
			if(auto width = font_width_keyword(d.ident)) add_parsed_property(d.name, property_value(*width, d.important));
			if(d.val.type == PERCENTAGE && d.val.n.number >= 0) add_parsed_property(d.name, property_value(d.val.n.number, d.important));
		}

		break;

		default:
			return false;
		}

		return true;
	}
} // namespace yurba::html
