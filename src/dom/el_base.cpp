#include "el_base.h"
#include "document.h"
#include "document_container.h"
#include <functional>

yurba::html::el_base::el_base(const std::shared_ptr<document>& doc) : html_tag(doc)
{
	if(doc) doc->add_base_element(this);
}

yurba::html::el_base::~el_base()
{
	if(auto doc = get_document()) doc->remove_base_element(this);
}

void yurba::html::el_base::parse_attributes()
{
	const char* href = get_attr("href");
	if(!href && !m_had_href) return;

	const bool lost = !href;
	m_had_href = !lost;

	element::ptr top = shared_from_this();
	while(auto p = top->parent())
		top = p;

	auto doc = get_document();
	if(doc->root() && top != doc->root()) return;

	// only the first one with an href counts
	std::function<const element*(const element::ptr&)> find = [&](const element::ptr& el) -> const element*
	{
		if(el->tag() == _base_ && el->get_attr("href")) return el.get();

		for(const auto& child : el->children())
		{
			if(const element* found = find(child)) return found;
		}

		return nullptr;
	};

	const element* first = find(top);
	if(lost || first == this) doc->container()->set_base_url(first ? first->get_attr("href") : nullptr);
}
