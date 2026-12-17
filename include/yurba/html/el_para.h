#ifndef YURBA_HTML_EL_PARA_H
#define YURBA_HTML_EL_PARA_H

#include "html_tag.h"

namespace yurba::html
{
    class el_para : public html_tag
    {
      public:
        explicit el_para(const std::shared_ptr<html::document>& doc);

        void parse_attributes() override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_PARA_H
