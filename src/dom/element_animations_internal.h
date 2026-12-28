#pragma once
#include "element_animations.h"
#include <string>

namespace yurba::html
{
	namespace animation_detail
	{
		// interpolate-size: allow-keywords on the element being animated
		inline thread_local bool t_size_keywords = false;

		// A composed value stays a calc-size(), even when nothing of the size is left in it.
		inline thread_local bool t_keep_size = false;

		inline double lerp(double a, double b, double t)
		{
			return a + (b - a) * t;
		}

		bool lengths_interpolable(const css_length& a, const css_length& b, int prop);
		bool values_equal(int prop, const anim_value& a, const anim_value& b);
		anim_value interpolate(int prop, const anim_value& a, const anim_value& b, double t, size box);
		// current: the color shown now, for the ends that are currentcolor
		anim_value interpolate(int prop, const anim_value& a, const anim_value& b, double t, size box, const web_color& current);
		anim_value add_value(int prop, const anim_value& under, const anim_value& value);

		uint64_t transition_mask(const std::string& name);
		bool animated_as_value(const std::string& name);
		bool not_animatable(const std::string& name);

		void add_animation_event(html_tag* el, const char* type, const std::string& name, double elapsed_ms);
	} // namespace animation_detail

	using namespace animation_detail;
} // namespace yurba::html
