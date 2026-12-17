#pragma once

#include <string>
#include <vector>
#include <cstdint>

// Helpers for TrueType/OpenType (sfnt) files from @font-face rules.
namespace yurba::html::sfnt
{
    constexpr uint32_t make_tag(const char (&s)[5])
    {
        return (uint32_t(uint8_t(s[0])) << 24) | (uint32_t(uint8_t(s[1])) << 16) | (uint32_t(uint8_t(s[2])) << 8) |
               uint32_t(uint8_t(s[3]));
    }

    struct axis
    {
        uint32_t tag;
        float    min_value;
        float    default_value;
        float    max_value;
    };

    // so GDI can't confuse it with other fonts of the same name
    bool set_family_name(std::string& font, const std::wstring& family);

    // fvar axes; empty for a static font
    std::vector<axis> get_axes(const std::string& font);

    // em units; OS/2 typo metrics if USE_TYPO_METRICS is set, otherwise hhea
    struct vertical_metrics
    {
        float ascent   = 0;
        float descent  = 0;
        float line_gap = 0;
    };
    bool get_vertical_metrics(const std::string& font, vertical_metrics& metrics);

    // GDI only draws a variable font's default instance. fractions gets each glyph's exact advance minus the stored
    // whole-unit one.
    bool instantiate(std::string& font, const std::vector<std::pair<uint32_t, float>>& values,
                     std::vector<float>* fractions = nullptr);
} // namespace sfnt
