#ifndef YURBA_HTML_EL_BREAK_H
#define YURBA_HTML_EL_BREAK_H

#include "html_tag.h"

namespace yurba::html
{
    class el_break : public html_tag
    {
      public:
        explicit el_break(const std::shared_ptr<html::document>& doc);

        bool is_break() const override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_BREAK_H
