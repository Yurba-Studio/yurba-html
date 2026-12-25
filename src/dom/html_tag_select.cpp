#include <cstdlib>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <unordered_map>

#include "html.h"
#include "attr_key.h"
#include "document.h"
#include "el_meter.h"
#include "el_control.h"
#include "element_animations.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "internal.h"
#include "html_tag_internal.h"

namespace yurba::html
{
	// nullptr past the scope's host
	static element::ptr scoped_parent(const element* el)
	{
		if(t_rule_scope < 0) return el->parent();

		if(el->shadow_scope() != 0 && el->shadow_scope() == t_rule_scope && el->tree_scope() != t_rule_scope)
		{
			return nullptr;
		}

		for(auto p = el->parent(); p; p = p->parent())
		{
			if(p->tree_scope() == t_rule_scope || (p->shadow_scope() != 0 && p->shadow_scope() == t_rule_scope))
			{
				return p;
			}
		}

		return nullptr;
	}

	static bool has_host_pseudo(const css_element_selector& sel)
	{
		for(const auto& attr : sel.m_attrs)
		{
			if(attr.type == select_pseudo_class && (attr.name == _host_ || attr.name == _host_context_)) return true;
		}

		return false;
	}

	// The tree a scoped rule matches this element for: the rule's scope, or for a scope group rule the tree it
	// serves here (own tree, shadow tree for :host, slot's for ::slotted(), host's for ::part()). -1 if none.
	int html_tag::rule_tree(const css_selector& selector) const
	{
		const int rule = selector.m_scope;
		if(rule < document::scope_group_base) return rule;

		for(const auto& attr : selector.right().m_attrs)
		{
			if(attr.type != select_pseudo_element) continue;

			if(attr.name == _slotted_)
			{
				auto slot = parent();
				return slot && uses_rule_scope(this, scope_class_of(this, slot->tree_scope()), rule) ? slot->tree_scope() : -1;
			}

			if(attr.name == _part_)
			{
				const int own = tree_scope();
				element::ptr host = parent();
				while(host && host->shadow_scope() != own)
					host = host->parent();

				return own != 0 && host && uses_rule_scope(this, scope_class_of(this, host->tree_scope()), rule) ? host->tree_scope() : -1;
			}
		}

		const bool in_own = uses_rule_scope(this, scope_class_of(this, tree_scope()), rule);
		const bool in_shadow = m_shadow_scope != 0 && uses_rule_scope(this, scope_class_of(this, m_shadow_scope), rule);

		// both when a component contains one of its own kind: a :host compound belongs to the shadow tree
		if(in_shadow && (!in_own || has_host_pseudo(selector.right()))) return m_shadow_scope;

		return in_own ? tree_scope() : -1;
	}

	// a scoped rule matches in its scope, plus the host via :host, ::slotted() and ::part()
	int html_tag::select_scoped(const css_selector& selector, bool apply_pseudo)
	{
		const bool grouped = selector.m_scope >= document::scope_group_base;
		const int rule = grouped ? rule_tree(selector) : selector.m_scope;
		if(rule < 0) return select_no_match;

		const int own = tree_scope();
		const css_attr_span attrs = selector.right().m_attrs;

		for(size_t i = 0; i < attrs.size(); i++)
		{
			const auto& attr = attrs[i];
			if(attr.type != select_pseudo_element) continue;

			if(attr.name == _slotted_)
			{
				auto slot = parent();
				if(!m_slotted || !slot || slot->tag() != _slot_ || slot->tree_scope() != rule) return select_no_match;

				if(attr.selector_list().empty()) return select_no_match;

				int res;
				{
					rule_scope_guard unscoped(-1);
					res = select(*attr.selector_list()[0], apply_pseudo);
				}

				if(res == select_no_match) return select_no_match;

				css_selector rest = selector;
				rest.m_body = selector.chain().body()->without_rightmost_attr(i);

				rule_scope_guard scoped(rule);
				int slot_res = slot->select(rest, apply_pseudo);
				if(slot_res == select_no_match) return select_no_match;

				return slot_res | (res & select_match_pseudo_class);
			}

			if(attr.name == _part_)
			{
				if(own == 0 || own == rule) return select_no_match;

				element::ptr host = parent();
				while(host && host->shadow_scope() != own)
					host = host->parent();

				if(!host || host->tree_scope() != rule) return select_no_match;

				const char* parts = get_attr("part");
				if(!parts) return select_no_match;

				string_vector own_parts;
				string_vector names;
				split_string(parts, own_parts, " \t\n\r\f");
				split_string(attr.value(), names, " ");

				for(const auto& name : names)
				{
					if(!std::ranges::contains(own_parts, name)) return select_no_match;
				}

				css_selector rest = selector;
				rest.m_body = selector.chain().body()->without_rightmost_attr(i);

				rule_scope_guard scoped(rule);
				return host->select(rest, apply_pseudo);
			}
		}

		if(own != rule && !(m_shadow_scope != 0 && m_shadow_scope == rule)) return select_no_match;

		rule_scope_guard scoped(rule);
		return select(selector, apply_pseudo);
	}

	int html_tag::select(const css_selector::vector& selector_list, bool apply_pseudo)
	{
		for(const auto& sel : selector_list)
		{
			if(int result = select(*sel, apply_pseudo))
			{
				return result;
			}
		}

		return select_no_match;
	}

	int html::html_tag::select(const std::string& selector)
	{
		css_selector sel;
		sel.parse(selector, get_document()->mode());

		return select(sel, true);
	}

	// no ancestor can match either; stops descendant walks that would be exponential
	static thread_local bool t_select_fails_completely = false;
	static thread_local ancestor_memo* t_ancestor_memo = nullptr;

	ancestor_memo::ancestor_memo() : m_saved(t_ancestor_memo)
	{
		t_ancestor_memo = this;
	}

	ancestor_memo::~ancestor_memo()
	{
		t_ancestor_memo = m_saved;
	}

	ancestor_memo* ancestor_memo::current()
	{
		return t_ancestor_memo;
	}

	int html::html_tag::select(const css_selector& selector, bool apply_pseudo)
	{
		// the ::backdrop box matches through its dialog, nothing else does
		if(m_tag == __tag_backdrop_)
		{
			const css_attr_span attrs = selector.right().m_attrs;
			bool backdrop_rule = std::any_of(attrs.begin(), attrs.end(), [](const css_attribute_selector& a)
			                                 { return a.type == select_pseudo_element && a.name == _backdrop_; });
			html_tag* origin = backdrop_rule ? backdrop_origin(this) : nullptr;

			if(!origin) return select_no_match;

			bool saved = t_matching_backdrop;
			t_matching_backdrop = true;
			int res = origin->select(selector, apply_pseudo);
			t_matching_backdrop = saved;

			return res;
		}

		if(t_rule_scope < 0 && selector.m_scope >= 0)
		{
			bool shadow;

			if(t_doc_shadow >= 0)
				shadow = t_doc_shadow == 1;
			else
			{
				auto doc = get_document();
				shadow = doc && doc->has_shadow_trees();
			}

			if(shadow) return select_scoped(selector, apply_pseudo);
		}

		return select_chain(selector.chain(), apply_pseudo);
	}

	// a compound and the ones on its left; the rightmost one through select(css_selector), which checks scopes first
	int html::html_tag::select_chain(css_compound_ref selector, bool apply_pseudo)
	{
		const css_element_selector right = selector.right();

		// the ::backdrop box matches through its dialog, nothing else does (here for a compound on the left)
		if(m_tag == __tag_backdrop_)
		{
			bool backdrop_rule = std::any_of(right.m_attrs.begin(), right.m_attrs.end(), [](const css_attribute_selector& a)
			                                 { return a.type == select_pseudo_element && a.name == _backdrop_; });
			html_tag* origin = backdrop_rule ? backdrop_origin(this) : nullptr;

			if(!origin) return select_no_match;

			bool saved = t_matching_backdrop;
			t_matching_backdrop = true;
			int res = origin->select_chain(selector, apply_pseudo);
			t_matching_backdrop = saved;

			return res;
		}

		int right_res = select(right, apply_pseudo);
		if(right_res == select_no_match)
		{
			t_select_fails_completely = false;
			return select_no_match;
		}

		element::ptr el_parent = parent();
		element::ptr up = t_rule_scope < 0 ? el_parent : scoped_parent(this);

		if(const css_compound_ref left_part = selector.left())
		{
			const css_combinator combinator = selector.combinator();
			bool sibling = combinator == combinator_adjacent_sibling || combinator == combinator_general_sibling;

			if(!(sibling ? el_parent : up))
			{
				t_select_fails_completely = true;
				return select_no_match;
			}

			if(sibling)
			{
				mark_structure(el_parent, combinator == combinator_adjacent_sibling ? sf_children_adjacent : sf_children_forward);
			}

			struct left_level
			{
					bool sibling;

					explicit left_level(bool s) : sibling(s)
					{
						t_left_level++;
						if(sibling) t_sibling_level++;
					}

					~left_level()
					{
						t_left_level--;
						if(sibling) t_sibling_level--;
					}
			} left(sibling);

			switch(combinator)
			{
			case combinator_descendant:
			{
				if(t_ancestor_memo)
				{
					auto& known = t_ancestor_memo->of(left_part);
					std::vector<const element*> asked;
					bool found = false;

					for(element::ptr el = up; el && !found; el = t_rule_scope < 0 ? el->parent() : scoped_parent(el.get()))
					{
						if(auto it = known.find(el.get()); it != known.end())
						{
							found = it->second;
							break;
						}

						asked.push_back(el.get());
						t_select_fails_completely = false;
						found = el->select_chain(left_part, apply_pseudo) != select_no_match;
						if(t_select_fails_completely) break;
					}

					for(const element* el : asked)
						known.emplace(el, found);

					if(found) break;

					t_select_fails_completely = true;
					return select_no_match;
				}

				int res = select_no_match;
				for(element::ptr el = up; el; el = t_rule_scope < 0 ? el->parent() : scoped_parent(el.get()))
				{
					t_select_fails_completely = false;
					res = el->select_chain(left_part, apply_pseudo);
					if(res != select_no_match || t_select_fails_completely) break;
				}

				if(res == select_no_match)
				{
					t_select_fails_completely = true;
					return select_no_match;
				}

				if(res & select_match_pseudo_class)
				{
					right_res |= select_match_pseudo_class;
				}
			}
			break;

			case combinator_child:
			{
				t_select_fails_completely = false;
				int res = up->select_chain(left_part, apply_pseudo);

				if(res == select_no_match)
				{
					return select_no_match;
				}

				if(right_res != select_match_pseudo_class)
				{
					right_res |= res;
				}
			}
			break;

			case combinator_adjacent_sibling:
			{
				bool is_pseudo = false;
				element::ptr res = el_parent->find_adjacent_sibling(shared_from_this(), left_part, apply_pseudo, &is_pseudo);

				if(!res)
				{
					t_select_fails_completely = false; // not tracked through siblings
					return select_no_match;
				}

				if(is_pseudo)
				{
					right_res |= select_match_pseudo_class;
				}
			}
			break;

			case combinator_general_sibling:
			{
				bool is_pseudo = false;
				element::ptr res = el_parent->find_sibling(shared_from_this(), left_part, apply_pseudo, &is_pseudo);

				if(!res)
				{
					t_select_fails_completely = false;
					return select_no_match;
				}

				if(is_pseudo)
				{
					right_res |= select_match_pseudo_class;
				}
			}
			break;

			default:
				t_select_fails_completely = false;
				right_res = select_no_match;
			}
		}

		return right_res;
	}

	// the select_match_* flags of a matching pseudo-element, -1: no match
	int html_tag::pseudo_element_flags(const css_attribute_selector& attr, const css_element_selector& selector) const
	{
		if(attr.name == __webkit_slider_thumb_ || attr.name == __webkit_slider_runnable_track_)
		{
			if(!is_range_input()) return -1;

			return attr.name == __webkit_slider_thumb_ ? select_match_with_before : select_match_with_after;
		}
		else if(attr.name >= __webkit_progress_bar_ && attr.name <= __moz_meter_bar_)
		{
			// the bar is "after", its fill "before" (el_meter); a meter's fill matches the pseudo-element of
			// its zone
			const bool progress = attr.name <= __moz_progress_bar_;
			if(m_tag != (progress ? _progress_ : _meter_)) return -1;

			if(attr.name == __webkit_progress_bar_ || attr.name == __webkit_meter_bar_)
			{
				return select_match_with_after;
			}

			if(attr.name == __webkit_meter_optimum_value_ || attr.name == __webkit_meter_suboptimum_value_ ||
			   attr.name == __webkit_meter_even_less_good_value_)
			{
				auto meter = dynamic_cast<const el_meter*>(this);
				if(!meter) return -1;

				const auto zone = meter->zone();
				const auto want = attr.name == __webkit_meter_optimum_value_      ? el_meter::zone_optimum
				                  : attr.name == __webkit_meter_suboptimum_value_ ? el_meter::zone_suboptimum
				                                                                  : el_meter::zone_even_less_good;

				if(zone != want) return -1;
			}

			return select_match_with_before;
		}
		else if(attr.name == _placeholder_)
		{
			if((m_tag != _input_ && m_tag != _textarea_) || !find_placeholder())
			{
				return -1;
			}

			return select_match_with_before;
		}
		else if((attr.name == _after_ || attr.name == _before_) && (m_tag == _input_ || m_tag == _textarea_))
		{
			// checkbox and radio marks are the UA sheet's ::before
			const char* type = get_attr("type");
			if(m_tag == _textarea_ || !type || (t_strcasecmp(type, "checkbox") != 0 && t_strcasecmp(type, "radio") != 0))
			{
				return -1;
			}

			return attr.name == _after_ ? select_match_with_after : select_match_with_before;
		}
		else if(attr.name == _after_)
		{
			if(selector.m_attrs.size() == 1 && selector.m_tag == star_id && m_tag != __tag_after_)
			{
				return -1;
			}

			return select_match_with_after;
		}
		else if(attr.name == _before_)
		{
			if(selector.m_attrs.size() == 1 && selector.m_tag == star_id && m_tag != __tag_before_)
			{
				return -1;
			}

			return select_match_with_before;
		}
		else if(attr.name == first_letter_name())
		{
			return select_match_first_letter;
		}
		else if(attr.name == first_line_name())
		{
			return select_match_first_line;
		}
		else if(attr.name == _backdrop_)
		{
			if(!t_matching_backdrop) return -1;
		}
		else if(attr.name == selection_name())
		{
			if(!t_matching_selection) return -1;
		}
		else if(attr.name >= __webkit_scrollbar_ && attr.name <= __webkit_resizer_)
		{
			if(t_matching_scrollbar != (int) attr.name) return -1;
		}
		else
		{
			return -1;
		}

		return 0;
	}

	int html::html_tag::select(const css_element_selector& selector, bool apply_pseudo)
	{
		if(selector.m_tag != star_id && selector.m_tag != m_tag)
		{
			return select_no_match;
		}

		// the host is featureless for its shadow tree's rules
		if(t_rule_scope >= 0 && tree_scope() != t_rule_scope &&
		   (m_shadow_scope == 0 || m_shadow_scope != t_rule_scope || !has_host_pseudo(selector)))
		{
			return select_no_match;
		}

		int res = select_match;
		bool sb_part = false; // past a scrollbar pseudo-element

		for(const auto& attr : selector.m_attrs)
		{
			switch(attr.type)
			{
			case select_class:
				if(!(attr.name in m_classes))
				{
					return select_no_match;
				}
				break;

			case select_id:
				if(attr.name != m_id)
				{
					return select_no_match;
				}
				break;

			case select_pseudo_element:
			{
				const int flags = pseudo_element_flags(attr, selector);
				if(flags < 0) return select_no_match;

				res |= flags;
				if(attr.name >= __webkit_scrollbar_ && attr.name <= __webkit_resizer_) sb_part = true;

				break;
			}

			case select_pseudo_class:
				if(sb_part && (attr.name == _hover_ || attr.name == _active_))
				{
					if(!(t_scrollbar_state & (attr.name == _hover_ ? 1 : 2))) return select_no_match;
					break;
				}

				if(apply_pseudo || attr.static_list)
				{
					if(select_pseudoclass(attr) == select_no_match)
					{
						return select_no_match;
					}
				}
				else
				{
					// :is() can't match if no argument matches even with all pseudo-classes assumed true
					if((attr.name == _is_ || attr.name == _where_) && !attr.selector_list().empty() &&
					   select(attr.selector_list(), false) == select_no_match)
					{
						return select_no_match;
					}

					res |= select_match_pseudo_class;
				}
				break;

			default:
				if(select_attribute(attr) == select_no_match)
				{
					return select_no_match;
				}
			}
		}

		return res;
	}

	tree_query::tree_query(int scope) : m_saved(t_rule_scope)
	{
		t_rule_scope = scope;
	}

	tree_query::~tree_query()
	{
		t_rule_scope = m_saved;
	}

	element::ptr tree_query_parent(const element* el)
	{
		if(t_rule_scope < 0) return el->parent();

		auto p = scoped_parent(el);

		return p && p->tree_scope() == t_rule_scope ? p : nullptr;
	}

	namespace
	{
		// properties covered by box_signature and the own-box colors, generously (shorthands and logical names too):
		// "margin-top: inherit" in a child needs them, "color: inherit" doesn't
		bool own_box_property(string_id id)
		{
			thread_local std::unordered_map<string_id, bool> known;
			auto it = known.find(id);
			if(it != known.end()) return it->second;

			const std::string& n = _s(id);

			static const char* const prefixes[] = {
				"margin",     "padding",    "border",     "inset",        "width",        "height",      "min-",
				"max-",       "left",       "right",      "top",          "bottom",       "inline-size", "block-size",
				"position",   "float",      "clear",      "aspect-ratio", "field-sizing", "overflow",    "contain-intrinsic",
				"scrollbar-", "flex",       "align-self", "justify-self", "order",        "grid-row",    "grid-column",
				"grid-area",  "background", "box-shadow"};

			bool own = false;
			for(const char* p : prefixes)
			{
				if(n.compare(0, strlen(p), p) == 0)
				{
					own = true;
					break;
				}
			}

			known.emplace(id, own);
			return own;
		}
	} // namespace

	bool html_tag::reads_parent_box() const
	{
		if(m_animations) return true;

		for(const auto& prop : m_style.properties())
		{
			if(prop.second.is<inherit>() && own_box_property(prop.first)) return true;
		}

		return false;
	}

	uint64_t html_tag::children_style_signature(uint64_t* hand) const
	{
		// nothing inherits from a leaf (a map's tiles and markers): no hashing of its style before and after a restyle.
		// 0 is what an element not yet styled gives
		const document::ptr doc = get_document();
		auto signatures = [&](bool whole)
		{
			if(doc) return doc->style_signatures(css_shared(), whole);
			return css().inherit_signatures();
		};

		if(m_children.empty())
		{
			if(hand) *hand = signatures(false).second;
			return 0;
		}

		bool own_box = css().get_display() == display_inline;
		for(const auto& child : m_children)
		{
			if(own_box) break;

			auto tag = child->as_html_tag();
			if(!tag) continue;

			// keyframes can use inherit too (web-animations/responsive)
			if(tag->m_animations)
			{
				own_box = true;
				break;
			}

			for(const auto& prop : tag->m_style.properties())
			{
				// unset means initial for these, so it doesn't read the parent
				if(prop.second.is<inherit>() && own_box_property(prop.first))
				{
					own_box = true;
					break;
				}
			}
		}

		// <body> takes the viewport's overflow from the root's
		const uint64_t viewport = is_root() ? css().viewport_overflow_signature() : 0;

		const auto [whole, child] = signatures(own_box);
		if(hand) *hand = child;
		return (own_box ? whole : child ^ 0x9e3779b97f4a7c15ull) ^ viewport;
	}

	void html_tag::restore_vars()
	{
		for(const auto& child : m_children)
		{
			auto tag = child->as_html_tag();
			if(!tag) continue;

			if(!tag->m_var_decls.empty()) tag->m_style.restore_vars(tag->m_var_decls.get());
			tag->restore_vars();
		}
	}

	bool html_tag::has_selector_key(const key_set& keys) const
	{
		auto has = [&](selector_key_kind kind, string_id name)
		{
			return keys.contains(selector_key(kind, name));
		};

		if(m_id != empty_id && has(key_id, m_id)) return true;

		for(string_id cls : m_classes)
		{
			if(has(key_class, cls)) return true;
		}

		if(has(key_tag, m_tag)) return true;

		// interning each attribute's name was most of a focus change's walk on YouTube
		if(keys.has_kind(key_attr))
		{
			std::string buf;
			for(const auto& attr : m_attrs)
			{
				if(!attr_key::encoded(attr.first))
				{
					if(has(key_attr, _id(attr.first))) return true;
					continue;
				}

				const std::string_view name = attr_key::style_name(attr.first, buf);
				if(!name.empty() && has(key_attr, _id(std::string(name)))) return true;

				// [*|href]
				if(has(key_attr, _id(std::string(attr_key::local(attr.first))))) return true;
			}
		}

		if(_root_ in m_pseudo_classes && has(key_root, empty_id)) return true;

		return m_shadow_scope != 0 && has(key_host, empty_id);
	}

	int html_tag::select_attribute(const css_attribute_selector& sel) const
	{
		const std::string& name = _s(sel.name);
		const char* sz_attr_value = get_attr(name.c_str());

		if(!sz_attr_value)
		{
			std::string buf;
			for(const auto& attr : m_attrs)
			{
				if(!attr_key::encoded(attr.first)) continue;

				// [*|href]: in any namespace
				const bool any = sel.prefix != empty_id && _s(sel.prefix) == "*";
				if(attr_key::style_name(attr.first, buf) == name || (any && attr_key::local(attr.first) == name))
				{
					sz_attr_value = attr.second.c_str();
					break;
				}
			}
		}

		if(!sz_attr_value)
		{
			return select_no_match;
		}

		std::string attr_value = sel.caseless_match ? lowcase(sz_attr_value) : sz_attr_value;

		switch(sel.matcher)
		{
		case attribute_exists:
			return select_match;

		case attribute_equals:
			if(attr_value == sel.value())
			{
				return select_match;
			}
			break;

		case attribute_contains_string: // *=
			if(sel.value() != "" && contains(attr_value, sel.value()))
			{
				return select_match;
			}
			break;

		case attribute_contains_word: // ~=
			if(sel.value() != "" && contains(split_string(attr_value), sel.value()))
			{
				return select_match;
			}
			break;

		case attribute_starts_with_string: // ^=
			if(sel.value() != "" && match(attr_value, 0, sel.value()))
			{
				return select_match;
			}
			break;

		case attribute_starts_with_string_hyphen: // |=
			if(attr_value == sel.value() || match(attr_value, 0, sel.value() + '-'))
			{
				return select_match;
			}
			break;

		case attribute_ends_with_string: // $=
			if(sel.value() != "" && match(attr_value, -static_cast<int>(sel.value().size()), sel.value()))
			{
				return select_match;
			}
			break;
		}

		return select_no_match;
	}

	element::ptr html_tag::find_ancestor(const css_selector& selector, bool apply_pseudo, bool* is_pseudo)
	{
		element::ptr el_parent = parent();
		if(!el_parent)
		{
			return nullptr;
		}

		int res = el_parent->select(selector, apply_pseudo);
		if(res != select_no_match)
		{
			if(is_pseudo) *is_pseudo = (res & select_match_pseudo_class) != 0;
			return el_parent;
		}

		return el_parent->find_ancestor(selector, apply_pseudo, is_pseudo);
	}
} // namespace yurba::html
