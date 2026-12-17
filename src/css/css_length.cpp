#include "html.h"
#include "css_length.h"

namespace yurba::html
{

    bool css_length::from_token(const css_token& token, int options, css_values keywords)
    {
        // NaN can come from tokens built in code
        if(is_one_of(token.type, NUMBER, DIMENSION, PERCENTAGE) &&
           (token.n.number != token.n.number || ((options & f_positive) && token.n.number < 0)))
        {
            return false;
        }

        if(token.type == CV_FUNCTION && calc_expr::is_math_function(token.name()))
        {
            auto expr = calc_expr::parse(token.name(), token.value);
            if(!expr)
            {
                return false;
            }
            if(expr->type() == calc_expr::t_number)
            {
                if(!(options & (f_number | f_integer)))
                {
                    return false;
                }
                // length / length: the consumers of numbers ignore units, so only absolute lengths fold here
                if(expr->has_length_leaf())
                {
                    float number = 0;
                    if(!expr->eval_absolute_number(number)) return false;
                    m_is_predefined = false;
                    m_value         = number;
                    m_units         = css_units_none;
                    m_calc.reset();
                    return true;
                }
            } else
            {
                if(!(options & f_length))
                {
                    if(!(options & f_percentage) || !expr->has_percentage())
                    {
                        return false;
                    }
                }
                if(!(options & f_percentage) && expr->has_percentage())
                {
                    return false;
                }
            }
            set_calc(expr);
            return true;
        }
        if(token.type == IDENT)
        {
            auto idx = keywords.value_index(lowcase(token.name()));
            if(!idx.has_value())
            {
                return false;
            }
            m_predef        = idx.value();
            m_is_predefined = true;
            return true;
        }
        if(token.type == DIMENSION)
        {
            if(!(options & f_length))
            {
                return false;
            }

            auto idx = css_values(css_units_strings).value_index(lowcase(token.unit()));
            if(!idx.has_value() || idx.value() == css_units_none || idx.value() == css_units_percentage)
            {
                return false;
            }

            m_value         = token.n.number;
            m_units         = static_cast<css_units>(idx.value());
            m_is_predefined = false;
            return true;
        }
        if(token.type == PERCENTAGE)
        {
            if(!(options & f_percentage))
            {
                return false;
            }

            m_value         = token.n.number;
            m_units         = css_units_percentage;
            m_is_predefined = false;
            return true;
        }
        if(token.type == NUMBER)
        {
            if(!(options & (f_number | f_integer)) && pixel_t(token.n.number) != 0_px)
            {
                return false;
            }
            if(!(options & (f_number | f_integer | f_length)) && pixel_t(token.n.number) == 0_px)
            {
                return false;
            }
            if((options & f_integer) && token.n.number_type != css_number_integer)
            {
                return false;
            }

            m_value         = token.n.number;
            m_units         = css_units_none;
            m_is_predefined = false;
            return true;
        }
        return false;
    }

    bool css_length::from_calc_size(const css_token& token, bool max, bool flex)
    {
        int            basis = -1;
        calc_expr::ptr expr;
        if(!calc_expr::parse_calc_size(token.value, basis, expr, max, flex)) return false;
        set_calc_size(basis, expr);
        m_basis_flags = (m_basis_flags & ~flag_any_basis) | (basis < 0 ? flag_any_basis : 0);
        for(const auto& tok : token.value)
        {
            if(tok.type == WHITESPACE) continue;
            if(tok.ident() == "any") set_any_basis();
            if(tok.type == PERCENTAGE) set_percent_basis();
            break;
        }
        return true;
    }

    void css_length::set_calc_size(int basis, const calc_expr::ptr& expr)
    {
        set_calc(expr);
        m_size_basis = static_cast<int8_t>(basis);
    }

    void css_length::set_calc(const calc_expr::ptr& expr)
    {
        m_is_predefined = false;
        // anchor() is only known during layout
        if((expr->type() == calc_expr::t_number || !expr->has_percentage()) && !expr->uses_anchor() && !expr->uses_size())
        {
            bool        foldable = true;
            css_units   units    = expr->type() == calc_expr::t_number ? css_units_none : css_units_px;
            float       value    = expr->eval([&](float val, css_units u) {
                if(u != css_units_px) foldable = false;
                return val;
            });
            if(foldable)
            {
                m_value = value;
                m_units = units;
                m_calc.reset();
                return;
            }
        }
        m_value = 0;
        m_units = css_units_calc;
        m_calc  = expr;
    }

    bool css_length::has_percentage() const
    {
        if(m_is_predefined) return false;
        if(m_units == css_units_percentage) return true;
        return m_units == css_units_calc && m_calc && m_calc->has_percentage();
    }

    pixel_t css_length::calc_percent_expr(pixel_t width) const
    {
        if(!m_calc) return 0_px;
        // units are normally px already; otherwise assume a 16px font
        return pixel_t(m_calc->eval([&](float val, css_units units) -> float {
            switch(units)
            {
            case css_units_percentage:
                return static_cast<float>(width) * val / 100.0f;
            case css_units_em:
            case css_units_rem:
                return val * 16.0f;
            case css_units_ex:
            case css_units_ch:
                return val * 8.0f;
            case css_units_pt:
                return val * 96.0f / 72.0f;
            default:
                return val;
            }
        }));
    }

    std::string css_length::to_string() const
    {
        if(m_is_predefined)
        {
            return "def(" + std::to_string(m_predef) + ")";
        }
        if(m_units == css_units_calc && m_calc)
        {
            return "calc" + m_calc->to_string();
        }
        std::string res  = std::to_string(m_value) + "{";
        res             += css_values(css_units_strings).value_by_index(m_units);
        res             += "}";
        return res;
    }

    css_length css_length::predef_value(int val)
    {
        css_length len;
        len.predef(val);
        return len;
    }

} // namespace yurba::html
