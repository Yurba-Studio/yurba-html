#include "table.h"
#include "element.h"
#include "html_tag.h"
#include "render_item.h"
#include "types.h"

static int parse_span(const char* str, int def, int lo, int hi)
{
    if(!str)
    {
        return def;
    }
    char* end = nullptr;
    long  v   = strtol(str, &end, 10);
    if(end == str)
    {
        return def;
    }
    if(v < lo)
    {
        return lo;
    }
    if(v > hi)
    {
        return hi;
    }
    return static_cast<int>(v);
}

void yurba::html::table_grid::add_cell(const std::shared_ptr<render_item>& el)
{
    table_cell cell;
    cell.el      = el;
    cell.colspan = parse_span(el->src_el()->get_attr("colspan", "1"), 1, 1, 1000);
    // rowspan=0 acts as 1: row groups aren't tracked
    cell.rowspan = parse_span(el->src_el()->get_attr("rowspan", "1"), 1, 0, 65534);
    if(cell.rowspan == 0)
    {
        cell.rowspan = 1;
    }
    cell.borders = el->get_borders();

    while(is_rowspanned(static_cast<int>(m_cells.size()) - 1, static_cast<int>(m_cells.back().size())))
    {
        m_cells.back().emplace_back();
    }

    m_cells.back().push_back(cell);
    for(int i = 1; i < cell.colspan; i++)
    {
        table_cell empty_cell;
        // occupied in every row the cell spans too
        empty_cell.rowspan = cell.rowspan;
        m_cells.back().push_back(empty_cell);
    }
}

void yurba::html::table_grid::begin_row(const std::shared_ptr<render_item>& row)
{
    std::vector<table_cell> r;
    m_cells.push_back(r);

    m_rows.emplace_back(0, row);
}

bool yurba::html::table_grid::is_rowspanned(int r, int c)
{
    for(int row = r - 1; row >= 0; row--)
    {
        if(c < static_cast<int>(m_cells[row].size()))
        {
            if(m_cells[row][c].rowspan > 1)
            {
                if(m_cells[row][c].rowspan >= r - row + 1)
                {
                    return true;
                }
            }
        }
    }
    return false;
}

void yurba::html::table_grid::finish()
{
    m_rows_count = static_cast<int>(m_cells.size());
    m_cols_count = 0;
    for(auto& cell : m_cells)
    {
        m_cols_count = std::max(m_cols_count, static_cast<int>(cell.size()));
    }
    for(auto& cell : m_cells)
    {
        for(int j = static_cast<int>(cell.size()); j < m_cols_count; j++)
        {
            table_cell empty_cell;
            cell.push_back(empty_cell);
        }
    }

    m_columns.clear();
    for(int i = 0; i < m_cols_count; i++)
    {
        m_columns.emplace_back(0, 0);
    }

    for(int col = 0; col < m_cols_count; col++)
    {
        for(int row = 0; row < m_rows_count; row++)
        {
            if(cell(col, row)->el)
            {
                if(m_columns[col].border_left != 0_px)
                {
                    m_columns[col].border_left = std::min(m_columns[col].border_left, cell(col, row)->borders.left);
                } else
                {
                    m_columns[col].border_left = cell(col, row)->borders.left;
                }
                if(m_columns[col].border_right != 0_px)
                {
                    m_columns[col].border_right = std::min(m_columns[col].border_right, cell(col, row)->borders.right);
                } else
                {
                    m_columns[col].border_right = cell(col, row)->borders.right;
                }
                if(m_rows[row].border_top != 0_px)
                {
                    m_rows[row].border_top = std::min(m_rows[row].border_top, cell(col, row)->borders.top);
                } else
                {
                    m_rows[row].border_top = cell(col, row)->borders.top;
                }
                if(m_rows[row].border_bottom != 0_px)
                {
                    m_rows[row].border_bottom = std::min(m_rows[row].border_bottom, cell(col, row)->borders.bottom);
                } else
                {
                    m_rows[row].border_bottom = cell(col, row)->borders.bottom;
                }
            }

            if(table_cell* c = cell(col, row); c->el)
            {
                c->own_width = c->el->src_el()->css().get_width();
                const html_tag* tag = c->el->src_el()->as_html_tag();
                c->own_epoch = tag ? tag->style_epoch() : 0;
            }
        }
    }
    apply_css_widths();
}

// matches Chrome: a percentage beats a fixed width, otherwise the larger wins
void yurba::html::table_grid::apply_css_widths()
{
    auto merge = [](css_length& into, const css_length& w) {
        // matches Chrome: calc() with a percentage acts as auto
        if(w.is_predefined() || (w.calc() && w.has_percentage())) return;
        bool pct = w.units() == css_units_percentage;
        if(into.is_predefined())
        {
            into = w;
        } else if(into.units() == css_units_percentage)
        {
            if(pct && w.val() > into.val()) into = w;
        } else if(pct)
        {
            into = w;
        } else if(w.units() == into.units() && w.val() > into.val())
        {
            into = w;
        }
    };
    for(int col = 0; col < m_cols_count; col++)
    {
        m_columns[col].css_width.predef(0);
        if(col < (int) m_col_widths.size()) merge(m_columns[col].css_width, m_col_widths[col]);
        for(int row = 0; row < m_rows_count; row++)
        {
            if(cell(col, row)->el && cell(col, row)->colspan <= 1) merge(m_columns[col].css_width, cell(col, row)->own_width);
        }
    }

    for(int col = 0; col < m_cols_count; col++)
    {
        for(int row = 0; row < m_rows_count; row++)
        {
            if(cell(col, row)->el && cell(col, row)->colspan == 1)
            {
                cell(col, row)->el->src_el()->css_w().set_width(m_columns[col].css_width);
            }
        }
    }
}

void yurba::html::table_grid::refresh_css_widths()
{
    bool changed = false;
    for(int row = 0; row < m_rows_count; row++)
    {
        for(int col = 0; col < m_cols_count; col++)
        {
            table_cell* c = cell(col, row);
            if(!c->el) continue;
            const html_tag* tag = c->el->src_el()->as_html_tag();
            unsigned epoch = tag ? tag->style_epoch() : 0;
            if(epoch == c->own_epoch) continue;
            c->own_epoch = epoch;
            c->own_width = c->el->src_el()->css().get_width();
            changed      = true;
        }
    }
    if(changed) apply_css_widths();
}

yurba::html::table_cell* yurba::html::table_grid::cell(int t_col, int t_row)
{
    if(t_col >= 0 && t_col < m_cols_count && t_row >= 0 && t_row < m_rows_count)
    {
        return &m_cells[t_row][t_col];
    }
    return nullptr;
}

namespace
{
    enum column_kind
    {
        k_auto,
        k_fixed,
        k_percent
    };

    std::vector<float> share_width(float W, float pct_base, bool constrained, const std::vector<int>& kinds,
                                   const std::vector<float>& mins, const std::vector<float>& maxs,
                                   const std::vector<float>& pcts)
    {
        const int n = (int) kinds.size();
        // sizing guesses: min-content, min-content-percentage, min-content-specified, max-content
        std::vector<float> g[4];
        for(auto& v : g) v.resize(n);
        for(int i = 0; i < n; i++)
        {
            float pct_w = std::max(mins[i], pcts[i] * pct_base);
            g[0][i]     = mins[i];
            g[1][i]     = kinds[i] == k_percent ? pct_w : mins[i];
            g[2][i]     = kinds[i] == k_percent ? pct_w : kinds[i] == k_fixed ? maxs[i] : mins[i];
            g[3][i]     = kinds[i] == k_percent ? pct_w : maxs[i];
        }
        float s[4] = {0, 0, 0, 0};
        for(int k = 0; k < 4; k++)
        {
            for(int i = 0; i < n; i++) s[k] += g[k][i];
        }
        std::vector<float> w(n);
        if(W <= s[0])
        {
            w = g[0];
        } else if(W <= s[3])
        {
            int k = 0;
            while(k < 2 && W > s[k + 1]) k++;
            float span = s[k + 1] - s[k];
            float t    = span > 0 ? (W - s[k]) / span : 1.0f;
            for(int i = 0; i < n; i++) w[i] = g[k][i] + t * (g[k + 1][i] - g[k][i]);
        } else
        {
            w            = g[3];
            float excess = W - s[3];
            // excess goes to: auto with content, auto, specified, percentage, all
            auto distribute = [&](auto pick, auto weight) {
                float total = 0;
                int   count = 0;
                for(int i = 0; i < n; i++)
                {
                    if(!pick(i)) continue;
                    total += weight(i);
                    count++;
                }
                if(!count) return false;
                for(int i = 0; i < n; i++)
                {
                    if(!pick(i)) continue;
                    w[i] += total > 0 ? excess * weight(i) / total : excess / (float) count;
                }
                return true;
            };
            auto by_max = [&](int i) { return maxs[i]; };
            auto by_pct = [&](int i) { return pcts[i]; };
            auto equal  = [&](int) { return 1.0f; };
            if(!distribute([&](int i) { return kinds[i] == k_auto && maxs[i] > 0; }, by_max) &&
               !distribute([&](int i) { return kinds[i] == k_auto; }, equal) &&
               !(constrained && distribute([&](int i) { return kinds[i] == k_fixed && maxs[i] > 0; }, by_max)) &&
               !distribute([&](int i) { return kinds[i] == k_percent && pcts[i] > 0; }, by_pct) && constrained)
            {
                distribute([&](int) { return true; }, equal);
            }
        }
        return w;
    }
}

// matches Chrome: without a specified cell width the excess never goes to fixed columns
std::vector<float> yurba::html::table_grid::distribute_widths(float W, int start, int end, float pct_base, bool constrained) const
{
    int                n = end - start + 1;
    std::vector<int>   kinds(n);
    std::vector<float> mins(n), maxs(n), pcts(n, 0.0f);
    float              pct_sum = 0;
    for(int i = 0; i < n; i++)
    {
        const auto& col = m_columns[start + i];
        mins[i]         = (float) col.min_width;
        maxs[i]         = std::max((float) col.max_width, mins[i]);
        if(!col.css_width.is_predefined() && col.css_width.units() == css_units_percentage)
        {
            kinds[i] = k_percent;
            pcts[i]  = std::max(0.0f, std::min(col.css_width.val() / 100.0f, 1.0f - pct_sum));
            pct_sum += pcts[i];
        } else if(col.css_width.is_predefined() && col.span_percent > 0)
        {
            kinds[i] = k_percent;
            pcts[i]  = std::max(0.0f, std::min(col.span_percent / 100.0f, 1.0f - pct_sum));
            pct_sum += pcts[i];
        } else if(!col.css_width.is_predefined())
        {
            kinds[i] = k_fixed;
        } else
        {
            kinds[i] = k_auto;
        }
    }
    return share_width(W, pct_base, constrained, kinds, mins, maxs, pcts);
}

void yurba::html::table_grid::distribute_spanning_cells(pixel_t spacing)
{
    struct span_cell
    {
        int col, row, span;
    };
    std::vector<span_cell> cells;
    for(int row = 0; row < m_rows_count; row++)
    {
        for(int col = 0; col < m_cols_count; col++)
        {
            table_cell* c = cell(col, row);
            if(c && c->el && c->colspan > 1) cells.push_back({col, row, std::min(c->colspan, m_cols_count - col)});
        }
    }
    std::stable_sort(cells.begin(), cells.end(), [](const span_cell& a, const span_cell& b) {
        return a.span != b.span ? a.span < b.span : a.col < b.col;
    });
    for(auto& col : m_columns) col.span_percent = 0;
    for(const auto& sc : cells)
    {
        table_cell* c     = cell(sc.col, sc.row);
        int         start = sc.col, end = sc.col + sc.span - 1;
        if(sc.span < 2) continue;
        auto pct_of = [&](int k) {
            const auto& cw = m_columns[k].css_width;
            if(!cw.is_predefined() && cw.units() == css_units_percentage) return cw.val();
            return m_columns[k].css_width.is_predefined() ? m_columns[k].span_percent : 0.0f;
        };
        const css_length& own = c->own_width;
        if(!own.is_predefined() && own.units() == css_units_percentage)
        {
            float   have = 0, nonpct_max = 0;
            int     nonpct = 0;
            for(int k = start; k <= end; k++)
            {
                float p = pct_of(k);
                have   += p;
                if(p <= 0 && m_columns[k].css_width.is_predefined())
                {
                    nonpct++;
                    nonpct_max += (float) m_columns[k].max_width;
                }
            }
            float surplus = own.val() - have;
            if(surplus > 0 && nonpct > 0)
            {
                for(int k = start; k <= end; k++)
                {
                    if(pct_of(k) > 0 || !m_columns[k].css_width.is_predefined()) continue;
                    m_columns[k].span_percent = nonpct_max > 0 ? surplus * (float) m_columns[k].max_width / nonpct_max : surplus / (float) nonpct;
                }
            }
        }
        float gaps = (float) spacing * (float) (sc.span - 1);
        // matches Chrome: percentages relative to the cell
        float min_target = std::max(0.0f, (float) c->min_width - gaps);
        float max_target = std::max(0.0f, (float) c->max_width - gaps);
        auto  mins       = distribute_widths(min_target, start, end, min_target);
        for(int k = start; k <= end; k++) m_columns[k].min_width = std::max(m_columns[k].min_width, pixel_t(mins[k - start]));
        bool constrained = !own.is_predefined() && own.units() != css_units_percentage;
        auto maxs        = distribute_widths(max_target, start, end, max_target, constrained);
        for(int k = start; k <= end; k++)
        {
            m_columns[k].max_width = std::max(std::max(m_columns[k].max_width, m_columns[k].min_width), pixel_t(maxs[k - start]));
        }
    }
}

yurba::html::pixel_t yurba::html::table_grid::calc_fixed_widths(pixel_t W, pixel_t spacing, pixel_t& min_table_width,
                                                           pixel_t& max_table_width)
{
    const int n = m_cols_count;
    std::vector<float> w(n, -1.0f); // -1 means auto
    std::vector<bool>  pct(n, false);
    auto usable = [](const css_length& l) { return !l.is_predefined() && !(l.calc() && l.has_percentage()); };
    for(int c = 0; c < n && c < (int) m_col_widths.size(); c++)
    {
        if(usable(m_col_widths[c]))
        {
            w[c]   = (float) m_col_widths[c].calc_percent(W);
            pct[c] = m_col_widths[c].units() == css_units_percentage;
        }
    }
    if(m_rows_count > 0)
    {
        for(int c = 0; c < n;)
        {
            table_cell* cl = cell(c, 0);
            int         span = cl && cl->el ? std::max(1, std::min(cl->colspan, n - c)) : 1;
            if(cl && cl->el && usable(cl->own_width))
            {
                float bw = (float) cl->own_width.calc_percent(W);
                if(cl->el->css().get_box_sizing() == box_sizing_content_box)
                {
                    cl->el->calc_outlines(W);
                    bw += (float) cl->el->content_offset_width();
                }
                float given = 0;
                int   open  = 0;
                for(int k = c; k < c + span; k++)
                {
                    if(w[k] >= 0) given += w[k];
                    else open++;
                }
                float each = open ? std::max(0.0f, (bw - (float) spacing * (float) (span - 1) - given) / (float) open) : 0;
                for(int k = c; k < c + span; k++)
                {
                    if(w[k] >= 0) continue;
                    w[k]   = each;
                    pct[k] = cl->own_width.units() == css_units_percentage;
                }
            }
            c += span;
        }
    }
    float sum = 0;
    int   autos = 0;
    for(float x : w)
    {
        if(x >= 0) sum += x;
        else autos++;
    }
    float total = std::max((float) W, sum);
    float rest  = total - sum;
    if(autos)
    {
        for(auto& x : w)
        {
            if(x < 0) x = rest / (float) autos;
        }
    } else if(rest > 0 && n > 0)
    {
        float fixed_sum = 0;
        int   fixed     = 0;
        for(int c = 0; c < n; c++)
        {
            if(pct[c]) continue;
            fixed_sum += w[c];
            fixed++;
        }
        bool  to_fixed = fixed > 0;
        float base     = to_fixed ? fixed_sum : sum;
        int   count    = to_fixed ? fixed : n;
        for(int c = 0; c < n; c++)
        {
            if(to_fixed && pct[c]) continue;
            w[c] += base > 0 ? rest * w[c] / base : rest / (float) count;
        }
    }
    pixel_t ret = 0_px;
    for(int c = 0; c < n; c++)
    {
        m_columns[c].width = pixel_t(w[c]);
        ret               += m_columns[c].width;
    }
    min_table_width = pixel_t(sum);
    max_table_width = ret;
    return ret;
}

// css-tables-3 width distribution
yurba::html::pixel_t yurba::html::table_grid::calc_table_width(pixel_t block_width, bool is_auto, pixel_t& min_table_width,
                                                         pixel_t& max_table_width)
{
    const int n = m_cols_count;
    if(n <= 0)
    {
        min_table_width = max_table_width = 0_px;
        return 0_px;
    }
    std::vector<int>   kinds(n);
    std::vector<float> mins(n), maxs(n), pcts(n, 0.0f);
    float              pct_sum = 0, min_sum = 0, max_nonpct = 0;
    for(int c = 0; c < n; c++)
    {
        const auto& col = m_columns[c];
        mins[c]         = (float) col.min_width;
        maxs[c]         = std::max((float) col.max_width, mins[c]);
        if(col.css_width.is_predefined() && col.span_percent > 0)
        {
            kinds[c] = k_percent;
            pcts[c]  = std::max(0.0f, std::min(col.span_percent / 100.0f, 1.0f - pct_sum));
            pct_sum += pcts[c];
        } else if(col.css_width.is_predefined())
        {
            kinds[c] = k_auto;
        } else if(col.css_width.units() == css_units_percentage)
        {
            kinds[c] = k_percent;
            pcts[c]  = std::max(0.0f, std::min(col.css_width.val() / 100.0f, 1.0f - pct_sum));
            pct_sum += pcts[c];
        } else
        {
            kinds[c] = k_fixed;
        }
        min_sum += mins[c];
        if(kinds[c] != k_percent) max_nonpct += maxs[c];
    }
    float max_w = 0;
    for(int c = 0; c < n; c++) max_w += maxs[c];
    if(pct_sum > 0)
    {
        if(pct_sum < 1) max_w = std::max(max_w, max_nonpct / (1 - pct_sum));
        for(int c = 0; c < n; c++)
        {
            if(kinds[c] == k_percent && pcts[c] > 0) max_w = std::max(max_w, maxs[c] / pcts[c]);
        }
    }
    min_table_width = pixel_t(min_sum);
    max_table_width = pixel_t(max_w);

    float W = is_auto ? std::min(max_w, (float) block_width) : (float) block_width;
    W       = std::max(W, min_sum);

    std::vector<float> w = share_width(W, W, true, kinds, mins, maxs, pcts);
    pixel_t total = 0_px;
    for(int c = 0; c < n; c++)
    {
        m_columns[c].width  = pixel_t(w[c]);
        total              += m_columns[c].width;
    }
    return total;
}

void yurba::html::table_grid::clear()
{
    m_rows_count = 0;
    m_cols_count = 0;
    m_cells.clear();
    m_columns.clear();
    m_rows.clear();
}

void yurba::html::table_grid::calc_horizontal_positions(const margins& table_borders, border_collapse bc,
                                                     pixel_t bdr_space_x)
{
    if(bc == border_collapse_separate)
    {
        pixel_t left = bdr_space_x;
        for(int i = 0; i < m_cols_count; i++)
        {
            m_columns[i].left  = left;
            m_columns[i].right = m_columns[i].left + m_columns[i].width;
            left               = m_columns[i].right + bdr_space_x;
        }
    } else
    {
        pixel_t left = 0;
        if(m_cols_count)
        {
            left -= std::min(table_borders.left, m_columns[0].border_left);
        }
        for(int i = 0; i < m_cols_count; i++)
        {
            if(i > 0)
            {
                left -= std::min(m_columns[i - 1].border_right, m_columns[i].border_left);
            }

            m_columns[i].left  = left;
            m_columns[i].right = m_columns[i].left + m_columns[i].width;
            left               = m_columns[i].right;
        }
    }
}

void yurba::html::table_grid::mirror_columns()
{
    if(!m_cols_count) return;
    pixel_t total = m_columns[0].left + m_columns[m_cols_count - 1].right;
    for(int i = 0; i < m_cols_count; i++)
    {
        pixel_t l          = m_columns[i].left;
        m_columns[i].left  = total - m_columns[i].right;
        m_columns[i].right = total - l;
    }
}

void yurba::html::table_grid::calc_vertical_positions(const margins& table_borders, border_collapse bc,
                                                   pixel_t bdr_space_y)
{
    // visibility: collapse rows get no height but keep it for later
    auto used_height = [](const table_row& row) {
        return row.el_row && row.el_row->src_el()->css().get_visibility() == visibility_collapse ? pixel_t(0) : row.height;
    };
    if(bc == border_collapse_separate)
    {
        pixel_t top = bdr_space_y;
        for(int i = 0; i < m_rows_count; i++)
        {
            m_rows[i].top    = top;
            m_rows[i].bottom = m_rows[i].top + used_height(m_rows[i]);
            top              = m_rows[i].bottom + bdr_space_y;
        }
    } else
    {
        pixel_t top = 0;
        if(m_rows_count)
        {
            top -= std::min(table_borders.top, m_rows[0].border_top);
        }
        for(int i = 0; i < m_rows_count; i++)
        {
            if(i > 0)
            {
                top -= std::min(m_rows[i - 1].border_bottom, m_rows[i].border_top);
            }

            m_rows[i].top    = top;
            m_rows[i].bottom = m_rows[i].top + used_height(m_rows[i]);
            top              = m_rows[i].bottom;
        }
    }
}

void yurba::html::table_grid::calc_rows_height(pixel_t blockHeight, pixel_t /*borderSpacingY*/)
{
    pixel_t min_table_height = 0;

    for(auto& row : m_rows)
    {
        if(!row.css_height.is_predefined())
        {
            if(row.css_height.units() != css_units_percentage)
            {
                if(row.height < pixel_t(row.css_height.val()))
                {
                    row.height = pixel_t(row.css_height.val());
                }
            }
        }
        row.min_height    = row.height;
        min_table_height += row.height;
    }

    if(blockHeight > min_table_height)
    {
        pixel_t extra_height = blockHeight - min_table_height;
        int     auto_count   = 0;
        for(auto& row : m_rows)
        {
            if(!row.css_height.is_predefined() && row.css_height.units() == css_units_percentage)
            {
                row.height = row.css_height.calc_percent(blockHeight);
                if(row.height < row.min_height)
                {
                    row.height = row.min_height;
                }

                extra_height -= row.height - row.min_height;

                if(extra_height <= 0_px)
                {
                    break;
                }
            } else if(row.css_height.is_predefined())
            {
                auto_count++;
            }
        }
        if(extra_height > 0_px)
        {
            if(auto_count)
            {
                pixel_t extra_row_height = extra_height / pixel_t(auto_count);
                for(auto& row : m_rows)
                {
                    if(row.css_height.is_predefined())
                    {
                        row.height += extra_row_height;
                    }
                }
            } else
            {
                if(!m_rows.empty())
                {
                    pixel_t extra_row_height = extra_height / pixel_t(static_cast<int>(m_rows.size()));
                    for(auto& row : m_rows)
                    {
                        row.height += extra_row_height;
                    }
                }
            }
        } else if(extra_height < 0_px)
        {
            extra_height = -extra_height;
            for(auto row = m_rows.rbegin(); row < m_rows.rend() && extra_height > 0_px; row++)
            {
                if(row->height > row->min_height)
                {
                    if(row->height - extra_height >= row->min_height)
                    {
                        row->height  -= extra_height;
                        extra_height  = 0;
                    } else
                    {
                        extra_height -= row->height - row->min_height;
                        row->height   = row->min_height;
                    }
                }
            }
        }
    }
}

yurba::html::table_row::table_row(pixel_t h, const std::shared_ptr<render_item>& row)
{
    min_height    = 0;
    height        = h;
    el_row        = row;
    border_bottom = 0;
    border_top    = 0;
    top           = 0;
    bottom        = 0;
    if(row)
    {
        css_height = row->src_el()->css().get_height();
    }
}
