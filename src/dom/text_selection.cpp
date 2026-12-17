#include "html.h"
#include "document.h"
#include "document_container.h"
#include "el_control.h"
#include "el_text.h"
#include "render_item.h"
#include "render_inline.h"
#include "css_transform.h"
#include "utf8_strings.h"
#include <algorithm>
#include <cwctype>
#include <unordered_map>

namespace yurba::html
{
    namespace
    {
        // not in the DOM: the caret doesn't stop at them
        bool generated(const element::ptr& el)
        {
            return el->tag() == __tag_before_ || el->tag() == __tag_after_;
        }

        struct text_run
        {
            element::ptr el;
            std::string  text;
            position     pos;
            uint_ptr     font;
            size_t       base  = 0;     // byte offset within the node's text
            bool         space = false;
            // the ancestors' transforms; pos and text measuring stay untransformed
            transform_matrix xform;
            bool             transformed = false;
        };

        position map_rect(const transform_matrix& m, const position& p)
        {
            const double cx[4] = {(double) (float) p.x, (double) (float) p.right(), (double) (float) p.x,
                                  (double) (float) p.right()};
            const double cy[4] = {(double) (float) p.y, (double) (float) p.y, (double) (float) p.bottom(),
                                  (double) (float) p.bottom()};
            double       xs[4], ys[4];
            for(int i = 0; i < 4; i++)
            {
                xs[i] = m.a * cx[i] + m.c * cy[i] + m.e;
                ys[i] = m.b * cx[i] + m.d * cy[i] + m.f;
            }
            double x0 = *std::min_element(xs, xs + 4), x1 = *std::max_element(xs, xs + 4);
            double y0 = *std::min_element(ys, ys + 4), y1 = *std::max_element(ys, ys + 4);
            return position(pixel_t((float) x0), pixel_t((float) y0), pixel_t((float) (x1 - x0)), pixel_t((float) (y1 - y0)));
        }

        position run_box(const text_run& run)
        {
            return run.transformed ? map_rect(run.xform, run.pos) : run.pos;
        }

        position run_box(const text_run& run, const position& box)
        {
            return run.transformed ? map_rect(run.xform, box) : box;
        }

        // false for a degenerate transform
        bool unmap_point(const transform_matrix& m, pixel_t& x, pixel_t& y)
        {
            double det = m.a * m.d - m.b * m.c;
            if(std::abs(det) < 1e-9) return false;
            double px = (double) (float) x - m.e, py = (double) (float) y - m.f;
            x = pixel_t((float) ((m.d * px - m.c * py) / det));
            y = pixel_t((float) ((-m.b * px + m.a * py) / det));
            return true;
        }

        // An element's effect on the runs inside it; false: none are collected. An overflow clip goes to clip_box and
        // clip points to it.
        bool enter_element(const element::ptr& el, position& clip_box, const position*& clip, bool& visible,
                           transform_matrix& xform, bool& transformed, bool all)
        {
            if(el->is_comment()) return false;
            if(dynamic_cast<el_control*>(el.get())) return false;
            const auto& css = el->css();
            if(css.get_display() == display_none) return false;
            if(css.get_opacity() <= 0) return false;
            if(!all && css.get_user_select() == user_select_none) return false;
            visible = css.get_visibility() == visibility_visible;
            if(css.get_overflow() != overflow_visible)
            {
                if(auto ri = el->get_render_item())
                {
                    position    p   = ri->get_placement();
                    const auto& pad = ri->get_paddings();
                    position    box(p.x - pad.left, p.y - pad.top, p.width + pad.width(), p.height + pad.height());
                    if(clip) box = box.intersect(*clip);
                    clip_box = box;
                    clip     = &clip_box;
                }
            }
            // transform doesn't apply to a non-replaced inline box
            const css_transform& tr = css.get_transform();
            if(!tr.empty() && css.get_display() != display_inline)
            {
                if(auto ri = el->get_render_item())
                {
                    position box = ri->border_box_placement();
                    double   ox = (double) (float) (box.x + css.get_transform_origin_x().calc_percent(box.width));
                    double   oy = (double) (float) (box.y + css.get_transform_origin_y().calc_percent(box.height));
                    xform = xform * (transform_matrix::translate(ox, oy) * transform_to_matrix(tr, box.width, box.height) *
                                     transform_matrix::translate(-ox, -oy));
                    transformed = true;
                }
            }
            return true;
        }

        // all: include user-select: none text
        void collect_runs(const element::ptr& el, std::vector<text_run>& runs, const position* clip, bool visible,
                          const transform_matrix& xform, bool transformed, bool all = false)
        {
            if(!el) return;
            if(el->is_text())
            {
                if(!visible) return;
                auto ri = el->get_render_item();
                if(!ri) return;
                auto parent = el->parent();
                if(!parent) return;
                text_run run;
                run.el = el;
                el->get_text(run.text);
                if(run.text.empty()) return;
                run.font = parent->css().get_font();
                auto* first = ri->as_text();
                if(ri->text_fragment() || (first && first->has_piece()))
                {
                    // overflow-wrap fragments come last, hence the sort
                    const std::string     all = run.text;
                    std::vector<text_run> parts;
                    for(const auto& weak : el->render_items())
                    {
                        auto  fri = weak.lock();
                        auto* t   = fri ? fri->as_text() : nullptr;
                        if(!t || fri->skip()) continue;
                        if(const auto* pieces = t->line_pieces())
                        {
                            // a line item: a run per piece, as its own item gave
                            for(const auto& p : *pieces)
                            {
                                if(p.skip || p.begin >= all.size()) continue;
                                text_run part;
                                part.el          = el;
                                part.font        = run.font;
                                part.base        = p.begin;
                                part.text        = all.substr(p.begin, std::min<size_t>(p.end, all.size()) - p.begin);
                                part.pos         = fri->placement_of(t->line_piece_pos(p));
                                part.space       = p.kind != render_text::piece_word;
                                part.xform       = xform;
                                part.transformed = transformed;
                                if(part.pos.width <= 0_px && part.text != " ") continue;
                                if(clip && !part.pos.does_intersect(clip)) continue;
                                parts.push_back(std::move(part));
                            }
                            continue;
                        }
                        size_t b = t->is_fragment() ? t->m_frag_begin : t->has_piece() ? t->m_piece_begin : 0;
                        size_t e = t->is_fragment() ? t->m_frag_end : t->has_piece() ? t->m_piece_end : all.size();
                        if(b >= all.size()) continue;
                        text_run part;
                        part.el    = el;
                        part.font  = run.font;
                        part.base  = b;
                        part.text  = all.substr(b, std::min(e, all.size()) - b);
                        part.pos   = fri->get_placement();
                        part.space = fri->is_space();
                        part.xform = xform;
                        part.transformed = transformed;
                        if(t->is_fragment() && (t->m_frag_flags & render_text::frag_show_hyphen) && !(t->m_frag_flags & render_text::frag_hyphen_outside)) part.pos.width -= t->m_hyphen_width;
                        if(part.pos.width <= 0_px && part.text != " ") continue;
                        if(clip && !part.pos.does_intersect(clip)) continue;
                        parts.push_back(std::move(part));
                    }
                    std::stable_sort(parts.begin(), parts.end(), [](const text_run& a, const text_run& b) { return a.base < b.base; });
                    for(auto& part : parts) runs.push_back(std::move(part));
                    return;
                }
                run.space = el->is_space();
                run.pos   = ri->get_placement();
                run.xform = xform;
                run.transformed = transformed;
                if(run.pos.width <= 0_px && run.text != " ") return;
                if(clip && !run.pos.does_intersect(clip)) return;
                runs.push_back(std::move(run));
                return;
            }
            position         box;
            transform_matrix child_xform       = xform;
            bool             child_transformed = transformed;
            if(!enter_element(el, box, clip, visible, child_xform, child_transformed, all)) return;
            for(const auto& child : el->children()) collect_runs(child, runs, clip, visible, child_xform, child_transformed, all);
        }

        void collect_runs(const element::ptr& el, std::vector<text_run>& runs)
        {
            collect_runs(el, runs, nullptr, true, transform_matrix(), false);
        }

        pixel_t width_of(document_container* container, const text_run& run, size_t bytes)
        {
            if(bytes == 0) return 0;
            if(bytes >= run.text.size()) return run.pos.width;
            return container->text_width(run.text.substr(0, bytes).c_str(), run.font);
        }

        size_t locate(const std::vector<text_run>& runs, size_t first, size_t offset)
        {
            size_t i = first;
            while(i + 1 < runs.size() && runs[i + 1].el == runs[i].el && offset >= runs[i + 1].base) i++;
            return i;
        }

        size_t run_index(const std::vector<text_run>& runs, const element::ptr& el, size_t offset)
        {
            for(size_t i = 0; i < runs.size(); i++)
            {
                if(runs[i].el == el) return locate(runs, i, offset);
            }
            return (size_t) -1;
        }

        bool order_range(const std::vector<text_run>& runs, const text_range& range, size_t& from, size_t& from_off,
                         size_t& to, size_t& to_off)
        {
            if(range.empty()) return false;
            from = run_index(runs, range.start_el, range.start);
            to   = run_index(runs, range.end_el, range.end);
            if(from == (size_t) -1 || to == (size_t) -1) return false;
            from_off = range.start - std::min(range.start, runs[from].base);
            to_off   = range.end - std::min(range.end, runs[to].base);
            if(from > to || (from == to && from_off > to_off))
            {
                std::swap(from, to);
                std::swap(from_off, to_off);
            }
            return true;
        }

        size_t next_char_of(const std::string& s, size_t pos)
        {
            if(pos >= s.size()) return s.size();
            pos++;
            while(pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) pos++;
            return pos;
        }

        size_t prev_char_of(const std::string& s, size_t pos)
        {
            if(pos == 0) return 0;
            pos--;
            while(pos > 0 && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) pos--;
            return pos;
        }

        char32_t char_at(const std::string& s, size_t pos)
        {
            const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + pos;
            const size_t left = s.size() - pos;
            if(left == 0) return 0;
            if(p[0] < 0x80) return p[0];
            if((p[0] & 0xE0) == 0xC0 && left >= 2) return ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
            if((p[0] & 0xF0) == 0xE0 && left >= 3) return ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            if(left >= 4) return ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
            return p[0];
        }

        // 0: space, 1: a word's character, 2: punctuation
        int char_class(char32_t c)
        {
            if(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0xA0 || c == 0x2009 || c == 0x200A || c == 0x202F ||
               c == 0x3000)
                return 0;
            if(c < 0x80) return (isalnum(static_cast<int>(c)) || c == '_') ? 1 : 2;
            switch(c)
            {
            case 0xAB: case 0xBB: case 0x2013: case 0x2014: case 0x2018: case 0x2019: case 0x201A: case 0x201C:
            case 0x201D: case 0x201E: case 0x2026: case 0x2039: case 0x203A: case 0x3001: case 0x3002: case 0xFF0C:
            case 0xFF01: case 0xFF1F:
                return 2;
            default:
                return 1;
            }
        }

        // The word at pos as a double click picks it (ICU-like): letters and digits with an apostrophe between
        // letters ("don't") or a point or comma between digits ("3.14"); spaces after it go with it, as Chrome on
        // Windows selects them. On a space or punctuation: the run of them.
        void word_at(const std::string& s, size_t pos, size_t& a, size_t& b)
        {
            a = b = pos;
            if(pos >= s.size()) return;
            const int cls = char_class(char_at(s, pos));
            auto joins = [&](size_t at) {
                // a joiner inside a word: an apostrophe between word characters, a point or comma between digits
                char32_t c = char_at(s, at);
                if(c != '\'' && c != 0x2019 && c != '.' && c != ',') return false;
                if(at == 0) return false;
                size_t   n = next_char_of(s, at);
                if(n >= s.size()) return false;
                char32_t l = char_at(s, prev_char_of(s, at)), r = char_at(s, n);
                if(c == '.' || c == ',') return l < 0x80 && r < 0x80 && isdigit(static_cast<int>(l)) && isdigit(static_cast<int>(r));
                return char_class(l) == 1 && char_class(r) == 1;
            };
            auto same = [&](size_t at) {
                const int c = char_class(char_at(s, at));
                return c == cls || (cls == 1 && joins(at));
            };
            while(a > 0)
            {
                size_t p = prev_char_of(s, a);
                if(!same(p)) break;
                a = p;
            }
            while(b < s.size() && same(b)) b = next_char_of(s, b);
            if(cls == 1)
            {
                while(b < s.size() && char_class(char_at(s, b)) == 0) b = next_char_of(s, b);
            }
        }

        bool same_line(const position& a, const position& b)
        {
            return a.y < b.bottom() && b.y < a.bottom();
        }

        using run_map = std::unordered_map<const element*, size_t>;

        run_map make_run_map(const std::vector<text_run>& runs)
        {
            run_map map;
            map.reserve(runs.size());
            // emplace keeps each node's first run
            for(size_t i = 0; i < runs.size(); i++) map.emplace(runs[i].el.get(), i);
            return map;
        }

        // index null: linear search; with a clip, a range with no runs inside it gets no boxes
        void runs_range_rects(document_container* container, const std::vector<text_run>& runs, const run_map* index,
                              const text_range& range, position::vector& rects, const position* clip = nullptr,
                              bool vertical_only = false)
        {
            rects.clear();
            size_t from, from_off, to, to_off;
            if(index)
            {
                if(range.empty()) return;
                auto fi = index->find(range.start_el.get());
                auto ti = index->find(range.end_el.get());
                if(fi == index->end() || ti == index->end()) return;
                from     = locate(runs, fi->second, range.start);
                to       = locate(runs, ti->second, range.end);
                from_off = range.start - std::min(range.start, runs[from].base);
                to_off   = range.end - std::min(range.end, runs[to].base);
                if(from > to || (from == to && from_off > to_off))
                {
                    std::swap(from, to);
                    std::swap(from_off, to_off);
                }
            } else if(!order_range(runs, range, from, from_off, to, to_off))
            {
                return;
            }
            if(clip)
            {
                bool visible = false;
                for(size_t i = from; i <= to && !visible; i++) visible = run_box(runs[i]).does_intersect(clip);
                if(!visible) return;
            }
            const element* last_el = nullptr;
            for(size_t i = from; i <= to; i++)
            {
                const text_run& run = runs[i];
                size_t a = i == from ? from_off : 0;
                size_t b = i == to ? to_off : run.text.size();
                if(a >= b && !(i == from && i == to)) continue;
                if(vertical_only)
                {
                    auto parent = run.el->parent();
                    if(!parent || parent->css().vertical_direction() == 0) continue;
                }
                // no highlight for a lone space at a line end
                if(run.space && (rects.empty() || !same_line(rects.back(), run_box(run)))) continue;
                pixel_t x1 = width_of(container, run, a);
                pixel_t x2 = width_of(container, run, b);
                position rc = run_box(run, position(run.pos.x + x1, run.pos.y, x2 - x1, run.pos.height));
                // one text has a rect per line, as Chrome's text box: text-align: justify puts gaps between its words
                const bool same_text = last_el == run.el.get();
                last_el              = run.el.get();
                if(!rects.empty() && same_line(rects.back(), rc) && rc.x >= rects.back().x - 1 &&
                   (same_text || rc.x <= rects.back().right() + 2))
                {
                    pixel_t top = std::min(rects.back().y, rc.y), bottom = std::max(rects.back().bottom(), rc.bottom());
                    rects.back().width  = std::max(rects.back().right(), rc.right()) - rects.back().x;
                    rects.back().y      = top;
                    rects.back().height = bottom - top;
                } else
                {
                    rects.push_back(rc);
                }
            }
        }

        // false when the node has no run on the page
        bool text_caret(document_container* container, const element::ptr& el, size_t offset, position& rc)
        {
            std::vector<text_run> runs;
            collect_runs(el->parent() ? el->parent() : el, runs);
            size_t i = run_index(runs, el, offset);
            if(i == (size_t) -1) return false;
            const text_run& run = runs[i];
            size_t local = offset - std::min(offset, run.base);
            // past this run's end, where the node continues on the next line
            if(local >= run.text.size() && i + 1 < runs.size() && runs[i + 1].el == el && offset >= runs[i + 1].base)
            {
                const text_run& next = runs[i + 1];
                rc = run_box(next, position(next.pos.x, next.pos.y, 1, next.pos.height));
                return true;
            }
            pixel_t x = run.pos.x + width_of(container, run, std::min(local, run.text.size()));
            rc        = run_box(run, position(x, run.pos.y, 1, run.pos.height));
            return true;
        }

        char32_t fold_case(char32_t ch)
        {
            // wint_t is 16-bit on Windows
            return ch < 0x10000 ? (char32_t) towlower((wint_t) ch) : ch;
        }
    } // namespace

    bool document::text_position_at(pixel_t x, pixel_t y, element::ptr& el, size_t& offset, const element::ptr& within) const
    {
        std::vector<text_run> runs;
        collect_runs(within ? within : m_root, runs);
        const text_run* best = nullptr;
        pixel_t best_dy = 0, best_dx = 0;
        for(const auto& run : runs)
        {
            const position box = run_box(run);
            pixel_t dy = y < box.y ? box.y - y : (y >= box.bottom() ? y - box.bottom() + 1 : 0_px);
            pixel_t dx = x < box.x ? box.x - x : (x > box.right() ? x - box.right() : 0_px);
            if(!best || dy < best_dy || (dy == best_dy && dx < best_dx))
            {
                best    = &run;
                best_dy = dy;
                best_dx = dx;
            }
        }
        if(!best) return false;
        el     = best->el;
        offset = 0;
        pixel_t prev = 0;
        pixel_t local_x = x, local_y = y;
        if(best->transformed) unmap_point(best->xform, local_x, local_y);
        const std::string& t = best->text;
        while(offset < t.size())
        {
            size_t  next = next_char_of(t, offset);
            pixel_t w    = width_of(m_container, *best, next);
            if(local_x < best->pos.x + (prev + w) / 2) break;
            prev   = w;
            offset = next;
        }
        offset += best->base;
        return true;
    }

    bool document::caret_rect(const element::ptr& el, size_t offset, position& rc) const
    {
        if(!el) return false;
        if(el->is_text())
        {
            if(text_caret(m_container, el, offset, rc)) return true;
            auto parent = el->parent();
            if(!parent) return false;
            size_t index = 0;
            for(const auto& c : parent->children())
            {
                if(c == el) break;
                index++;
            }
            return caret_rect(parent, index, rc);
        }
        const auto& kids = el->children();
        // ::before is skipped: an editor's placeholder is often a ::before float
        if(offset > 0 && offset <= kids.size())
        {
            auto prev = *std::next(kids.begin(), (ptrdiff_t) offset - 1);
            std::string t;
            if(prev->is_text()) prev->get_text(t);
            if(prev->is_text() && !t.empty() && caret_rect(prev, t.size(), rc)) return true;
            if(!prev->is_text() && prev->tag() != _br_ && !generated(prev))
            {
                if(auto ri = prev->get_render_item())
                {
                    position p = ri->get_placement();
                    rc         = position(p.right(), p.y, 1, p.height);
                    return true;
                }
            }
        }
        if(offset < kids.size())
        {
            auto child = *std::next(kids.begin(), (ptrdiff_t) offset);
            // not caret_rect: a text node without a box would recurse back here
            if(child->is_text() && text_caret(m_container, child, 0, rc)) return true;
            if(generated(child) && offset + 1 < kids.size()) return caret_rect(el, offset + 1, rc);
            if(auto ri = generated(child) ? nullptr : child->get_render_item())
            {
                position p = ri->get_placement();
                pixel_t  h = el->css().line_height().computed_value;
                rc         = position(p.x, p.y, 1, child->tag() == _br_ ? std::max(h, p.height) : p.height);
                if(rc.height <= 0_px) rc.height = h > 0_px ? h : el->css().get_font_size() * 1.2f;
                return true;
            }
        }
        auto ri = el->get_render_item();
        if(!ri) return false;
        position p = ri->get_placement();
        pixel_t  h = el->css().line_height().computed_value;
        if(h <= 0_px) h = el->css().get_font_size() * 1.2f;
        rc = position(p.x, p.y, 1, std::min(h, std::max(p.height, h)));
        return true;
    }

    bool document::is_text_at(const element::ptr& el, pixel_t x, pixel_t y) const
    {
        if(!el || el->css().get_user_select() == user_select_none) return false;
        for(const auto& child : el->children())
        {
            if(!child->is_text() || child->is_space()) continue;
            for(const auto& weak : child->render_items())
            {
                auto ri = weak.lock();
                if(!ri || ri->skip()) continue;
                auto*       t      = ri->as_text();
                const auto* pieces = t ? t->line_pieces() : nullptr;
                if(pieces)
                {
                    position line = ri->get_placement();
                    if(y < line.y || y >= line.bottom()) continue;
                    for(const auto& p : *pieces)
                    {
                        if(p.skip || p.kind != render_text::piece_word) continue;
                        position pos = ri->placement_of(t->line_piece_pos(p));
                        if(x >= pos.x && x < pos.right()) return true;
                    }
                    continue;
                }
                if(ri->is_space()) continue;
                position pos = ri->get_placement();
                if(x >= pos.x && x < pos.right() && y >= pos.y && y < pos.bottom()) return true;
            }
        }
        return false;
    }

    void document::range_rects(const text_range& range, position::vector& rects) const
    {
        rects.clear();
        if(!range.start_el || !range.end_el) return;
        // Only the runs under the nearest common ancestor of the ends, with its ancestors' clip, visibility and
        // transforms: collecting the whole page took ~20 ms per Range.getClientRects() on a long article. Text with
        // user-select: none has its rectangles too, as in Chrome: YouTube's player is so, and a range over a menu
        // label of it measured nothing.
        std::vector<element::ptr> up_start, up_end;
        for(auto e = range.start_el; e; e = e->parent()) up_start.push_back(e);
        for(auto e = range.end_el; e; e = e->parent()) up_end.push_back(e);
        std::vector<text_run> runs;
        if(up_start.back() != m_root || up_end.back() != m_root)
        {
            collect_runs(m_root, runs, nullptr, true, transform_matrix(), false, true);
            runs_range_rects(m_container, runs, nullptr, range, rects);
            return;
        }
        size_t common = 0; // from the root: up_start[size - 1 - common] is the deepest shared one
        while(common + 1 < up_start.size() && common + 1 < up_end.size() &&
              up_start[up_start.size() - 2 - common] == up_end[up_end.size() - 2 - common])
            common++;
        const position*  clip = nullptr;
        position         clip_box;
        bool             visible = true, transformed = false;
        transform_matrix xform;
        for(size_t i = 0; i < common; i++)
        {
            if(!enter_element(up_start[up_start.size() - 1 - i], clip_box, clip, visible, xform, transformed, true)) return;
        }
        collect_runs(up_start[up_start.size() - 1 - common], runs, clip, visible, xform, transformed, true);
        runs_range_rects(m_container, runs, nullptr, range, rects);
    }

    void document::page_text(std::vector<page_text_run>& out, const element::ptr& within) const
    {
        out.clear();
        std::vector<text_run> runs;
        collect_runs(within ? within : m_root, runs, nullptr, true, transform_matrix(), false, true);
        out.reserve(runs.size());
        for(auto& r : runs)
        {
            page_text_run p;
            p.el     = r.el;
            p.base   = r.base;
            p.text   = std::move(r.text);
            p.box    = run_box(r);
            p.layout = r.pos;
            p.font   = r.font;
            p.space  = r.space;
            out.push_back(std::move(p));
        }
    }

    position document::page_text_box(const page_text_run& run, size_t from, size_t to) const
    {
        to   = std::min(to, run.text.size());
        from = std::min(from, to);
        auto width = [&](size_t bytes) -> pixel_t {
            if(bytes == 0) return 0;
            if(bytes >= run.text.size()) return run.layout.width;
            return m_container->text_width(run.text.substr(0, bytes).c_str(), run.font);
        };
        pixel_t x1 = width(from), x2 = width(to);
        if(run.layout.width <= 0_px || (run.box.x == run.layout.x && run.box.width == run.layout.width))
            return position(run.box.x + x1, run.box.y, x2 - x1, run.box.height);
        // transformed: scale to the drawn box
        float k = (float) run.box.width / (float) run.layout.width;
        return position(run.box.x + pixel_t((float) x1 * k), run.box.y, pixel_t((float) (x2 - x1) * k), run.box.height);
    }

    position document::range_box(const text_range& range) const
    {
        position::vector rects;
        range_rects(range, rects);
        position box;
        bool     first = true;
        for(const auto& rc : rects)
        {
            if(first)
            {
                box   = rc;
                first = false;
            } else
            {
                pixel_t r = std::max(box.right(), rc.right()), b = std::max(box.bottom(), rc.bottom());
                box.x      = std::min(box.x, rc.x);
                box.y      = std::min(box.y, rc.y);
                box.width  = r - box.x;
                box.height = b - box.y;
            }
        }
        return box;
    }

    std::string document::range_text(const text_range& range) const
    {
        std::vector<text_run> runs;
        collect_runs(m_root, runs);
        size_t from, from_off, to, to_off;
        if(!order_range(runs, range, from, from_off, to, to_off)) return {};
        std::string     out;
        const text_run* prev = nullptr;
        for(size_t i = from; i <= to; i++)
        {
            const text_run& run = runs[i];
            size_t a = i == from ? from_off : 0;
            size_t b = i == to ? to_off : run.text.size();
            if(a >= b) continue;
            if(prev)
            {
                if(!same_line(prev->pos, run.pos))
                {
                    while(!out.empty() && out.back() == ' ') out.pop_back();
                    out += '\n';
                } else if(run.pos.x > prev->pos.right() + 1 && !out.empty() && out.back() != ' ' && run.text[a] != ' ')
                {
                    out += ' ';
                }
            }
            std::string part = run.text.substr(a, b - a);
            for(auto& c : part)
            {
                if(c == '\n' || c == '\r' || c == '\t') c = ' ';
            }
            if(!out.empty() && out.back() == ' ' && part == " ") continue;
            out += part;
            prev = &run;
        }
        while(!out.empty() && out.back() == ' ') out.pop_back();
        return out;
    }

    // What a selection paints: its text's lines are selected as high as the line boxes, with a space's width more at
    // their ends, and an image on them is tinted. So the box of its runs goes the whole width of the page and from
    // the top of its first lines to the bottom of its last.
    static position selection_paint_box(document& doc, const text_range& range, const position& runs_box)
    {
        if(runs_box.empty()) return runs_box;
        pixel_t top = runs_box.y, bottom = runs_box.bottom();
        for(const auto& el : {range.start_el, range.end_el})
        {
            if(!el) continue;
            for(const auto& weak : el->render_items())
            {
                auto    ri = weak.lock();
                pixel_t t, b;
                if(ri && el_text::line_extent(ri.get(), t, b))
                {
                    top    = std::min(top, t);
                    bottom = std::max(bottom, b);
                }
            }
        }
        const pixel_t width = std::max(doc.width(), runs_box.right());
        return position(0_px, top, width, bottom - top);
    }

    bool document::set_selection(const text_range& range, const std::function<void(const position&)>& redraw_box)
    {
        position before = selection_paint_box(*this, m_selection, range_box(m_selection));
        m_selection     = range;
        m_selection_version++;
        position after  = selection_paint_box(*this, m_selection, range_box(m_selection));
        if(redraw_box)
        {
            if(!before.empty()) redraw_box(before);
            if(!after.empty()) redraw_box(after);
        }
        return !before.empty() || !after.empty();
    }

    bool document::clear_selection(const std::function<void(const position&)>& redraw_box)
    {
        m_text_selecting = false;
        if(m_selection.empty())
        {
            if(m_selection.start_el) m_selection_version++;
            m_selection = text_range();
            return false;
        }
        return set_selection(text_range(), redraw_box);
    }

    bool document::select_all(const std::function<void(const position&)>& redraw_box)
    {
        std::vector<text_run> runs;
        collect_runs(m_root, runs);
        if(runs.empty()) return false;
        text_range range;
        range.start_el = runs.front().el;
        range.start    = 0;
        range.end_el   = runs.back().el;
        range.end      = runs.back().base + runs.back().text.size();
        return set_selection(range, redraw_box);
    }

    bool document::on_lbutton_dblclick(pixel_t x, pixel_t y, const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render) return false;
        if(auto ctl = dynamic_cast<el_control*>(m_focused.get()))
        {
            if(ctl->is_text_field())
            {
                const std::string& v = ctl->value();
                size_t pos = ctl->caret(), a = pos, b = pos;
                auto word = [](unsigned char c) { return c > ' ' && !strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^`{|}~", c); };
                while(a > 0 && word(v[a - 1])) a--;
                while(b < v.size() && word(v[b])) b++;
                position before = caret_box();
                ctl->set_selection(a, b);
                if(!before.empty() && redraw_box) redraw_box(before);
                return true;
            }
            return false;
        }
        element::ptr el;
        size_t       offset;
        if(!text_position_at(x, y, el, offset)) return false;
        std::string text;
        el->get_text(text);
        if(text.empty()) return false;
        // the character under the point: the caret offset is the nearest edge, which may be its right one
        offset = std::min(offset, text.size());
        if(offset > 0)
        {
            position rc;
            if(offset == text.size() || (caret_rect(el, offset, rc) && rc.x > x)) offset = prev_char_of(text, offset);
        }
        size_t a, b;
        word_at(text, offset, a, b);
        text_range range;
        range.start_el = range.end_el = el;
        range.start                   = a;
        range.end                     = b;
        m_text_selecting              = false;
        return set_selection(range, redraw_box);
    }

    bool document::on_lbutton_tripleclick(pixel_t x, pixel_t y, const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render) return false;
        if(auto ctl = dynamic_cast<el_control*>(m_focused.get()))
        {
            if(!ctl->is_text_field()) return false;
            position before = caret_box();
            ctl->set_selection(0, ctl->value().size());
            if(!before.empty() && redraw_box) redraw_box(before);
            return true;
        }
        element::ptr el;
        size_t       offset;
        if(!text_position_at(x, y, el, offset)) return false;
        // the paragraph: the text of the nearest block, up to the start of what follows it (so its last line end
        // is selected too, and the text gets its line breaks, as in Chrome)
        element::ptr block = el->parent();
        while(block && block->parent() && is_one_of(block->css().get_display(), display_inline, display_inline_text, display_contents))
            block = block->parent();
        if(!block) return false;
        std::vector<text_run> runs;
        collect_runs(m_root, runs);
        auto inside = [&](const element::ptr& node) {
            for(auto e = node; e; e = e->parent())
            {
                if(e == block) return true;
            }
            return false;
        };
        size_t first = runs.size(), last = runs.size();
        for(size_t i = 0; i < runs.size(); i++)
        {
            if(!inside(runs[i].el)) continue;
            if(first == runs.size()) first = i;
            last = i;
        }
        if(first == runs.size()) return false;
        text_range range;
        range.start_el = runs[first].el;
        range.start    = runs[first].base;
        if(last + 1 < runs.size())
        {
            range.end_el = runs[last + 1].el;
            range.end    = runs[last + 1].base;
        } else
        {
            range.end_el = runs[last].el;
            range.end    = runs[last].base + runs[last].text.size();
        }
        m_text_selecting = false;
        return set_selection(range, redraw_box);
    }

    std::vector<text_range> document::find_text(const std::string& query, bool case_sensitive) const
    {
        std::vector<text_range> ret;
        if(query.empty() || !m_root) return ret;
        std::vector<text_run> runs;
        collect_runs(m_root, runs);
        struct origin { size_t run, offset; };
        std::u32string       text;
        std::vector<origin>  origins;
        const text_run*      prev = nullptr;
        for(size_t i = 0; i < runs.size(); i++)
        {
            const text_run& run = runs[i];
            if(prev && (!same_line(prev->pos, run.pos) || run.pos.x > prev->pos.right() + 1))
            {
                if(text.empty() || text.back() != U' ')
                {
                    text += U' ';
                    origins.push_back({i, run.base});
                }
            }
            int index = 0;
            while(index < (int) run.text.size())
            {
                size_t   at = (size_t) index;
                char32_t ch = read_utf8_char(run.text, index);
                // read_utf8_char stops at a NUL byte
                if(index == (int) at) index++;
                if(ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
                if(ch == ' ' && !text.empty() && text.back() == U' ') continue;
                text += case_sensitive ? ch : fold_case(ch);
                origins.push_back({i, at + run.base});
            }
            prev = &run;
        }
        std::u32string q = static_cast<const char32_t*>(utf8_to_utf32(query.c_str()));
        if(!case_sensitive)
        {
            for(auto& ch : q) ch = fold_case(ch);
        }
        // a space matches any whitespace run
        std::u32string qq;
        for(char32_t ch : q)
        {
            if(ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
            if(ch == ' ' && !qq.empty() && qq.back() == U' ') continue;
            qq += ch;
        }
        if(qq.empty()) return ret;
        size_t pos = 0;
        while((pos = text.find(qq, pos)) != std::u32string::npos)
        {
            size_t last = pos + qq.size() - 1;
            text_range range;
            range.start_el = runs[origins[pos].run].el;
            range.start    = origins[pos].offset;
            range.end_el   = runs[origins[last].run].el;
            const text_run& end_run = runs[origins[last].run];
            range.end = end_run.base + next_char_of(end_run.text, origins[last].offset - end_run.base);
            ret.push_back(range);
            pos += qq.size();
        }
        return ret;
    }

    // the next node in document order
    static element::ptr next_in_order(const element::ptr& el)
    {
        if(!el->children().empty()) return el->children().front();
        for(auto e = el; e;)
        {
            auto p = e->parent();
            if(!p) return nullptr;
            const auto& siblings = p->children();
            auto        it       = std::find(siblings.begin(), siblings.end(), e);
            if(it != siblings.end() && ++it != siblings.end()) return *it;
            e = p;
        }
        return nullptr;
    }

    void document::set_find_matches(const std::vector<text_range>& matches, int current)
    {
        m_find_matches = matches;
        m_find_current = current;
        // painted by each text node (el_text::draw): its own part of each match
        m_find_paint.clear();
        m_find_vertical = false;
        for(size_t i = 0; i < matches.size(); i++)
        {
            const auto& r = matches[i];
            if(r.empty()) continue;
            const bool cur = (int) i == current;
            auto add = [&](const element::ptr& el, size_t a, size_t b) {
                m_find_paint[el.get()].push_back(text_mark{a, b, cur});
                auto p = el->parent();
                if(p && p->css().vertical_direction() != 0) m_find_vertical = true;
            };
            if(r.start_el == r.end_el)
            {
                add(r.start_el, std::min(r.start, r.end), std::max(r.start, r.end));
                continue;
            }
            add(r.start_el, r.start, SIZE_MAX);
            int steps = 0;
            for(auto n = next_in_order(r.start_el); n && n != r.end_el && steps < 100000; n = next_in_order(n), steps++)
            {
                if(n->is_text()) add(n, 0, SIZE_MAX);
            }
            add(r.end_el, 0, r.end);
        }
    }

    void document::fill_rect(uint_ptr hdc, pixel_t x, pixel_t y, const position& rc, const position* clip, web_color color)
    {
        if(rc.width <= 0_px || rc.height <= 0_px) return;
        if(clip && !rc.does_intersect(clip)) return;
        background_layer layer;
        layer.border_box = rc;
        layer.border_box.x += x;
        layer.border_box.y += y;
        layer.clip_box   = layer.border_box;
        layer.origin_box = layer.border_box;
        m_container->draw_solid_fill(hdc, layer, color);
    }

    // Only vertical text: the rest paints its find matches and selection itself (el_text::draw).
    void document::draw_text_highlights(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip)
    {
        if(m_find_matches.empty() && m_selection.empty()) return;
        if(!m_selection.empty()) build_selection_paint();
        if(!m_find_vertical && !(m_sel_paint_vertical && !m_selection.empty())) return;
        std::vector<text_run> runs;
        collect_runs(m_root, runs);
        run_map          index = make_run_map(runs);
        position::vector rects;
        for(size_t i = 0; i < m_find_matches.size() && m_find_vertical; i++)
        {
            runs_range_rects(m_container, runs, &index, m_find_matches[i], rects, clip, true);
            web_color color = (int) i == m_find_current ? web_color(0xFF, 0x96, 0x32, 0xA0) : web_color(0xFF, 0xF1, 0x76, 0x90);
            for(const auto& rc : rects) fill_rect(hdc, x, y, rc, clip, color);
        }
        if(!m_selection.empty() && m_sel_paint_vertical)
        {
            runs_range_rects(m_container, runs, &index, m_selection, rects, clip, true);
            web_color back, text;
            selection_colors(m_selection.start_el ? m_selection.start_el->parent() : nullptr, back, text);
            back.alpha = std::min<int>(back.alpha, 0x66);
            for(const auto& rc : rects) fill_rect(hdc, x, y, rc, clip, back);
        }
    }

    bool document::selected_bytes(const element* el, size_t& start, size_t& end)
    {
        if(!el || m_selection.empty() || !m_root) return false;
        build_selection_paint();
        auto it = m_sel_paint.find(el);
        if(it == m_sel_paint.end()) return false;
        start = it->second.first;
        end   = it->second.second;
        return true;
    }

    void document::build_selection_paint()
    {
        if(m_selection.empty() || !m_root) return;
        if(m_sel_paint_version != m_selection_version || m_sel_paint_root != m_root.get())
        {
            m_sel_paint_version  = m_selection_version;
            m_sel_paint_root     = m_root.get();
            m_sel_paint_vertical = false;
            m_sel_paint.clear();
            // document order from the end met first to the other; form controls draw their own selection and
            // user-select: none text has none painted, but an end may be inside them
            const element* a     = m_selection.start_el.get();
            const element* b     = m_selection.end_el.get();
            int            state = 0; // 0: before the selection, 1: in it, 2: past it
            const element* last_text = nullptr; // the last text wholly inside
            std::function<void(const element::ptr&, bool)> walk = [&](const element::ptr& node, bool paint) {
                if(state == 2) return;
                const element* e = node.get();
                if(node->is_text())
                {
                    if(e == a || e == b)
                    {
                        if(a == b)
                        {
                            if(paint)
                                m_sel_paint[e] = {std::min(m_selection.start, m_selection.end),
                                                  std::max(m_selection.start, m_selection.end)};
                            state = 2;
                            return;
                        }
                        const size_t off = e == a ? m_selection.start : m_selection.end;
                        if(state == 0)
                        {
                            if(paint) m_sel_paint[e] = {off, SIZE_MAX};
                            state = 1;
                        } else
                        {
                            if(paint && off) m_sel_paint[e] = {0, off};
                            state = 2;
                        }
                    } else if(state == 1 && paint)
                    {
                        m_sel_paint[e] = {0, SIZE_MAX};
                        if(!node->is_white_space()) last_text = e;
                    }
                    return;
                }
                if(node->is_comment()) return;
                const bool control = dynamic_cast<el_control*>(node.get()) != nullptr;
                // a text field wholly inside shows its text selected, as in Chrome
                if(control && state == 1 && paint && static_cast<el_control*>(node.get())->is_text_field()) m_sel_paint[e] = {0, SIZE_MAX};
                if(paint && (control || node->css().get_user_select() == user_select_none)) paint = false;
                // an end in an element is a child index (Selection.selectAllChildren, Range.selectNode)
                auto boundary = [&](size_t index) {
                    const bool at_a = e == a && m_selection.start == index, at_b = e == b && m_selection.end == index;
                    if(!at_a && !at_b) return;
                    if(state == 0)
                    {
                        state = at_a && at_b ? 2 : 1;
                        return;
                    }
                    state = 2;
                    // ended where no text follows in the element: nothing after the last text is selected, so
                    // its line end isn't (Chrome's selectAllChildren)
                    std::function<bool(const element::ptr&)> has_text = [&](const element::ptr& n) {
                        if(n->is_text()) return !n->is_space() && !n->is_white_space();
                        if(n->is_comment() || n->css().get_display() == display_none) return false;
                        for(const auto& c : n->children())
                        {
                            if(has_text(c)) return true;
                        }
                        return false;
                    };
                    bool   follows = false;
                    size_t k       = 0;
                    for(const auto& c : node->children())
                    {
                        if(k++ >= index && has_text(c))
                        {
                            follows = true;
                            break;
                        }
                    }
                    if(!follows && last_text)
                    {
                        std::string t;
                        last_text->get_text(t);
                        m_sel_paint[last_text].second = t.size();
                    }
                };
                size_t index = 0;
                for(const auto& child : node->children())
                {
                    boundary(index++);
                    if(state == 2) return;
                    if(state == 1 && paint && child->is_replaced() && !child->is_text()) m_sel_paint[child.get()] = {0, SIZE_MAX};
                    walk(child, paint);
                }
                boundary(index);
            };
            walk(m_root, true);
            // an end outside the document: nothing is painted
            if(state != 2) m_sel_paint.clear();
            for(const auto& [node, bytes] : m_sel_paint)
            {
                auto p = node->is_text() ? node->parent() : nullptr;
                if(p && p->css().vertical_direction() != 0)
                {
                    m_sel_paint_vertical = true;
                    break;
                }
            }
        }
    }

    void document::selection_colors(const element::ptr& el, web_color& background, web_color& text) const
    {
        // Chrome's on Windows, measured: #3367D1 under white text, #C8C8C8 under #323232 in an unfocused window
        const bool active = m_container->view_active();
        background        = active ? web_color(0x33, 0x67, 0xD1) : web_color(0xC8, 0xC8, 0xC8);
        text              = active ? web_color(0xFF, 0xFF, 0xFF) : web_color(0x32, 0x32, 0x32);
        if(!el || selection_selectors().empty()) return;
        // An author ::selection: the nearest element it matches, from the text's own up (the parent's as Chrome's
        // highlight inheritance gives it for the common `p::selection`). Kept per element while the rules, the
        // selection and the content stay.
        const uint64_t key = (static_cast<uint64_t>(m_styles.version()) << 40) ^ (static_cast<uint64_t>(m_selection_version) << 20) ^
                             static_cast<uint64_t>(content_generation()) ^ (active ? 1ull << 63 : 0);
        if(key != m_selection_styles_key)
        {
            m_selection_styles.clear();
            m_selection_styles_key = key;
        }
        for(auto e = el; e; e = e->parent())
        {
            auto it = m_selection_styles.find(e.get());
            if(it == m_selection_styles.end())
            {
                std::optional<std::pair<web_color, web_color>> found;
                if(auto tag = std::dynamic_pointer_cast<html_tag>(e))
                {
                    web_color b, t;
                    if(tag->selection_style(b, t)) found = std::make_pair(b, t);
                }
                it = m_selection_styles.emplace(e.get(), found).first;
            }
            if(it->second)
            {
                background = it->second->first;
                text       = it->second->second;
                return;
            }
        }
    }
} // namespace yurba::html
