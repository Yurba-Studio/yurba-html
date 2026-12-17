#include "el_cdata.h"

yurba::html::el_cdata::el_cdata(const std::shared_ptr<document>& doc) :
    element(doc)
{
}

void yurba::html::el_cdata::get_text(std::string& text) const
{
    text += m_text;
}

void yurba::html::el_cdata::set_data(const char* data)
{
    if(data)
    {
        m_text += data;
    }
}
