// document render tree: rebuilds, layout changes, style sharing, restyling new siblings, top layer, child changes.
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
    namespace
    {
        // An in-flow block box in an inline formatting context: it was made out of flow or inline-level, and the
        // context never lays it out, so its parent's boxes must be made anew. YouTube's comments header is
        // position: absolute until its screen-reader-only attribute goes.
        bool block_in_inline_context(const element::ptr& el)
        {
            if(!el->is_block_box() || el->css().get_float() != float_none) return false;
            auto pos = el->css().get_position();
            if(pos == element_position_absolute || pos == element_position_fixed) return false;
            auto ri = el->get_render_item();
            auto pr = ri ? ri->parent() : nullptr;
            return dynamic_cast<render_item_inline_context*>(pr.get()) != nullptr;
        }
    } // namespace

    void document::set_render_cutoff(const std::vector<element::ptr>& hidden)
    {
        if(hidden.empty() && m_render_cutoff.empty()) return;
        m_render_cutoff.clear();
        for(const auto& el : hidden) m_render_cutoff.insert(el.get());
        if(m_root) rebuild_render_tree();
    }

    void document::rebuild_render_tree()
    {
        log_rebuild("tree", m_root);
        if(m_root_render) keep_scrolls(m_root_render);
        m_backdrop_boxes.clear();
        m_tabular_elements.clear();
        m_root_render = m_root->create_render_item(nullptr);
        append_top_layer(m_root_render);

        fix_tables_layout();

        // init() can change the item's type
        if(m_root_render)
        {
            m_root_render = m_root_render->init();
            restore_scrolls(m_root_render);
        }
        m_fixed_boxes.clear();
        m_fixed_overlay.clear();
        m_fixed_items.clear();
        m_paint_generation++;
        invalidate_content();
        invalidate_layout();
    }

    void document::keep_scrolls(const std::shared_ptr<render_item>& ri)
    {
        const auto el = ri->src_el();
        auto       kept = m_reusable_renders.find(el.get());
        if(kept != m_reusable_renders.end() && kept->second == ri) return;
        if(const auto& sv = ri->get_scroll_view())
        {
            auto top = el;
            while(top->parent()) top = top->parent();
            el->set_kept_scroll(top == m_root && (sv->get_left() != 0_px || sv->get_top() != 0_px) ? sv : nullptr);
        }
        for(const auto& child : ri->children()) keep_scrolls(child);
    }

    void document::restore_scrolls(const std::shared_ptr<render_item>& ri)
    {
        if(ri->m_reused) return;
        const auto el = ri->src_el();
        if(el->has_kept_scroll()) ri->set_scroll_view(el->take_kept_scroll());
        for(const auto& child : ri->children()) restore_scrolls(child);
    }

    void document::anchors_scrolled()
    {
        std::erase_if(m_anchored, [](const std::weak_ptr<element>& w) { return w.expired(); });
        for(const auto& weak_el : m_anchored)
        {
            if(auto el = weak_el.lock()) mark_layout_dirty(el);
        }
    }

    void document::mark_layout_dirty(const element::ptr& el)
    {
        el->run_on_renderers([](const std::shared_ptr<render_item>& ri) {
            ri->mark_layout_dirty();
            return true;
        });
        for(const auto& child : el->children())
        {
            mark_layout_dirty(child);
        }
        m_layout_dirty = true;
    }

    void document::layout_changed(const element::ptr& el, const std::vector<intptr_t>& display_before,
                                  const std::vector<std::shared_ptr<const element>>* pseudo_before, bool deep,
                                  int display_depth, bool computed_subtree, bool box_only)
    {
        std::vector<intptr_t> display_after;
        std::vector<element*> display_els;
        collect_display(el, display_after, &display_els, display_depth);
        bool targeted = false;
        if(display_after != display_before)
        {
            if(display_after.size() == display_before.size())
            {
                targeted = true;
                for(size_t i = 0; i < display_after.size() && targeted; i++)
                {
                    if(display_after[i] == display_before[i] || !display_els[i]) continue;
                    if(auto parent = display_els[i]->parent()) children_changed(parent);
                    else targeted = false;
                }
            }
            if(!targeted)
            {
                if(auto parent = el->parent())
                {
                    children_changed(parent);
                    // the parent's rebuild keeps the boxes of the children it takes for unchanged: the host of a
                    // ::before or ::after that came or went is made again too (hovering a box with a :hover::after
                    // rule restyled along with another one showed no ::after)
                    if(pseudo_before)
                    {
                        std::vector<std::shared_ptr<const element>> pseudo_after;
                        collect_pseudo(el, pseudo_after, deep);
                        std::unordered_set<const element*> before, after;
                        for(const auto& p : *pseudo_before) before.insert(p.get());
                        for(const auto& p : pseudo_after) after.insert(p.get());
                        auto is_pseudo = [](const element* e) { return e->tag() == __tag_before_ || e->tag() == __tag_after_; };
                        for(const auto& p : pseudo_after)
                        {
                            if(before.contains(p.get()) || !is_pseudo(p.get())) continue;
                            if(auto host = p->parent()) children_changed(host);
                        }
                        for(const auto& p : *pseudo_before)
                        {
                            if(after.contains(p.get()) || !is_pseudo(p.get())) continue;
                            auto ri = const_cast<element*>(p.get())->get_render_item();
                            auto pr = ri ? ri->parent() : nullptr;
                            if(pr && pr->src_el()) children_changed(pr->src_el());
                        }
                    }
                }
                else
                {
                    log_rebuild("root display", el);
                    tree_changed();
                }
                return;
            }
        }
        if(auto parent = el->parent(); parent && block_in_inline_context(el)) children_changed(parent);
        if(display_depth >= 0 && computed_subtree)
        {
            // children_changed runs after the walk: for a <select> it replaces the children
            std::vector<element::ptr> changed;
            std::function<void(const element::ptr&)> deeper = [&](const element::ptr& e) {
                if(e->is_replaced()) return;
                for(const auto& child : e->children())
                {
                    auto t = child->as_html_tag();
                    if(!t) continue;
                    if(t->m_display_changed && (changed.empty() || changed.back() != e)) changed.push_back(e);
                    deeper(child);
                }
            };
            deeper(el);
            for(const auto& e : changed) children_changed(e);
        }
        if(pseudo_before)
        {
            std::vector<std::shared_ptr<const element>> pseudo_after;
            collect_pseudo(el, pseudo_after, deep);
            if(pseudo_after != *pseudo_before)
            {
                if(el->parent())
                {
                    children_changed(el);
                    return;
                }
                std::unordered_set<const element*> before, after;
                for(const auto& p : *pseudo_before) before.insert(p.get());
                for(const auto& p : pseudo_after) after.insert(p.get());
                auto is_pseudo = [](const element* e) { return e->tag() == __tag_before_ || e->tag() == __tag_after_; };
                for(const auto& p : pseudo_after)
                {
                    if(!before.contains(p.get()) && is_pseudo(p.get()))
                    {
                        if(auto host = p->parent()) children_changed(host);
                    }
                }
                for(const auto& p : *pseudo_before)
                {
                    if(after.contains(p.get()) || !is_pseudo(p.get())) continue;
                    // without a box (its host hidden or not built yet) it leaves nothing to rebuild: a class change on
                    // <html> makes the pseudo-elements of Google's closed menus anew, and each one rebuilt the whole tree
                    auto ri = const_cast<element*>(p.get())->get_render_item();
                    if(!ri) continue;
                    auto pr = ri->parent();
                    if(pr && pr->src_el()) children_changed(pr->src_el());
                    else
                    {
                        log_rebuild("root pseudo", el);
                        tree_changed();
                        return;
                    }
                }
            }
        }
        std::function<void(const element::ptr&, bool)> mark = [&](const element::ptr& e, bool top) {
            if(auto tag = e->as_html_tag())
            {
                tag->m_display_changed = false;
                if(tag->m_layout_style_changed && box_only && top)
                {
                    // Its descendants are laid out again against its new box when it is: their layouts are kept for
                    // the containing block they were made for. YouTube's menus set body { position: fixed }, and the
                    // whole page was laid out anew on each open and close.
                    tag->m_layout_style_changed = false;
                    e->run_on_renderers([](const std::shared_ptr<render_item>& ri) {
                        ri->mark_layout_dirty();
                        return true;
                    });
                    m_layout_dirty = true;
                } else if(tag->m_layout_style_changed)
                {
                    // descendant sizes measured against it are stale too
                    std::function<void(const element::ptr&)> clear = [&](const element::ptr& x) {
                        if(auto t = x->as_html_tag()) t->m_layout_style_changed = t->m_display_changed = false;
                        for(const auto& c : x->children()) clear(c);
                    };
                    clear(e);
                    mark_layout_dirty(e);
                    return;
                }
            } else if(!e->is_text())
            {
                e->run_on_renderers([](const std::shared_ptr<render_item>& ri) {
                    ri->mark_layout_dirty();
                    return true;
                });
            }
            if(!computed_subtree && top && !e->may_have_pseudo_children()) return;
            for(const auto& child : e->children())
            {
                if(computed_subtree || !top || child->tag() == __tag_before_ || child->tag() == __tag_after_) mark(child, false);
            }
        };
        mark(el, true);
        m_layout_dirty = true;
    }

    void document::apply_styles(const element::ptr& el)
    {
        auto tag = dynamic_cast<html_tag*>(el.get());
        el->apply_stylesheet(m_master_css);
        if(tag) tag->apply_presentational_hints();
        el->apply_stylesheet(m_styles);
        el->apply_stylesheet(m_user_css);
        el->compute_styles();
    }

    namespace
    {
        bool compound_can_match(const css_element_selector& c, string_id tag, string_id id, const id_list& classes)
        {
            if(c.m_tag != star_id && c.m_tag != tag) return false;
            for(const auto& a : c.m_attrs)
            {
                if(a.type == select_class && !std::ranges::contains(classes, a.name)) return false;
                if(a.type == select_id && a.name != id) return false;
            }
            return true;
        }

        // :has() or a sibling position other than first/last/only child, nested ones included
        bool compound_positional(const css_element_selector& c, string_id tag, string_id id, const id_list& classes)
        {
            for(const auto& a : c.m_attrs)
            {
                if(a.type != select_pseudo_class) continue;
                if(a.name == _nth_child_ || a.name == _nth_last_child_ || a.name == _nth_of_type_ || a.name == _nth_last_of_type_ ||
                   a.name == _first_of_type_ || a.name == _last_of_type_ || a.name == _only_of_type_ || a.name == _has_)
                {
                    return true;
                }
                for(const auto& sub : a.selector_list())
                {
                    for(css_compound_ref s = sub->chain(); s; s = s.left())
                    {
                        const bool subject = s.index() == 0;
                        if(subject && !compound_can_match(s.right(), tag, id, classes)) continue;
                        if(compound_positional(s.right(), subject ? tag : star_id, id, classes)) return true;
                    }
                }
            }
            return false;
        }

        bool compound_maybe_positional(const css_element_selector& c)
        {
            for(const auto& a : c.m_attrs)
            {
                if(a.type != select_pseudo_class) continue;
                if(a.name == _nth_child_ || a.name == _nth_last_child_ || a.name == _nth_of_type_ || a.name == _nth_last_of_type_ ||
                   a.name == _first_of_type_ || a.name == _last_of_type_ || a.name == _only_of_type_ || a.name == _has_)
                {
                    return true;
                }
                for(const auto& sub : a.selector_list())
                {
                    for(css_compound_ref s = sub->chain(); s; s = s.left())
                    {
                        if(compound_maybe_positional(s.right())) return true;
                    }
                }
            }
            return false;
        }

        void collect_selector_attrs(const css_element_selector& c, std::set<std::string>& out)
        {
            for(const auto& a : c.m_attrs)
            {
                if(a.type == select_attr) out.insert(_s(a.name));
                for(const auto& sub : a.selector_list())
                {
                    for(css_compound_ref s = sub->chain(); s; s = s.left()) collect_selector_attrs(s.right(), out);
                }
            }
        }
    } // namespace

    void document::update_share_cache()
    {
        // keyed on versions: a same-size replacement sheet must drop cached pointers
        size_t key = m_styles.version() * 1000003 + m_master_css.version() * 1009 + m_user_css.version();
        if(key == m_share_cache_key && !m_selector_attrs.empty()) return;
        m_share_cache_key = key;
        m_sibling_sensitive.clear();
        m_share_sources.clear();
        // added author selectors only add attributes, so no full rescan per insert; a removal or a UA/user sheet
        // change starts over
        size_t base = m_styles.removal_version() * 1000003 + m_master_css.version() * 1009 + m_user_css.version();
        bool   full = base != m_share_base_key || m_selector_attrs.empty();
        m_share_base_key = base;
        if(full)
        {
            m_selector_attrs.clear();
            m_selector_attrs.insert("");
            m_positional_selectors.clear();
        }
        for(const css* sheet : {&m_master_css, &m_styles, &m_user_css})
        {
            if(!full && sheet != &m_styles) continue;
            for(const auto& sel : sheet->selectors())
            {
                if(!full && sel->m_share_scanned) continue;
                sel->m_share_scanned = true;
                bool positional = false;
                for(css_compound_ref s = sel->chain(); s; s = s.left())
                {
                    collect_selector_attrs(s.right(), m_selector_attrs);
                    if(!positional && ((s.has_left() && (s.combinator() == combinator_adjacent_sibling ||
                                                         s.combinator() == combinator_general_sibling)) ||
                                       compound_maybe_positional(s.right())))
                    {
                        positional = true;
                    }
                }
                if(positional) m_positional_selectors.push_back(sel.get());
            }
        }
    }

    void document::collect_share_context(const element::ptr& parent, share_context& context) const
    {
        context.names.clear();
        for(auto p = parent; p; p = p->parent())
        {
            add_share_names(p.get(), context.names);
            for(const auto& c : p->children()) add_share_names(c.get(), context.names);
        }
        context.hash = 1469598103934665603ull;
        for(string_id n : context.names) context.hash = (context.hash ^ static_cast<uint64_t>(n)) * 1099511628211ull;
    }

    void document::add_share_names(const element* e, std::set<string_id>& names) const
    {
        if(auto t = e->as_html_tag())
        {
            if(t->m_id != empty_id) names.insert(t->m_id);
            names.insert(t->m_classes.begin(), t->m_classes.end());
        }
    }

    // first, last and only child are part of the shape, not checked here
    bool document::sibling_sensitive(const element::ptr& root, const share_context& context)
    {
        auto tag = root->as_html_tag();
        if(!tag) return true;
        update_share_cache();
        std::set<string_id> own;
        std::function<void(const element*)> subtree = [&](const element* e) {
            add_share_names(e, own);
            for(const auto& c : e->children()) subtree(c.get());
        };
        subtree(root.get());
        uint64_t hash = context.hash;
        for(string_id n : own) hash = (hash ^ (static_cast<uint64_t>(n) + 0x9E3779B97F4A7C15ull)) * 1099511628211ull;
        std::string key = std::to_string(static_cast<int>(tag->tag())) + "#" + std::to_string(static_cast<int>(tag->m_id)) + "@" +
                          std::to_string(hash);
        for(string_id c : tag->m_classes) key += "." + std::to_string(static_cast<int>(c));
        auto it = m_sibling_sensitive.find(key);
        if(it != m_sibling_sensitive.end()) return it->second;
        auto present = [&](string_id n) { return own.count(n) || context.names.count(n); };
        auto names_present = [&](const css_selector& sel) {
            for(css_compound_ref s = sel.chain(); s; s = s.left())
            {
                for(const auto& a : s.attrs())
                {
                    if((a.type == select_class || a.type == select_id) && !present(a.name)) return false;
                }
            }
            return true;
        };
        bool sensitive = false;
        // only sibling/positional selectors; walking all is too slow
        {
            for(const css_selector* sel : m_positional_selectors)
            {
                bool checked = false;
                for(css_compound_ref s = sel->chain(); s && !sensitive; s = s.left())
                {
                    bool sibling = s.has_left() && (s.combinator() == combinator_adjacent_sibling || s.combinator() == combinator_general_sibling);
                    const css_element_selector compound = s.right();
                    if((sibling || compound_positional(compound, tag->tag(), tag->m_id, tag->m_classes)) &&
                       compound_can_match(compound, tag->tag(), tag->m_id, tag->m_classes))
                    {
                        if(!checked)
                        {
                            checked = true;
                            if(!names_present(*sel)) break;
                        }
                        sensitive = true;
                        if(getenv("LH_SHARE_DEBUG") && sel->source()) fprintf(stderr, "share: <%s> sensitive by %s\n", tag->get_tagName(), sel->source()->selector().c_str());
                    }
                }
                if(sensitive) break;
            }
        }
        m_sibling_sensitive[key] = sensitive;
        return sensitive;
    }

    // what the subtree's styles depend on besides the ancestors
    void document::shape_signature(const element::ptr& el, std::string& out) const
    {
        if(el->is_text())
        {
            char t = el->is_white_space() ? 'W' : 'T';
            if(out.empty() || out.back() != t) out += t;
            return;
        }
        auto tag = el->as_html_tag();
        if(!tag)
        {
            out += '<';
            out += el->get_tagName();
            out += '>';
            return;
        }
        const std::type_info* type = &typeid(*el);
        out += '(';
        out.append(reinterpret_cast<const char*>(&type), sizeof(type));
        out += el->get_tagName();
        for(const auto& [name, value] : tag->m_attrs)
        {
            bool skip = (name.starts_with("data-") || name.starts_with("aria-") ||
                         (name.size() > 2 && name[0] == 'o' && name[1] == 'n')) &&
                        m_selector_attrs.find(name) == m_selector_attrs.end();
            if(skip) continue;
            out += ' ';
            out += name;
            // only emptiness of a field's value matters (:placeholder-shown)
            if(name == "value" && (tag->tag() == _input_ || tag->tag() == _textarea_) &&
               m_selector_attrs.find(name) == m_selector_attrs.end())
            {
                out += value.empty() ? "=0" : "=1";
                continue;
            }
            out += '=';
            out += value;
            out += '\x1f';
        }
        for(string_id pc : tag->m_pseudo_classes)
        {
            out += ':';
            out += _s(pc);
        }
        out += '{';
        for(const auto& child : el->children()) shape_signature(child, out);
        out += "})";
    }

    // false if the shapes differ
    bool document::share_subtree_styles(const element::ptr& src, const element::ptr& dst)
    {
        auto s = src->as_html_tag();
        auto d = dst->as_html_tag();
        if(!s || !d || typeid(*s) != typeid(*d)) return false;
        if(!s->can_share_styles())
        {
            apply_styles(dst);
            return true;
        }
        d->share_styles_from(*s);
        d->share_pseudo_elements_from(*s, [this](const element::ptr& e) { apply_styles(e); });
        auto si = s->children().begin(), se = s->children().end();
        auto di = d->children().begin(), de = d->children().end();
        auto pseudo = [](const element::ptr& e) { return e->tag() == __tag_before_ || e->tag() == __tag_after_; };
        while(true)
        {
            while(si != se && ((*si)->is_text() || pseudo(*si))) ++si;
            while(di != de && ((*di)->is_text() || pseudo(*di)))
            {
                if((*di)->is_text()) (*di)->compute_styles(false);
                ++di;
            }
            if(si == se || di == de) return si == se && di == de;
            if((*si)->as_html_tag())
            {
                if(!share_subtree_styles(*si, *di)) return false;
            } else
            {
                (*di)->compute_styles(false);
            }
            ++si;
            ++di;
        }
    }

    void document::note_computed(const void* el, const std::string& what)
    {
        auto* t = stats();
        if(!t) return;
        t->computed.insert(el);
        t->computes++;
        t->per[el][t_style_source]++;
        t->names[el] = what;
        t->add(std::string("compute_styles:") + t_style_source, 1);
    }

    void document::restyle_new_siblings(const std::vector<element::ptr>& roots)
    {
        style_cache_scope cache(this);
        if(!m_finalized || !m_root) return;
        update_share_cache();
        // nullptr if the shape's styles can't be shared
        std::map<std::string, element::ptr> styled;
        element::ptr                        last_parent;
        const element*                      first_child = nullptr;
        const element*                      last_child  = nullptr;
        share_context                       context;
        std::string                         where;
        for(const auto& el : roots)
        {
            if(defer_hidden(el)) continue;
            auto tag = el->as_html_tag();
            auto parent = el->parent();
            if(!tag || !parent || el->initialized())
            {
                if(stats() && tag && el->initialized())
                {
                    std::string key = "moved " + std::string(_s(tag->tag()));
                    if(const char* c = tag->get_attr("class")) key += "." + std::string(c).substr(0, 30);
                    key += " into " + std::string(parent ? _s(parent->tag()) : "-");
                    note_styled(key.c_str(), el, true);
                }
                restyle(el);
                continue;
            }
            if(parent != last_parent)
            {
                last_parent = parent;
                collect_share_context(parent, context);
                first_child = last_child = nullptr;
                for(const auto& sib : parent->children())
                {
                    if(!sib->as_html_tag()) continue;
                    if(!first_child) first_child = sib.get();
                    last_child = sib.get();
                }
                char buf[96];
                auto ptag = parent->as_html_tag();
                snprintf(buf, sizeof(buf), "%p/%p/%u/", static_cast<const void*>(parent.get()), static_cast<const void*>(&parent->css()),
                         ptag ? ptag->m_style_epoch : 0u);
                where = buf;
            }
            if(sibling_sensitive(el, context))
            {
                restyle(el);
                continue;
            }
            std::string body;
            shape_signature(el, body);
            std::string sig = where;
            sig += first_child == el.get() ? 'F' : 'f';
            sig += last_child == el.get() ? 'L' : 'l';
            sig += body;
            auto it = styled.find(sig);
            if(it == styled.end())
            {
                // a removed root from an earlier call keeps its styles
                element::ptr source;
                auto         cached = m_share_sources.find(sig);
                if(cached != m_share_sources.end())
                {
                    auto& src = cached->second;
                    std::string now;
                    if(!src.root->parent() && src.root->as_html_tag()->m_style_epoch == src.epoch)
                    {
                        shape_signature(src.root, now);
                    }
                    if(now == src.body) source = src.root;
                    else m_share_sources.erase(cached);
                }
                if(source)
                {
                    it = styled.emplace(sig, source).first;
                } else
                {
                    restyle(el);
                    bool ok      = tag->can_share_styles();
                    styled[sig] = ok ? el : nullptr;
                    if(ok)
                    {
                        if(m_share_sources.size() >= 64) m_share_sources.clear();
                        m_share_sources[sig] = share_source{el, body, tag->m_style_epoch};
                    }
                    if(getenv("LH_SHARE_DEBUG")) fprintf(stderr, "share: new shape <%s> shareable %d\n", el->get_tagName(), ok ? 1 : 0);
                    continue;
                }
            }
            if(!it->second)
            {
                restyle(el);
                continue;
            }
            el->parse_attributes();
            tag->save_presentational_hints();
            add_field_texts(this, el);
            mark_initialized(el);
            note_styled("shared", el, true);
            if(!share_subtree_styles(it->second, el))
            {
                restyle(el);
            }
        }
        m_layout_dirty = true;
    }

    void document::restyle(const element::ptr& el)
    {
        restyle_reason_scope reason_scope(this, "restyle");
        style_cache_scope cache(this);
        if(!m_finalized || !el || !m_root) return;
        if(defer_hidden(el)) return;
        if(auto t = el->as_html_tag()) t->m_hidden_stale = false;
        bool             fresh = !el->initialized();
        note_styled(fresh ? "restyle-fresh" : "restyle", el, true);
        std::vector<intptr_t> display_before;
        std::vector<std::shared_ptr<const element>> pseudo_before;
        if(!fresh)
        {
            collect_display(el, display_before);
            collect_pseudo(el, pseudo_before, true);
        }
        size_t children_before = el->children().size();
        // A new subtree (a component's shadow content) can hold styled light children moved into its slots. They keep
        // their styles and are restyled alone below; otherwise nested components restyle once per level.
        std::vector<element::ptr>          kept;
        std::unordered_set<const element*> keep;
        if(fresh && has_shadow_trees())
        {
            std::function<void(const element::ptr&)> find = [&](const element::ptr& e) {
                for(const auto& c : e->children())
                {
                    auto t = c->as_html_tag();
                    if(!t) continue;
                    if(c->initialized() && c->is_slotted() && t->m_styles_computed)
                    {
                        kept.push_back(c);
                        keep.insert(c.get());
                    } else
                    {
                        find(c);
                    }
                }
            };
            find(el);
        }
        struct keep_scope
        {
            const std::unordered_set<const element*>* saved = t_keep_styles;
            explicit keep_scope(const std::unordered_set<const element*>* k) { if(k) t_keep_styles = k; }
            ~keep_scope() { t_keep_styles = saved; }
        };
        {
            keep_scope keeping(keep.empty() ? nullptr : &keep);
            el->reset_styles();
            if(fresh)
            {
                el->parse_attributes();
                if(auto tag = dynamic_cast<html_tag*>(el.get())) tag->save_presentational_hints();
                add_field_texts(this, el);
                mark_initialized(el);
            }
            apply_styles(el);
        }
        for(const auto& k : kept) restyle_element(k);
        if(fresh) m_layout_dirty = true; // caller updates the render tree with children_changed()
        else if(el->children().size() != children_before) children_changed(el);
        else layout_changed(el, display_before, &pseudo_before, true);
    }

    void document::children_changed(const element::ptr& parent)
    {
        invalidate_positioned();
        if(parent && parent->tag() == _style_ && parent->initialized()) parent->parse_attributes();
        if(!m_finalized || !m_root_render) return;
        m_layout_dirty = true;
        if(!m_top_layer.empty()) prune_top_layer();
        // a script replaced the fallback content of a <progress> or <meter> (textContent, innerHTML) and took the
        // bar's boxes with it
        if(auto meter = parent && (parent->tag() == _progress_ || parent->tag() == _meter_) && parent->initialized()
                            ? dynamic_cast<el_meter*>(parent.get()) : nullptr;
           meter && !meter->part(__tag_meter_bar_))
        {
            meter->ensure_parts();
            for(const auto& child : parent->children())
            {
                if(el_meter::is_part(child->tag())) mark_initialized(child);
            }
            restyle(parent);
        }
        if(parent && (parent->tag() == _select_ || parent->tag() == _optgroup_ || parent->tag() == _option_))
        {
            for(auto p = parent; p; p = p->parent())
            {
                if(auto sel = dynamic_cast<el_control*>(p.get()))
                {
                    if(sel->is_select() && sel->initialized() && !sel->rebuilding()) sel->rebuild_text();
                    break;
                }
            }
        }
        if(m_tree_dirty || !parent) return;
        if(m_pending_children.empty() || m_pending_children.back().lock() != parent) m_pending_children.push_back(parent);
    }

    // nullptr means rebuild the whole render tree
    element::ptr document::render_block_of(const element::ptr& parent)
    {
        element::ptr target = parent;
        while(target)
        {
            std::erase_if(target->m_renders, [](const std::weak_ptr<render_item>& r) { return r.expired(); });
            style_display d = target->css().get_display();
            bool block = d == display_block || d == display_flex || d == display_grid || d == display_list_item ||
                         d == display_inline_block || d == display_inline_flex || d == display_inline_grid;
            if(block && target->m_renders.size() == 1 && !target->is_root() && !block_in_inline_context(target)) break;
            if(target->is_root()) break;
            target = target->parent();
        }
        if(!target || target->is_root()) return nullptr;
        return target;
    }

    // the old boxes of a block rebuild, as the damage check needs them after they are gone
    struct document::old_box_list
    {
        struct entry
        {
            uint32_t                               serial    = 0;
            bool                                   anonymous = false;
            bool                                   line      = false; // a line item: pieces stand for it
            render_item::damage_state              state;
            std::vector<render_item::damage_state> pieces;
            std::vector<size_t>                    anonymous_children; // indices in boxes
        };
        std::vector<entry>                                      boxes;
        std::unordered_map<const element*, std::vector<size_t>> by_element;
    };
    bool document::rebuild_render_block(const element::ptr& target, const std::vector<element::ptr>& changed)
    {
        auto old_ri    = target->m_renders.front().lock();
        auto parent_ri = old_ri ? old_ri->parent() : nullptr;
        if(!old_ri || !parent_ri) return false;
        auto& siblings = parent_ri->children();
        auto  it       = std::find(siblings.begin(), siblings.end(), old_ri);
        if(it == siblings.end()) return false;
        collect_reusable_renders(target, old_ri, changed);
        keep_scrolls(old_ri);
        // The old boxes by element, for the damage check: Google's AI mode appends to <body> while its answer
        // streams, each append made <body> and its fixed boxes new, and new layer boxes repaint the whole view.
        // Reused subtrees stay as they are and aren't entered.
        std::unordered_set<const render_item*> reusable;
        for(const auto& [el, ri] : m_reusable_renders) reusable.insert(ri.get());
        using old_box = old_box_list::entry;
        old_box_list old;
        std::function<size_t(const std::shared_ptr<render_item>&)> collect = [&](const std::shared_ptr<render_item>& ri) {
            const size_t i = old.boxes.size();
            old.boxes.emplace_back();
            {
                old_box& b  = old.boxes[i];
                b.serial    = ri->serial();
                b.anonymous = ri->src_el()->is_anonymous();
                b.state     = ri->damage_snapshot();
                auto*       t      = ri->as_text();
                const auto* pieces = t ? t->line_pieces() : nullptr;
                if(pieces)
                {
                    b.line = true;
                    for(size_t k = 0; k < pieces->size(); k++) b.pieces.push_back(ri->line_piece_damage(k));
                }
            }
            old.by_element[ri->src_el().get()].push_back(i);
            if(reusable.contains(ri.get())) return i;
            for(const auto& child : ri->children())
            {
                const size_t c = collect(child);
                if(old.boxes[c].anonymous) old.boxes[i].anonymous_children.push_back(c);
            }
            return i;
        };
        collect(old_ri);
        // The old boxes go before the new ones are made, so these take their places in the heap: made while the old
        // were alive, each rebuild left the size classes of the boxes with holes (Reddit: ~13 MB in 256-byte blocks).
        // Kept subtrees stay in m_reusable_renders; the old root goes when its place takes the new one.
        old_ri->children().clear();
        bool ok = rebuild_render_block_all(target, parent_ri, it);
        for(auto& [el, ri] : m_reusable_renders) ri->m_reused = false;
        m_reusable_renders.clear();
        if(ok)
        {
            adopt_damage(*it, parent_ri, old);
            parent_ri->invalidate_ink();
        }
        return ok;
    }

    void document::adopt_damage(const std::shared_ptr<render_item>& fresh, const std::shared_ptr<render_item>& parent_ri,
                                const old_box_list& old)
    {
        using old_box = old_box_list::entry;
        std::unordered_map<const render_item*, uint32_t> was;
        std::vector<render_item*>                         adopted;
        auto reused = [&](const std::shared_ptr<render_item>& ri, const std::vector<size_t>& olds) {
            for(size_t i : olds)
            {
                if(old.boxes[i].serial == ri->serial()) return true;
            }
            return false;
        };
        // An element with several boxes (the words of a text, an inline split around a block) has them in tree order:
        // with as many as before, the k-th stands for the old k-th. A changed text is a new element.
        std::unordered_map<const element*, size_t> fresh_count, taken;
        std::function<void(const std::shared_ptr<render_item>&)> count = [&](const std::shared_ptr<render_item>& ri) {
            const element* el = ri->src_el().get();
            auto           it = old.by_element.find(el);
            if(it != old.by_element.end() && reused(ri, it->second)) return;
            fresh_count[el]++;
            for(const auto& child : ri->children()) count(child);
        };
        count(fresh);
        // anonymous wrappers are new elements every build: the one at the same place among the old box's anonymous
        // children stands for it, or everything in it would be new
        // a text's old boxes as pieces: a line item (render_text::line_pieces) stands for each of its pieces
        using piece = std::pair<const render_item::damage_state*, uint32_t>;
        std::unordered_map<const element*, std::vector<piece>> old_pieces;
        auto pieces_of = [&](const element* el, const std::vector<size_t>& olds) -> const std::vector<piece>* {
            auto at = old_pieces.find(el);
            if(at != old_pieces.end()) return &at->second;
            bool lines = false;
            for(size_t i : olds) lines = lines || old.boxes[i].line;
            if(!lines) return nullptr;
            auto& out = old_pieces[el];
            for(size_t i : olds)
            {
                const old_box& b = old.boxes[i];
                if(!b.line) out.emplace_back(&b.state, b.serial);
                else for(const auto& p : b.pieces) out.emplace_back(&p, b.serial);
            }
            return &out;
        };
        auto old_anonymous = [&](render_item& parent, const old_box* old_parent, const render_item* ri) -> const old_box* {
            if(!old_parent) return nullptr;
            size_t k = 0;
            for(const auto& child : parent.children())
            {
                if(child.get() == ri) break;
                if(child->src_el()->is_anonymous()) k++;
            }
            return k < old_parent->anonymous_children.size() ? &old.boxes[old_parent->anonymous_children[k]] : nullptr;
        };
        std::function<void(const std::shared_ptr<render_item>&, const old_box*)> walk =
            [&](const std::shared_ptr<render_item>& ri, const old_box* old_parent) {
                const element* el    = ri->src_el().get();
                const old_box* match = nullptr;
                auto           it    = old.by_element.find(el);
                if(it != old.by_element.end())
                {
                    if(reused(ri, it->second)) return;
                    size_t k = taken[el]++;
                    if(auto* pieces = pieces_of(el, it->second))
                    {
                        if(pieces->size() == fresh_count[el])
                        {
                            const auto& [state, serial] = (*pieces)[k];
                            ri->adopt_damage(*state);
                            was[ri.get()] = serial;
                            adopted.push_back(ri.get());
                        }
                        return;
                    }
                    if(it->second.size() == fresh_count[el]) match = &old.boxes[it->second[k]];
                } else if(ri->src_el()->is_anonymous())
                {
                    auto parent = ri->parent();
                    if(parent) match = old_anonymous(*parent, old_parent, ri.get());
                }
                if(match)
                {
                    ri->adopt_damage(match->state);
                    was[ri.get()] = match->serial;
                    adopted.push_back(ri.get());
                }
                for(const auto& child : ri->children()) walk(child, match);
            };
        walk(fresh, nullptr);
        if(was.empty()) return;
        parent_ri->dmg_children_replaced(was);
        for(render_item* ri : adopted) ri->dmg_children_replaced(was);
    }

    // in-flow block children off the paths from target to the changed elements
    void document::collect_reusable_renders(const element::ptr& target, const std::shared_ptr<render_item>& old_ri,
                                            const std::vector<element::ptr>& changed)
    {
        m_reusable_renders.clear();
        {
            std::unordered_set<const element*> dirty;
            std::vector<element*>              path_nodes{target.get()};
            for(const auto& p : changed)
            {
                std::vector<element*> path;
                element::ptr          c = p;
                while(c && c != target)
                {
                    path.push_back(c.get());
                    c = c->parent();
                }
                if(!c) continue;
                for(element* e : path)
                {
                    if(dirty.insert(e).second) path_nodes.push_back(e);
                }
            }
            auto live_single = [](element* el) -> std::shared_ptr<render_item> {
                std::erase_if(el->m_renders, [](const std::weak_ptr<render_item>& r) { return r.expired(); });
                return el->m_renders.size() == 1 ? el->m_renders.front().lock() : nullptr;
            };
            // A slot or another display: contents element between them passes its children to the node's box. Reddit
            // slots nearly everything: its posts were never kept, and each rebuild of <body> made the whole feed anew.
            auto child_of = [](const element* el, const element* node) {
                for(auto p = el->parent(); p; p = p->parent())
                {
                    if(p.get() == node) return true;
                    if(p->css().get_display() != display_contents) return false;
                }
                return false;
            };
            for(element* node : path_nodes)
            {
                auto node_ri = node == target.get() ? old_ri : live_single(node);
                if(!node_ri) continue;
                for(const auto& child : node_ri->children())
                {
                    element* el = child->src_el().get();
                    if(!el || !child_of(el, node) || el->is_anonymous() || dirty.contains(el)) continue;
                    if(live_single(el) != child || child->m_made_display != el->css().get_display()) continue;
                    if(!el->is_block_box() || el->css().get_float() != float_none) continue;
                    auto pos = el->css().get_position();
                    if(pos == element_position_absolute || pos == element_position_fixed) continue;
                    m_reusable_renders[el] = child;
                }
            }
            if(render_item::layout_log_on())
            {
                char buf[64];
                snprintf(buf, sizeof(buf), "  kept %zu, path %zu", m_reusable_renders.size(), path_nodes.size());
                log_rebuild(buf, target);
            }
        }
    }

    void document::rebuild_root_render(const std::vector<element::ptr>& changed)
    {
        if(!m_root_render)
        {
            rebuild_render_tree();
            return;
        }
        log_rebuild("root (kept subtrees)", m_root);
        collect_reusable_renders(m_root, m_root_render, changed);
        keep_scrolls(m_root_render);
        m_backdrop_boxes.clear();
        m_tabular_elements.clear();
        auto fresh = m_root->create_render_item(nullptr);
        append_top_layer(fresh);
        fix_tables_layout();
        m_tabular_elements.clear();
        if(fresh)
        {
            fresh = fresh->init();
            restore_scrolls(fresh);
        }
        for(auto& [el, ri] : m_reusable_renders) ri->m_reused = false;
        m_reusable_renders.clear();
        m_root_render = fresh;
        m_fixed_boxes.clear();
        m_fixed_overlay.clear();
        m_fixed_items.clear();
        m_paint_generation++;
        invalidate_content();
        if(m_root_render)
        {
            m_root_render->mark_layout_dirty();
            invalidate_positioned();
        }
        m_layout_dirty = true;
    }

    std::shared_ptr<element> document::find_anchor(const std::string& name, const element* for_el) const
    {
        element::ptr found;
        std::function<void(const element::ptr&)> walk = [&](const element::ptr& e) {
            if(e.get() == for_el) return;
            if(e->css().get_display() == display_none) return;
            for(const auto& n : e->css().get_anchor_names())
            {
                if(n == name)
                {
                    found = e;
                    break;
                }
            }
            for(const auto& c : e->children())
            {
                if(!c->is_text()) walk(c);
            }
        };
        if(m_root) walk(m_root);
        return found;
    }

    bool document::in_top_layer(const element* el) const
    {
        for(const auto& w : m_top_layer)
        {
            if(w.lock().get() == el) return true;
        }
        return false;
    }

    void document::top_layer_set(const element::ptr& el, bool on)
    {
        if(!el) return;
        bool was = in_top_layer(el.get());
        std::erase_if(m_top_layer, [&](const std::weak_ptr<element>& w) {
                                             auto e = w.lock();
                                             return !e || e == el;
                                         });
        if(on) m_top_layer.push_back(el);
        el->m_top_layer_box = on;
        if(was == on && !on) return;
        if(!m_finalized || !m_root_render) return;
        if(auto parent = el->parent()) children_changed(parent);
        children_changed(m_root);
        m_layout_dirty = true;
    }

    void document::prune_top_layer()
    {
        bool gone = false;
        auto drop = [&](const std::function<bool(const element::ptr&)>& pred) {
            std::erase_if(m_top_layer, [&](const std::weak_ptr<element>& w) {
                                                 auto e = w.lock();
                                                 if(!e) return true;
                                                 if(!pred(e)) return false;
                                                 gone                = true;
                                                 e->m_top_layer_box = false;
                                                 return true;
                                             });
        };
        drop([&](const element::ptr& e) {
            element::ptr top = e;
            while(top->parent()) top = top->parent();
            return top != m_root;
        });
        if(!gone) return;
        std::vector<element::ptr> boxes;
        drop([&](const element::ptr& e) {
            if(e->tag() != __tag_backdrop_) return false;
            auto par = e->parent();
            if(!par) return true;
            const auto& kids = par->children();
            auto        it   = std::find(kids.begin(), kids.end(), e);
            if(it != kids.end() && ++it != kids.end() && in_top_layer(it->get())) return false;
            boxes.push_back(e);
            return true;
        });
        for(const auto& box : boxes)
        {
            auto par = box->parent();
            par->removeChild(box);
            children_changed(par);
        }
        children_changed(m_root);
    }

    void document::append_top_layer(const std::shared_ptr<render_item>& root_ri)
    {
        if(m_top_layer.empty() || !root_ri) return;
        for(const auto& w : m_top_layer)
        {
            auto el = w.lock();
            if(!el || el->css().get_display() == display_none) continue;
            element::ptr top    = el;
            bool         hidden = false;
            while(top->parent())
            {
                top = top->parent();
                if(top->css().get_display() == display_none || top->is_replaced() || // <iframe> children have no boxes
                   top->css().get_content_visibility() == content_visibility_hidden)
                {
                    hidden = true;
                }
            }
            if(top != m_root || hidden) continue;
            if(auto ri = el->create_render_item(root_ri)) root_ri->add_child(ri);
        }
    }

    std::shared_ptr<render_item> document::take_reusable_render(const element* el)
    {
        if(m_reusable_renders.empty()) return nullptr;
        auto it = m_reusable_renders.find(el);
        if(it == m_reusable_renders.end()) return nullptr;
        auto ri = it->second;
        m_reusable_renders.erase(it);
        ri->m_reused = true;
        return ri;
    }

    bool document::rebuild_render_block_all(const element::ptr& target, const std::shared_ptr<render_item>& parent_ri,
                                            std::list<std::shared_ptr<render_item>>::iterator it)
    {
        target->m_renders.clear();
        m_tabular_elements.clear();
        auto fresh = target->create_render_item(parent_ri);
        if(!fresh)
        {
            m_reusable_renders.clear();
            return false;
        }
        fix_tables_layout();
        m_tabular_elements.clear();
        fresh = fresh->init();
        restore_scrolls(fresh);
        *it   = fresh;
        fresh->mark_layout_dirty();
        return true;
    }

    void document::flush_children_changes()
    {
        if(!m_pseudo_owners.empty())
        {
            auto owners = std::move(m_pseudo_owners);
            m_pseudo_owners.clear();
            for(const auto& rec : owners)
            {
                auto owner = rec.owner.lock();
                if(!owner) continue;
                // logs restyles that left a removed pseudo-element drawn
                if(render_item::layout_log_on())
                {
                    bool scheduled = m_tree_dirty;
                    for(const auto& w : m_pending_children)
                    {
                        auto p = w.lock();
                        for(auto a = owner; p && a && !scheduled; a = a->parent()) scheduled = a == p;
                        if(scheduled) break;
                    }
                    if(!scheduled) log_rebuild((std::string("pseudo kept by ") + rec.reason).c_str(), owner);
                }
                children_changed(owner);
            }
        }
        if(m_pending_children.empty()) return;
        auto pending = std::move(m_pending_children);
        m_pending_children.clear();
        if(m_tree_dirty || !m_root_render || !m_root) return;
        // each target with the parents changed under it
        std::vector<std::pair<element::ptr, std::vector<element::ptr>>> targets;
        for(const auto& weak : pending)
        {
            auto parent = weak.lock();
            if(!parent) continue;
            element::ptr top    = parent;
            bool         hidden = parent->css().get_display() == display_none;
            while(top->parent())
            {
                top = top->parent();
                if(top->css().get_display() == display_none) hidden = true;
            }
            if(top != m_root || hidden) continue;
            auto target = render_block_of(parent);
            if(!target)
            {
                log_rebuild("no block of", parent);
                std::vector<element::ptr> all;
                for(const auto& w : pending)
                {
                    if(auto p = w.lock()) all.push_back(p);
                }
                rebuild_root_render(all);
                return;
            }
            auto at = std::find_if(targets.begin(), targets.end(), [&](const auto& t) { return t.first == target; });
            if(at == targets.end()) targets.push_back({target, {parent}});
            else at->second.push_back(parent);
            if(render_item::layout_log_on())
            {
                log_rebuild("block of", parent);
                log_rebuild("  -> block", target);
            }
        }
        if(targets.empty()) return;
        // The deepest first, each with only its own changes: a target inside another is then an unchanged subtree the
        // outer rebuild keeps. With all changes given to the outermost one, a node added to <body> (Reddit's hover
        // cards and toasts) rebuilt the paths to every other change on the page too, ~400 boxes each time.
        std::vector<std::pair<size_t, size_t>> order; // depth, index
        for(size_t i = 0; i < targets.size(); i++)
        {
            size_t depth = 0;
            for(auto a = targets[i].first->parent(); a; a = a->parent()) depth++;
            order.emplace_back(depth, i);
        }
        std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for(const auto& [depth, i] : order)
        {
            const auto& [target, changed] = targets[i];
            if(!rebuild_render_block(target, changed))
            {
                log_rebuild("block rebuild failed", target);
                tree_changed();
                return;
            }
        }
        // only the rebuilt paths lost their ink (rebuild_render_block): a new paint generation made the next hit test
        // measure the whole page again (YouTube rebuilds its seek tooltip on every mouse move)
        m_rebuild_generation++;
        invalidate_positioned();
        invalidate_content();
        m_layout_dirty = true;
    }
} // namespace yurba::html
