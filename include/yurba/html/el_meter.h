#ifndef YURBA_HTML_EL_METER_H
#define YURBA_HTML_EL_METER_H

#include "html_tag.h"
#include <string>

namespace yurba::html
{
    // <progress> and <meter>. The bar is internal boxes, a bar with a value inside it, twice: one pair is the native
    // look (appearance: auto and no author background or border), styled by hints only, so author rules for the
    // pseudo-elements don't reach it, as in Chrome; the other pair is what ::-webkit-progress-bar,
    // ::-webkit-progress-value and ::-webkit-meter-* style. The render tree shows one pair and never the element's
    // own children, which are fallback content.
    class el_meter : public html_tag
    {
      public:
        enum gauge_zone
        {
            zone_optimum,
            zone_suboptimum,
            zone_even_less_good,
        };

      private:
        bool        m_native       = true;
        bool        m_native_known = false;
        std::string m_native_sig; // the hints the native pair has

        // first: the boxes aren't styled yet; else the caller restyles the element
        void set_hints(bool first);

      public:
        explicit el_meter(const std::shared_ptr<document>& doc);

        bool is_progress() const { return m_tag == _progress_; }
        // a <progress> without a value attribute
        bool indeterminate() const;
        // how much of the bar is filled, 0 to 1 (0 for an indeterminate progress)
        double     fraction() const;
        gauge_zone zone() const;
        // the pair the render tree shows
        bool native() const { return m_native; }

        // the internal boxes, made once
        void         ensure_parts();
        element::ptr part(string_id tag) const;
        static bool  is_part(string_id tag)
        {
            return tag == __tag_meter_inner_ || tag == __tag_meter_bar_ || tag == __tag_meter_value_ ||
                   tag == __tag_meter_native_bar_ || tag == __tag_meter_native_value_;
        }
        // true if the bar changed
        bool attribute_changed(const std::string& name);

        void compute_styles(bool recursive = true) override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_METER_H
