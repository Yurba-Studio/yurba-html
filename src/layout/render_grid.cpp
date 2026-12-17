#include "html.h"
#include "render_grid.h"
#include "html_tag.h"
#include "document.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

// not supported: masonry, implicit tracks before the explicit grid

namespace yurba::html
{
    namespace
    {
        constexpr float infinite = std::numeric_limits<float>::infinity();
        // lines are clamped to +-10000, and so is the track count
        constexpr int max_tracks = 10000;

        struct track_breadth
        {
            enum kind_t
            {
                k_length,
                k_percentage,
                k_flex,
                k_auto,
                k_min_content,
                k_max_content,
                k_fit_content,
            };
            kind_t     kind = k_auto;
            css_length len; // k_length, k_percentage, k_fit_content
            float      flex = 0;

            bool is_intrinsic() const
            {
                return kind == k_auto || kind == k_min_content || kind == k_max_content || kind == k_fit_content;
            }
        };

        struct track_size
        {
            track_breadth min;
            track_breadth max;
        };

        using line_names = std::vector<std::string>;

        struct track_list
        {
            std::vector<track_size> tracks;
            std::vector<line_names> names; // names of line i, size is tracks.size() + 1

            bool                    has_auto_repeat = false;
            bool                    auto_fit        = false;
            size_t                  auto_repeat_pos = 0; // index in tracks where the repetitions are inserted
            std::vector<track_size> repeat_tracks;
            std::vector<line_names> repeat_names; // size is repeat_tracks.size() + 1

            void add_names(const line_names& n)
            {
                if(names.size() < tracks.size() + 1) names.resize(tracks.size() + 1);
                auto& dst = names[tracks.size()];
                dst.insert(dst.end(), n.begin(), n.end());
            }
            void add_track(const track_size& t)
            {
                if(names.size() < tracks.size() + 1) names.resize(tracks.size() + 1);
                if(tracks.size() >= static_cast<size_t>(max_tracks)) return;
                tracks.push_back(t);
                names.resize(tracks.size() + 1);
            }
        };

        std::vector<css_token_vector> split_args(const css_token_vector& tokens)
        {
            std::vector<css_token_vector> ret(1);
            for(const auto& tok : tokens)
            {
                if(tok.type == COMMA)
                {
                    ret.emplace_back();
                } else if(tok.type != WHITESPACE)
                {
                    ret.back().push_back(tok);
                }
            }
            return ret;
        }

        bool parse_breadth(const css_token& tok, track_breadth& out, bool allow_flex)
        {
            if(tok.type == DIMENSION && lowcase(tok.unit()) == "fr")
            {
                if(!allow_flex || tok.n.number < 0) return false;
                out.kind = track_breadth::k_flex;
                out.flex = tok.n.number;
                return true;
            }
            if(tok.type == IDENT)
            {
                std::string id = tok.ident();
                if(id == "auto") out.kind = track_breadth::k_auto;
                else if(id == "min-content") out.kind = track_breadth::k_min_content;
                else if(id == "max-content") out.kind = track_breadth::k_max_content;
                else return false;
                return true;
            }
            css_length len;
            if(len.from_token(tok, f_length_percentage | f_positive))
            {
                out.len  = len;
                out.kind = len.has_percentage() ? track_breadth::k_percentage : track_breadth::k_length;
                return true;
            }
            return false;
        }

        bool parse_track_size(const css_token& tok, track_size& out)
        {
            if(tok.type == CV_FUNCTION)
            {
                std::string name = lowcase(tok.name());
                if(name == "minmax")
                {
                    auto args = split_args(tok.value);
                    if(args.size() != 2 || args[0].size() != 1 || args[1].size() != 1) return false;
                    if(!parse_breadth(args[0][0], out.min, false)) return false;
                    if(!parse_breadth(args[1][0], out.max, true)) return false;
                    return true;
                }
                if(name == "fit-content")
                {
                    auto args = split_args(tok.value);
                    if(args.size() != 1 || args[0].size() != 1) return false;
                    css_length len;
                    if(!len.from_token(args[0][0], f_length_percentage | f_positive)) return false;
                    out.min.kind = track_breadth::k_auto;
                    out.max.kind = track_breadth::k_fit_content;
                    out.max.len  = len;
                    return true;
                }
            }
            track_breadth b;
            if(!parse_breadth(tok, b, true)) return false;
            if(b.kind == track_breadth::k_flex)
            {
                out.min.kind = track_breadth::k_auto; // <flex> = minmax(auto, <flex>)
                out.max      = b;
            } else
            {
                out.min = out.max = b;
            }
            return true;
        }

        line_names parse_line_names(const css_token& tok)
        {
            line_names ret;
            for(const auto& t : tok.value)
            {
                if(t.type == IDENT) ret.push_back(t.name());
            }
            return ret;
        }

        bool parse_track_list(const css_token_vector& tokens, track_list& out, bool allow_repeat = true)
        {
            out = track_list();
            out.names.resize(1);
            if(tokens.empty() || (tokens.size() == 1 && (tokens[0].ident() == "none" || tokens[0].ident() == "subgrid" ||
                                                          tokens[0].ident() == "masonry")))
            {
                return true;
            }
            for(const auto& tok : tokens)
            {
                if(tok.type == WHITESPACE) continue;
                if(tok.type == SQUARE_BLOCK)
                {
                    out.add_names(parse_line_names(tok));
                    continue;
                }
                if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "repeat")
                {
                    if(!allow_repeat) return false;
                    auto args = split_args(tok.value);
                    if(args.size() != 2 || args[0].size() != 1) return false;
                    track_list inner;
                    if(!parse_track_list(args[1], inner, false) || inner.tracks.empty()) return false;
                    inner.names.resize(inner.tracks.size() + 1);

                    const css_token& count = args[0][0];
                    if(count.type == NUMBER && count.n.number_type == css_number_integer && count.n.number >= 1)
                    {
                        int n = static_cast<int>(std::min(count.n.number, 10000.0f));
                        for(int i = 0; i < n && out.tracks.size() < static_cast<size_t>(max_tracks); i++)
                        {
                            for(size_t t = 0; t < inner.tracks.size(); t++)
                            {
                                out.add_names(inner.names[t]);
                                out.add_track(inner.tracks[t]);
                            }
                            out.add_names(inner.names.back());
                        }
                    } else if(count.ident() == "auto-fill" || count.ident() == "auto-fit")
                    {
                        if(out.has_auto_repeat) return false; // only one auto repeat is allowed
                        // <auto-repeat> only takes <fixed-size> tracks
                        auto fixed = [](const track_breadth& b) {
                            return b.kind == track_breadth::k_length || b.kind == track_breadth::k_percentage;
                        };
                        for(const auto& t : inner.tracks)
                        {
                            if(!fixed(t.min) && !(fixed(t.max) && t.min.kind != track_breadth::k_flex)) return false;
                        }
                        out.has_auto_repeat = true;
                        out.auto_fit        = count.ident() == "auto-fit";
                        out.auto_repeat_pos = out.tracks.size();
                        out.repeat_tracks   = inner.tracks;
                        out.repeat_names    = inner.names;
                    } else
                    {
                        return false;
                    }
                    continue;
                }
                track_size ts;
                if(!parse_track_size(tok, ts)) return false;
                out.add_track(ts);
            }
            out.names.resize(out.tracks.size() + 1);
            return true;
        }

        struct grid_line
        {
            bool        is_auto = true;
            bool        is_span = false;
            int         number  = 0;
            std::string name;
        };

        grid_line parse_grid_line(const css_token_vector& tokens)
        {
            grid_line ret;
            for(const auto& tok : tokens)
            {
                if(tok.type == WHITESPACE) continue;
                if(tok.type == IDENT)
                {
                    std::string id = tok.ident();
                    if(id == "auto") continue;
                    if(id == "span")
                    {
                        ret.is_span = true;
                    } else
                    {
                        ret.name = tok.name();
                    }
                    ret.is_auto = false;
                } else if(tok.type == NUMBER && tok.n.number_type == css_number_integer)
                {
                    ret.number  = static_cast<int>(std::max(-static_cast<float>(max_tracks),
                                                            std::min(tok.n.number, static_cast<float>(max_tracks))));
                    ret.is_auto = false;
                } else
                {
                    return {}; // invalid -> auto
                }
            }
            if(ret.is_span && ret.number <= 0) ret.number = 1;
            if(!ret.is_span && !ret.is_auto && ret.number == 0 && ret.name.empty()) return {};
            return ret;
        }

        struct axis_info
        {
            std::vector<track_size> tracks;     // explicit tracks
            std::vector<line_names> names;      // names of the explicit lines (tracks.size() + 1)
            std::vector<size_t>     declared_names; // per line: how many of its names the track list gave it
            std::vector<track_size> auto_sizes; // grid-auto-rows/columns
            std::vector<bool>       auto_fit;   // per explicit track: belongs to auto-fit repetition

            // n < 0 counts from the end; -1 if not found
            int find_line(const std::string& name, int n) const
            {
                if(n == 0) n = 1;
                if(n > 0)
                {
                    for(size_t i = 0; i < names.size(); i++)
                    {
                        if(std::ranges::contains(names[i], name) && --n == 0)
                            return static_cast<int>(i);
                    }
                } else
                {
                    for(size_t i = names.size(); i-- > 0;)
                    {
                        if(std::ranges::contains(names[i], name) && ++n == 0)
                            return static_cast<int>(i);
                    }
                }
                return -1;
            }

            const track_size& track(int i) const
            {
                if(i >= 0 && i < static_cast<int>(tracks.size())) return tracks[i];
                static const track_size auto_track;
                if(auto_sizes.empty()) return auto_track;
                size_t idx = static_cast<size_t>(i - static_cast<int>(tracks.size())) % auto_sizes.size();
                return auto_sizes[idx];
            }
        };

        struct placement
        {
            bool definite = false;
            int  start    = 0;
            int  span     = 1;
        };

        placement resolve_placement(const grid_line& start, const grid_line& end, const axis_info& axis)
        {
            int explicit_lines = static_cast<int>(axis.tracks.size()) + 1;

            auto resolve_line = [&](const grid_line& line, bool is_start) -> int {
                if(!line.name.empty())
                {
                    if(line.number == 0)
                    {
                        int idx = axis.find_line(line.name + (is_start ? "-start" : "-end"), 1);
                        if(idx >= 0) return idx;
                    }
                    int idx = axis.find_line(line.name, line.number);
                    if(idx >= 0) return idx;
                    // not enough lines with the name: all implicit lines have it
                    int count = 0;
                    for(const auto& ln : axis.names) count += std::ranges::contains(ln, line.name) ? 1 : 0;
                    const int n = line.number == 0 ? 1 : line.number;
                    if(n > 0) return explicit_lines - 1 + (n - count);
                    return 0; // implicit lines before the grid aren't supported
                }
                if(line.number > 0) return line.number - 1;
                if(line.number < 0) return std::max(0, explicit_lines + line.number);
                return -1;
            };

            placement ret;
            bool      start_definite = !start.is_auto && !start.is_span;
            bool      end_definite   = !end.is_auto && !end.is_span;
            int       s              = start_definite ? resolve_line(start, true) : -1;
            int       e              = end_definite ? resolve_line(end, false) : -1;
            if(s < 0) start_definite = false;
            if(e < 0) end_definite = false;

            if(start_definite && end_definite)
            {
                if(e < s) std::swap(s, e);
                if(e == s) e = s + 1;
                ret.definite = true;
                ret.start    = s;
                ret.span     = e - s;
            } else if(start_definite)
            {
                ret.definite = true;
                ret.start    = s;
                ret.span     = end.is_span && end.name.empty() ? end.number : 1;
                if(end.is_span && !end.name.empty())
                {
                    // lines past the explicit grid all have the name
                    int n = std::max(1, end.number), line = s;
                    for(int i = s + 1; i < static_cast<int>(axis.names.size()) && n > 0; i++)
                    {
                        const auto& ln = axis.names[static_cast<size_t>(i)];
                        if(std::ranges::contains(ln, end.name) && --n == 0) line = i;
                    }
                    if(n > 0) line = std::max(s, explicit_lines - 1) + n;
                    ret.span = line - s;
                }
            } else if(end_definite)
            {
                ret.definite = true;
                ret.span     = start.is_span && start.name.empty() ? start.number : 1;
                if(start.is_span && !start.name.empty())
                {
                    int n = std::max(1, start.number), line = 0;
                    for(int i = std::min(e, static_cast<int>(axis.names.size())) - 1; i >= 0 && n > 0; i--)
                    {
                        const auto& ln = axis.names[static_cast<size_t>(i)];
                        if(std::ranges::contains(ln, start.name) && --n == 0) line = i;
                    }
                    ret.span = std::max(1, e - line);
                }
                ret.start    = std::max(0, e - ret.span);
                ret.span     = e - ret.start;
            } else
            {
                ret.definite = false;
                if(start.is_span && start.name.empty()) ret.span = start.number;
                else if(end.is_span && end.name.empty()) ret.span = end.number;
            }
            ret.span = std::max(1, std::min(ret.span, 1000));
            if(ret.definite)
            {
                ret.start = std::max(0, std::min(ret.start, max_tracks - 1));
                ret.span  = std::min(ret.span, max_tracks - ret.start);
            }
            return ret;
        }

        struct grid_item
        {
            std::shared_ptr<render_item> el;
            int                          order     = 0;
            int                          src_order = 0;
            placement                    row;
            placement                    col;
            // baseline from the margin box top
            bool                         baseline       = false;
            bool                         last_baseline  = false;
            float                        ascent         = 0;
            float                        baseline_shift = 0;

            // outer sizes, including margins
            bool  measured  = false;
            float min_width = 0;
            float max_width = 0;
            // 0 for a scroll container
            float min_contribution = 0;
            float height    = 0; // for the current column widths
            float min_height = 0; // the row's minimum contribution: only the edges for a scroll container

            // The layout at the column width gives the height for the rows. It is a measure() where it can be: a grid
            // with one changed item then takes the others' heights from their caches instead of laying each out
            // again (a footer of 24 cards whose texts a script types took 50 ms per frame). If the rows give the
            // item no other layout, this one is made its final layout.
            containing_block_context first_cb;
            bool                     first_measured = false;
        };

        struct track
        {
            track_size size;
            float      base      = 0;
            float      limit     = 0;
            bool       collapsed = false; // empty auto-fit track
            float      pos       = 0;     // start position of the track (with gaps)

            bool is_flex() const { return size.max.kind == track_breadth::k_flex; }
        };

        void measure_item_width(grid_item& item, const containing_block_context& self_size, formatting_context* fmt_ctx)
        {
            if(item.measured) return;
            auto& el = item.el;
            auto sizes     = el->intrinsic(self_size, fmt_ctx);
            item.min_width = static_cast<float>(sizes.min_content);
            item.max_width = static_cast<float>(sizes.max_content);
            el->calc_outlines(self_size.render_width);
            // css-grid-1 §6.6: a scroll container's automatic minimum is 0
            item.min_contribution = item.min_width;
            if(el->src_el()->css().get_min_width().is_predefined() && el->src_el()->css().scrolls_x() &&
               el->src_el()->css().get_width().is_predefined())
            {
                item.min_contribution = static_cast<float>(el->render_offset_width());
            }
            // A set min-width replaces the automatic, content-based minimum: with min-width: 0 an auto track can
            // be as narrow as the grid needs, and a long nowrap text no longer makes it as wide as itself.
            const auto& min_w = el->src_el()->css().get_min_width();
            if(!min_w.is_predefined() && el->src_el()->css().get_width().is_predefined())
            {
                const float set_min = static_cast<float>(el->render_offset_width()) +
                                      (min_w.units() == css_units_percentage ? 0.0f : static_cast<float>(min_w.calc_percent(0_px)));
                item.min_contribution = std::min(item.min_contribution, std::max(set_min, 0.0f));
            }
            item.measured = true;
        }

        float to_px(const css_length& len, const render_item* container, float percent_base)
        {
            return static_cast<float>(container->src_el()->get_document()->to_pixels(
                len, container->css().get_font_metrics(), pixel_t(percent_base)));
        }

        // css-grid-2 §12; contributions(item) returns {min-content, max-content}
        void size_tracks(std::vector<track>& tracks, std::vector<grid_item*>& items, bool is_columns, float avail,
                         bool avail_definite, float gap, bool stretch_auto, const render_item* container,
                         const std::function<std::pair<float, float>(grid_item&)>& contributions,
                         float* min_content_size = nullptr)
        {
            size_t n = tracks.size();
            if(n == 0) return;

            auto start_of = [&](grid_item* it) { return is_columns ? it->col.start : it->row.start; };
            auto span_of  = [&](grid_item* it) { return is_columns ? it->col.span : it->row.span; };

            // 1. Initialize track sizes
            for(auto& t : tracks)
            {
                if(t.collapsed)
                {
                    t.base = t.limit = 0;
                    continue;
                }
                const auto& mn = t.size.min;
                const auto& mx = t.size.max;
                t.base         = 0;
                if(mn.kind == track_breadth::k_length) t.base = to_px(mn.len, container, 0);
                else if(mn.kind == track_breadth::k_percentage && avail_definite) t.base = to_px(mn.len, container, avail);

                if(mx.kind == track_breadth::k_length) t.limit = to_px(mx.len, container, 0);
                else if(mx.kind == track_breadth::k_percentage && avail_definite) t.limit = to_px(mx.len, container, avail);
                else t.limit = infinite;
                if(t.limit < t.base) t.limit = t.base;
            }

            auto min_is_intrinsic = [&](const track& t) {
                return t.size.min.is_intrinsic() || (t.size.min.kind == track_breadth::k_percentage && !avail_definite);
            };
            auto max_is_intrinsic = [&](const track& t) {
                return t.size.max.is_intrinsic() || (t.size.max.kind == track_breadth::k_percentage && !avail_definite);
            };
            auto crosses_flex = [&](grid_item* it) {
                for(int i = start_of(it); i < start_of(it) + span_of(it); i++)
                {
                    if(tracks[i].is_flex()) return true;
                }
                return false;
            };

            // 2. Resolve intrinsic track sizes
            std::vector<float> grow(n, -1);
            std::vector<grid_item*> sorted = items;
            std::stable_sort(sorted.begin(), sorted.end(),
                             [&](grid_item* a, grid_item* b) { return span_of(a) < span_of(b); });

            for(auto* it : sorted)
            {
                int s    = start_of(it);
                int span = span_of(it);
                if(crosses_flex(it)) continue;
                // measuring renders the item, so only for intrinsic tracks
                bool intrinsic = false;
                for(int i = s; i < s + span && !intrinsic; i++)
                {
                    intrinsic = !tracks[i].collapsed && (min_is_intrinsic(tracks[i]) || max_is_intrinsic(tracks[i]));
                }
                if(!intrinsic) continue;
                auto [min_c, max_c] = contributions(*it);

                if(span == 1)
                {
                    auto& t = tracks[s];
                    if(t.collapsed) continue;
                    if(min_is_intrinsic(t))
                    {
                        float c = t.size.min.kind == track_breadth::k_max_content ? max_c : min_c;
                        if(t.size.min.kind == track_breadth::k_auto && !max_is_intrinsic(t) && t.limit < infinite)
                            c = std::min(c, t.limit);
                        t.base = std::max(t.base, c);
                    }
                    if(max_is_intrinsic(t))
                    {
                        float c = max_c;
                        if(t.size.max.kind == track_breadth::k_min_content) c = min_c;
                        if(t.size.max.kind == track_breadth::k_fit_content)
                            c = std::min(max_c, std::max(min_c, to_px(t.size.max.len, container, avail_definite ? avail : 0)));
                        grow[s] = std::max(grow[s], c);
                    }
                } else
                {
                    float spanned_base  = gap * static_cast<float>(span - 1);
                    float spanned_limit = spanned_base;
                    std::vector<int> intrinsic_min;
                    std::vector<int> intrinsic_max;
                    for(int i = s; i < s + span; i++)
                    {
                        spanned_base += tracks[i].base;
                        spanned_limit += grow[i] >= 0 ? grow[i] : (tracks[i].limit < infinite ? tracks[i].limit : tracks[i].base);
                        if(tracks[i].collapsed) continue;
                        if(min_is_intrinsic(tracks[i])) intrinsic_min.push_back(i);
                        if(max_is_intrinsic(tracks[i])) intrinsic_max.push_back(i);
                    }
                    if(min_c > spanned_base && !intrinsic_min.empty())
                    {
                        float add = (min_c - spanned_base) / static_cast<float>(intrinsic_min.size());
                        for(int i : intrinsic_min) tracks[i].base += add;
                    }
                    if(max_c > spanned_limit && !intrinsic_max.empty())
                    {
                        float add = (max_c - spanned_limit) / static_cast<float>(intrinsic_max.size());
                        for(int i : intrinsic_max) grow[i] = std::max(grow[i], 0.0f) + add;
                    }
                }
            }
            for(size_t i = 0; i < n; i++)
            {
                auto& t = tracks[i];
                if(t.collapsed) continue;
                if(max_is_intrinsic(t)) t.limit = std::max(t.base, grow[i] >= 0 ? grow[i] : t.base);
                if(t.limit < t.base) t.limit = t.base;
            }

            for(auto* it : sorted)
            {
                if(!crosses_flex(it)) continue;
                int   s     = start_of(it);
                int   span  = span_of(it);
                float sum   = gap * static_cast<float>(span - 1);
                std::vector<int> flex_tracks;
                for(int i = s; i < s + span; i++)
                {
                    sum += tracks[i].base;
                    if(tracks[i].is_flex() && !tracks[i].collapsed && min_is_intrinsic(tracks[i])) flex_tracks.push_back(i);
                }
                if(flex_tracks.empty()) continue;
                // spanning a flexible track: automatic minimum is 0, css-grid-1 §6.6
                if(span > 1 && it->el->src_el()->css().get_min_width().is_predefined() && is_columns) continue;
                if(span > 1 && it->el->src_el()->css().get_min_height().is_predefined() && !is_columns) continue;
                float min_c = contributions(*it).first;
                if(min_c > sum)
                {
                    float add = (min_c - sum) / static_cast<float>(flex_tracks.size());
                    for(int i : flex_tracks) tracks[i].base += add;
                }
            }

            float total_gaps = 0;
            {
                int visible = 0;
                for(auto& t : tracks)
                    if(!t.collapsed) visible++;
                total_gaps = gap * static_cast<float>(std::max(0, visible - 1));
            }
            auto sum_base = [&]() {
                float s = total_gaps;
                for(auto& t : tracks) s += t.base;
                return s;
            };
            if(min_content_size) *min_content_size = sum_base();

            // 3. Maximize tracks
            if(avail_definite)
            {
                float free = avail - sum_base();
                for(int iter = 0; free > 0.01f && iter < 10; iter++)
                {
                    std::vector<track*> growable;
                    for(auto& t : tracks)
                        if(!t.collapsed && !t.is_flex() && t.limit > t.base) growable.push_back(&t);
                    if(growable.empty()) break;
                    float share = free / static_cast<float>(growable.size());
                    for(auto* t : growable)
                    {
                        float add = std::min(share, t->limit - t->base);
                        t->base  += add;
                        free     -= add;
                    }
                }
            } else
            {
                for(auto& t : tracks)
                    if(!t.collapsed && !t.is_flex() && t.limit < infinite) t.base = t.limit;
            }

            // 4. Expand flexible tracks
            bool has_flex = std::any_of(tracks.begin(), tracks.end(), [](const track& t) { return t.is_flex() && !t.collapsed; });
            if(has_flex)
            {
                float fr = 0;
                if(avail_definite)
                {
                    std::vector<bool> inflexible(n, false);
                    for(int iter = 0; iter < 10; iter++)
                    {
                        float leftover  = avail - total_gaps;
                        float flex_sum  = 0;
                        for(size_t i = 0; i < n; i++)
                        {
                            if(tracks[i].collapsed) continue;
                            if(tracks[i].is_flex() && !inflexible[i]) flex_sum += tracks[i].size.max.flex;
                            else leftover -= tracks[i].base;
                        }
                        fr = flex_sum > 0 ? std::max(0.0f, leftover) / std::max(flex_sum, 1.0f) : 0;
                        bool restart = false;
                        for(size_t i = 0; i < n; i++)
                        {
                            if(tracks[i].is_flex() && !inflexible[i] && !tracks[i].collapsed &&
                               fr * tracks[i].size.max.flex < tracks[i].base)
                            {
                                inflexible[i] = true;
                                restart       = true;
                            }
                        }
                        if(!restart) break;
                    }
                } else
                {
                    for(auto& t : tracks)
                    {
                        if(!t.is_flex() || t.collapsed) continue;
                        float f = t.size.max.flex;
                        fr      = std::max(fr, f > 1 ? t.base / f : t.base);
                    }
                    for(auto* it : items)
                    {
                        if(!crosses_flex(it)) continue;
                        int   s        = start_of(it);
                        float max_c    = contributions(*it).second;
                        float flex_sum = 0;
                        float fixed    = gap * static_cast<float>(span_of(it) - 1);
                        for(int i = s; i < s + span_of(it); i++)
                        {
                            if(tracks[i].is_flex()) flex_sum += tracks[i].size.max.flex;
                            else fixed += tracks[i].base;
                        }
                        if(flex_sum > 0) fr = std::max(fr, (max_c - fixed) / std::max(flex_sum, 1.0f));
                    }
                }
                // Blink sizes the flexible tracks in LayoutUnits (1/64 px, floored), carrying what each loses to the
                // next (1000px as 1fr 1fr 1fr: 333.328125, 333.328125, 333.34375; 973 x 1fr still fills 100px)
                track* last_flex = nullptr;
                double leftover  = 0;
                for(auto& t : tracks)
                {
                    if(!t.is_flex() || t.collapsed) continue;
                    double want = (double) fr * t.size.max.flex + leftover;
                    if(want > t.base)
                    {
                        t.base   = (float) (std::floor(want * 64 + 1e-6) / 64);
                        leftover = want - t.base;
                    }
                    last_flex = &t;
                }
                if(avail_definite && last_flex)
                {
                    float left = avail - total_gaps;
                    for(auto& t : tracks)
                        if(!t.collapsed) left -= t.base;
                    if(left > 0 && left < 1) last_flex->base += std::round(left * 64) / 64;
                }
            }

            // 5. Stretch auto tracks
            if(avail_definite && stretch_auto)
            {
                float free = avail - sum_base();
                if(free > 0)
                {
                    std::vector<track*> auto_tracks;
                    for(auto& t : tracks)
                        if(!t.collapsed && t.size.max.kind == track_breadth::k_auto) auto_tracks.push_back(&t);
                    for(auto* t : auto_tracks) t->base += free / static_cast<float>(auto_tracks.size());
                }
            }
        }

        float place_tracks(std::vector<track>& tracks, float gap, float avail, bool avail_definite, int distribution, bool safe = false)
        {
            float total   = 0;
            int   visible = 0;
            for(auto& t : tracks)
            {
                if(t.collapsed) continue;
                total += t.base;
                visible++;
            }
            total += gap * static_cast<float>(std::max(0, visible - 1));

            float free  = avail_definite ? avail - total : 0;
            float start = 0;
            float extra = 0; // added between tracks
            // without room, distributed values fall back to start
            if(free < 0 && (safe || distribution == flex_justify_content_space_around || distribution == flex_justify_content_space_evenly))
            {
                distribution = flex_justify_content_start;
            }
            if(free != 0 && visible > 0)
            {
                switch(distribution)
                {
                case flex_justify_content_center:
                    start = free / 2;
                    break;
                case flex_justify_content_end:
                case flex_justify_content_flex_end:
                case flex_justify_content_right:
                    start = free;
                    break;
                case flex_justify_content_space_between:
                    extra = visible > 1 && free > 0 ? free / static_cast<float>(visible - 1) : 0;
                    break;
                case flex_justify_content_space_around:
                    extra = free / static_cast<float>(visible);
                    start = extra / 2;
                    break;
                case flex_justify_content_space_evenly:
                    extra = free / static_cast<float>(visible + 1);
                    start = extra;
                    break;
                default:
                    break;
                }
            }
            float pos   = start;
            bool  first = true;
            for(auto& t : tracks)
            {
                if(!t.collapsed)
                {
                    if(!first) pos += gap + extra;
                    first = false;
                }
                t.pos  = pos;
                pos   += t.base;
            }
            return pos + (free > 0 && distribution == flex_justify_content_space_around ? extra / 2 : 0) +
                   (free > 0 && distribution == flex_justify_content_space_evenly ? extra : 0);
        }

        int align_content_to_distribution(flex_align_content ac)
        {
            switch(ac)
            {
            case flex_align_content_center:
                return flex_justify_content_center;
            case flex_align_content_end:
            case flex_align_content_flex_end:
                return flex_justify_content_end;
            case flex_align_content_space_between:
                return flex_justify_content_space_between;
            case flex_align_content_space_around:
                return flex_justify_content_space_around;
            case flex_align_content_space_evenly:
                return flex_justify_content_space_evenly;
            case flex_align_content_stretch:
                return flex_justify_content_stretch;
            default:
                return flex_justify_content_start;
            }
        }

        struct area_rect
        {
            int row_start = 0, row_end = 0, col_start = 0, col_end = 0;
        };

        void parse_areas(const css_token_vector& tokens, std::map<std::string, area_rect>& areas, int& rows, int& cols)
        {
            rows = cols = 0;
            std::vector<std::vector<std::string>> grid;
            for(const auto& tok : tokens)
            {
                if(tok.type != STRING) continue;
                std::vector<std::string> row;
                const std::string&       s = tok.str();
                size_t                   i = 0;
                while(i < s.size())
                {
                    if(isspace(static_cast<unsigned char>(s[i])))
                    {
                        i++;
                        continue;
                    }
                    size_t b = i;
                    if(s[i] == '.')
                    {
                        while(i < s.size() && s[i] == '.') i++;
                        row.emplace_back(".");
                    } else
                    {
                        while(i < s.size() && !isspace(static_cast<unsigned char>(s[i])) && s[i] != '.') i++;
                        row.push_back(s.substr(b, i - b));
                    }
                }
                if(!grid.empty() && row.size() != grid[0].size()) return; // invalid declaration
                grid.push_back(row);
            }
            if(grid.empty()) return;
            rows = static_cast<int>(grid.size());
            cols = static_cast<int>(grid[0].size());
            for(int r = 0; r < rows; r++)
            {
                for(int c = 0; c < cols; c++)
                {
                    const auto& name = grid[r][c];
                    if(name == ".") continue;
                    auto it = areas.find(name);
                    if(it == areas.end())
                    {
                        areas[name] = {r, r + 1, c, c + 1};
                    } else
                    {
                        it->second.row_start = std::min(it->second.row_start, r);
                        it->second.row_end   = std::max(it->second.row_end, r + 1);
                        it->second.col_start = std::min(it->second.col_start, c);
                        it->second.col_end   = std::max(it->second.col_end, c + 1);
                    }
                }
            }
        }

        // min_avail: a definite min size; with it the fewest repetitions that fill it
        axis_info build_axis(const track_list& list, const css_token_vector& auto_tokens, int min_tracks, float avail,
                             bool avail_definite, float gap, const render_item* container, float min_avail = -1)
        {
            axis_info axis;
            axis.tracks = list.tracks;
            axis.names  = list.names;
            axis.auto_fit.assign(axis.tracks.size(), false);

            if(list.has_auto_repeat)
            {
                auto fixed_size = [&](const track_size& t) {
                    auto px = [&](const track_breadth& b) {
                        if(b.kind == track_breadth::k_length) return to_px(b.len, container, 0);
                        if(b.kind == track_breadth::k_percentage && avail_definite) return to_px(b.len, container, avail);
                        return -1.0f;
                    };
                    float most = px(t.max), least = px(t.min);
                    return most >= 0 ? std::max(most, least) : std::max(least, 0.0f);
                };
                float other = 0;
                for(const auto& t : list.tracks) other += fixed_size(t);
                float rep = 0;
                for(const auto& t : list.repeat_tracks) rep += fixed_size(t);

                int count = 1;
                if(avail_definite && rep > 0)
                {
                    float other_gaps = gap * static_cast<float>(list.tracks.size());
                    float n          = (avail - other - other_gaps + gap) / (rep + gap * static_cast<float>(list.repeat_tracks.size()));
                    float f          = std::floor(n + 0.001f);
                    count            = f >= 1000 ? 1000 : (f >= 1 ? static_cast<int>(f) : 1); // no float->int UB
                } else if(!avail_definite && min_avail > 0 && rep > 0)
                {
                    float other_gaps = gap * static_cast<float>(list.tracks.size());
                    float n          = (min_avail - other - other_gaps + gap) / (rep + gap * static_cast<float>(list.repeat_tracks.size()));
                    float c          = std::ceil(n - 0.001f);
                    count            = c >= 1000 ? 1000 : (c >= 1 ? static_cast<int>(c) : 1);
                }

                axis_info expanded;
                expanded.names.resize(1);
                auto add_names = [&](const line_names& ln) {
                    auto& dst = expanded.names.back();
                    dst.insert(dst.end(), ln.begin(), ln.end());
                };
                for(size_t i = 0; i <= list.tracks.size(); i++)
                {
                    if(i == list.auto_repeat_pos)
                    {
                        for(int r = 0; r < count && expanded.tracks.size() < static_cast<size_t>(max_tracks); r++)
                        {
                            for(size_t t = 0; t < list.repeat_tracks.size(); t++)
                            {
                                add_names(list.repeat_names[t]);
                                expanded.tracks.push_back(list.repeat_tracks[t]);
                                expanded.auto_fit.push_back(list.auto_fit);
                                expanded.names.emplace_back();
                            }
                            add_names(list.repeat_names.back());
                        }
                    }
                    if(i < list.names.size()) add_names(list.names[i]);
                    if(i < list.tracks.size())
                    {
                        expanded.tracks.push_back(list.tracks[i]);
                        expanded.auto_fit.push_back(false);
                        expanded.names.emplace_back();
                    }
                }
                axis.tracks   = expanded.tracks;
                axis.names    = expanded.names;
                axis.auto_fit = expanded.auto_fit;
            }

            track_list auto_list;
            if(parse_track_list(auto_tokens, auto_list, false)) axis.auto_sizes = auto_list.tracks;

            // areas may define more tracks than the template; grid-auto-* sizes them
            size_t template_count = axis.tracks.size();
            while(static_cast<int>(axis.tracks.size()) < min_tracks)
            {
                size_t     i = axis.tracks.size() - template_count;
                track_size ts;
                if(!axis.auto_sizes.empty()) ts = axis.auto_sizes[i % axis.auto_sizes.size()];
                axis.tracks.push_back(ts);
                axis.auto_fit.push_back(false);
            }
            axis.names.resize(axis.tracks.size() + 1);
            return axis;
        }

        flex_align_items resolve_self_alignment(flex_align_items self, flex_align_items items)
        {
            int v = (self & 0xFF) == flex_align_items_auto ? items : self;
            if((v & 0xFF) == flex_align_items_anchor_center) return flex_align_items_center;
            return static_cast<flex_align_items>(v & 0xFF);
        }
    } // namespace

    struct grid_abspos_info
    {
        axis_info          cols;
        axis_info          rows;
        // in the content box, implicit tracks included
        std::vector<float> col_start, col_end, row_start, row_end;
    };

    namespace
    {
        bool is_subgrid_value(const css_token_vector& tokens)
        {
            for(const auto& t : tokens)
            {
                if(t.type == WHITESPACE) continue;
                return t.type == IDENT && t.ident() == "subgrid";
            }
            return false;
        }

        // subgrid <line-name-list>: span + 1 names
        std::vector<line_names> subgrid_line_names(const css_token_vector& tokens, int span)
        {
            std::vector<line_names> before, fill, after;
            bool                    seen_fill = false, seen_subgrid = false;
            for(const auto& tok : tokens)
            {
                if(tok.type == WHITESPACE) continue;
                if(!seen_subgrid)
                {
                    seen_subgrid = true;
                    continue;
                }
                auto& dst = seen_fill ? after : before;
                if(tok.type == SQUARE_BLOCK) dst.push_back(parse_line_names(tok));
                else if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "repeat")
                {
                    auto args = split_args(tok.value);
                    if(args.size() != 2 || args[0].size() != 1) continue;
                    std::vector<line_names> group;
                    for(const auto& t : args[1])
                    {
                        if(t.type == SQUARE_BLOCK) group.push_back(parse_line_names(t));
                    }
                    const css_token& count = args[0][0];
                    if(count.ident() == "auto-fill" && !seen_fill)
                    {
                        seen_fill = true;
                        fill      = group;
                    } else if(count.type == NUMBER && count.n.number >= 1)
                    {
                        for(int i = 0; i < static_cast<int>(std::min(count.n.number, 1000.0f)); i++)
                        {
                            dst.insert(dst.end(), group.begin(), group.end());
                        }
                    }
                }
            }
            std::vector<line_names> ret = before;
            const int               lines = span + 1;
            if(!fill.empty())
            {
                int room = lines - static_cast<int>(before.size() + after.size());
                for(int n = room / static_cast<int>(fill.size()); n > 0; n--) ret.insert(ret.end(), fill.begin(), fill.end());
            }
            ret.insert(ret.end(), after.begin(), after.end());
            ret.resize(static_cast<size_t>(std::max(lines, 0)));
            return ret;
        }

        void subgrid_tracks(track_list& list, const std::vector<float>& sizes, int span)
        {
            list = track_list();
            int n = sizes.empty() ? span : static_cast<int>(sizes.size());
            for(int i = 0; i < n; i++)
            {
                track_size ts;
                if(!sizes.empty())
                {
                    ts.min.kind = ts.max.kind = track_breadth::k_length;
                    ts.min.len = ts.max.len = css_length(std::max(0.0f, sizes[static_cast<size_t>(i)]), css_units_px);
                }
                list.add_track(ts);
            }
            list.names.resize(list.tracks.size() + 1);
        }
    } // namespace

    namespace
    {
        // shared by layout and compute_intrinsic
        struct grid_setup
        {
            float                  column_gap       = 0;
            float                  row_gap          = 0;
            float                  avail_height     = 0;
            bool                   avail_height_def = false;
            bool                   sub_cols         = false;
            bool                   sub_rows         = false;
            axis_info              cols;
            axis_info              rows;
            std::vector<grid_item> items;
            std::vector<track>     col_tracks;
            std::vector<track>     row_tracks;
        };

        void setup_grid(render_item_grid* self, const containing_block_context& self_size, bool measuring, grid_setup& g);

        // subgrid items size the parent's columns, plus the subgrid's edges and gaps
        void subgrid_column_items(render_item_grid* sg, const grid_item& it, float column_gap,
                                  const std::vector<line_names>& names, const containing_block_context& self_size,
                                  formatting_context* fmt_ctx, std::vector<grid_item>& out)
        {
            const int   saved_span  = sg->m_sub_col_span;
            const auto  saved_cols  = sg->m_sub_cols;
            const float saved_gap   = sg->m_sub_col_gap;
            const auto  saved_names = sg->m_sub_col_names;
            const auto& sc          = sg->src_el()->css();
            const float own_gap     = sc.column_gap_normal() ? column_gap : static_cast<float>(sc.get_column_gap().calc_percent(0_px));
            sg->m_sub_col_span      = it.col.span;
            sg->m_sub_cols.assign(it.col.span, 0.0f);
            sg->m_sub_col_gap   = own_gap;
            sg->m_sub_col_names = names;
            grid_setup inner;
            setup_grid(sg, self_size, false, inner);
            sg->m_sub_col_span  = saved_span;
            sg->m_sub_cols      = saved_cols;
            sg->m_sub_col_gap   = saved_gap;
            sg->m_sub_col_names = saved_names;
            it.el->calc_outlines(self_size.render_width);
            const float  delta = (own_gap - column_gap) / 2;
            const size_t first = out.size();
            for(auto& c : inner.items)
            {
                grid_item v;
                v.el        = c.el;
                v.src_order = c.src_order;
                v.row       = it.row;
                v.col.start = it.col.start + std::min(c.col.start, it.col.span - 1);
                v.col.span  = std::max(1, std::min(c.col.span, it.col.span - (v.col.start - it.col.start)));
                auto* nested = dynamic_cast<render_item_grid*>(c.el.get());
                if(nested && nested->subgrid_columns())
                {
                    std::vector<line_names> nested_names;
                    for(int i = 0; i <= v.col.span; i++)
                    {
                        size_t line = static_cast<size_t>(v.col.start - it.col.start + i);
                        nested_names.push_back(line < inner.cols.names.size() ? inner.cols.names[line] : line_names());
                    }
                    subgrid_column_items(nested, v, own_gap, nested_names, self_size, fmt_ctx, out);
                    continue;
                }
                measure_item_width(v, self_size, fmt_ctx);
                out.push_back(std::move(v));
            }
            const float left = static_cast<float>(sg->content_offset_left()), right = static_cast<float>(sg->content_offset_right());
            bool        at_start = false, at_end = false;
            for(size_t k = first; k < out.size(); k++)
            {
                auto&     v     = out[k];
                const int lo    = v.col.start - it.col.start, hi = lo + v.col.span;
                float     extra = (lo == 0 ? left : delta) + (hi == it.col.span ? right : delta);
                at_start        = at_start || lo == 0;
                at_end          = at_end || hi == it.col.span;
                v.min_width += extra;
                v.max_width += extra;
                v.min_contribution += extra;
            }
            // empty edge columns still take the subgrid's margin, border and padding
            auto edge = [&](int col, float size) {
                grid_item v;
                v.el               = it.el;
                v.src_order        = it.src_order;
                v.row              = it.row;
                v.col.start        = col;
                v.col.span         = 1;
                v.measured         = true;
                v.min_width        = size;
                v.max_width        = size;
                v.min_contribution = size;
                out.push_back(std::move(v));
            };
            if(it.col.span == 1 && !at_start && !at_end) edge(it.col.start, left + right);
            else
            {
                if(!at_start) edge(it.col.start, left);
                if(!at_end) edge(it.col.start + it.col.span - 1, right);
            }
        }

        // column subgrids give their items instead of themselves
        void column_items(render_item_grid* self, std::vector<grid_item>& items, float column_gap,
                          const containing_block_context& self_size, formatting_context* fmt_ctx,
                          std::vector<grid_item>& sub_items, std::vector<grid_item*>& ptrs, const axis_info& cols)
        {
            std::vector<size_t> keep;
            for(size_t n = 0; n < items.size(); n++)
            {
                auto& it = items[n];
                auto* sg = dynamic_cast<render_item_grid*>(it.el.get());
                if(!sg || !sg->subgrid_columns() || it.col.span <= 0)
                {
                    keep.push_back(n);
                    continue;
                }
                std::vector<line_names> names;
                for(int i = 0; i <= it.col.span; i++)
                {
                    size_t line = static_cast<size_t>(it.col.start + i);
                    names.push_back(line < cols.names.size() ? cols.names[line] : line_names());
                }
                subgrid_column_items(sg, it, column_gap, names, self_size, fmt_ctx, sub_items);
            }
            for(size_t n : keep) ptrs.push_back(&items[n]);
            for(auto& v : sub_items) ptrs.push_back(&v);
        }

        void setup_grid(render_item_grid* self, const containing_block_context& self_size, bool measuring, grid_setup& g)
        {
        const auto& css_             = self->css();
        float       avail_width      = static_cast<float>(self_size.render_width.value);
        float&      avail_height     = g.avail_height;
        bool&       avail_height_def = g.avail_height_def;
        float&      column_gap       = g.column_gap;
        float&      row_gap          = g.row_gap;
        bool&       sub_cols         = g.sub_cols;
        bool&       sub_rows         = g.sub_rows;
        axis_info&  cols             = g.cols;
        axis_info&  rows             = g.rows;
        auto&       items            = g.items;
        auto&       col_tracks       = g.col_tracks;
        auto&       row_tracks       = g.row_tracks;
        avail_height_def         = self_size.height.type != containing_block_context::cbc_value_type_auto;
        avail_height             = avail_height_def ? static_cast<float>(self_size.height.value - self->box_sizing_height()) : 0;
        if(avail_height < 0) avail_height = 0;

        column_gap       = static_cast<float>(css_.get_column_gap().calc_percent(self_size.render_width));
        row_gap          = css_.get_row_gap().has_percentage()
                               ? (avail_height_def ? static_cast<float>(css_.get_row_gap().calc_percent(pixel_t(avail_height))) : 0)
                               : static_cast<float>(css_.get_row_gap().calc_percent(0_px));

        std::map<std::string, area_rect> areas;
        int                              area_rows = 0, area_cols = 0;
        parse_areas(css_.get_grid_template_areas(), areas, area_rows, area_cols);

        track_list col_list, row_list;
        if(!parse_track_list(css_.get_grid_template_columns(), col_list)) parse_track_list({}, col_list);
        if(!parse_track_list(css_.get_grid_template_rows(), row_list)) parse_track_list({}, row_list);
        sub_cols = !measuring && self->m_sub_col_span > 0 && self->subgrid_columns();
        sub_rows = self->m_sub_row_span > 0 && self->subgrid_rows();
        auto sub_names = [](track_list& list, const css_token_vector& tokens, int span, const std::vector<line_names>& parent) {
            auto own = subgrid_line_names(tokens, span);
            list.names.resize(static_cast<size_t>(span) + 1);
            for(size_t i = 0; i < list.names.size(); i++)
            {
                if(i < own.size()) list.names[i] = own[i];
                if(i < parent.size()) list.names[i].insert(list.names[i].end(), parent[i].begin(), parent[i].end());
            }
        };
        if(sub_cols)
        {
            subgrid_tracks(col_list, self->m_sub_cols, self->m_sub_col_span);
            sub_names(col_list, css_.get_grid_template_columns(), self->m_sub_col_span, self->m_sub_col_names);
            column_gap = self->m_sub_col_gap;
        }
        if(sub_rows)
        {
            subgrid_tracks(row_list, self->m_sub_rows, self->m_sub_row_span);
            sub_names(row_list, css_.get_grid_template_rows(), self->m_sub_row_span, self->m_sub_row_names);
            row_gap = self->m_sub_row_gap;
            if(!self->m_sub_rows.empty())
            {
                float total = row_gap * static_cast<float>(self->m_sub_rows.size() - 1);
                for(float r : self->m_sub_rows) total += std::max(0.0f, r);
                avail_height     = total;
                avail_height_def = true;
            }
        }

        {
            // at an indefinite width, min-width sets the auto-repeat count
            float rep_avail = avail_width, rep_min = -1;
            bool  rep_def   = !measuring;
            if(measuring && self_size.min_width.type != containing_block_context::cbc_value_type_none)
            {
                rep_min = static_cast<float>(self_size.min_width.value);
            }
            cols = build_axis(col_list, css_.get_grid_auto_columns(), area_cols, rep_avail, rep_def, column_gap, self, rep_min);
        }
        rows = build_axis(row_list, css_.get_grid_auto_rows(), area_rows, avail_height, avail_height_def, row_gap, self);

        // implicit line names <name>-start and <name>-end, after the declared ones
        auto declare_count = [](axis_info& axis) {
            axis.declared_names.clear();
            for(const auto& names : axis.names) axis.declared_names.push_back(names.size());
        };
        declare_count(rows);
        declare_count(cols);
        for(const auto& [name, rc] : areas)
        {
            rows.names[rc.row_start].push_back(name + "-start");
            rows.names[rc.row_end].push_back(name + "-end");
            cols.names[rc.col_start].push_back(name + "-start");
            cols.names[rc.col_end].push_back(name + "-end");
        }

        int                    src_order = 0;
        for(const auto& el : self->children())
        {
            auto pos = el->src_el()->css().get_position();
            if(pos == element_position_absolute || pos == element_position_fixed) continue;
            if(el->src_el()->css().get_display() == display_none) continue;
            grid_item item;
            item.el        = el;
            item.order     = el->src_el()->css().get_order();
            item.src_order = src_order++;
            const auto& ec = el->src_el()->css();
            item.row       = resolve_placement(parse_grid_line(ec.get_grid_row_start()), parse_grid_line(ec.get_grid_row_end()), rows);
            item.col =
                resolve_placement(parse_grid_line(ec.get_grid_column_start()), parse_grid_line(ec.get_grid_column_end()), cols);
            // no implicit tracks in subgridded axes
            auto clamp = [](placement& p, int n) {
                if(n <= 0) return;
                p.span = std::min(p.span, n);
                if(!p.definite) return;
                int s = std::clamp(p.start, 0, n), e = std::clamp(p.start + p.span, 0, n);
                if(e <= s)
                {
                    if(s >= n) s = n - 1;
                    e = s + 1;
                }
                p.start = s;
                p.span  = e - s;
            };
            if(sub_cols) clamp(item.col, self->m_sub_col_span);
            if(sub_rows) clamp(item.row, self->m_sub_row_span);
            items.push_back(item);
        }
        std::stable_sort(items.begin(), items.end(), [](const grid_item& a, const grid_item& b) { return a.order < b.order; });

        // css-grid-2 §8.5 auto-placement
        int  flow        = css_.get_grid_auto_flow();
        bool column_flow = (flow & grid_auto_flow_column) != 0;
        bool dense       = (flow & grid_auto_flow_dense) != 0;

        auto major_of = [&](grid_item& it) -> placement& { return column_flow ? it.col : it.row; };
        auto minor_of = [&](grid_item& it) -> placement& { return column_flow ? it.row : it.col; };

        int minor_count = static_cast<int>(column_flow ? rows.tracks.size() : cols.tracks.size());
        for(auto& it : items)
        {
            placement& mn = minor_of(it);
            minor_count   = std::max(minor_count, mn.definite ? mn.start + mn.span : mn.span);
        }
        minor_count = std::max(minor_count, 1);

        std::vector<std::vector<bool>> occupied; // [major][minor]
        auto ensure_major = [&](int count) {
            while(static_cast<int>(occupied.size()) < count) occupied.emplace_back(static_cast<size_t>(minor_count), false);
        };
        // -1 if free, else the last occupied minor index, so the scan can skip past it
        auto blocker = [&](int major, int minor, int major_span, int minor_span) {
            ensure_major(major + major_span);
            for(int b = minor + minor_span - 1; b >= minor; b--)
                for(int a = major; a < major + major_span; a++)
                    if(occupied[a][b]) return b;
            return -1;
        };
        auto fits = [&](int major, int minor, int major_span, int minor_span) {
            if(minor + minor_span > minor_count) return false;
            return blocker(major, minor, major_span, minor_span) < 0;
        };
        auto occupy = [&](grid_item& it) {
            placement& mj = major_of(it);
            placement& mn = minor_of(it);
            ensure_major(mj.start + mj.span);
            for(int a = mj.start; a < mj.start + mj.span; a++)
                for(int b = mn.start; b < mn.start + mn.span; b++)
                    occupied[a][b] = true;
        };

        // 1. Items with definite positions in both axes
        for(auto& it : items)
        {
            if(it.row.definite && it.col.definite) occupy(it);
        }
        // 2. Items locked to a major track
        std::map<int, int> major_cursor;
        for(auto& it : items)
        {
            placement& mj = major_of(it);
            placement& mn = minor_of(it);
            if(!mj.definite || mn.definite) continue;
            int start = dense ? 0 : major_cursor[mj.start];
            while(start + mn.span <= minor_count)
            {
                int b = blocker(mj.start, start, mj.span, mn.span);
                if(b < 0) break;
                start = b + 1;
            }
            if(start + mn.span > minor_count) start = 0; // doesn't fit: overlap at the start
            mn.start                = start;
            mn.definite             = true;
            major_cursor[mj.start]  = start + mn.span;
            occupy(it);
        }
        // 3. Remaining items
        int cursor_major = 0, cursor_minor = 0;
        for(auto& it : items)
        {
            placement& mj = major_of(it);
            placement& mn = minor_of(it);
            if(mj.definite) continue;
            if(dense)
            {
                cursor_major = 0;
                cursor_minor = 0;
            }
            int last_major = max_tracks - mj.span;
            if(mn.definite)
            {
                if(!dense && mn.start < cursor_minor) cursor_major++;
                cursor_minor = mn.start;
                cursor_major = std::min(cursor_major, last_major);
                while(cursor_major < last_major && !fits(cursor_major, mn.start, mj.span, mn.span)) cursor_major++;
            } else
            {
                cursor_major = std::min(cursor_major, last_major);
                for(;;)
                {
                    bool placed = false;
                    while(cursor_minor + mn.span <= minor_count)
                    {
                        int b = blocker(cursor_major, cursor_minor, mj.span, mn.span);
                        if(b < 0)
                        {
                            placed = true;
                            break;
                        }
                        cursor_minor = b + 1;
                    }
                    if(placed) break;
                    cursor_minor = 0;
                    if(cursor_major >= last_major) break; // grid is full: overlap at the start of the last track
                    cursor_major++;
                }
                mn.start    = cursor_minor;
                mn.definite = true;
            }
            mj.start    = cursor_major;
            mj.definite = true;
            occupy(it);
            cursor_minor = mn.start + mn.span;
        }

        int col_count = static_cast<int>(cols.tracks.size());
        int row_count = static_cast<int>(rows.tracks.size());
        for(auto& it : items)
        {
            col_count = std::max(col_count, it.col.start + it.col.span);
            row_count = std::max(row_count, it.row.start + it.row.span);
        }
        col_tracks.assign(static_cast<size_t>(col_count), track());
        row_tracks.assign(static_cast<size_t>(row_count), track());
        for(int i = 0; i < col_count; i++) col_tracks[i].size = cols.track(i);
        for(int i = 0; i < row_count; i++) row_tracks[i].size = rows.track(i);

        auto collapse_auto_fit = [&](std::vector<track>& tracks, const axis_info& axis, bool is_col) {
            for(size_t i = 0; i < axis.auto_fit.size() && i < tracks.size(); i++)
            {
                if(!axis.auto_fit[i]) continue;
                bool used = std::any_of(items.begin(), items.end(), [&](const grid_item& it) {
                    const placement& p = is_col ? it.col : it.row;
                    return static_cast<int>(i) >= p.start && static_cast<int>(i) < p.start + p.span;
                });
                if(!used) tracks[i].collapsed = true;
            }
        };
        collapse_auto_fit(col_tracks, cols, true);
        collapse_auto_fit(row_tracks, rows, false);
        }
    } // namespace

    // css-grid-2 §5.2, without laying out the items
    void render_item_grid::compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx,
                                             pixel_t& min_content, pixel_t& max_content, pixel_t& content_min)
    {
        if(!computes_intrinsic() || vertical_flow() != 0 || fx().m_in_vertical)
        {
            render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
            return;
        }
        calc_outlines(cb.render_width);
        containing_block_context inner =
            calculate_containing_block_context(cb).new_width(0_px, containing_block_context::size_mode_content);
        inner.intrinsic    = true; // item size percentages are cyclic
        inner.width        = 0_px;
        inner.render_width = 0_px;

        grid_setup g;
        setup_grid(this, inner, true, g);
        std::vector<grid_item*> ptrs;
        std::vector<grid_item>  sub_items;
        column_items(this, g.items, g.column_gap, inner, fmt_ctx, sub_items, ptrs, g.cols);
        const bool contained = css().contains_inline_size();
        auto contributions = [&](grid_item& it) -> std::pair<float, float> {
            if(contained) return {0.0f, 0.0f};
            measure_item_width(it, inner, fmt_ctx);
            return {it.min_contribution, it.max_width};
        };
        float min_w = 0;
        size_tracks(g.col_tracks, ptrs, true, 0, false, g.column_gap, false, this, contributions, &min_w);
        float max_w = place_tracks(g.col_tracks, g.column_gap, 0, false, flex_justify_content_start);
        finish_intrinsic(pixel_t(min_w), pixel_t(max_w), min_content, max_content, content_min);
    }

    // subgrids take their parent's tracks; aspect-ratio may give the width, but only from a height that is set (with an
    // auto height the width is the content's, as without it: github.com's footer grid of cards has a ratio and was laid
    // out at its max-content width, every card too, on each layout a script asked for)
    bool render_item_grid::computes_intrinsic() const
    {
        bool has_subgrid = std::any_of(m_children.begin(), m_children.end(), [](const std::shared_ptr<render_item>& c) {
            auto* g = dynamic_cast<render_item_grid*>(c.get());
            return g && g->subgrid_columns();
        });
        const auto& c = css();
        // min-height: 0 gives no width
        auto set = [](const css_length& l) { return !l.is_predefined() && (l.calc() || l.has_percentage() || l.val() != 0); };
        const bool ratio_width =
            c.get_aspect_ratio() > 0 && (!c.get_height().is_predefined() || set(c.get_min_height()) || !c.get_max_height().is_predefined());
        return intrinsic_used("gridbox") && c.get_writing_mode() == writing_mode_horizontal_tb && !subgrid_columns() && !ratio_width &&
               !has_subgrid;
    }

    bool render_item_grid::containing_block_area(const std::shared_ptr<render_item>& el, position& area)
    {
        // a subgrid doesn't know its parent's line names here
        if(subgrid_columns() || subgrid_rows()) return false;
        if(!m_abspos || m_abspos->col_start.empty() || m_abspos->row_start.empty())
        {
            area = position(0_px, 0_px, m_pos.width + bx().m_padding.width(), m_pos.height + bx().m_padding.height());
            return true;
        }
        const auto& ec   = el->src_el()->css();
        const auto& info = *m_abspos;
        // a missing line is auto, which is the padding edge
        auto edges = [](const grid_line& s, const grid_line& e, const axis_info& axis, const std::vector<float>& ts,
                        const std::vector<float>& te, float pad_start, float full, float& a, float& b) {
            int lines          = static_cast<int>(ts.size()) + 1;
            int explicit_lines = static_cast<int>(axis.tracks.size()) + 1;
            auto line_of = [&](const grid_line& l, bool is_start) -> int {
                if(l.is_auto || l.is_span) return -1;
                int idx = -1;
                if(!l.name.empty())
                {
                    if(l.number == 0) idx = axis.find_line(l.name + (is_start ? "-start" : "-end"), 1);
                    if(idx < 0) idx = axis.find_line(l.name, l.number);
                } else if(l.number > 0)
                {
                    idx = l.number - 1;
                } else if(l.number < 0)
                {
                    idx = explicit_lines + l.number;
                }
                return idx >= 0 && idx < lines ? idx : -1;
            };
            int si = line_of(s, true), ei = line_of(e, false);
            if(si >= 0 && ei < 0 && e.is_span && e.name.empty() && si + e.number < lines) ei = si + e.number;
            if(ei >= 0 && si < 0 && s.is_span && s.name.empty() && ei - s.number >= 0) si = ei - s.number;
            if(si >= 0 && ei >= 0 && ei < si) std::swap(si, ei);
            if(si >= 0 && ei == si) ei = si + 1 < lines ? si + 1 : -1;
            a = si < 0 ? 0.0f : pad_start + (si < static_cast<int>(ts.size()) ? ts[static_cast<size_t>(si)] : te.back());
            b = ei < 0 ? full : pad_start + (ei > 0 ? te[static_cast<size_t>(ei - 1)] : ts.front());
            if(b < a) b = a;
        };
        float x0, x1, y0, y1;
        const bool  rtl  = css().get_direction() == direction_rtl;
        const float full = static_cast<float>(m_pos.width + bx().m_padding.width());
        edges(parse_grid_line(ec.get_grid_column_start()), parse_grid_line(ec.get_grid_column_end()), info.cols, info.col_start,
              info.col_end, static_cast<float>(rtl ? bx().m_padding.right : bx().m_padding.left), full, x0, x1);
        if(rtl)
        {
            float left = full - x1;
            x1         = full - x0;
            x0         = left;
        }
        edges(parse_grid_line(ec.get_grid_row_start()), parse_grid_line(ec.get_grid_row_end()), info.rows, info.row_start,
              info.row_end, static_cast<float>(bx().m_padding.top), static_cast<float>(m_pos.height + bx().m_padding.height()), y0, y1);
        area = position(pixel_t(x0), pixel_t(y0), pixel_t(x1 - x0), pixel_t(y1 - y0));
        return true;
    }

    pixel_t render_item_grid::get_first_baseline()
    {
        if(!m_first_baseline_item) return height() - margin_bottom();
        return m_first_baseline_item->top() + m_first_baseline_item->get_first_baseline() + content_offset_top();
    }

    pixel_t render_item_grid::get_last_baseline()
    {
        if(!m_last_baseline_item) return height() - margin_bottom();
        return m_last_baseline_item->top() + m_last_baseline_item->get_last_baseline() + content_offset_top();
    }

    bool grid_tracks_valid(const css_token_vector& tokens, bool auto_tracks)
    {
        if(!auto_tracks && is_subgrid_value(tokens)) return true;
        track_list list;
        return parse_track_list(tokens, list, !auto_tracks);
    }

    std::string render_item_grid::used_tracks(bool columns) const
    {
        // subgrid: the keyword, then one name list per line
        const int span = columns ? m_sub_col_span : m_sub_row_span;
        if(span > 0 && (columns ? subgrid_columns() : subgrid_rows()))
        {
            std::string ret = "subgrid";
            for(const auto& names : subgrid_line_names(columns ? css().get_grid_template_columns() : css().get_grid_template_rows(), span))
            {
                ret += " [";
                for(size_t i = 0; i < names.size(); i++) ret += (i ? " " : "") + names[i];
                ret += "]";
            }
            return ret;
        }
        if(!m_abspos) return "";
        const auto& start = columns ? m_abspos->col_start : m_abspos->row_start;
        const auto& end   = columns ? m_abspos->col_end : m_abspos->row_end;
        const auto& axis  = columns ? m_abspos->cols : m_abspos->rows;
        std::string ret;
        auto add_names = [&](size_t line) {
            const size_t count = line < axis.declared_names.size() ? axis.declared_names[line] : 0;
            if(!count) return;
            if(!ret.empty()) ret += ' ';
            ret += '[';
            for(size_t i = 0; i < count; i++) ret += (i ? " " : "") + axis.names[line][i];
            ret += ']';
        };
        for(size_t i = 0; i < start.size(); i++)
        {
            add_names(i);
            char buf[32];
            snprintf(buf, sizeof(buf), "%gpx", std::round((end[i] - start[i]) * 100) / 100);
            if(!ret.empty()) ret += ' ';
            ret += buf;
        }
        add_names(start.size());
        return ret;
    }

    bool render_item_grid::subgrid_columns() const { return is_subgrid_value(css().get_grid_template_columns()); }
    bool render_item_grid::subgrid_rows() const { return is_subgrid_value(css().get_grid_template_rows()); }

    std::shared_ptr<render_item> render_item_grid::init()
    {
        if(m_reused)
        {
            m_reused = false;
            return shared_from_this();
        }
        src_el()->add_render(shared_from_this());

        decltype(m_children) new_children;
        decltype(m_children) inlines;

        auto convert_inlines = [&]() {
            if(!inlines.empty())
            {
                auto not_space = std::find_if(inlines.rbegin(), inlines.rend(), [&](const std::shared_ptr<render_item>& el) {
                    return !el->is_space();
                });
                if(not_space != inlines.rend())
                {
                    inlines.erase(not_space.base(), inlines.end());
                } else
                {
                    inlines.clear();
                }
                if(!inlines.empty())
                {
                    auto anon_el = std::make_shared<html_tag>(src_el());
                    auto anon_ri = new_render<render_item_block>(anon_el);
                    for(const auto& inl : inlines)
                    {
                        anon_ri->add_child(inl);
                    }
                    anon_ri->parent(shared_from_this());
                    new_children.push_back(anon_ri->init());
                }
                inlines.clear();
            }
        };

        for(const auto& el : m_children)
        {
            if(el->src_el()->css().get_display() == display_inline_text)
            {
                if(!inlines.empty() || !el->is_white_space())
                {
                    inlines.push_back(el);
                }
            } else
            {
                convert_inlines();
                if(el->src_el()->is_block_box() || el->src_el()->is_positioned())
                {
                    el->parent(shared_from_this());
                    new_children.push_back(el->init());
                } else
                {
                    auto anon_el = std::make_shared<html_tag>(el->src_el());
                    auto anon_ri = new_render<render_item_block>(anon_el);
                    anon_ri->add_child(el->init());
                    anon_ri->parent(shared_from_this());
                    new_children.push_back(anon_ri->init());
                }
            }
        }
        convert_inlines();
        children() = new_children;
        return shared_from_this();
    }

    rendered_width render_item_grid::_render_content(pixel_t /*x*/, pixel_t /*y*/, bool /*second_pass*/,
                                                     const containing_block_context& self_size,
                                                     formatting_context*             fmt_ctx)
    {
        const auto& css_ = css();
        bool measuring    = (self_size.size_mode & containing_block_context::size_mode_content) != 0;

        float avail_width = static_cast<float>(self_size.render_width.value);
        grid_setup g_;
        setup_grid(this, self_size, measuring, g_);
        float&      avail_height     = g_.avail_height;
        bool&       avail_height_def = g_.avail_height_def;
        float&      column_gap       = g_.column_gap;
        float&      row_gap          = g_.row_gap;
        bool        sub_rows         = g_.sub_rows;
        auto&       items            = g_.items;
        auto&       col_tracks       = g_.col_tracks;
        auto&       row_tracks       = g_.row_tracks;

        std::vector<grid_item*> item_ptrs;
        for(auto& it : items) item_ptrs.push_back(&it);
        std::vector<grid_item*> col_ptrs;
        std::vector<grid_item>  sub_items;
        column_items(this, items, column_gap, self_size, fmt_ctx, sub_items, col_ptrs, g_.cols);

        // with size containment the layout still sizes tracks by the items
        const bool contained_cols = css_.contains_inline_size();
        const bool contained_rows = css_.contains_block_size();
        auto width_contributions = [&](grid_item& it) -> std::pair<float, float> {
            measure_item_width(it, self_size, fmt_ctx);
            return {it.min_contribution, it.max_width};
        };
        auto empty_contributions = [](grid_item&) -> std::pair<float, float> { return {0.0f, 0.0f}; };
        auto intrinsic_contributions = [&](grid_item& it) -> std::pair<float, float> {
            return contained_cols ? empty_contributions(it) : width_contributions(it);
        };
        auto justify_content = static_cast<int>(css_.get_flex_justify_content());
        bool stretch_columns = justify_content == flex_justify_content_normal || justify_content == flex_justify_content_stretch;
        // rtl columns are placed from the start and mirrored at the end
        const bool rtl = css_.get_direction() == direction_rtl;
        if(rtl && justify_content == flex_justify_content_left) justify_content = flex_justify_content_end;
        else if(rtl && justify_content == flex_justify_content_right) justify_content = flex_justify_content_start;

        float min_content_width = 0;
        rendered_width ret_width;
        if(measuring)
        {
            size_tracks(col_tracks, col_ptrs, true, 0, false, column_gap, false, this, intrinsic_contributions, &min_content_width);
            float max_content_width = place_tracks(col_tracks, column_gap, 0, false, flex_justify_content_start);
            ret_width.natural_width = pixel_t(max_content_width);
            ret_width.min_width     = pixel_t(min_content_width);
            // max-content capped by the available width; min-content at zero width
            float w = avail_width > 0 ? std::min(max_content_width, avail_width) : min_content_width;
            for(auto& t : col_tracks) t.base = t.limit = 0;
            size_tracks(col_tracks, col_ptrs, true, w, true, column_gap, stretch_columns, this, width_contributions);
        } else
        {
            // contributions are measured once; the second sizing is arithmetic
            std::vector<track> max_tracks = col_tracks;
            size_tracks(max_tracks, col_ptrs, true, 0, false, column_gap, false, this, intrinsic_contributions, &min_content_width);
            ret_width.natural_width = pixel_t(place_tracks(max_tracks, column_gap, 0, false, flex_justify_content_start));
            ret_width.min_width     = pixel_t(min_content_width);
            size_tracks(col_tracks, col_ptrs, true, avail_width, true, column_gap, stretch_columns, this, width_contributions);
        }
        // a zero-width probe gets the min-content width as the natural width
        if(avail_width <= 0)
        {
            ret_width.natural_width = ret_width.min_width;
        }
        const float cols_end = place_tracks(col_tracks, column_gap, avail_width, !measuring, justify_content, css_.justify_content_safe());
        const float grid_width = measuring ? cols_end : avail_width;

        auto area_width = [&](const grid_item& it) {
            const auto& first = col_tracks[it.col.start];
            const auto& last  = col_tracks[it.col.start + it.col.span - 1];
            return std::max(0.0f, last.pos + last.base - first.pos);
        };

        // edge tracks minus the subgrid's margin, border and padding
        auto subgrid_of = [](const grid_item& it) { return dynamic_cast<render_item_grid*>(it.el.get()); };
        // a nested grid of its own tracks is laid out like any item
        auto is_subgrid = [&](const grid_item& it) {
            auto* g = subgrid_of(it);
            return g && (g->subgrid_columns() || g->subgrid_rows());
        };
        auto sub_gap = [&](render_item_grid* g, bool columns, float parent_gap) {
            const auto& c = g->src_el()->css();
            if(columns ? c.column_gap_normal() : c.row_gap_normal()) return parent_gap;
            return static_cast<float>((columns ? c.get_column_gap() : c.get_row_gap()).calc_percent(0_px));
        };
        auto adjacent_gaps = [](int i, int span) { return static_cast<float>((i > 0 ? 1 : 0) + (i < span - 1 ? 1 : 0)); };
        for(auto& it : items)
        {
            auto* g = subgrid_of(it);
            if(!g) continue;
            g->m_sub_col_span = 0;
            g->m_sub_row_span = 0;
            g->m_sub_cols.clear();
            g->m_sub_rows.clear();
            auto names_of = [](const axis_info& axis, const placement& sp) {
                std::vector<line_names> ret;
                for(int i = 0; i <= sp.span; i++)
                {
                    size_t line = static_cast<size_t>(sp.start + i);
                    ret.push_back(line < axis.names.size() ? axis.names[line] : line_names());
                }
                return ret;
            };
            g->m_sub_col_names = names_of(g_.cols, it.col);
            g->m_sub_row_names = names_of(g_.rows, it.row);
            if(g->subgrid_columns() && !measuring)
            {
                it.el->calc_outlines(pixel_t(area_width(it)));
                g->m_sub_col_span = it.col.span;
                // half the gap difference goes to the tracks on each side
                g->m_sub_col_gap  = sub_gap(g, true, column_gap);
                float delta       = (column_gap - g->m_sub_col_gap) / 2;
                for(int i = 0; i < it.col.span; i++)
                {
                    g->m_sub_cols.push_back(col_tracks[it.col.start + i].base + delta * adjacent_gaps(i, it.col.span));
                }
                g->m_sub_cols.front() -= static_cast<float>(g->content_offset_left());
                g->m_sub_cols.back() -= static_cast<float>(g->content_offset_right());
            }
            if(g->subgrid_rows())
            {
                g->m_sub_row_span = it.row.span;
                g->m_sub_row_gap  = sub_gap(g, false, row_gap);
            }
        }

        auto justify_items = css_.get_justify_items();
        auto align_items   = css_.get_flex_align_items();
        for(auto& it : items)
        {
            auto&             el      = it.el;
            float             w       = area_width(it);
            flex_align_items  justify = resolve_self_alignment(el->src_el()->css().get_justify_self(), justify_items);
            // normal: start with a natural size or ratio, else stretch
            const bool        sized   = el->src_el()->is_replaced() && el->src_el()->has_natural_ratio();
            const auto&       w_css   = el->src_el()->css().get_width();
            const bool        auto_w  = (w_css.is_predefined() && (w_css.predef() == width_auto || w_css.predef() == width_stretch)) ||
                                       el->src_el()->width_is_intrinsic();
            bool              stretch = ((justify == flex_align_items_normal && !sized) || justify == flex_align_items_stretch) &&
                           auto_w &&
                           !el->src_el()->css().get_margins().left.is_predefined() &&
                           !el->src_el()->css().get_margins().right.is_predefined();
            // percentages are of the grid area; a percentage height waits for the rows
            auto in_area = [&](containing_block_context cb) {
                cb.percent_base = pixel_t(w);
                const auto& c = el->src_el()->css();
                if(c.get_height().has_percentage() || c.get_min_height().has_percentage() || c.get_max_height().has_percentage())
                {
                    cb.height = containing_block_context::typed_pixel(0_px, containing_block_context::cbc_value_type_auto);
                }
                return cb;
            };
            el->calc_outlines(pixel_t(w));
            // a baseline needs the item's lines where this layout puts them; a subgrid is laid out with its rows
            const bool measurable =
                resolve_self_alignment(static_cast<flex_align_items>(el->src_el()->css().get_flex_align_self()), align_items) !=
                    flex_align_items_baseline &&
                !is_subgrid(it);
            auto first_layout = [&](const containing_block_context& cb) {
                if(!measurable)
                {
                    el->render(0_px, 0_px, cb, fmt_ctx);
                    return;
                }
                el->measure(0_px, 0_px, cb, fmt_ctx);
                it.first_cb       = cb;
                it.first_measured = true;
            };
            if(stretch)
            {
                first_layout(in_area(self_size.new_width(pixel_t(w) - el->render_offset_width(), containing_block_context::size_mode_exact_width)));
            } else if(auto_w && !el->src_el()->is_replaced())
            {
                // shrink-to-fit; the contributions were measured with percentages of the grid
                measure_item_width(it, self_size, fmt_ctx);
                el->calc_outlines(self_size.render_width);
                float edges = static_cast<float>(el->render_offset_width());
                el->calc_outlines(pixel_t(w));
                edges = static_cast<float>(el->render_offset_width()) - edges;
                float fit = std::min(it.max_width + edges, std::max(it.min_width + edges, w));
                first_layout(in_area(self_size.new_width(pixel_t(fit) - el->render_offset_width(), containing_block_context::size_mode_exact_width)));
            } else
            {
                first_layout(in_area(self_size.new_width(pixel_t(w))));
            }
            it.height = static_cast<float>(el->height());
            // css-grid-1 §6.6: a scroll container's automatic minimum is 0, so a 0fr row with an overflow: hidden
            // item collapses (myaccount.google.com hides the nav labels under the icons that way)
            const auto& ec = el->src_el()->css();
            it.min_height  = it.height;
            if(ec.scrolls_y() && ec.get_min_height().is_predefined() &&
               ec.get_height().is_predefined())
            {
                it.min_height = static_cast<float>(el->render_offset_height());
            }
        }

        // baseline-sharing groups; rows are sized with the shifted items
        std::map<int, float> row_ascent, row_descent;
        for(auto& it : items)
        {
            const int self = it.el->src_el()->css().get_flex_align_self();
            it.baseline = resolve_self_alignment(static_cast<flex_align_items>(self), align_items) == flex_align_items_baseline;
            if(!it.baseline)
            {
                continue;
            }
            it.last_baseline = (((self & 0xFF) == flex_align_items_auto ? static_cast<int>(align_items) : self) & flex_align_items_last) != 0;
            // a last baseline is shared in the row the item ends in
            it.ascent = it.last_baseline ? it.height - static_cast<float>(it.el->get_last_baseline()) : static_cast<float>(it.el->get_first_baseline());
            auto& rows = it.last_baseline ? row_descent : row_ascent;
            int   row  = it.last_baseline ? it.row.start + it.row.span : it.row.start;
            auto  found = rows.find(row);
            if(found == rows.end() || it.ascent > found->second)
            {
                rows[row] = it.ascent;
            }
        }
        for(auto& it : items)
        {
            if(it.baseline)
            {
                it.baseline_shift = (it.last_baseline ? row_descent[it.row.start + it.row.span] : row_ascent[it.row.start]) - it.ascent;
            }
        }

        auto height_contributions = [](grid_item& it) -> std::pair<float, float> {
            return {it.baseline ? it.height + it.baseline_shift : it.min_height, it.height + it.baseline_shift};
        };
        auto align_content        = align_content_to_distribution(css_.get_flex_align_content());
        // a row subgrid's rows size the parent's, edges included
        std::vector<grid_item>  sub_parts;
        std::vector<grid_item*> row_items;
        for(auto& it : items)
        {
            auto* g = subgrid_of(it);
            if(!g || g->m_sub_row_span <= 0 || g->m_sub_row_needs.size() != static_cast<size_t>(it.row.span)) continue;
            for(int k = 0; k < it.row.span; k++)
            {
                grid_item part = it;
                part.row.start = it.row.start + k;
                part.row.span  = 1;
                part.baseline_shift = 0;
                part.height    = g->m_sub_row_needs[static_cast<size_t>(k)] -
                              (row_gap - g->m_sub_row_gap) / 2 * adjacent_gaps(k, it.row.span);
                if(k == 0) part.height += static_cast<float>(g->content_offset_top());
                if(k == it.row.span - 1) part.height += static_cast<float>(g->content_offset_bottom());
                part.min_height = part.height;
                sub_parts.push_back(part);
            }
        }
        for(auto& it : items)
        {
            auto* g = subgrid_of(it);
            if(g && g->m_sub_row_span > 0 && g->m_sub_row_needs.size() == static_cast<size_t>(it.row.span)) continue;
            row_items.push_back(&it);
        }
        for(auto& part : sub_parts) row_items.push_back(&part);
        size_tracks(row_tracks, row_items, false, avail_height, avail_height_def, row_gap,
                    align_content == flex_justify_content_stretch, this, height_contributions);
        float grid_height = place_tracks(row_tracks, row_gap, avail_height, avail_height_def, align_content, css_.align_content_safe());
        float contained_height = -1;
        if(contained_rows && !avail_height_def)
        {
            std::vector<track> empty_rows = row_tracks;
            for(auto& t : empty_rows) t.base = t.limit = 0;
            size_tracks(empty_rows, row_items, false, avail_height, avail_height_def, row_gap,
                        align_content == flex_justify_content_stretch, this, empty_contributions);
            contained_height = place_tracks(empty_rows, row_gap, avail_height, avail_height_def, align_content);
        }

        for(auto& it : items)
        {
            auto* g = subgrid_of(it);
            if(!g || g->m_sub_row_span <= 0) continue;
            g->m_sub_rows.clear();
            for(int i = 0; i < it.row.span; i++)
            {
                g->m_sub_rows.push_back(row_tracks[it.row.start + i].base +
                                        (row_gap - g->m_sub_row_gap) / 2 * adjacent_gaps(i, it.row.span));
            }
            g->m_sub_rows.front() -= static_cast<float>(g->content_offset_top());
            g->m_sub_rows.back() -= static_cast<float>(g->content_offset_bottom());
            const auto& r0 = row_tracks[it.row.start];
            const auto& rl = row_tracks[it.row.start + it.row.span - 1];
            float       h  = std::max(0.0f, rl.pos + rl.base - r0.pos);
            it.el->render(0_px, 0_px,
                          self_size.new_width_height(it.el->pos().width + it.el->box_sizing_width(),
                                                     pixel_t(h) - it.el->content_offset_height() + it.el->box_sizing_height(),
                                                     containing_block_context::size_mode_exact_width |
                                                         containing_block_context::size_mode_exact_height),
                          fmt_ctx);
        }

        for(auto& it : items)
        {
            auto&       el   = it.el;
            const auto& ec   = el->src_el()->css();
            const auto& c0   = col_tracks[it.col.start];
            const auto& r0   = row_tracks[it.row.start];
            const auto& rl   = row_tracks[it.row.start + it.row.span - 1];
            float       w    = area_width(it);
            float       x    = rtl ? grid_width - c0.pos - w : c0.pos;
            float       y    = r0.pos;
            float       h    = std::max(0.0f, rl.pos + rl.base - r0.pos);

            flex_align_items justify = resolve_self_alignment(ec.get_justify_self(), justify_items);
            flex_align_items align   = resolve_self_alignment(ec.get_flex_align_self(), align_items);
            bool replaced            = el->src_el()->is_replaced() && el->src_el()->has_natural_ratio();
            if(align == flex_align_items_normal) align = replaced ? flex_align_items_start : flex_align_items_stretch;
            const bool stretched_x   = justify == flex_align_items_stretch || (justify == flex_align_items_normal && !replaced);
            if(justify == flex_align_items_normal) justify = replaced ? flex_align_items_start : flex_align_items_stretch;
            // A grid that is only measured needs the items' sizes, not their insides: laid out anew at the measured
            // widths they lost the layout they keep at their real ones. github.com's footer of 24 cards was laid out at
            // both on each layout a script asked for while it typed into one card, 9 ms each, forty times in a task.
            const bool by_measure = measuring && align != flex_align_items_baseline && !is_subgrid(it);
            auto lay_out = [&](const containing_block_context& cb) {
                if(by_measure) el->measure(0_px, 0_px, cb, fmt_ctx);
                else el->render(0_px, 0_px, cb, fmt_ctx);
            };

            if(ec.get_height().has_percentage() || ec.get_min_height().has_percentage() || ec.get_max_height().has_percentage())
            {
                containing_block_context cb = self_size.new_width_height(el->pos().width + el->box_sizing_width(), pixel_t(h),
                                                                         containing_block_context::size_mode_exact_width);
                cb.height       = containing_block_context::typed_pixel(pixel_t(h), containing_block_context::cbc_value_type_absolute);
                cb.percent_base = pixel_t(w);
                // the area is definite once the rows are sized, whatever the grid's own height was (an auto-height grid
                // in a column flex container: myaccount.google.com's selected nav pill, height: 100%, was 0)
                cb.height_indefinite = false;
                lay_out(cb);
                it.first_measured = false;
            }

            // height: stretch fills the area whatever the alignment, even shrinking
            if((align == flex_align_items_stretch &&
                ((ec.get_height().is_predefined() && !render_item::is_content_keyword(ec.get_height())) || el->src_el()->height_is_intrinsic()) &&
                !ec.get_margins().top.is_predefined() &&
                !ec.get_margins().bottom.is_predefined()) ||
               render_item::is_stretch(ec.get_height()))
            {
                const bool ratio_width = el->src_el()->is_replaced() && el->src_el()->has_natural_ratio() &&
                                         ec.get_width().is_predefined() && !stretched_x;
                containing_block_context cb = self_size.new_width_height(el->pos().width + el->box_sizing_width(),
                                                                         pixel_t(h) - el->content_offset_height() + el->box_sizing_height(),
                                                                         (ratio_width ? 0 : containing_block_context::size_mode_exact_width) |
                                                                             containing_block_context::size_mode_exact_height);
                cb.percent_base = pixel_t(w);
                cb.height_indefinite = false;
                lay_out(cb);
                it.first_measured = false;
            }
            // only measured so far: its descendants may be where another layout left them
            if(it.first_measured && !by_measure)
            {
                el->render(0_px, 0_px, it.first_cb, fmt_ctx);
                it.first_measured = false;
            }

            float el_w = static_cast<float>(el->width());
            float el_h = static_cast<float>(el->height());
            float dx   = 0;
            float dy   = 0;
            const bool item_rtl = ec.get_direction() == direction_rtl;
            // auto margins absorb free space and never go negative
            const int  self_x = ec.get_justify_self(), self_y = ec.get_flex_align_self();
            bool safe_x = (((self_x & 0xFF) == flex_align_items_auto ? justify_items : self_x) & flex_align_items_safe) != 0;
            bool safe_y = (((self_y & 0xFF) == flex_align_items_auto ? align_items : self_y) & flex_align_items_safe) != 0;
            if(ec.get_margins().left.is_predefined() || ec.get_margins().right.is_predefined())
            {
                safe_x = true;
                if(!ec.get_margins().right.is_predefined()) dx = w - el_w;
                else if(ec.get_margins().left.is_predefined()) dx = (w - el_w) / 2;
            } else
            {
                switch(justify)
                {
                case flex_align_items_center:
                    dx = (w - el_w) / 2;
                    break;
                case flex_align_items_right:
                    dx = w - el_w;
                    break;
                case flex_align_items_left:
                    break;
                case flex_align_items_end:
                case flex_align_items_flex_end:
                    if(!rtl) dx = w - el_w;
                    break;
                case flex_align_items_self_end:
                    if(!item_rtl) dx = w - el_w;
                    break;
                case flex_align_items_self_start:
                    if(item_rtl) dx = w - el_w;
                    break;
                default:
                    if(rtl) dx = w - el_w;
                    break;
                }
            }
            if(ec.get_margins().top.is_predefined() || ec.get_margins().bottom.is_predefined())
            {
                safe_y = true;
                if(!ec.get_margins().bottom.is_predefined()) dy = h - el_h;
                else if(ec.get_margins().top.is_predefined()) dy = (h - el_h) / 2;
            } else
            {
                switch(align)
                {
                case flex_align_items_baseline:
                    dy = it.last_baseline ? h - el_h - it.baseline_shift : it.baseline_shift;
                    break;
                case flex_align_items_center:
                    dy = (h - el_h) / 2;
                    break;
                case flex_align_items_end:
                case flex_align_items_self_end:
                case flex_align_items_flex_end:
                    dy = h - el_h;
                    break;
                default:
                    break;
                }
            }
            if(safe_x) dx = rtl ? std::min(dx, std::max(w - el_w, 0.0f)) : std::max(dx, 0.0f);
            if(safe_y) dy = std::max(dy, 0.0f);

            el->pos().x = pixel_t(x + dx) + el->content_offset_left();
            el->pos().y = pixel_t(y + dy) + el->content_offset_top();
        }

        m_first_baseline_item = m_last_baseline_item = nullptr;
        {
            const grid_item* first = nullptr;
            const grid_item* last  = nullptr;
            for(const auto& it : items)
            {
                auto order = [](const grid_item& a) { return std::make_pair(a.baseline ? 0 : 1, a.col.start); };
                if(!first || it.row.start < first->row.start || (it.row.start == first->row.start && order(it) < order(*first))) first = &it;
                int end = it.row.start + it.row.span;
                if(!last || end > last->row.start + last->row.span ||
                   (end == last->row.start + last->row.span && (it.baseline != last->baseline ? it.baseline : it.col.start > last->col.start)))
                {
                    last = &it;
                }
            }
            if(first) m_first_baseline_item = first->el;
            if(last) m_last_baseline_item = last->el;
        }

        if(sub_rows && m_sub_rows.empty())
        {
            m_sub_row_needs.clear();
            for(int i = 0; i < m_sub_row_span && i < static_cast<int>(row_tracks.size()); i++)
            {
                m_sub_row_needs.push_back(row_tracks[static_cast<size_t>(i)].base);
            }
        }
        if(!measuring)
        {
            auto info  = std::make_shared<grid_abspos_info>();
            info->cols = g_.cols;
            info->rows = g_.rows;
            // from the start edge, the right one in rtl
            for(const auto& t : col_tracks)
            {
                info->col_start.push_back(t.pos);
                info->col_end.push_back(t.pos + t.base);
            }
            for(const auto& t : row_tracks)
            {
                info->row_start.push_back(t.pos);
                info->row_end.push_back(t.pos + t.base);
            }
            m_abspos = info;
        }
        // the caller applies an explicit height
        m_pos.height = pixel_t(std::max(contained_height >= 0 ? contained_height : grid_height, 0.0f));
        return ret_width;
    }
} // namespace yurba::html
