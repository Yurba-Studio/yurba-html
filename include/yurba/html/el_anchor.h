#ifndef YURBA_HTML_EL_ANCHOR_H
#define YURBA_HTML_EL_ANCHOR_H

#include "html_tag.h"

namespace yurba::html
{
    class el_anchor : public html_tag
    {
      public:
        explicit el_anchor(const std::shared_ptr<html::document>& doc);

        void on_click() override;
        void apply_stylesheet(const html::css& stylesheet) override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_ANCHOR_H
