#ifndef YURBA_HTML_EL_EMBED_H
#define YURBA_HTML_EL_EMBED_H

#include "html_tag.h"
#include "document.h"
#include "types.h"

namespace yurba::html
{
    // <embed> and <object>. One naming a PDF (type="application/pdf", or a .pdf URL with no other type) is a frame
    // like <iframe>: the container owns the framed document and draws it in the content box. Otherwise it's an
    // ordinary element: <object> shows its children, <embed> nothing.
    class el_embed : public html_tag
    {
      public:
        el_embed(const document::ptr& doc);

        // URL shown: <embed> src or <object> data; nullptr if not a frame
        const char* frame_source() const;
        bool        framed() const { return frame_source() != nullptr; }
        // call when a deciding attribute changes; true if it became or stopped being a frame
        bool attribute_changed(const std::string& name);

        bool is_replaced() const override;
        void parse_attributes() override;
        void get_content_size(size& sz, pixel_t max_width) override;
        bool has_natural_ratio() override { return !framed(); }
        void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                  const std::shared_ptr<render_item>& ri) override;
        std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& parent_ri) override;

      private:
        // as when the render item was created
        bool m_was_framed = false;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_EMBED_H
