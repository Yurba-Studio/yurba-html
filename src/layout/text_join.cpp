// Line items: after layout, a line's run of word and space items of one text node becomes one render_text that
// keeps what each piece was (text_line_piece). A long article has an item per word and per space while it is laid
// out, some 400 bytes each with its line box entry; joined, a line takes one item and ~28 bytes per piece. Layout
// never sees a joined item: split_text restores the pieces, their places and the line boxes first.
#include "render_inline_context.h"
#include "document.h"
#include "el_text.h"
#include "render_inline.h"

#include <algorithm>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace yurba::html
{
    std::shared_ptr<render_text> render_text::new_piece(std::shared_ptr<element> src_el)
    {
        scratch_scope scratch;
        auto          t = new_render<render_text>(std::move(src_el));
        t->m_scratch    = true;
        return t;
    }

    namespace
    {
        // a piece no layout state outlives: no glue, no hyphen, not cut for overflow, no line-clamp mark
        render_text* joinable(render_item* ri)
        {
            auto* t = ri ? ri->as_text() : nullptr;
            if(!t || !t->has_piece() || t->line_pieces() || t->m_overflow_split || t->m_frag_flags != 0 ||
               !t->glue_next().empty() || t->m_clamp_hidden || t->m_clamp_ellipsis)
            {
                return nullptr;
            }
            if(t->is_fragment() && (t->m_frag_begin < t->m_piece_begin || t->m_frag_end > t->m_piece_end ||
                                    t->m_frag_begin - t->m_piece_begin > 0xFFFF || t->m_piece_end - t->m_frag_end > 0xFFFF))
            {
                return nullptr;
            }
            return t->m_piece_end <= 0xFFFFFFFFu ? t : nullptr;
        }

        bool same_parent(const std::weak_ptr<render_item>& a, const std::weak_ptr<render_item>& b)
        {
            return !a.owner_before(b) && !b.owner_before(a);
        }

        void unite_box(position& to, bool& have, const position& box)
        {
            if(box.width <= 0_px || box.height <= 0_px) return;
            if(!have)
            {
                to   = box;
                have = true;
                return;
            }
            const pixel_t r = std::max(to.right(), box.right()), b = std::max(to.bottom(), box.bottom());
            to.x            = std::min(to.x, box.x);
            to.y            = std::min(to.y, box.y);
            to.width        = r - to.x;
            to.height       = b - to.y;
        }

        bool joining_enabled()
        {
            static const bool off = [] {
                const char* v = getenv("YURBA_HTML_JOIN_TEXT");
                return v && *v == '0';
            }();
            return !off;
        }
    } // namespace

    void render_item_inline_context::split_for_layout(bool lines)
    {
        const uint32_t now = document::join_clock_ms();
        if(m_text_joined) m_settle_ms = now - m_joined_ms < m_settle_ms * 8 ? std::min(m_settle_ms * 2, 64000u) : 1000;
        split_text(lines);
        m_laid_out_ms = now;
        if(!m_join_queued && joining_enabled())
        {
            m_join_queued = true;
            src_el()->get_document()->queue_text_join(shared_from_this());
        }
    }

    void render_item_inline_context::join_text()
    {
        m_join_queued = false;
        m_joined_ms   = document::join_clock_ms();
        if(m_line_boxes.empty() || fx().m_vertical != 0 || fx().m_in_vertical) return;
        // line-clamp marks pieces after this context's layout
        for(render_item* p = this; p; p = p->m_parent.lock().get())
        {
            if(p->css().get_line_clamp() != 0) return;
            if(p != this && p->src_el()->is_block_formatting_context()) break;
        }

        // collapsed spaces some line still has an entry for
        std::unordered_set<const render_item*> skipped_on_line;
        for(auto& lb : m_line_boxes)
        {
            for(const auto& lbi : lb->m_items)
            {
                const auto& r = lbi->get_el();
                if(r && r->m_skip && r->m_text_leaf) skipped_on_line.insert(r.get());
            }
        }

        using child_list = std::list<std::shared_ptr<render_item>>;
        // the parents whose children change, with where the next run's search starts
        struct holder
        {
            render_item*         ri;
            child_list::iterator at;
            size_t               sig;
        };
        std::vector<holder> holders;
        // pieces that leave the tree stay alive until the elements' item lists are rebuilt
        std::vector<std::shared_ptr<render_item>>                      gone;
        // joined piece -> its line item if it was the first, else none
        std::unordered_map<const render_item*, std::shared_ptr<render_item>> replaced;
        std::vector<element*>                                         texts;

        std::vector<render_item*>    members;
        std::vector<text_line_piece> pieces;
        for(auto& lb : m_line_boxes)
        {
            if(lb->m_reordered) continue;
            auto& items = lb->m_items;
            auto  it    = items.begin();
            while(it != items.end())
            {
                const auto& first_ri = (*it)->get_el();
                render_text* first   = (*it)->get_type() == line_box_item::type_text_part && first_ri->m_text_leaf
                                           ? joinable(first_ri.get())
                                           : nullptr;
                if(!first || first_ri->m_skip)
                {
                    ++it;
                    continue;
                }
                // the run on this line: one text's pieces, one parent, one height
                auto run_end = std::next(it);
                while(run_end != items.end())
                {
                    const auto& r = (*run_end)->get_el();
                    if((*run_end)->get_type() != line_box_item::type_text_part || r->m_element != first->m_element ||
                       !same_parent(r->m_parent, first->m_parent) || r->m_pos.y != first->m_pos.y ||
                       r->m_pos.height != first->m_pos.height || r->m_skip || !joinable(r.get()))
                    {
                        break;
                    }
                    ++run_end;
                }
                auto parent = first->m_parent.lock();
                // one piece alone gains nothing, unless its pages are to empty
                if(!parent || (std::next(it) == run_end && !first->m_scratch))
                {
                    it = run_end;
                    continue;
                }
                holder* h = nullptr;
                for(auto& c : holders)
                {
                    if(c.ri == parent.get()) h = &c;
                }
                if(!h)
                {
                    holders.push_back({parent.get(), parent->m_children.begin(), parent->dmg_children_sig(nullptr)});
                    h = &holders.back();
                }
                auto& kids = parent->m_children;
                auto  ci   = h->at;
                while(ci != kids.end() && ci->get() != first) ++ci;
                if(ci == kids.end())
                {
                    // not after the last run of this parent: search it whole
                    ci = std::find_if(kids.begin(), kids.end(), [&](const std::shared_ptr<render_item>& k) { return k.get() == first; });
                    if(ci == kids.end())
                    {
                        it = run_end;
                        continue;
                    }
                }
                // the run's pieces in the parent's children, with the collapsed spaces between and after them
                // and the collapsed spaces of the text before it that no line has
                while(ci != kids.begin())
                {
                    render_item* c = std::prev(ci)->get();
                    if(!c->m_skip || c->m_element != first->m_element || !same_parent(c->m_parent, first->m_parent) ||
                       !joinable(c) || skipped_on_line.contains(c))
                    {
                        break;
                    }
                    --ci;
                }
                const auto from = ci;
                auto       li   = it;
                members.clear();
                pieces.clear();
                uint_ptr font = 0;
                while(ci != kids.end())
                {
                    render_item* c = ci->get();
                    render_text* t = nullptr;
                    bool         on_line = false;
                    if(li != run_end && c == (*li)->get_el().get())
                    {
                        t       = c->as_text();
                        on_line = true;
                        ++li;
                    } else if(c->m_skip && c->m_element == first->m_element && same_parent(c->m_parent, first->m_parent))
                    {
                        t = joinable(c);
                        if(!t) break;
                        if(skipped_on_line.contains(c))
                        {
                            // the line keeps it at its end: its entry goes with the run
                            if(li == items.end() || (*li)->get_el().get() != c) break;
                            on_line = true;
                            run_end = ++li;
                        }
                    } else
                    {
                        break;
                    }
                    text_line_piece p;
                    p.lbi   = on_line;
                    p.part  = t->is_fragment();
                    p.begin = static_cast<uint32_t>(p.part ? t->m_frag_begin : t->m_piece_begin);
                    p.end   = static_cast<uint32_t>(p.part ? t->m_frag_end : t->m_piece_end);
                    if(p.part)
                    {
                        p.word_back  = static_cast<uint16_t>(t->m_frag_begin - t->m_piece_begin);
                        p.word_ahead = static_cast<uint16_t>(t->m_piece_end - t->m_frag_end);
                    }
                    p.x    = c->m_pos.x;
                    p.width = c->m_pos.width;
                    p.kind = t->m_piece;
                    p.skip = c->m_skip;
                    if(!p.part && t->m_piece_font)
                    {
                        if(!font) font = t->m_piece_font;
                        if(t->m_piece_font == font) p.measured = t->m_piece_width;
                    }
                    pieces.push_back(p);
                    members.push_back(c);
                    ++ci;
                }
                if(li == it || pieces.size() < (first->m_scratch ? 1u : 2u))
                {
                    it = li == it ? std::next(it) : li;
                    h->at = ci;
                    continue;
                }

                auto line = new_render<render_text>(first->m_element);
                render_item::s_created.fetch_sub(1, std::memory_order_relaxed); // never positioned
                line->m_parent     = first->m_parent;
                line->m_piece      = render_text::piece_word;
                line->m_piece_font = font;
                // the box spans the pieces on the line; the item's text ends where the line's does
                position box;
                bool     have_box = false, have_ink = false, valid = true, dirty = false, restyled = false;
                unsigned epoch    = 0;
                position ink;
                size_t   last_begin = 0, last_end = 0;
                bool     begun      = false;
                for(size_t i = 0; i < members.size(); i++)
                {
                    render_item* c = members[i];
                    if(pieces[i].skip) continue;
                    position b = c->m_pos;
                    if(!have_box)
                    {
                        box      = b;
                        have_box = true;
                    } else
                    {
                        const pixel_t r = std::max(box.right(), b.right());
                        box.width       = r - box.x;
                    }
                    if(!begun) line->m_piece_begin = pieces[i].begin;
                    begun      = true;
                    last_begin = pieces[i].begin;
                    last_end   = pieces[i].end;
                    if(c->m_dmg_epoch == 0 || (epoch && c->m_dmg_epoch != epoch)) valid = false;
                    epoch = c->m_dmg_epoch;
                    if(!c->m_dmg_hidden) unite_box(ink, have_ink, c->m_dmg_self);
                    dirty    = dirty || c->m_dmg_dirty;
                    restyled = restyled || c->m_dmg_restyled;
                }
                (void) last_begin;
                line->m_piece_end = last_end;
                line->m_pos       = box;
                line->set_line_pieces(std::move(pieces));
                pieces = {};
                // what the pieces painted, so the damage check finds nothing moved
                line->m_dmg_epoch     = valid ? epoch : 0;
                line->m_dmg_self      = have_ink ? ink : position();
                line->m_dmg_in_fixed  = first->m_dmg_in_fixed;
                line->m_dmg_hidden    = first->m_dmg_hidden;
                line->m_dmg_dirty     = dirty;
                line->m_dmg_restyled  = restyled;

                for(auto k = from; k != ci; ++k)
                {
                    replaced[k->get()] = k->get() == first ? line : nullptr;
                    gone.push_back(*k);
                }
                auto next = kids.erase(from, ci);
                kids.insert(next, line);
                h->at = next;
                if(texts.empty() || texts.back() != first->m_element.get()) texts.push_back(first->m_element.get());

                (*it)->m_element = line;
                it               = items.erase(std::next(it), li);
                m_text_joined    = true;
            }
        }
        if(gone.empty()) return;
        // the elements' item lists: a line item where its first piece was
        std::sort(texts.begin(), texts.end());
        texts.erase(std::unique(texts.begin(), texts.end()), texts.end());
        for(element* el : texts)
        {
            std::vector<std::weak_ptr<render_item>> now;
            now.reserve(el->m_renders.size());
            for(const auto& w : el->m_renders)
            {
                auto ri = w.lock();
                if(!ri) continue;
                auto f = replaced.find(ri.get());
                if(f == replaced.end()) now.push_back(w);
                else if(f->second) now.push_back(f->second);
            }
            el->m_renders.swap(now);
        }
        // the damage check saw the pieces; it finds the same children unless something else changed
        for(auto& h : holders)
        {
            if(h.ri->bx().m_dmg_children == h.sig) h.ri->bx_set(&box_part::m_dmg_children, h.ri->dmg_children_sig(nullptr));
        }
    }
    void render_item_inline_context::split_text(bool lines)
    {
        if(!m_text_joined) return;
        m_text_joined = false;
        using lbi_list = std::list<std::unique_ptr<line_box_item>>;
        // where each line item is on its line
        std::unordered_map<const render_item*, std::pair<lbi_list*, lbi_list::iterator>> on_line;
        if(!lines) m_line_boxes.clear();
        for(auto& lb : m_line_boxes)
        {
            auto& items = lb->m_items;
            for(auto it = items.begin(); it != items.end(); ++it)
            {
                const auto& r = (*it)->get_el();
                if(r && r->m_text_leaf && r->as_text()->line_pieces()) on_line[r.get()] = {&items, it};
            }
        }
        // line item -> its pieces, for the elements' item lists
        std::unordered_map<const render_item*, std::vector<std::shared_ptr<render_item>>> restored;
        std::vector<std::shared_ptr<render_item>> gone;
        std::vector<element*>                     texts;
        std::vector<std::shared_ptr<render_item>> made;

        std::function<void(render_item*)> walk = [&](render_item* holder) {
            size_t sig     = 0;
            bool   changed = false;
            auto&        kids    = holder->m_children;
            for(auto ci = kids.begin(); ci != kids.end();)
            {
                render_item* c = ci->get();
                if(!c->m_text_leaf)
                {
                    if(dynamic_cast<render_item_inline*>(c)) walk(c);
                    ++ci;
                    continue;
                }
                auto*       line   = c->as_text();
                const auto* pieces = line ? line->line_pieces() : nullptr;
                if(!pieces)
                {
                    ++ci;
                    continue;
                }
                if(!changed) sig = holder->dmg_children_sig(nullptr);
                changed             = true;
                const pixel_t dx    = line->m_pos.x - line->line_base_x();
                const position self = line->m_dmg_self;
                made.clear();
                // as el_text::add_render_items: white space alone is often on no line after the next layout
                const bool scratch = !line->m_element->is_white_space();
                for(const auto& p : *pieces)
                {
                    auto t = scratch ? render_text::new_piece(line->m_element) : new_render<render_text>(line->m_element);
                    render_item::s_created.fetch_sub(1, std::memory_order_relaxed); // never positioned
                    t->m_parent = line->m_parent;
                    t->m_piece  = static_cast<render_text::piece_kind>(p.kind);
                    if(p.part)
                    {
                        t->m_frag_begin  = p.begin;
                        t->m_frag_end    = p.end;
                        t->m_piece_begin = p.begin - p.word_back;
                        t->m_piece_end   = p.end + p.word_ahead;
                    } else
                    {
                        t->m_piece_begin = p.begin;
                        t->m_piece_end   = p.end;
                        if(p.measured >= 0 && line->m_piece_font)
                        {
                            t->m_piece_width = pixel_t(p.measured);
                            t->m_piece_font  = line->m_piece_font;
                        }
                    }
                    t->m_pos  = position(pixel_t(p.x) + dx, line->m_pos.y, pixel_t(p.width), line->m_pos.height);
                    t->m_skip = p.skip;
                    if(!p.skip)
                    {
                        // what it painted: its part of the line item's area
                        t->m_dmg_epoch    = line->m_dmg_epoch;
                        t->m_dmg_in_fixed = line->m_dmg_in_fixed;
                        t->m_dmg_hidden   = line->m_dmg_hidden;
                        t->m_dmg_dirty    = line->m_dmg_dirty;
                        t->m_dmg_restyled = line->m_dmg_restyled;
                        if(self.width > 0_px && self.height > 0_px)
                        {
                            position own = self;
                            own.x       += pixel_t(p.x) - line->line_base_x();
                            own.width   -= line->m_pos.width - pixel_t(p.width);
                            t->m_dmg_self = own;
                        }
                    }
                    made.push_back(t);
                }
                // the line box gets an entry per piece on it again
                auto at = on_line.find(c);
                if(at != on_line.end())
                {
                    lbi_list& items = *at->second.first;
                    auto      li    = at->second.second;
                    const int logical = (*li)->m_logical;
                    bool      first   = true;
                    auto      after   = std::next(li);
                    for(size_t i = 0; i < made.size(); i++)
                    {
                        if(!(*pieces)[i].lbi) continue;
                        const auto& t = made[i];
                        if(first)
                        {
                            (*li)->m_element = t;
                            first            = false;
                            continue;
                        }
                        auto lbi       = std::make_unique<line_box_item>(t);
                        lbi->m_logical = logical;
                        items.insert(after, std::move(lbi));
                    }
                }
                gone.push_back(*ci);
                if(texts.empty() || texts.back() != line->m_element.get()) texts.push_back(line->m_element.get());
                auto next = kids.erase(ci);
                kids.insert(next, made.begin(), made.end());
                restored[c] = made;
                ci          = next;
            }
            if(changed && holder->bx().m_dmg_children == sig) holder->bx_set(&box_part::m_dmg_children, holder->dmg_children_sig(nullptr));
        };
        walk(this);
        if(gone.empty()) return;
        std::sort(texts.begin(), texts.end());
        texts.erase(std::unique(texts.begin(), texts.end()), texts.end());
        for(element* el : texts)
        {
            std::vector<std::weak_ptr<render_item>> now;
            now.reserve(el->m_renders.size() * 4);
            for(const auto& w : el->m_renders)
            {
                auto ri = w.lock();
                if(!ri) continue;
                auto f = restored.find(ri.get());
                if(f == restored.end()) now.push_back(w);
                else
                {
                    for(const auto& t : f->second) now.push_back(t);
                }
            }
            el->m_renders.swap(now);
        }
    }
} // namespace yurba::html
