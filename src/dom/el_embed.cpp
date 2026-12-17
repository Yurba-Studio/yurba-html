#include "el_embed.h"
#include "el_iframe.h"
#include "render_item.h"
#include "render_image.h"
#include "document_container.h"
#include <cstring>

yurba::html::el_embed::el_embed(const document::ptr& doc) :
    html_tag(doc)
{
}

const char* yurba::html::el_embed::frame_source() const
{
    const char* src = get_attr(tag() == _object_ ? "data" : "src");
    if(!src || !*src) return nullptr;
    std::string type = get_attr("type", "");
    type = lowcase(type.substr(0, type.find(';')));
    while(!type.empty() && isspace((unsigned char) type.back())) type.pop_back();
    while(!type.empty() && isspace((unsigned char) type.front())) type.erase(0, 1);
    if(type == "application/pdf") return src;
    if(!type.empty()) return nullptr;
    std::string path = src;
    path = lowcase(path.substr(0, path.find_first_of("?#")));
    return path.size() > 4 && path.compare(path.size() - 4, 4, ".pdf") == 0 ? src : nullptr;
}

bool yurba::html::el_embed::attribute_changed(const std::string& name)
{
    if(name != "src" && name != "data" && name != "type") return false;
    return framed() != m_was_framed;
}

bool yurba::html::el_embed::is_replaced() const
{
    return framed();
}

void yurba::html::el_embed::parse_attributes()
{
    if(const char* str = get_attr("width")) map_to_dimension_property(_width_, str);
    if(const char* str = get_attr("height")) map_to_dimension_property(_height_, str);
    html_tag::parse_attributes();
}

void yurba::html::el_embed::get_content_size(size& sz, pixel_t max_width)
{
    if(!framed())
    {
        html_tag::get_content_size(sz, max_width);
        return;
    }
    sz.width  = pixel_t(300 * css().get_zoom());
    sz.height = pixel_t(150 * css().get_zoom());
}

void yurba::html::el_embed::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri)
{
    html_tag::draw(hdc, x, y, clip, ri);
    if(!m_was_framed || get_document()->text_mask_mode()) return;
    position pos = ri->pos();
    pos.x       += x;
    pos.y       += y;
    if(pos.width > 0_px && pos.height > 0_px && (!clip || pos.does_intersect(clip)))
    {
        el_iframe::draw_framed(*this, hdc, pos, clip, *ri);
    }
}

std::shared_ptr<yurba::html::render_item> yurba::html::el_embed::create_render_item(const std::shared_ptr<render_item>& parent_ri)
{
    m_was_framed = framed();
    if(!m_was_framed) return html_tag::create_render_item(parent_ri);
    auto ret = new_render<render_item_image>(shared_from_this());
    ret->parent(parent_ri);
    return ret;
}
