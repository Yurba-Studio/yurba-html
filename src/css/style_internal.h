#pragma once
#include "style.h"
#include "css_parser.h"
#include <map>
#include <optional>

namespace yurba::html
{
	// set while a -webkit-mask declaration is parsed: its clip may be text
	inline thread_local bool s_webkit_mask = false;

	// Set while a logical declaration is added, so its physical longhands are stored as logical ones.
	inline thread_local bool s_logical_declaration = false;

	// a declaration past the steps every property shares (add_property_impl)
	struct style::declaration
	{
			string_id name;
			const css_token_vector& value;
			const css_token& val;     // the only token of value, empty if there are more
			const std::string& ident; // val's keyword, aliases replaced
			const std::string& baseurl;
			bool important;
			document_container* container;
			int content_safe; // content_position_safe for "safe <position>"
	};

	// longhands of each shorthand, in style.cpp
	extern std::map<string_id, std::vector<string_id>> shorthands;

	bool has_var(const css_token_vector& tokens);
	bool has_env(const css_token_vector& tokens);
	// false: a name without a value or a fallback
	bool substitute_env(const css_token_vector& tokens, css_token_vector& out);
	bool parse_bg_image(const css_token& token, image& bg_image, document_container* container);
	bool parse_bg_position_size(const css_token_vector& tokens, int& index, css_length& x, css_length& y, css_size& size);
	bool parse_bg_size(const css_token_vector& tokens, int& index, css_size& size);
	bool parse_two_lengths(const css_token_vector& tokens, css_length len[2], int options);

	// a math function that gives a number becomes the NUMBER token of its value in buf, cut to the range as the standard
	// says, with f_percentage a PERCENTAGE too, with f_integer rounded; other tokens come back as they are
	const css_token& number_token(const css_token& tok, css_token& buf, int options, float min, float max);

	int parse_1234_lengths(const css_token_vector& tokens, css_length len[4], int options, css_values keywords = {});
	bool parse_border_width(const css_token& tok, css_length& width);
	bool parse_font_family(const css_token_vector& tokens, std::string& font_family);
	bool parse_font_weight(const css_token& tok, css_length& weight);
	int parse_font_variant_bits(string_id name, const css_token_vector& tokens);
	bool is_var_function(const css_token& tok);
	string_id physical_property(string_id name);
	string_id logical_rename(string_id name);
	std::optional<float> font_width_keyword(const std::string& ident);
	bool is_counter_style(const css_token& tok);
	bool parse_repeat_style(const css_token_vector& tokens, int& index, int& out);
	bool is_offset_path(const css_token_vector& tokens);
	bool is_offset_rotate(const css_token_vector& tokens);
	bool parse_grid_line(css_token_vector& tokens);
	int parse_mask_composite(const std::string& ident);
	bool parse_position_axis(const css_token_vector& tokens, bool x_axis, css_length& out);
	bool is_logical_declaration(string_id name);
	bool parse_border_helper(const css_token_vector& tokens, document_container* container, css_length& width, border_style& style,
	                         web_color& color);

	// returns the number of values, 0 on error
	template<class T, class... Args>
	int parse_1234_values(const css_token_vector& tokens, T result[4], bool (*parse)(const css_token&, T&, Args...), Args... args)
	{
		if(tokens.size() > 4)
		{
			return 0;
		}

		for(size_t i = 0; i < tokens.size(); i++)
		{
			if(!parse(tokens[i], result[i], args...))
			{
				return 0;
			}
		}

		return static_cast<int>(tokens.size());
	}

	template<class T>
	void style::keyword_property(string_id name, const T& keyword, bool important)
	{
		auto atomic_properties = at(shorthands, name);
		if(!atomic_properties.empty())
		{
			for(auto atomic : atomic_properties)
			{
				keyword_property(atomic, keyword, important);
			}
		}
		else
		{
			add_parsed_property(name, property_value(keyword, important));
		}
	}

	template<class T>
	void style::add_four_properties(string_id top_name, T val[4], int n, bool important)
	{
		// the four ids are consecutive in trbl order
		string_id top = top_name;
		auto right = static_cast<string_id>(top_name + 1);
		auto bottom = static_cast<string_id>(top_name + 2);
		auto left = static_cast<string_id>(top_name + 3);

		// n      4 3 2 1
		// top    0 0 0 0  0
		// right  1 1 1 0  n>1
		// bottom 2 2 0 0  n/3*2
		// left   3 1 1 0  n/2+n/4

		add_parsed_property(top, property_value(val[0], important));
		add_parsed_property(right, property_value(val[n > 1], important));
		add_parsed_property(bottom, property_value(val[n / 3 * 2], important));
		add_parsed_property(left, property_value(val[n / 2 + n / 4], important));
	}
} // namespace yurba::html
