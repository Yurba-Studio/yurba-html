// document queued changes: child lists, structure restyles, inserted and slotted nodes, inline and paint styles,
// deferred hidden subtrees, pending restyles, state notes and animations.
#include <atomic>
#include <climits>
#include <queue>
#include <set>
#include <chrono>
#include <mutex>
#include <thread>
#include "html.h"
#include "document.h"
#include "css_parser.h"
#include "document_container.h"
#include "element_animations.h"
#include "el_anchor.h"
#include "el_base.h"
#include "el_body.h"
#include "el_break.h"
#include "el_cdata.h"
#include "el_comment.h"
#include "el_control.h"
#include "el_meter.h"
#include "el_div.h"
#include "el_font.h"
#include "el_image.h"
#include "el_canvas.h"
#include "el_media.h"
#include "el_iframe.h"
#include "el_embed.h"
#include "el_svg.h"
#include "el_link.h"
#include "el_para.h"
#include "el_script.h"
#include "el_space.h"
#include "el_style.h"
#include "el_table.h"
#include "el_td.h"
#include "el_text.h"
#include "el_title.h"
#include "el_tr.h"
#include <lexbor/dom/interfaces/character_data.h>
#include <lexbor/dom/interfaces/processing_instruction.h>
#include <lexbor/html/html.h>
#include <lexbor/html/interfaces/template_element.h>
#include <lexbor/html/tag.h>
#include "html_tag.h"
#include "render_block.h"
#include "render_inline_context.h"
#include "render_inline.h"
#include "render_item.h"
#include "render_table.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

namespace yurba::html
{
    static bool is_element_node(const element::ptr& e)
    {
        return e->as_html_tag() && !e->is_text() && !e->is_comment();
    }

    void document::child_list_changed(const element::ptr& parent, const element::ptr& first, const element::ptr& last)
    {
        if(!m_finalized || !m_root || !parent) return;
        static const bool off = getenv("YURBA_HTML_NO_STRUCTURE") != nullptr;
        if(off) return;
        auto ptag = parent->as_html_tag();
        if(!ptag) return;
        if(!m_has_subjects && (ptag->m_structure_flags & ~(html_tag::sf_has_self | html_tag::sf_has_subtree)) == 0) return;
        const auto&  children = parent->children();
        element::ptr prev, next;
        if(first && last)
        {
            // searched from the end since appends are common
            auto it = std::find(children.rbegin(), children.rend(), first);
            if(it != children.rend())
            {
                for(auto p = std::next(it); p != children.rend(); ++p)
                {
                    if(is_element_node(*p))
                    {
                        prev = *p;
                        break;
                    }
                }
            }
            auto jt = std::find(children.rbegin(), children.rend(), last);
            if(jt != children.rend())
            {
                for(auto n = jt.base(); n != children.end(); ++n)
                {
                    if(is_element_node(*n))
                    {
                        next = *n;
                        break;
                    }
                }
            }
        }
        m_pending_structure.push_back({parent, prev, next, false, ++m_structure_clock});
    }

    void document::collect_structure_changes()
    {
        if(m_pending_structure.empty()) return;
        std::vector<pending_structure> pending;
        pending.swap(m_pending_structure);
        std::unordered_set<const element*> seen_subtree, seen_self;
        // The change of the entry being read (its m_structure_clock). An element inserted after it, or inside one, was
        // matched with the change in place: appending 20 items to a list with :last-child rules restyled each item's
        // subtree again as the "last" one before the next (YouTube's related videos and comments).
        unsigned change_at = 0;
        auto matched_after = [&](const element::ptr& el) {
            if(!m_inserted_since) return false;
            for(const element* e = el.get(); e; e = e->parent_ptr())
            {
                auto t = e->as_html_tag();
                if(t && t->m_inserted_at > change_at) return true;
            }
            return false;
        };
        auto add = [&](const element::ptr& el, bool whole, const char* why) {
            if(!el || !el->as_html_tag()) return;
            if(matched_after(el)) return;
            if(whole ? seen_subtree.insert(el.get()).second : seen_self.insert(el.get()).second)
            {
                m_structure_restyles.push_back({el, whole, why});
            }
        };
        auto flags_of = [](const element::ptr& el) -> uint16_t {
            auto t = el ? el->as_html_tag() : nullptr;
            return t ? t->m_structure_flags : 0;
        };
        std::unordered_map<const element*, bool> has_changed;
        auto add_subject = [&](const element::ptr& el) {
            uint16_t f = flags_of(el);
            if(f & (html_tag::sf_has_self | html_tag::sf_has_subtree | html_tag::sf_has_following))
            {
                auto it = has_changed.find(el.get());
                if(it == has_changed.end()) it = has_changed.emplace(el.get(), el->as_html_tag()->has_results_changed()).first;
                if(!it->second) return;
            }
            if(f & html_tag::sf_has_subtree) add(el, true, "has-subtree");
            else if(f & html_tag::sf_has_self) add(el, false, "has-self");
            if((f & html_tag::sf_has_following) && el->parent())
            {
                // div:has(x) ~ p: the elements after it
                const auto& sibs = el->parent()->children();
                for(auto it = std::find(sibs.begin(), sibs.end(), el); it != sibs.end(); ++it)
                {
                    if(is_element_node(*it)) add(*it, true, "has-following");
                }
            }
        };
        for(const auto& p : pending)
        {
            auto parent = p.parent.lock();
            if(!parent) continue;
            change_at = p.at;
            auto prev = p.prev.lock(), next = p.next.lock();
            if(prev && prev->parent() != parent) prev = nullptr;
            if(next && next->parent() != parent) next = nullptr;
            uint16_t    f  = flags_of(parent);
            const auto& ch = parent->children();
            if(next && (f & (html_tag::sf_children_adjacent | html_tag::sf_children_forward)))
            {
                bool all = (f & html_tag::sf_children_forward) != 0;
                for(auto it = std::find(ch.begin(), ch.end(), next); it != ch.end(); ++it)
                {
                    if(!is_element_node(*it)) continue;
                    add(*it, true, all ? "forward" : "adjacent");
                    if(!all) break;
                }
            }
            if(prev && (f & (html_tag::sf_children_last | html_tag::sf_children_backward)))
            {
                bool all = (f & html_tag::sf_children_backward) != 0;
                for(auto it = std::find(ch.rbegin(), ch.rend(), prev); it != ch.rend(); ++it)
                {
                    if(!is_element_node(*it)) continue;
                    add(*it, true, all ? "backward" : "last");
                    if(!all) break;
                }
            }
            if(f & html_tag::sf_empty) add(parent, false, "empty");
            if(!m_has_subjects) continue;
            if(p.following && parent->parent())
            {
                std::function<void(const element::ptr&)> scan = [&](const element::ptr& e) {
                    add_subject(e);
                    for(const auto& c : e->children()) scan(c);
                };
                const auto& sibs = parent->parent()->children();
                auto        it   = std::find(sibs.begin(), sibs.end(), parent);
                if(it != sibs.end())
                {
                    for(++it; it != sibs.end(); ++it) scan(*it);
                }
            }
            // :has() subjects: ancestors and the siblings before them
            for(element::ptr a = parent; a; a = a->parent())
            {
                add_subject(a);
                if(a == parent && (f & html_tag::sf_children_has_sibling))
                {
                    for(const auto& c : ch) add_subject(c);
                }
                auto up = a->parent();
                if(up && (flags_of(up) & html_tag::sf_children_has_sibling))
                {
                    for(const auto& c : up->children())
                    {
                        if(c == a) break;
                        add_subject(c);
                    }
                }
            }
        }
    }

    void document::apply_structure_restyles(const std::vector<const element*>* chain)
    {
        if(m_structure_restyles.empty()) return;
        style_source_scope src(chain ? "structure-read" : "structure");
        style_cache_scope cache(this);
        std::vector<element::ptr> subtree, self;
        // for YURBA_HTML_RESTYLE_STATS: what queued each restyle
        static const bool stats = getenv("YURBA_HTML_RESTYLE_STATS") != nullptr;
        std::unordered_map<const element*, const char*> why_of;
        for(auto& r : m_structure_restyles)
        {
            if(!stats) break;
            if(auto el = r.el.lock()) why_of.emplace(el.get(), r.why);
        }
        if(chain)
        {
            // only el and its ancestors; others stay pending
            std::vector<structure_restyle> rest;
            for(auto& r : m_structure_restyles)
            {
                auto el = r.el.lock();
                if(!el) continue;
                if(std::ranges::contains(*chain, el.get())) (r.whole ? subtree : self).push_back(el);
                else rest.push_back(std::move(r));
            }
            m_structure_restyles.swap(rest);
        } else
        {
            for(auto& r : m_structure_restyles)
            {
                if(auto el = r.el.lock()) (r.whole ? subtree : self).push_back(el);
            }
            m_structure_restyles.clear();
        }
        std::unordered_set<const element*> seen_subtree, seen_self;
        for(const auto& el : subtree) seen_subtree.insert(el.get());
        auto inside = [&](const element::ptr& el, bool self_too) {
            for(auto a = self_too ? el : el->parent(); a; a = a->parent())
            {
                if(seen_subtree.contains(a.get())) return true;
            }
            return false;
        };
        auto connected = [&](const element::ptr& el) {
            element::ptr top = el;
            while(top->parent()) top = top->parent();
            return top == m_root;
        };
        std::unordered_set<const element*> done;
        for(const auto& el : subtree)
        {
            if(!done.insert(el.get()).second) continue;
            if(!inside(el, false) && el->initialized() && connected(el))
            {
                style_source_scope why(stats ? why_of[el.get()] : t_style_source);
                restyle(el);
            }
        }
        for(const auto& el : self)
        {
            if(!seen_self.insert(el.get()).second) continue;
            if(!inside(el, true) && el->initialized() && connected(el)) restyle_element(el);
        }
    }

    void document::queue_inserted(const std::vector<element::ptr>& roots)
    {
        // before the first render, finalize() styles the whole tree anyway
        if(!m_finalized || !m_root) return;
        // YURBA_HTML_EAGER_INSERT: style immediately (for comparisons)
        static const bool eager = getenv("YURBA_HTML_EAGER_INSERT") != nullptr;
        if(eager)
        {
            style_source_scope src("insert");
            restyle_new_siblings(roots);
            return;
        }
        for(const auto& el : roots)
        {
            if(el) m_pending_inserts.push_back(el);
        }
        m_layout_dirty = true;
    }

    void document::queue_slotted(const element::ptr& el)
    {
        if(!m_finalized || !m_root || !el) return;
        m_pending_slotted.push_back(el);
        m_layout_dirty = true;
    }

    void document::flush_inserted()
    {
        if(m_pending_inserts.empty() && m_pending_slotted.empty()) return;
        auto slotted = std::move(m_pending_slotted);
        m_pending_slotted.clear();
        auto list = std::move(m_pending_inserts);
        m_pending_inserts.clear();
        std::unordered_set<const element*> pending;
        std::vector<element::ptr>          roots;
        for(const auto& w : list)
        {
            if(auto el = w.lock())
            {
                if(pending.insert(el.get()).second) roots.push_back(el);
            }
        }
        // a root inside another root is styled with it; one removed meanwhile is skipped
        std::vector<element::ptr> todo;
        for(const auto& el : roots)
        {
            bool         covered = false;
            element::ptr top     = el;
            for(auto p = el->parent(); p; p = p->parent())
            {
                if(pending.contains(p.get()))
                {
                    covered = true;
                    break;
                }
                top = p;
            }
            if(!covered && top == m_root) todo.push_back(el);
        }
        // stamped first: a structure change queued from here on is newer than their matching
        static const bool stamp_off = getenv("YURBA_HTML_NO_INSERT_STAMP") != nullptr;
        for(const auto& el : todo)
        {
            if(auto t = el->as_html_tag(); t && !stamp_off)
            {
                t->m_inserted_at = ++m_structure_clock;
                m_inserted_since = true;
            }
        }
        style_source_scope src("insert");
        if(!todo.empty()) restyle_new_siblings(todo);
        // after the inserted ones, which already styled the slotted elements inside them
        std::unordered_set<const element*> done;
        for(const auto& w : slotted)
        {
            auto el = w.lock();
            if(!el || !el->initialized() || !done.insert(el.get()).second) continue;
            bool         covered = false;
            element::ptr top     = el;
            for(auto p = el->parent(); p; p = p->parent())
            {
                if(pending.contains(p.get())) covered = true;
                top = p;
            }
            if(covered || top != m_root) continue;
            style_source_scope slot_src("slotted");
            restyle_element(el);
        }
    }

    void document::queue_inline_style(const element::ptr& el)
    {
        if(!el) return;
        // still queued for insertion: it gets its current inline style then
        if(!m_finalized || !el->initialized()) return;
        auto it = m_pending_inline_index.find(el.get());
        if(it != m_pending_inline_index.end() && it->second.lock() == el) return;
        m_pending_inline_index[el.get()] = el;
        m_pending_inline.push_back(el);
        m_layout_dirty = true;
    }

    void document::queue_paint_style(const element::ptr& el, bool layer_only)
    {
        if(!el || !m_finalized || !el->initialized()) return;
        auto it = m_pending_paint_index.find(el.get());
        if(it != m_pending_paint_index.end() && m_pending_paint[it->second].el.lock() == el)
        {
            m_pending_paint[it->second].layer_only &= layer_only;
            return;
        }
        m_pending_paint_index[el.get()] = m_pending_paint.size();
        m_pending_paint.push_back({el, layer_only});
    }

    void document::flush_paint_styles()
    {
        if(m_pending_paint.empty()) return;
        auto list = std::move(m_pending_paint);
        m_pending_paint.clear();
        m_pending_paint_index.clear();
        style_cache_scope cache(this);
        for(const auto& p : list)
        {
            auto el = p.el.lock();
            if(!el) continue;
            // still connected; the element may be another frame's, as when it was applied on the write
            element::ptr top = el;
            while(top->parent()) top = top->parent();
            auto doc = el->get_document();
            if(top == m_root || (doc && top == doc->root())) refresh_style(el, false, p.layer_only, true);
        }
        check_focus();
    }

    void document::flush_inline_styles()
    {
        flush_paint_styles();
        if(m_pending_inline.empty()) return;
        auto list = std::move(m_pending_inline);
        m_pending_inline.clear();
        m_pending_inline_index.clear();
        style_cache_scope cache(this);
        for(const auto& w : list)
        {
            auto el = w.lock();
            if(!el) continue;
            element::ptr top = el;
            while(top->parent()) top = top->parent();
            if(top == m_root) refresh_style(el, true, false, true);
        }
    }

    void document::flush_restyles()
    {
        apply_state_notes(nullptr);
        flush_inserted();
        flush_inline_styles();
        collect_structure_changes();
        apply_structure_restyles(nullptr);
        apply_pending_restyles(nullptr);
        flush_unhidden();
    }

    namespace
    {
        // a definition another inline <svg> borrows (<use href="#icon">) is drawn from its element's styles
        bool has_svg_definitions(const element::ptr& el, bool in_svg)
        {
            for(const auto& c : el->children())
            {
                auto t = c->as_html_tag();
                if(!t) continue;
                bool svg = in_svg || dynamic_cast<el_svg*>(c.get()) != nullptr;
                if(svg && c->get_attr("id")) return true;
                if(has_svg_definitions(c, svg)) return true;
            }
            return false;
        }

        // what styling starts besides the styles: image and poster loads (load events)
        void start_hidden_loads(const element::ptr& el)
        {
            if(auto img = dynamic_cast<el_image*>(el.get())) img->request_image();
            else if(auto media = dynamic_cast<el_media*>(el.get()); media && !media->poster().empty())
            {
                el->get_document()->container()->load_image(media->poster().c_str(), nullptr, true);
            }
            for(const auto& c : el->children()) start_hidden_loads(c);
        }
    }

    bool document::defer_hidden(const element::ptr& el)
    {
        static const bool off = getenv("YURBA_HTML_NO_HIDDEN_DEFER") != nullptr;
        if(off || !m_finalized || !m_rendered || !el || !el->as_html_tag()) return false;
        // the topmost display: none ancestor; none inside an <svg> (its picture is built from its elements' styles)
        html_tag* top = nullptr;
        element::ptr last = el;
        if(dynamic_cast<el_svg*>(el.get())) return false;
        for(auto p = el->parent(); p; p = p->parent())
        {
            last = p;
            if(dynamic_cast<el_svg*>(p.get())) return false;
            auto t = p->as_html_tag();
            if(t && t->m_styles_computed && p->css().get_display() == display_none && p->tag() != _option_ &&
               p->tag() != _optgroup_ && p->tag() != _datalist_)
            {
                top = t;
            }
        }
        if(!top || last != m_root) return false;
        if(!el->initialized())
        {
            if(has_svg_definitions(el, false)) return false;
            el->parse_attributes();
            if(auto tag = dynamic_cast<html_tag*>(el.get())) tag->save_presentational_hints();
            add_field_texts(this, el);
            mark_initialized(el);
            start_hidden_loads(el);
        } else if(dynamic_cast<el_image*>(el.get()))
        {
            start_hidden_loads(el);
        }
        top->m_hidden_stale = true;
        m_hidden_epoch++;
        return true;
    }

    // A restyle made tag display: none. Its descendants keep the styles they had: nothing shows them, and the restyle
    // that shows tag again recomputes them, since tag's display is in what its children read. Chrome keeps no styles
    // in a display: none subtree either. YouTube hides and shows menus, dialogs and whole sections by attribute, and
    // each hide restyled everything inside. A read inside (getComputedStyle) recomputes the chain it reads
    // (ensure_hidden_style), as for the restyles defer_hidden puts off.
    bool document::skip_hidden_children(html_tag* tag, int display_before)
    {
        static const bool off = getenv("YURBA_HTML_NO_HIDDEN_DEFER") != nullptr || getenv("YURBA_HTML_NO_HIDDEN_SKIP") != nullptr;
        if(off || !m_finalized || !m_rendered || !tag || display_before == display_none) return false;
        if(tag->css().get_display() != display_none || tag->children().empty()) return false;
        // as defer_hidden: <option> and the like stay styled for the control drawing them; an <svg> picture is built
        // from its elements' styles
        if(tag->tag() == _option_ || tag->tag() == _optgroup_ || tag->tag() == _datalist_) return false;
        for(const element* e = tag; e; e = e->parent_ptr())
        {
            if(dynamic_cast<const el_svg*>(e)) return false;
        }
        tag->m_children_skipped = true;
        m_hidden_epoch++;
        return true;
    }

    // Shown again with restyles put off inside: flush_unhidden restyles the whole subtree, so the restyle that showed
    // it leaves the children to that (they were computed twice per show of YouTube's related videos)
    bool document::unhidden_pending(const html_tag* tag) const
    {
        static const bool off = getenv("YURBA_HTML_NO_HIDDEN_SKIP") != nullptr;
        return !off && tag && tag->m_hidden_stale && tag->css().get_display() != display_none;
    }

    void document::note_unhidden(const element::ptr& el)
    {
        m_unhidden.push_back(el);
        m_layout_dirty = true;
    }

    void document::flush_unhidden()
    {
        // a restyle can show another one
        for(int round = 0; round < 8 && !m_unhidden.empty(); round++)
        {
            auto list = std::move(m_unhidden);
            m_unhidden.clear();
            for(const auto& w : list)
            {
                auto el  = w.lock();
                auto tag = el ? el->as_html_tag() : nullptr;
                if(!tag || !tag->m_hidden_stale || el->css().get_display() == display_none) continue;
                tag->m_hidden_stale = false;
                bool in_doc = false;
                for(auto e = el; e; e = e->parent())
                {
                    if(e == m_root) in_doc = true;
                }
                if(!in_doc) continue;
                style_source_scope src("unhidden");
                if(render_item::layout_log_on()) log_rebuild("shown: the restyles put off inside", el);
                const bool quiet = m_quiet_restyle;
                m_quiet_restyle  = true;
                restyle(el);
                m_quiet_restyle = quiet;
            }
        }
    }

    void document::ensure_hidden_style(const element::ptr& el)
    {
        if(!m_hidden_epoch || !el) return;
        flush_unhidden();
        // the topmost deferred subtree el is in, and the elements from below its top down to el
        element::ptr top;
        for(auto e = el->parent(); e; e = e->parent())
        {
            auto t = e->as_html_tag();
            if(t && (t->m_hidden_stale || t->m_children_skipped)) top = e;
        }
        if(!top) return;
        std::vector<element::ptr> down;
        for(auto e = el; e && e != top; e = e->parent()) down.push_back(e);
        style_source_scope src("hidden-read");
        style_cache_scope  cache(this);
        const bool quiet = m_quiet_restyle;
        m_quiet_restyle  = true;
        bool below_changed = false;
        for(auto it = down.rbegin(); it != down.rend(); ++it)
        {
            auto tag = (*it)->as_html_tag();
            if(!tag) continue;
            if(!below_changed && tag->m_hidden_fresh == m_hidden_epoch && tag->m_styles_computed) continue;
            below_changed = true;
            std::string custom_before = tag->m_style.custom_properties_text();
            tag->reset_styles_self();
            tag->apply_stylesheet_self(m_master_css);
            tag->apply_presentational_hints_self();
            tag->apply_stylesheet_self(m_styles);
            tag->apply_stylesheet_self(m_user_css);
            if(tag->m_style.custom_properties_text() != custom_before) tag->restore_vars();
            (*it)->compute_styles(false);
            for(const auto& child : (*it)->children())
            {
                if(child->tag() == __tag_before_ || child->tag() == __tag_after_) child->compute_styles();
            }
            tag->m_hidden_fresh = m_hidden_epoch;
        }
        m_quiet_restyle = quiet;
    }

    bool document::ensure_style(const element::ptr& el)
    {
        // removed elements' sheets are dropped here
        if(el && m_finalized && m_check_sheets) check_sheets();
        // inserted subtrees first: el may be in one, with new sheets
        if(el && m_finalized)
        {
            flush_inserted();
            flush_inline_styles();
        }
        // new sheets restyle only what they match, not the whole document (components add styles and then read
        // getComputedStyle())
        if(el && m_finalized && m_rendered && !m_restyle_all && !m_check_sheets &&
           (!m_new_selectors.empty() || !m_new_keyframes.empty() || !m_new_font_families.empty()))
        {
            restyle_new_selectors();
        }
        if(!el || !m_finalized || !m_rendered || m_restyle_all || m_check_sheets || !m_new_selectors.empty() ||
           !m_new_keyframes.empty() || !m_new_font_families.empty())
        {
            static const bool stats = getenv("YURBA_HTML_STYLE_READ_STATS") != nullptr;
            if(stats && el && needs_layout())
            {
                fprintf(stderr, "style read: layout (finalized %d rendered %d all %d tree %d sheets %d selectors %zu keyframes %zu fonts %zu containers %d queries %d units %d)\n",
                        (int) m_finalized, (int) m_rendered, (int) m_restyle_all, (int) m_tree_dirty, (int) m_check_sheets,
                        m_new_selectors.size(), m_new_keyframes.size(), m_new_font_families.size(), (int) m_size_containers,
                        (int) m_container_queries, (int) m_container_units);
            }
            return false;
        }
        if(!needs_layout()) return true;
        // el depends only on its rules and ancestors; other restyles wait
        std::vector<const element*> chain;
        for(auto e = el; e; e = e->parent()) chain.push_back(e.get());
        // a size container among the ancestors means the read needs layout
        auto in_container = [&]() {
            if(!m_container_queries && !m_container_units) return false;
            for(size_t i = 1; i < chain.size(); i++)
            {
                if(chain[i]->css().get_container_type() != container_type_normal) return true;
            }
            return false;
        };
        if(in_container()) return false;
        apply_state_notes(nullptr);
        if(m_pending_structure.empty() && m_structure_restyles.empty() && m_pending_restyles.empty()) return true;
        collect_structure_changes();
        apply_structure_restyles(&chain);
        apply_pending_restyles(&chain);
        return !in_container();
    }

    void document::note_style_cache(bool hit)
    {
        static const bool on = getenv("YURBA_HTML_STYLE_CACHE_STATS") != nullptr;
        if(!on) return;
        static std::atomic<uint64_t> hits{0}, misses{0};
        struct report
        {
            ~report()
            {
                fprintf(stderr, "style cache: %llu hits, %llu misses\n", (unsigned long long) hits.load(),
                        (unsigned long long) misses.load());
            }
        };
        static report at_exit;
        (hit ? hits : misses)++;
    }

    void document::apply_pending_restyles(const std::vector<const element*>* chain)
    {
        if(m_pending_restyles.empty()) return;
        style_source_scope src(chain ? "pending-read" : "pending");
        style_cache_scope cache(this);
        std::vector<pending_restyle> pending;
        if(chain)
        {
            // only restyles on the chain or of a child of it matter
            auto on_chain = [&](const element* e) { return e && std::ranges::contains(*chain, e); };
            std::vector<pending_restyle> rest;
            for(auto& p : m_pending_restyles)
            {
                element::ptr el = p.el.lock();
                if(!el) continue;
                if(on_chain(el.get()) || (p.set.siblings && on_chain(el->parent().get()))) pending.push_back(std::move(p));
                else rest.push_back(std::move(p));
            }
            m_pending_restyles.swap(rest);
            m_pending_restyle_index.clear();
            for(size_t i = 0; i < m_pending_restyles.size(); i++)
            {
                if(auto e = m_pending_restyles[i].el.lock()) m_pending_restyle_index[e.get()] = i;
            }
            if(pending.empty()) return;
        } else
        {
            pending.swap(m_pending_restyles);
            m_pending_restyle_index.clear();
        }
        for(auto& p : pending)
        {
            element::ptr el = p.el.lock();
            if(!el) continue;
            bool in_doc = false;
            for(auto e = el; e; e = e->parent())
            {
                if(e == m_root) in_doc = true;
            }
            if(!in_doc) continue;
            auto t0 = render_item::layout_log_on() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
            const uint64_t computed_before = stats() ? stats()->computes : 0;
            if(p.set.self && !p.set.whole && !p.set.siblings && !p.set.slotted && p.set.keys.empty()) restyle_element(el);
            else restyle_invalidated(el, p.set);
            if(auto* t = stats())
            {
                // what each kind of change cost: element, names, scope of the invalidation
                std::string key = std::string("why ") + _s(el->tag());
                key += p.why.empty() ? std::string(" (other)") : p.why;
                key += p.set.whole ? " [whole " + std::to_string(p.set.whole_depth) + "]" : "";
                if(!p.set.keys.empty()) key += " [keys " + std::to_string(p.set.keys.size()) + "]";
                if(p.set.siblings) key += " [siblings]";
                t->add(key, t->computes - computed_before);
            }
            if(render_item::layout_log_on())
            {
                double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if(ms >= 2)
                {
                    char buf[128];
                    snprintf(buf, sizeof(buf), "restyle %.1f ms whole=%d keys=%zu self=%d", ms, (int) p.set.whole, p.set.keys.size(), (int) p.set.self);
                    log_rebuild(buf, el);
                }
            }
        }
    }

    void document::note_state(const element::ptr& el, string_id cls, bool was)
    {
        if(!m_finalized || !el) return;
        m_state_notes.push_back({el, cls, was});
    }

    namespace
    {
        bool compound_uses(const css_element_selector& c, string_id cls);
        bool selector_uses(const css_selector& sel, string_id cls)
        {
            for(css_compound_ref cur = sel.chain(); cur; cur = cur.left())
            {
                if(compound_uses(cur.right(), cls)) return true;
            }
            return false;
        }
        bool compound_uses(const css_element_selector& c, string_id cls)
        {
            for(const auto& attr : c.m_attrs)
            {
                if(attr.type != select_pseudo_class) continue;
                if(attr.name == cls) return true;
                for(const auto& nested : attr.selector_list())
                {
                    if(nested && selector_uses(*nested, cls)) return true;
                }
            }
            return false;
        }
        // the selector names the state anywhere, :is() and :not() included
        bool uses_state(const css_selector& sel, string_id cls)
        {
            static const string_id states[] = {_hover_, _active_, _focus_, _focus_visible_, _focus_within_};
            for(int i = 0; i < 5; i++)
            {
                if(states[i] != cls) continue;
                const uint32_t known = 1u << (i * 2), used = known << 1;
                if(!(sel.m_state_uses & known)) sel.m_state_uses |= known | (selector_uses(sel, cls) ? used : 0);
                return (sel.m_state_uses & used) != 0;
            }
            return selector_uses(sel, cls);
        }
        // a rule naming the state matches el now and didn't, or the other way round
        bool state_rules_changed(element* el, string_id cls)
        {
            const int matched = select_match | select_match_with_before | select_match_with_after | select_match_first_letter |
                                select_match_first_line;
            for(const auto& used : el->used_styles())
            {
                const css_selector& sel = *used.m_selector;
                if(!uses_state(sel, cls) || !sel.is_media_valid()) continue;
                if(((el->select(sel, true) & matched) != 0) != used.m_used) return true;
            }
            return false;
        }
    } // namespace

    // Matching every rule of every element again took Google's pages 100 ms and more per pointer move. Only the
    // elements the rules naming the state can reach (the invalidation set of ":hover") are looked at, and of those only
    // the ones where such a rule now matches differently are restyled. A state taken away and given back (the
    // ancestors shared by the old and the new element under the pointer) is no change.
    bool document::apply_state_notes(std::vector<element::ptr>* svgs)
    {
        if(m_state_notes.empty()) return false;
        auto notes = std::move(m_state_notes);
        m_state_notes.clear();
        if(!m_finalized || !m_root) return false;
        const size_t structure = m_pending_structure.size();
        std::vector<std::pair<const element*, string_id>> seen;
        std::vector<element::ptr>                         targets;
        struct checked_hash
        {
            size_t operator()(const std::pair<const element*, string_id>& k) const
            {
                return std::hash<const void*>()(k.first) ^ (size_t) k.second * 0x9e3779b97f4a7c15ull;
            }
        };
        std::unordered_set<std::pair<const element*, string_id>, checked_hash> checked;
        std::unordered_set<const element*>                targeted;
        // the subtree walks, done after all notes are read: see below
        struct walk
        {
            element::ptr     el;
            string_id        cls;
            invalidation_set set;
            int              depth;
        };
        std::vector<walk> walks;
        auto check = [&](const element::ptr& e, string_id cls) {
            if(!e->as_html_tag() || !e->initialized() || targeted.contains(e.get())) return;
            if(!checked.insert({e.get(), cls}).second || !state_rules_changed(e.get(), cls)) return;
            targeted.insert(e.get());
            targets.push_back(e);
        };
        for(const auto& note : notes)
        {
            auto el = note.el.lock();
            if(!el || !el->initialized()) continue;
            // the first note has the state before
            if(std::ranges::contains(seen, std::make_pair((const element*) el.get(), note.cls))) continue;
            seen.emplace_back(el.get(), note.cls);
            if(el->has_pseudo_class(note.cls) == note.was) continue;
            const string_id id = _id(":" + _s(note.cls));
            if(m_has_subjects)
            {
                int use = std::max({m_styles.used_in_has(select_attr, id), m_master_css.used_in_has(select_attr, id),
                                    m_user_css.used_in_has(select_attr, id)});
                if(use) m_pending_structure.push_back({el, {}, {}, use == 2});
            }
            int level = std::max({m_master_css.dependency(select_attr, id), m_styles.dependency(select_attr, id),
                                  m_user_css.dependency(select_attr, id)});
            if(level < 1) continue;
            invalidation_set set;
            set.self = true;
            if(level >= 2)
            {
                for(const css* sheet : {&m_master_css, &m_styles, &m_user_css}) sheet->invalidation_of(select_attr, id, set);
            }
            check(el, note.cls);
            if(set.whole || set.slotted || !set.keys.empty())
            {
                walks.push_back({el, note.cls, set, set.whole && set.whole_depth > 0 && set.keys.empty() && !set.slotted ? set.whole_depth : 0});
            }
            if(set.siblings && el->parent())
            {
                std::function<void(const element::ptr&)> all = [&](const element::ptr& e) {
                    check(e, note.cls);
                    for(const auto& child : e->children()) all(child);
                };
                bool after = false;
                for(const auto& sibling : el->parent()->children())
                {
                    if(after) all(sibling);
                    if(sibling == el) after = true;
                }
            }
        }
        // A focus change notes :focus-within on every ancestor up to <html>, and each walked its whole subtree: YouTube's
        // page was walked a dozen times over per focus change (10 ms; Chrome 0.2). One state's notes share the
        // invalidation set (it comes from the state alone), so a noted ancestor's unlimited walk covers the subtree of a
        // noted descendant.
        std::unordered_map<string_id, std::unordered_set<const element*>> whole_walks;
        for(const auto& w : walks)
        {
            if(w.depth == 0) whole_walks[w.cls].insert(w.el.get());
        }
        for(const auto& w : walks)
        {
            if(w.depth == 0)
            {
                const auto& mine    = whole_walks[w.cls];
                bool        covered = false;
                for(const element* p = w.el->parent_ptr(); p && !covered; p = p->parent_ptr()) covered = mine.contains(p);
                if(covered) continue;
            }
            const invalidation_set& set = w.set;
            std::function<void(const element::ptr&, int)> below = [&](const element::ptr& parent, int depth) {
                for(const auto& child : parent->children())
                {
                    auto tag = child->as_html_tag();
                    if(!tag) continue;
                    if(set.whole || (set.slotted && child->is_slotted()) || (!set.keys.empty() && tag->has_selector_key(set.keys)))
                    {
                        check(child, w.cls);
                    }
                    if(depth != 1) below(child, depth - 1);
                }
            };
            below(w.el, w.depth);
        }
        if(render_item::layout_log_on())
        {
            for(const auto& t : targets) log_rebuild("state restyle", t);
        }
        if(targets.size() == 1) restyle_element(targets[0]);
        else if(!targets.empty()) restyle_targets(targets, nullptr);
        if(svgs)
        {
            for(const auto& t : targets)
            {
                for(auto p = t->parent(); p; p = p->parent())
                {
                    if(!std::dynamic_pointer_cast<el_svg>(p)) continue;
                    if(!std::ranges::contains(*svgs, p)) svgs->push_back(p);
                    break;
                }
            }
        }
        return !targets.empty() || m_pending_structure.size() != structure;
    }

    bool document::update_changed_styles(const std::function<void(const position&)>& redraw_box)
    {
        std::vector<element::ptr> svgs;
        if(!apply_state_notes(&svgs)) return false;
        for(const auto& svg : svgs) svg->descendant_styles_changed(redraw_box);
        m_paint_generation++;
        invalidate_content();
        check_focus();
        return true;
    }

    double document::animation_time() const
    {
        using namespace std::chrono;
        if(m_time_frozen) return m_time_offset;
        return duration<double, std::milli>(steady_clock::now() - m_time_origin).count() + m_time_offset;
    }

    void document::add_animated(const std::shared_ptr<html_tag>& el)
    {
        if(el->m_animations && !el->m_animations->m_registered)
        {
            el->m_animations->m_registered = true;
            m_animated.push_back(el);
        }
    }

    void document::add_scroll_animated(const std::shared_ptr<html_tag>& el)
    {
        for(const auto& w : m_scroll_animated)
        {
            if(w.lock() == el) return;
        }
        m_scroll_animated.push_back(el);
    }

    bool document::scrolled()
    {
        bool any = false;
        for(auto it = m_scroll_animated.begin(); it != m_scroll_animated.end();)
        {
            auto el = it->lock();
            if(!el || !el->m_animations || !el->m_animations->has_scroll_timelines())
            {
                it = m_scroll_animated.erase(it);
                continue;
            }
            add_animated(el);
            any = true;
            ++it;
        }
        return any;
    }

    bool document::update_animations(const std::function<void(const position&)>& redraw_box)
    {
        return update_animations([&](const position& box, const std::vector<const element*>&) { redraw_box(box); });
    }

    void document::layer_roots_of(element* el, std::vector<const element*>& out) const
    {
        out.clear();
        for(auto ri = el ? el->get_render_item() : nullptr; ri; ri = ri->parent())
        {
            const auto pos = ri->src_el()->css().get_position();
            if(pos == element_position_fixed || pos == element_position_sticky || ri->is_promoted())
            {
                out.push_back(ri->src_el().get());
            }
        }
    }

    bool document::update_animations(
        const std::function<void(const position& box, const std::vector<const element*>& layers)>& redraw_box)
    {
        double now            = animation_time();
        bool   layers_changed = false;
        // update_animations() can't add elements, so iterating is safe
        bool active = false;
        for(auto it = m_animated.begin(); it != m_animated.end();)
        {
            auto el = it->lock();
            if(el && m_root_render && !el->get_render_item())
            {
                ++it;
                continue;
            }
            std::vector<const element*> roots;
            bool                        roots_known = false;
            auto                        redraw      = [&](const position& box) {
                if(!roots_known) layer_roots_of(el.get(), roots);
                roots_known = true;
                redraw_box(box, roots);
            };
            if(el && el->update_animations(now, redraw, layers_changed))
            {
                active = true;
                ++it;
                continue;
            }
            if(el && el->m_animations) el->m_animations->m_registered = false;
            it = m_animated.erase(it);
        }
        if(layers_changed)
        {
            m_paint_generation++;
            invalidate_positioned();
        }
        return active;
    }

    void document::flush_script_animations()
    {
        const double now     = animation_time();
        bool         layers  = false;
        for(const auto& weak : m_animated)
        {
            auto el = weak.lock();
            if(!el || !el->m_animations || !el->m_animations->script_dirty()) continue;
            // the boxes it repaints, as a CSS animation's frame does; Google's AI mode animates while its answer
            // streams, and each frame repainted the whole view and its layers
            el->update_animations(now, [&](const position& box) { add_paint_box(box); }, layers);
        }
        if(layers)
        {
            m_paint_generation++;
            invalidate_positioned();
            mark_paint_all();
        }
    }

    // bounded in case the container never consumes the events
    void document::add_animation_event(animation_event&& ev)
    {
        const size_t max_events = 4096;
        if(m_animation_events.size() < max_events)
        {
            m_animation_events.push_back(std::move(ev));
        }
    }

    std::vector<animation_event> document::take_animation_events()
    {
        std::vector<animation_event> events;
        events.swap(m_animation_events);
        return events;
    }
} // namespace yurba::html
