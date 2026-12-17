#include "html.h"
#include "css_clip_path.h"
#include <algorithm>
#include <cmath>

namespace yurba::html
{
    namespace
    {
        std::vector<css_token_vector> split_args(const css_token& fn)
        {
            std::vector<css_token_vector> ret(1);
            for(const auto& tok : fn.value)
            {
                if(tok.type == WHITESPACE) continue;
                if(tok.type == COMMA)
                {
                    ret.emplace_back();
                    continue;
                }
                ret.back().push_back(tok);
            }
            return ret;
        }

        bool length(const css_token& tok, css_length& out, bool positive)
        {
            return out.from_token(tok, f_length_percentage | (positive ? f_positive : 0));
        }

        // 1-4 values, expanded like margin
        bool four(const css_token_vector& toks, size_t from, size_t to, css_length out[4], bool positive)
        {
            size_t n = to - from;
            if(n < 1 || n > 4) return false;
            css_length v[4];
            for(size_t i = 0; i < n; i++)
            {
                if(!length(toks[from + i], v[i], positive)) return false;
            }
            out[0] = v[0];
            out[1] = n > 1 ? v[1] : v[0];
            out[2] = n > 2 ? v[2] : v[0];
            out[3] = n > 3 ? v[3] : out[1];
            return true;
        }

        bool parse_round(const css_token_vector& toks, size_t from, css_clip_path& out)
        {
            size_t slash = toks.size();
            for(size_t i = from; i < toks.size(); i++)
            {
                if(toks[i].ch == '/') slash = i;
            }
            css_length x[4], y[4];
            if(!four(toks, from, slash, x, true)) return false;
            if(slash < toks.size())
            {
                if(!four(toks, slash + 1, toks.size(), y, true)) return false;
            } else
            {
                for(int i = 0; i < 4; i++) y[i] = x[i];
            }
            for(int i = 0; i < 4; i++)
            {
                out.round[i]     = x[i];
                out.round[4 + i] = y[i];
            }
            out.has_round = true;
            return true;
        }

        bool parse_position(const css_token_vector& toks, size_t from, css_length& px, css_length& py)
        {
            size_t n = toks.size() - from;
            if(n < 1 || n > 2) return false;
            auto keyword = [](const std::string& k, css_length& out, int& axis) {
                // axis: 0 either (center), 1 horizontal, 2 vertical
                if(k == "center") { out = css_length(50, css_units_percentage); axis = 0; return true; }
                if(k == "left") { out = css_length(0, css_units_percentage); axis = 1; return true; }
                if(k == "right") { out = css_length(100, css_units_percentage); axis = 1; return true; }
                if(k == "top") { out = css_length(0, css_units_percentage); axis = 2; return true; }
                if(k == "bottom") { out = css_length(100, css_units_percentage); axis = 2; return true; }
                return false;
            };
            css_length v[2];
            int        axis[2] = {0, 0};
            for(size_t i = 0; i < n; i++)
            {
                const css_token& t = toks[from + i];
                if(t.type == IDENT)
                {
                    if(!keyword(t.ident(), v[i], axis[i])) return false;
                } else if(!length(t, v[i], false))
                {
                    return false;
                } else
                {
                    axis[i] = i == 0 ? 1 : 2;
                }
            }
            if(n == 1)
            {
                if(axis[0] == 2)
                {
                    px = css_length(50, css_units_percentage);
                    py = v[0];
                } else
                {
                    px = v[0];
                    py = css_length(50, css_units_percentage);
                }
                return true;
            }
            if(axis[0] == 2 || axis[1] == 1)
            {
                if(axis[0] == 1 || axis[1] == 2) return false;
                std::swap(v[0], v[1]);
            }
            px = v[0];
            py = v[1];
            return true;
        }

        bool parse_radius(const css_token& t, css_length& out, int& kind)
        {
            if(t.type == IDENT)
            {
                std::string k = t.ident();
                if(k == "closest-side") kind = css_clip_path::r_closest_side;
                else if(k == "farthest-side") kind = css_clip_path::r_farthest_side;
                else return false;
                return true;
            }
            kind = css_clip_path::r_length;
            return length(t, out, true);
        }

        bool parse_shape(const css_token& fn, css_clip_path& out)
        {
            std::string name = lowcase(fn.name());
            auto        args = split_args(fn);
            out.at_x         = css_length(50, css_units_percentage);
            out.at_y         = css_length(50, css_units_percentage);
            if(name == "inset" || name == "rect" || name == "xywh")
            {
                if(args.size() != 1) return false;
                const auto& a     = args[0];
                size_t      round = a.size();
                for(size_t i = 0; i < a.size(); i++)
                {
                    if(a[i].type == IDENT && a[i].ident() == "round") round = i;
                }
                out.kind = css_clip_path::k_inset;
                if(name == "inset")
                {
                    if(!four(a, 0, round, out.v, false)) return false;
                    out.inset_form = css_clip_path::f_inset;
                } else
                {
                    if(round != 4) return false;
                    for(int i = 0; i < 4; i++)
                    {
                        if(name == "rect" && a[i].type == IDENT && a[i].ident() == "auto")
                        {
                            out.v[i] = css_length(i == 1 || i == 2 ? 100.0f : 0.0f, css_units_percentage);
                        } else if(!length(a[i], out.v[i], name == "xywh" && i >= 2))
                        {
                            return false;
                        }
                    }
                    out.inset_form = name == "rect" ? css_clip_path::f_rect : css_clip_path::f_xywh;
                }
                return round == a.size() || parse_round(a, round + 1, out);
            }
            if(name == "circle" || name == "ellipse")
            {
                if(args.size() != 1) return false;
                const auto& a    = args[0];
                size_t      at   = a.size();
                for(size_t i = 0; i < a.size(); i++)
                {
                    if(a[i].type == IDENT && a[i].ident() == "at") at = i;
                }
                size_t radii = name == "circle" ? 1 : 2;
                out.kind     = name == "circle" ? css_clip_path::k_circle : css_clip_path::k_ellipse;
                if(at != 0)
                {
                    if(at != radii) return false;
                    for(size_t i = 0; i < radii; i++)
                    {
                        if(!parse_radius(a[i], out.v[i], out.radius_kind[i])) return false;
                    }
                }
                return at == a.size() || parse_position(a, at + 1, out.at_x, out.at_y);
            }
            if(name == "polygon" || name == "path")
            {
                size_t first = 0;
                if(!args.empty() && args[0].size() == 1 && args[0][0].type == IDENT)
                {
                    std::string rule = args[0][0].ident();
                    if(rule != "nonzero" && rule != "evenodd") return false;
                    out.evenodd = rule == "evenodd";
                    first       = 1;
                }
                if(name == "path")
                {
                    if(args.size() != first + 1 || args[first].size() != 1 || args[first][0].type != STRING) return false;
                    out.kind = css_clip_path::k_path;
                    out.path = args[first][0].str();
                    return true;
                }
                out.kind = css_clip_path::k_polygon;
                for(size_t i = first; i < args.size(); i++)
                {
                    if(args[i].size() != 2) return false;
                    css_length x, y;
                    if(!length(args[i][0], x, false) || !length(args[i][1], y, false)) return false;
                    out.points.push_back(x);
                    out.points.push_back(y);
                }
                return out.points.size() >= 2;
            }
            return false;
        }
    } // namespace

    bool parse_clip_path(const css_token_vector& tokens, css_clip_path& out)
    {
        out = css_clip_path();
        bool shape = false, box = false;
        for(const auto& tok : tokens)
        {
            if(tok.type == WHITESPACE) continue;
            if(tok.type == IDENT)
            {
                std::string k = tok.ident();
                if(k == "none" && tokens.size() == 1) return true;
                int b = k == "border-box" || k == "fill-box" || k == "stroke-box" || k == "view-box" ? css_clip_path::b_border
                        : k == "padding-box" ? css_clip_path::b_padding
                        : k == "content-box" ? css_clip_path::b_content
                        : k == "margin-box"  ? css_clip_path::b_margin
                                             : -1;
                if(b < 0 || box) return false;
                out.box = b;
                box     = true;
            } else if(tok.type == URL || (tok.type == CV_FUNCTION && lowcase(tok.name()) == "url"))
            {
                // SVG <clipPath> isn't supported: no clip, as for a broken reference
                out = css_clip_path();
                return true;
            } else if(tok.type == CV_FUNCTION)
            {
                if(shape || !parse_shape(tok, out)) return false;
                shape = true;
            } else
            {
                return false;
            }
        }
        if(!shape && box) out.kind = css_clip_path::k_box;
        return shape || box;
    }

    clip_shape resolve_clip_path(const css_clip_path& cp, const position& border_box, const position& padding_box,
                                 const position& content_box, const position& margin_box, const border_radiuses& radius)
    {
        const position& box = cp.box == css_clip_path::b_padding ? padding_box
                              : cp.box == css_clip_path::b_content ? content_box
                              : cp.box == css_clip_path::b_margin  ? margin_box
                                                                   : border_box;
        float      bx = (float) box.x, by = (float) box.y, w = (float) box.width, h = (float) box.height;
        clip_shape s;
        s.evenodd = cp.evenodd;
        auto pc   = [](const css_length& l, float base) { return (float) l.calc_percent(pixel_t(base)); };
        switch(cp.kind)
        {
        case css_clip_path::k_inset:
            {
                float t, r, b, l;
                if(cp.inset_form == css_clip_path::f_xywh)
                {
                    l = pc(cp.v[0], w);
                    t = pc(cp.v[1], h);
                    r = w - l - pc(cp.v[2], w);
                    b = h - t - pc(cp.v[3], h);
                } else
                {
                    t = pc(cp.v[0], h);
                    r = pc(cp.v[1], w);
                    b = pc(cp.v[2], h);
                    l = pc(cp.v[3], w);
                    if(cp.inset_form == css_clip_path::f_rect)
                    {
                        // rect() right and bottom are measured from the left and top
                        r = w - r;
                        b = h - b;
                    }
                }
                float rw = std::max(0.0f, w - l - r), rh = std::max(0.0f, h - t - b);
                s.kind   = clip_shape::k_rect;
                s.rect   = position(pixel_t(bx + l), pixel_t(by + t), pixel_t(rw), pixel_t(rh));
                if(cp.has_round)
                {
                    float rx[4], ry[4];
                    for(int i = 0; i < 4; i++)
                    {
                        rx[i] = pc(cp.round[i], rw);
                        ry[i] = pc(cp.round[4 + i], rh);
                    }
                    float f = 1;
                    auto  fit = [&](float sum, float size) { if(sum > size && sum > 0) f = std::min(f, size / sum); };
                    fit(rx[0] + rx[1], rw);
                    fit(rx[3] + rx[2], rw);
                    fit(ry[0] + ry[3], rh);
                    fit(ry[1] + ry[2], rh);
                    s.radius.top_left_x     = pixel_t(rx[0] * f);
                    s.radius.top_left_y     = pixel_t(ry[0] * f);
                    s.radius.top_right_x    = pixel_t(rx[1] * f);
                    s.radius.top_right_y    = pixel_t(ry[1] * f);
                    s.radius.bottom_right_x = pixel_t(rx[2] * f);
                    s.radius.bottom_right_y = pixel_t(ry[2] * f);
                    s.radius.bottom_left_x  = pixel_t(rx[3] * f);
                    s.radius.bottom_left_y  = pixel_t(ry[3] * f);
                }
            }
            break;
        case css_clip_path::k_circle:
        case css_clip_path::k_ellipse:
            {
                s.kind    = clip_shape::k_ellipse;
                s.cx      = bx + pc(cp.at_x, w);
                s.cy      = by + pc(cp.at_y, h);
                float dx1 = std::fabs(s.cx - bx), dx2 = std::fabs(bx + w - s.cx);
                float dy1 = std::fabs(s.cy - by), dy2 = std::fabs(by + h - s.cy);
                if(cp.kind == css_clip_path::k_circle)
                {
                    float r = cp.radius_kind[0] == css_clip_path::r_closest_side    ? std::min({dx1, dx2, dy1, dy2})
                              : cp.radius_kind[0] == css_clip_path::r_farthest_side ? std::max({dx1, dx2, dy1, dy2})
                                                                                     : pc(cp.v[0], std::sqrt(w * w + h * h) / std::sqrt(2.0f));
                    s.rx = s.ry = r;
                } else
                {
                    s.rx = cp.radius_kind[0] == css_clip_path::r_closest_side    ? std::min(dx1, dx2)
                           : cp.radius_kind[0] == css_clip_path::r_farthest_side ? std::max(dx1, dx2)
                                                                                  : pc(cp.v[0], w);
                    s.ry = cp.radius_kind[1] == css_clip_path::r_closest_side    ? std::min(dy1, dy2)
                           : cp.radius_kind[1] == css_clip_path::r_farthest_side ? std::max(dy1, dy2)
                                                                                  : pc(cp.v[1], h);
                }
            }
            break;
        case css_clip_path::k_polygon:
            s.kind = clip_shape::k_polygon;
            for(size_t i = 0; i + 1 < cp.points.size(); i += 2)
            {
                s.points.push_back(bx + pc(cp.points[i], w));
                s.points.push_back(by + pc(cp.points[i + 1], h));
            }
            break;
        case css_clip_path::k_path:
            s.kind = clip_shape::k_path;
            s.path = cp.path;
            s.x    = bx;
            s.y    = by;
            break;
        default:
            {
                // radius shrinks for inner boxes and grows for the margin box, unless 0
                s.kind  = clip_shape::k_rect;
                s.rect  = box;
                float dl = (float) (box.x - border_box.x), dt = (float) (box.y - border_box.y);
                float dr = (float) (border_box.right() - box.right()), db = (float) (border_box.bottom() - box.bottom());
                auto  adj = [](pixel_t r, float d) {
                    float v = (float) r;
                    if(v <= 0) return pixel_t(0);
                    return pixel_t(std::max(0.0f, v - d));
                };
                s.radius.top_left_x     = adj(radius.top_left_x, dl);
                s.radius.top_left_y     = adj(radius.top_left_y, dt);
                s.radius.top_right_x    = adj(radius.top_right_x, dr);
                s.radius.top_right_y    = adj(radius.top_right_y, dt);
                s.radius.bottom_right_x = adj(radius.bottom_right_x, dr);
                s.radius.bottom_right_y = adj(radius.bottom_right_y, db);
                s.radius.bottom_left_x  = adj(radius.bottom_left_x, dl);
                s.radius.bottom_left_y  = adj(radius.bottom_left_y, db);
            }
            break;
        }
        return s;
    }
} // namespace yurba::html
