#ifndef YURBA_HTML_RENDER_BLOCK_CONTEXT_H
#define YURBA_HTML_RENDER_BLOCK_CONTEXT_H

#include "render_block.h"

namespace yurba::html
{
    class render_item_block_context : public render_item_block
    {
      protected:
        rendered_width _render_content(pixel_t x, pixel_t y, bool second_pass,
                                       const containing_block_context& self_size, formatting_context* fmt_ctx) override;
        void compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
                               pixel_t& max_content, pixel_t& content_min) override;
        margin_strut top_strut_uncached(pixel_t cb_width);
        bool         predict_empty_uncached(pixel_t cb_width);

      public:
        margin_strut top_strut(pixel_t cb_width) override;
        bool         predict_empty(pixel_t cb_width) override;
        margin_strut through_strut(pixel_t cb_width) override;
        explicit render_item_block_context(std::shared_ptr<element> src_el) :
            render_item_block(std::move(src_el))
        {
        }

        std::shared_ptr<render_item> clone() override
        {
            return new_render<render_item_block_context>(src_el());
        }
        pixel_t get_first_baseline() override;
        // a table cell: its children move down as one by what the row gives the cell beyond their extent
        void    apply_vertical_align() override;
        pixel_t get_last_baseline() override;
        bool    line_baseline(bool last, pixel_t& bl) override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_BLOCK_CONTEXT_H
