#ifndef YURBA_HTML_CSS_TRANSFORM_H
#define YURBA_HTML_CSS_TRANSFORM_H

#include <vector>
#include "css_length.h"
#include "types.h"

namespace yurba::html
{
    // 3D functions are reduced to their 2D part.
    struct css_transform_function
    {
        enum kind_t
        {
            k_matrix,    // v[0..5]
            k_translate, // tx, ty: lengths or percentages of the border box
            k_scale,     // v[0], v[1]
            k_rotate,    // v[0] radians
            k_skew,      // v[0], v[1] radians
        };
        kind_t     kind = k_matrix;
        css_length tx;
        css_length ty;
        float      v[6] = {1, 0, 0, 1, 0, 0};
    };

    using css_transform = std::vector<css_transform_function>;

    bool parse_transform(const css_token_vector& tokens, css_transform& out);

    // row-major 3x3 linear part of the 3D matrix
    void transform_linear_3d(const css_token_vector& tokens, float out[9]);

    // ignores transform-origin; lengths must already be in px
    transform_matrix transform_to_matrix(const css_transform& transform, pixel_t width, pixel_t height);
} // namespace yurba::html

#endif // YURBA_HTML_CSS_TRANSFORM_H
