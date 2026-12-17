#include "render_block_context.h"

#include "document.h"
#include "types.h"
#include <algorithm>

static bool floats_inside(const std::shared_ptr<yurba::html::render_item>& el)
{
    using namespace yurba::html;
    const unsigned pass = el->src_el()->get_document()->layout_pass();
    auto&          memo = el->fxw().m_floats_memo;
    if(memo.pass == pass) return memo.value;
    bool ret = false;
    for(const auto& ch : el->children())
    {
        const auto& c = ch->src_el()->css();
        if(c.get_float() != float_none)
        {
            ret = true;
            break;
        }
        if(c.get_display() == display_none || c.get_position() == element_position_absolute ||
           c.get_position() == element_position_fixed)
        {
            continue;
        }
        if(floats_inside(ch))
        {
            ret = true;
            break;
        }
    }
    memo.pass  = pass;
    memo.value = ret;
    return ret;
}


// block flow with margin collapsing, CSS 2.2 §8.3.1; top margins are found beforehand by top_strut
yurba::html::rendered_width yurba::html::render_item_block_context::_render_content(pixel_t /*x*/, pixel_t /*y*/,
                                                                              bool second_pass,
                                                                              const containing_block_context& self_size,
                                                                              formatting_context*             fmt_ctx)
{
    rendered_width ret_width;
    const containing_block_context kids = children_cb(self_size);
    pixel_t        cursor  = 0_px; // bottom border edge of the last in-flow box with content
    margin_strut   strut;          // margins after it, not yet collapsed into a position
    const bool     top_adj = margins_adjoin_children(true);
    margin_strut   own_top;
    own_top.add(fx().m_own_margin_top);
    bool at_top = true; // only empty boxes so far
    // pending margins after an empty cleared box; they don't collapse with this box's bottom margin
    bool strut_cleared = false;
    bool floats_at_top = top_adj && fx().m_floats_before;
    auto flow_top = [&]() { return at_top && top_adj ? cursor : cursor + strut.sum(); };

    for(const auto& el : m_children)
    {
        auto el_position = el->src_el()->css().get_position();
        if(second_pass && (el_position == element_position_absolute || el_position == element_position_fixed))
        {
            el->set_static_position(0_px, flow_top());
            continue;
        }

        if(el->src_el()->css().get_float() != float_none)
        {
            if(at_top) floats_at_top = true;
            auto rw = place_float(el, flow_top(), kids, fmt_ctx);
            ret_width.merge(rw);
            continue;
        }
        if(el->src_el()->css().get_display() == display_none) continue;
        if(el_position == element_position_absolute || el_position == element_position_fixed)
        {
            el->defer_static_render(0_px, flow_top(), self_size);
            continue;
        }

        pixel_t child_x     = 0_px;
        pixel_t child_width = self_size.render_width;
        // a spanner's margins don't collapse with the columns around it
        const bool spanner = fx().m_span_width > 0_px && is_column_spanner(*el);
        if(spanner) child_width = fx().m_span_width;

        el->fx_set(&flow_part::m_floats_before, at_top && top_adj && floats_at_top);
        margin_strut el_top = el->top_strut(self_size.width);
        margin_strut joined = strut;
        joined.add(el_top);
        // matches Chrome: a new BFC after floats keeps its margin beside them, drops it below them
        bool separated = at_top && floats_at_top && el->src_el()->is_block_formatting_context();
        pixel_t border_top = at_top && top_adj ? cursor : cursor + joined.sum();
        if(spanner)
        {
            border_top = cursor + strut.sum() + el_top.sum();
            joined     = el_top;
        }
        if(separated) border_top = cursor + joined.sum();
        bool    cleared     = separated;
        if(el->src_el()->css().get_clear() != clear_none)
        {
            pixel_t below = fmt_ctx->get_cleared_top(el, border_top);
            if(below > border_top)
            {
                // an empty box gets clearance only if its hypothetical position is above the floats
                bool    empty        = el->predict_empty(self_size.width);
                margin_strut through = strut;
                if(empty) through.add(el->through_strut(self_size.width));
                pixel_t hypothetical = at_top && top_adj ? cursor : cursor + through.sum();
                if(!empty || hypothetical < below)
                {
                    border_top = std::max(below, cursor + strut.sum());
                    cleared    = true;
                }
            }
        }
        pixel_t predicted = el_top.sum();
        auto    rw        = el->render(child_x, border_top - predicted, kids.new_width(child_width), fmt_ctx);
        if(el->get_margins().top != predicted)
        {
            pixel_t actual = el->get_margins().top;
            el_top         = margin_strut();
            el_top.add(actual);
            joined = strut;
            joined.add(el_top);
            if(!cleared) border_top = at_top && top_adj ? cursor : cursor + joined.sum();
            if(spanner) border_top = cursor + strut.sum() + actual;
            rw = el->render(child_x, border_top - actual, kids.new_width(child_width), fmt_ctx);
        }
        if(separated)
        {
            pixel_t ln_left = 0_px, ln_right = self_size.render_width;
            fmt_ctx->get_line_left_right(cursor, self_size.render_width, ln_left, ln_right);
            pixel_t need = rw.min_width;
            if(el->css().get_overflow() > overflow_visible && el->css().get_width().is_predefined())
            {
                need = el->content_offset_left() + el->content_offset_right();
            }
            if(need > ln_right - ln_left)
            {
                border_top = std::max(cursor, fmt_ctx->get_floats_height());
                rw = el->render(child_x, border_top - el->get_margins().top, kids.new_width(child_width), fmt_ctx);
            }
        }
        pixel_t child_top = border_top - el->get_margins().top;
        const css_length& el_width     = el->css().get_width();
        bool              content_size = render_item::is_content_keyword(el_width) && !el->width_keyword_resolved();
        // a button's auto width is fit-content even in block flow
        if(el_width.is_predefined() && el_width.predef() == width_auto && el->src_el()->tag() == _button_)
        {
            content_size = true;
        }
        if((el->css().get_display() == display_table && el_width.is_predefined() && !is_stretch(el_width)) || content_size)
        {
            // measured: a grid reports its max-content width only when measured
            bool keyword = el_width.is_predefined() &&
                           (el_width.predef() == width_max_content || el_width.predef() == width_min_content);
            rendered_width cw = rw;
            if(keyword)
            {
                cw = el->measure(child_x, child_top,
                                 kids.new_width(child_width, containing_block_context::size_mode_content), fmt_ctx);
            }
            pixel_t w = el_width.is_predefined() && el_width.predef() == width_min_content ? cw.min_width
                                                                                          : cw.natural_width;
            if(w < child_width || keyword)
            {
                el->render(child_x, child_top, kids.new_width(w), fmt_ctx);
            }
        }

        if(el->src_el()->is_replaced() || el->src_el()->is_block_formatting_context() ||
           el->src_el()->css().get_display() == display_table)
        {
            formatting_context::el_position el_pos;
            el_pos.el_pos           = el->pos();
            el_pos.el_pos          += el->get_margins();
            el_pos.el_pos          += el->get_paddings();
            el_pos.el_pos          += el->get_borders();
            el_pos.el_pos.width     = rw.min_width;
            // clipped overflow fits beside floats at any width
            if(el->css().get_overflow() > overflow_visible && el->css().get_width().is_predefined() &&
               el->css().get_display() != display_table && !el->src_el()->is_replaced())
            {
                el_pos.el_pos.width = el->content_offset_left() + el->content_offset_right();
            }
            el_pos.container_width  = self_size.render_width;
            el_pos.el_margins       = el->get_margins();
            auto new_pos            = fmt_ctx->place_to_left(el_pos);
            if(new_pos.found)
            {
                child_top   = new_pos.top;
                el->pos().x = new_pos.left + el->content_offset_left();
                el->pos().y = child_top + el->content_offset_top();
                border_top  = child_top + el->get_margins().top;
                if(new_pos.new_line) cleared = true;
            }
            if(new_pos.width != self_size.render_width && el->css().get_width().is_predefined())
            {
                rw = el->render(new_pos.left, new_pos.top, kids.new_width(new_pos.width), fmt_ctx);
            }
            rw.natural_width = self_size.render_width.value - new_pos.width + rw.natural_width;
        }

        pixel_t auto_margin = el->calc_auto_margins(child_width);
        if(auto_margin != 0_px)
        {
            el->pos().x += auto_margin;
        }
        ret_width.merge(rw);

        if(spanner)
        {
            at_top        = false;
            cursor        = border_top + el->pos().height + el->get_paddings().height() + el->get_borders().height() + el->get_margins().bottom;
            strut         = margin_strut();
            strut_cleared = false;
        } else if(el->fx().m_collapsed_through && cleared)
        {
            // the next margins stay inside this box
            at_top        = false;
            cursor        = border_top;
            strut         = margin_strut();
            strut_cleared = true;
        } else if(el->fx().m_collapsed_through)
        {
            if(at_top && top_adj)
            {
                own_top.add(el_top);
                own_top.add(el->fx().m_bottom_strut);
                if(floats_inside(el)) floats_at_top = true;
            } else
            {
                strut = joined;
                strut.add(el->fx().m_bottom_strut);
            }
        } else
        {
            if(at_top && top_adj && !cleared) own_top.add(el_top);
            at_top        = false;
            cursor        = border_top + el->pos().height + el->get_paddings().height() + el->get_borders().height();
            strut         = el->fx().m_bottom_strut;
            strut_cleared = false;
        }

        if(el->src_el()->css().get_position() == element_position_relative)
        {
            el->apply_relative_shift(kids);
        }
    }

    if(top_adj) bxw().m_margins.top = own_top.sum();
    margin_strut own_bottom;
    own_bottom.add(bx().m_margins.bottom);
    const bool bottom_adj = margins_adjoin_children(false, &self_size) && !strut_cleared;
    // an anonymous box has its parent's height only for its content's percentages
    if(self_size.height.type != containing_block_context::cbc_value_type_auto && self_size.height.value > 0_px &&
       !src_el()->is_anonymous())
    {
        m_pos.height   = self_size.height;
        fxw().m_bottom_strut = own_bottom;
    } else if(at_top && top_adj && bottom_adj &&
              (self_size.min_height.type == containing_block_context::cbc_value_type_none || self_size.min_height.value <= 0_px))
    {
        m_pos.height        = 0_px;
        fxw().m_collapsed_through = true;
        fxw().m_bottom_strut      = own_top;
        fxw().m_bottom_strut.add(own_bottom);
        fxw().m_bottom_strut.add(strut);
    } else if(bottom_adj)
    {
        m_pos.height     = cursor;
        fxw().m_bottom_strut   = own_bottom;
        // matches Chrome: if min-height makes it taller, children's margins end inside
        if(self_size.min_height.type == containing_block_context::cbc_value_type_none || self_size.min_height.value <= cursor)
        {
            fxw().m_bottom_strut.add(strut);
        }
        bxw().m_margins.bottom = fx().m_bottom_strut.sum();
    } else
    {
        m_pos.height   = std::max(0_px, cursor + strut.sum());
        fxw().m_bottom_strut = own_bottom;
    }

    return ret_width;
}

// own top margin plus the first children's top margins that collapse with it
yurba::html::render_item::margin_strut yurba::html::render_item_block_context::top_strut(pixel_t cb_width)
{
    const unsigned pass = src_el()->get_document()->layout_pass();
    if(fx().m_strut_memo.pass == pass && fx().m_strut_memo.cb_width == cb_width && fx().m_strut_memo.floats_before == fx().m_floats_before)
    {
        calc_outlines(cb_width);
        return fx().m_strut_memo.strut;
    }
    margin_strut s = top_strut_uncached(cb_width);
    fxw().m_strut_memo   = {pass, cb_width, fx().m_floats_before, false, s};
    return s;
}

yurba::html::render_item::margin_strut yurba::html::render_item_block_context::top_strut_uncached(pixel_t cb_width)
{
    calc_outlines(cb_width);
    margin_strut s;
    s.add(bx().m_margins.top);
    if(!margins_adjoin_children(true)) return s;
    pixel_t     cw = cb_width - content_offset_width();
    const auto& w  = css().get_width();
    if(!w.is_predefined()) cw = w.calc_percent(cb_width) - box_sizing_width();
    bool floats = fx().m_floats_before;
    for(const auto& el : m_children)
    {
        const auto& c = el->src_el()->css();
        if(c.get_float() != float_none)
        {
            floats = true;
            continue;
        }
        if(c.get_display() == display_none || c.get_position() == element_position_absolute ||
           c.get_position() == element_position_fixed)
        {
            continue;
        }
        if(floats && (el->src_el()->is_block_formatting_context() || c.get_clear() != clear_none)) break;
        el->fx_set(&flow_part::m_floats_before, floats);
        s.add(el->top_strut(cw));
        if(!el->predict_empty(cw)) break;
        if(floats_inside(el)) floats = true;
    }
    return s;
}

bool yurba::html::render_item_block_context::predict_empty(pixel_t cb_width)
{
    const unsigned pass = src_el()->get_document()->layout_pass();
    if(fx().m_empty_memo.pass == pass && fx().m_empty_memo.cb_width == cb_width)
    {
        calc_outlines(cb_width);
        return fx().m_empty_memo.value;
    }
    bool ret     = predict_empty_uncached(cb_width);
    fxw().m_empty_memo = {pass, cb_width, false, ret, {}};
    return ret;
}

bool yurba::html::render_item_block_context::predict_empty_uncached(pixel_t cb_width)
{
    calc_outlines(cb_width);
    if(!margins_adjoin_children(true) || !margins_adjoin_children(false)) return false;
    const auto& mh = css().get_min_height();
    if(!mh.is_predefined() && mh.val() != 0) return false;
    pixel_t cw = is_content_keyword(css().get_width()) ? 0_px : cb_width - content_offset_width();
    for(const auto& el : m_children)
    {
        const auto& c = el->src_el()->css();
        if(c.get_float() != float_none || c.get_display() == display_none ||
           c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
        {
            continue;
        }
        if(!el->predict_empty(cw)) return false;
    }
    return true;
}

bool yurba::html::render_item_block_context::line_baseline(bool last, pixel_t& bl)
{
    auto check = [&](const std::shared_ptr<render_item>& item) {
        const auto& c = item->css();
        if(c.get_display() == display_none || c.get_float() != float_none || c.get_position() == element_position_absolute ||
           c.get_position() == element_position_fixed)
        {
            return false;
        }
        pixel_t child = 0_px;
        if(!item->line_baseline(last, child)) return false;
        bl = content_offset_top() + item->top() + child;
        return true;
    };
    if(last)
    {
        for(auto it = m_children.rbegin(); it != m_children.rend(); ++it)
        {
            if(check(*it)) return true;
        }
    } else
    {
        for(const auto& item : m_children)
        {
            if(check(item)) return true;
        }
    }
    return false;
}

void yurba::html::render_item_block_context::apply_vertical_align()
{
    const int va = src_el()->css().get_vertical_align();
    if(va != va_middle && va != va_bottom) return;
    // out of flow boxes aren't part of the content's height, but their static position moves with it (as in Chrome)
    auto in_flow = [](const std::shared_ptr<render_item>& child) {
        const auto pos = child->src_el()->css().get_position();
        return pos != element_position_absolute && pos != element_position_fixed;
    };
    // children kept from the last layout are still moved by its shift: where the first starts, so this can run again
    bool    any = false;
    pixel_t start = 0_px, end = 0_px;
    for(const auto& child : m_children)
    {
        if(!in_flow(child)) continue;
        start = any ? std::min(start, child->top()) : child->top();
        end   = any ? std::max(end, child->bottom()) : child->bottom();
        any   = true;
    }
    if(!any) return;
    const pixel_t moved   = std::max(start, 0_px);
    const pixel_t content = end - moved;
    if(content <= 0_px) return;
    const pixel_t room = std::max(m_pos.height - content, 0_px);
    const pixel_t add  = (va == va_middle ? room / 2 : room) - moved;
    if(add == 0_px) return;
    for(auto& child : m_children)
    {
        if(in_flow(child)) child->pos().y += add;
        else child->shift_static_position(add);
    }
}

yurba::html::pixel_t yurba::html::render_item_block_context::get_first_baseline()
{
    pixel_t bl;
    if(line_baseline(false, bl)) return bl;
    return height() - margin_bottom();
}

yurba::html::pixel_t yurba::html::render_item_block_context::get_last_baseline()
{
    pixel_t bl;
    if(!baseline_is_bottom_edge() && line_baseline(true, bl)) return bl;
    return height() - margin_bottom();
}

// floats on a line sit side by side; a new BFC sits beside the floats before it
void yurba::html::render_item_block_context::compute_intrinsic(const containing_block_context& cb,
                                                            formatting_context* fmt_ctx, pixel_t& min_content,
                                                            pixel_t& max_content, pixel_t& content_min)
{
    // YURBA_HTML_INTRINSIC_BLOCK=0 always measures by layout
    static const bool off = [] { const char* v = getenv("YURBA_HTML_INTRINSIC_BLOCK"); return v && *v == '0'; }();
    if(off || css().get_writing_mode() != writing_mode_horizontal_tb || vertical_flow() != 0 || fx().m_in_vertical || css().is_multicol())
    {
        render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
        return;
    }
    calc_outlines(cb.render_width);
    containing_block_context inner =
        calculate_containing_block_context(cb).new_width(0_px, containing_block_context::size_mode_content);
    inner.intrinsic = true; // cyclic percentages act as auto
    inner.width        = 0_px;
    inner.render_width = 0_px;

    pixel_t min_w = 0_px, max_w = 0_px, floats = 0_px;
    for(const auto& child : m_children)
    {
        const auto& c = child->src_el()->css();
        if(c.get_display() == display_none || c.get_position() == element_position_absolute ||
           c.get_position() == element_position_fixed)
        {
            continue;
        }
        auto s = child->intrinsic(inner, fmt_ctx);
        if(const char* t = yurba::html::render_item::intrinsic_trace())
        {
            std::string p = intrinsic_path(src_el());
            if(t[0] == '/' && p.size() >= strlen(t) && p.compare(p.size() - strlen(t), strlen(t), t) == 0)
            {
                fprintf(stderr, "INTRINSIC-BLOCK child %s display %d float %d min %.2f max %.2f\n",
                        intrinsic_path(child->src_el()).c_str(), (int) c.get_display(), (int) c.get_float(),
                        (float) s.min_content, (float) s.max_content);
            }
        }
        min_w  = std::max(min_w, s.min_content);
        if(c.get_clear() != clear_none)
        {
            max_w  = std::max(max_w, floats);
            floats = 0_px;
        }
        if(c.get_float() != float_none)
        {
            floats += s.max_content;
            continue;
        }
        pixel_t w = s.max_content;
        if(child->src_el()->is_block_formatting_context()) w += floats;
        max_w = std::max({max_w, floats, w});
    }
    max_w = std::max(max_w, floats);
    finish_intrinsic(min_w, max_w, min_content, max_content, content_min);
}

yurba::html::render_item::margin_strut yurba::html::render_item_block_context::through_strut(pixel_t cb_width)
{
    margin_strut s = render_item::through_strut(cb_width);
    pixel_t      cw = is_content_keyword(css().get_width()) ? 0_px : cb_width - content_offset_width();
    for(const auto& el : m_children)
    {
        const auto& c = el->src_el()->css();
        if(c.get_float() != float_none || c.get_display() == display_none ||
           c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
        {
            continue;
        }
        s.add(el->through_strut(cw));
    }
    return s;
}
