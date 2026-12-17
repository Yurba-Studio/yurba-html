#ifndef YURBA_HTML_SCROLL_VIEW_H
#define YURBA_HTML_SCROLL_VIEW_H

#include "types.h"
#include <atomic>

namespace yurba::html
{
    class scroll_view : std::enable_shared_from_this<scroll_view>
    {
      protected:
        position m_viewport;
        size     m_scroll_size; // scrollable area, not the viewport
        pixel_t  m_left;
        pixel_t  m_top;
        // an RTL box overflows left: its scroll positions are negative, 0 shows its right edge
        pixel_t  m_min_left = 0_px;

      public:
        scroll_view(const position& viewport, const size& scroll_size) :
            m_viewport(viewport),
            m_scroll_size(scroll_size)
        {
        }

        pixel_t get_left() const
        {
            return m_left;
        }
        pixel_t get_top() const
        {
            return m_top;
        }

        pixel_t get_max_h_scroll() const
        {
            return std::max(0_px, m_scroll_size.width - m_viewport.width);
        }
        pixel_t get_max_v_scroll() const
        {
            return std::max(0_px, m_scroll_size.height - m_viewport.height);
        }
        pixel_t get_min_h_scroll() const
        {
            return m_min_left;
        }

        // counts the scroll positions that changed, in any box: placements kept for a subtree hold while it stays
        static inline std::atomic<unsigned> s_moves{0};

        void set(const position& viewport, const size& scroll_size, pixel_t min_left = 0_px)
        {
            m_viewport    = viewport;
            m_scroll_size = scroll_size;
            m_min_left    = std::min(0_px, min_left);
            const pixel_t left = std::clamp(m_left, m_min_left, get_max_h_scroll());
            const pixel_t top  = std::clamp(m_top, 0_px, get_max_v_scroll());
            if(left != m_left || top != m_top) s_moves.fetch_add(1, std::memory_order_relaxed);
            m_left = left;
            m_top  = top;
        }

        const position& get_viewport() const
        {
            return m_viewport;
        }

        bool is_h_scrollable(const pixel_t dx) const
        {
            if(m_scroll_size.width == 0_px && m_min_left == 0_px)
            {
                return false;
            }
            return m_left != std::clamp(m_left + dx, m_min_left, get_max_h_scroll());
        }

        pixel_t h_scroll(const pixel_t dx)
        {
            if(m_scroll_size.width == 0_px && m_min_left == 0_px)
            {
                return 0_px;
            }

            const pixel_t new_left = std::clamp(m_left + dx, m_min_left, get_max_h_scroll());
            const pixel_t ret      = new_left - m_left;
            if(new_left != m_left) s_moves.fetch_add(1, std::memory_order_relaxed);
            m_left                 = new_left;
            return ret;
        }

        bool is_v_scrollable(const pixel_t dy) const
        {
            if(m_scroll_size.height == 0_px)
            {
                return false;
            }
            return m_top != std::clamp(m_top + dy, 0_px, get_max_v_scroll());
        }

        pixel_t v_scroll(const pixel_t dy)
        {
            if(m_scroll_size.height == 0_px)
            {
                return 0_px;
            }

            const pixel_t new_top = std::clamp(m_top + dy, 0_px, get_max_v_scroll());
            const pixel_t ret     = new_top - m_top;
            if(new_top != m_top) s_moves.fetch_add(1, std::memory_order_relaxed);
            m_top                 = new_top;
            return ret;
        }
    };

} // namespace yurba::html

#endif // YURBA_HTML_SCROLL_VIEW_H
