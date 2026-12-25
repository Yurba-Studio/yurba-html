#ifndef YURBA_HTML_FLEX_ITEM_H
#define YURBA_HTML_FLEX_ITEM_H

#include <cstdint>
#include "formatting_context.h"
#include "render_item.h"

namespace yurba::html
{
	class flex_line;

	// an item rendered at an exact width skips min/max-width; percentages need a known container width
	inline pixel_t clamp_column_item_width(const std::shared_ptr<render_item>& el, pixel_t width, const containing_block_context& self_size)
	{
		bool unknown = (self_size.size_mode & containing_block_context::size_mode_content) != 0;
		const auto& max_w = el->css().get_max_width();
		if(!max_w.is_predefined() && !(unknown && max_w.has_percentage()))
		{
			width = std::min(width, max_w.calc_percent(pixel_t(self_size.render_width)));
		}

		const auto& min_w = el->css().get_min_width();
		if(!min_w.is_predefined() && !(unknown && min_w.has_percentage()))
		{
			width = std::max(width, min_w.calc_percent(pixel_t(self_size.render_width)));
		}

		return std::max(width, 0_px);
	}

	enum flex_clamp_state
	{
		flex_clamp_state_unclamped,
		flex_clamp_state_inflexible,
		flex_clamp_state_min_violation,
		flex_clamp_state_max_violation
	};

	class flex_item
	{
		public:
			std::shared_ptr<render_item> el;

			// margin-box sizes
			pixel_t base_size = 0_px;
			pixel_t min_size = 0_px;
			def_value<pixel_t> max_size = 0_px;
			pixel_t main_size = 0_px; // hypothetical until distribute_free_space, then used

			// the flex factors times 1000
			int64_t grow = 0;
			int64_t shrink = 0;
			pixel_t scaled_flex_shrink_factor = 0;

			bool frozen = false;
			flex_clamp_state clamp_state = flex_clamp_state_unclamped;

			int order = 0;
			int src_order = 0;

			def_value<pixel_t> auto_margin_main_start = 0_px;
			def_value<pixel_t> auto_margin_main_end = 0_px;
			bool auto_margin_cross_start = false;
			bool auto_margin_cross_end = false;

			flex_align_items align = flex_align_items_auto;

			explicit flex_item(std::shared_ptr<render_item>& _el) : el(_el) {}

			virtual ~flex_item() = default;

			bool operator<(const flex_item& b) const
			{
				if(order < b.order)
				{
					return true;
				}

				if(order == b.order)
				{
					return src_order < b.src_order;
				}

				return false;
			}

			void init(const html::containing_block_context& self_size, html::formatting_context* fmt_ctx, flex_align_items align_items);
			virtual void apply_main_auto_margins() = 0;
			virtual bool apply_cross_auto_margins(pixel_t cross_size) = 0;
			virtual void set_main_position(pixel_t pos) = 0;
			virtual void set_cross_position(pixel_t pos) = 0;
			virtual pixel_t get_el_main_size() = 0;
			virtual pixel_t get_el_cross_size() = 0;

			void place(flex_line& ln, pixel_t main_pos, const containing_block_context& self_size, formatting_context* fmt_ctx);
			pixel_t get_last_baseline(baseline::_baseline_type type) const;
			pixel_t get_first_baseline(baseline::_baseline_type type) const;
			// place() lays the item out again stretched; its earlier layout was only a measurement
			bool stretched_in_row() const;
			// stretched to the line's height without a look at its content
			bool takes_line_height() const;
			bool stretched_in_column() const;
			// the fit-content width (of the box-sizing box) in a column of this width; negative: it takes a layout to know
			bool states_column_width() const;
			pixel_t fit_column_width(const containing_block_context& self_size, formatting_context* fmt_ctx) const;
			// The size mode for the height a column container gives this item: definite for the item's content only
			// when the container's height is, or the item's own height or flex basis is a length (css-flexbox-1 §9.8).
			uint32_t column_height_mode(const containing_block_context& self_size) const;

		protected:
			virtual void direction_specific_init(const html::containing_block_context& self_size, html::formatting_context* fmt_ctx) = 0;
			virtual void align_stretch(flex_line& ln, const containing_block_context& self_size, formatting_context* fmt_ctx) = 0;
			virtual void align_baseline(flex_line& ln, const containing_block_context& self_size, formatting_context* fmt_ctx) = 0;
	};

	class flex_item_row_direction : public flex_item
	{
		public:
			explicit flex_item_row_direction(std::shared_ptr<render_item>& _el) : flex_item(_el) {}

			void apply_main_auto_margins() override;
			bool apply_cross_auto_margins(pixel_t cross_size) override;
			void set_main_position(pixel_t pos) override;
			void set_cross_position(pixel_t pos) override;
			pixel_t get_el_main_size() override;
			pixel_t get_el_cross_size() override;

		protected:
			void direction_specific_init(const html::containing_block_context& self_size, html::formatting_context* fmt_ctx) override;
			void align_stretch(flex_line& ln, const containing_block_context& self_size, formatting_context* fmt_ctx) override;
			void align_baseline(flex_line& ln, const containing_block_context& self_size, formatting_context* fmt_ctx) override;

		private:
			// the width an image gets from the height it is stretched to, or a negative value
			pixel_t stretched_ratio_width(const containing_block_context& self_size, formatting_context* fmt_ctx);
			// these two set base_size
			void content_basis(pixel_t ratio_width, const containing_block_context& self_size, formatting_context* fmt_ctx);
			void keyword_basis(int predef, bool measuring, pixel_t ratio_width, def_value<pixel_t> content_size,
			                   const containing_block_context& self_size, formatting_context* fmt_ctx);
	};

	class flex_item_column_direction : public flex_item
	{
		public:
			explicit flex_item_column_direction(std::shared_ptr<render_item>& _el) : flex_item(_el) {}

			void apply_main_auto_margins() override;
			bool apply_cross_auto_margins(pixel_t cross_size) override;
			void set_main_position(pixel_t pos) override;
			void set_cross_position(pixel_t pos) override;
			pixel_t get_el_main_size() override;
			pixel_t get_el_cross_size() override;

		protected:
			void direction_specific_init(const html::containing_block_context& self_size, html::formatting_context* fmt_ctx) override;
			void align_stretch(flex_line& ln, const containing_block_context& self_size, formatting_context* fmt_ctx) override;
			void align_baseline(flex_line& ln, const containing_block_context& self_size, formatting_context* fmt_ctx) override;

		private:
			pixel_t content_height(const containing_block_context& self_size, formatting_context* fmt_ctx);
			// sets min_size for min-height: auto, gives the height it measured
			pixel_t auto_min_size(const containing_block_context& self_size, formatting_context* fmt_ctx, bool& min_fills_width);
			// sets base_size
			void keyword_basis(int predef, bool min_fills_width, pixel_t min_measured, const containing_block_context& self_size,
			                   formatting_context* fmt_ctx);
	};
} // namespace yurba::html

#endif // YURBA_HTML_FLEX_ITEM_H
