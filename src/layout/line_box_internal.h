#pragma once
#include "line_box.h"
#include "render_item.h"
#include "document.h"
#include <cmath>

namespace yurba::html
{
	enum bidi_class
	{
		bc_n,  // neutral
		bc_l,  // strong left-to-right
		bc_r,  // strong right-to-left
		bc_en, // number
	};

	bidi_class bidi_class_of(char32_t c);
	// the text as it is drawn right to left: the characters in reverse, the brackets mirrored
	std::string right_to_left(const std::string& text);
	// of a line's item; atomic inlines are neutral
	bidi_class bidi_class_of(const std::shared_ptr<render_item>& item);

	// An inline box's extent above and below its baseline with its half-leading (CSS 2.2 §10.8.1). As Blink: the leading is
	// the line height less the font's ascent + descent without the line gap (our ascent and descent carry its halves), its
	// upper half floored in device px, so it may be negative (css21 vertical-align-117/118: Times 0.5in/1em). With
	// line-height: normal the line gap is all there is.
	inline void leading_box(const css_line_height_t& line_height, const font_metrics& fm, double dpr, pixel_t& over, pixel_t& under)
	{
		if(line_height.css_value.is_predefined())
		{
			over = fm.height - fm.descent;
			under = fm.descent;
			return;
		}

		const pixel_t lh = line_height.computed_value;
		const double ascent = float(fm.ascent - fm.content_inset_top);
		const double descent = float(fm.descent - fm.content_inset_bottom);
		const double half = std::floor((float(lh) - ascent - descent) * dpr / 2 + 1e-4) / dpr;

		over = pixel_t(float(ascent + half));
		under = lh - over;
	}

	// The white-space that decides a break next to this line item. An atomic inline's own white-space applies inside it;
	// the opportunity before or after it follows the nearest common ancestor's (css-text-3 §5.1), here its parent's:
	// Google Maps' footer links are white-space: nowrap inline-blocks with no space between them, and they never wrapped.
	inline white_space break_white_space(const std::shared_ptr<render_item>& ri)
	{
		const auto& el = ri->src_el();
		const auto display = el->css().get_display();
		const bool atomic = el->is_replaced() || (display != display_inline_text && display != display_inline);

		if(atomic && !el->is_break() && el->parent())
		{
			return el->parent()->css().get_white_space();
		}

		return el->css().get_white_space();
	}

	// a space of white-space: break-spaces: it doesn't hang at the line's end, and the line may break after it
	inline bool breaks_after_itself(const std::shared_ptr<render_item>& ri)
	{
		if(!ri->is_space() || ri->is_break() || break_white_space(ri) != white_space_pre_wrap) return false;

		// a text's own style doesn't have it
		const element* par = ri->src_el()->parent_ptr();
		return par && par->css().get_ws_collapse() == ws_collapse_break_spaces;
	}
} // namespace yurba::html
