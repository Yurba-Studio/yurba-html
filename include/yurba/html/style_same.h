#ifndef YURBA_HTML_STYLE_SAME_H
#define YURBA_HTML_STYLE_SAME_H

// style_same(a, b): the computed values are equal, so style groups holding them can be shared (css_style_groups.h).
// A false "different" (separate calc() objects, token lists compared as written, animation lists) only loses
// sharing; a false "same" is a bug. Struct overloads list every field; the size checks catch new ones.

#include <optional>
#include <string>
#include <type_traits>
#include <vector>
#include "background.h"
#include "borders.h"
#include "css_animation.h"
#include "css_border_image.h"
#include "css_clip_path.h"
#include "css_filter.h"
#include "css_length.h"
#include "css_margins.h"
#include "css_offsets.h"
#include "css_position.h"
#include "css_tokenizer.h"
#include "css_transform.h"
#include "gradient.h"
#include "types.h"
#include "web_color.h"

#if defined(_WIN64)
#define YH_STYLE_SAME_SIZE(T, n) static_assert(sizeof(T) == (n), "style_same: compare the new field of " #T)
#else
#define YH_STYLE_SAME_SIZE(T, n)
#endif

namespace yurba::html
{
    template <class T>
    std::enable_if_t<std::is_arithmetic_v<T> || std::is_enum_v<T>, bool> style_same(T a, T b)
    {
        return a == b;
    }
    inline bool style_same(const std::string& a, const std::string& b) { return a == b; }
    inline bool style_same(web_color a, web_color b) { return a == b; }
    inline bool style_same(pixel_float_t a, pixel_float_t b) { return a == b; }
    inline bool style_same(const css_length& a, const css_length& b) { return a.same_as(b); }

    template <class T, size_t N> bool style_same(const T (&a)[N], const T (&b)[N])
    {
        for(size_t i = 0; i < N; i++)
        {
            if(!style_same(a[i], b[i])) return false;
        }
        return true;
    }
    template <class T> bool style_same(const std::vector<T>& a, const std::vector<T>& b)
    {
        if(a.size() != b.size()) return false;
        for(size_t i = 0; i < a.size(); i++)
        {
            if(!style_same(a[i], b[i])) return false;
        }
        return true;
    }
    template <class T> bool style_same(const std::optional<T>& a, const std::optional<T>& b)
    {
        if(a.has_value() != b.has_value()) return false;
        return !a || style_same(*a, *b);
    }
    // as written: the same text is the same value. Compared token by token: building both texts (get_repr) was most
    // of share_groups for Leaflet's ~440 restyled markers, each with its own transform.
    inline bool style_same(const css_token_vector& a, const css_token_vector& b)
    {
        return same_repr(a, b);
    }
    // only "none" compares equal
    inline bool style_same(const std::vector<css_animation>& a, const std::vector<css_animation>& b)
    {
        return a.empty() && b.empty();
    }
    inline bool style_same(const std::vector<css_transition>& a, const std::vector<css_transition>& b)
    {
        return a.empty() && b.empty();
    }

    YH_STYLE_SAME_SIZE(css_margins, 64);
    inline bool style_same(const css_margins& a, const css_margins& b)
    {
        return style_same(a.left, b.left) && style_same(a.right, b.right) && style_same(a.top, b.top) &&
               style_same(a.bottom, b.bottom);
    }
    YH_STYLE_SAME_SIZE(css_offsets, 64);
    inline bool style_same(const css_offsets& a, const css_offsets& b)
    {
        return style_same(a.left, b.left) && style_same(a.top, b.top) && style_same(a.right, b.right) &&
               style_same(a.bottom, b.bottom);
    }
    YH_STYLE_SAME_SIZE(css_border, 32);
    inline bool style_same(const css_border& a, const css_border& b)
    {
        return style_same(a.width, b.width) && a.style == b.style && a.color == b.color;
    }
    YH_STYLE_SAME_SIZE(css_border_radius, 128);
    inline bool style_same(const css_border_radius& a, const css_border_radius& b)
    {
        return style_same(a.top_left_x, b.top_left_x) && style_same(a.top_left_y, b.top_left_y) &&
               style_same(a.top_right_x, b.top_right_x) && style_same(a.top_right_y, b.top_right_y) &&
               style_same(a.bottom_right_x, b.bottom_right_x) && style_same(a.bottom_right_y, b.bottom_right_y) &&
               style_same(a.bottom_left_x, b.bottom_left_x) && style_same(a.bottom_left_y, b.bottom_left_y);
    }
    YH_STYLE_SAME_SIZE(css_borders, 256);
    inline bool style_same(const css_borders& a, const css_borders& b)
    {
        return style_same(a.left, b.left) && style_same(a.top, b.top) && style_same(a.right, b.right) &&
               style_same(a.bottom, b.bottom) && style_same(a.radius, b.radius);
    }
    YH_STYLE_SAME_SIZE(css_size, 32);
    inline bool style_same(const css_size& a, const css_size& b)
    {
        return style_same(a.width, b.width) && style_same(a.height, b.height);
    }
    YH_STYLE_SAME_SIZE(gradient::color_stop, 48);
    inline bool style_same(const gradient::color_stop& a, const gradient::color_stop& b)
    {
        return a.is_color_hint == b.is_color_hint && a.color == b.color && style_same(a.length, b.length) &&
               style_same(a.angle, b.angle);
    }
    YH_STYLE_SAME_SIZE(gradient, 128);
    inline bool style_same(const gradient& a, const gradient& b)
    {
        return a.m_type == b.m_type && a.m_side == b.m_side && a.angle == b.angle && style_same(a.m_colors, b.m_colors) &&
               style_same(a.position_x, b.position_x) && style_same(a.position_y, b.position_y) &&
               a.radial_shape == b.radial_shape && a.radial_extent == b.radial_extent &&
               style_same(a.radial_radius_x, b.radial_radius_x) && style_same(a.radial_radius_y, b.radial_radius_y) &&
               a.conic_from_angle == b.conic_from_angle && a.color_space == b.color_space &&
               a.hue_interpolation == b.hue_interpolation;
    }
    YH_STYLE_SAME_SIZE(image, 184);
    inline bool style_same(const image& a, const image& b)
    {
        return a.type == b.type && a.url == b.url && style_same(a.m_gradient, b.m_gradient) &&
               (a.source == b.source || (a.source && b.source && *a.source == *b.source));
    }
    YH_STYLE_SAME_SIZE(background, 240);
    inline bool style_same(const background& a, const background& b)
    {
        return style_same(a.m_image, b.m_image) && a.m_baseurl == b.m_baseurl && a.m_color == b.m_color &&
               a.m_attachment == b.m_attachment && style_same(a.m_position_x, b.m_position_x) &&
               style_same(a.m_position_y, b.m_position_y) && style_same(a.m_size, b.m_size) &&
               a.m_repeat == b.m_repeat && a.m_clip == b.m_clip && a.m_origin == b.m_origin;
    }
    YH_STYLE_SAME_SIZE(css_border_image, 424);
    inline bool style_same(const css_border_image& a, const css_border_image& b)
    {
        return style_same(a.source, b.source) && a.baseurl == b.baseurl && style_same(a.slice, b.slice) &&
               a.fill == b.fill && style_same(a.width, b.width) && style_same(a.outset, b.outset) &&
               style_same(a.repeat, b.repeat);
    }
    YH_STYLE_SAME_SIZE(css_clip_path, 320);
    inline bool style_same(const css_clip_path& a, const css_clip_path& b)
    {
        return a.kind == b.kind && a.box == b.box && a.inset_form == b.inset_form && style_same(a.v, b.v) &&
               style_same(a.radius_kind, b.radius_kind) && style_same(a.at_x, b.at_x) && style_same(a.at_y, b.at_y) &&
               a.has_round == b.has_round && style_same(a.round, b.round) && style_same(a.points, b.points) &&
               a.path == b.path && a.evenodd == b.evenodd;
    }
    YH_STYLE_SAME_SIZE(css_filter_function, 72);
    inline bool style_same(const css_filter_function& a, const css_filter_function& b)
    {
        return a.kind == b.kind && a.amount == b.amount && style_same(a.x, b.x) && style_same(a.y, b.y) &&
               style_same(a.blur, b.blur) && a.color == b.color;
    }
    YH_STYLE_SAME_SIZE(css_transform_function, 64);
    inline bool style_same(const css_transform_function& a, const css_transform_function& b)
    {
        return a.kind == b.kind && style_same(a.tx, b.tx) && style_same(a.ty, b.ty) && style_same(a.v, b.v);
    }
    YH_STYLE_SAME_SIZE(font_metrics, 44);
    inline bool style_same(const font_metrics& a, const font_metrics& b)
    {
        return a.font_size == b.font_size && a.height == b.height && a.ascent == b.ascent && a.descent == b.descent &&
               a.x_height == b.x_height && a.ch_width == b.ch_width && a.draw_spaces == b.draw_spaces &&
               a.sub_shift == b.sub_shift && a.super_shift == b.super_shift &&
               a.content_inset_top == b.content_inset_top && a.content_inset_bottom == b.content_inset_bottom;
    }
} // namespace yurba::html

#endif // YURBA_HTML_STYLE_SAME_H
