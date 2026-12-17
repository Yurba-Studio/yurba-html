#ifndef YURBA_HTML_TABLE_H
#define YURBA_HTML_TABLE_H

#include <vector>
#include <memory>
#include "css_length.h"
#include "types.h"

namespace yurba::html
{
    class render_item;

    struct table_row
    {
        using vector = std::vector<table_row>;

        pixel_t                      height;
        pixel_t                      border_top;
        pixel_t                      border_bottom;
        std::shared_ptr<render_item> el_row;
        pixel_t                      top;
        pixel_t                      bottom;
        css_length                   css_height;
        pixel_t                      min_height;

        table_row()
        {
            min_height    = 0;
            top           = 0;
            bottom        = 0;
            border_bottom = 0;
            border_top    = 0;
            height        = 0;
            el_row        = nullptr;
            css_height.predef(0);
        }

        table_row(pixel_t h, const std::shared_ptr<render_item>& row);

        table_row(const table_row& val)
        {
            min_height    = val.min_height;
            top           = val.top;
            bottom        = val.bottom;
            border_bottom = val.border_bottom;
            border_top    = val.border_top;
            height        = val.height;
            css_height    = val.css_height;
            el_row        = val.el_row;
        }

        table_row(table_row&& val) noexcept
        {
            min_height    = val.min_height;
            top           = val.top;
            bottom        = val.bottom;
            border_bottom = val.border_bottom;
            border_top    = val.border_top;
            height        = val.height;
            css_height    = val.css_height;
            el_row        = std::move(val.el_row);
        }
    };

    struct table_column
    {
        using vector = std::vector<table_column>;

        pixel_t    min_width;
        pixel_t    max_width;
        pixel_t    width;
        css_length css_width;
        // 0..100, given by a spanning percentage cell to a column without its own percentage
        float      span_percent = 0;
        pixel_t    border_left;
        pixel_t    border_right;
        pixel_t    left;
        pixel_t    right;

        table_column()
        {
            left         = 0;
            right        = 0;
            border_left  = 0;
            border_right = 0;
            min_width    = 0;
            max_width    = 0;
            width        = 0;
            css_width.predef(0);
        }

        table_column(pixel_t min_w, pixel_t max_w)
        {
            left         = 0;
            right        = 0;
            border_left  = 0;
            border_right = 0;
            max_width    = max_w;
            min_width    = min_w;
            width        = 0;
            css_width.predef(0);
        }

        table_column(const table_column& val)
        {
            left         = val.left;
            right        = val.right;
            border_left  = val.border_left;
            border_right = val.border_right;
            max_width    = val.max_width;
            min_width    = val.min_width;
            width        = val.width;
            css_width    = val.css_width;
            span_percent = val.span_percent;
        }
    };

    struct table_cell
    {
        std::shared_ptr<render_item> el;
        int                          colspan    = 1;
        int                          rowspan    = 1;
        pixel_t                      min_width  = 0_px;
        pixel_t                      min_height = 0_px;
        pixel_t                      max_width  = 0_px;
        pixel_t                      max_height = 0_px;
        pixel_t                      width      = 0_px;
        pixel_t                      height     = 0_px;
        margins                      borders;
        // the cell's own width for its column, and the style epoch it was read at
        css_length                   own_width;
        unsigned                     own_epoch = 0;
    };

    class table_grid
    {
      public:
        using rows = std::vector<std::vector<table_cell>>;

      private:
        int                  m_rows_count = 0;
        int                  m_cols_count = 0;
        rows                 m_cells;
        table_column::vector m_columns;
        table_row::vector    m_rows;
        pixel_t              m_top_captions_height    = 0_px;

        std::vector<std::shared_ptr<render_item>> m_captions;
        std::vector<css_length>                   m_col_widths;

      public:
        void          clear();
        void          begin_row(const std::shared_ptr<render_item>& row);
        void          add_cell(const std::shared_ptr<render_item>& el);
        bool          is_rowspanned(int r, int c);
        void          finish();
        void          refresh_css_widths();
        void          apply_css_widths();
        table_cell*   cell(int t_col, int t_row);
        table_column& column(int c)
        {
            return m_columns[c];
        }
        table_row& row(int r)
        {
            return m_rows[r];
        }
        std::vector<std::shared_ptr<render_item>>& captions()
        {
            return m_captions;
        }

        int rows_count() const
        {
            return m_rows_count;
        }
        int cols_count() const
        {
            return m_cols_count;
        }

        void top_captions_height(pixel_t height)
        {
            m_top_captions_height = height;
        }
        pixel_t top_captions_height() const
        {
            return m_top_captions_height;
        }

        pixel_t calc_table_width(pixel_t block_width, bool is_auto, pixel_t& min_table_width, pixel_t& max_table_width);
        std::vector<css_length>& col_widths() { return m_col_widths; }
        // widths from <col> and first-row cells only; the table grows if the rest need more
        pixel_t calc_fixed_widths(pixel_t W, pixel_t spacing, pixel_t& min_table_width, pixel_t& max_table_width);
        // css-tables-3 width distribution; pct_base is the table width percentages refer to
        std::vector<float> distribute_widths(float W, int start, int end, float pct_base, bool constrained = true) const;
        // narrower spans first
        void    distribute_spanning_cells(pixel_t spacing);
        void    calc_horizontal_positions(const margins& table_borders, border_collapse bc, pixel_t bdr_space_x);
        // call after calc_horizontal_positions
        void    mirror_columns();
        void    calc_vertical_positions(const margins& table_borders, border_collapse bc, pixel_t bdr_space_y);
        void    calc_rows_height(pixel_t blockHeight, pixel_t borderSpacingY);
    };
} // namespace yurba::html

#endif // YURBA_HTML_TABLE_H
