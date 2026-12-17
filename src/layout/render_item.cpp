// render_item: construction, render and measure, intrinsic sizes, outlines, margins, containing blocks, calc-size.
#include <chrono>
#include "render_item.h"
#include "render_inline.h"
#include "render_inline_context.h"
#include "line_box.h"
#include "html_tag.h"
#include "el_control.h"
#include "el_svg.h"
#include "document.h"
#include "document_container.h"
#include "types.h"
#include <algorithm>
#include <cmath>
#include <typeinfo>

#include "render_item_util.h"

const yurba::html::render_item::flow_part& yurba::html::render_item::empty_flow()
{
    static const flow_part defaults;
    return defaults;
}

const yurba::html::render_item::box_part& yurba::html::render_item::empty_box()
{
    static const box_part defaults;
    return defaults;
}

yurba::html::render_item::render_item(std::shared_ptr<element> _src_el) :
    m_element(std::move(_src_el))
{
    s_created.fetch_add(1, std::memory_order_relaxed);
    m_made_display = m_element->css().get_display();
    init_outlines();
}

void yurba::html::render_item::init_outlines()
{
    document::ptr doc = src_el()->get_document();
    auto          fm  = css().get_font_metrics();

    // a text item has none: its box part stays missing (bx_set)
    margins m, p, b;
    m.left   = doc->to_pixels(src_el()->css().get_margins().left, fm, 0_px);
    m.right  = doc->to_pixels(src_el()->css().get_margins().right, fm, 0_px);
    m.top    = doc->to_pixels(src_el()->css().get_margins().top, fm, 0_px);
    m.bottom = doc->to_pixels(src_el()->css().get_margins().bottom, fm, 0_px);

    p.left   = doc->to_pixels(src_el()->css().get_padding().left, fm, 0_px);
    p.right  = doc->to_pixels(src_el()->css().get_padding().right, fm, 0_px);
    p.top    = doc->to_pixels(src_el()->css().get_padding().top, fm, 0_px);
    p.bottom = doc->to_pixels(src_el()->css().get_padding().bottom, fm, 0_px);

    b.left   = doc->to_pixels(src_el()->css().get_borders().left.width, fm, 0_px);
    b.right  = doc->to_pixels(src_el()->css().get_borders().right.width, fm, 0_px);
    b.top    = doc->to_pixels(src_el()->css().get_borders().top.width, fm, 0_px);
    b.bottom = doc->to_pixels(src_el()->css().get_borders().bottom.width, fm, 0_px);
    bx_set(&box_part::m_margins, m);
    bx_set(&box_part::m_padding, p);
    bx_set(&box_part::m_borders, b);
    add_scrollbar_room();
}

yurba::html::transform_matrix yurba::html::render_item::vertical_matrix(pixel_t x, pixel_t y) const
{
    double cx = (double) (float) (x + m_pos.x), cy = (double) (float) (y + m_pos.y);
    if(fx().m_vertical > 0)
    {
        return transform_matrix::translate(cx + (float) fx().m_vlog_height, cy) * transform_matrix::rotate(3.14159265358979 / 2) *
               transform_matrix::translate(-cx, -cy);
    }
    return transform_matrix::translate(cx, cy + (float) fx().m_vlog_width) * transform_matrix::rotate(-3.14159265358979 / 2) *
           transform_matrix::translate(-cx, -cy);
}

void yurba::html::render_item::flip_block_axis()
{
    const bool inline_box = dynamic_cast<render_item_inline*>(this) != nullptr;
    if(!inline_box)
    {
        if(fx().m_block_flipped) return; // laid out before and not since: already mirrored
        fxw().m_block_flipped = true;
        const pixel_t height = m_pos.height;
        if(auto* ic = dynamic_cast<render_item_inline_context*>(this))
        {
            for(const auto& lb : ic->line_boxes()) lb->y_shift(height - lb->top() - lb->bottom());
        }
        for(const auto& child : m_children)
        {
            const auto& c = child->src_el()->css();
            if(is_one_of(c.get_position(), element_position_absolute, element_position_fixed)) continue;
            if(dynamic_cast<render_item_inline*>(child.get()) ||
               (c.get_float() == float_none && is_one_of(c.get_display(), display_inline_block, display_inline_flex,
                                                         display_inline_grid, display_inline_table) &&
                dynamic_cast<render_item_inline_context*>(this)))
            {
                continue;
            }
            const pixel_t top = child->pos().y - child->content_offset_top();
            child->pos().y    = height - top - child->height() + child->content_offset_top();
        }
    }
    for(const auto& child : m_children)
    {
        if(child->src_el()->is_text()) continue;
        child->flip_block_axis();
    }
}

int yurba::html::render_item::vertical_flow() const
{
    const auto& c   = src_el()->css();
    int         dir = c.vertical_direction();
    if(!dir || src_el()->is_root() || src_el()->is_replaced() || src_el()->is_text()) return 0;
    if(!is_one_of(c.get_display(), display_block, display_inline_block, display_flex, display_inline_flex, display_grid,
                  display_inline_grid, display_list_item, display_table_cell, display_flow_root))
    {
        return 0;
    }
    auto p = src_el()->parent();
    return p && p->css().vertical_direction() == dir ? 0 : dir;
}

yurba::html::rendered_width yurba::html::render_item::render(pixel_t x, pixel_t y,
                                                       const containing_block_context& containing_block_size,
                                                       formatting_context* fmt_ctx, bool second_pass)
{
    if(css().has_calc_size() && !fx().m_calc_size_busy && calc_size_stale(containing_block_size))
    {
        resolve_calc_size(containing_block_size);
        // The parent gave an auto width as exact; now it's the used one.
        containing_block_context cb = containing_block_size;
        if(!(css().calc_size(0).is_calc_size())) return render_calc_sized(x, y, cb, fmt_ctx, second_pass);
        cb.size_mode &= ~(containing_block_context::size_mode_exact_width | containing_block_context::size_mode_used_width);
        return render_calc_sized(x, y, cb, fmt_ctx, second_pass);
    }
    // a layout restored from the cache isn't layout damage
    const bool dmg_was_dirty = m_dmg_dirty;
    invalidate_ink();
    // a vertical box in a horizontal flow is laid out with its axes swapped
    int vdir = fx().m_in_vertical ? 0 : vertical_flow();
    if(vdir)
    {
        auto& c = src_el()->css_w();
        position vp;
        src_el()->get_document()->container()->get_viewport(vp);
        pixel_t avail = containing_block_size.height.type == containing_block_context::cbc_value_type_absolute &&
                                containing_block_size.height.value > 0_px
                            ? containing_block_size.height.value
                            : vp.height;
        containing_block_context cb = containing_block_size;
        cb.width        = containing_block_context::typed_pixel(avail, containing_block_context::cbc_value_type_absolute);
        cb.render_width = cb.width;
        cb.height       = containing_block_context::typed_pixel(containing_block_size.width.value,
                                                                containing_block_context::cbc_value_type_absolute);
        cb.min_width = cb.max_width = cb.min_height = cb.max_height =
            containing_block_context::typed_pixel(0_px, containing_block_context::cbc_value_type_none);
        cb.size_mode &= ~(containing_block_context::size_mode_exact_width | containing_block_context::size_mode_exact_height);
        fxw().m_in_vertical = true;
        c.rotate_axes(vdir);
        init_outlines();
        rendered_width ret = render(x, y, cb, fmt_ctx, second_pass);
        if(c.get_width().is_predefined() && !(cb.size_mode & containing_block_context::size_mode_content))
        {
            // by value: MSVC 14.52 compiled std::max(a, std::min(b, avail)) here into a load through a stack slot it
            // never wrote (orthogonal flex and grid items crashed)
            const pixel_t natural = avail < ret.natural_width ? avail : ret.natural_width;
            const pixel_t fit     = ret.min_width < natural ? natural : ret.min_width;
            if(fit < width())
            {
                ret = render(x, y, cb.new_width(fit, cb.size_mode), fmt_ctx, second_pass);
            }
        }
        // vertical-lr: laid out as vertical-rl, then mirrored in the block axis
        if(c.get_writing_mode() == writing_mode_vertical_lr && vdir > 0) flip_block_axis();
        c.rotate_axes(-vdir);
        fxw().m_in_vertical = false;
        fxw().m_vertical    = vdir;
        fxw().m_vlog_width  = m_pos.width;
        fxw().m_vlog_height = m_pos.height;
        auto turn = [&](margins& m) {
            margins l = m;
            if(vdir > 0)
            {
                m.right  = l.top;
                m.bottom = l.right;
                m.left   = l.bottom;
                m.top    = l.left;
            } else
            {
                m.left   = l.top;
                m.top    = l.right;
                m.right  = l.bottom;
                m.bottom = l.left;
            }
        };
        turn(bxw().m_margins);
        turn(bxw().m_padding);
        turn(bxw().m_borders);
        // the margin struts the parent collapses with were set in the turned layout: its physical bottom margin was
        // lost (a vertical-rl div's margin-bottom: 10px moved the next block 0px); a vertical box is a formatting
        // context of its own, so they are just its own margins
        fx_set(&flow_part::m_own_margin_top, bx().m_margins.top);
        fx_set(&flow_part::m_collapsed_through, false);
        {
            margin_strut own_bottom;
            own_bottom.add(bx().m_margins.bottom);
            fx_set(&flow_part::m_bottom_strut, own_bottom);
        }
        m_pos.width  = fx().m_vlog_height;
        m_pos.height = fx().m_vlog_width;
        m_pos.x      = x + content_offset_left();
        m_pos.y      = y + content_offset_top();
        ret.natural_width = ret.min_width = width();
        return ret;
    }
    if(!fx().m_in_vertical) fx_set(&flow_part::m_vertical, 0);
    calc_outlines(containing_block_size.percent_base >= 0_px ? containing_block_size.percent_base
                                                             : static_cast<pixel_t>(containing_block_size.width));

    m_pos.clear();
    m_pos.move_to(x, y);

    fx_set(&flow_part::m_own_margin_top, bx().m_margins.top);
    if(css().get_position() == element_position_sticky) src_el()->get_document()->add_sticky(shared_from_this());
    fx_set(&flow_part::m_collapsed_through, false);
    {
        margin_strut own_bottom;
        own_bottom.add(bx().m_margins.bottom);
        fx_set(&flow_part::m_bottom_strut, own_bottom);
    }
    if(margins_adjoin_children(true))
    {
        bxw().m_margins.top = top_strut(containing_block_size.percent_base >= 0_px ? containing_block_size.percent_base
                                                                            : static_cast<pixel_t>(containing_block_size.width))
                            .sum();
    }

    pixel_t content_left = content_offset_left();
    pixel_t content_top  = content_offset_top();

    m_pos.x += content_left;
    m_pos.y += content_top;

    if(src_el()->is_block_formatting_context() || (fmt_ctx == nullptr))
    {
        auto& lc = cold().layout;
        // a BFC's layout depends only on its containing block, so it's cached
        if(restore_layout(lc, x, y, containing_block_size, second_pass))
        {
            if(!dmg_was_dirty) m_dmg_dirty = false;
            return lc.ret;
        }
        formatting_context fmt;
        auto log_start = layout_log_on() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
        char log_gen[64] = {};
        if(layout_log_on() && !m_layout_dirty && lc.generation != src_el()->get_document()->layout_generation())
            snprintf(log_gen, sizeof(log_gen), "generation %d/%d", lc.generation, src_el()->get_document()->layout_generation());
        const char* log_why = !layout_log_on() ? "" : m_layout_dirty ? "dirty" :
                              lc.generation != src_el()->get_document()->layout_generation() ? log_gen :
                              lc.second_pass != second_pass ? "pass" : "cb";
        // YURBA_HTML_LAYOUTLOG_CB also logs the layout's containing block.
        static const bool log_cb = getenv("YURBA_HTML_LAYOUTLOG_CB") != nullptr;
        char log_cb_text[160] = {};
        if(layout_log_on() && log_cb)
        {
            snprintf(log_cb_text, sizeof(log_cb_text), "%s w%.2f/%d rw%.2f h%.2f/%d mode%d", log_why,
                     (float) containing_block_size.width.value, (int) containing_block_size.width.type,
                     (float) containing_block_size.render_width.value, (float) containing_block_size.height.value,
                     (int) containing_block_size.height.type, (int) containing_block_size.size_mode);
            log_why = log_cb_text;
        }
        fx_set(&flow_part::m_block_flipped, false);
        auto               ret = _render(x, y, containing_block_size, &fmt, second_pass);
        if(layout_log_on())
        {
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - log_start).count();
            static const bool log_all = getenv("YURBA_HTML_LAYOUTLOG_ALL") != nullptr;
            if(ms >= (log_all ? 0 : 1)) log_layout_time(ms, log_why);
        }
        fmt.apply_relative_shift(containing_block_size);
        if(css().get_contain() & (contain_size | contain_inline_size)) apply_size_containment(ret, containing_block_size);
        else if(css().cis_auto_width() || css().cis_auto_height()) remember_size(containing_block_size);
        check_collapsed_through();
        m_layout_dirty             = false;
        lc.generation  = src_el()->get_document()->layout_generation();
        lc.second_pass = second_pass;
        lc.cb          = containing_block_size;
        lc.x           = x;
        lc.y           = y;
        lc.pos         = m_pos;
        lc.margin_box  = bx().m_margins;
        lc.padding_box = bx().m_padding;
        lc.border_box  = bx().m_borders;
        lc.ret         = ret;
        lc.bottom_strut_pos  = fx().m_bottom_strut.pos;
        lc.bottom_strut_neg  = fx().m_bottom_strut.neg;
        lc.collapsed_through = fx().m_collapsed_through;
        // shown scrollbars take space, so lay the box out again with them
        const bool sb_v0 = fx().m_sb_v_on, sb_h0 = fx().m_sb_h_on;
        if((fx().m_sb_v_auto || fx().m_sb_h_auto) && fx().m_sb_pass < 2 && update_auto_scrollbars())
        {
            if(fx().m_sb_pass == 0 && ((fx().m_sb_v_on && !sb_v0) || (fx().m_sb_h_on && !sb_h0)) && !measuring_min_content() &&
               !(containing_block_size.size_mode & containing_block_context::size_mode_content))
            {
                src_el()->get_document()->scrollbar_shown(shared_from_this());
            }
            fxw().m_sb_pass++;
            m_layout_dirty = true;
            ret            = render(x, y, containing_block_size, fmt_ctx, second_pass);
            fxw().m_sb_pass--;
        }
        return ret;
    }

    // an in-flow block untouched by floats keeps its layout too
    const bool in_flow_cache = in_flow_cacheable();
    const bool float_free    = in_flow_cache && fmt_ctx->get_floats_height() <= y;
    if(float_free && m_cold && m_cold->layout.float_free &&
       restore_layout(m_cold->layout, x, y, containing_block_size, second_pass))
    {
        if(layout_log_on())
        {
            char why[96];
            snprintf(why, sizeof(why), "in-flow restored floats %.1f top %.1f+%.1f", (float) fmt_ctx->get_floats_height(),
                     (float) fmt_ctx->current_top(), (float) y);
            log_layout_time(0, why);
        }
        if(!dmg_was_dirty) m_dmg_dirty = false;
        return m_cold->layout.ret;
    }
    const int float_adds = fmt_ctx->float_adds();

    fmt_ctx->push_position(x + content_left, y + content_top);
    fx_set(&flow_part::m_block_flipped, false);
    auto ret = _render(x, y, containing_block_size, fmt_ctx, second_pass);
    fmt_ctx->pop_position(x + content_left, y + content_top);
    if(css().get_contain() & (contain_size | contain_inline_size)) apply_size_containment(ret, containing_block_size);
    else if(css().cis_auto_width() || css().cis_auto_height()) remember_size(containing_block_size);
    check_collapsed_through();
    m_layout_dirty = false;
    if(in_flow_cache)
    {
        auto& lc = cold().layout;
        lc.float_free        = float_free && fmt_ctx->float_adds() == float_adds;
        lc.generation        = src_el()->get_document()->layout_generation();
        lc.second_pass       = second_pass;
        lc.cb                = containing_block_size;
        lc.x                 = x;
        lc.y                 = y;
        lc.pos               = m_pos;
        lc.margin_box        = bx().m_margins;
        lc.padding_box       = bx().m_padding;
        lc.border_box        = bx().m_borders;
        lc.ret               = ret;
        lc.bottom_strut_pos  = fx().m_bottom_strut.pos;
        lc.bottom_strut_neg  = fx().m_bottom_strut.neg;
        lc.collapsed_through = fx().m_collapsed_through;
    }
    return ret;
}

// not inside a line-clamp, which changes descendants' boxes afterwards
bool yurba::html::render_item::in_flow_cacheable() const
{
    static const bool off = [] { const char* v = getenv("YURBA_HTML_INFLOW_CACHE"); return v && *v == '0'; }();
    if(off) return false;
    const auto& c = css();
    if(c.get_display() != display_block && c.get_display() != display_list_item) return false;
    if(c.get_float() != float_none || c.get_position() == element_position_absolute ||
       c.get_position() == element_position_fixed)
    {
        return false;
    }
    if(fx().m_vertical != 0 || fx().m_in_vertical || src_el()->is_replaced()) return false;
    for(auto p = parent(); p; p = p->parent())
    {
        if(p->css().get_line_clamp() != 0) return false;
        if(p->src_el()->is_block_formatting_context()) break;
    }
    return c.get_line_clamp() == 0;
}

// css-contain-2 size containment
bool yurba::html::render_item::size_contained() const
{
    return (css().get_contain() & (contain_size | contain_inline_size)) && !src_el()->is_replaced() &&
           !is_one_of(src_el()->tag(), _select_, _input_, _textarea_) &&
           !is_one_of(css().get_display(), display_table, display_inline_table, display_grid, display_inline_grid) &&
           css().vertical_direction() == 0 &&
           !fx().m_in_vertical;
}

yurba::html::pixel_t yurba::html::render_item::contain_intrinsic(const css_length& l)
{
    return l.is_predefined() ? 0_px : std::max(0_px, l.calc_percent(0_px));
}

// auto <length>: the last size laid out without containment, else the length
yurba::html::pixel_t yurba::html::render_item::contain_intrinsic_width() const
{
    if(css().cis_auto_width() && src_el()->remembered_width() >= 0) return pixel_t(src_el()->remembered_width());
    return contain_intrinsic(css().get_contain_intrinsic_width());
}

yurba::html::pixel_t yurba::html::render_item::contain_intrinsic_height() const
{
    if(css().cis_auto_height() && src_el()->remembered_height() >= 0) return pixel_t(src_el()->remembered_height());
    return contain_intrinsic(css().get_contain_intrinsic_height());
}

void yurba::html::render_item::remember_size(const containing_block_context& cb)
{
    if((cb.size_mode & containing_block_context::size_mode_content) || measuring_min_content()) return;
    if(css().cis_auto_width()) src_el()->set_remembered_width((float) m_pos.width);
    if(css().cis_auto_height()) src_el()->set_remembered_height((float) m_pos.height);
}

void yurba::html::render_item::apply_size_containment(rendered_width& ret, const containing_block_context& cb)
{
    if(!size_contained()) return;
    const auto& c = css();
    {
        pixel_t keep_min = fx().m_box_min, keep_max = fx().m_box_max;
        pixel_t w = contain_intrinsic_width();
        pixel_t mn = 0_px, mx = 0_px, cm = 0_px;
        finish_intrinsic(w, w, mn, mx, cm);
        fx_set(&flow_part::m_box_min, keep_min);
        fx_set(&flow_part::m_box_max, keep_max);
        ret.min_width     = mn;
        ret.natural_width = mx;
    }
    if(c.contains_block_size() && c.get_height().is_predefined() && !is_stretch(c.get_height()) &&
       !(cb.size_mode & containing_block_context::size_mode_exact_height))
    {
        pixel_t h = contain_intrinsic_height();
        // Containment takes the content's height away, not the box's own ratio: a size container with
        // aspect-ratio: 16 / 15 and a width is that tall (github.com's feature cards were 0 px).
        if(c.get_aspect_ratio() > 0 && !(cb.size_mode & containing_block_context::size_mode_content))
        {
            h = std::max(h, (m_pos.width + box_sizing_width()) / pixel_t(c.get_aspect_ratio()) - box_sizing_height());
        }
        if(!c.get_max_height().is_predefined() && !is_indefinite_percentage(c.get_max_height(), cb))
        {
            h = std::min(h, c.get_max_height().calc_percent(cb.height) - box_sizing_height());
        }
        if(!c.get_min_height().is_predefined() && !is_indefinite_percentage(c.get_min_height(), cb))
        {
            h = std::max(h, c.get_min_height().calc_percent(cb.height) - box_sizing_height());
        }
        m_pos.height = std::max(0_px, h);
    }
}

bool yurba::html::render_item::restore_layout(const layout_cache& c, pixel_t x, pixel_t y,
                                           const containing_block_context& cb, bool second_pass, bool ignore_heights)
{
    if(m_layout_dirty || c.generation != src_el()->get_document()->layout_generation() ||
       c.second_pass != second_pass)
    {
        return false;
    }
    // a BFC doesn't see outer floats, so context_idx doesn't matter
    auto same = [](const containing_block_context::typed_pixel& a, const containing_block_context::typed_pixel& b) {
        return a.type == b.type && (a.type == containing_block_context::cbc_value_type_none || a.value == b.value);
    };
    if(!(same(c.cb.width, cb.width) && same(c.cb.render_width, cb.render_width) && same(c.cb.min_width, cb.min_width) &&
         same(c.cb.max_width, cb.max_width) && c.cb.size_mode == cb.size_mode && c.cb.intrinsic == cb.intrinsic &&
         c.cb.percent_base == cb.percent_base))
    {
        return false;
    }
    // An auto height carries the outer box's available height down, which nothing reads unless the height is made
    // exact: github.com's footer grid was laid out at 693 and then 642.9 px of it on every frame, and each pass missed
    // the cache of all 24 cards below it.
    const bool exact_h = ((c.cb.size_mode | cb.size_mode) & containing_block_context::size_mode_exact_height) != 0;
    auto same_h = [&](const containing_block_context::typed_pixel& a, const containing_block_context::typed_pixel& b) {
        return same(a, b) || (!exact_h && a.type == containing_block_context::cbc_value_type_auto &&
                              b.type == containing_block_context::cbc_value_type_auto);
    };
    if(!ignore_heights && !(same_h(c.cb.height, cb.height) && same(c.cb.min_height, cb.min_height) &&
                            same(c.cb.max_height, cb.max_height) && c.cb.height_indefinite == cb.height_indefinite))
    {
        return false;
    }
    m_pos      = c.pos;
    m_pos.x   += x - c.x;
    m_pos.y   += y - c.y;
    bx_set(&box_part::m_margins, c.margin_box);
    {
        margin_strut cached;
        cached.pos = c.bottom_strut_pos;
        cached.neg = c.bottom_strut_neg;
        fx_set(&flow_part::m_bottom_strut, cached);
    }
    fx_set(&flow_part::m_collapsed_through, c.collapsed_through);
    bx_set(&box_part::m_padding, c.padding_box);
    bx_set(&box_part::m_borders, c.border_box);
    return true;
}

thread_local int yurba::html::render_item::s_min_content_depth = 0;
thread_local int yurba::html::render_item::s_scrollbar_probe_depth = 0;


bool yurba::html::render_item::margins_adjoin_children(bool top, const containing_block_context* self_size) const
{
    const auto& el = src_el();
    if(is_root() || !el->in_normal_flow() || el->css().get_float() != float_none || is_flex_item() || is_grid_item())
    {
        return false;
    }
    if(!is_one_of(el->css().get_display(), display_block, display_list_item) || el->is_block_formatting_context() ||
       el->is_replaced() || css().is_multicol() || fx().m_vertical != 0 || fx().m_in_vertical)
    {
        return false;
    }
    if(top) return bx().m_borders.top == 0_px && bx().m_padding.top == 0_px;
    if(bx().m_borders.bottom != 0_px || bx().m_padding.bottom != 0_px) return false;
    // an anonymous box is given its parent's height but has none of its own
    if(el->is_anonymous()) return true;
    if(self_size)
    {
        if(self_size->height.type != containing_block_context::cbc_value_type_auto && self_size->height.value > 0_px) return false;
    } else
    {
        const auto& h = css().get_height();
        if(!(h.is_predefined() || h.has_percentage())) return false;
    }
    return true;
}

yurba::html::render_item::margin_strut yurba::html::render_item::top_strut(pixel_t cb_width)
{
    calc_outlines(cb_width);
    margin_strut s;
    s.add(bx().m_margins.top);
    return s;
}

// margins collapse through a box only if its used height is zero
void yurba::html::render_item::check_collapsed_through()
{
    if(fx().m_collapsed_through && m_pos.height > 0_px)
    {
        fxw().m_collapsed_through = false;
        fxw().m_bottom_strut      = margin_strut();
        fxw().m_bottom_strut.add(bx().m_margins.bottom);
    }
}

yurba::html::render_item::margin_strut yurba::html::render_item::through_strut(pixel_t cb_width)
{
    calc_outlines(cb_width);
    margin_strut s;
    s.add(bx().m_margins.top);
    s.add(bx().m_margins.bottom);
    return s;
}

bool yurba::html::render_item::predict_empty(pixel_t /*cb_width*/)
{
    return false;
}

yurba::html::rendered_width yurba::html::render_item::measure(pixel_t x, pixel_t y,
                                                        const containing_block_context& containing_block_size,
                                                        formatting_context* fmt_ctx, bool second_pass)
{
    if(!src_el()->is_block_formatting_context() && fmt_ctx)
    {
        return render(x, y, containing_block_size, fmt_ctx, second_pass);
    }
    // content-mode sizes ignore heights unless the element uses them
    bool ignore_heights = (containing_block_size.size_mode & containing_block_context::size_mode_content) != 0 &&
                          !css().get_height().has_percentage() && !css().get_min_height().has_percentage() &&
                          !css().get_max_height().has_percentage();
    for(const auto& c : cold_or_empty().measure)
    {
        if(restore_layout(c, x, y, containing_block_size, second_pass, ignore_heights)) return c.ret;
    }
    // zero-width measuring keeps overflow-wrap: break-word words whole
    struct min_content_scope
    {
        bool on;
        explicit min_content_scope(bool on) : on(on) { if(on) s_min_content_depth++; }
        ~min_content_scope() { if(on) s_min_content_depth--; }
    } scope((containing_block_size.size_mode & containing_block_context::size_mode_content) != 0 &&
            containing_block_size.render_width.value <= content_offset_width() + pixel_t(0.01f));
    auto ret = render(x, y, containing_block_size, fmt_ctx, second_pass);
    const size_t max_entries = 64;
    auto&        cache       = cold();
    if(cache.measure.size() >= max_entries) cache.measure.erase(cache.measure.begin());
    cache.measure.push_back(cache.layout);
    return ret;
}

yurba::html::render_item::intrinsic_sizes yurba::html::render_item::intrinsic(const containing_block_context& cb,
                                                                       formatting_context*             fmt_ctx)
{
    if(css().has_calc_size() && !fx().m_calc_size_busy && calc_size_stale(cb)) resolve_calc_size(cb);
    const int gen = src_el()->get_document()->layout_generation();
    // a width from the ratio and a percentage height depends on the containing block's height, which is not in the key
    const bool by_cb_height = css().get_aspect_ratio() > 0 && css().get_height().has_percentage();
    for(const auto& c : cold_or_empty().intrinsic)
    {
        if(by_cb_height) break;
        if(c.generation == gen && c.cb_width == cb.render_width.value && c.intrinsic == cb.intrinsic)
        {
            return {c.min_content, c.max_content, c.content_min, c.box_min, c.box_max};
        }
    }
    pixel_t min_content = 0_px, max_content = 0_px, content_min = 0_px;
    if(size_contained())
    {
        calc_outlines(cb.render_width);
        pixel_t w = contain_intrinsic_width();
        finish_intrinsic(w, w, min_content, max_content, content_min);
    } else
    {
        if(css().calc_size(0).is_calc_size() && !fx().m_calc_size_busy) calc_size_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
        else compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
        aspect_ratio_intrinsic(cb, min_content, max_content);
    }
    const pixel_t box_min = fx().m_box_min, box_max = fx().m_box_max;
    // YURBA_HTML_INTRINSIC_CHECK=1 prints differences from measured sizes
    static const bool check = getenv("YURBA_HTML_INTRINSIC_CHECK") != nullptr;
    if(check)
    {
        pixel_t mn = 0_px, mx = 0_px, cm = 0_px;
        render_item::compute_intrinsic(cb, fmt_ctx, mn, mx, cm);
        if(std::fabs((float) (mn - min_content)) > 0.5f || std::fabs((float) (mx - max_content)) > 0.5f)
        {
            std::string path = intrinsic_path(src_el());
            std::string text;
            src_el()->get_text(text);
            if(text.size() > 40) text = text.substr(0, 40);
            for(auto& ch : text) if(ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
            fprintf(stderr, "INTRINSIC %s min %.2f / measured %.2f, max %.2f / measured %.2f \"%s\" [%s]\n", path.c_str(),
                    (float) min_content, (float) mn, (float) max_content, (float) mx, text.c_str(), typeid(*this).name());
        }
    }
    if(by_cb_height) return {min_content, max_content, content_min, box_min, box_max};
    auto& icache = cold().intrinsic;
    if(icache.size() >= 4) icache.erase(icache.begin());
    icache.push_back({gen, cb.render_width.value, cb.intrinsic, min_content, max_content, content_min,
                                 box_min, box_max});
    return {min_content, max_content, content_min, box_min, box_max};
}

bool yurba::html::render_item::intrinsic_used(const char* what)
{
    // whole names only; cached, since every box asks
    static const std::string list = [] {
        const char* v = getenv("YURBA_HTML_INTRINSIC_USE");
        return "," + std::string(v ? v : "float,inline,flex,abspos,keywords,flexbox,gridbox") + ",";
    }();
    static thread_local std::unordered_map<const char*, bool> answers;
    auto it = answers.find(what);
    if(it != answers.end()) return it->second;
    bool used = list.contains("," + std::string(what) + ",");
    answers[what] = used;
    return used;
}

const char* yurba::html::render_item::intrinsic_trace()
{
    static const char* t = getenv("YURBA_HTML_INTRINSIC_TRACE");
    return t;
}

bool yurba::html::render_item::fits_by_intrinsic() const
{
    const auto& c = css();
    if(src_el()->is_replaced()) return false;
    if(c.vertical_direction() != 0 || fx().m_in_vertical) return false;
    if(c.get_aspect_ratio() > 0) return false;
    if(!is_one_of(c.get_display(), display_block, display_inline_block, display_list_item, display_flow_root, display_flex,
                  display_inline_flex, display_grid, display_inline_grid))
    {
        return false;
    }
    if(!computes_intrinsic()) return false;
    auto keyword = &render_item::is_content_keyword;
    if(keyword(c.get_min_width()) || keyword(c.get_max_width())) return false;
    return true;
}

void yurba::html::render_item::compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx,
                                              pixel_t& min_content, pixel_t& max_content, pixel_t& content_min)
{
    calc_outlines(cb.render_width);
    // an orthogonal flow's width is its block size, from the ratio
    const uint32_t mode = css().vertical_direction() != 0 && !fx().m_in_vertical && css().get_aspect_ratio() > 0
                              ? containing_block_context::size_mode_normal
                              : containing_block_context::size_mode_content;
    // min-content: laid out into zero width
    rendered_width zero = measure(0_px, 0_px, cb.new_width(content_offset_width(), mode), fmt_ctx);
    min_content = zero.natural_width;
    content_min = min_content;
    fx_set(&flow_part::m_box_min, std::max(0_px, min_content - content_offset_width()));
    pixel_t avail = std::max(cb.render_width.value, pixel_t(100000));
    max_content   = measure(0_px, 0_px, cb.new_width(avail + content_offset_width(), mode),
                            fmt_ctx)
                      .natural_width;
    fx_set(&flow_part::m_box_max, std::max(fx().m_box_min, max_content - content_offset_width()));
    // a definite width is both; a table's width is only its minimum
    if(!css().get_width().is_predefined() && !css().get_width().has_percentage() && !src_el()->is_replaced())
    {
        pixel_t w = css().get_width().calc_percent(0_px) + render_offset_width();
        if(is_one_of(css().get_display(), display_table, display_inline_table))
        {
            min_content = std::max(min_content, w);
            max_content = std::max(max_content, w);
        } else
        {
            min_content = max_content = w;
        }
    }
    compressible_min(min_content);
    max_content = std::max(max_content, min_content);
}

void yurba::html::render_item::aspect_ratio_intrinsic(const containing_block_context& cb, pixel_t& min_content, pixel_t& max_content)
{
    const css_properties& style  = css();
    const css_length&     height = style.get_height();
    // a percentage of a definite height is as good as a length (a toolbar's square buttons, height: 100%)
    const bool percent = height.has_percentage();
    if(style.get_aspect_ratio() > 0 && style.get_width().is_predefined() && style.get_width().predef() == width_auto && !height.is_predefined() &&
       (!percent || cb.height.type == containing_block_context::cbc_value_type_absolute) && !src_el()->is_replaced() &&
       style.vertical_direction() == 0)
    {
        const bool    border_box = style.get_box_sizing() == box_sizing_border_box;
        const pixel_t edges      = bx().m_padding.width() + bx().m_borders.width();
        pixel_t       w          = pixel_t(height.calc_percent(percent ? cb.height.value : 0_px)) * pixel_t(style.get_aspect_ratio()) - (border_box ? edges : 0_px);
        const css_length& least  = style.get_min_width();
        if(least.is_predefined()) w = std::max(w, fx().m_box_min);
        else if(!least.has_percentage()) w = std::max(w, pixel_t(least.calc_percent(0_px)) - box_sizing_width());
        const css_length& most = style.get_max_width();
        if(!most.is_predefined() && !most.has_percentage()) w = std::min(w, pixel_t(most.calc_percent(0_px)) - box_sizing_width());
        w           = std::max(w, 0_px);
        fxw().m_box_min   = fxw().m_box_max = w;
        min_content = max_content = w + render_offset_width();
    }
}

// css-sizing-3 §5.2.2 compressible replaced elements
void yurba::html::render_item::compressible_min(pixel_t& min_content) const
{
    const auto& c = css();
    if(!compressible_control() && (!src_el()->is_replaced() || !(c.get_width().has_percentage() || c.get_max_width().has_percentage()))) return;
    auto parent_el = src_el()->parent();
    if(c.vertical_direction() != 0 && !fx().m_in_vertical && parent_el && parent_el->css().vertical_direction() == 0) return;
    pixel_t w = 0_px;
    if(!c.get_min_width().is_predefined() && !c.get_min_width().has_percentage())
    {
        w = std::max(0_px, c.get_min_width().calc_percent(0_px) - box_sizing_width());
    }
    min_content = std::min(min_content, w + content_offset_width());
}

// Text fields, selects and textareas with a percentage width, as in Chrome (only width: with max-width: 100% a text
// field keeps its size). Their min-content was their value or placeholder: skyscanner.net's destination field pushed
// the next one aside. Date and time fields and buttons keep theirs.
bool yurba::html::render_item::compressible_control() const
{
    const auto& el = src_el();
    if(!is_one_of(el->tag(), _input_, _select_, _textarea_) || !css().get_width().has_percentage()) return false;
    auto ctl = dynamic_cast<const el_control*>(el.get());
    if(!ctl) return false;
    if(el->tag() != _input_) return true;
    return is_one_of(ctl->type(), "text", "email", "search", "password", "tel", "url", "number", "file", "color");
}

// tag#id or tag[n]; must match tools/conf/layoutdump.js
std::string yurba::html::render_item::intrinsic_path(const std::shared_ptr<element>& el)
{
    std::string path;
    for(auto e = el; e && !e->is_root(); e = e->parent())
    {
        std::string seg = e->get_tagName();
        const char* id  = e->get_attr("id");
        if(id && *id)
        {
            seg += std::string("#") + id;
        } else if(auto par = e->parent())
        {
            int n = 0;
            for(const auto& sib : par->children())
            {
                if(sib == e) break;
                const char* sid = sib->get_attr("id");
                if(!sib->is_text() && !sib->is_comment() && !sib->is_anonymous() && !(sid && *sid) &&
                   !strcmp(sib->get_tagName(), e->get_tagName()))
                {
                    n++;
                }
            }
            seg += "[" + std::to_string(n) + "]";
        }
        path = "/" + seg + path;
    }
    return path;
}

void yurba::html::render_item::finish_intrinsic(pixel_t content_min_width, pixel_t content_max_width, pixel_t& min_content,
                                             pixel_t& max_content, pixel_t& content_min)
{
    // percentages are of the size being found, so they don't apply
    const auto& c = css();
    // round up to 1/64px, or words summing to the line width wrap
    auto    up   = [](pixel_t w) { return pixel_t(std::ceil((float) w * 64.0f - 0.01f) / 64.0f); };
    pixel_t cmin = up(content_min_width), cmax = up(std::max(content_max_width, content_min_width));
    fx_set(&flow_part::m_box_min, cmin);
    fx_set(&flow_part::m_box_max, cmax);
    // content-box size, -1 for none
    auto size_of = [&](const css_length& l, bool for_max) -> pixel_t {
        if(l.is_predefined())
        {
            switch(l.predef())
            {
            case width_min_content: return cmin;
            case width_max_content: return cmax;
            case width_fit_content: return for_max ? cmax : cmin;
            default:                return -1_px;
            }
        }
        if(l.has_percentage()) return -1_px;
        return std::max(0_px, l.calc_percent(0_px) - box_sizing_width());
    };
    // matches Chrome: a percentage-width slider contributes its default width
    auto*      tag    = src_el()->as_html_tag();
    const bool slider = c.get_width().has_percentage() && tag && tag->is_range_input();
    auto contribution = [&](bool for_max) {
        pixel_t w  = size_of(c.get_width(), for_max);
        if(w < 0_px) w = slider ? (for_max ? 129_px : 0_px) : for_max ? cmax : cmin;
        pixel_t mx = size_of(c.get_max_width(), for_max);
        if(mx >= 0_px) w = std::min(w, mx);
        pixel_t mn = size_of(c.get_min_width(), for_max);
        if(mn >= 0_px) w = std::max(w, mn);
        return w + content_offset_width();
    };
    min_content = contribution(false);
    max_content = contribution(true);
    {
        pixel_t w  = cmin;
        pixel_t mx = size_of(c.get_max_width(), false);
        if(mx >= 0_px) w = std::min(w, mx);
        content_min = w + content_offset_width();
    }
    compressible_min(min_content);
    max_content = std::max(max_content, min_content);
}

void yurba::html::render_item::calc_outlines(pixel_t parent_width)
{
    margins m, p, b;
    p.left  = m_element->css().get_padding().left.calc_percent(parent_width);
    p.right = m_element->css().get_padding().right.calc_percent(parent_width);

    b.left  = m_element->css().get_borders().left.width.calc_percent(parent_width);
    b.right = m_element->css().get_borders().right.width.calc_percent(parent_width);
    // top and bottom too, or a border-box height keeps stale ones
    b.top    = m_element->css().get_borders().top.width.calc_percent(parent_width);
    b.bottom = m_element->css().get_borders().bottom.width.calc_percent(parent_width);

    m.left  = m_element->css().get_margins().left.calc_percent(parent_width);
    m.right = m_element->css().get_margins().right.calc_percent(parent_width);

    m.top    = m_element->css().get_margins().top.calc_percent(parent_width);
    m.bottom = m_element->css().get_margins().bottom.calc_percent(parent_width);

    p.top    = m_element->css().get_padding().top.calc_percent(parent_width);
    p.bottom = m_element->css().get_padding().bottom.calc_percent(parent_width);
    if(bx().m_no_start_edge || bx().m_no_end_edge)
    {
        const bool rtl = m_element->css().get_direction() == direction_rtl;
        if(rtl ? bx().m_no_end_edge : bx().m_no_start_edge) p.left = b.left = m.left = 0_px;
        if(rtl ? bx().m_no_start_edge : bx().m_no_end_edge) p.right = b.right = m.right = 0_px;
    }
    // a text item has none: its box part stays missing (bx_set)
    bx_set(&box_part::m_margins, m);
    bx_set(&box_part::m_padding, p);
    bx_set(&box_part::m_borders, b);
    add_scrollbar_room();
}

// scrollbars take space between the padding box and the borders
void yurba::html::render_item::add_scrollbar_room()
{
    if(has_flow())
    {
        m_box->m_flow->m_sb_v = m_box->m_flow->m_sb_h = m_box->m_flow->m_sb_vl = m_box->m_flow->m_sb_vw = 0_px;
        m_box->m_flow->m_sb_v_auto = m_box->m_flow->m_sb_h_auto = false;
    }
    const auto& c = css();
    if(c.get_overflow() == overflow_visible || fx().m_vertical || fx().m_in_vertical || is_root()) return;
    if(!is_one_of(c.get_display(), display_block, display_inline_block, display_flex, display_inline_flex, display_grid,
                  display_inline_grid, display_list_item, display_flow_root)) return;
    if(src_el()->is_replaced() || src_el()->is_anonymous()) return;
    auto* tag = dynamic_cast<html_tag*>(src_el().get());
    if(!tag) return;
    const auto& sb     = tag->scrollbars();
    const int   ox     = c.overflow_x(), oy = c.overflow_y();
    const bool  both   = c.get_scrollbar_gutter() == scrollbar_gutter_stable_both;
    const bool  stable = c.get_scrollbar_gutter() == scrollbar_gutter_stable || both;
    if(oy == overflow_scroll || (oy == overflow_auto && (fx().m_sb_v_on || stable)) || (oy == overflow_hidden && stable))
        fxw().m_sb_vw = sb.vertical;
    fxw().m_sb_rtl = c.get_direction() == direction_rtl;
    fxw().m_sb_v   = fx().m_sb_vw * (both && stable ? 2_px : 1_px);
    fxw().m_sb_vl  = fx().m_sb_rtl || both ? fx().m_sb_vw : 0_px;
    if(ox == overflow_scroll || (ox == overflow_auto && fx().m_sb_h_on)) fxw().m_sb_h = sb.horizontal;
    fxw().m_sb_v_auto = oy == overflow_auto && sb.vertical > 0_px;
    fxw().m_sb_h_auto = ox == overflow_auto && sb.horizontal > 0_px;
    bxw().m_padding.left   += fx().m_sb_vl;
    bxw().m_padding.right  += fx().m_sb_v - fx().m_sb_vl;
    bxw().m_padding.bottom += fx().m_sb_h;
    if((fx().m_sb_v_auto || fx().m_sb_h_auto || fx().m_sb_v > 0_px || fx().m_sb_h > 0_px || has_resizer()) && !m_sb_noted)
    {
        m_sb_noted = true;
        src_el()->get_document()->note_scrollbars(weak_from_this());
    }
}

int yurba::html::render_item::resizer_axes() const
{
    const auto& c = css();
    const int   r = c.get_resize();
    if(r <= 0 || r >= 6) return 0; // none, auto
    if((c.overflow_x() == overflow_visible && c.overflow_y() == overflow_visible) || fx().m_vertical || fx().m_in_vertical || is_root())
        return 0;
    if(!is_one_of(c.get_display(), display_block, display_inline_block, display_flex, display_inline_flex, display_grid,
                  display_inline_grid, display_list_item, display_flow_root)) return 0;
    if(src_el()->is_replaced() || src_el()->is_anonymous()) return 0;
    // both; horizontal, inline; vertical, block
    return r == 1 ? 3 : (r == 2 || r == 5 ? 1 : 2);
}

bool yurba::html::render_item::resizer_box(position& rc, pixel_t x, pixel_t y) const
{
    if(!has_resizer() || !resizer_axes()) return false;
    position pad = m_pos;
    pad.x += x;
    pad.y += y;
    pad += bx().m_padding;
    const pixel_t w = std::min(std::max(fx().m_sb_vw, 15_px), pad.width);
    const pixel_t h = std::min(std::max(fx().m_sb_h, 15_px), pad.height);
    if(w <= 0_px || h <= 0_px) return false;
    rc = position(css().get_direction() == direction_rtl ? pad.x : pad.right() - w, pad.bottom() - h, w, h);
    return true;
}

bool yurba::html::render_item::is_hanging_space() const
{
    auto* t = const_cast<render_item*>(this)->as_text();
    if(!t || !t->has_piece()) return false;
    return (t->m_piece == render_text::piece_space || t->m_piece == render_text::piece_tab) &&
           css().get_white_space() != white_space_pre;
}

bool yurba::html::render_item::baseline_is_bottom_edge() const
{
    const auto& c = css();
    // a <progress> or <meter> has no baseline of its own, as in Chrome: its bar's inner flex box mustn't give one
    if(c.get_display() == display_inline_block && is_one_of(src_el()->tag(), _progress_, _meter_)) return true;
    if(c.get_display() != display_inline_block || c.get_overflow() == overflow_visible) return false;
    return !is_one_of(src_el()->tag(), _input_, _select_, _textarea_, _button_);
}

yurba::html::pixel_t yurba::html::render_item::left_overflow() const
{
    pixel_t min_left = 0_px;
    if(css().get_direction() != direction_rtl) return min_left;
    for(const auto& el : m_children)
    {
        const auto& c = el->src_el()->css();
        if(c.get_display() == display_none || c.get_position() == element_position_fixed) continue;
        min_left = std::min(min_left, el->left() + el->get_margins().left);
    }
    return min_left;
}

yurba::html::pixel_t yurba::html::render_item::calc_auto_margins(pixel_t parent_width)
{
    if(is_one_of(src_el()->css().get_display(), display_block, display_table, display_flex, display_grid,
                 display_list_item) &&
       src_el()->css().get_position() != element_position_absolute && src_el()->css().get_float() == float_none)
    {
        if(src_el()->css().get_margins().left.is_predefined() && src_el()->css().get_margins().right.is_predefined())
        {
            pixel_t el_width = m_pos.width + bx().m_borders.left + bx().m_borders.right + bx().m_padding.left + bx().m_padding.right;
            if(el_width <= parent_width)
            {
                bxw().m_margins.left  = (parent_width - el_width) / 2_px;
                bxw().m_margins.right = (parent_width - el_width) - bx().m_margins.left;
            } else
            {
                bxw().m_margins.left  = 0;
                bxw().m_margins.right = 0;
            }
            return bx().m_margins.left;
        }
        if(src_el()->css().get_margins().left.is_predefined() && !src_el()->css().get_margins().right.is_predefined())
        {
            pixel_t el_width =
                m_pos.width + bx().m_borders.left + bx().m_borders.right + bx().m_padding.left + bx().m_padding.right + bx().m_margins.right;
            bxw().m_margins.left = parent_width - el_width;
            bxw().m_margins.left = std::max<pixel_t>(bx().m_margins.left, 0_px);
            return bx().m_margins.left;
        }
        if(!src_el()->css().get_margins().left.is_predefined() && src_el()->css().get_margins().right.is_predefined())
        {
            pixel_t el_width =
                m_pos.width + bx().m_borders.left + bx().m_borders.right + bx().m_padding.left + bx().m_padding.right + bx().m_margins.left;
            bxw().m_margins.right = parent_width - el_width;
            bxw().m_margins.right = std::max<pixel_t>(bx().m_margins.right, 0_px);
            return 0_px;
        }
        // matches Chrome: for normal/stretch, text-align -webkit-center moves the box
        auto    parent = src_el()->parent();
        pixel_t box    = m_pos.width + bx().m_borders.left + bx().m_borders.right + bx().m_padding.left + bx().m_padding.right +
                      bx().m_margins.left + bx().m_margins.right;
        pixel_t free   = parent_width - box;
        const bool rtl_parent = parent && parent->css().get_direction() == direction_rtl;
        if(parent && (free > 0_px || (rtl_parent && free < 0_px)))
        {
            int js = src_el()->css().get_justify_self() & 0xFF;
            if(js == flex_align_items_auto) js = parent->css().get_justify_items() & 0xFF;
            if(js == flex_align_items_anchor_center) js = flex_align_items_center;
            pixel_t shift = -1_px;
            // rtl: an over-constrained box goes to the right, CSS 2.2 §10.3.3
            const bool rtl = parent->css().get_direction() == direction_rtl;
            switch(js)
            {
            case flex_align_items_center:
                shift = free / 2_px;
                break;
            case flex_align_items_end:
            case flex_align_items_self_end:
            case flex_align_items_flex_end:
                shift = rtl ? 0_px : free;
                break;
            case flex_align_items_right:
                shift = free;
                break;
            case flex_align_items_start:
            case flex_align_items_self_start:
            case flex_align_items_flex_start:
                shift = rtl ? free : 0_px;
                break;
            case flex_align_items_left:
                shift = 0_px;
                break;
            default:
                {
                    text_align ta = parent->css().get_text_align_keyword();
                    if(ta == text_align_webkit_center) shift = free / 2_px;
                    else if(ta == text_align_webkit_right) shift = free;
                    else if(ta == text_align_webkit_left) shift = 0_px;
                    else if(rtl) shift = free;
                }
                break;
            }
            if(shift > 0_px || (free < 0_px && shift == free))
            {
                bxw().m_margins.left  += shift;
                bxw().m_margins.right -= shift;
                return shift;
            }
        }
    }
    return 0_px;
}

void yurba::html::render_item::apply_relative_shift(const containing_block_context& containing_block_size)
{
    if(src_el()->css().get_position() == element_position_relative)
    {
        css_offsets offsets = src_el()->css().get_offsets();
        if(!offsets.left.is_predefined())
        {
            m_pos.x += offsets.left.calc_percent(containing_block_size.width);
        } else if(!offsets.right.is_predefined())
        {
            m_pos.x -= offsets.right.calc_percent(containing_block_size.width);
        }
        // CSS 2.2 §9.4.3: a percentage of a height that depends on the content is auto, so the box stays where it
        // is (bing.com's feed has top: calc(100% - 47px) inside a block as tall as the feed)
        const bool no_height = containing_block_size.height.type == containing_block_context::cbc_value_type_auto ||
                               containing_block_size.height_indefinite;
        if(!offsets.top.is_predefined())
        {
            if(!no_height || !offsets.top.has_percentage()) m_pos.y += offsets.top.calc_percent(containing_block_size.height);
        } else if(!offsets.bottom.is_predefined())
        {
            if(!no_height || !offsets.bottom.has_percentage()) m_pos.y -= offsets.bottom.calc_percent(containing_block_size.height);
        }
    }
}

std::tuple<std::shared_ptr<yurba::html::render_item>, std::shared_ptr<yurba::html::render_item>,
           std::shared_ptr<yurba::html::render_item>>
yurba::html::render_item::split_inlines()
{
    std::tuple<std::shared_ptr<yurba::html::render_item>, std::shared_ptr<yurba::html::render_item>,
               std::shared_ptr<yurba::html::render_item>>
        ret;
    for(const auto& child : m_children)
    {
        auto child_position = child->src_el()->css().get_position();
        if(child->src_el()->is_block_box() && child->src_el()->css().get_float() == float_none &&
           child_position != element_position_absolute && child_position != element_position_fixed)
        {
            std::get<0>(ret) = clone();
            std::get<1>(ret) = child;
            std::get<2>(ret) = clone();
            std::get<0>(ret)->bxw().m_no_start_edge = bx().m_no_start_edge;
            std::get<0>(ret)->bxw().m_no_end_edge   = true;
            std::get<2>(ret)->bxw().m_no_start_edge = true;
            std::get<2>(ret)->bxw().m_no_end_edge   = bx().m_no_end_edge;

            std::get<1>(ret)->parent(std::get<0>(ret));
            std::get<2>(ret)->parent(std::get<0>(ret));

            bool found = false;
            for(const auto& ch : m_children)
            {
                if(ch == child)
                {
                    found = true;
                    continue;
                }
                if(!found)
                {
                    std::get<0>(ret)->add_child(ch);
                } else
                {
                    std::get<2>(ret)->add_child(ch);
                }
            }
            break;
        }
        if(!child->children().empty() && child->src_el()->css().get_display() == display_inline)
        {
            auto child_split = child->split_inlines();
            if(std::get<0>(child_split))
            {
                std::get<0>(ret) = clone();
                std::get<1>(ret) = std::get<1>(child_split);
                std::get<2>(ret) = clone();
                std::get<0>(ret)->bxw().m_no_start_edge = bx().m_no_start_edge;
                std::get<0>(ret)->bxw().m_no_end_edge   = true;
                std::get<2>(ret)->bxw().m_no_start_edge = true;
                std::get<2>(ret)->bxw().m_no_end_edge   = bx().m_no_end_edge;

                std::get<2>(ret)->parent(std::get<0>(ret));

                bool found = false;
                for(const auto& ch : m_children)
                {
                    if(ch == child)
                    {
                        found = true;
                        continue;
                    }
                    if(!found)
                    {
                        std::get<0>(ret)->add_child(ch);
                    } else
                    {
                        std::get<2>(ret)->add_child(ch);
                    }
                }
                std::get<0>(ret)->add_child(std::get<0>(child_split));
                std::get<2>(ret)->add_child(std::get<2>(child_split));
                break;
            }
        }
    }
    return ret;
}

uint64_t yurba::html::render_item::positioned_lists_signature() const
{
    uint64_t sig = 0;
    if(has_flow() && !m_box->m_flow->m_positioned.empty())
    {
        std::vector<uintptr_t> list;
        for(const auto& p : m_box->m_flow->m_positioned) list.push_back((uintptr_t) p.get());
        std::sort(list.begin(), list.end());
        uint64_t h = (uintptr_t) this;
        for(uintptr_t p : list) h = (h ^ p) * 0x100000001b3ull;
        sig += h;
    }
    for(const auto& el : m_children) sig += el->positioned_lists_signature();
    return sig;
}

void yurba::html::render_item::positioned_lists_dump(positioned_lists& out) const
{
    if(has_flow() && !m_box->m_flow->m_positioned.empty())
    {
        auto& list = out[this];
        for(const auto& p : m_box->m_flow->m_positioned) list.push_back(p);
    }
    for(const auto& el : m_children) el->positioned_lists_dump(out);
}

std::string yurba::html::render_item::positioned_list_text(const render_item* owner, const std::vector<std::shared_ptr<render_item>>& list)
{
    std::vector<std::string> names;
    for(const auto& p : list) names.push_back(p->src_el() ? intrinsic_path(p->src_el()) : std::string("?"));
    std::sort(names.begin(), names.end());
    std::string s = owner && owner->src_el() ? intrinsic_path(owner->src_el()) : std::string("?");
    s += ":";
    for(const auto& n : names) s += " [" + n + "]";
    return s;
}

bool yurba::html::render_item::fetch_positioned()
{
    bool ret = false;

    if(has_flow()) m_box->m_flow->m_positioned.clear();

    for(auto& el : m_children)
    {
        yurba::html::element_position el_pos = el->src_el()->css().get_position();
        if(el_pos != element_position_static || el->is_layer() || el->is_z_index_item() ||
           el->src_el()->css().contains_layout() || el->src_el()->css().extra_stacking_context())
        {
            add_positioned(el);
        }
        if(!ret && (el_pos == element_position_absolute || el_pos == element_position_fixed))
        {
            ret = true;
        }
        if(el->fetch_positioned())
        {
            ret = true;
        }
    }
    return ret;
}

void yurba::html::render_item::do_static_render(pixel_t avail, pixel_t cb_width)
{
    if(!m_cold || !m_cold->static_pos.pending) return;
    m_cold->static_pos.pending = false;
    const static_render& r     = m_cold->static_pos;
    if(cb_width < 0_px) cb_width = r.cb.width;
    auto render_at = [&](pixel_t box) { render_fit(r.x, r.y, r.cb.new_width(cb_width, r.cb.size_mode), box, nullptr); };
    // shrink-to-fit, CSS 2.2 §10.3.7
    const css_length& w = src_el()->css().get_width();
    if(intrinsic_used("abspos") && w.is_predefined() && w.predef() == width_auto && fits_by_intrinsic())
    {
        pixel_t avail_box = avail >= 0_px ? avail : static_cast<pixel_t>(r.cb.width);
        auto    s         = intrinsic(r.cb.new_width(cb_width), nullptr);
        calc_outlines(cb_width); // sizes may come from the cache
        render_at(std::min(std::max(s.min_content, avail_box), s.max_content));
        return;
    }
    rendered_width rw = render(r.x, r.y, avail >= 0_px ? r.cb.new_width(avail) : r.cb, nullptr);
    if(w.is_predefined() && width_keyword_resolved())
    {
        return;
    }
    if(w.is_predefined() && (w.predef() == width_max_content || w.predef() == width_min_content))
    {
        // measured: a grid reports its max-content width only then
        rendered_width mrw = measure(0_px, 0_px, r.cb.new_width(r.cb.width, containing_block_context::size_mode_content), nullptr);
        pixel_t content = w.predef() == width_max_content ? mrw.natural_width : mrw.min_width;
        render(r.x, r.y, r.cb.new_width(content), nullptr); // measuring moved the box
    } else if(w.is_predefined())
    {
        pixel_t fill   = width();
        pixel_t target = std::min(std::max(rw.min_width, fill), rw.natural_width);
        const css_properties& c = src_el()->css();
        bool percent_limits = avail >= 0_px && (c.get_max_width().has_percentage() || c.get_min_width().has_percentage());
        if(target != fill || percent_limits) render_at(target);
    }
}

void yurba::html::render_item::add_positioned(const std::shared_ptr<yurba::html::render_item>& el)
{
    // a transformed element contains its fixed descendants, so they're drawn inside
    if(src_el()->css().get_position() != element_position_static || is_root() || contains_fixed())
    {
        fxw().m_positioned.push_back(el);
    } else
    {
        auto el_parent = parent();
        if(el_parent)
        {
            el_parent->add_positioned(el);
        }
    }
}

yurba::html::transform_matrix yurba::html::render_item::own_transform(pixel_t x, pixel_t y) const
{
    const auto& transform = src_el()->css().get_transform();
    if(transform.empty()) return transform_matrix();
    position border_box  = m_pos;
    border_box.x        += x;
    border_box.y        += y;
    border_box          += bx().m_padding;
    border_box          += bx().m_borders;
    double ox = static_cast<float>(border_box.x + src_el()->css().get_transform_origin_x().calc_percent(border_box.width));
    double oy = static_cast<float>(border_box.y + src_el()->css().get_transform_origin_y().calc_percent(border_box.height));
    return transform_matrix::translate(ox, oy) * transform_to_matrix(transform, border_box.width, border_box.height) *
           transform_matrix::translate(-ox, -oy);
}

bool yurba::html::render_item::calc_size_stale(const containing_block_context& cb) const
{
    if(css().calc_size_unresolved()) return true;
    if(cb.size_mode & containing_block_context::size_mode_exact_width) return false;
    pixel_t box = m_pos.width + bx().m_padding.width() + bx().m_borders.width() + bx().m_margins.width();
    return cb.render_width.value != fx().m_calc_size_base && std::fabs((float) (cb.render_width.value - box)) > 0.01f;
}

yurba::html::rendered_width yurba::html::render_item::render_calc_sized(pixel_t x, pixel_t y, const containing_block_context& cb,
                                                                    formatting_context* fmt_ctx, bool second_pass)
{
    fxw().m_calc_size_busy = true;
    auto ret         = render(x, y, cb, fmt_ctx, second_pass);
    fxw().m_calc_size_busy = false;
    return ret;
}

void yurba::html::render_item::drop_layout_caches()
{
    m_layout_dirty = true;
    if(m_cold)
    {
        m_cold->layout.generation = -1;
        m_cold->measure.clear();
        m_cold->intrinsic.clear();
    }
}

yurba::html::pixel_t yurba::html::render_item::table_least(const containing_block_context& cb, pixel_t min_content)
{
    pixel_t least = min_content;
    // a table reports its min-content only when measured
    if(is_one_of(css().get_display(), display_table, display_inline_table))
    {
        least = std::max(least, measure(0_px, 0_px, cb.new_width(std::max(cb.width.value, 100000_px), containing_block_context::size_mode_content), nullptr).min_width);
    }
    return std::max(least - content_offset_width(), 0_px);
}

void yurba::html::render_item::calc_size_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
                                                 pixel_t& max_content, pixel_t& content_min)
{
    auto&            c    = src_el()->css_w();
    const css_length used = c.get_width();
    fxw().m_calc_size_busy      = true;
    c.set_used_size(0, css_length::predef_value(width_auto));
    drop_layout_caches();
    compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
    // not every box type sets fx().m_box_min and fx().m_box_max
    const pixel_t box_min = table_least(cb, min_content);
    c.set_used_size(0, used);
    drop_layout_caches();
    fxw().m_calc_size_busy = false;

    const pixel_t extra = c.get_box_sizing() == box_sizing_border_box ? bx().m_padding.width() + bx().m_borders.width() : 0_px;
    const int     basis = c.calc_size(0).size_basis();
    auto          width = [&](pixel_t size) {
        calc_expr::set_size((float) (size + extra));
        return std::max(pixel_t(c.calc_size(0).calc_percent(0_px)) - extra, 0_px);
    };
    const pixel_t box_max = std::max(max_content - content_offset_width(), box_min);
    fxw().m_box_min   = width(basis == width_max_content ? box_max : box_min);
    fxw().m_box_max   = width(basis == width_min_content ? box_min : box_max);
    min_content = fx().m_box_min + content_offset_width();
    max_content = fx().m_box_max + content_offset_width();
    content_min = min_content;
}

void yurba::html::render_item::resolve_calc_size(const containing_block_context& containing_block)
{
    fxw().m_calc_size_base = containing_block.render_width.value;
    auto& c = src_el()->css_w();
    containing_block_context cb = containing_block;
    cb.size_mode &= ~(containing_block_context::size_mode_exact_width | containing_block_context::size_mode_exact_height |
                      containing_block_context::size_mode_used_width);
    fxw().m_calc_size_busy = true;
    auto stale = [this]() { drop_layout_caches(); };
    // size is the box-sizing box
    auto value = [&](int i, pixel_t size, pixel_t base) {
        calc_expr::set_size((float) size);
        c.set_used_size(i, css_length(std::max((float) c.calc_size(i).calc_percent(base), 0.0f), css_units_px));
    };
    const bool border_box = c.get_box_sizing() == box_sizing_border_box;
    auto keyword = [&](int i) {
        if(c.calc_size(i).is_calc_size()) c.set_used_size(i, css_length::predef_value(c.calc_size(i).size_basis()));
    };
    for(int i = 0; i < 6; i++) keyword(i);
    const pixel_t width_base  = cb.render_width.value;
    const pixel_t height_base = cb.height.type == containing_block_context::cbc_value_type_absolute ? cb.height.value : 0_px;
    const float   ratio       = c.get_aspect_ratio();
    auto          flex_row    = [&]() {
        return is_flex_item() && is_one_of(src_el()->parent()->css().get_flex_direction(), flex_direction_row, flex_direction_row_reverse);
    };

    // render() alone leaves shrink-to-fit to render_fit
    auto          shrinks     = [&]() {
        if(is_one_of(c.get_position(), element_position_absolute, element_position_fixed))
        {
            return c.get_offsets().left.is_predefined() || c.get_offsets().right.is_predefined();
        }
        return is_one_of(c.get_display(), display_inline_block, display_inline_flex, display_inline_grid, display_inline_table) ||
               c.get_float() != float_none;
    };

    if(c.calc_size(2).is_calc_size() || c.calc_size(4).is_calc_size())
    {
        stale();
        // the ratio mustn't limit the automatic minimum
        c.set_aspect_ratio(0);
        auto sizes = intrinsic(cb, nullptr);
        c.set_aspect_ratio(ratio);
        stale();
        calc_outlines(cb.render_width);
        const pixel_t extra = border_box ? bx().m_padding.width() + bx().m_borders.width() : 0_px;
        for(int i : {2, 4})
        {
            if(!c.calc_size(i).is_calc_size()) continue;
            int     basis = c.calc_size(i).size_basis();
            // min-width: auto: the content, or the width if less
            pixel_t automatic = 0_px;
            if(i == 2 && (is_flex_item() || ratio > 0))
            {
                const css_length& width = c.get_width();
                automatic               = sizes.box_min;
                if(!width.is_predefined() && !width.has_percentage()) automatic = std::min(automatic, pixel_t(width.calc_percent(0_px)) - extra);
            }
            pixel_t size  = basis == width_min_content ? sizes.box_min
                          : basis == width_max_content ? sizes.box_max
                          : basis == width_fit_content ? std::min(sizes.box_max, std::max(sizes.box_min, width_base - content_offset_width()))
                                                       : automatic;
            value(i, size + extra, width_base);
        }
    }
    if(c.calc_size(0).is_calc_size())
    {
        stale();
        const int     basis    = c.calc_size(0).size_basis();
        const pixel_t box_edge = border_box ? bx().m_padding.width() + bx().m_borders.width() : 0_px;
        const css_length& height = c.get_height();
        if(basis == width_auto && ratio > 0 && !height.is_predefined() && !height.has_percentage())
        {
            calc_outlines(cb.render_width);
            const pixel_t edges = bx().m_padding.width() + bx().m_borders.width();
            const pixel_t tall  = pixel_t(height.calc_percent(0_px)) + (border_box ? 0_px : bx().m_padding.height() + bx().m_borders.height());
            value(0, tall * pixel_t(ratio) - (border_box ? 0_px : edges), width_base);
        } else if(basis != width_stretch && (basis != width_auto || flex_row() || shrinks()))
        {
            auto sizes = intrinsic(cb, nullptr);
            calc_outlines(cb.render_width);
            const pixel_t least = table_least(cb, sizes.min_content);
            const pixel_t most  = std::max(sizes.max_content - content_offset_width(), least);
            const pixel_t fit   = basis == width_min_content                                ? least
                                : basis == width_max_content || (basis == width_auto && flex_row()) ? most
                                : std::min(most, std::max(least, width_base - content_offset_width()));
            value(0, fit + (border_box ? bx().m_padding.width() + bx().m_borders.width() : 0_px), width_base);
        } else
        {
            render(0_px, 0_px, cb, nullptr, true);
            value(0, m_pos.width + box_edge, width_base);
        }
    }
    if(c.calc_size(1).is_calc_size() || c.calc_size(3).is_calc_size() || c.calc_size(5).is_calc_size())
    {
        stale();
        const css_length height = c.get_height();
        if(!c.calc_size(1).is_calc_size()) c.set_used_size(1, css_length::predef_value(width_auto));
        const bool content = c.calc_size(3).is_calc_size() && c.calc_size(3).size_basis() == width_auto && !c.calc_size(1).is_calc_size();
        if(content) c.set_aspect_ratio(0);
        render(0_px, 0_px, cb, nullptr, true);
        c.set_aspect_ratio(ratio);
        if(!c.calc_size(1).is_calc_size()) c.set_used_size(1, height);
        const pixel_t size = m_pos.height + (border_box ? bx().m_padding.height() + bx().m_borders.height() : 0_px);
        for(int i : {1, 3, 5})
        {
            if(!c.calc_size(i).is_calc_size()) continue;
            pixel_t basis_size = size;
            if(i == 3 && c.calc_size(3).size_basis() == width_auto)
            {
                const bool automatic = ratio > 0 || (is_flex_item() && !flex_row());
                if(!automatic) basis_size = 0_px;
                else if(!height.is_predefined() && !height.has_percentage() && ratio <= 0) basis_size = std::min(basis_size, pixel_t(height.calc_percent(0_px)));
            }
            value(i, basis_size, height_base);
        }
    }
    stale();
    fxw().m_calc_size_busy = false;
}

std::shared_ptr<yurba::html::render_item> yurba::html::render_item::init()
{
    if(m_reused)
    {
        m_reused = false;
        return shared_from_this();
    }
    src_el()->add_render(shared_from_this());

    for(auto& el : children())
    {
        el = el->init();
    }

    return shared_from_this();
}

void yurba::html::render_item::calc_cb_length(const css_length& len, pixel_t percent_base,
                                           containing_block_context::typed_pixel& out_value, bool height) const
{
    if(!len.is_predefined())
    {
        if(len.has_percentage())
        {
            // a definite length, or layouts cached under the two types would miss
            out_value.value = len.calc_percent(percent_base);
            out_value.type  = height ? containing_block_context::cbc_value_type_absolute
                                     : containing_block_context::cbc_value_type_percentage;
        } else
        {
            out_value.value = src_el()->get_document()->to_pixels(len, css().get_font_metrics(), 0_px);
            out_value.type  = containing_block_context::cbc_value_type_absolute;
        }
    }
}

yurba::html::rendered_width yurba::html::render_item::render_fit(pixel_t x, pixel_t y, const containing_block_context& cb,
                                                           pixel_t box, formatting_context* fmt_ctx)
{
    pixel_t base = cb.percent_base >= 0_px ? cb.percent_base : static_cast<pixel_t>(cb.width);
    calc_outlines(base);
    containing_block_context self = calculate_containing_block_context(cb);
    pixel_t content = box - content_offset_width();
    if(self.max_width.type != containing_block_context::cbc_value_type_none) content = std::min(content, self.max_width.value);
    if(self.min_width.type != containing_block_context::cbc_value_type_none) content = std::max(content, self.min_width.value);
    content = std::max(content, 0_px);
    containing_block_context exact =
        cb.new_width(content + box_sizing_width(),
                     (cb.size_mode & containing_block_context::size_mode_content) |
                         containing_block_context::size_mode_exact_width | containing_block_context::size_mode_used_width);
    exact.percent_base = base;
    return render(x, y, exact, fmt_ctx);
}

bool yurba::html::render_item::width_keyword_resolved() const
{
    const auto& c = css();
    return intrinsic_used("keywords") && is_content_keyword(c.get_width()) && !src_el()->is_replaced() &&
           !is_one_of(c.get_display(), display_table, display_inline_table, display_table_cell) &&
           c.vertical_direction() == 0 && !fx().m_in_vertical;
}

// css-sizing-3 §3.2 content keywords
void yurba::html::render_item::resolve_width_keywords(const containing_block_context& cb_context,
                                                    containing_block_context&       ret)
{
    const auto& c       = css();
    auto        keyword = &render_item::is_content_keyword;
    // not for tables, cells, replaced elements, or a width set by a flex container
    bool width = width_keyword_resolved() && ret.width.type == containing_block_context::cbc_value_type_auto &&
                 (cb_context.size_mode & containing_block_context::size_mode_exact_width) == 0;
    if(fx().m_resolving_keywords || c.vertical_direction() != 0 || fx().m_in_vertical ||
       !(width || keyword(c.get_min_width()) || keyword(c.get_max_width())))
    {
        return;
    }
    fxw().m_resolving_keywords = true;
    // intrinsic() may lay the box out with other outlines
    auto margins = bx().m_margins, padding = bx().m_padding, borders = bx().m_borders;
    auto s       = intrinsic(cb_context, nullptr);
    bxw().m_margins = margins;
    bxw().m_padding = padding;
    bxw().m_borders = borders;
    fxw().m_resolving_keywords = false;
    auto size_of = [&](const css_length& l) {
        switch(l.predef())
        {
        case width_min_content: return s.box_min;
        case width_max_content: return s.box_max;
        default:
            {
                pixel_t avail = cb_context.width.value - content_offset_width();
                return std::min(s.box_max, std::max(s.box_min, avail));
            }
        }
    };
    // box-sizing box; box_sizing_width is subtracted later
    if(width)
    {
        ret.width        = {size_of(c.get_width()) + box_sizing_width(), containing_block_context::cbc_value_type_absolute};
        ret.render_width = ret.width;
    }
    if(keyword(c.get_min_width()))
    {
        ret.min_width = {size_of(c.get_min_width()) + box_sizing_width(), containing_block_context::cbc_value_type_absolute};
    }
    if(keyword(c.get_max_width()))
    {
        ret.max_width = {size_of(c.get_max_width()) + box_sizing_width(), containing_block_context::cbc_value_type_absolute};
    }
}

bool yurba::html::render_item::is_indefinite_percentage(const css_length&             len,
                                                     const containing_block_context& cb_context) const
{
    if(len.is_predefined() || !len.has_percentage())
    {
        return false;
    }
    if(src_el()->css().get_position() == element_position_absolute ||
       src_el()->css().get_position() == element_position_fixed)
    {
        return false;
    }
    if(cb_context.height_indefinite) return true;
    return cb_context.height.type == containing_block_context::cbc_value_type_auto;
}

yurba::html::containing_block_context yurba::html::render_item::calculate_containing_block_context(
    const containing_block_context& cb_context)
{
    containing_block_context ret;
    ret.context_idx = cb_context.context_idx + 1;
    ret.intrinsic   = cb_context.intrinsic;
    ret.width.value = ret.max_width.value = cb_context.width.value - content_offset_width();
    if(src_el()->css().get_position() != element_position_absolute &&
       src_el()->css().get_position() != element_position_fixed)
    {
        ret.height.value = cb_context.height.value - content_offset_height();
    }

    // table cells use auto; flex/grid containers stretch their items themselves
    auto par       = parent();
    bool par_flex  = par && is_one_of(par->css().get_display(), display_flex, display_inline_flex);
    bool par_grid  = par && is_one_of(par->css().get_display(), display_grid, display_inline_grid);
    bool stretch_w = !(par_grid || (par_flex && !is_one_of(par->css().get_flex_direction(), flex_direction_row, flex_direction_row_reverse)));
    bool stretch_h = !(par_grid || par_flex);
    if(src_el()->css().get_display() != display_table_cell)
    {
        if((cb_context.size_mode & containing_block_context::size_mode_exact_width) != 0)
        {
            ret.width.value = cb_context.width;
            ret.width.type  = containing_block_context::cbc_value_type_absolute;
        } else
        {
            const auto* width = &css().get_width();
            if(par && (par->css().get_display() == display_flex || par->css().get_display() == display_inline_flex))
            {
                if(!css().get_flex_basis().is_predefined() && css().get_flex_basis().val() >= 0)
                {
                    if(par->css().get_flex_direction() == flex_direction_row ||
                       par->css().get_flex_direction() == flex_direction_row_reverse)
                    {
                        ret.width.type  = containing_block_context::cbc_value_type_auto;
                        ret.width.value = 0;
                        width           = nullptr;
                    }
                }
            }
            if(width != nullptr)
            {
                calc_cb_length(*width, cb_context.width, ret.width);
                if(is_stretch(*width) && stretch_w)
                {
                    ret.width.value = std::max(cb_context.width.value - content_offset_width(), 0_px) + box_sizing_width();
                    ret.width.type  = containing_block_context::cbc_value_type_absolute;
                }
            }
        }
        if((cb_context.size_mode & containing_block_context::size_mode_exact_height) != 0)
        {
            ret.height.value = cb_context.height;
            ret.height.type  = containing_block_context::cbc_value_type_absolute;
        } else
        {
            const auto* height = &css().get_height();
            if(par && (par->css().get_display() == display_flex || par->css().get_display() == display_inline_flex))
            {
                if(!css().get_flex_basis().is_predefined() && css().get_flex_basis().val() >= 0)
                {
                    if(par->css().get_flex_direction() == flex_direction_column ||
                       par->css().get_flex_direction() == flex_direction_column_reverse)
                    {
                        ret.height.type  = containing_block_context::cbc_value_type_auto;
                        ret.height.value = 0;
                        height           = nullptr;
                    }
                }
            }
            // CSS 2.2 §10.5: a percentage of an unspecified height is auto
            if(height != nullptr && !is_indefinite_percentage(*height, cb_context))
            {
                calc_cb_length(*height, cb_context.height, ret.height, true);
            }
            if(height != nullptr && is_stretch(*height) && stretch_h && cb_context.height.type != containing_block_context::cbc_value_type_auto)
            {
                ret.height.value = std::max(cb_context.height.value - content_offset_height(), 0_px) + box_sizing_height();
                ret.height.type  = containing_block_context::cbc_value_type_absolute;
            }
        }
        if(ret.width.type != containing_block_context::cbc_value_type_auto && src_el()->is_root())
        {
            ret.width.value -= content_offset_width();
        }
        if(ret.height.type != containing_block_context::cbc_value_type_auto && src_el()->is_root())
        {
            ret.height.value -= content_offset_height();
        }
    }
    ret.render_width = ret.width;
    const css_length& height_size = css().calc_size(1);
    ret.height_indefinite         = height_size.is_calc_size() && height_size.size_basis() != width_stretch;
    if((cb_context.size_mode & containing_block_context::size_mode_exact_height) != 0 &&
       (cb_context.size_mode & containing_block_context::size_mode_indefinite_height) != 0)
    {
        ret.height_indefinite = true;
    }

    {
        // A grid gives its item the width it found (shrink-to-fit, or a later layout at the same width), while the
        // percentages are of the grid area: max-width: calc(100% - 40px) took 40 px off the item's own width, and
        // again on every layout after the first.
        const pixel_t base = par_grid && cb_context.percent_base >= 0_px ? cb_context.percent_base : static_cast<pixel_t>(cb_context.width);
        calc_cb_length(src_el()->css().get_min_width(), base, ret.min_width);
        calc_cb_length(src_el()->css().get_max_width(), base, ret.max_width);
    }
    resolve_width_keywords(cb_context, ret);
    {
        const auto& c    = css();
        pixel_t     w    = std::max(cb_context.width.value - content_offset_width(), 0_px) + box_sizing_width();
        bool        defh = stretch_h && cb_context.height.type != containing_block_context::cbc_value_type_auto;
        pixel_t     h    = std::max(cb_context.height.value - content_offset_height(), 0_px) + box_sizing_height();
        auto        set  = [](containing_block_context::typed_pixel& v, pixel_t val) {
            v = {val, containing_block_context::cbc_value_type_absolute};
        };
        if(stretch_w && is_stretch(c.get_min_width())) set(ret.min_width, w);
        if(stretch_w && is_stretch(c.get_max_width())) set(ret.max_width, w);
        if(defh && is_stretch(c.get_min_height())) set(ret.min_height, h);
        if(defh && is_stretch(c.get_max_height())) set(ret.max_height, h);
    }

    // CSS 2.2 §10.7: percentages of an indefinite height are 0/none
    if(!is_indefinite_percentage(src_el()->css().get_min_height(), cb_context))
    {
        calc_cb_length(src_el()->css().get_min_height(), cb_context.height, ret.min_height, true);
    }
    if(!is_indefinite_percentage(src_el()->css().get_max_height(), cb_context))
    {
        calc_cb_length(src_el()->css().get_max_height(), cb_context.height, ret.max_height, true);
    }

    if(ret.width.type != containing_block_context::cbc_value_type_auto)
    {
        ret.render_width = ret.width.value - box_sizing_width();
    }
    if(ret.min_width.type != containing_block_context::cbc_value_type_none)
    {
        ret.min_width.value -= box_sizing_width();
    }
    if(ret.max_width.type != containing_block_context::cbc_value_type_none)
    {
        ret.max_width.value -= box_sizing_width();
    }
    if(ret.min_height.type != containing_block_context::cbc_value_type_none)
    {
        ret.min_height.value -= box_sizing_height();
    }
    if(ret.max_height.type != containing_block_context::cbc_value_type_none)
    {
        ret.max_height.value -= box_sizing_height();
    }

    // an exact width is clamped already; again would compound on every re-render
    if((cb_context.size_mode & containing_block_context::size_mode_exact_width) != 0)
    {
        auto par = parent();
        if((par && (par->css().get_display() == display_flex || par->css().get_display() == display_inline_flex)) ||
           css().get_position() == element_position_absolute || css().get_position() == element_position_fixed ||
           (cb_context.size_mode & containing_block_context::size_mode_used_width) != 0)
        {
            ret.min_width.type = containing_block_context::cbc_value_type_none;
            ret.max_width.type = containing_block_context::cbc_value_type_none;
        }
    }

    if(css().get_aspect_ratio() > 0 && ret.width.type == containing_block_context::cbc_value_type_auto &&
       ret.height.type == containing_block_context::cbc_value_type_absolute && !css().get_height().is_predefined() &&
       (cb_context.size_mode & containing_block_context::size_mode_content) == 0 && !src_el()->is_replaced() && !is_flex_item() &&
       !is_grid_item() && is_one_of(css().get_display(), display_block, display_flex, display_grid, display_list_item) &&
       css().get_float() == float_none && is_one_of(css().get_position(), element_position_static, element_position_relative))
    {
        pixel_t box_width = ret.height.value * pixel_t(css().get_aspect_ratio());
        if(css().get_min_width().is_predefined() && css().get_overflow() <= overflow_visible)
        {
            auto*          self  = const_cast<render_item*>(this);
            const position place = m_pos;
            const pixel_t  least = self->measure(0_px, 0_px, cb_context.new_width(content_offset_width(), containing_block_context::size_mode_content), nullptr)
                                      .natural_width;
            self->m_pos = place;
            box_width   = std::max(box_width, least - content_offset_width() + box_sizing_width());
        }
        if(ret.max_width.type != containing_block_context::cbc_value_type_none)
        {
            box_width = std::min(box_width, ret.max_width.value + box_sizing_width());
        }
        if(ret.min_width.type != containing_block_context::cbc_value_type_none)
        {
            box_width = std::max(box_width, ret.min_width.value + box_sizing_width());
        }
        ret.width        = containing_block_context::typed_pixel(box_width, containing_block_context::cbc_value_type_absolute);
        ret.render_width = box_width - box_sizing_width();
    }
    // makes the auto height definite for children's percentages
    if(css().get_aspect_ratio() > 0 && ret.height.type == containing_block_context::cbc_value_type_auto &&
       (cb_context.size_mode & containing_block_context::size_mode_content) == 0)
    {
        pixel_t box_width = -1_px;
        if(ret.width.type == containing_block_context::cbc_value_type_absolute)
        {
            box_width = ret.width.value;
        } else if(ret.width.type == containing_block_context::cbc_value_type_auto &&
                  is_one_of(css().get_display(), display_block, display_flex, display_grid, display_list_item) &&
                  css().get_float() == float_none &&
                  (css().get_position() == element_position_static ||
                   css().get_position() == element_position_relative))
        {
            box_width = ret.width.value + box_sizing_width();
        }
        if(box_width > 0_px)
        {
            if(ret.max_width.type != containing_block_context::cbc_value_type_none)
            {
                box_width = std::min(box_width, ret.max_width.value + box_sizing_width());
            }
            if(ret.min_width.type != containing_block_context::cbc_value_type_none)
            {
                box_width = std::max(box_width, ret.min_width.value + box_sizing_width());
            }
            ret.height.value = box_width / pixel_t(css().get_aspect_ratio());
            ret.height.type  = containing_block_context::cbc_value_type_absolute;
        }
    }
    // CSS 2.2 §10.1: an anonymous block's parent resolves percentage heights
    if(src_el()->is_anonymous() && ret.height.type == containing_block_context::cbc_value_type_auto &&
       cb_context.height.type != containing_block_context::cbc_value_type_auto)
    {
        ret.height = cb_context.height;
    }

    // clamp before layout, so the content isn't laid out wider
    if((cb_context.size_mode & containing_block_context::size_mode_content) == 0 && !is_root() &&
       is_one_of(css().get_display(), display_block, display_flex, display_grid, display_list_item, display_inline_block,
                 display_inline_flex, display_inline_grid))
    {
        pixel_t w = ret.render_width;
        if(ret.max_width.type != containing_block_context::cbc_value_type_none && w > ret.max_width.value)
        {
            w = ret.max_width.value;
        }
        if(ret.min_width.type != containing_block_context::cbc_value_type_none && w < ret.min_width.value)
        {
            w = ret.min_width.value;
        }
        if(w != ret.render_width)
        {
            ret.width.value += w - ret.render_width;
            ret.render_width = w;
        }
    }
    // The children's percentages are of the height the box ends up with: height: 100% under max-height: 23px gave
    // the icons of bing.com's search box the 52 px of the form. An exact height is clamped by whoever set it.
    if(ret.height.type == containing_block_context::cbc_value_type_absolute &&
       (cb_context.size_mode & containing_block_context::size_mode_exact_height) == 0 && !is_root())
    {
        const pixel_t content = ret.height.value - box_sizing_height();
        pixel_t       h       = content;
        if(ret.max_height.type != containing_block_context::cbc_value_type_none && h > ret.max_height.value) h = ret.max_height.value;
        if(ret.min_height.type != containing_block_context::cbc_value_type_none && h < ret.min_height.value) h = ret.min_height.value;
        if(h != content) ret.height.value += h - content;
    }

    return ret;
}

std::tuple<yurba::html::pixel_t, yurba::html::pixel_t> yurba::html::render_item::element_static_offset(
    const std::shared_ptr<yurba::html::render_item>& el, bool to_viewport)
{
    pixel_t offset_x = 0_px;
    pixel_t offset_y = 0_px;
    auto    cur_el   = el->parent();
    auto    this_el  = !to_viewport ? shared_from_this() : src_el()->get_document()->root_render();
    while(cur_el && cur_el != this_el)
    {
        offset_x += cur_el->m_pos.x;
        offset_y += cur_el->m_pos.y;
        cur_el    = cur_el->parent();
    }

    if(to_viewport || (is_root() && !src_el()->is_positioned()))
    {
        offset_x += this_el->m_pos.x;
        offset_y += this_el->m_pos.y;
    } else
    {
        offset_x += bx().m_padding.left;
        offset_y += bx().m_padding.top;
    }

    return {offset_x, offset_y};
}

void yurba::html::render_item::y_shift(pixel_t delta)
{
    m_pos.y += delta;
}

bool yurba::html::render_item::is_white_space() const
{
    auto* t = const_cast<render_item*>(this)->as_text();
    if(t && t->has_piece())
    {
        if(t->m_piece == render_text::piece_word) return false;
        white_space ws = m_element->css().get_white_space();
        return ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line;
    }
    return m_element->is_white_space();
}

bool yurba::html::render_item::is_break() const
{
    auto* t = const_cast<render_item*>(this)->as_text();
    if(t && t->has_piece())
    {
        if(t->m_piece != render_text::piece_newline) return false;
        white_space ws = m_element->css().get_white_space();
        return ws == white_space_pre || ws == white_space_pre_line || ws == white_space_pre_wrap;
    }
    return m_element->is_break();
}

bool yurba::html::render_item::is_space() const
{
    auto* t = const_cast<render_item*>(this)->as_text();
    if(t && t->has_piece()) return t->m_piece != render_text::piece_word;
    return m_element->is_space();
}
