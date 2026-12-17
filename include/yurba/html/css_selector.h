#ifndef YURBA_HTML_CSS_SELECTOR_H
#define YURBA_HTML_CSS_SELECTOR_H

#include <utility>
#include <cstdint>
#include <algorithm>
#include <iterator>
#include <tuple>

#include "string_id.h"
#include "css_tokenizer.h"
#include "media_query.h"
#include "style.h"
#include <atomic>
#include <mutex>

namespace yurba::html
{
    // 16 bits each (every selector has one): saturates rather than wraps
    struct selector_specificity
    {
        uint16_t a;
        uint16_t b;
        uint16_t c;
        uint16_t d;

        explicit selector_specificity(int va = 0, int vb = 0, int vc = 0, int vd = 0) :
            a(clamp16(va)),
            b(clamp16(vb)),
            c(clamp16(vc)),
            d(clamp16(vd))
        {
        }
        static uint16_t clamp16(int v) { return static_cast<uint16_t>(std::clamp(v, 0, 0xFFFF)); }

        void operator+=(const selector_specificity& val)
        {
            a = clamp16(a + val.a);
            b = clamp16(b + val.b);
            c = clamp16(c + val.c);
            d = clamp16(d + val.d);
        }

        bool operator==(const selector_specificity& val) const
        {
            return a == val.a && b == val.b && c == val.c && d == val.d;
        }

        bool operator!=(const selector_specificity& val) const
        {
            return a != val.a || b != val.b || c != val.c || d != val.d;
        }

        bool operator>(const selector_specificity& val) const
        {
            return std::tie(a, b, c, d) > std::tie(val.a, val.b, val.c, val.d);
        }

        bool operator>=(const selector_specificity& val) const
        {
            return !(val > *this);
        }

        bool operator<=(const selector_specificity& val) const
        {
            return !((*this) > val);
        }

        bool operator<(const selector_specificity& val) const
        {
            return (*this) <= val && (*this) != val;
        }
    };

    enum attr_select_type : uint8_t
    {
        select_class,
        select_id,
        select_attr,
        select_pseudo_class,
        select_pseudo_element,
    };

    enum attr_matcher : char
    {
        attribute_exists                    = 0,
        attribute_equals                    = '=',
        attribute_contains_string           = '*', // *=
        attribute_contains_word             = '~', // ~=
        attribute_starts_with_string        = '^', // ^=
        attribute_starts_with_string_hyphen = '|', // |=
        attribute_ends_with_string          = '$', // $=
    };

    class css_selector;
    class html_tag;

    // id, class, attribute, pseudo-class or pseudo-element selector
    struct css_attribute_selector
    {
        using vector = std::vector<css_attribute_selector>;

        // what few parts have, behind one pointer: 24 bytes a part instead of 40 (every class, id and pseudo-class
        // of every selector)
        struct rare
        {
            std::string                                value;         // [name=value], :lang(value)
            std::vector<std::shared_ptr<css_selector>> selector_list; // :not(selector_list)
            int                                        a = 0;
            int                                        b = 0;         // :nth-child(an+b of selector_list)
        };

        attr_select_type type;
        attr_matcher     matcher        = attribute_exists; // <attr-matcher>   = ~= |= ^= $= *=
        bool             caseless_match = false;            // value is matched ASCII case-insensitively
        // :is()/:where()/:not() without pseudo-classes inside: matched up front instead of being deferred with the
        // pseudo-classes (":is(.a .b):hover" from CSS nesting was re-matched on every element)
        bool             static_list = false;
        string_id        prefix = empty_id; // [prefix|name]
        string_id        name   = empty_id; // .name, #name, [name], :name
        std::unique_ptr<rare> m_rare;

        const std::string& value() const
        {
            static const std::string none;
            return m_rare ? m_rare->value : none;
        }
        const std::vector<std::shared_ptr<css_selector>>& selector_list() const
        {
            static const std::vector<std::shared_ptr<css_selector>> none;
            return m_rare ? m_rare->selector_list : none;
        }
        int  a() const { return m_rare ? m_rare->a : 0; }
        int  b() const { return m_rare ? m_rare->b : 0; }
        rare& edit_rare()
        {
            if(!m_rare) m_rare = std::make_unique<rare>();
            return *m_rare;
        }
        std::string& edit_value() { return edit_rare().value; }
        std::vector<std::shared_ptr<css_selector>>& edit_selector_list() { return edit_rare().selector_list; }
        void set_value(std::string v)
        {
            if(v.empty() && !m_rare) return;
            edit_rare().value = std::move(v);
        }
        void set_selector_list(std::vector<std::shared_ptr<css_selector>> list)
        {
            if(list.empty() && !m_rare) return;
            edit_rare().selector_list = std::move(list);
        }
        void set_nth(int a, int b)
        {
            if(!a && !b && !m_rare) return;
            edit_rare().a = a;
            edit_rare().b = b;
        }

        css_attribute_selector() :
            type(select_class)
        {
        }
        css_attribute_selector(attr_select_type type, const std::string& name = "") :
            type(type),
            prefix(empty_id),
            name(_id(name))
        {
        }
        css_attribute_selector(attr_select_type type, string_id name) :
            type(type),
            prefix(empty_id),
            name(name)
        {
        }
        css_attribute_selector(const css_attribute_selector& o) :
            type(o.type),
            matcher(o.matcher),
            caseless_match(o.caseless_match),
            static_list(o.static_list),
            prefix(o.prefix),
            name(o.name),
            m_rare(o.m_rare ? std::make_unique<rare>(*o.m_rare) : nullptr)
        {
        }
        css_attribute_selector(css_attribute_selector&&) noexcept = default;
        css_attribute_selector& operator=(const css_attribute_selector& o)
        {
            if(this != &o) *this = css_attribute_selector(o);
            return *this;
        }
        css_attribute_selector& operator=(css_attribute_selector&&) noexcept = default;

        operator bool() const
        {
            return name != empty_id;
        }
    };

    enum css_combinator : uint8_t
    {
        combinator_descendant       = ' ',
        combinator_child            = '>',
        combinator_adjacent_sibling = '+',
        combinator_general_sibling  = '~'
    };

    // A compound's subclass and pseudo-element selectors, read-only (they live in a css_selector_body)
    class css_attr_span
    {
        const css_attribute_selector* m_first = nullptr;
        const css_attribute_selector* m_last  = nullptr;

      public:
        using const_iterator = const css_attribute_selector*;

        css_attr_span() = default;
        css_attr_span(const css_attribute_selector* first, size_t count) :
            m_first(first),
            m_last(first + count)
        {
        }
        const_iterator                begin() const { return m_first; }
        const_iterator                end() const { return m_last; }
        size_t                        size() const { return static_cast<size_t>(m_last - m_first); }
        bool                          empty() const { return m_first == m_last; }
        const css_attribute_selector& operator[](size_t i) const { return m_first[i]; }
        const css_attribute_selector& front() const { return *m_first; }
        const css_attribute_selector& back() const { return m_last[-1]; }
    };

    // compound selector (div.class:hover) as matching and indexing read it: a view into a css_selector_body
    struct css_element_selector
    {
        string_id     m_prefix = empty_id;
        string_id     m_tag    = empty_id;
        css_attr_span m_attrs; // subclass and pseudo-element selectors
    };

    // a compound while it is parsed
    struct css_compound_builder
    {
        string_id                           m_prefix = empty_id;
        string_id                           m_tag    = empty_id;
        std::vector<css_attribute_selector> m_attrs;
        css_combinator                      m_combinator = combinator_descendant; // to the compound on its left
    };

    // A complex selector's compounds (rightmost first) with their combinators and parts, in one block. Shared by the
    // copies of a selector (shadow roots' copies of a sheet, cached sheets) and never changed once made. Before, each
    // compound was a css_selector of its own and each compound's parts a block of their own.
    class css_selector_body
    {
        struct compound
        {
            string_id prefix;
            string_id tag;
            uint16_t  first; // its parts in attrs()
            uint16_t  count;
        };
        mutable std::atomic<int> m_refs{1};
        uint16_t                 m_count      = 0; // compounds
        uint16_t                 m_attr_count = 0;
        // then compound[m_count], css_combinator[m_count], padding, css_attribute_selector[m_attr_count]

        static size_t attrs_offset(size_t count)
        {
            const size_t align = alignof(css_attribute_selector);
            return (sizeof(css_selector_body) + count * (sizeof(compound) + sizeof(css_combinator)) + align - 1) & ~(align - 1);
        }
        compound*                     compounds_w() { return reinterpret_cast<compound*>(this + 1); }
        const compound*               compounds() const { return reinterpret_cast<const compound*>(this + 1); }
        css_combinator*               combinators_w() { return reinterpret_cast<css_combinator*>(compounds_w() + m_count); }
        const css_combinator*         combinators() const { return reinterpret_cast<const css_combinator*>(compounds() + m_count); }
        css_attribute_selector*       attrs_w() { return reinterpret_cast<css_attribute_selector*>(reinterpret_cast<char*>(this) + attrs_offset(m_count)); }
        const css_attribute_selector* attrs() const
        {
            return reinterpret_cast<const css_attribute_selector*>(reinterpret_cast<const char*>(this) + attrs_offset(m_count));
        }
        static css_selector_body* allocate(size_t compounds, size_t attrs);
        static void               destroy(const css_selector_body* b);

      public:
        // intrusive: no control block, one pointer
        class ptr
        {
            const css_selector_body* m_p = nullptr;

          public:
            ptr() = default;
            explicit ptr(const css_selector_body* p) : m_p(p) {} // takes the reference make() returned
            ptr(const ptr& o) : m_p(o.m_p)
            {
                if(m_p) m_p->m_refs.fetch_add(1, std::memory_order_relaxed);
            }
            ptr(ptr&& o) noexcept : m_p(o.m_p) { o.m_p = nullptr; }
            ptr& operator=(ptr o) noexcept
            {
                std::swap(m_p, o.m_p);
                return *this;
            }
            ~ptr()
            {
                if(m_p && m_p->m_refs.fetch_sub(1, std::memory_order_acq_rel) == 1) destroy(m_p);
            }
            const css_selector_body* get() const { return m_p; }
            explicit operator bool() const { return m_p != nullptr; }
            bool     unique() const { return m_p && m_p->m_refs.load(std::memory_order_acquire) == 1; }
        };

        css_selector_body() = default;
        css_selector_body(const css_selector_body&)            = delete;
        css_selector_body& operator=(const css_selector_body&) = delete;

        // compounds rightmost first; their parts are moved out
        static ptr make(std::vector<css_compound_builder>& compounds);
        // a copy without part i of the rightmost compound (::slotted() and ::part() match the rest on the slot or host)
        ptr without_rightmost_attr(size_t i) const;
        // the one with a type selector "" and nothing else, for a selector that was never parsed
        static const css_selector_body& empty();

        size_t               size() const { return m_count; }
        size_t               attr_count() const { return m_attr_count; }
        css_element_selector compound_at(size_t i) const
        {
            const compound& c = compounds()[i];
            return {c.prefix, c.tag, css_attr_span(attrs() + c.first, c.count)};
        }
        css_combinator combinator_at(size_t i) const { return combinators()[i]; }
        // only while the block is not shared yet: the leading combinator of a :has() argument
        void set_combinator(size_t i, css_combinator c) const { const_cast<css_selector_body*>(this)->combinators_w()[i] = c; }
        // bytes of the block (document::sheet_stats)
        size_t bytes() const { return attrs_offset(m_count) + m_attr_count * sizeof(css_attribute_selector); }
    };

    // A compound in its complex selector, and the way to the compounds on its left: what a css_selector with
    // m_left and m_right was
    class css_compound_ref
    {
        const css_selector_body* m_b = nullptr;
        uint32_t                 m_i = 0;

      public:
        css_compound_ref() = default;
        css_compound_ref(const css_selector_body* b, uint32_t i) :
            m_b(b),
            m_i(i)
        {
        }
        explicit operator bool() const { return m_b && m_i < m_b->size(); }
        css_element_selector right() const { return m_b->compound_at(m_i); }
        string_id            tag() const { return right().m_tag; }
        css_attr_span        attrs() const { return right().m_attrs; }
        // to the compound on the left; for the leftmost, the leading combinator of a :has() argument
        css_combinator   combinator() const { return m_b->combinator_at(m_i); }
        bool             has_left() const { return m_i + 1 < m_b->size(); }
        css_compound_ref left() const { return has_left() ? css_compound_ref(m_b, m_i + 1) : css_compound_ref(); }
        css_compound_ref leftmost() const { return css_compound_ref(m_b, static_cast<uint32_t>(m_b->size() - 1)); }
        uint32_t         index() const { return m_i; }
        const css_selector_body* body() const { return m_b; }
        bool operator==(const css_compound_ref& o) const { return m_b == o.m_b && m_i == o.m_i; }
    };

    // An element's ancestors' tags, ids and classes, 2 bits of 512 each; smaller filters fill up on deep trees.
    struct css_bloom
    {
        uint64_t w[8] = {};

        void add(string_id id)
        {
            uint32_t h = static_cast<uint32_t>(id) * 2654435761u;
            set(h >> 23);
            set((h * 0x9E3779B1u) >> 23);
        }
        void set(uint32_t bit) { w[bit >> 6] |= 1ull << (bit & 63); }
        bool empty() const
        {
            for(uint64_t x : w)
                if(x) return false;
            return true;
        }
        bool may_have_all(const css_bloom& need) const
        {
            for(int i = 0; i < 8; i++)
                if((w[i] & need.w[i]) != need.w[i]) return false;
            return true;
        }
    };

    // Counting bloom filter of ancestor names during a top-down styling walk; names are removed after the children.
    class css_ancestor_filter
    {
        uint16_t m_counts[4096] = {};

        static uint32_t hash(string_id id) { return static_cast<uint32_t>(id) * 2654435761u; }
        static uint32_t pos1(string_id id) { return hash(id) >> 20; }
        static uint32_t pos2(string_id id) { return (hash(id) * 0x9E3779B1u) >> 20; }

    public:
        void clear() { std::fill(std::begin(m_counts), std::end(m_counts), uint16_t(0)); }
        void add(string_id id)
        {
            m_counts[pos1(id)]++;
            m_counts[pos2(id)]++;
        }
        void remove(string_id id)
        {
            m_counts[pos1(id)]--;
            m_counts[pos2(id)]--;
        }
        bool may_have(string_id id) const { return m_counts[pos1(id)] != 0 && m_counts[pos2(id)] != 0; }
        bool may_have_all(const std::vector<string_id>& ids) const
        {
            for(string_id id : ids)
                if(!may_have(id)) return false;
            return true;
        }
    };

    // size conditions are media conditions on the container's size
    struct container_query
    {
        std::vector<std::string> names;
        media_query_list         condition;
    };

    // names a matching element's ancestors must have
    struct css_ancestor_names
    {
        css_bloom                bloom;
        std::vector<string_id>   ids;
        mutable std::atomic<int> m_refs{0}; // css_names_ptr
    };

    // a shared css_ancestor_names in one pointer (no control block: every selector has the field)
    class css_names_ptr
    {
        const css_ancestor_names* m_p = nullptr;

      public:
        css_names_ptr() = default;
        explicit css_names_ptr(const css_ancestor_names* p) : m_p(p)
        {
            if(m_p) m_p->m_refs.fetch_add(1, std::memory_order_relaxed);
        }
        css_names_ptr(const css_names_ptr& o) : css_names_ptr(o.m_p) {}
        css_names_ptr(css_names_ptr&& o) noexcept : m_p(o.m_p) { o.m_p = nullptr; }
        css_names_ptr& operator=(css_names_ptr o) noexcept
        {
            std::swap(m_p, o.m_p);
            return *this;
        }
        ~css_names_ptr() { reset(); }
        void reset()
        {
            if(m_p && m_p->m_refs.fetch_sub(1, std::memory_order_acq_rel) == 1) delete m_p;
            m_p = nullptr;
        }
        const css_ancestor_names* get() const { return m_p; }
        const css_ancestor_names* operator->() const { return m_p; }
        explicit operator bool() const { return m_p != nullptr; }
    };

    // A style rule's declarations, shared by its selectors. Parsed lazily like Chrome does: most rules of a big
    // sheet never match, and their parsed values were most of its memory. Until then only the packed text
    // (rule_source) is kept. YURBA_HTML_EAGER_DECLARATIONS=1 parses them up front.
    class rule_declarations
    {
        // no mutex of its own: one took 80 of the object's 136 bytes, for every rule of every sheet; the parse
        // locks one of a few shared ones (css_selector.cpp)
        mutable style::ptr            m_style;
        const rule_source*            m_text = nullptr; // unparsed declarations: the rule's own (css_rule_info)
        document_container*           m_container = nullptr;
        std::atomic<int>              m_rank{0};   // cascade rank given to the declarations
        mutable std::atomic<bool>     m_parsed{false};

        void parse() const;

      public:
        rule_declarations() = default;
        rule_declarations(const rule_declarations&)            = delete;
        rule_declarations& operator=(const rule_declarations&) = delete;
        // text outlives this (both are in one css_rule_info)
        void init(const rule_source* text, document_container* container, int rank);

        // never null
        const style::ptr& get() const
        {
            if(!m_parsed.load(std::memory_order_acquire)) parse();
            return m_style;
        }
        bool parsed() const { return m_parsed.load(std::memory_order_acquire); }
        int  rank() const { return m_rank.load(std::memory_order_relaxed); }
        // the unparsed declarations
        const rule_source* text() const { return m_text; }
        // layer order changed: restamp the parsed declarations
        void restamp(int rank);
        // copies made before their document was known (document::preparse_stylesheet)
        void set_container(document_container* container) { m_container = container; }
    };

    // A style rule: what its selectors share, its text and its declarations in one block (they were three, each with a
    // shared pointer's control block)
    struct css_rule_info
    {
        media_query_list_list::ptr                           media;      // null if none
        std::shared_ptr<const std::vector<container_query>> containers; // all must match; null if none
        rule_source                                          source;
        rule_declarations                                    decls;      // parsed from source on first use

        css_rule_info() = default;
        css_rule_info(const css_rule_info&)            = delete;
        css_rule_info& operator=(const css_rule_info&) = delete;
    };

    class css_selector // complex selector: div + p
    {
      public:
        using ptr    = std::shared_ptr<css_selector>;
        using vector = std::vector<css_selector::ptr>;

        // 72 bytes, 96 with the shared pointer's block (128 before compounds went into css_selector_body)
        selector_specificity       m_specificity;
        int                        m_order = 0;
        // -1 outside author style sheets: matches in every scope
        int                        m_scope = -1;
        // the compounds; copies share it (css_selector_body)
        css_selector_body::ptr     m_body;
        // null for a selector that isn't a rule's (querySelector(), :is() arguments)
        std::shared_ptr<const css_rule_info> m_rule;
        // null if none; on the heap since few selectors have any
        css_names_ptr              m_ancestor_names;
        int                        m_sheet = 0;
        int                        m_layer = 0;
        // ::slotted() or ::part(): the rightmost compound matches the slot or host
        bool                       m_cross_scope = false;
        // in css::m_index; m_pos is its index in css::m_selectors (kept by sort_selectors)
        bool                       m_indexed = false;
        // attributes already collected by document::update_share_cache
        bool                       m_share_scanned = false;
        // m_ancestor_names are set (css::index_selector); copies share them
        bool                       m_names_known = false;
        // document::apply_state_notes: per state (:hover, :active, :focus...) two bits, known and used
        mutable uint32_t           m_state_uses = 0;
        int                        m_pos     = 0;

        // the rightmost compound with the way to the others
        css_compound_ref chain() const { return css_compound_ref(m_body ? m_body.get() : &css_selector_body::empty(), 0); }
        css_element_selector right() const { return chain().right(); }
        // more than one compound
        bool has_left() const { return chain().has_left(); }

        // parsed on first call; null if none
        const style::ptr& rule_style() const
        {
            static const style::ptr none;
            return m_rule ? m_rule->decls.get() : none;
        }
        const media_query_list_list::ptr& media_query() const
        {
            static const media_query_list_list::ptr none;
            return m_rule ? m_rule->media : none;
        }
        const std::shared_ptr<const std::vector<container_query>>& containers() const
        {
            static const std::shared_ptr<const std::vector<container_query>> none;
            return m_rule ? m_rule->containers : none;
        }
        // null if not a rule's; shared by the rule's selectors
        rule_declarations* decls() const { return m_rule ? const_cast<rule_declarations*>(&m_rule->decls) : nullptr; }
        // the rule as written (devtools, CSSOM), keeping the rule alive; null if not a rule's
        std::shared_ptr<rule_source> source() const
        {
            return m_rule ? std::shared_ptr<rule_source>(m_rule, const_cast<rule_source*>(&m_rule->source)) : nullptr;
        }
        // the same without a reference, to compare
        const rule_source* source_ptr() const { return m_rule ? &m_rule->source : nullptr; }

        bool parse(const std::string& text, document_mode mode);
        void calc_specificity();
        bool is_media_valid() const;
        void add_media_to_doc(document* doc) const;
    };

#if INTPTR_MAX == INT64_MAX
    // a selector of every rule and a part of every compound: keep them from growing back by accident
    static_assert(sizeof(css_attribute_selector) == 24);
    static_assert(sizeof(css_selector) == 72);
#endif

    inline bool css_selector::is_media_valid() const
    {
        if(!media_query())
        {
            return true;
        }
        return media_query()->is_used();
    }

    inline bool operator>(const css_selector& v1, const css_selector& v2)
    {
        if(v1.m_specificity == v2.m_specificity)
        {
            return (v1.m_order > v2.m_order);
        }
        return (v1.m_specificity > v2.m_specificity);
    }

    inline bool operator<(const css_selector& v1, const css_selector& v2)
    {
        if(v1.m_specificity == v2.m_specificity)
        {
            return (v1.m_order < v2.m_order);
        }
        return (v1.m_specificity < v2.m_specificity);
    }

    inline bool operator>(const css_selector::ptr& v1, const css_selector::ptr& v2)
    {
        return (*v1 > *v2);
    }

    inline bool operator<(const css_selector::ptr& v1, const css_selector::ptr& v2)
    {
        return (*v1 < *v2);
    }

    class used_selector
    {
      public:
        css_selector::ptr m_selector;
        bool              m_used;

        used_selector(css_selector::ptr selector, bool used) :
            m_selector(std::move(selector)),
            m_used(used)
        {
        }
        bool operator==(const used_selector& o) const { return m_selector == o.m_selector && m_used == o.m_used; }
    };

    // The rules an element matched, in cascade order. Elements with the same list share one copy (the computed
    // style cache hands it out), so reads go through the const members and edit() gives the element its own.
    class used_list
    {
        std::shared_ptr<std::vector<used_selector>> m_items;
        static const std::vector<used_selector>& none()
        {
            static const std::vector<used_selector> empty;
            return empty;
        }

      public:
        const std::vector<used_selector>& get() const { return m_items ? *m_items : none(); }
        std::vector<used_selector>&       edit()
        {
            if(!m_items) m_items = std::make_shared<std::vector<used_selector>>();
            else if(m_items.use_count() > 1) m_items = std::make_shared<std::vector<used_selector>>(*m_items);
            return *m_items;
        }
        std::vector<used_selector>::const_iterator begin() const { return get().begin(); }
        std::vector<used_selector>::const_iterator end() const { return get().end(); }
        size_t                size() const { return get().size(); }
        bool                  empty() const { return get().empty(); }
        const used_selector&  operator[](size_t i) const { return get()[i]; }
        void                  clear() { m_items.reset(); }
        // copies the list into a block allocated now: it was built on the scratch heap and stays
        void rehome()
        {
            if(m_items) m_items = std::make_shared<std::vector<used_selector>>(*m_items);
        }
        bool same(const used_list& o) const { return m_items == o.m_items || get() == o.get(); }
    };

    enum
    {
        strict_mode            = 0,
        forgiving_mode         = 1,
        forbid_pseudo_elements = 1u << 1u,
    };

    css_selector::vector parse_selector_list(const css_token_vector& tokens, int options, document_mode mode);
    // @supports selector(): forgiving lists fail if any of their selectors is dropped
    css_selector::vector parse_selector_list_unforgiving(const css_token_vector& tokens, document_mode mode);
} // namespace yurba::html

#endif // YURBA_HTML_CSS_SELECTOR_H
