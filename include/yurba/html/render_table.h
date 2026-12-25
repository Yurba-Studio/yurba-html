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

		public:
			explicit render_item_table(std::shared_ptr<element> src_el);

			std::shared_ptr<render_item> clone() override { return new_render<render_item_table>(src_el()); }

			bool lays_out_whole() const override { return true; }

			void draw_children(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, draw_flag flag, int zindex) override;
			pixel_t get_draw_vertical_offset() override;
			std::shared_ptr<render_item> init() override;
			void before_rebuild() override;
			// table content box coordinates; rows have no box of their own
			bool row_box(const element* row, position& out) const;
			// the first row's baseline (CSS 2 §17.5.3), as an inline-table sits on it
			pixel_t get_first_baseline() override;
	};

	class render_item_table_part : public render_item
	{
		public:
			explicit render_item_table_part(std::shared_ptr<element> src_el) : render_item(std::move(src_el)) {}

			std::shared_ptr<render_item> clone() override { return new_render<render_item_table_part>(src_el()); }
	};

	class render_item_table_row : public render_item
	{
		public:
			explicit render_item_table_row(std::shared_ptr<element> src_el) : render_item(std::move(src_el)) {}

			std::shared_ptr<render_item> clone() override { return new_render<render_item_table_row>(src_el()); }

			bool for_inline_boxes(
				[[maybe_unused]] const std::function<bool(const position& box, bool first, bool last)>& process) const override;
			bool is_point_inside(pixel_t x, pixel_t y) const override;
	};
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_TABLE_H
