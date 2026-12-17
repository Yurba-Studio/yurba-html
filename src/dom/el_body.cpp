#include "el_body.h"
#include "document.h"

yurba::html::el_body::el_body(const std::shared_ptr<yurba::html::document>& doc) :
    yurba::html::html_tag(doc)
{
}

bool yurba::html::el_body::is_body() const
{
    return true;
}
