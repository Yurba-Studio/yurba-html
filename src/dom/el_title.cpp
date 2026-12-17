#include "el_title.h"
#include "document.h"
#include "document_container.h"

yurba::html::el_title::el_title(const std::shared_ptr<document>& doc) :
    html_tag(doc)
{
}

void yurba::html::el_title::parse_attributes()
{
    // an <svg>'s <title> is a tooltip, not the document title
    for(auto p = parent(); p; p = p->parent())
    {
        if(p->tag() == _svg_) return;
    }
    std::string text;
    get_text(text);
    get_document()->container()->set_caption(text.c_str());
}
