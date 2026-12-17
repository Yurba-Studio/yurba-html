#ifndef YURBA_HTML_CSS_PARSER_H
#define YURBA_HTML_CSS_PARSER_H

#include "css_tokenizer.h"
#include "stylesheet.h"
#include <functional>

namespace yurba::html
{

    // the token tree and its walkers are recursive; deeper blocks become a <bad-string-token>
    const int css_max_nesting = 256;

    class css_parser
    {
        css_token_vector m_tokens;
        int              m_index = 0;
        // the rest of the tokens, read as the parser gets to them (a style sheet's text); m_tokens is then a window
        css_tokenizer*   m_source = nullptr;

        bool pull();
        bool        pack_declaration(std::string& out);
        static void append_packed(std::string& out, const std::string& name, const css_token* first, const css_token* last,
                                  bool important);
        int              m_depth = 0; // blocks and functions being consumed
        // component values of the blocks being consumed; each block takes its own in one allocation
        css_token_vector m_stack;

        css_token_vector take_stack(size_t from);

        const css_token& next_token();
        const css_token& peek_token();
        // the token next_token() just returned; it won't be read again
        css_token        take_token(const css_token& token);
        // without recursing
        css_token        skip_nested(char closing);

      public:
        css_parser() = default;
        css_parser(const css_token_vector& tokens) :
            m_tokens(tokens)
        {
        }
        css_parser(css_token_vector&& tokens) :
            m_tokens(std::move(tokens))
        {
        }

        static raw_rule::vector parse_stylesheet(const std::string& input, bool top_level);
        static raw_rule::vector parse_stylesheet(const css_token_vector& input, bool top_level);
        static raw_rule::vector parse_stylesheet(css_token_vector&& input, bool top_level);
        raw_rule::vector        consume_list_of_rules(bool top_level);
        raw_rule::ptr           consume_qualified_rule(bool nested = false);
        raw_rule::ptr           consume_at_rule();
        css_token               consume_simple_block(char opening_bracket);
        css_token               consume_component_value();
        css_token               consume_function(const std::string& name);

        raw_declaration consume_declaration();
        // packed: the declarations go there as pack_declarations() lays them out (values trimmed) instead of decls
        void consume_style_block_contents(/*out*/ raw_declaration::vector& decls, /*out*/ raw_rule::vector& rules,
                                          std::string* packed = nullptr);
    };

    using keep_whitespace_fn = std::function<bool(const css_token& left, const css_token& right)>;
    void remove_whitespace(css_token_vector& tokens, const keep_whitespace_fn& keep_whitespace = nullptr);

    enum
    {
        f_componentize      = 1,
        f_remove_whitespace = 2
    };
    css_token_vector normalize(css_token_vector input, int options = 0, const keep_whitespace_fn& keep_whitespace = nullptr);
    css_token_vector normalize(std::string input, int options = 0, const keep_whitespace_fn& keep_whitespace = nullptr);

    std::vector<css_token_vector> parse_comma_separated_list(const css_token_vector& tokens);
    bool                          is_declaration_value(const css_token_vector& tokens, int index = 0);
    bool                          is_any_value(const css_token_vector& tokens);
    bool                          skip_whitespace(const css_token_vector& tokens, int& index);

} // namespace yurba::html

#endif // YURBA_HTML_CSS_PARSER_H
