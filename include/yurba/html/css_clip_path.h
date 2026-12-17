#ifndef YURBA_HTML_CSS_CLIP_PATH_H
#define YURBA_HTML_CSS_CLIP_PATH_H

#include "css_length.h"
#include "css_tokenizer.h"
#include "borders.h"
#include "types.h"
#include <string>
#include <vector>

namespace yurba::html
{
    // A basic shape in a reference box, or just the box. url() is unsupported and doesn't clip.
    struct css_clip_path
    {
        enum kind_t
        {
            k_none,
            k_inset,   // inset(), rect(), xywh(): v = top right bottom left insets from the box edges
            k_circle,  // v[0] = radius
            k_ellipse, // v[0], v[1] = radii
            k_polygon,
            k_path,
            k_box, // bare <geometry-box>: the box with its border radius
        };
        enum box_t
        {
            b_border,
            b_padding,
            b_content,
            b_margin,
        };
        enum radius_t
        {
            r_length,
            r_closest_side,
            r_farthest_side,
        };
        enum inset_form_t
        {
            f_inset, // inset(top right bottom left)
            f_rect,  // rect(top right bottom left): right and bottom are measured from the left/top edges
            f_xywh,  // xywh(x y width height): v = x y width height
        };
        int                     kind           = k_none;
        int                     box            = b_border;
        int                     inset_form     = f_inset;
        css_length              v[4];
        int                     radius_kind[2] = {r_closest_side, r_closest_side};
        css_length              at_x, at_y;        // circle/ellipse center, 50% 50% by default
        bool                    has_round = false; // inset(... round <border-radius>)
        css_length              round[8];          // x radii of the 4 corners clockwise from top-left, then y radii
        std::vector<css_length> points;            // polygon: x, y, x, y...
        std::string             path;              // path(): SVG path data
        bool                    evenodd = false;   // fill rule of polygon() and path()

        bool empty() const { return kind == k_none; }
        template <class F> void for_each_length(F f)
        {
            for(auto& l : v) f(l);
            f(at_x);
            f(at_y);
            for(auto& l : round) f(l);
            for(auto& l : points) f(l);
        }
    };

    // drawing coordinates
    struct clip_shape
    {
        enum kind_t
        {
            k_rect,    // rect with corner radii
            k_ellipse, // cx, cy, rx, ry
            k_polygon, // points: x, y pairs
            k_path,    // path: SVG path data in box coordinates, offset by x, y
        };
        int                kind = k_rect;
        position           rect;
        border_radiuses    radius;
        float              cx = 0, cy = 0, rx = 0, ry = 0;
        std::vector<float> points;
        std::string        path;
        float              x = 0, y = 0;
        bool               evenodd = false;
    };

    bool parse_clip_path(const css_token_vector& tokens, css_clip_path& out);
    // drawing coordinates; radius is used when there's no basic shape
    clip_shape resolve_clip_path(const css_clip_path& cp, const position& border_box, const position& padding_box,
                                 const position& content_box, const position& margin_box, const border_radiuses& radius);
} // namespace yurba::html

#endif // YURBA_HTML_CSS_CLIP_PATH_H
