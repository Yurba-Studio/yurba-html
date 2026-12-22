#include "style.h"
#include "css_parser.h"
#include "html.h"
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	void style::parse_flex(const css_token_vector& tokens, bool important)
	{
		auto n = tokens.size();
		if(n > 3)
		{
			return;
		}

		const auto& a = at(tokens, 0);
		const auto& b = at(tokens, 1);
		const auto& c = at(tokens, 2);

		struct flex
		{
				float m_grow = 1;
				float m_shrink = 1;
				// 0%, not 0px: an indefinite-height column treats it as content
				css_length m_basis = css_length(0, css_units_percentage);

				bool grow(const css_token& tok)
				{
					css_token buf;
					const css_token& val = number_token(tok, buf, f_number, 0, css_max_number);
					if(val.type != NUMBER || val.n.number < 0)
					{
						return false;
					}

					m_grow = val.n.number;
					return true;
				}

				bool shrink(const css_token& tok)
				{
					css_token buf;
					const css_token& val = number_token(tok, buf, f_number, 0, css_max_number);
					if(val.type != NUMBER || val.n.number < 0)
					{
						return false;
					}

					m_shrink = val.n.number;
					return true;
				}

				// a unitless zero is a flex factor unless two factors precede it
				bool basis(const css_token& tok, bool unitless_zero_allowed = false)
				{
					if(!unitless_zero_allowed and tok.type == NUMBER and pixel_t(tok.n.number) == 0_px)
					{
						return false;
					}

					if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "calc-size") return m_basis.from_calc_size(tok, false, true);

					return m_basis.from_token(tok, f_length_percentage | f_positive, flex_basis_strings);
				}
		};

		flex flex;

		if(n == 1)
		{
			string_id ident = _id(a.ident());
			if(is_one_of(ident, _initial_, _auto_, _none_))
			{
				css_length _auto = css_length::predef_value(flex_basis_auto);

				switch(ident)
				{
				case _initial_:
					flex = {0, 1, _auto};
					break;

				case _auto_:
					flex = {1, 1, _auto};
					break;

				case _none_:
					flex = {0, 0, _auto};
					break;

				default:;
				}
			}
			else
			{
				bool ok = flex.grow(a) || flex.basis(a);
				if(!ok)
				{
					return;
				}
			}
		}
		else if(n == 2)
		{
			bool ok = (flex.grow(a) && (flex.shrink(b) || flex.basis(b))) || (flex.basis(a) && flex.grow(b));

			if(!ok)
			{
				return;
			}
		}
		else
		{
			bool ok = (flex.grow(a) && flex.shrink(b) && flex.basis(c, true)) || (flex.basis(a) && flex.grow(b) && flex.shrink(c));

			if(!ok)
			{
				return;
			}
		}

		add_parsed_property(_flex_grow_, property_value(flex.m_grow, important));
		add_parsed_property(_flex_shrink_, property_value(flex.m_shrink, important));
		add_parsed_property(_flex_basis_, property_value(flex.m_basis, important));
	}

	void style::parse_flex_flow(const css_token_vector& tokens, bool important)
	{
		int flex_direction = flex_direction_row;
		int flex_wrap = flex_wrap_nowrap;

		bool direction_found = false;
		bool wrap_found = false;

		for(const auto& token : tokens)
		{
			if(!direction_found && parse_keyword(token, flex_direction, flex_direction_strings))
			{
				direction_found = true;
			}
			else if(!wrap_found && parse_keyword(token, flex_wrap, flex_wrap_strings))
			{
				wrap_found = true;
			}
			else
			{
				return;
			}
		}

		add_parsed_property(_flex_direction_, property_value(flex_direction, important));
		add_parsed_property(_flex_wrap_, property_value(flex_wrap, important));
	}

	void style::parse_align_self(string_id name, const css_token_vector& tokens, bool important)
	{
		auto n = tokens.size();
		if(n > 2)
		{
			return;
		}
		if(tokens[0].type != IDENT || (n == 2 && tokens[1].type != IDENT))
		{
			return;
		}

		std::string a = tokens[0].ident();

		if(name == _align_items_ && a == "auto")
		{
			return;
		}
		if((name == _align_items_ || name == _align_self_) && (a == "left" || a == "right"))
		{
			return;
		}
		if((name == _align_items_ || name == _justify_items_) && (a == "anchor-center" || (n == 2 && tokens[1].ident() == "anchor-center")))
		{
			return;
		}

		if(n == 1)
		{
			auto idx = css_values(flex_align_items_strings).value_index(a);
			if(idx.has_value())
			{
				add_parsed_property(name, property_value(*idx, important));
			}

			return;
		}

		std::string b = tokens[1].ident();

		if(a == "baseline")
		{
			std::swap(a, b);
		}
		if(b == "baseline" && is_one_of(a, "first", "last"))
		{
			int idx = flex_align_items_baseline | (a == "first" ? flex_align_items_first : flex_align_items_last);
			add_parsed_property(name, property_value(idx, important));
			return;
		}

		if(b == "anchor-center" && is_one_of(a, "safe", "unsafe"))
		{
			add_parsed_property(
				name, property_value(flex_align_items_anchor_center | (a == "safe" ? flex_align_items_safe : flex_align_items_unsafe),
			                         important));
			return;
		}

		if((name == _justify_self_ || name == _justify_items_) && is_one_of(b, "left", "right") && is_one_of(a, "safe", "unsafe"))
		{
			const int pos = b == "left" ? flex_align_items_left : flex_align_items_right;
			add_parsed_property(name, property_value(pos | (a == "safe" ? flex_align_items_safe : flex_align_items_unsafe), important));
			return;
		}

		auto idx = css_values(self_position_strings).value_index(b);
		if(idx.has_value() && is_one_of(a, "safe", "unsafe"))
		{
			int value = (*idx + flex_align_items_center) | (a == "safe" ? flex_align_items_safe : flex_align_items_unsafe);
			add_parsed_property(name, property_value(value, important));
		}
	}

	// stored as width/height, 0 meaning auto
	void style::parse_aspect_ratio(const css_token_vector& value, bool important)
	{
		float ratio = 0;
		bool ok = false;
		bool with_auto = false;
		size_t i = 0;

		if(i < value.size() && value[i].ident() == "auto")
		{
			i++;
			with_auto = true;
		}

		// a number, or a math function that gives one: calc(var(--cell) * var(--columns)) / calc(...)
		auto number = [](const css_token& t, float& out)
		{
			if(t.type == NUMBER)
			{
				out = t.n.number;
				return true;
			}

			if(t.type != CV_FUNCTION || !calc_expr::is_math_function(t.name())) return false;

			auto expr = calc_expr::parse(t.name(), t.value);
			if(!expr || expr->type() != calc_expr::t_number) return false;

			out = expr->eval([](float v, css_units) { return v; });
			return out == out;
		};

		float w = 0;
		float h = 1;
		if(i < value.size() && number(value[i], w))
		{
			i++;
			if(i + 1 < value.size() && value[i].ch == '/' && number(value[i + 1], h))
			{
				i += 2;
			}
			else
			{
				h = 1;
			}

			if(w > 0 && h > 0) ratio = w / h;
			ok = true;
		}
		else if(i == 1)
		{
			ok = true;
		}

		if(i < value.size() && value[i].ident() == "auto")
		{
			i++;
			with_auto = true;
		}

		if(ok && i == value.size())
		{
			// negative means auto <ratio>
			add_parsed_property(_aspect_ratio_, property_value(with_auto ? -ratio : ratio, important));
		}
	}

	bool style::add_flex(const declaration& d)
	{
		switch(d.name)
		{
		case _flex_:
			parse_flex(d.value, d.important);
			break;

		case _aspect_ratio_:
			parse_aspect_ratio(d.value, d.important);
			break;

		case _flex_grow_:
		case _flex_shrink_:
		{
			css_token buf;
			const css_token& val = number_token(d.val, buf, f_number, 0, css_max_number);
			if(val.type == NUMBER && val.n.number >= 0)
			{
				add_parsed_property(d.name, property_value(val.n.number, d.important));
			}
		}

		break;

		case _flex_basis_:
			if(d.val.type == CV_FUNCTION && lowcase(d.val.name()) == "calc-size")
			{
				css_length length;
				if(length.from_calc_size(d.val, false, true)) add_parsed_property(d.name, property_value(length, d.important));
				break;
			}

			add_length_property(d.name, d.val, flex_basis_strings, f_length_percentage | f_positive, d.important);
			break;

		case _flex_flow_:
			parse_flex_flow(d.value, d.important);
			break;

		case _row_gap_:
		case _column_gap_:
		case _grid_row_gap_:
		case _grid_column_gap_:
		{
			css_length gap;
			if(gap.from_token(d.val, f_length_percentage | f_positive, split_css_values<1>("normal")))
			{
				add_parsed_property(d.name == _grid_row_gap_ ? _row_gap_ : (d.name == _grid_column_gap_ ? _column_gap_ : d.name),
				                    property_value(gap, d.important));
			}
		}

		break;

		case _gap_:
		case _grid_gap_:
			if(d.value.size() == 1 || d.value.size() == 2)
			{
				css_length gaps[2];
				bool ok = true;

				for(size_t i = 0; i < d.value.size(); i++)
				{
					ok = ok && gaps[i].from_token(d.value[i], f_length_percentage | f_positive, split_css_values<1>("normal"));
				}

				if(ok)
				{
					if(d.value.size() == 1) gaps[1] = gaps[0];

					add_parsed_property(_row_gap_, property_value(gaps[0], d.important));
					add_parsed_property(_column_gap_, property_value(gaps[1], d.important));
				}
			}

			break;

		case _align_items_:
		case _align_self_:
		case _justify_items_:
		case _justify_self_:
			parse_align_self(d.name, d.value, d.important);
			break;

		case _place_items_:
		case _place_self_:
		case _place_content_:
			parse_place(d.name, d.value, d.important);
			break;

		case _order_:
		{
			css_token buf;
			const css_token& val = number_token(d.val, buf, f_integer, -css_max_number, css_max_number);
			if(val.type == NUMBER && val.n.number_type == css_number_integer)
			{
				add_parsed_property(d.name, property_value(static_cast<int>(clamp_number(val.n.number)), d.important));
			}
		}

		break;

		case __webkit_box_flex_:
		{
			css_token buf;
			const css_token& val = number_token(d.val, buf, f_number, 0, css_max_number);
			if(val.type == NUMBER) add_parsed_property(d.name, property_value(val.n.number, d.important));
		}

		break;

		case __webkit_box_ordinal_group_:
		{
			css_token buf;
			const css_token& val = number_token(d.val, buf, f_integer, 1, css_max_number);
			if(val.type == NUMBER && val.n.number_type == css_number_integer && val.n.number >= 1)
			{
				add_parsed_property(d.name, property_value((int) clamp_number(val.n.number), d.important));
			}
		}

		break;

		default:
			return false;
		}

		return true;
	}
} // namespace yurba::html
