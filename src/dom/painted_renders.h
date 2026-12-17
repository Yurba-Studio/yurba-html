#ifndef YURBA_HTML_PAINTED_RENDERS_H
#define YURBA_HTML_PAINTED_RENDERS_H
#include "element.h"
#include "render_item.h"

namespace yurba::html
{
    // The boxes that paint el. A table row or row group has no box of its own (the table lays out its cells, and a
    // row's background is drawn in them), so a restyle of one repaints its cells: a :hover background on a row
    // (YouTube's settings menu items) never repainted.
    template <class F> void for_painted_renders(element* el, F&& func)
    {
        bool any = false;
        el->run_on_renderers([&](const std::shared_ptr<render_item>& ri) {
            any = true;
            return func(ri);
        });
        if(any || !is_one_of(el->css().get_display(), display_table_row, display_table_row_group, display_table_header_group,
                             display_table_footer_group))
        {
            return;
        }
        for(const auto& child : el->children()) for_painted_renders(child.get(), func);
    }
} // namespace yurba::html

#endif
