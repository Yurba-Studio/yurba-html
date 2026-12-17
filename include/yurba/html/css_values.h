#ifndef YURBA_HTML_CSS_VALUES_H
#define YURBA_HTML_CSS_VALUES_H

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace yurba::html
{
    template <std::size_t N> constexpr auto split_css_values(std::string_view str)
    {
        std::array<std::string_view, N> result{};
        std::size_t                     start = 0;
        std::size_t                     index = 0;

        for(std::size_t i = 0; i <= str.size(); ++i)
        {
            if(i == str.size() || str[i] == ';')
            {
                result[index++] = str.substr(start, i - start);
                start           = i + 1;
            }
        }
        return result;
    }

    struct css_values
    {
        const std::string_view* data = nullptr;
        std::size_t             size = 0;

        template <std::size_t N>
        css_values(const std::array<std::string_view, N>& data) :
            data(data.data()),
            size(data.size())
        {
        }

        css_values() = default;

        std::optional<int> value_index(const std::string_view& str) const
        {
            for(std::size_t i = 0; i < size; i++)
            {
                if(data[i] == str)
                {
                    return static_cast<int>(i);
                }
            }
            return std::nullopt;
        }

        bool has(const std::string_view& str) const
        {
            return value_index(str).has_value();
        }

        std::string_view value_by_index(std::size_t index) const
        {
            if(index < size)
            {
                return data[index];
            }
            return "";
        }
    };

    inline constexpr auto style_display_strings = split_css_values<24>(
        "none;block;inline;inline-block;inline-table;list-item;table;table-caption;table-cell;table-column;"
        "table-column-group;table-footer-group;table-header-group;table-row;table-row-group;inline-text;flex;"
        "inline-flex;grid;inline-grid;contents;flow-root;-webkit-box;-webkit-inline-box");

    enum style_display
    {
        display_none,
        display_block,
        display_inline,
        display_inline_block,
        display_inline_table,
        display_list_item,
        display_table,
        display_table_caption,
        display_table_cell,
        display_table_column,
        display_table_column_group,
        display_table_footer_group,
        display_table_header_group,
        display_table_row,
        display_table_row_group,
        display_inline_text,
        display_flex,
        display_inline_flex,
        display_grid,
        display_inline_grid,
        display_contents,  // no box; children are laid out as the parent's children
        display_flow_root, // computed as display_block with css_properties::is_flow_root()
        display_webkit_box,        // legacy flexbox; computes to flex, or to flow-root with -webkit-box-orient: vertical
        display_webkit_inline_box, // computes to inline-flex or inline-block
    };

    inline constexpr auto object_fit_strings = split_css_values<5>("fill;contain;cover;none;scale-down");
    enum object_fit
    {
        object_fit_fill,
        object_fit_contain,
        object_fit_cover,
        object_fit_none,
        object_fit_scale_down,
    };

    // single-value syntax only
    inline constexpr auto text_overflow_strings = split_css_values<2>("clip;ellipsis");
    enum text_overflow
    {
        text_overflow_clip,
        text_overflow_ellipsis,
    };

    // grid-auto-flow bits
    enum grid_auto_flow
    {
        grid_auto_flow_row    = 0,
        grid_auto_flow_column = 1,
        grid_auto_flow_dense  = 2,
    };

    inline constexpr auto font_size_strings =
        split_css_values<9>("xx-small;x-small;small;medium;large;x-large;xx-large;smaller;larger");

    enum font_size
    {
        font_size_xx_small,
        font_size_x_small,
        font_size_small,
        font_size_medium,
        font_size_large,
        font_size_x_large,
        font_size_xx_large,
        font_size_smaller,
        font_size_larger,
    };

    inline constexpr auto line_height_strings = split_css_values<1>("normal");

    enum line_height
    {
        line_height_normal
    };

    inline constexpr auto font_style_strings = split_css_values<2>("normal;italic");

    enum font_style
    {
        font_style_normal,
        font_style_italic
    };

    inline constexpr auto font_system_family_name_strings =
        split_css_values<6>("caption;icon;menu;message-box;small-caption;status-bar");

    inline constexpr auto font_variant_strings = split_css_values<2>("normal;small-caps");

    enum font_variant
    {
        font_variant_normal,
        font_variant_small_caps
    };

    inline constexpr auto font_weight_strings = split_css_values<4>("normal;bold;bolder;lighter");

    enum font_weight
    {
        font_weight_normal,
        font_weight_bold,
        font_weight_bolder,
        font_weight_lighter,
    };

    inline constexpr auto list_style_type_strings = split_css_values<47>(
        "none;circle;disc;square;armenian;cjk-ideographic;decimal;decimal-leading-zero;georgian;hebrew;hiragana;"
        "hiragana-iroha;katakana;katakana-iroha;lower-alpha;lower-greek;lower-latin;lower-roman;upper-alpha;"
        "upper-latin;upper-roman;disclosure-open;disclosure-closed;"
        "arabic-indic;persian;devanagari;bengali;gurmukhi;gujarati;oriya;tamil;telugu;kannada;malayalam;thai;lao;"
        "tibetan;myanmar;khmer;mongolian;cjk-decimal;lower-armenian;upper-armenian;hangul;hangul-consonant;"
        "cjk-earthly-branch;cjk-heavenly-stem");

    enum list_style_type
    {
        list_style_type_none,
        list_style_type_circle,
        list_style_type_disc,
        list_style_type_square,
        list_style_type_armenian,
        list_style_type_cjk_ideographic,
        list_style_type_decimal,
        list_style_type_decimal_leading_zero,
        list_style_type_georgian,
        list_style_type_hebrew,
        list_style_type_hiragana,
        list_style_type_hiragana_iroha,
        list_style_type_katakana,
        list_style_type_katakana_iroha,
        list_style_type_lower_alpha,
        list_style_type_lower_greek,
        list_style_type_lower_latin,
        list_style_type_lower_roman,
        list_style_type_upper_alpha,
        list_style_type_upper_latin,
        list_style_type_upper_roman,
        list_style_type_disclosure_open,   // <summary> of an open <details>
        list_style_type_disclosure_closed,
        // numeric systems
        list_style_type_arabic_indic,
        list_style_type_persian,
        list_style_type_devanagari,
        list_style_type_bengali,
        list_style_type_gurmukhi,
        list_style_type_gujarati,
        list_style_type_oriya,
        list_style_type_tamil,
        list_style_type_telugu,
        list_style_type_kannada,
        list_style_type_malayalam,
        list_style_type_thai,
        list_style_type_lao,
        list_style_type_tibetan,
        list_style_type_myanmar,
        list_style_type_khmer,
        list_style_type_mongolian,
        list_style_type_cjk_decimal,
        list_style_type_lower_armenian,
        list_style_type_upper_armenian,
        list_style_type_hangul,
        list_style_type_hangul_consonant,
        list_style_type_cjk_earthly_branch,
        list_style_type_cjk_heavenly_stem,
        list_style_type_string, // a <string> value, see css_properties::get_list_marker_string
    };

    inline constexpr auto list_style_position_strings = split_css_values<2>("inside;outside");

    enum list_style_position
    {
        list_style_position_inside,
        list_style_position_outside
    };

    inline constexpr auto vertical_align_strings =
        split_css_values<8>("baseline;sub;super;top;text-top;middle;bottom;text-bottom");

    enum vertical_align
    {
        va_baseline,
        va_sub,
        va_super,
        va_top,
        va_text_top,
        va_middle,
        va_bottom,
        va_text_bottom,
        va_length, // a <length-percentage>, see css_properties::get_va_shift
    };

    inline constexpr auto border_width_strings = split_css_values<3>("thin;medium;thick");

    enum border_width
    {
        border_width_thin,
        border_width_medium,
        border_width_thick
    };

    constexpr float                border_width_thin_value   = 1;
    constexpr float                border_width_medium_value = 3;
    constexpr float                border_width_thick_value  = 5;
    constexpr std::array<float, 3> border_width_values       = {border_width_thin_value, border_width_medium_value,
                                                                border_width_thick_value};

    inline constexpr auto border_style_strings =
        split_css_values<10>("none;hidden;dotted;dashed;solid;double;groove;ridge;inset;outset");

    enum border_style
    {
        border_style_none,
        border_style_hidden,
        border_style_dotted,
        border_style_dashed,
        border_style_solid,
        border_style_double,
        border_style_groove,
        border_style_ridge,
        border_style_inset,
        border_style_outset
    };

    inline constexpr auto element_float_strings = split_css_values<5>("none;left;right;inline-start;inline-end");

    enum element_float
    {
        float_none,
        float_left,
        float_right,
        float_inline_start, // resolved against direction in css_properties::compute
        float_inline_end,
    };

    inline constexpr auto element_clear_strings = split_css_values<6>("none;left;right;both;inline-start;inline-end");

    enum element_clear
    {
        clear_none,
        clear_left,
        clear_right,
        clear_both,
        clear_inline_start, // resolved against direction in css_properties::compute
        clear_inline_end,
    };

    // Desktop windows have no dynamic toolbars, so sv*, lv* and dv* all equal v*.
    inline constexpr auto css_units_strings =
        split_css_values<52>("none;%;in;cm;mm;em;ex;pt;pc;px;vw;vh;vmin;vmax;rem;ch;q;lh;rlh;cap;ic;rex;rch;rcap;ric;vi;vb;svw;svh;svi;svb;svmin;svmax;lvw;lvh;lvi;lvb;lvmin;lvmax;dvw;dvh;dvi;dvb;dvmin;dvmax;cqw;cqh;cqi;cqb;cqmin;cqmax");

    enum css_units : uint8_t // see css_length
    {
        css_units_none,
        css_units_percentage,
        css_units_in,
        css_units_cm,
        css_units_mm,
        css_units_em,
        css_units_ex,
        css_units_pt,
        css_units_pc,
        css_units_px,
        css_units_vw,
        css_units_vh,
        css_units_vmin,
        css_units_vmax,
        css_units_rem,
        css_units_ch,
        css_units_q,
        css_units_lh,
        css_units_rlh,
        css_units_cap,
        css_units_ic,
        css_units_rex,
        css_units_rch,
        css_units_rcap,
        css_units_ric,
        css_units_vi,
        css_units_vb,
        css_units_svw,
        css_units_svh,
        css_units_svi,
        css_units_svb,
        css_units_svmin,
        css_units_svmax,
        css_units_lvw,
        css_units_lvh,
        css_units_lvi,
        css_units_lvb,
        css_units_lvmin,
        css_units_lvmax,
        css_units_dvw,
        css_units_dvh,
        css_units_dvi,
        css_units_dvb,
        css_units_dvmin,
        css_units_dvmax,
        css_units_cqw,
        css_units_cqh,
        css_units_cqi,
        css_units_cqb,
        css_units_cqmin,
        css_units_cqmax,
        css_units_calc, // calc(), min(), max(), clamp(); see css_length::calc()
    };

    inline constexpr auto background_attachment_strings = split_css_values<3>("scroll;fixed;local");

    enum background_attachment
    {
        background_attachment_scroll,
        background_attachment_fixed,
        background_attachment_local
    };

    inline constexpr auto background_repeat_strings = split_css_values<4>("repeat;repeat-x;repeat-y;no-repeat");

    enum background_repeat
    {
        background_repeat_repeat,
        background_repeat_repeat_x,
        background_repeat_repeat_y,
        background_repeat_no_repeat
    };

    // Two keywords, or space or round alone, are kept for scripts above the keyword they are drawn as: the pair's
    // x + 1 in bits 4-7 and y + 1 in bits 8-11, indexes of background_repeat_pair_strings.
    inline constexpr auto background_repeat_pair_strings = split_css_values<4>("repeat;space;round;no-repeat");
    constexpr int         background_repeat_drawn        = 0xF;

    // mask-composite: the operation, and from bit 4 up which of the older names was written, plus 1
    inline constexpr auto mask_composite_strings        = split_css_values<4>("add;subtract;intersect;exclude");
    inline constexpr auto mask_composite_legacy_strings = split_css_values<12>(
        "clear;copy;source-over;source-in;source-out;source-atop;destination-over;destination-in;destination-out;"
        "destination-atop;xor;plus-lighter");
    constexpr int mask_composite_drawn = 0xF;

    inline constexpr auto mask_mode_strings = split_css_values<3>("match-source;alpha;luminance");

    enum mask_composite
    {
        mask_composite_add,
        mask_composite_subtract,
        mask_composite_intersect,
        mask_composite_exclude
    };

    inline constexpr auto background_box_strings = split_css_values<4>("border-box;padding-box;content-box;text");
    // background_box_strings and the values only masks have
    inline constexpr auto mask_box_strings =
        split_css_values<8>("border-box;padding-box;content-box;text;no-clip;fill-box;stroke-box;view-box");

    enum background_box
    {
        background_box_border,
        background_box_padding,
        background_box_content,
        background_box_text,
        mask_box_no_clip,
        mask_box_fill,
        mask_box_stroke,
        mask_box_view
    };

    inline constexpr auto background_position_strings = split_css_values<5>("left;right;top;bottom;center");
    inline constexpr std::array<float, 5> background_position_percentages = {0, 100, 0, 100, 50};

    enum background_position
    {
        background_position_left,
        background_position_right,
        background_position_top,
        background_position_bottom,
        background_position_center,
    };

    inline constexpr auto element_position_strings = split_css_values<5>("static;relative;absolute;fixed;sticky");

    enum element_position
    {
        element_position_static,
        element_position_relative,
        element_position_absolute,
        element_position_fixed,
        element_position_sticky,
    };

    inline constexpr auto text_align_strings = split_css_values<11>(
        "left;right;center;justify;start;end;-webkit-center;-webkit-left;-webkit-right;match-parent;-webkit-match-parent");

    enum text_align
    {
        text_align_left,
        text_align_right,
        text_align_center,
        text_align_justify,
        text_align_start,
        text_align_end,
        text_align_webkit_center, // <center>: centers inline content and block-level children
        text_align_webkit_left,
        text_align_webkit_right,
        text_align_match_parent,  // computed from the parent's value in css_properties::compute
        text_align_webkit_match_parent,
    };

    inline constexpr auto text_transform_strings =
        split_css_values<6>("none;capitalize;uppercase;lowercase;full-width;full-size-kana");

    enum text_transform
    {
        text_transform_none,
        text_transform_capitalize,
        text_transform_uppercase,
        text_transform_lowercase,
        text_transform_full_width,
        text_transform_full_size_kana
    };

    inline constexpr auto white_space_strings = split_css_values<5>("normal;nowrap;pre;pre-line;pre-wrap");

    enum white_space
    {
        white_space_normal,
        white_space_nowrap,
        white_space_pre,
        white_space_pre_line,
        white_space_pre_wrap
    };
    // white-space is a shorthand for this and text-wrap-mode
    enum white_space_collapse
    {
        ws_collapse_collapse,
        ws_collapse_discard,
        ws_collapse_preserve,
        ws_collapse_preserve_breaks,
        ws_collapse_preserve_spaces,
        ws_collapse_break_spaces,
    };

    inline constexpr auto overflow_strings = split_css_values<7>("visible;hidden;scroll;auto;no-display;no-content;clip");

    enum width_keyword
    {
        width_auto,
        width_min_content,
        width_max_content,
        width_fit_content,
        width_stretch,     // available size minus margins, aka -webkit-fill-available
    };

    enum overflow
    {
        overflow_visible,
        overflow_hidden,
        overflow_scroll,
        overflow_auto,
        overflow_no_display,
        overflow_no_content,
        overflow_clip // only in overflow-x/y, see css_properties::m_overflow_clip_x
    };

    inline constexpr auto background_size_strings = split_css_values<3>("auto;cover;contain");

    enum background_size
    {
        background_size_auto, // must be first, see parse_bg_size
        background_size_cover,
        background_size_contain,
    };

    inline constexpr auto visibility_strings = split_css_values<3>("visible;hidden;collapse");

    enum visibility
    {
        visibility_visible,
        visibility_hidden,
        visibility_collapse,
    };

    inline constexpr auto border_collapse_strings = split_css_values<2>("collapse;separate");

    enum border_collapse
    {
        border_collapse_collapse,
        border_collapse_separate,
    };

    inline constexpr auto content_property_strings =
        split_css_values<6>("none;normal;open-quote;close-quote;no-open-quote;no-close-quote");

    enum content_property
    {
        content_property_none,
        content_property_normal,
        content_property_open_quote,
        content_property_close_quote,
        content_property_no_open_quote,
        content_property_no_close_quote,
    };

    inline constexpr auto appearance_strings = split_css_values<17>(
        "none;auto;menulist-button;textfield;button;checkbox;listbox;menulist;meter;progress-bar;push-button;radio;"
        "searchfield;slider-horizontal;square-button;textarea");

    enum appearance
    {
        appearance_none,
        appearance_auto,
        appearance_menulist_button,
        appearance_textfield,
        appearance_button,
        appearance_checkbox,
        appearance_listbox,
        appearance_menulist,
        appearance_meter,
        appearance_progress_bar,
        appearance_push_button,
        appearance_radio,
        appearance_searchfield,
        appearance_slider_horizontal,
        appearance_square_button,
        appearance_textarea,
    };

    inline constexpr auto box_sizing_strings = split_css_values<2>("content-box;border-box");

    enum box_sizing
    {
        box_sizing_content_box,
        box_sizing_border_box,
    };

    inline constexpr auto text_wrap_strings = split_css_values<5>("wrap;nowrap;balance;pretty;stable");

    enum text_wrap
    {
        text_wrap_wrap,
        text_wrap_nowrap,
        text_wrap_balance,
        text_wrap_pretty,
        text_wrap_stable,
    };

    inline constexpr auto field_sizing_strings = split_css_values<2>("fixed;content");

    inline constexpr auto box_orient_strings = split_css_values<4>("horizontal;vertical;inline-axis;block-axis");

    enum field_sizing
    {
        field_sizing_fixed,
        field_sizing_content,
    };

    inline constexpr auto mix_blend_mode_strings = split_css_values<16>(
        "normal;multiply;screen;overlay;darken;lighten;color-dodge;color-burn;hard-light;soft-light;difference;"
        "exclusion;hue;saturation;color;luminosity");

    enum mix_blend_mode
    {
        mix_blend_mode_normal,
        mix_blend_mode_multiply,
        mix_blend_mode_screen,
        mix_blend_mode_overlay,
        mix_blend_mode_darken,
        mix_blend_mode_lighten,
        mix_blend_mode_color_dodge,
        mix_blend_mode_color_burn,
        mix_blend_mode_hard_light,
        mix_blend_mode_soft_light,
        mix_blend_mode_difference,
        mix_blend_mode_exclusion,
        mix_blend_mode_hue,
        mix_blend_mode_saturation,
        mix_blend_mode_color,
        mix_blend_mode_luminosity,
    };

    inline constexpr auto container_type_strings = split_css_values<3>("normal;size;inline-size");

    enum container_type
    {
        container_type_normal,
        container_type_size,
        container_type_inline_size,
    };

    inline constexpr auto overflow_anchor_strings = split_css_values<2>("auto;none");

    inline constexpr auto content_visibility_strings = split_css_values<3>("visible;auto;hidden");
    enum content_visibility
    {
        content_visibility_visible,
        content_visibility_auto,
        content_visibility_hidden,
    };

    enum contain_bits
    {
        contain_size        = 1,
        contain_inline_size = 2,
        contain_layout      = 4,
        contain_style       = 8,
        contain_paint       = 16,
    };

    // Deprecated types are valid but must match nothing.
#define deprecated_media_type_strings "tty;tv;projection;handheld;braille;embossed;aural;speech"
    inline constexpr auto media_type_strings = split_css_values<11>("all;print;screen;" deprecated_media_type_strings);

    enum media_type
    {
        media_type_unknown,
        media_type_all,
        media_type_print,
        media_type_screen,
        media_type_first_deprecated
    };

    inline constexpr auto flex_direction_strings = split_css_values<4>("row;row-reverse;column;column-reverse");

    enum flex_direction
    {
        flex_direction_row,
        flex_direction_row_reverse,
        flex_direction_column,
        flex_direction_column_reverse
    };

    inline constexpr auto flex_wrap_strings = split_css_values<3>("nowrap;wrap;wrap-reverse");

    enum flex_wrap
    {
        flex_wrap_nowrap,
        flex_wrap_wrap,
        flex_wrap_wrap_reverse
    };

    inline constexpr auto flex_justify_content_strings = split_css_values<12>(
        "normal;flex-start;flex-end;center;space-between;space-around;start;end;left;right;space-evenly;stretch");

    // Added to a parsed justify-content or align-content for safe <content-position>
    inline constexpr int content_position_safe = 0x1000;

    enum flex_justify_content
    {
        flex_justify_content_normal,
        flex_justify_content_flex_start,
        flex_justify_content_flex_end,
        flex_justify_content_center,
        flex_justify_content_space_between,
        flex_justify_content_space_around,
        flex_justify_content_start,
        flex_justify_content_end,
        flex_justify_content_left,
        flex_justify_content_right,
        flex_justify_content_space_evenly,
        flex_justify_content_stretch,
    };

#define self_position_vals "center;start;end;self-start;self-end;flex-start;flex-end"
    inline constexpr auto self_position_strings = split_css_values<7>(self_position_vals);
    inline constexpr auto flex_align_items_strings =
        split_css_values<14>("auto;normal;stretch;baseline;" self_position_vals ";left;right;anchor-center");

    enum flex_align_items
    {
        flex_align_items_auto, // align-self only
        flex_align_items_normal,
        flex_align_items_stretch,
        flex_align_items_baseline,

        flex_align_items_center,
        flex_align_items_start,
        flex_align_items_end,
        flex_align_items_self_start,
        flex_align_items_self_end,
        flex_align_items_flex_start,
        flex_align_items_flex_end,
        flex_align_items_left,  // justify-self, justify-items only
        flex_align_items_right,
        flex_align_items_anchor_center, // justify-self, align-self only

        flex_align_items_first  = 0x100,
        flex_align_items_last   = 0x200,
        flex_align_items_unsafe = 0x400,
        flex_align_items_safe   = 0x800,
    };

    inline constexpr auto flex_align_content_strings =
        split_css_values<9>("flex-start;start;flex-end;end;center;space-between;space-around;stretch;space-evenly");

    enum flex_align_content
    {
        flex_align_content_flex_start,
        flex_align_content_start,
        flex_align_content_flex_end,
        flex_align_content_end,
        flex_align_content_center,
        flex_align_content_space_between,
        flex_align_content_space_around,
        flex_align_content_stretch,
        flex_align_content_space_evenly,
    };

    // The basis content of calc-size() in flex-basis, after the width keywords
    inline constexpr int calc_size_basis_content = 5;

    inline constexpr auto flex_basis_strings = split_css_values<5>("auto;content;fit-content;min-content;max-content");

    enum flex_basis
    {
        flex_basis_auto,
        flex_basis_content,
        flex_basis_fit_content,
        flex_basis_min_content,
        flex_basis_max_content,
    };

    inline constexpr auto caption_side_strings = split_css_values<2>("top;bottom");

    enum caption_side
    {
        caption_side_top,
        caption_side_bottom
    };

    inline constexpr auto style_text_decoration_line_strings =
        split_css_values<4>("none;underline;overline;line-through");

    enum text_decoration_line
    {
        text_decoration_line_none         = 0x00,
        text_decoration_line_underline    = 0x01,
        text_decoration_line_overline     = 0x02,
        text_decoration_line_line_through = 0x04,
        text_decoration_line_blink        = 0x08, // kept for getComputedStyle, never drawn
    };

    inline constexpr auto style_text_decoration_style_strings = split_css_values<5>("solid;double;dotted;dashed;wavy");

    enum text_decoration_style
    {
        text_decoration_style_solid,
        text_decoration_style_double,
        text_decoration_style_dotted,
        text_decoration_style_dashed,
        text_decoration_style_wavy,
        text_decoration_style_max,
    };

    inline constexpr auto style_text_decoration_thickness_strings = split_css_values<2>("auto;from-font");

    enum text_decoration_thickness
    {
        text_decoration_thickness_auto,
        text_decoration_thickness_from_font,
    };

    inline constexpr auto style_text_emphasis_position_strings = split_css_values<4>("over;under;left;right");

    enum text_emphasis_position
    {
        text_emphasis_position_over  = 0x00,
        text_emphasis_position_under = 0x01,
        text_emphasis_position_left  = 0x02,
        text_emphasis_position_right = 0x04,
    };

    inline constexpr auto radial_extent_strings =
        split_css_values<4>("closest-corner;closest-side;farthest-corner;farthest-side");
    enum radial_extent_t
    {
        radial_extent_none,
        radial_extent_closest_corner,
        radial_extent_closest_side,
        radial_extent_farthest_corner,
        radial_extent_farthest_side,
    };

    inline constexpr auto color_space_strings = split_css_values<15>(
        "srgb;srgb-linear;display-p3;a98-rgb;prophoto-rgb;rec2020;lab;oklab;xyz;xyz-d50;xyz-d65;hsl;hwb;lch;oklch");

    enum color_space_t
    {
        color_space_none,

        // rectangular-color-space
        color_space_srgb,
        color_space_srgb_linear,
        color_space_display_p3,
        color_space_a98_rgb,
        color_space_prophoto_rgb,
        color_space_rec2020,
        color_space_lab,
        color_space_oklab,
        color_space_xyz,
        color_space_xyz_d50,
        color_space_xyz_d65,

        // polar-color-space
        color_space_hsl,
        color_space_polar_start = color_space_hsl,
        color_space_hwb,
        color_space_lch,
        color_space_oklch,
    };

    inline constexpr auto hue_interpolation_strings = split_css_values<4>("shorter;longer;increasing;decreasing");

    enum hue_interpolation_t
    {
        hue_interpolation_none,
        hue_interpolation_shorter,
        hue_interpolation_longer,
        hue_interpolation_increasing,
        hue_interpolation_decreasing
    };

    inline constexpr auto word_break_strings = split_css_values<5>("normal;break-all;keep-all;break-word;auto-phrase");

    enum word_break
    {
        word_break_normal,
        word_break_break_all,
        word_break_keep_all,
        word_break_break_word,
        word_break_auto_phrase, // Japanese phrase breaking, treated as normal
    };

    inline constexpr auto line_break_strings = split_css_values<5>("auto;loose;normal;strict;anywhere");

    enum line_break
    {
        line_break_auto,
        line_break_loose,
        line_break_normal,
        line_break_strict,
        line_break_anywhere,
    };

    inline constexpr auto hyphens_strings = split_css_values<3>("none;manual;auto");

    // sideways-right is the old name of sideways
    inline constexpr auto text_orientation_strings = split_css_values<4>("mixed;upright;sideways;sideways-right");

    enum text_orientation
    {
        text_orientation_mixed,
        text_orientation_upright,
        text_orientation_sideways,
        text_orientation_sideways_right,
    };

    enum hyphens
    {
        hyphens_none,
        hyphens_manual,
        hyphens_auto,
    };

    inline constexpr auto overflow_wrap_strings = split_css_values<3>("normal;break-word;anywhere");

    enum overflow_wrap
    {
        overflow_wrap_normal,
        overflow_wrap_break_word,
        overflow_wrap_anywhere,
    };

    // HTML boxes treat everything except none as auto
    inline constexpr auto pointer_events_strings = split_css_values<11>(
        "auto;none;visiblepainted;visiblefill;visiblestroke;visible;painted;fill;stroke;all;bounding-box");

    enum pointer_events
    {
        pointer_events_auto,
        pointer_events_none,
    };

    inline constexpr auto user_select_strings = split_css_values<4>("auto;none;text;all");

    enum user_select
    {
        user_select_auto,
        user_select_none,
        user_select_text,
        user_select_all,
    };

    inline constexpr auto app_region_strings = split_css_values<3>("none;drag;no-drag");

    enum app_region
    {
        app_region_none,
        app_region_drag,
        app_region_no_drag,
    };

    inline constexpr auto image_rendering_strings = split_css_values<3>("auto;pixelated;crisp-edges");

    enum image_rendering
    {
        image_rendering_auto,
        image_rendering_pixelated,
        image_rendering_crisp_edges,
    };

    inline constexpr auto print_color_adjust_strings = split_css_values<2>("economy;exact");

    enum print_color_adjust
    {
        print_color_adjust_economy,
        print_color_adjust_exact,
    };

    inline constexpr auto table_layout_strings = split_css_values<2>("auto;fixed");

    enum table_layout
    {
        table_layout_auto,
        table_layout_fixed,
    };

    // only picks alignment sides; text isn't reordered
    inline constexpr auto direction_strings = split_css_values<2>("ltr;rtl");
    enum direction
    {
        direction_ltr,
        direction_rtl,
    };

    inline constexpr auto writing_mode_strings =
        split_css_values<5>("horizontal-tb;vertical-rl;vertical-lr;sideways-rl;sideways-lr");

    enum writing_mode
    {
        writing_mode_horizontal_tb,
        writing_mode_vertical_rl,
        writing_mode_vertical_lr,
        writing_mode_sideways_rl,
        writing_mode_sideways_lr,
    };

    inline constexpr auto column_fill_strings = split_css_values<3>("balance;auto;balance-all");

    inline constexpr auto scrollbar_width_strings = split_css_values<3>("auto;thin;none");
    enum scrollbar_width
    {
        scrollbar_width_auto,
        scrollbar_width_thin,
        scrollbar_width_none,
    };
    enum scrollbar_gutter
    {
        scrollbar_gutter_auto,
        scrollbar_gutter_stable,
        scrollbar_gutter_stable_both, // stable both-edges: reserves the opposite edge too
    };

    enum column_fill
    {
        column_fill_balance,
        column_fill_auto,
        column_fill_balance_all,
    };

    inline constexpr auto column_span_strings = split_css_values<2>("none;all");

    enum column_span
    {
        column_span_none,
        column_span_all,
    };

    inline constexpr auto break_inside_strings = split_css_values<5>("auto;avoid;avoid-page;avoid-column;avoid-region");

    enum break_inside
    {
        break_inside_auto,
        break_inside_avoid,
        break_inside_avoid_page,
        break_inside_avoid_column,
        break_inside_avoid_region,
    };

    inline constexpr auto break_between_strings = split_css_values<14>(
        "auto;avoid;always;all;avoid-page;page;left;right;recto;verso;avoid-column;column;avoid-region;region");

    enum break_between
    {
        break_between_auto,
        break_between_avoid,
        break_between_always,
        break_between_all,
        break_between_avoid_page,
        break_between_page,
        break_between_left,
        break_between_right,
        break_between_recto,
        break_between_verso,
        break_between_avoid_column,
        break_between_column,
        break_between_avoid_region,
        break_between_region,
    };

    // the focus ring, drawn solid; follows the border styles
    constexpr int outline_style_auto = 10;

    inline constexpr auto resize_strings         = split_css_values<7>("none;both;horizontal;vertical;block;inline;auto");
    inline constexpr auto scroll_behavior_strings = split_css_values<2>("auto;smooth");
    inline constexpr auto isolation_strings      = split_css_values<2>("auto;isolate");
    inline constexpr auto text_rendering_strings =
        split_css_values<4>("auto;optimizespeed;optimizelegibility;geometricprecision");
    inline constexpr auto font_smoothing_strings = split_css_values<4>("auto;none;antialiased;subpixel-antialiased");
    inline constexpr auto user_drag_strings      = split_css_values<3>("auto;none;element");
    inline constexpr auto backface_visibility_strings = split_css_values<2>("visible;hidden");
    inline constexpr auto transform_style_strings = split_css_values<2>("flat;preserve-3d");
    inline constexpr auto font_kerning_strings   = split_css_values<3>("auto;normal;none");
    inline constexpr auto font_optical_sizing_strings = split_css_values<2>("auto;none");
    inline constexpr auto font_variant_caps_strings = split_css_values<7>(
        "normal;small-caps;all-small-caps;petite-caps;all-petite-caps;unicase;titling-caps");
    inline constexpr auto font_variant_position_strings = split_css_values<3>("normal;sub;super");
    inline constexpr auto font_variant_emoji_strings = split_css_values<4>("normal;text;emoji;unicode");
    inline constexpr auto auto_none_strings      = split_css_values<2>("auto;none");
    inline constexpr auto overscroll_behavior_strings = split_css_values<3>("auto;contain;none");
    inline constexpr auto unicode_bidi_strings   =
        split_css_values<6>("normal;embed;isolate;bidi-override;isolate-override;plaintext");
    inline constexpr auto skip_ink_strings       = split_css_values<3>("auto;none;all");
    inline constexpr auto forced_color_adjust_strings = split_css_values<3>("auto;none;preserve-parent-color");
    inline constexpr auto speak_strings          =
        split_css_values<6>("none;normal;spell-out;digits;literal-punctuation;no-punctuation");
    inline constexpr auto scroll_snap_stop_strings = split_css_values<2>("normal;always");
    inline constexpr auto white_space_collapse_strings =
        split_css_values<6>("collapse;discard;preserve;preserve-breaks;preserve-spaces;break-spaces");
    inline constexpr auto text_wrap_mode_strings = split_css_values<2>("wrap;nowrap");
    inline constexpr auto text_wrap_style_strings = split_css_values<4>("auto;balance;stable;pretty");
    inline constexpr auto text_align_last_strings =
        split_css_values<8>("auto;start;end;left;right;center;justify;match-parent");
    inline constexpr auto box_decoration_break_strings = split_css_values<2>("slice;clone");
    inline constexpr auto interpolate_size_strings = split_css_values<2>("numeric-only;allow-keywords");
    inline constexpr auto box_pack_strings       = split_css_values<4>("start;end;center;justify");
    inline constexpr auto box_align_strings      = split_css_values<5>("stretch;start;end;center;baseline");
    inline constexpr auto box_direction_strings  = split_css_values<2>("normal;reverse");
    inline constexpr auto transform_box_strings  =
        split_css_values<5>("content-box;border-box;fill-box;stroke-box;view-box");

    enum isolation_value
    {
        isolation_auto,
        isolation_isolate,
    };
    enum backface_visibility
    {
        backface_visible,
        backface_hidden,
    };
    enum transform_box
    {
        transform_box_content,
        transform_box_border,
        transform_box_fill,
        transform_box_stroke,
        transform_box_view,
    };
    enum overscroll_behavior
    {
        overscroll_auto,
        overscroll_contain,
        overscroll_none,
    };

    // naming a property that would create a stacking context or containing block creates it already
    enum will_change_flags
    {
        will_change_stacking   = 1, // stacking context, as for opacity, transform, filter, isolation, z-index...
        will_change_containing = 2, // containing block for fixed and absolute descendants
    };

} // namespace yurba::html

#endif // YURBA_HTML_CSS_VALUES_H
