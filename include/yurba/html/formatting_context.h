#ifndef YURBA_HTML_FORMATTING_CONTEXT_H
#define YURBA_HTML_FORMATTING_CONTEXT_H

#include "types.h"
#include <list>

namespace yurba::html
{
    class formatting_context
    {
      public:
        bool has_floats() const { return !m_floats_left.empty() || !m_floats_right.empty(); }
        struct new_position
        {
            bool    found    = false; // false: use the supplied position
            bool    new_line = false; // element was moved to a new line
            pixel_t top;
            pixel_t left;
            pixel_t width;            // max width available
        };

        struct el_position
        {
            margins  el_margins;
            position el_pos;          // includes margins
            pixel_t  container_width; // containing block's max width
        };

      private:
        std::list<floated_box> m_floats_left;
        std::list<floated_box> m_floats_right;
        pixel_pixel_cache      m_cache_line_left;
        pixel_pixel_cache      m_cache_line_right;
        pixel_t                m_current_top;
        pixel_t                m_current_left;
        int                    m_float_adds = 0;

      public:
        formatting_context() :
            m_current_top(0),
            m_current_left(0)
        {
        }

        // context coordinates
        pixel_t current_top() const { return m_current_top; }
        // a box that adds no floats can keep its cached layout
        int     float_adds() const { return m_float_adds; }
        void push_position(pixel_t x, pixel_t y)
        {
            m_current_left += x;
            m_current_top  += y;
        }
        void pop_position(pixel_t x, pixel_t y)
        {
            m_current_left -= x;
            m_current_top  -= y;
        }

        void         add_float(const std::shared_ptr<render_item>& el, pixel_t min_width, int context);
        void         clear_floats(int context);
        new_position place_to_left(const el_position& el_pos) const;
        new_position place_to_right(const el_position& el_pos) const;
        pixel_t      get_floats_height(element_float el_float = float_none) const;
        pixel_t      get_left_floats_height() const;
        pixel_t      get_right_floats_height() const;
        pixel_t      get_line_left(pixel_t y);
        void         get_line_left_right(pixel_t y, pixel_t def_right, pixel_t& ln_left, pixel_t& ln_right)
        {
            ln_left  = get_line_left(y);
            ln_right = get_line_right(y, def_right);
        }
        pixel_t get_line_right(pixel_t y, pixel_t def_right);
        pixel_t get_cleared_top(const std::shared_ptr<render_item>& el, pixel_t line_top) const;
        void    update_floats(pixel_t dy, const std::shared_ptr<render_item>& parent);
        void    apply_relative_shift(const containing_block_context& containing_block_size);
        pixel_t find_min_left(pixel_t y, int context_idx);
        pixel_t find_min_right(pixel_t y, pixel_t right, int context_idx);
    };
} // namespace yurba::html

#endif // YURBA_HTML_FORMATTING_CONTEXT_H
