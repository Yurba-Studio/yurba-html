#include "html.h"
#include "element_animations.h"
#include "html_tag.h"
#include "document.h"
#include "render_item.h"
#include "document_container.h"
#include "css_parser.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <unordered_map>

namespace yurba::html
{
    namespace
    {
        constexpr double pi = 3.14159265358979323846;

        double lerp(double a, double b, double t)
        {
            return a + (b - a) * t;
        }

        bool lengths_equal(const css_length& a, const css_length& b)
        {
            return a.units() == b.units() && a.val() == b.val() && !a.calc() && !b.calc();
        }

        css_length lerp_length(const css_length& a, const css_length& b, double t, pixel_t reference)
        {
            if(a.units() == b.units() && !a.calc() && !b.calc())
            {
                return css_length(static_cast<float>(lerp(a.val(), b.val(), t)), a.units());
            }
            return css_length(static_cast<float>(lerp(a.calc_percent(reference), b.calc_percent(reference), t)),
                              css_units_px);
        }

        // interpolate-size: allow-keywords on the element being animated
        thread_local bool t_size_keywords = false;

        // a keyword, -1 for a length, -2 when it can't be interpolated
        constexpr int any_size     = 100; // size_basis of calc-size(any, ...)
        constexpr int percent_size = 101; // and of calc-size(<percentage>, ...)
        int size_basis(const css_length& l, int prop, const css_length& other)
        {
            if(l.any_basis()) return any_size;
            if(l.percent_basis()) return percent_size;
            if(l.is_calc_size()) return l.size_basis();
            if(!l.is_predefined()) return -1;
            if((!t_size_keywords && !other.is_calc_size() && !other.any_basis()) || !is_one_of(prop, ap_width, ap_height, ap_min_width, ap_min_height, ap_max_width, ap_max_height)) return -2;
            if(l.predef() == 0 && (prop == ap_max_width || prop == ap_max_height)) return -2;
            return l.predef();
        }

        bool lengths_interpolable(const css_length& a, const css_length& b, int prop)
        {
            // nested calc-size() can blow up; past the node budget it doesn't interpolate
            int budget = 2000;
            if((a.calc() && !a.calc()->fits(budget)) || (b.calc() && !b.calc()->fits(budget))) return false;
            const int ba = size_basis(a, prop, b), bb = size_basis(b, prop, a);
            if(ba >= 0 || bb >= 0) return ba != -2 && bb != -2 && (ba == bb || ba < 0 || bb < 0 || ba == any_size || bb == any_size);
            return ba != -2 && bb != -2;
        }

        calc_expr::ptr size_expression(const css_length& l)
        {
            if(l.is_predefined()) return calc_expr::make_size();
            if(l.calc()) return l.calc();
            return calc_expr::make_length(l.val(), l.units());
        }

        // A composed value stays a calc-size(), even when nothing of the size is left in it.
        thread_local bool t_keep_size = false;

        css_length mixed_size(int ba, int bb, const calc_expr::ptr& mix)
        {
            css_length ret;
            const int  basis = ba >= 0 && ba < any_size ? ba : bb >= 0 && bb < any_size ? bb : -1;
            if(basis >= 0)
            {
                ret.set_calc_size(basis, mix);
                if(t_keep_size) ret.keep_calc(mix);
            } else
            {
                ret.set_calc(mix);
                ret.set_any_basis();
            }
            if(ba == percent_size || bb == percent_size) ret.set_percent_basis();
            return ret;
        }

        css_length interpolate_length(const css_length& a, const css_length& b, double t, int prop)
        {
            const int ba = size_basis(a, prop, b), bb = size_basis(b, prop, a);
            if(ba >= 0 || bb >= 0) return mixed_size(ba, bb, calc_expr::make_mix(size_expression(a), static_cast<float>(1 - t), size_expression(b), static_cast<float>(t)));
            if(a.calc() || b.calc() || (a.units() != b.units() && a.val() != 0 && b.val() != 0))
            {
                css_length ret;
                ret.set_calc(calc_expr::make_mix(size_expression(a), static_cast<float>(1 - t), size_expression(b), static_cast<float>(t)));
                return ret;
            }
            css_units units = a.val() == 0 ? b.units() : a.units();
            return css_length(static_cast<float>(lerp(a.val(), b.val(), t)), units);
        }

        // different keywords don't add up; the added one replaces the underlying one
        css_length add_lengths(const css_length& a, const css_length& b, int prop)
        {
            const int ba = size_basis(a, prop, b), bb = size_basis(b, prop, a);
            if(ba == -2 || bb == -2 || (ba >= 0 && bb >= 0 && ba != bb && ba != any_size && bb != any_size)) return b;
            css_length ret;
            if(ba >= 0 || bb >= 0)
            {
                ret = mixed_size(ba, bb, calc_expr::make_mix(size_expression(a), 1, size_expression(b), 1));
            } else if(a.calc() || b.calc() || (a.units() != b.units() && a.val() != 0 && b.val() != 0))
            {
                ret.set_calc(calc_expr::make_mix(size_expression(a), 1, size_expression(b), 1));
            } else
            {
                ret = css_length(a.val() + b.val(), a.val() == 0 ? b.units() : a.units());
            }
            return ret;
        }

        bool same_length(const css_length& a, const css_length& b)
        {
            if(a.is_predefined() || b.is_predefined()) return a.is_predefined() && b.is_predefined() && a.predef() == b.predef();
            if(a.calc() || b.calc()) return a.calc() && b.calc() && a.to_string() == b.to_string();
            return lengths_equal(a, b);
        }

        // premultiplied sRGB
        web_color lerp_color(const web_color& a, const web_color& b, double t)
        {
            double alpha = lerp(a.alpha, b.alpha, t);
            if(alpha <= 0) return web_color(0, 0, 0, 0);
            auto channel = [&](byte ca, byte cb) {
                double v = lerp(ca * (a.alpha / 255.0), cb * (b.alpha / 255.0), t) / (alpha / 255.0);
                return static_cast<byte>(std::max(0.0, std::min(255.0, std::round(v))));
            };
            return web_color(channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue),
                             static_cast<byte>(std::max(0.0, std::min(255.0, std::round(alpha)))));
        }

        bool transforms_equal(const css_transform& a, const css_transform& b)
        {
            if(a.size() != b.size()) return false;
            for(size_t i = 0; i < a.size(); i++)
            {
                if(a[i].kind != b[i].kind || !lengths_equal(a[i].tx, b[i].tx) || !lengths_equal(a[i].ty, b[i].ty))
                    return false;
                for(int j = 0; j < 6; j++)
                    if(a[i].v[j] != b[i].v[j]) return false;
            }
            return true;
        }

        bool shadows_equal(const std::vector<css_box_shadow>& a, const std::vector<css_box_shadow>& b)
        {
            if(a.size() != b.size()) return false;
            for(size_t i = 0; i < a.size(); i++)
            {
                if(a[i].inset != b[i].inset || a[i].color != b[i].color || !lengths_equal(a[i].x, b[i].x) ||
                   !lengths_equal(a[i].y, b[i].y) || !lengths_equal(a[i].blur, b[i].blur) ||
                   !lengths_equal(a[i].spread, b[i].spread))
                    return false;
            }
            return true;
        }

        bool values_equal(int prop, const anim_value& a, const anim_value& b)
        {
            if(ap_is_length(prop)) return same_length(a.length, b.length);
            switch(prop)
            {
            case ap_opacity:
            case ap_visibility:
            case ap_flex_grow:
            case ap_flex_shrink:
                return a.number == b.number;
            case ap_transform:
                return transforms_equal(a.transform, b.transform);
            case ap_box_shadow:
                return shadows_equal(a.shadows, b.shadows);
            default:
                return a.color == b.color;
            }
        }

        css_transform identity_like(const css_transform& t)
        {
            css_transform ret = t;
            for(auto& fn : ret)
            {
                switch(fn.kind)
                {
                case css_transform_function::k_translate:
                    fn.tx = css_length(0, css_units_px);
                    fn.ty = css_length(0, css_units_px);
                    break;
                case css_transform_function::k_scale:
                    fn.v[0] = fn.v[1] = 1;
                    break;
                case css_transform_function::k_rotate:
                case css_transform_function::k_skew:
                    fn.v[0] = fn.v[1] = 0;
                    break;
                case css_transform_function::k_matrix:
                    fn.v[0] = fn.v[3] = 1;
                    fn.v[1] = fn.v[2] = fn.v[4] = fn.v[5] = 0;
                    break;
                }
            }
            return ret;
        }

        struct decomposed_matrix
        {
            double tx = 0, ty = 0, sx = 1, sy = 1, angle = 0, m11 = 1, m12 = 0, m21 = 0, m22 = 1;
        };

        decomposed_matrix decompose(const transform_matrix& m)
        {
            decomposed_matrix d;
            double            row0x = m.a, row0y = m.b, row1x = m.c, row1y = m.d;
            d.tx                    = m.e;
            d.ty                    = m.f;
            d.sx                    = std::sqrt(row0x * row0x + row0y * row0y);
            d.sy                    = std::sqrt(row1x * row1x + row1y * row1y);
            if(row0x * row1y - row0y * row1x < 0)
            {
                if(row0x < row1y) d.sx = -d.sx;
                else d.sy = -d.sy;
            }
            if(d.sx != 0)
            {
                row0x /= d.sx;
                row0y /= d.sx;
            }
            if(d.sy != 0)
            {
                row1x /= d.sy;
                row1y /= d.sy;
            }
            d.angle = std::atan2(row0y, row0x);
            if(d.angle != 0)
            {
                double sn = -row0y, cs = row0x;
                double m11 = row0x, m12 = row0y, m21 = row1x, m22 = row1y;
                row0x = cs * m11 + sn * m21;
                row0y = cs * m12 + sn * m22;
                row1x = -sn * m11 + cs * m21;
                row1y = -sn * m12 + cs * m22;
            }
            d.m11 = row0x;
            d.m12 = row0y;
            d.m21 = row1x;
            d.m22 = row1y;
            return d;
        }

        // Inverse of decompose(): translate * m * rotate * scale
        transform_matrix recompose(const decomposed_matrix& d)
        {
            return transform_matrix::translate(d.tx, d.ty) * transform_matrix(d.m11, d.m12, d.m21, d.m22, 0, 0) *
                   transform_matrix::rotate(d.angle) * transform_matrix::scale(d.sx, d.sy);
        }

        css_transform interpolate_transform(const css_transform& a, const css_transform& b, double t, size box)
        {
            if(a.empty() && b.empty()) return {};
            css_transform from = a.empty() ? identity_like(b) : a;
            css_transform to   = b.empty() ? identity_like(a) : b;
            if(from.size() == to.size())
            {
                bool same = true;
                for(size_t i = 0; i < from.size() && same; i++)
                {
                    same = from[i].kind == to[i].kind && from[i].kind != css_transform_function::k_matrix;
                }
                if(same)
                {
                    css_transform ret = from;
                    for(size_t i = 0; i < ret.size(); i++)
                    {
                        if(ret[i].kind == css_transform_function::k_translate)
                        {
                            ret[i].tx = lerp_length(from[i].tx, to[i].tx, t, box.width);
                            ret[i].ty = lerp_length(from[i].ty, to[i].ty, t, box.height);
                        } else
                        {
                            ret[i].v[0] = static_cast<float>(lerp(from[i].v[0], to[i].v[0], t));
                            ret[i].v[1] = static_cast<float>(lerp(from[i].v[1], to[i].v[1], t));
                        }
                    }
                    return ret;
                }
            }
            decomposed_matrix da = decompose(transform_to_matrix(from, box.width, box.height));
            decomposed_matrix db = decompose(transform_to_matrix(to, box.width, box.height));
            if((da.sx < 0 && db.sy < 0) || (da.sy < 0 && db.sx < 0))
            {
                da.sx    = -da.sx;
                da.sy    = -da.sy;
                da.angle += da.angle < 0 ? pi : -pi;
            }
            // Don't rotate the long way around.
            if(da.angle == 0) da.angle = 2 * pi;
            if(db.angle == 0) db.angle = 2 * pi;
            if(std::fabs(da.angle - db.angle) > pi)
            {
                if(da.angle > db.angle) da.angle -= 2 * pi;
                else db.angle -= 2 * pi;
            }
            decomposed_matrix d;
            d.tx    = lerp(da.tx, db.tx, t);
            d.ty    = lerp(da.ty, db.ty, t);
            d.sx    = lerp(da.sx, db.sx, t);
            d.sy    = lerp(da.sy, db.sy, t);
            d.angle = lerp(da.angle, db.angle, t);
            d.m11   = lerp(da.m11, db.m11, t);
            d.m12   = lerp(da.m12, db.m12, t);
            d.m21   = lerp(da.m21, db.m21, t);
            d.m22   = lerp(da.m22, db.m22, t);
            transform_matrix       m = recompose(d);
            css_transform_function fn;
            fn.kind = css_transform_function::k_matrix;
            fn.v[0] = static_cast<float>(m.a);
            fn.v[1] = static_cast<float>(m.b);
            fn.v[2] = static_cast<float>(m.c);
            fn.v[3] = static_cast<float>(m.d);
            fn.v[4] = static_cast<float>(m.e);
            fn.v[5] = static_cast<float>(m.f);
            return {fn};
        }

        bool interpolate_shadows(const std::vector<css_box_shadow>& a, const std::vector<css_box_shadow>& b, double t,
                                 std::vector<css_box_shadow>& out)
        {
            size_t n = std::max(a.size(), b.size());
            out.clear();
            for(size_t i = 0; i < n; i++)
            {
                css_box_shadow none;
                none.x = none.y = none.blur = none.spread = css_length(0, css_units_px);
                none.color                                = web_color(0, 0, 0, 0);
                css_box_shadow sa                         = i < a.size() ? a[i] : none;
                css_box_shadow sb                         = i < b.size() ? b[i] : none;
                if(i >= a.size()) sa.inset = sb.inset;
                if(i >= b.size()) sb.inset = sa.inset;
                if(sa.inset != sb.inset) return false;
                css_box_shadow sh;
                sh.inset  = sa.inset;
                sh.x      = lerp_length(sa.x, sb.x, t, 0_px);
                sh.y      = lerp_length(sa.y, sb.y, t, 0_px);
                sh.blur   = lerp_length(sa.blur, sb.blur, t, 0_px);
                sh.spread = lerp_length(sa.spread, sb.spread, t, 0_px);
                sh.color  = lerp_color(sa.color, sb.color, t);
                out.push_back(sh);
            }
            return true;
        }

        anim_value interpolate(int prop, const anim_value& a, const anim_value& b, double t, size box)
        {
            anim_value ret;
            if(ap_is_length(prop))
            {
                if(!lengths_interpolable(a.length, b.length, prop)) return t < 0.5 ? a : b;
                ret.length = interpolate_length(a.length, b.length, t, prop);
                if(prop == ap_flex_basis && !ret.length.is_predefined() && !ret.length.calc() && ret.length.val() < 0)
                    ret.length = css_length(0, ret.length.units());
                return ret;
            }
            switch(prop)
            {
            case ap_opacity:
                ret.number = static_cast<float>(std::max(0.0, std::min(1.0, lerp(a.number, b.number, t))));
                break;
            case ap_flex_grow:
            case ap_flex_shrink:
                ret.number = static_cast<float>(std::max(0.0, lerp(a.number, b.number, t)));
                break;
            case ap_visibility:
                if(a.number == b.number) return a;
                if(a.number == float(visibility_visible) || b.number == float(visibility_visible))
                {
                    if(t <= 0) return a;
                    if(t >= 1) return b;
                    ret.number = visibility_visible;
                } else
                {
                    return t < 0.5 ? a : b;
                }
                break;
            case ap_transform:
                ret.transform = interpolate_transform(a.transform, b.transform, t, box);
                break;
            case ap_box_shadow:
                if(!interpolate_shadows(a.shadows, b.shadows, t, ret.shadows)) return t < 0.5 ? a : b;
                break;
            default:
                ret.color = lerp_color(a.color, b.color, t);
                break;
            }
            return ret;
        }

        anim_value add_value(int prop, const anim_value& under, const anim_value& value)
        {
            anim_value ret = value;
            if(ap_is_length(prop))
            {
                ret.length = add_lengths(under.length, value.length, prop);
                return ret;
            }
            switch(prop)
            {
            case ap_opacity:
            case ap_flex_grow:
            case ap_flex_shrink:
                ret.number = under.number + value.number;
                break;
            case ap_visibility:
                break;
            case ap_transform:
                ret.transform = under.transform;
                ret.transform.insert(ret.transform.end(), value.transform.begin(), value.transform.end());
                break;
            case ap_box_shadow:
                ret.shadows = under.shadows;
                ret.shadows.insert(ret.shadows.end(), value.shadows.begin(), value.shadows.end());
                break;
            default:
                {
                    auto add = [](byte x, byte y) { return static_cast<byte>(std::min(255, x + y)); };
                    ret.color = web_color(add(under.color.red, value.color.red), add(under.color.green, value.color.green),
                                          add(under.color.blue, value.color.blue), add(under.color.alpha, value.color.alpha));
                }
                break;
            }
            return ret;
        }

        bool transition_matches(const std::string& name, int prop)
        {
            if(name == "all") return true;
            switch(prop)
            {
            case ap_width:
                return name == "width" || name == "inline-size";
            case ap_height:
                return name == "height" || name == "block-size";
            case ap_min_width:
                return name == "min-width" || name == "min-inline-size";
            case ap_min_height:
                return name == "min-height" || name == "min-block-size";
            case ap_max_width:
                return name == "max-width" || name == "max-inline-size";
            case ap_max_height:
                return name == "max-height" || name == "max-block-size";
            case ap_left:
                return name == "left" || name == "inset";
            case ap_right:
                return name == "right" || name == "inset";
            case ap_top:
                return name == "top" || name == "inset";
            case ap_bottom:
                return name == "bottom" || name == "inset";
            case ap_margin_left:
                return name == "margin-left" || name == "margin";
            case ap_margin_right:
                return name == "margin-right" || name == "margin";
            case ap_margin_top:
                return name == "margin-top" || name == "margin";
            case ap_margin_bottom:
                return name == "margin-bottom" || name == "margin";
            case ap_padding_left:
                return name == "padding-left" || name == "padding";
            case ap_padding_right:
                return name == "padding-right" || name == "padding";
            case ap_padding_top:
                return name == "padding-top" || name == "padding";
            case ap_padding_bottom:
                return name == "padding-bottom" || name == "padding";
            case ap_row_gap:
                return name == "row-gap" || name == "gap";
            case ap_column_gap:
                return name == "column-gap" || name == "gap";
            case ap_opacity:
                return name == "opacity";
            case ap_transform:
                return name == "transform" || name == "translate" || name == "rotate" || name == "scale";
            case ap_color:
                return name == "color";
            case ap_background_color:
                return name == "background-color" || name == "background";
            case ap_box_shadow:
                return name == "box-shadow";
            case ap_visibility:
                return name == "visibility";
            case ap_flex_basis:
                return name == "flex-basis" || name == "flex";
            case ap_flex_grow:
                return name == "flex-grow" || name == "flex";
            case ap_flex_shrink:
                return name == "flex-shrink" || name == "flex";
            default:
                {
                    static const char* sides[] = {"top", "right", "bottom", "left"};
                    std::string        side    = sides[prop - ap_border_top_color];
                    return name == "border" || name == "border-color" || name == "border-" + side ||
                           name == "border-" + side + "-color";
                }
            }
        }

        // The properties a transition-property name covers, one bit each (transition_matches): style_changed asked
        // transition_matches for each property and each transition of every restyled element, a map's markers too.
        uint64_t transition_mask(const std::string& name)
        {
            thread_local std::unordered_map<std::string, uint64_t> cache;
            if(auto it = cache.find(name); it != cache.end()) return it->second;
            uint64_t mask = 0;
            for(int p = 0; p < ap_count; p++)
            {
                if(transition_matches(name, p)) mask |= uint64_t(1) << p;
            }
            if(cache.size() >= 256) cache.clear();
            cache.emplace(name, mask);
            return mask;
        }

        // other keyframe properties go to html_tag::m_animated_props
        bool animated_as_value(const std::string& name)
        {
            if(name == "background" || name == "border" || name == "border-top" || name == "border-right" ||
               name == "border-bottom" || name == "border-left")
                return false;
            for(int p = 0; p < ap_count; p++)
            {
                if(transition_matches(name, p)) return true;
            }
            return false;
        }

        bool not_animatable(const std::string& name)
        {
            static const char* names[] = {"interpolate-size", "contain", "direction", "text-combine-upright",
                                          "text-orientation", "unicode-bidi", "will-change", "writing-mode",
                                          "animation-timing-function", "animation-composition"};
            if(name.starts_with("--") || name.starts_with("animation") || name.starts_with("transition"))
                return true;
            for(const char* n : names)
            {
                if(name == n) return true;
            }
            return false;
        }

        struct written_number
        {
            double      value = 0;
            std::string unit;
        };

        // The value with its numbers replaced by \x01, and the numbers.
        std::string scan_numbers(const std::string& s, std::vector<written_number>& nums)
        {
            std::string skeleton;
            size_t      i     = 0;
            auto        ident = [](char c) { return isalnum((unsigned char) c) || c == '-' || c == '_' || (unsigned char) c >= 0x80; };
            while(i < s.size())
            {
                char c = s[i];
                if(c == '"' || c == '\'')
                {
                    size_t end = i + 1;
                    while(end < s.size() && s[end] != c)
                        end += s[end] == '\\' ? 2 : 1;
                    end = std::min(end + 1, s.size());
                    skeleton.append(s, i, end - i);
                    i = end;
                    continue;
                }
                const bool sign  = (c == '-' || c == '+') && i + 1 < s.size() &&
                                  (isdigit((unsigned char) s[i + 1]) || (s[i + 1] == '.' && i + 2 < s.size() && isdigit((unsigned char) s[i + 2])));
                const bool digit = isdigit((unsigned char) c) || (c == '.' && i + 1 < s.size() && isdigit((unsigned char) s[i + 1]));
                if(sign || digit)
                {
                    size_t j = i + (sign ? 1 : 0);
                    while(j < s.size() && isdigit((unsigned char) s[j])) j++;
                    if(j < s.size() && s[j] == '.' && j + 1 < s.size() && isdigit((unsigned char) s[j + 1]))
                    {
                        j++;
                        while(j < s.size() && isdigit((unsigned char) s[j])) j++;
                    }
                    if(j + 1 < s.size() && (s[j] == 'e' || s[j] == 'E'))
                    {
                        size_t k = j + 1;
                        if(k < s.size() && (s[k] == '-' || s[k] == '+')) k++;
                        if(k < s.size() && isdigit((unsigned char) s[k]))
                        {
                            while(k < s.size() && isdigit((unsigned char) s[k])) k++;
                            j = k;
                        }
                    }
                    written_number n;
                    n.value = atof(s.substr(i, j - i).c_str());
                    size_t u = j;
                    if(u < s.size() && s[u] == '%') u++;
                    else
                        while(u < s.size() && isalpha((unsigned char) s[u])) u++;
                    n.unit = s.substr(j, u - j);
                    for(auto& ch : n.unit) ch = (char) tolower((unsigned char) ch);
                    nums.push_back(n);
                    skeleton += '\x01';
                    i = u;
                    continue;
                }
                if(ident(c) || c == '#')
                {
                    size_t j = i + 1;
                    while(j < s.size() && ident(s[j])) j++;
                    skeleton.append(s, i, j - i);
                    i = j;
                    continue;
                }
                skeleton += c;
                i++;
            }
            return skeleton;
        }

        // as printf's %.6g (to_chars with a precision is specified so), without the locale and format parsing
        std::string number_text(double v)
        {
            char buf[64];
            auto r = std::to_chars(buf, buf + sizeof(buf), std::abs(v) < 1e-9 ? 0.0 : v, std::chars_format::general, 6);
            return std::string(buf, r.ptr);
        }

        bool written_color(const std::string& value, document_container* container, web_color& out)
        {
            css_token_vector tokens = normalize(value, f_componentize);
            const css_token* tok    = nullptr;
            for(const auto& t : tokens)
            {
                if(t.type == WHITESPACE) continue;
                if(tok) return false;
                tok = &t;
            }
            return tok && parse_color(*tok, out, container) && !out.is_current_color;
        }

        const char* initial_text(const std::string& name)
        {
            static const std::map<std::string, const char*> values = {
                {"word-spacing", "0px"}, {"letter-spacing", "0px"}, {"text-indent", "0px"}, {"order", "0"},
                {"border-image-width", "1"}, {"border-image-outset", "0"}, {"border-image-slice", "100%"},
                {"font-size", "16px"}, {"tab-size", "8"}, {"border-top-width", "3px"}, {"border-right-width", "3px"},
                {"border-bottom-width", "3px"}, {"border-left-width", "3px"}, {"outline-width", "3px"},
                {"outline-offset", "0px"}, {"column-rule-width", "3px"}, {"background-position", "0% 0%"},
                {"background-position-x", "0%"}, {"background-position-y", "0%"}, {"transform-origin", "50% 50%"},
                {"perspective-origin", "50% 50%"}, {"stroke-dashoffset", "0px"}, {"stroke-width", "1px"},
                {"fill-opacity", "1"}, {"stroke-opacity", "1"}, {"flood-opacity", "1"}, {"stop-opacity", "1"},
                {"font-weight", "400"}, {"font-stretch", "100%"}, {"border-top-left-radius", "0px"},
                {"border-top-right-radius", "0px"}, {"border-bottom-right-radius", "0px"},
                {"border-bottom-left-radius", "0px"}, {"border-radius", "0px"}, {"shape-margin", "0px"},
                {"text-underline-offset", "auto"}, {"vertical-align", "baseline"}, {"z-index", "auto"},
                {"column-count", "auto"}, {"column-width", "auto"}, {"perspective", "none"}, {"line-height", "normal"},
                {"background-size", "auto"}, {"text-shadow", "none"}, {"filter", "none"}, {"backdrop-filter", "none"},
                {"clip-path", "none"}, {"r", "0px"}, {"cx", "0px"}, {"cy", "0px"}, {"x", "0px"}, {"y", "0px"},
                {"rx", "auto"}, {"ry", "auto"}};
            auto it = values.find(name);
            return it == values.end() ? nullptr : it->second;
        }

        bool inherited_property(const std::string& name)
        {
            static const char* names[] = {"word-spacing", "letter-spacing", "text-indent", "font-size", "line-height",
                                          "tab-size", "font-weight", "font-stretch", "text-shadow", "fill-opacity",
                                          "stroke-opacity", "stroke-width", "stroke-dashoffset", "fill", "stroke",
                                          "orphans", "widows", "text-underline-offset", "font-variation-settings",
                                          "text-emphasis-color", "caret-color", "-webkit-text-stroke-color",
                                          "-webkit-text-fill-color", "font-size-adjust", "quotes", "text-align"};
            for(const char* n : names)
            {
                if(name == n) return true;
            }
            return false;
        }

        std::string underlying_text(const html_tag* el, string_id name);

        // v as written for name on el; empty if unknown here
        std::string value_text(const html_tag* el, string_id name, const property_value* v)
        {
            if(!v) return "";
            if(v->is<invalid>() || v->is<inherit>() || v->is<unset>() || v->is<initial>())
            {
                const std::string& n = _s(name);
                if(!v->is<initial>() && (v->is<inherit>() || inherited_property(n)))
                {
                    for(auto p = el->parent(); p; p = p->parent())
                    {
                        auto tag = p->as_html_tag();
                        if(!tag) continue;
                        const property_value* pv = tag->underlying_property(name);
                        if(pv && !pv->is<invalid>() && !pv->is<inherit>() && !pv->is<unset>()) return underlying_text(&*tag, name);
                    }
                }
                const char* init = initial_text(n);
                return init ? init : "";
            }
            auto length = [](const css_length& l) -> std::string {
                if(l.is_predefined()) return "";
                if(l.calc()) return "calc" + l.calc()->to_string();
                return number_text(l.val()) + (l.units() == css_units_none ? std::string() : std::string(css_values(css_units_strings).value_by_index(l.units())));
            };
            if(v->is<css_length>()) return length(v->get<css_length>());
            if(v->is<float>()) return number_text(v->get<float>());
            if(v->is<length_vector>())
            {
                std::string out;
                for(const auto& l : v->get<length_vector>())
                {
                    std::string s = length(l);
                    if(s.empty()) return "";
                    out += (out.empty() ? "" : " ") + s;
                }
                return out;
            }
            if(v->is<web_color>())
            {
                const web_color& c = v->get<web_color>();
                if(c.is_current_color) return "";
                return "rgba(" + std::to_string(c.red) + ", " + std::to_string(c.green) + ", " + std::to_string(c.blue) + ", " + number_text(c.alpha / 255.0) + ")";
            }
            // the declaration lost its spaces: "1 2 3 4" was "1234"
            if(v->is<css_token_vector>()) return trim(get_repr(v->get<css_token_vector>(), 0, -1, true));
            const std::string& n = _s(name);
            if(v->is<int>() && (n == "order" || n == "column-count" || n == "orphans" || n == "widows")) return std::to_string(v->get<int>());
            return "";
        }

        // rgb()/rgba() normalized so they interpolate number by number
        std::string canonical_rgb(const std::string& s)
        {
            std::vector<written_number> nums;
            std::string                 sk = scan_numbers(s, nums);
            std::erase(sk, ' ');
            for(auto& c : sk) c = (char) tolower((unsigned char) c);
            const bool rgb3 = sk == "rgb(,,)" || sk == "rgba(,,)";
            const bool rgb4 = sk == "rgb(,,,)" || sk == "rgba(,,,)";
            if(!rgb3 && !rgb4) return s;
            for(int i = 0; i < 3; i++)
            {
                if(!nums[i].unit.empty()) return s;
            }
            double alpha = rgb4 ? nums[3].value / (nums[3].unit == "%" ? 100.0 : 1.0) : 1.0;
            return "rgba(" + number_text(nums[0].value) + ", " + number_text(nums[1].value) + ", " + number_text(nums[2].value) +
                   ", " + number_text(alpha) + ")";
        }

        // numbers in the same places interpolate, colors mix, the rest flips at the midpoint
        std::string mix_written(const std::string& name, const std::string& a0, const std::string& b0, double t,
                                document_container* container)
        {
            if(a0 == b0) return a0;
            const std::string a = canonical_rgb(a0), b = canonical_rgb(b0);
            std::vector<written_number> na, nb;
            const std::string           sa = scan_numbers(a, na), sb = scan_numbers(b, nb);
            if(sa != sb || na.size() != nb.size() || na.empty())
            {
                web_color ca, cb;
                if(written_color(a, container, ca) && written_color(b, container, cb))
                {
                    auto ch = [&](int x, int y) { return number_text(std::max(0.0, std::min(255.0, std::round(lerp(x, y, t))))); };
                    return "rgba(" + ch(ca.red, cb.red) + ", " + ch(ca.green, cb.green) + ", " + ch(ca.blue, cb.blue) + ", " +
                           number_text(std::max(0.0, std::min(1.0, lerp(ca.alpha / 255.0, cb.alpha / 255.0, t)))) + ")";
                }
                return t < 0.5 ? a0 : b0;
            }
            static const char* non_negative[] = {"font-size", "line-height", "outline-width", "column-width", "column-rule-width",
                                                 "stroke-width", "perspective", "background-size", "tab-size", "border-image-outset",
                                                 "border-image-width", "border-width", "border-top-width", "border-right-width",
                                                 "border-bottom-width", "border-left-width", "flex-grow", "flex-shrink"};
            bool positive = name.contains("radius");
            for(const char* n : non_negative) positive = positive || name == n;
            const bool integer = name == "z-index" || name == "order" || name == "column-count" || name == "orphans" || name == "widows";
            const bool rgb     = sa.starts_with("rgb(") || sa.starts_with("rgba(");
            std::string out;
            size_t      n = 0;
            for(char c : sa)
            {
                if(c != '\x01')
                {
                    out += c;
                    continue;
                }
                const written_number &x = na[n], &y = nb[n];
                std::string unit = x.unit == y.unit ? x.unit : x.unit.empty() && x.value == 0 ? y.unit : y.unit.empty() && y.value == 0 ? x.unit : "";
                if(x.unit != y.unit && unit.empty())
                {
                    // different units mix in calc(); a number and a dimension don't
                    if(x.unit.empty() || y.unit.empty()) return t < 0.5 ? a0 : b0;
                    out += "calc(" + number_text(x.value * (1 - t)) + x.unit + " + " + number_text(y.value * t) + y.unit + ")";
                    n++;
                    continue;
                }
                double v = lerp(x.value, y.value, t);
                if(positive) v = std::max(0.0, v);
                if(integer) v = std::round(v);
                if(rgb && n < 3 && unit.empty()) v = std::max(0.0, std::min(255.0, std::round(v)));
                if(rgb && n == 3 && unit.empty()) v = std::max(0.0, std::min(1.0, v));
                out += number_text(v) + unit;
                n++;
            }
            return out;
        }

        // "a b" -> "a b a b": the four sides of a box value; other text as it is
        std::string four_sides(const std::string& text)
        {
            std::vector<std::string> items;
            int                      depth = 0;
            std::string              cur;
            for(char c : text)
            {
                if(c == '(') depth++;
                else if(c == ')') depth--;
                if(c == ' ' && depth == 0)
                {
                    if(!cur.empty()) items.push_back(cur);
                    cur.clear();
                } else cur += c;
            }
            if(!cur.empty()) items.push_back(cur);
            if(items.empty() || items.size() > 3) return text;
            if(items.size() == 1) items.push_back(items[0]);
            if(items.size() == 2) items.push_back(items[0]);
            items.push_back(items[1]);
            return items[0] + " " + items[1] + " " + items[2] + " " + items[3];
        }

        // The value added to the underlying one, number by number where both have the same form; the value alone where
        // they don't, or for a color
        std::string add_written(const std::string& value, const std::string& underlying)
        {
            std::vector<written_number> na, nb;
            const std::string           sa = scan_numbers(value, na), sb = scan_numbers(underlying, nb);
            if(sa != sb || na.size() != nb.size() || na.empty() || sa.starts_with("rgb") || sa.contains('#')) return value;
            std::string out;
            size_t      n = 0;
            for(char c : sa)
            {
                if(c != '\x01')
                {
                    out += c;
                    continue;
                }
                const written_number &x = na[n], &y = nb[n];
                if(x.unit != y.unit && !(x.value == 0 && x.unit.empty()) && !(y.value == 0 && y.unit.empty())) return value;
                out += number_text(x.value + y.value) + (x.unit.empty() ? y.unit : x.unit);
                n++;
            }
            return out;
        }

        double transition_progress(double start, double delay, double duration,
                                   const easing_function& easing, double now)
        {
            if(start < 0 || duration <= 0) return 0;
            double t = (now - start - delay) / duration;
            return easing.apply(std::max(0.0, std::min(1.0, t)));
        }
    } // namespace

    void element_animations::get_value(const css_properties& css, int prop, anim_value& out)
    {
        if(ap_is_length(prop))
        {
            out.length = *length_field(css, prop);
            // The field may hold the used length of a calc-size().
            if(prop <= ap_max_height && css.calc_size(size_slot(prop)).is_calc_size()) out.length = css.calc_size(size_slot(prop));
            return;
        }
        switch(prop)
        {
        case ap_opacity:
            out.number = css.m_opacity;
            break;
        case ap_transform:
            out.transform = css.g_xform().m_transform;
            break;
        case ap_color:
            out.color = css.g_text().m_color;
            break;
        case ap_background_color:
            out.color = css.g_paint().m_bg.m_color;
            break;
        case ap_border_top_color:
            out.color = css.g_box().m_css_borders.top.color;
            break;
        case ap_border_right_color:
            out.color = css.g_box().m_css_borders.right.color;
            break;
        case ap_border_bottom_color:
            out.color = css.g_box().m_css_borders.bottom.color;
            break;
        case ap_border_left_color:
            out.color = css.g_box().m_css_borders.left.color;
            break;
        case ap_box_shadow:
            out.shadows = css.g_paint().m_box_shadows;
            break;
        case ap_visibility:
            out.number = static_cast<float>(css.g_text().m_visibility);
            break;
        case ap_flex_grow:
            out.number = css.m_flex_grow;
            break;
        case ap_flex_shrink:
            out.number = css.m_flex_shrink;
            break;
        }
    }

    bool element_animations::set_value(css_properties& css, int prop, const anim_value& value)
    {
        anim_value current;
        get_value(css, prop, current);
        if(values_equal(prop, current, value)) return false;
        if(ap_is_length(prop))
        {
            if(prop <= ap_max_height)
            {
                css.set_calc_size(size_slot(prop), value.length);
                if(value.length.is_calc_size())
                {
                    *length_field(css, prop) = css_length::predef_value(value.length.size_basis());
                    return true;
                }
            }
            *length_field(css, prop) = value.length;
            return true;
        }
        switch(prop)
        {
        case ap_opacity:
            css.m_opacity = value.number;
            break;
        case ap_transform:
            css.g_xform().m_transform = value.transform;
            break;
        case ap_color:
            css.g_text().m_color = value.color;
            break;
        case ap_background_color:
            css.g_paint().m_bg.m_color = value.color;
            break;
        case ap_border_top_color:
            css.g_box().m_css_borders.top.color = value.color;
            break;
        case ap_border_right_color:
            css.g_box().m_css_borders.right.color = value.color;
            break;
        case ap_border_bottom_color:
            css.g_box().m_css_borders.bottom.color = value.color;
            break;
        case ap_border_left_color:
            css.g_box().m_css_borders.left.color = value.color;
            break;
        case ap_box_shadow:
            css.g_paint().m_box_shadows = value.shadows;
            break;
        case ap_visibility:
            css.g_text().m_visibility = static_cast<visibility>(static_cast<int>(value.number));
            break;
        case ap_flex_grow:
            css.m_flex_grow = value.number;
            break;
        case ap_flex_shrink:
            css.m_flex_shrink = value.number;
            break;
        }
        return true;
    }

    int element_animations::size_slot(int prop)
    {
        switch(prop)
        {
        case ap_width: return 0;
        case ap_height: return 1;
        case ap_min_width: return 2;
        case ap_min_height: return 3;
        case ap_max_width: return 4;
        default: return 5;
        }
    }

    css_length* element_animations::length_field(css_properties& css, int prop)
    {
        css.g_box(); // make the box group private so writes touch no other style
        return const_cast<css_length*>(length_field(static_cast<const css_properties&>(css), prop));
    }

    const css_length* element_animations::length_field(const css_properties& css, int prop)
    {
        switch(prop)
        {
        case ap_width: return &css.g_box().m_css_width;
        case ap_height: return &css.g_box().m_css_height;
        case ap_min_width: return &css.g_box().m_css_min_width;
        case ap_min_height: return &css.g_box().m_css_min_height;
        case ap_max_width: return &css.g_box().m_css_max_width;
        case ap_max_height: return &css.g_box().m_css_max_height;
        case ap_left: return &css.g_box().m_css_offsets.left;
        case ap_right: return &css.g_box().m_css_offsets.right;
        case ap_top: return &css.g_box().m_css_offsets.top;
        case ap_bottom: return &css.g_box().m_css_offsets.bottom;
        case ap_margin_left: return &css.g_box().m_css_margins.left;
        case ap_margin_right: return &css.g_box().m_css_margins.right;
        case ap_margin_top: return &css.g_box().m_css_margins.top;
        case ap_margin_bottom: return &css.g_box().m_css_margins.bottom;
        case ap_padding_left: return &css.g_box().m_css_padding.left;
        case ap_padding_right: return &css.g_box().m_css_padding.right;
        case ap_padding_top: return &css.g_box().m_css_padding.top;
        case ap_padding_bottom: return &css.g_box().m_css_padding.bottom;
        case ap_row_gap: return &css.m_row_gap;
        case ap_flex_basis: return &css.m_flex_basis;
        default: return &css.m_column_gap;
        }
    }

    void element_animations::snapshot(const css_properties& css, anim_value* values)
    {
        for(int p = 0; p < ap_count; p++)
        {
            get_value(css, p, values[p]);
        }
    }

    size element_animations::border_box_size(const html_tag* el)
    {
        for(const auto& weak_ri : el->m_renders)
        {
            if(auto ri = weak_ri.lock())
            {
                position pos  = ri->pos();
                pos          += ri->get_paddings();
                pos          += ri->get_borders();
                return {pos.width, pos.height};
            }
        }
        return {};
    }

    bool element_animations::keyframe_value(const html_tag* el, const style& st, int prop, anim_value& out) const
    {
        const css_properties& css = el->css();
        auto                  doc = el->get_document();
        if(ap_is_length(prop))
        {
            static const string_id names[] = {_width_, _height_, _min_width_, _min_height_, _max_width_, _max_height_,
                                              _left_, _right_, _top_, _bottom_,
                                              _margin_left_, _margin_right_, _margin_top_, _margin_bottom_,
                                              _padding_left_, _padding_right_, _padding_top_, _padding_bottom_,
                                              _row_gap_, _column_gap_, _flex_basis_};
            // In a keyframe a logical size is kept as it was written.
            auto logical = [&]() -> const property_value& {
                static const string_id sizes[] = {_inline_size_, _block_size_, _min_inline_size_, _min_block_size_, _max_inline_size_, _max_block_size_};
                const int i = prop - ap_width;
                const bool vertical = css.get_writing_mode() != writing_mode_horizontal_tb;
                if(i >= 6 || !st.get_property(names[i]).is<invalid>()) return st.get_property(names[i]);
                return st.get_property(sizes[vertical ? i ^ 1 : i]);
            };
            const property_value& v = logical();
            if(v.is<initial>() || v.is<unset>())
            {
                const bool zero = prop >= ap_margin_left && prop != ap_flex_basis;
                out.length      = zero ? css_length(0, css_units_px) : css_length::predef_value(prop == ap_flex_basis ? flex_basis_auto : 0);
                return true;
            }
            if(v.is<inherit>())
            {
                auto parent = el->parent();
                if(!parent) return false;
                get_value(parent->css(), prop, out);
                return true;
            }
            if(!v.is<css_length>()) return false;
            out.length = v.get<css_length>();
            doc->cvt_units(out.length, css.g_text().m_font_metrics, 0_px);
            return true;
        }
        auto color_value = [&](string_id name, web_color current) {
            const property_value& v = st.get_property(name);
            if(!v.is<web_color>()) return false;
            out.color = v.get<web_color>();
            if(out.color.is_current_color) out.color = current;
            return true;
        };
        switch(prop)
        {
        case ap_opacity:
            {
                const property_value& v = st.get_property(_opacity_);
                if(!v.is<float>()) return false;
                out.number = v.get<float>();
                return true;
            }
        case ap_visibility:
            {
                const property_value& v = st.get_property(_visibility_);
                if(!v.is<int>()) return false;
                out.number = static_cast<float>(v.get<int>());
                return true;
            }
        case ap_flex_grow:
        case ap_flex_shrink:
            {
                const property_value& v = st.get_property(prop == ap_flex_grow ? _flex_grow_ : _flex_shrink_);
                if(v.is<initial>() || v.is<unset>())
                {
                    out.number = prop == ap_flex_grow ? 0.f : 1.f;
                    return true;
                }
                if(v.is<inherit>())
                {
                    auto parent = el->parent();
                    if(!parent) return false;
                    get_value(parent->css(), prop, out);
                    return true;
                }
                if(!v.is<float>()) return false;
                out.number = v.get<float>();
                return true;
            }
        case ap_color:
            {
                auto parent = el->parent();
                return color_value(_color_, parent ? parent->css().get_color() : web_color::black);
            }
        case ap_background_color:
            return color_value(_background_color_, css.g_text().m_color);
        case ap_border_top_color:
            return color_value(_border_top_color_, css.g_text().m_color);
        case ap_border_right_color:
            return color_value(_border_right_color_, css.g_text().m_color);
        case ap_border_bottom_color:
            return color_value(_border_bottom_color_, css.g_text().m_color);
        case ap_border_left_color:
            return color_value(_border_left_color_, css.g_text().m_color);
        case ap_transform:
            {
                const string_id         names[4] = {_translate_, _rotate_, _scale_, _transform_};
                const css_token_vector* values[4] = {&css.g_xform().m_translate_tokens, &css.g_xform().m_rotate_tokens,
                                                     &css.g_xform().m_scale_tokens, &css.g_xform().m_transform_tokens};
                bool                    found     = false;
                for(int i = 0; i < 4; i++)
                {
                    const property_value& v = st.get_property(names[i]);
                    if(v.is<css_token_vector>())
                    {
                        values[i] = &v.get<css_token_vector>();
                        found     = true;
                    }
                }
                if(!found) return false;
                css_token_vector all;
                for(int i = 0; i < 4; i++)
                {
                    if(i == 3 && values[i]->size() == 1 && (*values[i])[0].ident() == "none") continue;
                    all.insert(all.end(), values[i]->begin(), values[i]->end());
                }
                out.transform.clear();
                if(!all.empty() && !parse_transform(all, out.transform)) return false;
                for(auto& fn : out.transform)
                {
                    doc->cvt_units(fn.tx, css.g_text().m_font_metrics, 0_px);
                    doc->cvt_units(fn.ty, css.g_text().m_font_metrics, 0_px);
                }
                return true;
            }
        case ap_box_shadow:
            {
                const property_value& v = st.get_property(_box_shadow_);
                if(!v.is<css_token_vector>()) return false;
                out.shadows.clear();
                if(!parse_box_shadows(v.get<css_token_vector>(), doc->container(), out.shadows)) return false;
                for(auto& sh : out.shadows)
                {
                    doc->cvt_units(sh.x, css.g_text().m_font_metrics, 0_px);
                    doc->cvt_units(sh.y, css.g_text().m_font_metrics, 0_px);
                    doc->cvt_units(sh.blur, css.g_text().m_font_metrics, 0_px);
                    doc->cvt_units(sh.spread, css.g_text().m_font_metrics, 0_px);
                    if(sh.color.is_current_color) sh.color = css.g_text().m_color;
                }
                return true;
            }
        }
        return false;
    }

    bool element_animations::custom_base(const html_tag* el, string_id name, css_token_vector& out)
    {
        // without the element's own animated values; an inherited one is the base
        auto*                                 tag = const_cast<html_tag*>(el);
        std::map<string_id, css_token_vector> saved;
        tag->animated_vars_w().swap(saved);
        bool ok = el->get_custom_property(name, out);
        tag->animated_vars_w().swap(saved);
        return ok;
    }

    namespace
    {
        // the tree of the declaration that set animation-name: the @keyframes it names are looked up there first
        // (css-scoping, tree-scoped names)
        int keyframes_tree(const html_tag* el)
        {
            switch(el->cascaded_property(_animation_name_).m_context)
            {
            case context_host:
                return el->shadow_scope();
            case context_slot:
                if(auto slot = el->parent()) return slot->tree_scope();
                break;
            case context_part:
            {
                // the tree of the host whose shadow tree the part is in
                const int own = el->tree_scope();
                for(auto host = el->parent(); host; host = host->parent())
                {
                    if(host->shadow_scope() == own) return host->tree_scope();
                }
                return 0;
            }
            case context_own:
                break;
            }
            return el->tree_scope();
        }
    }

    void element_animations::compute_tracks(html_tag* el, animation_state& anim) const
    {
        for(auto& track : anim.tracks)
            track.clear();
        anim.custom_tracks.clear();
        anim.written_tracks.clear();
        auto doc = el->get_document();
        for(const auto& frame : anim.rule->frames)
        {
            style st = *frame.declarations;
            st.subst_vars(el);
            // a keyframe's easing applies until the next keyframe
            easing_function         easing = anim.def.easing;
            const property_value&   tf     = st.get_property(_animation_timing_function_);
            if(tf.is<css_token_vector>())
            {
                for(const auto& tok : tf.get<css_token_vector>())
                {
                    if(parse_easing_function(tok, easing)) break;
                }
            }
            int                   composite = anim.def.composite;
            const property_value& comp      = st.get_property(_animation_composition_);
            if(comp.is<css_token_vector>())
            {
                for(const auto& tok : comp.get<css_token_vector>())
                {
                    if(tok.type == IDENT) composite = animation_composite(tok.ident());
                }
            }
            if(frame.written)
            {
                for(const auto& [name, value] : *frame.written)
                {
                    if(not_animatable(name) || animated_as_value(name)) continue;
                    auto& track = anim.written_tracks[_id(name)];
                    written_point pt;
                    pt.offset = frame.offset;
                    pt.value  = value;
                    pt.easing    = easing;
                    pt.composite = composite;
                    if(!track.empty() && track.back().offset == frame.offset) track.back() = pt;
                    else track.push_back(pt);
                }
            }
            // registered custom properties interpolate; others are discrete
            st.for_each_custom([&](string_id name, const css_token_vector& value) {
                custom_point pt;
                pt.offset = frame.offset;
                pt.easing = easing;
                const registered_property* reg = doc ? doc->get_registered_property(name) : nullptr;
                if(reg && reg->kind != registered_property::k_any)
                {
                    if(!parse_typed_value(value, reg->kind, pt.value, doc.get(), el->css().get_font_metrics())) return;
                } else
                {
                    pt.tokens = value;
                }
                auto& track = anim.custom_tracks[name];
                if(!track.empty() && track.back().offset == frame.offset) track.back() = pt;
                else track.push_back(pt);
            });
            for(int p = 0; p < ap_count; p++)
            {
                anim_value value;
                if(!keyframe_value(el, st, p, value)) continue;
                auto& track = anim.tracks[p];
                if(!track.empty() && track.back().offset == frame.offset)
                {
                    track.back().value     = value;
                    track.back().easing    = easing;
                    track.back().composite = composite;
                } else
                {
                    track.push_back({frame.offset, value, easing, composite});
                }
            }
        }
        for(auto& [name, track] : anim.custom_tracks)
        {
            if(track.empty()) continue;
            custom_point base;
            base.easing                    = anim.def.easing;
            const registered_property* reg = doc ? doc->get_registered_property(name) : nullptr;
            css_token_vector           tokens;
            bool                       has = custom_base(el, name, tokens);
            if(reg && reg->kind != registered_property::k_any)
            {
                if(!has || !parse_typed_value(tokens, reg->kind, base.value, doc.get(), el->css().get_font_metrics()))
                {
                    base.value = track.front().offset > 0 ? track.front().value : track.back().value;
                }
            } else if(has)
            {
                base.tokens = tokens;
            }
            if(track.front().offset > 0)
            {
                base.offset = 0;
                track.insert(track.begin(), base);
            }
            if(track.back().offset < 1)
            {
                base.offset = 1;
                track.push_back(base);
            }
        }
        for(int p = 0; p < ap_count; p++)
        {
            auto& track = anim.tracks[p];
            if(track.empty()) continue;
            if(track.front().offset > 0) track.insert(track.begin(), {0, m_base[p], anim.def.easing, 2});
            if(track.back().offset < 1) track.push_back({1, m_base[p], anim.def.easing, 2});
        }
    }

    void element_animations::style_changed(html_tag* el, const anim_value* old_values, double now, const css_properties* old_css)
    {
        const bool had_old = old_values || old_css;
        anim_value read_old;
        auto       old = [&](int p) -> const anim_value& {
            if(old_values) return old_values[p];
            get_value(*old_css, p, read_old);
            return read_old;
        };
        t_size_keywords = el->css().extra().interpolate_size == 1;
        m_owner = el;
        const css_properties& css          = el->css();
        bool                  not_displayed = css.get_display() == display_none;

        anim_value new_base[ap_count];
        snapshot(css, new_base);

        if(not_displayed || !had_old)
        {
            m_transitions.clear();
        } else
        {
            const auto& defs = css.get_transitions();
            uint64_t    small[8];
            std::vector<uint64_t> large;
            uint64_t*   masks   = defs.size() <= 8 ? small : (large.resize(defs.size()), large.data());
            uint64_t    covered = 0;
            for(size_t i = 0; i < defs.size(); i++) covered |= masks[i] = transition_mask(defs[i].property);
            for(int p = 0; p < ap_count; p++)
            {
                // neither a transition for it nor one running
                if(!(covered >> p & 1) && m_transitions.empty()) continue;
                const css_transition* def = nullptr;
                for(size_t i = 0; i < defs.size(); i++)
                {
                    if(masks[i] >> p & 1) def = &defs[i];
                }
                auto running = std::find_if(m_transitions.begin(), m_transitions.end(),
                                            [p](const transition_state& tr) { return tr.property == p; });
                if(running != m_transitions.end())
                {
                    if(values_equal(p, running->to, new_base[p])) continue;
                    if(!def)
                    {
                        m_transitions.erase(running);
                        continue;
                    }
                } else if(!def || values_equal(p, m_has_base ? m_base[p] : old(p), new_base[p]))
                {
                    continue;
                }
                if(ap_is_length(p) && !def->allow_discrete && !lengths_interpolable(old(p).length, new_base[p].length, p))
                {
                    if(running != m_transitions.end()) m_transitions.erase(running);
                    continue;
                }
                transition_state tr;
                tr.property                 = p;
                tr.from                     = old(p);
                tr.to                       = new_base[p];
                tr.duration                 = def->duration;
                tr.delay                    = def->delay;
                tr.easing                   = def->easing;
                tr.reversing_adjusted_start = tr.from;
                // reversing a running transition shortens it
                if(running != m_transitions.end() &&
                   values_equal(p, running->reversing_adjusted_start, new_base[p]))
                {
                    double progress =
                        transition_progress(running->start, running->delay, running->duration,
                                            running->easing, now);
                    tr.reversing_factor = std::max(
                        0.0, std::min(1.0, progress * running->reversing_factor + (1 - running->reversing_factor)));
                    tr.duration *= tr.reversing_factor;
                    if(tr.delay < 0) tr.delay *= tr.reversing_factor;
                    tr.reversing_adjusted_start = running->to;
                }
                // a read in this task already sees it past its start
                if(tr.delay < 0) tr.start = now;
                if(running != m_transitions.end())
                {
                    *running = tr;
                } else
                {
                    m_transitions.push_back(tr);
                }
            }
        }

        for(int p = 0; p < ap_count; p++)
        {
            m_base[p] = new_base[p];
        }
        m_has_base = true;

        // an animation keeps running as long as its name stays
        std::vector<animation_state> animations;
        if(!not_displayed)
        {
            int names_tree = -1;
            for(const auto& def : css.get_animations())
            {
                if(def.name.empty()) continue;
                if(names_tree < 0) names_tree = keyframes_tree(el);
                auto rule = el->get_document()->get_keyframes(def.name, names_tree);
                if(!rule) continue;
                animation_state anim;
                auto            it = std::find_if(m_animations.begin(), m_animations.end(),
                                                  [&](const animation_state& a) { return a.def.name == def.name; });
                if(it != m_animations.end())
                {
                    anim = std::move(*it);
                    m_animations.erase(it);
                    if(anim.start >= 0)
                    {
                        if(def.paused && !anim.def.paused)
                        {
                            anim.pause_time = now;
                        } else if(!def.paused && anim.def.paused && anim.pause_time >= 0)
                        {
                            anim.start      += now - anim.pause_time;
                            anim.pause_time  = -1;
                        }
                    }
                }
                anim.def  = def;
                anim.rule = rule;
                compute_tracks(el, anim);
                animations.push_back(std::move(anim));
            }
        }
        // script animations stay but their em, currentcolor and inherit follow the style
        for(auto& anim : m_animations)
        {
            if(!anim.script_id) continue;
            compute_tracks(el, anim);
            animations.push_back(std::move(anim));
        }
        m_animations = std::move(animations);
        if(not_displayed || !had_old)
        {
            m_custom_transitions.clear();
            m_custom_base.clear();
        }
        if(!not_displayed) custom_transitions_changed(el, now);
    }

    namespace
    {
        bool typed_equal(const typed_value& a, const typed_value& b)
        {
            return a.kind == b.kind && a.number == b.number && a.percent == b.percent && a.color == b.color;
        }

        std::string tokens_text(const css_token_vector& tokens)
        {
            std::string ret;
            for(const auto& t : tokens) ret += t.get_repr(true);
            return ret;
        }
    } // namespace

    void element_animations::custom_transitions_changed(html_tag* el, double now)
    {
        auto doc = el->get_document();
        if(!doc) return;
        const auto&            defs = el->css().get_transitions();
        bool                   all  = false;
        std::vector<string_id> names;
        for(const auto& d : defs)
        {
            if(d.property == "all") all = true;
            else if(d.property.size() > 2 && d.property[0] == '-' && d.property[1] == '-') names.push_back(_id(d.property));
        }
        if(all)
        {
            for(const auto& reg : doc->registered_properties()) names.push_back(reg.first);
        }
        std::erase_if(m_custom_transitions, [&](const custom_transition& tr) {
                                                      return !std::ranges::contains(names, tr.name);
                                                  });
        for(string_id name : names)
        {
            const registered_property* reg = doc->get_registered_property(name);
            if(!reg || reg->kind == registered_property::k_any) continue;
            css_token_vector tokens;
            typed_value      value;
            if(!custom_base(el, name, tokens) ||
               !parse_typed_value(tokens, reg->kind, value, doc.get(), el->css().get_font_metrics()))
            {
                m_custom_base.erase(name);
                continue;
            }
            auto old = m_custom_base.find(name);
            if(old != m_custom_base.end() && !typed_equal(old->second, value))
            {
                const css_transition* def = nullptr;
                for(const auto& d : defs)
                {
                    if(d.property == "all" || _id(d.property) == name) def = &d;
                }
                auto running = std::find_if(m_custom_transitions.begin(), m_custom_transitions.end(),
                                            [&](const custom_transition& tr) { return tr.name == name; });
                bool same_target = running != m_custom_transitions.end() && typed_equal(running->to, value);
                if(def && def->duration > 0 && !same_target)
                {
                    custom_transition tr;
                    tr.name     = name;
                    tr.from     = old->second;
                    tr.to       = value;
                    tr.duration = def->duration;
                    tr.delay    = def->delay;
                    tr.easing   = def->easing;
                    // Start from the value shown now.
                    if(running != m_custom_transitions.end())
                    {
                        double t = running->start < 0 ? 0 : now - running->start - running->delay;
                        if(t > 0 && running->duration > 0)
                        {
                            tr.from = interpolate_typed(running->from, running->to,
                                                        running->easing.apply(std::min(1.0, t / running->duration)));
                        } else
                        {
                            tr.from = running->from;
                        }
                        *running = tr;
                    } else
                    {
                        m_custom_transitions.push_back(tr);
                    }
                } else if(!def && running != m_custom_transitions.end())
                {
                    m_custom_transitions.erase(running);
                }
            }
            m_custom_base[name] = value;
        }
    }

    void element_animations::start_pending(double now)
    {
        for(auto& tr : m_transitions)
        {
            if(tr.start < 0) tr.start = now;
        }
        for(auto& tr : m_custom_transitions)
        {
            if(tr.start < 0) tr.start = now;
        }
        for(auto& anim : m_animations)
        {
            if(anim.start < 0)
            {
                anim.start = now;
                if(anim.def.paused) anim.pause_time = now;
            }
        }
    }

    bool element_animations::animation_value(const animation_state& anim, int prop, double now, size box,
                                             const anim_value& underlying, anim_value& out) const
    {
        const auto& track = anim.tracks[prop];
        double      progress;
        if(!animation_progress(anim, now, progress)) return false;
        size_t i = 0;
        while(i + 2 < track.size() && track[i + 1].offset <= progress)
            i++;
        const track_point& k1   = track[i];
        const track_point& k2   = track[i + 1];
        double             span = k2.offset - k1.offset;
        double             t    = span > 0 ? (progress - k1.offset) / span : 1;
        if(!k1.composite && !k2.composite)
        {
            out = interpolate(prop, k1.value, k2.value, k1.easing.apply(t), box);
            return true;
        }
        auto composed = [&](const track_point& k) {
            return k.composite == 2 ? underlying : k.composite == 1 ? add_value(prop, underlying, k.value) : k.value;
        };
        t_keep_size = k1.composite == 1 || k2.composite == 1;
        out         = interpolate(prop, composed(k1), composed(k2), k1.easing.apply(t), box);
        t_keep_size = false;
        return true;
    }

    bool element_animations::has_scroll_timelines() const
    {
        for(const auto& anim : m_animations)
        {
            if(anim.def.scroll_driven()) return true;
        }
        return false;
    }

    namespace
    {
        bool is_scroll_container(const element* el)
        {
            int o = el->css().get_overflow();
            return o == overflow_auto || o == overflow_scroll || o == overflow_hidden;
        }

        // scroller nullptr means the viewport
        struct scroller_state
        {
            double pos = 0, max = 0, size = 0, origin = 0;
        };
        bool scroller_of(const element* scroller, const document& doc, bool vertical, scroller_state& out)
        {
            if(!scroller)
            {
                position vp;
                doc.container()->get_viewport(vp);
                out.pos    = vertical ? (double) vp.y : (double) vp.x;
                out.size   = vertical ? (double) vp.height : (double) vp.width;
                double doc_size = vertical ? (double) doc.height() : (double) doc.width();
                out.max    = std::max(0.0, doc_size - out.size);
                out.origin = 0;
                return true;
            }
            auto ri = const_cast<element*>(scroller)->get_render_item();
            if(!ri) return false;
            position    p   = ri->get_placement();
            const auto& pad = ri->get_paddings();
            out.size   = vertical ? (double) (p.height + pad.height()) : (double) (p.width + pad.width());
            out.origin = vertical ? (double) (p.y - pad.top) : (double) (p.x - pad.left);
            if(const auto& sv = ri->get_scroll_view())
            {
                out.pos = vertical ? (double) sv->get_top() : (double) sv->get_left();
                out.max = vertical ? (double) sv->get_max_v_scroll() : (double) sv->get_max_h_scroll();
            }
            return true;
        }

        element::ptr nearest_scroller(const element* el)
        {
            for(auto p = el->parent(); p; p = p->parent())
            {
                if(p->is_root() || p->tag() == _body_) return nullptr;
                if(is_scroll_container(p.get())) return p;
            }
            return nullptr;
        }

        double edge_offset(const anim_range_edge& e, double from, double to)
        {
            if(e.offset.units() == css_units_percentage) return from + (to - from) * e.offset.val() / 100.0;
            return from + (double) e.offset.calc_percent(pixel_t((float) (to - from)));
        }
    } // namespace

    bool element_animations::scroll_progress(const html_tag* el, const css_animation& def, double& t)
    {
        auto doc = el->get_document();
        if(!doc) return false;
        anim_timeline tl = def.timeline;
        const element* subject = el;
        element::ptr   scroller;
        bool           root_scroller = false;
        if(tl.kind == anim_timeline::t_none) return false;
        if(tl.kind == anim_timeline::t_named)
        {
            bool found = false;
            for(element::ptr p = std::const_pointer_cast<element>(el->shared_from_this()); p && !found; p = p->parent())
            {
                if(p->css().get_scroll_timeline_name() == tl.name)
                {
                    tl.kind  = anim_timeline::t_scroll;
                    tl.axis  = p->css().get_scroll_timeline_axis();
                    scroller = p;
                    found    = true;
                    root_scroller = p->is_root() || p->tag() == _body_;
                } else if(p->css().get_view_timeline_name() == tl.name)
                {
                    tl.kind        = anim_timeline::t_view;
                    tl.axis        = p->css().get_view_timeline_axis();
                    tl.inset_start = p->css().get_view_timeline_inset(0);
                    tl.inset_end   = p->css().get_view_timeline_inset(1);
                    subject        = p.get();
                    scroller       = nearest_scroller(p.get());
                    root_scroller  = !scroller;
                    found          = true;
                }
            }
            if(!found) return false;
        } else if(tl.kind == anim_timeline::t_scroll)
        {
            if(tl.scroller == anim_timeline::s_root) root_scroller = true;
            else if(tl.scroller == anim_timeline::s_self)
            {
                scroller = std::const_pointer_cast<element>(el->shared_from_this());
                root_scroller = el->is_root() || el->tag() == _body_;
            } else
            {
                scroller      = nearest_scroller(el);
                root_scroller = !scroller;
            }
        } else
        {
            scroller      = nearest_scroller(el);
            root_scroller = !scroller;
        }
        bool           vertical = tl.vertical();
        scroller_state s;
        if(!scroller_of(root_scroller ? nullptr : scroller.get(), *doc, vertical, s)) return false;
        double from, to;
        if(tl.kind == anim_timeline::t_scroll)
        {
            if(s.max <= 0) return false;
            from = 0;
            to   = s.max;
            if(def.range_start.name == anim_range_edge::r_normal) from = edge_offset(def.range_start, 0, s.max);
            if(def.range_end.name == anim_range_edge::r_normal) to = edge_offset(def.range_end, 0, s.max);
        } else
        {
            auto ri = const_cast<element*>(subject)->get_render_item();
            if(!ri) return false;
            position    p      = ri->get_placement();
            const auto& pad    = ri->get_paddings();
            const auto& bdr    = ri->get_borders();
            double      start  = vertical ? (double) (p.y - pad.top - bdr.top) : (double) (p.x - pad.left - bdr.left);
            double      size   = vertical ? (double) (p.height + pad.height() + bdr.height()) : (double) (p.width + pad.width() + bdr.width());
            // placement includes the scroll offset; convert to content coordinates
            double      offset = start - s.origin + (root_scroller ? 0 : s.pos);
            double      in0 = tl.inset_start.is_predefined() ? 0 : (double) tl.inset_start.calc_percent(pixel_t((float) s.size));
            double      in1 = tl.inset_end.is_predefined() ? 0 : (double) tl.inset_end.calc_percent(pixel_t((float) s.size));
            double      port = std::max(0.0, s.size - in0 - in1);
            const double cover0 = offset - (s.size - in1), cover1 = offset + size - in0;
            const double fit    = std::min(size, port);
            auto range = [&](int name, double& a, double& b) {
                switch(name)
                {
                case anim_range_edge::r_contain:
                    a = cover0 + fit;
                    b = cover1 - fit;
                    if(a > b) std::swap(a, b);
                    break;
                case anim_range_edge::r_entry:
                    a = cover0;
                    b = cover0 + fit;
                    break;
                case anim_range_edge::r_exit:
                    a = cover1 - fit;
                    b = cover1;
                    break;
                case anim_range_edge::r_entry_crossing:
                    a = cover0;
                    b = cover0 + size;
                    break;
                case anim_range_edge::r_exit_crossing:
                    a = cover1 - size;
                    b = cover1;
                    break;
                default: // normal, cover
                    a = cover0;
                    b = cover1;
                    break;
                }
            };
            double a0, b0, a1, b1;
            range(def.range_start.name, a0, b0);
            range(def.range_end.name, a1, b1);
            from = edge_offset(def.range_start, a0, b0);
            to   = edge_offset(def.range_end, a1, b1);
        }
        if(to - from <= 1e-6) return false;
        t = (s.pos - from) / (to - from);
        return true;
    }

    // false if the animation has no effect now
    bool element_animations::animation_progress(const animation_state& anim, double now, double& progress) const
    {
        if(anim.script_id)
        {
            progress = anim.script_progress;
            return !std::isnan(progress);
        }
        if(anim.cancelled) return false;
        const auto& def      = anim.def;
        double      duration = def.duration;
        double      time     = anim.start < 0 ? 0 : (anim.pause_time >= 0 ? anim.pause_time : now) - anim.start;
        double      elapsed  = time - def.delay;
        double      active   = def.duration > 0 && def.iterations > 0 ? def.duration * def.iterations : 0;
        double      iterations = def.iterations;
        if(def.scroll_driven())
        {
            // the scroll range is one iteration with no delay, end included
            double t;
            if(!m_owner || !scroll_progress(m_owner, def, t)) return false;
            if(!std::isfinite(iterations)) iterations = 1;
            duration = 1;
            active   = iterations;
            elapsed  = t * iterations;
            if(t >= 1 && t < 1 + 1e-9)
            {
                double overall = iterations;
                double it      = std::floor(overall);
                progress       = overall - it;
                if(progress == 0 && overall > 0)
                {
                    progress = 1;
                    it -= 1;
                }
                bool odd = std::fmod(it, 2.0) >= 1;
                if(def.direction == css_animation::reverse || (def.direction == css_animation::alternate && odd) ||
                   (def.direction == css_animation::alternate_reverse && !odd))
                {
                    progress = 1 - progress;
                }
                return true;
            }
        }
        double iteration;
        if(elapsed < 0)
        {
            if(def.fill_mode != css_animation::fill_backwards && def.fill_mode != css_animation::fill_both)
                return false;
            progress  = 0;
            iteration = 0;
        } else if(elapsed >= active)
        {
            if(def.fill_mode != css_animation::fill_forwards && def.fill_mode != css_animation::fill_both)
                return false;
            double overall = iterations;
            iteration      = std::floor(overall);
            // an infinite 0s animation would give inf - inf
            progress       = std::isfinite(overall) ? overall - iteration : 0;
            if(progress == 0 && overall > 0)
            {
                progress   = 1;
                iteration -= 1;
            }
        } else
        {
            double overall = elapsed / duration;
            iteration      = std::floor(overall);
            progress       = overall - iteration;
        }
        bool odd = std::fmod(iteration, 2.0) >= 1;
        switch(def.direction)
        {
        case css_animation::reverse:
            progress = 1 - progress;
            break;
        case css_animation::alternate:
            if(odd) progress = 1 - progress;
            break;
        case css_animation::alternate_reverse:
            if(!odd) progress = 1 - progress;
            break;
        default:
            break;
        }
        return true;
    }

    // a pseudo-element's events fire on its owning element
    static void add_animation_event(html_tag* el, const char* type, const std::string& name, double elapsed_ms)
    {
        animation_event ev;
        string_id                 tag = el->tag();
        if(tag == __tag_before_)
        {
            ev.pseudo = "::before";
        } else if(tag == __tag_after_)
        {
            ev.pseudo = "::after";
        }
        ev.target  = ev.pseudo.empty() ? el->shared_from_this() : el->parent();
        ev.type    = type;
        ev.name    = name;
        ev.elapsed = elapsed_ms / 1000;
        auto doc = el->get_document();
        if(ev.target && doc)
        {
            doc->add_animation_event(std::move(ev));
        }
    }

    // in anim_property order
    static const char* transition_property_name(int prop)
    {
        static const char* const names[] = {"opacity",
                                            "transform",
                                            "color",
                                            "background-color",
                                            "border-top-color",
                                            "border-right-color",
                                            "border-bottom-color",
                                            "border-left-color",
                                            "box-shadow",
                                            "visibility",
                                            "width",
                                            "height",
                                            "min-width",
                                            "min-height",
                                            "max-width",
                                            "max-height",
                                            "left",
                                            "right",
                                            "top",
                                            "bottom",
                                            "margin-left",
                                            "margin-right",
                                            "margin-top",
                                            "margin-bottom",
                                            "padding-left",
                                            "padding-right",
                                            "padding-top",
                                            "padding-bottom",
                                            "row-gap",
                                            "column-gap",
                                            "flex-basis",
                                            "flex-grow",
                                            "flex-shrink"};
        return names[prop];
    }

    void element_animations::apply_custom(html_tag* el, double now)
    {
        std::map<string_id, css_token_vector> vars;
        for(const auto& anim : m_animations)
        {
            if(anim.custom_tracks.empty()) continue;
            double progress;
            if(!animation_progress(anim, now, progress)) continue;
            for(const auto& [name, track] : anim.custom_tracks)
            {
                if(track.size() < 2) continue;
                size_t i = 0;
                while(i + 2 < track.size() && track[i + 1].offset <= progress)
                    i++;
                const custom_point& k1   = track[i];
                const custom_point& k2   = track[i + 1];
                double              span = k2.offset - k1.offset;
                double              t    = k1.easing.apply(span > 0 ? (progress - k1.offset) / span : 1);
                if(k1.value.kind != registered_property::k_any && k2.value.kind != registered_property::k_any)
                {
                    vars[name] = typed_to_tokens(interpolate_typed(k1.value, k2.value, t));
                } else
                {
                    const auto& tokens = t < 0.5 ? k1.tokens : k2.tokens;
                    if(!tokens.empty()) vars[name] = tokens;
                }
            }
        }
        // Transitions apply over animations.
        for(auto& tr : m_custom_transitions)
        {
            double t = tr.start < 0 ? 0 : now - tr.start - tr.delay;
            if(!tr.run_sent && tr.start >= 0)
            {
                tr.run_sent = true;
                add_animation_event(el, "transitionrun", _s(tr.name), 0);
            }
            if(!tr.start_sent && tr.start >= 0 && t >= 0)
            {
                tr.start_sent = true;
                add_animation_event(el, "transitionstart", _s(tr.name), 0);
            }
            if(t >= tr.duration && tr.start >= 0)
            {
                tr.finished = true;
                add_animation_event(el, "transitionend", _s(tr.name), tr.duration);
                continue;
            }
            typed_value v = t <= 0 ? tr.from : interpolate_typed(tr.from, tr.to, tr.easing.apply(t / tr.duration));
            vars[tr.name] = typed_to_tokens(v);
        }
        std::erase_if(m_custom_transitions, [](const custom_transition& tr) { return tr.finished; });
        bool changed = vars.size() != el->animated_vars().size();
        if(!changed)
        {
            for(const auto& [name, tokens] : vars)
            {
                auto it = el->animated_vars().find(name);
                if(it == el->animated_vars().end() || tokens_text(it->second) != tokens_text(tokens))
                {
                    changed = true;
                    break;
                }
            }
        }
        if(changed)
        {
            el->animated_vars_w() = std::move(vars);
            m_custom_changed    = true;
        }
    }

    namespace
    {
        // not_animatable() || animated_as_value() per name, ~40 string compares: snapshot_written asks it for every
        // declared property of every element with a transition at each restyle (Leaflet's tiles and markers, ~440 of
        // them restyled per zoom step). string_ids are dense indexes.
        bool not_written(string_id name)
        {
            thread_local std::vector<uint8_t> known; // 0: not asked yet, 1: written, 2: not
            const size_t i = static_cast<size_t>(name);
            if(i >= known.size()) known.resize(i + 256, 0);
            if(!known[i])
            {
                const std::string& n = _s(name);
                known[i] = not_animatable(n) || animated_as_value(n) ? 2 : 1;
            }
            return known[i] == 2;
        }
    } // namespace

    namespace
    {
        // the value without the animation; empty if unknown here
        std::string underlying_text(const html_tag* el, string_id name)
        {
            return value_text(el, name, el->underlying_property(name));
        }

        bool transition_covers(const std::string& p, const std::string& name)
        {
            if(p == "all" || p == name) return true;
            if(name.size() > p.size() && name[p.size()] == '-' && name.compare(0, p.size(), p) == 0) return true;
            if(p == "border-radius") return name.contains("radius");
            if(p == "border-width") return name.starts_with("border-") && name.size() > 6 && name.compare(name.size() - 6, 6, "-width") == 0;
            if(p == "border") return name.starts_with("border-") && !name.contains("radius") && !name.contains("image");
            if(p == "columns") return name == "column-width" || name == "column-count";
            return false;
        }
    } // namespace

    void element_animations::written_transitions_changed(html_tag* el, const props_map* old, double now)
    {
        const auto& defs = el->css().get_transitions();
        auto        doc  = el->get_document();
        // the names declared before or now, and the running ones
        std::vector<string_id> names;
        for(const auto& [name, v] : el->m_style.properties())
        {
            if(!not_written(name)) names.push_back(name);
        }
        if(old)
        {
            for(const auto& [name, v] : *old)
            {
                if(!not_written(name)) names.push_back(name);
            }
        }
        for(const auto& tr : m_written_transitions) names.push_back(tr.name);
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        for(string_id name : names)
        {
            const std::string& n = _s(name);
            const css_transition* def = nullptr;
            for(const auto& d : defs)
            {
                if(transition_covers(d.property, n)) def = &d;
            }
            auto running = std::find_if(m_written_transitions.begin(), m_written_transitions.end(),
                                        [&](const written_transition& tr) { return tr.name == name; });
            // no transition starts or stops: the texts below are most of the cost
            if(!def && running == m_written_transitions.end()) continue;
            std::string to   = underlying_text(el, name);
            std::string from;
            if(old)
            {
                auto o = old->find(name);
                // an animated value: the one under it is only known as it is now
                if(o != old->end() && o->second.m_cascade != cascade_animation) from = value_text(el, name, &o->second);
            }
            if(from.empty()) from = to;
            // still running to the same value; one no transition covers any more stops (transition: none)
            if(running != m_written_transitions.end() && running->to == to && def) continue;
            if(from == to || from.empty() || to.empty() || !def || def->duration + std::max(0.0, def->delay) <= 0)
            {
                if(running != m_written_transitions.end() && (!def || from != to)) m_written_transitions.erase(running);
                continue;
            }
            // Start from the value shown now.
            if(running != m_written_transitions.end())
            {
                double t = running->start < 0 ? 0 : now - running->start - running->delay;
                double p = running->duration > 0 ? std::max(0.0, std::min(1.0, t / running->duration)) : 1;
                from = mix_written(n, running->from, running->to, running->easing.apply(p), doc ? doc->container() : nullptr);
            }
            if(!def->allow_discrete && mix_written(n, from, to, 0.25, doc ? doc->container() : nullptr) == from &&
               mix_written(n, from, to, 0.75, doc ? doc->container() : nullptr) == to)
            {
                if(running != m_written_transitions.end()) m_written_transitions.erase(running);
                continue;
            }
            written_transition tr;
            tr.name     = name;
            tr.from     = from;
            tr.to       = to;
            tr.duration = def->duration;
            tr.delay    = def->delay;
            tr.easing   = def->easing;
            tr.start    = now;
            if(running != m_written_transitions.end()) *running = tr;
            else m_written_transitions.push_back(tr);
        }
    }

    void element_animations::apply_written(html_tag* el, double now)
    {
        std::map<string_id, std::string> props;
        auto                             doc       = el->get_document();
        document_container*              container = doc ? doc->container() : nullptr;
        std::map<string_id, std::string> underlying;
        auto under = [&](string_id name) -> const std::string& {
            auto it = underlying.find(name);
            if(it == underlying.end()) it = underlying.emplace(name, underlying_text(el, name)).first;
            return it->second;
        };
        auto resolve = [&](string_id name, const std::string& value) -> std::string {
            const bool unset = equal_i(value, "unset");
            if(equal_i(value, "initial") || (unset && !inherited_property(_s(name))))
            {
                const char* init = initial_text(_s(name));
                return init ? init : value;
            }
            if(!equal_i(value, "inherit") && !unset) return value;
            for(auto p = el->parent(); p; p = p->parent())
            {
                auto tag = p->as_html_tag();
                if(!tag) continue;
                std::string s = underlying_text(&*tag, name);
                if(!s.empty()) return s;
            }
            return value;
        };
        for(const auto& anim : m_animations)
        {
            if(anim.written_tracks.empty()) continue;
            double progress;
            if(!animation_progress(anim, now, progress)) continue;
            for(const auto& [name, keyframes] : anim.written_tracks)
            {
                if(keyframes.empty()) continue;
                std::vector<written_point> track;
                if(keyframes.front().offset > 0) track.push_back({0, under(name), anim.def.easing});
                track.insert(track.end(), keyframes.begin(), keyframes.end());
                if(track.back().offset < 1) track.push_back({1, under(name), anim.def.easing});
                if(track.size() < 2) track.push_back(track.back());
                size_t i = 0;
                while(i + 2 < track.size() && track[i + 1].offset <= progress)
                    i++;
                const written_point& k1   = track[i];
                const written_point& k2   = track[i + 1];
                double               span = k2.offset - k1.offset;
                double               t    = k1.easing.apply(span > 0 ? (progress - k1.offset) / span : 1);
                std::string          value;
                std::string          v1   = resolve(name, k1.value), v2 = resolve(name, k2.value);
                // composition: add and accumulate
                // a box of one to three values is written out to four, so that sides add and mix with sides
                const bool box = name == _border_image_width_ || name == _border_image_outset_;
                if(box)
                {
                    v1 = four_sides(v1);
                    v2 = four_sides(v2);
                }
                if(k1.composite) v1 = add_written(v1, box ? four_sides(under(name)) : under(name));
                if(k2.composite) v2 = add_written(v2, box ? four_sides(under(name)) : under(name));
                if(v1.empty() || v2.empty()) value = t < 0.5 ? v1 : v2;
                else value = mix_written(_s(name), v1, v2, t, container);
                if(!value.empty()) props[name] = value;
            }
        }
        // Transitions apply over animations.
        for(auto& tr : m_written_transitions)
        {
            double t = tr.start < 0 ? 0 : now - tr.start - tr.delay;
            if(!tr.run_sent && tr.start >= 0)
            {
                tr.run_sent = true;
                add_animation_event(el, "transitionrun", _s(tr.name), 0);
            }
            if(!tr.start_sent && tr.start >= 0 && t >= 0)
            {
                tr.start_sent = true;
                add_animation_event(el, "transitionstart", _s(tr.name), 0);
            }
            if(t >= tr.duration && tr.start >= 0)
            {
                tr.finished = true;
                add_animation_event(el, "transitionend", _s(tr.name), tr.duration);
                continue;
            }
            const double p = t <= 0 || tr.duration <= 0 ? 0 : t / tr.duration;
            props[tr.name] = mix_written(_s(tr.name), tr.from, tr.to, tr.easing.apply(p), container);
        }
        std::erase_if(m_written_transitions, [](const written_transition& tr) { return tr.finished; });
        if(props != el->animated_props().get())
        {
            for(const auto& [name, value] : el->animated_props())
            {
                if(!props.contains(name)) m_props_removed = true;
            }
            el->animated_props_w() = std::move(props);
            m_props_changed      = true;
        }
    }

    bool element_animations::apply(html_tag* el, double now, uint64_t* changed_props)
    {
        t_size_keywords = el->css().extra().interpolate_size == 1;
        m_owner = el;
        size       box = border_box_size(el);
        anim_value values[ap_count];
        bool       animated[ap_count] = {};
        for(auto& anim : m_animations)
        {
            // Scroll-driven animations have no time-based events.
            if(anim.start < 0 || anim.def.name.empty() || anim.def.scroll_driven()) continue;
            double time    = (anim.pause_time >= 0 ? anim.pause_time : now) - anim.start;
            double elapsed = time - anim.def.delay;
            if(elapsed < 0) continue;
            if(anim.event_phase == 0)
            {
                anim.event_phase = 1;
                add_animation_event(el, "animationstart", anim.def.name, 0);
            }
            double duration = anim.def.duration;
            if(duration > 0)
            {
                // one event even if many iterations ended since the last frame
                double ended = std::min(std::floor(elapsed / duration), std::ceil(anim.def.iterations) - 1);
                if(anim.iterations_sent < ended)
                {
                    anim.iterations_sent = ended;
                    add_animation_event(el, "animationiteration", anim.def.name, anim.iterations_sent * duration);
                }
            }
            double active = duration > 0 ? duration * anim.def.iterations : 0;
            if(anim.event_phase == 1 && elapsed >= active)
            {
                anim.event_phase = 2;
                add_animation_event(el, "animationend", anim.def.name, active);
            }
        }
        for(const auto& anim : m_animations)
        {
            for(int p = 0; p < ap_count; p++)
            {
                if(anim.tracks[p].empty()) continue;
                anim_value value;
                if(animation_value(anim, p, now, box, animated[p] ? values[p] : m_base[p], value))
                {
                    values[p]   = std::move(value);
                    animated[p] = true;
                }
            }
        }
        m_script_dirty = false;
        // Transitions apply over animations.
        for(auto& tr : m_transitions)
        {
            double t = tr.start < 0 ? 0 : now - tr.start - tr.delay;
            if(!tr.run_sent && tr.start >= 0)
            {
                tr.run_sent = true;
                add_animation_event(el, "transitionrun", transition_property_name(tr.property), 0);
            }
            if(!tr.start_sent && tr.start >= 0 && t >= 0)
            {
                tr.start_sent = true;
                add_animation_event(el, "transitionstart", transition_property_name(tr.property), 0);
            }
            if(t >= tr.duration && tr.start >= 0)
            {
                tr.finished = true;
                add_animation_event(el, "transitionend", transition_property_name(tr.property), tr.duration);
                continue;
            }
            if(t <= 0)
            {
                values[tr.property] = tr.from;
            } else
            {
                values[tr.property] = interpolate(tr.property, tr.from, tr.to, tr.easing.apply(t / tr.duration), box);
            }
            animated[tr.property] = true;
        }
        std::erase_if(m_transitions, [](const transition_state& tr) { return tr.finished; });

        uint64_t mask = 0;
        for(int p = 0; p < ap_count; p++)
        {
            if(animated[p])
            {
                m_overridden[p] = true;
                if(set_value(el->css_w(), p, values[p])) mask |= uint64_t(1) << p;
            } else if(m_overridden[p])
            {
                m_overridden[p] = false;
                if(set_value(el->css_w(), p, m_base[p])) mask |= uint64_t(1) << p;
            }
        }
        apply_custom(el, now);
        apply_written(el, now);
        if(changed_props) *changed_props = mask;
        return mask != 0;
    }

    void element_animations::script_set(html_tag* el, int id, const keyframes_rule::ptr& rule)
    {
        auto it = std::find_if(m_animations.begin(), m_animations.end(), [id](const animation_state& a) { return a.script_id == id; });
        if(it == m_animations.end())
        {
            m_animations.emplace_back();
            it                    = m_animations.end() - 1;
            it->script_id         = id;
            it->start             = 0;
            it->def.easing.kind   = easing_function::k_linear;
        }
        it->rule = rule;
        compute_tracks(el, *it);
        m_script_dirty = true;
    }

    void element_animations::script_progress(int id, double progress)
    {
        for(auto& anim : m_animations)
        {
            if(anim.script_id != id) continue;
            anim.script_progress = progress;
            m_script_dirty       = true;
        }
    }

    void element_animations::script_end(const std::string& name, bool transition, bool finish, double now)
    {
        m_script_dirty = true;
        if(transition)
        {
            std::erase_if(m_transitions, [&](const transition_state& tr) { return transition_property_name(tr.property) == name; });
            std::erase_if(m_custom_transitions, [&](const custom_transition& tr) { return _s(tr.name) == name; });
            return;
        }
        for(auto& anim : m_animations)
        {
            if(anim.script_id || anim.def.name != name) continue;
            if(!finish)
            {
                anim.cancelled = true;
                continue;
            }
            const double active = anim.def.duration > 0 && anim.def.iterations > 0 ? anim.def.duration * anim.def.iterations : 0;
            anim.start          = now - anim.def.delay - active;
            anim.pause_time     = -1;
        }
    }

    void element_animations::script_remove(int id)
    {
        std::erase_if(m_animations, [id](const animation_state& a) { return a.script_id == id; });
        m_script_dirty = true;
    }

    bool element_animations::is_running(double now) const
    {
        if(!m_transitions.empty() || !m_custom_transitions.empty() || !m_written_transitions.empty() || m_script_dirty) return true;
        for(const auto& anim : m_animations)
        {
            if(anim.script_id) continue;
            // Scroll-driven animations change on scroll, not with time.
            if(anim.def.scroll_driven()) continue;
            if(anim.start < 0) return true;
            if(anim.pause_time >= 0) continue;
            const auto& def    = anim.def;
            double      active = def.duration > 0 && def.iterations > 0 ? def.duration * def.iterations : 0;
            if(now - anim.start < def.delay + active) return true;
        }
        return false;
    }

    void element_animations::describe(std::vector<info>& out, double now) const
    {
        for(const auto& anim : m_animations)
        {
            if(anim.script_id || anim.cancelled) continue;
            info i;
            i.name       = anim.def.name;
            i.start      = anim.start;
            i.duration   = anim.def.duration;
            i.delay      = anim.def.delay;
            i.iterations = anim.def.iterations;
            i.direction  = (int) anim.def.direction;
            i.fill       = (int) anim.def.fill_mode;
            i.paused     = anim.pause_time >= 0 || anim.def.paused;
            double active = anim.def.duration > 0 && anim.def.iterations > 0 ? anim.def.duration * anim.def.iterations : 0;
            i.finished   = !anim.def.scroll_driven() && anim.start >= 0 && !i.paused && now - anim.start >= anim.def.delay + active;
            out.push_back(i);
        }
        for(const auto& tr : m_transitions)
        {
            info i;
            i.transition = true;
            i.name       = transition_property_name(tr.property);
            i.start      = tr.start;
            i.duration   = tr.duration;
            i.delay      = tr.delay;
            i.finished   = tr.finished;
            out.push_back(i);
        }
        for(const auto& tr : m_custom_transitions)
        {
            info i;
            i.transition = true;
            i.name       = _s(tr.name);
            i.start      = tr.start;
            i.duration   = tr.duration;
            i.delay      = tr.delay;
            i.finished   = tr.finished;
            out.push_back(i);
        }
    }
    void element_animations_deleter::operator()(element_animations* p) const { delete p; }
} // namespace yurba::html
