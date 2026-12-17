#ifndef YURBA_HTML_FONT_FACE_H
#define YURBA_HTML_FONT_FACE_H

#include "types.h"
#include <string>
#include <vector>
#include <cstdint>

namespace yurba::html
{
    struct font_face_source
    {
        std::string url;          // URL, or the font name for local()
        std::string format;       // lowercase format hint (woff2, woff, truetype, ...), may be empty
        bool        local = false;
    };

    struct font_face
    {
        using vector = std::vector<font_face>;

        std::string                   family;
        std::vector<font_face_source> src;
        std::string                   baseurl;     // stylesheet URL; relative src URLs resolve against it
        int                           weight_min = 400;
        int                           weight_max = 400;
        font_style                    style      = font_style_normal;
        // also used for script FontFaces; 0 if permanent
        int                           sheet      = 0;
        // inclusive; empty means all
        std::vector<std::pair<uint32_t, uint32_t>> unicode_range;

        bool covers(uint32_t ch) const
        {
            if(unicode_range.empty()) return true;
            for(const auto& r : unicode_range)
            {
                if(ch >= r.first && ch <= r.second) return true;
            }
            return false;
        }
    };
} // namespace yurba::html

#endif // YURBA_HTML_FONT_FACE_H
