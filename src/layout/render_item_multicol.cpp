// render_item multi-column layout: column breaks, spanners, column boxes.
#include <chrono>
#include "render_item.h"
#include "render_inline.h"
#include "render_inline_context.h"
#include "line_box.h"
#include "html_tag.h"
#include "el_control.h"
#include "el_svg.h"
#include "document.h"
#include "document_container.h"
#include "types.h"
#include <algorithm>
#include <cmath>
#include <typeinfo>

#include "render_item_util.h"

namespace
{
    struct column_breaks
    {
        std::vector<float>                   candidates; // where a column can end
        std::vector<std::pair<float, float>> forbid;     // ranges a column can't end inside (a line, an image, avoid)
        std::vector<float>                   forced;     // break-before / break-after: column (page)
        std::vector<float>                   edges;      // box and line bottoms; a margin at a break is dropped
        std::vector<std::pair<float, float>> slices;     // empty boxes' content, where a column may end anywhere
    };

    bool forced_break(int b)
    {
        return b == yurba::html::break_between_column || b == yurba::html::break_between_page || b == yurba::html::break_between_always ||
               b == yurba::html::break_between_left || b == yurba::html::break_between_right || b == yurba::html::break_between_recto ||
               b == yurba::html::break_between_verso || b == yurba::html::break_between_all;
    }

    bool in_flow(const yurba::html::render_item& r)
    {
        using namespace yurba::html;
        const auto& css = r.src_el()->css();
        return css.get_position() != element_position_absolute && css.get_position() != element_position_fixed &&
               css.get_float() == float_none && css.get_display() != display_none && r.is_visible();
    }

    void collect_breaks(const std::shared_ptr<yurba::html::render_item>& r, float base, column_breaks& b, int depth);
    void collect_content_breaks(const yurba::html::render_item& r, float content_top, column_breaks& b, int depth);

    // class A breaks between siblings, not before the first or after the last
    void collect_sibling_breaks(const std::list<std::shared_ptr<yurba::html::render_item>>& list, float base, column_breaks& b, int depth)
    {
        const yurba::html::render_item* prev = nullptr;
        for(const auto& c : list)
        {
            // a float isn't broken, and nothing breaks beside it
            const auto& cs = c->src_el()->css();
            if(cs.get_float() != yurba::html::float_none && cs.get_display() != yurba::html::display_none &&
               cs.get_position() != yurba::html::element_position_absolute && cs.get_position() != yurba::html::element_position_fixed)
            {
                float t = base + (float) (c->top() + c->get_margins().top), e = base + (float) (c->bottom() - c->get_margins().bottom);
                if(e > t) b.forbid.emplace_back(t, e);
                b.edges.push_back(e);
                continue;
            }
            if(!in_flow(*c)) continue;
            if(depth == 0 && yurba::html::render_item::is_column_spanner(*c)) continue;
            if(prev)
            {
                b.candidates.push_back(base + (float) prev->bottom());
                b.candidates.push_back(base + (float) c->top());
            }
            collect_breaks(c, base, b, depth);
            prev = c.get();
        }
    }

    // base: top of the enclosing content box, in multicol content coordinates
    void collect_breaks(const std::shared_ptr<yurba::html::render_item>& r, float base, column_breaks& b, int depth)
    {
        using namespace yurba::html;
        const auto& css = r->src_el()->css();
        float top = base + (float) r->top(), bottom = base + (float) r->bottom();
        b.edges.push_back(bottom - (float) r->get_margins().bottom);
        if(forced_break(css.get_break_before())) b.forced.push_back(top);
        if(forced_break(css.get_break_after())) b.forced.push_back(bottom);
        int  inside = css.get_break_inside();
        bool avoid  = inside == break_inside_avoid || inside == break_inside_avoid_column;
        // flex rows and scroll containers are monolithic
        bool row    = css.get_display() == display_flex && (css.get_flex_direction() == flex_direction_row ||
                                                            css.get_flex_direction() == flex_direction_row_reverse);
        bool atomic = r->src_el()->is_replaced() || depth > 64 || row || css.contains_block_size() || css.get_overflow() == overflow_scroll || css.get_overflow() == overflow_auto ||
                      is_one_of(css.get_display(), display_inline_block, display_inline_flex, display_inline_grid,
                                display_inline_table, display_table_row);
        // a break inside a margin drops the rest of it
        float border_top = top + (float) r->get_margins().top, border_bottom = bottom - (float) r->get_margins().bottom;
        if(avoid || atomic)
        {
            if(border_bottom > border_top) b.forbid.emplace_back(border_top, border_bottom);
            return;
        }
        if(r->children().empty())
        {
            // an empty box's content can be cut anywhere, not its borders or padding
            float ct = base + (float) r->pos().y, cb = ct + (float) r->pos().height;
            if(ct > border_top) b.forbid.emplace_back(border_top, ct);
            if(border_bottom > cb) b.forbid.emplace_back(cb, border_bottom);
            if(cb > ct) b.slices.emplace_back(ct, cb);
            return;
        }
        collect_content_breaks(*r, base + (float) r->pos().y, b, depth);
    }

    void collect_content_breaks(const yurba::html::render_item& r_, float content_top, column_breaks& b, int depth)
    {
        using namespace yurba::html;
        const auto* r   = &r_;
        const auto& css = r->src_el()->css();
        if(r->has_lines())
        {
            // class B breaks between lines, honouring orphans and widows
            std::vector<std::pair<pixel_t, pixel_t>> lines;
            r->line_spans(lines);
            int orphans = css.get_orphans(), widows = css.get_widows();
            int n       = (int) lines.size();
            for(int i = 0; i < n; i++)
            {
                float t = content_top + (float) lines[i].first, e = content_top + (float) lines[i].second;
                if(e > t) b.forbid.emplace_back(t, e);
                b.edges.push_back(e);
                if(i == 0) continue;
                float prev_end = content_top + (float) lines[i - 1].second;
                if(i >= orphans && n - i >= widows)
                {
                    b.candidates.push_back(prev_end);
                    b.candidates.push_back(t);
                } else
                {
                    b.forbid.emplace_back(prev_end - 0.02f, t + 0.02f);
                }
            }
            return;
        }
        collect_sibling_breaks(const_cast<render_item*>(r)->children(), content_top, b, depth + 1);
    }
} // namespace

bool yurba::html::render_item::is_column_spanner(const render_item& child)
{
    const auto& c = child.src_el()->css();
    if(c.get_column_span() != column_span_all || c.get_float() != float_none) return false;
    if(c.get_position() == element_position_absolute || c.get_position() == element_position_fixed) return false;
    return is_one_of(c.get_display(), display_block, display_flex, display_grid, display_table, display_list_item, display_flow_root);
}

void yurba::html::render_item::multicol_map(pixel_t& x, pixel_t& y, pixel_t height) const
{
    if(!fx().m_multicol || fx().m_multicol->parts.empty()) return;
    pixel_t              probe = y + std::max(0_px, std::min(height / 2_px, pixel_t(8)));
    const multicol_part* at    = &fx().m_multicol->parts.front();
    for(const auto& p : fx().m_multicol->parts)
    {
        if(p.start <= probe && (p.end > probe || p.end == p.start)) at = &p;
        if(p.start <= probe && p.end > probe) break;
    }
    x += at->x;
    y += at->top - at->start;
}

void yurba::html::render_item::layout_columns(pixel_t content_height, int count, pixel_t width, pixel_t gap,
                                           pixel_t max_height, bool balance)
{
    column_breaks b;
    collect_content_breaks(*this, 0, b, -1);
    const float content_total = std::max(0.0f, (float) content_height);
    // spanners split the content into column sets
    std::vector<std::pair<float, float>> spans;
    for(const auto& c : m_children)
    {
        if(c->src_el()->css().get_display() == display_none || !is_column_spanner(*c)) continue;
        spans.emplace_back((float) c->top(), (float) c->bottom());
    }
    float total = content_total;

    // merge the ranges no break may end inside
    std::sort(b.forbid.begin(), b.forbid.end());
    std::vector<std::pair<float, float>> merged;
    for(const auto& f : b.forbid)
    {
        if(!merged.empty() && f.first < merged.back().second) merged.back().second = std::max(merged.back().second, f.second);
        else merged.push_back(f);
    }
    auto inside = [&](float y) {
        auto it = std::upper_bound(merged.begin(), merged.end(), std::make_pair(y, 1e30f));
        if(it == merged.begin()) return false;
        --it;
        return y > it->first + 0.01f && y < it->second - 0.01f;
    };
    std::vector<float> breaks;
    for(float c : b.candidates)
    {
        if(c > 0 && c < total && !inside(c)) breaks.push_back(c);
    }
    std::sort(breaks.begin(), breaks.end());
    breaks.erase(std::unique(breaks.begin(), breaks.end(), [](float a, float c) { return std::fabs(a - c) < 0.01f; }), breaks.end());
    std::sort(b.forced.begin(), b.forced.end());
    std::sort(b.edges.begin(), b.edges.end());

    // inside an empty box's content with nothing unbreakable there
    auto sliced = [&](float y) {
        if(inside(y)) return false;
        for(const auto& s : b.slices)
        {
            if(y > s.first && y < s.second) return true;
        }
        return false;
    };
    // each column ends at the last break that fits, a forced one, or a cut
    float first = 0; // start of the column set
    auto fill = [&](float h, std::vector<float>& starts, std::vector<float>& ends) {
        starts.clear();
        ends.clear();
        float start = first;
        while(start < total - 0.5f && starts.size() < 2000)
        {
            float limit = start + h, end = std::min(limit, total);
            auto  forced = std::upper_bound(b.forced.begin(), b.forced.end(), start + 0.5f);
            if(forced != b.forced.end() && *forced < limit && *forced < total)
            {
                end = *forced;
            } else if(limit < total)
            {
                auto it = std::upper_bound(breaks.begin(), breaks.end(), limit);
                if(it != breaks.begin() && *(it - 1) > start + 0.5f) end = *(it - 1);
                // nothing fits: cut an empty box, or overflow with the unbreakable content
                else if(!sliced(limit)) end = it != breaks.end() ? std::min(*it, total) : total;
            }
            // trailing margins stay in this column rather than making an empty one
            auto edge = std::upper_bound(b.edges.begin(), b.edges.end(), end + 0.5f);
            if(edge == b.edges.end() || *edge > total + 0.5f) end = total;
            starts.push_back(start);
            ends.push_back(end);
            start = end;
        }
        if(starts.empty())
        {
            starts.push_back(first);
            ends.push_back(total);
        }
    };

    fxw().m_multicol        = std::make_shared<multicol_layout>();
    fx().m_multicol->width = width;
    fx().m_multicol->gap   = gap;
    float shown       = 0; // height of the parts so far

    auto column_set = [&](bool last) {
        if(total - first < 0.5f) return;
        std::vector<float> starts, ends;
        float              room = max_height > 0_px ? std::max(1.0f, (float) max_height - shown) : 0;
        if(balance || !last || room <= 0)
        {
            // balanced: the smallest height that fits in count columns
            float lo = (total - first) / (float) std::max(1, count), hi = total - first;
            if(room > 0) hi = std::min(hi, room);
            fill(hi, starts, ends);
            if((int) starts.size() <= count)
            {
                for(int i = 0; i < 20 && hi - lo > 0.5f; i++)
                {
                    float mid = (lo + hi) / 2;
                    fill(mid, starts, ends);
                    if((int) starts.size() <= count) hi = mid;
                    else lo = mid;
                }
            }
            fill(hi, starts, ends);
        } else
        {
            fill(room, starts, ends);
        }
        // the margin before a break is dropped
        multicol_set set;
        set.top   = pixel_t(shown);
        set.first = fx().m_multicol->parts.size();
        set.count = starts.size();
        float h   = 0;
        for(size_t i = 0; i < starts.size(); i++)
        {
            multicol_part p;
            p.start = pixel_t(starts[i]);
            p.end   = pixel_t(ends[i]);
            p.x     = (width + gap) * pixel_t((float) i);
            p.top   = pixel_t(shown);
            fx().m_multicol->parts.push_back(p);
            float used = ends[i] - starts[i];
            if(i + 1 < starts.size() || !last)
            {
                auto it = std::upper_bound(b.edges.begin(), b.edges.end(), ends[i] + 0.5f);
                if(it != b.edges.begin() && *(it - 1) > starts[i]) used = std::min(used, *(it - 1) - starts[i]);
            }
            h = std::max(h, used);
        }
        set.height = pixel_t(h);
        fx().m_multicol->sets.push_back(set);
        shown += h;
    };

    for(const auto& s : spans)
    {
        total = s.first;
        column_set(false);
        multicol_part p;
        p.start   = pixel_t(s.first);
        p.end     = pixel_t(s.second);
        p.top     = pixel_t(shown);
        p.spanner = true;
        fx().m_multicol->parts.push_back(p);
        shown += s.second - s.first;
        first = s.second;
    }
    total = content_total;
    column_set(true);
    fx().m_multicol->height = pixel_t(shown);
}
