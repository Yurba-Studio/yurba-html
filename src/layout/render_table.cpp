#include "render_table.h"
#include "document.h"
#include "document_container.h"
#include "iterators.h"

yurba::html::render_item_table::render_item_table(std::shared_ptr<element> _src_el) :
    render_item(std::move(_src_el)),
    m_border_spacing_x(0),
    m_border_spacing_y(0)
{
}

// A cell's width at a given containing block, from the measuring cache. Laid out anew each time, tables in the cells of
// tables took twice as long per level: the cladogram of en.wikipedia.org/wiki/Cat held the first frame for 3 s.
static yurba::html::rendered_width measure_cell(const std::shared_ptr<yurba::html::render_item>&   cell,
                                              const yurba::html::containing_block_context& cb,
                                              yurba::html::formatting_context*             fmt_ctx)
{
    // a turned cell's cache entry is for its swapped axes
    if(cell->css().vertical_direction() != 0) return cell->render(0, 0, cb, fmt_ctx);
    return cell->measure(0, 0, cb, fmt_ctx);
}

yurba::html::rendered_width yurba::html::render_item_table::_render(pixel_t x, pixel_t y,
                                                              const containing_block_context& containing_block_size,
                                                              formatting_context* fmt_ctx, bool /*second_pass*/)
{
    if(!m_grid)
    {
        return {0_px, 0_px};
    }
    m_grid->refresh_css_widths();

    containing_block_context self_size = calculate_containing_block_context(containing_block_size);

    pixel_t table_width_spacing = 0_px;
    if(src_el()->css().get_border_collapse() == border_collapse_separate)
    {
        table_width_spacing = m_border_spacing_x * pixel_t(m_grid->cols_count() + 1);
    } else
    {
        table_width_spacing = 0_px;

        if(m_grid->cols_count())
        {
            table_width_spacing -= std::min(border_left(), m_grid->column(0).border_left);
            table_width_spacing -= std::min(border_right(), m_grid->column(m_grid->cols_count() - 1).border_right);
        }

        for(int col = 1; col < m_grid->cols_count(); col++)
        {
            table_width_spacing -= std::min(m_grid->column(col).border_left, m_grid->column(col - 1).border_right);
        }
    }

    // CSS 2.2 §17.5.2.2
    if(m_grid->cols_count() == 1 && self_size.width.type != containing_block_context::cbc_value_type_auto)
    {
        for(int row = 0; row < m_grid->rows_count(); row++)
        {
            table_cell* cell = m_grid->cell(0, row);
            if(cell && cell->el)
            {
                auto rw = measure_cell(
                    cell->el, self_size.new_width(self_size.render_width.value - table_width_spacing), fmt_ctx);
                cell->min_width = rw.min_width;
                cell->max_width = rw.natural_width;
            }
        }
    } else
    {
        for(int row = 0; row < m_grid->rows_count(); row++)
        {
            for(int col = 0; col < m_grid->cols_count(); col++)
            {
                table_cell* cell = m_grid->cell(col, row);
                if(cell && cell->el)
                {
                    if(!cell->own_width.is_predefined() && cell->own_width.units() != css_units_percentage && !(cell->own_width.calc() && cell->own_width.has_percentage()))
                    {
                        pixel_t css_w = cell->own_width.calc_percent(self_size.width);
                        if(cell->el->css().get_box_sizing() == box_sizing_content_box)
                        {
                            cell->el->calc_outlines(self_size.width);
                            css_w += cell->el->content_offset_width();
                        }
                        // matches Chrome: the width is a maximum, the minimum comes from the content
                        pixel_t min_w = measure_cell(cell->el, self_size.new_width(cell->el->content_offset_width()), fmt_ctx).natural_width;
                        cell->min_width = min_w;
                        cell->max_width = std::max(css_w, min_w);
                    } else
                    {
                        cell->min_width =
                            measure_cell(cell->el, self_size.new_width(cell->el->content_offset_width()), fmt_ctx)
                                .natural_width;
                        cell->max_width = cell->el->intrinsic(self_size, fmt_ctx).max_content;
                    }
                }
            }
        }
    }

    for(int col = 0; col < m_grid->cols_count(); col++)
    {
        m_grid->column(col).max_width = 0;
        m_grid->column(col).min_width = 0;
        for(int row = 0; row < m_grid->rows_count(); row++)
        {
            if(m_grid->cell(col, row)->colspan <= 1)
            {
                m_grid->column(col).max_width =
                    std::max(m_grid->column(col).max_width, m_grid->cell(col, row)->max_width);
                m_grid->column(col).min_width =
                    std::max(m_grid->column(col).min_width, m_grid->cell(col, row)->min_width);
            }
        }
        const css_length& cw = m_grid->column(col).css_width;
        if(!cw.is_predefined() && cw.units() != css_units_percentage)
        {
            pixel_t fixed = cw.calc_percent(self_size.width);
            for(int row = 0; row < m_grid->rows_count(); row++)
            {
                table_cell* c = m_grid->cell(col, row);
                if(c->el && c->colspan <= 1 && !c->own_width.is_predefined() && c->own_width.units() != css_units_percentage && !(c->own_width.calc() && c->own_width.has_percentage()))
                    fixed = std::max(fixed, c->max_width);
            }
            m_grid->column(col).max_width = std::max(m_grid->column(col).min_width, fixed);
        }
    }

    // border spacing between spanned columns is part of the cell
    m_grid->distribute_spanning_cells(src_el()->css().get_border_collapse() == border_collapse_separate ? m_border_spacing_x : 0_px);

    pixel_t table_width     = 0_px;
    pixel_t min_table_width = 0_px;
    pixel_t max_table_width = 0_px;

    bool fixed_layout = css().get_table_layout() == table_layout_fixed &&
                        self_size.width.type != containing_block_context::cbc_value_type_auto &&
                        (containing_block_size.size_mode & containing_block_context::size_mode_content) == 0;
    if(fixed_layout)
    {
        table_width = m_grid->calc_fixed_widths(self_size.render_width.value - table_width_spacing,
                                                src_el()->css().get_border_collapse() == border_collapse_separate ? m_border_spacing_x : 0_px,
                                                min_table_width, max_table_width);
    } else if(self_size.width.type == containing_block_context::cbc_value_type_absolute)
    {
        table_width = m_grid->calc_table_width(self_size.render_width.value - table_width_spacing, false,
                                               min_table_width, max_table_width);
    } else
    {
        table_width = m_grid->calc_table_width(self_size.render_width.value - table_width_spacing,
                                               self_size.width.type == containing_block_context::cbc_value_type_auto,
                                               min_table_width, max_table_width);
    }

    min_table_width += table_width_spacing;
    max_table_width += table_width_spacing;
    table_width     += table_width_spacing;
    m_grid->calc_horizontal_positions(bx().m_borders, src_el()->css().get_border_collapse(), m_border_spacing_x);
    if(css().get_direction() == direction_rtl) m_grid->mirror_columns();

    bool row_span_found = false;

    for(int row = 0; row < m_grid->rows_count(); row++)
    {
        m_grid->row(row).height = 0;
        for(int col = 0; col < m_grid->cols_count(); col++)
        {
            table_cell* cell = m_grid->cell(col, row);
            if(cell->el)
            {
                int span_col = std::max(col, col + cell->colspan - 1);
                if(span_col >= m_grid->cols_count())
                {
                    span_col = m_grid->cols_count() - 1;
                }
                // min/max: with rtl the columns run from the right
                pixel_t cell_left  = std::min(m_grid->column(col).left, m_grid->column(span_col).left);
                pixel_t cell_width = std::max(m_grid->column(span_col).right, m_grid->column(col).right) - cell_left;

                // Laid out again even where it would hit the cache: vertical-align moved its content the last time. What is
                // inside keeps its caches.
                cell->el->layout_again();
                cell->el->render(cell_left, 0_px, self_size.new_width(cell_width), fmt_ctx, true);
                cell->el->pos().width = cell_width - cell->el->content_offset_left() - cell->el->content_offset_right();

                // CSS 2.2 §17.5.3: a cell's height is a minimum for its row
                {
                    const css_length& ch = cell->el->css().get_height();
                    if(!ch.is_predefined() && !ch.has_percentage())
                    {
                        pixel_t h = cell->el->src_el()->get_document()->to_pixels(ch, cell->el->css().get_font_metrics(), 0_px);
                        if(cell->el->css().get_box_sizing() != box_sizing_border_box)
                        {
                            h += cell->el->get_paddings().height() + cell->el->get_borders().height();
                        }
                        h += cell->el->get_margins().height();
                        if(h > cell->el->height())
                        {
                            cell->el->pos().height = h - cell->el->content_offset_height();
                        }
                    }
                }
                if(cell->rowspan <= 1)
                {
                    m_grid->row(row).height = std::max(m_grid->row(row).height, cell->el->height());
                } else
                {
                    row_span_found = true;
                }
            }
        }
    }

    if(row_span_found)
    {
        for(int col = 0; col < m_grid->cols_count(); col++)
        {
            for(int row = 0; row < m_grid->rows_count(); row++)
            {
                table_cell* cell = m_grid->cell(col, row);
                if(cell->el)
                {
                    int span_row = std::max(row, row + cell->rowspan - 1);
                    if(span_row >= m_grid->rows_count())
                    {
                        span_row = m_grid->rows_count() - 1;
                    }
                    if(span_row != row)
                    {
                        pixel_t h = 0_px;
                        for(int i = row; i <= span_row; i++)
                        {
                            h += m_grid->row(i).height;
                        }
                        if(h < cell->el->height())
                        {
                            m_grid->row(span_row).height += cell->el->height() - h;
                        }
                    }
                }
            }
        }
    }

    pixel_t table_height_spacing = 0_px;
    if(src_el()->css().get_border_collapse() == border_collapse_separate)
    {
        table_height_spacing = m_border_spacing_y * pixel_t(m_grid->rows_count() + 1);
    } else
    {
        table_height_spacing = 0_px;

        if(m_grid->rows_count())
        {
            table_height_spacing -= std::min(border_top(), m_grid->row(0).border_top);
            table_height_spacing -= std::min(border_bottom(), m_grid->row(m_grid->rows_count() - 1).border_bottom);
        }

        for(int row = 1; row < m_grid->rows_count(); row++)
        {
            table_height_spacing -= std::min(m_grid->row(row).border_top, m_grid->row(row - 1).border_bottom);
        }
    }

    pixel_t block_height = 0_px;
    if(self_size.height.type != containing_block_context::cbc_value_type_auto && self_size.height.value > 0_px)
    {
        block_height = self_size.height.value - (bx().m_padding.height() + bx().m_borders.height());
    }

    pixel_t min_height = 0_px;
    if(!src_el()->css().get_min_height().is_predefined() &&
       src_el()->css().get_min_height().has_percentage())
    {
        min_height = src_el()->css().get_min_height().calc_percent(containing_block_size.height);
    } else
    {
        min_height = static_cast<pixel_t>(src_el()->css().get_min_height().val());
    }

    pixel_t minimum_table_height = std::max(block_height, min_height);

    m_grid->calc_rows_height(minimum_table_height - table_height_spacing, m_border_spacing_y);
    m_grid->calc_vertical_positions(bx().m_borders, src_el()->css().get_border_collapse(), m_border_spacing_y);

    pixel_t table_height = 0_px;

    for(int col = 0; col < m_grid->cols_count(); col++)
    {
        for(int row = 0; row < m_grid->rows_count(); row++)
        {
            table_cell* cell = m_grid->cell(col, row);
            if(cell->el)
            {
                int span_row = std::max(row, row + cell->rowspan - 1);
                if(span_row >= m_grid->rows_count())
                {
                    span_row = m_grid->rows_count() - 1;
                }
                cell->el->pos().y      = m_grid->row(row).top + cell->el->content_offset_top();
                cell->el->pos().height = m_grid->row(span_row).bottom - m_grid->row(row).top -
                                         cell->el->content_offset_top() - cell->el->content_offset_bottom();
                table_height           = std::max(table_height, m_grid->row(span_row).bottom);
                if(cell->el->fx().m_vertical)
                {
                    // vertical cell: text-align places the lines along the row height
                    pixel_t extra = cell->el->pos().height - cell->el->fx().m_vlog_width;
                    int     ta    = cell->el->src_el()->css().get_text_align();
                    float   k     = ta == text_align_center ? 0.5f : ta == text_align_right ? 1.0f : 0.0f;
                    if(extra > 0_px && k > 0)
                    {
                        for(auto& child : cell->el->children()) child->pos().x += extra * pixel_t(k);
                    }
                    cell->el->fxw().m_vlog_width = cell->el->pos().height;
                } else
                {
                    cell->el->apply_vertical_align();
                }
            }
        }
    }

    if(src_el()->css().get_border_collapse() == border_collapse_collapse)
    {
        if(m_grid->rows_count())
        {
            table_height -= std::min(border_bottom(), m_grid->row(m_grid->rows_count() - 1).border_bottom);
        }
    } else
    {
        table_height += m_border_spacing_y;
    }

    // the table border doesn't surround the caption
    pixel_t top_captions = -border_top();

    for(auto& caption : m_grid->captions())
    {
        if(caption->css().get_caption_side() == caption_side_top)
        {
            caption->render(-border_left(), top_captions,
                            self_size.new_width(table_width + border_left() + border_right()), fmt_ctx);
            top_captions += caption->height();
        }
    }

    if(top_captions != 0_px)
    {
        top_captions += border_top();

        m_grid->top_captions_height(top_captions);

        for(int row = 0; row < m_grid->rows_count(); row++)
        {
            m_grid->row(row).el_row->pos().y += top_captions;
            for(int col = 0; col < m_grid->cols_count(); col++)
            {
                table_cell* cell = m_grid->cell(col, row);
                if(cell->el)
                {
                    cell->el->pos().y += top_captions;
                }
            }
        }
    }

    pixel_t bottom_captions = 0_px;

    for(auto& caption : m_grid->captions())
    {
        if(caption->css().get_caption_side() == caption_side_bottom)
        {
            caption->render(-border_left(), table_height + top_captions + bottom_captions,
                            self_size.new_width(table_width + border_left() + border_right()), fmt_ctx);
            bottom_captions += caption->height();
        }
    }

    m_pos.move_to(x + content_offset_left(), y + content_offset_top());
    m_pos.width  = table_width;
    m_pos.height = table_height + top_captions + bottom_captions;

    if(self_size.width.type != containing_block_context::cbc_value_type_absolute)
    {
        rendered_width ret;
        ret.natural_width = ret.min_width = std::min(table_width, max_table_width) + content_offset_width();
        return ret;
    }
    return {table_width + content_offset_width(), table_width + content_offset_width()};
}

std::shared_ptr<yurba::html::render_item> yurba::html::render_item_table::init()
{
    if(m_reused)
    {
        m_reused = false;
        return shared_from_this();
    }
    m_grid = std::make_unique<table_grid>();

    go_inside_table      table_selector;
    table_rows_selector  row_selector;
    table_cells_selector cell_selector;

    elements_iterator row_iter(false, &table_selector, &row_selector);

    row_iter.process(shared_from_this(), [&](std::shared_ptr<render_item>& el, iterator_item_type /*item_type*/) {
        m_grid->begin_row(el);

        elements_iterator cell_iter(true, &table_selector, &cell_selector);
        cell_iter.process(el, [&](std::shared_ptr<render_item>& el, iterator_item_type item_type) {
            if(item_type != iterator_item_type_end_parent)
            {
                el = el->init();
                m_grid->add_cell(el);
            }
        });
    });

    for(auto& el : m_children)
    {
        if(el->src_el()->css().get_display() == display_table_caption)
        {
            el = el->init();
            m_grid->captions().push_back(el);
        }
    }

    // a <colgroup> without <col> children stands for span columns
    m_grid->col_widths().clear();
    for(const auto& el : m_children)
    {
        auto d = el->src_el()->css().get_display();
        if(d != display_table_column && d != display_table_column_group) continue;
        auto span_of = [](const element::ptr& e) {
            const char* s = e->get_attr("span");
            int         n = s ? atoi(s) : 1;
            return std::max(1, std::min(n, 1000));
        };
        const css_length& group_width = el->src_el()->css().get_width();
        bool              has_cols    = false;
        if(d == display_table_column_group)
        {
            for(const auto& c : el->src_el()->children())
            {
                if(c->css().get_display() != display_table_column) continue;
                has_cols = true;
                const css_length& w = c->css().get_width();
                for(int i = span_of(c); i > 0; i--) m_grid->col_widths().push_back(w.is_predefined() ? group_width : w);
            }
        }
        if(!has_cols)
        {
            for(int i = span_of(el->src_el()); i > 0; i--) m_grid->col_widths().push_back(group_width);
        }
    }

    m_grid->finish();

    if(src_el()->css().get_border_collapse() == border_collapse_separate)
    {
        auto          fm   = css().get_font_metrics();
        document::ptr doc  = src_el()->get_document();
        m_border_spacing_x = doc->to_pixels(src_el()->css().get_border_spacing_x(), fm, 0_px);
        m_border_spacing_y = doc->to_pixels(src_el()->css().get_border_spacing_y(), fm, 0_px);
    } else
    {
        m_border_spacing_x = 0_px;
        m_border_spacing_y = 0_px;
    }

    src_el()->add_render(shared_from_this());

    return shared_from_this();
}

void yurba::html::render_item_table::draw_children(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                                                draw_flag flag, int zindex)
{
    if(!m_grid)
    {
        return;
    }

    position pos  = m_pos;
    pos.x        += x;
    pos.y        += y;
    for(auto& caption : m_grid->captions())
    {
        if(!caption->is_visible())
        {
            continue;
        }
        if(flag == draw_block)
        {
            caption->src_el()->draw(hdc, pos.x, pos.y, clip, caption);
        }
        caption->draw_children(hdc, pos.x, pos.y, clip, flag, zindex);
    }
    for(int row = 0; row < m_grid->rows_count(); row++)
    {
        const bool row_visible = m_grid->row(row).el_row->is_visible();
        if(row_visible && flag == draw_block)
        {
            m_grid->row(row).el_row->src_el()->draw_background(hdc, pos.x, pos.y, clip, m_grid->row(row).el_row);
        }
        for(int col = 0; col < m_grid->cols_count(); col++)
        {
            table_cell* cell = m_grid->cell(col, row);
            if(cell->el && row_visible && cell->el->is_visible())
            {
                if(flag == draw_block)
                {
                    cell->el->src_el()->draw(hdc, pos.x, pos.y, clip, cell->el);
                }
                if(cell->el->fx().m_vertical)
                {
                    auto*            container = src_el()->get_document()->container();
                    transform_matrix t         = cell->el->vertical_matrix(pos.x, pos.y);
                    container->push_layer(hdc, 1.0f, &t, false);
                    cell->el->draw_children(hdc, pos.x, pos.y, nullptr, flag, zindex);
                    container->pop_layer(hdc);
                } else
                {
                    cell->el->draw_children(hdc, pos.x, pos.y, clip, flag, zindex);
                }
            }
        }
    }
}

yurba::html::pixel_t yurba::html::render_item_table::get_draw_vertical_offset()
{
    if(m_grid)
    {
        return m_grid->top_captions_height();
    }
    return 0_px;
}

bool yurba::html::render_item_table_row::for_inline_boxes(
    const std::function<bool(const position& box, bool first, bool last)>& process) const
{
    std::optional<position> prev_pos;
    bool                    first = true;
    for(const auto& el : m_children)
    {
        if(el->src_el()->css().get_display() == display_table_cell)
        {
            if(prev_pos.has_value())
            {
                if(!process(prev_pos.value(), first, false))
                {
                    return true;
                }
                if(first)
                {
                    first = false;
                }
            }
            position pos;
            pos.x = el->left() + el->margin_left();
            pos.y = el->top() - bx().m_padding.top - bx().m_borders.top;

            pos.width  = el->right() - pos.x - el->margin_right() - el->margin_left();
            pos.height = el->height() + bx().m_padding.top + bx().m_padding.bottom + bx().m_borders.top + bx().m_borders.bottom;

            prev_pos = pos;
        }
    }
    if(prev_pos.has_value())
    {
        process(prev_pos.value(), first, true);
    }
    return true;
}

bool yurba::html::render_item_table_row::is_point_inside(pixel_t x, pixel_t y) const
{
    position pos;
    for(const auto& el : m_children)
    {
        if(el->src_el()->css().get_display() == display_table_cell)
        {
            pos.x = el->left() + el->margin_left();
            pos.y = el->top() - bx().m_padding.top - bx().m_borders.top;

            pos.width  = el->right() - pos.x - el->margin_right() - el->margin_left();
            pos.height = el->height() + bx().m_padding.top + bx().m_padding.bottom + bx().m_borders.top + bx().m_borders.bottom;

            if(pos.is_point_inside(x, y))
            {
                return true;
            }
        }
    }
    return false;
}

bool yurba::html::render_item_table::row_box(const element* row, position& out) const
{
    if(!m_grid || !m_grid->cols_count()) return false;
    for(int r = 0; r < m_grid->rows_count(); r++)
    {
        const auto& tr = m_grid->row(r);
        if(!tr.el_row || tr.el_row->src_el().get() != row) continue;
        const auto& first = m_grid->column(0);
        const auto& last  = m_grid->column(m_grid->cols_count() - 1);
        out.x             = std::min(first.left, last.left);
        out.width         = std::max(last.right, first.right) - out.x;
        out.y             = tr.top + m_grid->top_captions_height();
        out.height        = tr.bottom - tr.top;
        return true;
    }
    return false;
}

// the baseline of the first row: the lowest first baseline of its cells aligned to the baseline, else the bottom of
// the lowest cell's content box
yurba::html::pixel_t yurba::html::render_item_table::get_first_baseline()
{
    if(!m_grid || m_grid->rows_count() == 0) return render_item::get_first_baseline();
    bool    found = false;
    pixel_t best  = 0_px, lowest = 0_px;
    for(int col = 0; col < m_grid->cols_count(); col++)
    {
        table_cell* cell = m_grid->cell(col, 0);
        if(!cell || !cell->el) continue;
        lowest = std::max(lowest, cell->el->pos().y + cell->el->pos().height);
        if(is_one_of(cell->el->css().get_vertical_align(), va_top, va_middle, va_bottom)) continue;
        const pixel_t bl = cell->el->top() + cell->el->get_first_baseline();
        best             = found ? std::max(best, bl) : bl;
        found            = true;
    }
    return (found ? best : lowest) + content_offset_top();
}
