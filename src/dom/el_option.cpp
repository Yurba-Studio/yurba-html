#include "html.h"
#include "el_option.h"
#include "el_control.h"
#include "document.h"

namespace yurba::html
{
	el_option::el_option(const std::shared_ptr<document>& doc) : html_tag(doc)
	{
	}

	bool el_option::disabled() const
	{
		if(get_attr("disabled")) return true;

		const element* group = parent_ptr();
		return group && group->tag() == _optgroup_ && group->get_attr("disabled");
	}

	el_control* el_option::select() const
	{
		for(element* el = parent_ptr(); el; el = el->parent_ptr())
		{
			if(el->tag() == _select_) return dynamic_cast<el_control*>(el);
		}

		return nullptr;
	}

	void el_option::set_state(bool on)
	{
		if(m_selected == on) return;

		m_selected = on;
		if(auto doc = get_document()) doc->add_changed_option(shared_from_this());
	}

	void el_option::change(bool on)
	{
		if(m_selected == on) return;

		el_control* owner = select();
		if(owner) owner->scroll_later(this);

		if(owner && on)
		{
			owner->choose(this, false);
			return;
		}

		set_state(on);
		if(owner) owner->option_off();
	}

	void el_option::change_selected(bool on)
	{
		const bool was = m_selected;
		change(on);

		// in a <select> a write that changes nothing leaves the attribute its say
		if(was != m_selected || !select()) m_dirty = true;
	}

	bool el_option::shows_label() const
	{
		const char* label = get_attr("label");
		if(!label || !*label) return false;

		const el_control* owner = select();
		return owner && owner->is_list_box();
	}

	void el_option::label_changed(const char* name)
	{
		if(!name || t_strcasecmp(name, "label") != 0 || !initialized()) return;
		if(auto doc = get_document()) doc->children_changed(shared_from_this());
	}

	void el_option::set_attr(const char* name, const char* val)
	{
		const bool sets = val && name && !m_dirty && t_strcasecmp(name, "selected") == 0 && !get_attr("selected");
		html_tag::set_attr(name, val);
		label_changed(name);

		if(sets) change(true);
	}

	void el_option::remove_attr(const char* name)
	{
		const bool clears = name && !m_dirty && t_strcasecmp(name, "selected") == 0 && get_attr("selected");
		html_tag::remove_attr(name);
		label_changed(name);

		if(clears) change(false);
	}

	void el_option::copy_attributes(const html_tag& from)
	{
		html_tag::copy_attributes(from);
		m_selected = get_attr("selected") != nullptr;
	}
} // namespace yurba::html
