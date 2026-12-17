#include "el_image.h"
#include "render_image.h"
#include "document_container.h"
#include "media_query.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace yurba::html
{
    namespace
    {
        bool is_html_space(char c)
        {
            return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
        }

        std::string trim_space(const std::string& text)
        {
            size_t b = 0, e = text.size();
            while(b < e && is_html_space(text[b])) b++;
            while(e > b && is_html_space(text[e - 1])) e--;
            return text.substr(b, e - b);
        }

        struct image_candidate
        {
            std::string url;
            double      density  = 1;
            bool        by_width = false;
            double      width    = 0;
        };

        // exactly one x or w descriptor; h and mixed descriptors are rejected
        bool parse_descriptors(const std::string& text, image_candidate& c)
        {
            bool have_x = false, have_w = false;
            size_t pos = 0;
            while(pos < text.size())
            {
                while(pos < text.size() && is_html_space(text[pos])) pos++;
                size_t start = pos;
                while(pos < text.size() && !is_html_space(text[pos])) pos++;
                if(pos == start)
                {
                    break;
                }
                std::string token = text.substr(start, pos - start);
                if(token.size() < 2)
                {
                    return false;
                }
                char unit = static_cast<char>(std::tolower(static_cast<unsigned char>(token.back())));
                token.pop_back();
                char*  end = nullptr;
                double v   = std::strtod(token.c_str(), &end);
                if(end == token.c_str() || *end != '\0' || !(v > 0))
                {
                    return false;
                }
                if(unit == 'x' && !have_x && !have_w)
                {
                    c.density = v;
                    have_x    = true;
                } else if(unit == 'w' && !have_x && !have_w && v == std::floor(v))
                {
                    c.width    = v;
                    c.by_width = true;
                    have_w     = true;
                } else
                {
                    return false;
                }
            }
            return true;
        }

        std::vector<image_candidate> parse_srcset(const std::string& srcset)
        {
            std::vector<image_candidate> result;
            const size_t                 n   = srcset.size();
            size_t                       pos = 0;
            while(true)
            {
                while(pos < n && (is_html_space(srcset[pos]) || srcset[pos] == ','))
                {
                    pos++;
                }
                if(pos >= n)
                {
                    break;
                }
                // trailing commas on the URL end the candidate with no descriptors
                size_t start = pos;
                while(pos < n && !is_html_space(srcset[pos]))
                {
                    pos++;
                }
                image_candidate c;
                c.url = srcset.substr(start, pos - start);
                bool has_descriptors = true;
                while(!c.url.empty() && c.url.back() == ',')
                {
                    c.url.pop_back();
                    has_descriptors = false;
                }
                std::string descriptors;
                if(has_descriptors)
                {
                    size_t dstart = pos;
                    int    depth  = 0;
                    while(pos < n && !(srcset[pos] == ',' && depth <= 0))
                    {
                        depth += srcset[pos] == '(' ? 1 : (srcset[pos] == ')' ? -1 : 0);
                        pos++;
                    }
                    descriptors = srcset.substr(dstart, pos - dstart);
                    pos++;
                }
                if(!c.url.empty() && parse_descriptors(descriptors, c))
                {
                    result.push_back(c);
                }
            }
            return result;
        }

        // smallest candidate at least as dense as the window, otherwise the densest
        std::string select_candidate(const std::vector<image_candidate>& candidates, double slot_width, double dpr,
                                     double& density)
        {
            const image_candidate* best    = nullptr;
            double                 best_d  = 0;
            const image_candidate* densest = nullptr;
            double                 max_d   = 0;
            for(const auto& c : candidates)
            {
                double d = c.density;
                if(c.by_width)
                {
                    d = slot_width > 0 ? c.width / slot_width : 1;
                }
                if(d >= dpr && (!best || d < best_d))
                {
                    best   = &c;
                    best_d = d;
                }
                if(!densest || d > max_d)
                {
                    densest = &c;
                    max_d   = d;
                }
            }
            if(best)
            {
                density = best_d;
                return best->url;
            }
            if(densest) density = max_d;
            return densest ? densest->url : std::string();
        }

        std::vector<std::string> split_sizes_entries(const std::string& text)
        {
            std::vector<std::string> entries;
            int                      depth = 0;
            size_t                   start = 0;
            for(size_t i = 0; i <= text.size(); i++)
            {
                if(i == text.size() || (text[i] == ',' && depth <= 0))
                {
                    entries.push_back(text.substr(start, i - start));
                    start = i + 1;
                    continue;
                }
                depth += text[i] == '(' ? 1 : (text[i] == ')' ? -1 : 0);
            }
            return entries;
        }

        bool parse_slot_length(const std::string& text, double viewport, double font_size, double& out)
        {
            char*  end = nullptr;
            double v   = std::strtod(text.c_str(), &end);
            if(end == text.c_str())
            {
                return false;
            }
            std::string unit;
            for(const char* p = end; *p; p++)
            {
                unit += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
            }
            if(unit.empty() || unit == "px")
            {
                if(unit.empty() && v != 0)
                {
                    return false;
                }
                out = v;
            } else if(unit == "vw")
            {
                out = v * viewport / 100;
            } else if(unit == "em" || unit == "rem")
            {
                out = v * font_size;
            } else
            {
                return false;
            }
            return out >= 0;
        }

        double slot_width(const char* sizes, const media_features& mf, double font_size, const std::shared_ptr<document>& doc)
        {
            double viewport = mf.width.value();
            if(sizes)
            {
                for(const auto& entry : split_sizes_entries(sizes))
                {
                    std::string text = trim_space(entry);
                    if(text.empty())
                    {
                        continue;
                    }
                    size_t      space     = text.find_last_of(" \t\r\n\f");
                    std::string condition = space == std::string::npos ? std::string() : trim_space(text.substr(0, space));
                    std::string length    = space == std::string::npos ? text : text.substr(space + 1);
                    if(!condition.empty() && !parse_media_query_list(condition, doc).check(mf))
                    {
                        continue;
                    }
                    double w = 0;
                    if(parse_slot_length(length, viewport, font_size, w))
                    {
                        return w;
                    }
                }
            }
            return viewport;
        }

        bool is_supported_image_type(const char* type)
        {
            static const char* types[] = {"image/jpeg", "image/png",     "image/gif",          "image/bmp",
                                          "image/webp", "image/svg+xml", "image/x-icon",       "image/vnd.microsoft.icon"};
            for(const char* t : types)
            {
                if(!strcmp(type, t))
                {
                    return true;
                }
            }
            return false;
        }
    } // namespace
} // namespace yurba::html

yurba::html::el_image::el_image(const document::ptr& doc) :
    html_tag(doc)
{
    m_css->set_display(display_inline_block);
    if(doc) doc->add_image_element(this);
}

yurba::html::el_image::~el_image()
{
    if(auto doc = get_document()) doc->remove_image_element(this);
}

// first matching <source> before the img in a <picture>, else the img's srcset, else src
std::string yurba::html::el_image::select_source(double& density)
{
    density = 1;
    const char* srcset = get_attr("srcset");
    const char* sizes  = get_attr("sizes");
    auto        doc    = get_document();
    if(auto p = parent(); p && !strcmp(p->get_tagName(), "picture"))
    {
        for(const auto& child : p->children())
        {
            if(child.get() == this)
            {
                break;
            }
            if(strcmp(child->get_tagName(), "source") != 0)
            {
                continue;
            }
            const char* type = child->get_attr("type");
            if(type && !is_supported_image_type(type))
            {
                continue;
            }
            const char* media = child->get_attr("media");
            if(media)
            {
                media_features mf;
                doc->container()->get_media_features(mf);
                if(!parse_media_query_list(std::string(media), doc).check(mf))
                {
                    continue;
                }
            }
            if(const char* source_srcset = child->get_attr("srcset"))
            {
                srcset = source_srcset;
                sizes  = child->get_attr("sizes", sizes);
                break;
            }
        }
    }

    std::string src = get_attr("src", "");
    if(!srcset)
    {
        return src;
    }
    auto candidates = parse_srcset(srcset);
    if(candidates.empty())
    {
        return src;
    }
    media_features mf;
    doc->container()->get_media_features(mf);
    double dpr  = doc->container()->device_pixel_ratio();
    double font = doc->container()->get_default_font_size().value();
    double      d   = 1;
    std::string url = select_candidate(candidates, slot_width(sizes, mf, font, doc), dpr > 0 ? dpr : 1, d);
    if(url.empty()) return src;
    density = d > 0 ? d : 1;
    return url;
}

// aspect ratio from the attributes before the image loads; percentages don't count
bool yurba::html::el_image::attr_size(float& width, float& height) const
{
    auto number = [this](const char* name) -> float {
        const char* v = get_attr(name);
        if(!v) return 0;
        while(*v == ' ' || *v == '\t' || *v == '\n') v++;
        char* end = nullptr;
        float f   = strtof(v, &end);
        if(end == v || *end == '%') return 0;
        return f;
    };
    width  = number("width");
    height = number("height");
    return width > 0 && height > 0;
}

void yurba::html::el_image::get_content_size(size& sz, pixel_t /*max_width*/)
{
    natural_size(sz);
    float zoom = css().get_zoom();
    if(zoom != 1)
    {
        sz.width  = sz.width * pixel_t(zoom);
        sz.height = sz.height * pixel_t(zoom);
    }
}

void yurba::html::el_image::natural_size(size& sz)
{
    get_document()->container()->get_image_size(m_src.c_str(), nullptr, sz);
    // not loaded yet: use the attributes so the page doesn't shift later
    float aw, ah;
    if(sz.width == 0_px && sz.height == 0_px && !m_src.empty() && attr_size(aw, ah))
    {
        sz.width  = pixel_t(aw);
        sz.height = pixel_t(ah);
        return;
    }
    if(m_src_density > 0 && m_src_density != 1)
    {
        sz.width  = pixel_t(static_cast<float>(sz.width) / static_cast<float>(m_src_density));
        sz.height = pixel_t(static_cast<float>(sz.height) / static_cast<float>(m_src_density));
    }
}

bool yurba::html::el_image::is_replaced() const
{
    return true;
}

void yurba::html::el_image::parse_attributes()
{
    m_src = select_source(m_src_density);

    const char* str = get_attr("width");
    if(str)
    {
        map_to_dimension_property(_width_, str);
    }

    str = get_attr("height");
    if(str)
    {
        map_to_dimension_property(_height_, str);
    }
}

void yurba::html::el_image::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                              const std::shared_ptr<render_item>& ri)
{
    if(get_document()->text_mask_mode()) return;
    html_tag::draw(hdc, x, y, clip, ri);
    position pos  = ri->pos();
    pos.x        += x;
    pos.y        += y;
    pos.round(device_pixel_ratio());
    if(!pos.does_intersect(clip) || !(pos.width > 0_px && pos.height > 0_px)) return;

    background_layer layer;
    layer.image_rendering = css().get_image_rendering();
    layer.clip_box        = pos;
    layer.origin_box      = pos;

    if(css().get_object_fit() != object_fit_fill)
    {
        size natural;
        get_content_size(natural, 0_px);
        if(natural.width > 0_px && natural.height > 0_px)
        {
            float sx    = static_cast<float>(pos.width / natural.width);
            float sy    = static_cast<float>(pos.height / natural.height);
            float scale = 1;
            switch(css().get_object_fit())
            {
            case object_fit_contain:
                scale = std::min(sx, sy);
                break;
            case object_fit_cover:
                scale = std::max(sx, sy);
                break;
            case object_fit_scale_down:
                scale = std::min(1.0f, std::min(sx, sy));
                break;
            default:
                break;
            }
            position dst;
            dst.width  = natural.width * pixel_t(scale);
            dst.height = natural.height * pixel_t(scale);
            dst.x = pos.x + css().get_object_position_x().calc_percent(pos.width - dst.width);
            dst.y = pos.y + css().get_object_position_y().calc_percent(pos.height - dst.height);
            dst.round(device_pixel_ratio());
            layer.origin_box = dst;
        }
    }
    position border_box  = pos;
    border_box          += ri->get_paddings();
    border_box          += ri->get_borders();
    layer.border_radius  = css().get_borders().radius.calc_percents(border_box.width, border_box.height);
    layer.border_radius -= ri->get_borders();
    layer.border_box     = pos;
    layer.border_box    += ri->get_paddings();
    layer.repeat         = background_repeat_no_repeat;
    get_document()->container()->draw_image(hdc, layer, m_src, {});

    // a selected image is tinted, as in Chrome: the selection colour made as translucent as it can be and still be
    // that colour over white (Blink's Color::BlendWithWhite)
    const auto& doc = get_document();
    size_t      sel_start, sel_end;
    if(doc->has_selection() && doc->selected_bytes(this, sel_start, sel_end))
    {
        web_color back, text;
        doc->selection_colors(parent(), back, text);
        if(back.alpha == 255)
        {
            web_color tint = back;
            for(int alpha = 153; alpha <= 255; alpha += 17)
            {
                const float a   = static_cast<float>(alpha) / 255.0f;
                auto        mix = [&](int c) { return static_cast<int>(static_cast<float>(c - (255 - alpha)) / a); };
                const int   r = mix(back.red), g = mix(back.green), b = mix(back.blue);
                tint = web_color(static_cast<byte>(std::max(r, 0)), static_cast<byte>(std::max(g, 0)),
                                 static_cast<byte>(std::max(b, 0)), static_cast<byte>(alpha));
                if(r >= 0 && g >= 0 && b >= 0) break;
            }
            background_layer cover;
            cover.border_box    = layer.border_box;
            cover.clip_box      = layer.border_box;
            cover.origin_box    = layer.border_box;
            cover.border_radius = layer.border_radius;
            doc->container()->draw_solid_fill(hdc, cover, tint);
        }
    }
}

void yurba::html::el_image::compute_styles(bool recursive)
{
    html_tag::compute_styles(recursive);
    // A restyle asks again only when the source or the size it depends on changed: resolving the URL each time cost
    // ~440 map tiles and markers restyled by a zoom several ms.
    if(m_src.empty() || (m_src == m_requested && redraw_on_ready() == m_requested_redraw)) return;
    request_image();
}

bool yurba::html::el_image::redraw_on_ready() const
{
    return !css().get_height().is_predefined() && !css().get_width().is_predefined();
}

void yurba::html::el_image::request_image()
{
    if(m_src.empty()) return;
    m_requested        = m_src;
    m_requested_redraw = redraw_on_ready();
    get_document()->container()->load_image(m_src.c_str(), nullptr, m_requested_redraw);
}

std::string yurba::html::el_image::dump_get_name()
{
    return "img src=\"" + m_src + "\"";
}

std::shared_ptr<yurba::html::render_item> yurba::html::el_image::create_render_item(
    const std::shared_ptr<render_item>& parent_ri)
{
    auto ret = new_render<render_item_image>(shared_from_this());
    ret->parent(parent_ri);
    return ret;
}
