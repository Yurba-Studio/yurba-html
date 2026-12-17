#ifndef YURBA_HTML_EL_TABLE_H
#define YURBA_HTML_EL_TABLE_H

#include "html_tag.h"

namespace yurba::html
{
    class el_table : public html_tag
    {
      public:
        explicit el_table(const std::shared_ptr<html::document>& doc);

        bool appendChild(const html::element::ptr& el) override;
        void parse_attributes() override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_TABLE_H
