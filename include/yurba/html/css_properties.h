#ifndef YURBA_HTML_CSS_PROPERTIES_H
#define YURBA_HTML_CSS_PROPERTIES_H

#include "string_id.h"
#include "live_count.h"
#include "background.h"
#include "borders.h"
#include "css_margins.h"
#include "css_offsets.h"
#include "types.h"
#include "css_transform.h"
#include "css_filter.h"
#include "css_clip_path.h"
#include "css_border_image.h"
#include "css_animation.h"
#include "style_same.h"
#include <atomic>
#include <cstring>

namespace yurba::html
{
    // as specified
    // scrollbar-color: auto. A value no color is likely to be: transparent stays a color of its own.
    inline const web_color scrollbar_color_auto = web_color(1, 2, 3, 0);

    struct css_box_shadow
    {
        css_length x;
        css_length y;
        css_length blur;
        css_length spread;
        web_color  color = web_color::current_color;
        bool       inset = false;
    };

    bool parse_box_shadows(const css_token_vector& tokens, document_container* container,
                           std::vector<css_box_shadow>& out);

    struct css_text_shadow
    {
        css_length x;
        css_length y;
        css_length blur;
        web_color  color = web_color::current_color;
    };

    bool parse_text_shadows(const css_token_vector& tokens, document_container* container,
                            std::vector<css_text_shadow>& out);

    // scroll-snap-type value: axis bits plus scroll_snap_mandatory, 0 for none
    enum scroll_snap_flags
    {
        scroll_snap_x         = 1,
        scroll_snap_y         = 2,
        scroll_snap_mandatory = 4,
    };
    bool parse_scroll_snap_type(const css_token_vector& tokens, int& value);
    // block axis in bits 0-1, inline axis in bits 2-3 (0 none, 1 start, 2 end, 3 center)
    bool parse_scroll_snap_align(const css_token_vector& tokens, int& value);
    class html_tag;
    class document;

    struct css_extra
    {
        // Not inherited:
        int           resize              = 0; // resize_strings
        int           scroll_behavior     = 0; // scroll_behavior_strings
        int           isolation           = isolation_auto;
        int           will_change         = 0; // will_change_flags
        std::string   will_change_text    = "auto";
        int           backface_visibility = backface_visible;
        // linear part of the 3D transform in its rendering context, row-major
        float         m3d[9]              = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        bool          backface_skip       = false;
        int           transform_style     = 0; // flat, preserve-3d
        css_length    perspective         = css_length::predef_value(0); // none; px
        length_vector perspective_origin;                                // empty: 50% 50%
        int           transform_box       = transform_box_view;
        int           overscroll_x = overscroll_auto, overscroll_y = overscroll_auto;
        int           unicode_bidi        = 0; // unicode_bidi_strings
        css_length    scroll_margin[4];        // top, right, bottom, left; px
        css_length    scroll_padding[4];       // auto is predefined; px or a percentage
        int           scroll_snap_stop    = 0;
        int           box_decoration_break = 0; // slice, clone
        int           user_drag           = 0; // -webkit-user-drag
        std::string   touch_action        = "auto";
        // Inherited:
        int           text_align_last     = 0; // text_align_last_strings
        css_length    text_underline_offset = css_length::predef_value(0); // auto; px
        int           text_underline_position = 0; // bits: 1 under, 2 left, 4 right, 8 from-font
        int           skip_ink            = 0; // skip_ink_strings
        int           text_rendering      = 0; // text_rendering_strings
        std::string   text_size_adjust    = "auto";
        web_color     tap_highlight       = web_color(0, 0, 0, 46); // rgba(0, 0, 0, 0.18)
        int           font_smoothing      = 0;
        web_color     caret_color         = web_color::current_color; // auto
        std::string   quotes              = "auto"; // none, auto or the strings ""-terminated
        int           forced_color_adjust = 0;
        int           speak               = 1; // normal
        int           interpolate_size    = 0;
        std::string   font_feature_settings;
        int           font_variant_ligatures = 0, font_variant_numeric = 0, font_variant_east_asian = 0;
        int           font_variant_caps = 0, font_variant_position = 0, font_variant_emoji = 0;
        std::string   font_variant_alternates = "normal";
        int           font_kerning = 0, font_optical_sizing = 0;
        int           font_synthesis_weight = 0, font_synthesis_style = 0, font_synthesis_small_caps = 0; // 0 auto
        float         font_stretch = 100; // percent
        std::string   font_features;
    };

    template <class CssT, class CompT> class css_property
    {
      public:
        CssT  css_value;
        CompT computed_value;

        css_property(const CssT& css_val, const CompT& computed_val) :
            css_value(css_val),
            computed_value(computed_val)
        {
        }
    };

    using css_line_height_t = css_property<css_length, pixel_t>;

    // position-visibility flags
    enum : int
    {
        position_visibility_anchors_valid   = 1,
        position_visibility_anchors_visible = 2,
        position_visibility_no_overflow     = 4,
    };

    YH_STYLE_SAME_SIZE(css_extra, 624);
    inline bool style_same(const css_extra& a, const css_extra& b)
    {
        return style_same(a.resize, b.resize) &&
               style_same(a.scroll_behavior, b.scroll_behavior) &&
               style_same(a.isolation, b.isolation) &&
               style_same(a.will_change, b.will_change) &&
               style_same(a.will_change_text, b.will_change_text) &&
               style_same(a.backface_visibility, b.backface_visibility) &&
               style_same(a.m3d, b.m3d) &&
               style_same(a.backface_skip, b.backface_skip) &&
               style_same(a.transform_style, b.transform_style) &&
               style_same(a.perspective, b.perspective) &&
               style_same(a.perspective_origin, b.perspective_origin) &&
               style_same(a.transform_box, b.transform_box) &&
               style_same(a.overscroll_x, b.overscroll_x) &&
               style_same(a.overscroll_y, b.overscroll_y) &&
               style_same(a.unicode_bidi, b.unicode_bidi) &&
               style_same(a.scroll_margin, b.scroll_margin) &&
               style_same(a.scroll_padding, b.scroll_padding) &&
               style_same(a.scroll_snap_stop, b.scroll_snap_stop) &&
               style_same(a.box_decoration_break, b.box_decoration_break) &&
               style_same(a.user_drag, b.user_drag) &&
               style_same(a.touch_action, b.touch_action) &&
               style_same(a.text_align_last, b.text_align_last) &&
               style_same(a.text_underline_offset, b.text_underline_offset) &&
               style_same(a.text_underline_position, b.text_underline_position) &&
               style_same(a.skip_ink, b.skip_ink) &&
               style_same(a.text_rendering, b.text_rendering) &&
               style_same(a.text_size_adjust, b.text_size_adjust) &&
               style_same(a.tap_highlight, b.tap_highlight) &&
               style_same(a.font_smoothing, b.font_smoothing) &&
               style_same(a.caret_color, b.caret_color) &&
               style_same(a.quotes, b.quotes) &&
               style_same(a.forced_color_adjust, b.forced_color_adjust) &&
               style_same(a.speak, b.speak) &&
               style_same(a.interpolate_size, b.interpolate_size) &&
               style_same(a.font_feature_settings, b.font_feature_settings) &&
               style_same(a.font_variant_ligatures, b.font_variant_ligatures) &&
               style_same(a.font_variant_numeric, b.font_variant_numeric) &&
               style_same(a.font_variant_east_asian, b.font_variant_east_asian) &&
               style_same(a.font_variant_caps, b.font_variant_caps) &&
               style_same(a.font_variant_position, b.font_variant_position) &&
               style_same(a.font_variant_emoji, b.font_variant_emoji) &&
               style_same(a.font_variant_alternates, b.font_variant_alternates) &&
               style_same(a.font_kerning, b.font_kerning) &&
               style_same(a.font_optical_sizing, b.font_optical_sizing) &&
               style_same(a.font_synthesis_weight, b.font_synthesis_weight) &&
               style_same(a.font_synthesis_style, b.font_synthesis_style) &&
               style_same(a.font_synthesis_small_caps, b.font_synthesis_small_caps) &&
               style_same(a.font_stretch, b.font_stretch) &&
               style_same(a.font_features, b.font_features);
    }

    inline bool style_same(const css_box_shadow& a, const css_box_shadow& b)
    {
        return style_same(a.x, b.x) && style_same(a.y, b.y) && style_same(a.blur, b.blur) && style_same(a.spread, b.spread) &&
               a.color == b.color && a.inset == b.inset;
    }
    inline bool style_same(const css_text_shadow& a, const css_text_shadow& b)
    {
        return style_same(a.x, b.x) && style_same(a.y, b.y) && style_same(a.blur, b.blur) && a.color == b.color;
    }
    template <class A, class B> bool style_same(const css_property<A, B>& a, const css_property<A, B>& b)
    {
        return style_same(a.css_value, b.css_value) && style_same(a.computed_value, b.computed_value);
    }

    // Set while css_properties::compute runs on this thread: style_group::w() then copies into the thread's scratch
    // holder (style_group::settle).
    inline thread_local bool t_group_scratch = false;

    // Copy-on-write group of style fields: copying a style copies a pointer, the first w() makes a private copy.
    // After compute, share_groups switches back to the initial or parent group when the values match, so most
    // elements own few groups.
    //
    // Most of the copies compute makes are dropped again for a matching group, so during compute the first w() copies
    // into a holder the thread reuses (assigning reuses its vectors and strings), and share_groups either drops it or
    // moves the value into a holder of the group's own (settle). The scratch holders live as long as their thread: a host
    // may run each document on a thread of its own, and a few blocks left by every such thread add up.
    template <class T> class style_group
    {
        struct holder
        {
            std::atomic<int> refs{1};
            bool             scratch = false; // the thread's scratch holder: free again at no references, not deleted
            T                value;

            holder() = default;
            explicit holder(const T& v) : value(v) {}
            explicit holder(T&& v) : value(std::move(v)) {}
        };
        holder* m_h;

        static holder*& thread_scratch()
        {
            thread_local holder* h = nullptr;
            return h;
        }
        // frees the thread's scratch holder when the thread ends. Not the holder of thread_scratch itself: a
        // thread_local with a destructor is checked on every use.
        struct scratch_guard
        {
            ~scratch_guard()
            {
                holder*& s = thread_scratch();
                // still held by an unsettled group: left to it
                if(s && s->refs.load(std::memory_order_acquire) == 0) delete s;
                s = nullptr;
            }
        };
        static holder* copy_of(const T& v)
        {
            if(!t_group_scratch) return new holder(v);
            holder*& s = thread_scratch();
            if(!s)
            {
                thread_local scratch_guard guard; // set up on first use, runs at thread end
                (void) guard;
                s          = new holder(v);
                s->scratch = true;
                return s;
            }
            // still held (a group compute left unsettled): a holder of its own
            if(s->refs.load(std::memory_order_acquire) != 0) return new holder(v);
            s->value = v;
            s->refs.store(1, std::memory_order_relaxed);
            return s;
        }

        static holder* initial_holder()
        {
            static holder* const h = new holder(); // never freed, this reference keeps the count above zero
            return h;
        }
        void release()
        {
            // read first: at no references a scratch holder is its thread's to free
            const bool scratch = m_h->scratch;
            if(m_h->refs.fetch_sub(1, std::memory_order_acq_rel) == 1 && !scratch) delete m_h;
        }

      public:
        style_group() : m_h(initial_holder()) { m_h->refs.fetch_add(1, std::memory_order_relaxed); }
        style_group(const style_group& o) : m_h(o.m_h) { m_h->refs.fetch_add(1, std::memory_order_relaxed); }
        style_group& operator=(const style_group& o)
        {
            o.m_h->refs.fetch_add(1, std::memory_order_relaxed);
            release();
            m_h = o.m_h;
            return *this;
        }
        ~style_group() { release(); }

        const T& get() const { return m_h->value; }
        T&       w()
        {
            if(m_h->refs.load(std::memory_order_acquire) != 1)
            {
                holder* own = copy_of(m_h->value);
                release();
                m_h = own;
            }
            return m_h->value;
        }
        // after compute: a group in the thread's scratch holder moves into a holder of its own
        void settle()
        {
            if(!m_h->scratch) return;
            holder* own = m_h->refs.load(std::memory_order_acquire) == 1 ? new holder(std::move(m_h->value))
                                                                         : new holder(m_h->value);
            release();
            m_h = own;
        }
        // takes o's group if the values match
        bool share_if_same(const style_group& o)
        {
            if(m_h == o.m_h) return true;
            if(!style_same(m_h->value, o.m_h->value)) return false;
            *this = o;
            return true;
        }
        bool                      is_initial() const { return m_h == initial_holder(); }
        static const style_group& initial()
        {
            static const style_group g;
            return g;
        }
    };

    // size, margins, padding, borders and offsets: not inherited
    struct style_box
    {
        length_vector         m_clip_rect;            // clip: rect(), absolutely positioned boxes only
        int                   m_cis_auto_width  = 0; // contain-intrinsic-width: auto, use the last remembered size
        int                   m_cis_auto_height = 0;
        css_length            m_contain_intrinsic_width  = css_length::predef_value(0);
        css_length            m_contain_intrinsic_height = css_length::predef_value(0);
        css_margins           m_css_margins;
        css_margins           m_css_padding;
        css_borders           m_css_borders;
        css_length            m_css_width;
        css_length            m_css_height;
        css_length            m_css_min_width;
        css_length            m_css_min_height;
        css_length            m_css_max_width;
        css_length            m_css_max_height;
        css_offsets           m_css_offsets;
        float      m_aspect_ratio = 0; // width / height, 0 if auto
        bool       m_aspect_ratio_auto = false; // auto <ratio>: a natural ratio goes first, and it's of the content box
        int        m_object_fit    = object_fit_fill;
        css_length m_object_position_x = css_length(50, css_units_percentage);
        css_length m_object_position_y = css_length(50, css_units_percentage);
        length_vector m_object_position; // as specified, for inheritance
        css_length               m_calc_size[6];
        bool                     m_has_calc_size = false;
    };
    inline bool style_same(const style_box& a, const style_box& b)
    {
        return style_same(a.m_clip_rect, b.m_clip_rect) &&
               style_same(a.m_cis_auto_width, b.m_cis_auto_width) &&
               style_same(a.m_cis_auto_height, b.m_cis_auto_height) &&
               style_same(a.m_contain_intrinsic_width, b.m_contain_intrinsic_width) &&
               style_same(a.m_contain_intrinsic_height, b.m_contain_intrinsic_height) &&
               style_same(a.m_css_margins, b.m_css_margins) &&
               style_same(a.m_css_padding, b.m_css_padding) &&
               style_same(a.m_css_borders, b.m_css_borders) &&
               style_same(a.m_css_width, b.m_css_width) &&
               style_same(a.m_css_height, b.m_css_height) &&
               style_same(a.m_css_min_width, b.m_css_min_width) &&
               style_same(a.m_css_min_height, b.m_css_min_height) &&
               style_same(a.m_css_max_width, b.m_css_max_width) &&
               style_same(a.m_css_max_height, b.m_css_max_height) &&
               style_same(a.m_css_offsets, b.m_css_offsets) &&
               style_same(a.m_aspect_ratio, b.m_aspect_ratio) &&
               style_same(a.m_aspect_ratio_auto, b.m_aspect_ratio_auto) &&
               style_same(a.m_object_fit, b.m_object_fit) &&
               style_same(a.m_object_position_x, b.m_object_position_x) &&
               style_same(a.m_object_position_y, b.m_object_position_y) &&
               style_same(a.m_object_position, b.m_object_position) &&
               style_same(a.m_calc_size, b.m_calc_size) &&
               style_same(a.m_has_calc_size, b.m_has_calc_size);
    }

    // background, outline, shadows, decorations: not inherited
    struct style_paint
    {
        std::string           m_list_marker;            // list-style-type: <string> (list_style_type_string)
        background            m_bg;
        int                   m_text_decoration_line  = text_decoration_line_none;
        text_decoration_style m_text_decoration_style = text_decoration_style_solid;
        css_length            m_text_decoration_thickness;
        web_color             m_text_decoration_color;
        std::string           m_content;
        int        m_text_overflow = text_overflow_clip;
        int              m_outline_style = border_style_none;
        css_length       m_outline_width = border_width_medium_value;
        web_color        m_outline_color = web_color::current_color;
        css_length       m_outline_offset = css_length(0, css_units_px);

        css_token_vector            m_box_shadow_tokens; // as specified, for inheritance
        std::vector<css_box_shadow> m_box_shadows;       // computed: lengths in px, colors resolved
    };
    inline bool style_same(const style_paint& a, const style_paint& b)
    {
        return style_same(a.m_list_marker, b.m_list_marker) &&
               style_same(a.m_bg, b.m_bg) &&
               style_same(a.m_text_decoration_line, b.m_text_decoration_line) &&
               style_same(a.m_text_decoration_style, b.m_text_decoration_style) &&
               style_same(a.m_text_decoration_thickness, b.m_text_decoration_thickness) &&
               style_same(a.m_text_decoration_color, b.m_text_decoration_color) &&
               style_same(a.m_content, b.m_content) &&
               style_same(a.m_text_overflow, b.m_text_overflow) &&
               style_same(a.m_outline_style, b.m_outline_style) &&
               style_same(a.m_outline_width, b.m_outline_width) &&
               style_same(a.m_outline_color, b.m_outline_color) &&
               style_same(a.m_outline_offset, b.m_outline_offset) &&
               style_same(a.m_box_shadow_tokens, b.m_box_shadow_tokens) &&
               style_same(a.m_box_shadows, b.m_box_shadows);
    }

    // inherited text, font and color properties, plus a few non-inherited text ones
    struct style_text
    {
        text_align            m_text_align     = text_align_start;
        white_space           m_white_space    = white_space_normal;
        int                   m_box_direction  = 0;     // -webkit-box-direction (inherited), -pack, -align
        visibility            m_visibility     = visibility_visible;
        css_length            m_css_text_indent;
        css_length            m_letter_spacing; // in px after compute, inherited as px
        css_length            m_css_line_height = 0;
        css_line_height_t     m_line_height{{}, 0_px};
        list_style_type       m_list_style_type     = list_style_type_none;
        list_style_position   m_list_style_position = list_style_position_outside;
        std::string           m_list_style_image;
        std::string           m_list_style_image_baseurl;
        uint_ptr              m_font      = 0;
        css_length            m_font_size = 0;
        std::string           m_font_family;
        css_length            m_font_weight;
        font_style            m_font_style;
        std::string           m_text_emphasis_style;
        std::string           m_font_variation_settings; // see font_description::variation_settings
        web_color             m_text_emphasis_color;
        int                   m_text_emphasis_position = 0;
        font_metrics          m_font_metrics;
        text_transform        m_text_transform = text_transform_none;
        web_color             m_color;
        web_color             m_text_fill_color = web_color::current_color; // -webkit-text-fill-color
        // -webkit-text-stroke: the outline of the glyphs, drawn over their fill
        web_color             m_text_stroke_color = web_color::current_color;
        css_length            m_text_stroke_width = css_length(0, css_units_px);
        std::string           m_cursor;
        std::string           m_svg_paint; // inherited SVG paint properties as ";name:value" declarations
        border_collapse       m_border_collapse = border_collapse_separate;
        css_length            m_css_border_spacing_x;
        css_length            m_css_border_spacing_y;

        caption_side m_caption_side = caption_side_top;
        int              m_text_wrap = text_wrap_wrap; // inherited
        int              m_word_break = word_break_normal;             // inherited
        int              m_line_break = line_break_auto;               // inherited
        int              m_overflow_wrap = overflow_wrap_normal;       // inherited
        int              m_hyphens       = hyphens_manual;             // inherited
        int              m_text_orientation = text_orientation_mixed;  // inherited
        // bit 1 light, bit 2 dark, 0 normal; m_dark_scheme is the used scheme
        int              m_color_scheme  = 0;
        bool             m_dark_scheme   = false;
        std::string      m_hyphenate_character;                         // inherited, empty means a hyphen
        int              m_pointer_events = pointer_events_auto;       // inherited
        int              m_user_select = user_select_auto;             // inherited, as in Chrome
        int              m_image_rendering = image_rendering_auto;     // inherited
        int              m_print_color_adjust = print_color_adjust_economy;   // inherited
        int              m_writing_mode = writing_mode_horizontal_tb;  // inherited; layout is horizontal only
        int              m_direction    = direction_ltr;               // inherited; only flips text-align sides
        int              m_lang_script  = 0; // inherited: font_script of the lang attribute
        css_length       m_tab_size = css_length(8, css_units_none);   // inherited, tab width in spaces
        css_length       m_orphans  = css_length(2, css_units_none);   // inherited, min lines before a break
        css_length       m_widows   = css_length(2, css_units_none);   // inherited, min lines after a break
        web_color        m_accent_color = web_color::transparent;      // inherited; transparent is auto
        // scrollbar_color_auto until scrollbar-color is given; transparent is a color a page asks for (a bar hidden
        // until :hover)
        web_color        m_scrollbar_thumb = scrollbar_color_auto;
        web_color        m_scrollbar_track = scrollbar_color_auto;
        css_length       m_word_spacing = css_length(0, css_units_px); // inherited, absolute
        int              m_ws_collapse    = ws_collapse_collapse; // white-space-collapse, inherited
        int              m_text_wrap_mode = 0;                    // text-wrap-mode, inherited: 1 nowrap
        css_token_vector            m_text_shadow_tokens;  // as specified, for inheritance
        std::vector<css_text_shadow> m_text_shadows;       // computed: lengths in px, colors resolved
    };
    inline bool style_same(const style_text& a, const style_text& b)
    {
        return style_same(a.m_text_align, b.m_text_align) &&
               style_same(a.m_white_space, b.m_white_space) &&
               style_same(a.m_box_direction, b.m_box_direction) &&
               style_same(a.m_visibility, b.m_visibility) &&
               style_same(a.m_css_text_indent, b.m_css_text_indent) &&
               style_same(a.m_letter_spacing, b.m_letter_spacing) &&
               style_same(a.m_css_line_height, b.m_css_line_height) &&
               style_same(a.m_line_height, b.m_line_height) &&
               style_same(a.m_list_style_type, b.m_list_style_type) &&
               style_same(a.m_list_style_position, b.m_list_style_position) &&
               style_same(a.m_list_style_image, b.m_list_style_image) &&
               style_same(a.m_list_style_image_baseurl, b.m_list_style_image_baseurl) &&
               style_same(a.m_font, b.m_font) &&
               style_same(a.m_font_size, b.m_font_size) &&
               style_same(a.m_font_family, b.m_font_family) &&
               style_same(a.m_font_weight, b.m_font_weight) &&
               style_same(a.m_font_style, b.m_font_style) &&
               style_same(a.m_text_emphasis_style, b.m_text_emphasis_style) &&
               style_same(a.m_font_variation_settings, b.m_font_variation_settings) &&
               style_same(a.m_text_emphasis_color, b.m_text_emphasis_color) &&
               style_same(a.m_text_emphasis_position, b.m_text_emphasis_position) &&
               style_same(a.m_font_metrics, b.m_font_metrics) &&
               style_same(a.m_text_transform, b.m_text_transform) &&
               style_same(a.m_color, b.m_color) &&
               style_same(a.m_text_fill_color, b.m_text_fill_color) &&
               style_same(a.m_text_stroke_color, b.m_text_stroke_color) &&
               style_same(a.m_text_stroke_width, b.m_text_stroke_width) &&
               style_same(a.m_cursor, b.m_cursor) &&
               style_same(a.m_svg_paint, b.m_svg_paint) &&
               style_same(a.m_border_collapse, b.m_border_collapse) &&
               style_same(a.m_css_border_spacing_x, b.m_css_border_spacing_x) &&
               style_same(a.m_css_border_spacing_y, b.m_css_border_spacing_y) &&
               style_same(a.m_caption_side, b.m_caption_side) &&
               style_same(a.m_text_wrap, b.m_text_wrap) &&
               style_same(a.m_word_break, b.m_word_break) &&
               style_same(a.m_line_break, b.m_line_break) &&
               style_same(a.m_overflow_wrap, b.m_overflow_wrap) &&
               style_same(a.m_hyphens, b.m_hyphens) &&
               style_same(a.m_text_orientation, b.m_text_orientation) &&
               style_same(a.m_color_scheme, b.m_color_scheme) &&
               style_same(a.m_dark_scheme, b.m_dark_scheme) &&
               style_same(a.m_hyphenate_character, b.m_hyphenate_character) &&
               style_same(a.m_pointer_events, b.m_pointer_events) &&
               style_same(a.m_user_select, b.m_user_select) &&
               style_same(a.m_image_rendering, b.m_image_rendering) &&
               style_same(a.m_print_color_adjust, b.m_print_color_adjust) &&
               style_same(a.m_writing_mode, b.m_writing_mode) &&
               style_same(a.m_direction, b.m_direction) &&
               style_same(a.m_lang_script, b.m_lang_script) &&
               style_same(a.m_tab_size, b.m_tab_size) &&
               style_same(a.m_orphans, b.m_orphans) &&
               style_same(a.m_widows, b.m_widows) &&
               style_same(a.m_accent_color, b.m_accent_color) &&
               style_same(a.m_scrollbar_thumb, b.m_scrollbar_thumb) &&
               style_same(a.m_scrollbar_track, b.m_scrollbar_track) &&
               style_same(a.m_word_spacing, b.m_word_spacing) &&
               style_same(a.m_ws_collapse, b.m_ws_collapse) &&
               style_same(a.m_text_wrap_mode, b.m_text_wrap_mode) &&
               style_same(a.m_text_shadow_tokens, b.m_text_shadow_tokens) &&
               style_same(a.m_text_shadows, b.m_text_shadows);
    }

    // grid container and item placement: not inherited
    struct style_grid
    {

        css_token_vector m_grid_template_columns;
        css_token_vector m_grid_template_rows;
        css_token_vector m_grid_template_areas;
        css_token_vector m_grid_auto_columns;
        css_token_vector m_grid_auto_rows;
        int              m_grid_auto_flow = grid_auto_flow_row;
        flex_align_items m_justify_items  = flex_align_items_normal;
        css_token_vector m_grid_row_start;
        css_token_vector m_grid_row_end;
        css_token_vector m_grid_column_start;
        css_token_vector m_grid_column_end;
        flex_align_items m_justify_self = flex_align_items_auto;
    };
    inline bool style_same(const style_grid& a, const style_grid& b)
    {
        return style_same(a.m_grid_template_columns, b.m_grid_template_columns) &&
               style_same(a.m_grid_template_rows, b.m_grid_template_rows) &&
               style_same(a.m_grid_template_areas, b.m_grid_template_areas) &&
               style_same(a.m_grid_auto_columns, b.m_grid_auto_columns) &&
               style_same(a.m_grid_auto_rows, b.m_grid_auto_rows) &&
               style_same(a.m_grid_auto_flow, b.m_grid_auto_flow) &&
               style_same(a.m_justify_items, b.m_justify_items) &&
               style_same(a.m_grid_row_start, b.m_grid_row_start) &&
               style_same(a.m_grid_row_end, b.m_grid_row_end) &&
               style_same(a.m_grid_column_start, b.m_grid_column_start) &&
               style_same(a.m_grid_column_end, b.m_grid_column_end) &&
               style_same(a.m_justify_self, b.m_justify_self);
    }

    // transitions and animations: not inherited
    struct style_anim
    {
        // timeline names are dashed idents, empty for none
        css_token_vector m_animation_timeline_tokens[4]; // timeline, range start and end, composition
        css_token_vector m_timeline_tokens[6]; // as specified (inheritance offsets)

        css_token_vector            m_transition_tokens[5];
        css_token_vector            m_animation_tokens[8];
        std::vector<css_transition> m_transitions;
        std::vector<css_animation>  m_animations;
    };
    // the lists first: any transition or animation makes the groups different, before comparing token lists
    inline bool style_same(const style_anim& a, const style_anim& b)
    {
        return style_same(a.m_transitions, b.m_transitions) && style_same(a.m_animations, b.m_animations) &&
               style_same(a.m_animation_timeline_tokens, b.m_animation_timeline_tokens) &&
               style_same(a.m_timeline_tokens, b.m_timeline_tokens) &&
               style_same(a.m_transition_tokens, b.m_transition_tokens) &&
               style_same(a.m_animation_tokens, b.m_animation_tokens);
    }

    // rarely set and not inherited: transforms, filters, clipping, masks, border images, columns, anchors, timelines
    // A group of its own: a map gives each marker and tile its own transform, and each restyle then copied the
    // whole of style_rare for it
    struct style_xform
    {
        css_token_vector m_transform_tokens; // as specified, for inheritance
        css_token_vector m_translate_tokens; // translate, rotate and scale as transform functions
        css_token_vector m_rotate_tokens;
        css_token_vector m_scale_tokens;
        css_transform    m_transform;        // empty if none; includes translate, rotate and scale
        length_vector    m_transform_origin; // as specified, for inheritance
        css_length       m_transform_origin_x = css_length(50, css_units_percentage);
        css_length       m_transform_origin_y = css_length(50, css_units_percentage);
    };
    inline bool style_same(const style_xform& a, const style_xform& b)
    {
        return style_same(a.m_transform_tokens, b.m_transform_tokens) &&
               style_same(a.m_translate_tokens, b.m_translate_tokens) &&
               style_same(a.m_rotate_tokens, b.m_rotate_tokens) &&
               style_same(a.m_scale_tokens, b.m_scale_tokens) &&
               style_same(a.m_transform, b.m_transform) &&
               style_same(a.m_transform_origin, b.m_transform_origin) &&
               style_same(a.m_transform_origin_x, b.m_transform_origin_x) &&
               style_same(a.m_transform_origin_y, b.m_transform_origin_y);
    }

    struct style_rare
    {
        std::vector<std::string> m_container_names;
        css_length m_column_count_value;    // as specified (auto is predefined)
        int        m_column_count  = 0;     // 0: auto
        css_length m_column_width;          // auto is predefined; px
        int        m_column_fill   = column_fill_balance;
        int        m_column_span   = column_span_none;
        int        m_break_inside  = break_inside_auto;
        int        m_break_before  = break_between_auto;
        int        m_break_after   = break_between_auto;
        int        m_column_rule_style = border_style_none;
        web_color  m_column_rule_color = web_color::current_color;
        css_length m_column_rule_width;
        css_length m_multicol_gap;          // px, normal = 1em
        css_token_vector m_filter_tokens;    // as specified
        css_filter       m_filter;           // empty if none, lengths in px
        css_token_vector m_backdrop_filter_tokens; // as specified
        css_filter       m_backdrop_filter;        // empty if none, lengths in px
        css_token_vector m_clip_path_tokens;       // as specified
        css_clip_path    m_clip_path;              // clip-path, lengths in px (percentages stay)
        std::string      m_scroll_timeline_name;
        int              m_scroll_timeline_axis = 0;
        std::string      m_view_timeline_name;
        int              m_view_timeline_axis = 0;
        css_length       m_view_timeline_inset[2];
        std::string      m_view_transition_name;
        // position-area per axis: 0 none, 1 start, 2 center, 3 end, 4 span-start, 5 span-end, 6 span-all
        css_token_vector         m_anchor_tokens[4];
        int                      m_position_visibility = position_visibility_anchors_visible;
        std::vector<std::string> m_anchor_names;
        std::string              m_position_anchor;
        int                      m_position_area_x = 0;
        int                      m_position_area_y = 0;
        css_token_vector m_border_image_source_tokens; // border-image-* longhands as specified
        css_token_vector m_border_image_slice_tokens;
        css_token_vector m_border_image_width_tokens;
        css_token_vector m_border_image_outset_tokens;
        css_token_vector m_border_image_repeat_tokens;
        std::string      m_border_image_baseurl;
        css_border_image m_border_image; // lengths in px
        int_vector       m_mask_composite;   // per mask layer
        background       m_mask;             // mask-* properties; color is unused
        int                         m_scroll_snap_type  = 0; // parse_scroll_snap_type
        int                         m_scroll_snap_align = 0; // parse_scroll_snap_align
    };
    inline bool style_same(const style_rare& a, const style_rare& b)
    {
        return style_same(a.m_container_names, b.m_container_names) &&
               style_same(a.m_column_count_value, b.m_column_count_value) &&
               style_same(a.m_column_count, b.m_column_count) &&
               style_same(a.m_column_width, b.m_column_width) &&
               style_same(a.m_column_fill, b.m_column_fill) &&
               style_same(a.m_column_span, b.m_column_span) &&
               style_same(a.m_break_inside, b.m_break_inside) &&
               style_same(a.m_break_before, b.m_break_before) &&
               style_same(a.m_break_after, b.m_break_after) &&
               style_same(a.m_column_rule_style, b.m_column_rule_style) &&
               style_same(a.m_column_rule_color, b.m_column_rule_color) &&
               style_same(a.m_column_rule_width, b.m_column_rule_width) &&
               style_same(a.m_multicol_gap, b.m_multicol_gap) &&
               style_same(a.m_filter_tokens, b.m_filter_tokens) &&
               style_same(a.m_filter, b.m_filter) &&
               style_same(a.m_backdrop_filter_tokens, b.m_backdrop_filter_tokens) &&
               style_same(a.m_backdrop_filter, b.m_backdrop_filter) &&
               style_same(a.m_clip_path_tokens, b.m_clip_path_tokens) &&
               style_same(a.m_clip_path, b.m_clip_path) &&
               style_same(a.m_scroll_timeline_name, b.m_scroll_timeline_name) &&
               style_same(a.m_scroll_timeline_axis, b.m_scroll_timeline_axis) &&
               style_same(a.m_view_timeline_name, b.m_view_timeline_name) &&
               style_same(a.m_view_timeline_axis, b.m_view_timeline_axis) &&
               style_same(a.m_view_timeline_inset, b.m_view_timeline_inset) &&
               style_same(a.m_view_transition_name, b.m_view_transition_name) &&
               style_same(a.m_anchor_tokens, b.m_anchor_tokens) &&
               style_same(a.m_position_visibility, b.m_position_visibility) &&
               style_same(a.m_anchor_names, b.m_anchor_names) &&
               style_same(a.m_position_anchor, b.m_position_anchor) &&
               style_same(a.m_position_area_x, b.m_position_area_x) &&
               style_same(a.m_position_area_y, b.m_position_area_y) &&
               style_same(a.m_border_image_source_tokens, b.m_border_image_source_tokens) &&
               style_same(a.m_border_image_slice_tokens, b.m_border_image_slice_tokens) &&
               style_same(a.m_border_image_width_tokens, b.m_border_image_width_tokens) &&
               style_same(a.m_border_image_outset_tokens, b.m_border_image_outset_tokens) &&
               style_same(a.m_border_image_repeat_tokens, b.m_border_image_repeat_tokens) &&
               style_same(a.m_border_image_baseurl, b.m_border_image_baseurl) &&
               style_same(a.m_border_image, b.m_border_image) &&
               style_same(a.m_mask_composite, b.m_mask_composite) &&
               style_same(a.m_mask, b.m_mask) &&
               style_same(a.m_scroll_snap_type, b.m_scroll_snap_type) &&
               style_same(a.m_scroll_snap_align, b.m_scroll_snap_align);
    }

    // css_extra: newer properties, both kinds
    struct style_ext
    {
        css_extra        m_extra;
    };
    inline bool style_same(const style_ext& a, const style_ext& b)
    {
        return style_same(a.m_extra, b.m_extra);
    }

    struct font_description;
    class css_properties
    {
        friend class element_animations;

      public:
        YH_NO_UNIQUE_ADDRESS live_count<live_kind::css_properties> m_live_count;

      private:
        element_position      m_el_position    = element_position_static;
        overflow              m_overflow       = overflow_visible;
        overflow              m_overflow_computed = overflow_visible; // before "doesn't apply" and propagation
        bool                  m_overflow_clip_x = false; // overflow-x: clip; overflow-y: visible
        bool                  m_overflow_clip_y = false; // overflow-y: clip; overflow-x: visible
        bool                  m_overflow_clip_both = false; // overflow: clip (both axes)
        uint8_t               m_overflow_clip_axes = 0;     // 1 x, 2 y: written as clip, used as hidden next to a scrolling axis
        int                   m_viewport_overflow = -1;  // root or <body>: overflow propagated to the viewport, -1 none
        int                   m_viewport_overflow_x = -1, m_viewport_overflow_y = -1;
        int                   m_overflow_anchor   = 0;   // overflow-anchor: 0 auto, 1 none
        style_display         m_display        = display_inline;
        bool                  m_flow_root      = false; // display: flow-root, computed as display_block
        int                   m_box_orient     = 0;     // -webkit-box-orient (box_orient_strings)
        bool                  m_legacy_box     = false; // display: -webkit-box laid out as a row flex box
        int                   m_box_pack       = 0;
        int                   m_box_align      = 0;
        int                   m_line_clamp     = 0;     // lines shown by line-clamp or -webkit-line-clamp on a vertical
                                                        // -webkit-box, 0 = none
        bool                  m_line_clamp_std = false; // line-clamp: content after the lines is not drawn
        appearance            m_appearance     = appearance_none;
        box_sizing            m_box_sizing     = box_sizing_content_box;
        container_type        m_container_type = container_type_normal;
        // a value is in cq units: a container resizing changes it
        bool                  m_container_units = false;
        // container-type adds size or inline-size
        int                   m_contain        = 0;
        bool                  m_paint_clip     = false; // paint containment clips content to the padding box
        int                   m_content_visibility = 0; // content_visibility
        bool                  m_skip_contents  = false; // content-visibility: hidden; content isn't drawn or hit
        css_length            m_z_index        = 0;
        vertical_align        m_vertical_align = va_baseline;
        element_float         m_float          = float_none;
        element_clear         m_clear          = clear_none;

        float                m_flex_grow   = 0;
        float                m_flex_shrink = 1;
        css_length           m_flex_basis;
        flex_direction       m_flex_direction       = flex_direction_row;
        flex_wrap            m_flex_wrap            = flex_wrap_nowrap;
        bool                 m_justify_content_safe = false;
        bool                 m_align_content_safe   = false;
        flex_justify_content m_flex_justify_content = flex_justify_content_flex_start;
        flex_align_items     m_flex_align_items     = flex_align_items_stretch;
        flex_align_items     m_flex_align_self      = flex_align_items_auto;
        flex_align_content   m_flex_align_content   = flex_align_content_stretch;

        int m_order = 0;

        css_length m_row_gap;    // row-gap, 'normal' is stored as 0
        css_length m_column_gap; // column-gap

        float            m_opacity = 1;
        float            m_zoom_own = 1;  // the element's zoom property
        float            m_zoom = 1;      // effective zoom: product of its own and all ancestors' zoom
        int              m_mix_blend_mode = mix_blend_mode_normal;
        int              m_field_sizing = field_sizing_fixed;
        // inline-level before blockification: an absolute box keeps its static position in the line
        bool             m_inline_origin = false;
        int              m_table_layout = table_layout_auto;
        int              m_turned       = 0;
        int              m_scrollbar_width = scrollbar_width_auto;
        int              m_scrollbar_gutter = scrollbar_gutter_auto;
        int              m_overflow_x = overflow_visible, m_overflow_y = overflow_visible;
        css_length       m_va_shift = css_length::predef_value(0); // vertical-align length, predefined if none
        bool             m_row_gap_normal    = true;
        bool             m_column_gap_normal = true;

        // groups of fields, shared copy-on-write between styles (see style_group)
        style_group<style_box> m_box;
        style_group<style_paint> m_paint;
        style_group<style_text> m_text;
        style_group<style_grid> m_grid;
        style_group<style_anim> m_anim;
        style_group<style_rare> m_rare;
        style_group<style_ext> m_ext;
        style_group<style_xform> m_xform;

        const style_box& g_box() const { return m_box.get(); }
        style_box&       g_box() { return m_box.w(); }
        const style_paint& g_paint() const { return m_paint.get(); }
        style_paint&       g_paint() { return m_paint.w(); }
        const style_text& g_text() const { return m_text.get(); }
        style_text&       g_text() { return m_text.w(); }
        const style_grid& g_grid() const { return m_grid.get(); }
        style_grid&       g_grid() { return m_grid.w(); }
        const style_anim& g_anim() const { return m_anim.get(); }
        style_anim&       g_anim() { return m_anim.w(); }
        const style_rare& g_rare() const { return m_rare.get(); }
        style_rare&       g_rare() { return m_rare.w(); }
        const style_ext& g_ext() const { return m_ext.get(); }
        style_ext&       g_ext() { return m_ext.w(); }
        const style_xform& g_xform() const { return m_xform.get(); }
        style_xform&       g_xform() { return m_xform.w(); }

        void      compute_font(const html_tag* el, const std::shared_ptr<document>& doc);
        void      compute_background(const html_tag* el, const std::shared_ptr<document>& doc);
        void      compute_mask(const html_tag* el, const std::shared_ptr<document>& doc);
        void      compute_flex(const html_tag* el, const std::shared_ptr<document>& doc);
        void      compute_svg_paint(const html_tag* el);
        void      compute_extra(const html_tag* el, const std::shared_ptr<document>& doc);
        void      compute_font_extra(const html_tag* el, const std::shared_ptr<document>& doc);
        font_description font_descr() const;
        web_color get_color_property(const html_tag* el, string_id name, bool inherited, web_color default_value,
                                     uint_ptr member_offset) const;
        void      snap_border_width(css_length& width, const std::shared_ptr<document>& doc);
        static double snap_to_device(double px, const std::shared_ptr<document>& doc);
        uint64_t  box_signature() const;
        uint64_t  flow_signature() const;
        uint64_t  inherited_signature(uint64_t layout, bool own_box) const;

        void share_groups(const css_properties* parent);

      public:
        // field location for get_property: group << 16 | offset in the group
        enum group_id
        {
            grp_base,
            grp_box,
            grp_paint,
            grp_text,
            grp_grid,
            grp_anim,
            grp_rare,
            grp_ext,
            grp_xform,
        };
        static constexpr uint_ptr group_offset(group_id g, size_t offset) { return (uint_ptr(g) << 16) | offset; }
        const byte*               field_at(uint_ptr offset) const;

        void compute(const html_tag* el, const std::shared_ptr<document>& doc);
        // parts of compute: translate, rotate, scale, transform and the 3D part; transform-origin
        // prev: the element's style before this one, whose values are taken over when the declarations are the same
        void compute_transform(const html_tag* el, const std::shared_ptr<document>& doc, const css_properties* prev = nullptr);
        void compute_transform_origin(const html_tag* el, const std::shared_ptr<document>& doc);
        // the rest came from a style cache entry that differs only in these (inline_style_entry::near_text)
        void compute_transform_and_z(const html_tag* el, const std::shared_ptr<document>& doc, const css_properties* prev = nullptr);
        uint64_t layout_signature() const;
        // includes everything descendants can inherit: unchanged means they keep their styles
        uint64_t inherit_signature() const;
        // inherit_signature minus the element's own box (size, margins, offsets, background...), which children
        // read only through inherit/unset (see html_tag::children_style_signature)
        uint64_t child_signature() const;
        // the overflow <body> or the root give the viewport
        uint64_t viewport_overflow_signature() const;

        std::vector<std::tuple<std::string, std::string>> dump_get_attrs();

        element_position get_position() const;
        void             set_position(element_position mElPosition);

        text_align get_text_align() const;
        text_align get_text_align_keyword() const { return g_text().m_text_align; }

        overflow get_overflow() const;
        overflow get_overflow_computed() const { return m_overflow_computed; }
        bool     overflow_clip_x() const { return m_overflow_clip_x; }
        // used values: visible next to a scrolling axis becomes auto
        int      overflow_x() const { return m_overflow_x; }
        int      overflow_y() const { return m_overflow_y; }
        bool     overflow_clip_y() const { return m_overflow_clip_y; }
        // the box scrolls in this axis: overflow-x: hidden with overflow-y: clip clips y but doesn't scroll it
        bool     scrolls_x() const { return m_overflow_x != overflow_visible && !(m_overflow_clip_axes & 1); }
        bool     scrolls_y() const { return m_overflow_y != overflow_visible && !(m_overflow_clip_axes & 2); }

        white_space get_white_space() const;
        void        set_white_space(white_space mWhiteSpace);

        style_display get_display() const;
        void          set_display(style_display mDisplay);
        bool          is_flow_root() const { return m_flow_root; }

        visibility get_visibility() const;
        void       set_visibility(visibility mVisibility);

        appearance get_appearance() const;

        box_sizing get_box_sizing() const;

        container_type get_container_type() const { return m_container_type; }
        bool           uses_container_units() const { return m_container_units; }
        int            get_contain() const { return m_contain; }
        int            get_content_visibility() const { return m_content_visibility; }
        bool contains_inline_size() const { return (m_contain & (contain_size | contain_inline_size)) != 0; }
        bool contains_block_size() const { return (m_contain & contain_size) != 0; }
        // layout or paint containment
        bool contains_layout() const { return (m_contain & (contain_layout | contain_paint)) != 0; }
        bool paint_clip() const { return m_paint_clip; }
        int  get_line_clamp() const { return m_line_clamp; }
        int  get_viewport_overflow() const { return m_viewport_overflow; }
        int  get_viewport_overflow_x() const { return m_viewport_overflow_x; }
        int  get_viewport_overflow_y() const { return m_viewport_overflow_y; }
        bool overflow_clip_both() const { return m_overflow_clip_both; }
        // a text field's inner editor clips and scrolls its text whatever overflow says (normalize.css sets
        // input { overflow: visible }); a textarea's visible acts as auto, as in Chrome
        void clip_text_field(bool textarea)
        {
            if(m_overflow != overflow_visible) return;
            m_overflow   = textarea ? overflow_auto : overflow_hidden;
            m_overflow_x = m_overflow_y = m_overflow;
            m_overflow_clip_x = m_overflow_clip_y = m_overflow_clip_both = false;
            m_overflow_clip_axes = 0;
        }
        bool overflow_anchor_none() const { return m_overflow_anchor == 1; }
        bool line_clamp_discards() const { return m_line_clamp_std; }
        bool skips_contents() const { return m_skip_contents; }
        // px; <= 0 or none means empty
        const css_length& get_contain_intrinsic_width() const { return g_box().m_contain_intrinsic_width; }
        const css_length& get_contain_intrinsic_height() const { return g_box().m_contain_intrinsic_height; }
        bool              cis_auto_width() const { return g_box().m_cis_auto_width; }
        bool              cis_auto_height() const { return g_box().m_cis_auto_height; }
        bool is_independent_fc() const { return m_flow_root || contains_layout(); }
        const std::vector<std::string>& get_container_names() const { return g_rare().m_container_names; }

        int  get_z_index() const;
        bool is_z_index_auto() const { return m_z_index.is_predefined(); }

        vertical_align get_vertical_align() const;

        element_float get_float() const;
        void          set_float(element_float mFloat);

        element_clear get_clear() const;

        const css_margins& get_margins() const;

        const css_margins& get_padding() const;
        void               set_padding(const css_margins& mCssPadding);

        const css_borders& get_borders() const;
        void               set_borders(const css_borders& mCssBorders);

        const css_length& get_width() const;
        void              set_width(const css_length& mCssWidth);
        void              set_height(const css_length& height);

        const css_length& get_height() const;

        const css_length& get_min_width() const;

        const css_length& get_min_height() const;

        const css_length& get_max_width() const;

        const css_length& get_max_height() const;

        const css_offsets& get_offsets() const;
        void               set_offsets(const css_offsets& mCssOffsets);

        const css_length& get_text_indent() const;

        const css_line_height_t& line_height() const;
        css_line_height_t&       line_height_w();

        list_style_type get_list_style_type() const;

        list_style_position get_list_style_position() const;

        const std::string& get_list_style_image() const;

        const std::string& get_list_style_image_baseurl() const;

        const background& get_bg() const;
        void              set_bg(const background& mBg);

        pixel_t get_font_size() const;

        uint_ptr get_font() const;
        void     set_font(uint_ptr mFont);
        // The font again from the computed values (a new face of a family in use), and the normal line height that
        // comes from it; no restyle. False when the font stays.
        bool     refresh_font(document* doc);

        const font_metrics& get_font_metrics() const;
        void                set_font_metrics(const font_metrics& mFontMetrics);

        text_transform get_text_transform() const;
        void           set_text_transform(text_transform mTextTransform);

        const std::string& get_font_family() const
        {
            return g_text().m_font_family;
        }
        const css_length& get_font_weight() const
        {
            return g_text().m_font_weight;
        }
        font_style get_font_style() const
        {
            return g_text().m_font_style;
        }
        const css_length& get_letter_spacing() const
        {
            return g_text().m_letter_spacing;
        }

        web_color get_color() const;
        web_color get_text_fill_color() const { return g_text().m_text_fill_color; }
        web_color get_text_stroke_color() const { return g_text().m_text_stroke_color; }
        const css_length& get_text_stroke_width() const { return g_text().m_text_stroke_width; }
        void      set_color(web_color color);

        const std::string& get_cursor() const;
        void               set_cursor(const std::string& cursor);

        const std::string& get_svg_paint() const { return g_text().m_svg_paint; }

        const std::string& get_content() const;

        border_collapse get_border_collapse() const;

        const css_length& get_border_spacing_x() const;

        const css_length& get_border_spacing_y() const;

        caption_side get_caption_side() const;

        float                get_flex_grow() const;
        float                get_flex_shrink() const;
        const css_length&    get_flex_basis() const;
        flex_direction       get_flex_direction() const;
        flex_wrap            get_flex_wrap() const;
        flex_justify_content get_flex_justify_content() const;
        flex_align_items     get_flex_align_items() const;
        flex_align_items     get_flex_align_self() const;
        flex_align_content   get_flex_align_content() const;

        int  get_order() const;
        const css_length& get_row_gap() const { return m_row_gap; }
        bool              row_gap_normal() const { return m_row_gap_normal; }
        bool              column_gap_normal() const { return m_column_gap_normal; }
        const css_length& get_column_gap() const { return m_column_gap; }
        // only block containers can be multicol
        bool              is_multicol() const
        {
            return (g_rare().m_column_count > 0 || !g_rare().m_column_width.is_predefined()) &&
                   (m_display == display_block || m_display == display_inline_block || m_display == display_list_item ||
                    m_display == display_table_cell || m_display == display_table_caption);
        }
        int               get_column_count() const { return g_rare().m_column_count; }
        const css_length& get_column_width() const { return g_rare().m_column_width; }
        int               get_column_fill() const { return g_rare().m_column_fill; }
        int               get_column_span() const { return g_rare().m_column_span; }
        int               get_break_inside() const { return g_rare().m_break_inside; }
        int               get_break_before() const { return g_rare().m_break_before; }
        int               get_break_after() const { return g_rare().m_break_after; }
        int               get_column_rule_style() const { return g_rare().m_column_rule_style; }
        const web_color&  get_column_rule_color() const { return g_rare().m_column_rule_color; }
        const css_length& get_column_rule_width() const { return g_rare().m_column_rule_width; }
        const css_length& get_multicol_gap() const { return g_rare().m_multicol_gap; }
        float get_aspect_ratio() const { return g_box().m_aspect_ratio; }
        bool  aspect_ratio_auto() const { return g_box().m_aspect_ratio_auto; }
        void  set_aspect_ratio(float value) { g_box().m_aspect_ratio = value; }
        object_fit        get_object_fit() const { return static_cast<object_fit>(g_box().m_object_fit); }
        const css_length& get_object_position_x() const { return g_box().m_object_position_x; }
        const css_length& get_object_position_y() const { return g_box().m_object_position_y; }
        text_overflow     get_text_overflow() const { return static_cast<text_overflow>(g_paint().m_text_overflow); }
        float             get_opacity() const { return m_opacity; }
        // get_zoom(): effective, scales absolute lengths; get_own_zoom(): relative to the parent, scales inherited ones
        float             get_zoom() const { return m_zoom; }
        float             get_own_zoom() const { return m_zoom_own; }
        int               get_mix_blend_mode() const { return m_mix_blend_mode; }
        int               get_field_sizing() const { return m_field_sizing; }
        int               get_text_wrap() const { return g_text().m_text_wrap; }
        int               get_word_break() const { return g_text().m_word_break; }
        int               get_line_break() const { return g_text().m_line_break; }
        int               get_overflow_wrap() const { return g_text().m_overflow_wrap; }
        void              set_text_breaks(int word_break, int overflow_wrap) { g_text().m_word_break = word_break; g_text().m_overflow_wrap = overflow_wrap; }
        int               get_hyphens() const { return g_text().m_hyphens; }
        int               get_text_orientation() const { return g_text().m_text_orientation; }
        bool              is_dark_scheme() const { return g_text().m_dark_scheme; }
        bool              is_inline_origin() const { return m_inline_origin; }
        const std::string& get_hyphenate_character() const { return g_text().m_hyphenate_character; }
        int               get_pointer_events() const { return g_text().m_pointer_events; }
        int               get_user_select() const { return g_text().m_user_select; }
        int               get_image_rendering() const { return g_text().m_image_rendering; }
        int               get_table_layout() const { return m_table_layout; }
        int               get_print_color_adjust() const { return g_text().m_print_color_adjust; }
        int               get_writing_mode() const { return g_text().m_writing_mode; }
        int               get_direction() const { return g_text().m_direction; }
        bool              justify_content_safe() const { return m_justify_content_safe; }
        bool              align_content_safe() const { return m_align_content_safe; }
        int               get_lang_script() const { return g_text().m_lang_script; }
        // +1: a clockwise quarter turn, -1: counterclockwise (sideways-lr), 0: horizontal
        int vertical_direction() const
        {
            if(g_text().m_writing_mode == writing_mode_sideways_lr) return -1;
            return g_text().m_writing_mode == writing_mode_horizontal_tb ? 0 : 1;
        }
        // call with -dir to undo
        void rotate_axes(int dir);
        // direction the sizes, sides and offsets were turned in when computed, or 0
        int  turned() const { return m_turned; }
        void rotate_offsets(int dir);
        // in spaces
        int               get_tab_size() const { return static_cast<int>(g_text().m_tab_size.val()); }
        int               get_orphans() const { return std::max(1, static_cast<int>(g_text().m_orphans.val())); }
        int               get_widows() const { return std::max(1, static_cast<int>(g_text().m_widows.val())); }
        const web_color&  get_accent_color() const { return g_text().m_accent_color; }
        const web_color&  get_scrollbar_thumb() const { return g_text().m_scrollbar_thumb; }
        const web_color&  get_scrollbar_track() const { return g_text().m_scrollbar_track; }
        int               get_scrollbar_width() const { return m_scrollbar_width; }
        int               get_scrollbar_gutter() const { return m_scrollbar_gutter; }
        bool              dark_scheme() const { return g_text().m_dark_scheme; }
        const css_length& get_word_spacing() const { return g_text().m_word_spacing; }
        int               get_outline_style() const { return g_paint().m_outline_style; }
        const css_length& get_outline_width() const { return g_paint().m_outline_width; }
        const web_color&  get_outline_color() const { return g_paint().m_outline_color; }
        const css_length& get_outline_offset() const { return g_paint().m_outline_offset; }
        const std::vector<css_transition>& get_transitions() const { return g_anim().m_transitions; }
        const std::vector<css_animation>&  get_animations() const { return g_anim().m_animations; }
        const std::vector<css_box_shadow>& get_box_shadows() const { return g_paint().m_box_shadows; }
        const std::vector<css_text_shadow>& get_text_shadows() const { return g_text().m_text_shadows; }
        const css_extra& extra() const { return g_ext().m_extra; }
        const std::string& get_list_marker_string() const { return g_paint().m_list_marker; }
        int              get_ws_collapse() const { return g_text().m_ws_collapse; }
        int              get_text_wrap_mode() const { return g_text().m_text_wrap_mode; }
        // px or a percentage of the line height
        const css_length& get_va_shift() const { return m_va_shift; }
        // What a child's compute reads from this style when the child declares no inherit: the inherited groups (by
        // address; equal values share one) and the few other fields compute looks at. Equal keys give children equal
        // styles, so the style cache can share a style between cousins, as Chrome's matched properties cache does.
        // Valid only while both styles are alive (the cache holds them).
        uint64_t parent_value_key() const
        {
            uint64_t h   = 1469598103934665603ull;
            auto     mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
            mix((uint64_t) (uintptr_t) &m_text.get());
            mix((uint64_t) (uintptr_t) &m_ext.get());
            uint32_t zoom = 0;
            static_assert(sizeof(zoom) == sizeof(m_zoom));
            std::memcpy(&zoom, &m_zoom, sizeof(zoom));
            mix((uint64_t) m_display | (uint64_t) m_legacy_box << 8 | (uint64_t) zoom << 16);
            mix((uint64_t) g_paint().m_text_decoration_line);
            if(!g_paint().m_list_marker.empty()) mix(std::hash<std::string>()(g_paint().m_list_marker));
            return h;
        }
        // what fetch_positioned and is_layer()/is_z_index_item() read: unchanged means the positioned lists stay valid
        uint64_t positioned_key() const
        {
            uint64_t k = (uint64_t) m_el_position | ((uint64_t) m_display << 4) | ((uint64_t) g_text().m_writing_mode << 12);
            k |= (uint64_t) is_z_index_auto() << 16 | (uint64_t) (m_opacity < 1.0f) << 17 | (uint64_t) !g_xform().m_transform.empty() << 18;
            k |= (uint64_t) has_mask() << 19 | (uint64_t) !g_rare().m_filter.empty() << 20 | (uint64_t) !g_rare().m_backdrop_filter.empty() << 21;
            k |= (uint64_t) (m_mix_blend_mode != mix_blend_mode_normal) << 22 | (uint64_t) !g_rare().m_clip_path.empty() << 23;
            k |= (uint64_t) contains_layout() << 24 | (uint64_t) extra_stacking_context() << 25;
            return k;
        }
        bool extra_stacking_context() const
        {
            return g_ext().m_extra.isolation == isolation_isolate || (g_ext().m_extra.will_change & will_change_stacking) ||
                   !g_ext().m_extra.perspective.is_predefined() || g_ext().m_extra.transform_style == 1 || g_ext().m_extra.backface_skip;
        }
        bool extra_containing_block() const
        {
            return (g_ext().m_extra.will_change & will_change_containing) || !g_ext().m_extra.perspective.is_predefined() ||
                   g_ext().m_extra.transform_style == 1;
        }
        int get_resize() const { return g_ext().m_extra.resize; } // resize_strings
        int get_scroll_snap_type() const { return g_rare().m_scroll_snap_type; }
        int get_scroll_snap_align() const { return g_rare().m_scroll_snap_align; }
        const css_transform& get_transform() const { return g_xform().m_transform; }
        const css_filter&    get_filter() const { return g_rare().m_filter; }
        const css_filter&    get_backdrop_filter() const { return g_rare().m_backdrop_filter; }
        // as specified, for url() filters, which aren't parsed
        const css_token_vector& get_filter_tokens(bool backdrop) const { return backdrop ? g_rare().m_backdrop_filter_tokens : g_rare().m_filter_tokens; }
        const css_clip_path& get_clip_path() const { return g_rare().m_clip_path; }
        // top, right, bottom, left in px; empty for auto
        const length_vector& get_clip_rect() const { return g_box().m_clip_rect; }
        const css_border_image& get_border_image() const { return g_rare().m_border_image; }
        const std::string& get_scroll_timeline_name() const { return g_rare().m_scroll_timeline_name; }
        int                get_scroll_timeline_axis() const { return g_rare().m_scroll_timeline_axis; }
        const std::string& get_view_timeline_name() const { return g_rare().m_view_timeline_name; }
        int                get_view_timeline_axis() const { return g_rare().m_view_timeline_axis; }
        const css_length&  get_view_timeline_inset(int i) const { return g_rare().m_view_timeline_inset[i]; }
        const std::string& get_view_transition_name() const { return g_rare().m_view_transition_name; }
        const std::vector<std::string>& get_anchor_names() const { return g_rare().m_anchor_names; }
        const std::string& get_position_anchor() const { return g_rare().m_position_anchor; }
        int                get_position_area_x() const { return g_rare().m_position_area_x; }
        int                get_position_area_y() const { return g_rare().m_position_area_y; }
        int                get_position_visibility() const { return g_rare().m_position_visibility; }
        // a size property with a keyword-basis calc-size() holds the keyword until the layout sets the used length
        bool               has_calc_size() const { return g_box().m_has_calc_size; }
        const css_length&  calc_size(int i) const { return g_box().m_calc_size[i]; }
        void               set_used_size(int i, const css_length& value);
        void               set_calc_size(int i, const css_length& value);
        bool               calc_size_unresolved() const;
        const int_vector&    get_mask_composite() const { return g_rare().m_mask_composite; }
        const background& get_mask() const { return g_rare().m_mask; }
        bool has_mask() const
        {
            for(const auto& img : g_rare().m_mask.m_image)
            {
                if(!img.is_empty()) return true;
            }
            return false;
        }
        const css_length& get_transform_origin_x() const { return g_xform().m_transform_origin_x; }
        const css_length& get_transform_origin_y() const { return g_xform().m_transform_origin_y; }

        const css_token_vector& get_grid_template_columns() const { return g_grid().m_grid_template_columns; }
        const css_token_vector& get_grid_template_rows() const { return g_grid().m_grid_template_rows; }
        const css_token_vector& get_grid_template_areas() const { return g_grid().m_grid_template_areas; }
        const css_token_vector& get_grid_auto_columns() const { return g_grid().m_grid_auto_columns; }
        const css_token_vector& get_grid_auto_rows() const { return g_grid().m_grid_auto_rows; }
        int                     get_grid_auto_flow() const { return g_grid().m_grid_auto_flow; }
        flex_align_items        get_justify_items() const { return g_grid().m_justify_items; }
        const css_token_vector& get_grid_row_start() const { return g_grid().m_grid_row_start; }
        const css_token_vector& get_grid_row_end() const { return g_grid().m_grid_row_end; }
        const css_token_vector& get_grid_column_start() const { return g_grid().m_grid_column_start; }
        const css_token_vector& get_grid_column_end() const { return g_grid().m_grid_column_end; }
        flex_align_items        get_justify_self() const { return g_grid().m_justify_self; }

        int                   get_text_decoration_line() const;
        text_decoration_style get_text_decoration_style() const;
        const css_length&     get_text_decoration_thickness() const;
        const web_color&      get_text_decoration_color() const;

        const std::string& get_text_emphasis_style() const;
        web_color          get_text_emphasis_color() const;
        int                get_text_emphasis_position() const;
    };

    inline const byte* css_properties::field_at(uint_ptr offset) const
    {
        const void* base = this;
        switch(offset >> 16)
        {
        case grp_box: base = &g_box(); break;
        case grp_paint: base = &g_paint(); break;
        case grp_text: base = &g_text(); break;
        case grp_grid: base = &g_grid(); break;
        case grp_anim: base = &g_anim(); break;
        case grp_rare: base = &g_rare(); break;
        case grp_ext: base = &g_ext(); break;
        case grp_xform: base = &g_xform(); break;
        default: break;
        }
        return static_cast<const byte*>(base) + (offset & 0xffff);
    }
    inline element_position css_properties::get_position() const
    {
        return m_el_position;
    }

    inline void css_properties::set_position(element_position mElPosition)
    {
        m_el_position = mElPosition;
    }

    inline text_align css_properties::get_text_align() const
    {
        switch(g_text().m_text_align)
        {
        case text_align_start:         return g_text().m_direction == direction_rtl ? text_align_right : text_align_left;
        case text_align_end:           return g_text().m_direction == direction_rtl ? text_align_left : text_align_right;
        case text_align_webkit_left:  return text_align_left;
        case text_align_webkit_right: return text_align_right;
        case text_align_webkit_center: return text_align_center;
        default:                       return g_text().m_text_align;
        }
    }

    inline overflow css_properties::get_overflow() const
    {
        return m_overflow;
    }

    inline white_space css_properties::get_white_space() const
    {
        return g_text().m_white_space;
    }

    inline void css_properties::set_white_space(white_space mWhiteSpace)
    {
        g_text().m_white_space = mWhiteSpace;
    }

    inline style_display css_properties::get_display() const
    {
        return m_display;
    }

    inline void css_properties::set_display(style_display mDisplay)
    {
        m_display = mDisplay;
    }

    inline visibility css_properties::get_visibility() const
    {
        return g_text().m_visibility;
    }

    inline void css_properties::set_visibility(visibility mVisibility)
    {
        g_text().m_visibility = mVisibility;
    }

    inline appearance css_properties::get_appearance() const
    {
        return m_appearance;
    }

    inline box_sizing css_properties::get_box_sizing() const
    {
        return m_box_sizing;
    }

    inline int css_properties::get_z_index() const
    {
        // the float holds 2147483648.0f for the top layer's z-index, past int range
        const double z = m_z_index.val();
        if(z >= 2147483647.0) return 2147483647;
        if(z <= -2147483648.0) return -2147483647 - 1;
        return static_cast<int>(z);
    }

    inline vertical_align css_properties::get_vertical_align() const
    {
        return m_vertical_align;
    }

    inline element_float css_properties::get_float() const
    {
        return m_float;
    }

    inline void css_properties::set_float(element_float mFloat)
    {
        m_float = mFloat;
    }

    inline element_clear css_properties::get_clear() const
    {
        return m_clear;
    }

    inline const css_margins& css_properties::get_margins() const
    {
        return g_box().m_css_margins;
    }

    inline const css_margins& css_properties::get_padding() const
    {
        return g_box().m_css_padding;
    }

    inline void css_properties::set_padding(const css_margins& mCssPadding)
    {
        g_box().m_css_padding = mCssPadding;
    }

    inline const css_borders& css_properties::get_borders() const
    {
        return g_box().m_css_borders;
    }

    inline void css_properties::set_borders(const css_borders& mCssBorders)
    {
        g_box().m_css_borders = mCssBorders;
    }

    inline const css_length& css_properties::get_width() const
    {
        return g_box().m_css_width;
    }

    inline void css_properties::set_width(const css_length& mCssWidth)
    {
        g_box().m_css_width = mCssWidth;
    }

    inline void css_properties::set_height(const css_length& height)
    {
        g_box().m_css_height = height;
    }

    inline const css_length& css_properties::get_height() const
    {
        return g_box().m_css_height;
    }

    inline const css_length& css_properties::get_min_width() const
    {
        return g_box().m_css_min_width;
    }

    inline const css_length& css_properties::get_min_height() const
    {
        return g_box().m_css_min_height;
    }

    inline const css_length& css_properties::get_max_width() const
    {
        return g_box().m_css_max_width;
    }

    inline const css_length& css_properties::get_max_height() const
    {
        return g_box().m_css_max_height;
    }

    inline const css_offsets& css_properties::get_offsets() const
    {
        return g_box().m_css_offsets;
    }

    inline void css_properties::set_offsets(const css_offsets& mCssOffsets)
    {
        g_box().m_css_offsets = mCssOffsets;
    }

    inline const css_length& css_properties::get_text_indent() const
    {
        return g_text().m_css_text_indent;
    }

    inline const css_line_height_t& css_properties::line_height() const
    {
        return g_text().m_line_height;
    }

    inline css_line_height_t& css_properties::line_height_w()
    {
        return g_text().m_line_height;
    }

    inline list_style_type css_properties::get_list_style_type() const
    {
        return g_text().m_list_style_type;
    }

    inline list_style_position css_properties::get_list_style_position() const
    {
        return g_text().m_list_style_position;
    }

    inline const std::string& css_properties::get_list_style_image() const
    {
        return g_text().m_list_style_image;
    }

    inline const std::string& css_properties::get_list_style_image_baseurl() const
    {
        return g_text().m_list_style_image_baseurl;
    }

    inline const background& css_properties::get_bg() const
    {
        return g_paint().m_bg;
    }

    inline void css_properties::set_bg(const background& mBg)
    {
        g_paint().m_bg = mBg;
    }

    inline pixel_t css_properties::get_font_size() const
    {
        return {g_text().m_font_size.val()};
    }

    inline uint_ptr css_properties::get_font() const
    {
        return g_text().m_font;
    }

    inline void css_properties::set_font(uint_ptr mFont)
    {
        g_text().m_font = mFont;
    }

    inline const font_metrics& css_properties::get_font_metrics() const
    {
        return g_text().m_font_metrics;
    }

    inline void css_properties::set_font_metrics(const font_metrics& mFontMetrics)
    {
        g_text().m_font_metrics = mFontMetrics;
    }

    inline text_transform css_properties::get_text_transform() const
    {
        return g_text().m_text_transform;
    }

    inline void css_properties::set_text_transform(text_transform mTextTransform)
    {
        g_text().m_text_transform = mTextTransform;
    }

    inline web_color css_properties::get_color() const
    {
        return g_text().m_color;
    }
    inline void css_properties::set_color(web_color color)
    {
        g_text().m_color = color;
    }

    inline const std::string& css_properties::get_cursor() const
    {
        return g_text().m_cursor;
    }
    inline void css_properties::set_cursor(const std::string& cursor)
    {
        g_text().m_cursor = cursor;
    }

    inline const std::string& css_properties::get_content() const
    {
        return g_paint().m_content;
    }

    inline border_collapse css_properties::get_border_collapse() const
    {
        return g_text().m_border_collapse;
    }

    inline const css_length& css_properties::get_border_spacing_x() const
    {
        return g_text().m_css_border_spacing_x;
    }

    inline const css_length& css_properties::get_border_spacing_y() const
    {
        return g_text().m_css_border_spacing_y;
    }

    inline float css_properties::get_flex_grow() const
    {
        return m_flex_grow;
    }

    inline float css_properties::get_flex_shrink() const
    {
        return m_flex_shrink;
    }

    inline const css_length& css_properties::get_flex_basis() const
    {
        return m_flex_basis;
    }

    inline flex_direction css_properties::get_flex_direction() const
    {
        return m_flex_direction;
    }

    inline flex_wrap css_properties::get_flex_wrap() const
    {
        return m_flex_wrap;
    }

    inline flex_justify_content css_properties::get_flex_justify_content() const
    {
        return m_flex_justify_content;
    }

    inline flex_align_items css_properties::get_flex_align_items() const
    {
        return m_flex_align_items;
    }

    inline flex_align_items css_properties::get_flex_align_self() const
    {
        return m_flex_align_self;
    }

    inline flex_align_content css_properties::get_flex_align_content() const
    {
        return m_flex_align_content;
    }

    inline caption_side css_properties::get_caption_side() const
    {
        return g_text().m_caption_side;
    }

    inline int css_properties::get_order() const
    {
        return m_order;
    }

    inline int css_properties::get_text_decoration_line() const
    {
        return g_paint().m_text_decoration_line;
    }

    inline text_decoration_style css_properties::get_text_decoration_style() const
    {
        return g_paint().m_text_decoration_style;
    }

    inline const css_length& css_properties::get_text_decoration_thickness() const
    {
        return g_paint().m_text_decoration_thickness;
    }

    inline const web_color& css_properties::get_text_decoration_color() const
    {
        return g_paint().m_text_decoration_color;
    }

    inline const std::string& css_properties::get_text_emphasis_style() const
    {
        return g_text().m_text_emphasis_style;
    }

    inline web_color css_properties::get_text_emphasis_color() const
    {
        return g_text().m_text_emphasis_color;
    }

    inline int css_properties::get_text_emphasis_position() const
    {
        return g_text().m_text_emphasis_position;
    }
} // namespace yurba::html

#endif // YURBA_HTML_CSS_PROPERTIES_H
