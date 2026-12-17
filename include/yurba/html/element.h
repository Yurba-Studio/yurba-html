#ifndef YURBA_HTML_ELEMENT_H
#define YURBA_HTML_ELEMENT_H

#include "types.h"
#include "live_count.h"
#include "css_properties.h"
#include "stylesheet.h"
#include <functional>
#include <list>
#include <memory>
#include <tuple>

#include <unordered_set>

namespace yurba::html
{
    class line_box;
    class dumper;
    class render_item;
    class scroll_view;

    // lazy: an empty std::map still allocates
    class counter_map
    {
        std::unique_ptr<std::map<string_id, int>> m_map;
        static std::map<string_id, int>& none()
        {
            static std::map<string_id, int> empty;
            return empty;
        }

      public:
        using iterator = std::map<string_id, int>::iterator;
        iterator find(string_id key) { return m_map ? m_map->find(key) : none().end(); }
        iterator end() { return m_map ? m_map->end() : none().end(); }
        int&     operator[](string_id key)
        {
            if(!m_map) m_map = std::make_unique<std::map<string_id, int>>();
            return (*m_map)[key];
        }
        bool empty() const { return !m_map || m_map->empty(); }
    };

    // same for maps that are empty on almost every element
    // a vector that takes 8 bytes and no allocation while empty, for what most elements have none of
    // The children of an element, linked through the children themselves: element::m_next_sibling owns the next one
    // and m_prev_sibling points back; the first child's m_prev_sibling is the last child, so the list needs no pointer
    // of its own to the end. It replaced a std::list, which allocated a sentinel node for every element (an
    // empty one too) and a node per child, and found a child to remove by walking the list. The interface is that
    // list's, as far as the engine used it; *it is the shared_ptr that owns the child. A child is in one list at a
    // time: inserting it takes it out of the one it was in.
    class child_list
    {
      public:
        using value_type      = std::shared_ptr<element>;
        using reference       = const value_type&;
        using const_reference = const value_type&;
        using size_type       = size_t;
        using difference_type = ptrdiff_t;

        class const_iterator
        {
          public:
            using iterator_category = std::bidirectional_iterator_tag;
            using value_type        = std::shared_ptr<element>;
            using difference_type   = ptrdiff_t;
            using pointer           = const value_type*;
            using reference         = const value_type&;

            const_iterator() = default;
            const_iterator(const child_list* list, element* cur) : m_list(list), m_cur(cur) {}
            reference       operator*() const;
            pointer         operator->() const { return &**this; }
            const_iterator& operator++();
            const_iterator  operator++(int)
            {
                auto r = *this;
                ++*this;
                return r;
            }
            const_iterator& operator--();
            const_iterator  operator--(int)
            {
                auto r = *this;
                --*this;
                return r;
            }
            bool     operator==(const const_iterator& o) const { return m_cur == o.m_cur; }
            element* node() const { return m_cur; }

          private:
            const child_list* m_list = nullptr;
            element*          m_cur  = nullptr; // nullptr: end()
        };
        using iterator               = const_iterator;
        using const_reverse_iterator = std::reverse_iterator<const_iterator>;
        using reverse_iterator       = const_reverse_iterator;

        child_list() = default;
        child_list(const child_list&)            = delete;
        child_list& operator=(const child_list&) = delete;
        ~child_list() { clear(); }

        const_iterator         begin() const { return {this, m_first.get()}; }
        const_iterator         end() const { return {this, nullptr}; }
        const_iterator         cbegin() const { return begin(); }
        const_iterator         cend() const { return end(); }
        const_reverse_iterator rbegin() const { return const_reverse_iterator(end()); }
        const_reverse_iterator rend() const { return const_reverse_iterator(begin()); }
        bool                   empty() const { return !m_first; }
        size_t                 size() const { return m_size; }
        const value_type&      front() const { return m_first; }
        const value_type&      back() const;
        // the child's position, end() if it isn't in this list: no search
        const_iterator         find(const element* el) const;

        void           push_back(const value_type& el) { insert(end(), el); }
        void           push_front(const value_type& el) { insert(begin(), el); }
        const_iterator insert(const_iterator pos, const value_type& el);
        const_iterator erase(const_iterator pos);
        void           remove(const value_type& el);
        // a long list goes one child at a time, not down the chain of owners
        void           clear();

      private:
        friend class element;
        void     unlink(element* el);
        element* last() const;

        std::shared_ptr<element> m_first;
        uint32_t                 m_size = 0;
    };

    // Freed element blocks kept on the thread that freed them, for the next element of the same size. A page that
    // makes and drops elements in a loop gets them back from the script engine's GC in batches of tens of
    // thousands; without the cache each batch went through fresh allocator pages: building their free lists,
    // committing them and touching them again cost about half of createElement. Bounded per thread (4 MB unless
    // the embedder sets a limit); the embedder calls trim() when it collects free memory.
    namespace cell_cache
    {
        // an element's block: from the cache or the allocator; counted in live_bytes()
        void*  alloc(size_t size);
        void   dealloc(void* p, size_t size);
        void   trim(size_t keep = 0);
        size_t held();
        // this thread's limit (a page thread that makes elements in bursts keeps a whole GC batch)
        void   set_limit(size_t bytes);
        // blocks handed out from the cache so far on this thread: unchanged between two looks = the burst is over
        size_t reused();
        // element bytes allocated minus freed on this thread, and allocated in all (a script engine's GC scheduling)
        int64_t  live_bytes();
        uint64_t made_bytes();
    } // namespace cell_cache

    // for std::allocate_shared: one block holds the shared_ptr count and the element
    template<class T> struct element_allocator
    {
        using value_type = T;
        element_allocator() = default;
        template<class U> element_allocator(const element_allocator<U>&) {}
        T* allocate(size_t n)
        {
            if(n == 1) return static_cast<T*>(cell_cache::alloc(sizeof(T)));
            return static_cast<T*>(::operator new(n * sizeof(T)));
        }
        void deallocate(T* p, size_t n)
        {
            if(n == 1) return cell_cache::dealloc(p, sizeof(T));
            ::operator delete(p);
        }
        template<class U> bool operator==(const element_allocator<U>&) const { return true; }
    };
    template<class T, class... A> std::shared_ptr<T> make_element(A&&... args)
    {
        return std::allocate_shared<T>(element_allocator<T>(), std::forward<A>(args)...);
    }

    template<class T> class lazy_vector
    {
      public:
        using vector_type    = std::vector<T>;
        using const_iterator = typename vector_type::const_iterator;

        lazy_vector() = default;
        lazy_vector(const lazy_vector& o) : m_vec(o.empty() ? nullptr : std::make_unique<vector_type>(*o.m_vec)) {}
        lazy_vector(lazy_vector&&) noexcept = default;
        lazy_vector& operator=(const lazy_vector& o)
        {
            m_vec = o.empty() ? nullptr : std::make_unique<vector_type>(*o.m_vec);
            return *this;
        }
        lazy_vector& operator=(lazy_vector&&) noexcept = default;

        const vector_type& get() const { return m_vec ? *m_vec : none(); }
        // to fill: an empty vector is dropped again by shrink()
        vector_type&       get_w()
        {
            if(!m_vec) m_vec = std::make_unique<vector_type>();
            return *m_vec;
        }
        void           shrink() { if(m_vec && m_vec->empty()) m_vec.reset(); }
        bool           empty() const { return !m_vec || m_vec->empty(); }
        size_t         size() const { return m_vec ? m_vec->size() : 0; }
        const_iterator begin() const { return get().begin(); }
        const_iterator end() const { return get().end(); }
        void           clear() { m_vec.reset(); }

      private:
        std::unique_ptr<vector_type> m_vec;
        static const vector_type&    none()
        {
            static const vector_type empty;
            return empty;
        }
    };

    template<class K, class V> class lazy_map
    {
      public:
        using map_type       = std::map<K, V>;
        using const_iterator = typename map_type::const_iterator;

        lazy_map() = default;
        lazy_map(const lazy_map& o) : m_map(o.empty() ? nullptr : std::make_unique<map_type>(*o.m_map)) {}
        lazy_map(lazy_map&&) noexcept = default;
        lazy_map& operator=(const lazy_map& o)
        {
            m_map = o.empty() ? nullptr : std::make_unique<map_type>(*o.m_map);
            return *this;
        }
        lazy_map& operator=(lazy_map&&) noexcept = default;
        lazy_map& operator=(map_type&& x)
        {
            if(x.empty()) m_map.reset();
            else m_map = std::make_unique<map_type>(std::move(x));
            return *this;
        }

        const map_type& get() const { return m_map ? *m_map : none(); }
        bool            empty() const { return !m_map || m_map->empty(); }
        size_t          size() const { return m_map ? m_map->size() : 0; }
        const_iterator  begin() const { return get().begin(); }
        const_iterator  end() const { return get().end(); }
        const_iterator  find(const K& key) const { return get().find(key); }
        V&              operator[](const K& key)
        {
            if(!m_map) m_map = std::make_unique<map_type>();
            return (*m_map)[key];
        }
        void clear() { m_map.reset(); }
        void swap(map_type& x)
        {
            map_type mine = m_map ? std::move(*m_map) : map_type();
            *this         = std::move(x);
            x             = std::move(mine);
        }

      private:
        std::unique_ptr<map_type> m_map;
        static const map_type&    none()
        {
            static const map_type empty;
            return empty;
        }
    };

    // copy-on-write: css_properties is ~3.7 KB and text is split into words
    class css_ptr
    {
        // empty: the defaults. A new element took a reference to them, an atomic step on one counter that every
        // element of every page thread shared, on creation and again when freed.
        std::shared_ptr<css_properties> m_ptr;

        static const std::shared_ptr<css_properties>& defaults()
        {
            static const std::shared_ptr<css_properties> d = std::make_shared<css_properties>();
            return d;
        }
        const std::shared_ptr<css_properties>& cur() const { return m_ptr ? m_ptr : defaults(); }

      public:
        css_ptr()                          = default;
        css_ptr(const css_ptr&)            = delete;
        css_ptr& operator=(const css_ptr&) = delete;

        const css_properties& get() const { return m_ptr ? *m_ptr : *defaults(); }
        css_properties&       w()
        {
            if(!m_ptr || m_ptr.use_count() != 1) m_ptr = std::make_shared<css_properties>(get());
            return *m_ptr;
        }
        const css_properties* operator->() const { return &get(); }
        css_properties*       operator->() { return &w(); }

        css_properties& reset()
        {
            m_ptr = std::make_shared<css_properties>();
            return *m_ptr;
        }
#ifdef YURBA_HTML_NO_CSS_SHARE
        void share(const std::shared_ptr<css_properties>& p) { m_ptr = std::make_shared<css_properties>(*p); }
#else
        void                                   share(const std::shared_ptr<css_properties>& p) { m_ptr = p; }
#endif
        const std::shared_ptr<css_properties>& shared() const { return cur(); }
    };

    class element;
    // Set by document::restyle for a new subtree: styled light children moved into its slots. The style walks skip
    // them; the document restyles them one by one afterwards.
    inline thread_local const std::unordered_set<const element*>* t_keep_styles = nullptr;
    inline bool keeps_style(const element* e) { return t_keep_styles && t_keep_styles->contains(e); }

    class element : public std::enable_shared_from_this<element>
    {
        friend class line_box;
        friend class html_tag;
        friend class el_table;
        friend class document;
        friend class element_animations;
        friend class render_item_inline_context;

      public:
        using ptr       = std::shared_ptr<element>;
        using const_ptr = std::shared_ptr<const element>;
        using weak_ptr  = std::weak_ptr<element>;

      private:
        // What few elements have (list items, contain-intrinsic-size: auto, container queries, a kept scroll),
        // allocated at the first write; a read of a missing part sees the defaults. Every element was 64 bytes bigger
        // with these and the flags below spread between wider fields.
        struct element_rare
        {
            // contain-intrinsic-size: auto; < 0 if none
            float remembered_width  = -1;
            float remembered_height = -1;
            // not an attribute: scripts would see it
            int list_index = 0;
            // document::layout_pass() in which list_index was computed
            unsigned list_pass = 0;
            // scroll position of a box being rebuilt or hidden
            std::shared_ptr<scroll_view> kept_scroll;
            size                         container_size;
            bool                         container_sized = false;
        };
        std::unique_ptr<element_rare> m_erare;
        static const element_rare&    empty_erare();
        const element_rare&           erare() const { return m_erare ? *m_erare : empty_erare(); }
        element_rare&                 erare_w()
        {
            if(!m_erare) m_erare = std::make_unique<element_rare>();
            return *m_erare;
        }

      public:
        float    remembered_width() const { return erare().remembered_width; }
        float    remembered_height() const { return erare().remembered_height; }
        void     set_remembered_width(float w) { if(m_erare || w >= 0) erare_w().remembered_width = w; }
        void     set_remembered_height(float h) { if(m_erare || h >= 0) erare_w().remembered_height = h; }
        int      list_index() const { return erare().list_index; }
        unsigned list_pass() const { return erare().list_pass; }
        void     set_list_index(int index, unsigned pass)
        {
            auto& r      = erare_w();
            r.list_index = index;
            r.list_pass  = pass;
        }
        // takes it: the box being built gets it once
        std::shared_ptr<scroll_view> take_kept_scroll() { return m_erare ? std::move(m_erare->kept_scroll) : nullptr; }
        void set_kept_scroll(std::shared_ptr<scroll_view> sv) { if(m_erare || sv) erare_w().kept_scroll = std::move(sv); }
        bool has_kept_scroll() const { return m_erare && m_erare->kept_scroll; }

      private:
        friend class child_list;
        // this element's place in its parent's child_list
        std::shared_ptr<element> m_next_sibling;
        element*                 m_prev_sibling = nullptr;
        child_list*              m_in_list      = nullptr;

      protected:
        std::weak_ptr<element>                m_parent;
        element*                              m_parent_raw = nullptr; // m_parent's object, while it lives
        std::weak_ptr<document>               m_doc;
        child_list                            m_children;
        css_ptr                               m_css;
        std::vector<std::weak_ptr<render_item>> m_renders;
        used_list                             m_used_styles;
        // set by scripts, which flatten shadow trees into their hosts
        int              m_scope_root   = 0;     // top node of the shadow tree with this scope id
        int              m_shadow_scope = 0;     // on a host, its shadow tree's scope id
        mutable int      m_scope_cache  = 0;
        mutable uint32_t m_scope_gen    = 0;
        bool             m_pseudo_children = false;
        bool             m_top_layer_box   = false; // painted in the order of the top layer
        bool             m_slotted         = false; // light child moved into a <slot> of its host's shadow tree

        virtual void select_all(const css_selector& selector, elements_list& res);
        element::ptr _add_before_after(int type, const style& style);

      private:
        bool                     m_layer_dynamic   = false;
        bool                     m_initialized     = false; // parse_attributes() ran
        unsigned                 m_paint_version   = 0;
        unsigned                 m_content_version = 0;
        counter_map              m_counter_values;
        void*                    m_script_data   = nullptr;

      public:
        std::shared_ptr<css_properties> m_text_css;

        YH_NO_UNIQUE_ADDRESS live_count<live_kind::element> m_live_count;

        explicit element(const std::shared_ptr<document>& doc);
        virtual ~element() = default;

        unsigned paint_version() const { return m_paint_version; }
        // unchanged when only the element's own transform or opacity changes
        unsigned content_version() const { return m_content_version; }
        void     invalidate_paint(bool layer_only = false);
        virtual bool is_animated() const { return m_layer_dynamic; }
        void         set_layer_dynamic() { m_layer_dynamic = true; }

        // the script engine's wrapper object
        void* script_data() const { return m_script_data; }
        void  set_script_data(void* data) { m_script_data = data; }
        bool  initialized() const { return m_initialized; }
        bool  is_slotted() const { return m_slotted; }
        int   scope_root() const { return m_scope_root; }
        void  set_initialized(bool value) { m_initialized = value; }
        // the subtree's style sheets leave the old document
        void  adopt(const std::shared_ptr<document>& doc);

        const css_properties& css() const;
        css_properties&       css_w();

        bool     in_normal_flow() const;
        bool     is_inline() const;
        bool     is_inline_box() const; // inline-table, inline-box, inline-flex
        bool     is_block_box() const;
        position get_placement() const;
        bool     is_positioned() const;
        bool     is_float() const;
        bool     is_block_formatting_context() const;

        pixel_t v_scroll(pixel_t dy) const;
        pixel_t h_scroll(pixel_t dx) const;

        bool         is_root() const;
        element::ptr parent() const;
        // parent() without a reference, for walks that don't outlive the parent
        element*     parent_ptr() const;
        void         parent(const element::ptr& par);
        bool is_table_skip() const;

        std::shared_ptr<document>                  get_document() const;
        // device px per CSS px where the document is shown (1 without a container)
        double                                     device_pixel_ratio() const;
        const child_list& children() const;
        // the siblings in the parent's child list, without a search (nullptr at either end)
        element*          next_sibling_ptr() const { return m_next_sibling.get(); }
        element*          prev_sibling_ptr() const { return m_in_list && m_in_list->m_first.get() != this ? m_prev_sibling : nullptr; }

        std::shared_ptr<render_item> get_render_item();
        const std::vector<std::weak_ptr<render_item>>& render_items() const { return m_renders; }
        void                                           prune_renders();
        bool top_layer_box() const { return m_top_layer_box; }

        // 0 for the document; a slotted light child is in its host's scope
        int  tree_scope() const;
        int  shadow_scope() const { return m_shadow_scope; }
        // A light child of a shadow host that no slot took. It has no box: a host shows its shadow tree, and its own
        // children only where a slot takes them (the script moves those into the slot element).
        bool unslotted() const;
        void set_shadow_scope(int scope);
        void set_scope_mark(int scope_root, bool slotted);
        // cascade order; m_used marks the ones applied
        const used_list& used_styles() const { return m_used_styles; }

        bool        container_sized() const { return erare().container_sized; }
        const size& container_size() const { return erare().container_size; }
        void        set_container_size(bool sized, const size& sz = size())
        {
            if(!m_erare && !sized) return;
            auto& r           = erare_w();
            r.container_sized = sized;
            r.container_size  = sz;
        }

        virtual elements_list select_all(const std::string& selector);
        virtual elements_list select_all(const css_selector& selector);

        virtual element::ptr select_one(const std::string& selector);
        virtual element::ptr select_one(const css_selector& selector);

        virtual bool appendChild(const ptr& el);
        // before = nullptr appends
        virtual bool insertBefore(const ptr& el, const ptr& before);
        virtual bool removeChild(const ptr& el);
        void         remove_all_children()
        {
            for(const auto& child : m_children) child->parent(nullptr);
            m_children.clear();
        }
        virtual void clearRecursive();
        virtual void add_names(struct css_bloom& /*bloom*/) const {}
        virtual const string_map& attributes() const;
        virtual void              remove_attr(const char* name);
        // whole subtree; document::restyle() reapplies
        virtual void reset_styles();

        virtual string_id   id() const;
        virtual string_id   tag() const;
        virtual const char* get_tagName() const;
        virtual void        set_tagName(const char* tag);
        // set_tagName() of a name already in lower case, by its id (document::create_element looked it up)
        virtual void        set_tag_id(string_id /*tag*/) {}
        virtual void        set_data(const char* data);

        virtual void        set_attr(const char* name, const char* val);
        virtual const char* get_attr(const char* name, const char* def = nullptr) const;
        const char* link_href() const
        {
            const char* h = get_attr("href");
            return h ? h : get_attr("xlink:href");
        }
        virtual void        apply_stylesheet(const html::css& stylesheet);
        // without recursive: only the element and its ::before/::after
        virtual void        refresh_styles(bool recursive = true);
        virtual bool        is_white_space() const;
        virtual bool        is_anonymous() const { return false; }
        virtual bool        is_space() const;
        virtual bool        is_comment() const;
        virtual bool        is_body() const;
        virtual bool        is_break() const;
        virtual bool        is_text() const;
        // for display: contents
        void                add_children_render_items(const std::shared_ptr<render_item>& ret) const;
        virtual html_tag*       as_html_tag() { return nullptr; }
        virtual const html_tag* as_html_tag() const { return nullptr; }

        virtual bool on_mouse_over();
        virtual bool on_mouse_leave();
        virtual bool on_lbutton_down();
        virtual bool on_lbutton_up(bool is_click = true);
        virtual void on_click();
        virtual bool set_pseudo_class(string_id cls, bool add);
        virtual bool set_class(const char* pclass, bool add);
        virtual bool is_replaced() const;
        // the width comes from size/cols, not an author: flex and grid stretch it as width: auto
        virtual bool width_is_intrinsic() const { return false; }
        virtual bool height_is_intrinsic() const { return false; }
        virtual void compute_styles(bool recursive = true);
        virtual void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                          const std::shared_ptr<render_item>& ri);
        virtual void draw_background(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                                     const std::shared_ptr<render_item>& ri);

        virtual void              get_text(std::string& text) const;
        virtual void              parse_attributes();
        virtual int               select(const css_selector::vector& selector_list, bool apply_pseudo = true);
        virtual int               select(const std::string& selector);
        virtual int               select(const css_selector& selector, bool apply_pseudo = true);
        // a compound and the ones on its left (a complex selector without its scope checks)
        virtual int               select_chain(css_compound_ref selector, bool apply_pseudo = true);
        virtual int               select(const css_element_selector& selector, bool apply_pseudo = true);
        virtual element::ptr      find_ancestor(const css_selector& selector, bool apply_pseudo = true,
                                                bool* is_pseudo = nullptr);
        virtual bool              is_ancestor(const ptr& el) const;
        virtual element::ptr      find_adjacent_sibling(const element::ptr& el, css_compound_ref selector,
                                                        bool apply_pseudo = true, bool* is_pseudo = nullptr);
        virtual element::ptr      find_sibling(const element::ptr& el, css_compound_ref selector,
                                               bool apply_pseudo = true, bool* is_pseudo = nullptr);
        virtual void              get_content_size(size& sz, pixel_t max_width);
        // false for an SVG with no viewBox and not both sizes
        virtual bool              has_natural_ratio() { return true; }
        // The element at a point of this element's content box (x, y from the box's corner; the box is width x
        // height): the element itself, or one it draws without a box of its own (a shape of an inline SVG).
        virtual element::ptr      content_at(pixel_t x, pixel_t y, pixel_t width, pixel_t height);
        virtual bool              is_nth_child(const element::ptr& el, int num, int off, bool of_type,
                                               const css_selector::vector& selector_list = {}) const;
        virtual bool              is_nth_last_child(const element::ptr& el, int num, int off, bool of_type,
                                                    const css_selector::vector& selector_list = {}) const;
        virtual bool              is_only_child(const element::ptr& el, bool of_type) const;
        virtual void              add_style(const style& style);
        virtual const background* get_background(bool own_only = false);

        virtual std::string                                       dump_get_name();
        virtual std::vector<std::tuple<std::string, std::string>> dump_get_attrs();
        void                                                      dump(html::dumper& cout);

        std::tuple<element::ptr, element::ptr, element::ptr> split_inlines();
        virtual std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& parent_ri);
        // runs when styles are computed, before the box is made
        virtual void prepare_box() {}

        void add_render(const std::shared_ptr<render_item>& ri);
        virtual bool has_pseudo_class(string_id /*cls*/) const { return false; }
        // a :hover or :focus change gave new styles to elements below this one (an inline SVG draws its descendants
        // itself, and they have no boxes to redraw)
        virtual void descendant_styles_changed(const std::function<void(const position&)>& /*redraw_box*/) {}

        bool may_have_pseudo_children() const { return m_pseudo_children; }
        const std::shared_ptr<css_properties>& css_shared() const { return m_css.shared(); }
        element::ptr add_pseudo_before(const style& style)
        {
            return _add_before_after(0, style);
        }
        element::ptr add_pseudo_after(const style& style)
        {
            return _add_before_after(1, style);
        }

        std::string get_counter_value(const std::string& counter_name);
        // style is a list_style_type
        static std::string format_counter(int index, int style);
        static const char* counter_suffix(int style);
        std::string get_counters_value(const std::vector<std::string>& parameters);
        void        increment_counter(const string_id& counter_name_id, int increment = 1);
        void        reset_counter(const string_id& counter_name_id, int value = 0);

        void run_on_renderers(const std::function<bool(const std::shared_ptr<render_item>&)>& func);

      private:
        std::vector<element::ptr> get_siblings_before() const;
        bool find_counter(string_id counter_name_id, std::map<string_id, int>::iterator& map_iterator);
        void parse_counter_tokens(const std::vector<std::string>& tokens, int default_value,
                                  const std::function<void(string_id, int)>& handler) const;
    };

    inline bool html::element::in_normal_flow() const
    {
        return css().get_position() != element_position_absolute && css().get_display() != display_none &&
               css().get_position() != element_position_fixed;
    }

    inline bool html::element::is_root() const
    {
        return m_parent.expired();
    }

    inline element::ptr html::element::parent() const
    {
        return m_parent.lock();
    }

    inline void html::element::parent(const element::ptr& par)
    {
        m_parent     = par;
        m_parent_raw = par.get();
    }

    inline html::element* html::element::parent_ptr() const
    {
        // expired() only reads the count; lock() would cost two atomic writes
        return m_parent.expired() ? nullptr : m_parent_raw;
    }

    inline bool html::element::is_positioned() const
    {
        return (css().get_position() > element_position_static);
    }

    inline bool html::element::is_float() const
    {
        return (css().get_float() != float_none);
    }

    inline std::shared_ptr<document> element::get_document() const
    {
        return m_doc.lock();
    }

    inline const css_properties& element::css() const
    {
        return m_css.get();
    }

    inline css_properties& element::css_w()
    {
        return m_css.w();
    }

    inline bool element::is_block_box() const
    {
        return css().get_display() == display_block || css().get_display() == display_flex ||
               css().get_display() == display_grid ||
               css().get_display() == display_table || css().get_display() == display_list_item;
    }

    inline const child_list& element::children() const
    {
        return m_children;
    }

    inline element* child_list::last() const
    {
        return m_first ? m_first->m_prev_sibling : nullptr;
    }
    inline child_list::const_iterator::reference child_list::const_iterator::operator*() const
    {
        return m_cur == m_list->m_first.get() ? m_list->m_first : m_cur->m_prev_sibling->m_next_sibling;
    }
    inline child_list::const_iterator& child_list::const_iterator::operator++()
    {
        m_cur = m_cur->m_next_sibling.get();
        return *this;
    }
    inline child_list::const_iterator& child_list::const_iterator::operator--()
    {
        m_cur = m_cur ? m_cur->m_prev_sibling : m_list->last();
        return *this;
    }
    inline const child_list::value_type& child_list::back() const
    {
        element* l = last();
        return l == m_first.get() ? m_first : l->m_prev_sibling->m_next_sibling;
    }
    inline child_list::const_iterator child_list::find(const element* el) const
    {
        return el && el->m_in_list == this ? const_iterator(this, const_cast<element*>(el)) : end();
    }
    inline void child_list::unlink(element* el)
    {
        // el is kept alive by the caller while the owner pointers move
        element* first = m_first.get();
        element* next  = el->m_next_sibling.get();
        if(el == first)
        {
            if(next) next->m_prev_sibling = el->m_prev_sibling; // the last child, unless next is it
            m_first = std::move(el->m_next_sibling);
        } else
        {
            element* prev = el->m_prev_sibling;
            if(next) next->m_prev_sibling = prev;
            else first->m_prev_sibling = prev; // el was the last
            prev->m_next_sibling = std::move(el->m_next_sibling);
        }
        el->m_prev_sibling = nullptr;
        el->m_in_list      = nullptr;
        m_size--;
    }
    inline child_list::const_iterator child_list::insert(const_iterator pos, const value_type& el)
    {
        element* at = pos.node();
        if(!el || el.get() == at) return pos;
        value_type keep = el; // el may be a reference to an owner pointer that unlink() moves
        if(keep->m_in_list) keep->m_in_list->unlink(keep.get());
        element* raw = keep.get();
        raw->m_in_list = this;
        if(!m_first)
        {
            raw->m_prev_sibling = raw;
            m_first             = std::move(keep);
        } else if(!at)
        {
            element* l           = last();
            raw->m_prev_sibling  = l;
            m_first->m_prev_sibling = raw;
            l->m_next_sibling    = std::move(keep);
        } else if(at == m_first.get())
        {
            raw->m_prev_sibling = at->m_prev_sibling;
            at->m_prev_sibling  = raw;
            raw->m_next_sibling = std::move(m_first);
            m_first             = std::move(keep);
        } else
        {
            element* prev        = at->m_prev_sibling;
            raw->m_prev_sibling  = prev;
            at->m_prev_sibling   = raw;
            raw->m_next_sibling  = std::move(prev->m_next_sibling);
            prev->m_next_sibling = std::move(keep);
        }
        m_size++;
        return {this, raw};
    }
    inline child_list::const_iterator child_list::erase(const_iterator pos)
    {
        element* el = pos.node();
        if(!el) return end();
        element*   next = el->m_next_sibling.get();
        value_type keep = *pos;
        unlink(el);
        return {this, next};
    }
    inline void child_list::remove(const value_type& el)
    {
        if(!el || el->m_in_list != this) return;
        value_type keep = el;
        unlink(keep.get());
    }
    inline void child_list::clear()
    {
        while(m_first)
        {
            value_type first   = std::move(m_first);
            m_first            = std::move(first->m_next_sibling);
            first->m_prev_sibling = nullptr;
            first->m_in_list   = nullptr;
        }
        m_size = 0;
    }

    inline std::shared_ptr<render_item> element::get_render_item()
    {
        // items from an old render tree can linger until the next add_render
        for(const auto& weak_ri : m_renders)
        {
            if(auto ri = weak_ri.lock()) return ri;
        }
        return nullptr;
    }

    // while alive, :scope matches the query's element; otherwise :scope is :root
    class query_scope
    {
        const element* m_saved;

      public:
        explicit query_scope(const element* el);
        ~query_scope();
        query_scope(const query_scope&)            = delete;
        query_scope& operator=(const query_scope&) = delete;
    };

    // While alive, selectors match as DOM queries do in one tree scope (0 = the document's): a slotted element's
    // parent is its host, not the slot, and the tree's own host is outside it (featureless but for :host).
    // -1 = the engine's tree as it is.
    class tree_query
    {
        int m_saved;

      public:
        explicit tree_query(int scope);
        ~tree_query();
        tree_query(const tree_query&)            = delete;
        tree_query& operator=(const tree_query&) = delete;
    };
    // the parent in the tree of the live tree_query; nullptr at the top of that tree
    element::ptr tree_query_parent(const element* el);
} // namespace yurba::html

#endif // YURBA_HTML_ELEMENT_H
