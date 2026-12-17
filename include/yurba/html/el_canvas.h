#ifndef YURBA_HTML_EL_CANVAS_H
#define YURBA_HTML_EL_CANVAS_H

#include "html_tag.h"
#include "document.h"
#include "types.h"

namespace yurba::html
{
    // the container owns the bitmap; nothing is drawn until one exists
    class el_canvas : public html_tag
    {
        uint_ptr m_canvas = 0; // container bitmap handle, 0 until a script creates it

      public:
        el_canvas(const document::ptr& doc);

        uint_ptr canvas() const
        {
            return m_canvas;
        }
        void set_canvas(uint_ptr canvas)
        {
            m_canvas = canvas;
        }

        bool is_replaced() const override;
        void get_content_size(size& sz, pixel_t max_width) override;
        void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                  const std::shared_ptr<render_item>& ri) override;
        std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& parent_ri) override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_CANVAS_H
