#include "html.h"
#include "css_selector.h"
#include <unordered_set>
#include "css_parser.h"
#include "document.h"
#include <set>
#include "internal.h"

namespace yurba::html
{
    // forgiving lists fail too when a selector is dropped
    static thread_local bool t_unforgiving = false;
    // inside :has(), where a nested :has() is invalid
    static thread_local bool t_in_has = false;


    static selector_specificity specificity_of(const css_selector& selector);

    static selector_specificity max_specificity(const css_selector::vector& list)
    {
        selector_specificity ret;
        for(const auto& sel : list)
        {
            selector_specificity s = specificity_of(*sel);
            if(s > ret) ret = s;
        }
        return ret;
    }

    // iterative so long chains don't recurse
    static selector_specificity specificity_of(const css_selector& selector)
    {
        selector_specificity ret;
        for(css_compound_ref sel = selector.chain(); sel; sel = sel.left())
        {
            const css_element_selector compound = sel.right();
            if(compound.m_tag != star_id)
            {
                ret.d = selector_specificity::clamp16(ret.d + 1);
            }
            for(const auto& attr : compound.m_attrs)
            {
                switch(attr.type)
                {
                case select_id:
                    ret.b = selector_specificity::clamp16(ret.b + 1);
                    break;
                case select_pseudo_element:
                    ret.d = selector_specificity::clamp16(ret.d + 1);
                    ret += max_specificity(attr.selector_list()); // ::slotted(x)
                    break;
                case select_pseudo_class:
                    if(attr.name == _where_) break;
                    if(attr.name == _is_ || attr.name == _not_ || attr.name == _has_)
                    {
                        ret += max_specificity(attr.selector_list());
                        break;
                    }
                    if(attr.name == _nth_child_ || attr.name == _nth_last_child_ || !attr.selector_list().empty())
                    {
                        ret += max_specificity(attr.selector_list());
                    }
                    ret.c = selector_specificity::clamp16(ret.c + 1);
                    break;
                default:
                    ret.c = selector_specificity::clamp16(ret.c + 1);
                }
            }
        }
        return ret;
    }

    void css_selector::calc_specificity()
    {
        m_specificity = specificity_of(*this);
    }

    void rule_declarations::init(const rule_source* text, document_container* container, int rank)
    {
        m_text      = text;
        m_container = container;
        m_rank.store(rank, std::memory_order_relaxed);
        static const bool eager = getenv("YURBA_HTML_EAGER_DECLARATIONS") != nullptr;
        if(eager) parse();
    }

    // One of a few locks, by the object's address. Recursive: a declaration's parse may ask for another rule's
    // declarations, which may share the lock.
    static std::recursive_mutex& declarations_lock(const void* of)
    {
        static std::recursive_mutex locks[64];
        return locks[(reinterpret_cast<uintptr_t>(of) >> 6) & 63];
    }

    // the packed text was made from the parsed tokens with reparse_repr, so it parses to the same declarations
    void rule_declarations::parse() const
    {
        std::lock_guard<std::recursive_mutex> lock(declarations_lock(this));
        if(m_parsed.load(std::memory_order_relaxed)) return;
        auto st = std::make_shared<style>();
        st->set_cascade_rank(m_rank.load(std::memory_order_relaxed));
        if(m_text)
        {
            // one at a time, so a declaration can't run into the next
            for(const auto& d : m_text->declarations())
            {
                std::string decl = d.name + ':' + d.value;
                if(d.important) decl += " !important";
                st->add(decl, m_text->url(), m_container);
            }
        }
        m_style = std::move(st);
        m_parsed.store(true, std::memory_order_release);
    }

    void rule_declarations::restamp(int rank)
    {
        std::lock_guard<std::recursive_mutex> lock(declarations_lock(this));
        m_rank.store(rank, std::memory_order_relaxed);
        if(m_parsed.load(std::memory_order_relaxed) && m_style->cascade_rank() != rank) m_style->restamp_cascade(rank);
    }

    css_selector_body* css_selector_body::allocate(size_t compounds, size_t attrs)
    {
        void* mem  = ::operator new(attrs_offset(compounds) + attrs * sizeof(css_attribute_selector));
        auto* body = new(mem) css_selector_body;
        body->m_count = static_cast<uint16_t>(compounds);
        return body;
    }

    void css_selector_body::destroy(const css_selector_body* b)
    {
        auto* body  = const_cast<css_selector_body*>(b);
        auto* items = body->attrs_w();
        for(uint16_t i = 0; i < body->m_attr_count; i++) items[i].~css_attribute_selector();
        body->~css_selector_body();
        ::operator delete(body);
    }

    css_selector_body::ptr css_selector_body::make(std::vector<css_compound_builder>& compounds)
    {
        size_t attrs = 0;
        for(const auto& c : compounds) attrs += c.m_attrs.size();
        if(compounds.empty() || compounds.size() > 0xFFFF || attrs > 0xFFFF) return ptr();
        css_selector_body* body  = allocate(compounds.size(), attrs);
        compound*          out   = body->compounds_w();
        css_combinator*    combs = body->combinators_w();
        css_attribute_selector* items = body->attrs_w();
        uint16_t           next  = 0;
        for(size_t i = 0; i < compounds.size(); i++)
        {
            auto& c  = compounds[i];
            out[i]   = {c.m_prefix, c.m_tag, next, static_cast<uint16_t>(c.m_attrs.size())};
            combs[i] = c.m_combinator;
            for(auto& a : c.m_attrs)
            {
                new(items + next) css_attribute_selector(std::move(a));
                next++;
                body->m_attr_count = next;
            }
        }
        return ptr(body);
    }

    css_selector_body::ptr css_selector_body::without_rightmost_attr(size_t i) const
    {
        std::vector<css_compound_builder> compounds(m_count);
        for(size_t k = 0; k < m_count; k++)
        {
            const css_element_selector c = compound_at(k);
            compounds[k].m_prefix        = c.m_prefix;
            compounds[k].m_tag           = c.m_tag;
            compounds[k].m_combinator    = combinator_at(k);
            for(size_t a = 0; a < c.m_attrs.size(); a++)
            {
                if(k != 0 || a != i) compounds[k].m_attrs.push_back(c.m_attrs[a]);
            }
        }
        return make(compounds);
    }

    const css_selector_body& css_selector_body::empty()
    {
        static const ptr none = [] {
            std::vector<css_compound_builder> one(1);
            return make(one);
        }();
        return *none.get();
    }

    void css_selector::add_media_to_doc(document* doc) const
    {
        if(media_query() && doc)
        {
            doc->add_media_list(media_query());
        }
    }

    // A part of a token vector, so selector lists are parsed without copying each selector's tokens
    struct token_span
    {
        const css_token* first = nullptr;
        int              count = 0;

        token_span() = default;
        token_span(const css_token_vector& v) :
            first(v.data()),
            count(static_cast<int>(v.size()))
        {
        }
        token_span(const css_token* f, int n) :
            first(f),
            count(n)
        {
        }
        size_t           size() const { return static_cast<size_t>(count); }
        const css_token& operator[](size_t i) const { return first[i]; }
    };
    // past either end: the invalid token, as at() for a vector
    static const css_token& at(const token_span& tokens, int index)
    {
        static const css_token invalid;
        if(index < 0) index += tokens.count;
        return index >= 0 && index < tokens.count ? tokens.first[index] : invalid;
    }
    static bool skip_whitespace(const token_span& tokens, int& index)
    {
        int start = index;
        while(index < tokens.count && tokens.first[index].type == WHITESPACE) index++;
        return index != start;
    }

    // <ns-prefix> = [ <ident-token> | '*' ]? '|'
    template <class Tokens> std::string parse_ns_prefix(const Tokens& tokens, int& index)
    {
        const auto& a = at(tokens, index);
        const auto& b = at(tokens, index + 1);

        if(a.ch == '|')
        {
            index++;
            return "";
        }

        if((a.type == IDENT || a.ch == '*') && b.ch == '|')
        {
            index += 2;
            return a.type == IDENT ? a.name() : "*";
        }

        return "";
    }

    struct wq_name
    {
        std::string prefix;
        std::string name;
    };

    // <wq-name> = <ns-prefix>? <ident-token>
    wq_name parse_wq_name(const css_token_vector& tokens, int& index)
    {
        int         start  = index;
        std::string prefix = parse_ns_prefix(tokens, index);

        auto tok = at(tokens, index);
        if(tok.type == IDENT)
        {
            index++;
            return {prefix, tok.name()};
        }
        index = start;

        // a name wrongly parsed as a prefix: [x|=a]
        tok = at(tokens, index);
        if(tok.type == IDENT)
        {
            index++;
            return {"", tok.name()};
        }

        return {};
    }

    // <type-selector> = <wq-name> | <ns-prefix>? '*'
    wq_name parse_type_selector(const token_span& tokens, int& index)
    {
        int start = index;
        // most compounds have no type or a plain one
        const auto& first = at(tokens, index);
        if(first.type != IDENT && first.ch != '*' && first.ch != '|') return {};
        std::string prefix = parse_ns_prefix(tokens, index);

        const auto& tok = at(tokens, index);
        if(tok.type == IDENT || tok.ch == '*')
        {
            index++;
            std::string name = tok.type == IDENT ? tok.name() : "*";
            return {lowcase(std::move(prefix)), lowcase(std::move(name))};
        }
        index = start;
        return {};
    }

    bool parse_attr_matcher(const css_token_vector& tokens, int& index, attr_matcher& matcher)
    {
        const auto& a = at(tokens, index);
        const auto& b = at(tokens, index + 1);

        if(a.ch == '=')
        {
            index++;
            matcher = attribute_equals;
            return true;
        }

        if(!is_one_of(a.ch, '~', '|', '^', '$', '*') || b.ch != '=')
        {
            return false;
        }

        index   += 2;
        matcher  = static_cast<attr_matcher>(a.ch);
        return true;
    }

    css_attribute_selector parse_attribute_selector(const css_token& block)
    {
        css_attribute_selector selector;

        const css_token_vector& tokens = block.value;
        int                     index  = 0;

        skip_whitespace(tokens, index);
        wq_name wq_name = parse_wq_name(tokens, index);
        if(wq_name.name == "")
        {
            return {};
        }

        auto prefix = lowcase(wq_name.prefix);
        auto name   = lowcase(wq_name.name);

        skip_whitespace(tokens, index);
        if(index == static_cast<int>(tokens.size())) // [name]
        {
            selector.type    = select_attr;
            selector.prefix  = _id(prefix);
            selector.name    = _id(name);
            selector.matcher = attribute_exists;
            return selector;
        }

        attr_matcher matcher;
        if(!parse_attr_matcher(tokens, index, matcher))
        {
            return {};
        }

        skip_whitespace(tokens, index);
        const css_token& value = at(tokens, index);
        if(value.type != STRING && value.type != IDENT)
        {
            return {};
        }
        index++;

        skip_whitespace(tokens, index);
        char             modifier = 0;
        const css_token& tok      = at(tokens, index);
        if(tok.type == IDENT)
        {
            if(tok.ident() == "s")
            {
                modifier = 's';
            } else if(tok.ident() == "i")
            {
                modifier = 'i';
            } else
            {
                return {};
            }
            index++;
        }

        skip_whitespace(tokens, index);
        if(index != static_cast<int>(tokens.size()))
        {
            return {};
        }

        // values of these match case-insensitively unless the s modifier is given
        static string_vector special_attributes = {
            "accept",     "accept-charset", "align",     "alink",    "axis",     "bgcolor", "charset",
            "checked",    "clear",          "codetype",  "color",    "compact",  "declare", "defer",
            "dir",        "direction",      "disabled",  "enctype",  "face",     "frame",   "hreflang",
            "http-equiv", "lang",           "language",  "link",     "media",    "method",  "multiple",
            "nohref",     "noresize",       "noshade",   "nowrap",   "readonly", "rel",     "rev",
            "rules",      "scope",          "scrolling", "selected", "shape",    "target",  "text",
            "type",       "valign",         "valuetype", "vlink",
        };

        selector.type           = select_attr;
        selector.prefix         = _id(prefix);
        selector.name           = _id(name);
        selector.matcher        = matcher;
        selector.caseless_match = modifier == 'i' || (!modifier && name in special_attributes);
        selector.set_value(selector.caseless_match ? lowcase(value.str()) : value.str());
        return selector;
    }

    struct an_b
    {
        int  a, b;
        bool valid;
        an_b() :
            a(),
            b(),
            valid(false)
        {
        }
        an_b(int a, int b) :
            a(a),
            b(b),
            valid(true)
        {
        }
    };

    bool to_int(const std::string& s, int& number)
    {
        if(s == "")
        {
            return false;
        }

        const char* ptr = s.c_str();
        char*       end;
        int         n = strtol(ptr, &end, 10);

        if(end != ptr + s.size())
        {
            return false;
        }

        number = n;
        return true;
    }

    // parses the text, not tokens: no escapes, and comments inside words are ignored
    an_b parse_an_b(std::string s)
    {
        lcase(trim(s));
        if(s == "even")
        {
            return {2, 0};
        }
        if(s == "odd")
        {
            return {2, 1};
        }

        int a, b;

        int i = static_cast<int>(s.find('n'));
        if(i == -1)
        {
            if(!to_int(s, b))
            {
                return {};
            }
            return {0, b};
        }

        auto str_a = s.substr(0, i);
        auto str_b = s.substr(i + 1);

        if(is_one_of(str_a, "", "+", "-"))
        {
            a = str_a == "-" ? -1 : 1;
        } else
        {
            if(!to_int(str_a, a))
            {
                return {};
            }
        }

        trim(str_b);
        if(str_b != "")
        {
            if(str_b[0] == '+' || str_b[0] == '-')
            {
                while(is_whitespace(str_b[1]))
                {
                    str_b.erase(1, 1);
                }
            }

            if(!to_int(str_b, b))
            {
                return {};
            }
        } else
        {
            b = 0;
        }

        return {a, b};
    }

    int find_of_keyword(const css_token_vector& tokens)
    {
        for(int i = 0; i < static_cast<int>(tokens.size()); i++)
        {
            if(tokens[i].ident() == "of")
            {
                return i;
            }
        }
        return -1;
    }

    // :nth-child(An+B [of S]?), :nth-of-type(An+B) and their -last- forms
    css_attribute_selector parse_nth_child(const css_token& token, bool of_keyword, document_mode mode)
    {
        css_attribute_selector selector(select_pseudo_class, lowcase(token.name()));

        const css_token_vector& tokens = token.value;

        int i = of_keyword ? find_of_keyword(tokens) : -1;
        if(i >= 0)
        {
            const auto& selector_tokens = slice(tokens, i + 1);

            selector.set_selector_list(parse_selector_list(selector_tokens, forgiving_mode + forbid_pseudo_elements, mode));
            if(t_unforgiving && selector.selector_list().empty()) return {};
        }

        std::string str = get_repr(tokens, 0, i); // i == -1: up to the end

        an_b x = parse_an_b(str);
        if(!x.valid)
        {
            return {};
        }

        selector.set_nth(x.a, x.b);

        return selector;
    }

    css_selector::ptr parse_complex_selector(const token_span& tokens, document_mode mode);
    bool has_selector(const css_selector& selector, attr_select_type type, const std::string& name);

    // the leading combinator goes into the leftmost compound's otherwise unused combinator
    css_attribute_selector parse_has_pseudo_class(const css_token& token, document_mode mode)
    {
        css_attribute_selector selector(select_pseudo_class, "has");
        if(t_in_has) return {};
        struct in_has_scope
        {
            in_has_scope() { t_in_has = true; }
            ~in_has_scope() { t_in_has = false; }
        } in_has;
        for(const auto& list : parse_comma_separated_list(token.value))
        {
            size_t i = 0;
            while(i < list.size() && list[i].type == WHITESPACE)
                i++;
            css_combinator combinator = combinator_descendant;
            if(i < list.size() && (list[i].ch == '>' || list[i].ch == '+' || list[i].ch == '~'))
            {
                combinator = static_cast<css_combinator>(list[i].ch);
                i++;
            }
            auto sel = parse_complex_selector(token_span(list.data() + i, static_cast<int>(list.size() - i)), mode);
            if(!sel || has_selector(*sel, select_pseudo_element, ""))
            {
                if(t_unforgiving) return {};
                continue;
            }
            // the block is new and not shared yet
            sel->m_body.get()->set_combinator(sel->m_body.get()->size() - 1, combinator);
            selector.edit_selector_list().push_back(sel);
        }
        if(selector.selector_list().empty())
        {
            return {};
        }
        return selector;
    }

    // no pseudo-classes or pseudo-elements anywhere: matches by names, tags and attributes alone
    static bool is_static_list(const std::vector<std::shared_ptr<css_selector>>& list)
    {
        for(const auto& sel : list)
        {
            for(css_compound_ref cur = sel->chain(); cur; cur = cur.left())
            {
                for(const auto& attr : cur.attrs())
                {
                    if(attr.type == select_pseudo_class || attr.type == select_pseudo_element) return false;
                }
            }
        }
        return !list.empty();
    }

    css_attribute_selector parse_function_pseudo_class(const css_token& token, document_mode mode)
    {
        // matching recurses per nesting level
        static thread_local int depth = 0;
        struct depth_guard
        {
            depth_guard() { depth++; }
            ~depth_guard() { depth--; }
        } guard;
        if(depth > 32)
        {
            return {};
        }
        std::string name = lowcase(token.name());
        if(name == "has")
        {
            return parse_has_pseudo_class(token, mode);
        }
        if(name == "nth-child" || name == "nth-last-child")
        {
            return parse_nth_child(token, true, mode);
        }
        if(name == "nth-of-type" || name == "nth-last-of-type")
        {
            return parse_nth_child(token, false, mode);
        }
        if(name == "is" || name == "where")
        {
            css_attribute_selector selector(select_pseudo_class, name);
            selector.set_selector_list(parse_selector_list(token.value, forgiving_mode + forbid_pseudo_elements, mode));
            if(t_unforgiving && selector.selector_list().empty()) return {};
            selector.static_list = is_static_list(selector.selector_list());
            return selector;
        }
        if(name == "not")
        {
            css_attribute_selector selector(select_pseudo_class, name);
            selector.set_selector_list(parse_selector_list(token.value, strict_mode + forbid_pseudo_elements, mode));
            if(selector.selector_list().empty())
            {
                return {};
            }
            selector.static_list = is_static_list(selector.selector_list());
            return selector;
        }
        if(name == "host" || name == "host-context")
        {
            css_attribute_selector selector(select_pseudo_class, name);
            selector.set_selector_list(parse_selector_list(token.value, strict_mode + forbid_pseudo_elements, mode));
            if(selector.selector_list().size() != 1 || selector.selector_list()[0]->has_left())
            {
                return {};
            }
            return selector;
        }
        // scripts set "state(<ident>)" as a pseudo-class; the ident keeps its case
        if(name == "state")
        {
            const css_token* ident = nullptr;
            for(const auto& tok : token.value)
            {
                if(tok.type == WHITESPACE) continue;
                if(ident || tok.type != IDENT) return {};
                ident = &tok;
            }
            if(!ident) return {};
            return css_attribute_selector(select_pseudo_class, "state(" + ident->name() + ")");
        }
        // the :is() of its day: a selector it does not know drops the whole rule, as it did then
        if(name == "-webkit-any")
        {
            css_attribute_selector selector(select_pseudo_class, "is");
            selector.set_selector_list(parse_selector_list(token.value, strict_mode + forbid_pseudo_elements, mode));
            if(selector.selector_list().empty()) return {};
            selector.static_list = is_static_list(selector.selector_list());
            return selector;
        }
        if(name == "dir")
        {
            const css_token* ident = nullptr;
            for(const auto& tok : token.value)
            {
                if(tok.type == WHITESPACE) continue;
                if(ident || tok.type != IDENT) return {};
                ident = &tok;
            }
            if(!ident) return {};
            css_attribute_selector selector(select_pseudo_class, name);
            selector.set_value(lowcase(ident->name()));
            return selector;
        }
        if(name == "lang")
        {
            bool want_range = true;
            for(const auto& t : token.value)
            {
                if(t.type == WHITESPACE) continue;
                if(want_range ? (t.type != IDENT && t.type != STRING) : t.ch != ',') return {};
                want_range = !want_range;
            }
            if(want_range) return {};
            css_attribute_selector selector(select_pseudo_class, name);
            selector.set_value(get_repr(token.value));
            return selector;
        }
        return {};
    }

    static const char* const supported_simple_pseudo_class_names[] = {
        "any-link",
        "link",
        "visited",
        "local-link",
        "target",
        "target-within",
        "scope",
        "hover",
        "active",
        "focus",
        "focus-visible",
        "focus-within",
        "root",
        "empty",
        "first-child",
        "last-child",
        "only-child",
        "first-of-type",
        "last-of-type",
        "only-of-type",
        "host",
        "checked",
        "disabled",
        "enabled",
        "required",
        "optional",
        "read-only",
        "read-write",
        "placeholder-shown",
        "default",
        "valid",
        "invalid",
        "user-valid",
        "user-invalid",
        "in-range",
        "out-of-range",
        "indeterminate",
        "autofill",
        "blank",
        // never match, but mustn't invalidate selector lists
        "defined",
        "fullscreen",
        "modal",
        "popover-open",
        "open",
        "closed",
        "playing",
        "paused",
        "muted",
        "picture-in-picture",
        "current",
        "past",
        "future",
        // not :first, :left and :right: page selectors only, and invalid here as in Chrome. jQuery's Sizzle sends
        // '.tabs-b:first' to querySelectorAll and matches it itself only when that throws: kinoukr.tv's player tabs
        // never showed.
    };

    bool is_supported_simple_pseudo_class(const std::string& name)
    {
        static const std::set<std::string> supported_simple_pseudo_classes(std::begin(supported_simple_pseudo_class_names),
                                                                            std::end(supported_simple_pseudo_class_names));
        // vendor-prefixed ones never match but keep the rule
        if(name.size() > 1 && name[0] == '-')
        {
            return true;
        }
        for(char c : name)
        {
            if(c >= 'A' && c <= 'Z') return supported_simple_pseudo_classes.count(lowcase(name)) == 1;
        }
        return supported_simple_pseudo_classes.count(name) == 1;
    }

    css_attribute_selector parse_pseudo_class(const token_span& tokens, int& index, document_mode mode)
    {
        const auto& a = at(tokens, index);
        const auto& b = at(tokens, index + 1);

        if(a.ch != ':')
        {
            return {};
        }

        if(b.type == IDENT)
        {
            std::string name = b.ident(); // lower case
            // vendor-prefixed ones never match but keep the rule
            if(!(name.size() > 1 && name[0] == '-'))
            {
                static const std::unordered_set<std::string> supported(std::begin(supported_simple_pseudo_class_names),
                                                                       std::end(supported_simple_pseudo_class_names));
                if(!supported.contains(name)) return {};
            }

            index += 2;
            return {select_pseudo_class, _id(name)};
        }
        if(b.type == CV_FUNCTION)
        {
            css_attribute_selector sel = parse_function_pseudo_class(b, mode);
            if(sel)
            {
                index += 2;
            }
            return sel;
        }
        return {};
    }

    css_attribute_selector parse_subclass_selector(const token_span& tokens, int& index, document_mode mode)
    {
        css_attribute_selector selector;

        const auto& tok0 = at(tokens, index);
        const auto& tok1 = at(tokens, index + 1);

        switch(tok0.type)
        {
        case HASH:
            if(tok0.hash_type == css_hash_id)
            {
                index++;
                selector.type = select_id;
                selector.name = mode == quirks_mode ? _id(lowcase(tok0.name())) : _id(tok0.name());
                return selector;
            }
            return {};

        case '.':
            if(tok1.type == IDENT)
            {
                index         += 2;
                selector.type  = select_class;
                selector.name  = mode == quirks_mode ? _id(lowcase(tok1.name())) : _id(tok1.name());
                return selector;
            }
            return {};

        case SQUARE_BLOCK:
            selector = parse_attribute_selector(tok0);
            if(selector)
            {
                index++;
            }
            return selector;

        default:
            return parse_pseudo_class(tokens, index, mode);
        }
    }

    // only ::before and ::after generate a box; the rest parse but never match
    bool is_supported_simple_pseudo_element(const std::string& name)
    {
        return is_one_of(
            lowcase(name),
            "first-line", "first-letter",
            "selection",
            "before", "after", "marker", "placeholder", "backdrop",
            "file-selector-button",
            "-webkit-scrollbar", "-webkit-scrollbar-thumb", "-webkit-scrollbar-track", "-webkit-scrollbar-track-piece",
            "-webkit-scrollbar-corner", "-webkit-scrollbar-button", "-webkit-resizer",
            "-webkit-slider-thumb", "-webkit-slider-runnable-track",
            "-webkit-progress-bar", "-webkit-progress-value", "-webkit-progress-inner-element", "-moz-progress-bar",
            "-webkit-meter-bar", "-webkit-meter-optimum-value", "-webkit-meter-suboptimum-value",
            "-webkit-meter-even-less-good-value", "-webkit-meter-inner-element", "-moz-meter-bar");
    }

    css_attribute_selector parse_pseudo_element(const token_span& tokens, int& index)
    {
        const auto& a = at(tokens, index);
        const auto& b = at(tokens, index + 1);
        const auto& c = at(tokens, index + 2);

        if(a.ch != ':')
        {
            return {};
        }
        if(b.ch != ':' && b.type != IDENT)
        {
            return {};
        }

        if(b.type == IDENT) // legacy single colon
        {
            if(!is_one_of(b.ident(), "before", "after", "first-line", "first-letter"))
            {
                return {};
            }

            index += 2;
            return {select_pseudo_element, b.ident()};
        }

        // ::slotted(<compound-selector>), ::part(<ident>+)
        if(c.type == CV_FUNCTION)
        {
            std::string fn = lowcase(c.name());
            if(fn == "slotted")
            {
                css_attribute_selector selector(select_pseudo_element, fn);
                selector.set_selector_list(parse_selector_list(c.value, strict_mode + forbid_pseudo_elements, document_mode()));
                if(selector.selector_list().size() != 1 || selector.selector_list()[0]->has_left())
                {
                    return {};
                }
                index += 3;
                return selector;
            }
            if(fn == "part")
            {
                css_attribute_selector selector(select_pseudo_element, fn);
                for(const auto& t : c.value)
                {
                    if(t.type == IDENT)
                    {
                        if(!selector.value().empty()) selector.edit_value() += ' ';
                        selector.edit_value() += t.name();
                    } else if(t.type != WHITESPACE)
                    {
                        return {};
                    }
                }
                if(selector.value().empty()) return {};
                index += 3;
                return selector;
            }
            return {};
        }

        if(c.type == IDENT)
        {
            std::string       name = c.ident();
            const std::string low  = lowcase(name);
            // the older names of two that are styled
            if(low == "-webkit-input-placeholder") name = "placeholder";
            else if(low == "-webkit-file-upload-button") name = "file-selector-button";
            // Any other -webkit- name is valid and matches nothing, as in the browsers such a sheet was written for: a
            // rule that names one among its selectors still applies to the others (it was dropped whole). Not for
            // @supports selector(), which asks whether the name is known.
            else if(!is_supported_simple_pseudo_element(name) && (t_unforgiving || !low.starts_with("-webkit-")))
            {
                return {};
            }

            index += 3;
            return {select_pseudo_element, name};
        }

        return {};
    }

    // false if there is none
    bool parse_compound_selector(const token_span& tokens, int& index, document_mode mode, css_compound_builder& selector)
    {
        wq_name wq_name   = parse_type_selector(tokens, index);
        selector.m_prefix = wq_name.prefix.empty() ? empty_id : _id(wq_name.prefix);
        selector.m_tag    = wq_name.name.empty() ? empty_id : _id(wq_name.name);

        auto& attrs = selector.m_attrs;
        while(css_attribute_selector sel = parse_subclass_selector(tokens, index, mode))
        {
            attrs.push_back(std::move(sel));
        }

        while(true)
        {
            auto sel = parse_pseudo_element(tokens, index);
            if(!sel)
            {
                break;
            }
            attrs.push_back(std::move(sel));

            while((sel = parse_pseudo_class(tokens, index, mode)))
            {
                attrs.push_back(std::move(sel));
            }
        }

        if(selector.m_tag == empty_id && attrs.empty())
        {
            return false;
        }

        if(selector.m_tag == empty_id)
        {
            selector.m_tag = star_id;
        }

        return true;
    }

    // also the whitespace combinator; consumes whitespace around it
    int parse_combinator(const token_span& tokens, int& index)
    {
        bool ws = skip_whitespace(tokens, index);

        const css_token& tok = at(tokens, index);
        if(is_one_of(tok.ch, '>', '+', '~'))
        {
            index++;
            skip_whitespace(tokens, index);
            return tok.ch;
        }

        return ws ? ' ' : 0;
    }

    bool has_pseudo_element(const css_compound_builder& selector)
    {
        for(const auto& attr : selector.m_attrs)
        {
            if(attr.type == select_pseudo_element)
            {
                return true;
            }
        }
        return false;
    }

    css_selector::ptr parse_complex_selector(const token_span& tokens, document_mode mode)
    {
        int index = 0;
        skip_whitespace(tokens, index);
        // left to right here, rightmost first in the block
        std::vector<css_compound_builder> compounds(1);
        if(!parse_compound_selector(tokens, index, mode, compounds[0]))
        {
            return nullptr;
        }
        auto done = [&]() -> css_selector::ptr {
            std::reverse(compounds.begin(), compounds.end());
            auto selector    = std::make_shared<css_selector>();
            selector->m_body = css_selector_body::make(compounds);
            return selector->m_body ? selector : nullptr;
        };

        // must consume all tokens; matching recurses per compound, hence the limit
        const int max_compounds = 256;
        for(;;)
        {
            if(static_cast<int>(compounds.size()) > max_compounds)
            {
                return nullptr;
            }
            int combinator = parse_combinator(tokens, index);
            if(index == static_cast<int>(tokens.size()))
            {
                return !combinator || combinator == ' ' ? done() : nullptr;
            }
            if(!combinator)
            {
                return nullptr;
            }

            if(has_pseudo_element(compounds.back()))
            {
                return nullptr;
            }

            css_compound_builder next;
            if(!parse_compound_selector(tokens, index, mode, next))
            {
                return nullptr;
            }
            next.m_combinator = static_cast<css_combinator>(combinator);
            compounds.push_back(std::move(next));
        }
    }

    // an empty name matches any name
    bool has_selector(const css_selector& selector, attr_select_type type, const std::string& name = "")
    {
        for(css_compound_ref compound = selector.chain(); compound; compound = compound.left())
        {
            for(const auto& sel : compound.attrs())
            {
                if(sel.type == type && (name == "" || equal_i(_s(sel.name), name)))
                {
                    return true;
                }
            }
        }
        return false;
    }

    css_selector::vector parse_selector_list_unforgiving(const css_token_vector& tokens, document_mode mode)
    {
        t_unforgiving = true;
        auto ret      = parse_selector_list(tokens, strict_mode, mode);
        t_unforgiving = false;
        return ret;
    }

    css_selector::vector parse_selector_list(const css_token_vector& tokens, int options, document_mode mode)
    {
        css_selector::vector result;

        // each selector between the commas, in place
        const css_token* first = tokens.data();
        const css_token* end   = first + tokens.size();
        for(const css_token* from = first;; )
        {
            const css_token* to = from;
            while(to != end && to->type != ',') to++;
            css_selector::ptr selector = parse_complex_selector(token_span(from, static_cast<int>(to - from)), mode);

            if(!selector || ((options & forbid_pseudo_elements) && has_selector(*selector, select_pseudo_element)))
            {
                if((options & forgiving_mode) && !t_unforgiving)
                {
                    if(to == end) break;
                    from = to + 1;
                    continue;
                }
                return {};
            }

            result.push_back(std::move(selector));
            if(to == end) break;
            from = to + 1;
        }

        return result;
    }

    bool css_selector::parse(const std::string& text, document_mode mode)
    {
        auto tokens = normalize(text, f_componentize);
        auto ptr    = parse_complex_selector(token_span(tokens), mode);
        if(!ptr)
        {
            return false;
        }
        *this = *ptr;
        return true;
    }

} // namespace yurba::html
