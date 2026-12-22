#include "html.h"
#include "grid_internal.h"
#include <algorithm>
#include <cmath>

namespace yurba::html::grid
{
	namespace
	{
		struct track_sizer
		{
				std::vector<track>& tracks;
				std::vector<grid_item*>& items;
				const bool is_columns;
				const float avail;
				const bool avail_definite;
				const float gap;
				const render_item* container;
				const std::function<std::pair<float, float>(grid_item&)>& contributions;

				const size_t n = tracks.size();
				std::vector<float> grow;
				std::vector<grid_item*> sorted;
				float total_gaps = 0;

				int start_of(const grid_item* it) const { return is_columns ? it->col.start : it->row.start; }

				int span_of(const grid_item* it) const { return is_columns ? it->col.span : it->row.span; }

				bool min_is_intrinsic(const track& t) const
				{
					return t.size.min.is_intrinsic() || (t.size.min.kind == track_breadth::k_percentage && !avail_definite);
				}

				bool max_is_intrinsic(const track& t) const
				{
					return t.size.max.is_intrinsic() || (t.size.max.kind == track_breadth::k_percentage && !avail_definite);
				}

				bool crosses_flex(const grid_item* it) const
				{
					for(int i = start_of(it); i < start_of(it) + span_of(it); i++)
					{
						if(tracks[i].is_flex()) return true;
					}

					return false;
				}

				float sum_base() const
				{
					float s = total_gaps;
					for(auto& t : tracks)
						s += t.base;

					return s;
				}

				void init_sizes();
				void resolve_intrinsic();
				void add_single(int s, float min_c, float max_c);
				void add_spanning(int s, int span, float min_c, float max_c);
				void add_crossing_flex();
				void count_gaps();
				void maximize();
				float definite_fraction() const;
				float indefinite_fraction() const;
				void expand_flexible();
				void stretch_auto_tracks();
		};

		void track_sizer::init_sizes()
		{
			for(auto& t : tracks)
			{
				if(t.collapsed)
				{
					t.base = t.limit = 0;
					continue;
				}

				const auto& mn = t.size.min;
				const auto& mx = t.size.max;

				t.base = 0;
				if(mn.kind == track_breadth::k_length)
					t.base = to_px(mn.len, container, 0);
				else if(mn.kind == track_breadth::k_percentage && avail_definite)
					t.base = to_px(mn.len, container, avail);

				if(mx.kind == track_breadth::k_length)
					t.limit = to_px(mx.len, container, 0);
				else if(mx.kind == track_breadth::k_percentage && avail_definite)
					t.limit = to_px(mx.len, container, avail);
				else
					t.limit = infinite;

				if(t.limit < t.base) t.limit = t.base;
			}
		}

		// items that cross no flexible track
		void track_sizer::resolve_intrinsic()
		{
			grow.assign(n, -1);
			sorted = items;
			std::stable_sort(sorted.begin(), sorted.end(), [&](grid_item* a, grid_item* b) { return span_of(a) < span_of(b); });

			for(auto* it : sorted)
			{
				int s = start_of(it);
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
					add_single(s, min_c, max_c);
				else
					add_spanning(s, span, min_c, max_c);
			}

			for(size_t i = 0; i < n; i++)
			{
				auto& t = tracks[i];
				if(t.collapsed) continue;

				if(max_is_intrinsic(t)) t.limit = std::max(t.base, grow[i] >= 0 ? grow[i] : t.base);
				if(t.limit < t.base) t.limit = t.base;
			}
		}

		void track_sizer::add_single(int s, float min_c, float max_c)
		{
			auto& t = tracks[s];
			if(t.collapsed) return;

			if(min_is_intrinsic(t))
			{
				float c = t.size.min.kind == track_breadth::k_max_content ? max_c : min_c;
				if(t.size.min.kind == track_breadth::k_auto && !max_is_intrinsic(t) && t.limit < infinite) c = std::min(c, t.limit);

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
		}

		void track_sizer::add_spanning(int s, int span, float min_c, float max_c)
		{
			float spanned_base = gap * static_cast<float>(span - 1);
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
				for(int i : intrinsic_min)
					tracks[i].base += add;
			}

			if(max_c > spanned_limit && !intrinsic_max.empty())
			{
				float add = (max_c - spanned_limit) / static_cast<float>(intrinsic_max.size());
				for(int i : intrinsic_max)
					grow[i] = std::max(grow[i], 0.0f) + add;
			}
		}

		void track_sizer::add_crossing_flex()
		{
			for(auto* it : sorted)
			{
				if(!crosses_flex(it)) continue;

				int s = start_of(it);
				int span = span_of(it);
				float sum = gap * static_cast<float>(span - 1);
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
					for(int i : flex_tracks)
						tracks[i].base += add;
				}
			}
		}

		void track_sizer::count_gaps()
		{
			int visible = 0;
			for(auto& t : tracks)
				if(!t.collapsed) visible++;

			total_gaps = gap * static_cast<float>(std::max(0, visible - 1));
		}

		void track_sizer::maximize()
		{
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
						t->base += add;
						free -= add;
					}
				}
			}
			else
			{
				for(auto& t : tracks)
					if(!t.collapsed && !t.is_flex() && t.limit < infinite) t.base = t.limit;
			}
		}

		float track_sizer::definite_fraction() const
		{
			float fr = 0;
			std::vector<bool> inflexible(n, false);
			for(int iter = 0; iter < 10; iter++)
			{
				float leftover = avail - total_gaps;
				float flex_sum = 0;

				for(size_t i = 0; i < n; i++)
				{
					if(tracks[i].collapsed) continue;

					if(tracks[i].is_flex() && !inflexible[i])
						flex_sum += tracks[i].size.max.flex;
					else
						leftover -= tracks[i].base;
				}

				fr = flex_sum > 0 ? std::max(0.0f, leftover) / std::max(flex_sum, 1.0f) : 0;

				bool restart = false;
				for(size_t i = 0; i < n; i++)
				{
					if(tracks[i].is_flex() && !inflexible[i] && !tracks[i].collapsed && fr * tracks[i].size.max.flex < tracks[i].base)
					{
						inflexible[i] = true;
						restart = true;
					}
				}

				if(!restart) break;
			}

			return fr;
		}

		float track_sizer::indefinite_fraction() const
		{
			float fr = 0;
			for(auto& t : tracks)
			{
				if(!t.is_flex() || t.collapsed) continue;

				float f = t.size.max.flex;
				fr = std::max(fr, f > 1 ? t.base / f : t.base);
			}

			for(auto* it : items)
			{
				if(!crosses_flex(it)) continue;

				int s = start_of(it);
				float max_c = contributions(*it).second;
				float flex_sum = 0;
				float fixed = gap * static_cast<float>(span_of(it) - 1);

				for(int i = s; i < s + span_of(it); i++)
				{
					if(tracks[i].is_flex())
						flex_sum += tracks[i].size.max.flex;
					else
						fixed += tracks[i].base;
				}

				if(flex_sum > 0) fr = std::max(fr, (max_c - fixed) / std::max(flex_sum, 1.0f));
			}

			return fr;
		}

		void track_sizer::expand_flexible()
		{
			const float fr = avail_definite ? definite_fraction() : indefinite_fraction();

			// Blink sizes the flexible tracks in LayoutUnits (1/64 px, floored), carrying what each loses to the
			// next (1000px as 1fr 1fr 1fr: 333.328125, 333.328125, 333.34375; 973 x 1fr still fills 100px)
			track* last_flex = nullptr;
			double leftover = 0;
			for(auto& t : tracks)
			{
				if(!t.is_flex() || t.collapsed) continue;

				double want = (double) fr * t.size.max.flex + leftover;
				if(want > t.base)
				{
					t.base = (float) (std::floor(want * 64 + 1e-6) / 64);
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

		void track_sizer::stretch_auto_tracks()
		{
			float free = avail - sum_base();

			if(free > 0)
			{
				std::vector<track*> auto_tracks;
				for(auto& t : tracks)
					if(!t.collapsed && t.size.max.kind == track_breadth::k_auto) auto_tracks.push_back(&t);

				for(auto* t : auto_tracks)
					t->base += free / static_cast<float>(auto_tracks.size());
			}
		}
	} // namespace

	void size_tracks(std::vector<track>& tracks, std::vector<grid_item*>& items, bool is_columns, float avail, bool avail_definite,
	                 float gap, bool stretch_auto, const render_item* container,
	                 const std::function<std::pair<float, float>(grid_item&)>& contributions, float* min_content_size)
	{
		if(tracks.empty()) return;

		track_sizer s{tracks, items, is_columns, avail, avail_definite, gap, container, contributions};

		s.init_sizes();
		s.resolve_intrinsic();
		s.add_crossing_flex();
		s.count_gaps();

		if(min_content_size) *min_content_size = s.sum_base();

		s.maximize();

		bool has_flex = std::any_of(tracks.begin(), tracks.end(), [](const track& t) { return t.is_flex() && !t.collapsed; });
		if(has_flex) s.expand_flexible();
		if(avail_definite && stretch_auto) s.stretch_auto_tracks();
	}

	float place_tracks(std::vector<track>& tracks, float gap, float avail, bool avail_definite, int distribution, bool safe)
	{
		float total = 0;
		int visible = 0;

		for(auto& t : tracks)
		{
			if(t.collapsed) continue;

			total += t.base;
			visible++;
		}

		total += gap * static_cast<float>(std::max(0, visible - 1));

		float free = avail_definite ? avail - total : 0;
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

		float pos = start;
		bool first = true;
		for(auto& t : tracks)
		{
			if(!t.collapsed)
			{
				if(!first) pos += gap + extra;
				first = false;
			}

			t.pos = pos;
			pos += t.base;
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
} // namespace yurba::html::grid
