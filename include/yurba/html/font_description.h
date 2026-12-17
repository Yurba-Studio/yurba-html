#ifndef YURBA_HTML_FONT_DESCRIPTION_H
#define YURBA_HTML_FONT_DESCRIPTION_H

#include "css_length.h"
#include "web_color.h"
#include <string>
#include <limits>

namespace yurba::html
{
    // scripts that get their own fonts for generic families
    enum font_script
    {
        font_script_none,
        font_script_arabic,
        font_script_hebrew,
        font_script_japanese,
        font_script_simplified_chinese,
        font_script_traditional_chinese,
        font_script_korean,
    };
    int font_script_of_lang(const char* lang);

    struct font_description
    {
        std::string family;
        pixel_t     size;
        font_style  style = font_style_normal;
        int         weight;
        int         decoration_line =
            text_decoration_line_none;   // bitset of text_decoration_line flags
        css_length decoration_thickness; // px, or a predefined text_decoration_thickness value
        text_decoration_style decoration_style =
            text_decoration_style_solid;
        web_color   decoration_color = web_color::current_color;
        std::string emphasis_style;
        web_color   emphasis_color    = web_color::current_color;
        int         emphasis_position = text_emphasis_position_over;
        pixel_t     letter_spacing    = 0; // extra px after each character
        pixel_t     word_spacing      = 0; // extra px after each space
        // "TAG=value,...", empty for normal
        std::string variation_settings;
        // font_script
        int         script = 0;
        // stretch: 1 ultra-condensed .. 5 normal .. 9 ultra-expanded; features: "kern=0,smcp=1"
        int         stretch = 5;
        std::string features;
        // bit 1 allows synthetic bold, bit 2 synthetic italic
        int         synthesis = 3;
        // px from the alphabetic baseline; NaN means auto
        float       underline_offset = std::numeric_limits<float>::quiet_NaN();
        bool        underline_under  = false;

        // from raw field bytes: runs for every styled element
        std::string hash() const
        {
            std::string out;
            out.reserve(family.size() + emphasis_style.size() + variation_settings.size() + 64);
            auto raw = [&out](const auto& v) { out.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
            auto color = [&out](const web_color& c) {
                const char b[5] = {(char) c.red, (char) c.green, (char) c.blue, (char) c.alpha, (char) c.is_current_color};
                out.append(b, 5);
            };
            out += family;
            out += '\0';
            raw(size.value());
            raw(static_cast<int>(style));
            raw(weight);
            raw(script);
            raw(decoration_line);
            if(decoration_thickness.units() == css_units_calc)
            {
                out += decoration_thickness.to_string();
                out += '\0';
            } else
            {
                raw(decoration_thickness.is_predefined() ? decoration_thickness.predef() : 0);
                raw(decoration_thickness.is_predefined() ? 0.0f : decoration_thickness.val());
                raw(static_cast<int>(decoration_thickness.units()));
            }
            raw(static_cast<int>(decoration_style));
            color(decoration_color);
            out += emphasis_style;
            out += '\0';
            color(emphasis_color);
            raw(emphasis_position);
            raw(letter_spacing.value());
            raw(word_spacing.value());
            out += variation_settings;
            out += '\0';
            raw(stretch);
            out += features;
            out += '\0';
            raw(synthesis);
            raw(underline_offset);
            raw(underline_under);
            return out;
        }
    };
} // namespace yurba::html

#endif // YURBA_HTML_FONT_DESCRIPTION_H
