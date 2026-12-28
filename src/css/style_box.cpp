#include "style.h"
#include "css_parser.h"
#include "html.h"
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	void style::parse_size(string_id name, const css_token& val, bool important)
	{
		// predefined 1..4 are min-content to stretch; 0 is auto, for the max- ones none. The -webkit-/-moz- fill keywords
		// mean stretch
		constexpr auto auto_val = split_css_values<10>("auto;min-content;max-content;fit-content;stretch;-webkit-fill-available;"
		                                               "-moz-available;-webkit-min-content;-webkit-max-content;-webkit-fit-content");
		constexpr auto none_val = split_css_values<10>("none;min-content;max-content;fit-content;stretch;-webkit-fill-available;"
		                                               "-moz-available;-webkit-min-content;-webkit-max-content;-webkit-fit-content");
		const bool max = is_one_of(name, _max_width_, _max_height_);

		css_length length;
		if(val.type == CV_FUNCTION && lowcase(val.name()) == "calc-size")
		{
			if(length.from_calc_size(val, max)) add_parsed_property(name, property_value(length, important));
			return;
		}

		if(!length.from_token(val, f_length_percentage | f_positive, max ? css_values(none_val) : css_values(auto_val))) return;

		if(length.is_predefined() && length.predef() > 6)
			length.predef(length.predef() - 6);
		else if(length.is_predefined() && length.predef() > width_stretch)
			length.predef(width_stretch);

		add_parsed_property(name, property_value(length, important));
	}

	void style::parse_contain(const css_token_vector& value, bool important)
	{
		int bits = 0;
		bool ok = !value.empty();

		for(const auto& tok : value)
		{
			if(tok.type != IDENT)
			{
				ok = false;
				break;
			}

			std::string kw = lowcase(tok.ident());
			int bit = 0;

			if(kw == "none" || kw == "strict" || kw == "content")
			{
				if(value.size() != 1)
				{
					ok = false;
					break;
				}

				bits = kw == "none"     ? 0
				       : kw == "strict" ? contain_size | contain_layout | contain_style | contain_paint
				                        : contain_layout | contain_style | contain_paint;
				continue;
			}

			if(kw == "size")
				bit = contain_size;
			else if(kw == "inline-size")
				bit = contain_inline_size;
			else if(kw == "layout")
				bit = contain_layout;
			else if(kw == "style")
				bit = contain_style;
			else if(kw == "paint")
				bit = contain_paint;

			if(!bit || (bits & bit) || ((bit & (contain_size | contain_inline_size)) && (bits & (contain_size | contain_inline_size))))
			{
				ok = false;
				break;
			}

			bits |= bit;
		}

		if(ok) add_parsed_property(_contain_, property_value(bits, important));
	}

	// remembered sizes aren't kept, so auto <length> uses the length
	void style::parse_contain_intrinsic(string_id name, const css_token_vector& value, bool important)
	{
		std::vector<css_length> sizes;
		std::vector<int> autos;
		bool ok = true;
		bool have_auto = false;

		for(const auto& tok : value)
		{
			if(tok.ident() == "auto" && !have_auto)
			{
				have_auto = true;
				continue;
			}

			autos.push_back(have_auto ? 1 : 0);

			css_length len;
			if(tok.ident() == "none")
			{
				len = css_length::predef_value(0);
			}
			else if(!len.from_token(tok, f_length | f_positive))
			{
				ok = false;
				break;
			}

			sizes.push_back(len);
			have_auto = false;
		}

		if(have_auto || sizes.empty()) ok = false;
		if(name != _contain_intrinsic_size_ && sizes.size() != 1) ok = false;
		if(sizes.size() > 2) ok = false;
		if(!ok) return;

		if(name == _contain_intrinsic_size_)
		{
			add_parsed_property(_contain_intrinsic_width_, property_value(sizes[0], important));
			add_parsed_property(_contain_intrinsic_height_, property_value(sizes.back(), important));
			add_parsed_property(_contain_intrinsic_inline_size_, property_value(autos[0], important));
			add_parsed_property(_contain_intrinsic_block_size_, property_value(autos.back(), important));
		}
		else
		{
			add_parsed_property(name, property_value(sizes[0], important));
			add_parsed_property(name == _contain_intrinsic_width_ ? _contain_intrinsic_inline_size_ : _contain_intrinsic_block_size_,
			                    property_value(autos[0], important));
		}
	}

	void style::parse_columns(const css_token_vector& value, bool important)
	{
		if(value.size() > 2) return;

		css_token width(IDENT, std::string("auto"));
		css_token count(IDENT, std::string("auto"));
		bool has_width = false;
		bool has_count = false;
		bool ok = true;

		for(const auto& item : value)
		{
			css_token buf;
			const css_token& tok = number_token(item, buf, f_integer, 1, css_max_number);

			if(tok.type == NUMBER && tok.n.number_type == css_number_integer && tok.n.number >= 1 && !has_count)
			{
				count = tok;
				has_count = true;
			}
			else if(tok.ident() == "auto")
			{
				// auto fills the first free one.
			}
			else if(!has_width && css_length().from_token(tok, f_length | f_positive))
			{
				width = tok;
				has_width = true;
			}
			else
			{
				ok = false;
			}
		}

		if(!ok) return;

		add_length_property(_column_width_, width, split_css_values<1>("auto"), f_length | f_positive, important);
		add_length_property(_column_count_, count, split_css_values<1>("auto"), f_integer | f_positive, important);
	}

	namespace
	{
		// where a side's longhand is after the one of the top side
		enum side_offset
		{
			side_top,
			side_right,
			side_bottom,
			side_left
		};

		// the side a scroll-margin-* or scroll-padding-* longhand sets; the logical ones map to horizontal-tb sides
		side_offset scroll_side(string_id name)
		{
			switch(name)
			{
			case _scroll_margin_right_:
			case _scroll_padding_right_:
			case _scroll_margin_inline_end_:
			case _scroll_padding_inline_end_:
				return side_right;

			case _scroll_margin_bottom_:
			case _scroll_padding_bottom_:
			case _scroll_margin_block_end_:
			case _scroll_padding_block_end_:
				return side_bottom;

			case _scroll_margin_left_:
			case _scroll_padding_left_:
			case _scroll_margin_inline_start_:
			case _scroll_padding_inline_start_:
				return side_left;

			default:
				return side_top;
			}
		}
	} // namespace

	void style::parse_scroll_sides(string_id name, const css_token_vector& value, bool important)
	{
		css_length len[4];
		const bool margin = name >= _scroll_margin_ && name <= _scroll_margin_inline_end_;
		const string_id top = margin ? _scroll_margin_top_ : _scroll_padding_top_;
		const int options = margin ? f_length : f_length_percentage | f_positive;
		constexpr auto auto_val = split_css_values<1>("auto");
		const css_values keywords = margin ? css_values() : css_values(auto_val);

		switch(name)
		{
		case _scroll_margin_:
		case _scroll_padding_:
			if(int n = parse_1234_lengths(value, len, options, keywords)) add_four_properties(top, len, n, important);
			break;

		case _scroll_margin_block_:
		case _scroll_padding_block_:
		case _scroll_margin_inline_:
		case _scroll_padding_inline_:
		{
			int n = parse_1234_lengths(value, len, options, keywords);
			if(n == 1 || n == 2)
			{
				const bool inline_axis = is_one_of(name, _scroll_margin_inline_, _scroll_padding_inline_);

				add_parsed_property(string_id(top + (inline_axis ? side_left : side_top)), property_value(len[0], important));
				add_parsed_property(string_id(top + (inline_axis ? side_right : side_bottom)), property_value(len[n - 1], important));
			}
		}

		break;

		default:
		{
			css_length l;
			if(value.size() == 1 && l.from_token(value[0], options, keywords))
			{
				add_parsed_property(string_id(top + scroll_side(name)), property_value(l, important));
			}
		}

		break;
		}
	}

	bool style::add_box(const declaration& d)
	{
		css_length len[4];

		switch(d.name)
		{
		case _z_index_:
		{
			constexpr auto auto_val = split_css_values<1>("auto");
			add_length_property(d.name, d.val, auto_val, f_integer, d.important);
			break;
		}

		case _left_:
		case _right_:
		case _top_:
		case _bottom_:
		case _margin_left_:
		case _margin_right_:
		case _margin_top_:
		case _margin_bottom_:
		{
			constexpr auto auto_val = split_css_values<1>("auto");
			add_length_property(d.name, d.val, auto_val, f_length_percentage, d.important);
			break;
		}

		case _width_:
		case _height_:
		case _min_width_:
		case _min_height_:
		case _max_width_:
		case _max_height_:
			parse_size(d.name, d.val, d.important);
			break;

		case _margin_inline_:
		case _margin_block_:
		{
			constexpr auto auto_val = split_css_values<1>("auto");
			int n = parse_1234_lengths(d.value, len, f_length_percentage, auto_val);
			if(n == 1 || n == 2)
			{
				bool inl = d.name == _margin_inline_;

				add_parsed_property(inl ? _margin_left_ : _margin_top_, property_value(len[0], d.important));
				add_parsed_property(inl ? _margin_right_ : _margin_bottom_, property_value(len[n - 1], d.important));
			}
		}

		break;

		case _margin_:
		{
			constexpr auto auto_val = split_css_values<1>("auto");
			if(int n = parse_1234_lengths(d.value, len, f_length_percentage, auto_val))
			{
				add_four_properties(_margin_top_, len, n, d.important);
			}
		}

		break;

		case _inset_inline_:
		case _inset_block_:
		{
			constexpr auto auto_val = split_css_values<1>("auto");
			int n = parse_1234_lengths(d.value, len, f_length_percentage, auto_val);
			if(n == 1 || n == 2)
			{
				bool inl = d.name == _inset_inline_;

				add_parsed_property(inl ? _left_ : _top_, property_value(len[0], d.important));
				add_parsed_property(inl ? _right_ : _bottom_, property_value(len[n - 1], d.important));
			}
		}

		break;

		case _inset_:
		{
			constexpr auto auto_val = split_css_values<1>("auto");
			if(int n = parse_1234_lengths(d.value, len, f_length_percentage, auto_val))
			{
				add_four_properties(_top_, len, n, d.important);
			}
		}

		break;

		case _padding_left_:
		case _padding_right_:
		case _padding_top_:
		case _padding_bottom_:
			add_length_property(d.name, d.val, css_values(), f_length_percentage | f_positive, d.important);
			break;

		case _padding_inline_:
		case _padding_block_:
		{
			int n = parse_1234_lengths(d.value, len, f_length_percentage | f_positive);
			if(n == 1 || n == 2)
			{
				bool inl = d.name == _padding_inline_;

				add_parsed_property(inl ? _padding_left_ : _padding_top_, property_value(len[0], d.important));
				add_parsed_property(inl ? _padding_right_ : _padding_bottom_, property_value(len[n - 1], d.important));
			}
		}

		break;

		case _padding_:
			if(int n = parse_1234_lengths(d.value, len, f_length_percentage | f_positive))
			{
				add_four_properties(_padding_top_, len, n, d.important);
			}

			break;

		case _outline_offset_:
			add_length_property(d.name, d.val, css_values(), f_length, d.important);
			break;

		// 0 is 100%
		case _zoom_:
		{
			css_token buf;
			const css_token& val = number_token(d.val, buf, f_number | f_percentage, 0, css_max_number);

			if(val.type == NUMBER || val.type == PERCENTAGE)
			{
				float v = val.type == PERCENTAGE ? val.n.number / 100.0f : val.n.number;
				if(v >= 0) add_parsed_property(d.name, property_value(v == 0 ? 1.0f : std::min(v, 100.0f), d.important));
			}
			else if(d.val.type == IDENT && (d.val.ident() == "normal" || d.val.ident() == "reset"))
			{
				add_parsed_property(d.name, property_value(1.0f, d.important));
			}
		}

		break;

		// 4 lengths from the border box's top left, auto as predefined; commas are optional
		case _clip_:
			if(d.value.size() == 1 && d.value[0].ident() == "auto")
			{
				add_parsed_property(d.name, property_value(length_vector(), d.important));
			}
			else if(d.value.size() == 1 && d.value[0].type == CV_FUNCTION && lowcase(d.value[0].name()) == "rect")
			{
				std::vector<css_length> edges;
				bool ok = true;

				for(const auto& t : d.value[0].value)
				{
					if(t.type == WHITESPACE || t.ch == ',') continue;

					css_length l;
					if(t.ident() == "auto")
						l = css_length::predef_value(0);
					else if(!l.from_token(t, f_length))
						ok = false;

					edges.push_back(l);
				}

				if(ok && edges.size() == 4) add_parsed_property(d.name, property_value(length_vector(edges), d.important));
			}

			break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_overflow(const declaration& d)
	{
		switch(d.name)
		{
		case _overflow_:
		case _overflow_x_:
		case _overflow_y_:
			if(d.value.size() == 1 || (d.name == _overflow_ && d.value.size() == 2))
			{
				int values[2];
				bool ok = true;

				for(size_t i = 0; i < d.value.size(); i++)
				{
					std::string kw = d.value[i].ident();
					if(kw == "overlay") kw = "auto";

					auto index = css_values(overflow_strings).value_index(kw);
					ok = ok && index.has_value();
					if(index.has_value()) values[i] = *index;
				}

				if(!ok) break;

				if(d.value.size() == 1) values[1] = values[0];

				if(d.name != _overflow_y_) add_parsed_property(_overflow_x_, property_value(values[0], d.important));
				if(d.name != _overflow_x_)
					add_parsed_property(_overflow_y_, property_value(values[d.name == _overflow_ ? 1 : 0], d.important));
			}

			break;

		case _scroll_snap_type_:
		{
			int snap = 0;
			if(parse_scroll_snap_type(d.value, snap))
			{
				add_parsed_property(d.name, property_value(snap, d.important));
			}
		}

		break;

		case _scroll_snap_align_:
		{
			int snap = 0;
			if(parse_scroll_snap_align(d.value, snap))
			{
				add_parsed_property(d.name, property_value(snap, d.important));
			}
		}

		break;

		case _scrollbar_color_:
		{
			if(d.ident == "auto")
			{
				add_parsed_property(_scrollbar_thumb_color_, property_value(scrollbar_color_auto, d.important));
				add_parsed_property(_scrollbar_track_color_, property_value(scrollbar_color_auto, d.important));
				break;
			}

			css_token_vector parts;
			for(const auto& t : d.value)
			{
				if(t.type != WHITESPACE) parts.push_back(t);
			}

			web_color thumb;
			web_color track;
			if(parts.size() == 2 && parse_color(parts[0], thumb, d.container) && parse_color(parts[1], track, d.container))
			{
				add_parsed_property(_scrollbar_thumb_color_, property_value(thumb, d.important));
				add_parsed_property(_scrollbar_track_color_, property_value(track, d.important));
			}

			break;
		}

		case _scrollbar_gutter_:
		{
			std::string all;

			for(const auto& t : d.value)
			{
				if(t.type == IDENT)
					all += (all.empty() ? "" : " ") + lowcase(t.ident());
				else if(t.type != WHITESPACE)
					all = "?";
			}

			if(all == "auto")
				add_parsed_property(d.name, property_value(scrollbar_gutter_auto, d.important));
			else if(all == "stable")
				add_parsed_property(d.name, property_value(scrollbar_gutter_stable, d.important));
			else if(all == "stable both-edges" || all == "both-edges stable")
				add_parsed_property(d.name, property_value(scrollbar_gutter_stable_both, d.important));

			break;
		}

		case _overscroll_behavior_:
			if(d.value.size() == 1 || d.value.size() == 2)
			{
				auto a = css_values(overscroll_behavior_strings).value_index(d.value[0].ident());
				auto b = css_values(overscroll_behavior_strings).value_index(d.value.back().ident());
				if(a && b)
				{
					add_parsed_property(_overscroll_behavior_x_, property_value(*a, d.important));
					add_parsed_property(_overscroll_behavior_y_, property_value(*b, d.important));
				}
			}

			break;

		case _scroll_margin_:
		case _scroll_padding_:
		case _scroll_margin_block_:
		case _scroll_margin_inline_:
		case _scroll_padding_block_:
		case _scroll_padding_inline_:
		case _scroll_margin_top_:
		case _scroll_margin_right_:
		case _scroll_margin_bottom_:
		case _scroll_margin_left_:
		case _scroll_margin_block_start_:
		case _scroll_margin_block_end_:
		case _scroll_margin_inline_start_:
		case _scroll_margin_inline_end_:
		case _scroll_padding_top_:
		case _scroll_padding_right_:
		case _scroll_padding_bottom_:
		case _scroll_padding_left_:
		case _scroll_padding_block_start_:
		case _scroll_padding_block_end_:
		case _scroll_padding_inline_start_:
		case _scroll_padding_inline_end_:
			parse_scroll_sides(d.name, d.value, d.important);
			break;

		case __webkit_line_clamp_:
		case _line_clamp_:
			if(!d.value.empty())
			{
				css_token buf;
				const auto& t = number_token(d.value[0], buf, f_integer, 1, css_max_number);

				// one property for both: lines * 2, +1 for line-clamp (no -webkit-box needed); 0 is none
				if(t.type == IDENT && lowcase(t.ident()) == "none" && d.value.size() == 1)
				{
					add_parsed_property(_line_clamp_, property_value(0, d.important));
				}
				else if(t.type == NUMBER && t.n.number_type == css_number_integer && t.n.number >= 1 &&
				        (d.value.size() == 1 || (d.name == _line_clamp_ && d.value.size() == 2)))
				{
					int n = (int) std::min(t.n.number, 100000.0f);
					add_parsed_property(_line_clamp_, property_value(n * 2 + (d.name == _line_clamp_ ? 1 : 0), d.important));
				}
			}

			break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_containment(const declaration& d)
	{
		switch(d.name)
		{
		case _contain_:
			parse_contain(d.value, d.important);
			break;

		case _contain_intrinsic_width_:
		case _contain_intrinsic_height_:
		case _contain_intrinsic_size_:
			parse_contain_intrinsic(d.name, d.value, d.important);
			break;

		case _container_type_:
			parse_container_type(d.value, d.important);
			break;

		case _container_name_:
			parse_container_name(d.value, d.important);
			break;

		case _container_:
			parse_container(d.value, d.important);
			break;

		case _column_count_:
		{
			css_token buf;
			const css_token& val = number_token(d.val, buf, f_integer, 1, css_max_number);

			if(d.ident == "auto" || (val.type == NUMBER && val.n.number_type == css_number_integer && val.n.number >= 1))
			{
				add_length_property(d.name, val, split_css_values<1>("auto"), f_integer | f_positive, d.important);
			}
		}

		break;

		case _column_width_:
			add_length_property(d.name, d.val, split_css_values<1>("auto"), f_length | f_positive, d.important);
			break;

		case _columns_:
			parse_columns(d.value, d.important);
			break;

		// aliases of break-*, always meaning page
		case _page_break_inside_:
			if(d.ident == "auto" || d.ident == "avoid") add_property(_break_inside_, d.value, d.baseurl, d.important, d.container);
			break;

		case _page_break_before_:
		case _page_break_after_:
			if(is_one_of(d.ident, "auto", "avoid", "left", "right", "always"))
			{
				css_token_vector v{css_token(IDENT, d.ident == "always" ? std::string("page") : d.ident)};
				add_property(d.name == _page_break_before_ ? _break_before_ : _break_after_, v, d.baseurl, d.important, d.container);
			}

			break;

		default:
			return false;
		}

		return true;
	}
} // namespace yurba::html
