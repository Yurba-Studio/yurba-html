#include "el_comment.h"

yurba::html::el_comment::el_comment(const std::shared_ptr<document>& doc) :
    element(doc)
{
}

bool yurba::html::el_comment::is_comment() const
{
    return true;
}

void yurba::html::el_comment::get_text(std::string& text) const
{
    text += m_text;
}

void yurba::html::el_comment::set_data(const char* data)
{
    if(data)
    {
        m_text += data;
    }
}
