#include "el_anchor.h"
#include "document.h"
#include "document_container.h"

yurba::html::el_anchor::el_anchor(const std::shared_ptr<yurba::html::document>& doc) :
    html_tag(doc)
{
}

void yurba::html::el_anchor::on_click()
{
    const char* href = link_href();

    if(href)
    {
        get_document()->container()->on_anchor_click(href, shared_from_this());
    }
}

void yurba::html::el_anchor::apply_stylesheet(const yurba::html::css& stylesheet)
{
    if(link_href())
    {
        m_pseudo_classes.push_back(_link_);
    }
    html_tag::apply_stylesheet(stylesheet);
}
