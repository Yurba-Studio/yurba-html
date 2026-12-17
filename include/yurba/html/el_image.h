#ifndef YURBA_HTML_EL_IMAGE_H
#define YURBA_HTML_EL_IMAGE_H

#include "html_tag.h"
#include "document.h"
#include "types.h"

namespace yurba::html
{

    class el_image : public html_tag
    {
        std::string m_src;
        // srcset density; the natural size is the image size divided by it
        double      m_src_density = 1;
        // what compute_styles last asked the container to load (request_image)
        std::string m_requested;
        bool        m_requested_redraw = false;

      public:
        el_image(const document::ptr& doc);
        ~el_image() override;

        // after srcset selection
        const std::string& get_src() const
        {
            return m_src;
        }
        double src_density() const
        {
            return m_src_density;
        }
        bool is_replaced() const override;
        void parse_attributes() override;
        void compute_styles(bool recursive = true) override;
        void request_image();
        void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                  const std::shared_ptr<render_item>& ri) override;
        void get_content_size(size& sz, pixel_t max_width) override;
        // without CSS zoom
        void natural_size(size& sz);
        // both > 0: the aspect ratio before the image loads
        bool attr_size(float& width, float& height) const;

        std::string dump_get_name() override;

        std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& parent_ri) override;

      private:
        std::string select_source(double& density);
        // the container redraws when the image arrives: the box's size doesn't depend on it
        bool        redraw_on_ready() const;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_IMAGE_H
