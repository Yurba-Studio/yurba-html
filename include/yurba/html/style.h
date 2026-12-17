#ifndef YURBA_HTML_STYLE_H
#define YURBA_HTML_STYLE_H

#include <algorithm>
#include <optional>
#include <tuple>
#include <type_traits>
#include <vector>
#include "background.h"
#include "css_length.h"
#include "css_position.h"
#include "css_tokenizer.h"
#include "gradient.h"
#include "web_color.h"

namespace yurba::html
{
    class raw_rule;
    struct invalid
    {
    }; // "not found" in style::get_property
    struct inherit
    {
    };
    struct initial
    {
    }; // initial value, also for inherited properties
    struct unset
    {
    }; // also "revert": inherited properties inherit, others get the initial value

    // Cascade order: origin, then layer. Layer 0 (presentational hints) comes first, unlayered last.
    constexpr int cascade_origin_span   = 1 << 20;
    constexpr int cascade_unlayered     = cascade_origin_span - 1;
    constexpr int cascade_origin_ua     = 0;
    constexpr int cascade_origin_user   = 1;
    constexpr int cascade_origin_author = 2;
    // sorts by origin, then tree context (:host and ::slotted() rules are inner), then layer
    constexpr int cascade_order(int origin, int layer)
    {
        return (origin * 2 + 1) * cascade_origin_span + layer;
    }
    // inner-context rules lose when normal and win when !important: !important ranks compare reversed
    constexpr int cascade_inner_context_shift = cascade_origin_span;
    constexpr int cascade_animation = cascade_order(cascade_origin_author, cascade_unlayered) + 1;

    // The tree a declaration's rule is in, against the element's own: tree-scoped names in it (@keyframes) are
    // looked up there.
    enum rule_context : uint8_t
    {
        context_own,  // the element's tree, the style attribute
        context_host, // :host, from the element's shadow tree (inner context)
        context_slot, // ::slotted(), from the slot's tree (inner context)
        context_part, // ::part(), from the tree of the host the part is in
    };

    struct property_value
        : variant<invalid, inherit, initial, unset, int, int_vector, css_length, length_vector, float, web_color, std::vector<image>,
                  std::string, std::vector<std::string>, size_vector, css_token_vector>
    {
        bool m_important = false;
        bool m_has_var   = false; // a css_token_vector whose parsing waits for var() substitution
        int  m_order     = 0;
        int  m_cascade   = -1;    // -1 until added to a style
        bool m_revert    = false; // an unset that takes the UA origin's value if there is one
        rule_context m_context = context_own; // in the padding: no size change

        property_value() = default;
        template <class T>
        property_value(const T& val, bool important, bool has_var = false) :
            base(val),
            m_important(important),
            m_has_var(has_var)
        {
        }
    };

    // as written, for devtools
    struct declaration_source
    {
        std::string name;
        std::string value;
        bool        important = false;
    };
    using declaration_source_list = std::vector<declaration_source>;

    std::string pack_declarations(const declaration_source_list& decls);

    // A style rule as written, for devtools. Every rule has one, so the text is packed and the URL and media shared.
    struct rule_source
    {
        std::shared_ptr<const std::string> url_text;
        std::shared_ptr<const std::string> media_text; // null if none
        int                                origin = cascade_origin_author;
        // the selector list, NUL, then the packed declarations
        std::string                        packed;

        std::string             selector() const;
        declaration_source_list declarations() const;
        const std::string&      url() const;
        const std::string&      media() const; // "" if none
        void                    set_selector(const std::string& text);
        void                    set_declarations(const declaration_source_list& decls);
        void                    set_url(const std::string& url) { url_text = std::make_shared<const std::string>(url); }
    };

    declaration_source_list parse_declarations_source(const std::string& text);

    class html_tag;

    // inserting into a props_map moves the values after the insertion point
    static_assert(std::is_nothrow_move_constructible_v<property_value> && std::is_nothrow_move_assignable_v<property_value>);

    // A style's declarations by name, in name order, with the part of std::map's interface the styles use. Computing
    // an element looks up about 150 names and most are absent: a binary search over a contiguous key array beats a tree
    // walk, and the copy a shared style makes on its first write is two allocations, not one per declaration.
    // Unlike std::map's, iterators and references don't survive an insertion or an erasure.
    class props_map
    {
      public:
        using value_type     = std::pair<string_id, property_value>;
        using iterator       = std::vector<value_type>::iterator;
        using const_iterator = std::vector<value_type>::const_iterator;

        iterator       begin() { return m_items.begin(); }
        iterator       end() { return m_items.end(); }
        const_iterator begin() const { return m_items.begin(); }
        const_iterator end() const { return m_items.end(); }
        size_t         size() const { return m_items.size(); }
        bool           empty() const { return m_items.empty(); }
        void           clear()
        {
            m_keys.clear();
            m_items.clear();
        }

        const_iterator find(string_id key) const
        {
            const size_t i = index(key);
            return i < m_keys.size() && m_keys[i] == key ? m_items.begin() + static_cast<std::ptrdiff_t>(i) : m_items.end();
        }
        iterator find(string_id key)
        {
            const size_t i = index(key);
            return i < m_keys.size() && m_keys[i] == key ? m_items.begin() + static_cast<std::ptrdiff_t>(i) : m_items.end();
        }
        size_t count(string_id key) const { return find(key) != end() ? 1 : 0; }
        bool   contains(string_id key) const { return find(key) != end(); }

        template <class... Args> std::pair<iterator, bool> try_emplace(string_id key, Args&&... args)
        {
            const size_t i  = index(key);
            const auto   at = static_cast<std::ptrdiff_t>(i);
            if(i < m_keys.size() && m_keys[i] == key) return {m_items.begin() + at, false};
            m_keys.insert(m_keys.begin() + at, key);
            m_items.emplace(m_items.begin() + at, std::piecewise_construct, std::forward_as_tuple(key),
                            std::forward_as_tuple(std::forward<Args>(args)...));
            return {m_items.begin() + at, true};
        }
        template <class V> std::pair<iterator, bool> emplace(string_id key, V&& value)
        {
            return try_emplace(key, std::forward<V>(value));
        }
        property_value& operator[](string_id key) { return try_emplace(key).first->second; }
        iterator        erase(const_iterator it)
        {
            m_keys.erase(m_keys.begin() + (it - m_items.cbegin()));
            return m_items.erase(it);
        }
        size_t erase(string_id key)
        {
            auto it = find(key);
            if(it == end()) return 0;
            erase(it);
            return 1;
        }
        // takes items sorted by name, each name once, for an empty map
        void adopt_sorted(std::vector<value_type>&& items)
        {
            m_items = std::move(items);
            m_keys.resize(m_items.size());
            for(size_t i = 0; i < m_items.size(); i++) m_keys[i] = m_items[i].first;
        }

      private:
        size_t index(string_id key) const
        {
            return static_cast<size_t>(std::lower_bound(m_keys.begin(), m_keys.end(), key) - m_keys.begin());
        }
        std::vector<string_id>  m_keys; // m_items' names, searched
        std::vector<value_type> m_items;
    };

    bool grid_tracks_valid(const css_token_vector& tokens, bool auto_tracks);

    // a declaration block
    class style
    {
      public:
        using ptr    = std::shared_ptr<style>;
        using vector = std::vector<style::ptr>;

      private:
        // Copy-on-write, shared with similar elements (html_tag::share_styles_from); null until the first declaration.
        // props() in a non-const member makes the map private.
        std::shared_ptr<props_map>             m_props;
        // UA values the page overrode, for revert; null until there is one, shared copy-on-write like m_props
        std::shared_ptr<props_map>             m_ua_values;
        props_map& ua_values_w()
        {
            if(!m_ua_values) m_ua_values = std::make_shared<props_map>();
            else if(m_ua_values.use_count() > 1) m_ua_values = std::make_shared<props_map>(*m_ua_values);
            return *m_ua_values;
        }
        int                                    m_order_counter = 0;
        unsigned                               m_add_calls     = 0;

        // Sources queued instead of combined (queue()): the first read combines them in (flush()), and an element
        // that takes a cached style (share_props) never does. A class change over a map's markers matched the same
        // rules for each again and built the same declarations only to drop them.
        struct queued_source
        {
            std::shared_ptr<const style> src;
            int                          rank     = 0;
            bool                         attached = false;
            rule_context                 context  = context_own;
        };
        mutable std::vector<queued_source> m_queue;
        // has custom property declarations of its own, the queue aside: -1 until known (has_custom())
        mutable signed char                m_custom_state = -1;
        void flush() const;
        bool flush_fresh();

        static const props_map& no_props()
        {
            static const props_map none;
            return none;
        }
        const props_map& props() const
        {
            if(!m_queue.empty()) flush();
            return m_props ? *m_props : no_props();
        }
        props_map&       props()
        {
            if(!m_queue.empty()) flush();
            m_custom_state = -1;
            if(!m_props) m_props = std::make_shared<props_map>();
            else if(m_props.use_count() > 1) m_props = std::make_shared<props_map>(*m_props);
            return *m_props;
        }
        // read access from non-const members without copying
        const props_map& cprops() const { return props(); }
        // a var() declaration makes the order within the rule matter
        bool                                   m_has_vars      = false;
        // style attribute: its !important declarations beat !important ones in every layer
        bool                                   m_element_attached = false;
        bool                                   m_has_logical   = false; // here: fills the gap before the int
        int                                    m_cascade_rank  = cascade_order(cascade_origin_author, 0);
        static std::map<string_id, css_values> m_valid_values;
        static thread_local std::vector<string_id>* s_touched;

      public:
        int  cascade_rank() const { return m_cascade_rank; }
        void set_cascade_rank(int rank) { m_cascade_rank = rank; }
        void set_element_attached(bool on) { m_element_attached = on; }
        // also restamps existing declarations
        void restamp_cascade(int rank)
        {
            m_cascade_rank = rank;
            for(auto& prop : props()) prop.second.m_cascade = rank;
        }

        void add(const css_token_vector& tokens, const std::string& baseurl = "",
                 document_container* container = nullptr, declaration_source_list* source = nullptr);
        // without nested, nested style rules are dropped
        void add(css_token_vector&& tokens, const std::string& baseurl = "", document_container* container = nullptr,
                 declaration_source_list* source = nullptr, std::vector<std::shared_ptr<raw_rule>>* nested = nullptr);
        void add(const std::string& txt, const std::string& baseurl = "", document_container* container = nullptr);
        // a block's declarations as written plus nested rules; values are parsed later by rule_declarations
        static void split(css_token_vector&& tokens, declaration_source_list& source,
                          std::vector<std::shared_ptr<raw_rule>>* nested);
        // split() and pack_declarations() in one
        static std::string split_packed(css_token_vector&& tokens, std::vector<std::shared_ptr<raw_rule>>* nested);

        void add_property(string_id name, const css_token_vector& tokens, const std::string& baseurl = "",
                          bool important = false, document_container* container = nullptr);
        // reports dropped declarations; called on any thread
        using drop_hook = void (*)(const std::string& property, const std::string& value, bool unknown_property);
        static drop_hook s_drop_hook;
        void add_property(string_id name, const std::string& val, const std::string& baseurl = "",
                          bool important = false, document_container* container = nullptr);

        const property_value& get_property(string_id name) const;
        bool has_logical() const
        {
            if(!m_queue.empty()) flush();
            return m_has_logical;
        }
        // empty_id if none
        static string_id logical_counterpart(string_id name, int wm, bool rtl);
        // the keywords whose indexes are the property's int values; nullptr if it has none
        static const css_values* keywords(string_id name);
        static bool beats(const property_value& a, const property_value& b);

        bool empty() const
        {
            return props().empty();
        }

        // context: the tree of src's rule (stamped on its declarations); the inner ones go through
        // combine_inner_context()
        void combine(const style& src, rule_context context = context_own);
        void combine_inner_context(const style& src, rule_context context = context_host);
        // combine() or combine_inner_context() when the declarations are first read, at the cascade rank and
        // attachment set now
        void queue(const std::shared_ptr<const style>& src, rule_context context);
        static bool inner_context(rule_context c) { return c == context_host || c == context_slot; }
        bool queued() const { return !m_queue.empty(); }
        // a queued source has var()
        bool vars_queued() const { return queue_has_vars(); }
        // combines the queue in now
        void build() const
        {
            if(!m_queue.empty()) flush();
        }
        void clear()
        {
            m_queue.clear();
            m_props.reset();
            m_ua_values.reset();
            m_custom_state = -1;
        }

        const props_map& properties() const { return props(); }
        // The declarations as a shared block: an element whose cascade gave the same ones takes it instead of
        // keeping its own copy. Writes copy first (props()).
        const std::shared_ptr<props_map>& shared_props() const
        {
            if(!m_queue.empty()) flush();
            return m_props;
        }
        const std::shared_ptr<props_map>& shared_ua_values() const
        {
            if(!m_queue.empty()) flush();
            return m_ua_values;
        }
        // what a style cache entry keeps besides the declarations, for elements that take them without building
        struct build_state
        {
            int  order_counter = 0;
            bool has_logical   = false;
            bool has_vars      = false;
        };
        build_state state() const
        {
            if(!m_queue.empty()) flush();
            return {m_order_counter, m_has_logical, m_has_vars};
        }
        // the queue, unbuilt, is dropped
        void share_props(const std::shared_ptr<props_map>& from, const std::shared_ptr<props_map>& ua_values)
        {
            m_queue.clear();
            m_props        = from;
            m_ua_values    = ua_values;
            m_custom_state = -1;
        }
        void share_props(const std::shared_ptr<props_map>& from, const std::shared_ptr<props_map>& ua_values, const build_state& st)
        {
            share_props(from, ua_values);
            m_order_counter = st.order_counter;
            m_has_logical   = st.has_logical;
            m_has_vars      = st.has_vars;
        }
        // Another element's declarations whose sources differ from this one's queue only in the declarations of
        // names: those are taken from the queue, the rest from the other element. False, with nothing changed, if
        // the queue can't give them alone (revert, var(), the other's UA values for them). spare: a map made by an earlier
        // call from the same from, held by nothing else, edited in place instead of copying from.
        bool share_props_except(const std::shared_ptr<props_map>& from, const std::shared_ptr<props_map>& ua_values,
                                const build_state& st, std::initializer_list<string_id> names,
                                std::shared_ptr<props_map> spare = nullptr);
        // custom property declarations, queued ones included, without building
        bool has_custom() const;
        // copies the declarations into blocks allocated now: they were built on the scratch heap and stay
        void rehome()
        {
            if(!m_queue.empty()) flush();
            if(m_props) m_props = std::make_shared<props_map>(*m_props);
            if(m_ua_values) m_ua_values = std::make_shared<props_map>(*m_ua_values);
        }
        // puts a declaration back as it was (the one an animated value replaced)
        void set_parsed(string_id name, const property_value& value) { props()[name] = value; }
        template <class F> void erase_properties(F&& drop)
        {
            for(auto it = props().begin(); it != props().end();)
            {
                if(drop(it->first)) it = props().erase(it);
                else ++it;
            }
        }
        void subst_vars(const html_tag* el);
        // What subst_vars changed (nullopt: removed); the style cache replays it.
        struct subst_delta
        {
            std::vector<std::pair<string_id, std::optional<property_value>>> props, ua_values;
            int  order_counter = 0;
            bool has_logical   = false;
            bool has_vars      = false;
            // custom properties as the parent had them; ancestors can change these without changing their style
            std::vector<std::pair<string_id, std::optional<std::string>>> vars;
        };
        static bool subst_vars_still(const html_tag* el, const subst_delta& delta);
        // false if there was nothing to substitute: the empty delta would be wrong for a freshly matched style
        bool subst_vars(const html_tag* el, subst_delta& delta);
        void apply_delta(const subst_delta& delta);
        using var_decls = std::vector<std::pair<string_id, property_value>>;
        // merges: a recomputation without the earlier declarations only adds the style attribute
        void save_vars(var_decls& out) const
        {
            // the queue only matters when it has var() or there are declarations it could replace
            if(!m_queue.empty() && (m_props && !m_props->empty() || queue_has_vars())) flush();
            if(!m_props) return;
            for(const auto& prop : *m_props)
            {
                if(!prop.second.m_has_var) continue;
                auto it = std::find_if(out.begin(), out.end(), [&](const auto& d) { return d.first == prop.first; });
                if(it != out.end()) it->second = prop.second;
                else out.push_back(prop);
            }
        }
        void restore_vars(const var_decls& decls)
        {
            for(const auto& decl : decls) props()[decl.first] = decl.second;
        }
        template <class F> void for_each_custom(F&& f) const
        {
            if(!has_custom()) return;
            for(const auto& p : props())
            {
                if(!p.second.template is<css_token_vector>()) continue;
                const std::string& n = _s(p.first);
                if(n.size() > 2 && n[0] == '-' && n[1] == '-') f(p.first, p.second.template get<css_token_vector>());
            }
        }
        std::string custom_properties_text() const;

      private:
        bool queue_has_vars() const;
        // var() somewhere, queued or not, without building
        bool has_var_declarations() const;
        void inherit_property(string_id name, bool important);
        void revert_property(string_id name, bool important);
        // initial and unset, also for a shorthand's longhands
        template <class T> void keyword_property(string_id name, const T& keyword, bool important);

        // mask = true parses the mask shorthand into mask-* properties
        void parse_background(const css_token_vector& tokens, const std::string& baseurl, bool important,
                              document_container* container, bool mask = false);
        bool parse_bg_layer(const css_token_vector& tokens, document_container* container, background& bg,
                            bool final_layer, bool mask = false);
        void parse_background_image(const css_token_vector& tokens, const std::string& baseurl, bool important,
                                    document_container* container, bool mask = false);

        void parse_keyword_comma_list(string_id name, const css_token_vector& tokens, bool important);
        void parse_background_position(const css_token_vector& tokens, bool important, bool mask = false);
        void parse_background_size(const css_token_vector& tokens, bool important, bool mask = false);

        void parse_border(const css_token_vector& tokens, bool important, document_container* container);
        void parse_outline(const css_token_vector& tokens, bool important, document_container* container);
        void parse_border_side(string_id name, const css_token_vector& tokens, bool important,
                               document_container* container);
        void parse_border_radius(const css_token_vector& tokens, bool important);

        bool parse_list_style_image(const css_token& tok, std::string& url);
        void parse_list_style(const css_token_vector& tokens, const std::string& baseurl, bool important);

        void parse_font(css_token_vector tokens, bool important);
        void parse_font_variant(const css_token_vector& tokens, bool important);
        void parse_text_decoration(const css_token_vector& tokens, bool important, document_container* container);
        bool parse_text_decoration_color(const css_token& token, bool important, document_container* container);
        void parse_text_decoration_line(const css_token_vector& tokens, bool important);

        void parse_text_emphasis(const css_token_vector& tokens, bool important, document_container* container);
        bool parse_text_emphasis_color(const css_token& token, bool important, document_container* container);
        void parse_text_emphasis_position(const css_token_vector& tokens, bool important);

        void parse_flex_flow(const css_token_vector& tokens, bool important);
        void parse_flex(const css_token_vector& tokens, bool important);
        void parse_align_self(string_id name, const css_token_vector& tokens, bool important);
        bool parse_grid_template(const css_token_vector& tokens, bool important); // false: invalid, nothing set
        void parse_grid(const css_token_vector& tokens, bool important);
        void parse_grid_placement(string_id name, const css_token_vector& tokens, bool important);
        static bool container_type_value(const css_token_vector& tokens, int& type, int& scroll_state);
        void        parse_container_type(const css_token_vector& tokens, bool important);
        void parse_offset(const css_token_vector& tokens, bool important);
        void parse_container_name(const css_token_vector& tokens, bool important);
        void parse_container(const css_token_vector& tokens, bool important);
        void parse_place(string_id name, const css_token_vector& tokens, bool important);

        void add_parsed_property(string_id name, const property_value& propval);
        void add_property_impl(string_id name, const css_token_vector& value, const std::string& baseurl, bool important,
                               document_container* container);
        void add_length_property(string_id name, const css_token& val, const css_values& keywords, int options,
                                 bool important);
        template <class T> void add_four_properties(string_id top_name, T val[4], int n, bool important);
        void                    remove_property(string_id name, bool important);
    };

    bool parse_url(const css_token& token, std::string& url);
    bool parse_length(const css_token& tok, css_length& length, int options, css_values keywords = {});
    bool parse_angle(const css_token& tok, float& angle, bool percents_allowed = false);
    bool parse_bg_position(const css_token_vector& tokens, int& index, css_length& x, css_length& y,
                           bool convert_keywords_to_percents);

    template <typename Enum>
    bool parse_keyword(const css_token& tok, Enum& val, css_values keywords, int first_keyword_value = 0)
    {
        auto idx = keywords.value_index(tok.ident());
        if(!idx.has_value())
        {
            return false;
        }
        val = static_cast<Enum>(first_keyword_value + *idx);
        return true;
    }

} // namespace yurba::html

#endif // YURBA_HTML_STYLE_H
