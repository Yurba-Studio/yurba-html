#pragma once
#include "iterators.h"
#include "render_item.h"

namespace yurba::html
{
	struct inline_or_positioned_selector final : iterator_selector
	{
			inline_selector inlines;

			bool select(const std::shared_ptr<render_item>& el) override
			{
				auto pos = el->src_el()->css().get_position();

				return inlines.select(el) || pos == element_position_absolute || pos == element_position_fixed;
			}
	};
} // namespace yurba::html
