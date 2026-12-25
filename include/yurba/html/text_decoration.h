#ifndef YURBA_HTML_TEXT_DECORATION_H
#define YURBA_HTML_TEXT_DECORATION_H

#include "types.h"
#include "web_color.h"
#include <memory>

namespace yurba::html
{
	class document_container;

	// The lines one box declares for its text and the text of the boxes inside. The sizes are CSS px and come from that box's
	// font: a bigger word in an underlined link has the link's underline.
	struct text_decoration
	{
			int line = text_decoration_line_none;
			text_decoration_style style = text_decoration_style_solid;
			// currentcolor: that of the box that has this as its own
			web_color color = web_color::current_color;
			float thickness = 1;
			// solid and double lines are whole device px
			float solid_thickness = 1;
			// the underline's top, below the box's baseline
			float underline = 0;
			float ascent = 0;
			// the box's baseline below that of the text (inside a <sup>)
			float shift = 0;
			// of the boxes around it
			std::shared_ptr<const text_decoration> outer;
	};

	using text_decorations = std::shared_ptr<const text_decoration>;

	bool style_same(const text_decorations& a, const text_decorations& b);
	// equal for equal decorations
	uint64_t text_decorations_print(const text_decorations& list);
	// what the text of a box inside gets: current is the box's own colour, shift its baseline below the inner box's
	text_decorations pass_text_decorations(const text_decorations& list, const web_color& current, float shift);
	// how far the lines may reach past the text's box, up or down
	float text_decorations_reach(const text_decorations& list);
	// some style has dots, dashes or waves, which run on through all of a line's text
	bool has_line_pattern(const text_decorations& list);

	// a line as document_container::draw_text_line draws it
	struct text_line
	{
			enum kind_t
			{
				bar,
				dashes,
				dots,
				wave
			} kind = bar;

			web_color color;
			float left = 0;
			float right = 0;
			// the middle of the line
			float y = 0;
			float thickness = 1;
			// where the pattern starts, at left or before it
			float start = 0;
			// a dash (a dot's width, a wave's length) and the space after it
			float dash = 0;
			float gap = 0;
			// how far a wave's control points are from the middle
			float swing = 0;
	};

	// a piece of text and the part of its line that the decorations run along
	struct decorated_box
	{
			float left = 0;
			float right = 0;
			// without the font's line gap
			float top = 0;
			float baseline = 0;
			// what rounding the text's place to whole px took off the baseline
			float baseline_cut = 0;
			float run_left = 0;
			float run_right = 0;
			double dpr = 1;
	};

	// lines: which of them (text_decoration_line bits)
	void draw_text_decoration(document_container& container, uint_ptr hdc, const text_decoration& decoration, int lines,
	                          const decorated_box& box, const web_color& color);

	// all of them, the outermost first; color gives a decoration's colour
	template<class color_fn>
	void draw_text_decorations(document_container& container, uint_ptr hdc, const text_decoration& list, int lines,
	                           const decorated_box& box, const color_fn& color)
	{
		if(list.outer) draw_text_decorations(container, hdc, *list.outer, lines, box, color);
		draw_text_decoration(container, hdc, list, lines, box, color(list));
	}
} // namespace yurba::html

#endif // YURBA_HTML_TEXT_DECORATION_H
