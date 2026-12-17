#ifndef YURBA_HTML_EL_COMMENT_H
#define YURBA_HTML_EL_COMMENT_H

#include "element.h"

namespace yurba::html
{
    class el_comment : public element
    {
        std::string m_text;

      public:
        explicit el_comment(const std::shared_ptr<document>& doc);

        bool                         is_comment() const override;
        void                         get_text(std::string& text) const override;
        void                         set_data(const char* data) override;
        std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& /*parent_ri*/) override
        {
            return nullptr;
        }
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_COMMENT_H
