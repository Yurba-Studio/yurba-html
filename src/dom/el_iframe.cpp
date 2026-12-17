#include "el_iframe.h"
#include "render_item.h"
#include "render_image.h"
#include "document_container.h"
#include <cstdlib>

yurba::html::el_iframe::el_iframe(const document::ptr& doc) :
    html_tag(doc)
{
    m_css->set_display(display_inline);
}

bool yurba::html::el_iframe::is_replaced() const
{
    return true;
}

void yurba::html::el_iframe::parse_attributes()
{
    if(const char* str = get_attr("width")) map_to_dimension_property(_width_, str);
    if(const char* str = get_attr("height")) map_to_dimension_property(_height_, str);
    // frameborder that is not a number other than 0 ("0", "no", and also "yes", as in Chrome) takes the default
    // border away. Without it the Google apps menu, an <iframe frameborder=0>, had a black 2 px frame.
    if(const char* str = get_attr("frameborder"))
    {
        if(atoi(str) == 0)
        {
            for(string_id side : {_border_top_width_, _border_right_width_, _border_bottom_width_, _border_left_width_})
            {
                map_to_pixel_length_property(side, "0");
            }
        }
    }
    html_tag::parse_attributes();
}

void yurba::html::el_iframe::get_content_size(size& sz, pixel_t /*max_width*/)
{
    sz.width  = pixel_t(300 * css().get_zoom());
    sz.height = pixel_t(150 * css().get_zoom());
}

void yurba::html::el_iframe::draw_framed(html_tag& el, uint_ptr hdc, const position& pos, const position* clip, const render_item& ri)
{
    document_container* container = el.get_document()->container();
    const auto&         borders   = el.css().get_borders();
    border_radiuses     radius;
    if(borders.radius.top_left_x.val() > 0 || borders.radius.top_right_x.val() > 0 || borders.radius.bottom_left_x.val() > 0 ||
       borders.radius.bottom_right_x.val() > 0)
    {
        position border_box = pos;
        border_box += ri.get_paddings();
        border_box += ri.get_borders();
        radius = borders.radius.calc_percents(border_box.width, border_box.height);
        radius -= ri.get_borders();
        radius -= ri.get_paddings();
        container->set_clip(pos, radius);
        container->draw_frame(hdc, el.shared_from_this(), pos, clip);
        container->del_clip();
        return;
    }
    container->draw_frame(hdc, el.shared_from_this(), pos, clip);
}

void yurba::html::el_iframe::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                               const std::shared_ptr<render_item>& ri)
{
    if(get_document()->text_mask_mode()) return;
    html_tag::draw(hdc, x, y, clip, ri);
    position pos = ri->pos();
    pos.x       += x;
    pos.y       += y;
    if(pos.width > 0_px && pos.height > 0_px && (!clip || pos.does_intersect(clip)))
    {
        draw_framed(*this, hdc, pos, clip, *ri);
    }
}

std::shared_ptr<yurba::html::render_item> yurba::html::el_iframe::create_render_item(const std::shared_ptr<render_item>& parent_ri)
{
    auto ret = new_render<render_item_image>(shared_from_this());
    ret->parent(parent_ri);
    return ret;
}
