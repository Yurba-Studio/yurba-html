#ifndef YURBA_HTML_PAINTED_RENDERS_H
#define YURBA_HTML_PAINTED_RENDERS_H
#include "element.h"
#include "render_item.h"

namespace yurba::html
{
	// The boxes that paint el: for a row or a row group its own, which the element isn't told of, and its cells, which its
	// background is drawn in.
	template<class F>
	void for_painted_renders(element* el, F&& func)
	{
		bool any = false;
		el->run_on_renderers(
			[&](const std::shared_ptr<render_item>& ri)
			{
				any = true;
				return func(ri);
			});

		const style_display display = el->css().get_display();
		if(any || !is_one_of(display, display_table_row, display_table_row_group, display_table_header_group, display_table_footer_group,
		                     display_table_column, display_table_column_group))
		{
			return;
		}

		const auto part = el->painted_item();
		if(!part) return;

		func(part);

		for(const auto& child : el->children())
			for_painted_renders(child.get(), func);
	}
} // namespace yurba::html

#endif
