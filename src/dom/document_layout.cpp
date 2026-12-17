// document layout and paint: damage, container sizes, render, render passes, overlay and fixed boxes, viewport,
// sticky boxes, table fix-ups.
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
    bool document::paints_canvas(const element::ptr& el) const
    {
        if(!el || el->is_text()) return false;
        if(el->tag() == _html_) return true;
        auto parent = el->parent();
        return el->tag() == _body_ && parent && parent->tag() == _html_;
    }

    void document::repaint_element(const element::ptr& el)
    {
        if(!m_finalized || !el) return;
        if(paints_canvas(el)) mark_paint_all();
        el->invalidate_paint();
        for_painted_renders(el.get(), [&](const std::shared_ptr<render_item>& ri) {
            ri->get_rendering_boxes([&](const position& box) {
                if(m_paint_boxes.size() < 512) m_paint_boxes.push_back(box);
                else mark_paint_all();
            });
            return true;
        });
    }

    void document::media_attached(const element::ptr& el)
    {
        for(const auto& w : m_players)
        {
            if(w.lock() == el) return;
        }
        m_players.push_back(el);
    }

    std::vector<element::ptr> document::media_elements()
    {
        std::vector<element::ptr> out;
        std::erase_if(m_players, [&](const std::weak_ptr<element>& w) {
                          auto el = w.lock();
                          if(el) out.push_back(el);
                          return !el;
                      });
        return out;
    }

    bool document::take_paint_boxes(std::vector<position>& boxes)
    {
        flush_paint_styles();
        bool all = m_paint_all;
        boxes.swap(m_paint_boxes);
        m_paint_boxes.clear();
        m_paint_all = false;
        return all;
    }

    bool document::take_layout_damage(std::vector<position>& boxes, std::vector<const element*>* layer_roots)
    {
        bool ok = !m_layout_damage_full && !m_layout_damage_unknown;
        if(m_layout_damage_unknown && !m_layout_damage_full)
        {
            // the full ones are logged in collect_layout_damage
            static FILE* full_log = [] { const char* p = getenv("YURBA_HTML_DAMAGE_FULL_LOG"); return p ? fopen(p, "a") : nullptr; }();
            if(full_log)
            {
                fprintf(full_log, "%ld unknown damage (a change without its boxes)\n", (long) clock());
                fflush(full_log);
            }
        }
        boxes.swap(m_layout_damage);
        m_layout_damage.clear();
        if(layer_roots)
        {
            layer_roots->swap(m_layout_damage_roots);
            std::sort(layer_roots->begin(), layer_roots->end());
            layer_roots->erase(std::unique(layer_roots->begin(), layer_roots->end()), layer_roots->end());
        }
        m_layout_damage_roots.clear();
        m_layout_damage_full    = false;
        m_layout_damage_unknown = false;
        return ok;
    }

    // 0 new render tree, 1 new width, 2 unbounded box, 3 fixed boxes only
    static std::atomic<uint64_t> s_damage_full[4];
    void document::take_damage_full_stats(uint64_t out[4])
    {
        for(int i = 0; i < 4; i++) out[i] = s_damage_full[i].exchange(0);
    }

    void document::collect_layout_damage(pixel_t width)
    {
        if(!m_root_render) return;
        if(m_dmg_root.lock() != m_root_render || width != m_dmg_width)
        {
            s_damage_full[m_dmg_root.lock() != m_root_render ? 0 : 1]++;
            // everything is repainted. A new render tree at the same width is walked only to record the boxes, so
            // the next layout compares against them instead of finding every box new and repainting everything
            // again; during a resize every layout has a new width
            const bool same_width = width == m_dmg_width;
            m_dmg_root  = m_root_render;
            m_dmg_width = width;
            m_dmg_epoch++;
            m_layout_damage.clear();
            m_layout_damage_roots.clear();
            m_layout_damage_full = true;
            m_layout_damage_why  = same_width ? "new render tree" : "new width";
            static FILE* full_log = [] { const char* p = getenv("YURBA_HTML_DAMAGE_FULL_LOG"); return p ? fopen(p, "a") : nullptr; }();
            if(full_log)
            {
                fprintf(full_log, "%ld %s now: document %p width %.1f\n", (long) clock(), m_layout_damage_why, (void*) this, (float) width);
                fflush(full_log);
            }
            if(!same_width) return;
            std::vector<position> unused;
            layout_damage         rec;
            rec.out   = &unused;
            rec.epoch = m_dmg_epoch;
            rec.full  = true;
            m_container->get_viewport(rec.viewport);
            m_root_render->update_damage(rec, 0_px, 0_px, false, false);
            return;
        }
        layout_damage d;
        d.out            = &m_layout_damage;
        d.touched_layers = &m_layout_damage_roots;
        d.epoch = m_dmg_epoch;
        d.full  = m_layout_damage_full;
        m_container->get_viewport(d.viewport);
        m_root_render->update_damage(d, 0_px, 0_px, false, false);
        if(d.full)
        {
            static FILE* full_log = [] { const char* p = getenv("YURBA_HTML_DAMAGE_FULL_LOG"); return p ? fopen(p, "a") : nullptr; }();
            if(full_log)
            {
                std::string who;
                if(d.full_who && d.full_who->src_el())
                {
                    const auto& el = d.full_who->src_el();
                    who = _s(el->tag());
                    if(const char* id = el->get_attr("id")) who += "#" + std::string(id);
                    if(const char* c = el->get_attr("class")) who += "." + std::string(c).substr(0, 60);
                    if(auto p = el->parent()) who += " in " + std::string(_s(p->tag())) + (p->get_attr("id") ? std::string("#") + p->get_attr("id") : std::string()) +
                                                     (p->get_attr("class") ? "." + std::string(p->get_attr("class")).substr(0, 40) : std::string());
                }
                // without a reason: not taken since an earlier full one, layout ran again before a paint
                if(d.full_why) fprintf(full_log, "%ld %s: %s\n", (long) clock(), d.full_why, who.c_str());
                else fprintf(full_log, "%ld still full, %s\n", (long) clock(), m_layout_damage_why);
                fflush(full_log);
            }
            if(d.full_why) m_layout_damage_why = d.full_why;
            s_damage_full[2]++;
            m_layout_damage.clear();
            m_layout_damage_roots.clear();
            m_layout_damage_full = true;
        }
    }

    // walks the whole render tree, so only after a style change or when forced
    bool document::fetch_positioned_cached(bool force)
    {
        if(!m_root_render) return false;
        // refetch only on such changes; refetching on any style change walked the whole render tree per inline write
        const uint64_t token = m_positioned_changes * 0x9e3779b97f4a7c15ull ^ render_item::created();
        if(!force && m_positioned_token == token)
        {
            // YURBA_HTML_EXTENT_CHECK: the kept lists are the ones a walk finds
            static FILE* check = [] { const char* p = getenv("YURBA_HTML_EXTENT_CHECK"); return p && *p ? fopen(p, "a") : nullptr; }();
            if(check)
            {
                const uint64_t kept = m_root_render->positioned_lists_signature();
                render_item::positioned_lists before, after;
                m_root_render->positioned_lists_dump(before);
                const bool     has  = m_root_render->fetch_positioned();
                if(kept != m_root_render->positioned_lists_signature() || has != m_has_positioned)
                {
                    m_root_render->positioned_lists_dump(after);
                    fprintf(check, "positioned lists kept differ from a walk\n");
                    for(const auto& [ri, l] : before)
                        if(!after.contains(ri) || after[ri] != l) fprintf(check, "  kept  %s\n", render_item::positioned_list_text(ri, l).c_str());
                    for(const auto& [ri, l] : after)
                        if(!before.contains(ri) || before[ri] != l) fprintf(check, "  walk  %s\n", render_item::positioned_list_text(ri, l).c_str());
                    fflush(check);
                }
                m_has_positioned = has;
            }
            return m_has_positioned;
        }
        m_has_positioned   = m_root_render->fetch_positioned();
        m_positioned_token = token;
        return m_has_positioned;
    }

    void document::paint_changed()
    {
        m_paint_generation++;
        invalidate_content();
        invalidate_positioned();
    }

    void document::note_container_element(const element* el)
    {
        auto& w = m_container_elements[el];
        if(!w.expired()) return;
        if(auto p = el->weak_from_this().lock()) w = std::const_pointer_cast<element>(p);
        else m_container_elements.erase(el);
    }

    // a before b in tree order; both in the same tree
    static bool tree_before(const element* a, const element* b)
    {
        std::vector<const element*> pa, pb;
        for(auto e = a; e; e = e->parent_ptr()) pa.push_back(e);
        for(auto e = b; e; e = e->parent_ptr()) pb.push_back(e);
        size_t i = pa.size(), j = pb.size();
        while(i > 0 && j > 0 && pa[i - 1] == pb[j - 1])
        {
            i--;
            j--;
        }
        if(i == 0) return j > 0; // a is an ancestor of b
        if(j == 0) return false;
        // pa[i] is the nearest common ancestor; pa[i - 1] and pb[j - 1] are its children
        for(const auto& c : pa[i]->children())
        {
            if(c.get() == pa[i - 1]) return true;
            if(c.get() == pb[j - 1]) return false;
        }
        return false;
    }

    void document::frame_elements(std::vector<element::ptr>& out)
    {
        out.clear();
        if(!m_root) return;
        std::erase_if(m_frame_elements, [](const std::weak_ptr<element>& w) { return w.expired(); });
        for(const auto& w : m_frame_elements)
        {
            auto el = w.lock();
            const element* top = el.get();
            while(top->parent_ptr()) top = top->parent_ptr();
            if(top == m_root.get()) out.push_back(el);
        }
        if(out.size() > 1) std::sort(out.begin(), out.end(), [](const element::ptr& a, const element::ptr& b) { return tree_before(a.get(), b.get()); });
    }

    static bool update_container_size(const element::ptr& el, std::vector<element::ptr>* list)
    {
        bool changed = false;
        {
            auto ri = el->get_render_item();
            if(ri)
            {
                size sz;
                sz.width  = ri->pos().width;
                sz.height = ri->pos().height;
                // an inline-size container answers width queries only: Google's AI answer grows in height while it
                // streams, and each frame restyled the container's whole subtree
                const bool by_height = el->css().get_container_type() == container_type_size;
                if(!el->container_sized() || el->container_size().width != sz.width ||
                   (by_height && el->container_size().height != sz.height))
                {
                    el->set_container_size(true, sz);
                    changed = true;
                    if(list) list->push_back(el);
                } else if(el->container_size().height != sz.height)
                {
                    el->set_container_size(true, sz);
                }
            } else if(el->container_sized())
            {
                el->set_container_size(false);
                changed = true;
                if(list) list->push_back(el);
            }
        }
        return changed;
    }

    bool document::update_container_sizes(std::vector<element::ptr>* changed)
    {
        if(!m_root) return false;
        bool any = false;
        for(auto it = m_container_elements.begin(); it != m_container_elements.end();)
        {
            auto el = it->second.lock();
            if(!el || el.get() != it->first)
            {
                it = m_container_elements.erase(it);
                continue;
            }
            if(el->css().get_container_type() == container_type_normal)
            {
                // no longer a container: its descendants go back to the queries of an outer one
                if(el->container_sized())
                {
                    el->set_container_size(false);
                    any = true;
                    if(changed) changed->push_back(el);
                }
                it = m_container_elements.erase(it);
                continue;
            }
            ++it;
            // only the ones in the tree; a removed one keeps its entry, since it may come back
            const element* top = el.get();
            while(top->parent_ptr()) top = top->parent_ptr();
            if(top == m_root.get()) any = update_container_size(el, changed) || any;
        }
        return any;
    }

    // YURBA_HTML_TREECHECK=file logs render items of removed elements
    static void check_render_tree(const std::shared_ptr<render_item>& ri, const element* root, FILE* out)
    {
        const auto& el = ri->src_el();
        if(el && el.get() != root && !el->is_anonymous())
        {
            bool in_tree = false;
            if(auto par = el->parent())
            {
                for(const auto& child : par->children())
                {
                    if(child == el) in_tree = true;
                }
            }
            if(!in_tree)
            {
                auto holder = ri->parent();
                std::string text;
                if(el->is_text()) el->get_text(text);
                fprintf(out, "DETACHED %s .%s parent=%s holder=%s reason=%s [%s]\n", el->get_tagName(), el->get_attr("class", ""),
                        el->parent() ? el->parent()->get_tagName() : "-", holder && holder->src_el() ? holder->src_el()->get_tagName() : "-",
                        g_last_restyle ? g_last_restyle : "?", text.substr(0, 20).c_str());
                fflush(out);
            }
        }
        for(const auto& child : ri->children()) check_render_tree(child, root, out);
    }

    static bool join_at_once();

    pixel_t document::render(pixel_t max_width, render_type rt)
    {
        pixel_t                  old_top = 0_px;
        std::shared_ptr<element> anchor  = rt == render_all && m_size.height > 0_px ? select_scroll_anchor(old_top) : nullptr;
        pixel_t ret = render_pass(max_width, rt);
        check_focus();
        // YURBA_HTML_NO_SHEET_REPAIR=1: no repair, to see a loss as it is (and that the repair test fails without it)
        static const bool no_repair = getenv("YURBA_HTML_NO_SHEET_REPAIR") != nullptr;
        if(m_sheets_touched && m_styles_parsed && !no_repair)
        {
            m_sheets_touched = false;
            std::string lost = repair_sheets();
            if(!lost.empty() && container()) container()->on_sheets_repaired(lost);
        }
        // YURBA_HTML_LAYOUT_BENCH=<n>: repeat the first full layout n times from scratch (caches dropped) and print the
        // best time
        static int layout_bench = getenv("YURBA_HTML_LAYOUT_BENCH") ? atoi(getenv("YURBA_HTML_LAYOUT_BENCH")) : 0;
        if(layout_bench > 0 && rt == render_all && m_finalized && m_root_render)
        {
            const int runs = layout_bench;
            layout_bench   = 0;
            double best    = 1e9;
            for(int i = 0; i < runs; i++)
            {
                invalidate_layout();
                auto t0 = std::chrono::steady_clock::now();
                ret     = render_pass(max_width, rt);
                best    = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
            fprintf(stderr, "layout bench: %d passes, best %.1f ms\n", runs, best);
        }
        static FILE* tree_log = getenv("YURBA_HTML_TREECHECK") ? fopen(getenv("YURBA_HTML_TREECHECK"), "a") : nullptr;
        if(tree_log && m_root_render) check_render_tree(m_root_render, m_root.get(), tree_log);
        // container sizes come from layout; restyle and relayout until they settle
        std::vector<element::ptr> changed;
        for(int pass = 0; pass < 3 && rt == render_all && (m_container_queries || m_container_units) && m_finalized &&
                          update_container_sizes(&changed);
            pass++)
        {
            static const bool full = getenv("YURBA_HTML_CQ_FULL") != nullptr;
            if(full || !m_root_render)
            {
                restyle_all();
            } else
            {
                // query rules and container units only affect the containers' subtrees: restyle the outermost changed
                // containers, not the whole document
                std::unordered_set<const element*> set;
                for(const auto& c : changed) set.insert(c.get());
                for(const auto& c : changed)
                {
                    bool nested = false;
                    for(auto p = c->parent_ptr(); p && !nested; p = p->parent_ptr()) nested = set.contains(p);
                    if(!nested && c->initialized())
                    {
                        style_source_scope src("container");
                        restyle_container_rules(c);
                    }
                }
            }
            changed.clear();
            ret = render_pass(max_width, render_all);
        }
        // only layout knows where ::first-line ends; rebuild if it moved
        for(int pass = 0; pass < 3 && rt == render_all && !m_first_line_owners.empty() && m_root_render; pass++)
        {
            bool rebuilt = false;
            for(auto it = m_first_line_owners.begin(); it != m_first_line_owners.end();)
            {
                auto el = it->lock();
                if(!el)
                {
                    it = m_first_line_owners.erase(it);
                    continue;
                }
                auto tag = std::dynamic_pointer_cast<html_tag>(el);
                if(tag && tag->has_first_line_rules() && tag->first_line_outdated())
                {
                    children_changed(el);
                    std::vector<element::ptr> blocks;
                    tag->first_line_blocks(blocks);
                    for(const auto& b : blocks) children_changed(b);
                    rebuilt = true;
                }
                ++it;
            }
            if(!rebuilt) break;
            ret = render_pass(max_width, render_all);
        }
        // an auto scrollbar widens content-sized boxes; measure once more
        if(rt == render_all && !m_sb_shown.empty())
        {
            for(const auto& w : m_sb_shown)
            {
                if(auto ri = w.lock()) ri->mark_layout_dirty();
            }
            m_sb_shown.clear();
            ret = render_pass(max_width, render_all);
            m_sb_shown.clear();
        }
        if(anchor)
        {
            pixel_t delta = anchor_top(anchor) - old_top;
            if(std::fabs((float) delta) >= 0.5f && std::fabs((float) delta) < 1e8f) m_anchor_adjustment += delta;
        }
        if(rt == render_all) collect_layout_damage(max_width);
        else
        {
            m_layout_damage_full = true;
            m_layout_damage_why  = "fixed boxes pass";
            s_damage_full[3]++;
        }
        // after the damage check, which compares the pieces' boxes; a few ms at most, now and then
        if(rt == render_all && !m_text_join_queue.empty() && (join_at_once() || join_clock_ms() - m_join_checked_ms >= 500))
        {
            m_join_checked_ms = join_clock_ms();
            // Joined text drops its other pieces without making boxes, so the positioned lists kept since the last
            // walk could still hold them (a full check found pdf.js's page count three times) and draw them.
            const size_t queued = m_text_join_queue.size();
            join_settled_text(1000, 3);
            if(m_text_join_queue.size() != queued) fetch_positioned_cached(true);
        }
        return ret;
    }

    // YURBA_HTML_JOIN_TEXT=now: at every layout, for tests
    static bool join_at_once()
    {
        static const bool now = [] {
            const char* v = getenv("YURBA_HTML_JOIN_TEXT");
            return v && !strcmp(v, "now");
        }();
        return now;
    }

    uint32_t document::join_clock_ms()
    {
        using namespace std::chrono;
        return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }

    bool document::join_settled_text(int settle_ms, double budget_ms)
    {
        if(m_text_join_queue.empty()) return false;
        if(join_at_once()) settle_ms = -1, budget_ms = 1e9;
        const auto     start = std::chrono::steady_clock::now();
        const uint32_t now   = join_clock_ms();
        size_t         keep  = 0, i = 0;
        for(; i < m_text_join_queue.size(); i++)
        {
            auto ri = m_text_join_queue[i].lock();
            auto* ic = dynamic_cast<render_item_inline_context*>(ri.get());
            if(!ic) continue;
            if(settle_ms >= 0 && now - ic->laid_out_ms() < std::max(uint32_t(settle_ms), ic->settle_ms()))
            {
                m_text_join_queue[keep++] = m_text_join_queue[i];
                continue;
            }
            ic->join_text();
            if((i & 15) == 15 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() >= budget_ms)
            {
                i++;
                break;
            }
        }
        for(; i < m_text_join_queue.size(); i++) m_text_join_queue[keep++] = m_text_join_queue[i];
        m_text_join_queue.resize(keep);
        return keep > 0;
    }

    pixel_t document::render_pass(pixel_t max_width, render_type rt)
    {
        m_layout_pass++;
        pixel_t ret = 0_px;
        if(!m_root) return ret;
        // YURBA_HTML_LAYOUTLOG: where a pass of 2 ms or more went
        using clock = std::chrono::steady_clock;
        const bool log = render_item::layout_log_on();
        if(log) std::fill(std::begin(render_item::s_place_stats), std::end(render_item::s_place_stats), 0);
        clock::time_point t_start = log ? clock::now() : clock::time_point(), t_styled, t_tree, t_laid, t_fetched, t_placed;
        flush_restyles();
        if(log) t_styled = clock::now();
        bool tree_updated = false, tree_rebuilt = false;
        if(!m_finalized || m_restyle_all || m_tree_dirty || !m_new_selectors.empty() || !m_new_keyframes.empty() ||
           !m_new_font_families.empty() || !m_pending_children.empty() || !m_pseudo_owners.empty() || m_check_sheets)
        {
            tree_rebuilt = !m_finalized || m_tree_dirty;
            update_tree();
            rt = render_all;
            tree_updated = true;
        }
        if(log) t_tree = clock::now();
        m_layout_dirty = false;
        m_rendered     = true;
        m_last_width   = max_width;
        invalidate_content();
        if(m_root && m_root_render)
        {
            position viewport;
            m_container->get_viewport(viewport);
            containing_block_context cb_context;
            cb_context.width       = max_width;
            cb_context.width.type  = containing_block_context::cbc_value_type_absolute;
            cb_context.height      = viewport.height;
            cb_context.height.type = containing_block_context::cbc_value_type_absolute;

            const uint64_t positioned_token = m_positioned_changes * 0x9e3779b97f4a7c15ull ^ render_item::created();
            // A box placed against an anchor that comes after it in the tree reads where the anchor was, and the next
            // pass places it again (anchor-scroll-chained-003): a document with anchored boxes keeps no pass.
            std::erase_if(m_anchored, [](const std::weak_ptr<element>& w) { return w.expired(); });
            const bool     same_pass = rt == render_all && !tree_updated && m_pass_key.valid && m_anchored.empty() && !m_root_render->is_layout_dirty() &&
                                   m_pass_key.width == max_width && m_pass_key.vw == viewport.width && m_pass_key.vh == viewport.height &&
                                   m_pass_key.generation == m_layout_generation && m_positioned_token == positioned_token;
            if(same_pass)
            {
                // nothing to lay out: the boxes, placements and document size stay; only scroll extents are measured
                ret = m_pass_key.ret;
                if(log) log_rebuild("pass kept", nullptr);
                for(const auto& w : m_scroll_extents)
                {
                    if(auto ri = w.lock()) ri->update_scroll_extent();
                }
            } else if(rt == render_fixed_only)
            {
                fetch_positioned_cached(false);
                m_fixed_boxes.clear();
                m_fixed_overlay.clear();
                m_fixed_items.clear();
                m_root_render->render_positioned(rt);
            } else
            {
                ret = m_root_render->render(0_px, 0_px, cb_context, nullptr).natural_width;
                if(log) t_laid = clock::now();
                // A tree update that changes boxes says so (children_changed, a rebuilt block, new items): the positioned
                // lists are walked again for those, and for a whole new tree. YouTube updates its tree on most passes.
                const bool has_positioned = fetch_positioned_cached(tree_rebuilt);
                if(log) t_fetched = clock::now();
                if(has_positioned)
                {
                    m_fixed_boxes.clear();
                    m_fixed_overlay.clear();
                    m_fixed_items.clear();
                    m_root_render->render_positioned(rt);
                }
                if(log) t_placed = clock::now();
                m_size.width  = 0;
                m_size.height = 0;
                m_root_render->calc_document_size(m_size);
            }
            m_scroll_extents.clear();
            if(!same_pass)
            {
                m_pass_key.valid      = rt == render_all;
                m_pass_key.width      = max_width;
                m_pass_key.vw         = viewport.width;
                m_pass_key.vh         = viewport.height;
                m_pass_key.generation = m_layout_generation;
                m_pass_key.ret        = ret;
            }
        }
        if(log && t_laid != clock::time_point())
        {
            auto ms = [](clock::time_point a, clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
            const auto t_end = clock::now();
            if(ms(t_start, t_end) >= 2)
            {
                char buf[256];
                snprintf(buf, sizeof(buf), "pass %d %.1f ms: restyle %.1f, tree %.1f, layout %.1f, positioned %.1f (found in %.1f; %d boxes, %d solved, %d subtrees kept), size %.1f",
                         m_layout_pass, ms(t_start, t_end), ms(t_start, t_styled), ms(t_styled, t_tree), ms(t_tree, t_laid), ms(t_laid, t_placed),
                         ms(t_laid, t_fetched), render_item::s_place_stats[0], render_item::s_place_stats[1], render_item::s_place_stats[2],
                         ms(t_placed, t_end));
                log_rebuild(buf, nullptr);
            }
        }
        return ret;
    }

    void document::note_backdrop(const void* key, const position& box)
    {
        position doc_box = box;
        doc_box.x -= m_draw_x;
        doc_box.y -= m_draw_y;
        m_backdrop_boxes[key] = doc_box;
    }

    void document::expand_to_backdrops(position& rc) const
    {
        if(m_backdrop_boxes.empty()) return;
        // A box reached by the grown rectangle grows it again.
        for(bool grown = true; grown;)
        {
            grown = false;
            for(const auto& [key, box] : m_backdrop_boxes)
            {
                if(!rc.does_intersect(&box)) continue;
                pixel_t l = std::min(rc.left(), box.left()), t = std::min(rc.top(), box.top());
                pixel_t r = std::max(rc.right(), box.right()), b = std::max(rc.bottom(), box.bottom());
                if(l < rc.left() || t < rc.top() || r > rc.right() || b > rc.bottom())
                {
                    rc    = position(l, t, r - l, b - t);
                    grown = true;
                }
            }
        }
    }

    void document::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip)
    {
        m_draw_x = x;
        m_draw_y = y;
        m_drawn = true;
        if(m_root && m_root_render)
        {
            if(m_draw_mode == draw_overlay)
            {
                m_root_render->draw_stacking_context(hdc, x, y, clip, true);
                return;
            }
            m_root->draw(hdc, x, y, clip, m_root_render);
            m_root_render->draw_stacking_context(hdc, x, y, clip, true);
            if(!m_text_mask_mode)
            {
                draw_text_highlights(hdc, x, y, clip);
                if(m_focused) draw_focus(hdc, x, y, clip);
            }
        }
    }

    bool document::overlay_boxes(std::vector<std::shared_ptr<render_item>>& boxes)
    {
        boxes.clear();
        std::vector<render_item*> old_promoted;
        for(const auto& w : m_promoted)
        {
            if(auto ri = w.lock())
            {
                ri->set_promoted(false);
                old_promoted.push_back(ri.get());
            }
        }
        m_promoted.clear();
        m_promoted_clip.clear();
        std::vector<render_item*> old_blocked;
        for(const auto& w : m_overlay_blocked)
        {
            if(auto ri = w.lock())
            {
                ri->set_overlay_blocked(false);
                old_blocked.push_back(ri.get());
            }
        }
        m_overlay_blocked.clear();
        if(!m_root || !m_root_render) return !old_promoted.empty() || !old_blocked.empty();
        // painting order: per stacking context from the root's down, z-index, then the order of the render tree
        struct entry
        {
            std::shared_ptr<render_item>        ri;
            std::vector<std::pair<int, size_t>> path; // the box and its stacking contexts: z-index, preorder
        };
        // Sticky, fixed and promoted boxes of one z-index are painted in tree order: Google's AI mode has a fixed
        // rail after a relative top bar, both z-index 150, and the bar was drawn over the rail.
        std::unordered_map<render_item*, size_t> tree_order;
        auto order_of = [&](const std::shared_ptr<render_item>& ri) -> size_t {
            if(tree_order.empty())
            {
                size_t next = 0;
                std::function<void(const std::shared_ptr<render_item>&)> number = [&](const std::shared_ptr<render_item>& r) {
                    tree_order.emplace(r.get(), next++);
                    for(const auto& ch : r->children()) number(ch);
                };
                number(m_root_render);
            }
            auto it = tree_order.find(ri.get());
            return it == tree_order.end() ? tree_order.size() : it->second;
        };
        // Google Maps' menu is a z-index 1 drawer next to a fixed scrim, both in a z-index 10 box, and its rail is a
        // z-index 1 box beside that one: keyed by the outermost context and their own z-index, the rail's buttons
        // were made layers over the scrim, and the drawer stayed in the content under both
        auto path_of = [&](const std::shared_ptr<render_item>& ri) {
            std::vector<std::pair<int, size_t>> path{{ri->paint_z_index(), order_of(ri)}};
            for(auto a = ri->parent(); a && !a->is_root(); a = a->parent())
            {
                if(a->creates_stacking_context()) path.emplace_back(a->paint_z_index(), order_of(a));
            }
            std::reverse(path.begin(), path.end());
            return path;
        };
        std::vector<entry>                 found;
        std::unordered_set<render_item*>   seen;
        auto consider = [&](const std::shared_ptr<render_item>& ri) {
            if(!ri || ri->src_el()->get_render_item() != ri || !ri->is_visible()) return;
            auto pos = ri->css().get_position();
            if(pos != element_position_fixed && pos != element_position_sticky) return;
            if(!seen.insert(ri.get()).second || !ri->is_overlay_box()) return;
            // nested viewport-attached boxes are drawn with their outer box
            for(auto a = ri->parent(); a && !a->is_root(); a = a->parent())
            {
                auto ap = a->css().get_position();
                if(ap == element_position_fixed || ap == element_position_sticky) return;
            }
            found.push_back({ri, path_of(ri)});
        };
        for(auto it = m_sticky.begin(); it != m_sticky.end(); ++it) consider(it->lock());
        for(const auto& w : m_fixed_items) consider(w.lock());
        auto before = [](const entry& a, const entry& b) {
            const size_t n = std::min(a.path.size(), b.path.size());
            for(size_t i = 0; i < n; i++)
            {
                if(a.path[i] != b.path[i]) return a.path[i] < b.path[i];
            }
            return a.path.size() < b.path.size();
        };
        std::stable_sort(found.begin(), found.end(), before);
        // Positioned boxes above an overlay box become layers too, since content draws under layers. One too tall for
        // a layer stays in the content, and so do the overlay boxes under it: uaserials.my's whole page is a z-index
        // 561 box over a fixed z-index 560 advert backdrop, and as a layer the backdrop covered the page.
        while(!found.empty())
        {
            const entry                      lowest = found.front();
            std::vector<std::pair<entry, std::optional<position>>> lifted;
            std::optional<entry>             blocker;
            std::unordered_set<render_item*> holds_overlay;
            for(const auto& e : found)
            {
                for(auto a = e.ri->parent(); a; a = a->parent())
                {
                    if(!holds_overlay.insert(a.get()).second) break;
                }
            }
            position vp;
            m_container->get_viewport(vp);
            // in document coordinates
            std::function<void(const std::shared_ptr<render_item>&, const position*)> walk =
                [&](const std::shared_ptr<render_item>& ri, const position* clip) {
                    for(const auto& ch : ri->children())
                    {
                        if(found.size() + lifted.size() > 64) return;
                        if(!ch->is_visible() || ch->css().get_display() == display_none) continue;
                        auto pos = ch->css().get_position();
                        if(pos == element_position_fixed || pos == element_position_sticky) continue;
                        bool sc = ch->creates_stacking_context();
                        if(sc && ch->is_painted_positioned())
                        {
                            entry e{ch, path_of(ch)};
                            bool holds = holds_overlay.contains(ch.get());
                            if(!holds && before(lowest, e))
                            {
                                position p = ch->get_placement(true);
                                position b;
                                bool     any = false;
                                ch->painted_bounds(b, any, p.x - ch->pos().x, p.y - ch->pos().y);
                                if(any && b.height <= vp.height * 3_px)
                                {
                                    lifted.push_back({e, clip ? std::optional<position>(*clip) : std::nullopt});
                                } else if(any && (!blocker || before(*blocker, e)))
                                {
                                    blocker = e;
                                }
                            } else if(holds && ch->composites_transparently())
                            {
                                walk(ch, clip);
                            }
                            continue;
                        }
                        if(sc || ch->css().skips_contents()) continue;
                        // A box that clips has no scroll view while nothing overflows it by layout, and a transform is
                        // not layout: the icons of bing.com's related searches are a sprite scaled inside a 20 px
                        // box with overflow: hidden, and as layers of their own they were drawn whole.
                        const auto& sv     = ch->get_scroll_view();
                        const auto& ccss   = ch->css();
                        // overflow: clip keeps overflow-x/y visible and sets flags of its own; Google's collapsed AI
                        // overview (max-height, overflow-y: clip) let its source cards out as layers of their own
                        const bool  clip_x = ccss.overflow_clip_x() || ccss.overflow_clip_both();
                        const bool  clip_y = ccss.overflow_clip_y() || ccss.overflow_clip_both();
                        const bool  clips  = ccss.overflow_x() != overflow_visible || ccss.overflow_y() != overflow_visible || clip_x || clip_y;
                        if(sv || clips)
                        {
                            const bool hidden    = ccss.overflow_x() == overflow_hidden && ccss.overflow_y() == overflow_hidden;
                            const bool clip_only = ccss.overflow_x() == overflow_visible && ccss.overflow_y() == overflow_visible;
                            // an overflow: hidden or clip box at its origin clips but doesn't move content
                            if(!holds_overlay.contains(ch.get()) || !(hidden || clip_only) ||
                               (sv && (sv->get_left() != 0_px || sv->get_top() != 0_px)))
                            {
                                continue;
                            }
                            position c = ch->get_placement(true);
                            c         += ch->get_paddings();
                            // overflow: clip on one axis leaves the other open
                            if(clip_only && !clip_x)
                            {
                                c.x     = -1000000_px;
                                c.width = 2000000_px;
                            }
                            if(clip_only && !clip_y)
                            {
                                c.y      = -1000000_px;
                                c.height = 2000000_px;
                            }
                            if(clip) c = c.intersect(*clip);
                            walk(ch, &c);
                            continue;
                        }
                        walk(ch, clip);
                    }
                };
            walk(m_root_render, nullptr);
            if(blocker)
            {
                // the lowest is always under the blocker, so each round takes at least one
                std::erase_if(found, [&](const entry& f) {
                    if(!before(f, *blocker)) return false;
                    f.ri->set_overlay_blocked(true);
                    m_overlay_blocked.push_back(f.ri);
                    return true;
                });
                continue;
            }
            for(auto& [e, clip] : lifted)
            {
                e.ri->set_promoted(true);
                m_promoted.push_back(e.ri);
                if(clip) m_promoted_clip[e.ri.get()] = *clip;
                found.push_back(std::move(e));
            }
            std::stable_sort(found.begin(), found.end(), before);
            break;
        }
        for(auto& e : found) boxes.push_back(std::move(e.ri));
        if(old_blocked.size() != m_overlay_blocked.size()) return true;
        for(size_t i = 0; i < old_blocked.size(); i++)
        {
            if(old_blocked[i] != m_overlay_blocked[i].lock().get()) return true;
        }
        if(old_promoted.size() != m_promoted.size()) return true;
        for(size_t i = 0; i < old_promoted.size(); i++)
        {
            if(old_promoted[i] != m_promoted[i].lock().get()) return true;
        }
        return false;
    }

    void document::draw_overlay_box(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const render_item* box)
    {
        if(!box || !m_root_render) return;
        // overlay boxes have no transform or effect around them
        int saved_mode = m_draw_mode;
        m_draw_mode    = draw_overlay;
        m_drawn        = true;
        {
            overlay_scope inside(*this, true);
            auto ri = const_cast<render_item*>(box)->shared_from_this();
            if(ri->css().get_position() == element_position_fixed)
            {
                ri->draw_layer(hdc, m_fixed_x, m_fixed_y, clip);
            } else
            {
                position p  = ri->get_placement(true);
                // Google Maps' menu is at left: -340px, moved in by translateX(340px) inside an overflow: hidden box:
                // clipped before the host's transform, nothing of it was left
                auto     it = m_host_effects == box ? m_promoted_clip.end() : m_promoted_clip.find(box);
                if(it != m_promoted_clip.end())
                {
                    position c  = it->second;
                    c.x        += x;
                    c.y        += y;
                    m_container->set_clip(c, border_radiuses());
                }
                ri->draw_layer(hdc, x + p.x - ri->pos().x, y + p.y - ri->pos().y, clip);
                if(it != m_promoted_clip.end()) m_container->del_clip();
            }
        }
        m_draw_mode = saved_mode;
    }

    void document::push_drawn_clip(const position& box, const border_radiuses& radius, bool keep)
    {
        m_container->set_clip(box, radius);
        m_drawn_clips.push_back({box, radius, keep});
    }

    void document::pop_drawn_clip()
    {
        m_container->del_clip();
        if(!m_drawn_clips.empty()) m_drawn_clips.pop_back();
    }

    std::vector<document::drawn_clip> document::escape_drawn_clips(int max)
    {
        std::vector<drawn_clip> out;
        while((int) out.size() < max && m_drawn_clips.size() > m_drawn_clip_base && !m_drawn_clips.back().keep)
        {
            out.insert(out.begin(), m_drawn_clips.back());
            pop_drawn_clip();
        }
        return out;
    }

    void document::restore_drawn_clips(const std::vector<drawn_clip>& clips)
    {
        for(const auto& c : clips) push_drawn_clip(c.box, c.radius, c.keep);
    }

    void document::scroll_boxes(std::vector<scroll_box>& out)
    {
        out.clear();
        if(!m_root_render) return;
        std::vector<std::pair<position, bool>> found;
        // the root and <body> scroll the viewport, not themselves
        m_root_render->collect_scroll_boxes(found, false);
        for(const auto& f : found) out.push_back({f.first, f.second});
    }

    void document::get_fixed_boxes(position::vector& fixed_boxes, bool without_overlay)
    {
        if(!without_overlay)
        {
            fixed_boxes = m_fixed_boxes;
            return;
        }
        fixed_boxes.clear();
        for(size_t i = 0; i < m_fixed_boxes.size(); i++)
        {
            bool overlay = i < m_fixed_overlay.size() && m_fixed_overlay[i];
            // kept out of the layers since this layout (overlay_boxes)
            if(overlay && i < m_fixed_items.size())
            {
                if(auto ri = m_fixed_items[i].lock()) overlay = ri->is_overlay_box();
            }
            if(!overlay) fixed_boxes.push_back(m_fixed_boxes[i]);
        }
    }

    void document::add_fixed_box(const position& pos, bool overlay, const std::shared_ptr<render_item>& ri)
    {
        m_fixed_boxes.push_back(pos);
        m_fixed_overlay.push_back(overlay);
        m_fixed_items.push_back(ri);
    }

    // includes scrollbars, minus always-present ones
    float document::viewport_unit_width() const
    {
        float w = m_media.width.value();
        if(m_media.scrollbar_width > 0_px && m_root)
        {
            int  o      = viewport_overflow();
            bool stable = m_root->css().get_scrollbar_gutter() != scrollbar_gutter_auto;
            if(o == overflow_scroll || stable) w -= m_media.scrollbar_width.value();
        }
        return w;
    }
    float document::viewport_unit_height() const
    {
        float h = m_media.height.value();
        if(m_media.scrollbar_height > 0_px && m_root && viewport_overflow() == overflow_scroll) h -= m_media.scrollbar_height.value();
        return h;
    }

    scrollbar_style document::viewport_scrollbars() const
    {
        auto styled = [](const element::ptr& el, scrollbar_style& out) {
            auto tag = std::dynamic_pointer_cast<html_tag>(el);
            if(!tag) return false;
            out = tag->scrollbars();
            // the host draws solid colors only, so an image-only thumb falls back to grey
            if(out.custom && tag->scrollbar_thumb_images() && out.thumb.alpha == 0)
            {
                out.thumb = out.thumb_hover = out.thumb_active = web_color(0x80, 0x80, 0x80, 0xa0);
            }
            return true;
        };
        scrollbar_style ret;
        if(!m_root) return ret;
        for(const auto& ch : m_root->children())
        {
            if(ch->tag() == _body_ && styled(ch, ret) && ret.custom) return ret;
        }
        styled(m_root, ret);
        return ret;
    }

    int document::viewport_overflow() const
    {
        if(!m_root) return overflow_visible;
        int v = m_root->css().get_viewport_overflow();
        if(v != overflow_visible && v >= 0) return v;
        for(const auto& ch : m_root->children())
        {
            if(ch->tag() == _body_)
            {
                int b = ch->css().get_viewport_overflow();
                if(b >= 0) return b;
            }
        }
        return overflow_visible;
    }

    // the root's value unless visible on both axes, else <body>'s
    static int viewport_overflow_axis(const element::ptr& root, bool x)
    {
        if(!root) return overflow_visible;
        const css_properties& rc = root->css();
        if(rc.get_viewport_overflow() != overflow_visible && rc.get_viewport_overflow() >= 0)
        {
            return x ? rc.get_viewport_overflow_x() : rc.get_viewport_overflow_y();
        }
        for(const auto& ch : root->children())
        {
            if(ch->tag() == _body_)
            {
                if(ch->css().get_viewport_overflow() >= 0)
                {
                    return x ? ch->css().get_viewport_overflow_x() : ch->css().get_viewport_overflow_y();
                }
            }
        }
        return overflow_visible;
    }

    int document::viewport_overflow_x() const
    {
        return viewport_overflow_axis(m_root, true);
    }

    int document::viewport_overflow_y() const
    {
        return viewport_overflow_axis(m_root, false);
    }

    void document::add_sticky(const std::shared_ptr<render_item>& ri)
    {
        for(const auto& w : m_sticky)
        {
            if(w.lock() == ri) return;
        }
        m_sticky.push_back(ri);
    }

    void document::get_sticky_boxes(position::vector& boxes, bool without_overlay, bool viewport_only)
    {
        boxes.clear();
        position vp;
        m_container->get_viewport(vp);
        // persists across layouts: a cached subtree doesn't re-render its sticky boxes
        for(auto it = m_sticky.begin(); it != m_sticky.end();)
        {
            auto ri = it->lock();
            if(!ri || ri->src_el()->get_render_item() != ri || ri->css().get_position() != element_position_sticky)
            {
                it = m_sticky.erase(it);
                continue;
            }
            ++it;
        }
        for(const auto& w : m_sticky)
        {
            auto ri = w.lock();
            if(!ri || (without_overlay && ri->is_overlay_box())) continue;
            if(viewport_only && !ri->sticks_to_viewport()) continue;
            position p = ri->get_placement();
            const pixel_t extra = 16_px;
            p.x      -= ri->get_paddings().left + ri->get_borders().left + extra + vp.left();
            p.y      -= ri->get_paddings().top + ri->get_borders().top + extra + vp.top();
            p.width  += ri->get_paddings().width() + ri->get_borders().width() + extra * 2_px;
            p.height += ri->get_paddings().height() + ri->get_borders().height() + extra * 2_px;
            boxes.push_back(p);
        }
    }

    void document::fix_tables_layout()
    {
        for(const auto& el_ptr : m_tabular_elements)
        {
            switch(el_ptr->src_el()->css().get_display())
            {
            case display_inline_table:
            case display_table:
                fix_table_children(el_ptr, display_table_row_group, "table-row-group");
                break;
            case display_table_footer_group:
            case display_table_row_group:
            case display_table_header_group:
                {
                    auto parent = el_ptr->parent();
                    if(parent)
                    {
                        if(parent->src_el()->css().get_display() != display_inline_table)
                        {
                            fix_table_parent(el_ptr, display_table, "table");
                        }
                    }
                    fix_table_children(el_ptr, display_table_row, "table-row");
                }
                break;
            case display_table_row:
                fix_table_parent(el_ptr, display_table_row_group, "table-row-group");
                fix_table_children(el_ptr, display_table_cell, "table-cell");
                break;
            case display_table_cell:
                fix_table_parent(el_ptr, display_table_row, "table-row");
                break;
            // TODO: make table layout fix for table-caption, table-column etc. elements
            case display_table_caption:
            case display_table_column:
            case display_table_column_group:
            default:
                break;
            }
        }
    }

    void document::fix_table_children(const std::shared_ptr<render_item>& el_ptr, style_display disp,
                                      const char* disp_str)
    {
        std::list<std::shared_ptr<render_item>> tmp;
        auto                                    first_iter = el_ptr->children().begin();
        auto                                    cur_iter   = el_ptr->children().begin();

        auto flush_elements = [&]() {
            element::ptr annon_tag = std::make_shared<html_tag>(el_ptr->src_el(), std::string("display:") + disp_str);
            std::shared_ptr<render_item> annon_ri;
            if(annon_tag->css().get_display() == display_table_cell)
            {
                annon_tag->set_tagName("table_cell");
                annon_ri = new_render<render_item_block>(annon_tag);
            } else if(annon_tag->css().get_display() == display_table_row)
            {
                annon_ri = new_render<render_item_table_row>(annon_tag);
            } else
            {
                annon_ri = new_render<render_item_table_part>(annon_tag);
            }
            for(const auto& el : tmp)
            {
                annon_ri->add_child(el);
            }
            add_tabular(annon_ri);
            annon_ri->parent(el_ptr);
            first_iter = el_ptr->children().insert(first_iter, annon_ri);
            cur_iter   = std::next(first_iter);
            while(cur_iter != el_ptr->children().end() && (*cur_iter)->parent() != el_ptr)
            {
                cur_iter = el_ptr->children().erase(cur_iter);
            }
            first_iter = cur_iter;
            tmp.clear();
        };

        while(cur_iter != el_ptr->children().end())
        {
            if((*cur_iter)->src_el()->css().get_display() != disp)
            {
                if(!(*cur_iter)->src_el()->is_table_skip() || !tmp.empty())
                {
                    auto child_disp = (*cur_iter)->src_el()->css().get_display();
                    if(disp != display_table_row_group ||
                       !is_one_of(child_disp, display_table_caption, display_table_column, display_table_column_group,
                                  display_table_header_group, display_table_footer_group))
                    {
                        if(tmp.empty())
                        {
                            first_iter = cur_iter;
                        }
                        tmp.push_back((*cur_iter));
                    }
                }
                cur_iter++;
            } else if(!tmp.empty())
            {
                flush_elements();
            } else
            {
                cur_iter++;
            }
        }
        if(!tmp.empty())
        {
            flush_elements();
        }
    }

    void document::fix_table_parent(const std::shared_ptr<render_item>& el_ptr, style_display disp,
                                    const char* disp_str)
    {
        auto parent = el_ptr->parent();
        if(!parent) return;

        if(parent->src_el()->css().get_display() != disp)
        {
            auto this_element = std::find_if(parent->children().begin(), parent->children().end(),
                                             [&](const std::shared_ptr<render_item>& el) { return el == el_ptr; });
            if(this_element != parent->children().end())
            {
                style_display el_disp = el_ptr->src_el()->css().get_display();
                auto          first   = this_element;
                auto          last    = this_element;
                auto          cur     = this_element;

                while(true)
                {
                    if(cur == parent->children().begin())
                    {
                        break;
                    }
                    cur--;
                    if((*cur)->src_el()->is_table_skip() || (*cur)->src_el()->css().get_display() == el_disp)
                    {
                        first = cur;
                    } else
                    {
                        break;
                    }
                }

                cur = this_element;
                while(true)
                {
                    cur++;
                    if(cur == parent->children().end())
                    {
                        break;
                    }

                    if((*cur)->src_el()->is_table_skip() || (*cur)->src_el()->css().get_display() == el_disp)
                    {
                        last = cur;
                    } else
                    {
                        break;
                    }
                }

                element::ptr annon_tag =
                    std::make_shared<html_tag>(parent->src_el(), std::string("display:") + disp_str);
                std::shared_ptr<render_item> annon_ri;
                if(annon_tag->css().get_display() == display_table ||
                   annon_tag->css().get_display() == display_inline_table)
                {
                    annon_ri = new_render<render_item_table>(annon_tag);
                } else if(annon_tag->css().get_display() == display_table_row)
                {
                    annon_ri = new_render<render_item_table_row>(annon_tag);
                } else
                {
                    annon_ri = new_render<render_item_table_part>(annon_tag);
                }
                std::for_each(first, std::next(last, 1),
                              [&annon_ri](std::shared_ptr<render_item>& el) { annon_ri->add_child(el); });
                first = parent->children().erase(first, std::next(last));
                parent->children().insert(first, annon_ri);
                add_tabular(annon_ri);
                annon_ri->parent(parent);
            }
        }
    }
} // namespace yurba::html
