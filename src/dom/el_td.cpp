#include "el_td.h"
#include "document.h"

namespace yurba::html
{

    el_td::el_td(const std::shared_ptr<document>& doc) :
        html_tag(doc)
    {
    }

    void el_td::parse_attributes()
    {
        const char* str = get_attr("width");
        if(str)
        {
            map_to_dimension_property_ignoring_zero(_width_, str);
        }

        str = get_attr("height");
        if(str)
        {
            map_to_dimension_property_ignoring_zero(_height_, str);
        }

        str = get_attr("background");
        if(str)
        {
            std::string url  = "url('";
            url             += str;
            url             += "')";
            m_style.add_property(_background_image_, url);
        }

        str = get_attr("bgcolor");
        if(str)
        {
            m_style.add_property(_background_color_, str, "", false, get_document()->container());
        }

        str = get_attr("align");
        if(str)
        {
            m_style.add_property(_text_align_, legacy_align(str));
        }

        str = get_attr("valign");
        if(str)
        {
            m_style.add_property(_vertical_align_, str);
        }

        // the table's cellpadding overrides the master style's 1px
        for(auto p = parent(); p; p = p->parent())
        {
            if(p->tag() != _table_) continue;
            const char* pad = p->get_attr("cellpadding");
            if(pad)
            {
                char* end   = nullptr;
                long  value = strtol(pad, &end, 10);
                if(end != pad && value >= 0)
                {
                    std::string px = std::to_string(value) + "px";
                    m_style.add_property(_padding_top_, px);
                    m_style.add_property(_padding_right_, px);
                    m_style.add_property(_padding_bottom_, px);
                    m_style.add_property(_padding_left_, px);
                }
            }
            break;
        }

        html_tag::parse_attributes();
    }

} // namespace yurba::html
