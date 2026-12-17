#ifndef YURBA_HTML_STYLESHEET_H
#define YURBA_HTML_STYLESHEET_H

#include <atomic>
#include <span>

#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <unordered_map>
#include <unordered_set>

#include "css_selector.h"
#include "css_tokenizer.h"
#include "id_hash.h"

namespace yurba::html
{

    struct raw_declaration
    {
        using vector = std::vector<raw_declaration>;

        std::string name;
        css_token_vector value;

        bool important = false;

        operator bool() const
        {
            return name != "";
        }
    };

    class raw_rule
    {
      public:
        using ptr    = std::shared_ptr<raw_rule>;
        using vector = std::vector<ptr>;

        enum rule_type
        {
            qualified,
            at
        };

        raw_rule(rule_type type, std::string name = {}) :
            type(type),
            name(std::move(name))
        {
        }

        rule_type type;
        std::string name; // at-rules only
        css_token_vector prelude;
        css_token        block;

        // filled on the parser thread; pre_block holds the rules of a conditional or @layer block
        struct preparsed_style
        {
            css_selector::vector                             selectors;
            document_mode                                    mode = no_quirks_mode;
            bool                                             split = false; // source is set
            std::string                                      source; // pack_declarations
        };
        std::shared_ptr<preparsed_style> pre_style;
        std::shared_ptr<vector>          pre_block;
        std::shared_ptr<vector>          nested;
    };

    // index buckets by the rightmost compound, most selective first
    enum selector_key_kind
    {
        key_never, // empty :is() or :where() because all its selectors were invalid; matches nothing
        key_id,
        key_class,
        key_tag,
        key_attr,
        key_root,
        key_host,
        key_other
    };
    inline uint64_t selector_key(selector_key_kind kind, string_id name)
    {
        return ((uint64_t) kind << 32) | (uint32_t) name;
    }

    // what a class, id or attribute change can restyle besides the element
    struct invalidation_set
    {
        bool                         whole    = false;
        // with whole: descendant levels that can match (.a > * is 1); 0 means all
        int                          whole_depth = -1;
        bool                         siblings = false;
        bool                         self     = false; // the name is in the element's own compound
        // slot or ancestor compound of a ::slotted() rule: only slotted elements in the subtree are affected
        bool                         slotted  = false;
        key_set                      keys;
    };

    class css
    {
        css_selector::vector m_selectors;
        // unique across sheets; caches holding selector pointers check it
        size_t m_version = next_version();
        // pointers to the remaining selectors stay valid
        size_t m_removal_version = next_version();
        static size_t next_version()
        {
            static std::atomic<size_t> counter{0};
            return ++counter;
        }
        // Selectors of one tree scope (css_selector::m_scope, -1 = every scope) indexed by the rightmost compound.
        // Shadow root sheets match only their own tree, not every element against every component's rules.
        using selector_list = std::vector<const css_selector*>;
        struct scope_index
        {
            id_map<selector_list> by_id;
            id_map<selector_list> by_class;
            id_map<selector_list> by_tag;
            // a compound with an empty :is() matches nothing and is in no list
            id_map<selector_list> by_attr;
            selector_list         root;
            selector_list         host; // :host, :host-context(): match the scope's host
            selector_list         other; // ascending m_pos (merged per element, not sorted)
            bool                  sorted = true;
        };
        // Added sheets are indexed incrementally (pending), not by rebuilding the whole index each time.
        struct selector_index
        {
            std::unordered_map<int, scope_index> scopes;
            // ::slotted() candidates for slotted elements, ::part() for elements with a part attribute
            selector_list                        slotted;
            selector_list                        part;
            bool                                 cross_sorted = true;
            bool                                 valid        = false;
            bool                                 pending      = false;
            // names in the rightmost compound affect the element, the others descendants and siblings
            id_set                   self_names[3];
            id_set                   other_names[3];
            id_map<invalidation_set> invalidations[3];
            id_set                   has_names[3];
            // before a sibling combinator inside :has()
            id_set                   has_sibling_names[3];
            bool                     indexing_has = false, indexing_has_sibling = false;
        };
        // record is false for the rightmost compound; key is its key unless whole
        struct invalidation_target
        {
            bool     record   = false;
            bool     whole    = false;
            bool     siblings = false;
            bool     slotted  = false;
            uint64_t key      = 0;
            int      depth    = 0; // with whole: child combinators up to the subject, 0 for a descendant combinator
        };
        void record_invalidation(int kind, string_id name, const invalidation_target& target) const;
        mutable selector_index m_index;
        // m_selectors[0, m_sorted) are in cascade order; sort_selectors merges in the rest
        size_t                 m_sorted = 0;
        // order of addition: after removals the count of selectors would give a new rule the order of an older one
        int                    m_next_order = 0;
        // added since the index was built
        mutable css_selector::vector m_unindexed;
        void                   build_index() const;
        void                   ensure_index() const;
        void                   index_selector(css_selector* sel) const;
        void index_compound(const css_element_selector& compound, bool self, const invalidation_target& target) const;

        // Keyed by full name ("a.b", anonymous "#n"); a layer goes away with the last removable sheet declaring it.
        struct layer_info
        {
            int                id = 0;   // css_selector::m_layer
            std::map<int, int> decl;     // sheet (0 if not removable) -> order of its first declaration
            int order() const { return decl.empty() ? 0 : std::min_element(decl.begin(), decl.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->second; }
        };
        int                               m_origin           = cascade_origin_author;
        std::map<std::string, layer_info> m_layers;
        std::map<int, int>                m_layer_rank; // id -> cascade position, from 1
        int                               m_layer_seq        = 0;  // declaration counter
        int                               m_layer_keys       = 0;
        bool                              m_layers_changed   = false; // an already used layer moved in the cascade
        int                               m_parsing_sheet    = 0;
        std::string                       m_layer;
        int                               m_anonymous_layers = 0;
        int                               layer_id(const std::string& name) const;
        int                               layer_order(const std::string& name) const;
        std::shared_ptr<const std::vector<container_query>> m_containers_ctx;
        std::string m_media_text;
        // shared by a sheet's rule_sources
        std::shared_ptr<const std::string> m_url_shared;
        std::shared_ptr<const std::string> m_media_shared;
        static const std::shared_ptr<const std::string>& shared_text(std::shared_ptr<const std::string>& last, const std::string& text)
        {
            if(!last || *last != text) last = std::make_shared<const std::string>(text);
            return last;
        }
        // enclosing @scope: :where(<start>), "" if unscoped; the limit is <root> :where(<end>)
        std::string m_scope_root;
        std::string m_scope_limit;
        std::string scoped_selectors(const css_token_vector& prelude) const;

      public:
        size_t version() const { return m_version; }
        // selectors the index should hold and does not (none, unless something went wrong); reindex() makes the
        // index anew
        size_t unindexed() const;
        // heap bytes of the selector index and the invalidation maps (document::sheet_stats)
        size_t index_bytes() const;
        void   reindex() { m_index.valid = false; }
        size_t removal_version() const { return m_removal_version; }
        // new orders for blocks of selectors, in this order and after all others (document::borrow_order)
        void   renumber(const std::vector<std::vector<css_selector*>>& blocks);
        // Puts selectors just added right after the order `after`: the others above it move up by their count. A rule
        // a script inserts into a sheet comes before the rules of later sheets (Fluent UI's Griffel adds base styles
        // to its first <style> after the atomic classes of later ones).
        void   place_after(int after, const css_selector::vector& fresh);
        const css_selector::vector& selectors() const
        {
            return m_selectors;
        }

        // for the rules parsed from now on
        void set_origin(int origin)
        {
            m_origin = origin;
        }

        // 0 unused, 1 only the element's styles can change, 2 descendants' and siblings' too
        int dependency(attr_select_type type, string_id name) const;
        // 0 no, 1 yes, 2 before a sibling combinator inside :has()
        int used_in_has(attr_select_type type, string_id name) const;

        template <class Input>
        void parse_css_stylesheet(const Input& input, const std::string& baseurl, const std::shared_ptr<document>& doc,
                                  const media_query_list_list::ptr& media = nullptr, bool top_level = true);
        // the document-independent part of parse_css_rules; runs on the parser thread
        static void preparse_rules(raw_rule::vector& rules, const std::string& baseurl, document_mode mode, int depth = 0);
        void        parse_block_rules(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
                                      const media_query_list_list::ptr& media);
        void parse_css_rules(const raw_rule::vector& rules, const std::string& baseurl, const std::shared_ptr<document>& doc,
                             const media_query_list_list::ptr& media = nullptr, bool top_level = true);

        void sort_selectors();
        void rank_layers();
        // true if an already used layer moved, so styled elements must be restyled
        bool take_layers_changed()
        {
            bool changed     = m_layers_changed;
            m_layers_changed = false;
            return changed;
        }
        // 0: not removable
        void set_parsing_sheet(int sheet) { m_parsing_sheet = sheet; }
        void remove_sheet(int sheet, css_selector::vector& removed);
        // keeps the rule's cascade position; touches only selectors in sheet (copies of identical sheets share the
        // rule_source)
        void replace_rule_selectors(const rule_source* src, int sheet, const css_selector::vector& fresh, css_selector::vector& removed);
        // For a sheet identical to an earlier one: copies its selectors for this scope and sheet, sharing declarations,
        // media and left compounds (reddit adds one 249 KB sheet 76 times).
        void add_copies(const css_selector::vector& originals, int scope, int sheet, css_selector::vector& added);
        // Copies of a sheet's selectors for another document: rule infos, media lists and rule texts of their own,
        // the declarations unparsed and bound to container; the compounds are shared. False if a rule's declarations
        // have no text to start from.
        static bool clone_selectors(const css_selector::vector& from, document_container* container, css_selector::vector& out);
        // the class, id and tag names its ancestors must have (css_selector::m_ancestor_names), once per selector
        static void note_ancestor_names(css_selector* sel);
        // adds what clone_selectors made, their scope and sheet already set
        void add_cloned(const css_selector::vector& selectors)
        {
            for(const auto& sel : selectors) add_selector(sel);
        }
        // In m_selectors order. scopes: the selector scopes whose rules apply in the element's tree, {-2} = all (no
        // shadow trees); host_scopes: those of its shadow tree if the element is a host, else none; slotted: assigned to
        // a slot.
        void candidates(string_id id, std::span<const string_id> classes, string_id tag, const string_map& attrs,
                        bool is_root, const std::vector<int>& scopes, const std::vector<int>& host_scopes, bool slotted,
                        std::vector<int>& out) const;
        // for names with dependency 2
        void invalidation_of(attr_select_type type, string_id name, invalidation_set& out) const;

      private:
        int         declare_layer(const std::string& name);
        std::string qualify_layer(const std::string& name) const;
        int         current_layer_index() const;

        void parse_nested_rules(const css_token_vector& parent, const raw_rule::vector& nested, const std::string& baseurl,

                                const std::shared_ptr<document>& doc, const media_query_list_list::ptr& media);

        bool parse_style_rule(const raw_rule::ptr& rule, const std::string& baseurl,
                              const std::shared_ptr<document>& doc, const media_query_list_list::ptr& media);
        void parse_import_rule(const raw_rule::ptr& rule, const std::string& baseurl,
                               const std::shared_ptr<document>& doc, const media_query_list_list::ptr& media);
        void parse_font_face_rule(const raw_rule::ptr& rule, const std::string& baseurl,
                                  const std::shared_ptr<document>& doc);
        void add_selector(const css_selector::ptr& selector);
    };

    class document_container;

    // CSS.supports()
    bool supports_condition(const std::string& condition, document_container* container);

    inline void css::add_selector(const css_selector::ptr& selector)
    {
        selector->m_order   = m_next_order++;
        selector->m_pos     = static_cast<int>(m_selectors.size());
        selector->m_indexed = false;
        m_selectors.push_back(selector);
        // a full build indexes everything anyway
        if(m_index.valid) m_unindexed.push_back(selector);
        m_index.pending = true;
        m_version = next_version();
    }

} // namespace yurba::html

#endif // YURBA_HTML_STYLESHEET_H
