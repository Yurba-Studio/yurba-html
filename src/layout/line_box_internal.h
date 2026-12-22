#pragma once
#include "line_box.h"
#include "render_item.h"
#include "document.h"

namespace yurba::html
{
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
} // namespace yurba::html
