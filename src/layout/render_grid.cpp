#include "html.h"
#include "grid_internal.h"
#include "render_inline_context.h"
#include "render_fieldset.h"
#include "html_tag.h"
#include <algorithm>
#include <cmath>
#include <optional>

// not supported: masonry, implicit tracks before the explicit grid

namespace yurba::html
{
	using namespace grid;

	// css-grid-2 §5.2, without laying out the items
	void render_item_grid::compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
	                                         pixel_t& max_content, pixel_t& content_min)
	{
		if(!computes_intrinsic() || vertical_flow() != 0 || fx().m_in_vertical)
		{
			render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
			return;
		}

		// the legend isn't an item
		std::optional<legend_scope> legend;
		if(src_el()->tag() == _fieldset_) legend.emplace(*this);

		calc_outlines(cb.render_width);

		containing_block_context inner =
			calculate_containing_block_context(cb).new_width(0_px, containing_block_context::size_mode_content);
		inner.intrinsic = true; // item size percentages are cyclic
		inner.width = 0_px;
		inner.render_width = 0_px;

		grid_setup g;
		setup_grid(this, inner, true, g);

		std::vector<grid_item*> ptrs;
		std::vector<grid_item> sub_items;
		column_items(this, g.items, g.column_gap, inner, fmt_ctx, sub_items, ptrs, g.cols);

		const bool contained = css().contains_inline_size();

		auto contributions = [&](grid_item& it) -> std::pair<float, float>
		{
			if(contained) return {0.0f, 0.0f};

			measure_item_width(it, inner, fmt_ctx);
			return {it.min_contribution, it.max_width};
		};

		float min_w = 0;
		size_tracks(g.col_tracks, ptrs, true, 0, false, g.column_gap, false, this, contributions, &min_w);
		float max_w = place_tracks(g.col_tracks, g.column_gap, 0, false, flex_justify_content_start);

		pixel_t least(min_w);
		pixel_t most(max_w);
		if(legend)
		{
			legend->measure(inner, fmt_ctx);
			legend->widen(most, least);
		}

		finish_intrinsic(least, most, min_content, max_content, content_min);
	}

	// Subgrids take their parent's tracks. aspect-ratio gives the width only from a height that is set: with an auto one
	// github.com's footer grid of cards was laid out at its max-content width on each layout a script asked for.
	bool render_item_grid::computes_intrinsic() const
	{
		bool has_subgrid = std::any_of(m_children.begin(), m_children.end(),
		                               [](const std::shared_ptr<render_item>& c)
		                               {
										   auto* g = dynamic_cast<render_item_grid*>(c.get());
										   return g && g->subgrid_columns();
									   });

		const auto& c = css();

		// min-height: 0 gives no width
		auto set = [](const css_length& l)
		{
			return !l.is_predefined() && (l.calc() || l.has_percentage() || l.val() != 0);
		};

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

		const auto& ec = el->src_el()->css();
		const auto& info = *m_abspos;

		// a missing line is auto, which is the padding edge
		auto edges = [](const grid_line& s, const grid_line& e, const axis_info& axis, const std::vector<float>& ts,
		                const std::vector<float>& te, float pad_start, float full, float& a, float& b)
		{
			int lines = static_cast<int>(ts.size()) + 1;
			int explicit_lines = static_cast<int>(axis.tracks.size()) + 1;

			auto line_of = [&](const grid_line& l, bool is_start) -> int
			{
				if(l.is_auto || l.is_span) return -1;

				int idx = -1;
				if(!l.name.empty())
				{
					if(l.number == 0) idx = axis.find_line(l.name + (is_start ? "-start" : "-end"), 1);
					if(idx < 0) idx = axis.find_line(l.name, l.number);
				}
				else if(l.number > 0)
				{
					idx = l.number - 1;
				}
				else if(l.number < 0)
				{
					idx = explicit_lines + l.number;
				}

				return idx >= 0 && idx < lines ? idx : -1;
			};

			int si = line_of(s, true);
			int ei = line_of(e, false);
			if(si >= 0 && ei < 0 && e.is_span && e.name.empty() && si + e.number < lines) ei = si + e.number;
			if(ei >= 0 && si < 0 && s.is_span && s.name.empty() && ei - s.number >= 0) si = ei - s.number;
			if(si >= 0 && ei >= 0 && ei < si) std::swap(si, ei);
			if(si >= 0 && ei == si) ei = si + 1 < lines ? si + 1 : -1;

			a = si < 0 ? 0.0f : pad_start + (si < static_cast<int>(ts.size()) ? ts[static_cast<size_t>(si)] : te.back());
			b = ei < 0 ? full : pad_start + (ei > 0 ? te[static_cast<size_t>(ei - 1)] : ts.front());
			if(b < a) b = a;
		};

		float x0;
		float x1;
		float y0;
		float y1;

		const bool rtl = css().get_direction() == direction_rtl;
		const float full = static_cast<float>(m_pos.width + bx().m_padding.width());

		edges(parse_grid_line(ec.get_grid_column_start()), parse_grid_line(ec.get_grid_column_end()), info.cols, info.col_start,
		      info.col_end, static_cast<float>(rtl ? bx().m_padding.right : bx().m_padding.left), full, x0, x1);
		if(rtl)
		{
			float left = full - x1;
			x1 = full - x0;
			x0 = left;
		}

		edges(parse_grid_line(ec.get_grid_row_start()), parse_grid_line(ec.get_grid_row_end()), info.rows, info.row_start, info.row_end,
		      static_cast<float>(bx().m_padding.top), static_cast<float>(m_pos.height + bx().m_padding.height()), y0, y1);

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
				for(size_t i = 0; i < names.size(); i++)
					ret += (i ? " " : "") + names[i];

				ret += "]";
			}

			return ret;
		}

		if(!m_abspos) return "";

		const auto& start = columns ? m_abspos->col_start : m_abspos->row_start;
		const auto& end = columns ? m_abspos->col_end : m_abspos->row_end;
		const auto& axis = columns ? m_abspos->cols : m_abspos->rows;
		std::string ret;

		auto add_names = [&](size_t line)
		{
			const size_t count = line < axis.declared_names.size() ? axis.declared_names[line] : 0;
			if(!count) return;

			if(!ret.empty()) ret += ' ';

			ret += '[';
			for(size_t i = 0; i < count; i++)
				ret += (i ? " " : "") + axis.names[line][i];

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

	bool render_item_grid::subgrid_columns() const
	{
		return is_subgrid_value(css().get_grid_template_columns());
	}

	bool render_item_grid::subgrid_rows() const
	{
		return is_subgrid_value(css().get_grid_template_rows());
	}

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

		auto convert_inlines = [&]()
		{
			if(!inlines.empty())
			{
				auto not_space =
					std::find_if(inlines.rbegin(), inlines.rend(), [&](const std::shared_ptr<render_item>& el) { return !el->is_space(); });
				if(not_space != inlines.rend())
				{
					inlines.erase(not_space.base(), inlines.end());
				}
				else
				{
					inlines.clear();
				}

				if(!inlines.empty())
				{
					auto anon_el = std::make_shared<html_tag>(src_el());
					auto anon_ri = new_render<render_item_inline_context>(anon_el);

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
			}
			else
			{
				convert_inlines();

				if(el->src_el()->is_block_box() || el->src_el()->is_positioned())
				{
					el->parent(shared_from_this());
					new_children.push_back(el->init());
				}
				else
				{
					auto anon_el = std::make_shared<html_tag>(el->src_el());
					auto anon_ri = new_render<render_item_inline_context>(anon_el);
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

	static flex_align_items resolve_self_alignment(flex_align_items self, flex_align_items items)
	{
		int v = (self & 0xFF) == flex_align_items_auto ? items : self;

		if((v & 0xFF) == flex_align_items_anchor_center) return flex_align_items_center;
		return static_cast<flex_align_items>(v & 0xFF);
	}

	struct render_item_grid::layout_pass
	{
			render_item_grid& owner;
			const containing_block_context& self_size;
			formatting_context* fmt_ctx;
			const bool measuring;
			grid_setup& g_;

			const css_properties& css_ = owner.css();
			const float avail_width = static_cast<float>(self_size.render_width.value);
			const float avail_height = g_.avail_height;
			const bool avail_height_def = g_.avail_height_def;
			const float column_gap = g_.column_gap;
			const float row_gap = g_.row_gap;
			std::vector<grid_item>& items = g_.items;
			std::vector<track>& col_tracks = g_.col_tracks;
			std::vector<track>& row_tracks = g_.row_tracks;

			const bool rtl = css_.get_direction() == direction_rtl;
			const flex_align_items justify_items = css_.get_justify_items();
			const flex_align_items align_items = css_.get_flex_align_items();

			rendered_width ret_width;
			float grid_width = 0;
			float grid_height = 0;
			float contained_height = -1;

			static std::pair<float, float> empty_contributions(grid_item&) { return {0.0f, 0.0f}; }

			float area_width(const grid_item& it) const
			{
				const auto& first = col_tracks[it.col.start];
				const auto& last = col_tracks[it.col.start + it.col.span - 1];
				return std::max(0.0f, last.pos + last.base - first.pos);
			}

			static render_item_grid* subgrid_of(const grid_item& it) { return dynamic_cast<render_item_grid*>(it.el.get()); }

			// a nested grid of its own tracks is laid out like any item
			static bool is_subgrid(const grid_item& it)
			{
				auto* g = subgrid_of(it);
				return g && (g->subgrid_columns() || g->subgrid_rows());
			}

			void size_columns();
			void pass_to_subgrids();
			void first_layout(grid_item& it);
			void share_baselines();
			void size_rows();
			void lay_out_row_subgrids();
			void final_layout(grid_item& it, float w, float h, flex_align_items align, bool stretched_x);
			float offset_x(const grid_item& it, float w, flex_align_items justify) const;
			float offset_y(const grid_item& it, float h, flex_align_items align) const;
			void place_item(grid_item& it);
			void find_baseline_items();
			void store();
	};

	void render_item_grid::layout_pass::size_columns()
	{
		std::vector<grid_item*> col_ptrs;
		std::vector<grid_item> sub_items;
		column_items(&owner, items, column_gap, self_size, fmt_ctx, sub_items, col_ptrs, g_.cols);

		// with size containment the layout still sizes tracks by the items
		const bool contained_cols = css_.contains_inline_size();

		auto width_contributions = [&](grid_item& it) -> std::pair<float, float>
		{
			measure_item_width(it, self_size, fmt_ctx);
			return {it.min_contribution, it.max_width};
		};

		auto intrinsic_contributions = [&](grid_item& it) -> std::pair<float, float>
		{
			return contained_cols ? empty_contributions(it) : width_contributions(it);
		};

		auto justify_content = static_cast<int>(css_.get_flex_justify_content());
		bool stretch_columns = justify_content == flex_justify_content_normal || justify_content == flex_justify_content_stretch;

		// rtl columns are placed from the start and mirrored at the end
		if(rtl && justify_content == flex_justify_content_left)
			justify_content = flex_justify_content_end;
		else if(rtl && justify_content == flex_justify_content_right)
			justify_content = flex_justify_content_start;

		float min_content_width = 0;
		if(measuring)
		{
			size_tracks(col_tracks, col_ptrs, true, 0, false, column_gap, false, &owner, intrinsic_contributions, &min_content_width);
			float max_content_width = place_tracks(col_tracks, column_gap, 0, false, flex_justify_content_start);

			ret_width.natural_width = pixel_t(max_content_width);
			ret_width.min_width = pixel_t(min_content_width);

			// max-content capped by the available width; min-content at zero width
			float w = avail_width > 0 ? std::min(max_content_width, avail_width) : min_content_width;

			for(auto& t : col_tracks)
				t.base = t.limit = 0;

			size_tracks(col_tracks, col_ptrs, true, w, true, column_gap, stretch_columns, &owner, width_contributions);
		}
		else
		{
			// contributions are measured once; the second sizing is arithmetic
			std::vector<track> max_tracks = col_tracks;
			size_tracks(max_tracks, col_ptrs, true, 0, false, column_gap, false, &owner, intrinsic_contributions, &min_content_width);
			ret_width.natural_width = pixel_t(place_tracks(max_tracks, column_gap, 0, false, flex_justify_content_start));
			ret_width.min_width = pixel_t(min_content_width);

			size_tracks(col_tracks, col_ptrs, true, avail_width, true, column_gap, stretch_columns, &owner, width_contributions);
		}

		// a zero-width probe gets the min-content width as the natural width
		if(avail_width <= 0)
		{
			ret_width.natural_width = ret_width.min_width;
		}

		const float cols_end = place_tracks(col_tracks, column_gap, avail_width, !measuring, justify_content, css_.justify_content_safe());
		grid_width = measuring ? cols_end : avail_width;
	}

	static float sub_gap(render_item_grid* g, bool columns, float parent_gap)
	{
		const auto& c = g->src_el()->css();
		if(columns ? c.column_gap_normal() : c.row_gap_normal()) return parent_gap;
		return static_cast<float>((columns ? c.get_column_gap() : c.get_row_gap()).calc_percent(0_px));
	}

	static float adjacent_gaps(int i, int span)
	{
		return static_cast<float>((i > 0 ? 1 : 0) + (i < span - 1 ? 1 : 0));
	}

	static std::vector<line_names> names_of(const axis_info& axis, const placement& sp)
	{
		std::vector<line_names> ret;
		for(int i = 0; i <= sp.span; i++)
		{
			size_t line = static_cast<size_t>(sp.start + i);
			ret.push_back(line < axis.names.size() ? axis.names[line] : line_names());
		}

		return ret;
	}

	void render_item_grid::layout_pass::pass_to_subgrids()
	{
		for(auto& it : items)
		{
			auto* g = subgrid_of(it);
			if(!g) continue;

			g->m_sub_col_span = 0;
			g->m_sub_row_span = 0;
			g->m_sub_cols.clear();
			g->m_sub_rows.clear();

			g->m_sub_col_names = names_of(g_.cols, it.col);
			g->m_sub_row_names = names_of(g_.rows, it.row);

			if(g->subgrid_columns() && !measuring)
			{
				it.el->calc_outlines(pixel_t(area_width(it)));
				g->m_sub_col_span = it.col.span;

				// half the gap difference goes to the tracks on each side
				g->m_sub_col_gap = sub_gap(g, true, column_gap);
				float delta = (column_gap - g->m_sub_col_gap) / 2;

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
				g->m_sub_row_gap = sub_gap(g, false, row_gap);
			}
		}
	}

	void render_item_grid::layout_pass::first_layout(grid_item& it)
	{
		auto& el = it.el;
		float w = area_width(it);
		flex_align_items justify = resolve_self_alignment(el->src_el()->css().get_justify_self(), justify_items);

		// normal: start with a natural size or ratio, else stretch
		const bool sized = el->src_el()->is_replaced() && el->src_el()->has_natural_ratio();

		const auto& w_css = el->src_el()->css().get_width();
		const bool auto_w = (w_css.is_predefined() && (w_css.predef() == width_auto || w_css.predef() == width_stretch)) ||
		                    el->src_el()->width_is_intrinsic();

		bool stretch = ((justify == flex_align_items_normal && !sized) || justify == flex_align_items_stretch) && auto_w &&
		               !el->src_el()->css().get_margins().left.is_predefined() && !el->src_el()->css().get_margins().right.is_predefined();

		// percentages are of the grid area; a percentage height waits for the rows
		auto in_area = [&](containing_block_context cb)
		{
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
		const bool measurable = resolve_self_alignment(static_cast<flex_align_items>(el->src_el()->css().get_flex_align_self()),
		                                               align_items) != flex_align_items_baseline &&
		                        !is_subgrid(it);

		auto lay_out = [&](const containing_block_context& cb)
		{
			if(!measurable)
			{
				const size_only_scope whole(false);
				el->render(0_px, 0_px, cb, fmt_ctx);
				return;
			}

			el->measure(0_px, 0_px, cb, fmt_ctx);
			it.first_cb = cb;
			it.first_measured = true;
		};

		if(stretch)
		{
			lay_out(in_area(self_size.new_width(pixel_t(w) - el->render_offset_width(), containing_block_context::size_mode_exact_width)));
		}
		else if(auto_w && !el->src_el()->is_replaced())
		{
			// shrink-to-fit; the contributions were measured with percentages of the grid
			measure_item_width(it, self_size, fmt_ctx);

			el->calc_outlines(self_size.render_width);
			float edges = static_cast<float>(el->render_offset_width());
			el->calc_outlines(pixel_t(w));
			edges = static_cast<float>(el->render_offset_width()) - edges;

			float fit = std::min(it.max_width + edges, std::max(it.min_width + edges, w));

			lay_out(
				in_area(self_size.new_width(pixel_t(fit) - el->render_offset_width(), containing_block_context::size_mode_exact_width)));
		}
		else
		{
			lay_out(in_area(self_size.new_width(pixel_t(w))));
		}

		it.height = static_cast<float>(el->height());

		// css-grid-1 §6.6: a scroll container's automatic minimum is 0, so a 0fr row with an overflow: hidden
		// item collapses (myaccount.google.com hides the nav labels under the icons that way)
		const auto& ec = el->src_el()->css();
		it.min_height = it.height;

		const css_length& min_h = ec.get_min_height();

		if(ec.get_height().is_predefined())
		{
			const float edges = static_cast<float>(el->content_offset_height());

			if(!min_h.is_predefined())
			{
				// a set min-height replaces the content-based one: min-height: 0 lets a 0fr row close
				float set_min = min_h.units() == css_units_percentage ? 0.0f : static_cast<float>(min_h.calc_percent(0_px));
				if(ec.get_box_sizing() == box_sizing_border_box) set_min -= static_cast<float>(el->box_sizing_height());

				it.min_height = std::min(it.height, edges + std::max(set_min, 0.0f));
			}
			else if(ec.scrolls_y())
			{
				it.min_height = edges;
			}
		}
	}

	// baseline-sharing groups; rows are sized with the shifted items
	void render_item_grid::layout_pass::share_baselines()
	{
		std::map<int, float> row_ascent;
		std::map<int, float> row_descent;
		for(auto& it : items)
		{
			const int self = it.el->src_el()->css().get_flex_align_self();

			it.baseline = resolve_self_alignment(static_cast<flex_align_items>(self), align_items) == flex_align_items_baseline;
			if(!it.baseline)
			{
				continue;
			}

			it.last_baseline =
				(((self & 0xFF) == flex_align_items_auto ? static_cast<int>(align_items) : self) & flex_align_items_last) != 0;

			// a last baseline is shared in the row the item ends in
			it.ascent = it.last_baseline ? it.height - static_cast<float>(it.el->get_last_baseline())
			                             : static_cast<float>(it.el->get_first_baseline());

			auto& rows = it.last_baseline ? row_descent : row_ascent;
			int row = it.last_baseline ? it.row.start + it.row.span : it.row.start;
			auto found = rows.find(row);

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
	}

	void render_item_grid::layout_pass::size_rows()
	{
		auto height_contributions = [](grid_item& it) -> std::pair<float, float>
		{
			return {it.baseline ? it.height + it.baseline_shift : it.min_height, it.height + it.baseline_shift};
		};

		auto align_content = align_content_to_distribution(css_.get_flex_align_content());

		// a row subgrid's rows size the parent's, edges included
		std::vector<grid_item> sub_parts;
		std::vector<grid_item*> row_items;
		for(auto& it : items)
		{
			auto* g = subgrid_of(it);
			if(!g || g->m_sub_row_span <= 0 || g->m_sub_row_needs.size() != static_cast<size_t>(it.row.span)) continue;

			for(int k = 0; k < it.row.span; k++)
			{
				grid_item part = it;
				part.row.start = it.row.start + k;
				part.row.span = 1;
				part.baseline_shift = 0;

				part.height = g->m_sub_row_needs[static_cast<size_t>(k)] - (row_gap - g->m_sub_row_gap) / 2 * adjacent_gaps(k, it.row.span);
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

		for(auto& part : sub_parts)
			row_items.push_back(&part);

		size_tracks(row_tracks, row_items, false, avail_height, avail_height_def, row_gap, align_content == flex_justify_content_stretch,
		            &owner, height_contributions);
		grid_height = place_tracks(row_tracks, row_gap, avail_height, avail_height_def, align_content, css_.align_content_safe());

		const bool contained_rows = css_.contains_block_size();

		if(contained_rows && !avail_height_def)
		{
			std::vector<track> empty_rows = row_tracks;
			for(auto& t : empty_rows)
				t.base = t.limit = 0;

			size_tracks(empty_rows, row_items, false, avail_height, avail_height_def, row_gap,
			            align_content == flex_justify_content_stretch, &owner, empty_contributions);
			contained_height = place_tracks(empty_rows, row_gap, avail_height, avail_height_def, align_content);
		}
	}

	void render_item_grid::layout_pass::lay_out_row_subgrids()
	{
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
			float h = std::max(0.0f, rl.pos + rl.base - r0.pos);

			const size_only_scope whole(false);
			it.el->render(0_px, 0_px,
			              self_size.new_width_height(it.el->pos().width + it.el->box_sizing_width(),
			                                         pixel_t(h) - it.el->content_offset_height() + it.el->box_sizing_height(),
			                                         containing_block_context::size_mode_exact_width |
			                                             containing_block_context::size_mode_exact_height),
			              fmt_ctx);
		}
	}

	void render_item_grid::layout_pass::final_layout(grid_item& it, float w, float h, flex_align_items align, bool stretched_x)
	{
		auto& el = it.el;
		const auto& ec = el->src_el()->css();

		// Measuring needs the items' sizes, not their insides: laid out anew at the measured widths they lose the layout
		// they keep at their real ones (github.com's footer of 24 cards took 9 ms for each layout a script asked for).
		const bool by_measure = measuring && align != flex_align_items_baseline && !is_subgrid(it);

		auto lay_out = [&](const containing_block_context& cb)
		{
			if(by_measure)
				el->measure(0_px, 0_px, cb, fmt_ctx);
			else
			{
				const size_only_scope scope(s_size_only && align != flex_align_items_baseline && !is_subgrid(it));
				el->render(0_px, 0_px, cb, fmt_ctx);
			}
		};

		if(ec.get_height().has_percentage() || ec.get_min_height().has_percentage() || ec.get_max_height().has_percentage())
		{
			containing_block_context cb = self_size.new_width_height(el->pos().width + el->box_sizing_width(), pixel_t(h),
			                                                         containing_block_context::size_mode_exact_width);
			cb.height = containing_block_context::typed_pixel(pixel_t(h), containing_block_context::cbc_value_type_absolute);
			cb.percent_base = pixel_t(w);

			// the area is definite once the rows are sized, whatever the grid's own height was (an auto-height grid
			// in a column flex container: myaccount.google.com's selected nav pill, height: 100%, was 0)
			cb.height_indefinite = false;
			lay_out(cb);
			it.first_measured = false;
		}

		// height: stretch fills the area whatever the alignment, even shrinking
		if((align == flex_align_items_stretch &&
		    ((ec.get_height().is_predefined() && !render_item::is_content_keyword(ec.get_height())) ||
		     el->src_el()->height_is_intrinsic()) &&
		    !ec.get_margins().top.is_predefined() && !ec.get_margins().bottom.is_predefined()) ||
		   render_item::is_stretch(ec.get_height()))
		{
			const bool ratio_width =
				el->src_el()->is_replaced() && el->src_el()->has_natural_ratio() && ec.get_width().is_predefined() && !stretched_x;
			containing_block_context cb = self_size.new_width_height(
				el->pos().width + el->box_sizing_width(), pixel_t(h) - el->content_offset_height() + el->box_sizing_height(),
				(ratio_width ? 0 : containing_block_context::size_mode_exact_width) | containing_block_context::size_mode_exact_height);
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
	}

	// auto margins absorb free space and never go negative
	float render_item_grid::layout_pass::offset_x(const grid_item& it, float w, flex_align_items justify) const
	{
		auto& el = it.el;
		const auto& ec = el->src_el()->css();
		float el_w = static_cast<float>(el->width());
		float dx = 0;

		const bool item_rtl = ec.get_direction() == direction_rtl;

		const int self_x = ec.get_justify_self();
		bool safe_x = (((self_x & 0xFF) == flex_align_items_auto ? justify_items : self_x) & flex_align_items_safe) != 0;

		if(ec.get_margins().left.is_predefined() || ec.get_margins().right.is_predefined())
		{
			safe_x = true;
			if(!ec.get_margins().right.is_predefined())
				dx = w - el_w;
			else if(ec.get_margins().left.is_predefined())
				dx = (w - el_w) / 2;
		}
		else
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

		if(safe_x) dx = rtl ? std::min(dx, std::max(w - el_w, 0.0f)) : std::max(dx, 0.0f);
		return dx;
	}

	float render_item_grid::layout_pass::offset_y(const grid_item& it, float h, flex_align_items align) const
	{
		auto& el = it.el;
		const auto& ec = el->src_el()->css();
		float el_h = static_cast<float>(el->height());
		float dy = 0;

		const int self_y = ec.get_flex_align_self();
		bool safe_y = (((self_y & 0xFF) == flex_align_items_auto ? align_items : self_y) & flex_align_items_safe) != 0;

		if(ec.get_margins().top.is_predefined() || ec.get_margins().bottom.is_predefined())
		{
			safe_y = true;
			if(!ec.get_margins().bottom.is_predefined())
				dy = h - el_h;
			else if(ec.get_margins().top.is_predefined())
				dy = (h - el_h) / 2;
		}
		else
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

		if(safe_y) dy = std::max(dy, 0.0f);
		return dy;
	}

	void render_item_grid::layout_pass::place_item(grid_item& it)
	{
		auto& el = it.el;
		const auto& ec = el->src_el()->css();
		const auto& c0 = col_tracks[it.col.start];
		const auto& r0 = row_tracks[it.row.start];
		const auto& rl = row_tracks[it.row.start + it.row.span - 1];

		float w = area_width(it);
		float x = rtl ? grid_width - c0.pos - w : c0.pos;
		float y = r0.pos;
		float h = std::max(0.0f, rl.pos + rl.base - r0.pos);

		flex_align_items justify = resolve_self_alignment(ec.get_justify_self(), justify_items);
		flex_align_items align = resolve_self_alignment(ec.get_flex_align_self(), align_items);
		bool replaced = el->src_el()->is_replaced() && el->src_el()->has_natural_ratio();

		if(align == flex_align_items_normal) align = replaced ? flex_align_items_start : flex_align_items_stretch;

		const bool stretched_x = justify == flex_align_items_stretch || (justify == flex_align_items_normal && !replaced);
		if(justify == flex_align_items_normal) justify = replaced ? flex_align_items_start : flex_align_items_stretch;

		final_layout(it, w, h, align, stretched_x);

		const float dx = offset_x(it, w, justify);
		const float dy = offset_y(it, h, align);

		el->pos().x = pixel_t(x + dx) + el->content_offset_left();
		el->pos().y = pixel_t(y + dy) + el->content_offset_top();
	}

	void render_item_grid::layout_pass::find_baseline_items()
	{
		owner.m_first_baseline_item = owner.m_last_baseline_item = nullptr;

		const grid_item* first = nullptr;
		const grid_item* last = nullptr;

		for(const auto& it : items)
		{
			auto order = [](const grid_item& a)
			{
				return std::make_pair(a.baseline ? 0 : 1, a.col.start);
			};

			if(!first || it.row.start < first->row.start || (it.row.start == first->row.start && order(it) < order(*first))) first = &it;

			int end = it.row.start + it.row.span;
			if(!last || end > last->row.start + last->row.span ||
			   (end == last->row.start + last->row.span && (it.baseline != last->baseline ? it.baseline : it.col.start > last->col.start)))
			{
				last = &it;
			}
		}

		if(first) owner.m_first_baseline_item = first->el;
		if(last) owner.m_last_baseline_item = last->el;
	}

	// the sizes a subgrid's parent asked for, and the lines for positioned children
	void render_item_grid::layout_pass::store()
	{
		if(g_.sub_rows && owner.m_sub_rows.empty())
		{
			owner.m_sub_row_needs.clear();
			for(int i = 0; i < owner.m_sub_row_span && i < static_cast<int>(row_tracks.size()); i++)
			{
				owner.m_sub_row_needs.push_back(row_tracks[static_cast<size_t>(i)].base);
			}
		}

		if(!measuring)
		{
			auto info = std::make_shared<grid_abspos_info>();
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

			owner.m_abspos = info;
		}

		// the caller applies an explicit height
		owner.m_pos.height = pixel_t(std::max(contained_height >= 0 ? contained_height : grid_height, 0.0f));
	}

	rendered_width render_item_grid::_render_content(pixel_t /*x*/, pixel_t /*y*/, bool /*second_pass*/,
	                                                 const containing_block_context& self_size, formatting_context* fmt_ctx)
	{
		const bool measuring = (self_size.size_mode & containing_block_context::size_mode_content) != 0;

		grid_setup g_;
		setup_grid(this, self_size, measuring, g_);

		layout_pass pass{*this, self_size, fmt_ctx, measuring, g_};

		pass.size_columns();
		pass.pass_to_subgrids();
		for(auto& it : g_.items)
			pass.first_layout(it);

		pass.share_baselines();
		pass.size_rows();
		pass.lay_out_row_subgrids();
		for(auto& it : g_.items)
			pass.place_item(it);

		pass.find_baseline_items();
		pass.store();
		return pass.ret_width;
	}
} // namespace yurba::html
