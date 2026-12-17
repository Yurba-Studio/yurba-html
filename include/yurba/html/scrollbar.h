#ifndef YH_SCROLLBAR_H
#define YH_SCROLLBAR_H

#include <vector>
#include "types.h"
#include "web_color.h"

namespace yurba::html
{
    // Look of an element's scrollbars: scrollbar-width/scrollbar-color, else ::-webkit-scrollbar rules (custom),
    // else the default. Plain data, so a host can copy it to the thread that draws its bars. Thickness 0 = no bar.
    struct scrollbar_style
    {
        bool      custom     = false; // ::-webkit-scrollbar rules; the thumb spans the full thickness
        bool      buttons    = true;
        pixel_t   vertical   = 15;
        pixel_t   horizontal = 15;
        // track: where the thumb moves, inside track_margin
        web_color bar, track, thumb, thumb_hover, thumb_active, arrow, arrow_hover, corner;
        pixel_t   thumb_radius = 0, track_radius = 0;
        margins   thumb_inset;
        margins   track_margin;
        pixel_t   thumb_min_v = 0, thumb_min_h = 0; // 0 = default minimum
        // ::-webkit-scrollbar-button: plain boxes of this length and color
        pixel_t   button_v = 0, button_h = 0;
        web_color button;
    };

    // start/end are the arrow buttons, empty when there are none
    struct scrollbar_axis
    {
        position bar, start, end, track, thumb;
    };

    // view: visible length, max: scroll range, cur: 0..max. No thumb when nothing scrolls.
    void scrollbar_layout(const scrollbar_style& sb, bool vertical, const position& bar, float view, float max, float cur,
                          scrollbar_axis& out);

    struct scrollbar_fill
    {
        position  box;
        pixel_t   radius;
        web_color color;
    };

    enum scrollbar_hot
    {
        scrollbar_hot_none,
        scrollbar_hot_start,
        scrollbar_hot_end,
        scrollbar_hot_thumb,
    };

    // The bar as solid rounded boxes, back to front. hover/active are scrollbar_hot values; thumb = false leaves
    // the thumb to the caller.
    void scrollbar_fills(const scrollbar_style& sb, bool vertical, const scrollbar_axis& axis, int hover, int active,
                         std::vector<scrollbar_fill>& out, bool thumb = true);
    scrollbar_fill scrollbar_thumb(const scrollbar_style& sb, bool vertical, const scrollbar_axis& axis, int hover, int active);
} // namespace yurba::html

#endif // YH_SCROLLBAR_H
