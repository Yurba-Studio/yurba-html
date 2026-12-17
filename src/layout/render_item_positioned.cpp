// render_item positioned boxes: absolute and fixed layout, escaped boxes, anchors, sticky offsets.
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

void yurba::html::render_item::render_positioned(render_type rt)
{
    // what changes while the boxes are placed is this pass's; what changes after is the next one's
    struct clock_scope
    {
        bool top;
        explicit clock_scope(bool t) : top(t) { if(top) s_place_clock++; }
        ~clock_scope() { if(top) s_place_clock++; }
    } clock(is_root());
    position view_port;
    src_el()->get_document()->container()->get_viewport(view_port);

    bool process = false;
    // positioned boxes in a turned flow are placed in logical coordinates
    struct logical_scope
    {
        render_item* ri;
        margins      m, p, b;
        position     pos;
        explicit logical_scope(render_item* r) : ri(r && r->fx().m_vertical ? r : nullptr)
        {
            if(!ri) return;
            m   = ri->bx().m_margins;
            p   = ri->bx().m_padding;
            b   = ri->bx().m_borders;
            pos = ri->m_pos;
            auto back = [&](margins& x) {
                margins ph = x;
                if(ri->fx().m_vertical > 0)
                {
                    x.top    = ph.right;
                    x.right  = ph.bottom;
                    x.bottom = ph.left;
                    x.left   = ph.top;
                } else
                {
                    x.top    = ph.left;
                    x.right  = ph.top;
                    x.bottom = ph.right;
                    x.left   = ph.bottom;
                }
            };
            back(ri->bxw().m_margins);
            back(ri->bxw().m_padding);
            back(ri->bxw().m_borders);
            ri->m_pos.width  = ri->fx().m_vlog_width;
            ri->m_pos.height = ri->fx().m_vlog_height;
        }
        ~logical_scope()
        {
            if(!ri) return;
            ri->bxw().m_margins = m;
            ri->bxw().m_padding = p;
            ri->bxw().m_borders = b;
            ri->m_pos     = pos;
        }
    };
    const int turned_dir = fx().m_vertical ? fx().m_vertical : css().turned() ? css().turned() : fx().m_turned_abs;
    for(auto& el : fx().m_positioned)
    {
        s_place_stats[0]++;
        element_position el_position = el->src_el()->css().get_position();

        process   = false;
        bool kept = false;
        if(el->src_el()->css().get_display() != display_none)
        {
            if(el_position == element_position_absolute)
            {
                if(rt != render_fixed_only)
                {
                    process = true;
                }
            } else if(el_position == element_position_fixed)
            {
                if(rt != render_no_fixed)
                {
                    process = true;
                }
            }
        }

        if(process)
        {
            struct turn_scope
            {
                render_item* el;
                int          dir = 0;
                turn_scope(render_item* e, int d) : el(e)
                {
                    auto& c = el->src_el()->css_w();
                    if(!d || c.turned()) return;
                    dir = d;
                    c.rotate_axes(dir);
                    c.rotate_offsets(dir);
                    el->fxw().m_turned_abs = dir;
                    el->init_outlines();
                }
                ~turn_scope()
                {
                    if(!dir) return;
                    auto& c = el->src_el()->css_w();
                    c.rotate_axes(-dir);
                    c.rotate_offsets(-dir);
                }
            };
            // anchor positioning works in physical coordinates
            const auto& anc = el->src_el()->css();
            auto uses_anchor = [](const css_length& l) { return l.calc() && l.calc()->uses_anchor(); };
            const bool anchored = !anc.get_position_anchor().empty() || anc.get_position_area_x() || anc.get_position_area_y() ||
                                  uses_anchor(anc.get_offsets().left) || uses_anchor(anc.get_offsets().right) ||
                                  uses_anchor(anc.get_offsets().top) || uses_anchor(anc.get_offsets().bottom);
            logical_scope logical(anchored ? nullptr : this);
            turn_scope    turn_el(el.get(), anchored ? 0 : turned_dir);
            const bool lr_flow = turn_el.dir > 0 && el->src_el()->css().get_writing_mode() == writing_mode_vertical_lr;
            // a positioned inline ancestor is the containing block: its fragments' box
            position inline_cb;
            bool     inline_cb_valid = false;
            if(el_position == element_position_absolute)
            {
                const bool part = src_el()->css().get_display() == display_inline;
                for(auto p = el->src_el()->parent(); p && (part || p != src_el()); p = p->parent())
                {
                    if(p->css().get_position() == element_position_static)
                    {
                        if(p == src_el()) break;
                        continue;
                    }
                    if(p->css().get_display() == display_inline)
                    {
                        // can be empty when the fragments are on different lines
                        const bool rtl = p->css().get_direction() == direction_rtl;
                        position   first, last;
                        // vertical-lr lines are laid out as vertical-rl and then mirrored in the block axis
                        // (flip_block_axis), so there the first line is the lowest
                        bool flipped = false;
                        auto add_box = [&](const position& box) {
                            if(!inline_cb_valid)
                            {
                                first = last    = box;
                                inline_cb_valid = true;
                                return;
                            }
                            const bool before_first = flipped ? box.bottom() > first.bottom() : box.y < first.y;
                            const bool after_last   = flipped ? box.bottom() < last.bottom() : box.y > last.y;
                            const bool same_first   = flipped ? box.bottom() == first.bottom() : box.y == first.y;
                            const bool same_last    = flipped ? box.bottom() == last.bottom() : box.y == last.y;
                            if(before_first || (same_first && (rtl ? box.right() > first.right() : box.x < first.x))) first = box;
                            if(after_last || (same_last && (rtl ? box.x < last.x : box.right() > last.right()))) last = box;
                        };
                        // a block inside counts as a fragment as wide as its line
                        std::vector<std::shared_ptr<render_item>> blocks;
                        std::function<void(const std::shared_ptr<element>&)> find_blocks = [&](const std::shared_ptr<element>& parent) {
                            for(const auto& child : parent->children())
                            {
                                const auto& cc = child->css();
                                if(cc.get_display() == display_inline) find_blocks(child);
                                else if(child->is_inline() || cc.get_display() == display_none || cc.get_float() != float_none ||
                                        cc.get_position() == element_position_absolute || cc.get_position() == element_position_fixed)
                                    continue;
                                else if(auto ri = child->get_render_item()) blocks.push_back(ri);
                            }
                        };
                        find_blocks(p);
                        auto holder = [](std::shared_ptr<render_item> ri) {
                            for(ri = ri->parent(); ri && ri->src_el()->css().get_display() == display_inline; ri = ri->parent()) {}
                            return ri;
                        };
                        // only differences are used, so boxes above needn't be placed yet
                        auto origin = [&](std::shared_ptr<render_item> ri, pixel_t& x, pixel_t& y) {
                            x = y = 0_px;
                            for(ri = holder(ri); ri; ri = holder(ri))
                            {
                                x += ri->m_pos.x;
                                y += ri->m_pos.y;
                            }
                        };
                        for(const auto& weak_ri : p->render_items())
                        {
                            auto ri = weak_ri.lock();
                            if(!ri) continue;
                            auto block = holder(ri);
                            flipped    = block && block->fx().m_block_flipped;
                            break;
                        }
                        pixel_t el_x = 0_px, el_y = 0_px;
                        if(!blocks.empty()) origin(el, el_x, el_y);
                        for(const auto& ri : blocks)
                        {
                            pixel_t x, y;
                            origin(ri, x, y);
                            position box  = ri->pos();
                            box          += ri->get_paddings();
                            box          += ri->get_borders();
                            box.x         = x - el_x;
                            box.y        += y - el_y;
                            if(auto line = holder(ri)) box.width = line->m_pos.width;
                            add_box(box);
                        }
                        for(const auto& weak_ri : p->render_items())
                        {
                            auto ri = weak_ri.lock();
                            if(!ri) continue;
                            pixel_t x = 0_px, y = 0_px;
                            bool    lines = true;
                            if(!blocks.empty())
                            {
                                origin(ri, x, y);
                                auto block = holder(ri);
                                lines      = block && block->m_pos.height > 0_px;
                            }
                            ri->for_inline_boxes([&](const position& box, bool, bool) {
                                if(lines || box.width > 0_px)
                                {
                                    position b  = box;
                                    b.x        += x - el_x;
                                    b.y        += y - el_y;
                                    add_box(b);
                                }
                                return true;
                            });
                        }
                        if(inline_cb_valid)
                        {
                            const auto& border = p->css().get_borders();
                            pixel_t left   = (rtl ? last.x : first.x) + border.left.width.calc_percent(0_px);
                            pixel_t right  = (rtl ? first.right() : last.right()) - border.right.width.calc_percent(0_px);
                            pixel_t top    = std::min(first.y, last.y) + border.top.width.calc_percent(0_px);
                            pixel_t bottom = std::max(first.bottom(), last.bottom()) - border.bottom.width.calc_percent(0_px);
                            if(right < left) (rtl ? left : right) = rtl ? right : left;
                            inline_cb = position(left, top, right - left, std::max(bottom - top, 0_px));
                        }
                    }
                    break;
                }
            }
            bool fixed_vp = el_position == element_position_fixed && !contains_fixed();
            bool area_cb  = false;
            position cb;
            if(fixed_vp || (is_root() && !src_el()->is_positioned()))
            {
                cb = position(0_px, 0_px, view_port.width, view_port.height);
            } else if(inline_cb_valid)
            {
                cb = position(0_px, 0_px, inline_cb.width, inline_cb.height);
            } else
            {
                // the padding box holds the scrollbars (add_scrollbar_room), the containing block doesn't: right: 0 in an
                // overflow-y: scroll box sat under its scrollbar and made it scroll sideways
                cb = position(fx().m_sb_vl, 0_px, m_pos.width + bx().m_padding.width() - fx().m_sb_v,
                              m_pos.height + bx().m_padding.height() - fx().m_sb_h);
                position area;
                if(containing_block_area(el, area))
                {
                    cb      = area;
                    area_cb = true;
                }
            }
            pixel_t off_x = 0_px, off_y = 0_px;
            std::tie(off_x, off_y) = element_static_offset(el, fixed_vp);
            if(inline_cb_valid)
            {
                off_x = -inline_cb.x;
                off_y = -inline_cb.y;
            }

            // A clean box placed from the same inputs stays where it is: a pass for one changed box re-solved every
            // positioned box of YouTube's page. Anchors, an inline containing block, turned flows and a fixed box
            // under a transform are solved every time, and so is every box of a document with anchored boxes: one may be
            // inside a kept box, whose positioned boxes are not placed again, while its anchor moved.
            placement_key key;
            const auto&   pvc = el->src_el()->css();
            const bool keyable = !anchored && !inline_cb_valid && !turned_dir && !fx().m_vertical && !(el_position == element_position_fixed && !fixed_vp) &&
                                 pvc.get_position_anchor().empty() && !(pvc.get_position_visibility() & position_visibility_no_overflow) &&
                                 !el->src_el()->is_replaced() && !src_el()->get_document()->popover_invoker(el->src_el()) &&
                                 !el->cold_or_empty().static_pos.pending && !src_el()->get_document()->has_anchored();
            if(keyable)
            {
                auto doc_ptr   = src_el()->get_document();
                key.valid      = true;
                key.generation = doc_ptr->layout_generation();
                if(auto tag = el->src_el()->as_html_tag()) key.epoch = tag->style_epoch();
                auto par0 = el->parent();
                if(par0)
                {
                    if(auto ptag = par0->src_el()->as_html_tag()) key.parent_epoch = ptag->style_epoch();
                    key.parent_box = par0->m_pos;
                }
                key.cb       = cb;
                key.viewport = view_port;
                key.off_x    = off_x;
                key.off_y    = off_y;
                key.static_x = el->cold_or_empty().static_pos.x;
                key.static_y = el->cold_or_empty().static_pos.y;
                if(!fixed_vp)
                {
                    for(auto p = el->parent(); p && p.get() != this; p = p->parent())
                    {
                        if(!p->fx().m_scroll_view) continue;
                        key.scroll_x += p->get_scroll_left();
                        key.scroll_y += p->get_scroll_top();
                    }
                }
                const auto& was = el->cold_or_empty().placed;
                if(!el->is_layout_dirty() && key.same_inputs(was) && el->m_pos == was.pos && el->bx().m_margins == was.margins)
                {
                    kept = true;
                    goto placed;
                }
            }
            // solved again below; a box that leaves early isn't kept by an old key
            if(el->m_cold) el->m_cold->placed.valid = false;
            s_place_stats[1]++;

            containing_block_context cbc;
            cbc.width        = containing_block_context::typed_pixel(cb.width, containing_block_context::cbc_value_type_absolute);
            cbc.render_width = cbc.width;
            cbc.height       = containing_block_context::typed_pixel(cb.height, containing_block_context::cbc_value_type_absolute);
            if(el->css().has_calc_size()) el->resolve_calc_size(cbc);
            el->calc_outlines(cb.width);

            const auto& ec       = el->src_el()->css();
            bool        replaced = el->src_el()->is_replaced();
            const css_length& el_width  = ec.get_width();
            const css_length& el_height = ec.get_height();

            // in a flex or grid container: aligned as a sole item, css-position-3 §4.1
            auto par           = el->parent();
            bool flexgrid      = par && is_one_of(par->css().get_display(), display_flex, display_inline_flex,
                                                  display_grid, display_inline_grid);
            pixel_t static_x   = el->cold_or_empty().static_pos.x + off_x;
            pixel_t static_y   = el->cold_or_empty().static_pos.y + off_y;
            pixel_t static_w   = -1_px, static_h = -1_px;
            int     static_ah  = 0, static_av = 0;
            bool    static_safe_h = false, static_safe_v = false; // safe: an overflowing box goes to the start
            // start 0, center 1, end 2, normal 3, stretch 4
            auto align_of = [](int v) {
                if((v & 0xFF) == flex_align_items_baseline && (v & flex_align_items_last) != 0) return 2;
                switch(v & 0xFF)
                {
                case flex_align_items_center:      return 1;
                case flex_align_items_end:
                case flex_align_items_self_end:
                case flex_align_items_flex_end:
                case flex_align_items_right:       return 2;
                case flex_align_items_start:
                case flex_align_items_self_start:
                case flex_align_items_flex_start:
                case flex_align_items_left:
                case flex_align_items_baseline:    return 0;
                case flex_align_items_stretch:     return 4;
                default:                           return 3;
                }
            };
            if(flexgrid)
            {
                const auto& pc = par->css();
                static_x = off_x;
                static_y = off_y;
                static_w = par->m_pos.width;
                static_h = par->m_pos.height;
                if(area_cb && par.get() == this)
                {
                    static_x = cb.x;
                    static_y = cb.y;
                    static_w = cb.width;
                    static_h = cb.height;
                }
                auto start_if_normal = [](int a) { return a >= 3 ? 0 : a; };
                int self_v = (ec.get_flex_align_self() & 0xFF) == flex_align_items_auto ? pc.get_flex_align_items()
                                                                                        : ec.get_flex_align_self();
                if(is_one_of(pc.get_display(), display_grid, display_inline_grid))
                {
                    int self_h = (ec.get_justify_self() & 0xFF) == flex_align_items_auto ? pc.get_justify_items()
                                                                                       : ec.get_justify_self();
                    static_ah = start_if_normal(align_of(self_h));
                    static_av = start_if_normal(align_of(self_v));
                    auto safe_of  = [](int v) {
                        return (v & flex_align_items_safe) != 0 ||
                               ((v & 0xFF) == flex_align_items_baseline && (v & flex_align_items_last) != 0);
                    };
                    static_safe_h = safe_of(self_h);
                    static_safe_v = safe_of(self_v);
                    if(pc.get_direction() == direction_rtl && !is_one_of(self_h & 0xFF, flex_align_items_left, flex_align_items_right) &&
                       static_ah != 1)
                    {
                        static_ah = 2 - static_ah;
                    }
                } else
                {
                    bool row     = is_one_of(pc.get_flex_direction(), flex_direction_row, flex_direction_row_reverse);
                    bool reverse = is_one_of(pc.get_flex_direction(), flex_direction_row_reverse, flex_direction_column_reverse);
                    int  main    = 0;
                    switch(pc.get_flex_justify_content())
                    {
                    case flex_justify_content_center:
                    case flex_justify_content_space_around:
                    case flex_justify_content_space_evenly: main = 1; break;
                    case flex_justify_content_end:
                    case flex_justify_content_right:        main = 2; break;
                    case flex_justify_content_flex_end:     main = reverse ? 0 : 2; break;
                    case flex_justify_content_flex_start:
                    case flex_justify_content_normal:
                    case flex_justify_content_space_between:
                    case flex_justify_content_stretch:      main = reverse ? 2 : 0; break;
                    default:                                main = 0; break;
                    }
                    int cross = start_if_normal(align_of(self_v));
                    if(pc.get_flex_wrap() == flex_wrap_wrap_reverse &&
                       is_one_of(self_v & 0xFF, flex_align_items_flex_start, flex_align_items_flex_end, flex_align_items_normal,
                                 flex_align_items_stretch, flex_align_items_auto))
                    {
                        cross = 2 - cross;
                    }
                    static_ah = row ? main : cross;
                    static_av = row ? cross : main;
                    (row ? static_safe_v : static_safe_h) = (self_v & flex_align_items_safe) != 0;
                    bool physical = row ? is_one_of(pc.get_flex_justify_content(), flex_justify_content_left,
                                                    flex_justify_content_right)
                                        : is_one_of(self_v & 0xFF, flex_align_items_left, flex_align_items_right);
                    if(pc.get_direction() == direction_rtl && !physical && static_ah != 1) static_ah = 2 - static_ah;
                }
                if(pc.vertical_direction() != 0)
                {
                    static_ah = static_av = 0;
                }
            }
            // rtl block flow: the static x is the flow's right edge
            bool static_rtl = !flexgrid && par && par->css().get_direction() == direction_rtl && static_w < 0_px &&
                              (el->css().vertical_direction() == 0 || turn_el.dir != 0);

            // one axis of css-position-3 §5; returns the margin box start and the margins
            struct axis_result
            {
                pixel_t pos;
                pixel_t box;
                pixel_t m_start;
                pixel_t m_end;
            };
            auto solve = [&](pixel_t cb_start, pixel_t cb_size, const css_length& s_len, const css_length& e_len,
                             pixel_t st_pos, pixel_t st_size, int st_align, bool st_safe, bool st_end, int v_align,
                             const css_length& ms_len, pixel_t ms, const css_length& me_len, pixel_t me,
                             const std::function<pixel_t(pixel_t, bool)>& box_size, bool inline_axis,
                             bool rtl_margins) -> axis_result {
                bool s_auto = s_len.is_predefined(), e_auto = e_len.is_predefined();
                bool ms_auto = ms_len.is_predefined(), me_auto = me_len.is_predefined();
                int  self    = align_of(v_align);
                bool unsafe  = (v_align & flex_align_items_unsafe) != 0;
                bool safe    = (v_align & flex_align_items_safe) != 0;
                bool explicit_align = self <= 2;
                pixel_t i0, i1;
                int align = self;
                if(!s_auto || !e_auto)
                {
                    i0 = cb_start + (s_auto ? 0_px : s_len.calc_percent(cb_size));
                    i1 = cb_start + cb_size - (e_auto ? 0_px : e_len.calc_percent(cb_size));
                    if(align >= 3) align = s_auto ? 2 : 0;
                    // negative size: the weaker inset gives way
                    if(i1 < i0)
                    {
                        if(s_auto) i0 = i1;
                        else i1 = i0;
                    }
                } else if(st_size >= 0_px)
                {
                    i0    = st_pos;
                    i1    = st_pos + st_size;
                    align = st_align;
                    safe  = st_safe;
                    explicit_align = false;
                } else if(st_end)
                {
                    i0    = cb_start;
                    i1    = std::max(cb_start, st_pos);
                    align = 2;
                    explicit_align = false;
                } else
                {
                    i0    = st_pos;
                    i1    = std::max(st_pos, cb_start + cb_size);
                    align = 0;
                    explicit_align = false;
                }
                pixel_t imcb = i1 - i0;
                pixel_t m0   = ms_auto ? 0_px : ms;
                pixel_t m1   = me_auto ? 0_px : me;
                // a table doesn't stretch: it's as big as its content
                bool stretch = !s_auto && !e_auto && self >= 3 && !is_one_of(ec.get_display(), display_table, display_inline_table);
                axis_result r;
                r.box     = box_size(imcb - m0 - m1, stretch);
                r.m_start = m0;
                r.m_end   = m1;
                pixel_t free = imcb - r.box - m0 - m1;
                if(!s_auto && !e_auto && (ms_auto || me_auto))
                {
                    // two auto margins center; if it doesn't fit, the end one takes the overflow
                    if(ms_auto && me_auto)
                    {
                        if(free >= 0_px || !inline_axis) r.m_start = r.m_end = free / 2;
                        else if(rtl_margins) r.m_start = free;
                        else r.m_end = free;
                    } else if(ms_auto)
                    {
                        r.m_start = free;
                    } else
                    {
                        r.m_end = free;
                    }
                    r.pos = i0;
                    return r;
                }
                pixel_t pos = i0;
                // static-position rectangle: overflow is against the containing block
                bool static_rect = (s_auto && e_auto && st_size >= 0_px);
                if(safe && free < 0_px && !static_rect) align = 0;
                if(align == 1) pos += free / 2;
                else if(align == 2) pos += free;
                if(safe && static_rect && align != 0 &&
                   (pos < cb_start || pos + r.box + m0 + m1 > cb_start + cb_size))
                {
                    pos = i0;
                }
                // css-position-3 §5.4: overflowing explicit alignment moves it back inside
                if(free < 0_px && explicit_align && align != 0 && !unsafe)
                {
                    pixel_t mb = r.box + m0 + m1;
                    if(mb <= cb_size) pos = std::max(cb_start, std::min(pos, cb_start + cb_size - mb));
                    else pos = cb_start;
                }
                r.pos = pos;
                return r;
            };

            containing_block_context limits = el->calculate_containing_block_context(cbc);

            pixel_t bp_w = el->bx().m_padding.width() + el->bx().m_borders.width();
            auto width_of = [&](pixel_t avail, bool stretch) -> pixel_t {
                pixel_t content;
                if(replaced)
                {
                    el->render(0_px, 0_px, cbc, nullptr);
                    el->calc_outlines(cb.width);
                    return el->m_pos.width + bp_w;
                } else if(is_stretch(el_width))
                {
                    content = avail - bp_w;
                } else if(!el_width.is_predefined())
                {
                    content = el_width.calc_percent(cb.width) - el->box_sizing_width();
                } else if(stretch && !is_content_keyword(el_width))
                {
                    content = avail - bp_w;
                } else if(el->computes_intrinsic() && el->vertical_flow() == 0)
                {
                    auto s = el->intrinsic(cbc, nullptr);
                    el->calc_outlines(cb.width);
                    pixel_t a = avail - bp_w;
                    if(el_width.is_predefined() && el_width.predef() == width_min_content) content = s.box_min;
                    else if(el_width.is_predefined() && el_width.predef() == width_max_content) content = s.box_max;
                    else content = std::min(s.box_max, std::max(s.box_min, a));
                } else
                {
                    pixel_t        mb = std::max(avail, 0_px) + el->bx().m_margins.width();
                    rendered_width rw = el->render(0_px, 0_px, cbc.new_width(mb), nullptr);
                    pixel_t        t  = std::min(std::max(rw.min_width, el->width()), rw.natural_width);
                    if(el_width.is_predefined() && el_width.predef() == width_min_content) t = rw.min_width;
                    else if(el_width.is_predefined() && el_width.predef() == width_max_content) t = rw.natural_width;
                    el->calc_outlines(cb.width);
                    content = t - el->content_offset_width();
                }
                if(is_stretch(ec.get_max_width())) content = std::min(content, avail - bp_w);
                else if(limits.max_width.type != containing_block_context::cbc_value_type_none)
                {
                    content = std::min(content, limits.max_width.value);
                }
                if(is_stretch(ec.get_min_width())) content = std::max(content, avail - bp_w);
                else if(limits.min_width.type != containing_block_context::cbc_value_type_none)
                {
                    content = std::max(content, limits.min_width.value);
                }
                return std::max(content, 0_px) + bp_w;
            };
            // anchor positioning; the anchor's box is in containing block coordinates
            int  anchor_axis = 0;
            bool anchor_end  = false;
            bool default_missing = false; // what depends on the default anchor has none
            // without position-anchor, the button that showed a popover is its anchor
            const element::ptr implicit_anchor = ec.get_position_anchor().empty() ? src_el()->get_document()->popover_invoker(el->src_el()) : nullptr;
            const bool         has_default     = implicit_anchor || !ec.get_position_anchor().empty();
            auto anchor_rect = [&](const std::string& name, position& out) -> bool {
                auto a = name.empty() ? implicit_anchor : src_el()->get_document()->find_anchor(name, el->src_el().get());
                if(!a) return false;
                auto ari = a->get_render_item();
                if(!ari) return false;
                auto abs_origin = [&](render_item* r, pixel_t& x, pixel_t& y) {
                    x = y = 0_px;
                    std::shared_ptr<render_item> keep;
                    for(render_item* it = r; it;)
                    {
                        x   += it->m_pos.x;
                        y   += it->m_pos.y;
                        if(it->css().get_position() == element_position_fixed)
                        {
                            if(fixed_vp)
                            {
                                x += view_port.x;
                                y += view_port.y;
                            }
                            break;
                        }
                        keep = it->parent();
                        if(keep)
                        {
                            x -= keep->get_scroll_left();
                            y -= keep->get_scroll_top();
                        }
                        it = keep.get();
                    }
                };
                pixel_t ax, ay;
                abs_origin(ari.get(), ax, ay);
                out = position(ax - ari->bx().m_padding.left - ari->bx().m_borders.left, ay - ari->bx().m_padding.top - ari->bx().m_borders.top,
                               ari->m_pos.width + ari->bx().m_padding.width() + ari->bx().m_borders.width(),
                               ari->m_pos.height + ari->bx().m_padding.height() + ari->bx().m_borders.height());
                if(fixed_vp)
                {
                    out.x -= view_port.x;
                    out.y -= view_port.y;
                } else if(inline_cb_valid)
                {
                    auto block = el->parent();
                    while(block && block->src_el()->css().get_display() == display_inline) block = block->parent();
                    pixel_t cx, cy;
                    abs_origin(block.get(), cx, cy);
                    out.x -= cx + inline_cb.x;
                    out.y -= cy + inline_cb.y;
                } else
                {
                    pixel_t cx, cy;
                    abs_origin(this, cx, cy);
                    out.x -= cx - bx().m_padding.left;
                    out.y -= cy - bx().m_padding.top;
                    // moves with the scroller's content
                    out.x += get_scroll_left();
                    out.y += get_scroll_top();
                }
                return true;
            };
            calc_expr::anchor_resolver resolver = [&](const calc_expr& e, float& v) -> bool {
                const std::string& name = e.anchor_name().empty() ? ec.get_position_anchor() : e.anchor_name();
                position           a;
                if(!anchor_rect(name, a))
                {
                    if(e.anchor_name().empty()) default_missing = true;
                    return false;
                }
                if(e.kind() == calc_expr::k_anchor_size)
                {
                    int  az     = e.anchor_size();
                    bool height = az == calc_expr::az_height || (az == calc_expr::az_default && anchor_axis == 1);
                    v           = (float) (height ? a.height : a.width);
                    return true;
                }
                float lo = (float) (anchor_axis ? a.y : a.x), hi = lo + (float) (anchor_axis ? a.height : a.width), edge;
                switch(e.anchor_side())
                {
                case calc_expr::as_left: if(anchor_axis) return false; edge = lo; break;
                case calc_expr::as_right: if(anchor_axis) return false; edge = hi; break;
                case calc_expr::as_top: if(!anchor_axis) return false; edge = lo; break;
                case calc_expr::as_bottom: if(!anchor_axis) return false; edge = hi; break;
                case calc_expr::as_center: edge = (lo + hi) / 2; break;
                case calc_expr::as_start: edge = lo; break;
                case calc_expr::as_end: edge = hi; break;
                case calc_expr::as_inside: edge = anchor_end ? hi : lo; break;
                case calc_expr::as_outside: edge = anchor_end ? lo : hi; break;
                default: edge = lo + e.anchor_percent() / 100 * (hi - lo); break;
                }
                float cs = (float) (anchor_axis ? cb.y : cb.x), ce = cs + (float) (anchor_axis ? cb.height : cb.width);
                v        = anchor_end ? ce - edge : edge - cs;
                return true;
            };
            struct resolver_scope
            {
                explicit resolver_scope(const calc_expr::anchor_resolver* r) { calc_expr::set_anchor_resolver(r); }
                ~resolver_scope() { calc_expr::set_anchor_resolver(nullptr); }
            } anchor_scope(&resolver);
            css_offsets offsets = ec.get_offsets();
            auto resolve_inset = [&](css_length& l, int axis, bool end) {
                if(!l.calc() || !l.calc()->uses_anchor()) return;
                anchor_axis = axis;
                anchor_end  = end;
                float v     = (float) l.calc_percent(axis ? cb.height : cb.width);
                l = std::isnan(v) ? css_length::predef_value(0) : css_length(v, css_units_px);
            };
            resolve_inset(offsets.left, 0, false);
            resolve_inset(offsets.right, 0, true);
            resolve_inset(offsets.top, 1, false);
            resolve_inset(offsets.bottom, 1, true);
            int j_self = ec.get_justify_self(), a_self = ec.get_flex_align_self();
            bool area_default_x = false, area_default_y = false;
            pixel_t keep_x0 = cb.x, keep_x1 = cb.x + cb.width, keep_y0 = cb.y, keep_y1 = cb.y + cb.height;
            auto    widen   = [](const css_length& s, const css_length& e, pixel_t start, pixel_t size, pixel_t& lo, pixel_t& hi) {
                if(s.is_predefined() || e.is_predefined()) return;
                lo = std::min(lo, start + s.calc_percent(size));
                hi = std::max(hi, start + size - e.calc_percent(size));
            };
            const bool center_x = (j_self & 0xFF) == flex_align_items_anchor_center, center_y = (a_self & 0xFF) == flex_align_items_anchor_center;
            if(center_x || center_y)
            {
                position a;
                const bool found = has_default && anchor_rect(ec.get_position_anchor(), a);
                if(!found) default_missing = true;
                auto center_on = [&](bool on, int& self, css_length& s, css_length& e, pixel_t start, pixel_t size, pixel_t lo, pixel_t hi, bool& by_default) {
                    if(!on) return;
                    const int overflow = self & ~0xFF;
                    self = flex_align_items_center | overflow;
                    if(!found) return;
                    const pixel_t i0     = start + (s.is_predefined() ? 0_px : s.calc_percent(size));
                    const pixel_t i1     = start + size - (e.is_predefined() ? 0_px : e.calc_percent(size));
                    const pixel_t middle = (lo + hi) / 2;
                    const pixel_t room   = std::max(std::min(middle - i0, i1 - middle), 0_px);
                    s          = css_length((float) (middle - room - start), css_units_px);
                    e          = css_length((float) (start + size - middle - room), css_units_px);
                    by_default = !overflow;
                };
                center_on(center_x, j_self, offsets.left, offsets.right, cb.x, cb.width, a.x, a.right(), area_default_x);
                center_on(center_y, a_self, offsets.top, offsets.bottom, cb.y, cb.height, a.y, a.bottom(), area_default_y);
                if(found && center_x) widen(offsets.left, offsets.right, cb.x, cb.width, keep_x0, keep_x1);
                if(found && center_y) widen(offsets.top, offsets.bottom, cb.y, cb.height, keep_y0, keep_y1);
            }
            if((ec.get_position_area_x() || ec.get_position_area_y()) && !has_default) default_missing = true;
            if((ec.get_position_area_x() || ec.get_position_area_y()) && has_default)
            {
                position a;
                if(!anchor_rect(ec.get_position_anchor(), a)) default_missing = true;
                else
                {
                    auto region = [](int code, pixel_t cs, pixel_t ce, pixel_t lo, pixel_t hi, css_length& s, css_length& e,
                                     int& align, bool& by_default) {
                        pixel_t rs = cs, re = ce;
                        int     al = flex_align_items_center;
                        switch(code)
                        {
                        case 1: rs = cs; re = lo; al = flex_align_items_end; break;
                        case 2: rs = lo; re = hi; al = flex_align_items_center; break;
                        case 3: rs = hi; re = ce; al = flex_align_items_start; break;
                        case 4: rs = cs; re = hi; al = flex_align_items_end; break;
                        case 5: rs = lo; re = ce; al = flex_align_items_start; break;
                        case 6:
                            {
                                const pixel_t middle = (lo + hi) / 2;
                                const pixel_t room   = std::max(std::min(middle - cs, ce - middle), 0_px);
                                rs                   = middle - room;
                                re                   = middle + room;
                                if(align != flex_align_items_normal && align != flex_align_items_auto)
                                {
                                    rs = cs;
                                    re = ce;
                                }
                                al = flex_align_items_center;
                            }
                            break;
                        default: return;
                        }
                        s = css_length((float) (rs - cs), css_units_px);
                        e = css_length((float) (ce - re), css_units_px);
                        if(align == flex_align_items_normal || align == flex_align_items_auto)
                        {
                            align      = al;
                            by_default = true;
                        }
                    };
                    region(ec.get_position_area_x(), cb.x, cb.x + cb.width, a.x, a.right(), offsets.left, offsets.right, j_self, area_default_x);
                    region(ec.get_position_area_y(), cb.y, cb.y + cb.height, a.y, a.bottom(), offsets.top, offsets.bottom, a_self, area_default_y);
                    if(ec.get_position_area_x()) widen(offsets.left, offsets.right, cb.x, cb.width, keep_x0, keep_x1);
                    if(ec.get_position_area_y()) widen(offsets.top, offsets.bottom, cb.y, cb.height, keep_y0, keep_y1);
                }
            }
            const auto& margins = ec.get_margins();
            anchor_axis = 0;
            axis_result h = solve(cb.x, cb.width, offsets.left, offsets.right,
                                  static_rtl ? static_x + par->m_pos.width : static_x,
                                  static_w, static_ah, static_safe_h, static_rtl, j_self,
                                  margins.left, el->bx().m_margins.left,
                                  margins.right, el->bx().m_margins.right, width_of, true,
                                  src_el()->css().get_direction() == direction_rtl);

            pixel_t content_w = h.box - bp_w;
            auto    layout    = [&](pixel_t content_h) {
                if(replaced) return;
                containing_block_context c =
                    content_h >= 0_px
                           ? cbc.new_width_height(content_w + el->box_sizing_width(), content_h + el->box_sizing_height(),
                                                  containing_block_context::size_mode_exact_width |
                                                      containing_block_context::size_mode_used_width |
                                                      containing_block_context::size_mode_exact_height)
                           : cbc.new_width(content_w + el->box_sizing_width(),
                                           containing_block_context::size_mode_exact_width |
                                               containing_block_context::size_mode_used_width);
                c.percent_base = cb.width;
                el->render(0_px, 0_px, c, nullptr, true);
            };
            // a definite height lays out the content with it, so percentages resolve
            bool height_set     = (!el_height.is_predefined() || is_stretch(el_height)) && !replaced;
            bool height_stretch = !replaced && el_height.is_predefined() && !is_content_keyword(el_height) &&
                                  !offsets.top.is_predefined() && !offsets.bottom.is_predefined() &&
                                  align_of(a_self) >= 3;
            if(!height_set && !height_stretch) layout(-1_px);

            pixel_t bp_h = el->bx().m_padding.height() + el->bx().m_borders.height();
            auto height_of = [&](pixel_t avail, bool stretch) -> pixel_t {
                pixel_t content;
                if(is_stretch(el_height))
                {
                    content = avail - bp_h;
                } else if(!el_height.is_predefined())
                {
                    content = el_height.calc_percent(cb.height) - el->box_sizing_height();
                } else if(stretch && !replaced && !is_content_keyword(el_height))
                {
                    content = avail - bp_h;
                } else
                {
                    content = el->m_pos.height;
                }
                if(is_stretch(ec.get_max_height())) content = std::min(content, avail - bp_h);
                else if(limits.max_height.type != containing_block_context::cbc_value_type_none)
                {
                    content = std::min(content, limits.max_height.value);
                }
                if(is_stretch(ec.get_min_height())) content = std::max(content, avail - bp_h);
                else if(limits.min_height.type != containing_block_context::cbc_value_type_none)
                {
                    content = std::max(content, limits.min_height.value);
                }
                return std::max(content, 0_px) + bp_h;
            };
            anchor_axis   = 1;
            axis_result v = solve(cb.y, cb.height, offsets.top, offsets.bottom, static_y, static_h, static_av, static_safe_v, false,
                                  a_self, margins.top, el->bx().m_margins.top, margins.bottom,
                                  el->bx().m_margins.bottom, height_of, false, false);
            pixel_t content_h = v.box - bp_h;
            if(height_set || height_stretch || std::fabs((float) (content_h - el->m_pos.height)) > 0.01f)
            {
                layout(content_h);
            }
            // the block-axis static position predates the mirroring, so mirror it too
            if(lr_flow && offsets.top.is_predefined() && offsets.bottom.is_predefined())
            {
                auto          par_ri = el->parent();
                const pixel_t height = par_ri.get() == this ? m_pos.height : par_ri ? par_ri->m_pos.height : m_pos.height;
                v.pos = off_y + height - el->cold_or_empty().static_pos.y - (v.box + v.m_start + v.m_end);
            }

            // position-area defaults to safe: a too-big box stays in the containing block
            auto keep_in = [](axis_result& r, pixel_t start, pixel_t end) {
                const pixel_t whole = r.box + r.m_start + r.m_end;
                r.pos               = std::max(std::min(r.pos, end - whole), start);
            };
            if(fixed_vp || (!is_root() && css().get_overflow() <= overflow_visible))
            {
                if(area_default_x) keep_in(h, keep_x0, keep_x1);
                if(area_default_y) keep_in(v, keep_y0, keep_y1);
            }
            el->bxw().m_margins.left   = h.m_start;
            el->bxw().m_margins.right  = h.m_end;
            el->bxw().m_margins.top    = v.m_start;
            el->bxw().m_margins.bottom = v.m_end;
            el->m_pos.width      = content_w;
            el->m_pos.height     = content_h;
            el->m_pos.x          = h.pos + el->content_offset_left();
            el->m_pos.y          = v.pos + el->content_offset_top();
            if(lr_flow) el->flip_block_axis();
            if(el_position == element_position_fixed && !fixed_vp)
            {
                // fixed box under a transform: add this padding box's viewport origin
                position here = get_placement();
                el->m_pos.x  += here.x - bx().m_padding.left - view_port.left();
                el->m_pos.y  += here.y - bx().m_padding.top - view_port.top();
            } else if(!fixed_vp)
            {
                el->m_pos.x -= off_x;
                el->m_pos.y -= off_y;
                for(auto p = el->parent(); p && p.get() != this; p = p->parent())
                {
                    if(!p->fx().m_scroll_view) continue;
                    el->m_pos.x += p->get_scroll_left();
                    el->m_pos.y += p->get_scroll_top();
                    p->track_escaped(el);
                }
            }

            if(el->m_cold) el->m_cold->static_pos.pending = false;

            bool         force_hidden = false;
            const int    visibility   = ec.get_position_visibility();
            const auto&  anchor_name  = ec.get_position_anchor();
            if(has_default)
            {
                auto anchor = implicit_anchor ? implicit_anchor : src_el()->get_document()->find_anchor(anchor_name, el->src_el().get());
                if(anchor && (visibility & position_visibility_anchors_visible))
                {
                    auto anchor_ri = anchor->get_render_item();
                    force_hidden   = !anchor_ri || anchor->css().get_visibility() != visibility_visible || anchor_clipped(anchor_ri);
                }
                if(!el->m_anchored)
                {
                    el->m_anchored = true;
                    src_el()->get_document()->add_anchored(el->src_el());
                }
            }
            if(default_missing && (visibility & position_visibility_anchors_valid)) force_hidden = true;
            if(!force_hidden && (visibility & position_visibility_no_overflow))
            {
                auto inset = [](const css_length& l, pixel_t size) { return l.is_predefined() ? 0_px : l.calc_percent(size); };
                pixel_t left   = cb.x + inset(offsets.left, cb.width);
                pixel_t right  = cb.x + cb.width - inset(offsets.right, cb.width);
                pixel_t top    = cb.y + inset(offsets.top, cb.height);
                pixel_t bottom = cb.y + cb.height - inset(offsets.bottom, cb.height);
                const pixel_t slack = 0.01f;
                force_hidden = h.pos < left - slack || h.pos + h.box + h.m_start + h.m_end > right + slack || v.pos < top - slack ||
                               v.pos + v.box + v.m_start + v.m_end > bottom + slack;
            }
            if(force_hidden != el->m_force_hidden)
            {
                el->m_force_hidden = force_hidden;
                src_el()->get_document()->mark_paint_all();
                src_el()->get_document()->mark_layout_damage_unknown();
            }
            key.pos             = el->m_pos;
            key.margins         = el->bx().m_margins;
            key.fixed_below     = el->cold_or_empty().placed.fixed_below;
            el->cold().placed   = key;
        }
    placed:
        // A box that is no containing block of its own placement (relative, sticky) and in which nothing changed since
        // its positioned boxes were placed keeps them where they are: they are placed in it, and the scroll positions
        // between them and their containing blocks didn't move. YouTube's page has ~550 such boxes, walked on every
        // pass a script forced.
        if(!process && !kept && el->m_cold && !el->is_layout_dirty() && !el->m_cold->placed.fixed_below &&
           el->m_cold->subtree.at > el->m_place_mod &&
           el->m_cold->subtree.scroll_moves == scroll_view::s_moves.load(std::memory_order_relaxed) &&
           el->m_cold->subtree.generation == src_el()->get_document()->layout_generation() &&
           !src_el()->get_document()->has_anchored())
        {
            kept = true;
            s_place_stats[2]++;
        }
        if(!kept || el->cold_or_empty().placed.fixed_below)
        {
            el->render_positioned();
            if(!process)
            {
                auto& sp        = el->cold().subtree;
                sp.at           = s_place_clock.load(std::memory_order_relaxed) + 1;
                sp.scroll_moves = scroll_view::s_moves.load(std::memory_order_relaxed);
                sp.generation   = src_el()->get_document()->layout_generation();
            }
            if(el->m_cold)
            {
                bool fixed_below = false;
                for(const auto& inner : el->fx().m_positioned)
                {
                    if(inner->src_el()->css().get_position() == element_position_fixed || inner->cold_or_empty().placed.fixed_below)
                    {
                        fixed_below = true;
                        break;
                    }
                }
                el->m_cold->placed.fixed_below = fixed_below;
            }
        }
        // after its own positioned boxes are placed: a fixed box that only holds them painted nothing before, was
        // left out of the fixed boxes and so never drawn
        if(process && el_position == element_position_fixed)
        {
            // so an invisible full-window overlay doesn't redraw on every scroll
            position fixed_pos;
            bool     any = false;
            el->painted_bounds(fixed_pos, any, 0_px, 0_px);
            if(any) src_el()->get_document()->add_fixed_box(fixed_pos, el->is_overlay_box(), el);
        }
    }

    if(!fx().m_positioned.empty())
    {
        auto& positioned = fxw().m_positioned;
        auto  by_z       = [](const std::shared_ptr<render_item>& Left, const std::shared_ptr<render_item>& Right) {
            return (Left->paint_z_index() < Right->paint_z_index());
        };
        // stable_sort takes a buffer from the heap on each call, and the list is almost always in order already
        if(!std::is_sorted(positioned.begin(), positioned.end(), by_z)) std::stable_sort(positioned.begin(), positioned.end(), by_z);
    }
}

void yurba::html::render_item::track_escaped(const std::shared_ptr<render_item>& box)
{
    for(auto& e : fxw().m_escaped)
    {
        if(e.box.lock() != box) continue;
        e.left = get_scroll_left();
        e.top  = get_scroll_top();
        return;
    }
    fxw().m_escaped.push_back({box, get_scroll_left(), get_scroll_top()});
}

bool yurba::html::render_item::escaped(const render_item* box) const
{
    if(src_el()->is_positioned()) return false;
    for(const auto& e : fx().m_escaped)
    {
        if(e.box.lock().get() == box) return box->css().get_position() == element_position_absolute;
    }
    return false;
}

void yurba::html::render_item::scrolled()
{
    auto doc = src_el()->get_document();
    if(!fx().m_escaped.empty())
    {
        auto& escaped_boxes = fxw().m_escaped;
        std::erase_if(escaped_boxes, [this](const escaped_box& e) {
                                               auto box = e.box.lock();
                                               return !box || !escaped(box.get());
                                           });
        for(auto& e : escaped_boxes)
        {
            auto box = e.box.lock();
            box->m_pos.x += get_scroll_left() - e.left;
            box->m_pos.y += get_scroll_top() - e.top;
            e.left        = get_scroll_left();
            e.top         = get_scroll_top();
        }
        if(!escaped_boxes.empty())
        {
            doc->mark_paint_all();
            doc->mark_layout_damage_unknown();
        }
    }
    doc->anchors_scrolled();
}

bool yurba::html::render_item::anchor_clipped(const std::shared_ptr<render_item>& anchor) const
{
    if(anchor->m_force_hidden) return true;
    position box = anchor->m_pos;
    box += anchor->bx().m_padding;
    box += anchor->bx().m_borders;
    const render_item* child = anchor.get();
    for(auto p = anchor->parent(); p && p.get() != this; child = p.get(), p = p->parent())
    {
        if(p->m_force_hidden) return true;
        box.x -= p->get_scroll_left();
        box.y -= p->get_scroll_top();
        if((p->css().get_overflow() > overflow_visible || p->css().paint_clip()) && !p->escaped(child))
        {
            position clip(-p->bx().m_padding.left, -p->bx().m_padding.top, p->m_pos.width + p->bx().m_padding.width(), p->m_pos.height + p->bx().m_padding.height());
            if(!box.does_intersect(&clip, true)) return true;
        }
        box.x += p->m_pos.x;
        box.y += p->m_pos.y;
    }
    return false;
}

// css-position-3 §3.4; depends on scroll positions, so computed on every use
void yurba::html::render_item::sticky_offset(pixel_t& dx, pixel_t& dy) const
{
    dx = dy = 0_px;
    const auto& c = css();
    if(c.get_position() != element_position_sticky) return;
    const auto& off = c.get_offsets();
    if(off.top.is_predefined() && off.bottom.is_predefined() && off.left.is_predefined() && off.right.is_predefined())
    {
        return;
    }
    auto par = parent();
    if(!par) return;
    // document coordinates
    position scrollport;
    bool     found = false;
    for(auto a = par; a; a = a->parent())
    {
        if(!is_sticky_scroller(*a)) continue;
        position p = a->get_placement(false);
        scrollport = position(p.x - a->bx().m_padding.left, p.y - a->bx().m_padding.top, p.width + a->bx().m_padding.width(),
                              p.height + a->bx().m_padding.height());
        found      = true;
        break;
    }
    if(!found)
    {
        position vp;
        src_el()->get_document()->container()->get_viewport(vp);
        scrollport = vp;
    }
    position b = get_placement(false);
    b.x       -= bx().m_padding.left + bx().m_borders.left;
    b.y       -= bx().m_padding.top + bx().m_borders.top;
    b.width   += bx().m_padding.width() + bx().m_borders.width();
    b.height  += bx().m_padding.height() + bx().m_borders.height();
    position cb = par->get_placement(false);
    // top first, since it wins over bottom
    {
        pixel_t room_down = cb.bottom() - b.bottom() - bx().m_margins.bottom; // how far it can move down in its block
        pixel_t room_up   = cb.top() - b.top() + bx().m_margins.top;          // how far up (negative)
        pixel_t v         = 0_px;
        if(!off.bottom.is_predefined())
        {
            pixel_t limit = scrollport.bottom() - off.bottom.calc_percent(scrollport.height);
            if(b.bottom() > limit) v = std::max(limit - b.bottom(), std::min(0_px, room_up));
        }
        if(!off.top.is_predefined())
        {
            pixel_t limit = scrollport.top() + off.top.calc_percent(scrollport.height);
            if(b.top() + v < limit) v = std::min(limit - b.top(), std::max(0_px, room_down));
        }
        dy = v;
    }
    {
        pixel_t room_right = cb.right() - b.right() - bx().m_margins.right;
        pixel_t room_left  = cb.left() - b.left() + bx().m_margins.left;
        pixel_t h          = 0_px;
        if(!off.right.is_predefined())
        {
            pixel_t limit = scrollport.right() - off.right.calc_percent(scrollport.width);
            if(b.right() > limit) h = std::max(limit - b.right(), std::min(0_px, room_left));
        }
        if(!off.left.is_predefined())
        {
            pixel_t limit = scrollport.left() + off.left.calc_percent(scrollport.width);
            if(b.left() + h < limit) h = std::min(limit - b.left(), std::max(0_px, room_right));
        }
        dx = h;
    }
}

bool yurba::html::render_item::sticks_to_viewport() const
{
    for(auto a = parent(); a; a = a->parent())
    {
        if(is_sticky_scroller(*a)) return false;
    }
    return true;
}

bool yurba::html::render_item::get_sticky_rules(sticky_rules& rules) const
{
    const auto& c = css();
    if(c.get_position() != element_position_sticky) return false;
    const auto& off = c.get_offsets();
    auto par = parent();
    if(!par) return false;
    position vp;
    src_el()->get_document()->container()->get_viewport(vp);
    position b = get_placement(false);
    b.x       -= bx().m_padding.left + bx().m_borders.left;
    b.y       -= bx().m_padding.top + bx().m_borders.top;
    b.width   += bx().m_padding.width() + bx().m_borders.width();
    b.height  += bx().m_padding.height() + bx().m_borders.height();
    position cb = par->get_placement(false);
    rules.top          = b.top();
    rules.bottom       = b.bottom();
    rules.room_down    = cb.bottom() - b.bottom() - bx().m_margins.bottom;
    rules.room_up      = cb.top() - b.top() + bx().m_margins.top;
    rules.has_top      = !off.top.is_predefined();
    rules.has_bottom   = !off.bottom.is_predefined();
    rules.inset_top    = rules.has_top ? off.top.calc_percent(vp.height) : 0_px;
    rules.inset_bottom = rules.has_bottom ? off.bottom.calc_percent(vp.height) : 0_px;
    return true;
}
