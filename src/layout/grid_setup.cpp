#include "html.h"
#include "grid_internal.h"
#include <algorithm>

namespace yurba::html::grid
{
	void measure_item_width(grid_item& item, const containing_block_context& self_size, formatting_context* fmt_ctx)
	{
		if(item.measured) return;

		auto& el = item.el;
		auto sizes = el->intrinsic(self_size, fmt_ctx);
		item.min_width = static_cast<float>(sizes.min_content);
		item.max_width = static_cast<float>(sizes.max_content);

		el->calc_outlines(self_size.render_width);

		// css-grid-1 §6.6: a scroll container's automatic minimum is 0; a percentage of the track's own size counts as auto
		const css_length& width = el->src_el()->css().get_width();
		const bool auto_width = width.is_predefined() || width.has_percentage();

		item.min_contribution = item.min_width;
		if(el->src_el()->css().get_min_width().is_predefined() && el->src_el()->css().scrolls_x() && auto_width)
		{
			item.min_contribution = static_cast<float>(el->render_offset_width());
		}

		// A set min-width replaces the automatic, content-based minimum: with min-width: 0 an auto track can
		// be as narrow as the grid needs, and a long nowrap text no longer makes it as wide as itself.
		const auto& min_w = el->src_el()->css().get_min_width();
		if(!min_w.is_predefined() && auto_width)
		{
			const float set_min = static_cast<float>(el->render_offset_width()) +
			                      (min_w.units() == css_units_percentage ? 0.0f : static_cast<float>(min_w.calc_percent(0_px)));
			item.min_contribution = std::min(item.min_contribution, std::max(set_min, 0.0f));
		}

		item.measured = true;
	}

	// subgrid items size the parent's columns, plus the subgrid's edges and gaps
	static void subgrid_column_items(render_item_grid* sg, const grid_item& it, float column_gap, const std::vector<line_names>& names,
	                                 const containing_block_context& self_size, formatting_context* fmt_ctx, std::vector<grid_item>& out)
	{
		const int saved_span = sg->m_sub_col_span;
		const auto saved_cols = sg->m_sub_cols;
		const float saved_gap = sg->m_sub_col_gap;
		const auto saved_names = sg->m_sub_col_names;

		const auto& sc = sg->src_el()->css();
		const float own_gap = sc.column_gap_normal() ? column_gap : static_cast<float>(sc.get_column_gap().calc_percent(0_px));

		sg->m_sub_col_span = it.col.span;
		sg->m_sub_cols.assign(it.col.span, 0.0f);
		sg->m_sub_col_gap = own_gap;
		sg->m_sub_col_names = names;

		grid_setup inner;
		setup_grid(sg, self_size, false, inner);

		sg->m_sub_col_span = saved_span;
		sg->m_sub_cols = saved_cols;
		sg->m_sub_col_gap = saved_gap;
		sg->m_sub_col_names = saved_names;

		it.el->calc_outlines(self_size.render_width);

		const float delta = (own_gap - column_gap) / 2;
		const size_t first = out.size();

		for(auto& c : inner.items)
		{
			grid_item v;
			v.el = c.el;
			v.src_order = c.src_order;
			v.row = it.row;
			v.col.start = it.col.start + std::min(c.col.start, it.col.span - 1);
			v.col.span = std::max(1, std::min(c.col.span, it.col.span - (v.col.start - it.col.start)));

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

		const float left = static_cast<float>(sg->content_offset_left());
		const float right = static_cast<float>(sg->content_offset_right());
		bool at_start = false;
		bool at_end = false;

		for(size_t k = first; k < out.size(); k++)
		{
			auto& v = out[k];
			const int lo = v.col.start - it.col.start;
			const int hi = lo + v.col.span;

			float extra = (lo == 0 ? left : delta) + (hi == it.col.span ? right : delta);

			at_start = at_start || lo == 0;
			at_end = at_end || hi == it.col.span;

			v.min_width += extra;
			v.max_width += extra;
			v.min_contribution += extra;
		}

		// empty edge columns still take the subgrid's margin, border and padding
		auto edge = [&](int col, float size)
		{
			grid_item v;
			v.el = it.el;
			v.src_order = it.src_order;
			v.row = it.row;
			v.col.start = col;
			v.col.span = 1;
			v.measured = true;
			v.min_width = size;
			v.max_width = size;
			v.min_contribution = size;

			out.push_back(std::move(v));
		};

		if(it.col.span == 1 && !at_start && !at_end)
			edge(it.col.start, left + right);
		else
		{
			if(!at_start) edge(it.col.start, left);
			if(!at_end) edge(it.col.start + it.col.span - 1, right);
		}
	}

	void column_items(render_item_grid* self, std::vector<grid_item>& items, float column_gap, const containing_block_context& self_size,
	                  formatting_context* fmt_ctx, std::vector<grid_item>& sub_items, std::vector<grid_item*>& ptrs, const axis_info& cols)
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

		for(size_t n : keep)
			ptrs.push_back(&items[n]);
		for(auto& v : sub_items)
			ptrs.push_back(&v);
	}

	namespace
	{
		// css-grid-2 §8.5
		struct auto_placer
		{
				std::vector<grid_item>& items;
				const bool column_flow;
				const bool dense;
				int minor_count;
				std::vector<std::vector<bool>> occupied; // [major][minor]

				placement& major_of(grid_item& it) const { return column_flow ? it.col : it.row; }

				placement& minor_of(grid_item& it) const { return column_flow ? it.row : it.col; }

				void ensure_major(int count)
				{
					while(static_cast<int>(occupied.size()) < count)
						occupied.emplace_back(static_cast<size_t>(minor_count), false);
				}

				// -1 if free, else the last occupied minor index, so the scan can skip past it
				int blocker(int major, int minor, int major_span, int minor_span)
				{
					ensure_major(major + major_span);

					for(int b = minor + minor_span - 1; b >= minor; b--)
						for(int a = major; a < major + major_span; a++)
							if(occupied[a][b]) return b;

					return -1;
				}

				bool fits(int major, int minor, int major_span, int minor_span)
				{
					if(minor + minor_span > minor_count) return false;
					return blocker(major, minor, major_span, minor_span) < 0;
				}

				void occupy(grid_item& it)
				{
					placement& mj = major_of(it);
					placement& mn = minor_of(it);
					ensure_major(mj.start + mj.span);

					for(int a = mj.start; a < mj.start + mj.span; a++)
						std::fill_n(occupied[a].begin() + mn.start, mn.span, true);
				}

				void count_minor();
				void place_locked();
				void place_rest();
				void place();
		};

		void auto_placer::count_minor()
		{
			for(auto& it : items)
			{
				placement& mn = minor_of(it);
				minor_count = std::max(minor_count, mn.definite ? mn.start + mn.span : mn.span);
			}

			minor_count = std::max(minor_count, 1);
		}

		// items locked to a major track
		void auto_placer::place_locked()
		{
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

				mn.start = start;
				mn.definite = true;
				major_cursor[mj.start] = start + mn.span;
				occupy(it);
			}
		}

		void auto_placer::place_rest()
		{
			int cursor_major = 0;
			int cursor_minor = 0;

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
					while(cursor_major < last_major && !fits(cursor_major, mn.start, mj.span, mn.span))
						cursor_major++;
				}
				else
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

					mn.start = cursor_minor;
					mn.definite = true;
				}

				mj.start = cursor_major;
				mj.definite = true;
				occupy(it);
				cursor_minor = mn.start + mn.span;
			}
		}

		void auto_placer::place()
		{
			count_minor();

			for(auto& it : items)
			{
				if(it.row.definite && it.col.definite) occupy(it);
			}

			place_locked();
			place_rest();
		}

		struct setup_builder
		{
				render_item_grid* self;
				const containing_block_context& self_size;
				const bool measuring;
				grid_setup& g;

				const css_properties& css_ = self->css();
				float& avail_height = g.avail_height;
				bool& avail_height_def = g.avail_height_def;
				float& column_gap = g.column_gap;
				float& row_gap = g.row_gap;
				bool& sub_cols = g.sub_cols;
				bool& sub_rows = g.sub_rows;
				axis_info& cols = g.cols;
				axis_info& rows = g.rows;
				std::vector<grid_item>& items = g.items;
				std::vector<track>& col_tracks = g.col_tracks;
				std::vector<track>& row_tracks = g.row_tracks;

				void find_gaps();
				void use_parent_tracks(track_list& col_list, track_list& row_list);
				void build_axes();
				void collect_items();
				void place_items();
				void make_tracks();
				void collapse_auto_fit(std::vector<track>& tracks, const axis_info& axis, bool is_col) const;
		};

		void setup_builder::find_gaps()
		{
			avail_height_def = self_size.height.type != containing_block_context::cbc_value_type_auto;
			avail_height = avail_height_def ? static_cast<float>(self_size.height.value - self->box_sizing_height()) : 0;
			if(avail_height < 0) avail_height = 0;

			column_gap = static_cast<float>(css_.get_column_gap().calc_percent(self_size.render_width));
			row_gap = css_.get_row_gap().has_percentage()
			              ? (avail_height_def ? static_cast<float>(css_.get_row_gap().calc_percent(pixel_t(avail_height))) : 0)
			              : static_cast<float>(css_.get_row_gap().calc_percent(0_px));
		}

		void sub_names(track_list& list, const css_token_vector& tokens, int span, const std::vector<line_names>& parent)
		{
			auto own = subgrid_line_names(tokens, span);
			list.names.resize(static_cast<size_t>(span) + 1);

			for(size_t i = 0; i < list.names.size(); i++)
			{
				if(i < own.size()) list.names[i] = own[i];
				if(i < parent.size()) list.names[i].insert(list.names[i].end(), parent[i].begin(), parent[i].end());
			}
		}

		void setup_builder::use_parent_tracks(track_list& col_list, track_list& row_list)
		{
			sub_cols = !measuring && self->m_sub_col_span > 0 && self->subgrid_columns();
			sub_rows = self->m_sub_row_span > 0 && self->subgrid_rows();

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
					for(float r : self->m_sub_rows)
						total += std::max(0.0f, r);

					avail_height = total;
					avail_height_def = true;
				}
			}
		}

		void setup_builder::build_axes()
		{
			std::map<std::string, area_rect> areas;
			int area_rows = 0;
			int area_cols = 0;
			parse_areas(css_.get_grid_template_areas(), areas, area_rows, area_cols);

			track_list col_list;
			track_list row_list;
			if(!parse_track_list(css_.get_grid_template_columns(), col_list)) parse_track_list({}, col_list);
			if(!parse_track_list(css_.get_grid_template_rows(), row_list)) parse_track_list({}, row_list);

			use_parent_tracks(col_list, row_list);

			// at an indefinite width, min-width sets the auto-repeat count
			float rep_avail = static_cast<float>(self_size.render_width.value);
			float rep_min = -1;
			bool rep_def = !measuring;

			if(measuring && self_size.min_width.type != containing_block_context::cbc_value_type_none)
			{
				rep_min = static_cast<float>(self_size.min_width.value);
			}

			cols = build_axis(col_list, css_.get_grid_auto_columns(), area_cols, rep_avail, rep_def, column_gap, self, rep_min);
			rows = build_axis(row_list, css_.get_grid_auto_rows(), area_rows, avail_height, avail_height_def, row_gap, self);

			// implicit line names <name>-start and <name>-end, after the declared ones
			auto declare_count = [](axis_info& axis)
			{
				axis.declared_names.clear();
				for(const auto& names : axis.names)
					axis.declared_names.push_back(names.size());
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
		}

		// no implicit tracks in subgridded axes
		void clamp_to_span(placement& p, int n)
		{
			if(n <= 0) return;

			p.span = std::min(p.span, n);
			if(!p.definite) return;

			int s = std::clamp(p.start, 0, n);
			int e = std::clamp(p.start + p.span, 0, n);
			if(e <= s)
			{
				if(s >= n) s = n - 1;
				e = s + 1;
			}

			p.start = s;
			p.span = e - s;
		}

		void setup_builder::collect_items()
		{
			int src_order = 0;
			for(const auto& el : self->children())
			{
				auto pos = el->src_el()->css().get_position();
				if(pos == element_position_absolute || pos == element_position_fixed) continue;
				if(el->src_el()->css().get_display() == display_none) continue;

				grid_item item;
				item.el = el;
				item.order = el->src_el()->css().get_order();
				item.src_order = src_order++;

				const auto& ec = el->src_el()->css();
				item.row = resolve_placement(parse_grid_line(ec.get_grid_row_start()), parse_grid_line(ec.get_grid_row_end()), rows);
				item.col = resolve_placement(parse_grid_line(ec.get_grid_column_start()), parse_grid_line(ec.get_grid_column_end()), cols);

				if(sub_cols) clamp_to_span(item.col, self->m_sub_col_span);
				if(sub_rows) clamp_to_span(item.row, self->m_sub_row_span);

				items.push_back(item);
			}

			std::stable_sort(items.begin(), items.end(), [](const grid_item& a, const grid_item& b) { return a.order < b.order; });
		}

		void setup_builder::place_items()
		{
			int flow = css_.get_grid_auto_flow();
			bool column_flow = (flow & grid_auto_flow_column) != 0;
			bool dense = (flow & grid_auto_flow_dense) != 0;

			int minor_count = static_cast<int>(column_flow ? rows.tracks.size() : cols.tracks.size());

			auto_placer{items, column_flow, dense, minor_count, {}}.place();
		}

		void setup_builder::collapse_auto_fit(std::vector<track>& tracks, const axis_info& axis, bool is_col) const
		{
			for(size_t i = 0; i < axis.auto_fit.size() && i < tracks.size(); i++)
			{
				if(!axis.auto_fit[i]) continue;

				bool used = std::any_of(items.begin(), items.end(),
				                        [&](const grid_item& it)
				                        {
											const placement& p = is_col ? it.col : it.row;
											return static_cast<int>(i) >= p.start && static_cast<int>(i) < p.start + p.span;
										});

				if(!used) tracks[i].collapsed = true;
			}
		}

		void setup_builder::make_tracks()
		{
			int col_count = static_cast<int>(cols.tracks.size());
			int row_count = static_cast<int>(rows.tracks.size());

			for(auto& it : items)
			{
				col_count = std::max(col_count, it.col.start + it.col.span);
				row_count = std::max(row_count, it.row.start + it.row.span);
			}

			col_tracks.assign(static_cast<size_t>(col_count), track());
			row_tracks.assign(static_cast<size_t>(row_count), track());

			for(int i = 0; i < col_count; i++)
				col_tracks[i].size = cols.track(i);
			for(int i = 0; i < row_count; i++)
				row_tracks[i].size = rows.track(i);

			collapse_auto_fit(col_tracks, cols, true);
			collapse_auto_fit(row_tracks, rows, false);
		}
	} // namespace

	void setup_grid(render_item_grid* self, const containing_block_context& self_size, bool measuring, grid_setup& g)
	{
		setup_builder b{self, self_size, measuring, g};

		b.find_gaps();
		b.build_axes();
		b.collect_items();
		b.place_items();
		b.make_tracks();
	}
} // namespace yurba::html::grid
