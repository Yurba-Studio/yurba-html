#include "iterators.h"
#include "render_item.h"

yurba::html::elements_iterator::elements_iterator(bool return_parents, iterator_selector* go_inside,
                                               iterator_selector* select) :
    m_go_inside(go_inside),
    m_select(select),
    m_return_parent(return_parents)
{
}

bool yurba::html::elements_iterator::go_inside(const std::shared_ptr<render_item>& el)
{
    return m_go_inside && m_go_inside->select(el);
}

void yurba::html::elements_iterator::process(
    const std::shared_ptr<render_item>&                                           container,
    const std::function<void(std::shared_ptr<render_item>&, iterator_item_type)>& func)
{
    for(auto& el : container->children())
    {
        if(go_inside(el))
        {
            if(m_return_parent)
            {
                func(el, iterator_item_type_start_parent);
            }
            process(el, func);
            if(m_return_parent)
            {
                func(el, iterator_item_type_end_parent);
            }
        } else
        {
            if(!m_select || m_select->select(el))
            {
                func(el, iterator_item_type_child);
            }
        }
    }
}

bool yurba::html::go_inside_inline::select(const std::shared_ptr<render_item>& el)
{
    const auto& css = el->src_el()->css();
    return css.get_display() == display_inline && css.get_float() == float_none;
}

bool yurba::html::inline_selector::select(const std::shared_ptr<render_item>& el)
{
    const auto&   css     = el->src_el()->css();
    style_display display = css.get_display();
    return display == display_inline_text || display == display_inline_table || display == display_inline_block ||
           display == display_inline_flex || display == display_inline_grid || css.get_float() != float_none;
}

bool yurba::html::go_inside_table::select(const std::shared_ptr<render_item>& el)
{
    style_display display = el->src_el()->css().get_display();
    return display == display_table_row_group || display == display_table_header_group ||
           display == display_table_footer_group;
}

bool yurba::html::table_rows_selector::select(const std::shared_ptr<render_item>& el)
{
    return el->src_el()->css().get_display() == display_table_row;
}

bool yurba::html::table_cells_selector::select(const std::shared_ptr<render_item>& el)
{
    return el->src_el()->css().get_display() == display_table_cell;
}
