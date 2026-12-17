#include <cfloat>
#include <cstring>
#include "html.h"
#include "css_tokenizer.h"
#include "utf8_strings.h"

namespace yurba::html
{

    void css_parse_error(const std::string& /*msg*/)
    {
    }

    std::string css_token::ident() const
    {
        if(type != IDENT)
        {
            return "";
        }
        return name().starts_with("--") ? name() : lowcase(name());
    }

    char mirror(char c)
    {
        if(c == '{')
        {
            return '}';
        }
        if(c == '[')
        {
            return ']';
        }
        if(c == '(')
        {
            return ')';
        }
        return c;
    }

    std::string css_token::get_repr(bool insert_spaces) const
    {
        if(!is_component_value())
        {
            if(const std::string* text = value.repr()) return *text;
            // rebuild what consume_token didn't keep
            switch(type)
            {
            case NUMBER:
            case PERCENTAGE:
                return m_str; // source text, empty for tokens made by code
            case DIMENSION:
                return m_unit_pos ? m_str : std::string();
            case IDENT:
                return name();
            case HASH:
                return '#' + name();
            case AT_KEYWORD:
                return '@' + name();
            case FUNCTION:
                return name() + '(';
            default:
                return ch > 0 && ch < 0x80 ? std::string(1, static_cast<char>(ch)) : std::string();
            }
        }

        using html::get_repr;
        if(type == CV_FUNCTION)
        {
            return name() + '(' + get_repr(value, 0, -1, insert_spaces) + ')';
        }

        char opening_bracket = static_cast<char>(-type - 100);
        char closing_bracket = mirror(opening_bracket);
        return opening_bracket + get_repr(value, 0, -1, insert_spaces) + closing_bracket;
    }

    // css_token::get_repr() appended to out
    static void append_repr(std::string& out, const css_token& t, bool insert_spaces);

    static void append_reprs(std::string& out, const css_token_vector& tokens, int index, int count, bool insert_spaces)
    {
        size_t start = out.size();
        for(int i = index; i < index + count; i++)
        {
            append_repr(out, tokens[i], insert_spaces);
            if(insert_spaces) out += ' ';
        }
        if(insert_spaces && out.size() > start) out.pop_back();
    }

    static void append_repr(std::string& out, const css_token& t, bool insert_spaces)
    {
        if(t.type == CV_FUNCTION)
        {
            out += t.name();
            out += '(';
            append_reprs(out, t.value, 0, static_cast<int>(t.value.size()), insert_spaces);
            out += ')';
            return;
        }
        if(t.is_component_value())
        {
            char opening_bracket = static_cast<char>(-t.type - 100);
            out += opening_bracket;
            append_reprs(out, t.value, 0, static_cast<int>(t.value.size()), insert_spaces);
            out += mirror(opening_bracket);
            return;
        }
        if(const std::string* text = t.value.repr())
        {
            out += *text;
            return;
        }
        switch(t.type)
        {
        case IDENT:
            out += t.name();
            return;
        case HASH:
            out += '#';
            out += t.name();
            return;
        case AT_KEYWORD:
            out += '@';
            out += t.name();
            return;
        case FUNCTION:
            out += t.name();
            out += '(';
            return;
        default:
            out += t.get_repr(insert_spaces);
            return;
        }
    }

    bool same_repr(const css_token_vector& a, const css_token_vector& b)
    {
        if(a.size() != b.size()) return false;
        for(size_t i = 0; i < a.size(); i++)
        {
            const css_token& x = a[i];
            const css_token& y = b[i];
            if(x.identical(y)) continue;
            if(x.type != y.type) return false;
            // functions and blocks are their name or brackets around their children's text (append_repr)
            if(x.is_component_value())
            {
                if(x.type == CV_FUNCTION && x.name() != y.name()) return false;
                if(!same_repr(x.value, y.value)) return false;
                continue;
            }
            if(x.get_repr() != y.get_repr()) return false;
        }
        return true;
    }

    std::string get_repr(const css_token_vector& tokens, int index, int count, bool insert_spaces)
    {
        if(count == -1)
        {
            count = static_cast<int>(tokens.size()) - index;
        }
        std::string str;
        append_reprs(str, tokens, index, count, insert_spaces);
        return str;
    }

    namespace
    {
        bool is_delim(const css_token& t, char c)
        {
            return t.ch == c;
        }
        bool ident_like(const css_token& t)
        {
            return t.type == IDENT || t.type == FUNCTION || t.type == CV_FUNCTION || t.type == URL || t.type == BAD_URL;
        }
        bool numeric(const css_token& t)
        {
            return t.type == NUMBER || t.type == PERCENTAGE || t.type == DIMENSION;
        }
        // CSS Syntax 3 "Serialization": these need a comment between them or they'd merge into one token
        bool runs_together(const css_token& a, const css_token& b)
        {
            const bool word = ident_like(b) || is_delim(b, '-') || numeric(b) || b.type == CDC;
            switch(a.type)
            {
            case IDENT: return word || b.type == ROUND_BLOCK;
            case AT_KEYWORD:
            case HASH:
            case DIMENSION: return word;
            case NUMBER: return word || is_delim(b, '%');
            default: break;
            }
            if(is_delim(a, '#') || is_delim(a, '-')) return word;
            if(is_delim(a, '@')) return ident_like(b) || is_delim(b, '-') || b.type == CDC;
            if(is_delim(a, '.') || is_delim(a, '+')) return numeric(b);
            if(is_delim(a, '/')) return is_delim(b, '*');
            return is_delim(a, '\\');
        }
        // starts and ends with the same unescaped quote
        bool closed_string(const std::string& text)
        {
            if(text.size() < 2 || (text[0] != '"' && text[0] != '\'') || text.back() != text[0]) return false;
            size_t slashes = 0;
            for(size_t i = text.size() - 1; i > 0 && text[i - 1] == '\\'; i--) slashes++;
            return slashes % 2 == 0;
        }
        void escape_into(std::string& out, const std::string& s, bool url)
        {
            for(unsigned char ch : s)
            {
                if(ch == '"' || ch == '\\' || (url && (ch == '\'' || ch == '(' || ch == ')' || ch == ' ')))
                {
                    out += '\\';
                    out += static_cast<char>(ch);
                } else if(ch < 0x20 || ch == 0x7F)
                {
                    char hex[8];
                    snprintf(hex, sizeof hex, "\\%x ", ch);
                    out += hex;
                } else
                {
                    out += static_cast<char>(ch);
                }
            }
        }
        void reparse_repr_into(std::string& out, const css_token* first, const css_token* last)
        {
            const css_token* prev = nullptr;
            for(const css_token* p = first; p != last; p++)
            {
                const css_token& t = *p;
                if(prev && prev->type != WHITESPACE && t.type != WHITESPACE && runs_together(*prev, t)) out += "/**/";
                prev = &t;
                switch(t.type)
                {
                case CV_FUNCTION:
                    out += t.name();
                    out += '(';
                    reparse_repr_into(out, t.value.get().data(), t.value.get().data() + t.value.size());
                    out += ')';
                    break;
                case CURLY_BLOCK:
                case ROUND_BLOCK:
                case SQUARE_BLOCK:
                {
                    char open = static_cast<char>(-t.type - 100);
                    out += open;
                    reparse_repr_into(out, t.value.get().data(), t.value.get().data() + t.value.size());
                    out += mirror(open);
                    break;
                }
                case STRING:
                {
                    std::string text = t.get_repr();
                    if(closed_string(text))
                    {
                        out += text;
                    } else
                    {
                        out += '"';
                        escape_into(out, t.str(), false);
                        out += '"';
                    }
                    break;
                }
                case BAD_STRING: out += "\"\n"; break; // a newline keeps it a bad string
                case URL:
                {
                    std::string text = t.get_repr();
                    if(text.size() > 4 && text.back() == ')' && text[text.size() - 2] != '\\')
                    {
                        out += text;
                    } else
                    {
                        out += "url(";
                        escape_into(out, t.str(), true);
                        out += ')';
                    }
                    break;
                }
                case BAD_URL: out += "url(a b)"; break; // still a bad url
                default: append_repr(out, t, false); break;
                }
            }
        }
    } // namespace

    std::string reparse_repr(const css_token_vector& tokens)
    {
        std::string out;
        reparse_repr_into(out, tokens.data(), tokens.data() + tokens.size());
        return out;
    }

    void append_reparse_repr(std::string& out, const css_token_vector& tokens)
    {
        reparse_repr_into(out, tokens.data(), tokens.data() + tokens.size());
    }

    void append_reparse_repr(std::string& out, const css_token* first, const css_token* last)
    {
        reparse_repr_into(out, first, last);
    }

    bool css_tokenizer::is_whitespace(int ch)
    {
        // \r and \f were already turned into \n
        return ch == '\n' || ch == '\t' || ch == ' ';
    }

    bool css_tokenizer::is_non_printable_code_point(int ch)
    {
        return (ch >= 0 && ch <= 8) || ch == 0xB || (ch >= 0xE && ch <= 0x1F) || ch == 0x7F;
    }

    bool css_tokenizer::is_ident_start_code_point(int ch)
    {
        return is_letter(ch) || ch >= 0x80 || ch == '_';
    }

    bool css_tokenizer::is_ident_code_point(int ch)
    {
        return is_ident_start_code_point(ch) || is_digit(ch) || ch == '-';
    }

    int css_tokenizer::consume_char()
    {
        // index doesn't advance past a NUL
        int c = static_cast<unsigned char>(str[index]);
        if(c < 0x80)
        {
            if(c) index++;
            return current_char = c;
        }
        return current_char = read_utf8_char(str, index);
    }

    void css_tokenizer::unconsume_char()
    {
        if(current_char == 0)
        {
            return;
        }

        prev_utf8_char(str, index);
    }

    // the character at i, moving i past it (not past a NUL)
    static inline int char_at(const std::string& str, int& i)
    {
        int c = static_cast<unsigned char>(str[i]);
        if(c < 0x80)
        {
            if(c) i++;
            return c;
        }
        return static_cast<int>(read_utf8_char(str, i));
    }

    int css_tokenizer::peek_char()
    {
        int i = index;
        return char_at(str, i);
    }

    css_tokenizer::three_chars css_tokenizer::peek_chars()
    {
        three_chars chars = {};
        int         i     = index;

        chars._1 = char_at(str, i);
        chars._2 = char_at(str, i);
        chars._3 = char_at(str, i);
        return chars;
    }

    void css_tokenizer::consume_comments()
    {
        while(true)
        {
            if(str[index] == '/' && str[index + 1] == '*')
            {
                int i = static_cast<int>(str.find("*/", index + 2));

                if(i != -1)
                {
                    index = i + 2;
                } else
                {
                    index = static_cast<int>(str.size());
                    css_parse_error("eof in comment");
                    break;
                }
            } else
            {
                break;
            }
        }
    }

    // the backslash is already consumed and isn't followed by a newline
    int css_tokenizer::consume_escaped_code_point()
    {
        int ch = consume_char();

        if(is_hex_digit(ch))
        {
            int number = digit_value(ch);
            int max = 5;
            while(max-- > 0 && is_hex_digit(str[index]))
            {
                ch     = consume_char();
                number = number * 16 + digit_value(ch);
            }
            if(is_whitespace(str[index]))
            {
                consume_char();
            }
            if(number == 0 || is_surrogate(number) || number > 0x10FFFF)
            {
                return 0xFFFD;
            }
            return number;
        }
        if(ch == 0) // EOF
        {
            css_parse_error("eof in escaped codepoint");
            return 0xFFFD;
        }
        return ch;
    }

    css_token css_tokenizer::consume_string_token(int ending_code_point)
    {
        css_token token(STRING);

        while(true)
        {
            int ch = consume_char();
            switch(ch)
            {
            case 0: // EOF
                css_parse_error("eof in string");
                return token;
            case '\n':
                css_parse_error("newline in string");
                unconsume_char();
                return {BAD_STRING};
            case '\\':
                if(str[index] == 0)
                {
                    break;
                }
                else if(str[index] == '\n')
                {
                    index++;
                }
                else
                {
                    append_char(token.str(), consume_escaped_code_point());
                }
                break;
            default:
                if(ch == ending_code_point)
                {
                    return token;
                } else
                {
                    append_char(token.str(), ch);
                }
                break;
            }
        }
    }

    bool css_tokenizer::would_start_ident_sequence(three_chars chars)
    {
        int c1 = chars._1;
        int c2 = chars._2;
        int c3 = chars._3;

        if(c1 == '-')
        {
            return is_ident_start_code_point(c2) || c2 == '-' || (c2 == '\\' && c3 != '\n');
        }
        if(is_ident_start_code_point(c1))
        {
            return true;
        }
        if(c1 == '\\')
        {
            return c2 != '\n';
        }
        return false;
    }

    std::string css_tokenizer::consume_ident_sequence()
    {
        std::string result;

        while(true)
        {
            // a run of ASCII name characters at once
            const char* p     = str.data() + index;
            const char* start = p;
            while(true)
            {
                char c = *p;
                if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') p++;
                else break;
            }
            if(p != start)
            {
                result.append(start, p);
                index += static_cast<int>(p - start);
            }

            int ch = consume_char();

            if(is_ident_code_point(ch))
            {
                append_char(result, ch);
            }

            else if(ch == '\\' && str[index] != '\n')
            {
                append_char(result, consume_escaped_code_point());
            }

            else
            {
                unconsume_char();
                return result;
            }
        }
    }

    bool css_tokenizer::would_start_a_number(int x, int y, int z)
    {
        if(x == '+' || x == '-')
        {
            if(is_digit(y))
            {
                return true;
            }
            if(y == '.' && is_digit(z))
            {
                return true;
            }
            return false;
        }
        if(x == '.')
        {
            return is_digit(y);
        }
        return is_digit(x);
    }

    double css_tokenizer::convert_string_to_number(const std::string& str)
    {
        const char* p = str.c_str();

        // sign s, integer i, fraction f of d digits, exponent sign t, exponent e

        double s = 1;
        if(*p == '-')
        {
            s = -1, p++;
        } else if(*p == '+')
        {
            p++;
        }

        double i = 0;
        while(is_digit(*p))
        {
            i = i * 10 + digit_value(*p++);
        }

        if(*p == '.')
        {
            p++;
        }

        // more digits can't change a double but would overflow f
        double f = 0;
        double d = 0;
        while(is_digit(*p))
        {
            if(d < 300)
            {
                f = f * 10 + digit_value(*p), d++;
            }
            p++;
        }

        if(*p == 'e' || *p == 'E')
        {
            p++;
        }

        double t = 1;
        if(*p == '-')
        {
            t = -1, p++;
        } else if(*p == '+')
        {
            p++;
        }

        double e = 0;
        while(is_digit(*p))
        {
            e = e * 10 + digit_value(*p++);
        }

        return s * (i + f * pow(10, -d)) * pow(10, t * e);
    }

    double css_tokenizer::consume_number(css_number_type& type)
    {
        type = css_number_integer;
        std::string repr;

        if(is_one_of(str[index], '+', '-'))
        {
            append_char(repr, str[index++]);
        }

        while(is_digit(str[index]))
        {
            append_char(repr, str[index++]);
        }

        if(str[index] == '.' && is_digit(str[index + 1]))
        {
            append_char(repr, str[index++]);
            append_char(repr, str[index++]);
            type = css_number_number;
            while(is_digit(str[index]))
            {
                append_char(repr, str[index++]);
            }
        }

        bool signed_exponent = lowcase(str[index]) == 'e' && is_one_of(str[index + 1], '+', '-') && is_digit(str[index + 2]);
        bool plain_exponent  = lowcase(str[index]) == 'e' && is_digit(str[index + 1]);

        if(signed_exponent || plain_exponent)
        {
            append_char(repr, str[index++]);
            append_char(repr, str[index++]);
            if(signed_exponent)
            {
                append_char(repr, str[index++]);
            }
            type = css_number_number;
            while(is_digit(str[index]))
            {
                append_char(repr, str[index++]);
            }
        }

        return convert_string_to_number(repr);
    }

    css_token css_tokenizer::consume_numeric_token()
    {
        css_number_type type;

        double value = consume_number(type);
        // 0e999 is NaN, 1e39 overflows a float
        if(value != value) value = 0;
        else if(value > FLT_MAX) value = FLT_MAX;
        else if(value < -FLT_MAX) value = -FLT_MAX;
        auto number = static_cast<float>(value);

        if(would_start_ident_sequence(peek_chars()))
        {
            css_token token(DIMENSION, number, type);

            token.name() = consume_ident_sequence(); // the unit

            return token;
        }

        if(str[index] == '%')
        {
            index++;
            return {PERCENTAGE, number};
        }

        return {NUMBER, number, type};
    }

    void css_tokenizer::consume_remnants_of_bad_url()
    {
        while(true)
        {
            int ch = consume_char();
            if(ch == ')' || ch == 0)
            {
                return;
            }
            if(ch == '\\' && str[index] != '\n')
            {
                consume_escaped_code_point();
            }
        }
    }

    css_token css_tokenizer::consume_url_token()
    {
        css_token token(URL);

        while(is_whitespace(str[index]))
        {
            index++;
        }

        while(true)
        {
            int ch = consume_char();
            switch(ch)
            {
            case ')':
                return token;

            case 0: // EOF
                css_parse_error("eof in unquoted url");
                return token;

            case '\n':
            case '\t':
            case ' ':
                while(is_whitespace(str[index]))
                {
                    index++;
                }
                if(str[index] == ')' || str[index] == 0)
                {
                    if(str[index] == 0)
                    {
                        css_parse_error("eof in unquoted url");
                    } else
                    {
                        index++;
                    }
                    return token;
                }
                consume_remnants_of_bad_url();
                return {BAD_URL};

            case '"':
            case '\'':
            case '(':
            bad_url:
                css_parse_error("invalid char in unquoted url");
                consume_remnants_of_bad_url();
                return {BAD_URL};

            case '\\':
                if(str[index] != '\n')
                {
                    append_char(token.str(), consume_escaped_code_point());
                }
                else
                {
                    css_parse_error("escaped newline in unquoted url");
                    consume_remnants_of_bad_url();
                    return {BAD_URL};
                }
                break;

            default:
                if(is_non_printable_code_point(ch))
                {
                    goto bad_url;
                } else
                {
                    append_char(token.str(), ch);
                }
                break;
            }
        }
    }

    css_token css_tokenizer::consume_ident_like_token()
    {
        auto string = consume_ident_sequence();

        if(str[index] == '(' && string.size() == 3 && lowcase(string[0]) == 'u' && lowcase(string[1]) == 'r' &&
           lowcase(string[2]) == 'l')
        {
            index++;

            while(is_whitespace(str[index]))
            {
                index++;
            }

            if(is_one_of(str[index], '"', '\''))
            {
                // keep one whitespace token before the string, as the spec does
                if(is_whitespace(str[index - 1]))
                {
                    index--;
                }
                return {FUNCTION, std::move(string)};
            }
            return consume_url_token();
        }

        if(str[index] == '(')
        {
            index++;
            return {FUNCTION, std::move(string)};
        }

        return {IDENT, std::move(string)};
    }

    css_token css_tokenizer::read_token()
    {
        int         ch   = consume_char();
        three_chars next = {};

        switch(ch)
        {
        case '\n':
        case '\t':
        case ' ':
            while(is_whitespace(str[index]))
            {
                index++;
            }
            return css_token(WHITESPACE);

        case '"':
        case '\'':
            return consume_string_token(ch);

        case '#':
            if(is_ident_code_point(peek_char()) || (str[index] == '\\' && str[index + 1] != '\n'))
            {
                css_token token(HASH);
                token.hash_type = would_start_ident_sequence(peek_chars()) ? css_hash_id : css_hash_unrestricted;
                token.name()    = consume_ident_sequence();
                return token;
            }
            return css_token(css_token_type(ch));

        case '+':
        case '.':
            next = peek_chars();
            if(would_start_a_number(ch, next._1, next._2))
            {
                unconsume_char();
                return consume_numeric_token();
            }
            return css_token(css_token_type(ch));

        case '-':
            next = peek_chars();
            if(would_start_a_number(ch, next._1, next._2))
            {
                unconsume_char();
                return consume_numeric_token();
            }
            if(next._1 == '-' && next._2 == '>')
            {
                index += 2;
                return css_token(CDC);
            }
            if(would_start_ident_sequence({ch, next._1, next._2}))
            {
                unconsume_char();
                return consume_ident_like_token();
            }
            return css_token(css_token_type(ch));

        case '<':
            if(match(str, index, "!--"))
            {
                index += 3;
                return css_token(CDO);
            }
            return css_token(css_token_type(ch));

        case '@':
            if(would_start_ident_sequence(peek_chars()))
            {
                css_token token(AT_KEYWORD);
                token.name() = consume_ident_sequence();
                return token;
            }
            return css_token(css_token_type(ch));

        case '\\':
            if(str[index] != '\n')
            {
                unconsume_char();
                return consume_ident_like_token();
            }
            css_parse_error("escaped newline outside a string");
            return css_token(css_token_type(ch));

        case 0: // EOF
            return css_token(_EOF);

        default:
            if(is_digit(ch))
            {
                unconsume_char();
                return consume_numeric_token();
            }
            if(is_ident_start_code_point(ch))
            {
                unconsume_char();
                return consume_ident_like_token();
            }
            return css_token(css_token_type(ch));
        }
    }

    css_token css_tokenizer::consume_token()
    {
        consume_comments();

        int       start = index;
        css_token token = read_token();

        // keep the source text only when get_repr() can't rebuild it
        size_t      len    = index - start;
        const char* text   = str.data() + start;
        auto        equals = [&](const char* prefix, const std::string& name, const char* suffix) {
            size_t p = strlen(prefix), s = strlen(suffix);
            return len == p + name.size() + s && memcmp(text, prefix, p) == 0 && memcmp(text + p, name.data(), name.size()) == 0 &&
                   memcmp(text + p + name.size(), suffix, s) == 0;
        };
        bool same = false;
        switch(token.type)
        {
        case IDENT:
            same = equals("", token.name(), "");
            break;
        case HASH:
            same = equals("#", token.name(), "");
            break;
        case AT_KEYWORD:
            same = equals("@", token.name(), "");
            break;
        case FUNCTION:
            same = equals("", token.name(), "(");
            break;
        default:
            same = token.ch > 0 && token.ch < 0x80 && len == 1 && text[0] == static_cast<char>(token.ch);
            break;
        }
        if(!same) token.set_source_text(text, len);
        return token;
    }

    void css_token::set_source_text(const char* text, size_t len)
    {
        if(type == NUMBER || type == PERCENTAGE)
        {
            m_str.assign(text, len);
            return;
        }
        if(type == DIMENSION && !m_unit_pos && len > m_str.size() && len - m_str.size() < 0xFFFF &&
           memcmp(text + len - m_str.size(), m_str.data(), m_str.size()) == 0)
        {
            m_unit_pos = static_cast<uint16_t>(len - m_str.size());
            m_str.assign(text, len);
            return;
        }
        value.set_repr(text, len);
    }

    css_token_vector css_tokenizer::tokenize()
    {
        css_token_vector tokens;
        tokens.reserve(str.size() / 4 + 4);
        while(true)
        {
            css_token token = consume_token();
            if(token.type == EOF)
            {
                break;
            }
            tokens.push_back(std::move(token));
        }
        return tokens;
    }

} // namespace yurba::html
