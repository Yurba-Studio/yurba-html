#include "html.h"
#include "css_properties.h"
#include "document.h"
#include "html_tag.h"
#include "document_container.h"
#include "css_properties_internal.h"

namespace yurba::html
{
	void css_properties::compute_animation_values(const html_tag* el, const document::ptr& doc)
	{
		static const css_token_vector none;
		static const string_id transition_ids[] = {_transition_property_, _transition_duration_, _transition_timing_function_,
		                                           _transition_delay_, _transition_behavior_};
		static const string_id animation_ids[] = {_animation_name_,      _animation_duration_,        _animation_timing_function_,
		                                          _animation_delay_,     _animation_iteration_count_, _animation_direction_,
		                                          _animation_fill_mode_, _animation_play_state_};

		for(int i = 0; i < 5; i++)
		{
			g_anim().m_transition_tokens[i] = el->get_property<css_token_vector>(
				transition_ids[i], false, none, goffset(anim, m_transition_tokens) + i * sizeof(css_token_vector));
		}

		for(int i = 0; i < 8; i++)
		{
			g_anim().m_animation_tokens[i] = el->get_property<css_token_vector>(
				animation_ids[i], false, none, goffset(anim, m_animation_tokens) + i * sizeof(css_token_vector));
		}

		g_anim().m_transitions = compute_transitions(g_anim().m_transition_tokens);
		g_anim().m_animations = compute_animations(g_anim().m_animation_tokens);

		static const string_id timeline_ids[] = {_animation_timeline_, _animation_range_start_, _animation_range_end_,
		                                         _animation_composition_};
		for(int i = 0; i < 4; i++)
		{
			g_anim().m_animation_timeline_tokens[i] = el->get_property<css_token_vector>(
				timeline_ids[i], false, none, goffset(anim, m_animation_timeline_tokens) + i * sizeof(css_token_vector));
		}

		if(!g_anim().m_animations.empty())
		{
			std::vector<anim_timeline> timelines;
			std::vector<anim_range_edge> starts;
			std::vector<anim_range_edge> ends;

			if(!g_anim().m_animation_timeline_tokens[0].empty())
				parse_animation_timelines(g_anim().m_animation_timeline_tokens[0], timelines);
			if(!g_anim().m_animation_timeline_tokens[1].empty())
				parse_animation_range_edges(g_anim().m_animation_timeline_tokens[1], false, starts);
			if(!g_anim().m_animation_timeline_tokens[2].empty())
				parse_animation_range_edges(g_anim().m_animation_timeline_tokens[2], true, ends);

			std::vector<int> composites;
			for(const auto& tok : g_anim().m_animation_timeline_tokens[3])
			{
				if(tok.type == IDENT) composites.push_back(animation_composite(tok.ident()));
			}

			for(size_t i = 0; i < g_anim().m_animations.size(); i++)
			{
				auto& a = g_anim().m_animations[i];
				if(!composites.empty()) a.composite = composites[i % composites.size()];
				if(!timelines.empty()) a.timeline = timelines[i % timelines.size()];
				a.range_start.offset = css_length(0, css_units_percentage);
				a.range_end.offset = css_length(100, css_units_percentage);
				if(!starts.empty()) a.range_start = starts[i % starts.size()];
				if(!ends.empty()) a.range_end = ends[i % ends.size()];

				for(css_length* l : {&a.timeline.inset_start, &a.timeline.inset_end, &a.range_start.offset, &a.range_end.offset})
				{
					if(!l->is_predefined() && l->units() != css_units_percentage) doc->cvt_units(*l, g_text().m_font_metrics, 0_px);
				}
			}
		}
	}

	void css_properties::compute_timelines(const html_tag* el, const document::ptr& doc)
	{
		static const css_token_vector none;

		static const string_id own_ids[] = {_scroll_timeline_name_, _scroll_timeline_axis_, _view_timeline_name_,
		                                    _view_timeline_axis_,   _view_timeline_inset_,  _view_transition_name_};
		for(int i = 0; i < 6; i++)
		{
			g_anim().m_timeline_tokens[i] = el->get_property<css_token_vector>(
				own_ids[i], false, none, goffset(anim, m_timeline_tokens) + i * sizeof(css_token_vector));
		}

		auto dashed = [](const css_token_vector& t)
		{
			return t.size() == 1 && t[0].type == IDENT && t[0].name().starts_with("--") ? t[0].name() : std::string();
		};

		g_rare().m_scroll_timeline_name = dashed(g_anim().m_timeline_tokens[0]);
		g_rare().m_scroll_timeline_axis =
			g_anim().m_timeline_tokens[1].size() == 1 ? std::max(0, parse_timeline_axis(g_anim().m_timeline_tokens[1][0])) : 0;
		g_rare().m_view_timeline_name = dashed(g_anim().m_timeline_tokens[2]);
		g_rare().m_view_timeline_axis =
			g_anim().m_timeline_tokens[3].size() == 1 ? std::max(0, parse_timeline_axis(g_anim().m_timeline_tokens[3][0])) : 0;

		g_rare().m_view_timeline_inset[0].predef(0);
		g_rare().m_view_timeline_inset[1].predef(0);
		static constexpr auto auto_kw = split_css_values<1>("auto");

		for(size_t i = 0; i < g_anim().m_timeline_tokens[4].size() && i < 2; i++)
		{
			css_length l;
			if(l.from_token(g_anim().m_timeline_tokens[4][i], f_length_percentage, auto_kw))
			{
				if(!l.is_predefined() && l.units() != css_units_percentage) doc->cvt_units(l, g_text().m_font_metrics, 0_px);

				g_rare().m_view_timeline_inset[i] = l;
				if(i == 0) g_rare().m_view_timeline_inset[1] = l;
			}
		}

		g_rare().m_view_transition_name = g_anim().m_timeline_tokens[5].size() == 1 && g_anim().m_timeline_tokens[5][0].ident() != "none"
		                                      ? g_anim().m_timeline_tokens[5][0].name()
		                                      : std::string();
	}
} // namespace yurba::html
