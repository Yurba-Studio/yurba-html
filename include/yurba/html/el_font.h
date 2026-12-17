#ifndef YURBA_HTML_EL_FONT_H
#define YURBA_HTML_EL_FONT_H

#include "html_tag.h"

namespace yurba::html
{
    class el_font : public html_tag
    {
      public:
        explicit el_font(const std::shared_ptr<html::document>& doc);

        void parse_attributes() override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_FONT_H
