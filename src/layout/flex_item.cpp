#include <algorithm>
#include <cmath>
#include "flex_item.h"
#include "flex_line.h"
#include "types.h"

void yurba::html::flex_item::init(const yurba::html::containing_block_context& self_size,
                               yurba::html::formatting_context* fmt_ctx, flex_align_items align_items)
{
    // negative factors are invalid
    grow = static_cast<int>(std::nearbyint(el->css().get_flex_grow() * 1000.0));
    grow = std::max(grow, 0);

    shrink = static_cast<int>(std::nearbyint(el->css().get_flex_shrink() * 1000.0));
    if(shrink < 0)
    {
        shrink = 1000;
    }

    if(el->css().has_calc_size()) el->resolve_calc_size(self_size);
    el->calc_outlines(self_size.render_width);
    order = el->css().get_order();

    // first: a stretched column item is measured at its stretched width
    if(el->css().get_flex_align_self() == flex_align_items_auto)
    {
        align = align_items;
    } else
    {
        align = el->css().get_flex_align_self();
        if((align & 0xFF) == flex_align_items_anchor_center) align = flex_align_items_center;
    }

    direction_specific_init(self_size, fmt_ctx);

    main_size = base_size;
    if(!max_size.is_default() && main_size > pixel_t(max_size))
    {
        main_size = max_size;
    }
    if(main_size < min_size)
    {
        main_size = min_size;
    }

    frozen = false;
}

void yurba::html::flex_item::place(flex_line& ln, pixel_t main_pos, const containing_block_context& self_size,
                                formatting_context* fmt_ctx)
{
    apply_main_auto_margins();
    set_main_position(main_pos);
    if(apply_cross_auto_margins(ln.cross_size))
    {
        set_cross_position(ln.cross_start);
    } else if((align & flex_align_items_safe) && (align & 0xFF) != flex_align_items_baseline && get_el_cross_size() > ln.cross_size)
    {
        set_cross_position(ln.reverse_cross ? ln.cross_start + ln.cross_size - get_el_cross_size() : ln.cross_start);
    } else
    {
        switch(align & 0xFF)
        {
        case flex_align_items_baseline:
            align_baseline(ln, self_size, fmt_ctx);
            break;
        case flex_align_items_flex_end:
            if(ln.reverse_cross)
            {
                set_cross_position(ln.cross_start);
            } else
            {
                set_cross_position(ln.cross_start + ln.cross_size - get_el_cross_size());
            }
            break;
        case flex_align_items_end:
            set_cross_position(ln.cross_start + ln.cross_size - get_el_cross_size());
            break;
        case flex_align_items_center:
            set_cross_position(ln.cross_start + ln.cross_size / 2_px - get_el_cross_size() / 2_px);
            break;
        case flex_align_items_flex_start:
            if(ln.reverse_cross)
            {
                set_cross_position(ln.cross_start + ln.cross_size - get_el_cross_size());
            } else
            {
                set_cross_position(ln.cross_start);
            }
            break;
        case flex_align_items_start:
            set_cross_position(ln.cross_start);
            break;
        default:
            align_stretch(ln, self_size, fmt_ctx);
            break;
        }
    }
}

static bool aligns_by_stretch(int align)
{
    switch(align & 0xFF)
    {
    case yurba::html::flex_align_items_baseline:
    case yurba::html::flex_align_items_flex_end:
    case yurba::html::flex_align_items_end:
    case yurba::html::flex_align_items_center:
    case yurba::html::flex_align_items_flex_start:
    case yurba::html::flex_align_items_start:
        return false;
    default:
        return true;
    }
}

// In a menu (a column with max-height) a group of buttons with height: 100% made each button as tall as the group.
uint32_t yurba::html::flex_item::column_height_mode(const containing_block_context& self_size) const
{
    const css_length& own_height = el->css().get_height();
    const css_length& basis      = el->css().get_flex_basis();
    const bool        container_definite =
        self_size.height.type == containing_block_context::cbc_value_type_absolute && !self_size.height_indefinite;
    const bool own_definite = (!own_height.is_predefined() && !own_height.has_percentage()) ||
                              (!basis.is_predefined() && !basis.has_percentage() && basis.val() >= 0 && !basis.is_calc_size());
    return containing_block_context::size_mode_exact_height |
           (container_definite || own_definite ? 0u : (uint32_t) containing_block_context::size_mode_indefinite_height);
}

bool yurba::html::flex_item::stretched_in_column() const
{
    if(auto_margin_cross_start || auto_margin_cross_end) return false;
    return aligns_by_stretch(align);
}

bool yurba::html::flex_item::stretched_in_row() const
{
    if(auto_margin_cross_start || auto_margin_cross_end) return false;
    if(!aligns_by_stretch(align)) return false;
    const css_length& h = el->css().get_height();
    return (h.is_predefined() && !render_item::is_content_keyword(h)) || el->src_el()->height_is_intrinsic();
}

yurba::html::pixel_t yurba::html::flex_item::get_last_baseline(baseline::_baseline_type type) const
{
    if(type == baseline::baseline_type_top)
    {
        return el->get_last_baseline();
    }
    if(type == baseline::baseline_type_bottom)
    {
        return el->height() - el->get_last_baseline();
    }
    return 0_px;
}

yurba::html::pixel_t yurba::html::flex_item::get_first_baseline(yurba::html::baseline::_baseline_type type) const
{
    if(type == baseline::baseline_type_top)
    {
        return el->get_first_baseline();
    }
    if(type == baseline::baseline_type_bottom)
    {
        return el->height() - el->get_first_baseline();
    }
    return 0_px;
}

namespace
{
    int calc_size_flex_basis(int basis)
    {
        switch(basis)
        {
        case yurba::html::width_min_content: return yurba::html::flex_basis_min_content;
        case yurba::html::width_max_content: return yurba::html::flex_basis_max_content;
        case yurba::html::width_fit_content: return yurba::html::flex_basis_fit_content;
        case yurba::html::calc_size_basis_content: return yurba::html::flex_basis_content;
        default: return yurba::html::flex_basis_auto;
        }
    }
}

void yurba::html::flex_item_row_direction::direction_specific_init(const yurba::html::containing_block_context& self_size,
                                                                yurba::html::formatting_context*             fmt_ctx)
{
    if(el->css().get_margins().left.is_predefined())
    {
        auto_margin_main_start = 0_px;
    }
    if(el->css().get_margins().right.is_predefined())
    {
        auto_margin_main_end = 0_px;
    }
    if(el->css().get_margins().top.is_predefined())
    {
        auto_margin_cross_start = true;
    }
    if(el->css().get_margins().bottom.is_predefined())
    {
        auto_margin_cross_end = true;
    }
    def_value<pixel_t> content_size(0_px);
    if(el->css().get_min_width().is_predefined())
    {
        min_size     = el->intrinsic(self_size, fmt_ctx).content_min;
        content_size = min_size;
        el->calc_outlines(self_size.render_width);
        // css-flexbox-1 §4.5 automatic minimum
        if(el->css().get_overflow() != overflow_visible)
        {
            min_size = el->render_offset_width();
        } else if(!el->css().get_width().is_predefined() &&
                  (!el->css().get_width().has_percentage() ||
                   ((self_size.size_mode & containing_block_context::size_mode_content) == 0 && !self_size.intrinsic)))
        {
            min_size = std::min(pixel_t(min_size),
                                el->css().get_width().calc_percent(self_size.render_width) + el->render_offset_width());
        }
    } else
    {
        min_size = el->css().get_min_width().calc_percent(self_size.render_width) + el->render_offset_width();
    }
    if(!el->css().get_max_width().is_predefined())
    {
        max_size = el->css().get_max_width().calc_percent(self_size.render_width) + el->render_offset_width();
        if(el->css().get_min_width().is_predefined()) min_size = std::min(pixel_t(min_size), pixel_t(max_size));
    }
    bool flex_basis_predefined = el->css().get_flex_basis().is_predefined();
    int  predef                = flex_basis_auto;
    if(flex_basis_predefined)
    {
        predef = el->css().get_flex_basis().predef();
    } else
    {
        if(el->css().get_flex_basis().val() < 0)
        {
            flex_basis_predefined = true;
        }
    }

    // percentages are cyclic while the container is measured
    bool measuring = (self_size.size_mode & containing_block_context::size_mode_content) != 0 || self_size.intrinsic;
    if(!flex_basis_predefined && measuring && el->css().get_flex_basis().has_percentage())
    {
        flex_basis_predefined = true;
        predef                = flex_basis_auto;
    }
    const css_length& basis_value = el->css().get_flex_basis();
    auto keyword_basis = [&](int predef) {
        if(predef == flex_basis_auto &&
           (el->css().get_width().is_predefined() || (measuring && el->css().get_width().has_percentage())))
        {
            predef = flex_basis_content;
        }

        const pixel_t available = self_size.render_width.value - el->content_offset_width() + el->render_offset_width();
        const bool    fit       = predef == flex_basis_fit_content;
        if(fit || predef == flex_basis_max_content) predef = flex_basis_content;
        switch(predef)
        {
        case flex_basis_auto:
            base_size = el->css().get_width().calc_percent(self_size.render_width) + el->render_offset_width();
            break;
        case flex_basis_content:
            {
                // intrinsic() applies min/max-width, which don't limit the base size
                const css_length& min_w   = el->css().get_min_width();
                bool              no_min  = min_w.is_predefined() || (!min_w.calc() && min_w.val() == 0);
                // css-flexbox-1 §9.2 3.B: a preferred aspect ratio and a definite cross size give the base size
                // (a button box with a width: 100% child was as wide as the measuring width)
                const css_length& cross      = el->css().get_height();
                const bool        cross_pct  = cross.has_percentage();
                const bool        cross_known = !cross.is_predefined() &&
                                               (!cross_pct || self_size.height.type == containing_block_context::cbc_value_type_absolute);
                if(el->css().get_aspect_ratio() > 0 && cross_known && !el->src_el()->is_replaced() &&
                   el->css().vertical_direction() == 0 && el->css().get_width().is_predefined())
                {
                    el->calc_outlines(self_size.render_width);
                    const pixel_t h = cross.calc_percent(cross_pct ? self_size.height.value : 0_px);
                    base_size       = std::max(h * pixel_t(el->css().get_aspect_ratio()), 0_px) + el->render_offset_width();
                } else if(el->fits_by_intrinsic() && no_min && render_item::intrinsic_used("flex"))
                {
                    containing_block_context cb = self_size;
                    cb.intrinsic                = true;
                    auto s                      = el->intrinsic(cb, fmt_ctx);
                    el->calc_outlines(self_size.render_width);
                    base_size = s.box_max + el->content_offset_width();
                } else
                {
                    pixel_t avail = self_size.render_width.value;
                    // a table stays in the line: a width: 100% cell makes its max-content infinite
                    if(!is_one_of(el->src_el()->css().get_display(), display_table, display_inline_table))
                    {
                        avail = std::max(avail, pixel_t(100000));
                    }
                    containing_block_context cb =
                        self_size.new_width(avail + el->content_offset_width(),
                                            containing_block_context::size_mode_content |
                                                containing_block_context::size_mode_exact_width);
                    cb.intrinsic = true;
                    base_size    = el->measure(0_px, 0_px, cb, fmt_ctx).natural_width;
                }
            }
            if(fit)
            {
                pixel_t least = el->measure(0_px, 0_px, self_size.new_width(el->content_offset_width(), containing_block_context::size_mode_content),
                                            fmt_ctx)
                                    .natural_width;
                base_size = std::min(base_size, std::max(least, available));
            }
            break;
        case flex_basis_min_content:
            if(content_size.is_default())
            {
                content_size = el->measure(0_px, 0_px,
                                          self_size.new_width(el->content_offset_width(),
                                                              containing_block_context::size_mode_content),
                                          fmt_ctx)
                                   .natural_width;
            }
            base_size = content_size;
            break;
        default:
            base_size = 0;
            break;
        }
    };
    if(basis_value.is_calc_size())
    {
        const int basis = basis_value.size_basis();
        if(basis == width_stretch) base_size = self_size.render_width.value - el->content_offset_width() + el->render_offset_width();
        else keyword_basis(calc_size_flex_basis(basis));
        calc_expr::set_size((float) (base_size - el->render_offset_width()));
        base_size = std::max(pixel_t(basis_value.calc_percent(self_size.render_width)), 0_px) + el->render_offset_width();
    } else if(flex_basis_predefined)
    {
        keyword_basis(predef);
    } else
    {
        base_size = el->css().get_flex_basis().calc_percent(self_size.render_width) + el->render_offset_width();
    }

    scaled_flex_shrink_factor = (base_size - el->render_offset_width()) * pixel_t(shrink);
}

void yurba::html::flex_item_row_direction::apply_main_auto_margins()
{
    if(!auto_margin_main_start.is_default())
    {
        el->margins_w().left  = auto_margin_main_start;
        el->pos().x            += auto_margin_main_start;
    }
    if(!auto_margin_main_end.is_default())
    {
        el->margins_w().right = auto_margin_main_end;
    }
}

bool yurba::html::flex_item_row_direction::apply_cross_auto_margins(pixel_t cross_size)
{
    if(auto_margin_cross_end || auto_margin_cross_start)
    {
        int margins_num = 0;
        if(auto_margin_cross_end)
        {
            margins_num++;
        }
        if(auto_margin_cross_start)
        {
            margins_num++;
        }
        pixel_t margin = (cross_size - el->height()) / pixel_t(margins_num);
        if(auto_margin_cross_start)
        {
            el->margins_w().top = margin;
            el->pos().y           = el->content_offset_top();
        }
        if(auto_margin_cross_end)
        {
            el->margins_w().bottom = margin;
        }
        return true;
    }
    return false;
}

void yurba::html::flex_item_row_direction::set_main_position(pixel_t pos)
{
    el->pos().x = pos + el->content_offset_left();
}

void yurba::html::flex_item_row_direction::set_cross_position(pixel_t pos)
{
    el->pos().y = pos + el->content_offset_top();
}

void yurba::html::flex_item_row_direction::align_stretch(flex_line& ln, const containing_block_context& self_size,
                                                      formatting_context* fmt_ctx)
{
    set_cross_position(ln.cross_start);
    if((el->css().get_height().is_predefined() && !render_item::is_content_keyword(el->css().get_height())) ||
       el->src_el()->height_is_intrinsic())
    {
        el->render(el->left(), el->top(),
                   self_size.item_width_height(el->pos().width + el->box_sizing_width(),
                                              ln.cross_size - el->content_offset_height() + el->box_sizing_height(),
                                              containing_block_context::size_mode_exact_width |
                                                  containing_block_context::size_mode_exact_height),
                   fmt_ctx);
        apply_main_auto_margins();
    }
}

void yurba::html::flex_item_row_direction::align_baseline(yurba::html::flex_line& ln,
                                                       const containing_block_context& /*self_size*/,
                                                       formatting_context* /*fmt_ctx*/)
{
    if(align & flex_align_items_last)
    {
        set_cross_position(ln.cross_start + ln.last_baseline.get_offset_from_top(ln.cross_size) -
                           el->get_last_baseline());
    } else
    {
        set_cross_position(ln.cross_start + ln.first_baseline.get_offset_from_top(ln.cross_size) -
                           el->get_first_baseline());
    }
}

yurba::html::pixel_t yurba::html::flex_item_row_direction::get_el_main_size()
{
    return el->width();
}

yurba::html::pixel_t yurba::html::flex_item_row_direction::get_el_cross_size()
{
    return el->height();
}

void yurba::html::flex_item_column_direction::direction_specific_init(const yurba::html::containing_block_context& self_size,
                                                                   yurba::html::formatting_context*             fmt_ctx)
{
    if(el->css().get_margins().top.is_predefined())
    {
        auto_margin_main_start = 0_px;
    }
    if(el->css().get_margins().bottom.is_predefined())
    {
        auto_margin_main_end = 0_px;
    }
    if(el->css().get_margins().left.is_predefined())
    {
        auto_margin_cross_start = true;
    }
    if(el->css().get_margins().right.is_predefined())
    {
        auto_margin_cross_end = true;
    }
    // a full-width min-content measure is the same layout as the fit-content basis
    bool    min_fills_width = false;
    pixel_t min_measured    = 0_px;
    auto content_height = [&]() {
        auto&            c      = el->src_el()->css_w();
        const css_length height = c.get_height();
        c.set_used_size(1, css_length::predef_value(width_auto));
        el->drop_layout_caches();
        el->measure(0_px, 0_px, self_size, fmt_ctx);
        pixel_t ret = el->height();
        c.set_used_size(1, height);
        el->drop_layout_caches();
        return ret;
    };
    if(el->css().get_min_height().is_predefined())
    {
        // contained or flex/grid items that will stretch are measured at full width (matches Chrome)
        int  a        = align & 0xFF;
        auto parent   = el->parent();
        auto display  = el->css().get_display();
        bool contains = el->css().contains_inline_size() ||
                        is_one_of(display, display_flex, display_inline_flex, display_grid, display_inline_grid);
        bool stretch  = contains && !el->src_el()->is_replaced() &&
                       el->css().get_writing_mode() == writing_mode_horizontal_tb && parent &&
                       parent->css().get_flex_wrap() == flex_wrap_nowrap &&
                       (a == flex_align_items_stretch || a == flex_align_items_normal) &&
                       (el->css().get_width().is_predefined() || el->src_el()->width_is_intrinsic()) &&
                       !auto_margin_cross_start && !auto_margin_cross_end &&
                       (self_size.size_mode & containing_block_context::size_mode_content) == 0 && pixel_t(self_size.render_width) > 0_px;
        if(stretch)
        {
            pixel_t w = clamp_column_item_width(el, pixel_t(self_size.render_width) - el->content_offset_width() + el->box_sizing_width(), self_size);
            el->measure(0_px, 0_px, self_size.item_width(w, containing_block_context::size_mode_exact_width), fmt_ctx);
        } else
        {
            el->measure(0_px, 0_px, self_size.new_width(self_size.render_width, containing_block_context::size_mode_content),
                       fmt_ctx);
            // wider than the room: the item gets the room (fit-content), and its height is the one at that width. A wrapping
            // flex row of percentage-wide items (YouTube's video grid) was measured at its max-content width, with
            // larger thumbnails, and that taller minimum stretched every row.
            if(pixel_t(self_size.render_width) > 0_px && el->width() > pixel_t(self_size.render_width) + 0.01_px)
            {
                el->measure(0_px, 0_px, self_size, fmt_ctx);
            }
            const auto& c   = el->css();
            min_fills_width = el->width() >= pixel_t(self_size.render_width) - 0.01_px && pixel_t(self_size.render_width) > 0_px &&
                              c.get_display() == display_block && !el->src_el()->is_replaced() && !c.is_multicol() &&
                              c.get_writing_mode() == writing_mode_horizontal_tb && c.get_height().is_predefined() &&
                              !c.get_max_height().has_percentage() && !c.contains_inline_size();
        }
        min_size     = el->height();
        min_measured = el->height();
        if(el->css().get_overflow() != overflow_visible)
        {
            min_size = el->render_offset_height();
        } else if(!el->css().get_height().is_predefined() &&
                  (!el->css().get_height().has_percentage() || self_size.height.type == containing_block_context::cbc_value_type_absolute))
        {
            min_size = std::min(content_height(), el->css().get_height().calc_percent(self_size.height) + el->render_offset_height());
        }
    } else
    {
        min_size = el->css().get_min_height().calc_percent(self_size.height) + el->render_offset_height();
    }
    // a percentage of an indefinite height is none: in a column that is itself a flex: 1 1 0% item of an auto-height
    // column, max-height: 100% took the 0 basis and the item's content collapsed (accuweather.com's consent banner)
    const bool max_indefinite = el->css().get_max_height().has_percentage() &&
                                (self_size.height.type != containing_block_context::cbc_value_type_absolute || self_size.height_indefinite);
    if(!el->css().get_max_height().is_predefined() && !max_indefinite)
    {
        max_size = el->css().get_max_height().calc_percent(self_size.height) + el->render_offset_height();
        if(el->css().get_min_height().is_predefined()) min_size = std::min(pixel_t(min_size), pixel_t(max_size));
    }

    bool flex_basis_predefined = el->css().get_flex_basis().is_predefined();
    int  predef                = flex_basis_auto;
    if(flex_basis_predefined)
    {
        predef = el->css().get_flex_basis().predef();
    } else
    {
        if(el->css().get_flex_basis().val() < 0)
        {
            flex_basis_predefined = true;
        }
    }

    const css_length& basis_value = el->css().get_flex_basis();
    auto keyword_basis = [&](int predef) {
        if(predef != flex_basis_auto && !el->css().get_height().is_predefined())
        {
            base_size = content_height();
            return;
        }
        if(predef == flex_basis_auto && el->css().get_height().is_predefined())
        {
            predef = flex_basis_fit_content;
        }
        switch(predef)
        {
        case flex_basis_auto:
            if(el->css().get_height().has_percentage() && self_size.height.type != containing_block_context::cbc_value_type_absolute)
            {
                el->measure(0_px, 0_px, self_size, fmt_ctx);
                base_size = el->height();
            } else
            {
                base_size = el->css().get_height().calc_percent(self_size.height) + el->render_offset_height();
            }
            break;
        case flex_basis_content:
        case flex_basis_fit_content:
            if(min_fills_width)
            {
                base_size = min_measured;
                break;
            }
            el->measure(0_px, 0_px, self_size, fmt_ctx);
            base_size = el->height();
            break;
        case flex_basis_max_content:
            el->measure(0_px, 0_px, self_size, fmt_ctx);
            base_size = el->height();
            break;
        case flex_basis_min_content:
            base_size = min_size;
            break;
        default:
            base_size = 0_px;
        }
    };
    if(basis_value.is_calc_size())
    {
        const int     basis = basis_value.size_basis();
        const bool    known = self_size.height.type == containing_block_context::cbc_value_type_absolute;
        const pixel_t whole = known ? pixel_t(self_size.height) : 0_px;
        if(basis == width_stretch) base_size = whole - el->content_offset_height() + el->render_offset_height();
        else keyword_basis(calc_size_flex_basis(basis));
        calc_expr::set_size((float) (base_size - el->render_offset_height()));
        base_size = std::max(pixel_t(basis_value.calc_percent(whole)), 0_px) + el->render_offset_height();
    } else if(flex_basis_predefined)
    {
        keyword_basis(predef);
    } else
    {
        if(el->css().get_flex_basis().has_percentage())
        {
            if(self_size.height.type == containing_block_context::cbc_value_type_absolute)
            {
                base_size = el->css().get_flex_basis().calc_percent(self_size.height) + el->render_offset_height();
            } else
            {
                // css-flexbox-1 §7.2.3: a percentage of an indefinite height means content
                el->measure(0_px, 0_px, self_size, fmt_ctx);
                base_size = el->height();
            }
        } else
        {
            base_size = pixel_t(el->css().get_flex_basis().val()) + el->render_offset_height();
        }
    }

    scaled_flex_shrink_factor = (base_size - el->render_offset_height()) * pixel_t(shrink);
}

void yurba::html::flex_item_column_direction::apply_main_auto_margins()
{
    if(!auto_margin_main_start.is_default())
    {
        el->margins_w().top  = auto_margin_main_start;
        el->pos().y           += auto_margin_main_start;
    }
    if(!auto_margin_main_end.is_default())
    {
        el->margins_w().bottom = auto_margin_main_end;
    }
}

bool yurba::html::flex_item_column_direction::apply_cross_auto_margins(pixel_t cross_size)
{
    if(auto_margin_cross_end || auto_margin_cross_start)
    {
        int margins_num = 0;
        if(auto_margin_cross_end)
        {
            margins_num++;
        }
        if(auto_margin_cross_start)
        {
            margins_num++;
        }
        // only a lone end margin takes negative free space; old auto margins are left out
        pixel_t width = el->width() - (auto_margin_cross_start ? el->get_margins().left : 0_px) -
                        (auto_margin_cross_end ? el->get_margins().right : 0_px);
        pixel_t free   = cross_size - width;
        pixel_t margin = std::max(0_px, free) / pixel_t(margins_num);
        if(auto_margin_cross_start)
        {
            el->margins_w().left = margin;
        }
        if(auto_margin_cross_end)
        {
            el->margins_w().right = auto_margin_cross_start ? margin : free;
        }
        return true;
    }
    return false;
}

void yurba::html::flex_item_column_direction::set_main_position(pixel_t pos)
{
    el->pos().y = pos + el->content_offset_top();
}

void yurba::html::flex_item_column_direction::set_cross_position(pixel_t pos)
{
    el->pos().x = pos + el->content_offset_left();
}

void yurba::html::flex_item_column_direction::align_stretch(flex_line& ln, const containing_block_context& self_size,
                                                         formatting_context* fmt_ctx)
{
    // auto margins from place() are in content_offset_height() but not in main_size
    pixel_t auto_margins = (auto_margin_main_start.is_default() ? 0_px : el->get_margins().top) +
                           (auto_margin_main_end.is_default() ? 0_px : el->get_margins().bottom);
    const css_length& width = el->css().get_width();
    // a text field's or textarea's width from size/cols stretches like auto
    const bool own_width = !width.is_predefined() && el->src_el()->width_is_intrinsic();
    const uint32_t exact_height = column_height_mode(self_size);
    if(render_item::is_content_keyword(width))
    {
        pixel_t height = main_size - el->content_offset_height() + auto_margins + el->box_sizing_height();
        auto    rw     = el->render(ln.cross_start, el->pos().y - el->content_offset_top(),
                                    self_size.item_width_height(ln.cross_size, height, exact_height),
                                    fmt_ctx, false);
        pixel_t w      = width.predef() == width_min_content ? rw.min_width : rw.natural_width;
        if(w < ln.cross_size)
        {
            el->render(ln.cross_start, el->pos().y - el->content_offset_top(),
                       self_size.item_width_height(w, height, exact_height),
                       fmt_ctx, false);
        }
    } else if(!width.is_predefined() && !own_width)
    {
        el->render(ln.cross_start, el->pos().y - el->content_offset_top(),
                   self_size.item_width_height(ln.cross_size - el->content_offset_width() + el->box_sizing_width(),
                                              main_size - el->content_offset_height() + auto_margins + el->box_sizing_height(),
                                              exact_height),
                   fmt_ctx, false);
    } else
    {
        pixel_t css_width = clamp_column_item_width(
            el, ln.cross_size - el->content_offset_width() + el->box_sizing_width(), self_size);
        el->render(ln.cross_start, el->pos().y - el->content_offset_top(),
                   self_size.item_width_height(css_width,
                                              main_size - el->content_offset_height() + auto_margins + el->box_sizing_height(),
                                              containing_block_context::size_mode_exact_width | exact_height),
                   fmt_ctx, false);
    }
    apply_main_auto_margins();
}

void yurba::html::flex_item_column_direction::align_baseline(yurba::html::flex_line& ln,
                                                          const containing_block_context& /*self_size*/,
                                                          formatting_context* /*fmt_ctx*/)
{
    // no baseline alignment in a column: start or end
    if(align & flex_align_items_last)
    {
        if(ln.reverse_cross)
        {
            set_cross_position(ln.cross_start);
        } else
        {
            set_cross_position(ln.cross_start + ln.cross_size - get_el_cross_size());
        }
    } else
    {
        if(!ln.reverse_cross)
        {
            set_cross_position(ln.cross_start);
        } else
        {
            set_cross_position(ln.cross_start + ln.cross_size - get_el_cross_size());
        }
    }
}

yurba::html::pixel_t yurba::html::flex_item_column_direction::get_el_main_size()
{
    return el->height();
}

yurba::html::pixel_t yurba::html::flex_item_column_direction::get_el_cross_size()
{
    return el->width();
}
