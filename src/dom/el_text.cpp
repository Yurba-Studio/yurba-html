#include "html.h"
#include "el_text.h"
#include "render_item.h"
#include "document_container.h"
#include "css_filter.h"
#include "render_inline.h"
#include "render_inline_context.h"
#include "el_control.h"
#include "utf8_strings.h"
#include "line_break.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <string_view>

// a page has tens of thousands of text items: one fits a 256-byte heap block (its shared_ptr count block is apart, see
// new_render), the next block size is 320
static_assert(sizeof(void*) != 8 || sizeof(yurba::html::render_text) <= 256, "render_text outgrew its heap block");

// right-to-left scripts and the RTL marks
bool yurba::html::bidi_strong_rtl(char32_t c)
{
    return (c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF) ||
           (c >= 0x10800 && c <= 0x10FFF) || (c >= 0x1E800 && c <= 0x1EFFF) || c == 0x200F || c == 0x202B ||
           c == 0x202E || c == 0x2067;
}

void yurba::html::el_text::text_changed()
{
    m_rtl = -1;
    m_breaks_key.clear();
    if(has_rtl())
    {
        if(auto doc = get_document()) doc->note_rtl_text();
    }
}

bool yurba::html::el_text::has_rtl() const
{
    if(m_rtl < 0)
    {
        m_rtl = 0;
        const auto* s = reinterpret_cast<const unsigned char*>(m_text.data());
        for(size_t i = 0, n = m_text.size(); i < n; i++)
        {
            unsigned char b = s[i];
            if(b < 0xD6) continue;
            if((b >= 0xD6 && b <= 0xDF) || b == 0xE0 || b == 0xEF || b == 0xE2 || b == 0xF0)
            {
                int      k = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : 1;
                char32_t c = b & (0x3F >> k);
                if(i + k >= n) break;
                for(int j = 1; j <= k; j++) c = (c << 6) | (s[i + j] & 0x3F);
                if(bidi_strong_rtl(c))
                {
                    m_rtl = 1;
                    break;
                }
            }
        }
    }
    return m_rtl == 1;
}

const yurba::html::el_text::rare_part& yurba::html::el_text::empty_rare_part()
{
    static const rare_part defaults;
    return defaults;
}

void yurba::html::el_text::set_first_letter(size_t bytes, bool joined)
{
    if(m_rare_part || bytes || joined)
    {
        rare_w().m_letter_bytes  = bytes;
        rare_w().m_letter_joined = joined;
    }
    apply_hidden();
}

void yurba::html::el_text::set_first_line(size_t bytes)
{
    if(m_rare_part || bytes) rare_w().m_line_bytes = bytes;
    apply_hidden();
}

void yurba::html::el_text::apply_hidden()
{
    if(!rare().m_first_letter.empty()) m_text = rare().m_whole_text;
    const size_t bytes = std::min(std::max(rare().m_letter_bytes, rare().m_line_bytes), m_text.size());
    // nonzero bytes: the part exists
    if(m_rare_part) m_rare_part->m_first_letter = m_text.substr(0, bytes);
    if(bytes)
    {
        rare_w().m_whole_text = m_text;
        m_text.erase(0, bytes);
        if(rare().m_letter_joined && bytes == rare().m_letter_bytes) m_text.insert(0, "\xE2\x80\x8D");
    }
    m_width_valid = m_width_font == 0;
    text_changed();
}

yurba::html::el_text::el_text(const char* text, const document::ptr& doc) :
    el_text(std::string(text ? text : ""), doc)
{
}

yurba::html::el_text::el_text(const std::string& text, const document::ptr& doc) :
    element(doc)
{
    m_text = text;
    if(doc && has_rtl()) doc->note_rtl_text();
    m_use_transformed = false;
    m_draw_spaces     = true;
    // shared placeholder until the text's own style is computed
    static const std::shared_ptr<css_properties> initial = [] {
        auto css = std::make_shared<css_properties>();
        css->set_display(display_inline_text);
        return css;
    }();
    m_css.share(initial);
}

void yurba::html::el_text::get_content_size(size& sz, pixel_t /*max_width*/)
{
    if(!m_width_valid)
    {
        m_size.width  = get_document()->container()->text_width(
            m_has_shy ? rare().m_shy_free_text.c_str() : m_use_transformed ? m_transformed_text.c_str() : m_text.c_str(), m_width_font);
        m_width_valid = true;
    }
    sz = m_size;
}

void yurba::html::el_text::get_text(std::string& text) const
{
    text += this->text();
}

bool yurba::html::el_text::is_space() const
{
    // "\f" from content: "\000C" is visible, so it isn't white space here
    if(!m_pieces || m_text.empty()) return false;
    for(char c : m_text)
    {
        if(c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f') return false;
    }
    return true;
}

bool yurba::html::el_text::is_white_space() const
{
    if(!is_space()) return false;
    white_space ws = css().get_white_space();
    return ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line;
}

// clamped: a huge tab-size or NaN would convert to INT_MIN on MSVC
static std::string tab_spaces(const yurba::html::element::ptr& par)
{
    int spaces = par ? par->css().get_tab_size() : 8;
    if(spaces < 0) spaces = 8;
    if(spaces > 1000) spaces = 1000;
    return std::string(static_cast<size_t>(spaces), ' ');
}

static std::string without_soft_hyphens(const std::string& text, size_t begin, size_t end)
{
    std::string ret;
    ret.reserve(end - begin);
    for(size_t i = begin; i < end; i++)
    {
        if(text[i] == '\xC2' && i + 1 < end && text[i + 1] == '\xAD')
        {
            i++;
            continue;
        }
        ret += text[i];
    }
    return ret;
}

namespace
{
    uint64_t text_fields_key(const yurba::html::css_properties& c)
    {
        uint64_t h   = 1469598103934665603ull;
        auto     mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
        float    lh  = (float) c.line_height().computed_value;
        uint32_t bits;
        memcpy(&bits, &lh, sizeof bits);
        mix((uint64_t) c.get_font());
        mix(bits);
        mix((uint64_t) c.get_white_space());
        mix((uint64_t) c.get_word_break() * 31 + (uint64_t) c.get_overflow_wrap());
        mix((uint64_t) c.get_text_transform());
        return h;
    }

    bool same_text_fields(const yurba::html::css_properties& a, const yurba::html::css_properties& b)
    {
        const auto& la = a.line_height();
        const auto& lb = b.line_height();
        bool same_lh = la.computed_value == lb.computed_value && la.css_value.is_predefined() == lb.css_value.is_predefined() &&
                       (la.css_value.is_predefined() ? la.css_value.predef() == lb.css_value.predef()
                                                     : la.css_value.val() == lb.css_value.val() && la.css_value.units() == lb.css_value.units()) &&
                       la.css_value.calc() == lb.css_value.calc();
        return same_lh && a.get_font() == b.get_font() && a.get_white_space() == b.get_white_space() &&
               a.get_word_break() == b.get_word_break() && a.get_overflow_wrap() == b.get_overflow_wrap() &&
               a.get_text_transform() == b.get_text_transform();
    }
} // namespace

void yurba::html::el_text::compute_styles(bool /*recursive*/)
{
    run_on_renderers([](const std::shared_ptr<render_item>& ri) {
        ri->note_restyled();
        return true;
    });
    element::ptr el_parent = parent();
    // shared per parent style unless a relative inline ancestor puts offsets into it
    std::shared_ptr<document> doc = el_parent && !el_parent->m_text_css ? get_document() : nullptr;
    bool relative_inline = false;
    if(doc)
    {
        for(auto p = el_parent; p && p->css().get_display() == display_inline; p = p->parent())
        {
            if(p->css().get_position() == element_position_relative)
            {
                relative_inline = true;
                break;
            }
        }
    }
    const bool text_cache = doc && doc->style_cache_on() && !relative_inline;
    if(text_cache)
    {
        auto& cache = doc->text_style_cache();
        auto  it    = cache.find(&el_parent->css());
        if(it != cache.end() && it->second.first == el_parent->css_shared()) el_parent->m_text_css = it->second.second;
        if(!el_parent->m_text_css)
        {
            auto& by_fields = doc->text_style_by_fields();
            auto  f         = by_fields.find(text_fields_key(el_parent->css()));
            if(f != by_fields.end() && same_text_fields(*f->second, el_parent->css()))
            {
                el_parent->m_text_css                  = f->second;
                cache[&el_parent->css()]               = {el_parent->css_shared(), f->second};
            }
        }
    }
    // one element's pieces share a style; the parent drops it when restyled
#ifndef YURBA_HTML_NO_CSS_SHARE
    if(el_parent && el_parent->m_text_css)
#else
    if(false)
#endif
    {
        m_css.share(el_parent->m_text_css);
    } else
    {
        css_properties& css = m_css.reset();
        if(el_parent)
        {
            css.line_height_w() = el_parent->css().line_height();
            css.set_font(el_parent->css().get_font());
            css.set_font_metrics(el_parent->css().get_font_metrics());
            css.set_white_space(el_parent->css().get_white_space());
            css.set_text_breaks(el_parent->css().get_word_break(), el_parent->css().get_overflow_wrap());
            css.set_text_transform(el_parent->css().get_text_transform());
        }
        css.set_display(display_inline_text);
        css.set_float(float_none);

        element::ptr p = el_parent;
        while(p && p->css().get_display() == display_inline)
        {
            if(p->css().get_position() == element_position_relative)
            {
                css.set_offsets(p->css().get_offsets());
                css.set_position(element_position_relative);
                break;
            }
            p = p->parent();
        }
        if(p)
        {
            css.set_position(element_position_static);
        }
        if(el_parent) el_parent->m_text_css = m_css.shared();
        if(text_cache)
        {
            doc->text_style_cache()[&el_parent->css()] = {el_parent->css_shared(), m_css.shared()};
            doc->text_style_by_fields()[text_fields_key(el_parent->css())] = m_css.shared();
        }
    }

    if(css().get_text_transform() != text_transform_none)
    {
        m_transformed_text = m_text;
        m_use_transformed  = true;
        auto tt            = css().get_text_transform();
        if(tt == text_transform_full_width || tt == text_transform_full_size_kana)
        {
            std::u32string u = static_cast<const char32_t*>(utf8_to_utf32(m_transformed_text));
            for(auto& c : u)
            {
                if(tt == text_transform_full_width)
                {
                    if(c == ' ') c = 0x3000;
                    else if(c >= 0x21 && c <= 0x7E) c = c - 0x21 + 0xFF01;
                } else
                {
                    static const std::pair<char32_t, char32_t> kana[] = {
                        {0x3041, 0x3042}, {0x3043, 0x3044}, {0x3045, 0x3046}, {0x3047, 0x3048}, {0x3049, 0x304A},
                        {0x3063, 0x3064}, {0x3083, 0x3084}, {0x3085, 0x3086}, {0x3087, 0x3088}, {0x308E, 0x308F},
                        {0x3095, 0x304B}, {0x3096, 0x3051}, {0x30A1, 0x30A2}, {0x30A3, 0x30A4}, {0x30A5, 0x30A6},
                        {0x30A7, 0x30A8}, {0x30A9, 0x30AA}, {0x30C3, 0x30C4}, {0x30E3, 0x30E4}, {0x30E5, 0x30E6},
                        {0x30E7, 0x30E8}, {0x30EE, 0x30EF}, {0x30F5, 0x30AB}, {0x30F6, 0x30B1}, {0x31F0, 0x30AF},
                        {0x31F1, 0x30B7}, {0x31F2, 0x30B9}, {0x31F3, 0x30C8}, {0x31F4, 0x30CC}, {0x31F5, 0x30CF},
                        {0x31F6, 0x30D2}, {0x31F7, 0x30D5}, {0x31F8, 0x30D8}, {0x31F9, 0x30DB}, {0x31FA, 0x30E0},
                        {0x31FB, 0x30E9}, {0x31FC, 0x30EA}, {0x31FD, 0x30EB}, {0x31FE, 0x30EC}, {0x31FF, 0x30ED},
                        {0xFF67, 0xFF71}, {0xFF68, 0xFF72}, {0xFF69, 0xFF73}, {0xFF6A, 0xFF74}, {0xFF6B, 0xFF75},
                        {0xFF6C, 0xFF94}, {0xFF6D, 0xFF95}, {0xFF6E, 0xFF96}, {0xFF6F, 0xFF82}, {0x1B132, 0x3053},
                        {0x1B150, 0x3090}, {0x1B151, 0x3091}, {0x1B152, 0x3092}, {0x1B155, 0x30B3}, {0x1B164, 0x30F0},
                        {0x1B165, 0x30F1}, {0x1B166, 0x30F2}, {0x1B167, 0x30F3}};
                    for(const auto& k : kana)
                    {
                        if(c == k.first)
                        {
                            c = k.second;
                            break;
                        }
                    }
                }
            }
            m_transformed_text = utf32_to_utf8(u);
        } else if(tt == text_transform_capitalize && m_pieces)
        {
            // the container capitalizes only one word
            std::string out;
            size_t      done = 0;
            document_container::text_pieces(m_text, [&](size_t b, size_t e, bool space) {
                if(space) return;
                out.append(m_text, done, b - done);
                std::string word = m_text.substr(b, e - b);
                get_document()->container()->transform_text(word, tt);
                out += word;
                done = e;
            });
            out.append(m_text, done, std::string::npos);
            m_transformed_text = std::move(out);
        } else
        {
            get_document()->container()->transform_text(m_transformed_text, tt);
        }
    } else
    {
        m_use_transformed = false;
    }

    if(m_pieces)
    {
        // spaces, tabs and newlines are their own pieces
    } else if(is_white_space())
    {
        m_transformed_text = " ";
        m_use_transformed  = true;
    } else
    {
        if(m_text == "\t")
        {
            m_transformed_text = tab_spaces(el_parent);
            m_use_transformed  = true;
        }
        if(m_text == "\n" || m_text == "\r")
        {
            m_transformed_text = "";
            m_use_transformed  = true;
        }
    }

    // DirectWrite draws soft hyphens
    m_has_shy = display_text().contains("\xC2\xAD");
    if(m_has_shy) rare_w().m_shy_free_text = without_soft_hyphens(display_text(), 0, display_text().size());

    font_metrics fm;
    uint_ptr     font = 0;
    if(el_parent)
    {
        font = el_parent->css().get_font();
        fm   = el_parent->css().get_font_metrics();
    }
    if(is_break() || !font)
    {
        m_size.height = 0;
        m_size.width  = 0;
        m_width_font  = 0;
        m_width_valid = true;
    } else
    {
        m_size.height = fm.height;
        m_size.width  = 0;
        m_width_font  = font;
        m_width_valid = false;
    }
    m_draw_spaces = fm.draw_spaces;
}

void yurba::html::el_text::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                             const std::shared_ptr<render_item>& ri)
{
    auto*       line   = ri->as_text();
    const auto* pieces = line ? line->line_pieces() : nullptr;
    // a space between words isn't drawn, but its selection is
    const bool bare_space = !pieces && ri->is_white_space() && !m_draw_spaces;
    if((bare_space && !get_document()->has_selection() && !get_document()->find_marks(this)) || ri->m_clamp_hidden)
    {
        return;
    }

    position pos  = ri->pos();
    pos.x        += x;
    pos.y        += y;
    if(pieces)
    {
        // the pieces are tested one by one, rounded as their own items were
        position box  = pos;
        box.x        -= 1_px;
        box.y        -= 1_px;
        box.width    += 2_px;
        box.height   += 2_px;
        if(!box.does_intersect(clip)) return;
    } else
    {
        pos.round();
        if(!pos.does_intersect(clip)) return;
    }
    element::ptr el_parent = parent();
    if(!el_parent) return;
    uint_ptr font = el_parent->css().get_font();
    if(!font) return;
    document::ptr doc = get_document();

    web_color color     = el_parent->css().get_color();
    bool      invisible = false;
    if(doc->text_mask_mode())
    {
        color = web_color::black; // mask for background-clip: text
    } else
    {
        web_color fill = el_parent->css().get_text_fill_color();
        if(!fill.is_current_color) color = fill;
        // text with no fill may still have its outline drawn
        if(color.alpha == 0 && el_parent->css().get_text_stroke_width().val() <= 0)
        {
            if(!doc->has_selection()) return;
            invisible = true;
        }
    }

    // The page selection, painted as Chrome does: its background the height of the line under the selected text,
    // that text in the selection colour, and a space's width more where a selected line ends. Vertical text keeps
    // the overlay of document::draw_text_highlights.
    size_t    sel_start = 0, sel_end = 0;
    web_color sel_back, sel_text;
    bool selected = !doc->text_mask_mode() && el_parent->css().vertical_direction() == 0 &&
                    doc->selected_bytes(this, sel_start, sel_end);
    // the focused text field's own selection, in its value's text node
    if(!selected && el_parent->tag() == __tag_field_text_ && !doc->text_mask_mode())
    {
        auto* ctl = dynamic_cast<el_control*>(el_parent->parent().get());
        selected  = ctl && doc->focused().get() == ctl && ctl->selected_text_bytes(sel_start, sel_end);
        // or the whole field inside the page selection
        size_t a, b;
        if(!selected && ctl && doc->selected_bytes(ctl, a, b))
        {
            selected  = true;
            sel_start = 0;
            sel_end   = display_text().size();
        }
    }
    if(selected) doc->selection_colors(el_parent, sel_back, sel_text);
    auto*       container = doc->container();
    const auto* finds     = doc->text_mask_mode() || el_parent->css().vertical_direction() != 0 ? nullptr : doc->find_marks(this);
    // unit: what one item or piece draws, the bytes [begin, end) of the node's text, at upos (drawing coordinates);
    // doc_pos: the same box in document coordinates; last: nothing of this item follows it on the line
    // pass: 0 all, 1 the marks' backgrounds only, 2 the text only (pieces paint all their backgrounds first, so a
    // space's does not cover the edge of the glyph before it, as in Chrome)
    int  pass      = 0;
    auto draw_unit = [&](const std::string& unit, const position& upos, const position& doc_pos, const position& ellipsis_pos,
                         size_t begin, size_t end, bool white, bool shown, bool last, const std::shared_ptr<render_item>& placed) {
        // the marks on it, each a background and a text colour: find matches as Chrome's (yellow, the current one
        // orange, black text), then the selection over them
        struct mark
        {
            size_t    a, b; // bytes of the unit
            web_color back, text;
            bool      selection;
        };
        mark   marks[8];
        size_t count = 0;
        if(finds)
        {
            for(const auto& m : *finds)
            {
                const size_t lo = std::max(m.start, begin), hi = std::min(m.end, end);
                if(lo >= hi || count >= 7) continue;
                marks[count++] = {lo - begin, hi - begin, m.current ? web_color(0xFF, 0x96, 0x32) : web_color(0xFF, 0xFF, 0x00),
                                  web_color(0, 0, 0), false};
            }
        }
        const size_t sel_lo = std::max(sel_start, begin), sel_hi = std::min(sel_end, end);
        if(selected && sel_lo < sel_hi) marks[count++] = {sel_lo - begin, sel_hi - begin, sel_back, sel_text, true};
        if(!count)
        {
            if(shown && !invisible && pass != 1) draw_placed(hdc, unit, font, color, upos, ellipsis_pos, white, placed, el_parent->css());
            return;
        }
        auto x_at = [&](size_t off) {
            off = std::min(off, unit.size());
            if(off == 0) return 0_px;
            if(off >= unit.size()) return upos.width;
            return container->text_width(unit.substr(0, off).c_str(), font);
        };
        for(size_t i = 0; i < count && pass != 2; i++)
        {
            const mark& m   = marks[i];
            pixel_t     top = upos.y, bottom = upos.bottom();
            position    box(upos.x + x_at(m.a), top, std::max(x_at(m.b) - x_at(m.a), 0_px), 0_px);
            if(m.selection)
            {
                // the selection is as high as the line, and a selected line end a space wide
                pixel_t line_top, line_bottom;
                bool    line_last = false;
                if(line_extent(ri.get(), line_top, line_bottom, &line_last))
                {
                    top    = line_top + (upos.y - doc_pos.y);
                    bottom = line_bottom + (upos.y - doc_pos.y);
                }
                if(m.b + begin == end && sel_end > end && last && line_last && !(white && upos.width > 0_px))
                    box.width += container->text_width(" ", font);
            }
            box.y      = top;
            box.height = bottom - top;
            // snapped outwards to whole pixels, as Chrome's selection rectangles
            const float left = std::floor(static_cast<float>(box.x)), right = std::ceil(static_cast<float>(box.right()));
            box.x            = pixel_t(left);
            box.width        = pixel_t(right - left);
            if(box.width > 0_px && box.height > 0_px && m.back.alpha != 0)
            {
                background_layer layer;
                layer.border_box = box;
                layer.clip_box   = box;
                layer.origin_box = box;
                container->draw_solid_fill(hdc, layer, m.back);
            }
        }
        if(!shown || pass == 1) return;
        // the text: each part in the colour of the last mark over it, else its own (none: invisible text)
        size_t cuts[18];
        size_t ncuts = 0;
        cuts[ncuts++] = 0;
        cuts[ncuts++] = unit.size();
        for(size_t i = 0; i < count; i++)
        {
            cuts[ncuts++] = std::min(marks[i].a, unit.size());
            cuts[ncuts++] = std::min(marks[i].b, unit.size());
        }
        std::sort(cuts, cuts + ncuts);
        ncuts = std::unique(cuts, cuts + ncuts) - cuts;
        struct part
        {
            size_t    a, b;
            web_color text;
            bool      drawn;
        };
        part   parts[18];
        size_t nparts = 0;
        for(size_t i = 0; i + 1 < ncuts; i++)
        {
            web_color c     = color;
            bool      drawn = !invisible;
            for(size_t k = 0; k < count; k++)
            {
                if(marks[k].a <= cuts[i] && marks[k].b >= cuts[i + 1])
                {
                    c     = marks[k].text;
                    drawn = true;
                }
            }
            if(nparts && parts[nparts - 1].drawn == drawn && parts[nparts - 1].text == c) parts[nparts - 1].b = cuts[i + 1];
            else parts[nparts++] = {cuts[i], cuts[i + 1], c, drawn};
        }
        if(nparts == 1)
        {
            if(parts[0].drawn) draw_placed(hdc, unit, font, parts[0].text, upos, ellipsis_pos, white, placed, el_parent->css());
            return;
        }
        // clipped to each part's span, the first and last open to the side
        const pixel_t far  = 100000_px;
        const pixel_t ctop = upos.y - 2 * upos.height - 50_px;
        const pixel_t cht  = 5 * upos.height + 100_px;
        for(size_t i = 0; i < nparts; i++)
        {
            if(!parts[i].drawn) continue;
            const pixel_t left  = i == 0 ? upos.x - far : upos.x + x_at(parts[i].a);
            const pixel_t right = i + 1 == nparts ? upos.right() + far : upos.x + x_at(parts[i].b);
            container->set_clip(position(left, ctop, right - left, cht), border_radiuses());
            draw_placed(hdc, unit, font, parts[i].text, upos, ellipsis_pos, white, placed, el_parent->css());
            container->del_clip();
        }
    };

    if(pieces)
    {
        // each piece where its own item was, as that item drew it
        const bool collapsible = collapses_spaces();
        // the document position only matters to text-overflow
        pixel_t    unused;
        const bool ellipsis = get_ellipsis_limit(position(), position(), unused);
        const text_line_piece* last_piece = nullptr;
        for(const auto& p : *pieces)
        {
            if(!p.skip) last_piece = &p;
        }
        for(pass = selected || finds ? 1 : 0; pass <= 2; pass++)
        {
            for(const auto& p : *pieces)
            {
                if(p.skip) continue;
                const bool white = p.kind != render_text::piece_word && collapsible;
                if(white && !m_draw_spaces && !selected && !finds) continue;
                const position at    = line->line_piece_pos(p);
                position       ppos  = at;
                ppos.x              += x;
                ppos.y              += y;
                ppos.round();
                if(!ppos.does_intersect(clip)) continue;
                const position doc_at = ri->placement_of(at);
                draw_unit(line_piece_text(p), ppos, doc_at, ellipsis ? doc_at : at, p.begin, p.end, white,
                          !white || m_draw_spaces, &p == last_piece, nullptr);
            }
            if(pass == 0) break;
        }
        return;
    }
    std::string text;
    size_t      begin = 0, end = SIZE_MAX;
    if(auto* frag = ri->text_fragment())
    {
        text  = fragment_text(*frag, (frag->m_frag_flags & render_text::frag_show_hyphen) != 0);
        begin = frag->m_frag_begin;
        end   = frag->m_frag_end;
    } else
    {
        text = piece_text(ri.get());
        if(line && line->has_piece())
        {
            begin = line->m_piece_begin;
            end   = line->m_piece_end;
        }
    }
    if(end == SIZE_MAX) end = begin + text.size();
    draw_unit(text, pos, ri->get_placement(), ri->get_placement(), begin, end, ri->is_white_space(), !bare_space, true, ri);
}

bool yurba::html::el_text::line_extent(const render_item* ri, pixel_t& top, pixel_t& bottom, bool* last)
{
    if(!ri) return false;
    std::shared_ptr<render_item> p = ri->parent();
    while(p && dynamic_cast<render_item_inline*>(p.get())) p = p->parent();
    auto* ic = p ? dynamic_cast<render_item_inline_context*>(p.get()) : nullptr;
    if(!ic) return false;
    const position at   = ri->get_placement();
    const position base = ic->get_placement();
    const pixel_t  mid  = at.y + at.height / 2 - base.y;
    const auto&    lines = ic->line_boxes();
    auto found = [&](const line_box& lb) {
        top    = base.y + lb.top();
        bottom = base.y + lb.bottom();
        if(last) *last = lb.get_last_text_part().get() == ri;
        return true;
    };
    // the lines go down the page, but vertical-lr ones were mirrored: then the search falls back to a scan
    size_t lo = 0, hi = lines.size();
    while(lo < hi)
    {
        size_t m = (lo + hi) / 2;
        if(lines[m]->bottom() <= mid) lo = m + 1;
        else hi = m;
    }
    if(lo < lines.size() && mid >= lines[lo]->top() && mid < lines[lo]->bottom()) return found(*lines[lo]);
    for(const auto& lb : lines)
    {
        if(mid >= lb->top() && mid < lb->bottom()) return found(*lb);
    }
    return false;
}

void yurba::html::el_text::draw_placed(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color,
                                     const position& pos, const position& doc_pos, bool white,
                                     const std::shared_ptr<render_item>& ri, const css_properties& css) const
{
    pixel_t limit;
    if(get_ellipsis_limit(doc_pos, pos, limit))
    {
        if(pos.left() >= limit)
        {
            return;
        }
        // under a pixel of overflow is rounding
        if(pos.right() > limit + 1_px)
        {
            if(!white)
            {
                draw_with_ellipsis(hdc, text, font, color, pos, limit, css);
            }
            return;
        }
    }
    if(ri && ri->m_clamp_ellipsis)
    {
        pixel_t line_right;
        if(get_line_right(ri, pos, line_right))
        {
            auto*             container = get_document()->container();
            const std::string ellipsis  = "\xE2\x80\xA6"; // U+2026
            pixel_t           ew        = container->text_width(ellipsis.c_str(), font);
            if(pos.right() + ew <= line_right + 1_px)
            {
                draw_text_run(hdc, text, font, color, pos, css);
                position epos = pos;
                epos.x        = pos.right();
                epos.width    = ew;
                draw_text_run(hdc, ellipsis, font, color, epos, css);
            } else
            {
                draw_with_ellipsis(hdc, text, font, color, pos, line_right, css);
            }
            return;
        }
    }
    draw_text_run(hdc, text, font, color, pos, css);
}

// in drawing coordinates
bool yurba::html::el_text::get_line_right(const std::shared_ptr<render_item>& ri, const position& draw_pos,
                                       pixel_t& right) const
{
    element::ptr block = parent();
    while(block && (block->css().get_display() == display_inline || block->css().get_display() == display_inline_text))
    {
        block = block->parent();
    }
    if(!block) return false;
    position doc_pos   = ri->get_placement();
    position block_pos = block->get_placement();
    right              = block_pos.right() + (draw_pos.x - doc_pos.x);
    return true;
}

// limit is in drawing coordinates
bool yurba::html::el_text::get_ellipsis_limit(const position& doc_pos, const position& draw_pos, pixel_t& limit) const
{
    element::ptr block = parent();
    while(block && (block->css().get_display() == display_inline || block->css().get_display() == display_inline_text))
    {
        block = block->parent();
    }
    if(!block || block->css().get_text_overflow() != text_overflow_ellipsis ||
       block->css().get_overflow() == overflow_visible)
    {
        return false;
    }
    // placement is in document coordinates
    position block_pos = block->get_placement();
    limit              = block_pos.right() + (draw_pos.x - doc_pos.x);
    return true;
}

namespace yurba::html
{
    // vertical text is laid out horizontally and drawn turned; false when nothing is upright
    bool draw_vertical_text(document_container* container, uint_ptr hdc, const std::string& text, uint_ptr font,
                            web_color color, const position& pos, const css_properties& css);
}

// drawn last to first so the first is on top; blur sigma is half the radius
void yurba::html::el_text::draw_text_run(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color,
                                      const position& pos, const css_properties& css) const
{
    auto* container = get_document()->container();
    if(!get_document()->text_mask_mode())
    {
        const auto& shadows = css.get_text_shadows();
        for(auto it = shadows.rbegin(); it != shadows.rend(); ++it)
        {
            position shifted = pos;
            shifted.x += it->x.calc_percent(0_px);
            shifted.y += it->y.calc_percent(0_px);
            pixel_t blur = it->blur.calc_percent(0_px);
            if(blur <= 0_px)
            {
                container->draw_text(hdc, text.c_str(), font, it->color, shifted);
                continue;
            }
            css_filter_function fn;
            fn.kind = css_filter_function::k_blur;
            fn.blur = css_length(static_cast<float>(blur.value()) / 2, css_units_px);
            css_filter filter = {fn};
            position bounds = shifted;
            bounds.x       -= blur * 3_px;
            bounds.y       -= blur * 3_px;
            bounds.width   += blur * 6_px;
            bounds.height  += blur * 6_px;
            // The shadow is the text, font, colour and blur and nothing else, so the container may keep it: the time
            // over YouTube's player was blurred again on every repaint of the controls. The key only spreads the
            // entries; the version says what is drawn.
            uint64_t version = std::hash<std::string>()(text);
            auto     mix     = [&version](uint64_t v) { version = (version ^ v) * 1099511628211ull; };
            mix(static_cast<uint64_t>(font));
            mix((uint64_t(it->color.red) << 24) | (uint64_t(it->color.green) << 16) | (uint64_t(it->color.blue) << 8) | it->color.alpha);
            float    fb = static_cast<float>(blur);
            uint32_t bb = 0;
            memcpy(&bb, &fb, sizeof(bb));
            mix(bb);
            if(!version) version = 1;
            const void* key   = reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(this) ^ (version & 0xfff0));
            filter_draw draw  = filter_draw_clip;
            uint_ptr    layer = container->push_filter(hdc, filter, bounds, key, version, draw);
            if(draw != filter_draw_none)
            {
                container->draw_text(layer, text.c_str(), font, it->color, shifted);
            }
            container->pop_filter(hdc, layer);
        }
    }
    if(get_document()->print_economy() && css.get_print_color_adjust() != print_color_adjust_exact)
    {
        int dr = 255 - color.red, dg = 255 - color.green, db = 255 - color.blue;
        if(dr * dr + dg * dg + db * db <= 65025)
        {
            float r = color.red / 255.0f, g = color.green / 255.0f, b = color.blue / 255.0f;
            float v = std::max(r, std::max(g, b));
            float k = v == 0 ? 0 : std::max(0.0f, (v - 0.33f) / v);
            color.red   = (byte) (r * k * 255.99f);
            color.green = (byte) (g * k * 255.99f);
            color.blue  = (byte) (b * k * 255.99f);
        }
    }
    if(css.vertical_direction() > 0 && css.get_writing_mode() != writing_mode_sideways_rl &&
       css.get_text_orientation() < text_orientation_sideways)
    {
        bool turned = css.turned() != 0;
        if(!turned)
        {
            auto par = parent();
            auto ri  = par ? par->get_render_item() : nullptr;
            turned   = ri && ri->vertical_flow() != 0;
        }
        if(turned && draw_vertical_text(container, hdc, text, font, color, pos, css)) return;
    }
    if(color.alpha != 0) container->draw_text(hdc, text.c_str(), font, color, pos);
    const css_length& stroke = css.get_text_stroke_width();
    if(!stroke.is_predefined() && stroke.val() > 0 && !get_document()->text_mask_mode())
    {
        web_color line = css.get_text_stroke_color();
        if(line.is_current_color) line = css.get_color();
        pixel_t width = get_document()->to_pixels(stroke, css.get_font_metrics(), 0_px);
        if(line.alpha != 0 && width > 0_px) container->draw_text_stroke(hdc, text.c_str(), font, line, width, pos);
    }
}

void yurba::html::el_text::draw_with_ellipsis(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color,
                                           const position& pos, pixel_t limit, const css_properties& css) const
{
    auto*             container = get_document()->container();
    const std::string ellipsis  = "\xE2\x80\xA6"; // U+2026
    pixel_t           available = limit - pos.x - container->text_width(ellipsis.c_str(), font);

    std::vector<size_t> boundaries;
    for(size_t i = 1; i <= text.size(); i++)
    {
        if(i == text.size() || (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) boundaries.push_back(i);
    }
    size_t lo = 0, hi = boundaries.size();
    while(lo < hi)
    {
        size_t mid = (lo + hi + 1) / 2;
        if(container->text_width(text.substr(0, boundaries[mid - 1]).c_str(), font) <= available)
        {
            lo = mid;
        } else
        {
            hi = mid - 1;
        }
    }
    std::string truncated = (lo ? text.substr(0, boundaries[lo - 1]) : std::string()) + ellipsis;
    draw_text_run(hdc, truncated, font, color, pos, css);
}

std::string yurba::html::el_text::dump_get_name()
{
    return "text: \"" + get_escaped_string(m_text) + "\"";
}

std::vector<std::tuple<std::string, std::string>> yurba::html::el_text::dump_get_attrs()
{
    return {};
}

namespace
{
    struct code_point
    {
        char32_t c;
        size_t   pos; // byte offset
        size_t   len;
    };

    std::vector<code_point> decode_utf8(const std::string& s)
    {
        std::vector<code_point> out;
        for(size_t i = 0; i < s.size();)
        {
            unsigned char b   = static_cast<unsigned char>(s[i]);
            size_t        len = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
            if(i + len > s.size()) len = 1;
            char32_t c = len == 1 ? b : len == 2 ? (b & 0x1F) : len == 3 ? (b & 0x0F) : (b & 0x07);
            for(size_t k = 1; k < len; k++) c = (c << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
            out.push_back({c, i, len});
            i += len;
        }
        return out;
    }

    char32_t lower(char32_t c)
    {
        if(c >= 'A' && c <= 'Z') return c + 32;
        if(c >= 0x410 && c <= 0x42F) return c + 0x20;
        if(c == 0x401) return 0x451; // Ё
        if(c == 0x406) return 0x456; // І
        if(c == 0x407) return 0x457; // Ї
        if(c == 0x404) return 0x454; // Є
        return c;
    }

    enum letter_class
    {
        lc_none,
        lc_vowel,
        lc_consonant,
        lc_sign, // й ь ъ
    };

    letter_class classify(char32_t c)
    {
        c = lower(c);
        if(c >= 'a' && c <= 'z')
        {
            return std::u32string_view(U"aeiouy").find(c) != std::u32string_view::npos ? lc_vowel : lc_consonant;
        }
        if((c >= 0x430 && c <= 0x44F) || c == 0x451 || c == 0x456 || c == 0x457 || c == 0x454)
        {
            if(c == 0x439 || c == 0x44C || c == 0x44A) return lc_sign;
            static const std::u32string_view vowels = U"аеёиоуыэюяіїє";
            return vowels.find(c) != std::u32string_view::npos ? lc_vowel : lc_consonant;
        }
        return lc_none;
    }

    // P. Khmelev's rules for Russian, also used for Latin; outputs letter indexes a break goes before
    void hyphenation_points(const std::vector<code_point>& cps, std::vector<size_t>& out)
    {
        size_t n = cps.size();
        if(n < 5) return;
        std::vector<letter_class> k(n);
        for(size_t i = 0; i < n; i++)
        {
            k[i] = classify(cps[i].c);
            if(k[i] == lc_none) return;
        }
        auto is      = [&](size_t i, letter_class c) { return i < n && k[i] == c; };
        auto digraph = [&](size_t i) {
            char32_t a = lower(cps[i - 1].c), b = lower(cps[i].c);
            static const char* const pairs[] = {"ch", "sh", "th", "ph", "wh", "gh", "ck", "qu"};
            for(const char* p : pairs)
            {
                if(a == (char32_t) p[0] && b == (char32_t) p[1]) return true;
            }
            return false;
        };
        for(size_t i = 2; i + 2 <= n; i++)
        {
            bool b = false;
            // (й|ь|ъ)(any any)
            b = b || (is(i - 1, lc_sign) && i + 1 < n);
            // (vowel)(vowel any), Cyrillic only
            b = b || (is(i - 1, lc_vowel) && is(i, lc_vowel) && i + 1 < n && cps[i].c >= 0x400);
            // (vowel consonant)(consonant vowel)
            b = b || (is(i - 2, lc_vowel) && is(i - 1, lc_consonant) && is(i, lc_consonant) && is(i + 1, lc_vowel));
            // (consonant vowel)(consonant vowel)
            b = b || (is(i - 2, lc_consonant) && is(i - 1, lc_vowel) && is(i, lc_consonant) && is(i + 1, lc_vowel));
            // (vowel consonant)(consonant consonant vowel)
            b = b || (is(i - 2, lc_vowel) && is(i - 1, lc_consonant) && is(i, lc_consonant) && is(i + 1, lc_consonant) &&
                      is(i + 2, lc_vowel));
            // (vowel consonant consonant)(consonant consonant vowel)
            b = b || (i >= 3 && is(i - 3, lc_vowel) && is(i - 2, lc_consonant) && is(i - 1, lc_consonant) &&
                      is(i, lc_consonant) && is(i + 1, lc_consonant) && is(i + 2, lc_vowel));
            // A sign letter can't start a line, and digraphs aren't split.
            if(b && (k[i] == lc_sign || digraph(i))) b = false;
            if(b) out.push_back(i);
        }
    }

    bool extends(char32_t c)
    {
        return (c >= 0x300 && c <= 0x36F) || (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x1DC0 && c <= 0x1DFF) ||
               (c >= 0x20D0 && c <= 0x20FF) || (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0xFE00 && c <= 0xFE0F) ||
               c == 0x200D || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0100 && c <= 0xE01EF);
    }

    std::string element_lang(yurba::html::element::ptr el)
    {
        for(; el; el = el->parent())
        {
            if(const char* lang = el->get_attr("lang")) return yurba::html::lowcase(lang);
        }
        return {};
    }

    bool hyphenation_language(const std::string& lang)
    {
        for(const char* l : {"ru", "uk", "be", "en"})
        {
            size_t len = strlen(l);
            if(lang.compare(0, len, l) == 0 && (lang.size() == len || lang[len] == '-')) return true;
        }
        return false;
    }
} // namespace

yurba::html::line_break_options yurba::html::el_text::break_options(const element* par)
{
    line_break_options opt;
    if(!par) return opt;
    opt.line_break = par->css().get_line_break();
    opt.word_break = par->css().get_word_break();
    std::string lang;
    for(auto el = par; el; el = el->parent().get())
    {
        if(const char* l = el->get_attr("lang"))
        {
            lang = lowcase(l);
            break;
        }
    }
    opt.cjk = lang.starts_with("ja") || lang.starts_with("zh");
    return opt;
}

const std::vector<uint8_t>& yurba::html::el_text::line_breaks() const
{
    const std::string&       text = display_text();
    const line_break_options opt  = break_options(parent().get());
    char key[96];
    snprintf(key, sizeof(key), "%p %zu %d %d %d %08x", (const void*) text.data(), text.size(), opt.line_break, opt.word_break,
             opt.cjk ? 1 : 0, (unsigned) std::hash<std::string_view>()(std::string_view(text).substr(0, 256)));
    if(m_breaks_key == key && m_breaks.size() == text.size() + 1) return m_breaks;
    m_breaks_key = key;
    std::u32string      cps;
    std::vector<size_t> offsets;
    cps.reserve(text.size());
    offsets.reserve(text.size());
    for(const auto& cp : decode_utf8(text))
    {
        cps.push_back(cp.c);
        offsets.push_back(cp.pos);
    }
    std::vector<uint8_t> out;
    yurba::html::line_breaks(cps, out, opt);
    m_breaks.assign(text.size() + 1, lb_no_break);
    for(size_t k = 0; k < cps.size(); k++) m_breaks[offsets[k]] = out[k];
    m_breaks[text.size()] = lb_mandatory;
    return m_breaks;
}

void yurba::html::el_text::add_render_items(const std::shared_ptr<render_item>& parent_ri)
{
    // empty text nodes get no box, so they don't add a line
    if(m_text.empty()) return;
    auto ri = create_render_item(parent_ri);
    if(!ri) return;
    const std::string& text = display_text();
    if(!m_pieces || !dynamic_cast<render_text*>(ri.get()))
    {
        if(!dynamic_cast<render_text*>(ri.get()) || is_white_space() || is_break())
        {
            parent_ri->add_child(ri);
            return;
        }
        add_word_items(parent_ri, ri, 0, text.size());
        return;
    }
    struct span
    {
        size_t b, e;
        bool   space;
    };
    std::vector<span> spans;
    document_container::text_pieces(text, [&](size_t b, size_t e, bool space) { spans.push_back({b, e, space}); });
    // one piece stays as long as the text; more are joined into line items. White space alone is often on no line.
    const bool scratch = spans.size() > 1 && !is_white_space();
    if(scratch)
    {
        ri = render_text::new_piece(shared_from_this());
        ri->parent(parent_ri);
    }
    bool first = true;
    for(const auto& [b, e, space] : spans)
    {
        std::shared_ptr<render_item> item = ri;
        if(!first)
        {
            item = scratch ? render_text::new_piece(shared_from_this()) : new_render<render_text>(shared_from_this());
            item->parent(parent_ri);
        }
        first            = false;
        auto* t          = item->as_text();
        t->m_piece_begin = b;
        t->m_piece_end   = e;
        char c           = text[b];
        t->m_piece       = !space      ? render_text::piece_word
                           : c == '\t' ? render_text::piece_tab
                           : c == '\n' ? render_text::piece_newline
                                       : render_text::piece_space;
        if(space) parent_ri->add_child(item);
        else add_word_items(parent_ri, item, b, e, scratch);
    }
}

namespace
{
    // the last character an item puts on the line; 0: a space, a line break or a box; none: nothing of the line's
    std::optional<char32_t> last_character(const std::shared_ptr<yurba::html::render_item>& ri)
    {
        using namespace yurba::html;
        const auto& css = ri->src_el()->css();
        if(css.get_display() == display_none || css.get_float() != float_none ||
           is_one_of(css.get_position(), element_position_absolute, element_position_fixed))
        {
            return std::nullopt;
        }
        if(ri->is_break() || ri->is_space()) return 0;
        if(auto* text = dynamic_cast<el_text*>(ri->src_el().get()))
        {
            auto*             piece = ri->as_text();
            const std::string s     = piece && piece->has_piece() ? text->piece_text(ri.get()) : text->display_text();
            if(s.empty()) return std::nullopt;
            int at = (int) s.size();
            prev_utf8_char(s, at);
            return read_utf8_char(s, at);
        }
        if(css.get_display() != display_inline || ri->src_el()->is_replaced()) return 0;
        for(auto it = ri->children().rbegin(); it != ri->children().rend(); ++it)
        {
            if(auto c = last_character(*it)) return c;
        }
        return std::nullopt;
    }

    // the character right before the next item of box, through the starts of inline boxes; 0: none
    char32_t character_before(const std::shared_ptr<yurba::html::render_item>& box)
    {
        std::shared_ptr<yurba::html::render_item> child;
        for(auto up = box; up; child = up, up = up->parent())
        {
            for(auto it = up->children().rbegin(); it != up->children().rend(); ++it)
            {
                if(*it == child) continue;
                if(auto c = last_character(*it)) return *c;
            }
            if(up->src_el()->css().get_display() != yurba::html::display_inline) break;
        }
        return 0;
    }
} // namespace

void yurba::html::el_text::add_word_items(const std::shared_ptr<render_item>& parent_ri, std::shared_ptr<render_item> ri,
                                       size_t begin, size_t end, bool scratch)
{
    auto               par   = parent();
    const std::string& text  = display_text();
    auto*              first = dynamic_cast<render_text*>(ri.get());
    if(!first || !par || end - begin < 2)
    {
        parent_ri->add_child(ri);
        return;
    }
    const auto& pcss = par->css();
    white_space ws   = pcss.get_white_space();
    if(ws == white_space_nowrap || ws == white_space_pre)
    {
        parent_ri->add_child(ri);
        return;
    }

    enum
    {
        k_break  = 0, // a break opportunity
        k_hyphen = 1, // hyphenation point, hyphen at the end of the line
        k_glue   = 2, // only if the word doesn't fit in a line
    };
    std::map<size_t, int> points; // byte offset of the break -> kind, strongest wins
    auto                  add = [&](size_t at, int kind) {
        if(at <= begin || at >= end) return;
        auto it = points.find(at);
        if(it == points.end() || kind < it->second) points[at] = kind;
    };
    std::vector<code_point> cps     = decode_utf8(text.substr(begin, end - begin));
    for(auto& cp : cps) cp.pos += begin;
    int                     hyphens = pcss.get_hyphens();
    bool                    has_shy = false;
    for(const auto& cp : cps)
    {
        if(cp.c == 0xAD)
        {
            has_shy = true;
            if(hyphens != hyphens_none) add(cp.pos + cp.len, k_hyphen);
        }
    }
    if(hyphens == hyphens_auto && !has_shy && cps.size() >= 5 && hyphenation_language(element_lang(par)))
    {
        std::vector<size_t> at;
        hyphenation_points(cps, at);
        for(size_t i : at) add(cps[i].pos, k_hyphen);
    }
    // UAX #14 break opportunities inside a word
    {
        const std::vector<uint8_t>& breaks = line_breaks();
        for(size_t i = 1; i < cps.size(); i++)
        {
            if(cps[i - 1].c == 0xAD) continue;
            size_t at = cps[i].pos;
            if(at < breaks.size() && breaks[at] != lb_no_break) add(at, k_break);
        }
        // A hyphen that starts the text ends the word before it ("<a>ten</a>-year"): the break after it is there only
        // with that word in view (LB20a, and a number after a minus sign).
        if(begin == 0 && cps.size() > 1 && is_one_of((int) cps[0].c, '-', 0x2010) && !points.contains(cps[1].pos))
        {
            if(const char32_t before = character_before(parent_ri))
            {
                std::u32string around(1, before);
                for(size_t i = 0; i < cps.size() && i < 4; i++) around.push_back(cps[i].c);
                std::vector<uint8_t> out;
                yurba::html::line_breaks(around, out, break_options(par.get()));
                if(out[2] != lb_no_break) add(cps[1].pos, k_break);
            }
        }
    }
    // overflow-wrap only splits a word that doesn't fit on a line
    if(pcss.get_word_break() == word_break_break_all)
    {
        for(size_t i = 1; i < cps.size(); i++)
        {
            if(extends(cps[i].c) || cps[i - 1].c == 0x200D) continue;
            add(cps[i].pos, k_break);
        }
    }
    // a soft hyphen that ends the text shows its hyphen when it ends the block's last line, as in Chrome
    const bool trailing_shy = hyphens != hyphens_none && !cps.empty() && cps.back().c == 0xAD;
    if(points.empty() && !trailing_shy)
    {
        parent_ri->add_child(ri);
        return;
    }

    size_t                       from      = begin;
    int                          next_glue = render_text::frag_none;
    render_text*                 run_start = nullptr; // first fragment of the glued ones
    std::shared_ptr<render_text> frag      = std::static_pointer_cast<render_text>(ri);
    auto                         emit      = [&](size_t to, int flags) {
        if(!frag)
        {
            frag = scratch ? render_text::new_piece(shared_from_this()) : new_render<render_text>(shared_from_this());
            frag->parent(parent_ri);
            frag->m_piece_begin = first->m_piece_begin;
            frag->m_piece_end   = first->m_piece_end;
            frag->m_piece       = first->m_piece;
        }
        frag->m_frag_begin = from;
        frag->m_frag_end   = to;
        frag->m_frag_flags = static_cast<uint8_t>(flags | next_glue);
        if(next_glue && run_start)
        {
            run_start->add_glue(frag);
        } else
        {
            run_start = frag.get();
        }
        parent_ri->add_child(frag);
        frag.reset();
        from = to;
    };
    for(const auto& p : points)
    {
        emit(p.first, p.second == k_hyphen ? render_text::frag_hyphen : render_text::frag_none);
        next_glue = p.second == k_glue ? render_text::frag_glue : render_text::frag_none;
    }
    emit(end, trailing_shy ? render_text::frag_hyphen : render_text::frag_none);
}

std::string yurba::html::el_text::fragment_text(const render_text& frag, bool with_hyphen) const
{
    const std::string& text  = display_text();
    size_t             begin = std::min(frag.m_frag_begin, text.size());
    size_t             end   = std::min(frag.m_frag_end, text.size());
    std::string        ret   = without_soft_hyphens(text, begin, end);
    if(with_hyphen)
    {
        auto par = parent();
        if(par && !par->css().get_hyphenate_character().empty())
        {
            ret += par->css().get_hyphenate_character();
        } else
        {
            ret += "-";
        }
    }
    return ret;
}

void yurba::html::el_text::measure_fragment(render_text& frag) const
{
    auto     par  = parent();
    uint_ptr font = par ? par->css().get_font() : 0;
    if(!font)
    {
        frag.m_frag_size    = size(0_px, 0_px);
        frag.m_hyphen_width = 0_px;
        return;
    }
    auto* container         = get_document()->container();
    frag.m_frag_size.height = par->css().get_font_metrics().height;
    frag.m_frag_size.width  = container->text_width(fragment_text(frag, false).c_str(), font);
    used_extent(&frag, fragment_text(frag, false), font, frag.m_frag_size);
    frag.m_hyphen_width     = 0_px;
    if(frag.m_frag_flags & render_text::frag_hyphen)
    {
        const std::string& hc = par->css().get_hyphenate_character();
        frag.m_hyphen_width   = container->text_width(hc.empty() ? "-" : hc.c_str(), font);
    }
}

bool yurba::html::el_text::wraps_anywhere() const
{
    auto par = parent();
    if(!par || is_white_space() || is_break()) return false;
    const auto& css = par->css();
    if(css.get_white_space() == white_space_nowrap || css.get_white_space() == white_space_pre) return false;
    return css.get_overflow_wrap() == overflow_wrap_anywhere || css.get_overflow_wrap() == overflow_wrap_break_word ||
           css.get_word_break() == word_break_break_word;
}

yurba::html::pixel_t yurba::html::el_text::widest_character_width() const
{
    auto     par  = parent();
    uint_ptr font = par ? par->css().get_font() : 0;
    if(!font) return 0_px;
    auto*                   container = get_document()->container();
    const std::string&      text      = display_text();
    std::vector<code_point> cps       = decode_utf8(text);
    pixel_t                 widest    = 0_px;
    size_t                  start     = 0;
    for(size_t i = 1; i <= cps.size(); i++)
    {
        if(i < cps.size() && (extends(cps[i].c) || cps[i - 1].c == 0x200D)) continue;
        size_t end = i < cps.size() ? cps[i].pos : text.size();
        widest     = std::max(widest, container->text_width(text.substr(start, end - start).c_str(), font));
        start      = end;
    }
    return widest;
}

// overflow-wrap: break-word doesn't shrink the min-content width; anywhere does
bool yurba::html::el_text::wraps_in_min_content() const
{
    auto par = parent();
    if(!par || !wraps_anywhere()) return false;
    const auto& css = par->css();
    return css.get_overflow_wrap() == overflow_wrap_anywhere || css.get_word_break() == word_break_break_word;
}

std::string yurba::html::el_text::piece_text(const render_item* ri) const
{
    auto* t = ri ? const_cast<render_item*>(ri)->as_text() : nullptr;
    if(!t || !t->has_piece()) return m_has_shy ? rare().m_shy_free_text : display_text();
    return piece_text(t->m_piece, t->m_piece_begin, t->m_piece_end, ri->is_white_space());
}

std::string yurba::html::el_text::piece_text(int kind, size_t begin, size_t end, bool white) const
{
    switch(kind)
    {
    case render_text::piece_newline:
        return white ? " " : std::string();
    case render_text::piece_tab:
        {
            if(white) return " ";
            return tab_spaces(parent());
        }
    case render_text::piece_space:
        {
            if(white) return " ";
            const std::string& text = display_text();
            size_t             b    = std::min(begin, text.size());
            if(b < text.size() && text[b] == '\r') return std::string();
            return text.substr(b, std::min(end, text.size()) - b);
        }
    default:
        break;
    }
    const std::string& text = display_text();
    size_t             b    = std::min(begin, text.size());
    size_t             e    = std::min(end, text.size());
    return without_soft_hyphens(text, b, e);
}

std::string yurba::html::el_text::line_piece_text(const text_line_piece& p) const
{
    // a word part has no hyphen: parts that may show one aren't joined
    if(p.part) return without_soft_hyphens(display_text(), std::min<size_t>(p.begin, display_text().size()),
                                           std::min<size_t>(p.end, display_text().size()));
    return piece_text(p.kind, p.begin, p.end, p.kind != render_text::piece_word && collapses_spaces());
}

// render_item::is_white_space of a space piece
bool yurba::html::el_text::collapses_spaces() const
{
    white_space ws = css().get_white_space();
    return ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line;
}

void yurba::html::el_text::piece_size(const std::shared_ptr<render_item>& ri, size& sz)
{
    auto* t = ri ? ri->as_text() : nullptr;
    if(!t || !t->has_piece())
    {
        get_content_size(sz, 0_px);
        if(t && m_width_font) used_extent(t, m_has_shy ? rare().m_shy_free_text : display_text(), m_width_font, sz);
        return;
    }
    const auto& own  = css();
    uint_ptr    font = own.get_font();
    if(!font || ri->is_break())
    {
        sz = size(0_px, 0_px);
        return;
    }
    if(t->m_piece_font != font)
    {
        t->m_piece_width = get_document()->container()->text_width(piece_text(ri.get()).c_str(), font);
        t->m_piece_font  = font;
    }
    sz.width  = t->m_piece_width;
    sz.height = own.get_font_metrics().height;
    used_extent(t, piece_text(ri.get()), font, sz);
}

// line-height: normal makes room for the fallback fonts the text uses (Blink's "used fonts")
void yurba::html::el_text::used_extent(render_text* t, const std::string& text, uint_ptr font, size& sz) const
{
    t->m_extra_above = 0_px;
    auto par = parent();
    if(!par || !par->css().line_height().css_value.is_predefined() || text.empty()) return;
    // the container answers ASCII its primary font has at once
    pixel_t a = 0_px, d = 0_px;
    if(!get_document()->container()->text_used_extent(text.c_str(), font, a, d)) return;
    const font_metrics& fm = par->css().get_font_metrics();
    const pixel_t above = std::max(0_px, a - fm.ascent), below = std::max(0_px, d - fm.descent);
    t->m_extra_above = above;
    sz.height += above + below;
}

bool yurba::html::el_text::wraps_anywhere(const render_item* ri) const
{
    auto* t = ri ? const_cast<render_item*>(ri)->as_text() : nullptr;
    if(!t || !t->has_piece()) return wraps_anywhere();
    if(t->m_piece != render_text::piece_word) return false;
    const auto& css = this->css();
    if(css.get_white_space() == white_space_nowrap || css.get_white_space() == white_space_pre) return false;
    return css.get_overflow_wrap() == overflow_wrap_anywhere || css.get_overflow_wrap() == overflow_wrap_break_word ||
           css.get_word_break() == word_break_break_word;
}

bool yurba::html::el_text::wraps_in_min_content(const render_item* ri) const
{
    if(!wraps_anywhere(ri)) return false;
    const auto& css = this->css();
    return css.get_overflow_wrap() == overflow_wrap_anywhere || css.get_word_break() == word_break_break_word;
}

yurba::html::pixel_t yurba::html::el_text::widest_character_width(const render_item* ri) const
{
    auto* t = ri ? const_cast<render_item*>(ri)->as_text() : nullptr;
    if(!t || !t->has_piece()) return widest_character_width();
    auto     par  = parent();
    uint_ptr font = par ? par->css().get_font() : 0;
    if(!font) return 0_px;
    auto*                   container = get_document()->container();
    const std::string       text      = piece_text(ri);
    std::vector<code_point> cps       = decode_utf8(text);
    pixel_t                 widest    = 0_px;
    size_t                  start     = 0;
    for(size_t i = 1; i <= cps.size(); i++)
    {
        if(i < cps.size() && (extends(cps[i].c) || cps[i - 1].c == 0x200D)) continue;
        size_t end = i < cps.size() ? cps[i].pos : text.size();
        widest     = std::max(widest, container->text_width(text.substr(start, end - start).c_str(), font));
        start      = end;
    }
    return widest;
}

void yurba::html::el_text::split_for_overflow(const std::shared_ptr<render_item>& ri, pixel_t width)
{
    auto* first  = dynamic_cast<render_text*>(ri.get());
    auto  parent_ri = ri->parent();
    if(!first || first->is_fragment() || !parent_ri) return;
    const std::string& all   = display_text();
    size_t             base  = first->has_piece() ? std::min(first->m_piece_begin, all.size()) : 0;
    size_t             limit = first->has_piece() ? std::min(first->m_piece_end, all.size()) : all.size();
    const std::string  text  = all.substr(base, limit - base);
    std::vector<code_point> cps = decode_utf8(text);
    std::vector<size_t>     at;
    // line-wide fragments, not one render item per character; summed widths are approximate
    auto     par       = parent();
    uint_ptr font      = par ? par->css().get_font() : 0;
    auto*    container = get_document()->container();
    const size_t stride = cps.size() > 16384 ? 8 : 1;
    size_t       since  = 0, start = 0;
    pixel_t      line   = 0_px;
    for(size_t i = 1; i <= cps.size(); i++)
    {
        if(i < cps.size() && (extends(cps[i].c) || cps[i - 1].c == 0x200D)) continue;
        if(++since < stride && i < cps.size()) continue;
        since                = 0;
        const size_t  end    = i < cps.size() ? cps[i].pos : text.size();
        const pixel_t w      = font ? container->text_width(text.substr(start, end - start).c_str(), font) : 0_px;
        if(start > 0 && line + w > width)
        {
            at.push_back(base + start);
            line = 0_px;
        }
        line += w;
        start = end;
    }
    first->m_split_width = width;
    if(at.empty()) return;
    auto& siblings = parent_ri->children();
    auto  it       = std::find(siblings.begin(), siblings.end(), ri);
    if(it == siblings.end()) return;
    ++it;
    first->m_frag_begin     = base;
    first->m_frag_end       = at.front();
    first->m_frag_flags     = render_text::frag_none;
    first->m_overflow_split = true;
    for(size_t k = 0; k < at.size(); k++)
    {
        auto frag          = new_render<render_text>(shared_from_this());
        frag->parent(parent_ri);
        frag->m_frag_begin = at[k];
        frag->m_frag_end   = k + 1 < at.size() ? at[k + 1] : limit;
        frag->m_piece_begin = first->m_piece_begin;
        frag->m_piece_end   = first->m_piece_end;
        frag->m_piece       = first->m_piece;
        frag->m_frag_flags = render_text::frag_glue;
        first->add_glue(frag);
        frag->init();
        siblings.insert(it, frag);
    }
}

void yurba::html::el_text::join_overflow_split(const std::shared_ptr<render_item>& ri)
{
    auto* first     = dynamic_cast<render_text*>(ri.get());
    auto  parent_ri = ri->parent();
    if(!first || !first->m_overflow_split || !parent_ri) return;
    auto& siblings = parent_ri->children();
    for(const auto& weak : first->glue_next())
    {
        if(auto frag = weak.lock())
        {
            auto it = std::find(siblings.begin(), siblings.end(), std::static_pointer_cast<render_item>(frag));
            if(it != siblings.end()) siblings.erase(it);
        }
    }
    first->clear_glue();
    prune_renders();
    first->m_frag_begin     = 0;
    first->m_frag_end       = std::string::npos;
    first->m_frag_flags     = render_text::frag_none;
    first->m_overflow_split = false;
}

namespace
{
    // roughly UAX #50 Vertical_Orientation U and Tu
    bool upright_in_vertical(char32_t c)
    {
        if(c < 0x1100) return c == 0xA7 || c == 0xA9 || c == 0xAE || c == 0xB1 || c == 0xBC || c == 0xBD || c == 0xBE ||
                              c == 0xD7 || c == 0xF7;
        if(c <= 0x11FF) return true; // Hangul Jamo
        if((c >= 0x3008 && c <= 0x3011) || (c >= 0x3014 && c <= 0x301F) || c == 0x3030 || c == 0x30A0 || c == 0x30FC)
            return false;
        if(c >= 0x2E80 && c <= 0xA4CF) return true; // CJK radicals .. Yi
        if(c >= 0xA960 && c <= 0xA97F) return true;
        if(c >= 0xAC00 && c <= 0xD7FF) return true; // Hangul
        if(c >= 0xE000 && c <= 0xFAFF) return true; // private use, CJK compatibility
        if(c >= 0xFE10 && c <= 0xFE1F) return true;
        if(c >= 0xFE30 && c <= 0xFE4F) return true;
        if(c >= 0xFF00 && c <= 0xFFEF)
        {
            if(c == 0xFF08 || c == 0xFF09 || c == 0xFF0D || c == 0xFF1A || c == 0xFF1B || (c >= 0xFF1C && c <= 0xFF1E) ||
               c == 0xFF3B || c == 0xFF3D || c == 0xFF3F || (c >= 0xFF5B && c <= 0xFF60) || c == 0xFFE3)
                return false;
            return c <= 0xFF60 || c >= 0xFFE0;
        }
        if(c >= 0x1F000 && c <= 0x1FAFF) return true; // emoji and symbols
        if(c >= 0x20000 && c <= 0x3FFFF) return true; // CJK extensions
        return (c >= 0x2600 && c <= 0x27BF) || (c >= 0x2460 && c <= 0x24FF) || (c >= 0x25A0 && c <= 0x25FF);
    }
}

bool yurba::html::draw_vertical_text(document_container* container, uint_ptr hdc, const std::string& text, uint_ptr font,
                                   web_color color, const position& pos, const css_properties& css)
{
    const bool all = css.get_text_orientation() == text_orientation_upright;
    auto       cps = decode_utf8(text);
    // natively vertical scripts keep their own orientation
    auto vertical_script = [](char32_t c) {
        return (c >= 0x1800 && c <= 0x18AF) || (c >= 0xA840 && c <= 0xA87F) || (c >= 0x11660 && c <= 0x1167F);
    };
    auto up = [&](char32_t c) { return all ? c != ' ' && c != '\t' && !vertical_script(c) : upright_in_vertical(c); };
    if(!std::any_of(cps.begin(), cps.end(), [&](const code_point& cp) { return up(cp.c); })) return false;
    pixel_t x = pos.x;
    for(size_t i = 0; i < cps.size();)
    {
        const bool  u = up(cps[i].c);
        size_t      j = i;
        while(j < cps.size() && up(cps[j].c) == u) j++;
        if(!u)
        {
            std::string run = text.substr(cps[i].pos, (j < cps.size() ? cps[j].pos : text.size()) - cps[i].pos);
            position    p   = pos;
            p.x             = x;
            p.width         = container->text_width(run.c_str(), font);
            container->draw_text(hdc, run.c_str(), font, color, p);
            x += p.width;
        } else
        {
            for(size_t k = i; k < j; k++)
            {
                std::string ch = text.substr(cps[k].pos, cps[k].len);
                position    p  = pos;
                p.x            = x;
                p.width        = container->text_width(ch.c_str(), font);
                const double     cx = (double) (float) (p.x + p.width / 2), cy = (double) (float) (p.y + p.height / 2);
                transform_matrix t  = transform_matrix::translate(cx, cy) * transform_matrix::rotate(-3.14159265358979 / 2) *
                                     transform_matrix::translate(-cx, -cy);
                // vertical 、。 sit in the top right corner
                const char32_t c = cps[k].c;
                if(c == 0x3001 || c == 0x3002 || c == 0xFF0C || c == 0xFF0E)
                {
                    const double d = (double) (float) p.width * 0.55;
                    t              = t * transform_matrix::translate(d, -d);
                }
                container->push_layer(hdc, 1.0f, &t, false);
                container->draw_text(hdc, ch.c_str(), font, color, p);
                container->pop_layer(hdc);
                x += p.width;
            }
        }
        i = j;
    }
    return true;
}
