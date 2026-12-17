#ifndef YURBA_HTML_EL_MEDIA_H
#define YURBA_HTML_EL_MEDIA_H

#include "html_tag.h"
#include "document.h"
#include "media.h"
#include "types.h"
#include <atomic>

namespace yurba::html
{
    // Natural size: the video's, else the poster's, else 300x150; 300x54 for <audio controls>.
    class el_media : public html_tag
    {
        std::shared_ptr<media_player> m_player;
        std::atomic<bool>             m_composited{false};
        std::atomic<bool>             m_pip{false};
        std::string                   m_poster;
        int                           m_video_width  = 0;
        int                           m_video_height = 0;

      public:
        el_media(const document::ptr& doc);
        ~el_media() override;

        bool is_video() const;
        const std::shared_ptr<media_player>& player() const
        {
            return m_player;
        }
        void set_player(std::shared_ptr<media_player> player);
        const std::string& poster() const
        {
            return m_poster;
        }
        // true if layout depends on the size
        bool set_video_size(int width, int height);
        // the host draws frames over the page, so new frames don't repaint the element
        bool composited() const
        {
            return m_composited.load();
        }
        void set_composited(bool on)
        {
            m_composited = on;
        }
        bool pip() const
        {
            return m_pip.load();
        }
        void set_pip(bool on)
        {
            m_pip = on;
        }
        // empty without a video size
        position frame_rect(const position& content_box) const;

        bool is_replaced() const override;
        // Only a video's own size or its poster's gives a ratio: without either the 300x150 is a default size with
        // no ratio, so a width alone leaves the height at 150 (Chrome; <audio controls> likewise keeps 54).
        bool has_natural_ratio() override;
        void parse_attributes() override;
        void compute_styles(bool recursive = true) override;
        void get_content_size(size& sz, pixel_t max_width) override;
        // without CSS zoom
        void natural_size(size& sz);
        bool set_pseudo_class(string_id cls, bool add) override;
        void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                  const std::shared_ptr<render_item>& ri) override;
        std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& parent_ri) override;

      private:
        position fit(const position& pos, pixel_t width, pixel_t height) const;
        // Geometry must match the hit-testing in 07-media.js. Video: timeline 58..32 px above the bottom (line at
        // 42..38), buttons in the last 32 px with play on the left, fullscreen and mute on the right (44 and 36 px).
        // Audio: one row of [play 44][time 96][timeline][mute 44].
        void draw_controls(uint_ptr hdc, const position& pos);
        bool hovered() const;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_MEDIA_H
