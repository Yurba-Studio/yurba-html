#include "encodings.h"
#include "html.h"
#include "css_parser.h"

namespace yurba::html
{

    void filter_code_points(std::string& input)
    {
        const char* xFFFD = "\xEF\xBF\xBD";

        bool clean = true;
        for(char c : input)
        {
            if(c == '\r' || c == '\f' || c == 0)
            {
                clean = false;
                break;
            }
        }
        if(clean) return;

        size_t null_count = std::count(input.begin(), input.end(), 0);

        std::string result(input.size() + 2 * null_count, 0);

        for(int i = 0, j = 0; i < static_cast<int>(input.size()); i++)
        {
            switch(input[i])
            {
            case '\r':
                result[j++] = '\n';
                if(i + 1 < static_cast<int>(input.size()) && input[i + 1] == '\n')
                {
                    i++;
                }
                break;
            case '\f':
                result[j++] = '\n';
                break;
            case 0:
                memcpy(&result[j], xFFFD, 3);
                j += 3;
                break;
            default:
                result[j++] = input[i];
            }
        }

        result.resize(strlen(result.c_str()));
        input.swap(result);
    }

    static bool is_plain_utf8(const std::string& s)
    {
        const auto* p   = reinterpret_cast<const unsigned char*>(s.data());
        const auto* end = p + s.size();
        if(s.size() >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) return false;
        while(p < end)
        {
            unsigned char c = *p;
            if(c < 0x80)
            {
                p++;
                continue;
            }
            int           len;
            unsigned char lo = 0x80, hi = 0xBF;
            if(c >= 0xC2 && c <= 0xDF) len = 2;
            else if(c >= 0xE0 && c <= 0xEF)
            {
                len = 3;
                if(c == 0xE0) lo = 0xA0;
                if(c == 0xED) hi = 0x9F;
            } else if(c >= 0xF0 && c <= 0xF4)
            {
                len = 4;
                if(c == 0xF0) lo = 0x90;
                if(c == 0xF4) hi = 0x8F;
            } else
                return false;
            if(end - p < len) return false;
            if(p[1] < lo || p[1] > hi) return false;
            for(int i = 2; i < len; i++)
            {
                if(p[i] < 0x80 || p[i] > 0xBF) return false;
            }
            p += len;
        }
        return true;
    }

    static const size_t kLargeSize = 50;
    static void         remove_whitespace_large(css_token_vector& tokens, const keep_whitespace_fn& keep_whitespace);
    static void         remove_whitespace_small(css_token_vector& tokens, const keep_whitespace_fn& keep_whitespace);

    void remove_whitespace_large(css_token_vector& tokens, const keep_whitespace_fn& keep_whitespace)
    {
        std::vector<int> keep_idx;
        keep_idx.reserve(tokens.size());
        for(int i = 0; i < static_cast<int>(tokens.size()); ++i)
        {
            auto& tok  = tokens[i];
            bool  keep = true;
            if(tok.type == ' ')
            {
                const auto& left  = i > 0 ? tokens[i - 1] : css_token();
                const auto& right = at(tokens, i + 1);
                keep              = keep_whitespace && keep_whitespace(left, right);
            } else if(tok.is_component_value())
            {
                if(tok.value.size() > kLargeSize)
                {
                    remove_whitespace_large(tok.value.vec(), keep_whitespace);
                } else if(!tok.value.empty())
                {
                    remove_whitespace_small(tok.value.vec(), keep_whitespace);
                }
            }
            if(keep)
            {
                keep_idx.push_back(i);
            }
        }

        if(keep_idx.size() == tokens.size())
        {
            return;
        }
        css_token_vector tmp;
        tmp.reserve(keep_idx.size());
        for(auto idx : keep_idx)
        {
            tmp.push_back(std::move(tokens[idx]));
        }
        tokens.swap(tmp);
    }

    void remove_whitespace_small(css_token_vector& tokens, const keep_whitespace_fn& keep_whitespace)
    {
        for(int i = 0; i < static_cast<int>(tokens.size()); i++)
        {
            auto& tok = tokens[i];
            if(tok.type == ' ')
            {
                const auto& left  = i > 0 ? tokens[i - 1] : css_token();
                const auto& right = at(tokens, i + 1);
                bool        keep  = keep_whitespace && keep_whitespace(left, right);
                if(!keep)
                {
                    remove(tokens, i), i--;
                }
            } else if(tok.is_component_value())
            {
                if(tok.value.size() > kLargeSize)
                {
                    remove_whitespace_large(tok.value.vec(), keep_whitespace);
                } else if(!tok.value.empty())
                {
                    remove_whitespace_small(tok.value.vec(), keep_whitespace);
                }
            }
        }
    }

    void remove_whitespace(css_token_vector& tokens, const keep_whitespace_fn& keep_whitespace)
    {
        if(tokens.size() > kLargeSize)
        {
            remove_whitespace_large(tokens, keep_whitespace);
        } else
        {
            remove_whitespace_small(tokens, keep_whitespace);
        }
    }

    void componentize(css_token_vector& tokens)
    {
        css_parser       parser(std::move(tokens));
        css_token_vector result;
        while(true)
        {
            css_token tok = parser.consume_component_value();
            if(tok.type == EOF)
            {
                break;
            }
            result.push_back(std::move(tok));
        }
        tokens = std::move(result);
    }

    css_token_vector normalize(css_token_vector input, int options, const keep_whitespace_fn& keep_whitespace)
    {
        if(options & f_componentize)
        {
            componentize(input);
        }
        if(options & f_remove_whitespace)
        {
            remove_whitespace(input, keep_whitespace);
        }
        return input;
    }
    css_token_vector normalize(std::string input, int options, const keep_whitespace_fn& keep_whitespace)
    {
        filter_code_points(input);
        auto tokens = tokenize(std::move(input));
        return normalize(std::move(tokens), options, keep_whitespace);
    }

    raw_rule::vector css_parser::parse_stylesheet(const std::string& input, bool top_level)
    {
        std::string text = is_plain_utf8(input) ? input : decode(input, encoding::utf_8);
        filter_code_points(text);
        css_tokenizer tokenizer(std::move(text));
        css_parser    parser;
        parser.m_source = &tokenizer;
        return parser.consume_list_of_rules(top_level);
    }
    raw_rule::vector css_parser::parse_stylesheet(const css_token_vector& input, bool top_level)
    {
        return css_parser(input).consume_list_of_rules(top_level);
    }
    raw_rule::vector css_parser::parse_stylesheet(css_token_vector&& input, bool top_level)
    {
        return css_parser(std::move(input)).consume_list_of_rules(top_level);
    }

    // m_tokens is used up: the next ones from the source, keeping the last for a reconsume (m_index--)
    bool css_parser::pull()
    {
        if(!m_source) return false;
        if(m_tokens.size() > 1)
        {
            m_tokens.front() = std::move(m_tokens.back());
            m_tokens.erase(m_tokens.begin() + 1, m_tokens.end());
            m_index = 1;
        }
        if(m_tokens.capacity() < 257) m_tokens.reserve(257);
        for(int i = 0; i < 256; i++)
        {
            css_token token = m_source->next();
            if(token.type == EOF)
            {
                m_source = nullptr;
                break;
            }
            m_tokens.push_back(std::move(token));
        }
        return m_index < static_cast<int>(m_tokens.size());
    }

    // the values pushed since from, in a vector of their own; they leave the stack
    css_token_vector css_parser::take_stack(size_t from)
    {
        css_token_vector out;
        if(from == m_stack.size()) return out;
        out.reserve(m_stack.size() - from);
        for(size_t i = from; i < m_stack.size(); i++) out.push_back(std::move(m_stack[i]));
        m_stack.erase(m_stack.begin() + static_cast<std::ptrdiff_t>(from), m_stack.end());
        return out;
    }

    // A declaration as pack_declarations() writes it: '!' or ' ', the name, NUL, the value trimmed, NUL
    void css_parser::append_packed(std::string& out, const std::string& name, const css_token* first, const css_token* last,
                                   bool important)
    {
        out += important ? '!' : ' ';
        out += name;
        out += '\0';
        const size_t at = out.size();
        append_reparse_repr(out, first, last);
        size_t text = out.find_first_not_of(whitespace, at);
        if(text == std::string::npos)
        {
            out.resize(at);
        } else
        {
            out.resize(out.find_last_not_of(whitespace) + 1);
            if(text > at) out.erase(at, text - at);
        }
        out += '\0';
    }

    // The declaration whose name next_token() just returned, packed from the tokens in place; false (nothing read) if
    // they are not component values, which the general path consumes
    bool css_parser::pack_declaration(std::string& out)
    {
        const int size = static_cast<int>(m_tokens.size());
        int       end  = m_index;
        while(end < size && m_tokens[end].type != ';')
        {
            int t = m_tokens[end].type;
            if(t == '{' || t == '(' || t == '[' || t == FUNCTION) return false;
            end++;
        }
        const std::string& name = m_tokens[m_index - 1].name();
        int                i    = m_index;
        while(i < end && m_tokens[i].type == WHITESPACE) i++;
        if(i == end || m_tokens[i].ch != ':')
        {
            css_parse_error("consume_declaration: ':' not found");
            m_index = end;
            return true;
        }
        i++;
        int b = i, e = end;
        while(b < e && m_tokens[b].type == WHITESPACE) b++;
        while(e > b && m_tokens[e - 1].type == WHITESPACE) e--;
        bool important = false;
        if(e - b >= 2 && m_tokens[e - 1].ident() == "important" && m_tokens[e - 2].ch == '!')
        {
            important = true;
            e -= 2;
            while(b < e && m_tokens[b].type == WHITESPACE) b++;
            while(e > b && m_tokens[e - 1].type == WHITESPACE) e--;
        }
        m_index = end;
        if(name.empty()) return true;
        append_packed(out, name, m_tokens.data() + b, m_tokens.data() + e, important);
        return true;
    }

    // by reference: a block token holds the whole block
    const css_token& css_parser::next_token()
    {
        static const css_token eof(css_token_type(EOF));
        if(m_index == static_cast<int>(m_tokens.size()) && !pull())
        {
            return eof;
        }
        return m_tokens[m_index++];
    }

    css_token css_parser::take_token(const css_token& token)
    {
        if(m_index > 0 && &token == &m_tokens[m_index - 1]) return std::move(m_tokens[m_index - 1]);
        return token;
    }

    const css_token& css_parser::peek_token()
    {
        static const css_token eof(css_token_type(EOF));
        if(m_index == static_cast<int>(m_tokens.size()) && !pull())
        {
            return eof;
        }
        return m_tokens[m_index];
    }

    raw_rule::vector css_parser::consume_list_of_rules(bool top_level)
    {
        raw_rule::vector rules;
        raw_rule::ptr    rule;

        while(true)
        {
            const css_token& token = next_token();

            switch(token.type)
            {
            case WHITESPACE:
                break;

            case EOF:
                return rules;

            case CDO:
            case CDC:
                if(top_level)
                {
                    break;
                }

                m_index--;
                rule = consume_qualified_rule();
                if(rule)
                {
                    rules.push_back(rule);
                }
                break;

            case AT_KEYWORD:
                m_index--;
                rule = consume_at_rule();
                if(rule)
                {
                    rules.push_back(rule);
                }
                break;

            default:
                m_index--;
                rule = consume_qualified_rule();
                if(rule)
                {
                    rules.push_back(rule);
                }
                break;
            }
        }
    }

    // nested: inside a style block, where ';' ends the rule unconsumed
    raw_rule::ptr css_parser::consume_qualified_rule(bool nested)
    {
        raw_rule::ptr rule = std::make_shared<raw_rule>(raw_rule::qualified);
        const size_t  base = m_stack.size();

        while(true)
        {
            const css_token& token = next_token();

            switch(token.type)
            {
            case EOF:
                css_parse_error("eof in qualified rule");
                take_stack(base);
                return nullptr;
            case ';':
                if(nested)
                {
                    m_index--;
                    css_parse_error("';' in a nested qualified rule");
                    take_stack(base);
                    return nullptr;
                }
                m_index--;
                m_stack.push_back(consume_component_value());
                break;
            case '{':
                rule->prelude = take_stack(base);
                rule->block   = consume_simple_block('{');
                return rule;
            case CURLY_BLOCK:
                rule->prelude = take_stack(base);
                rule->block   = std::move(m_tokens[m_index - 1]);
                return rule;
            default:
                m_index--;
                m_stack.push_back(consume_component_value());
            }
        }
    }

    raw_rule::ptr css_parser::consume_at_rule()
    {
        raw_rule::ptr rule = std::make_shared<raw_rule>(raw_rule::at, next_token().str());
        const size_t  base = m_stack.size();

        while(true)
        {
            const css_token& token = next_token();

            switch(token.type)
            {
            case ';':
                rule->prelude = take_stack(base);
                return rule;
            case EOF:
                css_parse_error("eof in at-rule");
                rule->prelude = take_stack(base);
                return rule;
            case '{':
                rule->prelude = take_stack(base);
                rule->block   = consume_simple_block('{');
                return rule;
            case CURLY_BLOCK:
                rule->prelude = take_stack(base);
                rule->block   = std::move(m_tokens[m_index - 1]);
                return rule;
            default:
                m_index--;
                m_stack.push_back(consume_component_value());
            }
        }
    }

    char mirror(char c);

    css_token css_parser::skip_nested(char closing)
    {
        std::string closers(1, closing);
        while(!closers.empty())
        {
            const css_token& token = next_token();
            if(token.type == EOF) break;
            if(token.type == closers.back()) closers.pop_back();
            else if(token.type == '{' || token.type == '[' || token.type == '(') closers += mirror(static_cast<char>(token.ch));
            else if(token.type == FUNCTION) closers += ')';
        }
        css_parse_error("blocks nested too deep");
        return css_token(BAD_STRING);
    }

    namespace
    {
        struct nesting_guard
        {
            int& depth;
            explicit nesting_guard(int& d) :
                depth(d)
            {
                depth++;
            }
            ~nesting_guard() { depth--; }
        };
    } // namespace

    css_token css_parser::consume_simple_block(char opening_bracket)
    {
        char closing_bracket = mirror(opening_bracket);
        if(m_depth >= css_max_nesting)
        {
            return skip_nested(closing_bracket);
        }
        nesting_guard guard(m_depth);

        auto         block_type = css_token_type(-100 - opening_bracket);
        css_token    block(block_type);
        const size_t base = m_stack.size();

        while(true)
        {
            const css_token& token = next_token();

            if(token.type == closing_bracket)
            {
                block.value = take_stack(base);
                return block;
            }
            if(token.type == EOF)
            {
                css_parse_error("eof in simple block");
                block.value = take_stack(base);
                return block;
            }
            m_index--;
            m_stack.push_back(consume_component_value());
        }
    }

    css_token css_parser::consume_component_value()
    {
        const css_token& token = next_token();

        switch(token.type)
        {
        case '{':
        case '[':
        case '(':
            return consume_simple_block(static_cast<char>(token.ch));

        case FUNCTION:
            return consume_function(token.name());

        default:
            return take_token(token);
        }
    }

    css_token css_parser::consume_function(const std::string& name)
    {
        if(m_depth >= css_max_nesting)
        {
            return skip_nested(')');
        }
        nesting_guard guard(m_depth);

        css_token    function(CV_FUNCTION, name);
        const size_t base = m_stack.size();

        while(true)
        {
            const css_token& token = next_token();

            switch(token.type)
            {
            case ')':
                function.value = take_stack(base);
                return function;

            case EOF:
                css_parse_error("eof in function");
                function.value = take_stack(base);
                return function;

            default:
                m_index--;
                m_stack.push_back(consume_component_value());
            }
        }
    }

    void trim_whitespace(css_token_vector& tokens)
    {
        while(at(tokens, 0).type == ' ')
        {
            remove(tokens, 0);
        }
        while(at(tokens, -1).type == ' ')
        {
            remove(tokens, -1);
        }
    }

    // the next token is an IDENT
    raw_declaration css_parser::consume_declaration()
    {
        const css_token& token = next_token();
        raw_declaration  decl  = {token.name(), {}};
        auto&           value = decl.value;

        while(peek_token().type == ' ')
        {
            next_token();
        }

        if(peek_token().ch != ':')
        {
            css_parse_error("consume_declaration: ':' not found");
            return {};
        }
        next_token();

        while(peek_token().type == ' ')
        {
            next_token();
        }

        value.reserve(m_tokens.size() - m_index);
        while(peek_token().type != EOF)
        {
            value.push_back(consume_component_value());
        }

        trim_whitespace(value); // the spec trims only trailing whitespace here

        if(at(value, -1).ident() == "important" && at(value, -2).ch == '!')
        {
            remove(value, -2, 2);
            decl.important = true;
        }

        trim_whitespace(value);

        return decl;
    }

    void css_parser::consume_style_block_contents(/*out*/ raw_declaration::vector& decls,
                                                  /*out*/ raw_rule::vector&        rules, std::string* packed)
    {
        if(!packed)
        {
            size_t semicolons = 0;
            for(const auto& t : m_tokens) semicolons += t.type == ';';
            decls.reserve(decls.size() + semicolons + 1);
        }
        while(true)
        {
            const css_token& token = next_token();

            switch(token.type)
            {
            case WHITESPACE:
            case ';':
                break;

            case EOF:
                return;

            case AT_KEYWORD:
                {
                    m_index--;
                    auto rule = consume_at_rule();
                    if(rule)
                    {
                        rules.push_back(rule);
                    }
                    break;
                }
            case IDENT:
                {
                    // a nested rule has a {} block before any ';'
                    if(!token.name().starts_with("--"))
                    {
                        bool block = false;
                        for(int k = m_index; k < static_cast<int>(m_tokens.size()); k++)
                        {
                            int t = m_tokens[k].type;
                            if(t == ';') break;
                            if(t == CURLY_BLOCK)
                            {
                                block = true;
                                break;
                            }
                        }
                        // "a: { ... }" is a declaration, "a:hover { }" is a rule
                        if(block)
                        {
                            int k = m_index;
                            while(k < static_cast<int>(m_tokens.size()) && m_tokens[k].type == WHITESPACE) k++;
                            if(k < static_cast<int>(m_tokens.size()) && m_tokens[k].type == ':')
                            {
                                int others = 0, blocks = 0;
                                for(k++; k < static_cast<int>(m_tokens.size()) && m_tokens[k].type != ';'; k++)
                                {
                                    int t = m_tokens[k].type;
                                    if(t == CURLY_BLOCK) blocks++;
                                    else if(t != WHITESPACE && t != '!' && !(t == IDENT && m_tokens[k].ident() == "important")) others++;
                                }
                                if(blocks == 1 && others == 0) block = false;
                            }
                        }
                        if(block)
                        {
                            m_index--;
                            auto rule = consume_qualified_rule(true);
                            if(rule) rules.push_back(rule);
                            break;
                        }
                    }
                    // declarations after a nested rule go into an "& { ... }" rule after it
                    if(!rules.empty())
                    {
                        css_token_vector temp;
                        temp.push_back(take_token(token));
                        while(!is_one_of(peek_token().type, ';', EOF))
                        {
                            temp.push_back(consume_component_value());
                        }

                        raw_rule::ptr nd = rules.back();
                        if(nd->type != raw_rule::qualified || nd->name != "&nested-declarations")
                        {
                            nd = std::make_shared<raw_rule>(raw_rule::qualified, "&nested-declarations");
                            nd->prelude.push_back(css_token((css_token_type) '&'));
                            nd->block = css_token(CURLY_BLOCK);
                            rules.push_back(nd);
                        }
                        for(auto& t : temp) nd->block.value.push_back(std::move(t));
                        nd->block.value.push_back(css_token((css_token_type) ';'));
                        break;
                    }

                    if(packed && pack_declaration(*packed)) break;

                    // consume_declaration() of the tokens up to the ';', read in place
                    raw_declaration decl;
                    decl.name = std::move(m_tokens[m_index - 1].name());
                    while(peek_token().type == ' ')
                    {
                        next_token();
                    }
                    bool colon = peek_token().ch == ':';
                    if(colon)
                    {
                        next_token();
                        while(peek_token().type == ' ')
                        {
                            next_token();
                        }
                    } else
                    {
                        css_parse_error("consume_declaration: ':' not found");
                    }
                    {
                        size_t end = m_index;
                        while(end < m_tokens.size() && m_tokens[end].type != ';') end++;
                        if(colon) decl.value.reserve(end - m_index);
                    }
                    while(!is_one_of(peek_token().type, ';', EOF))
                    {
                        if(colon) decl.value.push_back(consume_component_value());
                        else consume_component_value();
                    }
                    if(!colon || decl.name.empty()) break;
                    auto& value = decl.value;
                    trim_whitespace(value); // the spec trims only trailing whitespace here
                    if(at(value, -1).ident() == "important" && at(value, -2).ch == '!')
                    {
                        remove(value, -2, 2);
                        decl.important = true;
                    }
                    trim_whitespace(value);
                    if(packed) append_packed(*packed, decl.name, value.data(), value.data() + value.size(), decl.important);
                    else decls.push_back(std::move(decl));
                    break;
                }
            case '&':
                {
                    m_index--;
                    auto rule = consume_qualified_rule(true);
                    if(rule)
                    {
                        rules.push_back(rule);
                    }
                    break;
                }
            default:
                {
                    m_index--;
                    auto rule = consume_qualified_rule(true);
                    if(rule) rules.push_back(rule);
                    else css_parse_error("unexpected token in a style block");
                    break;
                }
            }
        }
    }

    // empty input gives {{}}
    std::vector<css_token_vector> parse_comma_separated_list(const css_token_vector& tokens)
    {
        std::vector<css_token_vector> result;

        css_token_vector list;
        for(auto& tok : tokens)
        {
            if(tok.type == ',')
            {
                result.push_back(std::move(list));
                list = css_token_vector();
                continue;
            }
            list.push_back(tok);
        }
        result.push_back(std::move(list));

        return result;
    }

    // tokens must be componentized
    bool is_any_value(const css_token_vector& tokens)
    {
        if(tokens.empty())
        {
            return false;
        }
        for(auto& tok : tokens)
        {
            if(is_one_of(tok.type, BAD_STRING, BAD_URL, ')', ']', '}'))
            {
                return false;
            }
            if(tok.is_component_value() && !is_any_value(tok.value))
            {
                return false;
            }
        }
        return true;
    }

    // tokens must be componentized
    bool is_declaration_value(const css_token_vector& tokens, int index)
    {
        if(index >= static_cast<int>(tokens.size()))
        {
            return false;
        }
        for(int i = index; i < static_cast<int>(tokens.size()); i++)
        {
            auto& tok = tokens[i];
            if(is_one_of(tok.type, BAD_STRING, BAD_URL, ')', ']', '}', ';', '!'))
            {
                return false;
            }
            if(tok.is_component_value() && !is_any_value(tok.value))
            {
                return false;
            }
        }
        return true;
    }

    bool skip_whitespace(const css_token_vector& tokens, int& index)
    {
        int start = index;
        while(at(tokens, index).type == ' ')
        {
            index++;
        }
        return index != start;
    }

} // namespace yurba::html
