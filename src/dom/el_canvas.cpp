#include "el_canvas.h"
#include "render_item.h"
#include "render_image.h"
#include "document_container.h"
#include <algorithm>
#include <cstdlib>

yurba::html::el_canvas::el_canvas(const document::ptr& doc) :
    html_tag(doc)
{
    m_css->set_display(display_inline_block);
}

bool yurba::html::el_canvas::is_replaced() const
{
    return true;
}

void yurba::html::el_canvas::get_content_size(size& sz, pixel_t /*max_width*/)
{
    auto dimension = [this](const char* name, int def) {
        const char* value = get_attr(name);
        if(!value)
        {
            return def;
        }
        char* end = nullptr;
        long  n   = std::strtol(value, &end, 10);
        return end != value && n > 0 ? static_cast<int>(std::min(n, 32767L)) : def;
    };
    sz.width  = pixel_t(static_cast<float>(dimension("width", 300)) * css().get_zoom());
    sz.height = pixel_t(static_cast<float>(dimension("height", 150)) * css().get_zoom());
}

void yurba::html::el_canvas::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                               const std::shared_ptr<render_item>& ri)
{
    if(get_document()->text_mask_mode()) return;
    html_tag::draw(hdc, x, y, clip, ri);
    if(!m_canvas)
    {
        return;
    }
    position pos = ri->pos();
    pos.x       += x;
    pos.y       += y;
    pos.round(device_pixel_ratio());
    if(pos.does_intersect(clip) && pos.width > 0_px && pos.height > 0_px)
    {
        get_document()->container()->draw_canvas(hdc, m_canvas, pos);
    }
}

std::shared_ptr<yurba::html::render_item> yurba::html::el_canvas::create_render_item(
    const std::shared_ptr<render_item>& parent_ri)
{
    auto ret = new_render<render_item_image>(shared_from_this());
    ret->parent(parent_ri);
    return ret;
}
