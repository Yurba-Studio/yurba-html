#ifndef YURBA_HTML_RENDER_TABLE_H
#define YURBA_HTML_RENDER_TABLE_H

#include "render_item.h"

namespace yurba::html
{
	class render_item_table : public render_item
	{
		protected:
			std::unique_ptr<table_grid> m_grid;
			pixel_t m_border_spacing_x;
			pixel_t m_border_spacing_y;

			rendered_width _render(pixel_t x, pixel_t y, const containing_block_context& containing_block_size, formatting_context* fmt_ctx,
			                       bool second_pass) override;
			// what the border spacing, or collapsed borders, add to the columns and the rows
			pixel_t width_spacing() const;
			pixel_t height_spacing() const;
			// gives the height of the captions at the top
			pixel_t place_top_captions(const containing_block_context& self_size, pixel_t table_width, formatting_context* fmt_ctx);
			// gives the rows, the row groups and the columns their boxes, and the cells their places in the rows
			void place_parts(const containing_block_context& self_size);
			void draw_left_borders(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip);

			struct column_part
			{
					std::shared_ptr<render_item> box;
					int first;
					int last;
			};

			std::vector<column_part> m_columns;

		public:
			explicit render_item_table(std::shared_ptr<element> src_el);

			std::shared_ptr<render_item> clone() override { return new_render<render_item_table>(src_el()); }

			bool lays_out_whole() const override { return true; }

			void draw_children(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, draw_flag flag, int zindex) override;
			pixel_t get_draw_vertical_offset() override;
			std::shared_ptr<render_item> init() override;
			void before_rebuild() override;
			// the cells that begin in a column or a group of columns, in the coordinates of the table
			void for_column_cells(const render_item* column, const std::function<void(const position& box)>& process) const;
			// the first row's baseline (CSS 2 §17.5.3), as an inline-table sits on it
			pixel_t get_first_baseline() override;
	};

	class render_item_table_part : public render_item
	{
		public:
			explicit render_item_table_part(std::shared_ptr<element> src_el) : render_item(std::move(src_el)) {}

			std::shared_ptr<render_item> clone() override { return new_render<render_item_table_part>(src_el()); }

			void cell_boxes(const std::function<void(const position& box)>& process) const;

			bool is_point_inside(pixel_t /*x*/, pixel_t /*y*/) const override { return false; }
	};

	class render_item_table_row : public render_item
	{
		public:
			explicit render_item_table_row(std::shared_ptr<element> src_el) : render_item(std::move(src_el)) {}

			std::shared_ptr<render_item> clone() override { return new_render<render_item_table_row>(src_el()); }

			void cell_boxes(const std::function<void(const position& box)>& process) const;
			bool is_point_inside(pixel_t x, pixel_t y) const override;
	};

	// Collapsed borders belong to the table: they stay in their places, and whole, when a cell, its row or its row group is
	// moved, faded or hidden.
	bool borders_left_to_table(const render_item& cell);

	// The cells the background of a row, a row group or a column is painted in, in the coordinates its own box is in.
	// false: it is another box.
	bool for_cell_boxes(const render_item& ri, const std::function<void(const position& box)>& process);
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_TABLE_H
