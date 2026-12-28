#ifndef YURBA_HTML_RENDER_BLOCK_H
#define YURBA_HTML_RENDER_BLOCK_H

#include "render_item.h"

namespace yurba::html
{
	class legend_scope;

	class render_item_block : public render_item
	{
			// centers a button's content; reused children are already shifted
			pixel_t m_content_shift = 0_px;
			bool m_ready = false; // init() is done
			std::vector<std::weak_ptr<render_item>> m_clamp_marked;
			std::weak_ptr<render_item> m_clamp_last;
			struct line_clamp;
			friend class legend_scope;
			void apply_line_clamp(const containing_block_context& self_size);
			// the steps of _render
			bool set_width(const containing_block_context& containing_block_size, const containing_block_context& self_size,
			               pixel_t& ret_width);
			void render_columns(pixel_t x, pixel_t y, const containing_block_context& self_size, formatting_context* fmt_ctx);
			void set_height(const containing_block_context& containing_block_size, const containing_block_context& self_size,
			                formatting_context* fmt_ctx);
			rendered_width outer_width(const containing_block_context& containing_block_size, const containing_block_context& self_size,
			                           pixel_t ret_width, pixel_t ret_min_width, pixel_t content_width);

		protected:
			// an empty line between left and right, with used of it taken; line: its boxes are there, though none has a size
			struct empty_line
			{
					pixel_t left = 0_px;
					pixel_t right = 0_px;
					pixel_t used = 0_px;
					bool line = false;
					bool first = true;
			};

			// where the next inline box would start in it: from the block's left edge, in a right-to-left block from the right one
			pixel_t empty_line_start(const empty_line& room, const containing_block_context& self_size) const;
			// an anonymous block after another block isn't the start of their block
			bool has_first_line() const;

			virtual rendered_width _render_content([[maybe_unused]] pixel_t x, [[maybe_unused]] pixel_t y,
			                                       [[maybe_unused]] bool second_pass,
			                                       [[maybe_unused]] const containing_block_context& self_size,
			                                       [[maybe_unused]] formatting_context* fmt_ctx)
			{
				return {0_px, 0_px};
			}

			rendered_width _render(pixel_t x, pixel_t y, const containing_block_context& containing_block_size, formatting_context* fmt_ctx,
			                       bool second_pass) override;
			rendered_width place_float(const std::shared_ptr<render_item>& el, pixel_t top, const containing_block_context& self_size,
			                           formatting_context* fmt_ctx);

			virtual void fix_line_width([[maybe_unused]] element_float flt,
			                            [[maybe_unused]] const containing_block_context& containing_block_size,
			                            [[maybe_unused]] formatting_context* fmt_ctx)
			{
			}

		public:
			explicit render_item_block(std::shared_ptr<element> src_el) : render_item(std::move(src_el)) {}

			bool content_ignores_height() const override;

			std::shared_ptr<render_item> clone() override { return new_render<render_item_block>(src_el()); }

			std::shared_ptr<render_item> init() override;
			// a list item whose box stays while items came or went before it
			static void renumber(const std::shared_ptr<render_item>& box);
	};
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_BLOCK_H
