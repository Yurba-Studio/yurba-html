#include "el_media.h"
#include "render_item.h"
#include "render_image.h"
#include "document_container.h"
#include <algorithm>

yurba::html::el_media::el_media(const document::ptr& doc) :
    html_tag(doc)
{
    m_css->set_display(display_inline_block);
}

yurba::html::el_media::~el_media() = default;

bool yurba::html::el_media::is_video() const
{
    return tag() == _video_;
}

void yurba::html::el_media::set_player(std::shared_ptr<media_player> player)
{
    m_player = std::move(player);
    if(!m_player) m_composited = false;
    else if(auto doc = get_document()) doc->media_attached(shared_from_this());
}

yurba::html::position yurba::html::el_media::frame_rect(const position& content_box) const
{
    if(m_video_width <= 0 || m_video_height <= 0) return {};
    return fit(content_box, pixel_t(static_cast<float>(m_video_width)), pixel_t(static_cast<float>(m_video_height)));
}

bool yurba::html::el_media::set_video_size(int width, int height)
{
    if(width == m_video_width && height == m_video_height) return false;
    m_video_width  = width;
    m_video_height = height;
    return true;
}

bool yurba::html::el_media::is_replaced() const
{
    return true;
}

void yurba::html::el_media::parse_attributes()
{
    const char* poster = get_attr("poster");
    m_poster           = poster && is_video() ? poster : "";
    if(const char* str = get_attr("width")) map_to_dimension_property(_width_, str);
    if(const char* str = get_attr("height")) map_to_dimension_property(_height_, str);
}

void yurba::html::el_media::compute_styles(bool recursive)
{
    html_tag::compute_styles(recursive);
    if(!m_poster.empty()) get_document()->container()->load_image(m_poster.c_str(), nullptr, true);
}

void yurba::html::el_media::get_content_size(size& sz, pixel_t /*max_width*/)
{
    natural_size(sz);
    float zoom = css().get_zoom();
    if(zoom != 1)
    {
        sz.width  = sz.width * pixel_t(zoom);
        sz.height = sz.height * pixel_t(zoom);
    }
}

bool yurba::html::el_media::has_natural_ratio()
{
    if(!is_video()) return false;
    if(m_video_width > 0 && m_video_height > 0) return true;
    if(m_poster.empty()) return false;
    size sz;
    get_document()->container()->get_image_size(m_poster.c_str(), nullptr, sz);
    return sz.width > 0_px && sz.height > 0_px;
}

void yurba::html::el_media::natural_size(size& sz)
{
    if(!is_video())
    {
        sz.width  = 300_px;
        sz.height = 54_px;
        return;
    }
    if(m_video_width > 0 && m_video_height > 0)
    {
        sz.width  = pixel_t(static_cast<float>(m_video_width));
        sz.height = pixel_t(static_cast<float>(m_video_height));
        return;
    }
    if(!m_poster.empty())
    {
        sz = {};
        get_document()->container()->get_image_size(m_poster.c_str(), nullptr, sz);
        if(sz.width > 0_px && sz.height > 0_px) return;
    }
    sz.width  = 300_px;
    sz.height = 150_px;
}

yurba::html::position yurba::html::el_media::fit(const position& pos, pixel_t width, pixel_t height) const
{
    if(width <= 0_px || height <= 0_px || css().get_object_fit() == object_fit_fill) return pos;
    float sx    = static_cast<float>(pos.width / width);
    float sy    = static_cast<float>(pos.height / height);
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
    dst.width  = width * pixel_t(scale);
    dst.height = height * pixel_t(scale);
    dst.x      = pos.x + css().get_object_position_x().calc_percent(pos.width - dst.width);
    dst.y      = pos.y + css().get_object_position_y().calc_percent(pos.height - dst.height);
    return dst;
}

void yurba::html::el_media::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                              const std::shared_ptr<render_item>& ri)
{
    if(get_document()->text_mask_mode()) return;
    html_tag::draw(hdc, x, y, clip, ri);
    position pos  = ri->pos();
    pos.x        += x;
    pos.y        += y;
    pos.round(device_pixel_ratio());
    if(!pos.does_intersect(clip) || pos.width <= 0_px || pos.height <= 0_px) return;
    bool controls = get_attr("controls") != nullptr;
    if(!is_video())
    {
        if(controls) draw_controls(hdc, pos);
        return;
    }
    auto* container = get_document()->container();
    // clip to the content box with its inner radius
    position border_box  = pos;
    border_box          += ri->get_paddings();
    border_box          += ri->get_borders();
    border_radiuses radius = css().get_borders().radius.calc_percents(border_box.width, border_box.height);
    radius -= ri->get_borders();
    radius -= ri->get_paddings();
    container->set_clip(pos, radius);
    if(m_pip)
    {
        // Picture-in-Picture placeholder
        background_layer bg;
        bg.border_box = pos;
        bg.clip_box   = pos;
        bg.origin_box = pos;
        container->draw_solid_fill(hdc, bg, web_color(0x20, 0x21, 0x24));
        pixel_t side = std::min(pixel_t(48), std::min(pos.width, pos.height) / 3_px);
        if(side >= 12_px)
        {
            static const char* icon = "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' "
                                      "stroke='%23c4c7c5' stroke-width='1.6' stroke-linejoin='round'%3E%3Crect x='2.5' y='4.5' width='19' "
                                      "height='15' rx='2'/%3E%3Crect x='12' y='11.5' width='7' height='5.5' rx='1' fill='%23c4c7c5'/%3E%3C/svg%3E";
            container->load_image(icon, nullptr, true);
            background_layer layer;
            layer.clip_box   = pos;
            layer.border_box = pos;
            layer.origin_box = position(pos.x + (pos.width - side) / 2_px, pos.y + (pos.height - side) / 2_px, side, side);
            layer.origin_box.round(device_pixel_ratio());
            layer.repeat = background_repeat_no_repeat;
            container->draw_image(hdc, layer, icon, {});
        }
    } else if(m_player && m_player->has_frame() && m_video_width > 0 && m_video_height > 0)
    {
        position dst = fit(pos, pixel_t(static_cast<float>(m_video_width)), pixel_t(static_cast<float>(m_video_height)));
        dst.round(device_pixel_ratio());
        container->draw_media(hdc, m_player.get(), dst);
    } else if(!m_poster.empty())
    {
        size natural;
        container->get_image_size(m_poster.c_str(), nullptr, natural);
        if(natural.width > 0_px && natural.height > 0_px)
        {
            background_layer layer;
            layer.image_rendering = css().get_image_rendering();
            layer.clip_box        = pos;
            layer.origin_box      = fit(pos, natural.width, natural.height);
            layer.origin_box.round(device_pixel_ratio());
            layer.border_box      = pos;
            layer.repeat          = background_repeat_no_repeat;
            container->draw_image(hdc, layer, m_poster, {});
        }
    }
    if(controls) draw_controls(hdc, pos);
    container->del_clip();
}

namespace
{
    std::string icon(const char* path, bool dark)
    {
        return std::string("data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path fill='") +
               (dark ? "rgb(32,33,36)" : "white") + "' d='" + path + "'/></svg>";
    }
    const char* k_play   = "M8 5v14l11-7z";
    const char* k_pause  = "M6 19h4V5H6v14zm8-14v14h4V5h-4z";
    const char* k_replay = "M12 5V1L7 6l5 5V7c3.31 0 6 2.69 6 6s-2.69 6-6 6-6-2.69-6-6H4c0 4.42 3.58 8 8 8s8-3.58 8-8-3.58-8-8-8z";
    const char* k_volume = "M3 9v6h4l5 5V4L7 9H3zm13.5 3c0-1.77-1.02-3.29-2.5-4.03v8.05c1.48-.73 2.5-2.25 2.5-4.02zM14 3.23v2.06c2.89.86 5 3.54 5 6.71s-2.11 5.85-5 6.71v2.06c4.01-.91 7-4.49 7-8.77s-2.99-7.86-7-8.77z";
    const char* k_muted  = "M16.5 12c0-1.77-1.02-3.29-2.5-4.03v2.21l2.45 2.45c.03-.2.05-.41.05-.63zm2.5 0c0 .94-.2 1.82-.54 2.64l1.51 1.51C20.63 14.91 21 13.5 21 12c0-4.28-2.99-7.86-7-8.77v2.06c2.89.86 5 3.54 5 6.71zM4.27 3L3 4.27 7.73 9H3v6h4l5 5v-6.73l4.25 4.25c-.67.52-1.42.93-2.25 1.18v2.06c1.38-.31 2.63-.95 3.69-1.81L19.73 21 21 19.73l-9-9L4.27 3zM12 4L9.91 6.09 12 8.18V4z";
    const char* k_fullscreen = "M7 14H5v5h5v-2H7v-3zm-2-4h2V7h3V5H5v5zm12 7h-3v2h5v-5h-2v3zM14 5v2h3v3h2V5h-5z";
    const char* k_exit_fullscreen = "M5 16h3v3h2v-5H5v2zm3-8H5v2h5V5H8v3zm6 11h2v-3h3v-2h-5v5zm2-11V5h-2v5h5V8h-3z";
    const char* k_big_play = "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><circle cx='12' cy='12' r='12' fill='rgba(0,0,0,0.55)'/><path fill='white' d='M9.5 7v10l8-5z'/></svg>";

    std::string clock(double t)
    {
        if(!(t >= 0) || t > 1e7) t = 0;
        long s = static_cast<long>(t);
        char buf[32];
        if(s >= 3600) snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
        else snprintf(buf, sizeof(buf), "%ld:%02ld", s / 60, s % 60);
        return buf;
    }
} // namespace

bool yurba::html::el_media::hovered() const
{
    return std::ranges::contains(m_pseudo_classes, _hover_);
}

bool yurba::html::el_media::set_pseudo_class(string_id cls, bool add)
{
    bool changed = html_tag::set_pseudo_class(cls, add);
    if(changed && cls == _hover_ && get_attr("controls")) get_document()->repaint_element(shared_from_this());
    return changed;
}

void yurba::html::el_media::draw_controls(uint_ptr hdc, const position& pos)
{
    auto*        container = get_document()->container();
    media_status st;
    if(m_player) st = m_player->status();
    bool   video   = is_video();
    bool   playing = m_player && !st.paused && !st.ended;
    if(video && playing && !hovered()) return;
    auto fill = [&](const position& box, const web_color& color, pixel_t radius) {
        background_layer layer;
        layer.border_box = layer.clip_box = layer.origin_box = box;
        layer.border_radius.top_left_x = layer.border_radius.top_left_y = layer.border_radius.top_right_x =
            layer.border_radius.top_right_y = layer.border_radius.bottom_left_x = layer.border_radius.bottom_left_y =
                layer.border_radius.bottom_right_x = layer.border_radius.bottom_right_y = radius;
        container->draw_solid_fill(hdc, layer, color);
    };
    auto image = [&](const std::string& url, const position& box) {
        container->load_image(url.c_str(), nullptr, true);
        background_layer layer;
        layer.border_box = layer.clip_box = layer.origin_box = box;
        layer.repeat     = background_repeat_no_repeat;
        container->draw_image(hdc, layer, url, {});
    };
    font_description fd;
    fd.family        = "Segoe UI";
    fd.size          = 13_px;
    fd.weight        = 400;
    font_metrics fm;
    uint_ptr     font = get_document()->get_font(fd, &fm);
    double       dur  = st.duration;
    std::string  time = clock(st.current_time) + (dur > 0 && dur < 1e9 ? " / " + clock(dur) : "");
    bool         dark = !video;
    web_color    ink  = dark ? web_color(32, 33, 36) : web_color(255, 255, 255);
    auto timeline = [&](position box) {
        fill(box, dark ? web_color(0, 0, 0, 40) : web_color(255, 255, 255, 77), 2_px);
        if(dur > 0 && dur < 1e9)
        {
            for(const auto& r : st.buffered)
            {
                position b = box;
                b.x       += box.width * pixel_t(static_cast<float>(std::clamp(r.start / dur, 0.0, 1.0)));
                b.width    = box.width * pixel_t(static_cast<float>(std::clamp((r.end - r.start) / dur, 0.0, 1.0)));
                if(b.width > 0_px) fill(b, dark ? web_color(0, 0, 0, 70) : web_color(255, 255, 255, 128), 2_px);
            }
            position p = box;
            p.width    = box.width * pixel_t(static_cast<float>(std::clamp(st.current_time / dur, 0.0, 1.0)));
            if(p.width > 0_px) fill(p, ink, 2_px);
            position knob(p.x + p.width - 6_px, box.y + box.height / 2 - 6_px, 12_px, 12_px);
            fill(knob, ink, 6_px);
        }
    };
    const char* toggle = st.ended ? k_replay : playing ? k_pause : k_play;
    if(!video)
    {
        fill(pos, web_color(241, 243, 244), pos.height / 2);
        pixel_t cy = pos.y + pos.height / 2;
        image(icon(toggle, true), position(pos.x + 12_px, cy - 12_px, 24_px, 24_px));
        if(pos.width >= 200_px)
        {
            container->draw_text(hdc, time.c_str(), font, ink, position(pos.x + 44_px, cy - fm.height / 2, 96_px, fm.height));
            position tl(pos.x + 148_px, cy - 2_px, pos.width - 148_px - 52_px, 4_px);
            if(tl.width > 10_px) timeline(tl);
        }
        image(icon(st.muted || st.volume == 0 ? k_muted : k_volume, true),
              position(pos.right() - 36_px, cy - 12_px, 24_px, 24_px));
        return;
    }
    if(!playing && pos.width >= 120_px && pos.height >= 100_px)
    {
        pixel_t d = std::min(64_px, std::min(pos.width, pos.height) / 3);
        image(k_big_play, position(pos.x + (pos.width - d) / 2, pos.y + (pos.height - d) / 2, d, d));
    }
    if(pos.height < 60_px) return;
    background_layer shade;
    shade.border_box = shade.clip_box = shade.origin_box = position(pos.x, pos.bottom() - 64_px, pos.width, 64_px);
    background_layer::linear_gradient g;
    g.start = pointF(static_cast<float>(pos.x), static_cast<float>(pos.bottom() - 64_px));
    g.end   = pointF(static_cast<float>(pos.x), static_cast<float>(pos.bottom()));
    g.color_points.emplace_back(0.0f, web_color(0, 0, 0, 0));
    g.color_points.emplace_back(1.0f, web_color(0, 0, 0, 150));
    container->draw_linear_gradient(hdc, shade, g);
    timeline(position(pos.x + 12_px, pos.bottom() - 42_px, pos.width - 24_px, 4_px));
    pixel_t row = pos.bottom() - 18_px;
    image(icon(toggle, false), position(pos.x + 10_px, row - 12_px, 24_px, 24_px));
    if(pos.width >= 160_px)
        container->draw_text(hdc, time.c_str(), font, ink, position(pos.x + 44_px, row - fm.height / 2, 120_px, fm.height));
    bool full = std::ranges::contains(m_pseudo_classes, _id("fullscreen"));
    image(icon(full ? k_exit_fullscreen : k_fullscreen, false), position(pos.right() - 34_px, row - 12_px, 24_px, 24_px));
    if(pos.width >= 120_px)
        image(icon(st.muted || st.volume == 0 ? k_muted : k_volume, false), position(pos.right() - 70_px, row - 12_px, 24_px, 24_px));
}

std::shared_ptr<yurba::html::render_item> yurba::html::el_media::create_render_item(
    const std::shared_ptr<render_item>& parent_ri)
{
    auto ret = new_render<render_item_image>(shared_from_this());
    ret->parent(parent_ri);
    return ret;
}
