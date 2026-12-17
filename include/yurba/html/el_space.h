#ifndef YURBA_HTML_EL_SPACE_H
#define YURBA_HTML_EL_SPACE_H

#include "el_text.h"

namespace yurba::html
{
    class el_space : public el_text
    {
      public:
        el_space(const char* text, const std::shared_ptr<document>& doc);

        bool is_white_space() const override;
        bool is_break() const override;
        bool is_space() const override;

        std::string dump_get_name() override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_SPACE_H
