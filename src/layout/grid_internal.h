#pragma once
#include "render_grid.h"
#include "document.h"
#include <algorithm>
#include <functional>
#include <limits>
#include <map>

namespace yurba::html
{
	namespace grid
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

				kind_t kind = k_auto;
				css_length len; // k_length, k_percentage, k_fit_content
				float flex = 0;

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

				bool has_auto_repeat = false;
				bool auto_fit = false;
				size_t auto_repeat_pos = 0; // index in tracks where the repetitions are inserted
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

		struct grid_line
		{
				bool is_auto = true;
				bool is_span = false;
				int number = 0;
				std::string name;
		};

		struct axis_info
		{
				std::vector<track_size> tracks;     // explicit tracks
				std::vector<line_names> names;      // names of the explicit lines (tracks.size() + 1)
				std::vector<size_t> declared_names; // per line: how many of its names the track list gave it
				std::vector<track_size> auto_sizes; // grid-auto-rows/columns
				std::vector<bool> auto_fit;         // per explicit track: belongs to auto-fit repetition

				// n < 0 counts from the end; -1 if not found
				int find_line(const std::string& name, int n) const
				{
					if(n == 0) n = 1;
					if(n > 0)
					{
						for(size_t i = 0; i < names.size(); i++)
						{
							if(std::ranges::contains(names[i], name) && --n == 0) return static_cast<int>(i);
						}
					}
					else
					{
						for(size_t i = names.size(); i-- > 0;)
						{
							if(std::ranges::contains(names[i], name) && ++n == 0) return static_cast<int>(i);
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
				int start = 0;
				int span = 1;
		};

		struct grid_item
		{
				std::shared_ptr<render_item> el;
				int order = 0;
				int src_order = 0;
				placement row;
				placement col;
				// baseline from the margin box top
				bool baseline = false;
				bool last_baseline = false;
				float ascent = 0;
				float baseline_shift = 0;

				// outer sizes, including margins
				bool measured = false;
				float min_width = 0;
				float max_width = 0;
				// 0 for a scroll container
				float min_contribution = 0;
				float height = 0;     // for the current column widths
				float min_height = 0; // the row's minimum contribution: only the edges for a scroll container

				// The layout at the column width gives the height for the rows. It is a measure() where it can be: a grid
				// with one changed item then takes the others' heights from their caches instead of laying each out
				// again (a footer of 24 cards whose texts a script types took 50 ms per frame). If the rows give the
				// item no other layout, this one is made its final layout.
				containing_block_context first_cb;
				bool first_measured = false;
		};

		struct track
		{
				track_size size;
				float base = 0;
				float limit = 0;
				bool collapsed = false; // empty auto-fit track
				float pos = 0;          // start position of the track (with gaps)

				bool is_flex() const { return size.max.kind == track_breadth::k_flex; }
		};

		struct area_rect
		{
				int row_start = 0;
				int row_end = 0;
				int col_start = 0;
				int col_end = 0;
		};

		// shared by layout and compute_intrinsic
		struct grid_setup
		{
				float column_gap = 0;
				float row_gap = 0;
				float avail_height = 0;
				bool avail_height_def = false;
				bool sub_cols = false;
				bool sub_rows = false;
				axis_info cols;
				axis_info rows;
				std::vector<grid_item> items;
				std::vector<track> col_tracks;
				std::vector<track> row_tracks;
		};

		inline float to_px(const css_length& len, const render_item* container, float percent_base)
		{
			return static_cast<float>(
				container->src_el()->get_document()->to_pixels(len, container->css().get_font_metrics(), pixel_t(percent_base)));
		}

		// grid_template.cpp
		line_names parse_line_names(const css_token& tok);
		bool parse_track_list(const css_token_vector& tokens, track_list& out, bool allow_repeat = true);
		grid_line parse_grid_line(const css_token_vector& tokens);
		placement resolve_placement(const grid_line& start, const grid_line& end, const axis_info& axis);
		void parse_areas(const css_token_vector& tokens, std::map<std::string, area_rect>& areas, int& rows, int& cols);
		// min_avail: a definite min size; with it the fewest repetitions that fill it
		axis_info build_axis(const track_list& list, const css_token_vector& auto_tokens, int min_tracks, float avail, bool avail_definite,
		                     float gap, const render_item* container, float min_avail = -1);
		bool is_subgrid_value(const css_token_vector& tokens);
		// subgrid <line-name-list>: span + 1 names
		std::vector<line_names> subgrid_line_names(const css_token_vector& tokens, int span);
		void subgrid_tracks(track_list& list, const std::vector<float>& sizes, int span);

		// grid_tracks.cpp
		// css-grid-2 §12; contributions(item) returns {min-content, max-content}
		void size_tracks(std::vector<track>& tracks, std::vector<grid_item*>& items, bool is_columns, float avail, bool avail_definite,
		                 float gap, bool stretch_auto, const render_item* container,
		                 const std::function<std::pair<float, float>(grid_item&)>& contributions, float* min_content_size = nullptr);
		float place_tracks(std::vector<track>& tracks, float gap, float avail, bool avail_definite, int distribution, bool safe = false);
		int align_content_to_distribution(flex_align_content ac);

		// grid_setup.cpp
		void measure_item_width(grid_item& item, const containing_block_context& self_size, formatting_context* fmt_ctx);
		// column subgrids give their items instead of themselves
		void column_items(render_item_grid* self, std::vector<grid_item>& items, float column_gap,
		                  const containing_block_context& self_size, formatting_context* fmt_ctx, std::vector<grid_item>& sub_items,
		                  std::vector<grid_item*>& ptrs, const axis_info& cols);
		void setup_grid(render_item_grid* self, const containing_block_context& self_size, bool measuring, grid_setup& g);
	} // namespace grid

	struct grid_abspos_info
	{
			grid::axis_info cols;
			grid::axis_info rows;
			// in the content box, implicit tracks included
			std::vector<float> col_start;
			std::vector<float> col_end;
			std::vector<float> row_start;
			std::vector<float> row_end;
	};
} // namespace yurba::html
