#ifndef YURBA_HTML_RENDER_GRID_H
#define YURBA_HTML_RENDER_GRID_H

#include "render_block.h"

namespace yurba::html
{
    struct grid_abspos_info;

    class render_item_grid : public render_item_block
    {
        rendered_width _render_content(pixel_t x, pixel_t y, bool second_pass,
                                       const containing_block_context& self_size, formatting_context* fmt_ctx) override;
        void compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
                               pixel_t& max_content, pixel_t& content_min) override;
        bool computes_intrinsic() const override;
        // an auto or missing line means the padding edge
        bool containing_block_area(const std::shared_ptr<render_item>& el, position& area) override;
        std::shared_ptr<grid_abspos_info> m_abspos;
        std::shared_ptr<render_item>      m_first_baseline_item;
        std::shared_ptr<render_item>      m_last_baseline_item;

      public:
        // Subgrid track sizes from the parent. Without them yet, tracks are auto and row heights go to m_sub_row_needs.
        int                m_sub_col_span = 0;
        int                m_sub_row_span = 0;
        std::vector<float> m_sub_cols;
        std::vector<float> m_sub_rows;
        float              m_sub_col_gap = 0;
        float              m_sub_row_gap = 0;
        std::vector<float> m_sub_row_needs;
        // span + 1 lists
        std::vector<std::vector<std::string>> m_sub_col_names, m_sub_row_names;
        pixel_t get_first_baseline() override;
        pixel_t get_last_baseline() override;
        // resolved grid-template-columns/rows
        std::string        used_tracks(bool columns) const;
        bool               subgrid_columns() const;
        bool               subgrid_rows() const;

        explicit render_item_grid(std::shared_ptr<element> src_el) :
            render_item_block(std::move(src_el))
        {
        }

        std::shared_ptr<render_item> clone() override
        {
            return new_render<render_item_grid>(src_el());
        }
        std::shared_ptr<render_item> init() override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_GRID_H
