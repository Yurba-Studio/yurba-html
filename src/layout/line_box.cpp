#include "html.h"
#include "line_box.h"
#include "el_text.h"
#include "render_inline.h"
#include "element.h"
#include "render_item.h"
#include "document.h"
#include "document_container.h"
#include "types.h"
#include <algorithm>
#include "utf8_strings.h"

yurba::html::line_box_item::~line_box_item() = default;

void yurba::html::line_box_item::place_to(pixel_t x, pixel_t y)
{
    m_element->pos().x = x + m_element->content_offset_left();
    m_element->pos().y = y + m_element->content_offset_top();
}

yurba::html::position& yurba::html::line_box_item::pos()
{
    return m_element->pos();
}

yurba::html::pixel_t yurba::html::line_box_item::width() const
{
    return m_element->width();
}

yurba::html::pixel_t yurba::html::line_box_item::top() const
{
    return m_element->top();
}

yurba::html::pixel_t yurba::html::line_box_item::bottom() const
{
    return m_element->bottom();
}

yurba::html::pixel_t yurba::html::line_box_item::right() const
{
    return m_element->right();
}

yurba::html::pixel_t yurba::html::line_box_item::left() const
{
    return m_element->left();
}

yurba::html::pixel_t yurba::html::line_box_item::height() const
{
    return m_element->height();
}

void yurba::html::line_box_item::y_shift(pixel_t shift)
{
    m_element->y_shift(shift);
}

yurba::html::lbi_start::lbi_start(const std::shared_ptr<render_item>& element) :
    line_box_item(element)
{
    m_pos.height = m_element->src_el()->css().get_font_metrics().height;
    m_pos.width  = m_element->content_offset_left();
}

yurba::html::lbi_start::~lbi_start() = default;

void yurba::html::lbi_start::y_shift(pixel_t shift)
{
    if(m_box_index >= 0) m_element->shift_inline_box(m_box_index, shift);
}

void yurba::html::lbi_start::place_to(pixel_t x, pixel_t y)
{
    m_pos.x = x + m_element->content_offset_left();
    m_pos.y = y;
}

yurba::html::pixel_t yurba::html::lbi_start::width() const
{
    return m_pos.width;
}

yurba::html::pixel_t yurba::html::lbi_start::top() const
{
    return m_pos.y;
}

yurba::html::pixel_t yurba::html::lbi_start::bottom() const
{
    return m_pos.y + m_pos.height;
}

yurba::html::pixel_t yurba::html::lbi_start::right() const
{
    return m_pos.x;
}

yurba::html::pixel_t yurba::html::lbi_start::left() const
{
    return m_pos.x - m_element->content_offset_left();
}

yurba::html::pixel_t yurba::html::lbi_start::height() const
{
    return m_pos.height;
}

yurba::html::lbi_end::lbi_end(const std::shared_ptr<render_item>& element) :
    lbi_start(element)
{
    m_pos.height = m_element->src_el()->css().get_font_metrics().height;
    m_pos.width  = m_element->content_offset_right();
}

yurba::html::lbi_end::~lbi_end() = default;

void yurba::html::lbi_end::place_to(pixel_t x, pixel_t y)
{
    m_pos.x = x;
    m_pos.y = y;
}

yurba::html::pixel_t yurba::html::lbi_end::right() const
{
    return m_pos.x + m_pos.width;
}

yurba::html::pixel_t yurba::html::lbi_end::left() const
{
    return m_pos.x;
}

yurba::html::lbi_continue::lbi_continue(const std::shared_ptr<render_item>& element) :
    lbi_start(element)
{
    m_pos.height = m_element->src_el()->css().get_font_metrics().height;
    m_pos.width  = 0;
}

yurba::html::lbi_continue::~lbi_continue() = default;

void yurba::html::lbi_continue::place_to(pixel_t x, pixel_t y)
{
    m_pos.x = x;
    m_pos.y = y;
}

yurba::html::pixel_t yurba::html::lbi_continue::right() const
{
    return m_pos.x;
}

yurba::html::pixel_t yurba::html::lbi_continue::left() const
{
    return m_pos.x;
}

yurba::html::pixel_t yurba::html::lbi_continue::width() const
{
    return 0_px;
}

static yurba::html::white_space break_white_space(const std::shared_ptr<yurba::html::render_item>& ri);

void yurba::html::line_box::add_item(std::unique_ptr<line_box_item> item)
{
    item->get_el()->skip(false);
    bool add = true;
    switch(item->get_type())
    {
    case line_box_item::type_text_part:
        if(item->get_el()->is_white_space())
        {
            add = !has_no_text() && !have_last_space();
        }
        break;
    case line_box_item::type_inline_start:
    case line_box_item::type_inline_end:
    case line_box_item::type_inline_continue:
        add = true;
        break;
    }
    if(add)
    {
        restore_logical();
        item->m_logical = m_next_logical++;
        item->place_to(m_left + m_width, m_top);
        m_width  += item->width();
        m_height  = std::max(m_height, item->get_el()->height());
        m_items.emplace_back(std::move(item));
    } else
    {
        item->get_el()->skip(true);
        collapsed_space(item->get_el());
    }
}

void yurba::html::line_box::collapsed_space(const std::shared_ptr<render_item>& space)
{
    if(is_one_of(break_white_space(space), white_space_nowrap, white_space_pre)) return;
    for(auto it = m_items.rbegin(); it != m_items.rend(); ++it)
    {
        if((*it)->get_type() != line_box_item::type_text_part) continue;
        (*it)->m_wraps_after = true;
        break;
    }
}

// vertical-align length; a percentage is of the box's line height
// The white-space that decides a break next to this line item. An atomic inline's own white-space applies inside it;
// the opportunity before or after it follows the nearest common ancestor's (css-text-3 §5.1), here its parent's:
// Google Maps' footer links are white-space: nowrap inline-blocks with no space between them, and they never wrapped.
static yurba::html::white_space break_white_space(const std::shared_ptr<yurba::html::render_item>& ri)
{
    const auto& el = ri->src_el();
    const auto display = el->css().get_display();
    const bool atomic  = el->is_replaced() || (display != yurba::html::display_inline_text && display != yurba::html::display_inline);
    if(atomic && !el->is_break() && el->parent())
    {
        return el->parent()->css().get_white_space();
    }
    return el->css().get_white_space();
}

static yurba::html::pixel_t va_raise(const yurba::html::css_properties& css)
{
    if(css.get_vertical_align() != yurba::html::va_length) return 0;
    return css.get_va_shift().calc_percent(css.line_height().computed_value);
}

// An inline box's extent above and below its baseline with its half-leading (CSS 2.2 §10.8.1): vertical-align top,
// bottom, text-top and text-bottom align this box, not the glyphs (Chrome's). As Blink: the leading is the line height
// less the font's ascent + descent without the line gap (our ascent and descent carry its halves), its upper half
// floored in device px, so it may be negative (css21 vertical-align-117/118: Times 0.5in/1em). False for line-height:
// normal, where the line gap already sits in the font's ascent.
static bool leading_box(const yurba::html::css_properties& css, double dpr, yurba::html::pixel_t& over,
                        yurba::html::pixel_t& under)
{
    if(css.line_height().css_value.is_predefined()) return false;
    const auto&              fm      = css.get_font_metrics();
    const yurba::html::pixel_t lh      = css.line_height().computed_value;
    const double             ascent  = float(fm.ascent - fm.content_inset_top);
    const double             descent = float(fm.descent - fm.content_inset_bottom);
    const double             half    = std::floor((float(lh) - ascent - descent) * dpr / 2 + 1e-4) / dpr;
    over                             = yurba::html::pixel_t(float(ascent + half));
    under                            = lh - over;
    return true;
}

bool yurba::html::line_box::has_strut() const
{
    if(m_items.empty()) return false;
    auto el  = m_items.front()->get_el()->src_el();
    auto doc = el->get_document();
    if(!doc || doc->mode() == quirks_mode) return false;
    // the block's writing mode; an inline-block inside may differ
    auto block = el->parent();
    while(block && is_one_of(block->css().get_display(), display_inline, display_inline_text)) block = block->parent();
    return block && block->css().get_writing_mode() == writing_mode_horizontal_tb;
}

yurba::html::pixel_t yurba::html::line_box::calc_va_baseline(const va_context& current, vertical_align va,
                                                       const font_metrics& new_font, pixel_t top, pixel_t bottom,
                                                       pixel_t raise)
{
    switch(va)
    {
    case va_length:
        return current.baseline - raise;
    case va_super:
        return current.baseline - current.fm.super_shift;
    case va_sub:
        return current.baseline + current.fm.sub_shift;
    case va_middle:
        // the box's middle (half of ascent - descent above its baseline) at half the parent's x-height, as Blink
        return current.baseline - current.fm.x_height / 2_px + (new_font.ascent - new_font.descent) / 2_px;
    case va_text_top:
        return current.baseline - (current.fm.height - current.fm.base_line()) + new_font.height - new_font.base_line();
    case va_text_bottom:
        return current.baseline + current.fm.base_line() - new_font.base_line();
    case va_bottom:
        return bottom - new_font.base_line();
    case va_top:
        return top + new_font.height - new_font.base_line();
    default:
        return current.baseline;
    }
}

void yurba::html::line_box::restore_logical()
{
    if(!m_reordered) return;
    m_reordered = false;
    m_items.sort([](const std::unique_ptr<line_box_item>& a, const std::unique_ptr<line_box_item>& b) {
        return a->m_logical < b->m_logical;
    });
    pixel_t x = m_left;
    for(auto& it : m_items)
    {
        it->place_to(x, it->pos().y);
        x += it->width();
    }
}

bool yurba::html::line_box::needs_bidi() const
{
    if(m_rtl) return true;
    if(m_items.empty()) return false;
    auto doc = m_items.front()->get_el()->src_el()->get_document();
    if(!doc || !doc->has_rtl_text()) return false;
    for(const auto& it : m_items)
    {
        if(it->get_type() != line_box_item::type_text_part) continue;
        const auto& src = it->get_el()->src_el();
        if(!src->is_text()) continue;
        if(static_cast<const el_text*>(src.get())->has_rtl()) return true;
    }
    return false;
}

namespace
{
    enum bidi_class
    {
        bc_n,  // neutral
        bc_l,  // strong left-to-right
        bc_r,  // strong right-to-left
        bc_en, // number
    };
    bidi_class classify_text(const std::string& s)
    {
        bool digits = false;
        for(size_t i = 0; i < s.size();)
        {
            unsigned char b = static_cast<unsigned char>(s[i]);
            char32_t      c;
            int           k = b < 0x80 ? 0 : b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : b >= 0xC0 ? 1 : 0;
            c               = k ? (b & (0x3F >> k)) : b;
            if(i + k >= s.size() + (k ? 0 : 1)) break;
            for(int j = 1; j <= k; j++) c = (c << 6) | (static_cast<unsigned char>(s[i + j]) & 0x3F);
            i += size_t(k) + 1;
            if(yurba::html::bidi_strong_rtl(c)) return bc_r;
            if((c >= '0' && c <= '9') || (c >= 0x0660 && c <= 0x0669) || (c >= 0x06F0 && c <= 0x06F9))
            {
                digits = true;
                continue;
            }
            if((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) return bc_l;
            // letters of other scripts are left-to-right
            if(c >= 0xC0 && !(c >= 0x2000 && c <= 0x2BFF) && !(c >= 0x3000 && c <= 0x303F) && c != 0xD7 && c != 0xF7 &&
               !(c >= 0xFE00 && c <= 0xFE6F) && !(c >= 0xFF00 && c <= 0xFF20) && !(c >= 0x1F000 && c <= 0x1FAFF))
                return bc_l;
        }
        return digits ? bc_en : bc_n;
    }
} // namespace

void yurba::html::line_box::reorder_bidi()
{
    std::vector<std::unique_ptr<line_box_item>> items;
    items.reserve(m_items.size());
    for(auto& it : m_items) items.push_back(std::move(it));
    m_items.clear();
    const size_t     n    = items.size();
    const int        base = m_rtl ? 1 : 0;
    std::vector<int> cls(n, bc_n), level(n, base);
    bool             any_r = false;
    for(size_t i = 0; i < n; i++)
    {
        const auto& lbi = items[i];
        if(lbi->get_type() != line_box_item::type_text_part) continue;
        const auto& src = lbi->get_el()->src_el();
        if(!src->is_text()) continue; // atomic inlines are neutral
        auto* t = dynamic_cast<const el_text*>(src.get());
        if(!t || lbi->get_el()->is_white_space()) continue;
        cls[i] = classify_text(t->piece_text(lbi->get_el().get()));
        if(cls[i] == bc_r) any_r = true;
    }
    if(!any_r && !m_rtl)
    {
        for(auto& it : items) m_items.push_back(std::move(it));
        return;
    }
    // UAX #9 W7
    int last_strong = base ? bc_r : bc_l;
    for(size_t i = 0; i < n; i++)
    {
        if(cls[i] == bc_l || cls[i] == bc_r) last_strong = cls[i];
        else if(cls[i] == bc_en && last_strong == bc_l) cls[i] = bc_l;
    }
    // N1, N2; numbers count as right-to-left
    auto dir_of = [](int c) { return c == bc_l ? bc_l : bc_r; };
    for(size_t i = 0; i < n;)
    {
        if(cls[i] != bc_n)
        {
            i++;
            continue;
        }
        size_t j = i;
        while(j < n && cls[j] == bc_n) j++;
        int before = i == 0 ? (base ? bc_r : bc_l) : dir_of(cls[i - 1]);
        int after  = j == n ? (base ? bc_r : bc_l) : dir_of(cls[j]);
        int set    = before == after ? before : (base ? bc_r : bc_l);
        for(size_t k = i; k < j; k++) cls[k] = set == bc_l ? -bc_l : -bc_r;
        i = j;
    }
    // I1, I2
    int max_level = base;
    for(size_t i = 0; i < n; i++)
    {
        int c = cls[i] < 0 ? -cls[i] : cls[i];
        if(base == 0) level[i] = c == bc_l ? 0 : c == bc_r ? 1 : 2;
        else level[i] = c == bc_r ? 1 : 2;
        max_level = std::max(max_level, level[i]);
    }
    // inline box edges take the level of their content
    auto marker = [&](size_t i) { return items[i]->get_type() != line_box_item::type_text_part; };
    for(size_t i = 0; i < n; i++)
    {
        if(!marker(i)) continue;
        bool    start = items[i]->get_type() != line_box_item::type_inline_end;
        int     found = -1;
        if(start)
        {
            for(size_t j = i + 1; j < n && found < 0; j++)
                if(!marker(j)) found = level[j];
            for(size_t j = i; j-- > 0 && found < 0;)
                if(!marker(j)) found = level[j];
        } else
        {
            for(size_t j = i; j-- > 0 && found < 0;)
                if(!marker(j)) found = level[j];
            for(size_t j = i + 1; j < n && found < 0; j++)
                if(!marker(j)) found = level[j];
        }
        if(found >= 0) level[i] = found;
    }
    // L2
    std::vector<size_t> order(n);
    for(size_t i = 0; i < n; i++) order[i] = i;
    int lowest_odd = 1;
    for(int lv = max_level; lv >= lowest_odd; lv--)
    {
        for(size_t i = 0; i < n;)
        {
            if(level[order[i]] < lv)
            {
                i++;
                continue;
            }
            size_t j = i;
            while(j < n && level[order[j]] >= lv) j++;
            std::reverse(order.begin() + i, order.begin() + j);
            i = j;
        }
    }
    // reversed inline box edges are put back, start on the left
    std::vector<line_box_item*> visual(n);
    for(size_t i = 0; i < n; i++) visual[i] = items[order[i]].get();
    for(size_t i = 0; i < n; i++)
    {
        if(visual[i]->get_type() != line_box_item::type_inline_end) continue;
        for(size_t j = i + 1; j < n; j++)
        {
            if(visual[j]->get_el() == visual[i]->get_el() && (visual[j]->get_type() == line_box_item::type_inline_start ||
                                                               visual[j]->get_type() == line_box_item::type_inline_continue))
            {
                std::swap(order[i], order[j]);
                std::swap(visual[i], visual[j]);
                break;
            }
        }
    }
    bool changed = false;
    for(size_t i = 0; i < n; i++) changed = changed || order[i] != i;
    for(size_t i = 0; i < n; i++) m_items.push_back(std::move(items[order[i]]));
    if(!changed) return;
    m_reordered = true;
    pixel_t x   = m_left;
    for(auto& it : m_items)
    {
        it->place_to(x, it->pos().y);
        x += it->width();
    }
}

std::list<std::unique_ptr<yurba::html::line_box_item>> yurba::html::line_box::finish(
    bool last_box, const containing_block_context& containing_block_size)
{
    restore_logical();
    std::list<std::unique_ptr<line_box_item>> ret_items;
    bool                                      finished_with_break = false;

    if(!last_box)
    {
        if(!is_empty())
        {
            finished_with_break = m_items.back()->get_el()->is_break();
        }
        while(!m_items.empty())
        {
            if(m_items.back()->get_type() == line_box_item::type_text_part)
            {
                if(m_items.back()->get_el()->is_break() ||
                   m_items.back()->get_el()->is_white_space())
                {
                    m_width -= m_items.back()->width();
                    m_items.back()->get_el()->skip(true);
                    m_items.pop_back();
                } else
                {
                    break;
                }
            } else if(m_items.back()->get_type() == line_box_item::type_inline_start)
            {
                m_width -= m_items.back()->width();
                // taken from the back, so to the front: reversed, the first end closed the outermost box
                ret_items.emplace_front(std::move(m_items.back()));
                m_items.pop_back();
            } else
            {
                break;
            }
        }
        // a trailing space inside an inline box that ends with the line, "<b>word </b>"
        for(auto it = m_items.end(); it != m_items.begin();)
        {
            --it;
            if((*it)->get_type() == line_box_item::type_inline_end) continue;
            if((*it)->get_type() != line_box_item::type_text_part || !(*it)->get_el()->is_white_space() ||
               (*it)->get_el()->is_break())
            {
                break;
            }
            const pixel_t w = (*it)->width();
            (*it)->get_el()->skip(true);
            m_width -= w;
            it       = m_items.erase(it);
            for(auto after = it; after != m_items.end(); ++after) (*after)->pos().x -= w;
        }
    } else
    {
        auto iter = m_items.rbegin();
        while(iter != m_items.rend())
        {
            if((*iter)->get_type() == line_box_item::type_text_part)
            {
                if((*iter)->get_el()->is_white_space())
                {
                    (*iter)->get_el()->skip(true);
                    m_width -= (*iter)->width();
                    // a space may sit before an inline_end marker
                    if(iter != m_items.rbegin())
                    {
                        auto r_iter = iter;
                        r_iter--;
                        while(true)
                        {
                            (*r_iter)->pos().x -= (*iter)->width();
                            if(r_iter == m_items.rbegin())
                            {
                                break;
                            }
                            r_iter--;
                        }
                    }
                    iter = decltype(iter)(m_items.erase(std::next(iter).base()));
                } else
                {
                    break;
                }
            } else
            {
                iter++;
            }
        }
    }

    // a line that ends at a soft hyphen shows the hyphen; the block's last line does too when its text ends with one,
    // not one a <br> ends (Chrome's). There the hyphen is the line's alone: no rect of the text or its inline has it.
    if(!finished_with_break)
    {
        for(auto it = m_items.rbegin(); it != m_items.rend(); ++it)
        {
            if((*it)->get_type() == line_box_item::type_inline_end) continue;
            if((*it)->get_type() == line_box_item::type_text_part)
            {
                auto* frag = (*it)->get_el()->text_fragment();
                if(frag && (frag->m_frag_flags & render_text::frag_hyphen) && frag->m_hyphen_width > 0_px)
                {
                    frag->m_frag_flags        |= render_text::frag_show_hyphen;
                    m_width                   += frag->m_hyphen_width;
                    if(last_box)
                    {
                        frag->m_frag_flags |= render_text::frag_hyphen_outside;
                    } else
                    {
                        (*it)->get_el()->pos().width += frag->m_hyphen_width;
                        for(auto after = m_items.rbegin(); after != it; ++after)
                        {
                            (*after)->pos().x += frag->m_hyphen_width;
                        }
                    }
                }
            }
            break;
        }
    }

    if(is_empty() || (last_box && is_break_only()))
    {
        m_height   = m_default_line_height.computed_value;
        m_baseline = m_font_metrics.base_line();
        return ret_items;
    }

    if(needs_bidi()) reorder_bidi();

    pixel_t spacing_x = 0_px; // pixels to distribute between items
    pixel_t shift_x   = 0_px; // shift applied for text-align

    switch(m_text_align)
    {
    case text_align_right:
        if(m_width < (m_right - m_left + m_align_extra))
        {
            shift_x = (m_right - m_left + m_align_extra) - m_width;
        }
        break;
    case text_align_center:
        if(m_width < (m_right - m_left + m_align_extra))
        {
            shift_x = ((m_right - m_left + m_align_extra) - m_width) / 2_px;
        }
        break;
    case text_align_justify:
        if(m_width < (m_right - m_left) && !last_box && !finished_with_break)
        {
            shift_x   = 0_px;
            spacing_x = (m_right - m_left) - m_width;
        }
        break;
    default:
        shift_x = 0_px;
    }

    int   counter = 0;
    float offj    = static_cast<float>(spacing_x) / std::max(1.f, static_cast<float>(m_items.size()) - 1.f);
    float cixx    = 0.0f;

    std::optional<pixel_t> line_height;

    if(!m_default_line_height.css_value.is_predefined())
    {
        line_height = m_default_line_height.computed_value;
    }

    va_context            current_context;
    std::list<va_context> contexts;

    double va_dpr = 1;
    if(!m_items.empty())
    {
        auto doc = m_items.front()->get_el()->src_el()->get_document();
        if(doc && doc->container()) va_dpr = doc->container()->device_pixel_ratio();
    }

    current_context.baseline    = 0;
    current_context.fm          = m_font_metrics;
    current_context.start_lbi   = nullptr;
    current_context.line_height = m_default_line_height.computed_value;

    m_rendered_width.reset();

    struct items_dimensions
    {
        pixel_t top        = 0_px;
        pixel_t bottom     = 0_px;
        int     count      = 0;
        pixel_t max_height = 0_px;

        void add_item(const line_box_item* item)
        {
            top        = std::min(top, item->top());
            bottom     = std::max(bottom, item->bottom());
            max_height = std::max(max_height, item->height());
            count++;
        }
        void add_range(pixel_t t, pixel_t b)
        {
            top        = std::min(top, t);
            bottom     = std::max(bottom, b);
            max_height = std::max(max_height, b - t);
            count++;
        }
        pixel_t height() const
        {
            return bottom - top;
        }
    };

    items_dimensions line_max_height;
    items_dimensions top_aligned_max_height;
    items_dimensions bottom_aligned_max_height;
    items_dimensions inline_boxes_dims;

    // pass 1: justify, baseline alignment, line top/bottom
    pixel_t unbreakable_run = 0_px;
    for(const auto& lbi : m_items)
    {
        m_rendered_width.natural_width += lbi->get_rendered_natural_width();
        {
            const auto  item_ws = break_white_space(lbi->get_el());
            if(item_ws == white_space_nowrap || item_ws == white_space_pre)
            {
                unbreakable_run += lbi->get_rendered_natural_width();
            } else
            {
                unbreakable_run = lbi->get_el()->is_white_space() ? 0_px : lbi->get_rendered_min_width();
            }
            m_rendered_width.min_width = std::max(m_rendered_width.min_width, unbreakable_run);
        }
        if(spacing_x != 0_px && counter)
        {
            cixx += offj;
            if((counter + 1) == static_cast<int>(m_items.size()))
            {
                cixx += 0.99f;
            }
            lbi->pos().x += pixel_t(cixx);
        }
        counter++;
        if((m_text_align == text_align_right || spacing_x != 0_px) && counter == static_cast<int>(m_items.size()))
        {
            lbi->pos().x = m_right + (m_text_align == text_align_right ? m_align_extra : 0_px) - lbi->pos().width;
        } else if(shift_x != 0_px)
        {
            lbi->pos().x += shift_x;
        }

        if(lbi->get_type() == line_box_item::type_inline_start ||
           lbi->get_type() == line_box_item::type_inline_continue)
        {
            contexts.push_back(current_context);
            const auto& ecss = lbi->get_el()->css();
            pixel_t     over = 0_px, under = 0_px;
            if(is_one_of(ecss.get_vertical_align(), va_top, va_bottom))
            {
                current_context.baseline  = 0;
                current_context.start_lbi = lbi.get();
                current_context.start_lbi->reset_items_height();
                // the group spans the box's own leading too
                if(leading_box(ecss, va_dpr, over, under))
                {
                    current_context.start_lbi->add_item_height(-over, under);
                    (ecss.get_vertical_align() == va_top ? top_aligned_max_height : bottom_aligned_max_height)
                        .add_range(-over, under);
                }
            } else if(current_context.start_lbi)
            {
                current_context.baseline = calc_va_baseline(
                    current_context, lbi->get_el()->css().get_vertical_align(), lbi->get_el()->css().get_font_metrics(),
                    current_context.start_lbi->top(), current_context.start_lbi->bottom(), va_raise(lbi->get_el()->css()));
            } else
            {
                current_context.start_lbi = nullptr;
                current_context.baseline  = calc_va_baseline(current_context, lbi->get_el()->css().get_vertical_align(),
                                                             lbi->get_el()->css().get_font_metrics(),
                                                             line_max_height.top, line_max_height.bottom,
                                                             va_raise(lbi->get_el()->css()));
            }
            // text-top/text-bottom put the leading box's edge, not the glyphs', on the parent's content edge, the
            // parent font's ascent/descent without the line gap (calc_va_baseline aligned both fonts' height above and
            // descent below the baseline, gap halves included)
            if(is_one_of(ecss.get_vertical_align(), va_text_top, va_text_bottom) &&
               leading_box(ecss, va_dpr, over, under))
            {
                const auto& nfm = ecss.get_font_metrics();
                const auto& pfm = current_context.fm;
                current_context.baseline += ecss.get_vertical_align() == va_text_top
                                                ? pfm.content_inset_top + over - (nfm.height - nfm.base_line())
                                                : nfm.base_line() - under - pfm.content_inset_bottom;
            }
            current_context.fm          = lbi->get_el()->css().get_font_metrics();
            current_context.line_height = lbi->get_el()->css().line_height().computed_value;
        }

        pixel_t bl                = current_context.baseline;
        pixel_t content_offset    = 0_px;
        bool    is_top_bottom_box = false;
        bool    ignore            = false;

        if(!is_one_of(lbi->get_el()->src_el()->css().get_display(), display_inline_text, display_inline))
        {
            content_offset = lbi->get_el()->content_offset_top();
            switch(lbi->get_el()->css().get_vertical_align())
            {
            case va_bottom:
            case va_top:
                bl                = 0;
                is_top_bottom_box = true;
                break;

            case va_text_bottom:
                lbi->pos().y = bl + current_context.fm.base_line() - lbi->get_el()->height() + content_offset;
                ignore       = true;
                break;

            case va_text_top:
                lbi->pos().y = bl - current_context.fm.ascent + content_offset;
                ignore       = true;
                break;

            case va_middle:
                lbi->pos().y =
                    bl - current_context.fm.x_height / 2_px - lbi->get_el()->height() / 2_px + content_offset;
                ignore = true;
                break;

            default:
                bl = calc_va_baseline(current_context, lbi->get_el()->css().get_vertical_align(),
                                      lbi->get_el()->css().get_font_metrics(), line_max_height.top,
                                      line_max_height.bottom, va_raise(lbi->get_el()->css()));
                break;
            }
        }
        if(!ignore)
        {
            // baseline-source: auto takes an inline-block's last baseline and an inline flex, grid or table's first
            const auto& ri    = lbi->get_el();
            const int   disp  = ri->src_el()->css().get_display();
            const bool  first = disp == display_inline_flex || disp == display_inline_grid || disp == display_inline_table;
            lbi->pos().y = bl - (first ? ri->get_first_baseline() : ri->get_last_baseline()) + content_offset;
        }

        if(is_top_bottom_box)
        {
            switch(lbi->get_el()->css().get_vertical_align())
            {
            case va_top:
                top_aligned_max_height.add_item(lbi.get());
                break;
            case va_bottom:
                bottom_aligned_max_height.add_item(lbi.get());
                break;
            default:
                break;
            }
        } else if(current_context.start_lbi)
        {
            current_context.start_lbi->add_item_height(lbi->top(), lbi->bottom());
            switch(current_context.start_lbi->get_el()->css().get_vertical_align())
            {
            case va_top:
                top_aligned_max_height.add_item(lbi.get());
                break;
            case va_bottom:
                bottom_aligned_max_height.add_item(lbi.get());
                break;
            default:
                break;
            }
        } else
        {
            if(!lbi->get_el()->src_el()->is_inline_box())
            {
                line_max_height.add_item(lbi.get());
            } else
            {
                inline_boxes_dims.add_item(lbi.get());
            }
        }

        if(!lbi->get_el()->src_el()->is_inline_box() && !lbi->get_el()->css().line_height().css_value.is_predefined())
        {
            if(line_height.has_value())
            {
                line_height = std::max(line_height.value(), lbi->get_el()->css().line_height().computed_value);
            } else
            {
                line_height = lbi->get_el()->css().line_height().computed_value;
            }
        }

        if(lbi->get_type() == line_box_item::type_inline_end)
        {
            if(!contexts.empty())
            {
                current_context = contexts.back();
                contexts.pop_back();
            }
        }
    }

    pixel_t top_shift = 0_px;
    if(line_height.has_value())
    {
        m_height = line_height.value();
        if(line_max_height.count != 0)
        {
            top_shift = std::abs(line_max_height.top.value());

            const pixel_t top_shift_correction = (line_height.value() - line_max_height.height()) / 2_px;
            // from the line's top to avoid rounding errors
            m_baseline =
                line_height.value() - (top_shift_correction + line_max_height.height()) + line_max_height.bottom;
            top_shift += top_shift_correction;
            if(inline_boxes_dims.count)
            {
                const pixel_t diff2(std::abs(inline_boxes_dims.top.value()) - std::abs(top_shift.value()));
                if(diff2 > 0_px)
                {
                    m_height   += diff2;
                    top_shift  += diff2;
                    m_baseline += diff2;
                }
                const pixel_t diff1 = inline_boxes_dims.bottom - (line_max_height.bottom + top_shift_correction);
                if(diff1 > 0_px)
                {
                    m_height += diff1;
                }
            }
        } else if(inline_boxes_dims.count != 0)
        {
            // the block's strut applies except in quirks mode, CSS 2.2 §10.8.1
            if(has_strut())
            {
                // matches Chrome: half-leading above the baseline is floored, in device px (Chrome lays out zoomed)
                auto         doc = m_items.front()->get_el()->src_el()->get_document();
                const double dpr = doc && doc->container() ? doc->container()->device_pixel_ratio() : 1;
                const double leading = float(line_height.value() - (m_font_metrics.ascent + m_font_metrics.descent));
                pixel_t half   = pixel_t(float(std::floor(leading * dpr / 2 + 1e-4) / dpr));
                pixel_t top    = std::min(inline_boxes_dims.top, -(m_font_metrics.ascent + half));
                pixel_t bottom = std::max(inline_boxes_dims.bottom, line_height.value() - (m_font_metrics.ascent + half));
                m_height       = bottom - top;
                top_shift      = -top;
                m_baseline     = bottom;
            } else
            {
                m_height   = inline_boxes_dims.height();
                top_shift  = std::abs(inline_boxes_dims.top.value());
                m_baseline = inline_boxes_dims.bottom;
            }
        } else
        {
            top_shift = 0_px;
        }

        const pixel_t top_down_height =
            std::max(top_aligned_max_height.max_height, bottom_aligned_max_height.max_height);
        if(top_down_height > m_height)
        {
            if(bottom_aligned_max_height.count)
            {
                top_shift += bottom_aligned_max_height.height() - m_height;
            }
            m_height = top_down_height;
        }
    } else
    {
        // line-height: normal puts the line gap above the baseline
        if((line_max_height.count != 0 || inline_boxes_dims.count != 0) && has_strut())
        {
            line_max_height.top    = std::min(line_max_height.top, -(m_font_metrics.height - m_font_metrics.descent));
            line_max_height.bottom = std::max(line_max_height.bottom, m_font_metrics.descent);
        }
        line_max_height.top    = std::min(line_max_height.top, inline_boxes_dims.top);
        line_max_height.bottom = std::max(line_max_height.bottom, inline_boxes_dims.bottom);

        m_height =
            std::max({line_max_height.height(), top_aligned_max_height.height(), bottom_aligned_max_height.height()});

        top_shift  = -std::min(line_max_height.top, line_max_height.bottom - bottom_aligned_max_height.height());
        m_baseline = line_max_height.bottom;
    }

    struct inline_item_box
    {
        std::shared_ptr<render_item> element;
        position                     box;
        lbi_start*                   lbi = nullptr;

        inline_item_box() = default;
        explicit inline_item_box(const std::shared_ptr<render_item>& el) :
            element(el)
        {
        }
    };

    std::list<inline_item_box> inlines;
    auto add_box = [](inline_item_box& ib) {
        ib.element->add_inline_box(ib.box);
        if(ib.lbi) ib.lbi->set_box_index(ib.element->inline_box_count() - 1);
    };

    contexts.clear();

    current_context.baseline  = 0;
    current_context.fm        = m_font_metrics;
    current_context.start_lbi = nullptr;

    // pass 2: vertical-align top/bottom, relative shifts, inline boxes
    for(const auto& lbi : m_items)
    {
        if(is_one_of(lbi->get_type(), line_box_item::type_inline_start, line_box_item::type_inline_continue))
        {
            contexts.push_back(current_context);
            current_context.fm = lbi->get_el()->css().get_font_metrics();

            if(lbi->get_el()->css().get_vertical_align() == va_top)
            {
                current_context.baseline  = m_top - lbi->get_items_top();
                current_context.start_lbi = lbi.get();
            } else if(lbi->get_el()->css().get_vertical_align() == va_bottom)
            {
                current_context.baseline  = m_top + m_height - lbi->get_items_bottom();
                current_context.start_lbi = lbi.get();
            }
        } else if(lbi->get_type() == line_box_item::type_inline_end)
        {
            if(!contexts.empty())
            {
                current_context = contexts.back();
                contexts.pop_back();
            }
        }

        if(current_context.start_lbi)
        {
            lbi->pos().y =
                current_context.baseline - lbi->get_el()->get_last_baseline() + lbi->get_el()->content_offset_top();
        } else if(is_one_of(lbi->get_el()->css().get_vertical_align(), va_top, va_bottom) &&
                  lbi->get_type() == line_box_item::type_text_part)
        {
            if(lbi->get_el()->css().get_vertical_align() == va_top)
            {
                lbi->pos().y = m_top + lbi->get_el()->content_offset_top();
            } else
            {
                lbi->pos().y = m_top + m_height - (lbi->bottom() - lbi->top()) + lbi->get_el()->content_offset_bottom();
            }
        } else
        {
            lbi->pos().y += m_top + top_shift;
        }

        lbi->get_el()->apply_relative_shift(containing_block_size);

        if(lbi->get_type() == line_box_item::type_inline_start ||
           lbi->get_type() == line_box_item::type_inline_continue)
        {
            if(lbi->get_type() == line_box_item::type_inline_start)
            {
                lbi->get_el()->clear_inline_boxes();
            }
            inlines.emplace_back(lbi->get_el());
            inlines.back().lbi = static_cast<lbi_start*>(lbi.get());
            // the content area: the font's ascent and descent without the line gap (Chrome's)
            const font_metrics& efm   = lbi->get_el()->css().get_font_metrics();
            // vertical margins don't apply to an inline box (CSS 2.1 10.6.1): an inline <p> keeps its 1em ones
            const pixel_t mt          = lbi->get_el()->margin_top(), mb = lbi->get_el()->margin_bottom();
            // nor are the horizontal ones part of it: its background ends at the border
            inlines.back().box.x      = lbi->left();
            if(lbi->get_type() == line_box_item::type_inline_start) inlines.back().box.x += lbi->get_el()->margin_left();
            inlines.back().box.y      = lbi->top() - (lbi->get_el()->content_offset_top() - mt) + efm.content_inset_top;
            inlines.back().box.height = lbi->bottom() - lbi->top() + lbi->get_el()->content_offset_height() - mt - mb -
                                        efm.content_inset_top - efm.content_inset_bottom;
        } else if(lbi->get_type() == line_box_item::type_inline_end)
        {
            if(!inlines.empty())
            {
                inlines.back().box.width = lbi->right() - lbi->get_el()->margin_right() - inlines.back().box.x;
                add_box(inlines.back());
                inlines.pop_back();
            }
        }
    }

    for(auto iter = inlines.rbegin(); iter != inlines.rend(); ++iter)
    {
        iter->box.width = m_items.back()->right() - iter->box.x;
        add_box(*iter);

        ret_items.emplace_front(std::unique_ptr<line_box_item>(new lbi_continue(iter->element)));
    }

    return ret_items;
}

std::shared_ptr<yurba::html::render_item> yurba::html::line_box::get_first_text_part() const
{
    for(const auto& item : m_items)
    {
        if(item->get_type() == line_box_item::type_text_part)
        {
            return item->get_el();
        }
    }
    return nullptr;
}

std::shared_ptr<yurba::html::render_item> yurba::html::line_box::get_last_text_part() const
{
    for(auto iter = m_items.rbegin(); iter != m_items.rend(); iter++)
    {
        if((*iter)->get_type() == line_box_item::type_text_part)
        {
            return (*iter)->get_el();
        }
    }
    return nullptr;
}

bool yurba::html::line_box::can_hold(const std::unique_ptr<line_box_item>& item, white_space ws) const
{
    if(!item->get_el()->src_el()->is_inline())
    {
        return false;
    }

    if(item->get_type() == line_box_item::type_text_part)
    {
        if(item->get_el()->is_break() && item->get_el()->css().get_clear() != clear_none)
        {
            return false;
        }

        auto last_el = get_last_text_part();

        if(!last_el)
        {
            return true;
        }

        if(last_el->is_break() && last_el->css().get_clear() == clear_none)
        {
            return false;
        }

        if(item->get_el()->is_break())
        {
            return true;
        }

        if(ws == white_space_nowrap || ws == white_space_pre ||
           (item->get_el()->is_space() && (ws == white_space_pre_wrap || break_white_space(item->get_el()) == white_space_pre_wrap)))
        {
            return true;
        }
        // a collapsible space at the line's end hangs and is removed
        if((ws == white_space_normal || ws == white_space_pre_line) && item->get_el()->is_white_space() &&
           item->get_el()->src_el()->is_text())
        {
            // except a segment break, which would add scrollable overflow
            auto* t = item->get_el()->as_text();
            if(!t || !t->has_piece() || t->m_piece != render_text::piece_newline) return true;
        }
        // a nowrap inline doesn't break at its spaces, the one it ends with included
        auto no_wrap = [](const std::shared_ptr<render_item>& ri) {
            auto w = break_white_space(ri);
            return w == white_space_nowrap || w == white_space_pre;
        };
        bool last_space = last_el->is_white_space();
        bool item_no_wrap = no_wrap(item->get_el());
        bool last_holds   = no_wrap(last_el);
        if(last_holds && last_space)
        {
            for(auto it = m_items.rbegin(); it != m_items.rend(); ++it)
            {
                if((*it)->get_type() != line_box_item::type_text_part) continue;
                if((*it)->m_wraps_after) last_holds = false;
                break;
            }
        }
        const bool unbroken = last_holds || (item_no_wrap && !last_space);
        if(unbroken && !is_word(item) && !is_atomic(item->get_el()))
        {
            return true;
        }

        pixel_t width = item->width();
        if(auto* frag = item->get_el()->text_fragment())
        {
            if(frag->m_frag_flags & render_text::frag_hyphen) width += frag->m_hyphen_width;
            if(frag->m_glued_width > width) width = frag->m_glued_width;
        }
        width = std::max(width, item->get_run_width());
        // 1/64px slack: a line as wide as its max-content must hold its words
        if(m_left + m_width + width > m_right + pixel_t(1.0f / 64))
        {
            // what can't break off here goes to the next line with what it is glued to, from the last opportunity on
            if(unbroken) return !has_break_before(item->get_el());
            // a word glued to all before it overflows, unless overflow-wrap may break it anywhere; so does the first
            // part of a word with breaks inside ("/b-" after "a"), but not one that only word-break splits up
            auto*      frag  = item->get_el()->text_fragment();
            const bool first = !frag || (frag->m_frag_begin == (frag->has_piece() ? frag->m_piece_begin : 0) &&
                                         item->get_el()->css().get_word_break() != word_break_break_all);
            auto*      text  = is_word(item) && first
                             ? dynamic_cast<el_text*>(item->get_el()->src_el().get())
                             : nullptr;
            return text && !text->wraps_anywhere(item->get_el().get()) && !has_break_before(item->get_el());
        }
    }

    return true;
}

bool yurba::html::line_box::have_last_space() const
{
    auto last_el = get_last_text_part();
    if(last_el)
    {
        return last_el->is_white_space() || last_el->is_break();
    }
    return false;
}

bool yurba::html::line_box::is_empty() const
{
    if(!has_no_text()) return false;
    for(const auto& item : m_items)
    {
        const auto type = item->get_type();
        if((type == line_box_item::type_inline_start || type == line_box_item::type_inline_end) && item->width() > 0_px) return false;
    }
    return true;
}

bool yurba::html::line_box::has_no_text() const
{
    if(m_items.empty())
    {
        return true;
    }
    if(m_items.size() == 1 && m_items.front()->get_el()->is_break() &&
       m_items.front()->get_el()->src_el()->css().get_clear() != clear_none)
    {
        return true;
    }
    for(const auto& el : m_items)
    {
        if(el->get_type() == line_box_item::type_text_part)
        {
            if(!el->get_el()->skip() || el->get_el()->is_break())
            {
                return false;
            }
        }
    }
    return true;
}

yurba::html::pixel_t yurba::html::line_box::baseline() const
{
    return m_baseline;
}

yurba::html::pixel_t yurba::html::line_box::top_margin() const
{
    return 0_px;
}

yurba::html::pixel_t yurba::html::line_box::bottom_margin() const
{
    return 0_px;
}

void yurba::html::line_box::y_shift(pixel_t shift)
{
    m_top += shift;
    for(auto& el : m_items)
    {
        el->y_shift(shift);
    }
}

bool yurba::html::line_box::is_break_only() const
{
    if(m_items.empty())
    {
        return false;
    }

    bool break_found = false;

    for(auto iter = m_items.rbegin(); iter != m_items.rend(); iter++)
    {
        if((*iter)->get_type() == line_box_item::type_text_part)
        {
            if((*iter)->get_el()->is_break())
            {
                break_found = true;
            } else if(!(*iter)->get_el()->skip())
            {
                return false;
            }
        }
    }
    return break_found;
}

std::list<std::unique_ptr<yurba::html::line_box_item>> yurba::html::line_box::new_width(pixel_t left, pixel_t right)
{
    std::list<std::unique_ptr<line_box_item>> ret_items;
    pixel_t                                   add = left - m_left;
    if(add != 0_px)
    {
        m_left            = left;
        m_right           = right;
        m_width           = 0_px;
        auto remove_begin = m_items.end();
        auto i            = m_items.begin();
        i++;
        while(i != m_items.end())
        {
            if(!(*i)->get_el()->skip())
            {
                if(m_left + m_width + (*i)->width() > m_right)
                {
                    remove_begin = i;
                    break;
                }
                (*i)->pos().x += add;
                m_width       += (*i)->get_el()->width();
            }
            i++;
        }
        ret_items.splice(ret_items.end(), m_items, remove_begin, m_items.end());
    }
    return ret_items;
}

bool yurba::html::line_box::is_word(const std::unique_ptr<line_box_item>& item)
{
    if(item->get_type() != line_box_item::type_text_part) return false;
    const auto& src = item->get_el()->src_el();
    return src->is_text() && !item->get_el()->is_white_space() && !item->get_el()->is_break();
}

bool yurba::html::line_box::break_between(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next,
                                        const std::shared_ptr<render_item>& before)
{
    if(auto* frag = next->text_fragment())
    {
        if(frag->m_frag_begin > (frag->has_piece() ? frag->m_piece_begin : 0)) return !(frag->m_frag_flags & render_text::frag_glue);
    }
    if(auto* frag = prev->text_fragment())
    {
        if(frag->m_frag_flags & render_text::frag_hyphen) return true;
    }
    if(prev->is_white_space() || next->is_white_space() || prev->is_break() || next->is_break()) return false;
    auto* pt = prev->as_text();
    auto* nt = next->as_text();
    // UAX #14 LB7, LB18; break-spaces breaks after its spaces by itself
    if(nt && nt->has_piece() && nt->m_piece != render_text::piece_word) return false;
    if(pt && pt->has_piece() && pt->m_piece != render_text::piece_word)
    {
        auto par = prev->src_el()->parent();
        return !par || par->css().get_ws_collapse() != ws_collapse_break_spaces;
    }
    if(pt && nt && pt->has_piece() && nt->has_piece() && prev->src_el() == next->src_el())
    {
        auto*  text = dynamic_cast<el_text*>(next->src_el().get());
        size_t at   = nt->text_fragment() ? nt->text_fragment()->m_frag_begin : nt->m_piece_begin;
        size_t end  = pt->text_fragment() ? pt->text_fragment()->m_frag_end : pt->m_piece_end;
        if(end != at) return false;
        if(text)
        {
            const auto& breaks = text->line_breaks();
            if(at < breaks.size()) return breaks[at] != lb_no_break;
        }
    }
    auto par = next->src_el()->parent();
    auto word_text = [](const std::shared_ptr<render_item>& ri) {
        std::string ret;
        auto*       piece = ri->as_text();
        auto*       text  = dynamic_cast<el_text*>(ri->src_el().get());
        if(piece && piece->has_piece() && text) ret = text->piece_text(ri.get());
        else ri->src_el()->get_text(ret);
        return ret;
    };
    std::string       a = word_text(prev);
    const std::string b = word_text(next);
    if(a.empty() || b.empty()) return false;
    if(before && a.size() < 6) a.insert(0, word_text(before));
    std::u32string cps;
    {
        std::u32string tail;
        int            i = (int) a.size();
        for(int k = 0; k < 6 && i > 0; k++) prev_utf8_char(a, i);
        while(i < (int) a.size())
        {
            int at = i;
            tail.push_back(read_utf8_char(a, i));
            if(i == at) i++; // NUL
        }
        if(tail.size() > 6) tail.erase(0, tail.size() - 6);
        cps = tail;
    }
    const size_t junction = cps.size();
    for(int i = 0; i < (int) b.size() && cps.size() < junction + 6;)
    {
        int at = i;
        cps.push_back(read_utf8_char(b, i));
        if(i == at) i++; // NUL
    }
    std::vector<uint8_t> out;
    yurba::html::line_breaks(cps, out, el_text::break_options(par.get()));
    return out[junction] != lb_no_break;
}

bool yurba::html::line_box::is_atomic(const std::shared_ptr<render_item>& ri)
{
    return !ri->src_el()->is_text() && !ri->is_white_space() && !ri->is_break();
}

// Whether the white-space between two neighbours lets the line break there: the nearest common ancestor's
// (css-text-3 §5.1), not their own. Wikipedia's reference marks are nowrap <sup> elements right after a word, and
// stuck out of the column where Chrome wraps them.
bool yurba::html::line_box::junction_wraps(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next)
{
    auto a = prev->src_el()->parent();
    auto b = next->src_el()->parent();
    if(a != b)
    {
        auto depth = [](element::ptr e) {
            int n = 0;
            for(; e; e = e->parent()) n++;
            return n;
        };
        int da = depth(a), db = depth(b);
        for(; da > db; da--) a = a->parent();
        for(; db > da; db--) b = b->parent();
        while(a && a != b)
        {
            a = a->parent();
            b = b->parent();
        }
    }
    return !a || !is_one_of(a->css().get_white_space(), white_space_nowrap, white_space_pre);
}

// a break opportunity between two neighbours on the line
bool yurba::html::line_box::opportunity(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next,
                                      const std::shared_ptr<render_item>& before, bool wraps_after)
{
    if(prev->is_break()) return true;
    if(next->is_white_space()) return false;
    // the space's own white-space decides, also when a nowrap inline ends with it and wrapping text follows
    if(prev->is_space() || prev->is_white_space())
    {
        if(is_one_of(break_white_space(prev), white_space_nowrap, white_space_pre)) return wraps_after;
        if(prev->is_white_space()) return true;
    }
    if(!junction_wraps(prev, next)) return false;
    return is_atomic(prev) || is_atomic(next) || break_between(prev, next, before);
}

// the word right before an item, null when a space, a break or an atomic inline is there
std::shared_ptr<yurba::html::render_item> yurba::html::line_box::word_before(
    std::list<std::unique_ptr<line_box_item>>::const_iterator it) const
{
    while(it != m_items.begin())
    {
        --it;
        if((*it)->get_type() == line_box_item::type_text_part) return is_word(*it) ? (*it)->get_el() : nullptr;
    }
    return nullptr;
}

bool yurba::html::line_box::has_break_before(const std::shared_ptr<render_item>& next) const
{
    std::shared_ptr<render_item> after = next;
    for(auto it = m_items.end(); it != m_items.begin();)
    {
        --it;
        if((*it)->get_type() != line_box_item::type_text_part) continue;
        if(opportunity((*it)->get_el(), after, word_before(it), (*it)->m_wraps_after)) return true;
        after = (*it)->get_el();
    }
    return false;
}

// items after the last break opportunity that the next word is glued to; empty means it overflows
std::list<std::unique_ptr<yurba::html::line_box_item>> yurba::html::line_box::take_glued_tail(
    const std::unique_ptr<line_box_item>& next)
{
    if(!is_word(next) && !is_atomic(next->get_el())) return {};
    return take_tail(next->get_el(), m_items.end());
}

std::list<std::unique_ptr<yurba::html::line_box_item>> yurba::html::line_box::take_tail_for_edge(pixel_t edge)
{
    if(m_left + m_width + edge <= m_right + pixel_t(1.0f / 64)) return {};
    for(auto it = m_items.end(); it != m_items.begin();)
    {
        --it;
        if((*it)->get_type() != line_box_item::type_text_part) continue;
        // after a space the edge hangs with it
        const auto& el = (*it)->get_el();
        if(el->is_space() || el->is_white_space() || el->is_break()) return {};
        return take_tail(el, it);
    }
    return {};
}

std::list<std::unique_ptr<yurba::html::line_box_item>> yurba::html::line_box::take_tail(
    std::shared_ptr<render_item> after, std::list<std::unique_ptr<line_box_item>>::iterator it)
{
    std::list<std::unique_ptr<line_box_item>> tail;
    bool                                      found = false;
    while(it != m_items.begin())
    {
        auto prev = std::prev(it);
        const auto& li = *prev;
        if(li->get_type() == line_box_item::type_text_part)
        {
            if(opportunity(li->get_el(), after, word_before(prev), li->m_wraps_after))
            {
                found = true;
                break;
            }
            after = li->get_el();
        }
        it = prev;
    }
    while(found && it != m_items.end() && (*it)->get_type() == line_box_item::type_inline_end) ++it;
    // nothing glued: the word breaks off alone; no opportunity: it overflows
    if(!found || it == m_items.end()) return tail;
    if(std::none_of(it, m_items.end(), [](const std::unique_ptr<line_box_item>& li) {
           return is_word(li) || (li->get_type() == line_box_item::type_text_part && is_atomic(li->get_el()));
       }))
    {
        return tail;
    }
    // inline box starts right after it go with the words
    tail.splice(tail.begin(), m_items, it, m_items.end());
    m_width = 0_px;
    m_height = 0_px;
    for(const auto& li : m_items)
    {
        m_width  += li->width();
        m_height  = std::max(m_height, li->get_el()->height());
    }
    return tail;
}
