#include "render_image.h"
#include "document.h"
#include "types.h"

yurba::html::rendered_width yurba::html::render_item_image::_render(pixel_t x, pixel_t y,
                                                              const containing_block_context& containing_block_size,
                                                              formatting_context* /*fmt_ctx*/, bool /*second_pass*/)
{
    pixel_t                  parent_width = containing_block_size.width;
    // when measuring, an exact width is the room to measure in
    containing_block_context room = containing_block_size;
    if((room.size_mode & containing_block_context::size_mode_content) != 0) room.size_mode &= ~containing_block_context::size_mode_exact_width;
    containing_block_context self_size    = calculate_containing_block_context(room);

    calc_outlines(parent_width);

    m_pos.move_to(x, y);

    document::ptr doc = src_el()->get_document();

    yurba::html::size sz;
    src_el()->get_content_size(sz, containing_block_size.width);

    m_pos.width  = sz.width;
    m_pos.height = sz.height;

    src_el()->css_w().line_height_w().computed_value = height();

    using cbc = containing_block_context;
    auto definite = [](const cbc::typed_pixel& v) {
        return v.type == cbc::cbc_value_type_absolute || v.type == cbc::cbc_value_type_percentage;
    };
    const float css_ratio = css().get_aspect_ratio();
    const bool  has_w     = definite(self_size.width) && !resolving_keywords();
    // a replaced box's auto width is its natural one, not the width it would fill
    const bool  has_h     = definite(self_size.height) &&
                            (has_w || !css().get_height().is_predefined() ||
                             (containing_block_size.size_mode & cbc::size_mode_exact_height) != 0);
    const bool natural = sz.width > 0_px && sz.height > 0_px && src_el()->has_natural_ratio();
    const bool use_css = css_ratio > 0 && !(css().aspect_ratio_auto() && natural);
    float ratio = use_css ? css_ratio : natural ? (float) sz.width / (float) sz.height : 0;
    // aspect-ratio is of the box-sizing box, auto <ratio> of the content box
    const pixel_t ratio_w = use_css && !css().aspect_ratio_auto() ? box_sizing_width() : 0_px;
    const pixel_t ratio_h = use_css && !css().aspect_ratio_auto() ? box_sizing_height() : 0_px;
    auto height_of = [&](pixel_t width) { return std::max((width + ratio_w) / pixel_t(ratio) - ratio_h, 0_px); };
    auto width_of  = [&](pixel_t height) { return std::max((height + ratio_h) * pixel_t(ratio) - ratio_w, 0_px); };
    const pixel_t unlimited = 100000000;
    pixel_t       min_w     = definite(self_size.min_width) ? std::max(self_size.min_width.value, 0_px) : 0_px;
    pixel_t       max_w     = definite(self_size.max_width) ? std::max(self_size.max_width.value, 0_px) : unlimited;
    pixel_t       min_h     = definite(self_size.min_height) ? std::max(self_size.min_height.value, 0_px) : 0_px;
    pixel_t       max_h     = definite(self_size.max_height) ? std::max(self_size.max_height.value, 0_px) : unlimited;
    max_w = std::max(max_w, min_w);
    max_h = std::max(max_h, min_h);
    auto limit = [](pixel_t v, pixel_t least, pixel_t most) { return std::max(std::min(v, most), least); };

    pixel_t w = has_w ? std::max(self_size.render_width.value, 0_px) : sz.width;
    pixel_t h = has_h ? std::max(self_size.height.value - box_sizing_height(), 0_px) : sz.height;
    if(has_w && has_h)
    {
        w = limit(w, min_w, max_w);
        h = limit(h, min_h, max_h);
    } else if(has_w)
    {
        w = limit(w, min_w, max_w);
        h = limit(ratio > 0 ? height_of(w) : sz.height, min_h, max_h);
    } else if(has_h)
    {
        h = limit(h, min_h, max_h);
        w = limit(ratio > 0 ? width_of(h) : sz.width, min_w, max_w);
    } else
    {
        if(use_css)
        {
            if(w > 0_px) h = height_of(w);
            else w = width_of(h);
        }
        if(ratio <= 0 || w <= 0_px || h <= 0_px)
        {
            w = limit(w, min_w, max_w);
            h = limit(h, min_h, max_h);
        } else
        {
            // CSS 2.2 §10.4 constraint table
            const pixel_t nw = w, nh = h;
            const bool    over_w = nw > max_w, under_w = nw < min_w, over_h = nh > max_h, under_h = nh < min_h;
            if(over_w && over_h)
            {
                if(max_w / nw <= max_h / nh)
                {
                    w = max_w;
                    h = std::max(min_h, max_w * nh / nw);
                } else
                {
                    w = std::max(min_w, max_h * nw / nh);
                    h = max_h;
                }
            } else if(under_w && under_h)
            {
                if(min_w / nw <= min_h / nh)
                {
                    w = std::min(max_w, min_h * nw / nh);
                    h = min_h;
                } else
                {
                    w = min_w;
                    h = std::min(max_h, min_w * nh / nw);
                }
            } else if(under_w && over_h)
            {
                w = min_w;
                h = max_h;
            } else if(over_w && under_h)
            {
                w = max_w;
                h = min_h;
            } else if(over_w)
            {
                w = max_w;
                h = std::max(max_w * nh / nw, min_h);
            } else if(under_w)
            {
                w = min_w;
                h = std::min(min_w * nh / nw, max_h);
            } else if(over_h)
            {
                w = std::max(max_h * nw / nh, min_w);
                h = max_h;
            } else if(under_h)
            {
                w = std::min(min_h * nw / nh, max_w);
                h = min_h;
            }
        }
    }
    m_pos.width  = w;
    m_pos.height = h;

    // percentage width acts as auto; min-content is zero, css-sizing-3 §5.2.2
    bool intrinsic = containing_block_size.intrinsic &&
                     src_el()->css().get_width().has_percentage();
    if(intrinsic)
    {
        pixel_t intrinsic_w = sz.width;
        // Only a height that is known gives the width. One that came from the width measured in (height: 100% of
        // a block as tall as its content) gave that width back: bing.com's microphone, an SVG 17 wide with both
        // sizes 100%, made its inline block as wide as the page.
        if(has_h && !src_el()->css().get_height().is_predefined() && m_pos.height > 0_px && sz.height != 0_px &&
           src_el()->has_natural_ratio())
        {
            intrinsic_w = m_pos.height * sz.width / sz.height;
        }
        if(!src_el()->css().get_max_width().is_predefined() && !src_el()->css().get_max_width().has_percentage())
        {
            intrinsic_w = std::min(intrinsic_w, doc->to_pixels(css().get_max_width(), css().get_font_metrics(), parent_width));
        }
        m_pos.width = intrinsic_w;
        if(!has_h) m_pos.height = limit(ratio > 0 && intrinsic_w > 0_px ? height_of(intrinsic_w) : sz.height, min_h, max_h);
    }

    m_pos.x += content_offset_left();
    m_pos.y += content_offset_top();

    rendered_width ret;
    ret.natural_width = ret.min_width = m_pos.width + content_offset_left() + content_offset_right();
    if(intrinsic) ret.min_width = content_offset_left() + content_offset_right();

    return ret;
}

yurba::html::pixel_t yurba::html::render_item_image::calc_max_height(pixel_t image_height, pixel_t containing_block_height)
{
    document::ptr doc = src_el()->get_document();
    return doc->to_pixels(css().get_max_height(), css().get_font_metrics(),
                          containing_block_height == 0_px ? image_height : containing_block_height);
}
