#ifndef YURBA_HTML_FLEX_LINE_H
#define YURBA_HTML_FLEX_LINE_H

#include "formatting_context.h"

namespace yurba::html
{
    class flex_item;

    class flex_line
    {
      public:
        std::list<std::shared_ptr<flex_item>> items;
        pixel_t                               cross_start = 0; // top for rows, left for columns
        pixel_t  main_size  = 0; // sum of item main sizes, initially of hypothetical main sizes
        pixel_t  cross_size = 0; // sum of item cross sizes
        pixel_t  base_size  = 0;
        pixel_t  main_gap   = 0; // column-gap for rows, row-gap for columns
        bool     safe_main  = false; // justify-content: safe
        // a nowrap column laid out at its width: the line is as wide as the container, so stretched items are too
        bool     stretch_cross = false;
        bool     multi_line    = false; // flex-wrap: the line is as tall as its items, the container's size does not clip it
        int      num_auto_margin_main_start = 0; // items with auto left/top margin
        int      num_auto_margin_main_end   = 0; // items with auto right/bottom margin
        baseline first_baseline;
        baseline last_baseline;
        bool     reverse_main;
        bool     reverse_cross;

        flex_line(bool _reverse_main, bool _reverse_cross) :
            reverse_main(_reverse_main),
            reverse_cross(_reverse_cross)
        {
        }

        pixel_t gaps() const
        {
            return items.size() > 1 ? main_gap * pixel_t(static_cast<int>(items.size() - 1)) : pixel_t(0);
        }

        void    init(pixel_t container_main_size, bool fit_container, bool is_row_direction,
                     const html::containing_block_context& self_size, html::formatting_context* fmt_ctx);
        bool    distribute_main_auto_margins(pixel_t free_main_size);
        pixel_t calculate_items_position(pixel_t container_main_size, flex_justify_content justify_content,
                                         bool is_row_direction, const containing_block_context& self_size,
                                         formatting_context* fmt_ctx);

      protected:
        void distribute_free_space(pixel_t container_main_size);
        void distribute_free_space_grow(pixel_t container_main_size);
        void distribute_free_space_shrink(pixel_t container_main_size);
        bool fix_min_max_violations();
    };
} // namespace yurba::html

#endif // YURBA_HTML_FLEX_LINE_H
