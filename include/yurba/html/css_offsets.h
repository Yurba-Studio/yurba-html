#ifndef YURBA_HTML_CSS_OFFSETS_H
#define YURBA_HTML_CSS_OFFSETS_H

#include "css_length.h"

namespace yurba::html
{
    struct css_offsets
    {
        css_length left;
        css_length top;
        css_length right;
        css_length bottom;

        std::string to_string() const
        {
            return "left: " + left.to_string() + ", top: " + top.to_string() + ", right: " + right.to_string() +
                   ", bottom: " + bottom.to_string();
        }
    };
} // namespace yurba::html

#endif // YURBA_HTML_CSS_OFFSETS_H
