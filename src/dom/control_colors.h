#ifndef YURBA_HTML_CONTROL_COLORS_H
#define YURBA_HTML_CONTROL_COLORS_H

#include "web_color.h"

// what Chrome paints checkboxes, sliders and progress bars with
namespace yurba::html::control_colors
{
	inline const web_color accent(0x00, 0x75, 0xff);
	inline const web_color edge(0x76, 0x76, 0x76);
	inline const web_color fill(0xff, 0xff, 0xff);
	inline const web_color disabled_accent(0xa0, 0xc4, 0xff);
	inline const web_color disabled_edge(0xc0, 0xc0, 0xc0);
	inline const web_color disabled_fill(0xf5, 0xf5, 0xf5);
} // namespace yurba::html::control_colors

#endif // YURBA_HTML_CONTROL_COLORS_H
