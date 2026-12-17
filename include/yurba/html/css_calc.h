#ifndef YURBA_HTML_CSS_CALC_H
#define YURBA_HTML_CSS_CALC_H

#include <functional>
#include <memory>
#include <vector>
#include "css_tokenizer.h"
#include "css_values.h"

namespace yurba::html
{
    // Immutable after parsing; converting units makes a new tree.
    class calc_expr
    {
      public:
        using ptr        = std::shared_ptr<const calc_expr>;
        // to px; css_units_none returns the number as is
        using leaf_value = std::function<float(float value, css_units units)>;

        enum kind_t
        {
            k_value,
            k_sum,     // args[0] (+|-) args[1] (+|-) ...; signs in m_signs
            k_product, // args[0] (*|/) args[1] ...; m_signs: +1 multiply, -1 divide
            k_min,
            k_max,
            k_clamp,
            // trig angles are radians
            k_round_nearest,
            k_round_up,
            k_round_down,
            k_round_zero,
            k_mod,
            k_rem,
            k_abs,
            k_sign,
            k_sin,
            k_cos,
            k_tan,
            k_pow,
            k_sqrt,
            k_exp,
            k_log,
            k_hypot,
            // resolved during layout; args[0] is the fallback
            k_anchor,
            k_anchor_size,
            // the keyword size of calc-size()
            k_size,
        };
        enum anchor_side_t
        {
            as_top, as_bottom, as_left, as_right, as_center, as_start, as_end, as_inside, as_outside, as_percent,
        };
        // az_default: the property's own axis
        enum anchor_size_t
        {
            az_default, az_width, az_height,
        };
        // false: no anchor, so the fallback applies
        using anchor_resolver = std::function<bool(const calc_expr& expr, float& out)>;
        static void set_anchor_resolver(const anchor_resolver* resolver);
        bool        uses_anchor() const;
        // basis: a width keyword, or -1 for a length already put in the expression
        static bool parse_calc_size(const css_token_vector& args, int& basis, ptr& expr, bool max, bool flex = false);
        static void set_size(float size);
        // at most budget nodes, nested calc-size() expanded
        bool fits(int& budget) const;
        bool        uses_size() const;
        ptr         with_size(const ptr& value) const;
        // a * from + b * to
        static ptr  make_mix(const ptr& from, float a, const ptr& to, float b);
        static ptr  make_size();
        // adds this times k to size * s + px + percent %; false if it isn't that simple
        bool        linear(float k, float& s, float& px, float& percent) const;
        static ptr  make_length(float value, css_units units);
        kind_t      kind() const { return m_kind; }
        const std::string& anchor_name() const { return m_anchor_name; }
        int         anchor_side() const { return m_anchor_side; }
        float       anchor_percent() const { return m_anchor_percent; }
        int         anchor_size() const { return m_anchor_size; }

        enum type_t
        {
            t_number,
            t_length, // length and/or percentage
        };

        // nullptr on a syntax error
        static ptr parse(const std::string& name, const css_token_vector& args);
        static bool is_math_function(const std::string& name);

        float  eval(const leaf_value& leaf) const;
        type_t type() const { return m_type; }
        bool   has_percentage() const;
        // a length or percentage leaf: a number made by length / length
        bool   has_length_leaf() const;
        // a number made by dividing absolute lengths (calc(10px / 5px)); false if a leaf is relative (vw, em, %)
        bool   eval_absolute_number(float& out) const;
        // only px, % and plain numbers remain
        bool   is_resolved() const;
        ptr    map_leaves(const std::function<std::pair<float, css_units>(float, css_units)>& func) const;

        std::string to_string() const;

        calc_expr(kind_t kind) : m_kind(kind) {}

      private:
        kind_t           m_kind;
        type_t           m_type   = t_number;
        float            m_value  = 0;
        css_units        m_units  = css_units_none;
        std::vector<ptr> m_args;
        std::vector<int> m_signs;
        std::string      m_anchor_name;
        int              m_anchor_side    = as_inside;
        float            m_anchor_percent = 0;
        int              m_anchor_size    = az_default;

        friend class calc_parser;
    };
} // namespace yurba::html

#endif // YURBA_HTML_CSS_CALC_H
