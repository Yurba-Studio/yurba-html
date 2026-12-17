#include "html.h"
#include "web_color.h"

#include <cmath>
#include "css_parser.h"
#include "os_types.h"
#include "document_container.h"

namespace yurba::html
{

    const web_color web_color::transparent   = web_color(0, 0, 0, 0);
    const web_color web_color::black         = web_color(0, 0, 0, 255);
    const web_color web_color::white         = web_color(255, 255, 255, 255);
    const web_color web_color::current_color = web_color(true);

    gradient gradient::transparent;

    struct def_color
    {
        const char* name;
        const char* rgb;
    };

    def_color g_def_colors[] = {
        {"transparent",          "rgba(0, 0, 0, 0)"},
        {"AliceBlue",            "#F0F8FF"         },
        {"AntiqueWhite",         "#FAEBD7"         },
        {"Aqua",                 "#00FFFF"         },
        {"Aquamarine",           "#7FFFD4"         },
        {"Azure",                "#F0FFFF"         },
        {"Beige",                "#F5F5DC"         },
        {"Bisque",               "#FFE4C4"         },
        {"Black",                "#000000"         },
        {"BlanchedAlmond",       "#FFEBCD"         },
        {"Blue",                 "#0000FF"         },
        {"BlueViolet",           "#8A2BE2"         },
        {"Brown",                "#A52A2A"         },
        {"BurlyWood",            "#DEB887"         },
        {"CadetBlue",            "#5F9EA0"         },
        {"Chartreuse",           "#7FFF00"         },
        {"Chocolate",            "#D2691E"         },
        {"Coral",                "#FF7F50"         },
        {"CornflowerBlue",       "#6495ED"         },
        {"Cornsilk",             "#FFF8DC"         },
        {"Crimson",              "#DC143C"         },
        {"Cyan",                 "#00FFFF"         },
        {"DarkBlue",             "#00008B"         },
        {"DarkCyan",             "#008B8B"         },
        {"DarkGoldenRod",        "#B8860B"         },
        {"DarkGray",             "#A9A9A9"         },
        {"DarkGrey",             "#A9A9A9"         },
        {"DarkGreen",            "#006400"         },
        {"DarkKhaki",            "#BDB76B"         },
        {"DarkMagenta",          "#8B008B"         },
        {"DarkOliveGreen",       "#556B2F"         },
        {"Darkorange",           "#FF8C00"         },
        {"DarkOrchid",           "#9932CC"         },
        {"DarkRed",              "#8B0000"         },
        {"DarkSalmon",           "#E9967A"         },
        {"DarkSeaGreen",         "#8FBC8F"         },
        {"DarkSlateBlue",        "#483D8B"         },
        {"DarkSlateGray",        "#2F4F4F"         },
        {"DarkSlateGrey",        "#2F4F4F"         },
        {"DarkTurquoise",        "#00CED1"         },
        {"DarkViolet",           "#9400D3"         },
        {"DeepPink",             "#FF1493"         },
        {"DeepSkyBlue",          "#00BFFF"         },
        {"DimGray",              "#696969"         },
        {"DimGrey",              "#696969"         },
        {"DodgerBlue",           "#1E90FF"         },
        {"FireBrick",            "#B22222"         },
        {"FloralWhite",          "#FFFAF0"         },
        {"ForestGreen",          "#228B22"         },
        {"Fuchsia",              "#FF00FF"         },
        {"Gainsboro",            "#DCDCDC"         },
        {"GhostWhite",           "#F8F8FF"         },
        {"Gold",                 "#FFD700"         },
        {"GoldenRod",            "#DAA520"         },
        {"Gray",                 "#808080"         },
        {"Grey",                 "#808080"         },
        {"Green",                "#008000"         },
        {"GreenYellow",          "#ADFF2F"         },
        {"HoneyDew",             "#F0FFF0"         },
        {"HotPink",              "#FF69B4"         },
        {"Ivory",                "#FFFFF0"         },
        {"Khaki",                "#F0E68C"         },
        {"Lavender",             "#E6E6FA"         },
        {"LavenderBlush",        "#FFF0F5"         },
        {"LawnGreen",            "#7CFC00"         },
        {"LemonChiffon",         "#FFFACD"         },
        {"LightBlue",            "#ADD8E6"         },
        {"LightCoral",           "#F08080"         },
        {"LightCyan",            "#E0FFFF"         },
        {"LightGoldenRodYellow", "#FAFAD2"         },
        {"LightGray",            "#D3D3D3"         },
        {"LightGrey",            "#D3D3D3"         },
        {"LightGreen",           "#90EE90"         },
        {"LightPink",            "#FFB6C1"         },
        {"LightSalmon",          "#FFA07A"         },
        {"LightSeaGreen",        "#20B2AA"         },
        {"LightSkyBlue",         "#87CEFA"         },
        {"LightSlateGray",       "#778899"         },
        {"LightSlateGrey",       "#778899"         },
        {"LightSteelBlue",       "#B0C4DE"         },
        {"LightYellow",          "#FFFFE0"         },
        {"Lime",                 "#00FF00"         },
        {"LimeGreen",            "#32CD32"         },
        {"Linen",                "#FAF0E6"         },
        {"Magenta",              "#FF00FF"         },
        {"Maroon",               "#800000"         },
        {"MediumAquaMarine",     "#66CDAA"         },
        {"MediumBlue",           "#0000CD"         },
        {"MediumOrchid",         "#BA55D3"         },
        {"MediumPurple",         "#9370D8"         },
        {"MediumSeaGreen",       "#3CB371"         },
        {"MediumSlateBlue",      "#7B68EE"         },
        {"MediumSpringGreen",    "#00FA9A"         },
        {"MediumTurquoise",      "#48D1CC"         },
        {"MediumVioletRed",      "#C71585"         },
        {"MidnightBlue",         "#191970"         },
        {"MintCream",            "#F5FFFA"         },
        {"MistyRose",            "#FFE4E1"         },
        {"Moccasin",             "#FFE4B5"         },
        {"NavajoWhite",          "#FFDEAD"         },
        {"Navy",                 "#000080"         },
        {"OldLace",              "#FDF5E6"         },
        {"Olive",                "#808000"         },
        {"OliveDrab",            "#6B8E23"         },
        {"Orange",               "#FFA500"         },
        {"OrangeRed",            "#FF4500"         },
        {"Orchid",               "#DA70D6"         },
        {"PaleGoldenRod",        "#EEE8AA"         },
        {"PaleGreen",            "#98FB98"         },
        {"PaleTurquoise",        "#AFEEEE"         },
        {"PaleVioletRed",        "#D87093"         },
        {"PapayaWhip",           "#FFEFD5"         },
        {"PeachPuff",            "#FFDAB9"         },
        {"Peru",                 "#CD853F"         },
        {"Pink",                 "#FFC0CB"         },
        {"Plum",                 "#DDA0DD"         },
        {"PowderBlue",           "#B0E0E6"         },
        {"Purple",               "#800080"         },
        {"Red",                  "#FF0000"         },
        {"RosyBrown",            "#BC8F8F"         },
        {"RoyalBlue",            "#4169E1"         },
        {"SaddleBrown",          "#8B4513"         },
        {"Salmon",               "#FA8072"         },
        {"SandyBrown",           "#F4A460"         },
        {"SeaGreen",             "#2E8B57"         },
        {"SeaShell",             "#FFF5EE"         },
        {"Sienna",               "#A0522D"         },
        {"Silver",               "#C0C0C0"         },
        {"SkyBlue",              "#87CEEB"         },
        {"SlateBlue",            "#6A5ACD"         },
        {"SlateGray",            "#708090"         },
        {"SlateGrey",            "#708090"         },
        {"Snow",                 "#FFFAFA"         },
        {"SpringGreen",          "#00FF7F"         },
        {"SteelBlue",            "#4682B4"         },
        {"Tan",                  "#D2B48C"         },
        {"Teal",                 "#008080"         },
        {"Thistle",              "#D8BFD8"         },
        {"Tomato",               "#FF6347"         },
        {"Turquoise",            "#40E0D0"         },
        {"Violet",               "#EE82EE"         },
        {"Wheat",                "#F5DEB3"         },
        {"White",                "#FFFFFF"         },
        {"WhiteSmoke",           "#F5F5F5"         },
        {"Yellow",               "#FFFF00"         },
        {"YellowGreen",          "#9ACD32"         },
    };

    bool parse_hash_color(const css_token& tok, web_color& color)
    {
        if(tok.type != HASH)
        {
            return false;
        }

        std::string s   = tok.str();
        int         len = static_cast<int>(s.size());
        if(!is_one_of(len, 3, 4, 6, 8))
        {
            return false;
        }
        for(auto ch : s)
        {
            if(!is_hex_digit(ch))
            {
                return false;
            }
        }

        std::string r, g, b, a = "ff";
        if(len == 3 || len == 4)
        {
            r = {s[0], s[0]};
            g = {s[1], s[1]};
            b = {s[2], s[2]};
            if(len == 4)
            {
                a = {s[3], s[3]};
            }
        } else // 6 or 8
        {
            r = {s[0], s[1]};
            g = {s[2], s[3]};
            b = {s[4], s[5]};
            if(len == 8)
            {
                a = {s[6], s[7]};
            }
        }
        auto read_two_hex_digits = [](auto str) { return byte(16 * digit_value(str[0]) + digit_value(str[1])); };

        color =
            web_color(read_two_hex_digits(r), read_two_hex_digits(g), read_two_hex_digits(b), read_two_hex_digits(a));
        return true;
    }

    // NaN maps to min, so byte casts never see it
    float clamp(float x, float min, float max)
    {
        if(!(x >= min))
        {
            return min;
        }
        if(x > max)
        {
            return max;
        }
        return x;
    }

    bool parse_modern_syntax(const css_token_vector& tokens, bool is_hsl, css_length& x, css_length& y, css_length& z,
                             css_length& a)
    {
        auto           n        = tokens.size();
        constexpr auto none_val = split_css_values<1>("none");
        if(n != 3 && n != 5)
        {
            return false;
        }
        if(is_hsl)
        {
            if(!x.from_token(tokens[0], f_number, none_val))
            {
                float hue;
                if(!parse_angle(tokens[0], hue))
                {
                    return false;
                }
                x.set_value(hue, css_units_none);
            }
        } else if(!x.from_token(tokens[0], f_number | f_percentage, none_val))
        {
            return false;
        }
        if(!y.from_token(tokens[1], f_number | f_percentage, none_val))
        {
            return false;
        }
        if(!z.from_token(tokens[2], f_number | f_percentage, none_val))
        {
            return false;
        }
        if(n == 5)
        {
            if(tokens[3].ch != '/')
            {
                return false;
            }
            if(!a.from_token(tokens[4], f_number | f_percentage, none_val))
            {
                return false;
            }
        }
        // missing components are zero
        for(auto t : {&x, &y, &z, &a})
        {
            if(t->is_predefined())
            {
                t->set_value(0, css_units_none);
            }
        }
        return true;
    }

    // out-of-range values are clamped, not invalid
    byte calc_percent_and_clamp(const css_length& val, float max = 255)
    {
        float x = val.val();
        if(val.units() == css_units_percentage)
        {
            x = (x / 100) * max;
        }
        x = clamp(x, 0, max);
        return static_cast<byte>(std::round(pixel_t(max) == 1_px ? x * 255 : x));
    }

    bool parse_rgb_func(const css_token& tok, web_color& color)
    {
        if(tok.type != CV_FUNCTION || !is_one_of(lowcase(tok.name()), "rgb", "rgba"))
        {
            return false;
        }

        auto list = parse_comma_separated_list(tok.value);
        int  n    = static_cast<int>(list.size());
        if(!is_one_of(n, 1, 3, 4))
        {
            return false;
        }

        css_length r, g, b, a(1, css_units_none);
        if(n != 1)
        {
            for(const auto& item : list)
            {
                if(item.size() != 1)
                {
                    return false;
                }
            }
            auto type = list[0][0].type;
            if(!is_one_of(type, PERCENTAGE, NUMBER))
            {
                return false;
            }
            int options = type == PERCENTAGE ? f_percentage : f_number;
            if(!r.from_token(list[0][0], options))
            {
                return false;
            }
            if(!g.from_token(list[1][0], options))
            {
                return false;
            }
            if(!b.from_token(list[2][0], options))
            {
                return false;
            }
            if(n == 4 && !a.from_token(list[3][0], f_number | f_percentage))
            {
                return false;
            }
        }
        else if(!parse_modern_syntax(tok.value, false, r, g, b, a))
        {
            return false;
        }

        color = web_color(calc_percent_and_clamp(r), calc_percent_and_clamp(g), calc_percent_and_clamp(b),
                          calc_percent_and_clamp(a, 1));
        return true;
    }

    void hsl_to_rgb(float hue, float sat, float light, float& r, float& g, float& b)
    {
        hue = static_cast<float>(std::fmod(hue, 360.f));

        if(hue < 0)
        {
            hue += 360;
        }

        sat   /= 100;
        light /= 100;

        auto f = [=](float n) {
            auto  k = static_cast<float>(std::fmod(n + hue / 30, 12.f));
            float a = sat * std::min(light, 1 - light);
            return light - a * std::max(-1.f, std::min({k - 3, 9 - k, 1.f}));
        };

        r = f(0);
        g = f(8);
        b = f(4);
    }

    bool parse_hsl_func(const css_token& tok, web_color& color)
    {
        if(tok.type != CV_FUNCTION || !is_one_of(lowcase(tok.name()), "hsl", "hsla"))
        {
            return false;
        }

        auto list = parse_comma_separated_list(tok.value);
        int  n    = static_cast<int>(list.size());
        if(!is_one_of(n, 1, 3, 4))
        {
            return false;
        }

        css_length h, s, l, a(1, css_units_none);
        if(n != 1)
        {
            for(const auto& item : list)
            {
                if(item.size() != 1)
                {
                    return false;
                }
            }
            const auto& tok0 = list[0][0];
            float       hue;
            if(tok0.type == NUMBER)
            {
                hue = tok0.n.number;
            } else if(!parse_angle(tok0, hue))
            {
                return false;
            }
            h.set_value(hue, css_units_none);

            if(!s.from_token(list[1][0], f_percentage))
            {
                return false;
            }
            if(!l.from_token(list[2][0], f_percentage))
            {
                return false;
            }
            if(n == 4 && !a.from_token(list[3][0], f_number | f_percentage))
            {
                return false;
            }
        }
        else if(!parse_modern_syntax(tok.value, true, h, s, l, a))
        {
            return false;
        }

        float hue = h.val();
        float sat = s.val();
        float lit = l.val();
        // negative saturation clamps to 0 before conversion
        if(sat < 0)
        {
            sat = 0;
        }

        // nothing else is clamped, so rgb may fall outside [0,1]
        float r, g, b;
        hsl_to_rgb(hue, sat, lit, r, g, b);

        r = clamp(r, 0, 1);
        g = clamp(g, 0, 1);
        b = clamp(b, 0, 1);

        color = web_color(static_cast<byte>(std::round(r * 255)), static_cast<byte>(std::round(g * 255)),
                          static_cast<byte>(std::round(b * 255)), calc_percent_and_clamp(a, 1));
        return true;
    }

    bool parse_func_color(const css_token& tok, web_color& color)
    {
        return parse_rgb_func(tok, color) || parse_hsl_func(tok, color);
    }

    std::string resolve_name(const std::string& name, document_container* container)
    {
        for(auto clr : g_def_colors)
        {
            if(equal_i(name, clr.name))
            {
                return clr.rgb;
            }
        }
        // light and dark values; the element's color-scheme picks one, as with light-dark()
        static const struct
        {
            const char* name;
            const char* light;
            const char* dark;
        } system[] = {
            {"AccentColor", "rgb(0,117,255)", nullptr},
            {"AccentColorText", "rgb(255,255,255)", nullptr},
            {"ActiveText", "rgb(0,102,204)", "rgb(255,0,0)"},
            {"ButtonBorder", "rgb(0,0,0)", "rgb(255,255,255)"},
            {"ButtonFace", "rgb(240,240,240)", "rgb(107,107,107)"},
            {"ButtonText", "rgb(0,0,0)", "rgb(255,255,255)"},
            {"Canvas", "rgb(255,255,255)", "rgb(18,18,18)"},
            {"CanvasText", "rgb(0,0,0)", "rgb(255,255,255)"},
            {"Field", "rgb(255,255,255)", "rgb(59,59,59)"},
            {"FieldText", "rgb(0,0,0)", "rgb(255,255,255)"},
            {"GrayText", "rgb(109,109,109)", "rgb(128,128,128)"},
            {"Highlight", "rgb(0,120,212)", "rgb(25,103,210)"},
            {"HighlightText", "rgb(255,255,255)", nullptr},
            {"LinkText", "rgb(0,102,204)", "rgb(158,158,255)"},
            {"Mark", "rgb(255,255,0)", nullptr},
            {"MarkText", "rgb(0,0,0)", nullptr},
            {"SelectedItem", "rgb(25,103,210)", "rgb(153,200,255)"},
            {"SelectedItemText", "rgb(255,255,255)", "rgb(59,59,59)"},
            {"VisitedText", "rgb(0,102,204)", "rgb(208,173,240)"},
            {"-webkit-link", "rgb(0,0,238)", "rgb(158,158,255)"},
            {"-webkit-activelink", "rgb(255,0,0)", "rgb(255,158,158)"},
        };
        static const struct
        {
            const char* name;
            const char* same;
        } deprecated[] = {
            {"ActiveBorder", "ButtonBorder"}, {"ActiveCaption", "Canvas"}, {"AppWorkspace", "Canvas"},
            {"Background", "Canvas"}, {"ButtonHighlight", "ButtonFace"}, {"ButtonShadow", "ButtonFace"},
            {"CaptionText", "CanvasText"}, {"InactiveBorder", "ButtonBorder"}, {"InactiveCaption", "Canvas"},
            {"InactiveCaptionText", "GrayText"}, {"InfoBackground", "Canvas"}, {"InfoText", "CanvasText"},
            {"Menu", "Canvas"}, {"MenuText", "CanvasText"}, {"Scrollbar", "Canvas"}, {"ThreeDDarkShadow", "ButtonBorder"},
            {"ThreeDFace", "ButtonFace"}, {"ThreeDHighlight", "ButtonBorder"}, {"ThreeDLightShadow", "ButtonBorder"},
            {"ThreeDShadow", "ButtonBorder"}, {"Window", "Canvas"}, {"WindowFrame", "ButtonBorder"},
            {"WindowText", "CanvasText"},
        };
        std::string key = name;
        for(const auto& d : deprecated)
        {
            if(equal_i(key, d.name))
            {
                key = d.same;
                break;
            }
        }
        for(const auto& c : system)
        {
            if(equal_i(key, c.name))
            {
                return c.dark ? std::string("light-dark(") + c.light + "," + c.dark + ")" : std::string(c.light);
            }
        }

        if(container)
        {
            return container->resolve_color(name);
        }

        return "";
    }

    bool parse_name_color(const css_token& tok, web_color& color, document_container* container)
    {
        if(tok.type != IDENT)
        {
            return false;
        }
        if(tok.ident() == "currentcolor")
        {
            color = web_color::current_color;
            return true;
        }
        std::string str    = resolve_name(tok.name(), container);
        auto        tokens = normalize(str, f_componentize | f_remove_whitespace);
        if(tokens.size() != 1)
        {
            return false;
        }
        return parse_color(tokens[0], color, container);
    }

    namespace
    {
        float srgb_to_linear(float c)
        {
            return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }

        float linear_to_srgb(float c)
        {
            return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f;
        }

        void linear_to_oklab(const float rgb[3], float lab[3])
        {
            float l = std::cbrt(0.4122214708f * rgb[0] + 0.5363325363f * rgb[1] + 0.0514459929f * rgb[2]);
            float m = std::cbrt(0.2119034982f * rgb[0] + 0.6806995451f * rgb[1] + 0.1073969566f * rgb[2]);
            float s = std::cbrt(0.0883024619f * rgb[0] + 0.2817188376f * rgb[1] + 0.6299787005f * rgb[2]);
            lab[0]  = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
            lab[1]  = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
            lab[2]  = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
        }

        void oklab_to_linear(const float lab[3], float rgb[3])
        {
            float l = lab[0] + 0.3963377774f * lab[1] + 0.2158037573f * lab[2];
            float m = lab[0] - 0.1055613458f * lab[1] - 0.0638541728f * lab[2];
            float s = lab[0] - 0.0894841775f * lab[1] - 1.2914855480f * lab[2];
            l       = l * l * l;
            m       = m * m * m;
            s       = s * s * s;
            rgb[0]  = +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
            rgb[1]  = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
            rgb[2]  = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
        }
    } // namespace

    // other color spaces are converted to sRGB and clipped to its gamut
    namespace
    {
        using mat3 = float[3][3];
        void mul(const mat3 m, const float in[3], float out[3])
        {
            for(int i = 0; i < 3; i++) out[i] = m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2];
        }
        const mat3 xyz65_to_lin_srgb = {{3.2409699419045226f, -1.537383177570094f, -0.4986107602930034f},
                                        {-0.9692436362808796f, 1.8759675015077202f, 0.04155505740717559f},
                                        {0.05563007969699366f, -0.20397695888897652f, 1.0569715142428786f}};
        const mat3 d50_to_d65 = {{0.955473421488075f, -0.02309845494876471f, 0.06325924320057072f},
                                 {-0.0283697093338637f, 1.0099953980813041f, 0.021041441191917323f},
                                 {0.012314014864481998f, -0.020507649298898964f, 1.330365926242124f}};
        const mat3 p3_to_xyz65 = {{0.4865709486482162f, 0.26566769316909306f, 0.1982172852343625f},
                                  {0.2289745640697488f, 0.6917385218365064f, 0.079286914093745f},
                                  {0.0f, 0.04511338185890264f, 1.043944368900976f}};
        const mat3 a98_to_xyz65 = {{0.5766690429101305f, 0.1855582379065463f, 0.1882286462349947f},
                                   {0.29734497525053605f, 0.6273635662554661f, 0.07529145849399788f},
                                   {0.02703136138641234f, 0.07068885253582723f, 0.9913375368376388f}};
        const mat3 rec2020_to_xyz65 = {{0.6369580483012914f, 0.14461690358620832f, 0.1688809751641721f},
                                       {0.2627002120112671f, 0.6779980715188708f, 0.05930171646986196f},
                                       {0.0f, 0.028072693049087428f, 1.060985057710791f}};
        const mat3 prophoto_to_xyz50 = {{0.7977666449006423f, 0.13518129740053308f, 0.0313477341283922f},
                                        {0.2880748288194013f, 0.711835234241873f, 0.00008993693872564f},
                                        {0.0f, 0.0f, 0.8251046025104602f}};

        void lab_to_xyz50(const float lab[3], float xyz[3])
        {
            const float k = 24389.0f / 27.0f, e = 216.0f / 24389.0f;
            const float white[3] = {0.3457f / 0.3585f, 1.0f, (1.0f - 0.3457f - 0.3585f) / 0.3585f};
            float f1 = (lab[0] + 16) / 116;
            float f0 = lab[1] / 500 + f1;
            float f2 = f1 - lab[2] / 200;
            float x  = f0 * f0 * f0 > e ? f0 * f0 * f0 : (116 * f0 - 16) / k;
            float y  = lab[0] > k * e ? std::pow((lab[0] + 16) / 116, 3.0f) : lab[0] / k;
            float z  = f2 * f2 * f2 > e ? f2 * f2 * f2 : (116 * f2 - 16) / k;
            xyz[0] = x * white[0];
            xyz[1] = y * white[1];
            xyz[2] = z * white[2];
        }

        web_color from_linear_srgb(const float lin[3], float alpha)
        {
            byte c[3];
            for(int i = 0; i < 3; i++)
            {
                float v = lin[i] < 0 ? -linear_to_srgb(-lin[i]) : linear_to_srgb(lin[i]);
                v       = std::max(0.0f, std::min(1.0f, v));
                c[i]    = static_cast<byte>(std::round(v * 255));
            }
            alpha = std::max(0.0f, std::min(1.0f, alpha));
            return web_color(c[0], c[1], c[2], static_cast<byte>(std::round(alpha * 255)));
        }

        // percent_ref is the value of 100%
        bool component(const css_token& t, float percent_ref, bool hue, float& out)
        {
            if(t.type == IDENT && lowcase(t.ident()) == "none")
            {
                out = 0;
                return true;
            }
            if(t.type == NUMBER)
            {
                out = t.n.number;
                return true;
            }
            if(!hue && t.type == PERCENTAGE)
            {
                out = t.n.number / 100.0f * percent_ref;
                return true;
            }
            if(hue && parse_angle(t, out)) return true;
            css_length len;
            if(len.from_token(t, hue ? f_number : (f_number | f_percentage)))
            {
                out = len.units() == css_units_percentage ? len.val() / 100.0f * percent_ref : len.val();
                return true;
            }
            return false;
        }

        bool components(const css_token_vector& in, const float refs[3], const bool hues[3], float out[3], float& alpha)
        {
            css_token_vector t;
            for(const auto& x : in)
            {
                if(x.type != WHITESPACE) t.push_back(x);
            }
            if(t.size() != 3 && t.size() != 5) return false;
            for(int i = 0; i < 3; i++)
            {
                if(!component(t[i], refs[i], hues[i], out[i])) return false;
            }
            alpha = 1;
            if(t.size() == 5)
            {
                if(t[3].ch != '/' || !component(t[4], 1.0f, false, alpha)) return false;
            }
            return true;
        }

        float gamma_a98(float v) { return std::pow(v, 563.0f / 256.0f); }
        float gamma_rec2020(float v)
        {
            const float al = 1.09929682680944f, be = 0.018053968510807f;
            return v < be * 4.5f ? v / 4.5f : std::pow((v + al - 1) / al, 1 / 0.45f);
        }
        float gamma_prophoto(float v) { return v <= 16.0f / 512.0f ? v / 16.0f : std::pow(v, 1.8f); }
        // preserves sign
        float decode(float v, float (*f)(float)) { return v < 0 ? -f(-v) : f(v); }
    } // namespace

    bool parse_lab_color(const css_token& tok, web_color& color)
    {
        if(tok.type != CV_FUNCTION) return false;
        std::string name = lowcase(tok.name());
        float       c[3], alpha = 1;
        if(name == "lab" || name == "lch" || name == "oklab" || name == "oklch")
        {
            bool        ok_space = name[0] == 'o';
            bool        polar    = name.back() == 'h';
            // values of 100% for L, a or C, b
            const float refs[3]  = {ok_space ? 1.0f : 100.0f, ok_space ? 0.4f : (polar ? 150.0f : 125.0f),
                                    ok_space ? 0.4f : 125.0f};
            const bool  hues[3]  = {false, false, polar};
            if(!components(tok.value, refs, hues, c, alpha)) return false;
            float lab[3] = {c[0], c[1], c[2]};
            if(polar)
            {
                float chroma = std::max(0.0f, c[1]);
                float h      = c[2] * 3.14159265358979f / 180.0f;
                lab[1]       = chroma * std::cos(h);
                lab[2]       = chroma * std::sin(h);
            }
            float lin[3];
            if(ok_space)
            {
                lab[0] = std::max(0.0f, std::min(1.0f, lab[0]));
                oklab_to_linear(lab, lin);
            } else
            {
                lab[0] = std::max(0.0f, std::min(100.0f, lab[0]));
                float xyz50[3], xyz65[3];
                lab_to_xyz50(lab, xyz50);
                mul(d50_to_d65, xyz50, xyz65);
                mul(xyz65_to_lin_srgb, xyz65, lin);
            }
            color = from_linear_srgb(lin, alpha);
            return true;
        }
        if(name == "hwb")
        {
            const float refs[3] = {1.0f, 100.0f, 100.0f};
            const bool  hues[3] = {true, false, false};
            if(!components(tok.value, refs, hues, c, alpha)) return false;
            float w = c[1] / 100.0f, bl = c[2] / 100.0f;
            float r, g, b;
            if(w + bl >= 1)
            {
                r = g = b = w / (w + bl);
            } else
            {
                hsl_to_rgb(c[0], 100, 50, r, g, b);
                r = r * (1 - w - bl) + w;
                g = g * (1 - w - bl) + w;
                b = b * (1 - w - bl) + w;
            }
            float lin[3] = {srgb_to_linear(r), srgb_to_linear(g), srgb_to_linear(b)};
            color        = from_linear_srgb(lin, alpha);
            return true;
        }
        if(name == "color")
        {
            css_token_vector t;
            for(const auto& x : tok.value)
            {
                if(x.type != WHITESPACE) t.push_back(x);
            }
            if(t.empty() || t[0].type != IDENT) return false;
            std::string space = lowcase(t[0].ident());
            t.erase(t.begin());
            const float refs[3] = {1.0f, 1.0f, 1.0f};
            const bool  hues[3] = {false, false, false};
            if(!components(t, refs, hues, c, alpha)) return false;
            float lin[3], xyz[3], a[3];
            if(space == "srgb")
            {
                for(int i = 0; i < 3; i++) lin[i] = decode(c[i], srgb_to_linear);
            } else if(space == "srgb-linear")
            {
                for(int i = 0; i < 3; i++) lin[i] = c[i];
            } else if(space == "display-p3")
            {
                for(int i = 0; i < 3; i++) a[i] = decode(c[i], srgb_to_linear);
                mul(p3_to_xyz65, a, xyz);
                mul(xyz65_to_lin_srgb, xyz, lin);
            } else if(space == "a98-rgb")
            {
                for(int i = 0; i < 3; i++) a[i] = decode(c[i], gamma_a98);
                mul(a98_to_xyz65, a, xyz);
                mul(xyz65_to_lin_srgb, xyz, lin);
            } else if(space == "rec2020")
            {
                for(int i = 0; i < 3; i++) a[i] = decode(c[i], gamma_rec2020);
                mul(rec2020_to_xyz65, a, xyz);
                mul(xyz65_to_lin_srgb, xyz, lin);
            } else if(space == "prophoto-rgb")
            {
                float x50[3];
                for(int i = 0; i < 3; i++) a[i] = decode(c[i], gamma_prophoto);
                mul(prophoto_to_xyz50, a, x50);
                mul(d50_to_d65, x50, xyz);
                mul(xyz65_to_lin_srgb, xyz, lin);
            } else if(space == "xyz" || space == "xyz-d65")
            {
                mul(xyz65_to_lin_srgb, c, lin);
            } else if(space == "xyz-d50")
            {
                mul(d50_to_d65, c, xyz);
                mul(xyz65_to_lin_srgb, xyz, lin);
            } else
            {
                return false;
            }
            color = from_linear_srgb(lin, alpha);
            return true;
        }
        return false;
    }

    // mixes only in srgb, srgb-linear or oklab; hue interpolation is ignored
    bool parse_color_mix(const css_token& tok, web_color& color, document_container* container)
    {
        if(tok.type != CV_FUNCTION || lowcase(tok.name()) != "color-mix")
        {
            return false;
        }
        auto list = parse_comma_separated_list(tok.value);
        if(list.size() != 3)
        {
            return false;
        }
        css_token_vector method;
        for(const auto& t : list[0])
        {
            if(t.type != WHITESPACE) method.push_back(t);
        }
        if(method.size() < 2 || method[0].ident() != "in")
        {
            return false;
        }
        std::string space = method[1].ident();
        enum
        {
            mix_srgb,
            mix_linear,
            mix_oklab
        } mode = mix_srgb;
        if(space == "srgb-linear" || space == "xyz" || space == "xyz-d65" || space == "xyz-d50")
        {
            mode = mix_linear;
        } else if(space == "oklab" || space == "oklch" || space == "lab" || space == "lch" || space == "hsl" ||
                  space == "hwb")
        {
            mode = mix_oklab;
        }

        web_color colors[2];
        float     percents[2] = {0, 0};
        bool      has_percent[2] = {false, false};
        for(int i = 0; i < 2; i++)
        {
            bool has_color = false;
            for(const auto& t : list[i + 1])
            {
                if(t.type == WHITESPACE) continue;
                css_length len;
                if(!has_color && parse_color(t, colors[i], container))
                {
                    has_color = true;
                } else if(!has_percent[i] && len.from_token(t, f_length_percentage) &&
                          (len.units() == css_units_percentage || len.units() == css_units_calc))
                {
                    percents[i]    = static_cast<float>(len.calc_percent(100_px).value());
                    has_percent[i] = true;
                } else
                {
                    return false;
                }
            }
            if(!has_color || colors[i].is_current_color) return false;
        }
        if(!has_percent[0] && !has_percent[1])
        {
            percents[0] = percents[1] = 50;
        } else if(!has_percent[0])
        {
            percents[0] = 100 - percents[1];
        } else if(!has_percent[1])
        {
            percents[1] = 100 - percents[0];
        }
        percents[0]       = std::max(0.0f, percents[0]);
        percents[1]       = std::max(0.0f, percents[1]);
        float sum         = percents[0] + percents[1];
        if(sum <= 0) return false;
        float alpha_scale = std::min(sum, 100.0f) / 100;
        float w[2]        = {percents[0] / sum, percents[1] / sum};

        // premultiplied alpha
        float comp[2][3];
        float alpha[2];
        for(int i = 0; i < 2; i++)
        {
            float rgb[3] = {colors[i].red / 255.0f, colors[i].green / 255.0f, colors[i].blue / 255.0f};
            alpha[i]     = colors[i].alpha / 255.0f;
            if(mode != mix_srgb)
            {
                for(auto& c : rgb) c = srgb_to_linear(c);
            }
            if(mode == mix_oklab)
            {
                linear_to_oklab(rgb, comp[i]);
            } else
            {
                std::copy(rgb, rgb + 3, comp[i]);
            }
        }
        float a = alpha[0] * w[0] + alpha[1] * w[1];
        float res[3] = {0, 0, 0};
        if(a > 0)
        {
            for(int k = 0; k < 3; k++)
            {
                res[k] = (comp[0][k] * alpha[0] * w[0] + comp[1][k] * alpha[1] * w[1]) / a;
            }
        }
        if(mode == mix_oklab)
        {
            float rgb[3];
            oklab_to_linear(res, rgb);
            std::copy(rgb, rgb + 3, res);
        }
        if(mode != mix_srgb)
        {
            for(auto& c : res) c = linear_to_srgb(std::max(0.0f, c));
        }
        auto to_byte = [](float v) { return static_cast<byte>(std::round(clamp(v, 0.0f, 1.0f) * 255)); };
        color = web_color(to_byte(res[0]), to_byte(res[1]), to_byte(res[2]), to_byte(a * alpha_scale));
        return true;
    }

    // both colors are kept; the used color-scheme picks one when styles are computed
    bool parse_light_dark(const css_token& tok, web_color& color, document_container* container)
    {
        if(tok.type != CV_FUNCTION || lowcase(tok.name()) != "light-dark")
        {
            return false;
        }
        auto list = parse_comma_separated_list(tok.value);
        if(list.size() != 2)
        {
            return false;
        }
        web_color colors[2];
        for(int i = 0; i < 2; i++)
        {
            css_token_vector value;
            for(const auto& t : list[i])
            {
                if(t.type != WHITESPACE) value.push_back(t);
            }
            if(value.size() != 1 || !parse_color(value[0], colors[i], container))
            {
                return false;
            }
        }
        if(colors[0].is_current_color || colors[1].is_current_color) return false;
        color            = colors[0].for_scheme(false);
        web_color dark   = colors[1].for_scheme(true);
        color.has_dark   = true;
        color.dark_red   = dark.red;
        color.dark_green = dark.green;
        color.dark_blue  = dark.blue;
        color.dark_alpha = dark.alpha;
        return true;
    }

    // relative colors: rgb(from <color> r g b / alpha) and the like
    namespace
    {
        void srgb_to_hsl(float r, float g, float b, float& h, float& s, float& l)
        {
            float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
            l = (mx + mn) / 2;
            h = 0;
            s = 0;
            if(d > 0)
            {
                s = (l == 0 || l == 1) ? 0 : (mx - l) / std::min(l, 1 - l);
                if(mx == r) h = (g - b) / d + (g < b ? 6 : 0);
                else if(mx == g) h = (b - r) / d + 2;
                else h = (r - g) / d + 4;
                h *= 60;
            }
        }

        void lin_srgb_to_lab(const float lin[3], float lab[3])
        {
            const mat3 to_xyz65 = {{0.41239079926595934f, 0.357584339383878f, 0.1804807884018343f},
                                   {0.21263900587151027f, 0.715168678767756f, 0.07219231536073371f},
                                   {0.01933081871559182f, 0.11919477979462598f, 0.9505321522496607f}};
            const mat3 d65_to_d50 = {{1.0479298208405488f, 0.022946793341019088f, -0.05019222954313557f},
                                     {0.029627815688159344f, 0.990434484573249f, -0.01707382502938514f},
                                     {-0.009243058152591178f, 0.015055144896577895f, 0.7518742899580008f}};
            float xyz65[3], xyz50[3];
            mul(to_xyz65, lin, xyz65);
            mul(d65_to_d50, xyz65, xyz50);
            const float k = 24389.0f / 27.0f, e = 216.0f / 24389.0f;
            const float white[3] = {0.3457f / 0.3585f, 1.0f, (1.0f - 0.3457f - 0.3585f) / 0.3585f};
            float f[3];
            for(int i = 0; i < 3; i++)
            {
                float t = xyz50[i] / white[i];
                f[i]    = t > e ? std::cbrt(t) : (k * t + 16) / 116;
            }
            lab[0] = 116 * f[1] - 16;
            lab[1] = 500 * (f[0] - f[1]);
            lab[2] = 200 * (f[1] - f[2]);
        }

        void to_polar(float a, float b, float& c, float& h)
        {
            c = std::sqrt(a * a + b * b);
            h = c < 1e-4f ? 0 : std::atan2(b, a) * 180.0f / 3.14159265358979f;
            if(h < 0) h += 360;
        }

        // inside calc() too
        void substitute_channels(css_token_vector& tokens, const std::vector<std::pair<std::string, float>>& channels)
        {
            for(auto& t : tokens)
            {
                if(t.type == IDENT)
                {
                    std::string name = lowcase(t.ident());
                    for(const auto& [ch, v] : channels)
                    {
                        if(name == ch)
                        {
                            t = css_token(NUMBER, v, css_number_number);
                            break;
                        }
                    }
                } else if(t.type == CV_FUNCTION || t.type == ROUND_BLOCK)
                {
                    substitute_channels(t.value.vec(), channels);
                }
            }
        }

        bool relative_component(css_token t, const std::vector<std::pair<std::string, float>>& channels, float percent_ref,
                                bool hue, float& out)
        {
            if(t.type == IDENT && lowcase(t.ident()) == "none")
            {
                out = 0;
                return true;
            }
            css_token_vector one{t};
            substitute_channels(one, channels);
            return component(one[0], percent_ref, hue, out);
        }
    } // namespace

    bool parse_relative_color(const css_token& tok, web_color& color, document_container* container)
    {
        if(tok.type != CV_FUNCTION) return false;
        std::string name = lowcase(tok.name());
        if(name == "rgba") name = "rgb";
        if(name == "hsla") name = "hsl";
        static const char* spaces[] = {"rgb", "hsl", "hwb", "lab", "lch", "oklab", "oklch", "color"};
        if(!std::ranges::any_of(spaces, [&](const char* s) { return name == s; })) return false;
        css_token_vector t;
        for(const auto& x : tok.value)
        {
            if(x.type != WHITESPACE) t.push_back(x);
        }
        if(t.size() < 2 || t[0].type != IDENT || lowcase(t[0].ident()) != "from") return false;
        web_color origin;
        if(!parse_color(t[1], origin, container) || origin.is_current_color) return false;
        size_t i = 2;
        std::string space;
        if(name == "color")
        {
            if(i >= t.size() || t[i].type != IDENT) return false;
            space = lowcase(t[i].ident());
            if(space != "srgb" && space != "srgb-linear") return false;
            i++;
        }
        if(t.size() != i + 3 && t.size() != i + 5) return false;
        if(t.size() == i + 5 && t[i + 3].ch != '/') return false;

        const float r = origin.red / 255.0f, g = origin.green / 255.0f, b = origin.blue / 255.0f;
        const float a = origin.alpha / 255.0f;
        float lin[3] = {srgb_to_linear(r), srgb_to_linear(g), srgb_to_linear(b)};
        std::vector<std::pair<std::string, float>> ch;
        float refs[3] = {1, 1, 1};
        bool  hues[3] = {false, false, false};
        if(name == "rgb")
        {
            ch   = {{"r", origin.red}, {"g", origin.green}, {"b", origin.blue}};
            refs[0] = refs[1] = refs[2] = 255;
        } else if(name == "hsl" || name == "hwb")
        {
            float h, s, l;
            srgb_to_hsl(r, g, b, h, s, l);
            if(name == "hsl") ch = {{"h", h}, {"s", s * 100}, {"l", l * 100}};
            else ch = {{"h", h}, {"w", std::min({r, g, b}) * 100}, {"b", (1 - std::max({r, g, b})) * 100}};
            refs[1] = refs[2] = 100;
            hues[0] = true;
        } else if(name == "lab" || name == "lch")
        {
            float lab[3];
            lin_srgb_to_lab(lin, lab);
            if(name == "lab")
            {
                ch   = {{"l", lab[0]}, {"a", lab[1]}, {"b", lab[2]}};
                refs[0] = 100;
                refs[1] = refs[2] = 125;
            } else
            {
                float c, h;
                to_polar(lab[1], lab[2], c, h);
                ch   = {{"l", lab[0]}, {"c", c}, {"h", h}};
                refs[0] = 100;
                refs[1] = 150;
                hues[2] = true;
            }
        } else if(name == "oklab" || name == "oklch")
        {
            float lab[3];
            linear_to_oklab(lin, lab);
            if(name == "oklab")
            {
                ch   = {{"l", lab[0]}, {"a", lab[1]}, {"b", lab[2]}};
                refs[0] = 1;
                refs[1] = refs[2] = 0.4f;
            } else
            {
                float c, h;
                to_polar(lab[1], lab[2], c, h);
                ch   = {{"l", lab[0]}, {"c", c}, {"h", h}};
                refs[0] = 1;
                refs[1] = 0.4f;
                hues[2] = true;
            }
        } else
        {
            bool linear = space == "srgb-linear";
            ch = {{"r", linear ? lin[0] : r}, {"g", linear ? lin[1] : g}, {"b", linear ? lin[2] : b}};
        }
        ch.push_back({"alpha", a});

        float v[3], alpha = a;
        for(int k = 0; k < 3; k++)
        {
            if(!relative_component(t[i + k], ch, refs[k], hues[k], v[k])) return false;
        }
        if(t.size() == i + 5 && !relative_component(t[i + 4], ch, 1.0f, false, alpha)) return false;

        // build the absolute function and let its parser convert
        css_token fn(CV_FUNCTION, name);
        auto num = [&](float x) { return css_token(NUMBER, x, css_number_number); };
        auto pct = [&](float x) { return css_token(PERCENTAGE, x, css_number_number); };
        // the parsers don't need whitespace between components
        if(name == "color") fn.value.push_back(css_token(IDENT, space));
        for(int k = 0; k < 3; k++)
        {
            // hsl() and hwb() want percentages here
            bool as_pct = (name == "hsl" || name == "hwb") && k > 0;
            fn.value.push_back(as_pct ? pct(v[k]) : num(v[k]));
        }
        fn.value.push_back(css_token((css_token_type) '/'));
        fn.value.push_back(num(std::max(0.0f, std::min(1.0f, alpha))));
        return parse_func_color(fn, color) || parse_lab_color(fn, color);
    }

    bool parse_color(const css_token& tok, web_color& color, document_container* container)
    {
        return parse_hash_color(tok, color) || parse_relative_color(tok, color, container) || parse_func_color(tok, color) || parse_name_color(tok, color, container) ||
               parse_color_mix(tok, color, container) || parse_light_dark(tok, color, container) ||
               parse_lab_color(tok, color);
    }

    web_color web_color::darken(double fraction) const
    {
        int v_red   = static_cast<int>(red);
        int v_blue  = static_cast<int>(blue);
        int v_green = static_cast<int>(green);
        v_red       = static_cast<int>(std::max(v_red - (v_red * fraction), 0.0));
        v_blue      = static_cast<int>(std::max(v_blue - (v_blue * fraction), 0.0));
        v_green     = static_cast<int>(std::max(v_green - (v_green * fraction), 0.0));
        return {static_cast<byte>(v_red), static_cast<byte>(v_green), static_cast<byte>(v_blue), alpha};
    }

    std::string web_color::to_string() const
    {
        char str[9];
        if(alpha)
        {
            t_snprintf(str, 9, "%02X%02X%02X%02X", red, green, blue, alpha);
        } else
        {
            t_snprintf(str, 9, "%02X%02X%02X", red, green, blue);
        }
        return str;
    }

} // namespace yurba::html
