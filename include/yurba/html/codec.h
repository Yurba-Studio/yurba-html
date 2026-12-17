#ifndef YURBA_HTML_CODEC_H
#define YURBA_HTML_CODEC_H

// Small text codecs every project above YurbaHTML shares: base64, hex, percent-encoding, HTML and JSON
// escaping, UTF-8 <-> UTF-16, ASCII case, random tokens and time conversions. Header-only, so a project
// gets them by including this file; keep them here instead of writing another copy next to the caller.

#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <string_view>

namespace yurba::html::codec
{
    // ---- base64 (RFC 4648) ----

    // url: the "-_" alphabet of base64url; pad: '=' at the end
    inline std::string base64_encode(std::string_view bytes, bool url = false, bool pad = true)
    {
        const char* abc = url ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
                              : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve((bytes.size() + 2) / 3 * 4);
        size_t i = 0;
        for(; i + 3 <= bytes.size(); i += 3)
        {
            uint32_t n = (uint8_t) bytes[i] << 16 | (uint8_t) bytes[i + 1] << 8 | (uint8_t) bytes[i + 2];
            out += abc[n >> 18];
            out += abc[n >> 12 & 63];
            out += abc[n >> 6 & 63];
            out += abc[n & 63];
        }
        if(size_t rest = bytes.size() - i)
        {
            uint32_t n = (uint8_t) bytes[i] << 16 | (rest == 2 ? (uint8_t) bytes[i + 1] << 8 : 0);
            out += abc[n >> 18];
            out += abc[n >> 12 & 63];
            if(rest == 2) out += abc[n >> 6 & 63];
            if(pad) out.append(rest == 2 ? 1 : 2, '=');
        }
        return out;
    }

    // Takes both alphabets, ASCII whitespace anywhere and the padding or its absence. False on any other
    // character, on '=' before the end or on a length no encoder makes (one char left over). skip_invalid drops
    // every character outside the alphabets instead, '=' included, and never fails.
    inline bool base64_decode(std::string_view text, std::string& out, bool skip_invalid = false)
    {
        out.clear();
        out.reserve(text.size() / 4 * 3);
        uint32_t acc = 0;
        int      bits = 0, chars = 0;
        bool     padding = false;
        for(char c : text)
        {
            if(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') continue;
            if(c == '=' && !skip_invalid)
            {
                padding = true;
                continue;
            }
            if(padding) return false;
            int v = c >= 'A' && c <= 'Z' ? c - 'A'
                  : c >= 'a' && c <= 'z' ? c - 'a' + 26
                  : c >= '0' && c <= '9' ? c - '0' + 52
                  : c == '+' || c == '-' ? 62
                  : c == '/' || c == '_' ? 63
                                         : -1;
            if(v < 0)
            {
                if(skip_invalid) continue;
                return false;
            }
            acc = acc << 6 | (uint32_t) v;
            bits += 6;
            chars++;
            if(bits >= 8)
            {
                bits -= 8;
                out += (char) (acc >> bits & 0xFF);
            }
        }
        return skip_invalid || chars % 4 != 1;
    }

    // empty on failure
    inline std::string base64_decode(std::string_view text, bool skip_invalid = false)
    {
        std::string out;
        return base64_decode(text, out, skip_invalid) ? out : std::string();
    }

    // ---- hex ----

    inline std::string to_hex(std::string_view bytes, bool upper = false)
    {
        const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
        std::string out;
        out.reserve(bytes.size() * 2);
        for(unsigned char c : bytes)
        {
            out += digits[c >> 4];
            out += digits[c & 15];
        }
        return out;
    }

    inline int hex_value(char c)
    {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    }

    // ---- percent-encoding ----

    // A '%' without two hex digits after it stays as it is, as in the URL standard. plus_as_space is for
    // application/x-www-form-urlencoded and query strings, not for paths.
    inline std::string percent_decode(std::string_view text, bool plus_as_space = false)
    {
        std::string out;
        out.reserve(text.size());
        for(size_t i = 0; i < text.size(); i++)
        {
            char c = text[i];
            if(c == '%' && i + 2 < text.size() && hex_value(text[i + 1]) >= 0 && hex_value(text[i + 2]) >= 0)
            {
                c  = (char) (hex_value(text[i + 1]) * 16 + hex_value(text[i + 2]));
                i += 2;
            } else if(c == '+' && plus_as_space)
            {
                c = ' ';
            }
            out += c;
        }
        return out;
    }

    // Leaves ASCII letters, digits, "-._~" and the characters in keep as they are; everything else becomes
    // %XX with upper-case digits.
    inline std::string percent_encode(std::string_view text, std::string_view keep = {})
    {
        std::string out;
        out.reserve(text.size());
        for(unsigned char c : text)
        {
            bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~' ||
                         (c && keep.find((char) c) != std::string_view::npos);
            if(plain)
            {
                out += (char) c;
            } else
            {
                out += '%';
                out += "0123456789ABCDEF"[c >> 4];
                out += "0123456789ABCDEF"[c & 15];
            }
        }
        return out;
    }

    // ---- escaping ----

    // & < > always; " and ' too, so the result is safe inside an attribute value in either quotes
    inline std::string html_escape(std::string_view text)
    {
        std::string out;
        out.reserve(text.size() + 16);
        for(char c : text)
        {
            switch(c)
            {
                case '&': out += "&amp;"; break;
                case '<': out += "&lt;"; break;
                case '>': out += "&gt;"; break;
                case '"': out += "&quot;"; break;
                case '\'': out += "&#39;"; break;
                default: out += c;
            }
        }
        return out;
    }

    // A JSON string literal with its quotes. U+2028 and U+2029 are always escaped (older JS parsers end a
    // line there); script_safe also escapes < > & so the result can sit inside a <script> element.
    inline void json_quote(std::string& out, std::string_view text, bool script_safe = false)
    {
        out += '"';
        for(size_t i = 0; i < text.size(); i++)
        {
            unsigned char c = (unsigned char) text[i];
            switch(c)
            {
                case '"': out += "\\\""; continue;
                case '\\': out += "\\\\"; continue;
                case '\n': out += "\\n"; continue;
                case '\r': out += "\\r"; continue;
                case '\t': out += "\\t"; continue;
                case '\b': out += "\\b"; continue;
                case '\f': out += "\\f"; continue;
            }
            if(c < 0x20 || (script_safe && (c == '<' || c == '>' || c == '&')))
            {
                out += "\\u00";
                out += "0123456789abcdef"[c >> 4];
                out += "0123456789abcdef"[c & 15];
            } else if(c == 0xE2 && i + 2 < text.size() && (unsigned char) text[i + 1] == 0x80 && ((unsigned char) text[i + 2] & 0xFE) == 0xA8)
            {
                out += (unsigned char) text[i + 2] == 0xA8 ? "\\u2028" : "\\u2029";
                i += 2;
            } else
            {
                out += (char) c;
            }
        }
        out += '"';
    }

    inline std::string json_quote(std::string_view text, bool script_safe = false)
    {
        std::string out;
        out.reserve(text.size() + 2);
        json_quote(out, text, script_safe);
        return out;
    }

    // ---- UTF-8 <-> UTF-16 ----

    // Both keep embedded NULs and turn invalid input (bad UTF-8, lone surrogates) into U+FFFD.
    // One code point as UTF-8; surrogates and values past U+10FFFF become U+FFFD
    inline void append_utf8(std::string& out, char32_t cp)
    {
        if((cp >= 0xD800 && cp < 0xE000) || cp > 0x10FFFF) cp = 0xFFFD;
        if(cp < 0x80) out += (char) cp;
        else if(cp < 0x800) out += (char) (0xC0 | cp >> 6), out += (char) (0x80 | (cp & 0x3F));
        else if(cp < 0x10000) out += (char) (0xE0 | cp >> 12), out += (char) (0x80 | (cp >> 6 & 0x3F)), out += (char) (0x80 | (cp & 0x3F));
        else
            out += (char) (0xF0 | cp >> 18), out += (char) (0x80 | (cp >> 12 & 0x3F)), out += (char) (0x80 | (cp >> 6 & 0x3F)), out += (char) (0x80 | (cp & 0x3F));
    }

    inline std::u16string utf8_to_utf16(std::string_view s)
    {
        std::u16string out;
        out.reserve(s.size());
        for(size_t i = 0; i < s.size();)
        {
            unsigned char c = (unsigned char) s[i];
            char32_t      cp;
            size_t        len;
            if(c < 0x80) cp = c, len = 1;
            else if(c >= 0xC2 && c < 0xE0) cp = c & 0x1F, len = 2;
            else if(c >= 0xE0 && c < 0xF0) cp = c & 0x0F, len = 3;
            else if(c >= 0xF0 && c < 0xF5) cp = c & 0x07, len = 4;
            else
            {
                out += u'\xFFFD';
                i++;
                continue;
            }
            size_t n = 1;
            for(; n < len && i + n < s.size() && ((unsigned char) s[i + n] & 0xC0) == 0x80; n++) cp = cp << 6 | ((unsigned char) s[i + n] & 0x3F);
            bool bad = n < len || (len == 3 && (cp < 0x800 || (cp >= 0xD800 && cp < 0xE000))) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF));
            i += n;
            if(bad) out += u'\xFFFD';
            else if(cp < 0x10000) out += (char16_t) cp;
            else
            {
                out += (char16_t) (0xD800 + ((cp - 0x10000) >> 10));
                out += (char16_t) (0xDC00 + ((cp - 0x10000) & 0x3FF));
            }
        }
        return out;
    }

    inline std::string utf16_to_utf8(std::u16string_view s)
    {
        std::string out;
        out.reserve(s.size());
        for(size_t i = 0; i < s.size(); i++)
        {
            char32_t cp = s[i];
            if(cp >= 0xD800 && cp < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (s[++i] - 0xDC00);
            else if(cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD;
            append_utf8(out, cp);
        }
        return out;
    }

#if WCHAR_MAX == 0xFFFF || defined(_WIN32)
    // Windows' wchar_t is UTF-16
    inline std::wstring utf8_to_wide(std::string_view s)
    {
        std::u16string u = utf8_to_utf16(s);
        return std::wstring(u.begin(), u.end());
    }

    inline std::string wide_to_utf8(std::wstring_view s)
    {
        return utf16_to_utf8(std::u16string_view((const char16_t*) s.data(), s.size()));
    }
#endif

    // ---- ASCII case ----

    inline char ascii_lower(char c)
    {
        return c >= 'A' && c <= 'Z' ? (char) (c + 32) : c;
    }

    inline std::string ascii_lower(std::string_view s)
    {
        std::string out(s);
        for(char& c : out) c = ascii_lower(c);
        return out;
    }

    inline bool iequals(std::string_view a, std::string_view b)
    {
        if(a.size() != b.size()) return false;
        for(size_t i = 0; i < a.size(); i++)
            if(ascii_lower(a[i]) != ascii_lower(b[i])) return false;
        return true;
    }

    inline bool istarts_with(std::string_view s, std::string_view prefix)
    {
        return s.size() >= prefix.size() && iequals(s.substr(0, prefix.size()), prefix);
    }

    // ASCII whitespace (space, tab, CR, LF, FF) off both ends
    inline std::string_view trim(std::string_view s)
    {
        auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; };
        while(!s.empty() && ws(s.front())) s.remove_prefix(1);
        while(!s.empty() && ws(s.back())) s.remove_suffix(1);
        return s;
    }

    // ---- MIME types ----

    struct mime_entry
    {
        const char* ext;  // without the dot, lower case
        const char* mime; // without parameters
    };

    // The types every project maps file names to and back. A type's first entry gives its extension; the later
    // ones with the same extension are other names for a type.
    inline const mime_entry* mime_table(size_t& count)
    {
        static const mime_entry table[] = {
            {"html", "text/html"}, {"htm", "text/html"}, {"xhtml", "application/xhtml+xml"}, {"css", "text/css"},
            {"js", "text/javascript"}, {"mjs", "text/javascript"}, {"json", "application/json"}, {"map", "application/json"},
            {"txt", "text/plain"}, {"md", "text/markdown"}, {"csv", "text/csv"}, {"xml", "text/xml"},
            {"svg", "image/svg+xml"}, {"png", "image/png"}, {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"},
            {"gif", "image/gif"}, {"webp", "image/webp"}, {"avif", "image/avif"}, {"ico", "image/x-icon"},
            {"bmp", "image/bmp"}, {"woff", "font/woff"}, {"woff2", "font/woff2"}, {"ttf", "font/ttf"},
            {"otf", "font/otf"}, {"mp3", "audio/mpeg"}, {"ogg", "audio/ogg"}, {"wav", "audio/wav"},
            {"m4a", "audio/mp4"}, {"flac", "audio/flac"}, {"mp4", "video/mp4"}, {"webm", "video/webm"},
            {"wasm", "application/wasm"}, {"pdf", "application/pdf"}, {"zip", "application/zip"},
            {"7z", "application/x-7z-compressed"}, {"rar", "application/vnd.rar"}, {"gz", "application/gzip"},
            {"exe", "application/x-msdownload"}, {"msi", "application/x-msi"},
            // other names
            {"zip", "application/x-zip-compressed"}, {"rar", "application/x-rar-compressed"}, {"xml", "application/xml"},
        };
        count = sizeof(table) / sizeof(table[0]);
        return table;
    }

    // "Page.HTML" or ".html" or "html" -> "text/html"; nullptr for an unknown extension
    inline const char* mime_of_extension(std::string_view name)
    {
        size_t dot = name.rfind('.');
        if(dot != std::string_view::npos) name.remove_prefix(dot + 1);
        size_t n;
        const mime_entry* t = mime_table(n);
        for(size_t i = 0; i < n; i++)
            if(iequals(name, t[i].ext)) return t[i].mime;
        return nullptr;
    }

    // "image/jpeg" -> "jpg" (parameters and case ignored); nullptr for an unknown type
    inline const char* extension_of_mime(std::string_view mime)
    {
        mime = trim(mime.substr(0, mime.find(';')));
        size_t n;
        const mime_entry* t = mime_table(n);
        for(size_t i = 0; i < n; i++)
            if(iequals(mime, t[i].mime)) return t[i].ext;
        return nullptr;
    }

    // An <input type=file> accept attribute as a file dialog filter: "image/*,.pdf" -> "*.jpg;...;*.pdf". Empty (any
    // file) if a type is unknown: the dialog lets the user pick and the page checks.
    inline std::string accept_patterns(std::string_view accept)
    {
        static const struct
        {
            const char* type;
            const char* exts;
        } types[] = {
            {"image/", "*.jpg;*.jpeg;*.jfif;*.png;*.gif;*.webp;*.avif;*.bmp;*.svg;*.ico;*.heic;*.heif;*.tif;*.tiff"},
            {"video/", "*.mp4;*.m4v;*.webm;*.mov;*.avi;*.mkv;*.wmv;*.mpeg;*.mpg;*.3gp"},
            {"audio/", "*.mp3;*.m4a;*.aac;*.wav;*.ogg;*.oga;*.opus;*.flac;*.weba;*.wma"},
            {"text/", "*.txt;*.csv;*.html;*.htm;*.css;*.js;*.md;*.xml"},
            {"image/jpeg", "*.jpg;*.jpeg;*.jfif"},
            {"image/png", "*.png"},
            {"image/gif", "*.gif"},
            {"image/webp", "*.webp"},
            {"image/svg+xml", "*.svg"},
            {"video/mp4", "*.mp4;*.m4v"},
            {"video/webm", "*.webm"},
            {"audio/mpeg", "*.mp3"},
            {"audio/wav", "*.wav"},
            {"application/pdf", "*.pdf"},
            {"application/json", "*.json"},
            {"application/zip", "*.zip"},
            {"text/plain", "*.txt"},
            {"text/csv", "*.csv"},
            {"text/markdown", "*.md"},
            {"application/msword", "*.doc"},
            {"application/vnd.openxmlformats-officedocument.wordprocessingml.document", "*.docx"},
            {"application/vnd.ms-excel", "*.xls"},
            {"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "*.xlsx"},
        };
        std::string out;
        auto add = [&](std::string_view p) {
            if(!out.empty()) out += ';';
            out += p;
        };
        while(true)
        {
            size_t           comma = accept.find(',');
            std::string      item  = ascii_lower(trim(accept.substr(0, comma)));
            if(!item.empty() && item[0] == '.')
            {
                add("*" + item);
            } else if(!item.empty())
            {
                bool wildcard = item.ends_with("/*");
                bool found    = false;
                for(const auto& t : types)
                {
                    if(wildcard ? item.compare(0, item.size() - 1, t.type) == 0 && item.size() - 1 == strlen(t.type) : item == t.type)
                    {
                        add(t.exts);
                        found = true;
                        break;
                    }
                }
                if(!found) return std::string();
            }
            if(comma == std::string_view::npos) break;
            accept.remove_prefix(comma + 1);
        }
        return out;
    }

    // ---- random ----

    // n bytes from the OS's secure generator (std::random_device is RtlGenRandom on MSVC)
    inline std::string random_bytes(size_t n)
    {
        std::random_device rd;
        std::string        out(n, '\0');
        for(size_t i = 0; i < n; i += 4)
        {
            uint32_t v = rd();
            for(size_t k = 0; k < 4 && i + k < n; k++) out[i + k] = (char) (v >> (k * 8));
        }
        return out;
    }

    // a hex token of n random bytes (2n characters)
    inline std::string random_hex(size_t n)
    {
        return to_hex(random_bytes(n));
    }

    // ---- time ----

    // A Windows FILETIME (100 ns ticks since 1601) as milliseconds since 1970, and back
    inline int64_t filetime_to_unix_ms(uint64_t ticks)
    {
        return (int64_t) (ticks / 10000) - 11644473600000LL;
    }

    inline uint64_t unix_ms_to_filetime(int64_t ms)
    {
        return (uint64_t) (ms + 11644473600000LL) * 10000;
    }
} // namespace yurba::html::codec

#endif // YURBA_HTML_CODEC_H
