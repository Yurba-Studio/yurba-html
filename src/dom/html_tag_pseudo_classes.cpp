#include <functional>

#include "html.h"
#include "document.h"
#include "el_control.h"
#include "el_text.h"
#include "element_animations.h"
#include "html_tag.h"
#include "render_item.h"
#include "internal.h"
#include "html_tag_internal.h"

namespace yurba::html
{
	static thread_local const element* t_query_scope = nullptr;

	query_scope::query_scope(const element* el) : m_saved(t_query_scope)
	{
		t_query_scope = el;
	}

	query_scope::~query_scope()
	{
		t_query_scope = m_saved;
	}

	namespace
	{
		enum class dir_state
		{
			none,
			ltr,
			rtl,
			automatic,
		};

		dir_state dir_attr(const element& el)
		{
			const char* dir = el.get_attr("dir");
			if(!dir) return dir_state::none;

			const std::string value = lowcase(std::string(dir));
			return value == "auto"  ? dir_state::automatic
			       : value == "rtl" ? dir_state::rtl
			       : value == "ltr" ? dir_state::ltr
			                        : dir_state::none;
		}

		dir_state dir_of(const element& el)
		{
			const dir_state dir = dir_attr(el);
			if(dir != dir_state::none) return dir;
			if(el.tag() == _bdi_) return dir_state::automatic;

			const char* type = el.tag() == _input_ ? el.get_attr("type") : nullptr;
			return type && lowcase(std::string(type)) == "tel" ? dir_state::ltr : dir_state::none;
		}

		text_direction direction_inside(const element& el)
		{
			for(const auto& child : el.children())
			{
				if(child->is_comment()) continue;

				text_direction found = text_direction::none;
				if(child->is_text())
				{
					if(const auto* text = dynamic_cast<const el_text*>(child.get())) found = direction_of(text->text());
				}
				else if(!is_one_of(child->tag(), _bdi_, _script_, _style_, _textarea_, _input_, __tag_before_, __tag_after_) &&
				        dir_attr(*child) == dir_state::none)
				{
					found = direction_inside(*child);
				}

				if(found != text_direction::none) return found;
			}

			return text_direction::none;
		}
	} // namespace

	bool html_tag::has_auto_dir() const
	{
		return dir_of(*this) == dir_state::automatic;
	}

	bool html_tag::auto_dir_is_rtl() const
	{
		if(const auto* field = dynamic_cast<const el_control*>(this); field && is_one_of(tag(), _input_, _textarea_))
		{
			return !field->is_checkable() && direction_of(field->value()) == text_direction::rtl;
		}

		return direction_inside(*this) == text_direction::rtl;
	}

	static bool dir_is_rtl(const element* of)
	{
		for(const element* el = of; el; el = el->parent_ptr())
		{
			const dir_state dir = dir_of(*el);
			if(dir == dir_state::none) continue;
			if(dir != dir_state::automatic) return dir == dir_state::rtl;

			const html_tag* tag = el->as_html_tag();
			if(!tag) return false;

			const bool rtl = tag->auto_dir_is_rtl();
			if(auto doc = el->get_document()) doc->note_auto_dir(*tag, rtl);
			return rtl;
		}

		return false;
	}

	// :first-child, :nth-of-type() and the others that look at the element's place among its siblings
	bool html_tag::select_sibling_position(const css_attribute_selector& sel, const element::ptr& el_parent)
	{
		switch(sel.name)
		{
		case _only_child_:
			mark_structure(el_parent, sf_children_adjacent | sf_children_last);
			if(!el_parent || !el_parent->is_only_child(shared_from_this(), false))
			{
				return false;
			}
			break;

		case _only_of_type_:
			mark_structure(el_parent, sf_children_forward | sf_children_backward);
			if(!el_parent || !el_parent->is_only_child(shared_from_this(), true))
			{
				return false;
			}
			break;

		case _first_child_:
			mark_structure(el_parent, sf_children_adjacent);
			if(!el_parent || !el_parent->is_nth_child(shared_from_this(), 0, 1, false))
			{
				return false;
			}
			break;

		case _first_of_type_:
			mark_structure(el_parent, sf_children_forward);
			if(!el_parent || !el_parent->is_nth_child(shared_from_this(), 0, 1, true))
			{
				return false;
			}
			break;

		case _last_child_:
			mark_structure(el_parent, sf_children_last);
			if(!el_parent || !el_parent->is_nth_last_child(shared_from_this(), 0, 1, false))
			{
				return false;
			}
			break;

		case _last_of_type_:
			mark_structure(el_parent, sf_children_backward);
			if(!el_parent || !el_parent->is_nth_last_child(shared_from_this(), 0, 1, true))
			{
				return false;
			}
			break;

		case _nth_child_:
		case _nth_of_type_:
		case _nth_last_child_:
		case _nth_last_of_type_:
		{
			mark_structure(el_parent, sel.name == _nth_child_ || sel.name == _nth_of_type_ ? sf_children_forward : sf_children_backward);

			if(!el_parent)
			{
				return false;
			}

			int num = sel.a();
			int off = sel.b();
			if(!num && !off)
			{
				return false;
			}

			switch(sel.name)
			{
			case _nth_child_:
				if(!el_parent->is_nth_child(shared_from_this(), num, off, false, sel.selector_list()))
				{
					return false;
				}
				break;

			case _nth_of_type_:
				if(!el_parent->is_nth_child(shared_from_this(), num, off, true))
				{
					return false;
				}
				break;

			case _nth_last_child_:
				if(!el_parent->is_nth_last_child(shared_from_this(), num, off, false, sel.selector_list()))
				{
					return false;
				}
				break;

			case _nth_last_of_type_:
				if(!el_parent->is_nth_last_child(shared_from_this(), num, off, true))
				{
					return false;
				}
				break;

			default:
				break;
			}
		}
		break;

		default:
			break;
		}

		return true;
	}

	int html_tag::select_pseudoclass(const css_attribute_selector& sel)
	{
		element::ptr el_parent = parent();

		switch(sel.name)
		{
		case _scope_:
			if(t_query_scope) return t_query_scope == this ? select_match : select_no_match;
			[[fallthrough]];
		case _root_:
		{
			// fallback for scripts running before the document is finalized
			if(_root_ in m_pseudo_classes) return select_match;

			auto doc = get_document();
			return doc && doc->root().get() == this ? select_match : select_no_match;
		}

		case _host_:
		case _host_context_:
		{
			if(t_rule_scope < 0 || m_shadow_scope == 0 || m_shadow_scope != t_rule_scope) return select_no_match;
			if(sel.selector_list().empty()) return select_match;

			rule_scope_guard unscoped(-1);
			if(sel.name == _host_) return select(*sel.selector_list()[0], true) != select_no_match ? select_match : select_no_match;

			for(element::ptr el = shared_from_this(); el; el = el->parent())
			{
				if(el->select(*sel.selector_list()[0], true) != select_no_match) return select_match;
			}

			return select_no_match;
		}

		case _only_child_:
		case _only_of_type_:
		case _first_child_:
		case _first_of_type_:
		case _last_child_:
		case _last_of_type_:
		case _nth_child_:
		case _nth_of_type_:
		case _nth_last_child_:
		case _nth_last_of_type_:
			if(!select_sibling_position(sel, el_parent)) return select_no_match;
			break;

		case _dir_:
			if(sel.value() != (dir_is_rtl(this) ? "rtl" : "ltr")) return select_no_match;
			break;

		case _is_:
		case _where_:
			if(!select(sel.selector_list(), true))
			{
				return select_no_match;
			}
			break;

		case _not_:
			if(select(sel.selector_list(), true))
			{
				return select_no_match;
			}
			break;

		case _lang_:
		{
			const char* lang = nullptr;
			for(const element* el = this; el && !lang; el = el->parent().get())
			{
				lang = el->get_attr("xml:lang");
				if(!lang) lang = el->get_attr("lang");
			}

			if(lang ? !lang_matches(lang, sel.value()) : !get_document()->match_lang(sel.value()))
			{
				return select_no_match;
			}
		}
		break;

		case _has_:
		{
			mark_structure(shared_from_this(), !t_left_level     ? sf_has_self
			                                   : t_sibling_level ? sf_has_subtree | sf_has_following
			                                                     : sf_has_subtree);

			for(const auto& s : sel.selector_list())
			{
				const css_combinator leading = s->chain().leftmost().combinator();
				if(leading == combinator_adjacent_sibling || leading == combinator_general_sibling)
				{
					mark_structure(el_parent, sf_children_has_sibling);
				}
			}
		}
			{
				bool found = match_has(sel.selector_list());
				record_has(&sel.selector_list(), found);
				if(!found) return select_no_match;
			}
			break;

		default:
			if(sel.name == _empty_) mark_structure(shared_from_this(), sf_empty);

			if(int state = select_state_pseudoclass(sel.name); state >= 0)
			{
				if(!state)
				{
					return select_no_match;
				}
			}
			else if(!(sel.name in m_pseudo_classes))
			{
				return select_no_match;
			}
			break;
		}

		return select_match;
	}

	bool html_tag::control_disabled() const
	{
		if(get_attr("disabled")) return true;

		// these are disabled with their <select>
		if(m_tag == _optgroup_ || m_tag == _option_)
		{
			for(const element* el = parent_ptr(); el; el = el->parent_ptr())
			{
				if(m_tag == _option_ && el->tag() == _optgroup_ && el->get_attr("disabled")) return true;
				if(el->tag() == _select_) return el->as_html_tag()->control_disabled();
			}

			return false;
		}

		const element* from = this;
		for(auto el = parent(); el; from = el.get(), el = el->parent())
		{
			if(el->tag() != _fieldset_ || !el->get_attr("disabled")) continue;

			const element* legend = nullptr;
			for(const auto& child : el->children())
			{
				if(child->tag() == _legend_)
				{
					legend = child.get();
					break;
				}
			}

			if(from != legend) return true;
		}

		return false;
	}

	// -1 if the pseudo-class depends on more than the element and its attributes
	int html_tag::select_state_pseudoclass(string_id name) const
	{
		auto has_attr = [this](const char* attr)
		{
			return get_attr(attr) != nullptr;
		};

		bool is_input = m_tag == _input_;
		bool is_button = m_tag == _button_;
		bool is_form_control = is_input || is_button || m_tag == _select_ || m_tag == _textarea_ || m_tag == _option_ ||
		                       m_tag == _optgroup_ || m_tag == _fieldset_;

		std::string type = is_input && get_attr("type") ? lowcase(get_attr("type")) : std::string();
		bool is_checkable = is_input && (type == "checkbox" || type == "radio");
		bool is_text_field =
			m_tag == _textarea_ || (is_input && !is_checkable && type != "button" && type != "submit" && type != "reset" &&
		                            type != "image" && type != "hidden" && type != "file" && type != "range" && type != "color");

		auto disabled = [&]() -> bool
		{
			return control_disabled();
		};

		switch(name)
		{
		case _link_:
		case _any_link_:
			return (m_tag == _a_ || m_tag == _area_) && has_attr("href") ? 1 : 0;
		case _checked_:
			return (is_checkable || m_tag == _option_) && checked() ? 1 : 0;
		case _indeterminate_:
			// a checkbox gets the state from the script
			return (m_tag == _progress_ && !has_attr("value")) || (is_checkable && has_pseudo_class(_indeterminate_)) ? 1 : 0;
		case _default_:
			return (is_checkable && has_attr("checked")) || (m_tag == _option_ && has_attr("selected")) ||
			               (type == "submit" || (is_button && (!get_attr("type") || lowcase(get_attr("type")) == "submit")))
			           ? 1
			           : 0;
		case _disabled_:
			return is_form_control && disabled() ? 1 : 0;
		case _enabled_:
			return is_form_control && !disabled() ? 1 : 0;
		case _required_:
			return (is_input || m_tag == _select_ || m_tag == _textarea_) && has_attr("required") ? 1 : 0;
		case _optional_:
			return (is_input || m_tag == _select_ || m_tag == _textarea_) && !has_attr("required") ? 1 : 0;
		case _read_write_:
			return is_text_field && !has_attr("readonly") && !disabled() ? 1 : 0;
		case _read_only_:
			return is_text_field && !has_attr("readonly") && !disabled() ? 0 : 1;
		case _placeholder_shown_:
		{
			if(!is_text_field || !has_attr("placeholder")) return 0;
			if(auto ctl = dynamic_cast<const el_control*>(this)) return ctl->value().empty() ? 1 : 0;

			const char* value = get_attr("value");
			return !value || !*value ? 1 : 0;
		}
		case _valid_:
		case _invalid_:
		{
			int state = validity();
			return state >= 0 && (state == 1) == (name == _invalid_) ? 1 : 0;
		}
		case _user_valid_:
		case _user_invalid_:
		{
			auto ctl = dynamic_cast<const el_control*>(this);
			if(!ctl || !ctl->user_changed()) return 0;

			int state = validity();
			return state >= 0 && (state == 1) == (name == _user_invalid_) ? 1 : 0;
		}
		case _in_range_:
		case _out_of_range_:
		{
			int range = -1;
			if(validity(&range) < 0 || range < 0) return 0;

			return (range == 1) == (name == _in_range_) ? 1 : 0;
		}
		case _defined_:
			return !_s(m_tag).contains('-') || (_defined_ in m_pseudo_classes) ? 1 : 0;
		case _empty_:
			for(const auto& child : m_children)
			{
				// any text, even whitespace, makes it non-empty
				if(!child->is_text()) return 0;

				std::string text;
				child->get_text(text);
				if(!text.empty()) return 0;
			}

			return 1;
		default:
			return -1;
		}
	}

	// longer relative chains only check the subtree and can give false positives
	void html_tag::record_has(const css_selector::vector* list, bool result)
	{
		for(auto& r : rare_w().m_has_results)
		{
			if(r.list != list) continue;

			if(r.result != result) rare_w().m_has_changed = true;
			r.result = result;

			// a freed list's address reused by another list
			if(r.keep != *list) r.keep = *list;
			return;
		}

		rare_w().m_has_results.push_back({list, *list, result});
	}

	bool html_tag::has_results_changed()
	{
		if(rare().m_has_changed || rare().m_has_results.empty())
		{
			if(m_rare_part) m_rare_part->m_has_changed = false;
			return true;
		}

		bool changed = false;
		for(auto& r : rare_w().m_has_results)
		{
			bool now = match_has(r.keep);
			if(now != r.result) changed = true;
			r.result = now;
		}

		return changed;
	}

	bool html_tag::match_has(const css_selector::vector& selector_list)
	{
		std::function<bool(const element::ptr&, const css_selector&)> match_subtree = [&](const element::ptr& el,
		                                                                                  const css_selector& sel) -> bool
		{
			for(const auto& child : el->children())
			{
				if(child->is_text() || child->is_comment()) continue;
				if(child->select(sel, true)) return true;
				if(match_subtree(child, sel)) return true;
			}

			return false;
		};

		for(const auto& sel : selector_list)
		{
			const css_combinator leading = sel->chain().leftmost().combinator();
			bool compound = !sel->has_left();

			switch(leading)
			{
			case combinator_child:
				for(const auto& child : m_children)
				{
					if(child->is_text() || child->is_comment()) continue;
					if(child->select(*sel, true)) return true;
					if(!compound && match_subtree(child, *sel)) return true;
				}
				break;

			case combinator_adjacent_sibling:
			case combinator_general_sibling:
			{
				auto par = parent();
				if(!par) break;

				bool found_self = false;
				for(const auto& sibling : par->children())
				{
					if(!found_self)
					{
						found_self = sibling.get() == this;
						continue;
					}

					if(sibling->is_text() || sibling->is_comment()) continue;
					if(sibling->select(*sel, true)) return true;
					if(!compound && match_subtree(sibling, *sel)) return true;
					if(leading == combinator_adjacent_sibling) break;
				}
			}
			break;

			default:
				if(match_subtree(shared_from_this(), *sel)) return true;
				break;
			}
		}

		return false;
	}

	namespace
	{
		// what the sibling selectors (:nth-child, :first-child, +, ~ ...) count: elements, not text, comments or pseudo-elements
		// (www.daum.net: a comment Svelte leaves before the first column made it not :first-child, the columns swapped)
		bool sibling_node(const element::ptr& e)
		{
			return e->css().get_display() != display_inline_text && !e->is_comment() && e->tag() != __tag_before_ &&
			       e->tag() != __tag_after_;
		}
	} // namespace

	bool html_tag::is_nth_child(const element::ptr& el, int num, int off, bool of_type, const css_selector::vector& selector_list) const
	{
		int idx = 1;
		for(const auto& child : m_children)
		{
			if(sibling_node(child))
			{
				if((!of_type && selector_list.empty()) || (of_type && child->tag() == el->tag()) || child->select(selector_list))
				{
					if(el == child)
					{
						if(num != 0)
						{
							// An+B can be near int's limits
							long long d = static_cast<long long>(idx) - off;
							if(d * num >= 0 && d % num == 0)
							{
								return true;
							}
						}
						else if(idx == off)
						{
							return true;
						}

						return false;
					}

					idx++;
				}

				if(el == child)
				{
					break;
				}
			}
		}

		return false;
	}

	bool html_tag::is_nth_last_child(const element::ptr& el, int num, int off, bool of_type,
	                                 const css_selector::vector& selector_list) const
	{
		int idx = 1;
		for(auto child = m_children.rbegin(); child != m_children.rend(); child++)
		{
			if(sibling_node(*child))
			{
				if((!of_type && selector_list.empty()) || (of_type && (*child)->tag() == el->tag()) || (*child)->select(selector_list))
				{
					if(el == (*child))
					{
						if(num != 0)
						{
							// An+B can be near int's limits
							long long d = static_cast<long long>(idx) - off;
							if(d * num >= 0 && d % num == 0)
							{
								return true;
							}
						}
						else if(idx == off)
						{
							return true;
						}

						return false;
					}

					idx++;
				}

				if(el == (*child))
				{
					break;
				}
			}
		}

		return false;
	}

	html::element::ptr html::html_tag::find_adjacent_sibling(const element::ptr& el, css_compound_ref selector,
	                                                         bool apply_pseudo /*= true*/, bool* is_pseudo /*= 0*/)
	{
		element::ptr ret;
		for(auto& e : m_children)
		{
			if(sibling_node(e))
			{
				// for a scoped rule, nodes in another scope aren't siblings
				if(t_rule_scope >= 0 && e != el && e->tree_scope() != el->tree_scope()) continue;

				if(e == el)
				{
					if(ret)
					{
						int res = ret->select_chain(selector, apply_pseudo);
						if(res != select_no_match)
						{
							if(is_pseudo) *is_pseudo = (res & select_match_pseudo_class) != 0;
							return ret;
						}
					}

					return nullptr;
				}

				ret = e;
			}
		}

		return nullptr;
	}

	html::element::ptr html::html_tag::find_sibling(const element::ptr& el, css_compound_ref selector, bool apply_pseudo /*= true*/,
	                                                bool* is_pseudo /*= 0*/)
	{
		element::ptr ret = nullptr;
		for(auto& e : m_children)
		{
			if(sibling_node(e))
			{
				if(t_rule_scope >= 0 && e != el && e->tree_scope() != el->tree_scope()) continue;

				if(e == el)
				{
					return ret;
				}

				if(!ret)
				{
					int res = e->select_chain(selector, apply_pseudo);
					if(res != select_no_match)
					{
						if(is_pseudo) *is_pseudo = (res & select_match_pseudo_class) != 0;
						ret = e;
					}
				}
			}
		}

		return nullptr;
	}

	bool html::html_tag::is_only_child(const element::ptr& el, bool of_type) const
	{
		int child_count = 0;
		for(const auto& child : m_children)
		{
			if(sibling_node(child))
			{
				if(!of_type || el->tag() == child->tag())
				{
					child_count++;
				}

				if(child_count > 1)
				{
					break;
				}
			}
		}

		return child_count <= 1;
	}
} // namespace yurba::html
