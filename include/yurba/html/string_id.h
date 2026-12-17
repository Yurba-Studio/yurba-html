#ifndef YURBA_HTML_STRING_ID_H
#define YURBA_HTML_STRING_ID_H

#include <string>

namespace yurba::html
{

#define STRING_ID(...)                                                                                                 \
    enum string_id                                                                                                     \
    {                                                                                                                  \
        __VA_ARGS__                                                                                                    \
    };                                                                                                                 \
    const auto initial_string_ids = #__VA_ARGS__;

    STRING_ID(

        // HTML tags
        _a_, _abbr_, _acronym_, _address_, _applet_, _area_, _article_, _aside_, _audio_, _b_, _base_, _basefont_,
        _bdi_, _bdo_, _big_, _blockquote_, _body_, _br_, _button_, _canvas_, _caption_, _center_, _cite_, _code_, _col_,
        _colgroup_, _data_, _datalist_, _dd_, _del_, _details_, _dfn_, _dialog_, _dir_, _div_, _dl_, _dt_, _em_,
        _embed_, _fieldset_, _figcaption_, _figure_, _footer_, _form_, _frame_, _frameset_, _h1_, _h2_, _h3_, _h4_,
        _h5_, _h6_, _head_, _header_, _hr_, _html_, _i_, _iframe_, _img_, _input_, _ins_, _kbd_, _label_, _legend_,
        _li_, _link_, _main_, _map_, _mark_, _meta_, _meter_, _nav_, _noframes_, _noscript_, _object_, _ol_, _optgroup_,
        _option_, _output_, _p_, _param_, _picture_, _pre_, _progress_, _q_, _rp_, _rt_, _ruby_, _s_, _samp_, _script_,
        _section_, _select_, _small_, _source_, _span_, _strike_, _strong_, _style_, _sub_, _summary_, _sup_, _svg_,
        _table_, _tbody_, _td_, _template_, _textarea_, _tfoot_, _th_, _thead_, _time_, _title_, _tr_, _track_, _tt_,
        _u_, _ul_, _var_, _video_, _wbr_,

        // the engine's internal tags
        __tag_before_, // real tags can't start with '-'
        __tag_after_,
        __tag_placeholder_, // <input>/<textarea> text: the value or the placeholder
        __tag_field_text_,  // <textarea> content box
        __tag_select_arrow_, // <select> arrow
        __tag_slider_track_, // <input type=range>: the track, with the thumb between two gaps
        __tag_slider_gap_,
        __tag_slider_thumb_,
        __tag_meter_inner_,        // <progress>/<meter>: holds the bar (::-webkit-progress-inner-element)
        __tag_meter_bar_,          // ::-webkit-progress-bar, ::-webkit-meter-bar
        __tag_meter_value_,        // its fill: ::-webkit-progress-value, ::-webkit-meter-*-value
        __tag_meter_native_bar_,   // the native look (appearance: auto), styled by hints only
        __tag_meter_native_value_,
        __tag_first_line_,   // a ::first-line box around text of the first line
        __tag_backdrop_,     // modal dialog's ::backdrop, a box just before it covering the page

        // CSS pseudo-elements
        _before_, _after_, _placeholder_, _backdrop_,
        __webkit_scrollbar_, __webkit_scrollbar_thumb_, __webkit_scrollbar_track_, __webkit_scrollbar_track_piece_,
        __webkit_scrollbar_corner_, __webkit_scrollbar_button_, __webkit_resizer_,
        __webkit_slider_thumb_, __webkit_slider_runnable_track_,
        __webkit_progress_bar_, __webkit_progress_value_, __moz_progress_bar_, __webkit_meter_bar_,
        __webkit_meter_optimum_value_, __webkit_meter_suboptimum_value_, __webkit_meter_even_less_good_value_,
        __moz_meter_bar_,

        // CSS pseudo-classes
        _root_, _only_child_, _only_of_type_, _first_child_, _first_of_type_, _last_child_, _last_of_type_, _nth_child_,
        _nth_of_type_, _nth_last_child_, _nth_last_of_type_, _is_, _where_, _not_, _lang_,

        _active_, _hover_, _focus_, _focus_within_, _focus_visible_,

        _has_, _any_link_, _checked_, _disabled_, _enabled_, _required_, _optional_, _read_only_,
        _read_write_, _placeholder_shown_, _default_, _valid_, _defined_, _empty_, _invalid_, _in_range_, _out_of_range_, _user_valid_, _user_invalid_, _indeterminate_,

        // CSS property names
        // Side properties must go top, right, bottom, left and corner properties top-left, top-right, bottom-right,
        // bottom-left: style::add_four_properties() relies on it.
        _background_, _background_color_, _background_image_, _background_image_baseurl_, _background_repeat_,
        _background_origin_, _background_clip_, _background_attachment_, _background_size_, _background_position_,
        _background_position_x_, _background_position_y_, _background_gradient_,

        _border_, _border_width_, _border_style_, _border_color_,

        _border_spacing_, __yurbahtml_border_spacing_x_, __yurbahtml_border_spacing_y_,

        _border_top_, _border_right_, _border_bottom_, _border_left_,

        _border_top_style_, _border_right_style_, _border_bottom_style_, _border_left_style_,

        _border_top_width_, _border_right_width_, _border_bottom_width_, _border_left_width_,

        _border_top_color_, _border_right_color_, _border_bottom_color_, _border_left_color_,

        _border_radius_, _border_radius_x_, _border_radius_y_,

        _border_top_left_radius_, _border_top_right_radius_, _border_bottom_right_radius_, _border_bottom_left_radius_,

        _border_top_left_radius_x_, _border_top_right_radius_x_, _border_bottom_right_radius_x_,
        _border_bottom_left_radius_x_,

        _border_top_left_radius_y_, _border_top_right_radius_y_, _border_bottom_right_radius_y_,
        _border_bottom_left_radius_y_,

        _list_style_, _list_style_type_, _list_style_position_, _list_style_image_, _list_style_image_baseurl_,

        _margin_, _margin_top_, _margin_right_, _margin_bottom_, _margin_left_,

        _padding_, _padding_top_, _padding_right_, _padding_bottom_, _padding_left_,

        _font_, _font_family_, _font_style_, _font_variant_, _font_weight_, _font_size_, _line_height_, _font_variation_settings_,
        _text_decoration_, _text_decoration_style_, _text_decoration_line_, _text_decoration_color_,
        _text_decoration_thickness_, _text_emphasis_, _text_emphasis_style_, _text_emphasis_color_,
        _text_emphasis_position_,

        _white_space_, _text_align_, _vertical_align_, _color_, _width_, _height_, _min_width_, _min_height_,
        _max_width_, _max_height_, _position_, _overflow_, _display_, _visibility_, _appearance_, _box_sizing_,
        _z_index_, _float_, _clear_, _text_indent_, _letter_spacing_, _top_, _right_, _bottom_, _left_, _cursor_, _content_,
        _border_collapse_, _text_transform_,

        _flex_, _flex_flow_, _flex_direction_, _flex_wrap_, _justify_content_, _align_items_, _align_content_,
        _align_self_, _flex_grow_, _flex_shrink_, _flex_basis_,

        _caption_side_, _order_,

        _gap_, _row_gap_, _column_gap_, _grid_gap_, _grid_row_gap_, _grid_column_gap_,

        _inset_, _overflow_x_, _overflow_y_, _overflow_anchor_, _object_fit_, _object_position_, _text_overflow_,

        _filter_, _backdrop_filter_,
        _opacity_, _transform_, _transform_origin_, _box_shadow_, _text_shadow_, _mix_blend_mode_, _scroll_snap_type_, _scroll_snap_align_, _field_sizing_, _text_wrap_, _translate_, _rotate_, _scale_,
        _mask_, _mask_image_, _mask_image_baseurl_, _mask_position_, _mask_position_x_, _mask_position_y_, _mask_size_,
        _mask_repeat_, _mask_origin_, _mask_clip_, _mask_composite_,

        _transition_, _transition_property_, _transition_duration_, _transition_timing_function_, _transition_delay_,
        _animation_, _animation_name_, _animation_duration_, _animation_timing_function_, _animation_delay_,
        _animation_iteration_count_, _animation_direction_, _animation_fill_mode_, _animation_play_state_,

        _grid_, _grid_template_, _grid_template_columns_, _grid_template_rows_, _grid_template_areas_, _grid_auto_columns_,
        _grid_auto_rows_, _grid_auto_flow_, _grid_area_, _grid_row_, _grid_column_, _grid_row_start_, _grid_row_end_,
        _grid_column_start_, _grid_column_end_, _justify_items_, _justify_self_, _place_items_, _place_self_,
        _place_content_,

        _counter_reset_, _counter_increment_,

        _word_break_, _line_break_, _overflow_wrap_, _word_wrap_, _pointer_events_, _user_select_, _app_region_, _image_rendering_, _table_layout_, _print_color_adjust_, _zoom_,
        _tab_size_, _accent_color_, _word_spacing_, _clip_path_, _clip_, _writing_mode_, _direction_,
        _outline_, _outline_style_, _outline_width_, _outline_color_, _outline_offset_,
        _columns_, _column_count_, _column_width_, _column_rule_, _column_rule_width_,
        _column_rule_style_, _column_rule_color_, _column_fill_, _column_span_, _break_inside_, _break_before_, _break_after_, _orphans_, _widows_,
        _page_break_inside_, _page_break_before_, _page_break_after_,
        _contain_, _content_visibility_, _contain_intrinsic_size_, _contain_intrinsic_width_, _contain_intrinsic_height_,
        _contain_intrinsic_inline_size_, _contain_intrinsic_block_size_,
        _border_image_, _border_image_source_, _border_image_slice_, _border_image_width_, _border_image_outset_,
        _border_image_repeat_, _border_image_baseurl_,
        _margin_inline_, _margin_block_, _margin_inline_start_, _margin_inline_end_, _margin_block_start_,
        _margin_block_end_, _padding_inline_, _padding_block_, _padding_inline_start_, _padding_inline_end_,
        _padding_block_start_, _padding_block_end_, _inset_inline_, _inset_block_, _inset_inline_start_,
        _inset_inline_end_, _inset_block_start_, _inset_block_end_, _border_inline_, _border_block_,
        _border_inline_start_, _border_inline_end_, _border_block_start_, _border_block_end_,
        _border_inline_width_, _border_inline_style_, _border_inline_color_, _border_block_width_,
        _border_block_style_, _border_block_color_, _border_inline_start_width_, _border_inline_start_style_,
        _border_inline_start_color_, _border_inline_end_width_, _border_inline_end_style_, _border_inline_end_color_,
        _border_block_start_width_, _border_block_start_style_, _border_block_start_color_, _border_block_end_width_,
        _border_block_end_style_, _border_block_end_color_, _min_inline_size_,
        _min_block_size_, _max_inline_size_, _max_block_size_,

        _text_fill_color_, _text_stroke_, _text_stroke_width_, _text_stroke_color_,
        _scrollbar_width_, _scrollbar_color_, _scrollbar_gutter_, _scrollbar_thumb_color_, _scrollbar_track_color_,
        __webkit_box_orient_, __webkit_line_clamp_, _line_clamp_, __webkit_hyphens_, _hyphens_, _text_orientation_, __webkit_text_orientation_, _hyphenate_character_, _host_, _host_context_, _slotted_,
        _part_, _slot_, _animation_timeline_, _animation_range_, _animation_range_start_, _animation_range_end_, _animation_composition_,
        _scroll_timeline_, _scroll_timeline_name_, _scroll_timeline_axis_, _view_timeline_, _view_timeline_name_,
        _view_timeline_axis_, _view_timeline_inset_, _view_transition_name_, _anchor_name_, _position_anchor_, _position_area_, _position_visibility_,
        _fill_, _fill_opacity_, _fill_rule_, _stroke_, _stroke_width_, _stroke_opacity_, _stroke_linecap_,
        _stroke_linejoin_, _stroke_miterlimit_, _stroke_dasharray_, _stroke_dashoffset_,
        _stop_color_, _stop_opacity_, _clip_rule_, _text_anchor_, _dominant_baseline_, _alignment_baseline_,
        _baseline_shift_, _marker_start_, _marker_mid_, _marker_end_, _mask_type_,

        _resize_, _scroll_behavior_, _touch_action_, _isolation_, _will_change_, _text_underline_offset_,
        _text_underline_position_, _text_decoration_skip_ink_, _text_rendering_, _text_size_adjust_,
        __webkit_tap_highlight_color_, __webkit_font_smoothing_, __webkit_user_drag_, _backface_visibility_,
        _transform_style_, _perspective_, _perspective_origin_, _transform_box_, _quotes_, _font_feature_settings_,
        _font_variant_numeric_, _font_variant_ligatures_, _font_variant_caps_, _font_variant_east_asian_,
        _font_variant_position_, _font_variant_alternates_, _font_variant_emoji_, _font_kerning_, _font_synthesis_,
        _font_synthesis_weight_, _font_synthesis_style_, _font_synthesis_small_caps_, _font_optical_sizing_,
        _font_stretch_, _overscroll_behavior_, _overscroll_behavior_x_, _overscroll_behavior_y_,
        _overscroll_behavior_inline_, _overscroll_behavior_block_, _unicode_bidi_,
        _border_start_start_radius_, _border_start_end_radius_, _border_end_start_radius_, _border_end_end_radius_,
        // -x then -y longhands, same order as the physical corners
        _border_start_start_radius_x_, _border_start_end_radius_x_, _border_end_start_radius_x_, _border_end_end_radius_x_,
        _border_start_start_radius_y_, _border_start_end_radius_y_, _border_end_start_radius_y_, _border_end_end_radius_y_,
        // sides in top, right, bottom, left order like the other side properties
        _scroll_margin_, _scroll_margin_top_, _scroll_margin_right_, _scroll_margin_bottom_, _scroll_margin_left_,
        _scroll_margin_block_, _scroll_margin_inline_, _scroll_margin_block_start_, _scroll_margin_block_end_,
        _scroll_margin_inline_start_, _scroll_margin_inline_end_,
        _scroll_padding_, _scroll_padding_top_, _scroll_padding_right_, _scroll_padding_bottom_, _scroll_padding_left_,
        _scroll_padding_block_, _scroll_padding_inline_, _scroll_padding_block_start_, _scroll_padding_block_end_,
        _scroll_padding_inline_start_, _scroll_padding_inline_end_,
        _forced_color_adjust_, _speak_, _caret_color_, _scroll_snap_stop_, _counter_set_, _white_space_collapse_,
        _text_wrap_mode_, _text_wrap_style_, _text_align_last_, _box_decoration_break_, _interpolate_size_,
        _transition_behavior_,
        __webkit_box_pack_, __webkit_box_align_, __webkit_box_flex_, __webkit_box_direction_, __webkit_box_ordinal_group_,

        // kept for scripts only: the engine draws nothing from them
        _offset_, _offset_path_, _offset_position_, _offset_distance_, _offset_rotate_, _offset_anchor_, _mask_mode_,
        _background_blend_mode_, _container_scroll_state_,

        // some CSS dimensions
        _deg_, _grad_, _rad_, _turn_,

        // some CSS property values
        _initial_, _auto_, _none_, _all_, _linear_gradient_, _repeating_linear_gradient_, _radial_gradient_,
        _repeating_radial_gradient_, _conic_gradient_, _repeating_conic_gradient_,

        _prefers_color_scheme_, _light_, _dark_, _color_scheme_, _only_, _prefers_reduced_motion_, _reduce_, _no_preference_,
        _prefers_contrast_, _more_, _less_, _custom_, _prefers_reduced_transparency_, _any_hover_, _pointer_,
        _any_pointer_, _coarse_, _fine_, _scripting_, _initial_only_, _update_, _fast_, _slow_, _color_gamut_, _srgb_,
        _p3_, _rec2020_, _dynamic_range_, _standard_, _high_, _forced_colors_,
        _display_mode_, _browser_, _standalone_, _minimal_ui_, _fullscreen_, _picture_in_picture_,
        _window_controls_overlay_, _overflow_block_, _overflow_inline_, _paged_, _scroll_,

        _container_type_, _container_name_, _normal_, _inline_size_, _block_size_,

        _charset_, _layer_, _supports_, _import_, _media_, _container_, _font_face_, _keyframes_, _and_, _or_, _boolean_, _plain_, _range_, _discrete_,
        _integer_, _length_, _resolution_, _ratio_, _keyword_, _orientation_, _portrait_, _landscape_, _device_width_,
        _device_height_, _aspect_ratio_, _device_aspect_ratio_, _color_index_, _monochrome_,

        // appended so the ids above keep their values
        _scope_, )
#undef STRING_ID
    extern const string_id empty_id; // _id("")
    extern const string_id star_id;  // _id("*")

    string_id          _id(const std::string& str);
    const std::string& _s(string_id id);

    // Process-lifetime allocations happen between begin() and end(prev), so the host can give them their own heap.
    void set_long_lived_hooks(void* (*begin)(), void (*end)(void* prev));
    struct long_lived_scope
    {
        void* prev;
        long_lived_scope();
        ~long_lived_scope();
        long_lived_scope(const long_lived_scope&)            = delete;
        long_lived_scope& operator=(const long_lived_scope&) = delete;
    };

    // the same for short-lived allocations (parser trees, style sheet tokens, text pieces until their line is joined)
    void set_scratch_hooks(void* (*begin)(), void (*end)(void* prev));
    struct scratch_scope
    {
        void* prev;
        scratch_scope();
        ~scratch_scope();
        scratch_scope(const scratch_scope&)            = delete;
        scratch_scope& operator=(const scratch_scope&) = delete;
    };

    // Threads the engine starts take the allocation tag of the thread that starts them.
    void     set_thread_tag_hooks(unsigned (*get)(), void (*set)(unsigned tag));
    unsigned thread_tag();
    void     set_thread_tag(unsigned tag);

} // namespace yurba::html

#endif // YURBA_HTML_STRING_ID_H
