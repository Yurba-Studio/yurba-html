#ifndef YURBA_HTML_EL_BODY_H
#define YURBA_HTML_EL_BODY_H

#include "html_tag.h"

namespace yurba::html
{
    class el_body : public html_tag
    {
      public:
        explicit el_body(const std::shared_ptr<html::document>& doc);

        bool is_body() const override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_BODY_H
