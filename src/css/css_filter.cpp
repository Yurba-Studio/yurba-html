#include "html.h"
#include "css_filter.h"
#include <algorithm>
#include <cmath>

namespace yurba::html
{
    namespace
    {
        std::vector<css_token> filter_args(const css_token& fn)
        {
            std::vector<css_token> ret;
            for(const auto& tok : fn.value)
            {
                if(tok.type != WHITESPACE && tok.type != COMMA) ret.push_back(tok);
            }
            return ret;
        }

        bool parse_amount(const css_token& tok, float& out)
        {
            if(tok.type == NUMBER)
            {
                out = tok.n.number;
            } else if(tok.type == PERCENTAGE)
            {
                out = tok.n.number / 100.0f;
            } else
            {
                css_length len;
                if(tok.type != CV_FUNCTION || !len.from_token(tok, f_number)) return false;
                out = len.val();
            }
            return out >= 0;
        }

        bool parse_degrees(const css_token& tok, float& out)
        {
            if(tok.type == NUMBER && tok.n.number == 0)
            {
                out = 0;
                return true;
            }
            if(tok.type != DIMENSION) return false;
            std::string unit = lowcase(tok.unit());
            double      v    = tok.n.number;
            if(unit == "deg") out = static_cast<float>(v);
            else if(unit == "rad") out = static_cast<float>(v * 180 / 3.14159265358979323846);
            else if(unit == "grad") out = static_cast<float>(v * 0.9);
            else if(unit == "turn") out = static_cast<float>(v * 360);
            else return false;
            return true;
        }
    } // namespace

    bool parse_filter(const css_token_vector& tokens, css_filter& out, document_container* container)
    {
        out.clear();
        if(tokens.size() == 1 && tokens[0].ident() == "none") return true;
        for(const auto& tok : tokens)
        {
            if(tok.type == WHITESPACE) continue;
            if(tok.type != CV_FUNCTION) return false;
            std::string            name = lowcase(tok.name());
            std::vector<css_token> args = filter_args(tok);
            css_filter_function    fn;

            static const std::pair<const char*, css_filter_function::kind_t> amounts[] = {
                {"brightness", css_filter_function::k_brightness},
                {"contrast", css_filter_function::k_contrast},
                {"grayscale", css_filter_function::k_grayscale},
                {"invert", css_filter_function::k_invert},
                {"opacity", css_filter_function::k_opacity},
                {"saturate", css_filter_function::k_saturate},
                {"sepia", css_filter_function::k_sepia},
            };
            auto amount = std::find_if(std::begin(amounts), std::end(amounts),
                                       [&](const auto& a) { return name == a.first; });
            if(amount != std::end(amounts))
            {
                if(args.size() > 1) return false;
                fn.kind = amount->second;
                if(!args.empty() && !parse_amount(args[0], fn.amount)) return false;
                if(fn.kind == css_filter_function::k_grayscale || fn.kind == css_filter_function::k_invert ||
                   fn.kind == css_filter_function::k_opacity || fn.kind == css_filter_function::k_sepia)
                {
                    fn.amount = std::min(fn.amount, 1.0f);
                }
            } else if(name == "blur")
            {
                if(args.size() > 1) return false;
                fn.kind = css_filter_function::k_blur;
                fn.blur = css_length(0, css_units_px);
                if(!args.empty() && !fn.blur.from_token(args[0], f_length | f_positive)) return false;
            } else if(name == "hue-rotate")
            {
                if(args.size() > 1) return false;
                fn.kind   = css_filter_function::k_hue_rotate;
                fn.amount = 0;
                if(!args.empty() && !parse_degrees(args[0], fn.amount)) return false;
            } else if(name == "drop-shadow")
            {
                // <color>? && <length>{2,3}
                fn.kind = css_filter_function::k_drop_shadow;
                fn.blur = css_length(0, css_units_px);
                css_length lengths[3];
                int        count     = 0;
                bool       has_color = false;
                for(const auto& arg : args)
                {
                    css_length len;
                    if(count < 3 && len.from_token(arg, f_length))
                    {
                        lengths[count++] = len;
                    } else if(!has_color && parse_color(arg, fn.color, container))
                    {
                        has_color = true;
                    } else
                    {
                        return false;
                    }
                }
                if(count < 2) return false;
                fn.x = lengths[0];
                fn.y = lengths[1];
                if(count == 3)
                {
                    if(lengths[2].val() < 0) return false;
                    fn.blur = lengths[2];
                }
            } else
            {
                return false;
            }
            out.push_back(fn);
        }
        return !out.empty();
    }

    bool filter_syntax_ok(const css_token_vector& tokens, document_container* container)
    {
        css_filter filter;
        if(parse_filter(tokens, filter, container)) return true;
        css_token_vector rest;
        bool             url = false;
        for(const auto& tok : tokens)
        {
            if(tok.type == URL || (tok.type == CV_FUNCTION && lowcase(tok.name()) == "url"))
            {
                url = true;
                continue;
            }
            // none only alone
            if(tok.type != WHITESPACE && tok.type != CV_FUNCTION) return false;
            rest.push_back(tok);
        }
        return url && (std::ranges::all_of(rest, [](const css_token& t) { return t.type == WHITESPACE; }) ||
                       parse_filter(rest, filter, container));
    }

    void filter_extent(const css_filter& filter, pixel_t& left, pixel_t& top, pixel_t& right, pixel_t& bottom)
    {
        // extents add up: each function works on the previous one's output
        left = top = right = bottom = 0;
        for(const auto& fn : filter)
        {
            if(fn.kind == css_filter_function::k_blur)
            {
                pixel_t e  = fn.blur.calc_percent(0_px) * 3_px;
                left      += e;
                top       += e;
                right     += e;
                bottom    += e;
            } else if(fn.kind == css_filter_function::k_drop_shadow)
            {
                pixel_t e  = fn.blur.calc_percent(0_px) * 1.5f;
                pixel_t dx = fn.x.calc_percent(0_px);
                pixel_t dy = fn.y.calc_percent(0_px);
                left       = std::max(left, left + e - dx);
                right      = std::max(right, right + e + dx);
                top        = std::max(top, top + e - dy);
                bottom     = std::max(bottom, bottom + e + dy);
            }
        }
    }
} // namespace yurba::html
