#include "render_table.h"
#include "document.h"
#include "document_container.h"
#include "html_tag.h"
#include "iterators.h"

yurba::html::render_item_table::render_item_table(std::shared_ptr<element> _src_el)
	: render_item(std::move(_src_el)), m_border_spacing_x(0), m_border_spacing_y(0)
{
}

// A cell's width at a given containing block, from the measuring cache. Laid out anew each time, tables in the cells of
// tables took twice as long per level: the cladogram of en.wikipedia.org/wiki/Cat held the first frame for 3 s.
static yurba::html::rendered_width measure_cell(const std::shared_ptr<yurba::html::render_item>& cell,
                                                const yurba::html::containing_block_context& cb, yurba::html::formatting_context* fmt_ctx)
{
	// a turned cell's cache entry is for its swapped axes
	if(cell->css().vertical_direction() != 0) return cell->render(0, 0, cb, fmt_ctx);
	return cell->measure(0, 0, cb, fmt_ctx);
}

yurba::html::pixel_t yurba::html::render_item_table::width_spacing() const
{
	pixel_t table_width_spacing = 0_px;

	if(src_el()->css().get_border_collapse() == border_collapse_separate)
	{
		table_width_spacing = m_border_spacing_x * pixel_t(m_grid->cols_count() + 1);
	}
	else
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

	return table_width_spacing;
}

yurba::html::pixel_t yurba::html::render_item_table::height_spacing() const
{
	pixel_t table_height_spacing = 0_px;

	if(src_el()->css().get_border_collapse() == border_collapse_separate)
	{
		table_height_spacing = m_border_spacing_y * pixel_t(m_grid->rows_count() + 1);
	}
	else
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

	return table_height_spacing;
}

static void measure_cells(yurba::html::table_grid& grid, const yurba::html::containing_block_context& self_size,
                          yurba::html::pixel_t table_width_spacing, yurba::html::formatting_context* fmt_ctx)
{
	using namespace yurba::html;

	// CSS 2.2 §17.5.2.2
	if(grid.cols_count() == 1 && self_size.width.type != containing_block_context::cbc_value_type_auto)
	{
		for(int row = 0; row < grid.rows_count(); row++)
		{
			table_cell* cell = grid.cell(0, row);
			if(cell && cell->el)
			{
				auto rw = measure_cell(cell->el, self_size.new_width(self_size.render_width.value - table_width_spacing), fmt_ctx);
				cell->min_width = rw.min_width;
				cell->max_width = rw.natural_width;
			}
		}
	}
	else
	{
		for(int row = 0; row < grid.rows_count(); row++)
		{
			for(int col = 0; col < grid.cols_count(); col++)
			{
				table_cell* cell = grid.cell(col, row);
				if(cell && cell->el)
				{
					if(!cell->own_width.is_predefined() && cell->own_width.units() != css_units_percentage &&
					   !(cell->own_width.calc() && cell->own_width.has_percentage()))
					{
						pixel_t css_w = cell->own_width.calc_percent(self_size.width);
						if(cell->el->css().get_box_sizing() == box_sizing_content_box)
						{
							cell->el->calc_outlines(self_size.width);
							css_w += cell->el->content_offset_width();
						}

						// matches Chrome: the width is a maximum, the minimum comes from the content
						pixel_t min_w =
							measure_cell(cell->el, self_size.new_width(cell->el->content_offset_width()), fmt_ctx).natural_width;

						cell->min_width = min_w;
						cell->max_width = std::max(css_w, min_w);
					}
					else
					{
						cell->min_width =
							measure_cell(cell->el, self_size.new_width(cell->el->content_offset_width()), fmt_ctx).natural_width;
						cell->max_width = cell->el->intrinsic(self_size, fmt_ctx).max_content;
					}
				}
			}
		}
	}
}

static void set_column_widths(yurba::html::table_grid& grid, const yurba::html::containing_block_context& self_size)
{
	using namespace yurba::html;

	for(int col = 0; col < grid.cols_count(); col++)
	{
		grid.column(col).max_width = 0;
		grid.column(col).min_width = 0;

		for(int row = 0; row < grid.rows_count(); row++)
		{
			if(grid.cell(col, row)->colspan <= 1)
			{
				grid.column(col).max_width = std::max(grid.column(col).max_width, grid.cell(col, row)->max_width);
				grid.column(col).min_width = std::max(grid.column(col).min_width, grid.cell(col, row)->min_width);
			}
		}

		const css_length& cw = grid.column(col).css_width;
		if(!cw.is_predefined() && cw.units() != css_units_percentage)
		{
			pixel_t fixed = cw.calc_percent(self_size.width);
			for(int row = 0; row < grid.rows_count(); row++)
			{
				table_cell* c = grid.cell(col, row);
				if(c->el && c->colspan <= 1 && !c->own_width.is_predefined() && c->own_width.units() != css_units_percentage &&
				   !(c->own_width.calc() && c->own_width.has_percentage()))
					fixed = std::max(fixed, c->max_width);
			}

			grid.column(col).max_width = std::max(grid.column(col).min_width, fixed);
		}
	}
}

// true if some cell spans rows
static bool render_cells(yurba::html::table_grid& grid, const yurba::html::containing_block_context& self_size,
                         yurba::html::formatting_context* fmt_ctx)
{
	using namespace yurba::html;

	bool row_span_found = false;

	for(int row = 0; row < grid.rows_count(); row++)
	{
		grid.row(row).height = 0;
		for(int col = 0; col < grid.cols_count(); col++)
		{
			table_cell* cell = grid.cell(col, row);
			if(cell->el)
			{
				int span_col = std::max(col, col + cell->colspan - 1);
				if(span_col >= grid.cols_count())
				{
					span_col = grid.cols_count() - 1;
				}

				// min/max: with rtl the columns run from the right
				pixel_t cell_left = std::min(grid.column(col).left, grid.column(span_col).left);
				pixel_t cell_width = std::max(grid.column(span_col).right, grid.column(col).right) - cell_left;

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
					grid.row(row).height = std::max(grid.row(row).height, cell->el->height());
				}
				else
				{
					row_span_found = true;
				}
			}
		}
	}

	return row_span_found;
}

static void add_row_span_heights(yurba::html::table_grid& grid)
{
	using namespace yurba::html;

	for(int col = 0; col < grid.cols_count(); col++)
	{
		for(int row = 0; row < grid.rows_count(); row++)
		{
			table_cell* cell = grid.cell(col, row);
			if(cell->el)
			{
				int span_row = std::max(row, row + cell->rowspan - 1);
				if(span_row >= grid.rows_count())
				{
					span_row = grid.rows_count() - 1;
				}

				if(span_row != row)
				{
					pixel_t h = 0_px;
					for(int i = row; i <= span_row; i++)
					{
						h += grid.row(i).height;
					}

					if(h < cell->el->height())
					{
						grid.row(span_row).height += cell->el->height() - h;
					}
				}
			}
		}
	}
}

// gives the table's height
static yurba::html::pixel_t place_cells(yurba::html::table_grid& grid)
{
	using namespace yurba::html;

	// rows without cells count too
	pixel_t table_height = grid.rows_count() ? grid.row(grid.rows_count() - 1).bottom : 0_px;

	for(int col = 0; col < grid.cols_count(); col++)
	{
		for(int row = 0; row < grid.rows_count(); row++)
		{
			table_cell* cell = grid.cell(col, row);
			if(cell->el)
			{
				int span_row = std::max(row, row + cell->rowspan - 1);
				if(span_row >= grid.rows_count())
				{
					span_row = grid.rows_count() - 1;
				}

				cell->el->pos().y = grid.row(row).top + cell->el->content_offset_top();
				cell->el->pos().height =
					grid.row(span_row).bottom - grid.row(row).top - cell->el->content_offset_top() - cell->el->content_offset_bottom();

				table_height = std::max(table_height, grid.row(span_row).bottom);

				if(cell->el->fx().m_vertical)
				{
					// vertical cell: text-align places the lines along the row height
					pixel_t extra = cell->el->pos().height - cell->el->fx().m_vlog_width;
					int ta = cell->el->src_el()->css().get_text_align();
					float k = ta == text_align_center ? 0.5f : ta == text_align_right ? 1.0f : 0.0f;

					if(extra > 0_px && k > 0)
					{
						for(auto& child : cell->el->children())
							child->pos().x += extra * pixel_t(k);
					}

					cell->el->fxw().m_vlog_width = cell->el->pos().height;
				}
				else
				{
					cell->el->apply_vertical_align();
				}
			}
		}
	}

	return table_height;
}

yurba::html::pixel_t yurba::html::render_item_table::place_top_captions(const containing_block_context& self_size, pixel_t table_width,
                                                                        formatting_context* fmt_ctx)
{
	// the table border doesn't surround the caption
	pixel_t top_captions = -border_top();

	for(auto& caption : m_grid->captions())
	{
		if(caption->css().get_caption_side() == caption_side_top)
		{
			caption->render(-border_left(), top_captions, self_size.new_width(table_width + border_left() + border_right()), fmt_ctx);
			top_captions += caption->height();
		}
	}

	top_captions += border_top();
	m_grid->top_captions_height(top_captions);

	if(top_captions != 0_px)
	{
		for(int row = 0; row < m_grid->rows_count(); row++)
		{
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

	return top_captions;
}

void yurba::html::render_item_table::place_parts(const containing_block_context& self_size)
{
	const int rows = m_grid->rows_count();
	const int cols = m_grid->cols_count();
	const pixel_t captions = m_grid->top_captions_height();

	// where the columns begin and end; with rtl they run from the right
	pixel_t left = 0_px;
	pixel_t right = m_pos.width;
	if(cols)
	{
		left = std::min(m_grid->column(0).left, m_grid->column(cols - 1).left);
		right = std::max(m_grid->column(0).right, m_grid->column(cols - 1).right);
	}

	std::vector<std::shared_ptr<render_item>> groups;
	std::vector<std::shared_ptr<render_item>> placed;
	for(int r = 0; r < rows; r++)
	{
		const auto& row = m_grid->row(r);
		const position box(left, row.top + captions, right - left, row.bottom - row.top);
		row.el_row->pos() = box;

		for(auto group = row.el_row->parent(); group && group.get() != this; group = group->parent())
		{
			if(std::find(groups.rbegin(), groups.rend(), group) == groups.rend())
			{
				groups.push_back(group);
				group->pos() = box;
			}
			else
			{
				group->pos().height = std::max(group->pos().bottom(), box.bottom()) - group->pos().y;
			}
		}

		for(int col = 0; col < cols; col++)
		{
			const auto& cell = m_grid->cell(col, r)->el;
			if(!cell) continue;

			cell->pos().x -= box.x;
			cell->pos().y -= box.y;
			placed.push_back(cell);
		}
	}

	auto from_parent = [this](const std::shared_ptr<render_item>& el)
	{
		const auto around = el->parent();
		if(!around || around.get() == this) return;

		el->pos().x -= around->pos().x;
		el->pos().y -= around->pos().y;
	};

	for(int r = 0; r < rows; r++)
	{
		from_parent(m_grid->row(r).el_row);
		placed.push_back(m_grid->row(r).el_row);
	}

	for(const auto& group : groups)
	{
		from_parent(group);
		placed.push_back(group);
	}

	for(const auto& el : placed)
		el->apply_relative_shift(self_size);

	const pixel_t top = rows ? m_grid->row(0).top + captions : 0_px;
	const pixel_t bottom = rows ? m_grid->row(rows - 1).bottom + captions : 0_px;
	for(const auto& column : m_columns)
	{
		if(column.first >= cols)
		{
			column.box->pos() = position();
			continue;
		}

		const auto& first = m_grid->column(column.first);
		const auto& last = m_grid->column(std::min(column.last, cols - 1));
		const pixel_t column_left = std::min(first.left, last.left);
		column.box->pos() = position(column_left, top, std::max(first.right, last.right) - column_left, bottom - top);
	}

	// a group of columns comes before what is in it
	for(auto it = m_columns.rbegin(); it != m_columns.rend(); ++it)
		from_parent(it->box);
}

yurba::html::rendered_width yurba::html::render_item_table::_render(pixel_t x, pixel_t y,
                                                                    const containing_block_context& containing_block_size,
                                                                    formatting_context* fmt_ctx, bool /*second_pass*/)
{
	if(!m_grid)
	{
		return {0_px, 0_px};
	}

	// rows are aligned by the baselines inside their cells
	const size_only_scope whole(false);

	m_grid->refresh_css_widths();

	containing_block_context self_size = calculate_containing_block_context(containing_block_size);

	const pixel_t table_width_spacing = width_spacing();

	measure_cells(*m_grid, self_size, table_width_spacing, fmt_ctx);
	set_column_widths(*m_grid, self_size);

	// border spacing between spanned columns is part of the cell
	m_grid->distribute_spanning_cells(src_el()->css().get_border_collapse() == border_collapse_separate ? m_border_spacing_x : 0_px);

	pixel_t table_width = 0_px;
	pixel_t min_table_width = 0_px;
	pixel_t max_table_width = 0_px;

	bool fixed_layout = css().get_table_layout() == table_layout_fixed &&
	                    self_size.width.type != containing_block_context::cbc_value_type_auto &&
	                    (containing_block_size.size_mode & containing_block_context::size_mode_content) == 0;

	if(fixed_layout)
	{
		table_width =
			m_grid->calc_fixed_widths(self_size.render_width.value - table_width_spacing,
		                              src_el()->css().get_border_collapse() == border_collapse_separate ? m_border_spacing_x : 0_px,
		                              min_table_width, max_table_width);
	}
	else if(self_size.width.type == containing_block_context::cbc_value_type_absolute)
	{
		table_width = m_grid->calc_table_width(self_size.render_width.value - table_width_spacing, false, min_table_width, max_table_width);
	}
	else
	{
		table_width = m_grid->calc_table_width(self_size.render_width.value - table_width_spacing,
		                                       self_size.width.type == containing_block_context::cbc_value_type_auto, min_table_width,
		                                       max_table_width);
	}

	min_table_width += table_width_spacing;
	max_table_width += table_width_spacing;
	table_width += table_width_spacing;

	// without cells it is as wide as its style or its captions say
	if(!m_grid->cols_count())
	{
		if(self_size.width.type == containing_block_context::cbc_value_type_absolute) table_width = self_size.render_width.value;
		for(const auto& caption : m_grid->captions())
			table_width = std::max(table_width, caption->intrinsic(self_size, fmt_ctx).min_content - border_left() - border_right());

		min_table_width = max_table_width = table_width;
	}

	m_grid->calc_horizontal_positions(bx().m_borders, src_el()->css().get_border_collapse(), m_border_spacing_x);
	if(css().get_direction() == direction_rtl) m_grid->mirror_columns();

	if(render_cells(*m_grid, self_size, fmt_ctx)) add_row_span_heights(*m_grid);

	const pixel_t table_height_spacing = height_spacing();

	pixel_t block_height = 0_px;
	if(self_size.height.type != containing_block_context::cbc_value_type_auto && self_size.height.value > 0_px)
	{
		block_height = self_size.height.value - (bx().m_padding.height() + bx().m_borders.height());
	}

	pixel_t min_height = 0_px;
	if(!src_el()->css().get_min_height().is_predefined() && src_el()->css().get_min_height().has_percentage())
	{
		min_height = src_el()->css().get_min_height().calc_percent(containing_block_size.height);
	}
	else
	{
		min_height = static_cast<pixel_t>(src_el()->css().get_min_height().val());
	}

	pixel_t minimum_table_height = std::max(block_height, min_height);

	m_grid->calc_rows_height(minimum_table_height - table_height_spacing, m_border_spacing_y);
	m_grid->calc_vertical_positions(bx().m_borders, src_el()->css().get_border_collapse(), m_border_spacing_y);

	pixel_t table_height = place_cells(*m_grid);
	if(!m_grid->cols_count()) table_height = std::max(minimum_table_height, table_height);

	if(src_el()->css().get_border_collapse() == border_collapse_collapse)
	{
		if(m_grid->rows_count())
		{
			table_height -= std::min(border_bottom(), m_grid->row(m_grid->rows_count() - 1).border_bottom);
		}
	}
	else
	{
		table_height += m_border_spacing_y;
	}

	const pixel_t top_captions = place_top_captions(self_size, table_width, fmt_ctx);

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
	m_pos.width = table_width;
	m_pos.height = table_height + top_captions + bottom_captions;

	place_parts(self_size);

	if(self_size.width.type != containing_block_context::cbc_value_type_absolute)
	{
		rendered_width ret;
		ret.natural_width = ret.min_width = std::min(table_width, max_table_width) + content_offset_width();
		return ret;
	}

	return {table_width + content_offset_width(), table_width + content_offset_width()};
}

void yurba::html::render_item_table::before_rebuild()
{
	if(m_grid) m_grid->restore_css_widths();
}

std::shared_ptr<yurba::html::render_item> yurba::html::render_item_table::init()
{
	if(m_reused)
	{
		m_reused = false;
		return shared_from_this();
	}

	m_grid = std::make_unique<table_grid>();

	go_inside_table table_selector;
	table_rows_selector row_selector;
	table_cells_selector cell_selector;

	elements_iterator row_iter(false, &table_selector, &row_selector);

	auto add_group = [&](const std::shared_ptr<render_item>& group, bool in_body)
	{
		m_grid->begin_group();
		row_iter.process(group,
		                 [&](std::shared_ptr<render_item>& el, iterator_item_type /*item_type*/)
		                 {
							 m_grid->begin_row(el, in_body);

							 elements_iterator cell_iter(true, &table_selector, &cell_selector);
							 cell_iter.process(el,
			                                   [&](std::shared_ptr<render_item>& el, iterator_item_type item_type)
			                                   {
												   if(item_type != iterator_item_type_end_parent)
												   {
													   el = el->init();
													   m_grid->add_cell(el);
												   }
											   });
						 });
	};

	// the first head goes first and the first foot last, the others stay in their places
	std::shared_ptr<render_item> head;
	std::shared_ptr<render_item> foot;
	for(const auto& el : m_children)
	{
		const style_display d = el->src_el()->css().get_display();
		if(d == display_table_header_group && !head) head = el;
		if(d == display_table_footer_group && !foot) foot = el;
	}

	if(head) add_group(head, false);

	for(const auto& el : m_children)
	{
		if(el != head && el != foot && table_selector.select(el)) add_group(el, true);
	}

	if(foot) add_group(foot, false);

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
	m_columns.clear();
	for(const auto& el : m_children)
	{
		auto d = el->src_el()->css().get_display();
		if(d != display_table_column && d != display_table_column_group) continue;

		auto span_of = [](const element::ptr& e)
		{
			const char* s = e->get_attr("span");
			int n = s ? atoi(s) : 1;

			return std::max(1, std::min(n, 1000));
		};

		const int first = static_cast<int>(m_grid->col_widths().size());
		const size_t group = m_columns.size();
		m_columns.push_back({el, first, first});

		const css_length& group_width = el->src_el()->css().get_width();
		bool has_cols = false;

		if(d == display_table_column_group)
		{
			for(const auto& c : el->children())
			{
				if(c->css().get_display() != display_table_column) continue;

				has_cols = true;

				const css_length& w = c->css().get_width();
				const int at = static_cast<int>(m_grid->col_widths().size());
				const int span = span_of(c->src_el());
				m_columns.push_back({c, at, at + span - 1});

				for(int i = span; i > 0; i--)
					m_grid->col_widths().push_back(w.is_predefined() ? group_width : w);
			}
		}

		if(!has_cols)
		{
			for(int i = span_of(el->src_el()); i > 0; i--)
				m_grid->col_widths().push_back(group_width);
		}

		m_columns[group].last = static_cast<int>(m_grid->col_widths().size()) - 1;
	}

	m_grid->finish();

	if(src_el()->css().get_border_collapse() == border_collapse_separate)
	{
		auto fm = css().get_font_metrics();
		document::ptr doc = src_el()->get_document();
		m_border_spacing_x = doc->to_pixels(src_el()->css().get_border_spacing_x(), fm, 0_px);
		m_border_spacing_y = doc->to_pixels(src_el()->css().get_border_spacing_y(), fm, 0_px);
	}

	// there is no spacing in a table without cells
	if(src_el()->css().get_border_collapse() != border_collapse_separate || !m_grid->cols_count())
	{
		m_border_spacing_x = 0_px;
		m_border_spacing_y = 0_px;
	}

	src_el()->add_render(shared_from_this());

	return shared_from_this();
}

void yurba::html::render_item_table::draw_children(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, draw_flag flag, int zindex)
{
	if(!m_grid)
	{
		return;
	}

	render_item::draw_children(hdc, x, y, clip, flag, zindex);

	if(flag == draw_block && css().get_border_collapse() == border_collapse_collapse && is_visible()) draw_left_borders(hdc, x, y, clip);
}

void yurba::html::render_item_table::draw_left_borders(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip)
{
	for(int row = 0; row < m_grid->rows_count(); row++)
	{
		if(m_grid->row(row).el_row->css().get_visibility() == visibility_collapse) continue;

		for(int col = 0; col < m_grid->cols_count(); col++)
		{
			const table_cell* cell = m_grid->cell(col, row);
			if(!cell->el || !borders_left_to_table(*cell->el)) continue;

			const auto& first = m_grid->column(col);
			const auto& last = m_grid->column(std::min(col + std::max(cell->colspan, 1), m_grid->cols_count()) - 1);
			const auto& last_row = m_grid->row(std::min(row + std::max(cell->rowspan, 1), m_grid->rows_count()) - 1);

			position box;
			box.x = std::min(first.left, last.left);
			box.y = m_grid->row(row).top;
			box.width = std::max(first.right, last.right) - box.x;
			box.height = last_row.bottom - box.y;
			box.x += x + m_pos.x;
			box.y += y + m_pos.y + m_grid->top_captions_height();

			const auto tag = cell->el->src_el()->as_html_tag();
			if(tag && box.does_intersect(clip)) tag->draw_cell_border(hdc, box);
		}
	}
}

bool yurba::html::borders_left_to_table(const render_item& cell)
{
	if(cell.css().get_display() != display_table_cell || cell.css().get_border_collapse() != border_collapse_collapse) return false;

	for(const render_item* ri = &cell; ri && !is_one_of(ri->css().get_display(), display_table, display_inline_table);
	    ri = ri->parent_ptr())
	{
		if(ri->is_layer() || !ri->is_visible() || ri->css().get_position() == element_position_sticky) return true;
		if(ri->css().get_position() != element_position_relative) continue;

		const css_offsets& off = ri->css().get_offsets();
		if(!off.left.is_predefined() || !off.right.is_predefined() || !off.top.is_predefined() || !off.bottom.is_predefined()) return true;
	}

	return false;
}

yurba::html::pixel_t yurba::html::render_item_table::get_draw_vertical_offset()
{
	if(m_grid)
	{
		return m_grid->top_captions_height();
	}

	return 0_px;
}

// What a row or a column fills of a cell. between: to the middle of collapsed borders, which are drawn over it.
static yurba::html::position filled_part(const yurba::html::render_item& cell, bool between)
{
	using namespace yurba::html;

	position box = cell.pos();
	box += cell.get_paddings();
	box += cell.get_borders();
	if(!between || cell.css().get_border_collapse() != border_collapse_collapse) return box;

	margins half = cell.get_borders();
	for(pixel_t* side : {&half.left, &half.right, &half.top, &half.bottom})
		*side = *side / 2_px;

	box -= half;
	return box;
}

void yurba::html::render_item_table_part::cell_boxes(const std::function<void(const position& box)>& process) const
{
	if(is_one_of(css().get_display(), display_table_column, display_table_column_group))
	{
		pixel_t x = 0_px;
		pixel_t y = 0_px;
		const render_item* around = parent_ptr();
		if(around && around->css().get_display() == display_table_column_group)
		{
			x = around->pos().x;
			y = around->pos().y;
			around = around->parent_ptr();
		}

		const auto table = dynamic_cast<const render_item_table*>(around);
		if(!table) return;

		table->for_column_cells(this, [&](const position& cell) { process(position(cell.x - x, cell.y - y, cell.width, cell.height)); });
		return;
	}

	for(const auto& row : m_children)
	{
		for_cell_boxes(*row, [&](const position& cell) { process(position(cell.x + m_pos.x, cell.y + m_pos.y, cell.width, cell.height)); });
	}
}

void yurba::html::render_item_table_row::cell_boxes(const std::function<void(const position& box)>& process) const
{
	for(const auto& el : m_children)
	{
		if(el->css().get_display() != display_table_cell) continue;

		position box = filled_part(*el, !css().get_borders().is_visible());
		box.x += m_pos.x;
		box.y += m_pos.y;
		process(box);
	}
}

bool yurba::html::for_cell_boxes(const render_item& ri, const std::function<void(const position& box)>& process)
{
	if(const auto row = dynamic_cast<const render_item_table_row*>(&ri))
		row->cell_boxes(process);
	else if(const auto part = dynamic_cast<const render_item_table_part*>(&ri))
		part->cell_boxes(process);
	else
		return false;

	return true;
}

bool yurba::html::render_item_table_row::is_point_inside(pixel_t x, pixel_t y) const
{
	bool inside = false;
	cell_boxes([&](const position& cell) { inside = inside || cell.is_point_inside(x, y); });
	return inside;
}

void yurba::html::render_item_table::for_column_cells(const render_item* column,
                                                      const std::function<void(const position& box)>& process) const
{
	const auto part = std::find_if(m_columns.begin(), m_columns.end(), [&](const column_part& c) { return c.box.get() == column; });
	if(!m_grid || part == m_columns.end()) return;

	const int last = std::min(part->last, m_grid->cols_count() - 1);
	for(int row = 0; row < m_grid->rows_count(); row++)
	{
		for(int col = part->first; col <= last; col++)
		{
			const auto& cell = m_grid->cell(col, row)->el;
			if(!cell) continue;

			position box = filled_part(*cell, true);
			for(const render_item* ri = cell->parent_ptr(); ri && ri != this; ri = ri->parent_ptr())
			{
				box.x += ri->pos().x;
				box.y += ri->pos().y;
			}

			process(box);
		}
	}
}

// the baseline of the first row: the lowest first baseline of its cells aligned to the baseline, else the bottom of
// the lowest cell's content box
yurba::html::pixel_t yurba::html::render_item_table::get_first_baseline()
{
	if(!m_grid || m_grid->rows_count() == 0) return render_item::get_first_baseline();

	pixel_t row_top = 0_px;
	for(const render_item* ri = m_grid->row(0).el_row.get(); ri && ri != this; ri = ri->parent_ptr())
		row_top += ri->pos().y;

	bool found = false;
	pixel_t best = 0_px;
	pixel_t lowest = 0_px;
	for(int col = 0; col < m_grid->cols_count(); col++)
	{
		table_cell* cell = m_grid->cell(col, 0);
		if(!cell || !cell->el) continue;

		lowest = std::max(lowest, cell->el->pos().y + cell->el->pos().height);
		if(is_one_of(cell->el->css().get_vertical_align(), va_top, va_middle, va_bottom)) continue;

		const pixel_t bl = cell->el->top() + cell->el->get_first_baseline();
		best = found ? std::max(best, bl) : bl;
		found = true;
	}

	return row_top + (found ? best : lowest) + content_offset_top();
}
