#ifndef YURBA_HTML_CSS_TOKENIZER_H
#define YURBA_HTML_CSS_TOKENIZER_H

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace yurba::html
{

    // :;,()[]{} token or delim token: type == this char
    // EOF token: type == EOF (-1)
    // type may be 0 to indicate an error, see at()
    enum css_token_type
    {
        WHITESPACE = ' ',

        // named to avoid MSVC warning C4063 on switch cases like '41'
        _EOF          = EOF,
        LEFT_BRACE    = '{',
        RIGHT_BRACE   = '}',
        LEFT_BRACKET  = '[',
        RIGHT_BRACKET = ']',
        LEFT_PAREN    = '(',
        RIGHT_PAREN   = ')',
        COLON         = ':',
        SEMICOLON     = ';',
        COMMA         = ',',
        BANG          = '!',
        DOT           = '.',
        AMPERSAND     = '&',

        IDENT = -20, // negative, so no collision with Unicode chars
        FUNCTION,    // calc(
        AT_KEYWORD,  // @media
        HASH,        // #foo
        STRING,      // "xxx" or 'xxx'
        BAD_STRING,
        URL, // url(x.com)  - but not url("x.com"), which is function + string + ')'
        BAD_URL,
        NUMBER,     // 25
        PERCENTAGE, // 25%
        DIMENSION,  // 25px
        CDO,        // <!--
        CDC,        // -->

        CV_FUNCTION = -100,
        CURLY_BLOCK  = -100 - '{', // simple blocks
        ROUND_BLOCK  = -100 - '(',
        SQUARE_BLOCK = -100 - '['
    };

    enum css_number_type
    {
        css_number_integer,
        css_number_number
    };

    enum css_hash_type
    {
        css_hash_unrestricted,
        css_hash_id
    };

    class css_token;
    using css_token_vector = std::vector<css_token>;

    // A function's or block's component values and source text, behind one pointer since leaf tokens have neither.
    // Acts as a css_token_vector, created by vec() on first use. Copy-on-write (deep copies of cascaded tokens were
    // ~120 MB on stackoverflow): every non-const access makes the block private first, so don't write through a
    // reference or iterator taken before the token was copied.
    class css_token_children
    {
        struct block;
        block* m_b = nullptr;

        static css_token_vector& empty_vector();
        void                     release()
        {
            if(m_b) release_block();
        }
        void                     release_block();
        block*                   own(); // null stays null

      public:
        using value_type      = css_token;
        using size_type       = size_t;
        using iterator        = css_token_vector::iterator;
        using const_iterator  = css_token_vector::const_iterator;
        using reference       = css_token&;
        using const_reference = const css_token&;

        css_token_children() = default;
        css_token_children(const css_token_children& other);
        css_token_children(css_token_children&& other) noexcept : m_b(other.m_b) { other.m_b = nullptr; }
        css_token_children(const css_token_vector& v);
        css_token_children(css_token_vector&& v);
        ~css_token_children();
        css_token_children& operator=(const css_token_children& other);
        css_token_children& operator=(css_token_children&& other) noexcept;
        css_token_children& operator=(const css_token_vector& v);
        css_token_children& operator=(css_token_vector&& v);

        const css_token_vector& get() const;
        css_token_vector&       vec();
        operator const css_token_vector&() const& { return get(); }
        operator css_token_vector() &&;

        // the same block, or both without one: equal without comparing (css_token::identical)
        bool shares(const css_token_children& other) const
        {
            return m_b == other.m_b;
        }

        // null if get_repr rebuilds it
        const std::string* repr() const;
        void               set_repr(const char* text, size_t len);

        // defined after css_token: C++23 vector members are constexpr, so a body here instantiates them
        // while css_token is still incomplete
        size_t size() const;
        bool   empty() const;
        size_t capacity() const;

        const_iterator begin() const;
        const_iterator end() const;
        const_iterator cbegin() const;
        const_iterator cend() const;
        // without a vector: the never-written empty vector's
        iterator begin();
        iterator end();

        const css_token& operator[](size_t i) const;
        css_token&       operator[](size_t i);
        const css_token& front() const;
        css_token&       front();
        const css_token& back() const;
        css_token&       back();

        void push_back(const css_token& t);
        void push_back(css_token&& t);
        template <class... Args> css_token& emplace_back(Args&&... args);
        void pop_back();
        void clear();
        void reserve(size_t n);
        void resize(size_t n);
        iterator insert(const_iterator pos, const css_token& t);
        iterator insert(const_iterator pos, css_token&& t);
        template <class It> iterator insert(const_iterator pos, It first, It last);
        iterator erase(const_iterator pos);
        iterator erase(const_iterator first, const_iterator last);
        template <class It> void assign(It first, It last);
    };

    // A token or component value. Code outside css_parser assumes componentized tokens. 56 bytes.
    class css_token
    {
        std::string m_str;

      public:
        css_token() :
            type(),
            n{0, css_number_integer}
        {
        }
        css_token(css_token_type type) :
            type(type),
            n{0, css_number_integer}
        {
        }
        css_token(css_token_type type, float number, css_number_type number_type = css_number_integer,
                  std::string str = std::string()) :
            m_str(std::move(str)),
            type(type),
            n{number, number_type}
        {
        }

        css_token(css_token_type type, const std::string& str) :
            m_str(str),
            type(type),
            n()
        {
        }
        css_token(css_token_type type, std::string&& str) :
            m_str(std::move(str)),
            type(type),
            n()
        {
        }

        css_token(const css_token& token)                = default;
        css_token& operator=(const css_token& token)     = default;
        css_token(css_token&& token) noexcept            = default;
        css_token& operator=(css_token&& token) noexcept = default;

        bool is_component_value() const
        {
            return type <= CV_FUNCTION;
        }

        std::string ident() const;
        std::string get_repr(bool insert_spaces = false) const;
        // every field equal and the same children block: the same repr without building it (style_same). False
        // can still mean equal.
        bool identical(const css_token& o) const
        {
            return ch == o.ch && m_unit_pos == o.m_unit_pos && value.shares(o.value) && n.number == o.n.number &&
                   n.number_type == o.n.number_type && m_str == o.m_str;
        }
        void set_source_text(const char* text, size_t len);

        union {
            css_token_type type;
            int            ch; // used for <delim-token> or :;,()[]{}
        };

        // STRING, URL
        std::string& str()
        {
            return m_str;
        }
        const std::string& str() const
        {
            return m_str;
        }
        // HASH, IDENT, AT_KEYWORD, FUNCTION, CV_FUNCTION
        std::string& name()
        {
            return m_str;
        }
        const std::string& name() const
        {
            return m_str;
        }
        // DIMENSION
        std::string unit() const
        {
            return m_unit_pos ? m_str.substr(m_unit_pos) : m_str;
        }

        struct number
        {
            float           number;      // NUMBER, PERCENTAGE, DIMENSION
            css_number_type number_type; // NUMBER, DIMENSION
        };
        union {
            css_hash_type hash_type; // HASH
            number        n;
        };

      private:
        // DIMENSION with source text in m_str: where the unit starts; 0 if m_str is just the unit
        uint16_t m_unit_pos = 0;

      public:
        css_token_children value; // CV_FUNCTION, XXX_BLOCK
    };

    struct css_token_children::block
    {
        std::atomic<int> refs{1};
        css_token_vector v;
        std::string      repr;
        bool             has_repr = false;

        block() = default;
        explicit block(const css_token_vector& v_) : v(v_) {}
        explicit block(css_token_vector&& v_) : v(std::move(v_)) {}
        block(const block& o) : v(o.v), repr(o.repr), has_repr(o.has_repr) {}
    };

    inline css_token_vector& css_token_children::empty_vector()
    {
        static css_token_vector empty;
        return empty;
    }
    inline void css_token_children::release_block()
    {
        if(m_b->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) delete m_b;
        m_b = nullptr;
    }
    inline css_token_children::block* css_token_children::own()
    {
        if(m_b && m_b->refs.load(std::memory_order_acquire) != 1)
        {
            block* b = new block(*m_b);
            release();
            m_b = b;
        }
        return m_b;
    }
    inline css_token_children::css_token_children(const css_token_children& other) :
        m_b(other.m_b)
    {
        if(m_b) m_b->refs.fetch_add(1, std::memory_order_relaxed);
    }
    inline css_token_children::css_token_children(const css_token_vector& v) :
        m_b(v.empty() ? nullptr : new block(v))
    {
    }
    inline css_token_children::css_token_children(css_token_vector&& v) :
        m_b(v.empty() ? nullptr : new block(std::move(v)))
    {
    }
    inline css_token_children::~css_token_children()
    {
        release();
    }
    inline css_token_children& css_token_children::operator=(const css_token_children& other)
    {
        if(m_b != other.m_b)
        {
            if(other.m_b) other.m_b->refs.fetch_add(1, std::memory_order_relaxed);
            release();
            m_b = other.m_b;
        }
        return *this;
    }
    inline css_token_children& css_token_children::operator=(css_token_children&& other) noexcept
    {
        if(this != &other)
        {
            release();
            m_b       = other.m_b;
            other.m_b = nullptr;
        }
        return *this;
    }
    inline css_token_children& css_token_children::operator=(const css_token_vector& v)
    {
        if(&v != &get()) vec() = v;
        return *this;
    }
    inline css_token_children& css_token_children::operator=(css_token_vector&& v)
    {
        if(!m_b)
        {
            if(!v.empty()) m_b = new block(std::move(v));
        } else if(&v != &get())
        {
            vec() = std::move(v);
        }
        return *this;
    }
    inline const css_token_vector& css_token_children::get() const
    {
        return m_b ? m_b->v : empty_vector();
    }
    inline css_token_vector& css_token_children::vec()
    {
        if(!m_b) m_b = new block;
        return own()->v;
    }
    inline css_token_children::operator css_token_vector() &&
    {
        return m_b ? std::move(own()->v) : css_token_vector();
    }
    inline const std::string* css_token_children::repr() const
    {
        return m_b && m_b->has_repr ? &m_b->repr : nullptr;
    }
    inline void css_token_children::set_repr(const char* text, size_t len)
    {
        if(!m_b) m_b = new block;
        own()->repr.assign(text, len);
        m_b->has_repr = true;
    }
    inline size_t css_token_children::size() const { return get().size(); }
    inline bool   css_token_children::empty() const { return get().empty(); }
    inline size_t css_token_children::capacity() const { return get().capacity(); }
    inline css_token_children::const_iterator css_token_children::begin() const { return get().begin(); }
    inline css_token_children::const_iterator css_token_children::end() const { return get().end(); }
    inline css_token_children::const_iterator css_token_children::cbegin() const { return get().begin(); }
    inline css_token_children::const_iterator css_token_children::cend() const { return get().end(); }
    inline css_token_children::iterator css_token_children::begin()
    {
        return m_b ? own()->v.begin() : empty_vector().begin();
    }
    inline css_token_children::iterator css_token_children::end()
    {
        return m_b ? own()->v.end() : empty_vector().end();
    }
    inline const css_token& css_token_children::operator[](size_t i) const { return get()[i]; }
    inline css_token&       css_token_children::operator[](size_t i) { return own()->v[i]; }
    inline const css_token& css_token_children::front() const { return get().front(); }
    inline css_token&       css_token_children::front() { return own()->v.front(); }
    inline const css_token& css_token_children::back() const { return get().back(); }
    inline css_token&       css_token_children::back() { return own()->v.back(); }
    inline void             css_token_children::push_back(const css_token& t) { vec().push_back(t); }
    inline void             css_token_children::push_back(css_token&& t) { vec().push_back(std::move(t)); }
    template <class... Args> css_token& css_token_children::emplace_back(Args&&... args)
    {
        return vec().emplace_back(std::forward<Args>(args)...);
    }
    inline void css_token_children::pop_back() { own()->v.pop_back(); }
    inline void css_token_children::clear()
    {
        if(m_b) own()->v.clear();
    }
    inline void css_token_children::reserve(size_t n)
    {
        if(n) vec().reserve(n);
    }
    inline void css_token_children::resize(size_t n)
    {
        if(n || m_b) vec().resize(n);
    }
    inline css_token_children::iterator css_token_children::insert(const_iterator pos, const css_token& t)
    {
        auto off = pos - get().begin();
        auto& v  = vec();
        return v.insert(v.begin() + off, t);
    }
    inline css_token_children::iterator css_token_children::insert(const_iterator pos, css_token&& t)
    {
        auto off = pos - get().begin();
        auto& v  = vec();
        return v.insert(v.begin() + off, std::move(t));
    }
    template <class It> css_token_children::iterator css_token_children::insert(const_iterator pos, It first, It last)
    {
        auto off = pos - get().begin();
        auto& v  = vec();
        return v.insert(v.begin() + off, first, last);
    }
    // keep the position as an offset: own() may copy the block
    inline css_token_children::iterator css_token_children::erase(const_iterator pos)
    {
        auto  off = pos - get().begin();
        auto& v   = own()->v;
        return v.erase(v.begin() + off);
    }
    inline css_token_children::iterator css_token_children::erase(const_iterator first, const_iterator last)
    {
        if(!m_b) return empty_vector().end();
        auto  from = first - get().begin(), to = last - get().begin();
        auto& v    = own()->v;
        return v.erase(v.begin() + from, v.begin() + to);
    }
    template <class It> void css_token_children::assign(It first, It last)
    {
        if(first == last)
        {
            clear();
            return;
        }
        vec().assign(first, last);
    }

    std::string get_repr(const css_token_vector& tokens, int index = 0, int count = -1, bool insert_spaces = false);
    // get_repr(a) == get_repr(b) token by token, stopping at the first difference without building the text. False can
    // still mean the same text (tokens of other types written alike), true can't mean a different one.
    bool        same_repr(const css_token_vector& a, const css_token_vector& b);
    // Text that tokenizes back to the same tokens: get_repr plus /**/ where tokens would merge ("1/**/0px" vs
    // "10px"), with strings and url()s cut off by the end of the sheet closed.
    std::string reparse_repr(const css_token_vector& tokens);
    void        append_reparse_repr(std::string& out, const css_token_vector& tokens);
    void        append_reparse_repr(std::string& out, const css_token* first, const css_token* last);

    class css_tokenizer
    {
      public:
        css_tokenizer(const std::string& input) :
            str(input)
        {
        }
        css_tokenizer(std::string&& input) :
            str(std::move(input))
        {
        }

        css_token_vector tokenize();
        // one token at a time; EOF at the end
        css_token next() { return consume_token(); }

      private:
        // Valid UTF-8; no NUL bytes.
        std::string str;

        int index = 0;

        // tells unconsume_char at the end "read the last char" from "read NUL"; else input "a" loops forever
        int current_char = 0;

      private:
        static bool is_whitespace(int ch);
        static bool is_non_printable_code_point(int ch);
        static bool is_ident_start_code_point(int ch);
        static bool is_ident_code_point(int ch);

        struct three_chars
        {
            int _1, _2, _3;
        };

        int         consume_char();
        void        unconsume_char();
        int         peek_char();
        three_chars peek_chars();

        void      consume_comments();
        int       consume_escaped_code_point();
        css_token consume_string_token(int ending_code_point);

        static bool would_start_ident_sequence(three_chars chars);
        std::string consume_ident_sequence();

        static bool   would_start_a_number(int x, int y, int z);
        static double convert_string_to_number(const std::string& str);
        double        consume_number(css_number_type& number_type);
        css_token     consume_numeric_token();

        void      consume_remnants_of_bad_url();
        css_token consume_url_token();

        css_token consume_ident_like_token();
        css_token consume_token();
        css_token read_token(); // consume_token() without the source text
    };

    void                    css_parse_error(const std::string& msg);
    inline css_token_vector tokenize(const std::string& str)
    {
        return css_tokenizer(str).tokenize();
    }
    inline css_token_vector tokenize(std::string&& str)
    {
        return css_tokenizer(std::move(str)).tokenize();
    }

} // namespace yurba::html

#endif // YURBA_HTML_CSS_TOKENIZER_H
