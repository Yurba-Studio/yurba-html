#ifndef YURBA_HTML_DOCUMENT_H
#define YURBA_HTML_DOCUMENT_H

#include "scrollbar.h"
#include "css_property_registry.h"
#include "stylesheet.h"
#include "live_count.h"
#include "encodings.h"
#include "font_description.h"
#include "font_face.h"
#include "css_animation.h"
#include "master_css.h"
#include "types.h"

#include <unordered_set>
#include <cstring>
#include <deque>
#include <atomic>
#include <climits>
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <set>
#include <vector>

struct lxb_html_document;

namespace yurba::html
{
    struct sheet_clone;

    struct css_text
    {
        using vector = std::vector<css_text>;

        std::string text;
        std::string baseurl;
        std::string media;
        // 0 for the document, else a shadow tree id
        int         scope = 0;
        int         sheet = 0; // 0 if permanent
        // parsed on a pool thread while the document loads
        std::shared_future<raw_rule::vector> rules;
        // a sheet an earlier document parsed: the copies of its rules, made on a pool thread while the document loads
        std::shared_ptr<sheet_clone> clone;
        // earlier m_css entry with the same text (before finalize): reuse copies of its rules if it had only rules
        int copy_of = -1;
        // of the text, which goes to the parser before the rules are counted
        size_t size = 0;
        // set before finalize: the text's hash when the sheet can go to the cache of parsed sheets, which keeps the text
        uint64_t cache_hash = 0;

        css_text() = default;

        css_text(const char* txt, const char* url, const char* media_str, int scope_id = 0) :
            text(txt ? txt : ""),
            size(txt ? strlen(txt) : 0),
            baseurl(url ? url : ""),
            media(media_str ? media_str : ""),
            scope(scope_id)
        {
        }
    };

    class dumper
    {
      public:
        virtual ~dumper()                                                        = default;
        virtual void begin_node(const std::string& descr)                        = 0;
        virtual void end_node()                                                  = 0;
        virtual void begin_attrs_group(const std::string& descr)                 = 0;
        virtual void end_attrs_group()                                           = 0;
        virtual void add_attr(const std::string& name, const std::string& value) = 0;
    };

    class html_tag;
    class render_item;
    class el_image;

    // byte offsets into el_text nodes; end is exclusive
    struct text_range
    {
        std::shared_ptr<element> start_el;
        std::shared_ptr<element> end_el;
        size_t                   start = 0;
        size_t                   end   = 0;
        bool                     empty() const { return !start_el || !end_el || (start_el == end_el && start == end); }
    };

    // a find-in-page match in one text node: its bytes; current: the match the find bar is on
    struct text_mark
    {
        size_t start   = 0;
        size_t end     = 0;
        bool   current = false;
    };

    struct page_text_run
    {
        std::shared_ptr<element> el;
        size_t      base  = 0;          // byte offset of text in the node's text
        std::string text;
        position    box;                // document coordinates, after CSS transforms
        position    layout;
        uint_ptr    font  = 0;
        bool        space = false;
    };

    // name: the animation name, or the CSS property for transition events
    struct animation_event
    {
        std::shared_ptr<element> target; // for ::before/::after, the element they belong to
        std::string  type;
        std::string  name;
        double       elapsed = 0;  // seconds
        std::string  pseudo;
    };

    class css_properties;
    class css_selector;
    // a style attribute, parsed (document::inline_style)
    struct inline_style_entry
    {
        std::shared_ptr<const style> parsed;
        // the text without its transform and z-index declarations, when it has any: elements whose style differs only
        // in those share a style cache entry (html_tag::compute_styles); a map gives each marker its own
        std::string                  near_text;
        bool                         has_near = false;
    };
    struct style_cache_entry
    {
        std::shared_ptr<css_properties>                   parent; // held, so a write to it makes a copy
        // the parent's css_properties::parent_value_key, or its address where the element reads more of it
        uint64_t                                          parent_key = 0;
        // other parents with the same key match too (the element declares no inherit)
        bool                                              by_value = false;
        // held because an entry kept for a whole script task compares them by address
        used_list                                         selectors;
        // the element's declarations after var() substitution, shared with the elements that hit the entry
        std::shared_ptr<props_map>                        props;
        std::shared_ptr<props_map>                        ua_values;
        style::build_state                                state;
        std::string                                       style_attr;
        string_id                                         tag      = empty_id;
        bool                                              replaced = false;
        int                                               scope    = 0;
        std::shared_ptr<css_properties>                   result;
        uint64_t                                          layout_sig = 0;
        std::shared_ptr<const style::subst_delta>         subst;
        // keyed by inline_style_entry::near_text (style_attr): only transform and z-index are computed again
        bool                                              is_near = false;
    };

    // Called on a pool thread going idle, so the host can release its allocator heap.
    void set_worker_done_hook(void (*hook)());

    class document : public std::enable_shared_from_this<document>
    {
      public:
        using ptr      = std::shared_ptr<document>;
        using weak_ptr = std::weak_ptr<document>;

      private:
        std::shared_ptr<element>                m_root;
        std::shared_ptr<render_item>            m_root_render;
        bool                                    m_has_scrollbars = false;
        // The boxes laid out with scrollbars or a resize grip (note_scrollbars). scrollbar_box_at hit-tests the whole
        // tree only when the point is on one of theirs: on every mouse move that walk took ~15 ms on deepstatemap.live
        // (876 SVG paths, hover changes keep the ink bounds cache stale). Incomplete: a box could not be listed.
        mutable std::vector<std::weak_ptr<render_item>> m_scrollbar_boxes;
        bool                                    m_scrollbar_boxes_incomplete = false;
        mutable std::vector<std::shared_ptr<css_selector>> m_sb_selectors;
        mutable size_t                          m_sb_selectors_count = ~size_t(0);
        mutable std::vector<std::shared_ptr<css_selector>> m_selection_selectors; // ::selection rules
        mutable size_t                          m_selection_selectors_count = ~size_t(0);
        // element -> its ::selection background and text colours, or none (selection_colors)
        mutable std::unordered_map<const element*, std::optional<std::pair<web_color, web_color>>> m_selection_styles;
        mutable uint64_t                        m_selection_styles_key = ~0ull;
        uint64_t                                m_style_changes    = 0;
        bool                                    m_has_rtl_text     = false;
        uint64_t                                m_positioned_token = ~0ull;
        uint64_t                                m_positioned_changes = 0;
        bool                                    m_has_positioned   = false;
        bool                                    fetch_positioned_cached(bool force);
        void                                    invalidate_positioned() { m_positioned_token = ~0ull; }
        std::vector<std::weak_ptr<render_item>> m_sb_shown;
        std::weak_ptr<render_item>              m_sb_hover;
        int                                     m_sb_hover_part = 0;
        struct scrollbar_press
        {
            std::weak_ptr<render_item> box;
            int                        part = 0;
            pixel_t                    grab = 0_px;
            pixel_t                    x = 0_px, y = 0_px;
            double                     next = 0;    // time of the next auto-repeat step
            // the resize grip: where it was pressed and the CSS size of the box then
            pixel_t                    from_x = 0_px, from_y = 0_px, width = 0_px, height = 0_px;
        };
        scrollbar_press                         m_sb_press;
        mutable std::vector<std::weak_ptr<element>> m_user_scrolled;
        // dialogs open as modal, the last opened last
        std::vector<std::weak_ptr<element>> m_modals;
        std::shared_ptr<render_item> scrollbar_box_at(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y, int& part) const;
        void                         scrollbar_step(const std::shared_ptr<render_item>& ri, int part,
                                                    const std::function<void(const position&)>& redraw_box);
        void                         note_user_scroll(const std::shared_ptr<element>& el) const;
        bool                         resize_by_grip(const std::shared_ptr<render_item>& ri, pixel_t x, pixel_t y);
        document_container*                     m_container;
        fonts_map                               m_fonts;
        // get_font's last hit: siblings mostly share a font. Reset wherever m_fonts loses entries.
        std::string                             m_last_font_key;
        const font_item*                        m_last_font = nullptr;
        // still used by elements styled before their @font-face rules changed
        std::vector<uint_ptr>                   m_retired_fonts;
        void                                    retire_fonts(const std::vector<std::string>& families);
      public:
        // Deferred web fonts arrived: elements styled with a fallback restyle at the next update.
        void                                    web_fonts_loaded(const std::vector<std::string>& families);
      private:
        css_text::vector                        m_css;
        html::css                           m_styles;
        html::web_color                     m_def_color;
        html::css                           m_master_css;
        html::css                           m_user_css;
        std::map<std::string, bool>             m_sibling_sensitive;
        std::vector<const css_selector*>        m_positional_selectors;
        static std::map<std::string, std::string> custom_values(const html_tag* t);
        // restyled: the elements restyled, with their display before
        using var_users = std::vector<std::pair<std::shared_ptr<element>, int>>;
        static void restyle_var_users(const std::shared_ptr<element>& parent, const std::set<std::string>& names,
                                      var_users* restyled = nullptr);
        static void restyle_var_user(const std::shared_ptr<element>& el, const std::set<std::string>& names,
                                     var_users* restyled);
        static bool declarations_use_vars(const html_tag* t, const std::set<std::string>& names);
        std::set<std::string>                   m_selector_attrs;
        size_t                                  m_share_cache_key = 0;
        size_t                                  m_share_base_key  = 0; // removals and UA/user sheets need a full scan
        void                                    update_share_cache();
        struct share_context
        {
            std::set<string_id> names;
            uint64_t            hash = 0;
        };
        struct share_source
        {
            std::shared_ptr<element> root;
            std::string              body;
            unsigned                 epoch;
        };
        std::map<std::string, share_source>     m_share_sources;
        void                                    collect_share_context(const std::shared_ptr<element>& parent, share_context& context) const;
        void                                    add_share_names(const element* e, std::set<string_id>& names) const;
        bool                                    sibling_sensitive(const std::shared_ptr<element>& root, const share_context& context);
        void                                    shape_signature(const std::shared_ptr<element>& el, std::string& out) const;
        bool                                    share_subtree_styles(const std::shared_ptr<element>& src, const std::shared_ptr<element>& dst);
        html::size                          m_size;
        position::vector                        m_fixed_boxes;
        std::vector<bool>                       m_fixed_overlay;
        std::vector<std::weak_ptr<render_item>> m_fixed_items;
        // clip of promoted boxes inside overflow: hidden boxes, document coordinates
        std::unordered_map<const render_item*, position> m_promoted_clip;
        std::vector<std::weak_ptr<render_item>> m_sticky;
        std::vector<std::weak_ptr<render_item>> m_promoted;
        // fixed and sticky boxes kept out of the layers (render_item::set_overlay_blocked)
        std::vector<std::weak_ptr<render_item>> m_overlay_blocked;
        pixel_t                                 m_anchor_adjustment = 0_px;
        int                                     m_draw_mode         = 0; // draw_mode_t
        bool                                    m_print_economy     = false;
        pixel_t                                 m_fixed_x = 0_px, m_fixed_y = 0_px;
        std::vector<std::shared_ptr<render_item>>* m_overlay_collect = nullptr;
        const render_item*                      m_overlay_only    = nullptr;
        int                                     m_overlay_depth   = 0;
        // null when the page is at the top
        std::shared_ptr<element>                select_scroll_anchor(pixel_t& top);
        static pixel_t                          anchor_top(const std::shared_ptr<element>& el);
        std::shared_ptr<element>                m_over_element;
        std::shared_ptr<element>                m_active_element;
        std::list<std::shared_ptr<render_item>> m_tabular_elements;
        media_query_list_list::vector           m_media_lists;
        std::unordered_set<const media_query_list_list*> m_media_list_set; // of m_media_lists
        size_t                                  m_media_lists_kept = 0; // after the last prune_media_lists()
        // drops the lists no rule holds any more (their sheets were removed)
        void                                    prune_media_lists();
        font_face::vector                       m_font_faces;
        media_features                          m_media;
        mutable bool                            m_viewport_units = false;
        mutable bool                            m_container_units = false;
        std::string                             m_lang;
        std::string                             m_culture;
        std::string                             m_text;
        document_mode                           m_mode      = no_quirks_mode;
        bool                                    m_finalized = false;
        bool                                    m_styles_parsed = false;
        bool                                    m_container_queries = false;
      public:
        using keyframes_map = std::map<std::string, keyframes_rule::ptr>;

      private:
        // @keyframes by the tree they're defined in: 0 the document, a shadow root its scope. Names are tree-scoped
        // (css-scoping): a name is looked up in the tree of the declaration that uses it, then in the trees around it.
        std::unordered_map<int, keyframes_map> m_keyframes;
        int                                    m_keyframes_scope = 0; // the tree the sheet being parsed is in
        std::map<string_id, registered_property>   m_registered_properties;
        // script-added sheets that only added selectors, by text hash: an identical later sheet gets copies of them
        // (css::add_copies)
        struct shared_sheet
        {
            std::string          text;
            std::string          baseurl;
            std::string          media;
            css_selector::vector selectors;
            // its @keyframes, registered again for each copy (last definition wins)
            std::vector<std::pair<std::string, keyframes_rule::ptr>> keyframes;
        };
        std::unordered_multimap<uint64_t, shared_sheet> m_shared_sheets;
        // sheets added before finalize, by text hash, to find duplicates (github links one 803 KB sheet four times);
        // cleared by finalize
        struct early_sheet
        {
            size_t                             index = 0;
            std::shared_ptr<const std::string> text;
        };
        std::unordered_multimap<uint64_t, early_sheet> m_early_sheets;
        // replace_stylesheet: the order before the sheet's first rule, and before the first parse its m_css index
        int m_replace_after  = INT_MIN;
        int m_replace_css_at = -1;
        // Scope groups: shadow trees with the same m_shared_sheets entries in the same order share one set of selectors
        // (m_scope = group id from scope_group_base, m_sheet = the group's sheet id). Matching maps a tree's scope to its
        // group (scope_class). Without this, each of reddit's components held ~700 copied rules (~60 MB in total).
        // A group holds copies of its key's last sheet only; the earlier sheets' rules are its base group's (the group
        // of the key without the last sheet), and a tree matches the rules of its group and of the bases below it
        // (rule_scopes). Reddit's components link one 4289-rule sheet first and their own after it: one copy of it,
        // not one per group (21 groups, ~90k copied rules).
        // A group whose last sheet already has selectors in another group (its home, m_sheet_home) borrows them
        // instead of copying: its chain is the home, then its bases. The home's selectors must come after the bases'
        // in the cascade; when they don't, the groups' selectors are renumbered so that every chain has its bases
        // first (borrow_order). Reddit's components that link a small sheet before the big one made 13 more copies of
        // it (55k selectors, ~10 MB with their index entries).
        struct scope_group
        {
            std::vector<const shared_sheet*> key;
            std::vector<int>                 sheets; // sheet ids of its copies (its key's last sheet)
            int                              members  = 0;
            int                              base     = 0; // 0: none
            int                              borrowed = 0; // the group whose selectors it uses as its own, 0: none
            int                              derived  = 0; // groups based on it or borrowing it; it stays while there are any
        };
        // a grouped tree's sheets: (tree's sheet id, entry), in order of arrival
        struct grouped_scope
        {
            int                                             group = 0;
            std::vector<std::pair<int, const shared_sheet*>> sheets;
        };
        std::vector<int>                                     m_scope_groups; // tree scope -> group, 0 if none
        // group - scope_group_base -> the selector scopes of its rules: its own (or borrowed) first, then its bases'
        std::vector<std::vector<int>>                        m_group_chains;
        std::unordered_map<const shared_sheet*, int>         m_sheet_home;    // a sheet -> the group holding its selectors
        std::unordered_set<const element*>                   m_render_cutoff; // set_render_cutoff
        std::unordered_map<int, scope_group>                 m_groups;
        std::map<std::vector<const shared_sheet*>, int>      m_group_by_key;
        std::unordered_map<int, grouped_scope>               m_grouped;       // tree scope -> its sheets
        std::unordered_map<int, int>                         m_grouped_sheets; // grouped tree's sheet id -> tree scope
        std::unordered_set<int>                              m_direct_scopes; // trees with their own selectors
        int                                                  m_next_group = 0;
        // empty groups are kept a while: each new component passes through the groups of its first sheets on the
        // way to its full set
        std::deque<int>                                      m_empty_groups;
        // trees that changed groups since the last restyle; their hosts' subtrees restyle (restyle_new_selectors)
        std::vector<int>                                     m_regrouped;
        const shared_sheet* find_shared_sheet(const std::string& text, const std::string& baseurl, const std::string& media) const;
        bool                add_grouped_sheet(const media_query_list_list::ptr& media_list);
        bool                remove_grouped_sheet(int sheet);
        int                 group_for(const std::vector<const shared_sheet*>& key);
        int                 new_group(const std::vector<const shared_sheet*>& key);
        // an empty group whose trees also match base's rules (and borrowed's, as its own)
        int                 new_group_on(int base, int borrowed = 0);
        bool                borrow_order(int home, int base);
        // Rules a script added to a sheet (insertRule), or a sheet's new text, keep the sheet's place in the cascade:
        // they come before the rules of sheets added after it.
        void                place_sheet_rules(int sheet, const css_selector::vector& fresh);
        // the <style> of a sheet (null for others); does other's <style> or <link> come after owner in the document
        std::shared_ptr<element> style_sheet_owner(int sheet) const;
        bool                sheet_follows(const element* owner, int other) const;
        // before the first parse: m_css is the cascade order; indexes into it move up
        void                insert_css_at(size_t pos, css_text&& css);
        void                move_to_group(int scope, int group);
        void                make_direct(int scope);
        // shared by all ids in one <svg>, so nested ids don't copy the subtree
        struct svg_definition
        {
            std::shared_ptr<const std::string> src;
            size_t                             start = 0;
            size_t                             len   = 0;
            std::weak_ptr<element>             el; // what the SVG of an <svg> that refers to it is built from
        };
        struct svg_pending_definition
        {
            std::string            id;
            size_t                 start = 0;
            size_t                 len   = 0;
            std::weak_ptr<element> el;
        };
        std::map<std::string, svg_definition>      m_svg_definitions;
        std::vector<svg_pending_definition>        m_svg_pending;
        uint64_t                                   m_svg_definitions_version = 0;
        int                                        m_parse_depth = 0;
        bool                                       m_parse_flat  = false; // inside a too-deep subtree
        std::vector<std::weak_ptr<html_tag>>       m_animated;
        std::vector<std::pair<std::weak_ptr<element>, std::weak_ptr<element>>> m_popover_invokers;
        std::vector<animation_event>               m_animation_events;
        std::chrono::steady_clock::time_point      m_time_origin = std::chrono::steady_clock::now();
        double                                     m_time_offset = 0;
        bool                                       m_time_frozen = false;
        bool                                       m_text_mask_mode = false;
        int                                        m_paint_generation = 0;
        int                                        m_rebuild_generation = 0; // block rebuilds: new stacking contexts, same ink elsewhere
        std::unordered_set<el_image*>              m_image_elements;
        // insertion order; their boxes are the last children of the root's box
        std::vector<std::weak_ptr<element>>        m_top_layer;
        std::unordered_map<const element*, std::shared_ptr<render_item>> m_reusable_renders;
        struct pending_restyle
        {
            std::weak_ptr<element> el;
            invalidation_set       set;
            std::string            why; // YURBA_HTML_RESTYLE_STATS: the names that queued it
        };
        std::vector<pending_restyle>               m_pending_restyles;
        std::unordered_map<uint64_t, style_cache_entry> m_style_cache;
        // style attributes parsed, by text (inline_style). Bounded; cleared when the media change, as values like
        // image-set() are picked while parsing.
        struct text_hash
        {
            using is_transparent = void;
            size_t operator()(std::string_view s) const { return std::hash<std::string_view>()(s); }
        };
        std::unordered_map<std::string, std::shared_ptr<const inline_style_entry>, text_hash, std::equal_to<>> m_inline_styles;
        std::unordered_map<const css_properties*, std::pair<std::shared_ptr<css_properties>, std::shared_ptr<css_properties>>>
                                                   m_text_style_cache;
        std::unordered_map<uint64_t, std::shared_ptr<css_properties>> m_text_style_by_fields;
        int                                        m_style_cache_depth = 0;
        bool                                       m_size_containers   = false;
        // the elements whose computed container-type isn't normal, which update_container_sizes reads instead of
        // walking the whole tree (YouTube's forced layouts spent a third of their time in that walk); verify on use:
        // the element may be gone, its address reused, or its style changed
        std::unordered_map<const element*, std::weak_ptr<element>> m_container_elements;
        // the <iframe>, <embed> and <object> elements this document made, which a browser reads after each layout
        // instead of walking the tree for them (frame_elements)
        std::vector<std::weak_ptr<element>> m_frame_elements;
        // verify on use: the element may be gone and its address reused
        std::unordered_map<const element*, size_t> m_pending_restyle_index;
        // :hover, :active and :focus changes not restyled yet
        struct state_note
        {
            std::weak_ptr<element> el;
            string_id              cls;
            bool                   was;
        };
        std::vector<state_note>                    m_state_notes;
        struct pending_structure
        {
            std::weak_ptr<element> parent, prev, next;
            bool following = false;
            unsigned at = 0; // m_structure_clock when queued
        };
        // orders structure changes and insertions: an element inserted after a change was matched with it in place
        unsigned m_structure_clock = 0;
        bool     m_inserted_since  = false; // an element has m_inserted_at set
        std::vector<pending_structure>             m_pending_structure;
        struct structure_restyle
        {
            std::weak_ptr<element> el;
            bool                   whole = false;
            const char*            why   = "";
        };
        std::vector<structure_restyle>             m_structure_restyles;
        bool                                       m_has_subjects = false;
        void                                       collect_structure_changes();
        // chain: an element and its ancestors; nullptr applies all
        void                                       apply_structure_restyles(const std::vector<const element*>* chain);
        void                                       apply_pending_restyles(const std::vector<const element*>* chain);
        std::unordered_set<element*>               m_base_elements;
        bool                                       m_drawn = false;
        bool                                       m_has_shadow = false;
        std::unordered_map<int, std::weak_ptr<element>> m_shadow_hosts;
        std::vector<std::weak_ptr<element>>             m_pending_inserts; // queue_inserted()
        std::vector<std::weak_ptr<element>> m_pending_slotted;
        // queue_inline_style(); the weak pointer guards against reused addresses
        std::vector<std::weak_ptr<element>>             m_pending_inline;
        std::unordered_map<const element*, std::weak_ptr<element>> m_pending_inline_index;
        // queue_paint_style(): layer_only stays set only if every write to the element was a layer property
        struct pending_paint
        {
            std::weak_ptr<element> el;
            bool                   layer_only = true;
        };
        std::vector<pending_paint>                   m_pending_paint;
        std::unordered_map<const element*, size_t> m_pending_paint_index;
        // ownerless shadow tree sheets (adoptedStyleSheets): they live as long as the host, which a script may
        // still reinsert
        std::unordered_map<int, std::weak_ptr<element>> m_sheet_hosts;
        size_t                                          m_sheet_hosts_sweep = 64;
        void                                            sweep_sheet_hosts();
        std::vector<std::weak_ptr<html_tag>>       m_scroll_animated;
        std::map<const void*, position>            m_backdrop_boxes;
        pixel_t                                    m_draw_x = 0_px;
        pixel_t                                    m_draw_y = 0_px;
        static std::atomic<uint32_t>                                   s_shadow_gen;
        int                                        m_content_generation = 0;
        std::vector<position>                      m_paint_boxes;
        std::vector<position>                      m_layout_damage;
        bool                                       m_layout_damage_full    = true;
        const char*                                m_layout_damage_why     = "first layout"; // for YURBA_HTML_DAMAGE_FULL_LOG
        bool                                       m_layout_damage_unknown = false;
        // some damage lies inside a fixed, sticky or promoted box (a compositor layer of the browser)
        std::vector<const element*>                m_layout_damage_roots; // layer boxes with damage inside
        unsigned                                   m_dmg_epoch = 1;
        std::weak_ptr<render_item>                 m_dmg_root;
        pixel_t                                    m_dmg_width = -1_px;
        std::vector<std::weak_ptr<element>>        m_players;
        bool                                       m_paint_all = false;
        std::vector<std::weak_ptr<element>>        m_anchored;
        unsigned                                   m_paint_counter      = 0;
        std::string                                m_master_styles_text;
        std::string                                m_user_styles_text;
        bool                                       m_restyle_all  = false;
        std::map<int, std::weak_ptr<element>>      m_sheet_owners;
        int                                        m_next_sheet   = 0;
        bool                                       m_check_sheets = false;
        // What each sheet of the document itself gave when it was applied, and the last things done with sheets:
        // repair_sheets() compares the first with what the sheet has now and reports the second.
        struct sheet_record
        {
            size_t selectors = 0;
            size_t text_size = 0;
            bool   other     = false; // fonts, keyframes or registered properties
        };
        std::unordered_map<int, sheet_record>      m_sheet_records;
        std::deque<std::string>                    m_sheet_journal;
        bool                                       m_sheets_touched = false;
        void note_sheet(const char* how, int sheet, int scope, size_t selectors, size_t text_size, bool other);
        css_selector::vector                       m_new_selectors;
        std::vector<std::string>                   m_new_keyframes;
        std::vector<std::string>                   m_new_font_families;
        bool                                       m_tree_dirty   = false;
        std::vector<std::weak_ptr<element>>        m_pending_children;
        struct pseudo_owner
        {
            std::weak_ptr<element> owner;
            const char*            reason;
        };
        std::vector<pseudo_owner>                  m_pseudo_owners;
        std::vector<std::weak_ptr<element>>        m_first_line_owners;
        const render_item*                         m_host_effects = nullptr;
        pixel_t                                    m_host_effects_x = 0_px, m_host_effects_y = 0_px;
        std::function<bool(const element*)>        m_composited_effects;
        std::vector<std::weak_ptr<element>>        m_effect_changes;
        const char*                                m_restyle_reason = "other";
        std::shared_ptr<element>                   render_block_of(const std::shared_ptr<element>& parent);
        // children of target off the paths to changed keep their render items
        bool rebuild_render_block(const std::shared_ptr<element>& target, const std::vector<std::shared_ptr<element>>& changed);
        // the boxes a block rebuild made take the damage state of the old boxes of their elements
        struct old_box_list;
        void adopt_damage(const std::shared_ptr<render_item>& fresh, const std::shared_ptr<render_item>& parent_ri,
                          const old_box_list& old);
        void collect_reusable_renders(const std::shared_ptr<element>& target, const std::shared_ptr<render_item>& old_ri,
                                      const std::vector<std::shared_ptr<element>>& changed);
        void rebuild_root_render(const std::vector<std::shared_ptr<element>>& changed);
        void keep_scrolls(const std::shared_ptr<render_item>& ri);
        void restore_scrolls(const std::shared_ptr<render_item>& ri);
        bool rebuild_render_block_all(const std::shared_ptr<element>& target, const std::shared_ptr<render_item>& parent_ri,
                                      std::list<std::shared_ptr<render_item>>::iterator it);
        bool                                       m_layout_dirty = false;
        bool                                       m_rendered     = false;
        pixel_t                                    m_last_width   = 0_px;
        int                                        m_layout_generation = 0;
        unsigned                                   m_layout_pass       = 1;
        // What the last whole pass was laid out for. A pass with nothing laid out again since keeps its placements and
        // sizes: YouTube's player restyles and reads clientWidth several times a frame, and each pass placed its 855
        // positioned boxes and walked the tree for the document size (3 ms) with nothing changed.
        struct pass_key
        {
            bool    valid      = false;
            pixel_t width      = 0_px;
            pixel_t vw         = 0_px;
            pixel_t vh         = 0_px;
            int     generation = 0;
            pixel_t ret        = 0_px;
        };
        pass_key                                   m_pass_key;
        // scroll containers whose scrollable overflow a transform inside changed; no layout for that
        std::vector<std::weak_ptr<render_item>>    m_scroll_extents;
        std::shared_ptr<element>                   m_focused;
        std::weak_ptr<element>                     m_focus_start; // where Tab goes on from
        bool                                       m_caret_visible = true;
        bool                                       m_focus_visible = false;
        // the last focus change was a click (script focus leaves it as it was)
        bool                                       m_focus_by_mouse = false;
        text_range                                 m_selection;      // start is the anchor, end the focus, in either order
        bool                                       m_text_selecting = false;
        bool                                       m_html_drag      = false;
        std::weak_ptr<element>                     m_range_drag;
        bool                                       m_design_mode    = false;
        bool                                       m_keep_focus     = false;
        // check_focus() told the container the focused element can no longer have the focus; until the focus changes
        // or take_focus_check()
        bool                                       m_focus_check_posted = false;
        unsigned                                   m_selection_version = 0;
        // the selection as painted: text node -> its selected bytes, a replaced element -> (0, SIZE_MAX); built from
        // m_selection when drawn (selected_bytes)
        std::unordered_map<const element*, std::pair<size_t, size_t>> m_sel_paint;
        unsigned                                   m_sel_paint_version = ~0u;
        const element*                             m_sel_paint_root    = nullptr;
        bool                                       m_sel_paint_vertical = false; // vertical text keeps an overlay
        std::unordered_map<const element*, std::vector<text_mark>> m_find_paint; // the find matches by text node
        bool                                       m_find_vertical = false;
        void                                       build_selection_paint();
        std::vector<text_range>                    m_find_matches;
        int                                        m_find_current = -1;

      public:
        YH_NO_UNIQUE_ADDRESS live_count<live_kind::document> m_live_count;

        document(document_container* objContainer);
        virtual ~document();

        document_container* container() const
        {
            return m_container;
        }
        bool prefers_dark() const { return m_media.dark_color_scheme; }
        // for a container that goes away while scripts still hold the document; deletes its fonts now
        void detach_container(document_container* replacement = nullptr);
        // the element whose styles are being computed, for container query units and lh
        static void set_unit_element(const element* el);
        static const element* unit_element();
        // set while a cq unit is resolved; returns the old value
        static bool swap_container_units_used(bool used);
        void use_container_queries()
        {
            m_container_queries = true;
        }
        // bytes of the page's text as parsed (Navigation Timing's body sizes)
        size_t source_size() const { return m_text.size(); }
        document_mode mode() const
        {
            return m_mode;
        }
        uint_ptr  get_font(const font_description& descr, font_metrics* fm);
        pixel_t   render(pixel_t max_width, render_type rt = render_all);
        void      draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip);
        web_color get_def_color() const
        {
            return m_def_color;
        }
        void                         cvt_units(css_length& val, const font_metrics& metrics, pixel_t size) const;
        pixel_t                      to_pixels(const css_length& val, const font_metrics& metrics, pixel_t size) const;
        pixel_t                      width() const;
        pixel_t                      height() const;
        pixel_t                      content_width() const;
        pixel_t                      content_height() const;
        // Parses a sheet the preload scanner expects on a pool thread, or copies its rules if an earlier document parsed
        // the same text; the first add_stylesheet() with the same text and base URL takes the result. Rules are
        // allocated under the using tab's tag (set_thread_tag).
        static void preparse_stylesheet(std::string text, const std::string& baseurl, document_mode mode = no_quirks_mode,
                                        unsigned tag = thread_tag());
        // any thread, periodically: drops preparsed sheets nobody took
        static void trim_preparsed();
        static std::shared_future<raw_rule::vector> preparsed_sheet(std::string text, const std::string& baseurl,
                                                                    document_mode mode, bool start);
        void                         add_stylesheet(const char* str, const char* baseurl, const char* media,
                                                    int scope = 0, int sheet = 0);
        // Rules added to the user-origin sheet (a content blocker's hiding rules): before the first styling they join
        // the sheet parse() was given, after it the elements they match are restyled like after a new author sheet.
        void                         add_user_styles(const std::string& text);
        bool                         on_mouse_over(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                                   const std::function<void(const position&)>& redraw_box);
        std::vector<scroll_values>   on_scroll(pixel_t dx, pixel_t dy, pixel_t x, pixel_t y, pixel_t client_x,
                                               pixel_t client_y) const;
        // scrollbar_down: true if it took the press; scrollbar_move sets pressed when the page shouldn't get the move
        bool scrollbar_down(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                            const std::function<void(const position&)>& redraw_box);
        bool scrollbar_move(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                            const std::function<void(const position&)>& redraw_box, bool& pressed);
        bool scrollbar_up(const std::function<void(const position&)>& redraw_box);
        bool scrollbar_repeat(const std::function<void(const position&)>& redraw_box);
        int  scrollbar_state(const render_item* ri, bool active) const;
        // ri: a box with scrollbars or a resize grip, once (render_item::m_sb_noted)
        void note_scrollbars(const std::weak_ptr<render_item>& ri)
        {
            m_has_scrollbars = true;
            if(ri.expired()) m_scrollbar_boxes_incomplete = true;
            else m_scrollbar_boxes.push_back(ri);
            // rebuilds free boxes; scrollbar_box_at drops them too, but the mouse may not move for a while
            if(m_scrollbar_boxes.size() >= 256 && (m_scrollbar_boxes.size() & 255) == 0)
                std::erase_if(m_scrollbar_boxes, [](const std::weak_ptr<render_item>& w) { return w.expired(); });
        }
        void note_style_change() { m_style_changes++; }
        // a style change that may add or remove positioned items (css_properties::positioned_key)
        void note_positioned_change() { m_positioned_changes++; }
        // Matched properties cache, valid for one style update: viewport, fonts and root font size must not change.
        class style_cache_scope
        {
            document* m_doc;

          public:
            explicit style_cache_scope(document* doc) : m_doc(doc)
            {
                if(m_doc) m_doc->m_style_cache_depth++;
            }
            ~style_cache_scope()
            {
                if(m_doc && --m_doc->m_style_cache_depth == 0) m_doc->clear_style_cache();
            }
            style_cache_scope(const style_cache_scope&)            = delete;
            style_cache_scope& operator=(const style_cache_scope&) = delete;
        };
        // off when size containers use cq units: those depend on the container, not the parent
        bool style_cache_on() const { return m_style_cache_depth > 0 && !(m_size_containers && m_container_units); }
        std::unordered_map<uint64_t, style_cache_entry>& style_cache() { return m_style_cache; }
        // first holds the element's style
        std::unordered_map<const css_properties*, std::pair<std::shared_ptr<css_properties>, std::shared_ptr<css_properties>>>&
             text_style_cache() { return m_text_style_cache; }
        std::unordered_map<uint64_t, std::shared_ptr<css_properties>>& text_style_by_fields() { return m_text_style_by_fields; }
        void clear_style_cache()
        {
            m_style_cache.clear();
            m_text_style_cache.clear();
            m_text_style_by_fields.clear();
        }
        // A style attribute's declarations as compute_styles adds them (author, attached to the element), parsed once
        // per text: a restyle combines them instead of parsing again. Leaflet restyles each of its ~440 markers and
        // tiles several times per zoom step with the same text. Shared: never changed.
        std::shared_ptr<const inline_style_entry> inline_style(const char* text);
        void begin_style_cache_task() { m_style_cache_depth++; }
        void end_style_cache_task()
        {
            if(m_style_cache_depth > 0 && --m_style_cache_depth == 0) clear_style_cache();
        }
        void note_container_element(const element* el);
        // the <iframe>, <embed> and <object> elements in the tree, in tree order
        void frame_elements(std::vector<std::shared_ptr<element>>& out);
        // the first one: the style cache is off from here on where container units are used. Clearing it for every
        // container element computed (each YouTube list item has a few) left it a few elements to hit.
        void note_size_container()
        {
            if(m_size_containers) return;
            m_size_containers = true;
            clear_style_cache();
        }
        static void note_style_cache(bool hit);
        // YURBA_HTML_RESTYLE_STATS: counts compute_styles calls per source and the distinct elements
        static void note_computed(const void* el, const std::string& what);
        void note_rtl_text() { m_has_rtl_text = true; }
        bool has_rtl_text() const { return m_has_rtl_text; }
        void scrollbar_shown(const std::shared_ptr<render_item>& ri) { m_sb_shown.push_back(ri); }
        std::vector<std::shared_ptr<element>> take_user_scrolled();
        bool                         on_lbutton_down(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                                     const std::function<void(const position&)>& redraw_box);
        bool                         on_lbutton_up(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                                   const std::function<void(const position&)>& redraw_box);
        bool                         on_button_cancel(const std::function<void(const position&)>& redraw_box);
        bool                         on_mouse_leave(const std::function<void(const position&)>& redraw_box);

        // The input handlers return true if the document needs repainting; redraw_box gets the changed boxes.
        const std::shared_ptr<element>& focused() const { return m_focused; }
        // keyboard = true shows the focus ring (:focus-visible); script = el.focus(), which shows it unless the
        // last focus came from the mouse. A text field shows it however it was focused, as in Chrome.
        bool set_focus(const std::shared_ptr<element>& el, bool keyboard,
                       const std::function<void(const position&)>& redraw_box = {}, bool script = false);
        // a shown popover's contents follow its invoker in the focus order; null ends that
        void set_popover_invoker(const std::shared_ptr<element>& popover, const std::shared_ptr<element>& invoker);
        std::shared_ptr<element> popover_invoker(const std::shared_ptr<element>& popover) const;
        bool can_focus(const std::shared_ptr<element>& el) const;
        // Focus fixup (HTML "update the rendering", as Chrome): after styles are applied, a focused element that got
        // disabled, display:none, visibility:hidden, inert or lost what made it focusable tells the container once
        // (on_focus_unfocusable). The container's task drops the focus if the element still cannot have it then, so
        // disabling and enabling again in one task blurs nothing. Call in that task: true when check_focus asked.
        bool take_focus_check()
        {
            bool posted          = m_focus_check_posted;
            m_focus_check_posted = false;
            return posted;
        }
        // after styles were applied or an attribute changed: see take_focus_check(). Styles may be stale; the task
        // checks again.
        void check_focus();
        bool focus_next(bool backward, const std::function<void(const position&)>& redraw_box);
        // called after the scripts see the key
        bool on_key_down(control_key key, bool ctrl, bool shift,
                         const std::function<void(const position&)>& redraw_box);
        bool on_char(char32_t ch, const std::function<void(const position&)>& redraw_box);
        // a string inserted at once into the focused text field (an IME commit, DevTools Input.insertText)
        bool on_text(const std::string& text, const std::function<void(const position&)>& redraw_box);
        // the host blinks the caret with set_caret_visible()
        bool has_caret() const;
        void set_caret_visible(bool visible) { m_caret_visible = visible; }
        bool caret_visible() const { return m_caret_visible; }
        position caret_box() const;
        // fires the container's submit event, then submit_form()
        void request_submit(const std::shared_ptr<element>& form, const std::shared_ptr<element>& submitter);
        void submit_form(const std::shared_ptr<element>& form, const std::shared_ptr<element>& submitter);
        void reset_form(const std::shared_ptr<element>& form);
        // index -1: none
        void select_option(const std::shared_ptr<element>& select, int index);

        const text_range& selection() const { return m_selection; }
        bool              has_selection() const { return !m_selection.empty(); }
        bool              set_selection(const text_range& range, const std::function<void(const position&)>& redraw_box = {});
        bool              clear_selection(const std::function<void(const position&)>& redraw_box = {});
        bool              select_all(const std::function<void(const position&)>& redraw_box = {});
        // a double click selects the word under it with the spaces after it, a triple click its paragraph, as
        // Chrome on Windows
        bool              on_lbutton_dblclick(pixel_t x, pixel_t y, const std::function<void(const position&)>& redraw_box);
        bool              on_lbutton_tripleclick(pixel_t x, pixel_t y, const std::function<void(const position&)>& redraw_box);
        std::string       selection_text() const { return range_text(m_selection); }
        std::string       range_text(const text_range& range) const;
        // document coordinates; false if the page has no text
        bool text_position_at(pixel_t x, pixel_t y, std::shared_ptr<element>& el, size_t& offset,
                              const std::shared_ptr<element>& within = nullptr) const;
        // topmost editable ancestor, or null
        std::shared_ptr<element> editing_host(const std::shared_ptr<element>& el) const;
        void set_design_mode(bool on) { m_design_mode = on; }
        // scripts canceled mousedown: the next on_lbutton_down keeps focus and selection
        void keep_focus_once() { m_keep_focus = true; }
        void begin_drag();
        bool design_mode() const { return m_design_mode; }
        bool editing() const;
        // offset: a byte offset in a text node, or a child index in an element
        bool caret_rect(const std::shared_ptr<element>& el, size_t offset, position& rc) const;
        unsigned selection_version() const { return m_selection_version; }
        // What the page selection covers of a text node, painted as Chrome does: the bytes [start, end) of its text;
        // end is SIZE_MAX when the selection goes on past the node (its line ends are then selected too). For a
        // replaced element (an image) the whole of it. False: nothing of it is selected.
        bool selected_bytes(const element* el, size_t& start, size_t& end);
        // the find-in-page matches in a text node, painted with it; null: none
        const std::vector<text_mark>* find_marks(const element* el) const
        {
            if(m_find_paint.empty()) return nullptr;
            auto it = m_find_paint.find(el);
            return it == m_find_paint.end() ? nullptr : &it->second;
        }
        // the selection's colours for text in el: ::selection's background-color and color, or Chrome's own, grey
        // while the view is not focused (document_container::view_active)
        void selection_colors(const std::shared_ptr<element>& el, web_color& background, web_color& text) const;
        bool is_text_at(const std::shared_ptr<element>& el, pixel_t x, pixel_t y) const;
        void show_cursor(pixel_t x, pixel_t y);
        // range_box, range_rects, page_text_box: document coordinates
        position range_box(const text_range& range) const;
        void range_rects(const text_range& range, position::vector& rects) const;
        // reading order; includes user-select: none text but not form control text
        void page_text(std::vector<page_text_run>& out, const std::shared_ptr<element>& within = nullptr) const;
        position page_text_box(const page_text_run& run, size_t from, size_t to) const;

        std::vector<text_range> find_text(const std::string& query, bool case_sensitive) const;
        void set_find_matches(const std::vector<text_range>& matches, int current);
        int  find_current() const { return m_find_current; }
        const std::vector<text_range>& find_matches() const { return m_find_matches; }
        void clear_find() { m_find_matches.clear(); m_find_current = -1; }
        std::shared_ptr<element>     create_element(const char* tag_name, const string_map& attributes);
        std::shared_ptr<element>     root();
        std::shared_ptr<render_item> root_render();
        // the element's boxes move to the end of the root's, outside its ancestors' clips and stacking contexts
        void top_layer_set(const std::shared_ptr<element>& el, bool on);
        // the last in tree order with that anchor-name, excluding for_el and its descendants
        std::shared_ptr<element> find_anchor(const std::string& name, const element* for_el) const;
        bool in_top_layer(const element* el) const;
        void prune_top_layer();
        bool has_top_layer() const { return !m_top_layer.empty(); }
        void append_top_layer(const std::shared_ptr<render_item>& root_ri);
        // nullptr: create a new one
        std::shared_ptr<render_item> take_reusable_render(const element* el);
        // attached or not
        const std::unordered_set<el_image*>& image_elements() const { return m_image_elements; }
        void add_image_element(el_image* img) { m_image_elements.insert(img); }
        void remove_image_element(el_image* img) { m_image_elements.erase(img); }
        const std::unordered_set<element*>& base_elements() const { return m_base_elements; }
        void add_base_element(element* el) { m_base_elements.insert(el); }
        void remove_base_element(element* el) { m_base_elements.erase(el); }
        // area in document coordinates
        void elements_in_area(const position& area, const std::function<void(const std::shared_ptr<element>&)>& cb);
        void                         get_fixed_boxes(position::vector& fixed_boxes, bool without_overlay = false);
        void                         add_fixed_box(const position& pos, bool overlay = false,
                                                   const std::shared_ptr<render_item>& ri = nullptr);
        void                         add_sticky(const std::shared_ptr<render_item>& ri);
        // viewport coordinates, approximate
        void                         get_sticky_boxes(position::vector& boxes, bool without_overlay = false,
                                                      bool viewport_only = false);
        bool                         has_sticky() const { return !m_sticky.empty(); }
        // For hosts that scroll by moving the image: draw_content leaves out viewport-attached boxes, draw_overlay
        // draws only them.
        enum draw_mode_t
        {
            draw_all,
            draw_content,
            draw_overlay
        };
        void                         set_draw_mode(draw_mode_t m) { m_draw_mode = m; }
        // no backgrounds or shadows unless print-color-adjust: exact
        void                         set_print_economy(bool on) { m_print_economy = on; }
        bool                         print_economy() const { return m_print_economy; }
        draw_mode_t                  draw_mode() const { return (draw_mode_t) m_draw_mode; }
        bool                         has_overlay_boxes() const { return !m_fixed_boxes.empty() || !m_sticky.empty(); }
        // drawing coordinates of the viewport's top left, CSS px
        void                         set_fixed_origin(pixel_t x, pixel_t y) { m_fixed_x = x; m_fixed_y = y; }
        pixel_t                      fixed_origin_x() const { return m_fixed_x; }
        pixel_t                      fixed_origin_y() const { return m_fixed_y; }
        // Overlay boxes in paint order, for hosts that move each one themselves. True if the list changed.
        bool                         overlay_boxes(std::vector<std::shared_ptr<render_item>>& boxes);
        void                         draw_overlay_box(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                                                      const render_item* box);
        // The clip of a promoted box's scrolled-in or overflow: hidden ancestors, in document coordinates. A box whose
        // transform and opacity the host applies (set_host_effects) is drawn without it: the host clips after them.
        bool promoted_clip(const render_item* box, position& clip) const
        {
            auto it = m_promoted_clip.find(box);
            if(it == m_promoted_clip.end()) return false;
            clip = it->second;
            return true;
        }
        std::vector<std::shared_ptr<render_item>>* overlay_collect() const { return m_overlay_collect; }
        const render_item*           overlay_only() const { return m_overlay_only; }
        bool                         in_overlay_box() const { return m_overlay_depth > 0; }
        struct overlay_scope
        {
            document& doc;
            bool      on;
            overlay_scope(document& d, bool o) : doc(d), on(o) { if(on) doc.m_overlay_depth++; }
            ~overlay_scope() { if(on) doc.m_overlay_depth--; }
        };
        // Clips set while drawing, so a fixed box can escape those of non-containing ancestors. keep marks one that
        // stays: a column, or a box that contains fixed ones.
        struct drawn_clip
        {
            position        box;
            border_radiuses radius;
            bool            keep = false;
        };
        void push_drawn_clip(const position& box, const border_radiuses& radius, bool keep);
        void pop_drawn_clip();
        // removes up to max escapable clips from the top and returns them in order
        std::vector<drawn_clip> escape_drawn_clips(int max = INT_MAX);
        void                    restore_drawn_clips(const std::vector<drawn_clip>& clips);
        struct stacking_scope
        {
            document& doc;
            size_t    saved;
            explicit stacking_scope(document& d) : doc(d), saved(d.m_drawn_clip_base)
            {
                doc.m_drawn_clip_base = doc.m_drawn_clips.size();
            }
            ~stacking_scope() { doc.m_drawn_clip_base = saved; }
        };

        // outside an overflow clip, hit testing finds only the boxes escaping it
        // A dialog was opened as modal, or stopped being one. While one is open the rest of the page is inert: the
        // pointer finds only what is inside the last opened one (and its backdrop).
        void modal_changed(const std::shared_ptr<element>& dialog, bool open);
        bool blocked_by_modal(const element* el) const;
        bool hit_fixed_only() const { return m_hit_fixed_only; }
        bool hit_absolute() const { return m_hit_absolute; }
        struct hit_fixed_scope
        {
            document& doc;
            bool      saved, saved_absolute;
            hit_fixed_scope(document& d, bool on, bool absolute = false) : doc(d), saved(d.m_hit_fixed_only), saved_absolute(d.m_hit_absolute)
            {
                doc.m_hit_fixed_only = on;
                doc.m_hit_absolute   = absolute;
            }
            ~hit_fixed_scope()
            {
                doc.m_hit_fixed_only = saved;
                doc.m_hit_absolute   = saved_absolute;
            }
        };

      private:
        std::vector<drawn_clip> m_drawn_clips;
        size_t                  m_drawn_clip_base = 0; // where the current stacking context's clips begin
        bool                    m_hit_fixed_only  = false;
        bool                    m_hit_absolute    = false;

      public:
        // border boxes in document coordinates; viewport coordinates when viewport is set
        struct scroll_box
        {
            position box;
            bool     viewport = false;
        };
        void                         scroll_boxes(std::vector<scroll_box>& out);
        std::shared_ptr<class display_list> record(pixel_t x, pixel_t y, const position* clip);
        // draw_overlay_box() as a list (a GPU process can draw layers from it)
        std::shared_ptr<class display_list> record_overlay_box(pixel_t x, pixel_t y, const position* clip, const render_item* box);
        // hidden or clip: only scripts can scroll the page
        int                          viewport_overflow() const;
        int                          viewport_overflow_x() const;
        int                          viewport_overflow_y() const;
        // the host scrolls the page by this amount
        pixel_t                      take_scroll_anchor_adjustment()
        {
            pixel_t a           = m_anchor_adjustment;
            m_anchor_adjustment = 0_px;
            return a;
        }
        void                         add_media_list(const media_query_list_list::ptr& list);
        // in document order
        const font_face::vector&     font_faces() const
        {
            return m_font_faces;
        }
        void add_font_face(font_face face)
        {
            m_font_faces.push_back(std::move(face));
        }
        // in the tree scope, else in the trees its host is in, out to the document
        keyframes_rule::ptr get_keyframes(const std::string& name, int scope) const;
        // by the sheet being parsed, in its tree (keyframes_scope)
        void add_keyframes(const std::string& name, const keyframes_rule::ptr& rule)
        {
            m_keyframes[m_keyframes_scope][name] = rule;
        }
        keyframes_map& keyframes_in(int scope) { return m_keyframes[scope]; }
        // while a sheet of that tree is parsed
        struct keyframes_scope
        {
            document* doc;
            int       saved;
            keyframes_scope(document* d, int scope) : doc(d), saved(d->m_keyframes_scope) { d->m_keyframes_scope = scope; }
            ~keyframes_scope() { doc->m_keyframes_scope = saved; }
        };
        // replace = false for CSS.registerProperty(): a property can be registered only once
        const registered_property* get_registered_property(string_id name) const
        {
            if(m_registered_properties.empty()) return nullptr;
            auto it = m_registered_properties.find(name);
            return it == m_registered_properties.end() ? nullptr : &it->second;
        }
        const std::map<string_id, registered_property>& registered_properties() const { return m_registered_properties; }
        bool register_property(string_id name, const registered_property& prop, bool replace)
        {
            if(!replace && m_registered_properties.contains(name)) return false;
            m_registered_properties[name] = prop;
            if(m_property_record) m_property_record->emplace_back(name, prop);
            return true;
        }
        // set while a sheet is parsed for the cache of parsed sheets: the @property rules it registers
        std::vector<std::pair<string_id, registered_property>>* m_property_record = nullptr;
        // a serialized element with an id inside an inline <svg>
        std::string get_svg_definition(const std::string& id) const
        {
            auto it = m_svg_definitions.find(id);
            if(it == m_svg_definitions.end() || !it->second.src) return {};
            return it->second.src->substr(it->second.start, it->second.len);
        }
        // the element of a definition, if it was serialized from the elements
        std::shared_ptr<element> get_svg_definition_element(const std::string& id) const
        {
            auto it = m_svg_definitions.find(id);
            return it == m_svg_definitions.end() ? nullptr : it->second.el.lock();
        }
        // [start, start + len) of the content commit_svg_definitions() gets
        void add_svg_definition(const std::string& id, size_t start, size_t len, const std::shared_ptr<element>& el = nullptr)
        {
            m_svg_pending.push_back({id, start, len, el});
        }
        void commit_svg_definitions(const std::string& content)
        {
            if(m_svg_pending.empty()) return;
            auto src     = std::make_shared<const std::string>(content);
            bool changed = false;
            for(auto& def : m_svg_pending)
            {
                if(def.start + def.len > src->size()) continue;
                svg_definition& known = m_svg_definitions[def.id];
                if(!known.src || known.src->compare(known.start, known.len, *src, def.start, def.len) != 0 ||
                   known.el.lock() != def.el.lock())
                {
                    changed = true;
                }
                known = svg_definition{src, def.start, def.len, def.el};
            }
            m_svg_pending.clear();
            if(changed)
            {
                m_svg_definitions_version++;
                mark_paint_all();
            }
        }
        uint64_t svg_definitions_version() const { return m_svg_definitions_version; }

        // While true, the container calls update_animations() every frame.
        bool has_animations() const
        {
            return !m_animated.empty();
        }
        void animated_elements(std::vector<std::shared_ptr<html_tag>>& out) const
        {
            for(const auto& w : m_animated)
            {
                if(auto el = w.lock()) out.push_back(el);
            }
        }
        bool update_animations(const std::function<void(const position&)>& redraw_box);
        // layers: the elements of the boxes drawn as compositor layers (fixed, sticky, promoted) that the repainted
        // box is in, innermost first; empty when it's painted with the page
        bool update_animations(
            const std::function<void(const position& box, const std::vector<const element*>& layers)>& redraw_box);
        void layer_roots_of(element* el, std::vector<const element*>& out) const;
        void flush_script_animations();
        void add_scroll_animated(const std::shared_ptr<html_tag>& el);
        // true if there are scroll-driven animations; the container then runs update_animations
        bool scrolled();
        std::vector<animation_event> take_animation_events();
        void add_animation_event(animation_event&& ev);
        // ms
        double animation_time() const;
        void advance_animation_time(double ms)
        {
            m_time_offset += ms;
        }
        // for tests: the clock then moves only with advance_animation_time()
        void freeze_animation_time()
        {
            m_time_offset = animation_time();
            m_time_frozen = true;
        }
        void add_animated(const std::shared_ptr<html_tag>& el);
        bool drawn() const { return m_drawn; }
        // The generation is global so an element can read it without locking its document.
        bool            has_shadow_trees() const { return m_has_shadow; }
        static uint32_t shadow_generation() { return s_shadow_gen.load(std::memory_order_relaxed); }
        // drops every element's cached tree scope, also of elements in no document (a fragment's)
        static void     bump_shadow_generation() { s_shadow_gen.fetch_add(1, std::memory_order_relaxed); }
        void            shadow_changed()
        {
            m_has_shadow = true;
            bump_shadow_generation();
        }
        // shadow tree scope -> host; a sheet added to the scope restyles only the host's subtree
        void note_shadow_host(int scope, const std::shared_ptr<element>& host) { m_shadow_hosts[scope] = host; }
        std::shared_ptr<element> shadow_host(int scope) const
        {
            auto it = m_shadow_hosts.find(scope);
            return it == m_shadow_hosts.end() ? nullptr : it->second.lock();
        }
        // lets transitions start in tools that don't draw
        void set_drawn() { m_drawn = true; }
        int paint_generation() const
        {
            return m_paint_generation;
        }
        // the z-index lists: also new after a block rebuild, which keeps the ink of the rest of the page
        int z_generation() const
        {
            return m_paint_generation + m_rebuild_generation;
        }
        // not bumped by animations
        int content_generation() const
        {
            return m_content_generation;
        }
        void invalidate_content()
        {
            // unique across documents: containers cache by element address
            static std::atomic<int> counter{0};
            m_content_generation = ++counter;
        }
        unsigned next_paint_version()
        {
            return ++m_paint_counter;
        }
        int layout_generation() const
        {
            return m_layout_generation;
        }
        // styles and the render tree change only between passes
        unsigned layout_pass() const
        {
            return m_layout_pass;
        }
        void invalidate_layout()
        {
            m_layout_generation++;
            m_layout_dirty = true;
        }
        void mark_layout_dirty(const std::shared_ptr<element>& el);
        // A transform changed inside the scroll container ri: its scroll extent is measured again at the next pass, with
        // no layout (Chrome lays nothing out for a transform)
        void note_scroll_extent(const std::shared_ptr<render_item>& ri)
        {
            m_scroll_extents.push_back(ri);
        }
        // background-clip: text draws the text as an opaque glyph mask
        bool text_mask_mode() const
        {
            return m_text_mask_mode;
        }
        bool set_text_mask_mode(bool mode)
        {
            bool old         = m_text_mask_mode;
            m_text_mask_mode = mode;
            return old;
        }

      private:
        bool update_changed_styles(const std::function<void(const position&)>& redraw_box);
        bool apply_state_notes(std::vector<std::shared_ptr<element>>* svgs);

      public:

        bool                         media_changed();
        bool                         lang_changed();
        bool                         match_lang(const std::string& lang);
        void                         add_tabular(const std::shared_ptr<render_item>& el);
        std::shared_ptr<const element> get_over_element() const
        {
            return m_over_element;
        }

        void append_children_from_string(element& parent, const char* str, bool replace_existing);
        void dump(dumper& cout);

        static document::ptr createFromString(const estring& str, document_container* container,
                                              const std::string& master_styles = html::master_css,
                                              const std::string& user_styles   = {});

        // Builds the element tree without styles; finalize() applies them, render() calls it when needed.
        static document::ptr parse(const estring& str, document_container* container,
                                   const std::string& master_styles = html::master_css,
                                   const std::string& user_styles   = {});
        void finalize();
        bool is_finalized() const
        {
            return m_finalized;
        }

        // parsed in parent's context, not inserted
        elements_list parse_fragment(const std::shared_ptr<element>& parent, const std::string& html);
        void restyle(const std::shared_ptr<element>& el);
        // layout = false: only painted properties changed. layer_only: only transform or opacity changed.
        // inline_only: only el's style attribute changed, not its children.
        void refresh_style(const std::shared_ptr<element>& el, bool layout, bool layer_only = false, bool inline_only = false);
        // a CSS animation changed only these custom properties of el; false: restyle el with refresh_style instead
        bool restyle_animated_vars(const std::shared_ptr<element>& el, const std::set<std::string>& names);
        // document coordinates; true if everything must be repainted
        bool take_paint_boxes(std::vector<position>& boxes);
        // document coordinates; false if unknown, so repaint the whole view. layer_roots: the elements of the fixed,
        // sticky and promoted boxes with damage inside: the browser's layers of the others can stay as they are
        bool take_layout_damage(std::vector<position>& boxes, std::vector<const element*>* layer_roots = nullptr);
        void mark_layout_damage_unknown() { m_layout_damage_unknown = true; }
        static void take_damage_full_stats(uint64_t out[4]);
        void collect_layout_damage(pixel_t width);
        // Inline contexts laid out and not joined since (render_item_inline_context::join_text). Joining is put off
        // until a context's layout settles: splitting and joining again on every layout cost as much as the layout.
        void queue_text_join(const std::shared_ptr<render_item>& ri) { m_text_join_queue.push_back(ri); }
        // joins the contexts laid out at least settle_ms ago (all with settle_ms < 0) for up to budget_ms; true when
        // some are left. render() does a little, the host's idle timer the rest.
        bool join_settled_text(int settle_ms, double budget_ms);
        static uint32_t join_clock_ms();
        std::vector<std::weak_ptr<render_item>> m_text_join_queue;
        uint32_t                                m_join_checked_ms = 0;
        bool layout_damage_unknown() const { return m_layout_damage_unknown; }
        void add_anchored(const std::shared_ptr<element>& el) { m_anchored.push_back(el); }
        bool has_anchored() const { return !m_anchored.empty(); }
        void anchors_scrolled();
        void mark_paint_all()
        {
            m_paint_all = true;
        }
        void repaint_element(const std::shared_ptr<element>& el);
        // <html>, or <body> in it: its background is the canvas's
        bool paints_canvas(const std::shared_ptr<element>& el) const;
        // document coordinates
        void add_paint_box(const position& box)
        {
            if(m_paint_boxes.size() < 512) m_paint_boxes.push_back(box);
            else mark_paint_all();
        }
        void media_attached(const std::shared_ptr<element>& el);
        std::vector<std::shared_ptr<element>> media_elements();
        void restyle_invalidated(const std::shared_ptr<element>& el, const invalidation_set& set);
        void restyle_targets(const std::vector<std::shared_ptr<element>>& targets, const element* stop);
        void restyle_container_rules(const std::shared_ptr<element>& container);
        // A backdrop filter reads surrounding content, so repainting part of its box must repaint all of it.
        void note_backdrop(const void* key, const position& box_in_draw_coordinates);
        // rc in document coordinates
        void expand_to_backdrops(position& rc) const;
        // Call after a script sets a pseudo-class (:defined, :state(), :open...). Restyles only its dependents, like
        // attribute_changed; restyling the subtree made every custom element upgrade re-match it.
        int pseudo_class_changed(const std::shared_ptr<element>& el, string_id cls);
        // set_pseudo_class() changed :hover, :active or :focus; was: the state before. Restyled by
        // update_changed_styles() or at the next render.
        void note_state(const std::shared_ptr<element>& el, string_id cls, bool was);
        // Call before the focused element is taken out of the document (with a node around it, or to be put elsewhere):
        // it loses the focus with change, blur and focusout, still in its place, as in Chrome. silent: no events.
        void blur_removed(bool silent = false);
        // A frame's document: its <iframe> is not rendered (display: none on it or above), so nothing in here can have
        // the focus (the focus fixup takes it away, as in Chrome).
        void set_frame_hidden(bool hidden)
        {
            if(hidden == m_frame_hidden) return;
            m_frame_hidden = hidden;
            if(hidden) check_focus();
        }
        bool m_frame_hidden = false;
        // m_focused loses the focus, with change, blur and focusout unless silent. false: a handler moved it elsewhere.
        bool leave_focus(const std::shared_ptr<element>& next, bool silent);
        // Call after nodes were taken out of parent. When the focused element went with them nothing has the
        // focus any more; the events are blur_removed's.
        void focus_removed(const std::shared_ptr<element>& parent);
        // Call after what a control's validity depends on may have changed (its value, a message set by a
        // script): when it became valid or invalid, restyles what :valid, :invalid, :in-range and :out-of-range
        // select, on it and on the forms and fieldsets around it. Returns as attribute_changed() does.
        int validity_changed(const std::shared_ptr<element>& el);
        // the same after an attribute changed, for the attributes validity reads
        void validity_inputs_changed(const std::shared_ptr<element>& el, const std::string& name);
        // Call after the attribute changed. 0: nothing depends on it, 1: el was restyled, 2: its subtree was.
        int attribute_changed(const std::shared_ptr<element>& el, const std::string& name,
                              const std::string& old_value, const std::string& new_value);
        void restyle_element(const std::shared_ptr<element>& el);
        // true if el is inside a display: none subtree whose restyles wait (el is then left as it is)
        bool defer_hidden(const std::shared_ptr<element>& el);
        // tag became display: none in a restyle: true if its descendants are left with their old styles instead of
        // being recomputed (they are when it is shown; a read in between recomputes the chain read)
        bool skip_hidden_children(html_tag* tag, int display_before);
        // tag is shown and flush_unhidden will restyle its subtree
        bool unhidden_pending(const html_tag* tag) const;
        void flush_unhidden();
        std::vector<std::weak_ptr<element>> m_unhidden;
        // one more for every restyle put off, so a read knows what it restyled since is still current
        unsigned m_hidden_epoch = 0;
        bool     m_quiet_restyle = false;
        // fires the click event, then the default action; checkboxes change state before the event
        void click_element(const std::shared_ptr<element>& el);
        void tree_changed()
        {
            m_tree_dirty = m_layout_dirty = true;
        }
        // new elements must be restyled with restyle() first
        void children_changed(const std::shared_ptr<element>& parent);
        void restyle_new_siblings(const std::vector<std::shared_ptr<element>>& roots);
        // Insertion: call after it with first/last the inserted nodes. Removal: call before it with first == last the
        // removed node. All children removed: first and last null.
        void child_list_changed(const std::shared_ptr<element>& parent, const std::shared_ptr<element>& first,
                                const std::shared_ptr<element>& last);
        void note_has_subjects() { m_has_subjects = true; }
        // the block is rebuilt: a stale pseudo-element left in the render tree can't be hit
        void pseudo_removed(const std::shared_ptr<element>& owner) { m_pseudo_owners.push_back({owner, m_restyle_reason}); }
        void add_first_line_owner(const std::shared_ptr<element>& el) { m_first_line_owners.push_back(el); }
        // for YURBA_HTML_LAYOUTLOG
        struct restyle_reason_scope
        {
            document*   doc;
            const char* saved;
            restyle_reason_scope(document* d, const char* why) : doc(d), saved(d->m_restyle_reason) { d->m_restyle_reason = why; }
            ~restyle_reason_scope() { doc->m_restyle_reason = saved; }
        };
        // while this box is drawn or measured, its own transform and opacity are left out for the host to apply
        void set_host_effects(const render_item* box) { m_host_effects = box; }
        const render_item* host_effects() const { return m_host_effects; }
        void note_host_effects_origin(pixel_t x, pixel_t y) { m_host_effects_x = x; m_host_effects_y = y; }
        void host_effects_origin(pixel_t& x, pixel_t& y) const { x = m_host_effects_x; y = m_host_effects_y; }
        // composited elements report transform/opacity animations in take_effect_changes() instead of repainting
        void set_composited_effects(std::function<bool(const element*)> composited) { m_composited_effects = std::move(composited); }
        bool composited_effects(const element* el) const { return m_composited_effects && m_composited_effects(el); }
        void note_effect_change(const std::shared_ptr<element>& el) { m_effect_changes.push_back(el); }
        std::vector<std::shared_ptr<element>> take_effect_changes()
        {
            std::vector<std::shared_ptr<element>> out;
            for(const auto& w : m_effect_changes)
            {
                if(auto el = w.lock()) out.push_back(el);
            }
            m_effect_changes.clear();
            return out;
        }
        void flush_children_changes();
        void paint_changed();
        bool rendered() const { return m_rendered; }
        // the sheet is removed when its owner leaves the document
        int  new_sheet_id(const std::shared_ptr<element>& owner = nullptr);
        // selector scope of a tree scope: its group (see scope groups) or itself
        static constexpr int scope_group_base = 1 << 28;
        int scope_class(int scope) const
        {
            return scope > 0 && (size_t) scope < m_scope_groups.size() && m_scope_groups[(size_t) scope] ? m_scope_groups[(size_t) scope] : scope;
        }
        const std::vector<int>& scope_groups() const { return m_scope_groups; }
        // the selector scopes of a group's rules (see scope groups), nullptr for a scope that is no group
        const std::vector<int>* group_chain(int group) const
        {
            const size_t at = (size_t) (group - scope_group_base);
            return group >= scope_group_base && at < m_group_chains.size() && !m_group_chains[at].empty() ? &m_group_chains[at] : nullptr;
        }
        const std::vector<std::vector<int>>& group_chains() const { return m_group_chains; }
        // the selector scopes whose rules apply in a tree of selector scope cls (scope_class): a group's chain, or cls
        template<class F> void for_rule_scopes(int cls, F f) const
        {
            if(const std::vector<int>* chain = group_chain(cls))
            {
                for(int s : *chain) f(s);
            } else f(cls);
        }
        void remove_stylesheet(int sheet);
        // A first frame drawn while a parser script waits shows what a browser has parsed by then: these elements and
        // their subtrees stay out of the render tree (the document is parsed whole before its scripts run). Rebuilds
        // the render tree; an empty list ends it.
        void set_render_cutoff(const std::vector<std::shared_ptr<element>>& hidden);
        bool render_cutoff_hides(const element* el) const { return !m_render_cutoff.empty() && m_render_cutoff.contains(el); }
        // keeps the sheet's id, position and owner
        void replace_stylesheet(int sheet, const char* str, const char* baseurl, const char* media, int scope);
        void nodes_removed()
        {
            if(!m_sheet_owners.empty()) m_check_sheets = true;
        }
        void check_sheets();
        // Looks for a style sheet link whose text arrived and whose rules are not there: the sheet is gone, it has
        // none of the rules it gave, or its text gave none at all (or only its fonts and other at-rules, though it
        // holds style rules); for one whose load ended without a result nobody was told of, or never started; and
        // for selectors missing from the index. What it finds it puts right (the text is applied again, the sheet
        // loaded again, the index made anew) and describes; "" when all is well. render() calls it after sheets
        // were added or removed, or a link's load ended, and tells the container.
        std::string repair_sheets();
        // a link's sheet load ended (el_link): the next render's repair_sheets looks at the links
        void sheet_load_ended() { m_sheets_touched = true; }
        std::string check_styles();
        // what the author sheets are made of, in numbers: selectors, compounds, their parts, rules, text
        std::string sheet_stats() const;
        // for tests: the rules of the first linked sheet go as if lost, without the link knowing; with fonts_only,
        // those of the first sheet that has other rules too (fonts), and its record says it gave no style rules, as
        // when only the start of a sheet came
        void debug_lose_sheet(bool fonts_only = false);
        float viewport_unit_width() const;
        float viewport_unit_height() const;
        // viewport size includes scrollbars
        const media_features& media() const { return m_media; }
        const std::vector<std::shared_ptr<css_selector>>& author_selectors() const;
        size_t author_selectors_version() const { return m_styles.version(); }
        // Viewport scrollbars (drawn by the host): <body>'s if ::-webkit-scrollbar rules style it, else the root's.
        scrollbar_style viewport_scrollbars() const;
        const std::vector<std::shared_ptr<css_selector>>& scrollbar_selectors() const;
        // the author rules for ::selection
        const std::vector<std::shared_ptr<css_selector>>& selection_selectors() const;
        // for developer tools
        void rule_changed(const rule_source* src);
        bool set_rule_selector(const rule_source* src, const std::string& text);
        std::vector<std::shared_ptr<css_selector>> sheet_selectors(int sheet) const;
        bool sheets_used() const { return m_next_sheet > 0; }

        bool needs_layout() const
        {
            return m_tree_dirty || m_layout_dirty || m_restyle_all || !m_new_selectors.empty() || !m_pending_children.empty() ||
                   !m_pending_inserts.empty() || !m_pending_slotted.empty() || !m_pending_inline.empty() ||
                   !m_pseudo_owners.empty() ||
                   !m_pending_restyles.empty() || !m_state_notes.empty() || !m_pending_structure.empty() || !m_structure_restyles.empty() ||
                   !m_scroll_extents.empty() || !m_rendered;
        }
        void flush_restyles();
        // Script-inserted subtrees are styled together at the next style read or render, as in browsers, not per insert.
        void queue_inserted(const std::vector<std::shared_ptr<element>>& roots);
        void flush_inserted();
        // A styled light child moved into a slot: restyled alone (::slotted(), inheritance from the slot), not as a new
        // subtree. Matching uses the light tree, so its descendants keep their styles.
        void queue_slotted(const std::shared_ptr<element>& el);
        void queue_inline_style(const std::shared_ptr<element>& el);
        void flush_inline_styles();
        // An inline style write that changes no layout (transform, opacity, z-index, colors): the element restyles
        // once, at the end of the script task or before a style or layout read, instead of once per write. Leaflet
        // writes a transform and a z-index to each of hundreds of markers per zoom step, ~0.1 ms each.
        void queue_paint_style(const std::shared_ptr<element>& el, bool layer_only);
        void flush_paint_styles();
        // for getComputedStyle: no layout; false if that needs a render
        bool ensure_style(const std::shared_ptr<element>& el);
        // Inside a display: none subtree restyles wait until it is shown (most of youtube.com's elements are in its
        // hidden watch page, and restyling them took 130 ms of each load). A read of an element's style there restyles
        // the elements from that subtree's top down to it. After ensure_style() or ensure_layout().
        void ensure_hidden_style(const std::shared_ptr<element>& el);
        // a deferred subtree's top got another display: its subtree is restyled at the next flush
        void note_unhidden(const std::shared_ptr<element>& el);
        // no transitions: the styles were never shown
        bool quiet_restyle() const { return m_quiet_restyle; }
        void ensure_layout();
        // width of the last render(), or the viewport width
        pixel_t layout_width() const;
        void add_field_text(const std::shared_ptr<element>& el);
        void add_text_children(const std::shared_ptr<element>& parent, const std::string& text);

        // must be set before any element is created
        void set_document_mode(document_mode mode);
        // for a tree built with create_element() instead of parsed; only the first call does anything
        void finalize_from_external_root(const std::shared_ptr<element>& root,
                                         const std::string&              master_styles = html::master_css,
                                         const std::string&              user_styles   = {});

      private:
        uint_ptr add_font(const font_description& descr, font_metrics* fm);
        std::string font_key(const font_description& descr) const;

        // the caller destroys the result
        lxb_html_document* parse_html(estring str);
        // ns: the context element's lexbor namespace
        elements_list parse_html_fragment(const char* context, const char* html, size_t size, int ns = 0);
        // node is an lxb_dom_node_t*
        void         create_node(void* node, elements_list& elements, bool parseTextNode, bool process_root);
        bool         update_media_lists(const media_features& features);
        void         rebuild_render_tree();
        void         update_tree();
        void         restyle_all();
        void         restyle_new_selectors();
        // queues the restyles selectors with these names need; name is for the layout log
        int names_changed(const std::shared_ptr<element>& el, const std::vector<std::pair<attr_select_type, string_id>>& changed,
                          const std::string& name);
        pixel_t      render_pass(pixel_t max_width, render_type rt);
        bool update_container_sizes(std::vector<std::shared_ptr<element>>* changed = nullptr);
        pixel_t      snap_scroll(const std::shared_ptr<element>& el, bool vertical) const;

      public:
        // top in CSS px; viewport is the on-screen page height
        pixel_t snap_viewport_top(pixel_t top, pixel_t viewport, pixel_t max_top) const;

      private:
        void         apply_styles(const std::shared_ptr<element>& el);
        // display_depth -1: all levels. computed_subtree = false: descendants keep their styles. box_only: of el's
        // layout style only its own box changed, not what it hands down, so its descendants keep their layouts.
        void         layout_changed(const std::shared_ptr<element>& el, const std::vector<intptr_t>& display_before,
                                    const std::vector<std::shared_ptr<const element>>* pseudo_before = nullptr, bool deep = true,
                                    int display_depth = -1, bool computed_subtree = true, bool box_only = false);
        void         fix_tables_layout();
        void         draw_focus(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip);
        void         draw_text_highlights(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip);
        void         fill_rect(uint_ptr hdc, pixel_t x, pixel_t y, const position& rc, const position* clip, web_color color);
        std::shared_ptr<element> focus_target(const std::shared_ptr<element>& el) const;
        void fix_table_children(const std::shared_ptr<render_item>& el_ptr, style_display disp, const char* disp_str);
        void fix_table_parent(const std::shared_ptr<render_item>& el_ptr, style_display disp, const char* disp_str);
    };

    inline std::shared_ptr<element> document::root()
    {
        return m_root;
    }

    inline std::shared_ptr<render_item> document::root_render()
    {
        return m_root_render;
    }

    inline void document::add_tabular(const std::shared_ptr<render_item>& el)
    {
        m_tabular_elements.push_back(el);
    }

    inline bool document::match_lang(const std::string& lang)
    {
        return lang == m_lang || lang == m_culture;
    }
} // namespace yurba::html

#endif // YURBA_HTML_DOCUMENT_H
