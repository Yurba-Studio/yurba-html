#include "html.h"
#include "css_property_registry.h"
#include "css_parser.h"
#include "css_length.h"
#include "document.h"
#include <cmath>
#include <cstdio>

namespace yurba::html
{
    bool parse_property_syntax(const std::string& syntax, int& kind)
    {
        std::string s = trim(syntax);
        if(s == "*")
        {
            kind = registered_property::k_any;
            return true;
        }
        if(s.empty()) return false;
        // the first alternative decides the type: "<length> | auto" is a length
        size_t bar   = s.find('|');
        std::string first = trim(s.substr(0, bar));
        if(first.empty()) return false;
        if(first.back() == '+' || first.back() == '#')
        {
            kind = registered_property::k_any;
            return true;
        }
        static const struct
        {
            const char* name;
            int         kind;
        } types[] = {
            {"<length>", registered_property::k_length},
            {"<number>", registered_property::k_number},
            {"<integer>", registered_property::k_integer},
            {"<percentage>", registered_property::k_percentage},
            {"<length-percentage>", registered_property::k_length_percentage},
            {"<angle>", registered_property::k_angle},
            {"<time>", registered_property::k_time},
            {"<color>", registered_property::k_color},
        };
        for(const auto& t : types)
        {
            if(first == t.name)
            {
                kind = t.kind;
                return true;
            }
        }
        kind = registered_property::k_any;
        return first[0] == '<' ? first.back() == '>' : true;
    }

    bool parse_property_rule(const css_token_vector& block, registered_property& out, document_container* container)
    {
        raw_declaration::vector decls;
        raw_rule::vector        rules;
        css_parser(block).consume_style_block_contents(decls, rules);
        bool has_syntax = false, has_inherits = false;
        for(const auto& decl : decls)
        {
            std::string      name  = lowcase(decl.name);
            css_token_vector value = decl.value;
            if(name == "syntax")
            {
                remove_whitespace(value);
                if(value.size() != 1 || value[0].type != STRING || !parse_property_syntax(value[0].str(), out.kind))
                {
                    return false;
                }
                has_syntax = true;
            } else if(name == "inherits")
            {
                remove_whitespace(value);
                if(value.size() != 1 || value[0].type != IDENT) return false;
                std::string v = lowcase(value[0].name());
                if(v != "true" && v != "false") return false;
                out.inherits = v == "true";
                has_inherits = true;
            } else if(name == "initial-value")
            {
                while(!value.empty() && value.front().type == WHITESPACE) value.erase(value.begin());
                while(!value.empty() && value.back().type == WHITESPACE) value.pop_back();
                out.initial = value;
            }
        }
        // a typed initial value must be computationally independent
        if(!has_syntax || !has_inherits) return false;
        if(out.kind != registered_property::k_any)
        {
            typed_value v;
            if(out.initial.empty() || !parse_typed_value(out.initial, out.kind, v, nullptr, font_metrics())) return false;
        }
        (void) container;
        return true;
    }

    namespace
    {
        bool angle_degrees(const css_token& tok, float& out)
        {
            if(tok.type == NUMBER && tok.n.number == 0)
            {
                out = 0;
                return true;
            }
            if(tok.type != DIMENSION) return false;
            std::string unit = lowcase(tok.unit());
            float       n    = tok.n.number;
            if(unit == "deg") out = n;
            else if(unit == "rad") out = n * 180.0f / 3.14159265358979f;
            else if(unit == "grad") out = n * 0.9f;
            else if(unit == "turn") out = n * 360.0f;
            else return false;
            return true;
        }
    } // namespace

    bool parse_typed_value(const css_token_vector& input, int kind, typed_value& out, const document* doc,
                           const font_metrics& fm)
    {
        css_token_vector tokens = input;
        remove_whitespace(tokens);
        if(tokens.size() != 1) return false;
        const css_token& tok = tokens[0];
        out                  = typed_value();
        out.kind             = kind;
        switch(kind)
        {
        case registered_property::k_number:
        case registered_property::k_integer:
            if(tok.type != NUMBER) return false;
            if(kind == registered_property::k_integer && tok.n.number_type != css_number_integer) return false;
            out.number = tok.n.number;
            return true;
        case registered_property::k_percentage:
            if(tok.type != PERCENTAGE) return false;
            out.number  = tok.n.number;
            out.percent = true;
            return true;
        case registered_property::k_angle:
            return angle_degrees(tok, out.number);
        case registered_property::k_time:
            {
                if(tok.type != DIMENSION) return false;
                std::string unit = lowcase(tok.unit());
                if(unit == "s") out.number = tok.n.number;
                else if(unit == "ms") out.number = tok.n.number / 1000;
                else return false;
                return true;
            }
        case registered_property::k_color:
            return parse_color(tok, out.color, doc ? doc->container() : nullptr);
        case registered_property::k_length:
        case registered_property::k_length_percentage:
            {
                css_length len;
                int        options = kind == registered_property::k_length ? f_length : f_length_percentage;
                if(!len.from_token(tok, options)) return false;
                if(len.units() == css_units_percentage)
                {
                    out.number  = len.val();
                    out.percent = true;
                    return true;
                }
                if(doc)
                {
                    out.number = (float) doc->to_pixels(len, fm, 0_px);
                } else
                {
                    // @property initial values allow absolute units only
                    if(len.units() != css_units_px && len.units() != css_units_none) return false;
                    out.number = len.val();
                }
                return true;
            }
        }
        return false;
    }

    typed_value interpolate_typed(const typed_value& a, const typed_value& b, double t)
    {
        if(a.kind != b.kind || a.percent != b.percent || a.kind == registered_property::k_any) return t < 0.5 ? a : b;
        typed_value r = a;
        if(a.kind == registered_property::k_color)
        {
            double alpha = a.color.alpha + (b.color.alpha - a.color.alpha) * t;
            if(alpha <= 0)
            {
                r.color = web_color(0, 0, 0, 0);
                return r;
            }
            auto ch = [&](byte ca, byte cb) {
                double v = (ca * (a.color.alpha / 255.0) + (cb * (b.color.alpha / 255.0) - ca * (a.color.alpha / 255.0)) * t) /
                           (alpha / 255.0);
                return static_cast<byte>(std::max(0.0, std::min(255.0, std::round(v))));
            };
            r.color = web_color(ch(a.color.red, b.color.red), ch(a.color.green, b.color.green),
                                ch(a.color.blue, b.color.blue), static_cast<byte>(std::round(std::min(255.0, alpha))));
            return r;
        }
        r.number = static_cast<float>(a.number + (b.number - a.number) * t);
        if(a.kind == registered_property::k_integer) r.number = std::round(r.number);
        return r;
    }

    css_token_vector typed_to_tokens(const typed_value& v)
    {
        char buf[96];
        switch(v.kind)
        {
        case registered_property::k_color:
            snprintf(buf, sizeof(buf), "rgba(%d, %d, %d, %g)", v.color.red, v.color.green, v.color.blue,
                     v.color.alpha / 255.0);
            break;
        case registered_property::k_angle:
            snprintf(buf, sizeof(buf), "%gdeg", v.number);
            break;
        case registered_property::k_time:
            snprintf(buf, sizeof(buf), "%gs", v.number);
            break;
        case registered_property::k_length:
        case registered_property::k_length_percentage:
        case registered_property::k_percentage:
            snprintf(buf, sizeof(buf), v.percent ? "%g%%" : "%gpx", v.number);
            break;
        default:
            snprintf(buf, sizeof(buf), "%g", v.number);
            break;
        }
        return normalize(std::string(buf), f_componentize);
    }
} // namespace yurba::html
