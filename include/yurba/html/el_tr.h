#ifndef YURBA_HTML_EL_TR_H
#define YURBA_HTML_EL_TR_H

#include "html_tag.h"

namespace yurba::html
{
    class el_tr : public html_tag
    {
      public:
        explicit el_tr(const std::shared_ptr<html::document>& doc);

        void parse_attributes() override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_TR_H
