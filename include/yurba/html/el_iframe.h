#ifndef YURBA_HTML_EL_IFRAME_H
#define YURBA_HTML_EL_IFRAME_H

#include "html_tag.h"
#include "document.h"
#include "types.h"

namespace yurba::html
{
    // the container owns the framed document and draws it in the content box
    class el_iframe : public html_tag
    {
      public:
        el_iframe(const document::ptr& doc);

        bool is_replaced() const override;
        void parse_attributes() override;
        void get_content_size(size& sz, pixel_t max_width) override;
        bool has_natural_ratio() override { return false; }
        void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                  const std::shared_ptr<render_item>& ri) override;
        // the framed document of el (an <iframe> or <embed>) in its content box, cut by the element's rounded corners
        static void draw_framed(html_tag& el, uint_ptr hdc, const position& pos, const position* clip, const render_item& ri);
        std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& parent_ri) override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_IFRAME_H
