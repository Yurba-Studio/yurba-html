#ifndef YURBA_HTML_EL_STYLE_H
#define YURBA_HTML_EL_STYLE_H

#include "html_tag.h"

namespace yurba::html
{
    class el_style : public html_tag
    {
      public:
        explicit el_style(const std::shared_ptr<document>& doc);

        // so restyling or moving into a shadow tree doesn't add the sheet twice
        std::string m_added_text;
        int         m_added_scope = -1;
        int         m_sheet = 0;
        // the sheet returns with the element
        void        sheet_removed();
        // m_added_text stays, so restyling with the same text keeps these rules
        void        replace_rules(const std::string& text);

        void        parse_attributes() override;
        bool        appendChild(const element::ptr& el) override;
        void        compute_styles(bool recursive) override;
        string_id   tag() const override;
        const char* get_tagName() const override;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_STYLE_H
