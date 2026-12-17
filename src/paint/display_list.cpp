#include "html.h"
#include "display_list.h"
#include "document.h"
#include <algorithm>
#include <type_traits>

namespace yurba::html
{
    namespace
    {
        template <class T, class V> struct variant_index;
        template <class T, class... Ts> struct variant_index<T, std::variant<Ts...>>
        {
            static constexpr size_t value = [] {
                constexpr bool same[] = {std::is_same_v<T, Ts>...};
                for(size_t i = 0; i < sizeof...(Ts); i++)
                {
                    if(same[i]) return i;
                }
                return sizeof...(Ts);
            }();
        };
        template <class T> constexpr size_t cmd_index = variant_index<T, display_list::command>::value;
    } // namespace

    // records draw calls, forwards everything else to the real container
    class display_list_recorder : public document_container
    {
      public:
        display_list_recorder(document_container* real, display_list& list) : m_real(real), m_list(list) {}
        ~display_list_recorder() override = default;

        void add(display_list::command&& c) { m_list.m_commands.push_back(std::move(c)); }
        void reserve(size_t n) { m_list.m_commands.reserve(n); }

        void draw_text(uint_ptr, const char* text, uint_ptr font, web_color color, const position& pos) override
        {
            add(display_list::text_cmd{text ? text : "", font, color, pos});
        }
        void draw_text_stroke(uint_ptr, const char* text, uint_ptr font, web_color color, pixel_t width, const position& pos) override
        {
            add(display_list::text_cmd{text ? text : "", font, color, pos, width});
        }
        void draw_list_marker(uint_ptr, const list_marker& marker) override
        {
            display_list::marker_cmd c{marker, marker.baseurl ? marker.baseurl : ""};
            c.marker.baseurl = nullptr;
            add(std::move(c));
        }
        void draw_image(uint_ptr, const background_layer& layer, const std::string& url, const std::string& base_url) override
        {
            add(display_list::image_cmd{layer, url, base_url});
        }
        bool can_draw_svg() const override { return m_real && m_real->can_draw_svg(); }
        void draw_svg(uint_ptr, const std::shared_ptr<svg_picture>& picture, const background_layer& layer) override
        {
            add(display_list::svg_cmd{layer, picture});
        }
        void draw_image_slice(uint_ptr, const std::string& url, const std::string& base_url, const position& src,
                              const position& dst, const position& clip, int image_rendering) override
        {
            add(display_list::slice_cmd{url, base_url, src, dst, clip, image_rendering});
        }
        void draw_solid_fill(uint_ptr, const background_layer& layer, const web_color& color) override
        {
            add(display_list::solid_cmd{layer, color});
        }
        void draw_linear_gradient(uint_ptr, const background_layer& layer,
                                  const background_layer::linear_gradient& gradient) override
        {
            add(display_list::linear_cmd{layer, gradient});
        }
        void draw_radial_gradient(uint_ptr, const background_layer& layer,
                                  const background_layer::radial_gradient& gradient) override
        {
            add(display_list::radial_cmd{layer, gradient});
        }
        void draw_conic_gradient(uint_ptr, const background_layer& layer, const background_layer::conic_gradient& gradient) override
        {
            add(display_list::conic_cmd{layer, gradient});
        }
        void draw_borders(uint_ptr, const borders& b, const position& pos, bool root) override
        {
            add(display_list::borders_cmd{b, pos, root});
        }
        void draw_box_shadow(uint_ptr, const box_shadow& shadow, const position& box, const border_radiuses& radius) override
        {
            add(display_list::shadow_cmd{shadow, box, radius});
        }
        void set_clip(const position& pos, const border_radiuses& radius) override { add(display_list::clip_cmd{pos, radius}); }
        void set_clip_shape(const clip_shape& shape) override { add(display_list::clip_shape_cmd{shape}); }
        void del_clip() override { add(display_list::del_clip_cmd{}); }
        void push_layer(uint_ptr, float opacity, const transform_matrix* transform, bool masked, const position* bounds,
                        int blend_mode) override
        {
            display_list::push_layer_cmd c;
            c.opacity = opacity;
            if(transform)
            {
                c.has_transform = true;
                c.transform     = *transform;
            }
            c.masked = masked;
            if(bounds)
            {
                c.has_bounds = true;
                c.bounds     = *bounds;
            }
            c.blend_mode = blend_mode;
            add(std::move(c));
        }
        void begin_mask(uint_ptr) override { add(display_list::begin_mask_cmd{}); }
        void set_mask_composite(uint_ptr, int op) override { add(display_list::mask_composite_cmd{op}); }
        void pop_layer(uint_ptr) override { add(display_list::pop_layer_cmd{}); }
        layer_cache begin_cached_layer(uint_ptr, const void* key, uint64_t version, const position& bounds, float opacity,
                                       const transform_matrix* transform) override
        {
            display_list::cached_layer_cmd c;
            c.key     = key;
            c.version = version;
            c.bounds  = bounds;
            c.opacity = opacity;
            if(transform)
            {
                c.has_transform = true;
                c.transform     = *transform;
            }
            add(std::move(c));
            return layer_cache_record;
        }
        void end_cached_layer(uint_ptr) override { add(display_list::end_cached_layer_cmd{}); }
        uint_ptr push_filter(uint_ptr hdc, const css_filter& filter, const position& bounds, const void* key,
                             uint64_t version, filter_draw& draw) override
        {
            draw = filter_draw_all;
            add(display_list::push_filter_cmd{filter, bounds, key, version});
            return hdc;
        }
        void pop_filter(uint_ptr, uint_ptr) override { add(display_list::pop_filter_cmd{}); }
        void draw_backdrop_filter(uint_ptr, const css_filter& filter, const background_layer& layer) override
        {
            add(display_list::backdrop_cmd{filter, layer});
        }
        // these need the document or the page's container
        void draw_frame(uint_ptr, const std::shared_ptr<element>& el, const position& box, const position* clip) override
        {
            m_list.m_replayable = false;
            display_list::frame_cmd c;
            c.box  = box;
            c.list = m_real->record_frame(el, box, clip, c.frame);
            if(c.list) add(std::move(c));
        }
        void draw_canvas(uint_ptr, uint_ptr canvas, const position& pos) override
        {
            m_list.m_replayable = false;
            add(display_list::canvas_cmd{canvas, pos});
        }
        void draw_media(uint_ptr, media_player* player, const position& pos) override
        {
            m_list.m_replayable = false;
            add(display_list::media_cmd{player, pos});
        }

        uint_ptr create_font(const font_description& descr, const document* doc, font_metrics* fm) override
        {
            return m_real->create_font(descr, doc, fm);
        }
        void        delete_font(uint_ptr font) override { m_real->delete_font(font); }
        pixel_t     text_width(const char* text, uint_ptr font) override { return m_real->text_width(text, font); }
        bool        text_used_extent(const char* text, uint_ptr font, pixel_t& ascent, pixel_t& descent) override
        {
            return m_real->text_used_extent(text, font, ascent, descent);
        }
        pixel_t     pt_to_px(float pt) const override { return m_real->pt_to_px(pt); }
        pixel_t     get_default_font_size() const override { return m_real->get_default_font_size(); }
        const char* get_default_font_name() const override { return m_real->get_default_font_name(); }
        void load_image(const char* src, const char* baseurl, bool redraw_on_ready) override
        {
            m_real->load_image(src, baseurl, redraw_on_ready);
        }
        void release_image(const std::string& url) override { m_real->release_image(url); }
        void get_image_size(const char* src, const char* baseurl, size& sz) override { m_real->get_image_size(src, baseurl, sz); }
        bool image_has_ratio_only(const char* src, const char* baseurl) override { return m_real->image_has_ratio_only(src, baseurl); }
        void set_caption(const char* caption) override { m_real->set_caption(caption); }
        void set_base_url(const char* base_url) override { m_real->set_base_url(base_url); }
        void link(const std::shared_ptr<document>& doc, const element::ptr& el) override { m_real->link(doc, el); }
        void on_anchor_click(const char* url, const element::ptr& el) override { m_real->on_anchor_click(url, el); }
        bool on_element_click(const element::ptr& el) override { return m_real->on_element_click(el); }
        void on_mouse_event(const element::ptr& el, mouse_event event) override { m_real->on_mouse_event(el, event); }
        void on_control_event(const element::ptr& el, const char* type) override { m_real->on_control_event(el, type); }
        bool on_control_before_input(const element::ptr& el, const char* input_type, const std::string* data) override
        {
            return m_real->on_control_before_input(el, input_type, data);
        }
        void on_focus_leaving(const element::ptr& old_el, const element::ptr& next) override { m_real->on_focus_leaving(old_el, next); }
        void on_focus_frame(const element::ptr& owner) override { m_real->on_focus_frame(owner); }
        void on_focus_changed(const element::ptr& old_el, const element::ptr& new_el) override
        {
            m_real->on_focus_changed(old_el, new_el);
        }
        void on_focus_unfocusable() override { m_real->on_focus_unfocusable(); }
        bool on_form_submit(const element::ptr& form, const element::ptr& submitter) override
        {
            return m_real->on_form_submit(form, submitter);
        }
        void navigate_form(const char* action, const char* method, const char* content_type, const std::string& body,
                           const element::ptr& form, const element::ptr& submitter) override
        {
            m_real->navigate_form(action, method, content_type, body, form, submitter);
        }
        void        show_select_popup(const element::ptr& select) override { m_real->show_select_popup(select); }
        std::string get_clipboard_text() override { return m_real->get_clipboard_text(); }
        void        set_clipboard_text(const std::string& text) override { m_real->set_clipboard_text(text); }
        void        set_cursor(const char* cursor) override { m_real->set_cursor(cursor); }
        void        transform_text(std::string& text, text_transform tt) override { m_real->transform_text(text, tt); }
        void import_css(std::string& text, const std::string& url, std::string& baseurl) override
        {
            m_real->import_css(text, url, baseurl);
        }
        bool import_css_async(const element::ptr& link, const std::string& url,
                              std::function<void(std::string text, std::string baseurl)> done) override
        {
            return m_real->import_css_async(link, url, std::move(done));
        }
        bool allow_inline_style(const char* nonce, const std::string& text) override { return m_real->allow_inline_style(nonce, text); }
        void get_viewport(position& viewport) const override { m_real->get_viewport(viewport); }
        element::ptr create_element(const char* tag_name, const string_map& attributes, const std::shared_ptr<document>& doc) override
        {
            return m_real->create_element(tag_name, attributes, doc);
        }
        void        get_media_features(media_features& media) const override { m_real->get_media_features(media); }
        double      device_pixel_ratio() override { return m_real->device_pixel_ratio(); }
        void        get_language(std::string& language, std::string& culture) const override { m_real->get_language(language, culture); }
        std::string resolve_color(const std::string& color) const override { return m_real->resolve_color(color); }
        void split_text(const char* text, const std::function<void(const char*)>& on_word,
                        const std::function<void(const char*)>& on_space) override
        {
            m_real->split_text(text, on_word, on_space);
        }
        uint_ptr canvas_create(int width, int height) override { return m_real->canvas_create(width, height); }
        std::shared_ptr<media_player> media_create(std::shared_ptr<media_client> client, bool video) override
        {
            return m_real->media_create(std::move(client), video);
        }
        std::string media_can_play(const std::string& type, bool mse) override { return m_real->media_can_play(type, mse); }
        std::unique_ptr<audio_device> audio_open() override { return m_real->audio_open(); }
        bool audio_decode(const std::string& bytes, double& rate, std::vector<std::vector<float>>& channels, std::string& error) override
        {
            return m_real->audio_decode(bytes, rate, channels, error);
        }
        void     canvas_destroy(uint_ptr canvas) override { m_real->canvas_destroy(canvas); }
        void     canvas_op(uint_ptr canvas, const canvas_call& call) override { m_real->canvas_op(canvas, call); }
        bool canvas_read(uint_ptr canvas, int x, int y, int width, int height, std::vector<unsigned char>& pixels) override
        {
            return m_real->canvas_read(canvas, x, y, width, height, pixels);
        }
        bool canvas_write(uint_ptr canvas, int x, int y, int width, int height, const unsigned char* pixels) override
        {
            return m_real->canvas_write(canvas, x, y, width, height, pixels);
        }
        double canvas_text_width(uint_ptr canvas, const std::string& text) override { return m_real->canvas_text_width(canvas, text); }
        bool canvas_query(uint_ptr canvas, canvas_query_code query, const canvas_call& call, std::vector<double>& out) override
        {
            return m_real->canvas_query(canvas, query, call, out);
        }

      private:
        document_container* m_real;
        display_list&       m_list;
    };

    std::shared_ptr<display_list> document::record_overlay_box(pixel_t x, pixel_t y, const position* clip, const render_item* box)
    {
        auto list = std::make_shared<display_list>();
        if(!m_container) return list;
        display_list_recorder recorder(m_container, *list);
        document_container* real = m_container;
        m_container = &recorder;
        struct restore
        {
            document*           doc;
            document_container* real;
            ~restore() { doc->m_container = real; }
        } back{this, real};
        draw_overlay_box((uint_ptr) &recorder, x, y, clip, box);
        return list;
    }

    std::shared_ptr<display_list> document::record(pixel_t x, pixel_t y, const position* clip)
    {
        auto list = std::make_shared<display_list>();
        if(!m_container) return list;
        static thread_local size_t last_size = 64;
        display_list_recorder recorder(m_container, *list);
        recorder.reserve(std::min<size_t>(last_size, 4096));
        document_container* real = m_container;
        m_container = &recorder;
        struct restore
        {
            document*           doc;
            document_container* real;
            ~restore() { doc->m_container = real; }
        } back{this, real};
        draw((uint_ptr) &recorder, x, y, clip);
        last_size = std::max<size_t>(64, list->size() + list->size() / 4);
        return list;
    }

    void display_list::replay(document_container* c, uint_ptr hdc) const
    {
        // (outer context, content context) of each open filter
        std::vector<std::pair<uint_ptr, uint_ptr>> filters;
        uint_ptr cur  = hdc;
        int      skip = 0;
        // open animated layers: true if the container records them, false for a plain layer
        std::vector<bool> layers;
        int               skip_layer = 0;
        for(const auto& cmd : m_commands)
        {
            if(skip_layer)
            {
                if(std::holds_alternative<cached_layer_cmd>(cmd)) skip_layer++;
                else if(std::holds_alternative<end_cached_layer_cmd>(cmd)) skip_layer--;
                continue;
            }
            if(skip)
            {
                if(std::holds_alternative<push_filter_cmd>(cmd)) skip++;
                else if(std::holds_alternative<pop_filter_cmd>(cmd) && --skip == 0)
                {
                    auto f = filters.back();
                    filters.pop_back();
                    c->pop_filter(f.first, f.second);
                    cur = f.first;
                }
                continue;
            }
            switch(cmd.index())
            {
            case cmd_index<text_cmd>:
            {
                const auto& t = std::get<text_cmd>(cmd);
                if(t.stroke > 0_px) c->draw_text_stroke(cur, t.text.c_str(), t.font, t.color, t.stroke, t.pos);
                else c->draw_text(cur, t.text.c_str(), t.font, t.color, t.pos);
                break;
            }
            case cmd_index<marker_cmd>:
            {
                list_marker m = std::get<marker_cmd>(cmd).marker;
                m.baseurl     = std::get<marker_cmd>(cmd).baseurl.c_str();
                c->draw_list_marker(cur, m);
                break;
            }
            case cmd_index<image_cmd>:
            {
                const auto& i = std::get<image_cmd>(cmd);
                c->draw_image(cur, i.layer, i.url, i.base_url);
                break;
            }
            case cmd_index<svg_cmd>:
            {
                const auto& i = std::get<svg_cmd>(cmd);
                c->draw_svg(cur, i.picture, i.layer);
                break;
            }
            case cmd_index<slice_cmd>:
            {
                const auto& s = std::get<slice_cmd>(cmd);
                c->draw_image_slice(cur, s.url, s.base_url, s.src, s.dst, s.clip, s.image_rendering);
                break;
            }
            case cmd_index<solid_cmd>:
            {
                const auto& s = std::get<solid_cmd>(cmd);
                c->draw_solid_fill(cur, s.layer, s.color);
                break;
            }
            case cmd_index<linear_cmd>:
            {
                const auto& g = std::get<linear_cmd>(cmd);
                c->draw_linear_gradient(cur, g.layer, g.gradient);
                break;
            }
            case cmd_index<radial_cmd>:
            {
                const auto& g = std::get<radial_cmd>(cmd);
                c->draw_radial_gradient(cur, g.layer, g.gradient);
                break;
            }
            case cmd_index<conic_cmd>:
            {
                const auto& g = std::get<conic_cmd>(cmd);
                c->draw_conic_gradient(cur, g.layer, g.gradient);
                break;
            }
            case cmd_index<borders_cmd>:
            {
                const auto& b = std::get<borders_cmd>(cmd);
                c->draw_borders(cur, b.borders, b.pos, b.root);
                break;
            }
            case cmd_index<shadow_cmd>:
            {
                const auto& s = std::get<shadow_cmd>(cmd);
                c->draw_box_shadow(cur, s.shadow, s.box, s.radius);
                break;
            }
            case cmd_index<clip_cmd>:
            {
                const auto& cl = std::get<clip_cmd>(cmd);
                c->set_clip(cl.pos, cl.radius);
                break;
            }
            case cmd_index<clip_shape_cmd>: c->set_clip_shape(std::get<clip_shape_cmd>(cmd).shape); break;
            case cmd_index<del_clip_cmd>: c->del_clip(); break;
            case cmd_index<push_layer_cmd>:
            {
                const auto& l = std::get<push_layer_cmd>(cmd);
                c->push_layer(cur, l.opacity, l.has_transform ? &l.transform : nullptr, l.masked,
                              l.has_bounds ? &l.bounds : nullptr, l.blend_mode);
                break;
            }
            case cmd_index<begin_mask_cmd>: c->begin_mask(cur); break;
            case cmd_index<mask_composite_cmd>: c->set_mask_composite(cur, std::get<mask_composite_cmd>(cmd).op); break;
            case cmd_index<pop_layer_cmd>: c->pop_layer(cur); break;
            case cmd_index<push_filter_cmd>:
            {
                const auto& f = std::get<push_filter_cmd>(cmd);
                filter_draw draw = filter_draw_all;
                uint_ptr    fhdc = c->push_filter(cur, f.filter, f.bounds, f.key, f.version, draw);
                filters.emplace_back(cur, fhdc);
                cur = fhdc;
                if(draw == filter_draw_none) skip = 1;
                break;
            }
            case cmd_index<pop_filter_cmd>:
            {
                if(filters.empty()) break;
                auto f = filters.back();
                filters.pop_back();
                c->pop_filter(f.first, f.second);
                cur = f.first;
                break;
            }
            case cmd_index<backdrop_cmd>:
            {
                const auto& b = std::get<backdrop_cmd>(cmd);
                c->draw_backdrop_filter(cur, b.filter, b.layer);
                break;
            }
            case cmd_index<cached_layer_cmd>:
            {
                const auto& l = std::get<cached_layer_cmd>(cmd);
                layer_cache cache = l.opacity <= 0 ? layer_cache_drawn
                                                   : c->begin_cached_layer(cur, l.key, l.version, l.bounds, l.opacity,
                                                                           l.has_transform ? &l.transform : nullptr);
                if(cache == layer_cache_drawn)
                {
                    skip_layer = 1;
                } else if(cache == layer_cache_record)
                {
                    layers.push_back(true);
                } else
                {
                    position bounds = l.bounds;
                    if(l.has_transform)
                    {
                        const auto& m  = l.transform;
                        float       xs[4] = {(float) bounds.left(), (float) bounds.right(), (float) bounds.left(), (float) bounds.right()};
                        float       ys[4] = {(float) bounds.top(), (float) bounds.top(), (float) bounds.bottom(), (float) bounds.bottom()};
                        float       x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                        for(int i = 0; i < 4; i++)
                        {
                            float tx = (float) (m.a * xs[i] + m.c * ys[i] + m.e);
                            float ty = (float) (m.b * xs[i] + m.d * ys[i] + m.f);
                            if(i == 0 || tx < x0) x0 = tx;
                            if(i == 0 || ty < y0) y0 = ty;
                            if(i == 0 || tx > x1) x1 = tx;
                            if(i == 0 || ty > y1) y1 = ty;
                        }
                        bounds = position(pixel_t(x0 - 1), pixel_t(y0 - 1), pixel_t(x1 - x0 + 2), pixel_t(y1 - y0 + 2));
                    }
                    c->push_layer(cur, l.opacity, l.has_transform ? &l.transform : nullptr, false, &bounds,
                                  mix_blend_mode_normal);
                    layers.push_back(false);
                }
                break;
            }
            case cmd_index<end_cached_layer_cmd>:
            {
                if(layers.empty()) break;
                bool recorded = layers.back();
                layers.pop_back();
                if(recorded) c->end_cached_layer(cur);
                else c->pop_layer(cur);
                break;
            }
            case cmd_index<canvas_cmd>:
            {
                const auto& cv = std::get<canvas_cmd>(cmd);
                c->draw_canvas(cur, cv.canvas, cv.pos);
                break;
            }
            case cmd_index<media_cmd>:
            {
                const auto& m = std::get<media_cmd>(cmd);
                c->draw_media(cur, m.player, m.pos);
                break;
            }
            }
        }
        while(!layers.empty())
        {
            if(layers.back()) c->end_cached_layer(cur);
            else c->pop_layer(cur);
            layers.pop_back();
        }
        while(!filters.empty())
        {
            c->pop_filter(filters.back().first, filters.back().second);
            filters.pop_back();
        }
    }
} // namespace yurba::html
