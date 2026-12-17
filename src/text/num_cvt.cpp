#include "num_cvt.h"
#include "utf8_strings.h"
#include <vector>

static std::vector<char>           latin_lower = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
                                                  'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z'};
static std::vector<char>           latin_upper = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
                                                  'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z'};
static std::vector<std::u32string> greek_lower = {U"α", U"β", U"γ", U"δ", U"ε", U"ζ", U"η", U"θ",
                                                  U"ι", U"κ", U"λ", U"μ", U"ν", U"ξ", U"ο", U"π",
                                                  U"ρ", U"σ", U"τ", U"υ", U"φ", U"χ", U"ψ", U"ω"};

static std::string to_mapped_alpha(int num, const std::vector<char>& map)
{
    int         dividend = num;
    std::string out;
    int         modulo;

    while(dividend > 0)
    {
        modulo = (dividend - 1) % map.size();
        out.insert(out.begin(), map[modulo]);
        dividend = static_cast<int>((dividend - modulo) / map.size());
    }

    return out;
}

static std::string to_mapped_alpha(int num, const std::vector<std::u32string>& map)
{
    int         dividend = num;
    std::string out;
    int         modulo;

    while(dividend > 0)
    {
        modulo = (dividend - 1) % map.size();
        out.insert(0, yurbahtml_from_utf32(map[modulo]));
        dividend = static_cast<int>((dividend - modulo) / map.size());
    }

    return out;
}

std::string yurba::html::num_cvt::to_latin_lower(int val)
{
    return to_mapped_alpha(val, latin_lower);
}

std::string yurba::html::num_cvt::to_latin_upper(int val)
{
    return to_mapped_alpha(val, latin_upper);
}

std::string yurba::html::num_cvt::to_greek_lower(int val)
{
    return to_mapped_alpha(val, greek_lower);
}

std::string yurba::html::num_cvt::to_roman_lower(int value)
{
    static const struct
    {
        int         value;
        const char* numeral;
    } romandata[] = {
        {1000, "m" },
        {900,  "cm"},
        {500,  "d" },
        {400,  "cd"},
        {100,  "c" },
        {90,   "xc"},
        {50,   "l" },
        {40,   "xl"},
        {10,   "x" },
        {9,    "ix"},
        {5,    "v" },
        {4,    "iv"},
        {1,    "i" },
    };

    std::string result;
    for(const auto& r : romandata)
    {
        while(value >= r.value)
        {
            result += r.numeral;
            value  -= r.value;
        }
    }
    return result;
}

std::string yurba::html::num_cvt::to_roman_upper(int value)
{
    std::string result = to_roman_lower(value);
    for(char& c : result) c = char(c - 'a' + 'A');
    return result;
}
