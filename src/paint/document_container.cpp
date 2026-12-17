#include "utf8_strings.h"
#include "document_container.h"

namespace
{
    // UAX #14 class ID: a break is allowed before and after each
    bool is_ideographic(char32_t c)
    {
        return (c >= 0x2E80 && c <= 0x2FFF) ||   // CJK radicals, Kangxi
               (c >= 0x3040 && c <= 0x309F) ||   // Hiragana
               (c >= 0x30A0 && c <= 0x30FF) ||   // Katakana
               (c >= 0x3100 && c <= 0x312F) ||   // Bopomofo
               (c >= 0x3130 && c <= 0x318F) ||   // Hangul compatibility jamo
               (c >= 0x31A0 && c <= 0x31FF) ||   // Bopomofo ext, Katakana phonetic ext
               (c >= 0x3200 && c <= 0x4DBF) ||   // enclosed CJK, compatibility, ext A
               (c >= 0x4E00 && c <= 0x9FFF) ||   // CJK unified ideographs
               (c >= 0xA000 && c <= 0xA4CF) ||   // Yi
               (c >= 0xAC00 && c <= 0xD7A3) ||   // Hangul syllables
               (c >= 0xF900 && c <= 0xFAFF) ||   // CJK compatibility ideographs
               (c >= 0xFF01 && c <= 0xFF0F) ||   // fullwidth punctuation; letters and digits form words
               (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF60) ||
               (c >= 0xFFE0 && c <= 0xFFE6) ||   // fullwidth signs
               (c >= 0x1F300 && c <= 0x1F64F) || // emoji (pictographs, emoticons)
               (c >= 0x1F900 && c <= 0x1F9FF) ||
               (c >= 0x20000 && c <= 0x3FFFD);   // CJK ext B..
    }

    bool is_space(char32_t c)
    {
        return c <= ' ' && (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f');
    }

    bool extends_previous(char32_t c)
    {
        return (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x200D ||
               (c >= 0xE0020 && c <= 0xE007F);
    }

    bool extends_ideographic(char32_t c)
    {
        return (c >= 0x3099 && c <= 0x309A) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x200D ||
               (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0020 && c <= 0xE007F) || (c >= 0xE0100 && c <= 0xE01EF);
    }
} // namespace

void yurba::html::document_container::split_text(const char* text, const std::function<void(const char*)>& on_word,
                                              const std::function<void(const char*)>& on_space)
{
    std::u32string str;
    std::u32string str_in = static_cast<const char32_t*>(utf8_to_utf32(text));
    auto flush = [&]() {
        if(!str.empty())
        {
            on_word(utf32_to_utf8(str));
            str.clear();
        }
    };
    for(size_t i = 0; i < str_in.size(); i++)
    {
        char32_t c = str_in[i];
        if(is_space(c))
        {
            flush();
            str += c;
            on_space(utf32_to_utf8(str));
            str.clear();
        } else if(!str.empty() && extends_previous(c))
        {
            str += c;
            if(c == 0x200D && i + 1 < str_in.size() && str_in[i + 1] > ' ') str += str_in[++i];
        } else if(is_ideographic(c))
        {
            // a word of its own with its marks; line layout decides the breaks
            flush();
            str += c;
            while(i + 1 < str_in.size())
            {
                char32_t next = str_in[i + 1];
                if(!extends_ideographic(next)) break;
                str += next;
                i++;
                // A joined emoji continues after the joiner.
                if(next == 0x200D && i + 1 < str_in.size() && str_in[i + 1] > ' ')
                {
                    str += str_in[++i];
                }
            }
            flush();
        } else
        {
            str += c;
        }
    }
    flush();
}

void yurba::html::document_container::text_pieces(const std::string& text,
                                               const std::function<void(size_t, size_t, bool)>& on_piece)
{
    // Code points with their byte offsets. An invalid byte is its own code point.
    struct cp_t
    {
        char32_t c;
        size_t   pos;
        size_t   len;
    };
    std::vector<cp_t> cps;
    cps.reserve(text.size());
    for(size_t i = 0; i < text.size();)
    {
        unsigned char b   = static_cast<unsigned char>(text[i]);
        size_t        len = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
        if(i + len > text.size()) len = 1;
        char32_t c = len == 1 ? b : len == 2 ? (b & 0x1F) : len == 3 ? (b & 0x0F) : (b & 0x07);
        for(size_t k = 1; k < len; k++) c = (c << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        cps.push_back({c, i, len});
        i += len;
    }
    // Like split_text, a word ends before and after an ideographic character.
    size_t word = std::string::npos;
    auto   end_of = [&](size_t i) { return i < cps.size() ? cps[i].pos : text.size(); };
    auto   flush  = [&](size_t at) {
        if(word != std::string::npos && at > word) on_piece(word, at, false);
        word = std::string::npos;
    };
    for(size_t i = 0; i < cps.size(); i++)
    {
        char32_t c = cps[i].c;
        if(is_space(c))
        {
            flush(cps[i].pos);
            on_piece(cps[i].pos, cps[i].pos + cps[i].len, true);
        } else if(word != std::string::npos && extends_previous(c))
        {
            if(c == 0x200D && i + 1 < cps.size() && cps[i + 1].c > ' ') i++;
        } else if(is_ideographic(c))
        {
            flush(cps[i].pos);
            size_t start = cps[i].pos;
            while(i + 1 < cps.size())
            {
                char32_t next = cps[i + 1].c;
                if(!extends_ideographic(next)) break;
                i++;
                // A joined emoji continues after the joiner.
                if(next == 0x200D && i + 1 < cps.size() && cps[i + 1].c > ' ') i++;
            }
            on_piece(start, end_of(i + 1), false);
        } else if(word == std::string::npos)
        {
            word = cps[i].pos;
        }
    }
    flush(text.size());
}
