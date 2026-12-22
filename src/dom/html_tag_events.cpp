#include <algorithm>
#include <cstring>
#include <functional>

#include "html.h"
#include "document.h"
#include "document_container.h"
#include "el_control.h"
#include "html_tag.h"

namespace yurba::html
{
	bool html::html_tag::on_mouse_over()
	{
		bool ret = false;

		element::ptr el = shared_from_this();
		while(el)
		{
			if(el->set_pseudo_class(_hover_, true))
			{
				ret = true;
			}

			if(el->top_layer_box()) break;

			el = el->parent();
		}

		return ret;
	}

	bool html::html_tag::on_mouse_leave()
	{
		bool ret = false;

		element::ptr el = shared_from_this();
		while(el)
		{
			if(el->set_pseudo_class(_hover_, false))
			{
				ret = true;
			}

			if(el->set_pseudo_class(_active_, false))
			{
				ret = true;
			}

			el = el->parent();
		}

		return ret;
	}

	bool html::html_tag::on_lbutton_down()
	{
		bool ret = false;

		element::ptr el = shared_from_this();
		while(el)
		{
			if(el->set_pseudo_class(_active_, true))
			{
				ret = true;
			}

			el = el->parent();
		}

		return ret;
	}

	bool html::html_tag::on_lbutton_up(bool is_click)
	{
		bool ret = false;

		element::ptr el = shared_from_this();
		while(el)
		{
			if(el->set_pseudo_class(_active_, false))
			{
				ret = true;
			}

			el = el->parent();
		}

		if(is_click)
		{
			// the container returns true to cancel the default action
			get_document()->click_element(shared_from_this());
		}

		return ret;
	}

	static void click_button(html_tag& button, const document::ptr& doc)
	{
		if(button.get_attr("disabled") || !doc) return;

		std::string type = lowcase(button.get_attr("type", "submit"));

		// as el_control::form: the form attribute wins, an unknown id means no form
		element::ptr form;
		if(const char* id = button.get_attr("form"))
		{
			if(doc->root())
			{
				for(const auto& f : doc->root()->select_all("form"))
				{
					if(f->get_attr("id") && !strcmp(f->get_attr("id"), id))
					{
						form = f;
						break;
					}
				}
			}
		}
		else
		{
			for(auto el = button.parent(); el; el = el->parent())
			{
				if(el->tag() == _form_)
				{
					form = el;
					break;
				}
			}
		}

		if(type == "reset")
			doc->reset_form(form);
		else if(type != "button")
			doc->request_submit(form, button.shared_from_this());
	}

	// The labels passing a click to their controls. A control inside its label with no action of its own (<output>,
	// <progress>, <meter>) sends the click up to the label again.
	static thread_local std::vector<const html_tag*> t_clicked_labels;

	struct label_click_scope
	{
			explicit label_click_scope(const html_tag* label) { t_clicked_labels.push_back(label); }

			~label_click_scope() { t_clicked_labels.pop_back(); }
	};

	// false: no control to pass the click to
	static bool click_label(html_tag& label, const document::ptr& doc)
	{
		if(std::find(t_clicked_labels.begin(), t_clicked_labels.end(), &label) != t_clicked_labels.end()) return false;

		auto labelable = [](const element::ptr& el)
		{
			string_id tag = el->tag();
			if(tag == _input_) return !el->get_attr("type") || t_strcasecmp(el->get_attr("type"), "hidden") != 0;
			return tag == _select_ || tag == _textarea_ || tag == _button_ || tag == _meter_ || tag == _output_ || tag == _progress_;
		};

		element::ptr control;
		std::function<void(const element::ptr&, const char*)> find = [&](const element::ptr& el, const char* id)
		{
			if(control || el->is_text() || el->is_comment()) return;

			if(labelable(el) && (!id || (el->get_attr("id") && !strcmp(el->get_attr("id"), id))))
			{
				control = el;
				return;
			}

			for(const auto& child : el->children())
				find(child, id);
		};

		if(const char* for_id = label.get_attr("for"))
		{
			if(doc->root()) find(doc->root(), for_id);
		}
		else
		{
			for(const auto& child : label.children())
				find(child, nullptr);
		}

		if(control)
		{
			const label_click_scope scope(&label);

			if(auto ctl = dynamic_cast<el_control*>(control.get()))
			{
				if(ctl->focusable())
				{
					doc->set_focus(control, false);
					if(ctl->is_text_field())
					{
						ctl->set_selection(ctl->value().size(), ctl->value().size());
						return true;
					}
				}
			}

			doc->click_element(control);
			return true;
		}

		return false;
	}

	static bool click_summary(html_tag& summary, const document::ptr& doc)
	{
		element::ptr details = summary.parent();
		if(details && details->tag() == _details_)
		{
			element::ptr first;
			for(const auto& child : details->children())
			{
				if(child->tag() == _summary_)
				{
					first = child;
					break;
				}
			}

			if(first.get() == &summary)
			{
				if(details->get_attr("open"))
				{
					details->remove_attr("open");
				}
				else
				{
					details->set_attr("open", "");
				}

				doc->attribute_changed(details, "open", "", "");

				if(doc->container()) doc->container()->on_control_event(details, "toggle");
				return true;
			}
		}

		return false;
	}

	void html::html_tag::on_click()
	{
		auto doc = get_document();

		if(m_tag == _button_)
		{
			click_button(*this, doc);
			return;
		}

		if(m_tag == _label_ && doc && click_label(*this, doc)) return;
		if(m_tag == _summary_ && doc && click_summary(*this, doc)) return;

		if(!is_root())
		{
			element::ptr el_parent = parent();
			if(el_parent)
			{
				el_parent->on_click();
			}
		}
	}

	bool html::html_tag::set_pseudo_class(string_id cls, bool add)
	{
		bool ret = false;

		if(add)
		{
			if(!std::ranges::contains(m_pseudo_classes, cls))
			{
				m_pseudo_classes.push_back(cls);
				ret = true;
			}
		}
		else
		{
			auto pi = std::find(m_pseudo_classes.begin(), m_pseudo_classes.end(), cls);
			if(pi != m_pseudo_classes.end())
			{
				m_pseudo_classes.erase(pi);
				ret = true;
			}
		}

		if(ret)
		{
			if(auto doc = get_document()) doc->note_state(shared_from_this(), cls, !add);
		}

		return ret;
	}

	bool html::html_tag::set_class(const char* pclass, bool add)
	{
		string_vector classes;
		bool changed = false;

		split_string(pclass, classes, " ");

		// the classes as written (the attribute), not m_classes: quirks mode lowers those
		string_vector written;
		if(const char* cur = get_attr("class")) split_string(cur, written, whitespace);

		if(add)
		{
			for(auto& _class : classes)
			{
				if(!std::ranges::contains(written, _class))
				{
					written.push_back(std::move(_class));
					changed = true;
				}
			}
		}
		else
		{
			for(const auto& _class : classes)
			{
				auto end = std::remove(written.begin(), written.end(), _class);

				if(end != written.end())
				{
					written.erase(end, written.end());
					changed = true;
				}
			}
		}

		if(changed)
		{
			std::string class_string;
			join_string(class_string, written, " ");
			set_attr("class", class_string.c_str());

			return true;
		}

		return false;
	}
} // namespace yurba::html
