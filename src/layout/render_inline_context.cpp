#include "render_inline_context.h"
#include "document.h"
#include "formatting_context.h"
#include "iterators.h"
#include "types.h"
#include "el_text.h"
#include "render_inline.h"
#include "utf8_strings.h"

namespace
{
    struct inline_or_positioned_selector final : yurba::html::iterator_selector
    {
        yurba::html::inline_selector inlines;
        bool                       select(const std::shared_ptr<yurba::html::render_item>& el) override
        {
            auto pos = el->src_el()->css().get_position();
            return inlines.select(el) || pos == yurba::html::element_position_absolute ||
                   pos == yurba::html::element_position_fixed;
        }
    };
} // namespace

yurba::html::rendered_width yurba::html::render_item_inline_context::_render_content(
    pixel_t x, pixel_t y, bool second_pass, const containing_block_context& self_size,
    formatting_context* fmt_ctx)
{
    split_for_layout(false);
    const containing_block_context kids = children_cb(self_size);
    m_line_boxes.clear();
    m_rendered_width.reset();

    // balance/pretty relayout from this copy, so floats aren't added twice
    std::unique_ptr<formatting_context> before;
    {
        const int wrap = src_el()->css().get_text_wrap();
        if(!m_balancing && (wrap == text_wrap_balance || wrap == text_wrap_pretty))
        {
            before = std::make_unique<formatting_context>(*fmt_ctx);
        }
    }

    white_space ws          = src_el()->css().get_white_space();
    bool        skip_spaces = false;
    if(ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line)
    {
        skip_spaces = true;
    }

    bool was_space = false;

    struct positioned_static
    {
        std::shared_ptr<render_item> el;
        // line index while nothing follows it there, else -1; lines may be rebuilt
        int                          line      = -1;
        pixel_t                      x         = 0_px;
        pixel_t                      x_hanging = 0_px; // without the space before it, for the line's end
        pixel_t                      y         = 0_px;
    };
    std::vector<positioned_static> positioned;

    go_inside_inline              go_inside_inlines_selector;
    inline_or_positioned_selector select_inlines;
    elements_iterator             inlines_iter(true, &go_inside_inlines_selector, &select_inlines);

    inlines_iter.process(shared_from_this(), [&](const std::shared_ptr<render_item>& el, iterator_item_type item_type) {
        switch(item_type)
        {
        case iterator_item_type_child:
            {
                // static position: after preceding content if inline-level, else next line
                {
                    auto pos = el->src_el()->css().get_position();
                    if(pos == element_position_absolute || pos == element_position_fixed)
                    {
                        positioned_static st{el};
                        if(!m_line_boxes.empty())
                        {
                            const auto& line = m_line_boxes.back();
                            if(el->src_el()->css().is_inline_origin())
                            {
                                st.line = int(m_line_boxes.size()) - 1;
                                st.x = st.x_hanging = line->right();
                                st.y = line->top();
                                const pixel_t hang = !line->items().empty() && line->items().back()->get_el()->is_white_space()
                                                         ? line->items().back()->width()
                                                         : 0_px;
                                st.x_hanging -= hang;
                                // rtl: measured from the right edge
                                if(css().get_direction() == direction_rtl)
                                {
                                    const pixel_t end = line->line_right() - line->width();
                                    st.x              = end - self_size.render_width;
                                    st.x_hanging      = end + hang - self_size.render_width;
                                }
                            } else
                            {
                                st.y = line->is_empty() ? line->top() : line->bottom();
                            }
                        }
                        positioned.push_back(st);
                        return;
                    }
                }
                if(skip_spaces)
                {
                    if(el->is_white_space())
                    {
                        if(was_space)
                        {
                            el->skip(true);
                            if(!m_line_boxes.empty()) m_line_boxes.back()->collapsed_space(el);
                            return;
                        }
                        was_space = true;
                    } else
                    {
                        was_space = el->is_break();
                    }
                }
                // rejoin splits made for another width: fragments shaped apart are wider
                if(el->src_el()->is_text() && (!el->text_fragment() || el->text_fragment()->m_overflow_split))
                {
                    auto*      text      = static_cast<el_text*>(el->src_el().get());
                    const bool measuring = (self_size.size_mode & containing_block_context::size_mode_content) != 0 ||
                                           render_item::measuring_min_content();
                    const bool can_split =
                        measuring ? text->wraps_in_min_content(el.get()) : text->wraps_anywhere(el.get());
                    if(el->text_fragment())
                    {
                        size sz;
                        text->piece_size(el, sz);
                        if(!(sz.width > self_size.render_width && can_split) ||
                           el->text_fragment()->m_split_width != self_size.render_width)
                        {
                            text->join_overflow_split(el);
                        }
                    }
                    if(!el->text_fragment() && can_split)
                    {
                        size sz;
                        text->piece_size(el, sz);
                        if(sz.width > self_size.render_width) text->split_for_overflow(el, self_size.render_width);
                    }
                }
                place_inline(std::make_unique<line_box_item>(el), kids, fmt_ctx);
                if(!el->is_white_space() && !m_line_boxes.empty())
                {
                    for(auto& st : positioned)
                    {
                        if(st.line == int(m_line_boxes.size()) - 1) st.line = -1;
                    }
                }
            }
            break;

        case iterator_item_type_start_parent:
            {
                el->clear_inline_boxes();
                el->calc_outlines(self_size.render_width);
                place_inline(std::make_unique<lbi_start>(el), kids, fmt_ctx);
            }
            break;

        case iterator_item_type_end_parent:
            {
                place_inline(std::make_unique<lbi_end>(el), kids, fmt_ctx);
            }
            break;
        }
    });

    finish_last_box(true, self_size);

    for(const auto& st : positioned)
    {
        st.el->defer_static_render(st.line >= 0 ? st.x_hanging : st.x, st.y, self_size, true);
    }

    if(!m_line_boxes.empty())
    {
        if(collapse_top_margin())
        {
            pixel_t old_top = bx().m_margins.top;
            bxw().m_margins.top   = std::max(m_line_boxes.front()->top_margin(), bx().m_margins.top);
            if(bx().m_margins.top != old_top)
            {
                fmt_ctx->update_floats(bx().m_margins.top - old_top, shared_from_this());
            }
        }
        if(collapse_bottom_margin())
        {
            bxw().m_margins.bottom = std::max(m_line_boxes.back()->bottom_margin(), bx().m_margins.bottom);
            m_pos.height     = m_line_boxes.back()->bottom() - m_line_boxes.back()->bottom_margin();
        } else
        {
            m_pos.height = m_line_boxes.back()->bottom();
        }
    }
    {
        margin_strut own_bottom;
        own_bottom.add(bx().m_margins.bottom);
        fx_set(&flow_part::m_bottom_strut, own_bottom);
    }
    fxw().m_collapsed_through = m_line_boxes.empty() && m_pos.height == 0_px && margins_adjoin_children(true) &&
                          margins_adjoin_children(false, &self_size);

    // pretty is approximated by balancing when the last line is short
    const size_t lines     = m_line_boxes.size();
    const int    wrap      = src_el()->css().get_text_wrap();
    const bool   short_end = !m_line_boxes.empty() && m_line_boxes.back()->width() * 3 < self_size.render_width.value;
    if(before && (wrap == text_wrap_balance || (wrap == text_wrap_pretty && short_end)) && lines >= 2 &&
       lines <= 6 && (ws == white_space_normal || ws == white_space_pre_line))
    {
        rendered_width ret = m_rendered_width;
        balance_lines(x, y, second_pass, self_size, fmt_ctx, lines, *before);
        return ret;
    }

    return m_rendered_width;
}

void yurba::html::render_item_inline_context::balance_lines(pixel_t x, pixel_t y, bool second_pass,
                                                         const containing_block_context& self_size,
                                                         formatting_context* fmt_ctx, size_t lines,
                                                         const formatting_context& before)
{
    // probes use a copy of the context from before the first layout
    auto layout_with = [&](pixel_t width, formatting_context* ctx) {
        containing_block_context probe = self_size;
        probe.render_width             = containing_block_context::typed_pixel(width, self_size.render_width.type);
        m_balancing                    = true;
        _render_content(x, y, second_pass, probe, ctx);
        m_balancing = false;
        return m_line_boxes.size();
    };

    const int     gen  = src_el()->get_document()->layout_generation();
    const pixel_t in_w = self_size.render_width.value;
    if(fx().m_balance_valid && fx().m_balance_gen == gen && fx().m_balance_in == in_w && fx().m_balance_lines == lines && !before.has_floats())
    {
        *fmt_ctx      = before;
        m_align_extra = in_w - fx().m_balance_out;
        layout_with(fx().m_balance_out, fmt_ctx);
        m_align_extra = 0_px;
        return;
    }
    // the line count doesn't grow with width, so binary search
    pixel_t total = 0_px, widest = 0_px;
    for(const auto& line : m_line_boxes)
    {
        total  += line->width();
        widest  = std::max(widest, line->width());
    }
    pixel_t low  = std::max(0_px, total / pixel_t((float) lines) - 2_px);
    pixel_t high = self_size.render_width.value;
    if(widest + 1_px < high)
    {
        formatting_context probe_ctx = before;
        if(layout_with(widest + 1_px, &probe_ctx) <= lines) high = widest + 1_px;
    }
    if(low >= high) low = 0_px;
    for(int i = 0; i < 12 && high - low > 4_px; i++)
    {
        pixel_t            mid       = pixel_t((low.value() + high.value()) / 2);
        formatting_context probe_ctx = before;
        if(layout_with(mid, &probe_ctx) <= lines)
        {
            high = mid;
        } else
        {
            low = mid;
        }
    }
    *fmt_ctx      = before;
    m_align_extra = self_size.render_width.value - high;
    layout_with(high, fmt_ctx);
    m_align_extra = 0_px;
    fxw().m_balance_valid = !before.has_floats();
    fxw().m_balance_gen   = gen;
    fxw().m_balance_in    = in_w;
    fxw().m_balance_lines = lines;
    fxw().m_balance_out   = high;
}

void yurba::html::render_item_inline_context::fix_line_width(element_float flt, const containing_block_context& self_size,
                                                          formatting_context* fmt_ctx)
{
    split_for_layout();
    if(!m_line_boxes.empty())
    {
        auto el_front = m_line_boxes.back()->get_first_text_part();

        std::vector<std::shared_ptr<render_item>> els;
        bool                                      was_cleared = false;
        if(el_front && el_front->src_el()->css().get_clear() != clear_none)
        {
            if(el_front->src_el()->css().get_clear() == clear_both)
            {
                was_cleared = true;
            } else
            {
                if((flt == float_left && el_front->src_el()->css().get_clear() == clear_left) ||
                   (flt == float_right && el_front->src_el()->css().get_clear() == clear_right))
                {
                    was_cleared = true;
                }
            }
        }

        if(!was_cleared)
        {
            std::list<std::unique_ptr<line_box_item>> items = std::move(m_line_boxes.back()->items());
            m_line_boxes.pop_back();

            bool saved  = m_refitting;
            m_refitting = true;
            for(auto& item : items)
            {
                place_inline(std::move(item), self_size, fmt_ctx);
            }
            m_refitting = saved;
        } else
        {
            const pixel_t line_top = m_line_boxes.back()->top();

            pixel_t line_left  = 0_px;
            pixel_t line_right = self_size.render_width;
            fmt_ctx->get_line_left_right(line_top, self_size.render_width, line_left, line_right);

            if(m_line_boxes.size() == 1)
            {
                if(src_el()->css().get_list_style_type() != list_style_type_none &&
                   src_el()->css().get_list_style_position() == list_style_position_inside)
                {
                    pixel_t sz_font  = src_el()->css().get_font_size();
                    line_left       += sz_font;
                }

                if(pixel_t(src_el()->css().get_text_indent().val()) != 0_px)
                {
                    line_left += src_el()->css().get_text_indent().calc_percent(self_size.width);
                }
            }

            auto items  = m_line_boxes.back()->new_width(line_left, line_right);
            bool saved  = m_refitting;
            m_refitting = true;
            for(auto& item : items)
            {
                place_inline(std::move(item), self_size, fmt_ctx);
            }
            m_refitting = saved;
        }
    }
}

std::list<std::unique_ptr<yurba::html::line_box_item>> yurba::html::render_item_inline_context::finish_last_box(
    bool end_of_render, const containing_block_context& self_size)
{
    std::list<std::unique_ptr<line_box_item>> ret;

    if(!m_line_boxes.empty())
    {
        ret = m_line_boxes.back()->finish(end_of_render, self_size);

        if(m_line_boxes.back()->is_empty() && end_of_render)
        {
            m_line_boxes.pop_back();
        } else
        {
            m_rendered_width.merge(m_line_boxes.back()->get_rendered_width());
        }
    }
    return ret;
}

yurba::html::pixel_t yurba::html::render_item_inline_context::new_box(const std::unique_ptr<line_box_item>& el,
                                                                const containing_block_context&       self_size,
                                                                formatting_context*                   fmt_ctx)
{
    auto    items    = finish_last_box(false, self_size);
    pixel_t line_top = 0_px;
    if(!m_line_boxes.empty())
    {
        line_top = m_line_boxes.back()->bottom();
    }
    line_top = fmt_ctx->get_cleared_top(el->get_el(), line_top);

    pixel_t first_line_margin = 0_px;
    pixel_t text_indent       = 0_px;
    if(m_line_boxes.empty())
    {
        if(src_el()->css().get_list_style_type() != list_style_type_none &&
           src_el()->css().get_list_style_position() == list_style_position_inside)
        {
            first_line_margin = src_el()->css().get_font_size();
        }
        if(pixel_t(src_el()->css().get_text_indent().val()) != 0_px)
        {
            text_indent = src_el()->css().get_text_indent().calc_percent(self_size.width);
        }
    }

    formatting_context::el_position el_pos;
    el_pos.container_width  = self_size.render_width;
    el_pos.el_pos           = el->pos();
    el_pos.el_pos.y         = line_top;
    el_pos.el_pos.x         = 0;
    el_pos.el_pos.width    += text_indent + first_line_margin;
    auto new_pos            = fmt_ctx->place_to_left(el_pos);

    m_line_boxes.emplace_back(std::make_unique<line_box>(new_pos.top, new_pos.left + first_line_margin + text_indent,
                                                         new_pos.left + new_pos.width, css().line_height(),
                                                         css().get_font_metrics(), css().get_text_align()));
    if(m_align_extra != 0_px) m_line_boxes.back()->set_align_extra(m_align_extra);
    m_line_boxes.back()->set_rtl(css().get_direction() == direction_rtl);

    for(auto& it : items)
    {
        m_line_boxes.back()->add_item(std::move(it));
    }

    return new_pos.top;
}

void yurba::html::render_item_inline_context::place_inline(std::unique_ptr<line_box_item>  item,
                                                        const containing_block_context& self_size,
                                                        formatting_context*             fmt_ctx)
{
    if(item->get_el()->src_el()->css().get_display() == display_none)
    {
        return;
    }

    if(item->get_el()->src_el()->is_float())
    {
        pixel_t line_top = 0_px;
        if(!m_line_boxes.empty())
        {
            line_top = m_line_boxes.back()->top();
        }
        auto rw = place_float(item->get_el(), line_top, self_size, fmt_ctx);
        m_rendered_width.merge(rw);
        return;
    }

    if(item->get_type() == line_box_item::type_text_part)
    {
        if(item->get_el()->src_el()->is_inline_box())
        {
            // content box: render_width, not width, with border-box sizing
            pixel_t     min_rendered_width;
            const auto& el_width = item->get_el()->src_el()->css().get_width();
            if(el_width.is_predefined() && el_width.predef() == width_auto && intrinsic_used("inline") &&
               item->get_el()->fits_by_intrinsic())
            {
                auto    s   = item->get_el()->intrinsic(self_size, fmt_ctx);
                pixel_t fit = std::min(s.max_content, std::max(s.min_content, static_cast<pixel_t>(self_size.render_width)));
                min_rendered_width = item->get_el()->render_fit(0_px, 0_px, self_size, fit, fmt_ctx).natural_width;
            } else
            {
                min_rendered_width =
                    item->get_el()->render(0_px, 0_px, self_size.new_width(self_size.render_width), fmt_ctx).natural_width;
                if(min_rendered_width < item->get_el()->width() && el_width.is_predefined())
                {
                    item->get_el()->render(0_px, 0_px, self_size.new_width(min_rendered_width), fmt_ctx);
                }
            }
            item->set_rendered_min_width(min_rendered_width);
        } else if(item->get_el()->src_el()->css().get_display() == display_inline_text)
        {
            yurba::html::size sz;
            if(auto* frag = item->get_el()->text_fragment())
            {
                auto* text = static_cast<el_text*>(item->get_el()->src_el().get());
                text->measure_fragment(*frag);
                frag->m_frag_flags &= ~(render_text::frag_show_hyphen | render_text::frag_hyphen_outside);
                sz = frag->m_frag_size;
                frag->m_glued_width = 0_px;
                if(!frag->glue_next().empty())
                {
                    pixel_t w = sz.width;
                    for(const auto& weak : frag->glue_next())
                    {
                        if(auto next = weak.lock())
                        {
                            text->measure_fragment(*next);
                            w += next->m_frag_size.width;
                        }
                    }
                    frag->m_glued_width = w;
                }
                item->set_rendered_min_width(sz.width + frag->m_hyphen_width);
            } else
            {
                auto* text = dynamic_cast<el_text*>(item->get_el()->src_el().get());
                if(text) text->piece_size(item->get_el(), sz);
                else item->get_el()->src_el()->get_content_size(sz, self_size.render_width);
                item->set_rendered_min_width(text && text->wraps_in_min_content(item->get_el().get())
                                                 ? std::min(sz.width, text->widest_character_width(item->get_el().get()))
                                                 : sz.width);
                item->set_rendered_natural_width(sz.width);
                // a nowrap span's whole text moves to the next line
                auto par = text ? text->parent() : nullptr;
                auto ws  = src_el()->css().get_white_space();
                if(par && !item->get_el()->is_white_space() && ws != white_space_nowrap && ws != white_space_pre &&
                   (par->css().get_white_space() == white_space_nowrap || par->css().get_white_space() == white_space_pre))
                {
                    pixel_t run   = 0_px;
                    bool    first = true;
                    for(const auto& child : par->children())
                    {
                        if(!child->is_text()) continue;
                        if(first && child->is_white_space()) continue;
                        if(first && child.get() != text) break;
                        auto* piece = item->get_el()->as_text();
                        if(first && piece && piece->has_piece())
                        {
                            const std::string& t = text->display_text();
                            size_t lead = t.find_first_not_of(" \t\n\r\f");
                            if(piece->m_piece != render_text::piece_word || piece->m_piece_begin != lead) break;
                        }
                        first = false;
                        size csz;
                        child->get_content_size(csz, self_size.render_width);
                        run += csz.width;
                    }
                    item->set_run_width(run);
                }
            }
            item->get_el()->pos() = sz;
        }
    }

    // an inline box's end edge stays with the word before it: when the edge doesn't fit, both go to the next line
    if(item->get_type() == line_box_item::type_inline_end && item->width() > 0_px && !m_line_boxes.empty() &&
       !is_one_of(src_el()->css().get_white_space(), white_space_nowrap, white_space_pre))
    {
        auto tail = m_line_boxes.back()->take_tail_for_edge(item->width());
        if(!tail.empty())
        {
            new_box(item, self_size, fmt_ctx);
            for(auto& t : tail) m_line_boxes.back()->add_item(std::move(t));
        }
    }

    bool add_box = true;

    // a first word that doesn't fit beside floats moves the line down, CSS 2.2 §9.5
    if(!m_line_boxes.empty() && item->get_type() == line_box_item::type_text_part &&
       !m_line_boxes.back()->get_last_text_part() && !item->get_el()->is_break() &&
       !item->get_el()->is_white_space() && !m_balancing && !m_refitting &&
       (self_size.size_mode & containing_block_context::size_mode_content) == 0 && !render_item::measuring_min_content())
    {
        auto&   line  = m_line_boxes.back();
        pixel_t need  = line->width() + item->width();
        pixel_t avail = line->line_right() - line->left();
        if(need > avail && avail < self_size.render_width)
        {
            pixel_t indent = m_line_boxes.size() == 1 ? line->left() : 0_px; // text-indent or an inside marker
            formatting_context::el_position el_pos;
            el_pos.container_width = self_size.render_width;
            el_pos.el_pos          = item->get_el()->pos();
            el_pos.el_pos.y        = line->top();
            el_pos.el_pos.x        = 0;
            el_pos.el_pos.width    = need;
            auto new_pos           = fmt_ctx->place_to_left(el_pos);
            if(new_pos.top > line->top())
            {
                auto carried = std::move(line->items());
                bool first   = m_line_boxes.size() == 1;
                m_line_boxes.pop_back();
                pixel_t start = new_pos.left + (first ? std::max(0_px, indent - new_pos.left) : 0_px);
                m_line_boxes.emplace_back(std::make_unique<line_box>(new_pos.top, start, new_pos.left + new_pos.width,
                                                                     css().line_height(), css().get_font_metrics(),
                                                                     css().get_text_align()));
                if(m_align_extra != 0_px) m_line_boxes.back()->set_align_extra(m_align_extra);
                m_line_boxes.back()->set_rtl(css().get_direction() == direction_rtl);
                for(auto& it : carried) m_line_boxes.back()->add_item(std::move(it));
            }
        }
    }

    if(!m_line_boxes.empty())
    {
        if(m_line_boxes.back()->can_hold(item, src_el()->css().get_white_space()))
        {
            add_box = false;
        } else if(((self_size.size_mode & containing_block_context::size_mode_content) || render_item::measuring_min_content()) &&
                  item->get_type() == line_box_item::type_text_part)
        {
            // for min-content only overflow-wrap: anywhere breaks an earlier split
            auto* frag = item->get_el()->text_fragment();
            if(frag && (frag->m_frag_flags & render_text::frag_glue) && item->get_el()->src_el()->is_text() &&
               !static_cast<el_text*>(item->get_el()->src_el().get())->wraps_in_min_content(item->get_el().get()))
            {
                add_box = false;
            }
        }
    }
    if(add_box)
    {
        std::list<std::unique_ptr<line_box_item>> tail;
        auto ws = src_el()->css().get_white_space();
        if(!m_line_boxes.empty() && ws != white_space_nowrap && ws != white_space_pre)
        {
            tail = m_line_boxes.back()->take_glued_tail(item);
        }
        new_box(item, self_size, fmt_ctx);
        for(auto& t : tail) m_line_boxes.back()->add_item(std::move(t));
    }

    if(!item->get_el()->src_el()->is_inline())
    {
        if(m_line_boxes.size() == 1)
        {
            if(collapse_top_margin())
            {
                pixel_t shift = item->get_el()->margin_top();
                if(shift >= 0_px)
                {
                    m_line_boxes.back()->y_shift(-shift);
                }
            }
        } else
        {
            const pixel_t prev_margin = m_line_boxes[m_line_boxes.size() - 2]->bottom_margin();
            const pixel_t shift       = std::min(prev_margin, item->get_el()->margin_top());
            if(shift >= 0_px)
            {
                m_line_boxes.back()->y_shift(-shift);
            }
        }
    }

    m_line_boxes.back()->add_item(std::move(item));
}

void yurba::html::render_item_inline_context::apply_vertical_align()
{
    const int va = src_el()->css().get_vertical_align();
    if(va != va_middle && va != va_bottom) return;
    // floats are content too: they move with the lines, and a cell holding only a float centres it (Chrome; YouTube's
    // settings toggles)
    auto is_float = [](const std::shared_ptr<render_item>& child) { return child->src_el()->css().get_float() != float_none; };
    bool    any            = !m_line_boxes.empty();
    pixel_t content_height = any ? m_line_boxes.back()->bottom() : 0_px;
    for(const auto& child : m_children)
    {
        if(!is_float(child)) continue;
        content_height = std::max(content_height, child->bottom());
        any            = true;
    }
    if(!any || m_pos.height <= content_height) return;
    const pixel_t add = va == va_middle ? (m_pos.height - content_height) / 2 : m_pos.height - content_height;
    for(auto& box : m_line_boxes) box->y_shift(add);
    for(auto& child : m_children)
    {
        if(is_float(child)) child->pos().y += add;
    }
}

yurba::html::pixel_t yurba::html::render_item_inline_context::get_first_baseline()
{
    pixel_t bl;
    if(!m_line_boxes.empty())
    {
        const auto& line = m_line_boxes.front();
        bl               = line->bottom() - line->baseline() + content_offset_top();
    } else
    {
        bl = height() - margin_bottom();
    }
    return bl;
}

yurba::html::pixel_t yurba::html::render_item_inline_context::get_last_baseline()
{
    pixel_t bl;
    if(baseline_is_bottom_edge()) return height() - margin_bottom();
    if(!m_line_boxes.empty())
    {
        const auto& line = m_line_boxes.back();
        bl               = line->bottom() - line->baseline() + content_offset_top();
    } else
    {
        bl = height();
    }
    return bl;
}

// css-sizing-3 §5 intrinsic widths without a layout
void yurba::html::render_item_inline_context::compute_intrinsic(const containing_block_context& cb,
                                                             formatting_context*             fmt_ctx,
                                                             pixel_t& min_content, pixel_t& max_content,
                                                             pixel_t& content_min)
{
    split_for_layout();
    if(css().get_writing_mode() != writing_mode_horizontal_tb || vertical_flow() != 0 || fx().m_in_vertical)
    {
        render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
        return;
    }
    for(const auto& child : m_children)
    {
        const auto& c = child->src_el()->css();
        if(!child->src_el()->is_inline() && c.get_float() == float_none && c.get_position() != element_position_absolute &&
           c.get_position() != element_position_fixed)
        {
            render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
            return;
        }
    }
    calc_outlines(cb.render_width);
    // children's percentages of this width are cyclic
    containing_block_context inner = calculate_containing_block_context(cb).new_width(0_px, containing_block_context::size_mode_content);
    inner.intrinsic                = true;
    // exactly zero: a negative width would leave overflow-wrap words split
    inner.width        = 0_px;
    inner.render_width = 0_px;

    pixel_t min_w         = 0_px;
    pixel_t max_w         = 0_px;
    pixel_t line          = 0_px;  // max-content width of the current line
    pixel_t pending_space = 0_px;  // collapsible spaces, counted once content follows them on the line
    pixel_t pending_run   = 0_px;  // same, within the run; white-space: nowrap spaces don't break
    bool    line_content  = false; // line has content, so a collapsible space at its start is skipped
    bool    edges_only    = false; // line has only inline box edges, so a space after them is at its start
    bool    after_space   = false; // last item was a collapsible space
    pixel_t run           = 0_px;  // width since the last break opportunity
    bool    break_before  = true;  // break opportunity before the next item
    std::shared_ptr<render_item> prev_word; // adjacent previous word, see line_box::break_between
    std::shared_ptr<render_item> word_before; // and the one right before it
    bool    hyphen_before = false; // previous fragment ended at a hyphenation point, handled there
    bool    glue_next     = false; // last item was an inline box's start edge
    bool    space_break   = false; // break_before comes from a space; then it is there after a box's end edge too
    bool    nowrap_space  = false; // last item was a space that doesn't break, whatever follows
    bool    nonspace      = false; // line has content other than preserved spaces
    el_text* skip_split   = nullptr; // text whose overflow fragments count as one word

    auto wraps    = [](white_space ws) { return ws != white_space_nowrap && ws != white_space_pre; };
    // leading pre-wrap spaces hang when alone on the line, adding no min-content
    pixel_t lead_hang = 0_px;
    auto end_line = [&]() {
        max_w         = std::max(max_w, line);
        min_w         = std::max(min_w, nonspace ? run : run - lead_hang);
        lead_hang     = 0_px;
        line          = 0_px;
        run           = 0_px;
        pending_space = 0_px;
        pending_run   = 0_px;
        line_content  = false;
        edges_only    = false;
        nonspace      = false;
        after_space   = false;
        break_before  = true;
        nowrap_space  = false;
    };
    // YURBA_HTML_INTRINSIC_TRACE=<class or id> prints that box's items
    bool trace = false;
    if(const char* t = yurba::html::render_item::intrinsic_trace())
    {
        const char* id  = src_el()->get_attr("id");
        const char* cls = src_el()->get_attr("class");
        trace           = (id && strstr(id, t)) || (cls && strstr(cls, t));
        if(t[0] == '/')
        {
            std::string p = intrinsic_path(src_el());
            size_t      n = strlen(t);
            trace         = p.size() >= n && p.compare(p.size() - n, n, t) == 0;
        }
    }
    auto add = [&](pixel_t w, pixel_t min_piece, bool breakable_before) {
        if(trace)
        {
            fprintf(stderr, "  item w=%.2f piece=%.2f break=%d pending=%.2f pending_run=%.2f run=%.2f line=%.2f\n", (float) w,
                    (float) min_piece, (int) breakable_before, (float) pending_space, (float) pending_run, (float) run,
                    (float) line);
        }
        if(breakable_before)
        {
            min_w = std::max(min_w, run);
            run   = 0_px;
        } else
        {
            run += pending_run;
        }
        pending_run   = 0_px;
        line         += pending_space + w;
        pending_space = 0_px;
        glue_next     = false;
        space_break   = false;
        nowrap_space  = false;
        nonspace      = true;
        run          += min_piece;
        min_w         = std::max(min_w, run);
        line_content  = true;
        edges_only    = false;
        after_space   = false;
    };
    // percentages are cyclic here and resolve against 0
    auto edge = [](const std::shared_ptr<render_item>& r, bool start) {
        const auto& c   = r->src_el()->css();
        auto        len = [](const css_length& l) { return l.is_predefined() ? 0_px : l.calc_percent(0_px); };
        return start ? len(c.get_margins().left) + len(c.get_borders().left.width) + len(c.get_padding().left)
                     : len(c.get_margins().right) + len(c.get_borders().right.width) + len(c.get_padding().right);
    };

    {
        const auto& indent = css().get_text_indent();
        if(!indent.is_predefined() && !indent.has_percentage() && indent.calc_percent(0_px) > 0_px)
        {
            pixel_t w  = indent.calc_percent(0_px);
            line      += w;
            run       += w;
        }
    }

    // A soft hyphen that ends a text shows its hyphen when the line breaks right after it (the next content follows
    // without a space) or the block ends there; a <br> or a space after it puts the line's end elsewhere (Chrome's)
    pixel_t trailing_min = 0_px, trailing_hyphen = 0_px;
    bool    trailing_pending = false, trailing_spaced = false;

    go_inside_inline              go_inside;
    inline_or_positioned_selector select;
    elements_iterator             iter(true, &go_inside, &select);
    iter.process(shared_from_this(), [&](const std::shared_ptr<render_item>& el, iterator_item_type type) {
        const auto& src = el->src_el();
        const auto& c   = src->css();
        if(trailing_pending && type == iterator_item_type_child)
        {
            if(el->is_break()) trailing_pending = false;
            else if(el->is_white_space()) trailing_spaced = true;
            else
            {
                if(!trailing_spaced) min_w = std::max(min_w, trailing_min);
                trailing_pending = false;
            }
        }
        if(trace)
        {
            std::string t;
            src->get_text(t);
            fprintf(stderr, "INTRINSIC-TRACE <%s> type %d display %d space %d/%d break %d ws %d break_before %d \"%s\"\n",
                    src->get_tagName(), (int) type, (int) c.get_display(), (int) el->is_space(), (int) el->is_white_space(),
                    (int) el->is_break(), (int) c.get_white_space(), (int) break_before, t.substr(0, 30).c_str());
        }
        // a <br> comes as a start and an end
        if(el->is_break() && type != iterator_item_type_child)
        {
            if(type == iterator_item_type_start_parent) end_line();
            return;
        }
        if(type == iterator_item_type_start_parent || type == iterator_item_type_end_parent)
        {
            pixel_t w = edge(el, type == iterator_item_type_start_parent);
            if(w != 0_px)
            {
                const bool start = type == iterator_item_type_start_parent;
                // an end edge stays with the word before it; a space between them breaks after the edge
                if(start && break_before && line_content)
                {
                    min_w = std::max(min_w, run);
                    run   = 0_px;
                } else
                {
                    run += pending_run;
                }
                pending_run   = 0_px;
                line         += w;
                run          += w;
                min_w         = std::max(min_w, run);
                if(!line_content) edges_only = true;
                line_content  = true;
                if(start || !space_break) break_before = space_break = false;
                glue_next = start;
            }
            return;
        }
        if(c.get_position() == element_position_absolute || c.get_position() == element_position_fixed) return;
        if(c.get_float() != float_none)
        {
            auto s = el->intrinsic(inner, fmt_ctx);
            min_w  = std::max(min_w, s.min_content);
            if(c.get_clear() != clear_none)
            {
                max_w = std::max(max_w, line);
                line  = 0_px;
            }
            line += s.max_content;
            return;
        }
        if(el->is_break())
        {
            end_line();
            return;
        }
        if(c.get_display() != display_inline_text)
        {
            auto s    = el->intrinsic(inner, fmt_ctx);
            bool wrap = wraps(src->parent() ? src->parent()->css().get_white_space() : white_space_normal);
            // between two elements it is the white-space of their common ancestor, not the parent's
            const bool junction = prev_word && line_box::junction_wraps(prev_word, el);
            add(s.max_content, s.min_content, (wrap || junction) && line_content && !glue_next && !nowrap_space);
            glue_next    = false;
            break_before = wrap;
            prev_word.reset();
            return;
        }
        white_space ws = c.get_white_space();
        if(el->is_space())
        {
            size sz;
            if(auto* t = dynamic_cast<el_text*>(src.get())) t->piece_size(el, sz);
            else src->get_content_size(sz, 0_px);
            if(el->is_white_space())
            {
                // a wrapping space after a non-wrapping one still breaks
                if(!line_content || edges_only || after_space)
                {
                    if(line_content && !edges_only && wraps(ws))
                    {
                        break_before = true;
                        space_break  = true;
                        nowrap_space = false;
                        pending_run  = 0_px;
                    }
                    return;
                }
                after_space    = true;
                pending_space += sz.width;
                nowrap_space    = !wraps(ws);
                if(wraps(ws))
                {
                    break_before = true;
                    space_break  = true;
                } else
                {
                    pending_run  += sz.width;
                    break_before  = false;
                }
            } else
            {
                line          += pending_space + sz.width;
                pending_space  = 0_px;
                line_content   = true;
                edges_only     = false;
                // spaces at a line start don't break
                if(ws == white_space_pre || !nonspace)
                {
                    run          += sz.width;
                    if(ws == white_space_pre) min_w = std::max(min_w, run);
                    else lead_hang += sz.width;
                    break_before  = false;
                } else
                {
                    break_before = true;
                    space_break  = true;
                }
                nowrap_space = ws == white_space_pre;
            }
            prev_word.reset();
            return;
        }
        auto*   text         = dynamic_cast<el_text*>(src.get());
        pixel_t w            = 0_px;
        pixel_t hyphen       = 0_px;
        bool    hyphen_after = false;
        bool    ends_text    = false; // a fragment with a hyphen at the text's end (a trailing soft hyphen)
        bool    glued        = false;
        bool    inner_break  = false; // fragment after a break opportunity inside the word (word-break: break-all)
        if(text && skip_split == text && el->text_fragment() && (el->text_fragment()->m_frag_flags & render_text::frag_glue))
        {
            return;
        }
        skip_split = nullptr;
        if(el->text_fragment() && el->text_fragment()->m_overflow_split)
        {
            skip_split = text;
            size sz;
            text->piece_size(el, sz);
            w             = sz.width;
            hyphen_before = false;
        } else if(auto* frag = el->text_fragment())
        {
            text->measure_fragment(*frag);
            w            = frag->m_frag_size.width;
            hyphen_after = (frag->m_frag_flags & render_text::frag_hyphen) != 0;
            ends_text    = frag->m_frag_end >= (frag->has_piece() ? frag->m_piece_end : text->display_text().size());
            hyphen       = frag->m_hyphen_width;
            glued        = (frag->m_frag_flags & render_text::frag_glue) != 0;
            inner_break  = frag->m_frag_begin > (frag->has_piece() ? frag->m_piece_begin : 0) && !glued && !hyphen_before;
            hyphen_before = hyphen_after;
        } else
        {
            size sz;
            if(text) text->piece_size(el, sz);
            else src->get_content_size(sz, 0_px);
            w             = sz.width;
            hyphen_before = false;
        }
        // the space's own white-space decides the opportunity after it
        bool breakable = !glued && (break_before || (inner_break && wraps(ws)) ||
                                    (prev_word && line_box::junction_wraps(prev_word, el) && line_box::break_between(prev_word, el, word_before)));
        if(text && wraps(ws) && text->wraps_in_min_content(el.get()))
        {
            add(w, std::min(w, text->widest_character_width(el.get())), true);
            run          = 0_px;
            break_before = true;
        } else
        {
            add(w, w, breakable);
            break_before = false;
            if(hyphen_after && wraps(ws))
            {
                if(ends_text)
                {
                    trailing_min     = run + hyphen;
                    trailing_hyphen  = hyphen;
                    trailing_pending = true;
                    trailing_spaced  = false;
                } else
                {
                    min_w = std::max(min_w, run + hyphen);
                }
                run          = 0_px;
                break_before = true;
            }
        }
        word_before = std::move(prev_word);
        prev_word   = el;
    });
    if(trailing_pending)
    {
        min_w  = std::max(min_w, trailing_min);
        line  += trailing_hyphen;
    }
    end_line();

    finish_intrinsic(min_w, max_w, min_content, max_content, content_min);
}

bool yurba::html::render_item_inline_context::predict_empty(pixel_t cb_width)
{
    calc_outlines(cb_width);
    if(!margins_adjoin_children(true) || !margins_adjoin_children(false)) return false;
    const auto& mh = css().get_min_height();
    if(!mh.is_predefined() && mh.val() != 0) return false;
    std::function<bool(const std::shared_ptr<render_item>&)> empty = [&](const std::shared_ptr<render_item>& el) {
        const auto& c = el->src_el()->css();
        if(c.get_display() == display_none || c.get_position() == element_position_absolute ||
           c.get_position() == element_position_fixed)
        {
            return true;
        }
        if(c.get_float() != float_none) return true;
        if(el->src_el()->is_text())
        {
            return el->is_white_space() && is_one_of(c.get_white_space(), white_space_normal, white_space_nowrap);
        }
        if(c.get_display() != display_inline || el->src_el()->is_replaced() || el->src_el()->tag() == _br_) return false;
        el->calc_outlines(cb_width);
        if(el->get_paddings().left != 0_px || el->get_paddings().right != 0_px || el->get_borders().left != 0_px ||
           el->get_borders().right != 0_px || el->get_margins().left != 0_px || el->get_margins().right != 0_px)
        {
            return false;
        }
        for(const auto& ch : el->children())
        {
            if(!empty(ch)) return false;
        }
        return true;
    };
    for(const auto& el : m_children)
    {
        if(!empty(el)) return false;
    }
    return true;
}
