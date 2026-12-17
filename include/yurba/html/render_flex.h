#ifndef YURBA_HTML_RENDER_FLEX_H
#define YURBA_HTML_RENDER_FLEX_H

#include "render_block.h"
#include "flex_item.h"
#include "flex_line.h"

namespace yurba::html
{
    class render_item_flex : public render_item_block
    {
        std::list<flex_line> m_lines;

        std::list<flex_line> get_lines(const containing_block_context& self_size, formatting_context* fmt_ctx,
                                       bool is_row_direction, pixel_t container_main_size, bool single_line,
                                       pixel_t main_gap);
        rendered_width _render_content(pixel_t x, pixel_t y, bool second_pass,
                                       const containing_block_context& self_size, formatting_context* fmt_ctx) override;
        void compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
                               pixel_t& max_content, pixel_t& content_min) override;
        // false for a wrapping column: its line count depends on its height
        bool computes_intrinsic() const override;

      public:
        explicit render_item_flex(std::shared_ptr<element> src_el) :
            render_item_block(std::move(src_el))
        {
        }

        std::shared_ptr<render_item> clone() override
        {
            return new_render<render_item_flex>(src_el());
        }
        std::shared_ptr<render_item> init() override;

        pixel_t get_first_baseline() override;
        pixel_t get_last_baseline() override;
        bool    line_baseline(bool last, pixel_t& bl) override
        {
            bl = last ? get_last_baseline() : get_first_baseline();
            return true;
        }
    };
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_FLEX_H
