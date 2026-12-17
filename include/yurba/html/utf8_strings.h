#ifndef YURBA_HTML_UTF8_STRINGS_H
#define YURBA_HTML_UTF8_STRINGS_H

#include <string>

namespace yurba::html
{
    void     append_char(std::string& str, char32_t ch);
    char32_t read_utf8_char(const std::string& str, int& index);
    void     prev_utf8_char(const std::string& str, int& index);

    class utf8_to_utf32
    {
        std::u32string m_str;

      public:
        utf8_to_utf32(const std::string& val);
        operator const char32_t*() const
        {
            return m_str.c_str();
        }
    };

    class utf32_to_utf8
    {
        std::string m_str;

      public:
        utf32_to_utf8(const std::u32string& val);
        operator const char*() const
        {
            return m_str.c_str();
        }
        const char* c_str() const
        {
            return m_str.c_str();
        }
    };

#define yurbahtml_from_utf32(str) yurba::html::utf32_to_utf8(str)
#define yurbahtml_to_utf32(str)   yurba::html::utf8_to_utf32(str)
} // namespace yurba::html

#endif // YURBA_HTML_UTF8_STRINGS_H
