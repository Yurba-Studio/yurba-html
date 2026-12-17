// display_list::write and display_list::read: a list as bytes, for drawing in another process (a GPU
// process). The reader checks everything: the bytes may come from a process a page has taken over.
#include "html.h"
#include "display_list.h"
#include <cmath>
#include <cstring>
#include <type_traits>

namespace yurba::html
{
    namespace
    {
        // bumped when the layout below changes
        const uint32_t wire_version = 1;

        class out_bytes
        {
          public:
            explicit out_bytes(std::string& s) : m_s(s) {}
            template <class T> void pod(T v)
            {
                static_assert(std::is_trivially_copyable_v<T>);
                m_s.append((const char*) &v, sizeof(T));
            }
            void u8(uint8_t v) { pod(v); }
            void u32(uint32_t v) { pod(v); }
            void u64(uint64_t v) { pod(v); }
            void i32(int32_t v) { pod(v); }
            void f32(float v) { pod(v); }
            void f64(double v) { pod(v); }
            void px(pixel_t v) { f32(v.value()); }
            void str(const std::string& v)
            {
                u32((uint32_t) v.size());
                m_s.append(v);
            }

          private:
            std::string& m_s;
        };

        class in_bytes
        {
          public:
            in_bytes(const char* p, size_t n) : m_p(p), m_left(n) {}
            template <class T> T pod()
            {
                T v{};
                if(sizeof(T) > m_left)
                {
                    m_ok   = false;
                    m_left = 0;
                    return v;
                }
                memcpy(&v, m_p, sizeof(T));
                m_p += sizeof(T);
                m_left -= sizeof(T);
                return v;
            }
            uint8_t  u8() { return pod<uint8_t>(); }
            bool     boolean() { return u8() != 0; }
            uint32_t u32() { return pod<uint32_t>(); }
            uint64_t u64() { return pod<uint64_t>(); }
            int32_t  i32() { return pod<int32_t>(); }
            float    f32() { return pod<float>(); }
            double   f64() { return pod<double>(); }
            pixel_t  px() { return pixel_t(f32()); }
            std::string str()
            {
                uint32_t n = u32();
                if(n > m_left)
                {
                    m_ok   = false;
                    m_left = 0;
                    return {};
                }
                std::string s(m_p, n);
                m_p += n;
                m_left -= n;
                return s;
            }
            // a count of items that take at least min_bytes each: never more than the bytes left could hold
            uint32_t count(size_t min_bytes)
            {
                uint32_t n = u32();
                if(min_bytes && n > m_left / min_bytes)
                {
                    m_ok   = false;
                    m_left = 0;
                    return 0;
                }
                return n;
            }
            // an enum value in [0, last]
            template <class E> E en(int last)
            {
                int32_t v = i32();
                if(v < 0 || v > last) m_ok = false;
                return (E) (m_ok ? v : 0);
            }
            void fail() { m_ok = false; }
            bool ok() const { return m_ok; }
            bool at_end() const { return m_left == 0; }

          private:
            const char* m_p;
            size_t      m_left;
            bool        m_ok = true;
        };

        // --- values

        void put(out_bytes& o, const web_color& c)
        {
            o.u8(c.red);
            o.u8(c.green);
            o.u8(c.blue);
            o.u8(c.alpha);
            o.u8(c.is_current_color);
            o.u8(c.has_dark);
            o.u8(c.dark_red);
            o.u8(c.dark_green);
            o.u8(c.dark_blue);
            o.u8(c.dark_alpha);
        }
        void get(in_bytes& in, web_color& c)
        {
            c.red              = in.u8();
            c.green            = in.u8();
            c.blue             = in.u8();
            c.alpha            = in.u8();
            c.is_current_color = in.boolean();
            c.has_dark         = in.boolean();
            c.dark_red         = in.u8();
            c.dark_green       = in.u8();
            c.dark_blue        = in.u8();
            c.dark_alpha       = in.u8();
        }

        void put(out_bytes& o, const position& p)
        {
            o.px(p.x);
            o.px(p.y);
            o.px(p.width);
            o.px(p.height);
        }
        void get(in_bytes& in, position& p)
        {
            p.x      = in.px();
            p.y      = in.px();
            p.width  = in.px();
            p.height = in.px();
        }

        void put(out_bytes& o, const pointF& p)
        {
            o.f32(p.x);
            o.f32(p.y);
        }
        void get(in_bytes& in, pointF& p)
        {
            p.x = in.f32();
            p.y = in.f32();
        }

        void put(out_bytes& o, const border_radiuses& r)
        {
            o.px(r.top_left_x);
            o.px(r.top_left_y);
            o.px(r.top_right_x);
            o.px(r.top_right_y);
            o.px(r.bottom_right_x);
            o.px(r.bottom_right_y);
            o.px(r.bottom_left_x);
            o.px(r.bottom_left_y);
        }
        void get(in_bytes& in, border_radiuses& r)
        {
            r.top_left_x     = in.px();
            r.top_left_y     = in.px();
            r.top_right_x    = in.px();
            r.top_right_y    = in.px();
            r.bottom_right_x = in.px();
            r.bottom_right_y = in.px();
            r.bottom_left_x  = in.px();
            r.bottom_left_y  = in.px();
        }

        void put(out_bytes& o, const transform_matrix& m)
        {
            o.f64(m.a);
            o.f64(m.b);
            o.f64(m.c);
            o.f64(m.d);
            o.f64(m.e);
            o.f64(m.f);
        }
        void get(in_bytes& in, transform_matrix& m)
        {
            m.a = in.f64();
            m.b = in.f64();
            m.c = in.f64();
            m.d = in.f64();
            m.e = in.f64();
            m.f = in.f64();
        }

        void put(out_bytes& o, const border& b)
        {
            o.px(b.width);
            o.i32(b.style);
            put(o, b.color);
        }
        void get(in_bytes& in, border& b)
        {
            b.width = in.px();
            b.style = in.en<border_style>(border_style_outset);
            get(in, b.color);
        }

        void put(out_bytes& o, const borders& b)
        {
            put(o, b.left);
            put(o, b.top);
            put(o, b.right);
            put(o, b.bottom);
            put(o, b.radius);
        }
        void get(in_bytes& in, borders& b)
        {
            get(in, b.left);
            get(in, b.top);
            get(in, b.right);
            get(in, b.bottom);
            get(in, b.radius);
        }

        void put(out_bytes& o, const background_layer& l)
        {
            put(o, l.border_box);
            put(o, l.border_radius);
            put(o, l.clip_box);
            put(o, l.origin_box);
            o.i32(l.attachment);
            o.i32(l.image_rendering);
            o.i32(l.repeat);
            o.u8(l.is_root);
            o.u8(l.clip_text);
        }
        void get(in_bytes& in, background_layer& l)
        {
            get(in, l.border_box);
            get(in, l.border_radius);
            get(in, l.clip_box);
            get(in, l.origin_box);
            l.attachment      = in.en<background_attachment>(background_attachment_local);
            l.image_rendering = in.i32();
            l.repeat          = in.en<background_repeat>(background_repeat_no_repeat);
            l.is_root         = in.boolean();
            l.clip_text       = in.boolean();
        }

        void put(out_bytes& o, const background_layer::gradient_base& g)
        {
            o.u32((uint32_t) g.color_points.size());
            for(const auto& p : g.color_points)
            {
                o.f32(p.offset);
                put(o, p.color);
                o.u8(p.hint.has_value());
                o.f32(p.hint.value_or(0));
            }
            o.i32(g.color_space);
            o.i32(g.hue_interpolation);
        }
        void get(in_bytes& in, background_layer::gradient_base& g)
        {
            uint32_t n = in.count(19);
            g.color_points.resize(n);
            for(auto& p : g.color_points)
            {
                p.offset = in.f32();
                get(in, p.color);
                bool  has  = in.boolean();
                float hint = in.f32();
                if(has) p.hint = hint;
            }
            g.color_space       = in.en<color_space_t>(color_space_oklch);
            g.hue_interpolation = in.en<hue_interpolation_t>(hue_interpolation_decreasing);
        }

        // filter lengths are converted to px before drawing; a calc() left in one can't be sent
        bool put(out_bytes& o, const css_length& l)
        {
            if(l.units() == css_units_calc || l.calc()) return false;
            o.u8(l.is_predefined());
            if(l.is_predefined()) o.i32(l.predef());
            else
            {
                o.f32(l.val());
                o.i32(l.units());
            }
            return true;
        }
        void get(in_bytes& in, css_length& l)
        {
            if(in.boolean())
            {
                l.predef(in.i32());
                return;
            }
            float v = in.f32();
            l.set_value(v, in.en<css_units>(css_units_calc - 1));
        }

        bool put(out_bytes& o, const css_filter& f)
        {
            o.u32((uint32_t) f.size());
            for(const auto& fn : f)
            {
                o.i32(fn.kind);
                o.f32(fn.amount);
                if(!put(o, fn.x) || !put(o, fn.y) || !put(o, fn.blur)) return false;
                put(o, fn.color);
            }
            return true;
        }
        void get(in_bytes& in, css_filter& f)
        {
            uint32_t n = in.count(23);
            f.resize(n);
            for(auto& fn : f)
            {
                fn.kind   = in.en<css_filter_function::kind_t>(css_filter_function::k_drop_shadow);
                fn.amount = in.f32();
                get(in, fn.x);
                get(in, fn.y);
                get(in, fn.blur);
                get(in, fn.color);
            }
        }

        void put(out_bytes& o, const clip_shape& c)
        {
            o.i32(c.kind);
            put(o, c.rect);
            put(o, c.radius);
            o.f32(c.cx);
            o.f32(c.cy);
            o.f32(c.rx);
            o.f32(c.ry);
            o.u32((uint32_t) c.points.size());
            for(float v : c.points) o.f32(v);
            o.str(c.path);
            o.f32(c.x);
            o.f32(c.y);
            o.u8(c.evenodd);
        }
        void get(in_bytes& in, clip_shape& c)
        {
            c.kind = in.en<int>(clip_shape::k_path);
            get(in, c.rect);
            get(in, c.radius);
            c.cx = in.f32();
            c.cy = in.f32();
            c.rx = in.f32();
            c.ry = in.f32();
            uint32_t n = in.count(4);
            c.points.resize(n);
            for(float& v : c.points) v = in.f32();
            c.path    = in.str();
            c.x       = in.f32();
            c.y       = in.f32();
            c.evenodd = in.boolean();
        }

        template <class T, class V> struct index_of;
        template <class T, class... Ts> struct index_of<T, std::variant<Ts...>>
        {
            static constexpr uint8_t value = [] {
                constexpr bool same[] = {std::is_same_v<T, Ts>...};
                for(uint8_t i = 0; i < sizeof...(Ts); i++)
                {
                    if(same[i]) return i;
                }
                return (uint8_t) sizeof...(Ts);
            }();
        };
        template <class T> constexpr uint8_t tag = index_of<T, display_list::command>::value;
    } // namespace

    bool display_list::write(std::string& out, wire_writer& writer, bool partial) const
    {
        if(!m_replayable && !partial) return false;
        const size_t count = written_size();
        std::string  buf;
        buf.reserve(count * 48 + 16);
        out_bytes o(buf);
        o.u32(wire_version);
        o.u32((uint32_t) count);
        if(!write_commands(buf, writer)) return false;
        out = std::move(buf);
        return true;
    }

    // frames are written in line, each between a clip to its box and the end of it
    size_t display_list::written_size() const
    {
        size_t n = m_commands.size();
        for(const auto& cmd : m_commands)
        {
            if(const auto* f = std::get_if<frame_cmd>(&cmd)) n += 1 + f->list->written_size();
        }
        return n;
    }

    bool display_list::write_commands(std::string& buf, wire_writer& writer) const
    {
        out_bytes o(buf);
        for(const auto& cmd : m_commands)
        {
            bool ok = std::visit(
                [&](const auto& c) -> bool {
                    using T = std::decay_t<decltype(c)>;
                    if constexpr(std::is_same_v<T, frame_cmd>)
                    {
                        o.u8(tag<clip_cmd>);
                        put(o, c.box);
                        put(o, border_radiuses());
                        writer.enter_frame(c.frame);
                        const bool ok = c.list->write_commands(buf, writer);
                        writer.leave_frame();
                        o.u8(tag<del_clip_cmd>);
                        return ok;
                    }
                    if constexpr(std::is_same_v<T, canvas_cmd>)
                    {
                        // id 0: the reader leaves it out
                        o.u8(tag<T>);
                        o.u64(writer.canvas_id(c.canvas));
                        put(o, c.pos);
                        return true;
                    }
                    if constexpr(std::is_same_v<T, media_cmd>)
                    {
                        o.u8(tag<T>);
                        o.u64(writer.media_id(c.player, c.pos));
                        put(o, c.pos);
                        return true;
                    }
                    if constexpr(std::is_same_v<T, svg_cmd>)
                    {
                        uint64_t id = writer.svg(c.picture, c.layer);
                        if(!id) return false;
                        o.u8(tag<T>);
                        put(o, c.layer);
                        o.u64(id);
                        return true;
                    }
                    o.u8(tag<T>);
                    if constexpr(std::is_same_v<T, text_cmd>)
                    {
                        std::string glyphs;
                        const bool  as_glyphs = c.font && writer.text(c.font, c.text, glyphs);
                        o.str(as_glyphs ? std::string() : c.text);
                        o.u64(as_glyphs || !c.font ? 0 : writer.font_id(c.font));
                        o.str(glyphs);
                        put(o, c.color);
                        put(o, c.pos);
                        o.px(c.stroke);
                    }
                    else if constexpr(std::is_same_v<T, marker_cmd>)
                    {
                        std::string image = c.marker.image, base = c.baseurl;
                        if(!image.empty()) writer.image(image, base, 0, 0, false); // drawn at the image's own size
                        o.str(image);
                        o.str(base);
                        o.i32(c.marker.marker_type);
                        put(o, c.marker.color);
                        put(o, c.marker.pos);
                        o.i32(c.marker.index);
                        // markers are drawn without their font (counters come as text commands)
                    }
                    else if constexpr(std::is_same_v<T, image_cmd>)
                    {
                        std::string url = c.url, base = c.base_url;
                        writer.image(url, base, (double) c.layer.origin_box.width, (double) c.layer.origin_box.height,
                                     c.layer.repeat != background_repeat_no_repeat);
                        put(o, c.layer);
                        o.str(url);
                        o.str(base);
                    }
                    else if constexpr(std::is_same_v<T, slice_cmd>)
                    {
                        std::string url = c.url, base = c.base_url;
                        position    part = c.src;
                        writer.slice(url, base, part, c.dst);
                        o.str(url);
                        o.str(base);
                        put(o, part);
                        put(o, c.dst);
                        put(o, c.clip);
                        o.i32(c.image_rendering);
                    }
                    else if constexpr(std::is_same_v<T, solid_cmd>)
                    {
                        put(o, c.layer);
                        put(o, c.color);
                    }
                    else if constexpr(std::is_same_v<T, linear_cmd>)
                    {
                        put(o, c.layer);
                        put(o, c.gradient);
                        put(o, c.gradient.start);
                        put(o, c.gradient.end);
                    }
                    else if constexpr(std::is_same_v<T, radial_cmd>)
                    {
                        put(o, c.layer);
                        put(o, c.gradient);
                        put(o, c.gradient.position);
                        put(o, c.gradient.radius);
                    }
                    else if constexpr(std::is_same_v<T, conic_cmd>)
                    {
                        put(o, c.layer);
                        put(o, c.gradient);
                        put(o, c.gradient.position);
                        o.f32(c.gradient.angle);
                        o.f32(c.gradient.radius);
                    }
                    else if constexpr(std::is_same_v<T, borders_cmd>)
                    {
                        put(o, c.borders);
                        put(o, c.pos);
                        o.u8(c.root);
                    }
                    else if constexpr(std::is_same_v<T, shadow_cmd>)
                    {
                        o.px(c.shadow.x);
                        o.px(c.shadow.y);
                        o.px(c.shadow.blur);
                        o.px(c.shadow.spread);
                        put(o, c.shadow.color);
                        o.u8(c.shadow.inset);
                        put(o, c.box);
                        put(o, c.radius);
                    }
                    else if constexpr(std::is_same_v<T, clip_cmd>)
                    {
                        put(o, c.pos);
                        put(o, c.radius);
                    }
                    else if constexpr(std::is_same_v<T, clip_shape_cmd>)
                    {
                        put(o, c.shape);
                    }
                    else if constexpr(std::is_same_v<T, push_layer_cmd>)
                    {
                        o.f32(c.opacity);
                        o.u8(c.has_transform);
                        put(o, c.transform);
                        o.u8(c.masked);
                        o.u8(c.has_bounds);
                        put(o, c.bounds);
                        o.i32(c.blend_mode);
                    }
                    else if constexpr(std::is_same_v<T, mask_composite_cmd>)
                    {
                        o.i32(c.op);
                    }
                    else if constexpr(std::is_same_v<T, push_filter_cmd>)
                    {
                        if(!put(o, c.filter)) return false;
                        put(o, c.bounds);
                        o.u64((uint64_t) (uintptr_t) c.key);
                        o.u64(c.version);
                    }
                    else if constexpr(std::is_same_v<T, backdrop_cmd>)
                    {
                        if(!put(o, c.filter)) return false;
                        put(o, c.layer);
                    }
                    else if constexpr(std::is_same_v<T, cached_layer_cmd>)
                    {
                        o.u64((uint64_t) (uintptr_t) c.key);
                        o.u64(c.version);
                        put(o, c.bounds);
                        o.f32(c.opacity);
                        o.u8(c.has_transform);
                        put(o, c.transform);
                    }
                    // del_clip, begin_mask, pop_layer, pop_filter, end_cached_layer: the tag alone
                    return true;
                },
                cmd);
            if(!ok) return false;
        }
        return true;
    }

    bool display_list::read(const char* data, size_t size, display_list& out, wire_reader& reader)
    {
        in_bytes in(data, size);
        if(in.u32() != wire_version) return false;
        // every command takes at least its tag
        uint32_t n = in.count(1);
        if(!in.ok()) return false;
        display_list list;
        list.m_commands.reserve(n);
        // the replaying container trusts the nesting: a pop without its push is refused here
        int layers = 0, filters = 0, cached = 0, clips = 0;
        // bounded: a tile's list holds a few thousand commands; 64 levels of nesting is far past any real page
        const int max_depth = 256;
        auto font_of = [&](uint64_t id) -> uint_ptr {
            if(!id) return 0;
            uint_ptr f = reader.font_handle(id);
            if(!f) in.fail();
            return f;
        };
        for(uint32_t i = 0; i < n && in.ok(); i++)
        {
            uint8_t t = in.u8();
            switch(t)
            {
                case tag<text_cmd>:
                {
                    text_cmd c;
                    c.text             = in.str();
                    c.font             = font_of(in.u64());
                    std::string glyphs = in.str();
                    if(!glyphs.empty() && in.ok())
                    {
                        std::shared_ptr<void> keep;
                        c.font = reader.text(glyphs, keep);
                        if(!c.font) in.fail();
                        if(keep) list.m_keep.push_back(std::move(keep));
                    }
                    get(in, c.color);
                    get(in, c.pos);
                    c.stroke = in.px();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<marker_cmd>:
                {
                    marker_cmd c;
                    c.marker.image       = in.str();
                    c.baseurl            = in.str();
                    c.marker.baseurl     = nullptr;
                    c.marker.marker_type = in.en<list_style_type>(list_style_type_string);
                    get(in, c.marker.color);
                    get(in, c.marker.pos);
                    c.marker.index = in.i32();
                    c.marker.font  = 0;
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<image_cmd>:
                {
                    image_cmd c;
                    get(in, c.layer);
                    c.url      = in.str();
                    c.base_url = in.str();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<svg_cmd>:
                {
                    background_layer layer;
                    get(in, layer);
                    uint64_t                     id = in.u64();
                    std::shared_ptr<svg_picture> picture;
                    std::string                  url;
                    if(!in.ok() || !reader.svg(id, picture, url))
                    {
                        in.fail();
                        break;
                    }
                    if(picture) list.m_commands.emplace_back(svg_cmd{layer, std::move(picture)});
                    else list.m_commands.emplace_back(image_cmd{layer, std::move(url), {}});
                    break;
                }
                case tag<slice_cmd>:
                {
                    slice_cmd c;
                    c.url      = in.str();
                    c.base_url = in.str();
                    get(in, c.src);
                    get(in, c.dst);
                    get(in, c.clip);
                    c.image_rendering = in.i32();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<solid_cmd>:
                {
                    solid_cmd c;
                    get(in, c.layer);
                    get(in, c.color);
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<linear_cmd>:
                {
                    linear_cmd c;
                    get(in, c.layer);
                    get(in, c.gradient);
                    get(in, c.gradient.start);
                    get(in, c.gradient.end);
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<radial_cmd>:
                {
                    radial_cmd c;
                    get(in, c.layer);
                    get(in, c.gradient);
                    get(in, c.gradient.position);
                    get(in, c.gradient.radius);
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<conic_cmd>:
                {
                    conic_cmd c;
                    get(in, c.layer);
                    get(in, c.gradient);
                    get(in, c.gradient.position);
                    c.gradient.angle  = in.f32();
                    c.gradient.radius = in.f32();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<borders_cmd>:
                {
                    borders_cmd c;
                    get(in, c.borders);
                    get(in, c.pos);
                    c.root = in.boolean();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<shadow_cmd>:
                {
                    shadow_cmd c;
                    c.shadow.x      = in.px();
                    c.shadow.y      = in.px();
                    c.shadow.blur   = in.px();
                    c.shadow.spread = in.px();
                    get(in, c.shadow.color);
                    c.shadow.inset = in.boolean();
                    get(in, c.box);
                    get(in, c.radius);
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<clip_cmd>:
                {
                    clip_cmd c;
                    get(in, c.pos);
                    get(in, c.radius);
                    if(++clips > max_depth) in.fail();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<clip_shape_cmd>:
                {
                    clip_shape_cmd c;
                    get(in, c.shape);
                    if(++clips > max_depth) in.fail();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<del_clip_cmd>:
                    if(--clips < 0) in.fail();
                    list.m_commands.emplace_back(del_clip_cmd{});
                    break;
                case tag<push_layer_cmd>:
                {
                    push_layer_cmd c;
                    c.opacity       = in.f32();
                    c.has_transform = in.boolean();
                    get(in, c.transform);
                    c.masked     = in.boolean();
                    c.has_bounds = in.boolean();
                    get(in, c.bounds);
                    c.blend_mode = in.i32();
                    if(++layers > max_depth) in.fail();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<begin_mask_cmd>:
                    if(layers <= 0) in.fail();
                    list.m_commands.emplace_back(begin_mask_cmd{});
                    break;
                case tag<mask_composite_cmd>:
                    if(layers <= 0) in.fail();
                    list.m_commands.emplace_back(mask_composite_cmd{in.i32()});
                    break;
                case tag<pop_layer_cmd>:
                    if(--layers < 0) in.fail();
                    list.m_commands.emplace_back(pop_layer_cmd{});
                    break;
                case tag<push_filter_cmd>:
                {
                    push_filter_cmd c;
                    get(in, c.filter);
                    get(in, c.bounds);
                    c.key     = (const void*) (uintptr_t) in.u64();
                    c.version = in.u64();
                    if(++filters > max_depth) in.fail();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<pop_filter_cmd>:
                    if(--filters < 0) in.fail();
                    list.m_commands.emplace_back(pop_filter_cmd{});
                    break;
                case tag<backdrop_cmd>:
                {
                    backdrop_cmd c;
                    get(in, c.filter);
                    get(in, c.layer);
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<cached_layer_cmd>:
                {
                    cached_layer_cmd c;
                    c.key     = (const void*) (uintptr_t) in.u64();
                    c.version = in.u64();
                    get(in, c.bounds);
                    c.opacity       = in.f32();
                    c.has_transform = in.boolean();
                    get(in, c.transform);
                    if(++cached > max_depth) in.fail();
                    list.m_commands.emplace_back(std::move(c));
                    break;
                }
                case tag<end_cached_layer_cmd>:
                    if(--cached < 0) in.fail();
                    list.m_commands.emplace_back(end_cached_layer_cmd{});
                    break;
                case tag<canvas_cmd>:
                {
                    canvas_cmd c;
                    const uint64_t id = in.u64();
                    get(in, c.pos);
                    c.canvas = id ? reader.canvas_handle(id) : 0;
                    if(c.canvas) list.m_commands.emplace_back(c);
                    break;
                }
                case tag<media_cmd>:
                {
                    media_cmd c;
                    const uint64_t id = in.u64();
                    get(in, c.pos);
                    std::shared_ptr<void> keep;
                    c.player = id ? reader.media(id, keep) : nullptr;
                    if(!c.player) break;
                    list.m_keep.push_back(std::move(keep));
                    list.m_commands.emplace_back(c);
                    break;
                }
                default:
                    in.fail();
                    break;
            }
        }
        if(!in.ok() || !in.at_end()) return false;
        out = std::move(list);
        return true;
    }
} // namespace yurba::html
