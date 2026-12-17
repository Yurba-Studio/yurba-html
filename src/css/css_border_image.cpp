#include "html.h"
#include "css_border_image.h"
#include "background.h"
#include "document_container.h"
#include "style.h"
#include <algorithm>
#include <cmath>

namespace yurba::html
{
    bool parse_bg_image(const css_token& token, image& bg_image, document_container* container);

    css_border_image::css_border_image()
    {
        for(int i = 0; i < 4; i++)
        {
            slice[i]  = css_length(100, css_units_percentage);
            width[i]  = css_length(1, css_units_none);
            outset[i] = css_length(0, css_units_none);
        }
    }

    namespace
    {
        bool expand4(const std::vector<css_length>& v, css_length out[4])
        {
            if(v.empty() || v.size() > 4) return false;
            out[0] = v[0];
            out[1] = v.size() > 1 ? v[1] : out[0];
            out[2] = v.size() > 2 ? v[2] : out[0];
            out[3] = v.size() > 3 ? v[3] : out[1];
            return true;
        }

        int repeat_keyword(const css_token& tok)
        {
            if(tok.type != IDENT) return -1;
            std::string s = lowcase(tok.name());
            if(s == "stretch") return css_border_image::r_stretch;
            if(s == "repeat") return css_border_image::r_repeat;
            if(s == "round") return css_border_image::r_round;
            if(s == "space") return css_border_image::r_space;
            return -1;
        }

        bool is_slash(const css_token& tok) { return tok.type != IDENT && tok.type != STRING && tok.ch == '/'; }
    } // namespace

    bool parse_border_image_source(const css_token_vector& tokens, image& out, document_container* container)
    {
        if(tokens.size() != 1) return false;
        out = image();
        return parse_bg_image(tokens[0], out, container);
    }

    bool parse_border_image_slice(const css_token_vector& tokens, css_length out[4], bool& fill)
    {
        std::vector<css_length> v;
        fill = false;
        for(size_t i = 0; i < tokens.size(); i++)
        {
            const auto& t = tokens[i];
            if(t.type == IDENT && lowcase(t.name()) == "fill")
            {
                // fill appears once, before or after the numbers
                if(fill || (i != 0 && i != tokens.size() - 1)) return false;
                fill = true;
                continue;
            }
            css_length l;
            if(!l.from_token(t, f_number | f_percentage | f_positive)) return false;
            v.push_back(l);
        }
        return expand4(v, out);
    }

    bool parse_border_image_width(const css_token_vector& tokens, css_length out[4])
    {
        std::vector<css_length> v;
        for(const auto& t : tokens)
        {
            css_length l;
            static constexpr auto auto_kw = split_css_values<1>("auto");
            if(!l.from_token(t, f_length_percentage | f_number | f_positive, auto_kw)) return false;
            v.push_back(l);
        }
        return expand4(v, out);
    }

    bool parse_border_image_outset(const css_token_vector& tokens, css_length out[4])
    {
        std::vector<css_length> v;
        for(const auto& t : tokens)
        {
            css_length l;
            if(!l.from_token(t, f_length | f_number | f_positive)) return false;
            v.push_back(l);
        }
        return expand4(v, out);
    }

    bool parse_border_image_repeat(const css_token_vector& tokens, int out[2])
    {
        if(tokens.empty() || tokens.size() > 2) return false;
        int a = repeat_keyword(tokens[0]);
        int b = tokens.size() > 1 ? repeat_keyword(tokens[1]) : a;
        if(a < 0 || b < 0) return false;
        out[0] = a;
        out[1] = b;
        return true;
    }

    bool split_border_image(const css_token_vector& tokens, css_token_vector parts[5], document_container* container)
    {
        for(int i = 0; i < 5; i++) parts[i].clear();
        bool   has_source = false, has_slice = false, has_repeat = false;
        size_t i          = 0;
        auto   slice_token = [](const css_token& t) {
            return t.type == NUMBER || t.type == PERCENTAGE || (t.type == IDENT && lowcase(t.name()) == "fill") ||
                   (t.type == CV_FUNCTION && calc_expr::is_math_function(t.name()));
        };
        while(i < tokens.size())
        {
            const auto& t = tokens[i];
            if(!has_repeat && repeat_keyword(t) >= 0)
            {
                has_repeat = true;
                parts[4].push_back(t);
                if(i + 1 < tokens.size() && repeat_keyword(tokens[i + 1]) >= 0) parts[4].push_back(tokens[++i]);
                i++;
                continue;
            }
            if(!has_slice && slice_token(t))
            {
                has_slice = true;
                while(i < tokens.size() && slice_token(tokens[i])) parts[1].push_back(tokens[i++]);
                if(i < tokens.size() && is_slash(tokens[i]))
                {
                    i++;
                    while(i < tokens.size() && !is_slash(tokens[i]) && repeat_keyword(tokens[i]) < 0 &&
                          (tokens[i].type != IDENT || lowcase(tokens[i].name()) == "auto") &&
                          tokens[i].type != URL && !(tokens[i].type == CV_FUNCTION && !calc_expr::is_math_function(tokens[i].name())))
                    {
                        parts[2].push_back(tokens[i++]);
                    }
                    if(i < tokens.size() && is_slash(tokens[i]))
                    {
                        i++;
                        while(i < tokens.size() && (tokens[i].type == NUMBER || tokens[i].type == DIMENSION ||
                                                    (tokens[i].type == CV_FUNCTION && calc_expr::is_math_function(tokens[i].name()))))
                        {
                            parts[3].push_back(tokens[i++]);
                        }
                        if(parts[3].empty()) return false;
                    } else if(parts[2].empty())
                    {
                        return false;
                    }
                }
                continue;
            }
            image img;
            if(!has_source && parse_bg_image(t, img, container))
            {
                has_source = true;
                parts[0].push_back(t);
                i++;
                continue;
            }
            return false;
        }
        image      img;
        css_length l4[4];
        bool       fill;
        int        rep[2];
        if(!parts[0].empty() && !parse_border_image_source(parts[0], img, container)) return false;
        if(!parts[1].empty() && !parse_border_image_slice(parts[1], l4, fill)) return false;
        if(!parts[2].empty() && !parse_border_image_width(parts[2], l4)) return false;
        if(!parts[3].empty() && !parse_border_image_outset(parts[3], l4)) return false;
        if(!parts[4].empty() && !parse_border_image_repeat(parts[4], rep)) return false;
        return has_source || has_slice || has_repeat;
    }

    namespace
    {
        void tiles(float d, float t, int mode, std::vector<std::pair<float, float>>& out)
        {
            out.clear();
            if(d <= 0) return;
            if(mode == css_border_image::r_stretch || t <= 0 || d / t > 2000)
            {
                out.emplace_back(0.0f, d);
                return;
            }
            if(mode == css_border_image::r_round)
            {
                int   n  = std::max(1, (int) std::lround(d / t));
                float tw = d / (float) n;
                for(int k = 0; k < n; k++) out.emplace_back(k * tw, tw);
                return;
            }
            if(mode == css_border_image::r_space)
            {
                int n = (int) std::floor(d / t + 0.001f);
                if(n <= 0) return;
                float gap = (d - n * t) / (float) (n + 1);
                for(int k = 0; k < n; k++) out.emplace_back(gap + k * (t + gap), t);
                return;
            }
            // repeat centers one tile; the outer ones are cut off at the ends
            float start = (d - t) / 2;
            start      -= std::ceil(start / t) * t;
            for(float p = start; p < d - 0.01f; p += t) out.emplace_back(p, t);
        }

        float side_width(const css_length& w, pixel_t border, float area, float slice_px)
        {
            if(w.is_predefined()) return slice_px; // auto
            if(w.units() == css_units_none && !w.calc()) return w.val() * (float) border;
            return (float) w.calc_percent(pixel_t(area));
        }

        float outset_width(const css_length& o, pixel_t border)
        {
            if(o.units() == css_units_none && !o.calc()) return o.val() * (float) border;
            return (float) o.calc_percent(0_px);
        }
    } // namespace

    position border_image_area(const css_border_image& bi, const position& border_box, const margins& borders)
    {
        float    t = outset_width(bi.outset[0], borders.top), r = outset_width(bi.outset[1], borders.right);
        float    b = outset_width(bi.outset[2], borders.bottom), l = outset_width(bi.outset[3], borders.left);
        position a = border_box;
        a.x       -= pixel_t(l);
        a.y       -= pixel_t(t);
        a.width   += pixel_t(l + r);
        a.height  += pixel_t(t + b);
        return a;
    }

    bool draw_border_image(uint_ptr hdc, const css_border_image& bi, const position& border_box, const margins& borders,
                           int image_rendering, document_container* container)
    {
        if(!bi.is_set()) return false;
        position area = border_image_area(bi, border_box, borders);
        float    aw = (float) area.width, ah = (float) area.height;
        if(aw <= 0 || ah <= 0) return true;

        // a gradient has no intrinsic size
        float iw = aw, ih = ah;
        if(bi.source.type == image::type_url)
        {
            size sz;
            container->get_image_size(bi.source.url.c_str(), bi.baseurl.c_str(), sz);
            if(sz.width <= 0_px || sz.height <= 0_px) return false;
            iw = (float) sz.width;
            ih = (float) sz.height;
        }

        auto  slice_px = [&](const css_length& s, float size) {
            float v = (s.units() == css_units_none && !s.calc()) ? s.val() : (float) s.calc_percent(pixel_t(size));
            return std::clamp(v, 0.0f, size);
        };
        float st = slice_px(bi.slice[0], ih), sr = slice_px(bi.slice[1], iw), sb = slice_px(bi.slice[2], ih),
              sl = slice_px(bi.slice[3], iw);

        float wt = side_width(bi.width[0], borders.top, ah, st), wr = side_width(bi.width[1], borders.right, aw, sr);
        float wb = side_width(bi.width[2], borders.bottom, ah, sb), wl = side_width(bi.width[3], borders.left, aw, sl);
        float f = 1;
        if(wl + wr > aw) f = std::min(f, aw / (wl + wr));
        if(wt + wb > ah) f = std::min(f, ah / (wt + wb));
        wt *= f;
        wr *= f;
        wb *= f;
        wl *= f;

        // snapped to whole pixels to avoid seams
        float X[4] = {std::round((float) area.x), std::round((float) area.x + wl), std::round((float) area.x + aw - wr),
                      std::round((float) area.x + aw)};
        float Y[4] = {std::round((float) area.y), std::round((float) area.y + wt), std::round((float) area.y + ah - wb),
                      std::round((float) area.y + ah)};
        float SX[4] = {0, sl, iw - sr, iw};
        float SY[4] = {0, st, ih - sb, ih};
        // the middle is empty when the slices overlap
        bool mid_x = SX[2] > SX[1], mid_y = SY[2] > SY[1];

        background bg;
        bg.m_image   = {bi.source};
        bg.m_baseurl = bi.baseurl;
        bg.m_color   = web_color::transparent;

        auto draw_tile = [&](const position& src, const position& dst, const position& clip) {
            if(src.width <= 0_px || src.height <= 0_px || dst.width <= 0_px || dst.height <= 0_px) return;
            if(bi.source.type == image::type_url)
            {
                container->draw_image_slice(hdc, bi.source.url, bi.baseurl, src, dst, clip, image_rendering);
                return;
            }
            float            kx = (float) dst.width / (float) src.width, ky = (float) dst.height / (float) src.height;
            // draw at image size, then scale, so the gradient keeps its angle
            position c = clip.intersect(dst);
            if(c.width <= 0_px || c.height <= 0_px) return;
            transform_matrix t(kx, 0, 0, ky, (float) dst.x - (float) src.x * kx, (float) dst.y - (float) src.y * ky);
            background_layer layer;
            layer.image_rendering = image_rendering;
            layer.repeat          = background_repeat_no_repeat;
            layer.origin_box      = position(0, 0, iw, ih);
            layer.clip_box = position((float) src.x + ((float) c.x - (float) dst.x) / kx,
                                      (float) src.y + ((float) c.y - (float) dst.y) / ky, (float) c.width / kx,
                                      (float) c.height / ky);
            layer.border_box = layer.clip_box;
            container->push_layer(hdc, 1.0f, &t, false);
            bg.draw_layer(hdc, 0, layer, container);
            container->pop_layer(hdc);
        };

        std::vector<std::pair<float, float>> tx, ty;
        // ix, iy: 0 = left/top side, 1 = middle, 2 = right/bottom side
        for(int iy = 0; iy < 3; iy++)
        {
            for(int ix = 0; ix < 3; ix++)
            {
                if(ix == 1 && iy == 1 && !bi.fill) continue;
                if(ix == 1 && !mid_x) continue;
                if(iy == 1 && !mid_y) continue;
                position src(SX[ix], SY[iy], SX[ix + 1] - SX[ix], SY[iy + 1] - SY[iy]);
                position dst(X[ix], Y[iy], X[ix + 1] - X[ix], Y[iy + 1] - Y[iy]);
                if(src.width <= 0_px || src.height <= 0_px || dst.width <= 0_px || dst.height <= 0_px) continue;
                if(ix != 1 && iy != 1)
                {
                    draw_tile(src, dst, dst); // corners are stretched
                    continue;
                }
                // the middle scales like the top/left edges, or bottom/right if those are empty
                float scale_x = 1, scale_y = 1;
                if(iy == 1)
                {
                    float k = 0;
                    if(ix != 1) k = (float) dst.width / (float) src.width;
                    else if(sl > 0 && X[1] > X[0]) k = (X[1] - X[0]) / sl;
                    else if(sr > 0 && X[3] > X[2]) k = (X[3] - X[2]) / sr;
                    scale_y = k > 0 ? k : 1;
                }
                if(ix == 1)
                {
                    float k = 0;
                    if(iy != 1) k = (float) dst.height / (float) src.height;
                    else if(st > 0 && Y[1] > Y[0]) k = (Y[1] - Y[0]) / st;
                    else if(sb > 0 && Y[3] > Y[2]) k = (Y[3] - Y[2]) / sb;
                    scale_x = k > 0 ? k : 1;
                }
                float tile_w = ix == 1 ? (float) src.width * scale_x : (float) dst.width;
                float tile_h = iy == 1 ? (float) src.height * scale_y : (float) dst.height;
                tiles((float) dst.width, tile_w, ix == 1 ? bi.repeat[0] : css_border_image::r_stretch, tx);
                tiles((float) dst.height, tile_h, iy == 1 ? bi.repeat[1] : css_border_image::r_stretch, ty);
                // a tiny slice on a big fill would mean millions of draws
                if(tx.size() * ty.size() > 10000)
                {
                    tiles((float) dst.width, tile_w, css_border_image::r_stretch, tx);
                    tiles((float) dst.height, tile_h, css_border_image::r_stretch, ty);
                }
                for(const auto& yy : ty)
                {
                    for(const auto& xx : tx)
                    {
                        float    x0 = std::round((float) dst.x + xx.first), x1 = std::round((float) dst.x + xx.first + xx.second);
                        float    y0 = std::round((float) dst.y + yy.first), y1 = std::round((float) dst.y + yy.first + yy.second);
                        position tile(x0, y0, x1 - x0, y1 - y0);
                        draw_tile(src, tile, dst);
                    }
                }
            }
        }
        return true;
    }
} // namespace yurba::html
