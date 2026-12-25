#include "html.h"
#include "text_decoration.h"
#include "document_container.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace yurba::html
{
	bool style_same(const text_decorations& a, const text_decorations& b)
	{
		if(a == b) return true;
		if(!a || !b) return false;

		return a->line == b->line && a->style == b->style && a->color == b->color && a->thickness == b->thickness &&
		       a->solid_thickness == b->solid_thickness && a->underline == b->underline && a->ascent == b->ascent && a->shift == b->shift &&
		       style_same(a->outer, b->outer);
	}

	uint64_t text_decorations_print(const text_decorations& list)
	{
		uint64_t h = 1469598103934665603ull;
		auto mix = [&h](uint64_t v)
		{
			h = (h ^ v) * 1099511628211ull;
		};

		auto pair = [&mix](float a, float b)
		{
			uint32_t bits[2];
			std::memcpy(&bits[0], &a, sizeof(a));
			std::memcpy(&bits[1], &b, sizeof(b));
			mix((uint64_t) bits[0] << 32 | bits[1]);
		};

		for(const text_decoration* d = list.get(); d; d = d->outer.get())
		{
			const web_color& c = d->color;
			mix((uint64_t) d->line | (uint64_t) d->style << 8);
			mix((uint64_t) c.red << 24 | (uint64_t) c.green << 16 | (uint64_t) c.blue << 8 | c.alpha | (uint64_t) c.is_current_color << 32);
			pair(d->thickness, d->solid_thickness);
			pair(d->underline, d->ascent);
			pair(d->shift, 0);
		}
		return h;
	}

	text_decorations pass_text_decorations(const text_decorations& list, const web_color& current, float shift)
	{
		// only a box's own decoration, the first, may be currentcolor
		if(!list || (shift == 0 && !list->color.is_current_color)) return list;

		auto passed = std::make_shared<text_decoration>(*list);
		if(passed->color.is_current_color) passed->color = current;

		if(shift != 0)
		{
			passed->shift += shift;
			passed->outer = pass_text_decorations(list->outer, current, shift);
		}
		return passed;
	}

	float text_decorations_reach(const text_decorations& list)
	{
		float reach = 0;
		for(const text_decoration* d = list.get(); d; d = d->outer.get())
		{
			const float line = d->style == text_decoration_style_solid ? d->solid_thickness + 1 : d->thickness * 3 + 4;
			const float away = d->line & text_decoration_line_underline ? std::abs(d->underline + d->shift) : 0;
			reach = std::max(reach, away + line);
		}
		return reach;
	}

	bool has_line_pattern(const text_decorations& list)
	{
		for(const text_decoration* d = list.get(); d; d = d->outer.get())
		{
			if(d->style != text_decoration_style_solid && d->style != text_decoration_style_double) return true;
		}
		return false;
	}

	namespace
	{
		// half up, so a line rounds the same at any scroll offset
		double whole(double v)
		{
			return std::floor(v + 0.5);
		}

		// the space nearest to gap that lets a line of this length end with a dash, as Blink picks it
		double fitting_gap(double length, double dash, double gap)
		{
			const double fewer = std::floor((length + gap) / (dash + gap));
			if(fewer < 1) return length;

			const double narrow = (length - (fewer + 1) * dash) / fewer;
			if(fewer < 2) return narrow > 0 ? narrow : length;

			const double wide = (length - fewer * dash) / (fewer - 1);
			return narrow <= 0 || std::abs(wide - gap) < std::abs(narrow - gap) ? wide : narrow;
		}

		// Draws one line of a decoration in its style. The numbers are device px, all of them Blink's.
		struct line_painter
		{
				document_container& container;
				uint_ptr hdc;
				const text_decoration& decoration;
				const decorated_box& box;
				const web_color& color;
				double thickness;

				void draw(text_line::kind_t kind, double y, double line_thickness, double dash = 0, double gap = 0, double swing = 0) const
				{
					const auto css = [this](double v)
					{
						return static_cast<float>(v / box.dpr);
					};

					text_line drawn;
					drawn.kind = kind;
					drawn.color = color;
					drawn.left = box.left;
					drawn.right = box.right;
					drawn.start = std::min(box.run_left, box.left);
					drawn.y = css(y);
					drawn.thickness = css(line_thickness);
					drawn.dash = css(dash);
					drawn.gap = css(gap);
					drawn.swing = css(swing);
					container.draw_text_line(hdc, drawn);
				}

				void bar(double top) const
				{
					const double height = decoration.solid_thickness * box.dpr;
					draw(text_line::bar, whole(top) + height / 2, height);
				}

				void broken(double top) const
				{
					const double width = whole(thickness);
					double y = std::floor(whole(top) + std::max(thickness / 2, 0.5));
					if(static_cast<int>(width) % 2) y += 0.5;

					const bool dotted = decoration.style == text_decoration_style_dotted;
					const double dash = dotted ? width : width * (width >= 3 ? 2 : 3);
					const double gap = dotted || width >= 3 ? width : width * 2;
					const double length = (std::max(box.run_right, box.right) - std::min(box.run_left, box.left)) * box.dpr;

					// small dots are squares and stay on whole px
					if(dotted && width <= 3)
						draw(text_line::dashes, y, thickness, dash, gap);
					else
						draw(dotted ? text_line::dots : text_line::dashes, y, thickness, dash, fitting_gap(length, dash, gap));
				}

				// first and second: the tops of a double line's lines; middle: a wave's
				void line(double first, double second, double middle) const
				{
					switch(decoration.style)
					{
					case text_decoration_style_double:
						bar(first);
						bar(second);
						break;

					case text_decoration_style_dotted:
					case text_decoration_style_dashed:
						broken(first);
						break;

					case text_decoration_style_wavy:
						draw(text_line::wave, whole(middle) + 0.5, thickness, 1 + 2 * whole(2 * thickness + 0.5), 0,
						     0.5 + whole(3 * thickness + 0.5));
						break;

					default:
						bar(first);
						break;
					}
				}
		};
	} // namespace

	void draw_text_decoration(document_container& container, uint_ptr hdc, const text_decoration& decoration, int lines,
	                          const decorated_box& box, const web_color& color)
	{
		if(color.alpha == 0 || !(box.right > box.left)) return;

		const double dpr = box.dpr;
		const double thickness = decoration.thickness * dpr;
		const line_painter painter{container, hdc, decoration, box, color, thickness};
		lines &= decoration.line;

		if(lines & text_decoration_line_underline)
		{
			// the other box's baseline is rounded once, as its own text is
			const double baseline =
				decoration.shift == 0 ? box.baseline : whole(box.baseline + box.baseline_cut + decoration.shift + 1.0 / 64);
			const double top = (baseline + decoration.underline) * dpr;
			painter.line(top, top + thickness + 1, top + thickness + 1);
		}

		if(lines & text_decoration_line_overline)
		{
			const double top = (box.top - decoration.solid_thickness) * dpr;
			painter.line(top, top - thickness - 1, top - thickness - 1);
		}

		if(lines & text_decoration_line_line_through)
		{
			const double top = whole((box.top + decoration.ascent * 2 / 3) * dpr - thickness / 2);
			painter.line(top, top + std::floor(thickness + 1), top);
		}
	}
} // namespace yurba::html
