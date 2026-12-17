// style shorthands: list-style, borders, backgrounds and masks, fonts, text decoration, flex, alignment.
#include "gradient.h"
#include "html.h"
#include "css_transform.h"
#include "css_filter.h"
#include "css_clip_path.h"
#include "css_border_image.h"
#include "css_animation.h"
#include <cstring>
#include <chrono>
#include "style.h"
#include "css_parser.h"
#include <set>
#include "html_tag.h"
#include "document.h"
#include "document_container.h"
#include "url.h"
#include "internal.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{

    // TODO: list-style-image is kept as a url string, not an image like background-image.
    bool style::parse_list_style_image(const css_token& tok, std::string& url)
    {
        if(tok.ident() == "none")
        {
            url = "";
            return true;
        }

        return parse_url(tok, url);
    }

    void style::parse_list_style(const css_token_vector& tokens, const std::string& baseurl, bool important)
    {
        int         type     = list_style_type_disc;
        int         position = list_style_position_outside;
        std::string image    = "";

        bool type_found     = false;
        bool position_found = false;
        bool image_found    = false;
        std::optional<std::string> marker; // list-style-type: <string>
        css_token_vector           counter_style;
        int  none_count     = 0;

        for(const auto& token : tokens)
        {
            // none goes to whichever of image and type isn't otherwise set
            if(token.ident() == "none")
            {
                none_count++;
                continue;
            }
            if(!type_found && parse_keyword(token, type, list_style_type_strings))
            {
                type_found = true;
            } else if(!position_found && parse_keyword(token, position, list_style_position_strings))
            {
                position_found = true;
            } else if(!image_found && parse_list_style_image(token, image))
            {
                image_found = true;
            } else if(!type_found && is_counter_style(token))
            {
                counter_style = {token};
                type_found    = true;
            } else if(!type_found && token.type == STRING)
            {
                marker     = token.str();
                type_found = true;
            } else
            {
                return; // syntax error
            }
        }

        switch(none_count)
        {
        case 0:
            break;
        case 1:
            if(type_found && image_found)
            {
                return;
            }
            if(!type_found)
            {
                type = list_style_type_none;
            }
            break;
        case 2:
            if(type_found || image_found)
            {
                return;
            }
            type = list_style_type_none;
            break;
        default:
            return; // syntax error
        }

        if(marker) add_parsed_property(_list_style_type_, property_value(*marker, important));
        else if(!counter_style.empty()) add_parsed_property(_list_style_type_, property_value(counter_style, important));
        else add_parsed_property(_list_style_type_, property_value(type, important));
        add_parsed_property(_list_style_position_, property_value(position, important));
        add_parsed_property(_list_style_image_, property_value(image, important));
        add_parsed_property(_list_style_image_baseurl_, property_value(baseurl, important));
    }

    void style::parse_border_radius(const css_token_vector& tokens, bool important)
    {
        int i;
        for(i = 0; i < static_cast<int>(tokens.size()) && tokens[i].ch != '/'; i++)
        {
        }

        if(i == static_cast<int>(tokens.size()))
        {
            css_length len[4];
            if(int n = parse_1234_lengths(tokens, len, f_length_percentage | f_positive))
            {
                add_four_properties(_border_top_left_radius_x_, len, n, important);
                add_four_properties(_border_top_left_radius_y_, len, n, important);
            }
        } else
        {
            auto radius_x = slice(tokens, 0, i);
            auto radius_y = slice(tokens, i + 1);

            css_length rx[4], ry[4];
            int        n = parse_1234_lengths(radius_x, rx, f_length_percentage | f_positive);
            int        m = parse_1234_lengths(radius_y, ry, f_length_percentage | f_positive);

            if(n && m)
            {
                add_four_properties(_border_top_left_radius_x_, rx, n, important);
                add_four_properties(_border_top_left_radius_y_, ry, m, important);
            }
        }
    }

    bool parse_border_width(const css_token& token, css_length& w)
    {
        css_length width;
        if(!width.from_token(token, f_length | f_positive, border_width_strings))
        {
            return false;
        }

        if(width.is_predefined())
        {
            width.set_value(border_width_values[width.predef()], css_units_px);
        }

        w = width;
        return true;
    }

    bool parse_border_helper(const css_token_vector& tokens, document_container* container, css_length& width,
                             border_style& style, web_color& color)
    {
        css_length   _width = border_width_medium_value;
        border_style _style = border_style_none;
        web_color    _color = web_color::current_color;

        bool width_found = false;
        bool style_found = false;
        bool color_found = false;

        for(const auto& token : tokens)
        {
            if(!width_found && parse_border_width(token, _width))
            {
                width_found = true;
            } else if(!style_found && parse_keyword(token, _style, border_style_strings))
            {
                style_found = true;
            } else if(!color_found && parse_color(token, _color, container))
            {
                color_found = true;
            } else
            {
                return false;
            }
        }

        width = _width;
        style = _style;
        color = _color;
        return true;
    }

    void style::parse_outline(const css_token_vector& tokens, bool important, document_container* container)
    {
        css_length   width;
        border_style style;
        web_color    color;

        css_token_vector rest;
        bool             ring_style = false, ring_color = false;
        for(const auto& tok : tokens)
        {
            if(tok.ident() == "auto" && !ring_style) ring_style = true;
            else if(tok.ident() == "-webkit-focus-ring-color" && !ring_color) ring_color = true;
            else rest.push_back(tok);
        }
        if(!parse_border_helper(rest, container, width, style, color))
        {
            return;
        }
        if(ring_style && style != border_style_none) return; // two styles
        if(ring_color) color = web_color(16, 16, 16);
        if(ring_color && std::any_of(rest.begin(), rest.end(), [&](const css_token& t) {
               web_color c;
               return parse_color(t, c, container);
           }))
        {
            return; // two colors
        }
        add_parsed_property(_outline_width_, property_value(width, important));
        add_parsed_property(_outline_style_, property_value(ring_style ? outline_style_auto : (int) style, important));
        add_parsed_property(_outline_color_, property_value(color, important));
    }

    void style::parse_border(const css_token_vector& tokens, bool important, document_container* container)
    {
        css_length   width;
        border_style style;
        web_color    color;

        if(!parse_border_helper(tokens, container, width, style, color))
        {
            return;
        }

        for(auto name : {_border_left_width_, _border_right_width_, _border_top_width_, _border_bottom_width_})
        {
            add_parsed_property(name, property_value(width, important));
        }

        for(auto name : {_border_left_style_, _border_right_style_, _border_top_style_, _border_bottom_style_})
        {
            add_parsed_property(name, property_value(style, important));
        }

        for(auto name : {_border_left_color_, _border_right_color_, _border_top_color_, _border_bottom_color_})
        {
            add_parsed_property(name, property_value(color, important));
        }
        // border resets border-image as well
        for(auto name : {_border_image_source_, _border_image_slice_, _border_image_width_, _border_image_outset_, _border_image_repeat_})
        {
            add_parsed_property(name, property_value(initial(), important));
        }
    }

    void style::parse_border_side(string_id name, const css_token_vector& tokens, bool important,
                                  document_container* container)
    {
        css_length   width;
        border_style style;
        web_color    color;

        if(!parse_border_helper(tokens, container, width, style, color))
        {
            return;
        }

        add_parsed_property(_id(_s(name) + "-width"), property_value(width, important));
        add_parsed_property(_id(_s(name) + "-style"), property_value(style, important));
        add_parsed_property(_id(_s(name) + "-color"), property_value(color, important));
    }

    bool parse_length(const css_token& tok, css_length& length, int options, css_values keywords)
    {
        return length.from_token(tok, options, keywords);
    }

    // one length is used for both
    bool parse_two_lengths(const css_token_vector& tokens, css_length len[2], int options)
    {
        auto n = tokens.size();
        if(n != 1 && n != 2)
        {
            return false;
        }

        css_length a, b;
        if(!a.from_token(tokens[0], options))
        {
            return false;
        }
        if(n == 1)
        {
            b = a;
        }

        if(n == 2 && !b.from_token(tokens[1], options))
        {
            return false;
        }

        len[0] = a;
        len[1] = b;
        return true;
    }

    int parse_1234_lengths(const css_token_vector& tokens, css_length len[4], int options, css_values keywords)
    {
        return parse_1234_values(tokens, len, parse_length, options, keywords);
    }

    int parse_mask_composite(const std::string& ident)
    {
        std::string v = lowcase(ident);
        if(auto op = css_values(mask_composite_strings).value_index(v)) return *op;
        auto legacy = css_values(mask_composite_legacy_strings).value_index(v);
        if(!legacy) return -1;
        const int op = v == "source-out" ? mask_composite_subtract
                       : v == "source-in" ? mask_composite_intersect
                       : v == "xor"       ? mask_composite_exclude
                                          : mask_composite_add;
        return op | (*legacy + 1) << 4;
    }

    void style::parse_background(const css_token_vector& tokens, const std::string& baseurl, bool important,
                                 document_container* container, bool mask)
    {
        auto       layers = parse_comma_separated_list(tokens);
        int_vector composites, modes;
        if(mask)
        {
            // the engine masks by alpha whatever the <masking-mode>
            for(auto& layer : layers)
            {
                std::optional<int> op, mode;
                for(const auto& tok : layer)
                {
                    const std::string word = tok.ident();
                    if(auto m = css_values(mask_mode_strings).value_index(word))
                    {
                        if(mode) return;
                        mode = *m;
                    } else if(auto c = css_values(mask_composite_strings).value_index(word))
                    {
                        if(op) return;
                        op = *c;
                    }
                }
                composites.push_back(op.value_or(mask_composite_add));
                modes.push_back(mode.value_or(0));
                std::erase_if(layer, [](const css_token& tok) {
                    return css_values(mask_mode_strings).has(tok.ident()) || css_values(mask_composite_strings).has(tok.ident());
                });
            }
        }
        if(layers.empty())
        {
            return;
        }

        web_color          color;
        std::vector<image> images;
        length_vector      x_positions, y_positions;
        size_vector        sizes;
        int_vector         repeats, attachments, origins, clips;

        for(size_t i = 0; i < layers.size(); i++)
        {
            background bg;
            if(!parse_bg_layer(layers[i], container, bg, !mask && i == layers.size() - 1, mask))
            {
                return;
            }

            color = bg.m_color;
            images.push_back(bg.m_image[0]);
            x_positions.push_back(bg.m_position_x[0]);
            y_positions.push_back(bg.m_position_y[0]);
            sizes.push_back(bg.m_size[0]);
            repeats.push_back(bg.m_repeat[0]);
            attachments.push_back(bg.m_attachment[0]);
            origins.push_back(bg.m_origin[0]);
            clips.push_back(bg.m_clip[0]);
        }

        if(mask)
        {
            add_parsed_property(_mask_image_, property_value(images, important));
            add_parsed_property(_mask_image_baseurl_, property_value(baseurl, important));
            add_parsed_property(_mask_position_x_, property_value(x_positions, important));
            add_parsed_property(_mask_position_y_, property_value(y_positions, important));
            add_parsed_property(_mask_size_, property_value(sizes, important));
            add_parsed_property(_mask_repeat_, property_value(repeats, important));
            add_parsed_property(_mask_origin_, property_value(origins, important));
            add_parsed_property(_mask_clip_, property_value(clips, important));
            add_parsed_property(_mask_composite_, property_value(composites, important));
            add_parsed_property(_mask_mode_, property_value(modes, important));
            return;
        }
        add_parsed_property(_background_color_, property_value(color, important));
        add_parsed_property(_background_image_, property_value(images, important));
        add_parsed_property(_background_image_baseurl_, property_value(baseurl, important));
        add_parsed_property(_background_position_x_, property_value(x_positions, important));
        add_parsed_property(_background_position_y_, property_value(y_positions, important));
        add_parsed_property(_background_size_, property_value(sizes, important));
        add_parsed_property(_background_repeat_, property_value(repeats, important));
        add_parsed_property(_background_attachment_, property_value(attachments, important));
        add_parsed_property(_background_origin_, property_value(origins, important));
        add_parsed_property(_background_clip_, property_value(clips, important));
    }

    bool style::parse_bg_layer(const css_token_vector& tokens, document_container* container, background& bg,
                               bool final_layer, bool mask)
    {
        const css_values boxes = mask ? css_values(mask_box_strings) : css_values(background_box_strings);
        bg.m_color      = web_color::transparent;
        bg.m_image      = {image()};
        bg.m_position_x = {css_length(0, css_units_percentage)};
        bg.m_position_y = {css_length(0, css_units_percentage)};
        bg.m_size       = {
            css_size(css_length::predef_value(background_size_auto), css_length::predef_value(background_size_auto))};
        bg.m_repeat     = {background_repeat_repeat};
        bg.m_attachment = {background_attachment_scroll};
        bg.m_origin     = {mask ? background_box_border : background_box_padding};
        bg.m_clip       = {background_box_border};

        bool color_found      = false;
        bool image_found      = false;
        bool position_found   = false;
        bool repeat_found     = false;
        bool attachment_found = false;
        bool origin_found     = false;
        bool clip_found       = false;

        for(int i = 0; i < static_cast<int>(tokens.size()); i++)
        {
            if(!color_found && final_layer && parse_color(tokens[i], bg.m_color, container))
            {
                color_found = true;
            } else if(!image_found && parse_bg_image(tokens[i], bg.m_image[0], container))
            {
                image_found = true;
            } else if(!position_found &&
                      parse_bg_position_size(tokens, i, bg.m_position_x[0], bg.m_position_y[0], bg.m_size[0]))
            {
                position_found = true, i--;
            }
            else if(!repeat_found && parse_repeat_style(tokens, i, bg.m_repeat[0]))
            {
                repeat_found = true, i--;
            } else if(!attachment_found && parse_keyword(tokens[i], bg.m_attachment[0], background_attachment_strings))
            {
                attachment_found = true;
            }
            // one <visual-box> sets both origin and clip; with two, the second is the clip. text and no-clip are only
            // clips.
            else if(!clip_found && tokens[i].ident() == (mask ? "no-clip" : "text"))
            {
                clip_found = true, bg.m_clip[0] = mask ? (int) mask_box_no_clip : (int) background_box_text;
            } else if(!origin_found && tokens[i].ident() != "text" && parse_keyword(tokens[i], bg.m_origin[0], boxes))
            {
                origin_found = true;
                if(!clip_found) bg.m_clip[0] = bg.m_origin[0];
            } else if(!clip_found && tokens[i].ident() != "text" && parse_keyword(tokens[i], bg.m_clip[0], boxes))
            {
                clip_found = true;
            } else
            {
                return false;
            }
        }
        return true;
    }

    bool parse_bg_position_size(const css_token_vector& tokens, int& index, css_length& x, css_length& y,
                                css_size& size)
    {
        if(!parse_bg_position(tokens, index, x, y, true))
        {
            return false;
        }

        if(at(tokens, index).ch != '/')
        {
            return true;
        }

        if(!parse_bg_size(tokens, ++index, size))
        {
            index--; // back to the '/'
            return false;
        }

        return true;
    }

    bool parse_bg_size(const css_token_vector& tokens, int& index, css_size& size)
    {
        css_length a, b;

        if(!a.from_token(at(tokens, index), f_length_percentage | f_positive, background_size_strings))
        {
            return false;
        }

        if(a.is_predefined() && a.predef() != background_size_auto)
        {
            size.width = size.height = a;
            index++;
            return true;
        }

        constexpr auto auto_val = split_css_values<1>("auto");
        if(b.from_token(at(tokens, index + 1), f_length_percentage | f_positive, auto_val))
        {
            index += 2;
        } else
        {
            b.predef(background_size_auto);
            index++;
        }

        size.width  = a;
        size.height = b;
        return true;
    }

    bool is_one_of_predef(const css_length& x, int idx1, int idx2)
    {
        return x.is_predefined() && is_one_of(x.predef(), idx1, idx2);
    }

    static bool length_from_far_edge(const css_token& offset, css_length& out)
    {
        // A zero needs no calc(): "right 0" has no unit, and calc(100% - (0)) mixes a percentage with a number, which
        // is invalid and dropped the whole declaration.
        css_length plain;
        if(plain.from_token(offset, f_length_percentage) && !plain.is_predefined() && !plain.calc() && plain.val() == 0)
        {
            out.set_value(100, css_units_percentage);
            return true;
        }
        css_token_vector t = normalize("calc(100% - (" + offset.get_repr(true) + "))", f_componentize | f_remove_whitespace);
        return t.size() == 1 && out.from_token(t[0], f_length_percentage);
    }

    // 3- and 4-value <position>, like right 8px center
    static bool parse_edge_position(const css_token_vector& tokens, int& index, css_length& x, css_length& y)
    {
        struct group
        {
            std::string      kw;
            const css_token* off = nullptr;
        } g[2];
        int i = index, count = 0;
        for(auto& gr : g)
        {
            std::string kw = at(tokens, i).ident();
            if(!is_one_of(kw, "left", "right", "top", "bottom", "center")) return false;
            gr.kw = kw;
            i++;
            count++;
            css_length probe;
            if(kw != "center" && at(tokens, i).type != IDENT && probe.from_token(at(tokens, i), f_length_percentage))
            {
                gr.off = &tokens[i];
                i++;
                count++;
            }
        }
        if(count < 3) return false;
        auto horizontal = [](const std::string& k) { return k == "left" || k == "right"; };
        auto vertical   = [](const std::string& k) { return k == "top" || k == "bottom"; };
        int  h          = horizontal(g[0].kw) || vertical(g[1].kw) ? 0 : horizontal(g[1].kw) || vertical(g[0].kw) ? 1 : -1;
        if(h < 0) return false;
        const group& gh = g[h];
        const group& gv = g[1 - h];
        if(!(horizontal(gh.kw) || gh.kw == "center") || !(vertical(gv.kw) || gv.kw == "center")) return false;
        auto resolve = [](const group& gr, bool far, css_length& out) {
            if(gr.kw == "center")
            {
                out.set_value(50, css_units_percentage);
                return true;
            }
            if(!gr.off)
            {
                out.set_value(far ? 100.0f : 0.0f, css_units_percentage);
                return true;
            }
            return far ? length_from_far_edge(*gr.off, out) : out.from_token(*gr.off, f_length_percentage);
        };
        css_length rx, ry;
        if(!resolve(gh, gh.kw == "right", rx) || !resolve(gv, gv.kw == "bottom", ry)) return false;
        x     = rx;
        y     = ry;
        index = i;
        return true;
    }

    bool parse_position_axis(const css_token_vector& tokens, bool x_axis, css_length& out)
    {
        const char* near_kw = x_axis ? "left" : "top";
        const char* far_kw  = x_axis ? "right" : "bottom";
        std::string kw      = at(tokens, 0).ident();
        if(kw == (x_axis ? "x-start" : "y-start")) kw = near_kw;
        if(kw == (x_axis ? "x-end" : "y-end")) kw = far_kw;
        if(tokens.size() == 1)
        {
            if(kw == "center") out.set_value(50, css_units_percentage);
            else if(kw == near_kw) out.set_value(0, css_units_percentage);
            else if(kw == far_kw) out.set_value(100, css_units_percentage);
            else return out.from_token(tokens[0], f_length_percentage);
            return true;
        }
        if(tokens.size() != 2 || tokens[1].type == IDENT) return false;
        if(kw == near_kw) return out.from_token(tokens[1], f_length_percentage);
        if(kw == far_kw) return length_from_far_edge(tokens[1], out);
        return false;
    }

    // bits in name order, ligature none is 256; east-asian variants are 1..6 in the low 3 bits. -1 if invalid
    int parse_font_variant_bits(string_id name, const css_token_vector& tokens)
    {
        if(tokens.empty()) return -1;
        if(tokens.size() == 1 && tokens[0].ident() == "normal") return 0;
        if(name == _font_variant_ligatures_ && tokens.size() == 1 && tokens[0].ident() == "none") return 256;
        int bits = 0;
        for(const auto& tok : tokens)
        {
            std::string k   = tok.ident();
            int         bit = 0, group = 0;
            if(name == _font_variant_ligatures_)
            {
                static const char* names[] = {"common-ligatures", "no-common-ligatures", "discretionary-ligatures",
                                              "no-discretionary-ligatures", "historical-ligatures", "no-historical-ligatures",
                                              "contextual", "no-contextual"};
                for(int i = 0; i < 8; i++)
                {
                    if(k == names[i])
                    {
                        bit   = 1 << i;
                        group = 3 << (i & ~1);
                    }
                }
            } else if(name == _font_variant_numeric_)
            {
                static const char* names[] = {"lining-nums", "oldstyle-nums", "proportional-nums", "tabular-nums",
                                              "diagonal-fractions", "stacked-fractions", "ordinal", "slashed-zero"};
                for(int i = 0; i < 8; i++)
                {
                    if(k == names[i])
                    {
                        bit   = 1 << i;
                        group = i < 6 ? 3 << (i & ~1) : bit;
                    }
                }
            } else
            {
                static const char* variants[] = {"jis78", "jis83", "jis90", "jis04", "simplified", "traditional"};
                for(int i = 0; i < 6; i++)
                {
                    if(k == variants[i])
                    {
                        bit   = i + 1;
                        group = 7;
                    }
                }
                if(k == "full-width" || k == "proportional-width")
                {
                    bit   = k == "full-width" ? 8 : 16;
                    group = 24;
                }
                if(k == "ruby") bit = group = 32;
            }
            if(!bit || (bits & group)) return -1;
            bits |= bit;
        }
        return bits;
    }

    // small-caps is also kept in font-variant, as the font shorthand does
    void style::parse_font_variant(const css_token_vector& tokens, bool important)
    {
        if(tokens.empty()) return;
        css_token_vector lig, num, east;
        int              caps = 0, position = 0, emoji = 0;
        bool             historical = false;
        const bool       none       = tokens.size() == 1 && tokens[0].ident() == "none";
        if(!(tokens.size() == 1 && (tokens[0].ident() == "normal" || none)))
        {
            for(const auto& tok : tokens)
            {
                std::string k = tok.ident();
                css_token_vector one{tok};
                if(k.empty()) return;
                if(parse_font_variant_bits(_font_variant_ligatures_, one) > 0) lig.push_back(tok);
                else if(parse_font_variant_bits(_font_variant_numeric_, one) > 0) num.push_back(tok);
                else if(parse_font_variant_bits(_font_variant_east_asian_, one) > 0) east.push_back(tok);
                else if(auto c = css_values(font_variant_caps_strings).value_index(k); c && *c > 0 && !caps) caps = *c;
                else if(auto p = css_values(font_variant_position_strings).value_index(k); p && *p > 0 && !position) position = *p;
                else if(auto e = css_values(font_variant_emoji_strings).value_index(k); e && *e > 0 && !emoji) emoji = *e;
                else if(k == "historical-forms" && !historical) historical = true;
                else return;
            }
        }
        int lig_bits  = none ? 256 : lig.empty() ? 0 : parse_font_variant_bits(_font_variant_ligatures_, lig);
        int num_bits  = num.empty() ? 0 : parse_font_variant_bits(_font_variant_numeric_, num);
        int east_bits = east.empty() ? 0 : parse_font_variant_bits(_font_variant_east_asian_, east);
        if(lig_bits < 0 || num_bits < 0 || east_bits < 0) return;
        add_parsed_property(_font_variant_, property_value(caps == 1 ? (int) font_variant_small_caps : (int) font_variant_normal, important));
        add_parsed_property(_font_variant_ligatures_, property_value(lig_bits, important));
        add_parsed_property(_font_variant_numeric_, property_value(num_bits, important));
        add_parsed_property(_font_variant_east_asian_, property_value(east_bits, important));
        add_parsed_property(_font_variant_caps_, property_value(caps, important));
        add_parsed_property(_font_variant_position_, property_value(position, important));
        add_parsed_property(_font_variant_emoji_, property_value(emoji, important));
        add_parsed_property(_font_variant_alternates_, property_value(std::string(historical ? "historical-forms" : "normal"), important));
    }

    bool parse_bg_position(const css_token_vector& tokens, int& index, css_length& x, css_length& y,
                           bool convert_keywords_to_percents)
    {
        enum
        {
            left   = background_position_left,
            right  = background_position_right,
            top    = background_position_top,
            bottom = background_position_bottom,
            center = background_position_center
        };

        if(parse_edge_position(tokens, index, x, y))
        {
            return true;
        }

        css_length a, b;

        if(!a.from_token(at(tokens, index), f_length_percentage, background_position_strings))
        {
            return false;
        }

        if(!b.from_token(at(tokens, index + 1), f_length_percentage, background_position_strings))
        {
            b.predef(center);

            if(is_one_of_predef(a, top, bottom))
            {
                std::swap(a, b);
            }

            index++;
        } else
        {
            // a pair of keywords can be reordered, a keyword with a length can't
            if((is_one_of_predef(a, top, bottom) && b.is_predefined()) ||
               (a.is_predefined() && is_one_of_predef(b, left, right)))
            {
                std::swap(a, b);
            }

            if(is_one_of_predef(a, top, bottom) || is_one_of_predef(b, left, right))
            {
                return false;
            }

            index += 2;
        }

        if(convert_keywords_to_percents)
        {
            if(a.is_predefined())
            {
                a.set_value(background_position_percentages[a.predef()], css_units_percentage);
            }
            if(b.is_predefined())
            {
                b.set_value(background_position_percentages[b.predef()], css_units_percentage);
            }
        }

        x = a;
        y = b;
        return true;
    }

    void style::parse_background_image(const css_token_vector& tokens, const std::string& baseurl, bool important,
                                       document_container* container, bool mask)
    {
        auto layers = parse_comma_separated_list(tokens);
        if(layers.empty())
        {
            return;
        }

        std::vector<image> images;

        for(const auto& layer : layers)
        {
            image image;
            if(layer.size() != 1)
            {
                return;
            }
            if(!parse_bg_image(layer[0], image, container))
            {
                return;
            }
            images.push_back(image);
        }

        add_parsed_property(mask ? _mask_image_ : _background_image_, property_value(images, important));
        add_parsed_property(mask ? _mask_image_baseurl_ : _background_image_baseurl_, property_value(baseurl, important));
    }

    bool parse_bg_image(const css_token& tok, image& bg_image, document_container* container)
    {
        if(tok.ident() == "none")
        {
            bg_image.type = image::type_none;
            return true;
        }

        std::string url;
        if(parse_url(tok, url))
        {
            bg_image.type = image::type_url;
            bg_image.url  = url;
            return true;
        }

        if(parse_gradient(tok, bg_image.m_gradient, container))
        {
            bg_image.type   = image::type_gradient;
            bg_image.source = std::make_shared<const std::string>(tok.get_repr(true));
            return true;
        }

        // image-set(): the same picture at several densities, of which the one for this screen is taken: the
        // least dense that is dense enough, or the densest there is. A candidate in a format the page names with
        // type() and this engine cannot decode is passed over.
        if(tok.type == CV_FUNCTION && is_one_of(lowcase(tok.name()), "image-set", "-webkit-image-set"))
        {
            float want = 1;
            if(container)
            {
                media_features screen;
                container->get_media_features(screen);
                if(screen.resolution > 0_px) want = static_cast<float>(screen.resolution) / 96;
            }
            image best;
            float best_density = 0;
            bool  found        = false;
            for(const auto& item : parse_comma_separated_list(tok.value))
            {
                if(item.empty()) return false;
                float density  = 1;
                bool  readable = true;
                for(size_t i = 1; i < item.size(); i++)
                {
                    const css_token& t = item[i];
                    if(t.type == DIMENSION)
                    {
                        const std::string unit = lowcase(t.unit());
                        if(unit == "x" || unit == "dppx") density = t.n.number;
                        else if(unit == "dpi") density = t.n.number / 96;
                        else if(unit == "dpcm") density = t.n.number * 2.54f / 96;
                        else return false;
                    } else if(t.type == CV_FUNCTION && lowcase(t.name()) == "type" && t.value.size() == 1 && t.value[0].type == STRING)
                    {
                        readable = is_one_of(lowcase(trim(t.value[0].str())), "image/png", "image/jpeg", "image/gif", "image/webp",
                                             "image/svg+xml", "image/bmp", "image/x-icon");
                    } else
                    {
                        return false;
                    }
                }
                image candidate;
                if(item[0].type == STRING)
                {
                    candidate.type = image::type_url;
                    candidate.url  = trim(item[0].str());
                } else if(is_one_of(lowcase(item[0].name()), "image-set", "-webkit-image-set") || !parse_bg_image(item[0], candidate, container) ||
                          candidate.type == image::type_none)
                {
                    return false;
                }
                if(!readable || density <= 0) continue;
                const bool better = !found || (best_density < want ? density > best_density : density >= want && density < best_density);
                if(better)
                {
                    best         = candidate;
                    best_density = density;
                    found        = true;
                }
            }
            if(!found) return false;
            bg_image        = best;
            bg_image.source = std::make_shared<const std::string>(tok.get_repr(true));
            return true;
        }

        return false;
    }

    bool parse_url(const css_token& tok, std::string& url)
    {
        if(tok.type == URL) // legacy syntax without quotes: url(x.com)
        {
            url = trim(tok.str());
            return true;
        }

        if(tok.type == CV_FUNCTION && is_one_of(lowcase(tok.name()), "url", "src") &&
           tok.value.size() == 1 && tok.value[0].type == STRING)
        {
            url = trim(tok.value[0].str());
            return true;
        }

        return false;
    }

    void style::parse_keyword_comma_list(string_id name, const css_token_vector& tokens, bool important)
    {
        auto layers = parse_comma_separated_list(tokens);
        if(layers.empty())
        {
            return;
        }

        int_vector vec;

        for(const auto& layer : layers)
        {
            int idx;
            if(layer.size() != 1)
            {
                return;
            }
            if(!parse_keyword(layer[0], idx, m_valid_values.at(name)))
            {
                return;
            }
            // only clips take these
            if((name == _background_origin_ && idx == background_box_text) ||
               (name == _mask_origin_ && is_one_of(idx, background_box_text, mask_box_no_clip)) ||
               (name == _mask_clip_ && idx == background_box_text && !s_webkit_mask))
            {
                return;
            }
            vec.push_back(idx);
        }

        add_parsed_property(name, property_value(vec, important));
    }

    void style::parse_background_position(const css_token_vector& tokens, bool important, bool mask)
    {
        auto layers = parse_comma_separated_list(tokens);
        if(layers.empty())
        {
            return;
        }

        length_vector x_positions, y_positions;

        for(const auto& layer : layers)
        {
            css_length x, y;
            int        index = 0;
            if(!parse_bg_position(layer, index, x, y, true) || index != static_cast<int>(layer.size()))
            {
                return;
            }

            x_positions.push_back(x);
            y_positions.push_back(y);
        }

        add_parsed_property(mask ? _mask_position_x_ : _background_position_x_, property_value(x_positions, important));
        add_parsed_property(mask ? _mask_position_y_ : _background_position_y_, property_value(y_positions, important));
    }

    void style::parse_background_size(const css_token_vector& tokens, bool important, bool mask)
    {
        auto layers = parse_comma_separated_list(tokens);
        if(layers.empty())
        {
            return;
        }

        size_vector sizes;

        for(const auto& layer : layers)
        {
            css_size size;
            int      index = 0;
            if(!parse_bg_size(layer, index, size) || index != static_cast<int>(layer.size()))
            {
                return;
            }

            sizes.push_back(size);
        }

        add_parsed_property(mask ? _mask_size_ : _background_size_, property_value(sizes, important));
    }

    bool parse_font_weight(const css_token& tok, css_length& weight)
    {
        if(auto idx = css_values(font_weight_strings).value_index(tok.ident()); idx.has_value())
        {
            weight.predef(idx.value());
            return true;
        }

        if(tok.type == NUMBER && tok.n.number >= 1 && tok.n.number <= 1000)
        {
            weight.set_value(static_cast<float>(tok.n.number), css_units_none);
            return true;
        }

        return false;
    }

    // oblique is italic, as DirectWrite matches oblique faces; at 0deg it is normal. Returns the tokens taken, 0 if not valid
    static int parse_oblique(const css_token_vector& tokens, int at, int& style)
    {
        if(at >= static_cast<int>(tokens.size()) || tokens[at].ident() != "oblique") return 0;
        if(at + 1 < static_cast<int>(tokens.size()) && tokens[at + 1].type == DIMENSION && lowcase(tokens[at + 1].unit()) == "deg")
        {
            const float angle = tokens[at + 1].n.number;
            if(std::abs(angle) > 90) return 0;
            style = angle == 0 ? font_style_normal : font_style_italic;
            return 2;
        }
        style = font_style_italic;
        return 1;
    }

    // can't eat a <font-size>: a weight number is >= 1, and font's size takes only 0
    bool parse_font_style_variant_weight(const css_token_vector& tokens, int& index, int& style, int& variant,
                                         css_length& weight, float& width)
    {
        bool style_found   = false;
        bool variant_found = false;
        bool weight_found  = false;
        bool width_found   = false;
        bool res           = false;

        int i     = index;
        int count = 0;
        while(i < static_cast<int>(tokens.size()) && count++ < 4)
        {
            const auto& tok = tokens[i++];
            if(tok.ident() == "normal")
            {
                index++;
                res = true;
            } else if(const int len = style_found ? 0 : parse_oblique(tokens, i - 1, style))
            {
                style_found  = true;
                index       += len;
                i           += len - 1;
                res          = true;
            } else if(auto w = font_width_keyword(tok.ident()); w && !width_found)
            {
                width       = *w;
                width_found = true;
                index++;
                res = true;
            } else if(!style_found && parse_keyword(tok, style, font_style_strings))
            {
                style_found = true;
                index++;
                res = true;
            } else if(!variant_found && parse_keyword(tok, variant, font_variant_strings))
            {
                variant_found = true;
                index++;
                res = true;
            } else if(!weight_found && parse_font_weight(tok, weight))
            {
                weight_found = true;
                index++;
                res = true;
            } else
            {
                break;
            }
        }
        return res;
    }

    bool is_custom_ident(const css_token& tok)
    {
        if(tok.type != IDENT)
        {
            return false;
        }
        return !is_one_of(lowcase(tok.name()), "default", "initial", "inherit", "unset");
    }

    bool parse_font_family(const css_token_vector& tokens, std::string& font_family)
    {
        auto list = parse_comma_separated_list(tokens);
        if(list.empty())
        {
            return false;
        }

        std::string result;
        for(const auto& name : list)
        {
            if(name.size() == 1 && name[0].type == STRING)
            {
                result += name[0].str() + ',';
                continue;
            }

            // generic( <custom-ident>+ ) isn't supported
            std::string str;
            for(const auto& tok : name)
            {
                if(!is_custom_ident(tok))
                {
                    return false;
                }
                str += tok.name() + ' ';
            }
            result += trim(str) + ',';
        }
        result.resize(result.size() - 1);
        font_family = result;
        return true;
    }

    void style::parse_font(css_token_vector tokens, bool important)
    {
        int         style       = font_style_normal;
        int         variant     = font_variant_normal;
        css_length  weight      = css_length::predef_value(font_weight_normal);
        float       width       = 100.0f;
        css_length  size        = css_length::predef_value(font_size_medium);
        css_length  line_height = css_length::predef_value(line_height_normal);
        std::string font_family;

        if(tokens.size() == 1 && (tokens[0].type == STRING || tokens[0].type == IDENT) &&
           css_values(font_system_family_name_strings).has(tokens[0].str()))
        {
            // A system font, as Chrome on Windows gives them: menu, small-caption and status-bar are 12px
            // "Segoe UI", caption, icon and message-box 16px Arial. Kept as the keyword, the family was not a font
            // at all and the text was drawn with the default serif one.
            if(tokens[0].type != IDENT) return;
            const bool small = is_one_of(lowcase(tokens[0].str()), "menu", "small-caption", "status-bar");
            font_family      = small ? "Segoe UI" : "Arial";
            size             = css_length(small ? 12 : 16, css_units_px);
        } else
        {
            int index = 0;
            parse_font_style_variant_weight(tokens, index, style, variant, weight, width);

            if(!size.from_token(at(tokens, index), f_length_percentage | f_positive, font_size_strings))
            {
                return;
            }
            index++;

            if(at(tokens, index).ch == '/')
            {
                index++;
                if(!line_height.from_token(at(tokens, index), f_number | f_length_percentage, line_height_strings))
                {
                    return;
                }
                index++;
            }

            remove(tokens, 0, index);
            if(!parse_font_family(tokens, font_family))
            {
                return;
            }
        }
        add_parsed_property(_font_style_, property_value(style, important));
        add_parsed_property(_font_variant_, property_value(variant, important));
        add_parsed_property(_font_variant_caps_, property_value(variant == font_variant_small_caps ? 1 : 0, important));
        for(string_id id : {_font_variant_ligatures_, _font_variant_numeric_, _font_variant_east_asian_, _font_variant_position_,
                            _font_variant_emoji_, _font_kerning_, _font_optical_sizing_})
        {
            add_parsed_property(id, property_value(0, important));
        }
        add_parsed_property(_font_variant_alternates_, property_value(std::string("normal"), important));
        add_parsed_property(_font_feature_settings_, property_value(std::string(), important));
        add_parsed_property(_font_stretch_, property_value(width, important));
        add_parsed_property(_font_weight_, property_value(weight, important));
        add_parsed_property(_font_size_, property_value(size, important));
        add_parsed_property(_line_height_, property_value(line_height, important));
        add_parsed_property(_font_family_, property_value(font_family, important));
    }

    // the text-decoration-line bits of tokens, -1 if they are not a valid value: "none" alone, or each line at most
    // once ("blink" is accepted and draws nothing, as in Chrome)
    static int text_decoration_line_bits(const css_token_vector& tokens)
    {
        int  val = 0;
        bool none = false, blink = false;
        for(const auto& token : tokens)
        {
            if(token.type == WHITESPACE) continue;
            if(token.type != IDENT) return -1;
            if(token.ident() == "blink")
            {
                if(blink) return -1;
                blink = true;
                continue;
            }
            auto idx = css_values(style_text_decoration_line_strings).value_index(token.ident());
            if(!idx.has_value()) return -1;
            if(idx.value() == 0)
            {
                if(none) return -1;
                none = true;
                continue;
            }
            int bit = 1 << (idx.value() - 1);
            if(val & bit) return -1;
            val |= bit;
        }
        if(none && (val || blink)) return -1;
        if(!none && !val && !blink) return -1;
        return val | (blink ? text_decoration_line_blink : 0);
    }

    void style::parse_text_decoration(const css_token_vector& tokens, bool important, document_container* container)
    {
        // a value with anything that is not a color, a thickness, a style or a line keyword is dropped whole
        {
            int        colors = 0, lengths = 0, styles = 0;
            css_token_vector lines;
            for(const auto& token : tokens)
            {
                if(token.type == WHITESPACE) continue;
                web_color  c;
                css_length l;
                if(parse_color(token, c, container) || (token.type == IDENT && (token.ident() == "currentcolor" || token.ident() == "auto"))) colors++;
                else if(parse_length(token, l, f_length_percentage | f_positive, style_text_decoration_thickness_strings)) lengths++;
                else if(token.type == IDENT && css_values(style_text_decoration_style_strings).value_index(token.ident()).has_value()) styles++;
                else lines.push_back(token);
            }
            if(colors > 1 || lengths > 1 || styles > 1 || (!lines.empty() && text_decoration_line_bits(lines) < 0)) return;
        }
        // every longhand is set: one the value doesn't mention goes back to its initial value
        css_length       thickness = css_length::predef_value(text_decoration_thickness_auto);
        web_color        color     = web_color::current_color;
        int              line      = text_decoration_line_none;
        int              style     = text_decoration_style_solid;
        css_token_vector line_tokens;
        for(const auto& token : tokens)
        {
            web_color  c;
            css_length l;
            if(parse_color(token, c, container)) color = c;
            else if(token.ident() == "currentcolor") color = web_color::current_color;
            else if(parse_length(token, l, f_length_percentage | f_positive, style_text_decoration_thickness_strings)) thickness = l;
            else if(auto s = css_values(style_text_decoration_style_strings).value_index(token.ident()); token.type == IDENT && s) style = *s;
            else line_tokens.push_back(token);
        }
        if(!line_tokens.empty()) line = text_decoration_line_bits(line_tokens);
        add_parsed_property(_text_decoration_line_, property_value(line, important));
        add_parsed_property(_text_decoration_thickness_, property_value(thickness, important));
        add_parsed_property(_text_decoration_style_, property_value(style, important));
        add_parsed_property(_text_decoration_color_, property_value(color, important));
    }

    bool style::parse_text_decoration_color(const css_token& token, bool important, document_container* container)
    {
        web_color _color;
        if(parse_color(token, _color, container))
        {
            add_parsed_property(_text_decoration_color_, property_value(_color, important));
            return true;
        }
        constexpr auto allowed_values = split_css_values<2>("auto;currentcolor");
        if(token.type == IDENT && css_values(allowed_values).has(token.ident()))
        {
            add_parsed_property(_text_decoration_color_, property_value(web_color::current_color, important));
            return true;
        }
        return false;
    }

    void style::parse_text_decoration_line(const css_token_vector& tokens, bool important)
    {
        int val = text_decoration_line_bits(tokens);
        if(val >= 0) add_parsed_property(_text_decoration_line_, property_value(val, important));
    }

    void style::parse_text_emphasis(const css_token_vector& tokens, bool important, document_container* container)
    {
        std::string style;
        for(const auto& token : std::vector(tokens.rbegin(), tokens.rend()))
        {
            if(parse_text_emphasis_color(token, important, container))
            {
                continue;
            }
            style.insert(0, token.str() + " ");
        }
        style = trim(style);
        if(!style.empty())
        {
            add_parsed_property(_text_emphasis_style_, property_value(style, important));
        }
    }

    bool style::parse_text_emphasis_color(const css_token& token, bool important, document_container* container)
    {
        web_color _color;
        if(parse_color(token, _color, container))
        {
            add_parsed_property(_text_emphasis_color_, property_value(_color, important));
            return true;
        }
        constexpr auto allowed_values = split_css_values<2>("auto;currentcolor");
        if(token.type == IDENT && css_values(allowed_values).has(token.ident()))
        {
            add_parsed_property(_text_emphasis_color_, property_value(web_color::current_color, important));
            return true;
        }
        return false;
    }

    void style::parse_text_emphasis_position(const css_token_vector& tokens, bool important)
    {
        int val = 0;
        for(const auto& token : tokens)
        {
            if(token.type == IDENT)
            {
                auto idx = css_values(style_text_emphasis_position_strings).value_index(token.ident());
                if(idx.has_value() && idx.value() > 0) // over is index 0 and sets no bit
                {
                    val |= 1 << (idx.value() - 1);
                }
            }
        }
        add_parsed_property(_text_emphasis_position_, property_value(val, important));
    }

    void style::parse_flex(const css_token_vector& tokens, bool important)
    {
        auto n = tokens.size();
        if(n > 3)
        {
            return;
        }

        const auto& a = at(tokens, 0);
        const auto& b = at(tokens, 1);
        const auto& c = at(tokens, 2);

        struct flex
        {
            float      m_grow   = 1;
            float      m_shrink = 1;
            // 0%, not 0px: an indefinite-height column treats it as content
            css_length m_basis  = css_length(0, css_units_percentage);

            bool grow(const css_token& tok)
            {
                if(tok.type != NUMBER || tok.n.number < 0)
                {
                    return false;
                }
                m_grow = tok.n.number;
                return true;
            }
            bool shrink(const css_token& tok)
            {
                if(tok.type != NUMBER || tok.n.number < 0)
                {
                    return false;
                }
                m_shrink = tok.n.number;
                return true;
            }
            // a unitless zero is a flex factor unless two factors precede it
            bool basis(const css_token& tok, bool unitless_zero_allowed = false)
            {
                if(!unitless_zero_allowed and tok.type == NUMBER and pixel_t(tok.n.number) == 0_px)
                {
                    return false;
                }
                if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "calc-size") return m_basis.from_calc_size(tok, false, true);
                return m_basis.from_token(tok, f_length_percentage | f_positive, flex_basis_strings);
            }
        };
        flex flex;

        if(n == 1)
        {
            string_id ident = _id(a.ident());
            if(is_one_of(ident, _initial_, _auto_, _none_))
            {
                css_length _auto = css_length::predef_value(flex_basis_auto);

                switch(ident)
                {
                case _initial_:
                    flex = {0, 1, _auto};
                    break;
                case _auto_:
                    flex = {1, 1, _auto};
                    break;
                case _none_:
                    flex = {0, 0, _auto};
                    break;
                default:;
                }
            } else
            {
                bool ok = flex.grow(a) || flex.basis(a);
                if(!ok)
                {
                    return;
                }
            }
        } else if(n == 2)
        {
            bool ok = (flex.grow(a) && (flex.shrink(b) || flex.basis(b))) || (flex.basis(a) && flex.grow(b));

            if(!ok)
            {
                return;
            }
        } else
        {
            bool ok = (flex.grow(a) && flex.shrink(b) && flex.basis(c, true)) ||
                      (flex.basis(a) && flex.grow(b) && flex.shrink(c));

            if(!ok)
            {
                return;
            }
        }

        add_parsed_property(_flex_grow_, property_value(flex.m_grow, important));
        add_parsed_property(_flex_shrink_, property_value(flex.m_shrink, important));
        add_parsed_property(_flex_basis_, property_value(flex.m_basis, important));
    }

    void style::parse_flex_flow(const css_token_vector& tokens, bool important)
    {
        int flex_direction = flex_direction_row;
        int flex_wrap      = flex_wrap_nowrap;

        bool direction_found = false;
        bool wrap_found      = false;

        for(const auto& token : tokens)
        {
            if(!direction_found && parse_keyword(token, flex_direction, flex_direction_strings))
            {
                direction_found = true;
            } else if(!wrap_found && parse_keyword(token, flex_wrap, flex_wrap_strings))
            {
                wrap_found = true;
            } else
            {
                return;
            }
        }

        add_parsed_property(_flex_direction_, property_value(flex_direction, important));
        add_parsed_property(_flex_wrap_, property_value(flex_wrap, important));
    }

    void style::parse_align_self(string_id name, const css_token_vector& tokens, bool important)
    {
        auto n = tokens.size();
        if(n > 2)
        {
            return;
        }
        if(tokens[0].type != IDENT || (n == 2 && tokens[1].type != IDENT))
        {
            return;
        }

        std::string a = tokens[0].ident();

        if(name == _align_items_ && a == "auto")
        {
            return;
        }
        if((name == _align_items_ || name == _align_self_) && (a == "left" || a == "right"))
        {
            return;
        }
        if((name == _align_items_ || name == _justify_items_) && (a == "anchor-center" || (n == 2 && tokens[1].ident() == "anchor-center")))
        {
            return;
        }

        if(n == 1)
        {
            auto idx = css_values(flex_align_items_strings).value_index(a);
            if(idx.has_value())
            {
                add_parsed_property(name, property_value(*idx, important));
            }
            return;
        }

        std::string b = tokens[1].ident();

        if(a == "baseline")
        {
            std::swap(a, b);
        }
        if(b == "baseline" && is_one_of(a, "first", "last"))
        {
            int idx = flex_align_items_baseline | (a == "first" ? flex_align_items_first : flex_align_items_last);
            add_parsed_property(name, property_value(idx, important));
            return;
        }

        if(b == "anchor-center" && is_one_of(a, "safe", "unsafe"))
        {
            add_parsed_property(name, property_value(flex_align_items_anchor_center | (a == "safe" ? flex_align_items_safe : flex_align_items_unsafe), important));
            return;
        }
        if((name == _justify_self_ || name == _justify_items_) && is_one_of(b, "left", "right") && is_one_of(a, "safe", "unsafe"))
        {
            const int pos = b == "left" ? flex_align_items_left : flex_align_items_right;
            add_parsed_property(name, property_value(pos | (a == "safe" ? flex_align_items_safe : flex_align_items_unsafe), important));
            return;
        }
        auto idx = css_values(self_position_strings).value_index(b);
        if(idx.has_value() && is_one_of(a, "safe", "unsafe"))
        {
            int value = (*idx + flex_align_items_center) | (a == "safe" ? flex_align_items_safe : flex_align_items_unsafe);
            add_parsed_property(name, property_value(value, important));
        }
    }
} // namespace yurba::html
