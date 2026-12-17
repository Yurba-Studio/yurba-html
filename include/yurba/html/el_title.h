#ifndef YURBA_HTML_EL_TITLE_H
#define YURBA_HTML_EL_TITLE_H

#include "html_tag.h"

namespace yurba::html
{
    class el_title : public html_tag
    {
      public:
        explicit el_title(const std::shared_ptr<html::document>& doc);

      protected:
        void parse_attributes() override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_TITLE_H
