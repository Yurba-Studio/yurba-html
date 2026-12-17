#ifndef YURBA_HTML_JSON_H
#define YURBA_HTML_JSON_H

// A small JSON reader and writer for the projects above YurbaHTML (DevTools protocol, WebRTC glue, browser pages).
// Header-only. Numbers are read and written without the C locale (std::from_chars / std::to_chars), so a host that
// calls setlocale can't turn "0.5" into "0,5"; doubles come out as JavaScript's Number.prototype.toString writes them.

#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "codec.h"

namespace yurba::html::json
{
    struct value
    {
        enum kind_t : uint8_t { null, boolean, number, string, array, object } kind = null;
        bool                                       b = false;
        double                                     n = 0;
        std::string                                s;
        std::vector<value>                         items;   // array
        std::vector<std::pair<std::string, value>> members; // object, in document order

        bool is_null() const { return kind == null; }
        bool is_bool() const { return kind == boolean; }
        bool is_number() const { return kind == number; }
        bool is_string() const { return kind == string; }
        bool is_array() const { return kind == array; }
        bool is_object() const { return kind == object; }

        // the member named key, nullptr if there is none (or this isn't an object)
        const value* find(std::string_view key) const
        {
            for(const auto& m : members)
                if(m.first == key) return &m.second;
            return nullptr;
        }
        // a member that is there and not null
        bool has(std::string_view key) const
        {
            const value* v = find(key);
            return v && !v->is_null();
        }
        // a missing member or item is null
        const value& operator[](std::string_view key) const
        {
            const value* v = find(key);
            return v ? *v : none();
        }
        const value& operator[](const char* key) const { return (*this)[std::string_view(key)]; }
        const value& operator[](size_t i) const { return i < items.size() ? items[i] : none(); }

        // this value if it has the type, def otherwise
        std::string str(std::string_view def = {}) const { return kind == string ? s : std::string(def); }
        double      num(double def = 0) const { return kind == number ? n : def; }
        int         integer(int def = 0) const { return kind == number && n >= INT_MIN && n <= INT_MAX ? (int) n : def; }
        bool        flag(bool def = false) const { return kind == boolean ? b : def; }

        static const value& none()
        {
            static const value v;
            return v;
        }
    };

    namespace detail
    {
        struct parser
        {
            const char* p;
            const char* end;

            void ws()
            {
                while(p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
            }

            // -1 on a bad digit or the end
            int hex4()
            {
                if(end - p < 4) return -1;
                int v = 0;
                for(int i = 0; i < 4; i++, p++)
                {
                    char c = *p;
                    int  d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                    if(d < 0) return -1;
                    v = v << 4 | d;
                }
                return v;
            }

            bool str(std::string& out)
            {
                if(p >= end || *p != '"') return false;
                p++;
                while(p < end && *p != '"')
                {
                    if(*p != '\\')
                    {
                        out += *p++;
                        continue;
                    }
                    if(++p >= end) return false;
                    char c = *p++;
                    switch(c)
                    {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u':
                        {
                            int cp = hex4();
                            if(cp < 0) return false;
                            if(cp >= 0xD800 && cp <= 0xDBFF && end - p >= 6 && p[0] == '\\' && p[1] == 'u')
                            {
                                const char* back = p;
                                p += 2;
                                int lo = hex4();
                                if(lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                                else
                                {
                                    // a lone high surrogate; the next escape is read on its own
                                    p  = back;
                                    cp = 0xFFFD;
                                }
                            } else if(cp >= 0xD800 && cp <= 0xDFFF)
                            {
                                cp = 0xFFFD;
                            }
                            codec::append_utf8(out, (char32_t) cp);
                        }
                        break;
                    default: out += c; break;
                    }
                }
                if(p >= end) return false;
                p++;
                return true;
            }

            bool val(value& v, int depth)
            {
                if(depth > 200) return false;
                ws();
                if(p >= end) return false;
                char c = *p;
                if(c == '{')
                {
                    v.kind = value::object;
                    p++;
                    ws();
                    if(p < end && *p == '}')
                    {
                        p++;
                        return true;
                    }
                    for(;;)
                    {
                        ws();
                        std::string key;
                        if(!str(key)) return false;
                        ws();
                        if(p >= end || *p != ':') return false;
                        p++;
                        v.members.emplace_back(std::move(key), value());
                        if(!val(v.members.back().second, depth + 1)) return false;
                        ws();
                        if(p < end && *p == ',')
                        {
                            p++;
                            continue;
                        }
                        if(p < end && *p == '}')
                        {
                            p++;
                            return true;
                        }
                        return false;
                    }
                }
                if(c == '[')
                {
                    v.kind = value::array;
                    p++;
                    ws();
                    if(p < end && *p == ']')
                    {
                        p++;
                        return true;
                    }
                    for(;;)
                    {
                        v.items.emplace_back();
                        if(!val(v.items.back(), depth + 1)) return false;
                        ws();
                        if(p < end && *p == ',')
                        {
                            p++;
                            continue;
                        }
                        if(p < end && *p == ']')
                        {
                            p++;
                            return true;
                        }
                        return false;
                    }
                }
                if(c == '"')
                {
                    v.kind = value::string;
                    return str(v.s);
                }
                if(c == 't' && end - p >= 4 && !strncmp(p, "true", 4))
                {
                    v.kind = value::boolean;
                    v.b    = true;
                    p += 4;
                    return true;
                }
                if(c == 'f' && end - p >= 5 && !strncmp(p, "false", 5))
                {
                    v.kind = value::boolean;
                    v.b    = false;
                    p += 5;
                    return true;
                }
                if(c == 'n' && end - p >= 4 && !strncmp(p, "null", 4))
                {
                    v.kind = value::null;
                    p += 4;
                    return true;
                }
                // from_chars takes no '+' sign
                const char* start = p < end && *p == '+' ? p + 1 : p;
                auto [stop, err] = std::from_chars(start, end, v.n);
                if(err != std::errc() && err != std::errc::result_out_of_range) return false;
                v.kind = value::number;
                p      = stop;
                return true;
            }
        };

        // JavaScript's Number.prototype.toString: the shortest digits that read back the same, plain between 1e-6
        // and 1e21, an exponent ("1.5e+21", "1e-7") outside
        inline void put_number(std::string& out, double d)
        {
            if(!std::isfinite(d))
            {
                out += "null";
                return;
            }
            if(d == 0)
            {
                out += '0';
                return;
            }
            char   buf[64];
            double a    = std::fabs(d);
            bool   sci  = a >= 1e21 || a < 1e-6;
            auto   res  = std::to_chars(buf, buf + sizeof(buf), d, sci ? std::chars_format::scientific : std::chars_format::fixed);
            char*  last = res.ptr;
            if(sci)
            {
                // "1e-07" -> "1e-7"
                char* e = std::find(buf, last, 'e');
                if(e != last && e + 2 < last && e[2] == '0')
                {
                    char* digits = e + 2;
                    char* nz     = digits;
                    while(nz + 1 < last && *nz == '0') nz++;
                    last = std::copy(nz, last, digits);
                }
            }
            out.append(buf, last);
        }
    } // namespace detail

    // a parse error gives null
    inline value parse(std::string_view text)
    {
        value          v;
        detail::parser ps{text.data(), text.data() + text.size()};
        if(!ps.val(v, 0)) return value();
        return v;
    }

    // A JSON string literal; invalid UTF-8 becomes U+FFFD
    inline void quote(std::string& out, std::string_view s)
    {
        out += '"';
        const unsigned char* p   = (const unsigned char*) s.data();
        const unsigned char* end = p + s.size();
        while(p < end)
        {
            unsigned char c = *p;
            if(c < 0x80)
            {
                switch(c)
                {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if(c < 0x20)
                    {
                        out += "\\u00";
                        out += "0123456789abcdef"[c >> 4];
                        out += "0123456789abcdef"[c & 15];
                    } else
                    {
                        out += (char) c;
                    }
                }
                p++;
                continue;
            }
            int  len = c >= 0xF0 && c <= 0xF4 ? 4 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xC2 && c < 0xE0 ? 2 : 0;
            bool ok  = len > 0 && end - p >= len;
            for(int i = 1; ok && i < len; i++) ok = (p[i] & 0xC0) == 0x80;
            if(ok && len == 3 && c == 0xE0 && p[1] < 0xA0) ok = false;
            if(ok && len == 3 && c == 0xED && p[1] >= 0xA0) ok = false; // surrogates
            if(ok && len == 4 && c == 0xF0 && p[1] < 0x90) ok = false;
            if(ok && len == 4 && c == 0xF4 && p[1] >= 0x90) ok = false;
            if(ok)
            {
                out.append((const char*) p, len);
                p += len;
            } else
            {
                out += "\xEF\xBF\xBD";
                p++;
            }
        }
        out += '"';
    }

    inline std::string quote(std::string_view s)
    {
        std::string out;
        quote(out, s);
        return out;
    }

    inline void stringify(std::string& out, const value& v)
    {
        switch(v.kind)
        {
        case value::null: out += "null"; break;
        case value::boolean: out += v.b ? "true" : "false"; break;
        case value::number: detail::put_number(out, v.n); break;
        case value::string: quote(out, v.s); break;
        case value::array:
            out += '[';
            for(size_t i = 0; i < v.items.size(); i++)
            {
                if(i) out += ',';
                stringify(out, v.items[i]);
            }
            out += ']';
            break;
        case value::object:
            out += '{';
            for(size_t i = 0; i < v.members.size(); i++)
            {
                if(i) out += ',';
                quote(out, v.members[i].first);
                out += ':';
                stringify(out, v.members[i].second);
            }
            out += '}';
            break;
        }
    }

    inline std::string stringify(const value& v)
    {
        std::string out;
        stringify(out, v);
        return out;
    }

    // Writes JSON as it goes, into its own string or into one it is given:
    //   w.begin_object().prop("id", 1).key("list").begin_array().value("a").end_array().end_object();
    //   w.obj("ice").kv("state", "new").end_object();
    class writer
    {
        std::string       m_own;
        std::string*      m_out;
        std::vector<bool> m_first; // per open object/array: still empty
        bool              m_after_key = false;

        void sep()
        {
            if(m_after_key)
            {
                m_after_key = false;
                return;
            }
            if(!m_first.empty())
            {
                if(!m_first.back()) *m_out += ',';
                m_first.back() = false;
            }
        }

      public:
        writer() : m_out(&m_own) {}
        // appends to out, which must outlive the writer
        explicit writer(std::string& out) : m_out(&out) {}
        writer(const writer&)            = delete;
        writer& operator=(const writer&) = delete;

        writer& begin_object()
        {
            sep();
            *m_out += '{';
            m_first.push_back(true);
            return *this;
        }
        writer& end_object()
        {
            *m_out += '}';
            m_first.pop_back();
            return *this;
        }
        writer& begin_array()
        {
            sep();
            *m_out += '[';
            m_first.push_back(true);
            return *this;
        }
        writer& end_array()
        {
            *m_out += ']';
            m_first.pop_back();
            return *this;
        }
        // the next value belongs to this key
        writer& key(std::string_view k)
        {
            sep();
            quote(*m_out, k);
            *m_out += ':';
            m_after_key = true;
            return *this;
        }

        writer& value(std::string_view s)
        {
            sep();
            quote(*m_out, s);
            return *this;
        }
        writer& value(const std::string& s) { return value(std::string_view(s)); }
        writer& value(const char* s) { return value(std::string_view(s ? s : "")); }
        writer& value(bool b)
        {
            sep();
            *m_out += b ? "true" : "false";
            return *this;
        }
        writer& value(int n) { return value((long long) n); }
        writer& value(unsigned n) { return value((unsigned long long) n); }
        writer& value(long n) { return value((long long) n); }
        writer& value(unsigned long n) { return value((unsigned long long) n); }
        writer& value(long long n)
        {
            sep();
            *m_out += std::to_string(n);
            return *this;
        }
        writer& value(unsigned long long n)
        {
            sep();
            *m_out += std::to_string(n);
            return *this;
        }
        writer& value(double d)
        {
            sep();
            detail::put_number(*m_out, d);
            return *this;
        }
        writer& value(float f) { return value((double) f); }
        writer& null()
        {
            sep();
            *m_out += "null";
            return *this;
        }
        // already serialized JSON, "" as null
        writer& raw(std::string_view json)
        {
            sep();
            if(json.empty()) *m_out += "null";
            else *m_out += json;
            return *this;
        }

        // shorthands
        template <class T> writer& prop(std::string_view k, const T& v)
        {
            key(k);
            return value(v);
        }
        template <class T> writer& kv(std::string_view k, const T& v) { return prop(k, v); }
        writer& obj(std::string_view k) { return key(k).begin_object(); }
        writer& arr(std::string_view k) { return key(k).begin_array(); }
        writer& str(std::string_view s) { return value(s); }
        writer& num(double d) { return value(d); }
        writer& boolean(bool b) { return value(b); }

        const std::string& str() const { return *m_out; }
        std::string        take() { return std::move(*m_out); }
    };
} // namespace yurba::html::json

#endif // YURBA_HTML_JSON_H
