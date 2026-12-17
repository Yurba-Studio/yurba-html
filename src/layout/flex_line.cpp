#include "flex_line.h"
#include "flex_item.h"
#include "types.h"

// css-flexbox-1 §9.7; step numbers below are the spec's
void yurba::html::flex_line::distribute_free_space(pixel_t container_main_size)
{
    if(main_size < container_main_size)
    {
        distribute_free_space_grow(container_main_size);
    } else
    {
        distribute_free_space_shrink(container_main_size);
    }
}

void yurba::html::flex_line::distribute_free_space_grow(pixel_t container_main_size)
{
    pixel_t initial_free_space = container_main_size;

    bool all_inflexible = true;

    for(auto& item : items)
    {
        if(item->grow == 0 || item->base_size > item->main_size)
        {
            item->frozen        = true;
            item->clamp_state   = flex_clamp_state_inflexible;
            initial_free_space -= item->main_size;
        } else
        {
            initial_free_space -= item->base_size;
            all_inflexible      = false;
        }
    }

    if(all_inflexible)
    {
        return;
    }

    while(true)
    {
        // 4.b; factors are scaled by 1000
        int     sum_flex_grow_factor = 0;
        pixel_t remaining_free_space = container_main_size;

        for(auto& item : items)
        {
            if(item->frozen)
            {
                remaining_free_space -= item->main_size;
            } else
            {
                remaining_free_space -= item->base_size;
                sum_flex_grow_factor += item->grow;
            }
        }

        if(sum_flex_grow_factor < 1000)
        {
            pixel_t adjusted_free_space = initial_free_space * pixel_t(sum_flex_grow_factor) / 1000_px;
            if(adjusted_free_space < remaining_free_space)
            {
                remaining_free_space = adjusted_free_space;
            }
        }

        // each pass starts from the base sizes: with nothing left to give (an item frozen at its max-width took the
        // rest) the others keep their base size, not their share from the pass before
        for(auto& item : items)
        {
            if(!item->frozen) item->main_size = item->base_size;
        }
        if(remaining_free_space != 0_px)
        {
            // Blink: each item's share in LayoutUnits (1/64 px, rounded) out of what the ones before it left, so
            // 1000px over three items is 333.328125, 333.34375, 333.328125
            double left      = remaining_free_space.value();
            int    left_grow = sum_flex_grow_factor;
            for(auto& item : items)
            {
                if(item->frozen) continue;
                double share = left_grow > 0 ? left * item->grow / left_grow : 0;
                share        = std::round(share * 64) / 64;
                left        -= share;
                left_grow   -= item->grow;
                item->main_size = item->base_size + pixel_t(static_cast<float>(share));
            }
        }

        if(fix_min_max_violations())
        {
            break;
        }
    }
}

void yurba::html::flex_line::distribute_free_space_shrink(pixel_t container_main_size)
{
    pixel_t initial_free_space = container_main_size;

    bool all_inflexible = true;

    for(auto& item : items)
    {
        if(item->shrink == 0 || item->base_size < item->main_size)
        {
            item->frozen        = true;
            item->clamp_state   = flex_clamp_state_inflexible;
            initial_free_space -= item->main_size;
        } else
        {
            initial_free_space -= item->base_size;
            all_inflexible      = false;
        }
    }

    if(all_inflexible)
    {
        return;
    }

    while(true)
    {
        int     sum_flex_shrink_factor        = 0;
        pixel_t sum_scaled_flex_shrink_factor = 0_px;
        pixel_t remaining_free_space          = container_main_size;

        for(auto& item : items)
        {
            if(item->frozen)
            {
                remaining_free_space -= item->main_size;
            } else
            {
                remaining_free_space          -= item->base_size;
                sum_flex_shrink_factor        += item->shrink;
                sum_scaled_flex_shrink_factor += item->scaled_flex_shrink_factor;
            }
        }

        if(sum_flex_shrink_factor < 1000)
        {
            pixel_t adjusted_free_space = initial_free_space * pixel_t(sum_flex_shrink_factor) / 1000_px;
            if(adjusted_free_space > remaining_free_space)
            {
                remaining_free_space = adjusted_free_space;
            }
        }

        for(auto& item : items)
        {
            if(!item->frozen) item->main_size = item->base_size;
        }
        // all scaled shrink factors are 0 when the base sizes are
        if(remaining_free_space != 0_px && sum_scaled_flex_shrink_factor != 0_px)
        {
            // in LayoutUnits, as the growing above
            double left        = remaining_free_space.value();
            double left_factor = sum_scaled_flex_shrink_factor.value();
            for(auto& item : items)
            {
                if(item->frozen) continue;
                double factor = item->scaled_flex_shrink_factor.value();
                double share  = left_factor != 0 ? left * factor / left_factor : 0;
                share         = std::round(share * 64) / 64;
                left         -= share;
                left_factor  -= factor;
                item->main_size = item->base_size + pixel_t(static_cast<float>(share));
            }
        }

        if(fix_min_max_violations())
        {
            break;
        }
    }
}

bool yurba::html::flex_line::fix_min_max_violations()
{
    // 4.d
    pixel_t total_violation = 0_px;

    for(auto& item : items)
    {
        if(!item->frozen)
        {
            // max first, so min wins
            pixel_t clamped = item->main_size;
            if(!item->max_size.is_default() && clamped > pixel_t(item->max_size))
            {
                clamped = item->max_size;
            }
            if(clamped < item->min_size)
            {
                clamped = item->min_size;
            }
            if(clamped > item->main_size)
            {
                total_violation   += clamped - item->main_size;
                item->main_size    = clamped;
                item->clamp_state  = flex_clamp_state_min_violation;
            } else if(clamped < item->main_size)
            {
                total_violation   += clamped - item->main_size;
                item->main_size    = clamped;
                item->clamp_state  = flex_clamp_state_max_violation;
            }
        }
    }

    // 4.e
    if(total_violation == 0_px)
    {
        return true;
    }

    bool all_frozen = true;

    flex_clamp_state state_to_freeze =
        total_violation > 0_px ? flex_clamp_state_min_violation : flex_clamp_state_max_violation;

    for(auto& item : items)
    {
        if(!item->frozen)
        {
            if(item->clamp_state == state_to_freeze)
            {
                item->frozen = true;
            } else
            {
                all_frozen        = false;
                item->clamp_state = flex_clamp_state_unclamped;
            }
        }
    }

    return all_frozen;
}

bool yurba::html::flex_line::distribute_main_auto_margins(pixel_t free_main_size)
{
    if(free_main_size > 0_px && (num_auto_margin_main_start || num_auto_margin_main_end))
    {
        // rounding leftovers go to the last auto margin
        int count = 0;
        for(auto& item : items)
        {
            if(!item->auto_margin_main_start.is_default()) count++;
            if(!item->auto_margin_main_end.is_default()) count++;
        }
        if(count > 0)
        {
            pixel_t             add   = free_main_size / count;
            pixel_t             given = 0_px;
            def_value<pixel_t>* last  = nullptr;
            for(auto& item : items)
            {
                if(!item->auto_margin_main_start.is_default())
                {
                    item->auto_margin_main_start  = add;
                    given                        += add;
                    last                          = &item->auto_margin_main_start;
                }
                if(!item->auto_margin_main_end.is_default())
                {
                    item->auto_margin_main_end  = add;
                    given                      += add;
                    last                        = &item->auto_margin_main_end;
                }
            }
            if(last && given.value() < free_main_size.value())
            {
                *last = pixel_t(*last) + (free_main_size - given);
            }
            main_size += free_main_size;
        }
        return true;
    }
    return false;
}

void yurba::html::flex_line::init(pixel_t container_main_size, bool fit_container, bool is_row_direction,
                               const yurba::html::containing_block_context& self_size,
                               yurba::html::formatting_context*             fmt_ctx)
{
    if(!fit_container)
    {
        distribute_free_space(container_main_size);
    }

    cross_size = 0;
    main_size  = 0;
    first_baseline.set(0_px, baseline::baseline_type_none);
    last_baseline.set(0_px, baseline::baseline_type_none);

    if(is_row_direction)
    {
        def_value<pixel_t> first_baseline_top    = 0_px;
        def_value<pixel_t> first_baseline_bottom = 0_px;
        def_value<pixel_t> last_baseline_top     = 0_px;
        def_value<pixel_t> last_baseline_bottom  = 0_px;
        pixel_t            non_baseline_height   = 0_px;

        def_value<pixel_t> max_cross_size(0_px);
        if(self_size.height.type != containing_block_context::cbc_value_type_auto)
        {
            max_cross_size = self_size.height;
        }
        if(self_size.max_height.type != containing_block_context::cbc_value_type_none)
        {
            if(max_cross_size.is_default())
            {
                max_cross_size = self_size.max_height;
            } else
            {
                max_cross_size = std::max(pixel_t(max_cross_size), pixel_t(self_size.max_height));
            }
        }

        for(auto& item : items)
        {
            // only measured if stretched later, so both layouts stay cached
            auto item_cb = self_size.item_width(item->main_size - item->el->render_offset_width(),
                                                containing_block_context::size_mode_exact_width);
            if(item->stretched_in_row()) item->el->measure(0_px, 0_px, item_cb, fmt_ctx, false);
            else item->el->render(0_px, 0_px, item_cb, fmt_ctx, false);

            if((item->align & 0xFF) == flex_align_items_baseline)
            {
                if(item->align & flex_align_items_last)
                {
                    last_baseline.type(reverse_cross ? baseline::baseline_type_top : baseline::baseline_type_bottom);

                    pixel_t top    = -item->el->get_last_baseline();
                    pixel_t bottom = top + item->el->height();

                    if(last_baseline_top.is_default())
                    {
                        last_baseline_top = top;
                    } else
                    {
                        last_baseline_top = std::min(pixel_t(last_baseline_top), top);
                    }

                    if(last_baseline_bottom.is_default())
                    {
                        last_baseline_bottom = bottom;
                    } else
                    {
                        last_baseline_bottom = std::max(pixel_t(last_baseline_bottom), bottom);
                    }
                } else
                {
                    first_baseline.type(reverse_cross ? baseline::baseline_type_bottom : baseline::baseline_type_top);
                    pixel_t top    = -item->el->get_first_baseline();
                    pixel_t bottom = top + item->el->height();

                    if(first_baseline_top.is_default())
                    {
                        first_baseline_top = top;
                    } else
                    {
                        first_baseline_top = std::min(pixel_t(first_baseline_top), top);
                    }

                    if(first_baseline_bottom.is_default())
                    {
                        first_baseline_bottom = bottom;
                    } else
                    {
                        first_baseline_bottom = std::max(pixel_t(first_baseline_bottom), bottom);
                    }
                }
            } else
            {
                non_baseline_height = std::max(non_baseline_height, item->el->height());
            }
            main_size += item->el->width();
        }

        cross_size = std::max(first_baseline_bottom.value() - first_baseline_top.value(),
                              last_baseline_bottom.value() - last_baseline_top.value());
        cross_size = std::max(cross_size, non_baseline_height);
        if(!multi_line && !max_cross_size.is_default() && cross_size > max_cross_size)
        {
            cross_size = max_cross_size;
        }

        first_baseline.calc(first_baseline_top, first_baseline_bottom);
        last_baseline.calc(last_baseline_top, last_baseline_bottom);
    } else
    {
        def_value<pixel_t> max_cross_size(0_px);
        if(self_size.width.type != containing_block_context::cbc_value_type_auto)
        {
            max_cross_size = self_size.render_width;
        }
        if(self_size.max_width.type != containing_block_context::cbc_value_type_none)
        {
            if(max_cross_size.is_default())
            {
                max_cross_size = self_size.max_width;
            } else
            {
                max_cross_size = std::max(pixel_t(max_cross_size), pixel_t(self_size.max_width));
            }
        }

        for(auto& item : items)
        {
            const css_length& item_width = item->el->css().get_width();
            // css-flexbox-1 §9.4: a single-line container's line is as wide as the container, and a stretched auto-width
            // item takes the line's width, so it's laid out at that width once. The fit-content estimate laid YouTube's
            // related videos out at 28 px and then again at the column's width on every pass.
            const bool stretched = stretch_cross && item->stretched_in_column() && item_width.is_predefined() &&
                                   !render_item::is_content_keyword(item_width);
            rendered_width rw = stretched ? rendered_width() : item->el->measure(0_px, 0_px, self_size, fmt_ctx, false);
            pixel_t        el_ret_width = rw.natural_width;
            // a percentage is unresolvable while the container is measured
            bool              specified  = !item_width.is_predefined() &&
                                     (!item_width.has_percentage() ||
                                      (self_size.size_mode & containing_block_context::size_mode_content) == 0);
            if(specified)
            {
                el_ret_width = item->el->width();
            }
            pixel_t css_width = el_ret_width - item->el->content_offset_width() + item->el->box_sizing_width();
            if(stretched)
            {
                css_width = pixel_t(self_size.render_width) - item->el->content_offset_width() + item->el->box_sizing_width();
            } else if(!specified)
            {
                // fit-content; an auto-width container's width is known unless it's measured
                if((self_size.size_mode & containing_block_context::size_mode_content) == 0)
                {
                    // the measure above gave wrapped-line sizes
                    pixel_t offset = item->el->content_offset_width() - item->el->box_sizing_width();
                    pixel_t avail  = pixel_t(self_size.render_width) - offset;
                    auto    mc     = item->el->measure(0_px, 0_px,
                                                       self_size.new_width(self_size.render_width,
                                                                           containing_block_context::size_mode_content),
                                                       fmt_ctx, false);
                    pixel_t min_content = std::min(rw.min_width, mc.min_width) - offset;
                    pixel_t max_content = mc.natural_width - offset;
                    if(item->el->fits_by_intrinsic() && render_item::intrinsic_used("flex"))
                    {
                        containing_block_context cb = self_size;
                        cb.intrinsic                = true;
                        auto s                      = item->el->intrinsic(cb, fmt_ctx);
                        item->el->calc_outlines(self_size.render_width);
                        max_content = s.box_max + item->el->box_sizing_width();
                    }
                    css_width = std::min(max_content, std::max(avail, min_content));
                }
            }
            css_width = clamp_column_item_width(item->el, css_width, self_size);
            auto item_cb = self_size.item_width_height(css_width,
                                                       item->main_size - item->el->content_offset_height() +
                                                           item->el->box_sizing_height(),
                                                       containing_block_context::size_mode_exact_width |
                                                           item->column_height_mode(self_size));
            if(item->stretched_in_column()) item->el->measure(0_px, 0_px, item_cb, fmt_ctx, false);
            else item->el->render(0_px, 0_px, item_cb, fmt_ctx, false);
            main_size  += item->el->height();
            cross_size  = std::max(cross_size, item->el->width());
        }
        if(!multi_line && !max_cross_size.is_default() && cross_size > max_cross_size)
        {
            cross_size = max_cross_size;
        }
    }
}

yurba::html::pixel_t yurba::html::flex_line::calculate_items_position(pixel_t                         container_main_size,
                                                                flex_justify_content            justify_content,
                                                                bool                            is_row_direction,
                                                                const containing_block_context& self_size,
                                                                formatting_context*             fmt_ctx)
{
    pixel_t free_main_size = container_main_size - main_size;
    distribute_main_auto_margins(free_main_size);
    free_main_size = container_main_size - main_size;

    if(safe_main && free_main_size < 0_px) justify_content = flex_justify_content_flex_start;

    switch(justify_content)
    {
    case flex_justify_content_left:
    case flex_justify_content_right:
        if(!is_row_direction)
        {
            justify_content = flex_justify_content_start;
        }
        break;
    case flex_justify_content_space_between:
        if(items.size() == 1 || free_main_size < 0_px)
        {
            justify_content = flex_justify_content_flex_start;
        }
        break;
    case flex_justify_content_space_around:
    case flex_justify_content_space_evenly:
        if(items.size() == 1 || free_main_size < 0_px)
        {
            justify_content = flex_justify_content_center;
        }
        break;
    default:
        break;
    }

    pixel_t main_pos        = 0_px;
    pixel_t add_before_item = 0_px;
    pixel_t add_after_item  = 0_px;
    pixel_t item_remainder  = 0_px;

    switch(justify_content)
    {
    case flex_justify_content_right:
        main_pos = free_main_size;
        break;
    case flex_justify_content_left:
    case flex_justify_content_start:
        main_pos = 0_px;
        break;
    case flex_justify_content_end:
        main_pos = free_main_size;
        break;
    case flex_justify_content_flex_end:
        if(!reverse_main)
        {
            main_pos = free_main_size;
        }
        break;
    case flex_justify_content_center:
        main_pos = free_main_size / 2_px;
        break;
    case flex_justify_content_space_between:
        add_after_item = free_main_size / static_cast<int>(items.size() - 1);
        item_remainder = free_main_size - (add_after_item * static_cast<int>(items.size() - 1));
        break;
    case flex_justify_content_space_around:
        add_after_item = add_before_item = free_main_size / static_cast<int>(items.size() * 2);
        item_remainder                   = free_main_size - (add_after_item * static_cast<int>(items.size() * 2));
        break;
    case flex_justify_content_space_evenly:
        add_before_item = free_main_size / static_cast<int>(items.size() + 1);
        item_remainder  = free_main_size - add_before_item * static_cast<int>(items.size() + 1);
        break;
    default:
        if(reverse_main)
        {
            main_pos = free_main_size;
        }
        break;
    }

    pixel_t height = 0_px;

    pixel_t distribute_step = 1_px;
    for(auto& item : items)
    {
        main_pos += add_before_item;
        if(add_before_item > 0_px && item_remainder > 0_px)
        {
            pixel_t step    = std::min(distribute_step, item_remainder);
            main_pos       += step;
            item_remainder -= step;
        }
        item->place(*this, main_pos, self_size, fmt_ctx);
        main_pos += item->get_el_main_size() + add_after_item + main_gap;
        if(add_after_item > 0_px && item_remainder > 0_px)
        {
            pixel_t step    = std::min(distribute_step, item_remainder);
            main_pos       += step;
            item_remainder -= step;
        }
        height = std::max(height, item->el->bottom());
    }
    return height;
}
