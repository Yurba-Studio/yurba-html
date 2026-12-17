#include "html.h"
#include "css_transform.h"
#include "css_calc.h"
#include <cmath>

namespace yurba::html
{
    namespace
    {
        constexpr double pi = 3.14159265358979323846;

        std::vector<css_token> function_args(const css_token& fn)
        {
            std::vector<css_token> ret;
            for(const auto& tok : fn.value)
            {
                if(tok.type != WHITESPACE && tok.type != COMMA) ret.push_back(tok);
            }
            return ret;
        }

        bool parse_number(const css_token& tok, float& out)
        {
            if(tok.type == NUMBER)
            {
                out = tok.n.number;
                return true;
            }
            if(tok.type == PERCENTAGE) // scale(150%)
            {
                out = tok.n.number / 100.0f;
                return true;
            }
            css_length len;
            if(tok.type == CV_FUNCTION && len.from_token(tok, f_number) && len.units() == css_units_none)
            {
                out = len.val();
                return true;
            }
            return false;
        }

        bool angle_radians(const css_token& tok, double& out)
        {
            if(tok.type != DIMENSION) return false;
            std::string unit = lowcase(tok.unit());
            double      v    = tok.n.number;
            if(unit == "deg") out = v * pi / 180;
            else if(unit == "rad") out = v;
            else if(unit == "grad") out = v * pi / 200;
            else if(unit == "turn") out = v * 2 * pi;
            else return false;
            return true;
        }

        // angles become radians so calc() can evaluate them as numbers
        bool angles_to_numbers(css_token_vector& tokens)
        {
            for(auto& tok : tokens)
            {
                double rad;
                if(tok.type == DIMENSION)
                {
                    if(!angle_radians(tok, rad)) return false;
                    tok = css_token(NUMBER, static_cast<float>(rad), css_number_number);
                } else if(tok.type == CV_FUNCTION || tok.type == ROUND_BLOCK)
                {
                    if(!angles_to_numbers(tok.value.vec())) return false;
                }
            }
            return true;
        }

        // in radians
        bool parse_angle(const css_token& tok, float& out)
        {
            if(tok.type == NUMBER && tok.n.number == 0)
            {
                out = 0;
                return true;
            }
            if(tok.type == CV_FUNCTION && calc_expr::is_math_function(tok.name()))
            {
                css_token_vector args = tok.value;
                if(!angles_to_numbers(args)) return false;
                auto expr = calc_expr::parse(tok.name(), args);
                if(!expr || expr->type() != calc_expr::t_number) return false;
                out = expr->eval([](float v, css_units) { return v; });
                return true;
            }
            double rad;
            if(!angle_radians(tok, rad)) return false;
            out = static_cast<float>(rad);
            return true;
        }

        bool parse_length(const css_token& tok, css_length& out)
        {
            return out.from_token(tok, f_length_percentage);
        }
    } // namespace

    bool parse_transform(const css_token_vector& tokens, css_transform& out)
    {
        out.clear();
        if(tokens.size() == 1 && tokens[0].ident() == "none") return true;
        for(const auto& tok : tokens)
        {
            if(tok.type == WHITESPACE) continue;
            if(tok.type != CV_FUNCTION) return false;
            std::string            name = lowcase(tok.name());
            std::vector<css_token> args = function_args(tok);
            css_transform_function fn;

            if(name == "matrix" && args.size() == 6)
            {
                fn.kind = css_transform_function::k_matrix;
                for(int i = 0; i < 6; i++)
                    if(!parse_number(args[i], fn.v[i])) return false;
            } else if(name == "matrix3d" && args.size() == 16)
            {
                float m[16];
                for(int i = 0; i < 16; i++)
                    if(!parse_number(args[i], m[i])) return false;
                fn.kind = css_transform_function::k_matrix;
                fn.v[0] = m[0];
                fn.v[1] = m[1];
                fn.v[2] = m[4];
                fn.v[3] = m[5];
                fn.v[4] = m[12];
                fn.v[5] = m[13];
            } else if((name == "translate" && (args.size() == 1 || args.size() == 2)) ||
                      (name == "translate3d" && args.size() == 3))
            {
                fn.kind = css_transform_function::k_translate;
                if(!parse_length(args[0], fn.tx)) return false;
                css_length tz;
                if(args.size() == 3 && !tz.from_token(args[2], f_length)) return false;
                if(args.size() > 1)
                {
                    if(!parse_length(args[1], fn.ty)) return false;
                } else
                {
                    fn.ty = css_length(0, css_units_px);
                }
            } else if(name == "translatex" && args.size() == 1)
            {
                fn.kind = css_transform_function::k_translate;
                if(!parse_length(args[0], fn.tx)) return false;
                fn.ty = css_length(0, css_units_px);
            } else if(name == "translatey" && args.size() == 1)
            {
                fn.kind = css_transform_function::k_translate;
                fn.tx   = css_length(0, css_units_px);
                if(!parse_length(args[0], fn.ty)) return false;
            } else if(name == "translatez" && args.size() == 1)
            {
                css_length tz;
                if(!tz.from_token(args[0], f_length)) return false;
                continue; // No effect in 2D.
            } else if((name == "scale" && (args.size() == 1 || args.size() == 2)) || (name == "scale3d" && args.size() == 3))
            {
                fn.kind = css_transform_function::k_scale;
                if(!parse_number(args[0], fn.v[0])) return false;
                fn.v[1] = fn.v[0];
                if(args.size() > 1 && !parse_number(args[1], fn.v[1])) return false;
                float sz;
                if(args.size() == 3 && !parse_number(args[2], sz)) return false;
            } else if(name == "scalex" && args.size() == 1)
            {
                fn.kind = css_transform_function::k_scale;
                if(!parse_number(args[0], fn.v[0])) return false;
                fn.v[1] = 1;
            } else if(name == "scaley" && args.size() == 1)
            {
                fn.kind = css_transform_function::k_scale;
                fn.v[0] = 1;
                if(!parse_number(args[0], fn.v[1])) return false;
            } else if(name == "scalez" && args.size() == 1)
            {
                float sz;
                if(!parse_number(args[0], sz)) return false;
                continue;
            } else if((name == "rotate" || name == "rotatez") && args.size() == 1)
            {
                fn.kind = css_transform_function::k_rotate;
                if(!parse_angle(args[0], fn.v[0])) return false;
            } else if(name == "rotate3d" && args.size() == 4)
            {
                float x, y, z, a;
                if(!parse_number(args[0], x) || !parse_number(args[1], y) || !parse_number(args[2], z) ||
                   !parse_angle(args[3], a))
                    return false;
                if(x != 0 || y != 0 || z == 0) continue;
                fn.kind = css_transform_function::k_rotate;
                fn.v[0] = z > 0 ? a : -a;
            } else if((name == "rotatex" || name == "rotatey") && args.size() == 1)
            {
                // approximated in 2D as scaling by cos(angle)
                float a;
                if(!parse_angle(args[0], a)) return false;
                fn.kind = css_transform_function::k_scale;
                fn.v[0] = name == "rotatey" ? std::cos(a) : 1;
                fn.v[1] = name == "rotatex" ? std::cos(a) : 1;
            } else if(name == "skew" && (args.size() == 1 || args.size() == 2))
            {
                fn.kind = css_transform_function::k_skew;
                if(!parse_angle(args[0], fn.v[0])) return false;
                fn.v[1] = 0;
                if(args.size() > 1 && !parse_angle(args[1], fn.v[1])) return false;
            } else if(name == "skewx" && args.size() == 1)
            {
                fn.kind = css_transform_function::k_skew;
                if(!parse_angle(args[0], fn.v[0])) return false;
                fn.v[1] = 0;
            } else if(name == "skewy" && args.size() == 1)
            {
                fn.kind = css_transform_function::k_skew;
                fn.v[0] = 0;
                if(!parse_angle(args[0], fn.v[1])) return false;
            } else if(name == "perspective" && args.size() == 1)
            {
                continue; // No effect in 2D.
            } else
            {
                return false;
            }
            out.push_back(fn);
        }
        return true;
    }

    // row-major 3x3 linear part, keeping x/y rotations for backface-visibility
    void transform_linear_3d(const css_token_vector& tokens, float out[9])
    {
        auto mul = [](const float a[9], const float b[9], float r[9]) {
            float t[9];
            for(int i = 0; i < 3; i++)
            {
                for(int j = 0; j < 3; j++)
                {
                    t[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
                }
            }
            std::copy(t, t + 9, r);
        };
        const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        std::copy(identity, identity + 9, out);
        for(const auto& tok : tokens)
        {
            if(tok.type != CV_FUNCTION) continue;
            std::string            name = lowcase(tok.name());
            std::vector<css_token> args = function_args(tok);
            float                  f[9];
            std::copy(identity, identity + 9, f);
            float a = 0;
            auto  number = [&](size_t i, float& v) { return i < args.size() && parse_number(args[i], v); };
            if((name == "rotatex" || name == "rotatey" || name == "rotatez" || name == "rotate") && args.size() == 1 &&
               parse_angle(args[0], a))
            {
                const float c = std::cos(a), s = std::sin(a);
                if(name == "rotatex") f[4] = c, f[5] = -s, f[7] = s, f[8] = c;
                else if(name == "rotatey") f[0] = c, f[2] = s, f[6] = -s, f[8] = c;
                else f[0] = c, f[1] = -s, f[3] = s, f[4] = c;
            } else if(name == "rotate3d" && args.size() == 4)
            {
                float x = 0, y = 0, z = 0;
                if(!number(0, x) || !number(1, y) || !number(2, z) || !parse_angle(args[3], a)) continue;
                const float len = std::sqrt(x * x + y * y + z * z);
                if(len == 0) continue;
                x /= len, y /= len, z /= len;
                const float c = std::cos(a), s = std::sin(a), t = 1 - c;
                const float r[9] = {t * x * x + c,     t * x * y - s * z, t * x * z + s * y, t * x * y + s * z, t * y * y + c,
                                    t * y * z - s * x, t * x * z - s * y, t * y * z + s * x, t * z * z + c};
                std::copy(r, r + 9, f);
            } else if(name == "matrix3d" && args.size() == 16)
            {
                // column-major
                float m[16];
                bool  ok = true;
                for(int i = 0; i < 16; i++) ok = ok && number((size_t) i, m[i]);
                if(!ok) continue;
                const float r[9] = {m[0], m[4], m[8], m[1], m[5], m[9], m[2], m[6], m[10]};
                std::copy(r, r + 9, f);
            } else if(name == "matrix" && args.size() == 6)
            {
                float m[6];
                bool  ok = true;
                for(int i = 0; i < 6; i++) ok = ok && number((size_t) i, m[i]);
                if(!ok) continue;
                f[0] = m[0], f[1] = m[2], f[3] = m[1], f[4] = m[3];
            } else if(name == "scale" || name == "scale3d" || name == "scalex" || name == "scaley" || name == "scalez")
            {
                float v = 1;
                if(name == "scalez") number(0, f[8]);
                else if(name == "scaley") number(0, f[4]);
                else if(number(0, v))
                {
                    f[0] = v;
                    if(name == "scale" || name == "scale3d") f[4] = v;
                    if(name != "scalex") number(1, f[4]);
                    if(name == "scale3d") number(2, f[8]);
                }
            } else
            {
                continue;
            }
            mul(out, f, out);
        }
    }

    transform_matrix transform_to_matrix(const css_transform& transform, pixel_t width, pixel_t height)
    {
        transform_matrix m;
        for(const auto& fn : transform)
        {
            switch(fn.kind)
            {
            case css_transform_function::k_matrix:
                m = m * transform_matrix(fn.v[0], fn.v[1], fn.v[2], fn.v[3], fn.v[4], fn.v[5]);
                break;
            case css_transform_function::k_translate:
                m = m * transform_matrix::translate(static_cast<float>(fn.tx.calc_percent(width)),
                                                    static_cast<float>(fn.ty.calc_percent(height)));
                break;
            case css_transform_function::k_scale:
                m = m * transform_matrix::scale(fn.v[0], fn.v[1]);
                break;
            case css_transform_function::k_rotate:
                m = m * transform_matrix::rotate(fn.v[0]);
                break;
            case css_transform_function::k_skew:
                m = m * transform_matrix::skew(fn.v[0], fn.v[1]);
                break;
            }
        }
        return m;
    }
} // namespace yurba::html
