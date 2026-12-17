// html_tag painting: backgrounds, list markers and counter text.
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>

#include "html.h"
#include "document.h"
#include "document_container.h"
#include "el_meter.h"
#include "el_svg.h"
#include "unicode_tables.h"
#include "el_before_after.h"
#include "el_text.h"
#include "el_break.h"
#include "el_control.h"
#include "element_animations.h"
#include "html_microsyntaxes.h"
#include "html_tag.h"
#include "iterators.h"
#include "line_box.h"
#include "num_cvt.h"
#include "render_item.h"
#include "render_inline_context.h"
#include "render_inline.h"
#include "stylesheet.h"
#include "table.h"
#include "utf8_strings.h"
#include "internal.h"
#include "html_tag_internal.h"

namespace yurba::html
{
    bool html::html_tag::is_break() const
    {
        return false;
    }

    // bleed avoidance: under an opaque border, clip the background mid-border
    void html_tag::avoid_background_bleed(background_layer& layer, const std::shared_ptr<render_item>& ri) const
    {
        if(is_root()) return;
        const css_borders& cb    = css().get_borders();
        margins            bw    = ri->get_borders();
        auto               inset = [](const css_border& b, pixel_t width) {
            bool opaque = b.color.alpha == 255 && !b.color.is_current_color &&
                          (b.style == border_style_solid || b.style == border_style_double ||
                           b.style == border_style_inset || b.style == border_style_outset ||
                           b.style == border_style_groove || b.style == border_style_ridge);
            return opaque && width >= 1_px ? width / 2_px : 0_px;
        };
        margins half;
        half.left   = inset(cb.left, bw.left);
        half.right  = inset(cb.right, bw.right);
        half.top    = inset(cb.top, bw.top);
        half.bottom = inset(cb.bottom, bw.bottom);
        if(half.left > 0_px || half.right > 0_px || half.top > 0_px || half.bottom > 0_px)
        {
            layer.border_box    -= half;
            layer.border_radius -= half;
        }
    }

    void html::html_tag::draw_background(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                                             const std::shared_ptr<render_item>& ri)
    {
        bool economy = get_document()->print_economy() && css().get_print_color_adjust() != print_color_adjust_exact;
        const double dpr = device_pixel_ratio();
        auto inline_processed = ri->for_inline_boxes([&](const position& box_, bool first, bool last) {
            first = first && !ri->no_start_edge();
            last  = last && !ri->no_end_edge();
            const background* bg = economy ? nullptr : get_background();

            position content_box;
            position box  = box_;
            box.x        += x;
            box.y        += y;

            if(box.does_intersect(clip))
            {
                content_box  = box;
                content_box -= ri->get_borders();
                content_box -= ri->get_paddings();

                css_borders bdr;

                if(first)
                {
                    bdr.radius.bottom_left_x = css().get_borders().radius.bottom_left_x;
                    bdr.radius.bottom_left_y = css().get_borders().radius.bottom_left_y;
                    bdr.radius.top_left_x    = css().get_borders().radius.top_left_x;
                    bdr.radius.top_left_y    = css().get_borders().radius.top_left_y;
                }

                if(last)
                {
                    bdr.radius.bottom_right_x = css().get_borders().radius.bottom_right_x;
                    bdr.radius.bottom_right_y = css().get_borders().radius.bottom_right_y;
                    bdr.radius.top_right_x    = css().get_borders().radius.top_right_x;
                    bdr.radius.top_right_y    = css().get_borders().radius.top_right_y;
                }

                bdr.top    = css().get_borders().top;
                bdr.bottom = css().get_borders().bottom;
                if(first)
                {
                    bdr.left = css().get_borders().left;
                }
                if(last)
                {
                    bdr.right = css().get_borders().right;
                }

                if(bg)
                {
                    int num_layers = bg->get_layers_number();
                    std::vector<std::pair<int, background_layer>> text_layers;
                    for(int i = num_layers - 1; i >= 0; i--)
                    {
                        background_layer layer;
                        layer.image_rendering = css().get_image_rendering();

                        if(!bg->get_layer(i, content_box, this, ri, layer))
                        {
                            continue;
                        }

                        layer.border_radius = bdr.radius.calc_percents(box.width, box.height);

                        layer.border_box.round(dpr);
                        layer.clip_box.round(dpr);
                        layer.origin_box.round(dpr);
                        avoid_background_bleed(layer, ri);

                        if(layer.clip_text)
                        {
                            text_layers.emplace_back(i, layer);
                            continue;
                        }
                        bg->draw_layer(hdc, i, layer, get_document()->container());
                    }
                    if(!text_layers.empty())
                    {
                        draw_text_clipped_background(hdc, x, y, clip, ri, bg, text_layers);
                    }
                }
                if(bdr.is_visible())
                {
                    borders b = bdr;
                    b.radius  = bdr.radius.calc_percents(box.width, box.height);
                    box.round(dpr);
                    get_document()->container()->draw_borders(hdc, b, box, false);
                }
            }
            return true;
        });

        if(!inline_processed)
        {
            position pos  = ri->pos();
            pos.x        += x;
            pos.y        += y;

            position border_box  = pos;
            border_box          += ri->get_paddings();
            border_box          += ri->get_borders();

            // outer shadows and border-image-outset can reach into the clip
            const auto& shadows       = css().get_box_shadows();
            position    shadow_bounds = border_box;
            if(css().get_border_image().is_set())
            {
                shadow_bounds = border_image_area(css().get_border_image(), border_box, ri->get_borders());
            }
            for(const auto& sh : shadows)
            {
                if(sh.inset) continue;
                pixel_t extent = sh.blur.calc_percent(0_px) + sh.spread.calc_percent(0_px);
                position b     = border_box;
                b.x           += sh.x.calc_percent(0_px) - extent;
                b.y           += sh.y.calc_percent(0_px) - extent;
                b.width       += extent * 2_px;
                b.height      += extent * 2_px;
                shadow_bounds.x      = std::min(shadow_bounds.x, b.x);
                shadow_bounds.y      = std::min(shadow_bounds.y, b.y);
                pixel_t right        = std::max(shadow_bounds.right(), b.right());
                pixel_t bottom       = std::max(shadow_bounds.bottom(), b.bottom());
                shadow_bounds.width  = right - shadow_bounds.x;
                shadow_bounds.height = bottom - shadow_bounds.y;
            }

            if(shadow_bounds.does_intersect(clip) || is_root())
            {
                auto v_offset  = ri->get_draw_vertical_offset();
                pos.y         += v_offset;
                pos.height    -= v_offset;

                border_radiuses outer_radius =
                    css().get_borders().radius.calc_percents(border_box.width, border_box.height);
                auto draw_shadows = [&](bool inset) {
                    for(auto it = shadows.rbegin(); it != shadows.rend(); ++it)
                    {
                        if(it->inset != inset) continue;
                        box_shadow sh;
                        sh.x      = it->x.calc_percent(0_px);
                        sh.y      = it->y.calc_percent(0_px);
                        sh.blur   = it->blur.calc_percent(0_px);
                        sh.spread = it->spread.calc_percent(0_px);
                        sh.color  = it->color;
                        sh.inset  = inset;
                        if(sh.color.alpha == 0) continue;
                        if(inset)
                        {
                            position padding_box  = border_box;
                            padding_box          -= ri->get_borders();
                            border_radiuses radius  = outer_radius;
                            radius                 -= ri->get_borders();
                            get_document()->container()->draw_box_shadow(hdc, sh, padding_box, radius);
                        } else
                        {
                            get_document()->container()->draw_box_shadow(hdc, sh, border_box, outer_radius);
                        }
                    }
                };
                if(!shadows.empty() && !economy)
                {
                    draw_shadows(false);
                }

                const background* bg = economy ? nullptr : get_background();
                if(bg)
                {
                    int num_layers = bg->get_layers_number();
                    std::vector<std::pair<int, background_layer>> text_layers;
                    for(int i = num_layers - 1; i >= 0; i--)
                    {
                        background_layer layer;
                        layer.image_rendering = css().get_image_rendering();

                        if(!bg->get_layer(i, pos, this, ri, layer))
                        {
                            continue;
                        }

                        // a parentless stale pseudo-element isn't the root
                        if(is_root() && (clip != nullptr) && get_document()->root().get() == this)
                        {
                            layer.clip_box   = *clip;
                            layer.border_box = *clip;
                        }

                        layer.border_box.round(dpr);
                        layer.clip_box.round(dpr);
                        layer.origin_box.round(dpr);
                        avoid_background_bleed(layer, ri);

                        if(layer.clip_text)
                        {
                            text_layers.emplace_back(i, layer);
                            continue;
                        }
                        bg->draw_layer(hdc, i, layer, get_document()->container());
                    }
                    if(!text_layers.empty())
                    {
                        draw_text_clipped_background(hdc, x, y, clip, ri, bg, text_layers);
                    }
                }

                if(!shadows.empty() && !economy)
                {
                    draw_shadows(true);
                }

                borders bdr = css().get_borders();
                // border styles are drawn until the border-image loads
                bool image_drawn = css().get_border_image().is_set() &&
                                   draw_border_image(hdc, css().get_border_image(), border_box, ri->get_borders(),
                                                     css().get_image_rendering(), get_document()->container());
                if(!image_drawn && bdr.is_visible())
                {
                    border_box.round(dpr);
                    bdr.radius = css().get_borders().radius.calc_percents(border_box.width, border_box.height);
                    get_document()->container()->draw_borders(hdc, bdr, border_box, is_root());
                }
            }
        }
    }

    void html::html_tag::draw_list_marker(uint_ptr hdc, const position& pos, const std::shared_ptr<render_item>& ri)
    {
        list_marker lm;

        size img_size;
        if(css().get_list_style_image() != "")
        {
            lm.image   = css().get_list_style_image();
            lm.baseurl = css().get_list_style_image_baseurl().c_str();
            get_document()->container()->get_image_size(lm.image.c_str(), lm.baseurl, img_size);
        } else
        {
            lm.baseurl = nullptr;
        }

        pixel_t ln_height = css().line_height().computed_value;
        pixel_t sz_font   = css().get_font_size();
        lm.pos.x          = pos.x;
        lm.pos.width      = sz_font / 3_px;
        lm.color          = css().get_color();
        lm.marker_type    = css().get_list_style_type();
        lm.font           = css().get_font();

        if(css().get_list_style_type() >= list_style_type_armenian)
        {
            auto li_baseline = pos.y + ri->get_first_baseline() - ri->content_offset_top();
            lm.pos.y         = li_baseline - css().get_font_metrics().ascent;
            lm.pos.height    = css().get_font_metrics().height;

            lm.index = list_index();
        } else
        {
            lm.pos.height = sz_font / 3_px;
            lm.pos.y      = pos.y + ln_height / 2_px - lm.pos.height / 2_px;
            lm.index      = -1;
        }

        if(img_size.width != 0_px && img_size.height != 0_px)
        {
            if(lm.pos.y + img_size.height > pos.y + pos.height)
            {
                lm.pos.y = pos.y + pos.height - img_size.height;
            }
            if(img_size.width > lm.pos.width)
            {
                lm.pos.x -= img_size.width - lm.pos.width;
            }

            lm.pos.width  = img_size.width;
            lm.pos.height = img_size.height;
        }

        if(css().get_list_style_position() == list_style_position_outside)
        {
            if(css().get_list_style_type() >= list_style_type_armenian)
            {
                if(lm.font)
                {
                    auto tw_space = get_document()->container()->text_width(" ", lm.font);
                    lm.pos.x      = pos.x - tw_space * 2_px;
                    lm.pos.width  = tw_space;
                } else
                {
                    lm.pos.width = 0;
                }
            } else
            {
                lm.pos.x -= sz_font;
            }
        }
        const bool rtl = css().get_direction() == direction_rtl;
        if(rtl) lm.pos.x = pos.x * 2_px + pos.width - lm.pos.right();

        if(css().get_list_style_type() >= list_style_type_armenian)
        {
            auto marker_text = get_list_marker_text(lm.index);
            if(marker_text.empty())
            {
                get_document()->container()->draw_list_marker(hdc, lm);
            } else
            {
                if(lm.font)
                {
                    marker_text += counter_suffix(lm.marker_type);
                    auto tw        = get_document()->container()->text_width(marker_text.c_str(), lm.font);
                    auto text_pos  = lm.pos;
                    text_pos.move_to(rtl ? text_pos.x : text_pos.right() - tw, text_pos.y);
                    text_pos.width = tw;
                    text_pos.round();
                    get_document()->container()->draw_text(hdc, marker_text.c_str(), lm.font, lm.color, text_pos);
                }
            }
        } else
        {
            get_document()->container()->draw_list_marker(hdc, lm);
        }
    }

    std::string html::html_tag::get_list_marker_text(int index)
    {
        if(css().get_list_style_type() == list_style_type_string) return css().get_list_marker_string();
        return format_counter(index, css().get_list_style_type());
    }

    namespace
    {
        std::string numeric_counter(int index, const char32_t* digits)
        {
            std::string out;
            if(index < 0) out = "-";
            unsigned              n = index < 0 ? 0u - (unsigned) index : (unsigned) index;
            std::vector<char32_t> ds;
            do
            {
                ds.push_back(digits[n % 10]);
                n /= 10;
            } while(n);
            for(auto it = ds.rbegin(); it != ds.rend(); ++it) append_char(out, *it);
            return out;
        }

        std::vector<std::string> symbols_of(const char32_t* list, bool words = false, char32_t shift = 0)
        {
            std::vector<std::string> out;
            std::string              cur;
            for(const char32_t* p = list; *p; p++)
            {
                if(*p == U' ')
                {
                    if(!cur.empty()) out.push_back(cur);
                    cur.clear();
                    continue;
                }
                append_char(cur, *p + shift);
                if(!words)
                {
                    out.push_back(cur);
                    cur.clear();
                }
            }
            if(!cur.empty()) out.push_back(cur);
            return out;
        }

        // index >= 1
        std::string alphabetic_counter(int index, const std::vector<std::string>& symbols)
        {
            std::vector<const std::string*> out;
            int                             n = index, len = (int) symbols.size();
            while(n > 0)
            {
                n--;
                out.push_back(&symbols[n % len]);
                n /= len;
            }
            std::string s;
            for(auto it = out.rbegin(); it != out.rend(); ++it) s += **it;
            return s;
        }

        std::string additive_counter(int index, const int* weights, const std::vector<std::string>& symbols)
        {
            std::string s;
            for(size_t i = 0; i < symbols.size() && index > 0; i++)
            {
                while(index >= weights[i])
                {
                    s     += symbols[i];
                    index -= weights[i];
                }
            }
            return s;
        }

        // 1..9999
        std::string chinese_informal(int n)
        {
            static const char32_t digit[] = {0x96F6, 0x4E00, 0x4E8C, 0x4E09, 0x56DB, 0x4E94, 0x516D, 0x4E03, 0x516B, 0x4E5D};
            static const char32_t unit[]  = {0, 0x5341, 0x767E, 0x5343}; // 十 百 千
            std::string           s;
            const int             d[4]    = {n / 1000 % 10, n / 100 % 10, n / 10 % 10, n % 10};
            bool                  started = false, zero = false;
            for(int i = 0; i < 4; i++)
            {
                const int u = 3 - i;
                if(d[i] == 0)
                {
                    if(started) zero = true;
                    continue;
                }
                if(zero) append_char(s, digit[0]);
                zero = false;
                // 10..19 is 十, 十一 without the 一
                if(!(u == 1 && d[i] == 1 && !started)) append_char(s, digit[d[i]]);
                if(unit[u]) append_char(s, unit[u]);
                started = true;
            }
            return s;
        }
    } // namespace

    const char* html::element::counter_suffix(int style)
    {
        switch(style)
        {
        case list_style_type_cjk_decimal:
        case list_style_type_cjk_ideographic:
        case list_style_type_cjk_earthly_branch:
        case list_style_type_cjk_heavenly_stem:
        case list_style_type_hiragana:
        case list_style_type_hiragana_iroha:
        case list_style_type_katakana:
        case list_style_type_katakana_iroha:
            return "\xE3\x80\x81"; // U+3001
        case list_style_type_disclosure_open:
        case list_style_type_disclosure_closed:
        case list_style_type_string:
            return "";
        default:
            return ".";
        }
    }

    // empty for styles that aren't non-Latin predefined ones
    static std::string format_script_counter(int index, int style)
    {
        static const std::pair<int, char32_t> numeric[] = {
            {list_style_type_arabic_indic, 0x660}, {list_style_type_persian, 0x6F0},   {list_style_type_devanagari, 0x966},
            {list_style_type_bengali, 0x9E6},      {list_style_type_gurmukhi, 0xA66},  {list_style_type_gujarati, 0xAE6},
            {list_style_type_oriya, 0xB66},        {list_style_type_tamil, 0xBE6},     {list_style_type_telugu, 0xC66},
            {list_style_type_kannada, 0xCE6},      {list_style_type_malayalam, 0xD66}, {list_style_type_thai, 0xE50},
            {list_style_type_lao, 0xED0},          {list_style_type_tibetan, 0xF20},   {list_style_type_myanmar, 0x1040},
            {list_style_type_khmer, 0x17E0},       {list_style_type_mongolian, 0x1810}};
        for(const auto& [st, zero] : numeric)
        {
            if(st == style)
            {
                char32_t digits[10];
                for(int i = 0; i < 10; i++) digits[i] = zero + (char32_t) i;
                return numeric_counter(index, digits);
            }
        }
        if(style == list_style_type_cjk_decimal)
        {
            static const char32_t digits[] = {0x3007, 0x4E00, 0x4E8C, 0x4E09, 0x56DB, 0x4E94, 0x516D, 0x4E03, 0x516B, 0x4E5D};
            return numeric_counter(index, digits);
        }
        // katakana is hiragana + 0x60
        static const char32_t* hiragana_list =
            U"あいうえおかきくけこさしすせそたちつ"
            U"てとなにぬねのはひふへほまみむめもや"
            U"ゆよらりるれろわゐゑをん";
        static const char32_t* iroha_list =
            U"いろはにほへとちりぬるをわかよたれそ"
            U"つねならむうゐのおくやまけふこえてあ"
            U"さきゆめみしゑひもせす";
        static const auto hiragana       = symbols_of(hiragana_list);
        static const auto hiragana_iroha = symbols_of(iroha_list);
        static const auto katakana       = symbols_of(hiragana_list, false, 0x60);
        static const auto katakana_iroha = symbols_of(iroha_list, false, 0x60);
        static const auto hangul = symbols_of(U"가나다라마바사아자차카타파하");
        static const auto hangul_consonant =
            symbols_of(U"ㄱㄴㄷㄹㅁㅂㅅㅇㅈㅊㅋㅌㅍㅎ");
        static const auto earthly  = symbols_of(U"子丑寅卯辰巳午未申酉戌亥");
        static const auto heavenly = symbols_of(U"甲乙丙丁戊己庚辛壬癸");
        const std::vector<std::string>* alpha = nullptr;
        switch(style)
        {
        case list_style_type_hiragana: alpha = &hiragana; break;
        case list_style_type_hiragana_iroha: alpha = &hiragana_iroha; break;
        case list_style_type_katakana: alpha = &katakana; break;
        case list_style_type_katakana_iroha: alpha = &katakana_iroha; break;
        case list_style_type_hangul: alpha = &hangul; break;
        case list_style_type_hangul_consonant: alpha = &hangul_consonant; break;
        case list_style_type_cjk_earthly_branch: alpha = &earthly; break;
        case list_style_type_cjk_heavenly_stem: alpha = &heavenly; break;
        default: break;
        }
        if(alpha) return index < 1 ? std::to_string(index) : alphabetic_counter(index, *alpha);
        static const int armenian_w[] = {9000, 8000, 7000, 6000, 5000, 4000, 3000, 2000, 1000, 900, 800, 700,
                                         600,  500,  400,  300,  200,  100,  90,   80,   70,   60,  50,  40,
                                         30,   20,   10,   9,    8,    7,    6,    5,    4,    3,   2,   1};
        // lower case letters are the upper case ones + 0x30
        static const char32_t* armenian_list = U"ՔՓՒՑՐՏՎՍՌՋՊՉ"
                                               U"ՈՇՆՅՄՃՂՁՀԿԾԽ"
                                               U"ԼԻԺԹԸԷԶԵԴԳԲԱ";
        static const auto upper_armenian = symbols_of(armenian_list);
        static const auto lower_armenian = symbols_of(armenian_list, false, 0x30);
        static const int georgian_w[] = {10000, 9000, 8000, 7000, 6000, 5000, 4000, 3000, 2000, 1000, 900, 800, 700,
                                         600,   500,  400,  300,  200,  100,  90,   80,   70,   60,   50,  40,  30,
                                         20,    10,   9,    8,    7,    6,    5,    4,    3,    2,    1};
        static const auto georgian = symbols_of(U"ჵჰჯჴხჭწძცჩშყ"
                                                U"ღქფჳტსრჟპოჲნ"
                                                U"მლკითჱზვედგბა");
        static const int hebrew_w[] = {400, 300, 200, 100, 90, 80, 70, 60, 50, 40, 30, 20, 19, 18, 17, 16, 15, 10, 9, 8,
                                       7,   6,   5,   4,   3,  2,  1};
        static const auto hebrew = symbols_of(U"ת ש ר ק צ פ ע ס נ מ ל "
                                              U"כ יט יח יז טז טו י "
                                              U"ט ח ז ו ה ד ג ב א",
                                              true);
        switch(style)
        {
        case list_style_type_armenian:
        case list_style_type_upper_armenian:
            return index >= 1 && index <= 9999 ? additive_counter(index, armenian_w, upper_armenian) : std::to_string(index);
        case list_style_type_lower_armenian:
            return index >= 1 && index <= 9999 ? additive_counter(index, armenian_w, lower_armenian) : std::to_string(index);
        case list_style_type_georgian:
            return index >= 1 && index <= 19999 ? additive_counter(index, georgian_w, georgian) : std::to_string(index);
        case list_style_type_hebrew:
            if(index >= 1 && index <= 10999)
            {
                std::string s;
                if(index >= 1000) s = additive_counter(index / 1000, hebrew_w, hebrew) + "\xD7\xB3";
                return s + additive_counter(index % 1000, hebrew_w, hebrew);
            }
            return std::to_string(index);
        case list_style_type_cjk_ideographic:
            if(index == 0) return "\xE9\x9B\xB6";
            return index >= 1 && index <= 9999 ? chinese_informal(index) : std::to_string(index);
        default:
            return "";
        }
    }

    // alphabetic and additive styles fall back to decimal outside their range
    std::string html::element::format_counter(int index, int style)
    {
        switch(style)
        {
        case list_style_type_armenian:
        case list_style_type_georgian:
        case list_style_type_hebrew:
        case list_style_type_hiragana:
        case list_style_type_hiragana_iroha:
        case list_style_type_katakana:
        case list_style_type_katakana_iroha:
        case list_style_type_cjk_ideographic:
            return format_script_counter(index, style);
        default:
            if(style >= list_style_type_arabic_indic) return format_script_counter(index, style);
            break;
        }
        switch(style)
        {
        case html::list_style_type_none:
            return "";
        case html::list_style_type_disc:
            return "\xE2\x80\xA2"; // U+2022
        case html::list_style_type_circle:
            return "\xE2\x97\xA6"; // U+25E6
        case html::list_style_type_square:
            return "\xE2\x96\xAA"; // U+25AA
        case html::list_style_type_lower_latin:
        case html::list_style_type_lower_alpha:
        case html::list_style_type_lower_greek:
        case html::list_style_type_upper_alpha:
        case html::list_style_type_upper_latin:
            if(index < 1) return std::to_string(index);
            break;
        case html::list_style_type_lower_roman:
        case html::list_style_type_upper_roman:
            if(index < 1 || index > 3999) return std::to_string(index);
            break;
        default:
            break;
        }
        switch(style)
        {
        case html::list_style_type_decimal:
            return std::to_string(index);
        case html::list_style_type_decimal_leading_zero:
            {
                auto txt = std::to_string(index);
                if(txt.length() == 1)
                {
                    txt = "0" + txt;
                }
                return txt;
            }
        case html::list_style_type_lower_latin:
        case html::list_style_type_lower_alpha:
            return num_cvt::to_latin_lower(index);
        case html::list_style_type_lower_greek:
            return num_cvt::to_greek_lower(index);
        case html::list_style_type_upper_alpha:
        case html::list_style_type_upper_latin:
            return num_cvt::to_latin_upper(index);
        case html::list_style_type_lower_roman:
            return num_cvt::to_roman_lower(index);
        case html::list_style_type_upper_roman:
            return num_cvt::to_roman_upper(index);
        case html::list_style_type_disclosure_open:
            return "\xE2\x96\xBE"; // U+25BE
        case html::list_style_type_disclosure_closed:
            return "\xE2\x96\xB8"; // U+25B8
        default:
            return "";
        }
    }
} // namespace yurba::html
