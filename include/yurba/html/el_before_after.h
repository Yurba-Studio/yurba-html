#ifndef YURBA_HTML_EL_BEFORE_AFTER_H
#define YURBA_HTML_EL_BEFORE_AFTER_H

#include "html_tag.h"

namespace yurba::html
{
    class el_before_after_base : public html_tag
    {
      public:
        el_before_after_base(const std::shared_ptr<document>& doc, bool before);

        void add_style(const style& style) override;
        void compute_styles(bool recursive = true) override;

      private:
        void               add_text(const std::string& txt);
        void               add_function(const std::string& fnc, const std::string& params);
        void               add_keywords(const std::string& words);
        static std::string convert_escape(const char* txt);
        // true: open quote; compute_styles fills them from the quotes property
        std::vector<std::pair<std::weak_ptr<element>, bool>> m_quotes;
    };

    class el_before : public el_before_after_base
    {
      public:
        explicit el_before(const std::shared_ptr<document>& doc) :
            el_before_after_base(doc, true)
        {
        }
    };

    class el_after : public el_before_after_base
    {
      public:
        explicit el_after(const std::shared_ptr<document>& doc) :
            el_before_after_base(doc, false)
        {
        }
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_BEFORE_AFTER_H
