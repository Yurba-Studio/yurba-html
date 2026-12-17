#include "el_script.h"
#include "document.h"

yurba::html::el_script::el_script(const std::shared_ptr<document>& doc) :
    html_tag(doc)
{
}

void yurba::html::el_script::parse_attributes()
{
    // scripts run after the document is parsed
}

bool yurba::html::el_script::appendChild(const element::ptr& el)
{
    m_line = -1;
    return html_tag::appendChild(el);
}

bool yurba::html::el_script::insertBefore(const element::ptr& el, const element::ptr& before)
{
    m_line = -1;
    return html_tag::insertBefore(el, before);
}

std::string yurba::html::el_script::text() const
{
    std::string out;
    for(const auto& c : m_children)
    {
        if(c->is_text()) c->get_text(out);
    }
    return out;
}

yurba::html::string_id yurba::html::el_script::tag() const
{
    return _script_;
}

const char* yurba::html::el_script::get_tagName() const
{
    return "script";
}
