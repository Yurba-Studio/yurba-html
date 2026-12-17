#include "el_break.h"

yurba::html::el_break::el_break(const std::shared_ptr<yurba::html::document>& doc) :
    html_tag(doc)
{
}

bool yurba::html::el_break::is_break() const
{
    return true;
}
