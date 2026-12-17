#ifndef YURBA_HTML_TYPES_H
#define YURBA_HTML_TYPES_H

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <list>
#include <variant>
#include <algorithm>
#include "css_values.h"
#include "pixel_type.h"

namespace yurba::html
{
    using uint_ptr = uintptr_t;

    class document;
    class element;

    // source order matters to the DOM and serialization
    class string_map
    {
      public:
        using value_type     = std::pair<std::string, std::string>;
        using container_type = std::vector<value_type>;
        using iterator       = container_type::iterator;
        using const_iterator = container_type::const_iterator;

        iterator       begin()       { return items.begin(); }
        iterator       end()         { return items.end(); }
        const_iterator begin() const { return items.begin(); }
        const_iterator end() const   { return items.end(); }

        // by a view: get_attr("id") made a std::string of the name for each look-up
        iterator find(std::string_view key)
        {
            for(auto it = items.begin(); it != items.end(); ++it)
            {
                if(it->first == key) return it;
            }
            return items.end();
        }
        const_iterator find(std::string_view key) const
        {
            for(auto it = items.begin(); it != items.end(); ++it)
            {
                if(it->first == key) return it;
            }
            return items.end();
        }
        size_t count(std::string_view key) const { return find(key) == end() ? 0 : 1; }
        bool   contains(std::string_view key) const { return find(key) != end(); }

        std::string& operator[](const std::string& key)
        {
            auto it = find(key);
            if(it != items.end()) return it->second;
            items.emplace_back(key, std::string());
            return items.back().second;
        }

        std::pair<iterator, bool> emplace(const std::string& key, const std::string& value)
        {
            auto it = find(key);
            if(it != items.end()) return {it, false};
            items.emplace_back(key, value);
            return {items.end() - 1, true};
        }

        size_t erase(const std::string& key)
        {
            auto it = find(key);
            if(it == items.end()) return 0;
            items.erase(it);
            return 1;
        }
        iterator erase(const_iterator pos) { return items.erase(pos); }

        size_t size() const { return items.size(); }
        bool   empty() const { return items.empty(); }
        void   clear() { items.clear(); }

      private:
        container_type items;
    };

    using elements_list = std::list<std::shared_ptr<element>>;

    class element_animations;
    // deletes element_animations where it is a complete type: html_tag.h only declares it
    struct element_animations_deleter
    {
        void operator()(element_animations* p) const;
    };
    using element_animations_ptr = std::unique_ptr<element_animations, element_animations_deleter>;
    using int_vector    = std::vector<int>;
    using string_vector = std::vector<std::string>;
    using pixel_vector  = std::vector<pixel_t>;

    template <class... Types> struct variant : std::variant<Types...>
    {
        using base = variant<Types...>;        // for derived class ctors
        using std::variant<Types...>::variant; // inherit ctors
        template <class T> bool is() const
        {
            return std::holds_alternative<T>(*this);
        }
        template <class T> const T& get() const
        {
            return std::get<T>(*this);
        }
        template <class T> T& get()
        {
            return std::get<T>(*this);
        }
    };

    enum document_mode
    {
        no_quirks_mode,
        quirks_mode,
        limited_quirks_mode
    };

    struct rendered_width
    {
        pixel_t natural_width = 0_px; // The width required to render the element without additional word wrapping.
        pixel_t min_width     = 0_px; // The minimum width the element can be rendered

        void merge(const rendered_width& other)
        {
            natural_width = std::max(natural_width, other.natural_width);
            min_width     = std::max(min_width, other.min_width);
        }

        void reset()
        {
            natural_width = 0_px;
            min_width     = 0_px;
        }
    };

    using byte    = unsigned char;
    using ucode_t = unsigned int;

    struct margins
    {
        pixel_t left;
        pixel_t right;
        pixel_t top;
        pixel_t bottom;

        pixel_t width() const
        {
            return left + right;
        }
        pixel_t height() const
        {
            return top + bottom;
        }
        bool operator==(const margins& o) const
        {
            return left == o.left && right == o.right && top == o.top && bottom == o.bottom;
        }
    };

    struct pointF
    {
        float x;
        float y;

        pointF() :
            x(0),
            y(0)
        {
        }
        pointF(float _x, float _y) :
            x(_x),
            y(_y)
        {
        }

        void set(float _x, float _y)
        {
            x = _x;
            y = _y;
        }
    };

    struct size
    {
        pixel_t width;
        pixel_t height;

        size(pixel_t w, pixel_t h) :
            width(w),
            height(h)
        {
        }

        size() :
            width(0),
            height(0)
        {
        }
    };

    struct position
    {
        using vector = std::vector<position>;

        pixel_t x;
        pixel_t y;
        pixel_t width;
        pixel_t height;

        position() = default;

        position(pixel_t _x, pixel_t _y, pixel_t _width, pixel_t _height) :
            x(_x),
            y(_y),
            width(_width),
            height(_height)
        {
        }

        pixel_t right() const
        {
            return x + width;
        }
        pixel_t bottom() const
        {
            return y + height;
        }
        pixel_t left() const
        {
            return x;
        }
        pixel_t top() const
        {
            return y;
        }

        void operator+=(const margins& mg)
        {
            x      -= mg.left;
            y      -= mg.top;
            width  += mg.left + mg.right;
            height += mg.top + mg.bottom;
        }
        void operator-=(const margins& mg)
        {
            x      += mg.left;
            y      += mg.top;
            width  -= mg.left + mg.right;
            height -= mg.top + mg.bottom;
        }

        void clear()
        {
            x = y = width = height = 0_px;
        }

        void round()
        {
            // Half up, unlike std::round, so a box rounds the same at any scroll offset; the extra 1/64 catches
            // halves that float sums turned into x.4999.
            const float half   = 0.5f + 1.0f / 64;
            float       left   = std::floor(x.value() + half);
            float       top    = std::floor(y.value() + half);
            float       right  = std::floor(x.value() + width.value() + half);
            float       bottom = std::floor(y.value() + height.value() + half);
            x            = left;
            y            = top;
            width        = right - left;
            height       = bottom - top;
        }

        // To whole device pixels (dpr: device px per CSS px), as Chrome snaps the boxes it paints. Rounded in CSS
        // px instead, at 125% or any zoom a child's background covered its parent's one-device-pixel border or left
        // a blank row under it (Google's search box and header at 150%).
        void round(double dpr)
        {
            if(!(dpr > 0) || dpr == 1)
            {
                round();
                return;
            }
            const double half   = 0.5 + 1.0 / 64;
            const double left   = std::floor(x.value() * dpr + half);
            const double top    = std::floor(y.value() * dpr + half);
            const double right  = std::floor((x.value() + width.value()) * dpr + half);
            const double bottom = std::floor((y.value() + height.value()) * dpr + half);
            x                   = pixel_t(float(left / dpr));
            y                   = pixel_t(float(top / dpr));
            width               = pixel_t(float((right - left) / dpr));
            height              = pixel_t(float((bottom - top) / dpr));
        }

        position& operator=(const size& sz)
        {
            width  = sz.width;
            height = sz.height;
            return *this;
        }

        bool operator==(const position& val) const
        {
            return x == val.x && y == val.y && width == val.width && height == val.height;
        }

        void move_to(pixel_t _x, pixel_t _y)
        {
            x = _x;
            y = _y;
        }

        [[nodiscard]]
        bool does_intersect(const position* val, bool can_touch = false) const
        {
            if(!val)
            {
                return true;
            }

            if(!can_touch)
            {
                return left() <= val->right() && right() >= val->left() && bottom() >= val->top() &&
                       top() <= val->bottom();
            }
            return left() < val->right() && right() > val->left() && bottom() > val->top() && top() < val->bottom();
        }

        [[nodiscard]]
        bool on_same_line(const position& val, bool can_touch = false) const
        {
            if(can_touch)
            {
                return !(bottom() <= val.top() || top() >= val.bottom());
            }
            return !(bottom() < val.top() || top() > val.bottom());
        }

        [[nodiscard]]
        position intersect(const position& src) const
        {
            position dest;
            pixel_t  dest_x  = std::max(src.x, x);
            pixel_t  dest_y  = std::max(src.y, y);
            pixel_t  dest_x2 = std::min(src.right(), right());
            pixel_t  dest_y2 = std::min(src.bottom(), bottom());

            if(dest_x2 > dest_x && dest_y2 > dest_y)
            {
                dest.x      = dest_x;
                dest.y      = dest_y;
                dest.width  = dest_x2 - dest_x;
                dest.height = dest_y2 - dest_y;
            } else
            {
                dest.width  = 0;
                dest.height = 0;
            }

            return dest;
        }

        [[nodiscard]]
        bool empty() const
        {
            return width == 0_px && height == 0_px;
        }

        [[nodiscard]]
        bool is_point_inside(pixel_t _x, pixel_t _y) const
        {
            return (_x >= left() && _x < right() && _y >= top() && _y < bottom());
        }
    };

    // 2D affine transformation: x' = a*x + c*y + e, y' = b*x + d*y + f (same layout as cairo_matrix_t)
    struct transform_matrix
    {
        double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

        transform_matrix() = default;
        transform_matrix(double a_, double b_, double c_, double d_, double e_, double f_) :
            a(a_), b(b_), c(c_), d(d_), e(e_), f(f_)
        {
        }

        static transform_matrix translate(double tx, double ty) { return {1, 0, 0, 1, tx, ty}; }
        static transform_matrix scale(double sx, double sy) { return {sx, 0, 0, sy, 0, 0}; }
        static transform_matrix rotate(double rad) { return {std::cos(rad), std::sin(rad), -std::sin(rad), std::cos(rad), 0, 0}; }
        static transform_matrix skew(double ax, double ay) { return {1, std::tan(ay), std::tan(ax), 1, 0, 0}; }

        // this * m: m is applied first. CSS `transform: A B` is A * B.
        transform_matrix operator*(const transform_matrix& m) const
        {
            return {a * m.a + c * m.b, b * m.a + d * m.b, a * m.c + c * m.d,
                    b * m.c + d * m.d, a * m.e + c * m.f + e, b * m.e + d * m.f + f};
        }

        bool is_identity() const { return a == 1 && b == 0 && c == 0 && d == 1 && e == 0 && f == 0; }
    };

    struct scroll_values
    {
        pixel_t  dx;
        pixel_t  dy;
        position scroll_box;

        scroll_values()
        {
            dx = 0_px;
            dy = 0_px;
        }
    };

    struct font_metrics
    {
        pixel_t font_size;
        pixel_t height;
        pixel_t ascent;
        pixel_t descent;
        pixel_t x_height;
        pixel_t ch_width;
        // false: spaces only advance, they aren't drawn
        bool draw_spaces = true;
        pixel_t sub_shift;
        pixel_t super_shift;
        // the line gap's parts in ascent and descent: an inline box covers the font's content area without them
        pixel_t content_inset_top{};
        pixel_t content_inset_bottom{};

        pixel_t base_line() const
        {
            return descent;
        }
    };

    struct font_item
    {
        uint_ptr     font = 0;
        font_metrics metrics;
    };

    using fonts_map = std::map<std::string, font_item>;

    enum draw_flag
    {
        draw_root,
        draw_block,
        draw_floats,
        draw_inlines,
        draw_positioned,
    };

    struct containing_block_context
    {
        enum cbc_value_type
        {
            cbc_value_type_absolute,
            cbc_value_type_percentage,
            cbc_value_type_auto,
            cbc_value_type_none, // min/max-* only
        };

        enum cbc_size_mode
        {
            size_mode_normal       = 0x00,
            size_mode_exact_width  = 0x01,
            size_mode_exact_height = 0x02,
            size_mode_content      = 0x04,
            // with size_mode_exact_width: the parent already applied min/max-width
            size_mode_used_width   = 0x08,
            // with size_mode_exact_height: the height is the box's, but not definite for its content (an item of a
            // column flex container whose own height is not definite: css-flexbox-1 §9.8)
            size_mode_indefinite_height = 0x10,
        };

        struct typed_pixel
        {
            pixel_t        value;
            cbc_value_type type;

            typed_pixel(const typed_pixel& v) = default;

            typed_pixel(pixel_t val, cbc_value_type tp) :
                value(val),
                type(tp)
            {
            }

            operator pixel_t() const
            {
                return value;
            }

            typed_pixel& operator=(pixel_t val)
            {
                value = val;
                return *this;
            }

            typed_pixel& operator=(const typed_pixel& v) = default;
        };

        typed_pixel width        = {0_px, cbc_value_type_auto};
        typed_pixel render_width = {0_px, cbc_value_type_auto};
        typed_pixel min_width    = {0_px, cbc_value_type_none};
        typed_pixel max_width    = {0_px, cbc_value_type_none};

        typed_pixel height     = {0_px, cbc_value_type_auto};
        typed_pixel min_height = {0_px, cbc_value_type_none};
        typed_pixel max_height = {0_px, cbc_value_type_none};

        int      context_idx = 0;
        uint32_t size_mode   = size_mode_normal;
        // padding/margin percentage base when it isn't width; negative: use width
        pixel_t  percent_base = -1_px;
        // an ancestor is measured for min/max-content; percentage widths of replaced elements don't resolve
        bool     intrinsic   = false;
        // a keyword calc-size(): known to this box, not definite for its content
        bool     height_indefinite = false;

        bool operator==(const containing_block_context& o) const
        {
            auto same = [](const typed_pixel& a, const typed_pixel& b) {
                return a.type == b.type && (a.type == cbc_value_type_none || a.value == b.value);
            };
            return same(width, o.width) && same(render_width, o.render_width) && same(min_width, o.min_width) &&
                   same(max_width, o.max_width) && same(height, o.height) && same(min_height, o.min_height) &&
                   same(max_height, o.max_height) && context_idx == o.context_idx && size_mode == o.size_mode && intrinsic == o.intrinsic && height_indefinite == o.height_indefinite &&
                   percent_base == o.percent_base;
        }

        containing_block_context new_width(pixel_t w, uint32_t _size_mode = size_mode_normal) const
        {
            containing_block_context ret = *this;
            ret.render_width             = w - (static_cast<pixel_t>(ret.width) - ret.render_width);
            ret.width                    = w;
            ret.size_mode                = _size_mode;
            ret.percent_base             = -1_px;
            return ret;
        }

        containing_block_context new_width_height(pixel_t w, pixel_t h, uint32_t _size_mode = size_mode_normal) const
        {
            containing_block_context ret = *this;
            ret.render_width             = w - (static_cast<pixel_t>(ret.width) - ret.render_width);
            ret.width                    = w;
            ret.height                   = h;
            ret.size_mode                = _size_mode;
            ret.percent_base             = -1_px;
            return ret;
        }

        // percentages still resolve against this container
        containing_block_context item_width(pixel_t w, uint32_t _size_mode) const
        {
            containing_block_context ret = new_width(w, _size_mode);
            ret.percent_base             = width;
            return ret;
        }
        containing_block_context item_width_height(pixel_t w, pixel_t h, uint32_t _size_mode) const
        {
            containing_block_context ret = new_width_height(w, h, _size_mode);
            ret.percent_base             = width;
            return ret;
        }
    };

    class render_item;

    struct floated_box
    {
        position                     pos;
        element_float                float_side   = float_none;
        element_clear                clear_floats = clear_none;
        int                          context      = 0;
        pixel_t                      min_width;
        std::shared_ptr<render_item> el;
    };

    struct pixel_pixel_cache
    {
        pixel_t hash;
        pixel_t val;
        bool    is_valid;
        bool    is_default;

        pixel_pixel_cache()
        {
            hash       = 0;
            val        = 0;
            is_valid   = false;
            is_default = false;
        }
        void invalidate()
        {
            is_valid   = false;
            is_default = false;
        }
        void set_value(pixel_t vHash, pixel_t vVal)
        {
            hash     = vHash;
            val      = vVal;
            is_valid = true;
        }
    };

    enum select_result
    {
        select_no_match           = 0x00,
        select_match              = 0x01,
        select_match_pseudo_class = 0x02,
        select_match_with_before  = 0x10,
        select_match_with_after   = 0x20,
        select_match_first_letter = 0x40,
        select_match_first_line   = 0x80,
    };

    template <class T> class def_value
    {
        T    m_val;
        bool m_is_default;

      public:
        def_value(T def_val)
        {
            m_is_default = true;
            m_val        = def_val;
        }
        def_value(const def_value<T>& val)
        {
            m_is_default = val.m_is_default;
            m_val        = val.m_val;
        }
        const T& value() const
        {
            return m_val;
        }
        void reset(T def_val)
        {
            m_is_default = true;
            m_val        = def_val;
        }
        bool is_default() const
        {
            return m_is_default;
        }
        T operator=(T new_val)
        {
            m_val        = new_val;
            m_is_default = false;
            return m_val;
        }
        def_value<T>& operator=(const def_value<T>& val) = default;

        operator T() const
        {
            return m_val;
        }
    };

    class baseline
    {
      public:
        enum _baseline_type
        {
            baseline_type_none,
            baseline_type_top,
            baseline_type_bottom,
        };

      public:
        baseline() :
            m_value(0),
            m_type(baseline_type_none)
        {
        }
        baseline(pixel_t _value, _baseline_type _type) :
            m_value(_value),
            m_type(_type)
        {
        }

        pixel_t value() const
        {
            return m_value;
        }
        void value(pixel_t _value)
        {
            m_value = _value;
        }
        _baseline_type type() const
        {
            return m_type;
        }
        void type(_baseline_type _type)
        {
            m_type = _type;
        }

        operator pixel_t() const
        {
            return m_value;
        }
        baseline& operator=(pixel_t _value)
        {
            m_value = _value;
            return *this;
        }

        void set(pixel_t _value, _baseline_type _type)
        {
            m_value = _value;
            m_type  = _type;
        }
        pixel_t get_offset_from_top(pixel_t height) const
        {
            if(m_type == baseline_type_top)
            {
                return m_value;
            }
            return height - m_value;
        }
        pixel_t get_offset_from_bottom(pixel_t height) const
        {
            if(m_type == baseline_type_bottom)
            {
                return m_value;
            }
            return height - m_value;
        }
        // relative to the baseline
        void calc(pixel_t top, pixel_t bottom)
        {
            if(m_type == baseline_type_top)
            {
                m_value = -top;
            } else if(m_type == baseline_type_bottom)
            {
                m_value = bottom;
            }
        }

      private:
        pixel_t        m_value;
        _baseline_type m_type;
    };

    struct media_features
    {
        media_type type;
        pixel_t    width; // Viewport width including scrollbars; page box width for paged media.
        pixel_t height; // Viewport height including scrollbars; page box height for paged media.
        pixel_t
            device_width; // Screen width; page sheet width for paged media.
        pixel_t device_height; // Screen height; page sheet height for paged media.
        int color; // Bits per color component, 0 if not a color device.
        int color_index; // Color lookup table entries, 0 if none.
        int monochrome;  // Bits per pixel in a monochrome frame buffer, 0 if not monochrome.
        pixel_t resolution; // DPI


        bool dark_color_scheme    = false; // prefers-color-scheme: dark
        bool reduced_motion       = false; // prefers-reduced-motion: reduce
        bool reduced_transparency = false; // prefers-reduced-transparency: reduce
        bool high_contrast        = false; // prefers-contrast: more
        bool forced_colors        = false; // forced-colors: active
        int  pointer              = 2;     // pointer, any-pointer: 0 = none, 1 = coarse, 2 = fine
        bool hover                = true;  // hover, any-hover: hover (false = none)
        // included in width and height, not in the layout viewport
        pixel_t scrollbar_width   = 0;
        pixel_t scrollbar_height  = 0;

        media_features()
        {
            type          = media_type_unknown;
            width         = 0;
            height        = 0;
            device_width  = 0;
            device_height = 0;
            color         = 0;
            color_index   = 0;
            monochrome    = 0;
            resolution    = 0;
        }
    };

    enum render_type
    {
        render_all,
        render_no_fixed,
        render_fixed_only,
    };

    constexpr auto split_delims_spaces = " \t\r\n\f\v";


    enum control_key
    {
        key_none,
        key_left,
        key_right,
        key_up,
        key_down,
        key_home,
        key_end,
        key_page_up,
        key_page_down,
        key_backspace,
        key_delete,
        key_enter,
        key_tab,
        key_escape,
        key_space,
        key_a, // ctrl+A: select all
        key_c, // ctrl+C: copy
        key_v, // ctrl+V: paste
        key_x, // ctrl+X: cut
        key_y, // ctrl+Y: redo
        key_z, // ctrl+Z: undo, ctrl+shift+Z: redo
    };

} // namespace yurba::html

#endif // YURBA_HTML_TYPES_H
