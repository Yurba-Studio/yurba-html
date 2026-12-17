// document restyles: one element, container rules, invalidation sets, attribute and pseudo-class changes, var() users,
// refresh_style, new selectors.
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
#include "painted_renders.h"

namespace yurba::html
{
    namespace
    {
        bool tokens_use_vars(const css_token_vector& toks, const std::set<std::string>& names)
        {
            for(const auto& t : toks)
            {
                if(t.type == IDENT && names.contains(t.str())) return true;
                if(!t.value.empty() && tokens_use_vars(t.value, names)) return true;
            }
            return false;
        }
        void changed_names(const std::map<std::string, std::string>& a, const std::map<std::string, std::string>& b,
                           std::set<std::string>& out)
        {
            for(const auto& kv : a)
            {
                auto it = b.find(kv.first);
                if(it == b.end() || it->second != kv.second) out.insert(kv.first);
            }
            for(const auto& kv : b)
            {
                if(!a.contains(kv.first)) out.insert(kv.first);
            }
        }
    } // namespace

    void document::restyle_element(const element::ptr& el)
    {
        restyle_reason_scope reason_scope(this, "restyle_element");
        if(!m_finalized || !el || !m_root) return;
        auto tag = dynamic_cast<html_tag*>(el.get());
        if(!tag || !el->initialized())
        {
            restyle(el);
            return;
        }
        if(defer_hidden(el)) return;
        note_styled("element", el, false);
        // descendants are found by m_display_changed
        std::vector<intptr_t> display_before;
        collect_display(el, display_before, nullptr, 1);
        std::vector<std::shared_ptr<const element>> pseudo_before;
        collect_pseudo(el, pseudo_before, false);
        size_t children_before = el->children().size();
        const bool  computed_before = tag->m_styles_computed;
        std::string custom_before   = tag->m_style.custom_properties_text();
        auto        vars_before     = computed_before ? custom_values(tag) : std::map<std::string, std::string>();
        uint64_t    sig_before      = computed_before ? tag->children_style_signature() : 0;
        const uint64_t layout_before  = computed_before ? tag->css().layout_signature() : 0;
        const uint64_t hand_before  = computed_before ? tag->css().child_signature() : 0;
        bool        computed_subtree = true;
        tag->reset_styles_self();
        tag->apply_stylesheet_self(m_master_css);
        tag->apply_presentational_hints_self();
        tag->apply_stylesheet_self(m_styles);
        tag->apply_stylesheet_self(m_user_css);
        const bool custom_changed = tag->m_style.custom_properties_text() != custom_before;
        if(computed_before)
        {
            const int display_was = (int) tag->css().get_display();
            el->compute_styles(false);
            bool same = tag->children_style_signature() == sig_before;
            const bool skipped = !same && (skip_hidden_children(tag, display_was) || unhidden_pending(tag));
            if(!same && render_item::layout_log_on())
                log_rebuild(tag->css().layout_signature() != layout_before ? "children restyled: layout signature" : "children restyled: inherited", el);
            if(skipped)
            {
                computed_subtree = false;
            } else if(!same)
            {
                // descendants substituted var() with the old values
                if(custom_changed)
                {
                    tag->restore_vars();
                    for(const auto& child : el->children()) child->compute_styles();
                } else if(tag->css().get_display() != display_inline && tag->css().child_signature() == hand_before)
                {
                    // Only the box changed, which a child reads only through inherit (background: inherit): those
                    // children are restyled the same way, so their subtrees are restyled only if what they hand down
                    // changed. YouTube's menus set body { position: fixed }, and every element below <body> was
                    // restyled on each open and close.
                    const elements_list children(el->children().begin(), el->children().end());
                    for(const auto& child : children)
                    {
                        auto ct = child->as_html_tag();
                        const bool pseudo = child->tag() == __tag_before_ || child->tag() == __tag_after_;
                        if(!pseudo && (!ct || !ct->reads_parent_box())) continue;
                        if(!pseudo && ct->initialized() && child->parent() == el) restyle_element(child);
                        else child->compute_styles();
                    }
                    computed_subtree = false; // the children restyled report their own changes
                } else
                {
                    for(const auto& child : el->children()) child->compute_styles();
                }
            } else
            {
                // only descendants that use a changed custom property
                std::set<std::string> vars;
                if(custom_changed) changed_names(vars_before, custom_values(tag), vars);
                if(!vars.empty()) restyle_var_users(el, vars);
                for(const auto& child : el->children())
                {
                    if(child->tag() == __tag_before_ || child->tag() == __tag_after_) child->compute_styles();
                }
                computed_subtree = !vars.empty();
            }
        } else
        {
            if(custom_changed) tag->restore_vars();
            el->compute_styles();
        }
        if(el->children().size() != children_before)
        {
            children_changed(el);
        } else
        {
            layout_changed(el, display_before, &pseudo_before, false, 1, computed_subtree,
                           computed_before && tag->css().child_signature() == hand_before);
        }
    }

    // A container got another size: the elements below it with a value in cq units or where an @container rule now
    // matches differently. Google's AI answer resized its containers while it streamed, and restyling their whole
    // subtrees took most of each frame.
    void document::restyle_container_rules(const element::ptr& container)
    {
        const int matched = select_match | select_match_with_before | select_match_with_after | select_match_first_letter |
                            select_match_first_line;
        std::vector<element::ptr> targets;
        std::function<void(const element::ptr&)> walk = [&](const element::ptr& parent) {
            for(const auto& child : parent->children())
            {
                auto tag = child->as_html_tag();
                if(!tag || !child->initialized()) continue;
                if(child->css().uses_container_units())
                {
                    targets.push_back(child);
                    walk(child);
                    continue;
                }
                for(const auto& used : child->used_styles())
                {
                    const css_selector& sel = *used.m_selector;
                    if(!sel.containers()) continue;
                    bool now = sel.is_media_valid() && tag->container_queries_match(sel) && (child->select(sel, true) & matched) != 0;
                    if(now == used.m_used) continue;
                    targets.push_back(child);
                    break;
                }
                walk(child);
            }
        };
        walk(container);
        if(targets.size() == 1) restyle_element(targets[0]);
        else if(!targets.empty()) restyle_targets(targets, container.get());
    }

    // restyles only what el's changed names can affect, not its whole subtree
    void document::restyle_invalidated(const element::ptr& el, const invalidation_set& set)
    {
        restyle_reason_scope reason_scope(this, "restyle_invalidated");
        style_source_scope src_scope("restyle_invalidated");
        if(set.whole && set.whole_depth <= 0)
        {
            restyle(el);
        } else
        {
            std::vector<element::ptr> targets;
            if(set.self) targets.push_back(el);
            if(set.whole)
            {
                std::function<void(const element::ptr&, int)> levels = [&](const element::ptr& parent, int depth) {
                    for(const auto& child : parent->children())
                    {
                        if(!child->as_html_tag()) continue;
                        targets.push_back(child);
                        if(depth > 1) levels(child, depth - 1);
                    }
                };
                levels(el, set.whole_depth);
            }
            if(set.slotted)
            {
                std::function<void(const element::ptr&)> slotted = [&](const element::ptr& parent) {
                    for(const auto& child : parent->children())
                    {
                        if(!child->as_html_tag()) continue;
                        if(child->is_slotted()) targets.push_back(child);
                        slotted(child);
                    }
                };
                slotted(el);
            }
            if(!set.keys.empty())
            {
                std::function<void(const element::ptr&)> walk = [&](const element::ptr& parent) {
                    for(const auto& child : parent->children())
                    {
                        auto tag = child->as_html_tag();
                        if(!tag) continue;
                        if(tag->has_selector_key(set.keys)) targets.push_back(child);
                        walk(child);
                    }
                };
                walk(el);
            }
            if(render_item::layout_log_on())
            {
                std::string k = "  targets " + std::to_string(targets.size()) + " keys:";
                for(auto key : set.keys)
                {
                    // kind in the high bits
                    k += " " + std::to_string((unsigned long long) (key >> 32)) + ":" + std::string(_s((string_id) (key & 0xffffffff)));
                }
                log_rebuild(k.c_str(), el);
            }
            if((set.whole || set.slotted) && targets.size() > 1)
            {
                std::unordered_set<const element*> seen;
                std::erase_if(targets, [&](const element::ptr& t) { return !seen.insert(t.get()).second; });
            }
            if(targets.size() == 1)
            {
                restyle_element(targets[0]);
            } else if(!targets.empty())
            {
                restyle_targets(targets, el->parent_ptr());
            }
        }
        if(set.siblings && el->parent())
        {
            bool after = false;
            for(const auto& sibling : el->parent()->children())
            {
                if(after && sibling->as_html_tag()) restyle(sibling);
                if(sibling == el) after = true;
            }
        }
    }

    // restyles many elements in one pass: each target is re-matched, and each subtree recomputed once (a target
    // under another one is recomputed with it); stop: where the ancestor search for marked targets ends
    void document::restyle_targets(const std::vector<element::ptr>& all, const element* stop)
    {
        std::vector<element::ptr> shown;
        bool                      deferred = false;
        for(const auto& t : all)
        {
            if(defer_hidden(t)) deferred = true;
            else shown.push_back(t);
        }
        const std::vector<element::ptr>& targets = deferred ? shown : all;
        if(targets.empty()) return;
        std::unordered_set<const element*> marked;
        for(const auto& target : targets) marked.insert(target.get());
        auto inherit_sig = [](const element::ptr& e) -> uint64_t {
            auto t = e->as_html_tag();
            if(!t || !t->m_styles_computed) return 0;
            return t->children_style_signature();
        };
        struct top_target
        {
            uint64_t                    inherit_before = 0;
            element::ptr                el;
            std::map<std::string, std::string> vars_before;
            std::vector<intptr_t>       display_before;
            std::vector<std::shared_ptr<const element>> pseudo_before;
        };
        std::vector<top_target>   tops;
        std::vector<element::ptr> custom_changed;
        // nearest marked ancestor of each target, null for the topmost ones
        std::unordered_map<const element*, const element*> nearest;
        nearest.reserve(targets.size());
        for(const auto& target : targets)
        {
            const element* found = nullptr;
            for(auto p = target->parent(); p && p.get() != stop; p = p->parent())
            {
                if(marked.contains(p.get()))
                {
                    found = p.get();
                    break;
                }
            }
            nearest[target.get()] = found;
        }
        std::unordered_map<const element*, std::vector<element::ptr>> inner;
        for(const auto& target : targets)
        {
            if(const element* n = nearest[target.get()]) inner[n].push_back(target);
        }
        for(const auto& target : targets)
        {
            bool nested = nearest[target.get()] != nullptr;
            if(!nested)
            {
                top_target top{inherit_sig(target), target, {}, {}, {}};
                if(top.inherit_before) top.vars_before = custom_values(target->as_html_tag());
                collect_display(target, top.display_before);
                collect_pseudo(target, top.pseudo_before, true);
                tops.push_back(std::move(top));
            }
            auto tag = target->as_html_tag();
            if(!tag->initialized())
            {
                custom_changed.push_back(target);
                continue;
            }
            std::string custom_before = tag->m_style.custom_properties_text();
            tag->reset_styles_self();
            tag->apply_stylesheet_self(m_master_css);
            tag->apply_presentational_hints_self();
            tag->apply_stylesheet_self(m_styles);
            tag->apply_stylesheet_self(m_user_css);
            if(tag->m_style.custom_properties_text() != custom_before) tag->restore_vars();
        }
        for(auto& top : tops)
        {
            auto tag = top.el->as_html_tag();
            if(tag && top.inherit_before != 0)
            {
                top.el->compute_styles(false);
                if(inherit_sig(top.el) == top.inherit_before)
                {
                    // custom properties: only their users below
                    std::set<std::string> vars;
                    changed_names(top.vars_before, custom_values(tag), vars);
                    if(!vars.empty()) restyle_var_users(top.el, vars);
                    for(const auto& child : top.el->children())
                    {
                        if(child->tag() == __tag_before_ || child->tag() == __tag_after_) child->compute_styles();
                    }
                    auto in = inner.find(top.el.get());
                    if(in != inner.end())
                    {
                        for(const auto& target : in->second) target->compute_styles();
                    }
                } else
                {
                    // recomputed inside the recursive call, so transitions see no change
                    for(const auto& child : top.el->children()) child->compute_styles();
                }
            } else
            {
                top.el->compute_styles();
            }
            layout_changed(top.el, top.display_before, &top.pseudo_before, true);
        }
        for(const auto& target : custom_changed)
        {
            restyle(target);
        }
    }

    int document::pseudo_class_changed(const element::ptr& el, string_id cls)
    {
        if(!el || !m_finalized || !el->initialized() || !m_root) return 0;
        return names_changed(el, {{select_attr, _id(":" + _s(cls))}}, ":" + _s(cls));
    }

    int document::names_changed(const element::ptr& el, const std::vector<std::pair<attr_select_type, string_id>>& changed,
                                const std::string& name)
    {
        // :has() subjects are checked at the next render
        if(m_has_subjects)
        {
            int use = 0;
            for(const auto& [type, id] : changed)
            {
                use = std::max({use, m_styles.used_in_has(type, id), m_master_css.used_in_has(type, id), m_user_css.used_in_has(type, id)});
            }
            if(use) m_pending_structure.push_back({el, {}, {}, use == 2, ++m_structure_clock});
        }
        // 1 restyles the element, 2 other elements too
        int level = 0;
        for(const auto& [type, id] : changed)
        {
            level = std::max({level, m_master_css.dependency(type, id), m_styles.dependency(type, id),
                              m_user_css.dependency(type, id)});
        }
        if(level >= 1)
        {
            invalidation_set set;
            if(level == 1) set.self = true;
            else
            {
                for(const auto& [type, id] : changed)
                {
                    for(const css* sheet : {&m_master_css, &m_styles, &m_user_css})
                    {
                        sheet->invalidation_of(type, id, set);
                    }
                }
            }
            if(render_item::layout_log_on())
            {
                std::string why = "attr " + name + " whole=" + std::to_string(set.whole) + " keys=" + std::to_string(set.keys.size()) +
                                  " siblings=" + std::to_string(set.siblings) + " [";
                for(const auto& [type, id] : changed) why += std::string(_s(id)) + " ";
                why += "]";
                log_rebuild(why.c_str(), el);
            }
            // deferred to the next render; indexed because the pending list can be long
            pending_restyle* same = nullptr;
            auto             idx  = m_pending_restyle_index.find(el.get());
            if(idx != m_pending_restyle_index.end() && idx->second < m_pending_restyles.size() &&
               m_pending_restyles[idx->second].el.lock() == el)
            {
                same = &m_pending_restyles[idx->second];
            }
            if(!same)
            {
                m_pending_restyle_index[el.get()] = m_pending_restyles.size();
                m_pending_restyles.push_back({el, {}});
                same = &m_pending_restyles.back();
            }
            if(set.whole)
            {
                int a = same->set.whole ? same->set.whole_depth : -1, b = set.whole_depth == -1 ? 0 : set.whole_depth;
                same->set.whole_depth = a == -1 ? b : (a == 0 || b == 0) ? 0 : std::max(a, b);
            }
            same->set.whole    = same->set.whole || set.whole;
            same->set.siblings = same->set.siblings || set.siblings;
            same->set.slotted  = same->set.slotted || set.slotted;
            same->set.self     = same->set.self || set.self;
            same->set.keys.insert(set.keys.begin(), set.keys.end());
            if(stats() && same->why.size() < 160)
            {
                for(const auto& [type, id] : changed)
                {
                    same->why += type == select_class ? " ." : type == select_id ? " #" : " @";
                    same->why += _s(id);
                }
            }
            m_layout_dirty = true;
            // Its ::backdrop is a box of its own just before it, styled by the rules of the element: a class added
            // to an open dialog changed the dialog and left the backdrop as it was.
            if(in_top_layer(el.get()))
            {
                element::ptr backdrop;
                if(auto par = el->parent())
                {
                    for(const auto& child : par->children())
                    {
                        if(child == el) break;
                        backdrop = child;
                    }
                }
                if(backdrop && backdrop->tag() == __tag_backdrop_)
                {
                    auto at = m_pending_restyle_index.find(backdrop.get());
                    if(at == m_pending_restyle_index.end() || at->second >= m_pending_restyles.size() ||
                       m_pending_restyles[at->second].el.lock() != backdrop)
                    {
                        m_pending_restyle_index[backdrop.get()] = m_pending_restyles.size();
                        m_pending_restyles.push_back({backdrop, {}});
                        at = m_pending_restyle_index.find(backdrop.get());
                    }
                    m_pending_restyles[at->second].set.self = true;
                }
            }
        }
        return level;
    }

    int document::attribute_changed(const element::ptr& el, const std::string& name, const std::string& old_value,
                                    const std::string& new_value)
    {
        if(!el) return 0;
        validity_inputs_changed(el, name);
        // not styled yet: before the first render, or queued by queue_inserted, which styles it as it is then
        if(!m_finalized || !el->initialized())
        {
            if(auto ctl = dynamic_cast<el_control*>(el.get())) ctl->attribute_changed(name);
            else if(auto meter = el->tag() == _progress_ || el->tag() == _meter_ ? dynamic_cast<el_meter*>(el.get()) : nullptr)
            {
                meter->attribute_changed(name);
            }
            return 0;
        }
        if(!m_root) return 0;
        // one vector per thread, reused: a call per attribute write allocated one (a nested call, which the work below
        // doesn't make today, gets its own)
        static thread_local std::vector<std::pair<attr_select_type, string_id>> t_changed;
        static thread_local int                                                 t_depth = 0;
        std::vector<std::pair<attr_select_type, string_id>>                     own_changed;
        auto& changed = t_depth == 0 ? t_changed : own_changed;
        changed.clear();
        t_depth++;
        struct depth_guard
        {
            ~depth_guard() { t_depth--; }
        } guard;
        bool quirks = mode() == quirks_mode;
        if(name == "class")
        {
            // the classes as views of the two values (two vectors of strings were made per class write); more than
            // 32 classes in either value take the old split
            auto split_views = [](std::string_view v, std::string_view* out, size_t cap) -> size_t {
                size_t n = 0, i = 0;
                auto   space = [](char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f'; };
                while(i < v.size())
                {
                    while(i < v.size() && space(v[i])) i++;
                    const size_t start = i;
                    while(i < v.size() && !space(v[i])) i++;
                    if(i == start) break;
                    if(n == cap) return cap + 1;
                    out[n++] = v.substr(start, i - start);
                }
                return n;
            };
            std::string_view old_views[32], new_views[32];
            const size_t     old_n = split_views(old_value, old_views, 32), new_n = split_views(new_value, new_views, 32);
            if(old_n <= 32 && new_n <= 32)
            {
                auto add_missing = [&](const std::string_view* list, size_t n, const std::string_view* other, size_t other_n) {
                    for(size_t i = 0; i < n; i++)
                    {
                        if(std::find(other, other + other_n, list[i]) != other + other_n) continue;
                        std::string cls(list[i]);
                        changed.emplace_back(select_class, _id(quirks ? lowcase(cls) : cls));
                    }
                };
                add_missing(old_views, old_n, new_views, new_n);
                add_missing(new_views, new_n, old_views, old_n);
            } else
            {
                auto old_classes = split_string(old_value, whitespace, "", "");
                auto new_classes = split_string(new_value, whitespace, "", "");
                for(const auto& list : {&old_classes, &new_classes})
                {
                    const auto& other = list == &old_classes ? new_classes : old_classes;
                    for(const auto& cls : *list)
                    {
                        if(std::ranges::contains(other, cls)) continue;
                        changed.emplace_back(select_class, _id(quirks ? lowcase(cls) : cls));
                    }
                }
            }
        } else if(name == "id")
        {
            if(!old_value.empty()) changed.emplace_back(select_id, _id(quirks ? lowcase(old_value) : old_value));
            if(!new_value.empty()) changed.emplace_back(select_id, _id(quirks ? lowcase(new_value) : new_value));
        } else
        {
            changed.emplace_back(select_attr, _id(name));
        }
        int level = names_changed(el, changed, name);
        // a presentational attribute: the element's hints are made again and it is restyled
        if(auto tag = el->as_html_tag(); tag && tag->presentational_attribute(name))
        {
            tag->remake_presentational_hints();
            pending_restyle* same = nullptr;
            auto             idx  = m_pending_restyle_index.find(el.get());
            if(idx != m_pending_restyle_index.end() && idx->second < m_pending_restyles.size() &&
               m_pending_restyles[idx->second].el.lock() == el)
            {
                same = &m_pending_restyles[idx->second];
            }
            if(!same)
            {
                m_pending_restyle_index[el.get()] = m_pending_restyles.size();
                m_pending_restyles.push_back({el, {}});
                same = &m_pending_restyles.back();
            }
            same->set.self = true;
            m_layout_dirty = true;
            level          = std::max(level, 1);
        }
        // :dir() of everything inside follows the attribute
        if(name == "dir")
        {
            static const string_id dir_class = _id(":dir");
            if(std::max({m_master_css.dependency(select_attr, dir_class), m_styles.dependency(select_attr, dir_class),
                         m_user_css.dependency(select_attr, dir_class)}) > 0)
            {
                auto idx = m_pending_restyle_index.find(el.get());
                if(idx == m_pending_restyle_index.end() || idx->second >= m_pending_restyles.size() ||
                   m_pending_restyles[idx->second].el.lock() != el)
                {
                    m_pending_restyle_index[el.get()] = m_pending_restyles.size();
                    m_pending_restyles.push_back({el, {}});
                    idx = m_pending_restyle_index.find(el.get());
                }
                auto& set       = m_pending_restyles[idx->second].set;
                set.self        = true;
                set.whole       = true;
                set.whole_depth = 0;
                m_layout_dirty  = true;
                level           = std::max(level, 2);
            }
        }
        // a canvas is as large as its width and height say wherever no style sizes it
        if((name == "width" || name == "height") && dynamic_cast<el_canvas*>(el.get()))
        {
            mark_layout_dirty(el);
            level = std::max(level, 1);
        }
        // an <embed> or <object> that became a frame (a PDF) or stopped being one has another box. The casts here run
        // for each attribute any script sets, so only the tags the engine makes these classes for are cast
        // (create_element()): a cast is tens of ns with MSVC's RTTI.
        const string_id tag = el->tag();
        if(auto plugin = tag == _embed_ || tag == _object_ ? dynamic_cast<el_embed*>(el.get()) : nullptr;
           plugin && plugin->attribute_changed(name))
        {
            tree_changed();
            level = std::max(level, 1);
        }
        // controls display some attributes even when no style depends on them
        if(auto ctl = tag == _input_ || tag == _textarea_ || tag == _select_ ? dynamic_cast<el_control*>(el.get()) : nullptr)
        {
            if(ctl->attribute_changed(name)) level = std::max(level, 1);
        } else if(auto meter = tag == _progress_ || tag == _meter_ ? dynamic_cast<el_meter*>(el.get()) : nullptr)
        {
            if(meter->attribute_changed(name)) level = std::max(level, 1);
        } else if(el->tag() == _option_ && (name == "selected" || name == "label" || name == "value"))
        {
            for(auto p = el->parent(); p; p = p->parent())
            {
                if(auto sel = dynamic_cast<el_control*>(p.get()))
                {
                    if(sel->initialized())
                    {
                        sel->rebuild_text();
                        level = std::max(level, 1);
                    }
                    break;
                }
            }
        }
        return level;
    }


    std::map<std::string, std::string> document::custom_values(const html_tag* t)
    {
        std::map<std::string, std::string> out;
        t->m_style.for_each_custom([&](string_id name, const css_token_vector& v) { out[_s(name)] = get_repr(v); });
        return out;
    }

    // restyles only descendants whose declarations use the changed custom properties
    bool document::declarations_use_vars(const html_tag* t, const std::set<std::string>& names)
    {
        for(const auto& d : t->m_var_decls)
        {
            if(d.second.is<css_token_vector>() && tokens_use_vars(d.second.get<css_token_vector>(), names)) return true;
        }
        return false;
    }

    namespace
    {
        void note_subtree(const element::ptr& el, std::vector<std::pair<element::ptr, int>>* out)
        {
            out->emplace_back(el, (int) el->css().get_display());
            for(const auto& c : el->children()) note_subtree(c, out);
        }
    } // namespace

    void document::restyle_var_users(const std::shared_ptr<element>& parent, const std::set<std::string>& names,
                                     var_users* restyled)
    {
        for(const auto& child : parent->children())
        {
            auto t = child->as_html_tag();
            if(!t || !t->m_styles_computed) continue;
            // keyframes can use var() too and aren't in m_var_decls
            if(t->m_animations != nullptr || declarations_use_vars(t, names)) restyle_var_user(child, names, restyled);
            else restyle_var_users(child, names, restyled);
        }
    }

    void document::restyle_var_user(const std::shared_ptr<element>& el, const std::set<std::string>& names,
                                    var_users* restyled)
    {
        auto t = el->as_html_tag();
        if(!t) return;
        uint64_t sig_before    = t->children_style_signature();
        auto     custom_before = custom_values(t);
        if(restyled) restyled->emplace_back(el, (int) el->css().get_display());
        t->m_style.restore_vars(t->m_var_decls.get());
        el->compute_styles(false);
        if(t->children_style_signature() != sig_before)
        {
            t->restore_vars();
            for(const auto& c : el->children())
            {
                if(restyled) note_subtree(c, restyled);
                c->compute_styles();
            }
            return;
        }
        std::set<std::string> next = names;
        changed_names(custom_before, custom_values(t), next);
        restyle_var_users(el, next, restyled);
    }

    // var() reads the ancestors' current values, so only the elements whose declarations use the changed properties
    // restyle, and only they are laid out again; the damage check repaints what they changed. Google's AI-mode input
    // bar animates two angles of a conic-gradient glow, and every frame re-matched and laid out the whole bar.
    bool document::restyle_animated_vars(const element::ptr& el, const std::set<std::string>& names)
    {
        if(!m_finalized || !el || !el->initialized()) return true;
        auto tag = el->as_html_tag();
        if(!tag || !tag->m_styles_computed) return false;
        restyle_reason_scope reason_scope(this, "animated vars");
        style_source_scope   src_scope("animated vars");
        style_cache_scope    cache(this);
        var_users restyled;
        // its keyframes set the properties; its own declarations may read them
        if(declarations_use_vars(tag, names)) restyle_var_user(el, names, &restyled);
        else restyle_var_users(el, names, &restyled);
        for(const auto& [user, display] : restyled)
        {
            // a new box or none: the full way
            if((int) user->css().get_display() != display) return false;
        }
        for(const auto& [user, display] : restyled)
        {
            user->invalidate_paint();
            mark_layout_dirty(user);
        }
        if(!restyled.empty())
        {
            paint_changed();
            invalidate_content();
        }
        return true;
    }

    void document::refresh_style(const element::ptr& el, bool layout, bool layer_only, bool inline_only)
    {
        g_last_restyle = !layout ? (layer_only ? "layer" : (inline_only ? "paint inline" : "paint")) : (inline_only ? "layout inline" : "layout");
        restyle_reason_scope reason_scope(this, "refresh_style");
        style_source_scope src_scope("refresh_style");
        style_cache_scope cache(this);
        // a still-queued inserted element picks up its current inline style when the queue is flushed
        if(!m_finalized || !el || !el->initialized()) return;
        if(defer_hidden(el)) return;
        std::vector<intptr_t> display_before;
        std::vector<std::shared_ptr<const element>> pseudo_before;
        const size_t max_boxes = 512;
        auto add_boxes = [&]() {
            for_painted_renders(el.get(), [&](const std::shared_ptr<render_item>& ri) {
                ri->get_rendering_boxes([&](const position& box) {
                    if(m_paint_boxes.size() < max_boxes) m_paint_boxes.push_back(box);
                    else mark_paint_all();
                });
                return true;
            });
        };
        auto is_layer = [&]() { return el->css().get_opacity() < 1.0f || !el->css().get_transform().empty(); };
        bool was_layer = is_layer();
        if(layout)
        {
            collect_display(el, display_before);
            collect_pseudo(el, pseudo_before, true);
        } else
        {
            add_boxes();
        }
        // matched rules are unchanged; the subtree restyles only if inherited values did
        auto tag = el->as_html_tag();
        if(inline_only && tag && tag->m_styles_computed)
        {
            uint64_t sig_before    = tag->children_style_signature();
            const uint64_t child_before = stats() ? tag->css().child_signature() : 0;
            auto     custom_before = custom_values(tag);
            const int display_was  = (int) tag->css().get_display();
            el->refresh_styles(false);
            el->compute_styles(false);
            bool                  same = tag->children_style_signature() == sig_before;
            const bool            skip = !same && (skip_hidden_children(tag, display_was) || unhidden_pending(tag));
            if(stats())
            {
                std::string key = same ? "inline-same" : "inline-diff ";
                if(!same)
                {
                    key += _s(tag->tag());
                    if(const char* c = tag->get_attr("class")) key += "." + std::string(c).substr(0, 40);
                    if(const char* st = tag->get_attr("style")) key += " {" + std::string(st).substr(0, 80) + "}";
                    key += tag->children_style_signature() == tag->css().inherit_signature() ? " [full" : " [child";
                    key += tag->css().child_signature() != child_before ? " changed]" : " same]";
                }
                note_styled(key.c_str(), el, !same);
            }
            std::set<std::string> vars;
            changed_names(custom_before, custom_values(tag), vars);
            // Only inherited values changed, so the matched rules are the same: recompute from the declared values with
            // var() restored instead of re-matching every descendant. Container style() queries can test an ancestor's
            // custom properties, so such documents re-match.
            static const bool rematch_env = getenv("YURBA_HTML_INHERIT_REMATCH") != nullptr;
            const bool        rematch     = rematch_env || m_container_queries;
            for(const auto& child : el->children())
            {
                if(skip) break;
                bool pseudo = child->tag() == __tag_before_ || child->tag() == __tag_after_;
                if(!same && !pseudo && rematch) child->refresh_styles();
                if(!same || pseudo)
                {
                    if(!vars.empty() || (!same && !rematch))
                    {
                        if(auto ct = child->as_html_tag())
                        {
                            if(!ct->m_var_decls.empty()) ct->m_style.restore_vars(ct->m_var_decls.get());
                            ct->restore_vars();
                        }
                    }
                    child->compute_styles();
                }
            }
            if(same && !vars.empty()) restyle_var_users(el, vars);
        } else
        {
            el->refresh_styles();
            el->compute_styles();
        }
        if(layout)
        {
            layout_changed(el, display_before, &pseudo_before, true);
        } else if(layer_only)
        {
            // stacking contexts change only when it becomes or stops being a layer
            el->invalidate_paint(true);
            el->set_layer_dynamic();
            el->run_on_renderers([](const std::shared_ptr<render_item>& ri) {
                ri->invalidate_ink();
                return true;
            });
            if(is_layer() != was_layer)
            {
                m_paint_generation++;
                invalidate_positioned();
            }
            add_boxes();
        } else
        {
            el->invalidate_paint();
            paint_changed();
            add_boxes();
        }
        // the root's (or body's) background paints the whole canvas
        if(paints_canvas(el)) mark_paint_all();
    }

    void document::restyle_new_selectors()
    {
        restyle_reason_scope reason_scope(this, "restyle_new_selectors");
        style_source_scope src_scope("restyle_new_selectors");
        style_cache_scope cache(this);
        // YURBA_HTML_LAYOUTLOG: the ones of 1 ms or more
        using clock = std::chrono::steady_clock;
        const bool        log     = render_item::layout_log_on();
        clock::time_point t_start = log ? clock::now() : clock::time_point(), t_walked;
        size_t            walked = 0, rules = m_new_selectors.size();
        int               scope_seen = 0;
        struct report
        {
            const bool&              log;
            const clock::time_point& start;
            const clock::time_point& walked_at;
            const size_t&            walked, &rules;
            const int&               scope;
            std::string              families;
            size_t                   matched = 0;
            ~report()
            {
                if(!log) return;
                const double ms = std::chrono::duration<double, std::milli>(clock::now() - start).count();
                if(ms < 1) return;
                const double walk = walked_at == clock::time_point() ? 0 : std::chrono::duration<double, std::milli>(walked_at - start).count();
                char buf[192];
                snprintf(buf, sizeof(buf), "new selectors %.1f ms: %zu rules (%s), walked %zu elements in %.1f, restyled %zu, families %.60s", ms, rules,
                         scope > 0 ? "one tree" : "document", walked, walk, matched, families.c_str());
                log_rebuild(buf, nullptr);
            }
        } rep{log, t_start, t_walked, walked, rules, scope_seen};
        css_selector::vector     selectors;
        std::vector<std::string> keyframes, families;
        selectors.swap(m_new_selectors);
        keyframes.swap(m_new_keyframes);
        families.swap(m_new_font_families);
        if(log)
        {
            for(const auto& f : families) rep.families += (rep.families.empty() ? "" : ",") + f;
        }
        std::vector<int> regrouped;
        regrouped.swap(m_regrouped);
        std::erase(selectors, regroup_marker());
        // fonts are keyed by description, so a new @font-face wouldn't be noticed
        retire_fonts(families);
        if(!m_finalized || !m_root) return;
        // YURBA_HTML_TEST_STALE_STYLES=1: the first rules added after the first styling restyle nothing, for check_styles'
        // test (regress/stale-styles.html)
        static bool test_stale = getenv("YURBA_HTML_TEST_STALE_STYLES") != nullptr;
        if(test_stale && !selectors.empty())
        {
            test_stale = false;
            return;
        }
        // family names compare lowercase, with or without quotes
        auto uses_new_rules = [&](const element::ptr& el) {
            for(const auto& anim : el->css().get_animations())
            {
                if(std::ranges::contains(keyframes, anim.name)) return true;
            }
            if(!families.empty())
            {
                std::string list = lowcase(el->css().get_font_family());
                for(const auto& family : families)
                {
                    if(!family.empty() && list.contains(family)) return true;
                }
            }
            return false;
        };
        // keyed by the last compound's id, else first class, else tag
        struct candidate
        {
            const css_selector*    sel;
            std::vector<string_id> ancestors;
        };
        struct bucket
        {
            std::unordered_map<string_id, std::vector<candidate>> by_name;
            std::vector<candidate>                                 any;
        };
        // A shadow tree's rules match only in that tree and on its host (:host): an element tries only the buckets of
        // its own scope and its shadow root's.
        bucket                          general; // unscoped
        std::unordered_map<int, bucket> scoped;
        // ::slotted() rules match only slotted light children (keyed by the rule's scope, since they match only
        // through a slot of that tree), ::part() rules only elements with a part attribute
        std::unordered_map<int, std::vector<candidate>> slotted;
        std::vector<candidate>                          parts;
        // :host and :host-context() match only the host, not elements in the tree
        std::unordered_map<int, std::vector<candidate>> hosts;
        const bool                      shadow_trees = has_shadow_trees();
        for(const auto& sel : selectors)
        {
            candidate c{sel.get(), {}};
            string_id key = empty_id;
            // the first one decides, as in html_tag::select_scoped (m_cross_scope is set only after indexing)
            string_id cross = empty_id;
            const css_element_selector right = sel->right();
            for(const auto& attr : right.m_attrs)
            {
                if(attr.type == select_pseudo_element && (attr.name == _slotted_ || attr.name == _part_))
                {
                    cross = attr.name;
                    break;
                }
            }
            if(cross != empty_id)
            {
                (cross == _slotted_ ? slotted[sel->m_scope] : parts).push_back(std::move(c));
                continue;
            }
            if(shadow_trees && sel->m_scope > 0 &&
               std::any_of(right.m_attrs.begin(), right.m_attrs.end(), [](const css_attribute_selector& a) {
                   return a.type == select_pseudo_class && (a.name == _host_ || a.name == _host_context_);
               }))
            {
                hosts[sel->m_scope].push_back(std::move(c));
                continue;
            }
            // ::slotted() and ::part() compounds belong to other elements
            if(!sel->m_cross_scope)
            {
                for(css_compound_ref cur = sel->chain();
                    cur.has_left() && (cur.combinator() == combinator_descendant || cur.combinator() == combinator_child);
                    cur = cur.left())
                {
                    const css_element_selector compound = cur.left().right();
                    if(compound.m_tag != star_id) c.ancestors.push_back(compound.m_tag);
                    for(const auto& attr : compound.m_attrs)
                    {
                        if(attr.type == select_id || attr.type == select_class) c.ancestors.push_back(attr.name);
                    }
                }
                for(const auto& attr : right.m_attrs)
                {
                    if(attr.type == select_id) key = attr.name;
                }
                if(key == empty_id)
                {
                    for(const auto& attr : right.m_attrs)
                    {
                        if(attr.type == select_class)
                        {
                            key = attr.name;
                            break;
                        }
                    }
                }
                if(key == empty_id && right.m_tag != star_id) key = right.m_tag;
            }
            bucket& b = shadow_trees && sel->m_scope >= 0 && !sel->m_cross_scope ? scoped[sel->m_scope] : general;
            (key == empty_id ? b.any : b.by_name[key]).push_back(std::move(c));
        }
        css_ancestor_filter filter;
        auto try_list = [&](const std::vector<candidate>& list, const element::ptr& el) {
            for(const auto& c : list)
            {
                if(!c.ancestors.empty() && !filter.may_have_all(c.ancestors)) continue;
                // pseudo-classes aside, as apply_stylesheet_self keeps rules: a state rule (:hover, :focus-within, :has())
                // the element doesn't match now must still be among its rules, since a state change looks only at those
                // (adobe.com: check_styles found 62 of 64 elements without such a rule)
                if(el->select(*c.sel, false) != select_no_match) return true;
            }
            return false;
        };
        auto try_bucket = [&](const bucket& b, const html_tag* tag, const element::ptr& el) {
            if(try_list(b.any, el)) return true;
            if(b.by_name.empty()) return false;
            auto try_name = [&](string_id name) {
                auto it = b.by_name.find(name);
                return it != b.by_name.end() && try_list(it->second, el);
            };
            if(try_name(tag->tag()) || (tag->id() != empty_id && try_name(tag->id()))) return true;
            for(string_id cls : tag->classes())
            {
                if(try_name(cls)) return true;
            }
            return false;
        };
        auto names = [&](const html_tag* tag, bool add) {
            auto apply = [&](string_id id) {
                if(add) filter.add(id);
                else filter.remove(id);
            };
            apply(tag->tag());
            if(tag->id() != empty_id) apply(tag->id());
            for(string_id cls : tag->classes()) apply(cls);
        };
        std::vector<element::ptr>                matched;
        std::function<void(const element::ptr&)> walk = [&](const element::ptr& el) {
            if(el->is_text() || el->is_comment()) return;
            walked++;
            if(uses_new_rules(el))
            {
                matched.push_back(el);
                for(const auto& child : el->children()) walk(child);
                return;
            }
            const html_tag* tag = el->as_html_tag();
            bool            hit = false;
            if(tag)
            {
                auto try_slotted = [&] {
                    element::ptr slot = el->parent();
                    if(!slot || slot->tag() != _slot_) return false;
                    bool found = false;
                    for_rule_scopes(scope_class(slot->tree_scope()), [&](int s) {
                        auto it = slotted.find(s);
                        found   = found || (it != slotted.end() && try_list(it->second, el));
                    });
                    return found;
                };
                hit = try_bucket(general, tag, el) || (!slotted.empty() && el->is_slotted() && try_slotted()) ||
                      (!parts.empty() && el->get_attr("part") && try_list(parts, el));
                if(!hit && !scoped.empty())
                {
                    auto try_scopes = [&](int cls) {
                        for_rule_scopes(cls, [&](int s) {
                            auto it = hit ? scoped.end() : scoped.find(s);
                            hit     = hit || (it != scoped.end() && try_bucket(it->second, tag, el));
                        });
                    };
                    const int own = scope_class(el->tree_scope());
                    try_scopes(own);
                    const int shadow = el->shadow_scope() != 0 ? scope_class(el->shadow_scope()) : 0;
                    if(!hit && shadow != 0 && shadow != own) try_scopes(shadow);
                }
                if(!hit && !hosts.empty() && el->shadow_scope() != 0)
                {
                    for_rule_scopes(scope_class(el->shadow_scope()), [&](int s) {
                        auto it = hit ? hosts.end() : hosts.find(s);
                        hit     = hit || (it != hosts.end() && try_list(it->second, el));
                    });
                }
            } else
            {
                for(const auto& sel : selectors)
                {
                    if(el->select(*sel, true) != select_no_match)
                    {
                        hit = true;
                        break;
                    }
                }
            }
            if(hit) matched.push_back(el);
            if(tag) names(tag, true);
            for(const auto& child : el->children())
            {
                walk(child);
            }
            if(tag) names(tag, false);
        };
        // all rules from one shadow tree: they match only in its host's subtree (the tree, :host, ::slotted()
        // children, ::part() of nested trees), so the rest of the document isn't walked
        int only_scope = 0;
        for(const auto& sel : selectors)
        {
            if(sel->m_scope <= 0 || (only_scope != 0 && only_scope != sel->m_scope))
            {
                only_scope = -1;
                break;
            }
            only_scope = sel->m_scope;
        }
        const bool   rules_changed = !selectors.empty() || !keyframes.empty() || !families.empty();
        element::ptr host = only_scope > 0 && keyframes.empty() && families.empty() ? shadow_host(only_scope) : nullptr;
        scope_seen = only_scope;
        if(host)
        {
            element::ptr top = host;
            while(top->parent()) top = top->parent();
            if(top != m_root) host = nullptr; // not in the document: walk everything
        }
        if(!rules_changed)
        {
            // only trees that changed scope groups
        } else if(host)
        {
            // ancestors' names, for rules like :host-context(.dark) span
            for(auto p = host->parent(); p; p = p->parent())
            {
                if(const html_tag* tag = p->as_html_tag()) names(tag, true);
            }
            walk(host);
        } else
        {
            walk(m_root);
        }
        // a tree that changed groups has different rules: restyle its host, the tree, its light children (::slotted())
        // and nested trees (::part())
        if(!regrouped.empty())
        {
            std::unordered_set<const element*> seen;
            for(const auto& el : matched) seen.insert(el.get());
            std::function<void(const element::ptr&)> take = [&](const element::ptr& el) {
                if(el->is_text() || el->is_comment()) return;
                if(seen.insert(el.get()).second) matched.push_back(el);
                for(const auto& child : el->children()) take(child);
            };
            for(int scope : regrouped)
            {
                element::ptr tree_host = shadow_host(scope);
                element::ptr top       = tree_host;
                while(top && top->parent()) top = top->parent();
                if(tree_host && top == m_root) take(tree_host);
            }
        }
        if(log) t_walked = clock::now();
        rep.matched = matched.size();
        if(matched.empty()) return;
        // Only deferred web fonts arrived before the first layout: matched rules are unchanged, so each user just
        // recomputes, parents first, with its text.
        static const bool font_rematch = getenv("YURBA_HTML_FONT_REMATCH") != nullptr;
        if(selectors.empty() && keyframes.empty() && regrouped.empty() && !m_rendered && !font_rematch)
        {
            style_cache_scope fonts_cache(this);
            for(const auto& el : matched)
            {
                auto tag = el->as_html_tag();
                if(!tag || !tag->initialized() || !tag->m_styles_computed) continue;
                if(!tag->m_var_decls.empty()) tag->m_style.restore_vars(tag->m_var_decls.get());
                tag->compute_styles(false);
                for(const auto& child : tag->children())
                {
                    if(!child->as_html_tag()) child->compute_styles(false);
                }
            }
            m_layout_dirty = true;
            return;
        }
        // Only new faces of families in use (a web font loaded, an @font-face added): the matched rules and computed
        // values stay, so each user takes its font again and its text is laid out again, as Chrome does without a
        // style recalc. YouTube adds Roboto faces while it runs; each one re-matched 5000 elements (100 ms).
        if(selectors.empty() && keyframes.empty() && regrouped.empty() && !font_rematch)
        {
            clear_style_cache();
            for(const auto& el : matched)
            {
                auto tag = el->as_html_tag();
                if(!tag || !tag->initialized() || !tag->m_styles_computed) continue;
                // in place: elements that share the style object have the same font description
                const_cast<css_properties&>(tag->css()).refresh_font(this);
                el->m_text_css.reset();
                auto dirty = [](const std::shared_ptr<render_item>& ri) {
                    ri->note_restyled();
                    ri->mark_layout_dirty();
                    return true;
                };
                el->run_on_renderers(dirty);
                for(const auto& child : el->children())
                {
                    if(child->as_html_tag()) continue;
                    child->compute_styles(false);
                    child->run_on_renderers(dirty);
                }
            }
            m_layout_dirty = true;
            return;
        }
        update_media_lists(m_media);
        // Re-match only the matched elements, in one pass: restyling each match's subtree recomputed nested elements
        // once per matched ancestor when a late sheet came (github: 37k computes for 2k elements).
        std::vector<element::ptr> batch;
        for(const auto& el : matched)
        {
            if(el->as_html_tag() && el->initialized()) batch.push_back(el);
            else restyle_element(el);
        }
        if(batch.size() == 1) restyle_element(batch[0]);
        else if(!batch.empty()) restyle_targets(batch, nullptr);
    }

    void document::restyle_all()
    {
        restyle_reason_scope reason_scope(this, "restyle_all");
        style_source_scope src_scope("restyle_all");
        // restyle_new_siblings' kept styles are the old ones.
        m_share_sources.clear();
        m_new_selectors.clear();
        m_regrouped.clear();
        m_new_keyframes.clear();
        m_new_font_families.clear();
        if(!m_finalized || !m_root) return;
        m_root->reset_styles();
        update_media_lists(m_media);
        apply_styles(m_root);
        m_tree_dirty = m_layout_dirty = true;
    }
} // namespace yurba::html
