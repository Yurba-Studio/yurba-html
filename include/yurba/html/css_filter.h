#ifndef YURBA_HTML_CSS_FILTER_H
#define YURBA_HTML_CSS_FILTER_H

#include <vector>
#include "css_length.h"
#include "web_color.h"

namespace yurba::html
{
    struct css_filter_function
    {
        enum kind_t
        {
            k_blur,        // blur: standard deviation in px
            k_brightness,  // amount
            k_contrast,    // amount
            k_grayscale,   // amount, 0..1
            k_hue_rotate,  // amount in degrees
            k_invert,      // amount, 0..1
            k_opacity,     // amount, 0..1
            k_saturate,    // amount
            k_sepia,       // amount, 0..1
            k_drop_shadow, // x, y, blur, color; as in box-shadow the standard deviation is blur / 2
        };
        kind_t     kind   = k_brightness;
        float      amount = 1;
        css_length x;
        css_length y;
        css_length blur;
        web_color  color = web_color::current_color;
    };

    using css_filter = std::vector<css_filter_function>;

    enum filter_draw
    {
        filter_draw_clip,
        filter_draw_all,
        filter_draw_none,
    };

    enum layer_cache
    {
        layer_cache_none,   // not cached; draw the layer as usual with push_layer
        layer_cache_drawn,  // cached content was drawn
        layer_cache_record, // draw the content now, then call end_cached_layer()
    };

    // false for url() filters too
    bool parse_filter(const css_token_vector& tokens, css_filter& out, document_container* container);
    // valid filter syntax, url() references included: SVG filters aren't drawn, but the value is kept (computed
    // style, cascade)
    bool filter_syntax_ok(const css_token_vector& tokens, document_container* container);

    // px outside the painted area; lengths must already be converted
    void filter_extent(const css_filter& filter, pixel_t& left, pixel_t& top, pixel_t& right, pixel_t& bottom);
} // namespace yurba::html

#endif // YURBA_HTML_CSS_FILTER_H
