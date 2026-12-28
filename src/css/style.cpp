#include "gradient.h"
#include "html.h"
#include "css_transform.h"
#include "css_filter.h"
#include "css_clip_path.h"
#include "css_border_image.h"
#include "css_animation.h"
#include <cmath>
#include <cstring>
#include "style.h"
#include "css_parser.h"
#include <set>
#include "document_container.h"
#include "url.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	std::map<string_id, css_values> style::m_valid_values = {
		{_display_, style_display_strings},
		{__webkit_box_orient_, box_orient_strings},
		{_visibility_, visibility_strings},
		{_position_, element_position_strings},
		{_float_, element_float_strings},
		{_clear_, element_clear_strings},
		{_overflow_, overflow_strings},
		{_object_fit_, object_fit_strings},
		{_text_overflow_, text_overflow_strings},
		{_appearance_, appearance_strings},
		{_box_sizing_, box_sizing_strings},
		{_mix_blend_mode_, mix_blend_mode_strings},
		{_field_sizing_, field_sizing_strings},
		{_text_wrap_, text_wrap_strings},
		{_container_type_, container_type_strings},
		{_content_visibility_, content_visibility_strings},
		{_overflow_anchor_, overflow_anchor_strings},

		{_text_align_, text_align_strings},
		{_vertical_align_, vertical_align_strings},
		{_word_break_, word_break_strings},
		{_line_break_, line_break_strings},
		{_overflow_wrap_, overflow_wrap_strings},
		{_hyphens_, hyphens_strings},
		{_text_orientation_, text_orientation_strings},
		{_pointer_events_, pointer_events_strings},
		{_user_select_, user_select_strings},
		{_app_region_, app_region_strings},
		{_image_rendering_, image_rendering_strings},
		{_table_layout_, table_layout_strings},
		{_print_color_adjust_, print_color_adjust_strings},
		{_writing_mode_, writing_mode_strings},
		{_direction_, direction_strings},
		{_column_fill_, column_fill_strings},
		{_scrollbar_width_, scrollbar_width_strings},
		{_column_span_, column_span_strings},
		{_break_inside_, break_inside_strings},
		{_break_before_, break_between_strings},
		{_break_after_, break_between_strings},
		{_column_rule_style_, border_style_strings},
		{_outline_style_, border_style_strings},
		{_text_transform_, text_transform_strings},
		{_white_space_, white_space_strings},

		{_font_style_, font_style_strings},
		{_font_variant_, font_variant_strings},
		{_font_weight_, font_weight_strings},

		{_list_style_type_, list_style_type_strings},
		{_list_style_position_, list_style_position_strings},

		{_border_left_style_, border_style_strings},
		{_border_right_style_, border_style_strings},
		{_border_top_style_, border_style_strings},
		{_border_bottom_style_, border_style_strings},
		{_border_collapse_, border_collapse_strings},

		{_background_attachment_, background_attachment_strings},
		{_background_repeat_, background_repeat_strings},
		{_background_clip_, background_box_strings},
		{_background_origin_, background_box_strings},
		{_background_blend_mode_, mix_blend_mode_strings},
		{_mask_repeat_, background_repeat_strings},
		{_mask_clip_, mask_box_strings},
		{_mask_origin_, mask_box_strings},
		{_mask_mode_, mask_mode_strings},

		{_flex_direction_, flex_direction_strings},
		{_flex_wrap_, flex_wrap_strings},
		{_justify_content_, flex_justify_content_strings},
		{_align_content_, flex_align_content_strings},
		{_align_items_, flex_align_items_strings},
		{_align_self_, flex_align_items_strings},

		{_caption_side_, caption_side_strings},

		{_text_decoration_style_, style_text_decoration_style_strings},
		{_text_emphasis_position_, style_text_emphasis_position_strings},

		{_resize_, resize_strings},
		{_scroll_behavior_, scroll_behavior_strings},
		{_isolation_, isolation_strings},
		{_text_rendering_, text_rendering_strings},
		{__webkit_font_smoothing_, font_smoothing_strings},
		{__webkit_user_drag_, user_drag_strings},
		{_backface_visibility_, backface_visibility_strings},
		{_transform_style_, transform_style_strings},
		{_font_kerning_, font_kerning_strings},
		{_font_optical_sizing_, font_optical_sizing_strings},
		{_font_variant_caps_, font_variant_caps_strings},
		{_font_variant_position_, font_variant_position_strings},
		{_font_variant_emoji_, font_variant_emoji_strings},
		{_font_synthesis_weight_, auto_none_strings},
		{_font_synthesis_style_, auto_none_strings},
		{_font_synthesis_small_caps_, auto_none_strings},
		{_overscroll_behavior_x_, overscroll_behavior_strings},
		{_overscroll_behavior_y_, overscroll_behavior_strings},
		{_overscroll_behavior_inline_, overscroll_behavior_strings},
		{_overscroll_behavior_block_, overscroll_behavior_strings},
		{_unicode_bidi_, unicode_bidi_strings},
		{_text_decoration_skip_ink_, skip_ink_strings},
		{_forced_color_adjust_, forced_color_adjust_strings},
		{_speak_, speak_strings},
		{_scroll_snap_stop_, scroll_snap_stop_strings},
		{_white_space_collapse_, white_space_collapse_strings},
		{_text_wrap_mode_, text_wrap_mode_strings},
		{_text_wrap_style_, text_wrap_style_strings},
		{_text_align_last_, text_align_last_strings},
		{_box_decoration_break_, box_decoration_break_strings},
		{_interpolate_size_, interpolate_size_strings},
		{_transform_box_, transform_box_strings},
		{__webkit_box_pack_, box_pack_strings},
		{__webkit_box_align_, box_align_strings},
		{__webkit_box_direction_, box_direction_strings},
	};

	const css_values* style::keywords(string_id name)
	{
		if(name == _overflow_x_ || name == _overflow_y_) name = _overflow_;

		auto it = m_valid_values.find(name);
		return it == m_valid_values.end() ? nullptr : &it->second;
	}

	std::map<string_id, std::vector<string_id>> shorthands = {
		{_font_,
	     {_font_style_, _font_variant_, _font_weight_, _font_size_, _line_height_, _font_family_, _font_variant_caps_,
	      _font_variant_ligatures_, _font_variant_numeric_, _font_variant_east_asian_, _font_variant_position_, _font_variant_emoji_,
	      _font_variant_alternates_, _font_kerning_, _font_optical_sizing_, _font_feature_settings_, _font_stretch_}},

		{_background_,
	     {_background_color_, _background_position_x_, _background_position_y_, _background_repeat_, _background_attachment_,
	      _background_image_, _background_image_baseurl_, _background_size_, _background_origin_, _background_clip_}},

		{_mask_,
	     {_mask_position_x_, _mask_position_y_, _mask_repeat_, _mask_image_, _mask_image_baseurl_, _mask_size_, _mask_origin_, _mask_clip_,
	      _mask_composite_, _mask_mode_}},

		{_list_style_, {_list_style_image_, _list_style_image_baseurl_, _list_style_position_, _list_style_type_}},

		{_transition_,
	     {_transition_property_, _transition_duration_, _transition_timing_function_, _transition_delay_, _transition_behavior_}},
		{_animation_,
	     {_animation_name_, _animation_duration_, _animation_timing_function_, _animation_delay_, _animation_iteration_count_,
	      _animation_direction_, _animation_fill_mode_, _animation_play_state_}},

		{_margin_, {_margin_top_, _margin_right_, _margin_bottom_, _margin_left_}},
		{_padding_, {_padding_top_, _padding_right_, _padding_bottom_, _padding_left_}},
		// listed so a later declaration replaces one with an unsubstituted var()
		{_padding_block_, {_padding_block_start_, _padding_block_end_}},
		{_padding_inline_, {_padding_inline_start_, _padding_inline_end_}},
		{_margin_block_, {_margin_block_start_, _margin_block_end_}},
		{_margin_inline_, {_margin_inline_start_, _margin_inline_end_}},
		{_inset_, {_top_, _right_, _bottom_, _left_}},
		{_inset_block_, {_inset_block_start_, _inset_block_end_}},
		{_inset_inline_, {_inset_inline_start_, _inset_inline_end_}},
		{_border_block_width_, {_border_block_start_width_, _border_block_end_width_}},
		{_border_block_style_, {_border_block_start_style_, _border_block_end_style_}},
		{_border_block_color_, {_border_block_start_color_, _border_block_end_color_}},
		{_border_inline_width_, {_border_inline_start_width_, _border_inline_end_width_}},
		{_border_inline_style_, {_border_inline_start_style_, _border_inline_end_style_}},
		{_border_inline_color_, {_border_inline_start_color_, _border_inline_end_color_}},
		{_border_block_,
	     {_border_block_start_width_, _border_block_end_width_, _border_block_start_style_, _border_block_end_style_,
	      _border_block_start_color_, _border_block_end_color_}},
		{_border_inline_,
	     {_border_inline_start_width_, _border_inline_end_width_, _border_inline_start_style_, _border_inline_end_style_,
	      _border_inline_start_color_, _border_inline_end_color_}},

		{_border_width_, {_border_top_width_, _border_right_width_, _border_bottom_width_, _border_left_width_}},
		// listed so background-position: inherit (and initial, unset, revert) reach the axes
		{_background_position_, {_background_position_x_, _background_position_y_}},
		{_mask_position_, {_mask_position_x_, _mask_position_y_}},
		// listed so border-radius: inherit works
		{_border_radius_,
	     {_border_top_left_radius_x_, _border_top_left_radius_y_, _border_top_right_radius_x_, _border_top_right_radius_y_,
	      _border_bottom_right_radius_x_, _border_bottom_right_radius_y_, _border_bottom_left_radius_x_, _border_bottom_left_radius_y_}},
		{_border_top_left_radius_, {_border_top_left_radius_x_, _border_top_left_radius_y_}},
		{_border_top_right_radius_, {_border_top_right_radius_x_, _border_top_right_radius_y_}},
		{_border_bottom_right_radius_, {_border_bottom_right_radius_x_, _border_bottom_right_radius_y_}},
		{_border_bottom_left_radius_, {_border_bottom_left_radius_x_, _border_bottom_left_radius_y_}},
		{_border_style_, {_border_top_style_, _border_right_style_, _border_bottom_style_, _border_left_style_}},
		{_border_color_, {_border_top_color_, _border_right_color_, _border_bottom_color_, _border_left_color_}},
		{_border_top_, {_border_top_width_, _border_top_style_, _border_top_color_}},
		{_border_right_, {_border_right_width_, _border_right_style_, _border_right_color_}},
		{_border_bottom_, {_border_bottom_width_, _border_bottom_style_, _border_bottom_color_}},
		{_border_left_, {_border_left_width_, _border_left_style_, _border_left_color_}},
		{_border_,
	     {_border_top_width_, _border_right_width_, _border_bottom_width_, _border_left_width_, _border_top_style_, _border_right_style_,
	      _border_bottom_style_, _border_left_style_, _border_top_color_, _border_right_color_, _border_bottom_color_,
	      _border_left_color_}},

		{_flex_, {_flex_grow_, _flex_shrink_, _flex_basis_}},
		{_flex_flow_, {_flex_direction_, _flex_wrap_}},

		{_text_decoration_, {_text_decoration_color_, _text_decoration_line_, _text_decoration_style_, _text_decoration_thickness_}},
		{_text_emphasis_, {_text_emphasis_style_, _text_emphasis_color_}},

		{_white_space_, {_white_space_collapse_, _text_wrap_mode_}},
		{_text_wrap_, {_text_wrap_mode_, _text_wrap_style_}},
		{_overscroll_behavior_, {_overscroll_behavior_x_, _overscroll_behavior_y_}},
		{_font_synthesis_, {_font_synthesis_weight_, _font_synthesis_style_, _font_synthesis_small_caps_}},
		{_border_start_start_radius_, {_border_start_start_radius_x_, _border_start_start_radius_y_}},
		{_border_start_end_radius_, {_border_start_end_radius_x_, _border_start_end_radius_y_}},
		{_border_end_start_radius_, {_border_end_start_radius_x_, _border_end_start_radius_y_}},
		{_border_end_end_radius_, {_border_end_end_radius_x_, _border_end_end_radius_y_}},
		{_scroll_margin_, {_scroll_margin_top_, _scroll_margin_right_, _scroll_margin_bottom_, _scroll_margin_left_}},
		{_scroll_margin_block_, {_scroll_margin_top_, _scroll_margin_bottom_}},
		{_scroll_margin_inline_, {_scroll_margin_left_, _scroll_margin_right_}},
		{_scroll_padding_, {_scroll_padding_top_, _scroll_padding_right_, _scroll_padding_bottom_, _scroll_padding_left_}},
		{_scroll_padding_block_, {_scroll_padding_top_, _scroll_padding_bottom_}},
		{_scroll_padding_inline_, {_scroll_padding_left_, _scroll_padding_right_}},

		{_outline_, {_outline_style_, _outline_width_, _outline_color_}},
		{_columns_, {_column_width_, _column_count_}},
		{_column_rule_, {_column_rule_width_, _column_rule_style_, _column_rule_color_}},
		{_border_spacing_, {__yurbahtml_border_spacing_x_, __yurbahtml_border_spacing_y_}},
		{_border_image_,
	     {_border_image_source_, _border_image_slice_, _border_image_width_, _border_image_outset_, _border_image_repeat_,
	      _border_image_baseurl_}},
		{_overflow_, {_overflow_x_, _overflow_y_}},
		{_gap_, {_row_gap_, _column_gap_}},
		{_grid_gap_, {_row_gap_, _column_gap_}},
		{_place_content_, {_align_content_, _justify_content_}},
		{_place_items_, {_align_items_, _justify_items_}},
		{_place_self_, {_align_self_, _justify_self_}},
		{_page_break_before_, {_break_before_}},
		{_page_break_after_, {_break_after_}},
		{_page_break_inside_, {_break_inside_}},
		{_grid_row_, {_grid_row_start_, _grid_row_end_}},
		{_grid_column_, {_grid_column_start_, _grid_column_end_}},
		{_grid_area_, {_grid_row_start_, _grid_column_start_, _grid_row_end_, _grid_column_end_}},
		{_grid_template_, {_grid_template_rows_, _grid_template_columns_, _grid_template_areas_}},
		{_grid_,
	     {_grid_template_rows_, _grid_template_columns_, _grid_template_areas_, _grid_auto_flow_, _grid_auto_rows_, _grid_auto_columns_}},
		{_container_, {_container_name_, _container_type_}},
		{_offset_, {_offset_position_, _offset_path_, _offset_distance_, _offset_rotate_, _offset_anchor_}},
	};

	// CSS-wide keywords and var() are accepted only for known properties
	static bool is_known_property(string_id name)
	{
		switch(name)
		{
		case _background_image_baseurl_:
		case _background_gradient_:
		case _list_style_image_baseurl_:
		case _mask_image_baseurl_:
		case _border_image_baseurl_:
		case _host_:
		case _host_context_:
		case _slotted_:
		case _part_:
		case _slot_:
		case _border_radius_x_:
		case _border_radius_y_:
			return false;
		case _inline_size_:
		case _block_size_:
		case _container_type_:
		case _container_name_:
		case _container_:
		case _aspect_ratio_:
		case _color_scheme_:
		case _all_:
		case _overflow_inline_:
		case _overflow_block_:
			return true;
		default:
			if((name >= _border_top_left_radius_x_ && name <= _border_bottom_left_radius_y_) ||
			   (name >= _border_start_start_radius_x_ && name <= _border_end_end_radius_y_))
			{
				return false;
			}

			return name >= _background_ && name < _deg_;
		}
	}

	bool is_var_function(const css_token& tok)
	{
		if(tok.type != CV_FUNCTION) return false;

		const std::string& n = tok.name();
		return n.size() == 3 && (n[0] | 0x20) == 'v' && (n[1] | 0x20) == 'a' && (n[2] | 0x20) == 'r';
	}

	// re-parsed after var() substitution without the sheet, so url()s are resolved now
	template<class Tokens>
	static void resolve_urls(Tokens& tokens, const std::string& base)
	{
		auto absolute = [&base](std::string& ref)
		{
			if(ref.empty() || ref[0] == '#') return;
			ref = resolve_url(base, ref);
		};

		for(auto& tok : tokens)
		{
			if(tok.type == URL)
			{
				absolute(tok.str());
			}
			else if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "url")
			{
				for(auto& arg : tok.value)
				{
					if(arg.type == STRING)
					{
						absolute(arg.str());
						break;
					}
				}
			}
			else if(tok.is_component_value())
			{
				resolve_urls(tok.value, base);
			}
		}
	}

	bool has_var(const css_token_vector& tokens)
	{
		for(auto& tok : tokens)
		{
			if(is_var_function(tok))
			{
				return true;
			}
			if(tok.is_component_value() && has_var(tok.value))
			{
				return true;
			}
		}

		return false;
	}

	static bool is_env_function(const css_token& tok)
	{
		if(tok.type != CV_FUNCTION) return false;

		const std::string& n = tok.name();
		return n.size() == 3 && (n[0] | 0x20) == 'e' && (n[1] | 0x20) == 'n' && (n[2] | 0x20) == 'v';
	}

	bool has_env(const css_token_vector& tokens)
	{
		for(auto& tok : tokens)
		{
			if(is_env_function(tok) || (tok.is_component_value() && has_env(tok.value))) return true;
		}

		return false;
	}

	// safe areas and the keyboard are 0px, other names need the fallback. The title bar's area changes with the window: it
	// becomes a var() of a name no page can write, which the document answers (document::titlebar_area).
	bool substitute_env(const css_token_vector& tokens, css_token_vector& out)
	{
		for(const auto& tok : tokens)
		{
			if(is_env_function(tok))
			{
				const auto& args = tok.value;
				size_t i = 0;
				while(i < args.size() && args[i].type == WHITESPACE)
					i++;
				if(i >= args.size() || args[i].type != IDENT) return false;

				std::string var = args[i].name();

				size_t comma = i + 1;
				while(comma < args.size() && args[comma].type != COMMA)
					comma++;

				static const char* zero[] = {"safe-area-inset-top",        "safe-area-inset-right",    "safe-area-inset-bottom",
				                             "safe-area-inset-left",       "safe-area-max-inset-top",  "safe-area-max-inset-right",
				                             "safe-area-max-inset-bottom", "safe-area-max-inset-left", "keyboard-inset-top",
				                             "keyboard-inset-right",       "keyboard-inset-bottom",    "keyboard-inset-left",
				                             "keyboard-inset-width",       "keyboard-inset-height"};
				if(std::any_of(std::begin(zero), std::end(zero), [&](const char* z) { return var == z; }))
				{
					static const css_token_vector zero_px = normalize("0px", f_componentize | f_remove_whitespace);

					out.insert(out.end(), zero_px.begin(), zero_px.end());
				}
				else if(is_one_of(var, "titlebar-area-x", "titlebar-area-y", "titlebar-area-width", "titlebar-area-height"))
				{
					css_token live(CV_FUNCTION, std::string("var"));
					live.value.push_back(css_token(IDENT, "--env " + var));

					if(comma < args.size())
					{
						css_token_vector fallback(args.begin() + static_cast<std::ptrdiff_t>(comma) + 1, args.end());
						live.value.push_back(args[comma]);
						if(!substitute_env(fallback, live.value.vec())) return false;
					}

					out.push_back(std::move(live));
				}
				else if(comma < args.size())
				{
					css_token_vector fallback(args.begin() + static_cast<std::ptrdiff_t>(comma) + 1, args.end());
					if(!substitute_env(fallback, out)) return false;
				}
				else
				{
					return false;
				}

				continue;
			}

			if(tok.is_component_value() && has_env(tok.value))
			{
				css_token copy = tok;
				copy.value.clear();
				if(!substitute_env(tok.value, copy.value.vec())) return false;

				out.push_back(copy);
				continue;
			}

			out.push_back(tok);
		}

		return true;
	}

	void style::revert_property(string_id name, bool important)
	{
		auto atomic_properties = at(shorthands, name);
		if(!atomic_properties.empty())
		{
			for(auto atomic : atomic_properties)
				revert_property(atomic, important);

			return;
		}

		property_value value(unset(), important);
		value.m_revert = true;
		add_parsed_property(name, value);
	}

	void style::inherit_property(string_id name, bool important)
	{
		auto atomic_properties = at(shorthands, name);
		if(!atomic_properties.empty())
		{
			for(auto atomic : atomic_properties)
			{
				add_parsed_property(atomic, property_value(inherit(), important));
			}
		}
		else
		{
			add_parsed_property(name, property_value(inherit(), important));
		}
	}

	void style::add_length_property(string_id name, const css_token& val, const css_values& keywords, int options, bool important)
	{
		css_length length;
		if(length.from_token(val, options, keywords))
		{
			add_parsed_property(name, property_value(length, important));
		}
	}

	bool parse_length(const css_token& tok, css_length& length, int options, css_values keywords)
	{
		return length.from_token(tok, options, keywords);
	}

	const css_token& number_token(const css_token& tok, css_token& buf, int options, float min, float max)
	{
		if(tok.type != CV_FUNCTION || !calc_expr::is_math_function(tok.name())) return tok;

		css_length value;
		if(!value.from_token(tok, options | f_number)) return tok;

		if(value.units() != css_units_none)
		{
			const float percent = value.calc_percent(100_px).value();
			buf = css_token(PERCENTAGE, percent, css_number_number, std::to_string(percent) + "%");
			return buf;
		}

		const bool integer = options & f_integer;
		const float number = integer ? std::floor(value.val() + 0.5f) : value.val();
		const float used = std::min(std::max(number, min), max);
		buf = css_token(NUMBER, used, integer ? css_number_integer : css_number_number, std::to_string(used));
		return buf;
	}

	// one length is used for both
	bool parse_two_lengths(const css_token_vector& tokens, css_length len[2], int options)
	{
		auto n = tokens.size();
		if(n != 1 && n != 2)
		{
			return false;
		}

		css_length a;
		css_length b;
		if(!a.from_token(tokens[0], options))
		{
			return false;
		}

		if(n == 1)
		{
			b = a;
		}

		if(n == 2 && !b.from_token(tokens[1], options))
		{
			return false;
		}

		len[0] = a;
		len[1] = b;
		return true;
	}

	int parse_1234_lengths(const css_token_vector& tokens, css_length len[4], int options, css_values keywords)
	{
		return parse_1234_values(tokens, len, parse_length, options, keywords);
	}

	bool parse_url(const css_token& tok, std::string& url)
	{
		if(tok.type == URL) // legacy syntax without quotes: url(x.com)
		{
			url = trim(tok.str());
			return true;
		}

		if(tok.type == CV_FUNCTION && is_one_of(lowcase(tok.name()), "url", "src") && tok.value.size() == 1 && tok.value[0].type == STRING)
		{
			url = trim(tok.value[0].str());
			return true;
		}

		return false;
	}

	bool style::beats(const property_value& a, const property_value& b)
	{
		if(a.m_important != b.m_important) return a.m_important;
		if(a.m_cascade != b.m_cascade) return a.m_important ? a.m_cascade < b.m_cascade : a.m_cascade > b.m_cascade;

		return a.m_order > b.m_order;
	}

	style::drop_hook style::s_drop_hook = nullptr;

	void style::add_property(string_id name, const css_token_vector& value, const std::string& baseurl, bool important,
	                         document_container* container)
	{
		// the hook sees declarations, not a shorthand's longhands
		static thread_local int depth = 0;
		if(!s_drop_hook || depth > 0)
		{
			add_property_impl(name, value, baseurl, important, container);
			return;
		}

		unsigned before = m_add_calls;
		depth++;
		add_property_impl(name, value, baseurl, important, container);
		depth--;

		const std::string& prop = _s(name);
		if(m_add_calls == before && !prop.starts_with("--"))
		{
			s_drop_hook(prop, get_repr(value, 0, -1, true), name >= _deg_);
		}
	}

	// flow-start and flow-end to flex-start and flex-end, as Chrome 158 takes them. False if value has neither.
	static bool replace_flow_keywords(string_id name, const css_token_vector& value, css_token_vector& out)
	{
		if(!is_one_of(name, _justify_content_, _align_content_, _align_items_, _align_self_, _justify_items_, _justify_self_,
		              _place_content_, _place_items_, _place_self_) ||
		   !std::ranges::any_of(value, [](const css_token& t)
		                        { return t.type == IDENT && (t.ident() == "flow-start" || t.ident() == "flow-end"); }))
		{
			return false;
		}

		out = value;
		for(auto& t : out)
		{
			if(t.type != IDENT) continue;

			if(t.ident() == "flow-start")
				t = css_token(IDENT, std::string("flex-start"));
			else if(t.ident() == "flow-end")
				t = css_token(IDENT, std::string("flex-end"));
		}

		return true;
	}

	void style::add_all(const std::string& ident, bool important)
	{
		for(int id = _background_; id < _deg_; id++)
		{
			// all doesn't reset direction and unicode-bidi
			if(id == _direction_ || id == _unicode_bidi_) continue;

			if(ident == "inherit")
				add_parsed_property(string_id(id), property_value(inherit(), important));
			else if(ident == "initial")
				add_parsed_property(string_id(id), property_value(initial(), important));
			else if(ident == "revert")
				revert_property(string_id(id), important);
			else if(is_one_of(ident, "unset", "revert-layer"))
				add_parsed_property(string_id(id), property_value(unset(), important));
		}
	}

	// inherit, initial, revert, unset and revert-layer; a custom property keeps all but inherit as its value
	bool style::add_wide_keyword(string_id name, const std::string& ident, bool custom, bool important)
	{
		if(ident == "inherit")
			inherit_property(name, important);
		else if(custom)
			return false;
		else if(ident == "initial")
			keyword_property(name, initial(), important);
		else if(ident == "revert")
			revert_property(name, important);
		else if(ident == "unset" || ident == "revert-layer")
			keyword_property(name, unset(), important);
		else
			return false;

		return true;
	}

	// display: <outside> <inside> (and list-item with them) is the long form of the one-word values
	static bool join_display(const css_token_vector& value, std::string& ident)
	{
		std::string outside;
		std::string inside;
		bool list_item = false;
		bool valid = true;

		for(const auto& tok : value)
		{
			std::string word = tok.ident();
			if(is_one_of(word, "block", "inline") && outside.empty())
				outside = word;
			else if(is_one_of(word, "flow", "flow-root", "table", "flex", "grid") && inside.empty())
				inside = word;
			else if(word == "list-item" && !list_item)
				list_item = true;
			else
				valid = false;
		}

		if(!valid || (value.size() == 3 && !list_item)) return false;

		if(list_item)
		{
			// an inline list item is not laid out here: it stays a block-level one
			if(!is_one_of(inside, "", "flow", "flow-root")) return false;

			ident = "list-item";
		}
		else if(outside.empty() || inside.empty())
			return false;
		else if(inside == "flow")
			ident = outside;
		else if(inside == "flow-root")
			ident = outside == "inline" ? "inline-block" : "flow-root";
		else
			ident = outside == "inline" ? "inline-" + inside : inside;

		return true;
	}

	// What the rest of the engine reads instead of the keyword written. False for a value that isn't supported.
	static bool normalize_keyword(string_id name, const css_token_vector& value, std::string& ident, int& content_safe)
	{
		switch(name)
		{
		case _position_:
			if(ident == "-webkit-sticky") ident = "sticky";
			break;

		case _unicode_bidi_:
			if(ident.starts_with("-webkit-")) ident = ident.substr(8);
			break;

		case _display_:
			if(ident == "-webkit-flex" || ident == "-webkit-inline-flex") ident = ident.substr(8);
			return value.size() < 2 || value.size() > 3 || join_display(value, ident);

		case _outline_style_:
			return ident != "hidden";

		case _break_before_:
		case _break_after_:
			return !is_one_of(ident, "always", "all", "region", "avoid-region");

		case _break_inside_:
			return ident != "avoid-region";

		case _justify_content_:
		case _align_content_:
			if(value.size() == 2 && is_one_of(value[0].ident(), "safe", "unsafe"))
			{
				ident = value[1].ident();
				if(value[0].ident() == "safe") content_safe = content_position_safe;
			}

			if(name == _align_content_ && ident == "normal") ident = "stretch";
			break;

		// oblique is italic: DirectWrite matches oblique faces as italic
		case _font_style_:
			if(value.empty() || value.size() > 2 || value[0].ident() != "oblique") break;

			if(value.size() == 1)
				ident = "italic";
			else if(value[1].type == DIMENSION && lowcase(value[1].unit()) == "deg" && std::abs(value[1].n.number) <= 90)
				ident = value[1].n.number == 0 ? "normal" : "italic";
			break;

		default:
			break;
		}

		return true;
	}

	// properties whose value is one keyword
	bool style::add_keyword(const declaration& d)
	{
		if(d.name == _vertical_align_ && d.value.size() == 1 && !css_values(vertical_align_strings).has(d.ident))
		{
			add_length_property(d.name, d.val, css_values(), f_length_percentage, d.important);
			return true;
		}

		// @counter-style isn't supported: an unknown style is drawn as decimal and kept by its name
		if(d.name == _list_style_type_ && (d.val.type == STRING || is_counter_style(d.val)))
		{
			add_parsed_property(d.name,
			                    d.val.type == STRING ? property_value(d.val.str(), d.important) : property_value(d.value, d.important));
			return true;
		}

		if(d.name == _outline_style_ && d.ident == "auto")
		{
			add_parsed_property(d.name, property_value(outline_style_auto, d.important));
			return true;
		}

		switch(d.name)
		{
		case _display_:
		case _visibility_:
		case _position_:
		case _float_:
		case _clear_:
		case _appearance_:
		case _box_sizing_:
		case _mix_blend_mode_:
		case _field_sizing_:
		case __webkit_box_orient_:
		case _content_visibility_:
		case _overflow_anchor_:
		case _object_fit_:
		case _text_overflow_:
		case _word_break_:
		case _line_break_:
		case _overflow_wrap_:
		case _pointer_events_:
		case _user_select_:
		case _app_region_:
		case _image_rendering_:
		case _table_layout_:
		case _print_color_adjust_:
		case _writing_mode_:
		case _direction_:
		case _column_fill_:
		case _scrollbar_width_:
		case _column_span_:
		case _break_inside_:
		case _break_before_:
		case _break_after_:
		case _column_rule_style_:
		case _hyphens_:
		case _text_orientation_:
		case _resize_:
		case _scroll_behavior_:
		case _isolation_:
		case _text_rendering_:
		case __webkit_font_smoothing_:
		case __webkit_user_drag_:
		case _backface_visibility_:
		case _transform_style_:
		case _font_kerning_:
		case _font_optical_sizing_:
		case _font_variant_caps_:
		case _font_variant_position_:
		case _font_variant_emoji_:
		case _font_synthesis_weight_:
		case _font_synthesis_style_:
		case _font_synthesis_small_caps_:
		case _overscroll_behavior_x_:
		case _overscroll_behavior_y_:
		case _overscroll_behavior_inline_:
		case _overscroll_behavior_block_:
		case _unicode_bidi_:
		case _text_decoration_skip_ink_:
		case _forced_color_adjust_:
		case _speak_:
		case _scroll_snap_stop_:
		case _white_space_collapse_:
		case _text_wrap_mode_:
		case _text_align_last_:
		case _box_decoration_break_:
		case _interpolate_size_:
		case _transform_box_:
		case __webkit_box_pack_:
		case __webkit_box_align_:
		case __webkit_box_direction_:

		case _text_align_:
		case _vertical_align_:
		case _text_transform_:

		case _font_style_:
		case _text_decoration_style_:

		case _list_style_type_:
		case _list_style_position_:

		case _outline_style_:
		case _border_top_style_:
		case _border_bottom_style_:
		case _border_left_style_:
		case _border_right_style_:
		case _border_collapse_:

		case _flex_direction_:
		case _flex_wrap_:
		case _justify_content_:
		case _align_content_:

		case _caption_side_:

			if(auto index = m_valid_values.at(d.name).value_index(d.ident); index.has_value())
			{
				add_parsed_property(d.name, property_value(*index | d.content_safe, d.important));
			}

			break;

		default:
			return false;
		}

		return true;
	}

	void style::add_property_impl(string_id name, const css_token_vector& value, const std::string& baseurl, bool important,
	                              document_container* container)
	{
		const bool custom = _s(name).starts_with("--");
		if(value.empty() && !custom) return;

		// a custom property keeps env(); the property using its value substitutes it
		if(!custom && has_env(value))
		{
			css_token_vector substituted;
			if(substitute_env(value, substituted)) add_property_impl(name, substituted, baseurl, important, container);
			return;
		}

		if(css_token_vector replaced; replace_flow_keywords(name, value, replaced))
		{
			add_property_impl(name, replaced, baseurl, important, container);
			return;
		}

		struct logical_scope
		{
				bool saved = s_logical_declaration;

				explicit logical_scope(bool on) { s_logical_declaration = on; }

				~logical_scope() { s_logical_declaration = saved; }
		} logical(is_logical_declaration(name));

		name = physical_property(name);
		if(!custom && !is_known_property(name)) return;

		if(has_var(value))
		{
			if(!baseurl.empty() && !custom)
			{
				css_token_vector resolved = value;
				resolve_urls(resolved, baseurl);
				return add_parsed_property(name, property_value(resolved, important, true));
			}

			return add_parsed_property(name, property_value(value, important, true));
		}

		const css_token val = value.size() == 1 ? value[0] : css_token();
		std::string ident = val.ident();

		// mirrored into a custom property the master style's checkboxes use
		if(name == _accent_color_ && ident != "auto")
		{
			add_property(_id("--yh-accent-color"), value, baseurl, important, container);
		}

		if(name == _all_) return add_all(ident, important);
		if(add_wide_keyword(name, ident, custom, important)) return;

		if(custom)
		{
			if(_s(name).size() >= 3 && (value.empty() || is_declaration_value(value)))
			{
				add_parsed_property(name, property_value(value, important));
			}

			return;
		}

		int content_safe = 0;
		if(!normalize_keyword(name, value, ident, content_safe)) return;

		// each group takes its own properties and returns false for the rest
		const declaration d{name, value, val, ident, baseurl, important, container, content_safe};
		add_keyword(d) || add_box(d) || add_text(d) || add_font(d) || add_effect(d) || add_border(d) || add_background(d) || add_flex(d) ||
			add_overflow(d) || add_text_decoration(d) || add_transform(d) || add_animation(d) || add_grid(d) || add_containment(d) ||
			add_logical_border(d) || add_border_image(d) || add_svg(d) || add_anchor(d);
	}

	void style::add_property(string_id name, const std::string& value, const std::string& baseurl, bool important,
	                         document_container* container)
	{
		auto tokens = normalize(value, f_componentize | f_remove_whitespace);
		add_property(name, tokens, baseurl, important, container);
	}
} // namespace yurba::html
