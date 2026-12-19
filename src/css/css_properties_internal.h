#pragma once
// include it last: its macros have common names
#include "css_properties.h"
#include <cstddef>

// a field's location for html_tag::get_property (css_properties::field_at)
#define offset(member)         css_properties::group_offset(css_properties::grp_base, offsetof(yurba::html::css_properties, member))
#define goffset(group, member) css_properties::group_offset(css_properties::grp_##group, offsetof(yurba::html::style_##group, member))

namespace yurba::html
{
	// for units relative to the font when only its size is known
	inline font_metrics metrics_for_size(pixel_t font_size)
	{
		font_metrics fm = {};
		fm.font_size = font_size;
		fm.x_height = font_size / 2;
		fm.ch_width = font_size / 2;
		return fm;
	}
} // namespace yurba::html
