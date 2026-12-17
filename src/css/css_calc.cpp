#include "html.h"
#include "css_calc.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace yurba::html
{
    bool calc_expr::is_math_function(const std::string& name)
    {
        std::string n = lowcase(name);
        return n == "calc" || n == "min" || n == "max" || n == "clamp" || n == "-webkit-calc" || n == "-moz-calc" ||
               n == "round" || n == "mod" || n == "rem" || n == "abs" || n == "sign" || n == "sin" || n == "cos" ||
               n == "tan" || n == "pow" || n == "sqrt" || n == "exp" || n == "log" || n == "hypot" || n == "anchor" ||
               n == "anchor-size";
    }

    static thread_local const calc_expr::anchor_resolver* t_anchor_resolver = nullptr;
    static thread_local float t_size       = 0;
    static thread_local bool  t_size_allowed = false;

    bool calc_expr::fits(int& budget) const
    {
        if(--budget < 0) return false;
        for(const auto& arg : m_args)
        {
            if(arg && !arg->fits(budget)) return false;
        }
        return true;
    }

    void calc_expr::set_size(float size)
    {
        t_size = size;
    }

    bool calc_expr::uses_size() const
    {
        if(m_kind == k_size) return true;
        return std::any_of(m_args.begin(), m_args.end(), [](const ptr& a) { return a->uses_size(); });
    }

    calc_expr::ptr calc_expr::with_size(const ptr& value) const
    {
        if(m_kind == k_size) return value;
        auto ret = std::make_shared<calc_expr>(*this);
        for(auto& arg : ret->m_args) arg = arg->with_size(value);
        return ret;
    }

    void calc_expr::set_anchor_resolver(const anchor_resolver* resolver)
    {
        t_anchor_resolver = resolver;
    }

    bool calc_expr::uses_anchor() const
    {
        if(m_kind == k_anchor || m_kind == k_anchor_size) return true;
        return std::any_of(m_args.begin(), m_args.end(), [](const ptr& a) { return a->uses_anchor(); });
    }

    class calc_parser
    {
        const css_token_vector& m_tokens;
        size_t                  m_pos = 0;

      public:
        explicit calc_parser(const css_token_vector& tokens) :
            m_tokens(tokens)
        {
        }

        bool at_end() const
        {
            return m_pos >= m_tokens.size();
        }

        const css_token& peek() const
        {
            return m_tokens[m_pos];
        }

        void skip_ws()
        {
            while(!at_end() && peek().type == WHITESPACE)
                m_pos++;
        }

        calc_expr::ptr parse_sum()
        {
            auto first = parse_product();
            if(!first) return nullptr;

            auto sum = std::make_shared<calc_expr>(calc_expr::k_sum);
            sum->m_args.push_back(first);
            sum->m_signs.push_back(1);
            sum->m_type = first->m_type;

            for(;;)
            {
                skip_ws();
                if(at_end() || (peek().ch != '+' && peek().ch != '-')) break;
                int sign = peek().ch == '+' ? 1 : -1;
                m_pos++;
                auto next = parse_product();
                if(!next || next->m_type != sum->m_type) return nullptr;
                sum->m_args.push_back(next);
                sum->m_signs.push_back(sign);
            }
            if(sum->m_args.size() == 1) return first;
            return sum;
        }

        calc_expr::ptr parse_product()
        {
            auto first = parse_value();
            if(!first) return nullptr;

            auto prod = std::make_shared<calc_expr>(calc_expr::k_product);
            prod->m_args.push_back(first);
            prod->m_signs.push_back(1);

            // css-values-4 typed arithmetic: the power of length over the factors, so length / length is a number
            // (fluid type: clamp(25px, 25px + 23px * (100vw - 768px) / (1440px - 768px), 48px))
            int power = first->m_type == calc_expr::t_length ? 1 : 0;
            for(;;)
            {
                skip_ws();
                if(at_end() || (peek().ch != '*' && peek().ch != '/')) break;
                bool divide = peek().ch == '/';
                m_pos++;
                auto next = parse_value();
                if(!next) return nullptr;
                if(next->m_type == calc_expr::t_length) power += divide ? -1 : 1;
                prod->m_args.push_back(next);
                prod->m_signs.push_back(divide ? -1 : 1);
            }
            if(power != 0 && power != 1) return nullptr;
            prod->m_type = power ? calc_expr::t_length : calc_expr::t_number;
            if(prod->m_args.size() == 1) return first;
            return prod;
        }

        calc_expr::ptr parse_value()
        {
            skip_ws();
            if(at_end()) return nullptr;
            const css_token& tok = peek();
            m_pos++;

            auto make_value = [](float val, css_units units) {
                auto v      = std::make_shared<calc_expr>(calc_expr::k_value);
                v->m_value  = val;
                v->m_units  = units;
                v->m_type   = units == css_units_none ? calc_expr::t_number : calc_expr::t_length;
                return v;
            };

            switch(tok.type)
            {
            case NUMBER:
                return make_value(tok.n.number, css_units_none);
            case PERCENTAGE:
                return make_value(tok.n.number, css_units_percentage);
            case DIMENSION:
                {
                    auto idx = css_values(css_units_strings).value_index(lowcase(tok.unit()));
                    if(!idx.has_value() || idx.value() == css_units_none || idx.value() == css_units_percentage)
                    {
                        return nullptr;
                    }
                    return make_value(tok.n.number, static_cast<css_units>(idx.value()));
                }
            case IDENT:
                {
                    std::string id = lowcase(tok.name());
                    if(id == "pi") return make_value(3.14159265358979f, css_units_none);
                    if(id == "e") return make_value(2.71828182845905f, css_units_none);
                    if(id == "size" && t_size_allowed) return calc_expr::make_size();
                    return nullptr;
                }
            case ROUND_BLOCK:
                {
                    calc_parser inner(tok.value);
                    auto        ret = inner.parse_sum();
                    inner.skip_ws();
                    if(!inner.at_end()) return nullptr;
                    return ret;
                }
            case CV_FUNCTION:
                return calc_expr::parse(tok.name(), tok.value);
            default:
                return nullptr;
            }
        }

        bool parse_list(std::vector<calc_expr::ptr>& out)
        {
            for(;;)
            {
                auto arg = parse_sum();
                if(!arg) return false;
                out.push_back(arg);
                skip_ws();
                if(at_end()) return true;
                if(peek().type != COMMA) return false;
                m_pos++;
            }
        }
    };

    calc_expr::ptr calc_expr::make_size()
    {
        auto ret    = std::make_shared<calc_expr>(k_size);
        ret->m_type = t_length;
        return ret;
    }

    calc_expr::ptr calc_expr::make_length(float value, css_units units)
    {
        auto ret     = std::make_shared<calc_expr>(k_value);
        ret->m_type  = t_length;
        ret->m_value = value;
        ret->m_units = units;
        return ret;
    }

    bool calc_expr::linear(float k, float& s, float& px, float& percent) const
    {
        switch(m_kind)
        {
        case k_size:
            s += k;
            return true;
        case k_value:
            if(m_units == css_units_px) px += k * m_value;
            else if(m_units == css_units_percentage) percent += k * m_value;
            else return false;
            return true;
        case k_sum:
            for(size_t i = 0; i < m_args.size(); i++)
            {
                if(!m_args[i]->linear(k * (float) m_signs[i], s, px, percent)) return false;
            }
            return true;
        case k_product:
            {
                const calc_expr* length = nullptr;
                for(size_t i = 0; i < m_args.size(); i++)
                {
                    if(m_args[i]->type() == t_number)
                    {
                        if(m_args[i]->has_length_leaf()) return false;
                        float number = m_args[i]->eval([](float value, css_units) { return value; });
                        // x / 0 is 0, as in eval()
                        k = m_signs[i] > 0 ? k * number : number != 0 ? k / number : 0;
                    } else
                    {
                        if(length || m_signs[i] < 0) return false;
                        length = m_args[i].get();
                    }
                }
                return length && length->linear(k, s, px, percent);
            }
        default:
            return false;
        }
    }

    calc_expr::ptr calc_expr::make_mix(const ptr& from, float a, const ptr& to, float b)
    {
        // replaced transitions mix the last frame every frame, so the tree mustn't grow
        float s = 0, px = 0, percent = 0;
        if(from->linear(a, s, px, percent) && to->linear(b, s, px, percent))
        {
            auto sum   = std::make_shared<calc_expr>(k_sum);
            sum->m_type = t_length;
            if(s != 0)
            {
                auto number     = std::make_shared<calc_expr>(k_value);
                number->m_value = s;
                number->m_units = css_units_none;
                auto product    = std::make_shared<calc_expr>(k_product);
                product->m_type = t_length;
                product->m_args  = {make_size(), number};
                product->m_signs = {1, 1};
                sum->m_args.push_back(product);
                sum->m_signs.push_back(1);
            }
            // keep 0%: it decides whether the size is definite
            if(percent != 0 || from->has_percentage() || to->has_percentage())
            {
                sum->m_args.push_back(make_length(percent, css_units_percentage));
                sum->m_signs.push_back(1);
            }
            if(px != 0 || sum->m_args.empty())
            {
                sum->m_args.push_back(make_length(px, css_units_px));
                sum->m_signs.push_back(1);
            }
            return sum;
        }
        auto part = [](const ptr& value, float weight) {
            auto number     = std::make_shared<calc_expr>(k_value);
            number->m_value = weight;
            number->m_units = css_units_none;
            auto ret        = std::make_shared<calc_expr>(k_product);
            ret->m_type     = t_length;
            ret->m_args     = {value, number};
            ret->m_signs    = {1, 1};
            return ptr(ret);
        };
        auto ret     = std::make_shared<calc_expr>(k_sum);
        ret->m_type  = t_length;
        ret->m_args  = {part(from, a), part(to, b)};
        ret->m_signs = {1, 1};
        return ret;
    }

    bool calc_expr::parse_calc_size(const css_token_vector& args, int& basis, ptr& expr, bool max, bool flex)
    {
        css_token_vector first, second;
        bool             comma = false;
        for(const auto& t : args)
        {
            if(t.type == COMMA)
            {
                if(comma) return false;
                comma = true;
                continue;
            }
            (comma ? second : first).push_back(t);
        }
        if(!comma) return false;
        auto trim = [](css_token_vector& v) {
            while(!v.empty() && v.front().type == WHITESPACE) v.erase(v.begin());
            while(!v.empty() && v.back().type == WHITESPACE) v.pop_back();
        };
        trim(first);
        trim(second);
        if(first.empty() || second.empty()) return false;

        struct allow
        {
            bool old = t_size_allowed;
            explicit allow(bool on) { t_size_allowed = on; }
            ~allow() { t_size_allowed = old; }
        };
        ptr body;
        {
            allow       on(true);
            calc_parser parser(second);
            body = parser.parse_sum();
            parser.skip_ws();
            if(!body || !parser.at_end() || body->type() != t_length) return false;
        }

        const css_token& head = first.front();
        if(first.size() == 1 && head.type == IDENT)
        {
            std::string id = lowcase(head.name());
            int         keyword = id == "auto" && !max ? 0 : id == "min-content" ? 1 : id == "max-content" ? 2 : id == "fit-content" ? 3 : id == "stretch" ? 4 : -1;
            if(id == "content" && flex) keyword = calc_size_basis_content;
            if(keyword >= 0)
            {
                basis = keyword;
                expr  = body;
                return true;
            }
            if(id != "any" || body->uses_size()) return false;
            // a percentage of an indefinite size is 0 here, not auto
            expr  = body->with_size(make_length(0, css_units_px));
            basis = expr->has_percentage() ? 0 : -1;
            return true;
        }
        if(first.size() == 1 && head.type == CV_FUNCTION && lowcase(head.name()) == "calc-size")
        {
            ptr inner;
            if(!parse_calc_size(head.value, basis, inner, max, flex)) return false;
            expr = body->with_size(inner);
            return true;
        }
        allow       off(false);
        calc_parser parser(first);
        auto        length = parser.parse_sum();
        parser.skip_ws();
        if(!length || !parser.at_end() || length->type() != t_length) return false;
        basis = -1;
        expr  = body->with_size(length);
        return true;
    }

    calc_expr::ptr calc_expr::parse(const std::string& name, const css_token_vector& args)
    {
        std::string fn = lowcase(name);
        calc_parser parser(args);

        if(fn == "calc" || fn == "-webkit-calc" || fn == "-moz-calc")
        {
            auto ret = parser.parse_sum();
            parser.skip_ws();
            if(!parser.at_end()) return nullptr;
            return ret;
        }

        if(fn == "anchor" || fn == "anchor-size")
        {
            bool size = fn == "anchor-size";
            auto ret  = std::make_shared<calc_expr>(size ? k_anchor_size : k_anchor);
            ret->m_type = t_length;
            size_t i     = 0;
            bool   side  = false;
            for(; i < args.size() && args[i].type != COMMA; i++)
            {
                const auto& t = args[i];
                if(t.type == WHITESPACE) continue;
                if(t.type == IDENT && t.name().starts_with("--") && ret->m_anchor_name.empty())
                {
                    ret->m_anchor_name = t.name();
                    continue;
                }
                if(size)
                {
                    if(t.type != IDENT) return nullptr;
                    std::string k = lowcase(t.name());
                    if(k == "width" || k == "inline" || k == "self-inline") ret->m_anchor_size = az_width;
                    else if(k == "height" || k == "block" || k == "self-block") ret->m_anchor_size = az_height;
                    else return nullptr;
                    continue;
                }
                if(side) return nullptr;
                side = true;
                if(t.type == PERCENTAGE)
                {
                    ret->m_anchor_side    = as_percent;
                    ret->m_anchor_percent = t.n.number;
                    continue;
                }
                if(t.type != IDENT) return nullptr;
                std::string k = lowcase(t.name());
                if(k == "top") ret->m_anchor_side = as_top;
                else if(k == "bottom") ret->m_anchor_side = as_bottom;
                else if(k == "left") ret->m_anchor_side = as_left;
                else if(k == "right") ret->m_anchor_side = as_right;
                else if(k == "center") ret->m_anchor_side = as_center;
                else if(k == "start" || k == "self-start") ret->m_anchor_side = as_start;
                else if(k == "end" || k == "self-end") ret->m_anchor_side = as_end;
                else if(k == "inside") ret->m_anchor_side = as_inside;
                else if(k == "outside") ret->m_anchor_side = as_outside;
                else return nullptr;
            }
            if(!size && !side) return nullptr;
            if(i < args.size())
            {
                css_token_vector rest(args.begin() + i + 1, args.end());
                calc_parser      fb(rest);
                auto             fallback = fb.parse_sum();
                fb.skip_ws();
                if(!fallback || !fb.at_end() || fallback->m_type != t_length) return nullptr;
                ret->m_args.push_back(fallback);
            }
            return ret;
        }

        kind_t kind;
        if(fn == "min") kind = k_min;
        else if(fn == "max") kind = k_max;
        else if(fn == "clamp") kind = k_clamp;
        else if(fn == "round") kind = k_round_nearest;
        else if(fn == "mod") kind = k_mod;
        else if(fn == "rem") kind = k_rem;
        else if(fn == "abs") kind = k_abs;
        else if(fn == "sign") kind = k_sign;
        else if(fn == "sin") kind = k_sin;
        else if(fn == "cos") kind = k_cos;
        else if(fn == "tan") kind = k_tan;
        else if(fn == "pow") kind = k_pow;
        else if(fn == "sqrt") kind = k_sqrt;
        else if(fn == "exp") kind = k_exp;
        else if(fn == "log") kind = k_log;
        else if(fn == "hypot") kind = k_hypot;
        else return nullptr;

        auto ret = std::make_shared<calc_expr>(kind);
        const css_token_vector* list = &args;
        css_token_vector        rest;
        if(kind == k_round_nearest)
        {
            // round(<rounding-strategy>?, A, B?)
            size_t i = 0;
            while(i < args.size() && args[i].type == WHITESPACE) i++;
            if(i < args.size() && args[i].type == IDENT)
            {
                std::string s = lowcase(args[i].name());
                if(s == "nearest") kind = k_round_nearest;
                else if(s == "up") kind = k_round_up;
                else if(s == "down") kind = k_round_down;
                else if(s == "to-zero") kind = k_round_zero;
                else s.clear();
                if(!s.empty())
                {
                    i++;
                    while(i < args.size() && args[i].type == WHITESPACE) i++;
                    if(i >= args.size() || args[i].type != COMMA) return nullptr;
                    rest.assign(args.begin() + i + 1, args.end());
                    list = &rest;
                    ret  = std::make_shared<calc_expr>(kind);
                }
            }
        }
        if(kind == k_sin || kind == k_cos || kind == k_tan)
        {
            css_token_vector t;
            for(const auto& a : args)
            {
                if(a.type != WHITESPACE) t.push_back(a);
            }
            if(t.size() == 1 && t[0].type == DIMENSION)
            {
                std::string u = lowcase(t[0].unit());
                float       v = t[0].n.number, rad;
                if(u == "deg") rad = v * 3.14159265358979f / 180;
                else if(u == "rad") rad = v;
                else if(u == "grad") rad = v * 3.14159265358979f / 200;
                else if(u == "turn") rad = v * 2 * 3.14159265358979f;
                else return nullptr;
                auto value     = std::make_shared<calc_expr>(k_value);
                value->m_value = rad;
                ret->m_args.push_back(value);
                ret->m_type = t_number;
                return ret;
            }
        }
        calc_parser list_parser(*list);
        if(!list_parser.parse_list(ret->m_args)) return nullptr;
        const size_t n = ret->m_args.size();
        switch(kind)
        {
        case k_clamp: if(n != 3) return nullptr; break;
        case k_round_nearest: case k_round_up: case k_round_down: case k_round_zero:
            if(n != 1 && n != 2) return nullptr;
            // B defaults to 1, so A must be a number
            if(n == 1 && ret->m_args[0]->m_type != t_number) return nullptr;
            break;
        case k_mod: case k_rem: case k_pow: if(n != 2) return nullptr; break;
        case k_log: if(n != 1 && n != 2) return nullptr; break;
        case k_abs: case k_sign: case k_sin: case k_cos: case k_tan: case k_sqrt: case k_exp:
            if(n != 1) return nullptr;
            break;
        default: break;
        }
        ret->m_type = ret->m_args[0]->m_type;
        for(const auto& arg : ret->m_args)
        {
            if(arg->m_type != ret->m_type) return nullptr;
        }
        if(kind == k_sign) ret->m_type = t_number;
        if((kind == k_sin || kind == k_cos || kind == k_tan || kind == k_pow || kind == k_sqrt || kind == k_exp ||
            kind == k_log) && ret->m_args[0]->m_type != t_number)
        {
            return nullptr;
        }
        return ret;
    }

    float calc_expr::eval(const leaf_value& leaf) const
    {
        switch(m_kind)
        {
        case k_value:
            return m_units == css_units_none ? m_value : leaf(m_value, m_units);
        case k_size:
            return t_size;
        case k_sum:
            {
                float ret = 0;
                for(size_t i = 0; i < m_args.size(); i++)
                {
                    ret += m_args[i]->eval(leaf) * (float) m_signs[i];
                }
                return ret;
            }
        case k_product:
            {
                float ret = m_args[0]->eval(leaf);
                for(size_t i = 1; i < m_args.size(); i++)
                {
                    float v = m_args[i]->eval(leaf);
                    if(m_signs[i] < 0)
                    {
                        ret = v != 0 ? ret / v : 0;
                    } else
                    {
                        ret *= v;
                    }
                }
                return ret;
            }
        case k_min:
            {
                float ret = m_args[0]->eval(leaf);
                for(size_t i = 1; i < m_args.size(); i++)
                    ret = std::min(ret, m_args[i]->eval(leaf));
                return ret;
            }
        case k_max:
            {
                float ret = m_args[0]->eval(leaf);
                for(size_t i = 1; i < m_args.size(); i++)
                    ret = std::max(ret, m_args[i]->eval(leaf));
                return ret;
            }
        case k_clamp:
            {
                float mn = m_args[0]->eval(leaf);
                float val = m_args[1]->eval(leaf);
                float mx = m_args[2]->eval(leaf);
                return std::max(mn, std::min(val, mx));
            }
        case k_round_nearest:
        case k_round_up:
        case k_round_down:
        case k_round_zero:
            {
                float a = m_args[0]->eval(leaf), b = m_args.size() > 1 ? m_args[1]->eval(leaf) : 1.0f;
                if(b == 0) return 0;
                float q = a / b;
                q = m_kind == k_round_up ? std::ceil(q) : m_kind == k_round_down ? std::floor(q) :
                    m_kind == k_round_zero ? std::trunc(q) : std::floor(q + 0.5f);
                return q * b;
            }
        case k_mod:
        case k_rem:
            {
                float a = m_args[0]->eval(leaf), b = m_args[1]->eval(leaf);
                if(b == 0) return 0;
                return m_kind == k_mod ? a - b * std::floor(a / b) : a - b * std::trunc(a / b);
            }
        case k_abs: return std::fabs(m_args[0]->eval(leaf));
        case k_sign:
            {
                float a = m_args[0]->eval(leaf);
                return (float) ((a > 0) - (a < 0));
            }
        case k_sin: return std::sin(m_args[0]->eval(leaf));
        case k_cos: return std::cos(m_args[0]->eval(leaf));
        case k_tan: return std::tan(m_args[0]->eval(leaf));
        case k_pow: return std::pow(m_args[0]->eval(leaf), m_args[1]->eval(leaf));
        case k_sqrt: return std::sqrt(std::max(0.0f, m_args[0]->eval(leaf)));
        case k_exp: return std::exp(m_args[0]->eval(leaf));
        case k_log:
            {
                float a = m_args[0]->eval(leaf);
                if(a <= 0) return 0;
                if(m_args.size() == 1) return std::log(a);
                float b = m_args[1]->eval(leaf);
                return b > 0 && b != 1 ? std::log(a) / std::log(b) : 0;
            }
        case k_hypot:
            {
                float s = 0;
                for(const auto& arg : m_args)
                {
                    float v = arg->eval(leaf);
                    s += v * v;
                }
                return std::sqrt(s);
            }
        case k_anchor:
        case k_anchor_size:
            {
                float v = 0;
                if(t_anchor_resolver && (*t_anchor_resolver)(*this, v)) return v;
                if(!m_args.empty()) return m_args[0]->eval(leaf);
                // NaN makes the property behave as auto
                return std::numeric_limits<float>::quiet_NaN();
            }
        }
        return 0;
    }

    bool calc_expr::has_percentage() const
    {
        if(m_kind == k_value) return m_units == css_units_percentage;
        return std::any_of(m_args.begin(), m_args.end(), [](const ptr& arg) { return arg->has_percentage(); });
    }

    bool calc_expr::has_length_leaf() const
    {
        if(m_kind == k_value) return m_units != css_units_none;
        if(m_kind == k_size || m_kind == k_anchor || m_kind == k_anchor_size) return true;
        return std::any_of(m_args.begin(), m_args.end(), [](const ptr& arg) { return arg->has_length_leaf(); });
    }

    bool calc_expr::eval_absolute_number(float& out) const
    {
        if(m_type != t_number || uses_anchor() || uses_size()) return false;
        bool absolute = true;
        out           = eval([&](float v, css_units u) -> float {
            switch(u)
            {
            case css_units_px: return v;
            case css_units_in: return v * 96;
            case css_units_cm: return v * 96 / 2.54f;
            case css_units_mm: return v * 96 / 25.4f;
            case css_units_q: return v * 96 / 101.6f;
            case css_units_pt: return v * 96 / 72;
            case css_units_pc: return v * 16;
            default: absolute = false; return 0;
            }
        });
        return absolute && out == out;
    }

    bool calc_expr::is_resolved() const
    {
        if(m_kind == k_value)
            return m_units == css_units_none || m_units == css_units_px || m_units == css_units_percentage;
        return std::all_of(m_args.begin(), m_args.end(), [](const ptr& arg) { return arg->is_resolved(); });
    }

    calc_expr::ptr calc_expr::map_leaves(const std::function<std::pair<float, css_units>(float, css_units)>& func) const
    {
        auto ret = std::make_shared<calc_expr>(*this);
        if(m_kind == k_value)
        {
            if(m_units != css_units_none)
            {
                auto v      = func(m_value, m_units);
                ret->m_value = v.first;
                ret->m_units = v.second;
            }
        } else
        {
            for(auto& arg : ret->m_args)
            {
                arg = arg->map_leaves(func);
            }
        }
        return ret;
    }

    std::string calc_expr::to_string() const
    {
        auto join = [this](const char* name, const char* sep) {
            std::string s = name;
            s            += "(";
            for(size_t i = 0; i < m_args.size(); i++)
            {
                if(i) s += sep;
                s += m_args[i]->to_string();
            }
            return s + ")";
        };
        switch(m_kind)
        {
        case k_size:
            return "size";
        case k_value:
            return std::to_string(m_value) + (m_units == css_units_none ? "" : std::string(css_values(css_units_strings).value_by_index(m_units)));
        case k_sum:
            {
                std::string s = "(";
                for(size_t i = 0; i < m_args.size(); i++)
                {
                    if(i) s += m_signs[i] > 0 ? " + " : " - ";
                    s += m_args[i]->to_string();
                }
                return s + ")";
            }
        case k_product:
            {
                std::string s = "(";
                for(size_t i = 0; i < m_args.size(); i++)
                {
                    if(i) s += m_signs[i] > 0 ? " * " : " / ";
                    s += m_args[i]->to_string();
                }
                return s + ")";
            }
        case k_min:
            return join("min", ", ");
        case k_max:
            return join("max", ", ");
        case k_clamp:
            return join("clamp", ", ");
        case k_round_nearest: return join("round", ", ");
        case k_round_up: return "round(up, " + join("", ", ").substr(1);
        case k_round_down: return "round(down, " + join("", ", ").substr(1);
        case k_round_zero: return "round(to-zero, " + join("", ", ").substr(1);
        case k_mod: return join("mod", ", ");
        case k_rem: return join("rem", ", ");
        case k_abs: return join("abs", ", ");
        case k_sign: return join("sign", ", ");
        case k_sin: return join("sin", ", ");
        case k_cos: return join("cos", ", ");
        case k_tan: return join("tan", ", ");
        case k_pow: return join("pow", ", ");
        case k_sqrt: return join("sqrt", ", ");
        case k_exp: return join("exp", ", ");
        case k_log: return join("log", ", ");
        case k_hypot: return join("hypot", ", ");
        case k_anchor: return "anchor(" + m_anchor_name + ")";
        case k_anchor_size: return "anchor-size(" + m_anchor_name + ")";
        }
        return {};
    }
} // namespace yurba::html
