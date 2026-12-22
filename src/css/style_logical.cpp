#include "html.h"
#include "style.h"
#include "css_parser.h"
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	// logical properties are parsed as horizontal-tb physical ones, then stored as logical
	string_id physical_property(string_id name)
	{
		switch(name)
		{
		case _word_wrap_:
			return _overflow_wrap_;
		case __webkit_hyphens_:
			return _hyphens_;
		case __webkit_text_orientation_:
			return _text_orientation_;
		case _margin_inline_start_:
			return _margin_left_;
		case _margin_inline_end_:
			return _margin_right_;
		case _margin_block_start_:
			return _margin_top_;
		case _margin_block_end_:
			return _margin_bottom_;
		case _padding_inline_start_:
			return _padding_left_;
		case _padding_inline_end_:
			return _padding_right_;
		case _padding_block_start_:
			return _padding_top_;
		case _padding_block_end_:
			return _padding_bottom_;
		case _inset_inline_start_:
			return _left_;
		case _inset_inline_end_:
			return _right_;
		case _inset_block_start_:
			return _top_;
		case _inset_block_end_:
			return _bottom_;
		case _contain_intrinsic_inline_size_:
			return _contain_intrinsic_width_;
		case _contain_intrinsic_block_size_:
			return _contain_intrinsic_height_;
		case _border_inline_start_:
			return _border_left_;
		case _border_inline_end_:
			return _border_right_;
		case _border_block_start_:
			return _border_top_;
		case _border_block_end_:
			return _border_bottom_;
		case _border_inline_start_width_:
			return _border_left_width_;
		case _border_inline_start_style_:
			return _border_left_style_;
		case _border_inline_start_color_:
			return _border_left_color_;
		case _border_inline_end_width_:
			return _border_right_width_;
		case _border_inline_end_style_:
			return _border_right_style_;
		case _border_inline_end_color_:
			return _border_right_color_;
		case _border_block_start_width_:
			return _border_top_width_;
		case _border_block_start_style_:
			return _border_top_style_;
		case _border_block_start_color_:
			return _border_top_color_;
		case _border_block_end_width_:
			return _border_bottom_width_;
		case _border_block_end_style_:
			return _border_bottom_style_;
		case _border_block_end_color_:
			return _border_bottom_color_;
		case _inline_size_:
			return _width_;
		case _block_size_:
			return _height_;
		case _min_inline_size_:
			return _min_width_;
		case _min_block_size_:
			return _min_height_;
		case _overflow_inline_:
			return _overflow_x_;
		case _overflow_block_:
			return _overflow_y_;
		case _max_inline_size_:
			return _max_width_;
		case _max_block_size_:
			return _max_height_;
		default:
			return name;
		}
	}

	bool is_logical_declaration(string_id name)
	{
		switch(name)
		{
		case _margin_inline_:
		case _margin_block_:
		case _padding_inline_:
		case _padding_block_:
		case _inset_inline_:
		case _inset_block_:
		case _border_inline_:
		case _border_block_:
		case _border_inline_width_:
		case _border_inline_style_:
		case _border_inline_color_:
		case _border_block_width_:
		case _border_block_style_:
		case _border_block_color_:
		case _border_inline_start_:
		case _border_inline_end_:
		case _border_block_start_:
		case _border_block_end_:
			return true;
		default:
			break;
		}

		string_id p = physical_property(name);
		return p != name && name != _word_wrap_ && name != __webkit_hyphens_ && name != __webkit_text_orientation_;
	}

	string_id logical_rename(string_id name)
	{
		switch(name)
		{
		case _margin_left_:
			return _margin_inline_start_;
		case _margin_right_:
			return _margin_inline_end_;
		case _margin_top_:
			return _margin_block_start_;
		case _margin_bottom_:
			return _margin_block_end_;
		case _padding_left_:
			return _padding_inline_start_;
		case _padding_right_:
			return _padding_inline_end_;
		case _padding_top_:
			return _padding_block_start_;
		case _padding_bottom_:
			return _padding_block_end_;
		case _left_:
			return _inset_inline_start_;
		case _right_:
			return _inset_inline_end_;
		case _top_:
			return _inset_block_start_;
		case _bottom_:
			return _inset_block_end_;
		case _border_left_width_:
			return _border_inline_start_width_;
		case _border_left_style_:
			return _border_inline_start_style_;
		case _border_left_color_:
			return _border_inline_start_color_;
		case _border_right_width_:
			return _border_inline_end_width_;
		case _border_right_style_:
			return _border_inline_end_style_;
		case _border_right_color_:
			return _border_inline_end_color_;
		case _border_top_width_:
			return _border_block_start_width_;
		case _border_top_style_:
			return _border_block_start_style_;
		case _border_top_color_:
			return _border_block_start_color_;
		case _border_bottom_width_:
			return _border_block_end_width_;
		case _border_bottom_style_:
			return _border_block_end_style_;
		case _border_bottom_color_:
			return _border_block_end_color_;
		case _width_:
			return _inline_size_;
		case _height_:
			return _block_size_;
		case _min_width_:
			return _min_inline_size_;
		case _min_height_:
			return _min_block_size_;
		case _overflow_x_:
			return _overflow_inline_;
		case _overflow_y_:
			return _overflow_block_;
		case _max_width_:
			return _max_inline_size_;
		case _max_height_:
			return _max_block_size_;
		default:
			return name;
		}
	}

	string_id style::logical_counterpart(string_id name, int wm, bool rtl)
	{
		int side = -1; // 0 top, 1 right, 2 bottom, 3 left
		const string_id* group = nullptr;

		static const string_id margins[] = {_margin_inline_start_, _margin_inline_end_, _margin_block_start_, _margin_block_end_};
		static const string_id paddings[] = {_padding_inline_start_, _padding_inline_end_, _padding_block_start_, _padding_block_end_};
		static const string_id insets[] = {_inset_inline_start_, _inset_inline_end_, _inset_block_start_, _inset_block_end_};
		static const string_id widths[] = {_border_inline_start_width_, _border_inline_end_width_, _border_block_start_width_,
		                                   _border_block_end_width_};
		static const string_id styles[] = {_border_inline_start_style_, _border_inline_end_style_, _border_block_start_style_,
		                                   _border_block_end_style_};
		static const string_id colors[] = {_border_inline_start_color_, _border_inline_end_color_, _border_block_start_color_,
		                                   _border_block_end_color_};

		switch(name)
		{
		case _margin_top_:
			side = 0;
			group = margins;
			break;

		case _margin_right_:
			side = 1;
			group = margins;
			break;

		case _margin_bottom_:
			side = 2;
			group = margins;
			break;

		case _margin_left_:
			side = 3;
			group = margins;
			break;

		case _padding_top_:
			side = 0;
			group = paddings;
			break;

		case _padding_right_:
			side = 1;
			group = paddings;
			break;

		case _padding_bottom_:
			side = 2;
			group = paddings;
			break;

		case _padding_left_:
			side = 3;
			group = paddings;
			break;

		case _top_:
			side = 0;
			group = insets;
			break;

		case _right_:
			side = 1;
			group = insets;
			break;

		case _bottom_:
			side = 2;
			group = insets;
			break;

		case _left_:
			side = 3;
			group = insets;
			break;

		case _border_top_width_:
			side = 0;
			group = widths;
			break;

		case _border_right_width_:
			side = 1;
			group = widths;
			break;

		case _border_bottom_width_:
			side = 2;
			group = widths;
			break;

		case _border_left_width_:
			side = 3;
			group = widths;
			break;

		case _border_top_style_:
			side = 0;
			group = styles;
			break;

		case _border_right_style_:
			side = 1;
			group = styles;
			break;

		case _border_bottom_style_:
			side = 2;
			group = styles;
			break;

		case _border_left_style_:
			side = 3;
			group = styles;
			break;

		case _border_top_color_:
			side = 0;
			group = colors;
			break;

		case _border_right_color_:
			side = 1;
			group = colors;
			break;

		case _border_bottom_color_:
			side = 2;
			group = colors;
			break;

		case _border_left_color_:
			side = 3;
			group = colors;
			break;

		case _border_top_left_radius_x_:
		case _border_top_right_radius_x_:
		case _border_bottom_right_radius_x_:
		case _border_bottom_left_radius_x_:
		case _border_top_left_radius_y_:
		case _border_top_right_radius_y_:
		case _border_bottom_right_radius_y_:
		case _border_bottom_left_radius_y_:
			break;

		case _width_:
		case _height_:
		case _min_width_:
		case _min_height_:
		case _max_width_:
		case _max_height_:
		{
			bool vertical = wm != writing_mode_horizontal_tb;
			bool width = name == _width_ || name == _min_width_ || name == _max_width_;
			bool inl = width != vertical;

			if(name == _width_ || name == _height_) return inl ? _inline_size_ : _block_size_;
			if(name == _min_width_ || name == _min_height_) return inl ? _min_inline_size_ : _min_block_size_;

			return inl ? _max_inline_size_ : _max_block_size_;
		}

		case _overflow_x_:
		case _overflow_y_:
			return (name == _overflow_x_) == (wm == writing_mode_horizontal_tb) ? _overflow_inline_ : _overflow_block_;

		default:
			return empty_id;
		}

		// Physical sides of inline-start, inline-end, block-start, block-end.
		int map[4];
		switch(wm)
		{
		case writing_mode_vertical_rl:
		case writing_mode_sideways_rl:
			map[0] = 0;
			map[1] = 2;
			map[2] = 1;
			map[3] = 3;
			break;

		case writing_mode_vertical_lr:
			map[0] = 0;
			map[1] = 2;
			map[2] = 3;
			map[3] = 1;
			break;

		case writing_mode_sideways_lr:
			map[0] = 2;
			map[1] = 0;
			map[2] = 3;
			map[3] = 1;
			break;

		default:
			map[0] = 3;
			map[1] = 1;
			map[2] = 0;
			map[3] = 2;
			break;
		}

		if(rtl) std::swap(map[0], map[1]);

		if(name >= _border_top_left_radius_x_ && name <= _border_bottom_left_radius_y_)
		{
			// a physical corner maps to the logical one of its block and inline sides
			const bool y = name >= _border_top_left_radius_y_;
			const int corner = y ? name - _border_top_left_radius_y_ : name - _border_top_left_radius_x_; // tl tr br bl
			const int v = corner < 2 ? 0 : 2;
			const int h = corner == 0 || corner == 3 ? 3 : 1;

			for(int b = 2; b < 4; b++)
			{
				for(int i = 0; i < 2; i++)
				{
					if((map[b] == v && map[i] == h) || (map[b] == h && map[i] == v))
					{
						int logical = (b - 2) * 2 + i; // start-start, start-end, end-start, end-end
						return string_id((y ? _border_start_start_radius_y_ : _border_start_start_radius_x_) + logical);
					}
				}
			}

			return empty_id;
		}

		for(int k = 0; k < 4; k++)
		{
			if(map[k] == side) return group[k];
		}

		return empty_id;
	}
} // namespace yurba::html
