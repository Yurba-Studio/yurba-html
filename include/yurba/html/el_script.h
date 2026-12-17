#ifndef YURBA_HTML_EL_SCRIPT_H
#define YURBA_HTML_EL_SCRIPT_H

#include "html_tag.h"

namespace yurba::html
{
    // Its text is its Text children (one from the parser, as Chrome's), so scripts see them as childNodes.
    class el_script : public html_tag
    {
        // where the text starts in the page source (0-based line, UTF-16 column); -1: not from the page parser or
        // changed since
        int m_line   = -1;
        int m_column = 0;

      public:
        explicit el_script(const std::shared_ptr<document>& doc);

        void        parse_attributes() override;
        bool        appendChild(const element::ptr& el) override;
        bool        insertBefore(const element::ptr& el, const element::ptr& before) override;
        string_id   tag() const override;
        const char* get_tagName() const override;

        // the child text content: what runs
        std::string text() const;
        // a script changed the text: the page position no longer applies
        void text_changed() { m_line = -1; }
        void set_source_position(int line, int column)
        {
            m_line   = line;
            m_column = column;
        }
        int source_line() const { return m_line; }
        int source_column() const { return m_column; }
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_SCRIPT_H
