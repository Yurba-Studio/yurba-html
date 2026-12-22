#include "style.h"
#include "css_parser.h"
#include "html.h"
#include "css_transform.h"
#include "css_filter.h"
#include "css_clip_path.h"
#include "css_animation.h"
#include <set>
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	static bool is_angle(const css_token& tok)
	{
		if(tok.type == DIMENSION) return is_one_of(lowcase(tok.unit()), "deg", "grad", "rad", "turn");
		if(tok.type != CV_FUNCTION || !is_one_of(lowcase(tok.name()), "calc", "min", "max", "clamp")) return false;

		std::function<bool(const css_token_vector&)> any = [&](const css_token_vector& list)
		{
			return std::ranges::any_of(list, [&](const css_token& t)
			                           { return t.type == DIMENSION ? is_angle(t) : t.is_component_value() && any(t.value); });
		};

		return any(tok.value);
	}

	// [ <ray()> | <url> | <basic-shape> ] || <coord-box>, or none
	bool is_offset_path(const css_token_vector& tokens)
	{
		if(tokens.size() == 1 && tokens[0].ident() == "none") return true;

		bool shape = false;
		bool box = false;
		for(const auto& tok : tokens)
		{
			if(tok.type == IDENT)
			{
				if(box || !is_one_of(tok.ident(), "content-box", "padding-box", "border-box", "fill-box", "stroke-box", "view-box"))
					return false;

				box = true;
				continue;
			}

			if(shape || (tok.type != URL && tok.type != CV_FUNCTION)) return false;

			shape = true;
			if(tok.type == URL || is_one_of(lowcase(tok.name()), "url", "src")) continue;

			const std::string name = lowcase(tok.name());
			if(name == "path")
			{
				if(tok.value.size() != 1 || tok.value[0].type != STRING || trim(tok.value[0].str()).empty()) return false;
			}
			else if(name == "ray")
			{
				if(std::ranges::count_if(tok.value.get(), is_angle) != 1) return false;
			}
			else if(name != "shape")
			{
				css_clip_path path;
				if(!parse_clip_path({tok}, path)) return false;
			}
		}

		return shape || box;
	}

	// [ auto | reverse ] || <angle>
	bool is_offset_rotate(const css_token_vector& tokens)
	{
		if(tokens.empty() || tokens.size() > 2) return false;

		int words = 0;
		int angles = 0;
		for(const auto& tok : tokens)
		{
			if(is_one_of(tok.ident(), "auto", "reverse"))
				words++;
			else if(is_angle(tok))
				angles++;
			else
				return false;
		}

		return words < 2 && angles < 2;
	}

	// stored as the equivalent transform function
	void style::parse_single_transform(string_id name, const css_token_vector& value, bool important)
	{
		css_token_vector fn_tokens;
		if(value.size() == 1 && value[0].ident() == "none")
		{
			add_parsed_property(name, property_value(fn_tokens, important));
			return;
		}

		css_token_vector args;
		for(const auto& tok : value)
		{
			if(tok.type != WHITESPACE) args.push_back(tok);
		}

		std::string fn = name == _translate_ ? "translate" : (name == _scale_ ? "scale" : "rotate");
		if(args.size() == 3 && name != _rotate_)
		{
			fn += "3d";
		}
		else if(name == _rotate_ && args.size() == 2)
		{
			if(args[0].type != IDENT) std::swap(args[0], args[1]);

			std::string axis = args[0].ident();
			if(axis != "x" && axis != "y" && axis != "z") return;

			fn += axis;
			args.erase(args.begin());
		}
		else if(name == _rotate_ && args.size() == 4)
		{
			fn = "rotate3d";
		}

		css_token function(CV_FUNCTION, fn);
		function.value = args;
		fn_tokens.push_back(function);

		css_transform check;
		if(parse_transform(fn_tokens, check))
		{
			add_parsed_property(name, property_value(fn_tokens, important));
		}
	}

	// bit 1 light, bit 2 dark
	void style::parse_color_scheme(const css_token_vector& value, bool important)
	{
		int scheme = 0;
		bool ok = true;

		for(const auto& t : value)
		{
			if(t.type == WHITESPACE) continue;
			if(t.type != IDENT)
			{
				ok = false;
				break;
			}

			std::string kw = lowcase(t.ident());
			if(kw == "light")
				scheme |= 1;
			else if(kw == "dark")
				scheme |= 2;
			else if(kw == "normal" || kw == "only")
			{
			}
			else if(kw == "inherit" || kw == "initial" || kw == "unset" || kw == "revert")
			{
				ok = false;
				break;
			}
		}

		if(ok) add_parsed_property(_color_scheme_, property_value(scheme, important));
	}

	// stored as "flags:list", the list for getComputedStyle
	void style::parse_will_change(const css_token_vector& value, bool important)
	{
		int flags = 0;
		bool ok = true;
		if(value.size() == 1 && value[0].ident() == "auto")
		{
			add_parsed_property(_will_change_, property_value(std::string("auto"), important));
			return;
		}

		for(const auto& layer : parse_comma_separated_list(value))
		{
			if(layer.size() != 1 || layer[0].type != IDENT)
			{
				ok = false;
				break;
			}

			std::string f = layer[0].ident();
			if(is_one_of(f, "auto", "will-change", "none", "inherit", "initial", "unset", "default", "revert", "revert-layer"))
			{
				ok = false;
				break;
			}

			if(is_one_of(f, "transform", "translate", "rotate", "scale", "perspective", "filter", "backdrop-filter", "offset-path",
			             "contain"))
			{
				flags |= will_change_stacking | will_change_containing;
			}
			else if(is_one_of(f, "opacity", "mask", "mask-image", "-webkit-mask", "-webkit-mask-image", "clip-path", "-webkit-clip-path",
			                  "mix-blend-mode", "isolation", "z-index", "view-transition-name", "-webkit-box-reflect"))
			{
				flags |= will_change_stacking;
			}
		}

		if(!ok) return;

		add_parsed_property(_will_change_, property_value(std::to_string(flags) + ":" + get_repr(value, 0, -1, true), important));
	}

	// only kept for getComputedStyle
	void style::parse_touch_action(const css_token_vector& value, bool important)
	{
		bool ok = !value.empty() && value.size() <= 3;
		if(ok && value.size() == 1 && is_one_of(value[0].ident(), "auto", "none", "manipulation"))
		{
		}
		else
		{
			int x = 0;
			int y = 0;
			int pinch = 0;

			for(const auto& tok : value)
			{
				std::string t = tok.ident();
				if(is_one_of(t, "pan-x", "pan-left", "pan-right") && !x)
					x = 1;
				else if(is_one_of(t, "pan-y", "pan-up", "pan-down") && !y)
					y = 1;
				else if(t == "pinch-zoom" && !pinch)
					pinch = 1;
				else
					ok = false;
			}
		}

		if(ok) add_parsed_property(_touch_action_, property_value(lowcase(get_repr(value, 0, -1, true)), important));
	}

	bool style::add_transform(const declaration& d)
	{
		switch(d.name)
		{
		case _transform_:
		{
			css_transform transform;
			if(parse_transform(d.value, transform))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
			}
		}

		break;

		case _translate_:
		case _rotate_:
		case _scale_:
			parse_single_transform(d.name, d.value, d.important);
			break;

		// x y [z]: z, a length, is kept for the computed value; boxes are drawn in 2D, where it changes nothing
		case _transform_origin_:
		{
			css_length x;
			css_length y;
			css_length z;
			int index = 0;
			if(!parse_bg_position(d.value, index, x, y, true)) break;

			if(index == static_cast<int>(d.value.size()))
			{
				add_parsed_property(d.name, property_value(length_vector{x, y}, d.important));
			}
			else if(index + 1 == static_cast<int>(d.value.size()) && z.from_token(d.value[index], f_length))
			{
				add_parsed_property(d.name, property_value(length_vector{x, y, z}, d.important));
			}
		}

		break;

		case _object_position_:
		{
			css_length x;
			css_length y;
			int index = 0;
			if(parse_bg_position(d.value, index, x, y, true) && index == static_cast<int>(d.value.size()))
			{
				add_parsed_property(d.name, property_value(length_vector{x, y}, d.important));
			}
		}

		break;

		case _perspective_:
		{
			constexpr auto none_val = split_css_values<1>("none");
			add_length_property(d.name, d.val, none_val, f_length | f_positive, d.important);
			break;
		}

		case _perspective_origin_:
		{
			css_length x;
			css_length y;
			int index = 0;
			if(parse_bg_position(d.value, index, x, y, true) && index == static_cast<int>(d.value.size()))
			{
				add_parsed_property(d.name, property_value(length_vector{x, y}, d.important));
			}
		}

		break;

		case _offset_:
			parse_offset(d.value, d.important);
			break;

		case _offset_path_:
			if(is_offset_path(d.value)) add_parsed_property(d.name, property_value(d.value, d.important));
			break;

		case _offset_rotate_:
			if(is_offset_rotate(d.value)) add_parsed_property(d.name, property_value(d.value, d.important));
			break;

		case _offset_distance_:
			add_length_property(d.name, d.val, css_values(), f_length_percentage, d.important);
			break;

		case _offset_position_:
		case _offset_anchor_:
		{
			css_length x;
			css_length y;
			int index = 0;

			if(d.ident == "auto" || (d.ident == "normal" && d.name == _offset_position_))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
			}
			else if(parse_bg_position(d.value, index, x, y, true) && index == static_cast<int>(d.value.size()))
			{
				add_parsed_property(d.name, property_value(length_vector{x, y}, d.important));
			}
		}

		break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_effect(const declaration& d)
	{
		web_color clr[4];

		switch(d.name)
		{
		case _box_shadow_:
		{
			std::vector<css_box_shadow> shadows;
			if(parse_box_shadows(d.value, d.container, shadows))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
			}
		}

		break;

		case _opacity_:
		{
			css_token buf;
			const css_token& val = number_token(d.val, buf, f_number | f_percentage, 0, 1);
			if(val.type == NUMBER || val.type == PERCENTAGE)
			{
				float v = val.type == PERCENTAGE ? val.n.number / 100.0f : val.n.number;

				add_parsed_property(d.name, property_value(std::max(0.0f, std::min(1.0f, v)), d.important));
			}
		}

		break;

		case _filter_:
		case _backdrop_filter_:
		{
			if(filter_syntax_ok(d.value, d.container))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
			}
		}

		break;

		case _clip_path_:
		{
			css_clip_path cp;
			if(parse_clip_path(d.value, cp))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
			}
		}

		break;

		case _color_scheme_:
			parse_color_scheme(d.value, d.important);
			break;

		case _color_:
			if(d.ident == "currentcolor")
			{
				inherit_property(d.name, d.important);
				break;
			}
			// fallthrough
		case _background_color_:
		case _outline_color_:
		case _column_rule_color_:
		case _accent_color_:
		case _border_top_color_:
		case _border_bottom_color_:
		case _border_left_color_:
		case _border_right_color_:
		case _text_fill_color_:
		case _text_stroke_color_:
			if(d.name == _outline_color_ && d.ident == "-webkit-focus-ring-color")
			{
				add_parsed_property(d.name, property_value(web_color(16, 16, 16), d.important));
			}
			else if(parse_color(d.val, *clr, d.container))
			{
				add_parsed_property(d.name, property_value(*clr, d.important));
			}

			break;

		case __webkit_tap_highlight_color_:
		case _caret_color_:
			if(d.name == _caret_color_ && d.ident == "auto")
			{
				add_parsed_property(d.name, property_value(web_color::current_color, d.important));
			}
			else if(d.value.size() == 1 && parse_color(d.val, *clr, d.container))
			{
				add_parsed_property(d.name, property_value(*clr, d.important));
			}

			break;

		case _will_change_:
			parse_will_change(d.value, d.important);
			break;

		case _touch_action_:
			parse_touch_action(d.value, d.important);
			break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_animation(const declaration& d)
	{
		switch(d.name)
		{
		case _transition_:
		{
			css_token_vector longhands[5];
			if(parse_transition_shorthand(d.value, longhands))
			{
				static const string_id ids[] = {_transition_property_, _transition_duration_, _transition_timing_function_,
				                                _transition_delay_, _transition_behavior_};

				for(int i = 0; i < 5; i++)
					add_parsed_property(ids[i], property_value(longhands[i], d.important));
			}
		}

		break;

		case _animation_:
		{
			css_token_vector longhands[8];
			if(parse_animation_shorthand(d.value, longhands))
			{
				static const string_id ids[] = {_animation_name_,      _animation_duration_,        _animation_timing_function_,
				                                _animation_delay_,     _animation_iteration_count_, _animation_direction_,
				                                _animation_fill_mode_, _animation_play_state_};

				for(int i = 0; i < 8; i++)
					add_parsed_property(ids[i], property_value(longhands[i], d.important));
			}
		}

		break;

		case _transition_property_:
		case _transition_duration_:
		case _transition_timing_function_:
		case _transition_delay_:
		case _animation_name_:
		case _animation_duration_:
		case _animation_timing_function_:
		case _animation_delay_:
		case _animation_iteration_count_:
		case _animation_direction_:
		case _animation_fill_mode_:
		case _animation_play_state_:
		case _animation_composition_:
			if(is_valid_animation_longhand(d.name, d.value))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
			}

			break;

		case _transition_behavior_:
		{
			bool ok = true;
			for(const auto& layer : parse_comma_separated_list(d.value))
			{
				if(layer.size() != 1 || !is_one_of(layer[0].ident(), "normal", "allow-discrete")) ok = false;
			}

			if(ok) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		case _animation_timeline_:
		{
			std::vector<anim_timeline> list;
			if(parse_animation_timelines(d.value, list)) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		case _animation_range_start_:
		case _animation_range_end_:
		{
			std::vector<anim_range_edge> list;
			if(parse_animation_range_edges(d.value, d.name == _animation_range_end_, list))
			{
				add_parsed_property(d.name, property_value(d.value, d.important));
			}
		}

		break;

		case _animation_range_:
		{
			css_token_vector starts;
			css_token_vector ends;
			if(parse_animation_range(d.value, starts, ends))
			{
				add_parsed_property(_animation_range_start_, property_value(starts, d.important));
				add_parsed_property(_animation_range_end_, property_value(ends, d.important));
			}
		}

		break;

		case _scroll_timeline_:
		case _view_timeline_:
		{
			css_token_vector item;
			for(const auto& t : d.value)
			{
				if(t.type == COMMA) break;
				if(t.type != WHITESPACE) item.push_back(t);
			}

			bool scroll = d.name == _scroll_timeline_;
			if(!item.empty() && item[0].type == IDENT && (item[0].name().starts_with("--") || item[0].ident() == "none") &&
			   (item.size() == 1 || (item.size() == 2 && parse_timeline_axis(item[1]) >= 0)))
			{
				add_parsed_property(scroll ? _scroll_timeline_name_ : _view_timeline_name_,
				                    property_value(css_token_vector{item[0]}, d.important));

				css_token_vector axis{item.size() == 2 ? item[1] : css_token(IDENT, "block")};
				add_parsed_property(scroll ? _scroll_timeline_axis_ : _view_timeline_axis_, property_value(axis, d.important));
			}
		}

		break;

		case _scroll_timeline_name_:
		case _view_timeline_name_:
		case _view_transition_name_:
			if(d.value.size() == 1 && d.value[0].type == IDENT) add_parsed_property(d.name, property_value(d.value, d.important));
			break;

		case _scroll_timeline_axis_:
		case _view_timeline_axis_:
			if(d.value.size() == 1 && parse_timeline_axis(d.value[0]) >= 0)
				add_parsed_property(d.name, property_value(d.value, d.important));
			break;

		case _view_timeline_inset_:
		{
			css_token_vector item;
			for(const auto& t : d.value)
			{
				if(t.type != WHITESPACE) item.push_back(t);
			}

			static constexpr auto auto_kw = split_css_values<1>("auto");
			bool ok = !item.empty() && item.size() <= 2;

			for(const auto& t : item)
			{
				css_length l;
				ok = ok && l.from_token(t, f_length_percentage, auto_kw);
			}

			if(ok) add_parsed_property(d.name, property_value(item, d.important));
		}

		break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_anchor(const declaration& d)
	{
		switch(d.name)
		{
		case _anchor_name_:
		case _position_area_:
		{
			bool ok = !d.value.empty();
			for(const auto& t : d.value)
			{
				if(t.type != IDENT && t.type != WHITESPACE && t.type != COMMA) ok = false;
			}

			if(ok) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		case _position_visibility_:
		{
			// anchors-valid and anchors-visible are older spellings
			bool ok = false;
			std::set<std::string> seen;

			for(const auto& t : d.value)
			{
				if(t.type == WHITESPACE) continue;

				std::string word = t.type == IDENT ? t.ident() : "";
				if(word == "anchors-valid")
					word = "anchor-valid";
				else if(word == "anchors-visible")
					word = "anchor-visible";

				ok = (word == "always" || word == "anchor-valid" || word == "anchor-visible" || word == "no-overflow") &&
				     seen.insert(word).second;
				if(!ok) break;
			}

			if(ok && (seen.size() == 1 || !seen.contains("always"))) add_parsed_property(d.name, property_value(d.value, d.important));
		}

		break;

		case _position_anchor_:
			if(d.value.size() == 1 && d.value[0].type == IDENT) add_parsed_property(d.name, property_value(d.value, d.important));
			break;

		default:
			return false;
		}

		return true;
	}

	bool style::add_svg(const declaration& d)
	{
		web_color clr[4];
		std::string str;

		switch(d.name)
		{
		case _cursor_:
		case _fill_:
		case _fill_opacity_:
		case _fill_rule_:
		case _stroke_:
		case _stroke_width_:
		case _stroke_opacity_:
		case _stroke_linecap_:
		case _stroke_linejoin_:
		case _stroke_miterlimit_:
		case _stroke_dasharray_:
		case _stroke_dashoffset_:
			str = get_repr(d.value, 0, -1, true);
			add_parsed_property(d.name, property_value(str, d.important));
			break;

		case _stop_color_:
			if(d.value.size() == 1 && parse_color(d.val, *clr, d.container))
			{
				add_parsed_property(d.name, property_value(get_repr(d.value, 0, -1, true), d.important));
			}

			break;

		case _stop_opacity_:
		{
			css_token buf;
			const css_token& val = number_token(d.val, buf, f_number | f_percentage, 0, 1);
			if(val.type == NUMBER || val.type == PERCENTAGE)
			{
				add_parsed_property(d.name, property_value(val.get_repr(), d.important));
			}
		}

		break;

		case _clip_rule_:
		case _text_anchor_:
		case _dominant_baseline_:
		case _alignment_baseline_:
		case _mask_type_:
		{
			static const std::map<string_id, std::vector<std::string>> keywords = {
				{_clip_rule_, {"nonzero", "evenodd"}},
				{_text_anchor_, {"start", "middle", "end"}},
				{_dominant_baseline_,
			     {"auto", "text-bottom", "alphabetic", "ideographic", "middle", "central", "mathematical", "hanging", "text-top"}},
				{_alignment_baseline_,
			     {"auto", "baseline", "before-edge", "text-bottom", "alphabetic", "ideographic", "middle", "central", "mathematical",
			      "text-top", "after-edge", "hanging", "text-before-edge", "text-after-edge", "bottom", "center", "top"}},
				{_mask_type_, {"luminance", "alpha"}},
			};

			const auto& list = keywords.at(d.name);
			if(d.value.size() == 1 && std::ranges::contains(list, d.ident))
			{
				add_parsed_property(d.name, property_value(d.ident, d.important));
			}
		}

		break;

		case _baseline_shift_:
		{
			css_length l;
			if(d.value.size() == 1 &&
			   (is_one_of(d.ident, "sub", "super", "baseline", "top", "center", "bottom") || l.from_token(d.val, f_length_percentage)))
			{
				add_parsed_property(d.name, property_value(get_repr(d.value, 0, -1, true), d.important));
			}
		}

		break;

		case _marker_start_:
		case _marker_mid_:
		case _marker_end_:
		{
			std::string url;
			if(d.value.size() == 1 && (d.ident == "none" || parse_url(d.val, url)))
			{
				add_parsed_property(d.name, property_value(get_repr(d.value, 0, -1, true), d.important));
			}
		}

		break;

		default:
			return false;
		}

		return true;
	}
} // namespace yurba::html
