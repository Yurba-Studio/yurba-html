#ifndef YURBA_HTML_CSS_LENGTH_H
#define YURBA_HTML_CSS_LENGTH_H

#include <string>
#include "css_tokenizer.h"
#include "css_values.h"
#include "pixel_type.h"
#include "css_calc.h"
#include <memory>

namespace yurba::html
{
    // from_token option flags
    enum
    {
        f_length            = 1,                       // includes unitless zero
        f_percentage        = 2,
        f_length_percentage = f_length | f_percentage,
        f_number            = 4,
        f_integer           = 8,
        f_positive          = 16                       // non-negative
    };

    // one pointer, heap only when there is an expression: a computed style holds over a hundred lengths
    class calc_ref
    {
        calc_expr::ptr* m_p = nullptr;
        static inline const calc_expr::ptr s_none;

      public:
        calc_ref() = default;
        calc_ref(const calc_ref& o) : m_p(o.m_p ? new calc_expr::ptr(*o.m_p) : nullptr) {}
        calc_ref(calc_ref&& o) noexcept : m_p(o.m_p) { o.m_p = nullptr; }
        ~calc_ref() { delete m_p; }
        calc_ref& operator=(const calc_ref& o)
        {
            if(this != &o) *this = o.get();
            return *this;
        }
        calc_ref& operator=(calc_ref&& o) noexcept
        {
            if(this != &o)
            {
                delete m_p;
                m_p   = o.m_p;
                o.m_p = nullptr;
            }
            return *this;
        }
        calc_ref& operator=(const calc_expr::ptr& expr)
        {
            if(!expr) reset();
            else if(m_p) *m_p = expr;
            else m_p = new calc_expr::ptr(expr);
            return *this;
        }
        void reset()
        {
            delete m_p;
            m_p = nullptr;
        }
        const calc_expr::ptr& get() const { return m_p ? *m_p : s_none; }
        explicit operator bool() const { return m_p && *m_p; }
        const calc_expr* operator->() const { return m_p->get(); }
    };

    class css_length
    {
        union {
            float m_value = 0;
            int   m_predef;
        };
        css_units m_units         = css_units_none;
        bool      m_is_predefined = false;
        int8_t    m_size_basis    = -1; // calc_size_basis_*, -1 if none
        uint8_t   m_basis_flags   = 0;  // any_basis, percent_basis
        calc_ref  m_calc; // set iff m_units == css_units_calc

        enum : uint8_t
        {
            flag_any_basis     = 1,
            flag_percent_basis = 2
        };

      public:
        css_length() = default;
        css_length(float val, css_units units = css_units_px);
        css_length& operator=(float val);

        bool              is_predefined() const;
        void              predef(int val);
        int               predef() const;
        static css_length predef_value(int val = 0);
        void              set_value(float val, css_units units);
        float             val() const;
        css_units         units() const;
        // nullptr for plain values
        const calc_expr::ptr& calc() const { return m_calc.get(); }
        void              set_calc(const calc_expr::ptr& expr);
        // a calc-size() with a length basis becomes a plain calc()
        bool              from_calc_size(const css_token& token, bool max = false, bool flex = false);
        void              set_calc_size(int basis, const calc_expr::ptr& expr);
        bool              is_calc_size() const { return m_size_basis >= 0 && m_calc; }
        int               size_basis() const { return m_size_basis; }
        // interpolates with every keyword
        bool              any_basis() const { return m_basis_flags & flag_any_basis; }
        void              set_any_basis() { m_basis_flags |= flag_any_basis; }
        // doesn't interpolate with the keywords
        bool              percent_basis() const { return m_basis_flags & flag_percent_basis; }
        void              set_percent_basis() { m_basis_flags = flag_percent_basis; }
        // an interpolated calc-size() stays one even when nothing of the size is left
        void              keep_calc(const calc_expr::ptr& expr) { m_calc = expr; }
        // calc() expressions are equal only if they are the same object
        bool same_as(const css_length& o) const
        {
            if(m_units != o.m_units || m_is_predefined != o.m_is_predefined || m_size_basis != o.m_size_basis ||
               m_basis_flags != o.m_basis_flags || m_calc.get() != o.m_calc.get())
                return false;
            return m_is_predefined ? m_predef == o.m_predef : m_value == o.m_value;
        }
        // including inside math expressions
        bool              has_percentage() const;
        pixel_t           calc_percent(pixel_t width) const;
        bool              from_token(const css_token& token, int options, css_values predefined_keywords = {});
        std::string       to_string() const;

      private:
        pixel_t calc_percent_expr(pixel_t width) const;
    };

    static_assert(sizeof(css_length) == 8 + sizeof(void*), "css_length grew");

    using length_vector = std::vector<css_length>;

    inline css_length::css_length(float val, css_units units) :
        m_value(val),
        m_units(units)
    {
    }

    inline css_length& css_length::operator=(float val)
    {
        m_value         = val;
        m_units         = css_units_px;
        m_calc.reset();
        m_is_predefined = false;
        return *this;
    }

    inline bool css_length::is_predefined() const
    {
        return m_is_predefined;
    }

    inline void css_length::predef(int val)
    {
        m_predef        = val;
        m_is_predefined = true;
        m_calc.reset();
    }

    inline int css_length::predef() const
    {
        if(m_is_predefined)
        {
            return m_predef;
        }
        return 0;
    }

    inline void css_length::set_value(float val, css_units units)
    {
        m_value         = val;
        m_is_predefined = false;
        m_units         = units;
        m_calc.reset();
    }

    inline float css_length::val() const
    {
        if(!m_is_predefined)
        {
            return m_value;
        }
        return 0;
    }

    inline css_units css_length::units() const
    {
        return m_units;
    }

    inline pixel_t css_length::calc_percent(pixel_t width) const
    {
        if(!is_predefined())
        {
            if(units() == css_units_percentage)
            {
                return width * m_value / 100.0_px;
            }
            if(units() == css_units_calc)
            {
                return calc_percent_expr(width);
            }
            return static_cast<pixel_t>(val());
        }
        return 0_px;
    }
} // namespace yurba::html

#endif // YURBA_HTML_CSS_LENGTH_H
