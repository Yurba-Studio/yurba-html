#include "el_base.h"
#include "document.h"
#include "document_container.h"

yurba::html::el_base::el_base(const std::shared_ptr<document>& doc) :
    html_tag(doc)
{
    if(doc) doc->add_base_element(this);
}

yurba::html::el_base::~el_base()
{
    if(auto doc = get_document()) doc->remove_base_element(this);
}

void yurba::html::el_base::parse_attributes()
{
    get_document()->container()->set_base_url(get_attr("href"));
}
