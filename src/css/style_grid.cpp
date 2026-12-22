#include "html.h"
#include "css_animation.h"
#include <cstring>
#include "style.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	static std::vector<css_token_vector> split_by_slash(const css_token_vector& tokens)
	{
		std::vector<css_token_vector> parts(1);
		for(const auto& tok : tokens)
		{
			if(tok.ch == '/')
			{
				parts.emplace_back();
			}
			else
			{
				parts.back().push_back(tok);
			}
		}

		return parts;
	}

	// A lone <custom-ident> start value is copied to the omitted grid-*-end.
	static bool is_grid_custom_ident(const css_token_vector& tokens)
	{
		if(tokens.size() != 1 || tokens[0].type != IDENT) return false;

		std::string id = lowcase(tokens[0].name());
		return id != "auto" && id != "span";
	}

	static const css_token_vector& grid_auto_tokens()
	{
		static const css_token_vector tokens = {css_token(IDENT, "auto")};
		return tokens;
	}

	static bool parse_container_names(const css_token_vector& tokens, std::vector<std::string>& names)
	{
		names.clear();
		for(const auto& tok : tokens)
		{
			if(tok.type == WHITESPACE)
			{
				continue;
			}
			if(tok.type != IDENT)
			{
				return false;
			}

			names.push_back(tok.str());
		}

		if(names.size() == 1 && names[0] == "none")
		{
			names.clear();
			return true;
		}

		return !names.empty() && std::none_of(names.begin(), names.end(), [](const std::string& n) { return n == "none"; });
	}

	void style::parse_container_name(const css_token_vector& tokens, bool important)
	{
		std::vector<std::string> names;
		if(parse_container_names(tokens, names))
		{
			add_parsed_property(_container_name_, property_value(names, important));
		}
	}

	void style::parse_container(const css_token_vector& tokens, bool important)
	{
		auto parts = split_by_slash(tokens);
		if(parts.empty() || parts.size() > 2)
		{
			return;
		}

		std::vector<std::string> names;
		if(!parse_container_names(parts[0], names))
		{
			return;
		}

		int type = container_type_normal;
		int scroll_state = 0;
		if(parts.size() == 2 && !container_type_value(parts[1], type, scroll_state))
		{
			return;
		}

		add_parsed_property(_container_name_, property_value(names, important));
		add_parsed_property(_container_type_, property_value(type, important));
		add_parsed_property(_container_scroll_state_, property_value(scroll_state, important));
	}

	// normal | [ size | inline-size ] || scroll-state; scroll-state is kept apart, the engine has no such queries
	bool style::container_type_value(const css_token_vector& tokens, int& type, int& scroll_state)
	{
		type = container_type_normal;
		scroll_state = 0;
		bool sized = false;
		bool normal = false;

		for(const auto& tok : tokens)
		{
			if(tok.type == WHITESPACE) continue;

			const std::string word = tok.ident();
			auto index = css_values(container_type_strings).value_index(word);

			if(word == "scroll-state" && !scroll_state)
				scroll_state = 1;
			else if(word == "normal" && !normal && !sized && !scroll_state)
				normal = true;
			else if(index && *index != container_type_normal && !sized && !normal)
			{
				sized = true;
				type = *index;
			}
			else
				return false;
		}

		return (normal || sized || scroll_state) && !(normal && (sized || scroll_state));
	}

	void style::parse_container_type(const css_token_vector& tokens, bool important)
	{
		int type;
		int scroll_state;
		if(!container_type_value(tokens, type, scroll_state)) return;

		add_parsed_property(_container_type_, property_value(type, important));
		add_parsed_property(_container_scroll_state_, property_value(scroll_state, important));
	}

	// a grid line is auto, a name, or an integer and a name with span before or after them; calc() is folded
	bool parse_grid_line(css_token_vector& tokens)
	{
		if(tokens.empty() || tokens.size() > 3) return false;
		if(tokens.size() == 1 && tokens[0].ident() == "auto") return true;

		int numbers = 0;
		int names = 0;
		bool span = false;

		for(size_t i = 0; i < tokens.size(); i++)
		{
			css_token& tok = tokens[i];
			if(tok.type == CV_FUNCTION)
			{
				css_length l;
				if(!l.from_token(tok, f_integer)) return false;

				const float value = l.calc() ? l.calc()->eval([](float v, css_units) { return v; }) : l.val();
				const int number = static_cast<int>(std::lround(value));
				tok = css_token(NUMBER, static_cast<float>(number), css_number_integer, std::to_string(number));
			}

			if(tok.type == IDENT)
			{
				if(tok.ident() == "span")
				{
					if(span || (i != 0 && i + 1 != tokens.size())) return false;
					span = true;
				}
				else if(tok.ident() == "auto")
					return false;
				else
					names++;
			}
			else
			{
				if(tok.type != NUMBER || tok.n.number_type != css_number_integer || tok.n.number == 0) return false;
				numbers++;
			}
		}

		if(span && std::ranges::any_of(tokens, [](const css_token& t) { return t.type == NUMBER && t.n.number < 0; })) return false;

		return numbers < 2 && names < 2 && numbers + names > 0;
	}

	void style::parse_grid_placement(string_id name, const css_token_vector& tokens, bool important)
	{
		auto parts = split_by_slash(tokens);
		for(auto& part : parts)
		{
			if(!parse_grid_line(part)) return;
		}

		auto value_or_default = [&](size_t idx, size_t from) -> const css_token_vector&
		{
			if(idx < parts.size()) return parts[idx];
			if(is_grid_custom_ident(parts[from])) return parts[from];
			return grid_auto_tokens();
		};

		switch(name)
		{
		case _grid_row_:
		case _grid_column_:
		{
			if(parts.size() > 2) return;

			string_id start = name == _grid_row_ ? _grid_row_start_ : _grid_column_start_;
			string_id end = name == _grid_row_ ? _grid_row_end_ : _grid_column_end_;

			add_parsed_property(start, property_value(parts[0], important));
			add_parsed_property(end, property_value(value_or_default(1, 0), important));
		}

		break;

		case _grid_area_:
			if(parts.size() > 4) return;

			add_parsed_property(_grid_row_start_, property_value(parts[0], important));
			add_parsed_property(_grid_column_start_, property_value(value_or_default(1, 0), important));
			add_parsed_property(_grid_row_end_, property_value(value_or_default(2, 0), important));
			add_parsed_property(_grid_column_end_,
			                    property_value(parts.size() > 3 ? parts[3] : value_or_default(3, parts.size() > 1 ? 1 : 0), important));
			break;

		default:
			if(parts.size() != 1) return;

			add_parsed_property(name, property_value(parts[0], important));
			break;
		}
	}

	// [ <offset-position>? [ <offset-path> [ <offset-distance> || <offset-rotate> ]? ]? ]! [ / <offset-anchor> ]?
	void style::parse_offset(const css_token_vector& tokens, bool important)
	{
		auto parts = split_by_slash(tokens);
		if(parts.size() > 2 || parts[0].empty()) return;

		const auto& list = parts[0];
		const int n = static_cast<int>(list.size());
		int i = 0;
		css_length x;
		css_length y;
		property_value position(initial(), important);
		property_value path(initial(), important);
		property_value distance(initial(), important);
		property_value rotate(initial(), important);
		property_value anchor(initial(), important);

		if(is_one_of(list[0].ident(), "auto", "normal"))
		{
			position = property_value(css_token_vector{list[0]}, important);
			i = 1;
		}
		else if(parse_bg_position(list, i, x, y, true))
		{
			position = property_value(length_vector{x, y}, important);
		}

		css_token_vector path_tokens;
		css_token_vector rotate_tokens;

		while(i < n)
		{
			path_tokens.push_back(list[i]);
			if(!is_offset_path(path_tokens))
			{
				path_tokens.pop_back();
				break;
			}

			i++;
		}

		if(!path_tokens.empty())
		{
			path = property_value(path_tokens, important);
			bool has_distance = false;

			for(; i < n; i++)
			{
				css_length l;
				if(!has_distance && l.from_token(list[i], f_length_percentage))
				{
					has_distance = true;
					distance = property_value(l, important);
				}
				else
					rotate_tokens.push_back(list[i]);
			}

			if(!rotate_tokens.empty())
			{
				if(!is_offset_rotate(rotate_tokens)) return;
				rotate = property_value(rotate_tokens, important);
			}
		}

		if(i < n) return;

		if(parts.size() == 2)
		{
			int at = 0;
			if(parts[1].size() == 1 && parts[1][0].ident() == "auto")
				anchor = property_value(parts[1], important);
			else if(parse_bg_position(parts[1], at, x, y, true) && at == static_cast<int>(parts[1].size()))
				anchor = property_value(length_vector{x, y}, important);
			else
				return;
		}

		add_parsed_property(_offset_position_, position);
		add_parsed_property(_offset_path_, path);
		add_parsed_property(_offset_distance_, distance);
		add_parsed_property(_offset_rotate_, rotate);
		add_parsed_property(_offset_anchor_, anchor);
	}

	bool style::parse_grid_template(const css_token_vector& tokens, bool important)
	{
		css_token_vector none = {css_token(IDENT, "none")};
		if(tokens.size() == 1 && tokens[0].ident() == "none")
		{
			add_parsed_property(_grid_template_rows_, property_value(none, important));
			add_parsed_property(_grid_template_columns_, property_value(none, important));
			add_parsed_property(_grid_template_areas_, property_value(none, important));
			return true;
		}

		auto parts = split_by_slash(tokens);
		if(parts.empty() || parts.size() > 2) return false;

		bool has_strings = std::any_of(parts[0].begin(), parts[0].end(), [](const css_token& t) { return t.type == STRING; });
		if(has_strings)
		{
			css_token_vector rows;
			css_token_vector areas;
			const auto& row_part = parts[0];

			for(size_t i = 0; i < row_part.size(); i++)
			{
				const auto& tok = row_part[i];
				if(tok.type == STRING)
				{
					areas.push_back(tok);
					if(i + 1 < row_part.size() && row_part[i + 1].type != STRING && row_part[i + 1].type != SQUARE_BLOCK)
					{
						rows.push_back(row_part[++i]);
					}
					else
					{
						rows.push_back(css_token(IDENT, "auto"));
					}
				}
				else if(tok.type == SQUARE_BLOCK)
				{
					rows.push_back(tok);
				}
				else
				{
					return false; // track size without a string
				}
			}

			if(!grid_tracks_valid(rows, false) || (parts.size() > 1 && !grid_tracks_valid(parts[1], false))) return false;

			add_parsed_property(_grid_template_rows_, property_value(rows, important));
			add_parsed_property(_grid_template_areas_, property_value(areas, important));
			add_parsed_property(_grid_template_columns_, property_value(parts.size() > 1 ? parts[1] : none, important));
			return true;
		}

		if(parts.size() != 2 || parts[0].empty() || parts[1].empty()) return false;

		auto tracks_or_none = [](const css_token_vector& part)
		{
			return (part.size() == 1 && part[0].ident() == "none") || grid_tracks_valid(part, false);
		};

		if(!tracks_or_none(parts[0]) || !tracks_or_none(parts[1])) return false;

		add_parsed_property(_grid_template_rows_, property_value(parts[0], important));
		add_parsed_property(_grid_template_columns_, property_value(parts[1], important));
		add_parsed_property(_grid_template_areas_, property_value(none, important));
		return true;
	}

	void style::parse_grid(const css_token_vector& tokens, bool important)
	{
		css_token_vector none = {css_token(IDENT, "none")};
		auto parts = split_by_slash(tokens);

		auto find_auto_flow = [](const css_token_vector& part)
		{
			return std::any_of(part.begin(), part.end(), [](const css_token& t) { return t.ident() == "auto-flow"; });
		};

		if(parts.size() == 2 && (find_auto_flow(parts[0]) || find_auto_flow(parts[1])))
		{
			bool rows_flow = find_auto_flow(parts[0]);
			const auto& flow_part = rows_flow ? parts[0] : parts[1];
			int flow = rows_flow ? grid_auto_flow_row : grid_auto_flow_column;
			css_token_vector auto_size;

			for(const auto& tok : flow_part)
			{
				std::string id = tok.ident();
				if(id == "auto-flow") continue;
				if(id == "dense")
				{
					flow |= grid_auto_flow_dense;
					continue;
				}

				auto_size.push_back(tok);
			}

			if(auto_size.empty()) auto_size = grid_auto_tokens();

			const auto& other = rows_flow ? parts[1] : parts[0];
			bool other_ok = (other.size() == 1 && other[0].ident() == "none") || grid_tracks_valid(other, false);
			if(!other_ok || !grid_tracks_valid(auto_size, true)) return;

			add_parsed_property(_grid_auto_flow_, property_value(flow, important));
			add_parsed_property(_grid_template_areas_, property_value(none, important));

			if(rows_flow)
			{
				add_parsed_property(_grid_auto_rows_, property_value(auto_size, important));
				add_parsed_property(_grid_auto_columns_, property_value(grid_auto_tokens(), important));
				add_parsed_property(_grid_template_rows_, property_value(none, important));
				add_parsed_property(_grid_template_columns_, property_value(parts[1], important));
			}
			else
			{
				add_parsed_property(_grid_auto_columns_, property_value(auto_size, important));
				add_parsed_property(_grid_auto_rows_, property_value(grid_auto_tokens(), important));
				add_parsed_property(_grid_template_columns_, property_value(none, important));
				add_parsed_property(_grid_template_rows_, property_value(parts[0], important));
			}

			return;
		}

		if(!parse_grid_template(tokens, important)) return;

		add_parsed_property(_grid_auto_flow_, property_value(static_cast<int>(grid_auto_flow_row), important));
		add_parsed_property(_grid_auto_rows_, property_value(grid_auto_tokens(), important));
		add_parsed_property(_grid_auto_columns_, property_value(grid_auto_tokens(), important));
	}

	void style::parse_place(string_id name, const css_token_vector& tokens, bool important)
	{
		if(tokens.empty() || tokens.size() > 2) return;

		string_id align = name == _place_items_ ? _align_items_ : (name == _place_self_ ? _align_self_ : _align_content_);
		string_id justify = name == _place_items_ ? _justify_items_ : (name == _place_self_ ? _justify_self_ : _justify_content_);

		add_property(align, css_token_vector{tokens[0]}, "", important);
		add_property(justify, css_token_vector{tokens.size() > 1 ? tokens[1] : tokens[0]}, "", important);
	}

	bool style::add_grid(const declaration& d)
	{
		switch(d.name)
		{
		case _grid_template_columns_:
		case _grid_template_rows_:
		case _grid_auto_columns_:
		case _grid_auto_rows_:
			if(grid_tracks_valid(d.value, d.name == _grid_auto_columns_ || d.name == _grid_auto_rows_))
				add_parsed_property(d.name, property_value(d.value, d.important));
			break;

		case _grid_template_areas_:
		{
			bool ok = true;
			for(const auto& tok : d.value)
			{
				ok = ok && (tok.type == STRING || (d.value.size() == 1 && tok.ident() == "none"));
			}

			if(ok) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		case _grid_auto_flow_:
		{
			int flow = grid_auto_flow_row;
			bool ok = d.value.size() <= 2;

			for(const auto& tok : d.value)
			{
				std::string id = tok.ident();
				if(id == "column")
					flow |= grid_auto_flow_column;
				else if(id == "dense")
					flow |= grid_auto_flow_dense;
				else if(id != "row")
					ok = false;
			}

			if(ok) add_parsed_property(d.name, property_value(flow, d.important));
		}

		break;

		case _grid_row_start_:
		case _grid_row_end_:
		case _grid_column_start_:
		case _grid_column_end_:
		case _grid_area_:
		case _grid_row_:
		case _grid_column_:
			parse_grid_placement(d.name, d.value, d.important);
			break;

		case _grid_template_:
			parse_grid_template(d.value, d.important);
			break;

		case _grid_:
			parse_grid(d.value, d.important);
			break;

		default:
			return false;
		}

		return true;
	}
} // namespace yurba::html
