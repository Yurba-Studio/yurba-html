#ifndef YURBA_HTML_CSS_PROPERTY_REGISTRY_H
#define YURBA_HTML_CSS_PROPERTY_REGISTRY_H

#include "css_tokenizer.h"
#include "web_color.h"
#include "types.h"
#include <string>

namespace yurba::html
{
    class document;

    // kind: the syntax type its values interpolate as
    struct registered_property
    {
        enum kind_t
        {
            k_any, // "*" or unsupported syntax; values stay tokens and animate discretely
            k_length,
            k_number,
            k_integer,
            k_percentage,
            k_length_percentage,
            k_angle,
            k_time,
            k_color,
        };
        int              kind     = k_any;
        bool             inherits = true;
        css_token_vector initial; // empty means the guaranteed-invalid value
    };

    // px, %, deg or s, or a color
    struct typed_value
    {
        int       kind = registered_property::k_any;
        float     number = 0;
        bool      percent = false; // a <length-percentage> given as a percentage
        web_color color;
    };

    // "<length> | <percentage>" yields the first type's kind
    bool parse_property_syntax(const std::string& syntax, int& kind);
    bool parse_property_rule(const css_token_vector& block, registered_property& out, document_container* container);
    // lengths come out in px; relative units resolve against fm
    bool parse_typed_value(const css_token_vector& tokens, int kind, typed_value& out, const document* doc,
                           const font_metrics& fm);
    typed_value      interpolate_typed(const typed_value& a, const typed_value& b, double t);
    css_token_vector typed_to_tokens(const typed_value& v);
} // namespace yurba::html

#endif // YURBA_HTML_CSS_PROPERTY_REGISTRY_H
