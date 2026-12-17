#include "el_style.h"
#include "document.h"
#include "document_container.h"
#include "html.h"
#include <cstring>

yurba::html::el_style::el_style(const std::shared_ptr<document>& doc) :
    html_tag(doc)
{
}

void yurba::html::el_style::parse_attributes()
{
    // with scripts on, <noscript> sheets are ignored; template content is inert
    for(auto p = parent(); p; p = p->parent())
    {
        if(!strcmp(p->get_tagName(), "noscript") || !strcmp(p->get_tagName(), "template"))
        {
            return;
        }
    }

    std::string text;

    for(auto& el : m_children)
    {
        if(el->is_text()) el->get_text(text);
    }
    if(!get_document()->container()->allow_inline_style(get_attr("nonce"), text)) return;
    // XHTML-style <![CDATA[ ]]> markers survive the HTML parser
    {
        size_t start = text.find_first_not_of(" \t\r\n");
        size_t end   = text.find_last_not_of(" \t\r\n");
        if(start != std::string::npos && text.compare(start, 9, "<![CDATA[") == 0 && end >= start + 11 &&
           text.compare(end - 2, 3, "]]>") == 0)
        {
            text = text.substr(start + 9, end - 2 - (start + 9));
        }
    }
    int scope = tree_scope();
    if(m_sheet && scope == m_added_scope && text == m_added_text) return;
    auto doc = get_document();
    if(m_sheet) doc->remove_stylesheet(m_sheet);
    m_added_scope = scope;
    m_added_text  = text;
    m_sheet       = doc->new_sheet_id(shared_from_this());
    doc->add_stylesheet(text.c_str(), nullptr, get_attr("media"), scope, m_sheet);
}

void yurba::html::el_style::replace_rules(const std::string& text)
{
    if(!m_sheet) return;
    get_document()->replace_stylesheet(m_sheet, text.c_str(), nullptr, get_attr("media"), m_added_scope);
}

void yurba::html::el_style::sheet_removed()
{
    if(!m_sheet) return;
    get_document()->remove_stylesheet(m_sheet);
    m_sheet       = 0;
    m_added_scope = -1;
    m_added_text.clear();
}

bool yurba::html::el_style::appendChild(const element::ptr& el)
{
    return el && html_tag::appendChild(el);
}

void yurba::html::el_style::compute_styles(bool /* recursive */)
{
    css_w().set_display(display_none);
}

yurba::html::string_id yurba::html::el_style::tag() const
{
    return _style_;
}

const char* yurba::html::el_style::get_tagName() const
{
    return "style";
}
