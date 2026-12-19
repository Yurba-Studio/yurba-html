#include <algorithm>
#include <cstdint>
#include <unordered_set>

#include "html.h"
#include "document.h"
#include "el_meter.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "internal.h"
#include "html_tag_internal.h"

namespace yurba::html
{
	// the filter holds the names of top and its ancestors; valid only for children of top
	struct ancestor_walk
	{
			css_ancestor_filter filter;
			const element* top = nullptr;
			bool active = false;
	};

	static thread_local ancestor_walk t_walk;

	static void walk_names(const element* el, bool add)
	{
		const html_tag* tag = el ? el->as_html_tag() : nullptr;
		if(!tag) return;

		auto apply = [add](string_id id)
		{
			if(add)
				t_walk.filter.add(id);
			else
				t_walk.filter.remove(id);
		};

		apply(tag->tag());
		if(tag->id() != empty_id) apply(tag->id());
		for(string_id cls : tag->classes())
			apply(cls);
	}

	void html::html_tag::apply_stylesheet(const html::css& stylesheet)
	{
		// a nested walk elsewhere gets its own filter; the outer one is restored after
		struct walk_guard
		{
				bool fresh;
				std::unique_ptr<ancestor_walk> saved;

				explicit walk_guard(const element::ptr& par) : fresh(!t_walk.active || t_walk.top != par.get())
				{
					if(!fresh) return;

					if(t_walk.active) saved = std::make_unique<ancestor_walk>(t_walk);
					t_walk.filter.clear();
					t_walk.active = true;
					t_walk.top = par.get();
					for(auto p = par; p; p = p->parent())
						walk_names(p.get(), true);
				}

				~walk_guard()
				{
					if(!fresh) return;

					if(saved)
						t_walk = *saved;
					else
						t_walk.active = false;
				}
		};

		element::ptr par = parent();
		walk_guard guard(par);
		apply_stylesheet_self(stylesheet);

		const element* saved_top = t_walk.top;
		walk_names(this, true);
		t_walk.top = this;

		for(auto& el : m_children)
		{
			if(el->css().get_display() != display_inline_text && !keeps_style(el.get()))
			{
				el->apply_stylesheet(stylesheet);
			}
		}

		walk_names(this, false);
		t_walk.top = saved_top;
	}

	// container sizes come from the last layout; no container means no match
	bool html::html_tag::container_queries_match(const css_selector& sel) const
	{
		if(!sel.containers())
		{
			return true;
		}

		for(const auto& query : *sel.containers())
		{
			const html_tag* container = nullptr;
			for(auto p = parent(); p && !container; p = p->parent())
			{
				auto tag = dynamic_cast<const html_tag*>(p.get());
				if(!tag)
				{
					continue;
				}

				const auto& type = tag->m_style.get_property(_container_type_);
				if(!type.is<int>() || type.get<int>() == container_type_normal)
				{
					continue;
				}

				if(!query.names.empty())
				{
					const auto& names = tag->m_style.get_property(_container_name_);
					if(!names.is<std::vector<std::string>>())
					{
						continue;
					}

					const auto& own = names.get<std::vector<std::string>>();
					bool named = std::any_of(query.names.begin(), query.names.end(),
					                         [&own](const std::string& n) { return std::ranges::contains(own, n); });

					if(!named)
					{
						continue;
					}
				}

				container = tag;
			}

			if(!container || !container->container_sized())
			{
				return false;
			}

			media_features features;
			features.type = media_type_screen;
			features.width = container->container_size().width;
			features.height = container->container_size().height;

			if(!query.condition.check(features))
			{
				return false;
			}
		}

		return true;
	}

	void html::html_tag::rule_candidates(const html::css& stylesheet, std::vector<int>& out) const
	{
		const html_tag* origin = this;

		// with shadow trees only this tree's rules can match (plus the shadow tree's :host rules for a host)
		const bool scoped = t_doc_shadow == 1;

		// the scopes of its tree's rules (a group's and its bases') and of its shadow tree's :host rules
		std::vector<int> scopes;
		std::vector<int> host_scopes;
		if(scoped)
			add_rule_scopes(origin, scope_class_of(origin, origin->tree_scope()), scopes);
		else
			scopes.push_back(-2);

		if(const int host = scope_class_of(origin, origin->m_shadow_scope); host != 0) add_rule_scopes(origin, host, host_scopes);

		stylesheet.candidates(origin->m_id, {origin->m_classes.begin(), origin->m_classes.size()}, origin->m_tag, origin->m_attrs,
		                      _root_ in origin->m_pseudo_classes, scopes, host_scopes, origin->m_slotted, out);
	}

	size_t html::html_tag::missing_rules(const html::css& stylesheet, const css_selector** first)
	{
		// ::before and ::after get their parent's rules, never their own (adobe.com: an ::after "missed" a :has() rule
		// on every load, and each time the whole page was restyled)
		if(m_tag == __tag_backdrop_ || m_tag == __tag_before_ || m_tag == __tag_after_) return 0;

		shadow_doc_guard shadow_doc(this);
		std::vector<int> candidates;
		rule_candidates(stylesheet, candidates);

		std::unordered_set<const css_selector*> used;
		for(const auto& us : m_used_styles)
			used.insert(us.m_selector.get());

		size_t missing = 0;
		for(int index : candidates)
		{
			const auto& sel = stylesheet.selectors()[static_cast<size_t>(index)];
			if(used.contains(sel.get()) || select(*sel, false) == select_no_match) continue;
			if(missing++ == 0 && first) *first = sel.get();
		}

		return missing;
	}

	// a rule of ::before, ::after or a part drawn as one; whether it was used
	bool html_tag::apply_before_after_rule(const css_selector& sel, uint32_t apply)
	{
		const auto& content_property = sel.rule_style()->get_property(_content_);
		bool content_none = content_property.is<std::string>() && content_property.get<std::string>() == "none";
		bool create = !content_none && (sel.right().m_attrs.size() > 1 || sel.right().m_tag != star_id);

		element::ptr el;
		if(apply & select_match_with_after)
		{
			el = get_element_after(*sel.rule_style(), create);
		}
		else if(apply & select_match_with_before)
		{
			el = get_element_before(*sel.rule_style(), create);
		}
		else
		{
			return false;
		}

		if(el)
		{
			if(!content_none)
			{
				el->add_style(*sel.rule_style());
			}
			else
			{
				el->parent()->removeChild(el);
			}
		}
		else
		{
			if(!content_none)
			{
				queue_style(sel.rule_style());
			}
		}

		return true;
	}

	// a rule that matches, unless one of its :hover and the like does not now
	void html_tag::apply_matched_rule(const css_selector::ptr& sel, uint32_t apply)
	{
		// the tree of the rule against the element's own: the shadow tree (:host), the slot's tree (::slotted())
		// or the tree around the shadow tree the element is in (::part())
		auto context_of = [this](const css_selector& rule_sel)
		{
			if(rule_sel.m_scope < 0) return context_own;
			const int rule = rule_tree(rule_sel);
			if(rule < 0 || rule == tree_scope()) return context_own;
			if(m_shadow_scope != 0 && rule == m_shadow_scope) return context_host;
			return m_slotted ? context_slot : context_part;
		};

		used_selector used_item(sel, false);
		used_selector* const us = &used_item;

		// :host and ::slotted() rules lose to rules from the element's own tree
		struct context_guard
		{
				rule_context saved = t_rule_context;

				explicit context_guard(rule_context c) { t_rule_context = c; }

				~context_guard() { t_rule_context = saved; }
		} context(context_of(*sel));

		if(sel->is_media_valid() && container_queries_match(*sel) && (apply & select_match_first_line))
		{
			if(!(apply & select_match_pseudo_class) || select(*sel, true))
			{
				rare_w().m_first_line_rules.push_back(sel->rule_style());
				us->m_used = true;
				if(!rare().m_first_line_registered)
				{
					rare_w().m_first_line_registered = true;
					if(auto doc = get_document()) doc->add_first_line_owner(shared_from_this());
				}
			}
		}
		else if(sel->is_media_valid() && container_queries_match(*sel) && (apply & select_match_first_letter))
		{
			if(!(apply & select_match_pseudo_class) || select(*sel, true))
			{
				rare_w().m_first_letter_rules.push_back(sel->rule_style());
				us->m_used = true;
			}
		}
		else if(sel->is_media_valid() && container_queries_match(*sel))
		{
			if(apply & select_match_pseudo_class)
			{
				if(select(*sel, true))
				{
					if((apply & (select_match_with_after | select_match_with_before)))
					{
						us->m_used = apply_before_after_rule(*sel, apply);
					}
					else
					{
						queue_style(sel->rule_style());
						us->m_used = true;
					}
				}
			}
			else if((apply & (select_match_with_after | select_match_with_before)))
			{
				us->m_used = apply_before_after_rule(*sel, apply);
			}
			else
			{
				queue_style(sel->rule_style());
				us->m_used = true;
			}
		}

		{
			cascade_scratch scratch; // as the cascade in add_style
			m_used_styles.edit().push_back(std::move(used_item));
		}
	}

	void html::html_tag::apply_stylesheet_self(const html::css& stylesheet)
	{
		const html_tag* origin = this;
		if(m_tag == __tag_backdrop_)
		{
			origin = backdrop_origin(this);
			if(!origin) return;
		}

		shadow_doc_guard shadow_doc(this);
		std::vector<int> candidates;
		origin->rule_candidates(stylesheet, candidates);

		// ancestor name filter: during a walk it's ready, otherwise built here
		element::ptr par = parent();
		const bool walk_filter = t_walk.active && t_walk.top == par.get();
		css_bloom ancestors;
		if(!walk_filter)
		{
			for(auto p = par; p; p = p->parent())
			{
				p->add_names(ancestors);
			}
		}

		for(int index : candidates)
		{
			const auto& sel = stylesheet.selectors()[static_cast<size_t>(index)];
			if(sel->m_ancestor_names && !(walk_filter ? t_walk.filter.may_have_all(sel->m_ancestor_names->ids)
			                                          : ancestors.may_have_all(sel->m_ancestor_names->bloom)))
			{
				continue;
			}

			// not for ::slotted() and ::part(): their compound is another element's
			if(!sel->m_cross_scope)
			{
				const css_element_selector r = sel->right();
				if(r.m_tag != star_id && r.m_tag != origin->m_tag)
				{
					continue;
				}

				if(!r.m_attrs.empty())
				{
					const auto& attr = r.m_attrs[0];
					if(attr.type == select_class && !(attr.name in origin->m_classes))
					{
						continue;
					}
				}
			}

			uint32_t apply = select(*sel, false);

			if(apply != select_no_match) apply_matched_rule(sel, apply);
		}
	}

	html::element::ptr html::html_tag::get_element_before(const style& style, bool create)
	{
		if(is_range_input()) return find_slider_part(__tag_slider_thumb_);

		if(m_tag == _progress_ || m_tag == _meter_)
		{
			auto meter = dynamic_cast<el_meter*>(this);
			return meter ? meter->part(__tag_meter_value_) : nullptr;
		}

		if(m_tag == _input_ || m_tag == _textarea_)
		{
			// a text field's "before" element is its ::placeholder
			const char* type = get_attr("type");
			bool checkable = m_tag == _input_ && type && (t_strcasecmp(type, "checkbox") == 0 || t_strcasecmp(type, "radio") == 0);
			if(!checkable) return find_placeholder();
		}

		// also stops recursion from img::after { content: url() } creating an img
		if(is_replaced())
		{
			return nullptr;
		}

		if(!m_children.empty())
		{
			if(m_children.front()->tag() == __tag_before_)
			{
				return m_children.front();
			}
		}

		if(create)
		{
			return add_pseudo_before(style);
		}

		return nullptr;
	}

	html::element::ptr html::html_tag::get_element_after(const style& style, bool create)
	{
		if(is_range_input()) return find_slider_part(__tag_slider_track_);

		if(m_tag == _progress_ || m_tag == _meter_)
		{
			auto meter = dynamic_cast<el_meter*>(this);
			return meter ? meter->part(__tag_meter_bar_) : nullptr;
		}

		if(is_replaced())
		{
			return nullptr;
		}

		if(!m_children.empty())
		{
			if(m_children.back()->tag() == __tag_after_)
			{
				return m_children.back();
			}
		}

		if(create)
		{
			return add_pseudo_after(style);
		}

		return nullptr;
	}

	// Called after each matched rule is combined: only a rule that declares a counter property applies the
	// counters again, or every later rule on the element would count once more.
	void html::html_tag::handle_counter_properties(const style& added)
	{
		if(!added.get_property(_counter_reset_).is<string_vector>() && !added.get_property(_counter_increment_).is<string_vector>())
		{
			return;
		}

		const auto& reset_property = m_style.get_property(_counter_reset_);
		if(reset_property.is<string_vector>())
		{
			auto reset_function = [&](const string_id& name_id, const int value)
			{
				reset_counter(name_id, value);
			};

			parse_counter_tokens(reset_property.get<string_vector>(), 0, reset_function);
			return;
		}

		const auto& inc_property = m_style.get_property(_counter_increment_);
		if(inc_property.is<string_vector>())
		{
			auto inc_function = [&](const string_id& name_id, const int value)
			{
				increment_counter(name_id, value);
			};

			parse_counter_tokens(inc_property.get<string_vector>(), 1, inc_function);
			return;
		}
	}

	void html::html_tag::add_style(const style& style)
	{
		{
			// Most elements drop this cascade again for a shared copy (compute_styles), so it's built on the
			// scratch heap: the tab's heap gets only the ones that stay (style::rehome), without the holes.
			cascade_scratch scratch;
			if(style::inner_context(t_rule_context))
				m_style.combine_inner_context(style, t_rule_context);
			else
				m_style.combine(style, t_rule_context);
		}

		handle_counter_properties(style);
	}

	void html::html_tag::queue_style(const style::ptr& rule)
	{
		m_style.queue(rule, t_rule_context);
		handle_counter_properties(*rule);
	}

	void html::html_tag::refresh_styles(bool recursive)
	{
		for(auto& el : m_children)
		{
			if(el->css().get_display() != display_inline_text && (recursive || el->tag() == __tag_before_ || el->tag() == __tag_after_ ||
			                                                      (el->tag() == __tag_field_text_ && is_range_input())))
			{
				el->refresh_styles();
			}
		}

		m_style.clear();
		m_var_decls.clear();
		m_inline_changed = false;

		size_t index = 0;
		for(size_t used_index = 0; used_index < m_used_styles.size(); used_index++)
		{
			// held: the list may be shared, and the write below then gives this element its own
			const css_selector::ptr usel_selector = m_used_styles[used_index].m_selector;
			bool usel_used = false;

			if(index++ == m_master_styles && m_hints)
			{
				m_style.combine(*m_hints);
			}

			if(usel_selector->is_media_valid() && container_queries_match(*usel_selector))
			{
				int apply = select(*usel_selector, false);

				if(apply != select_no_match && !(apply & (select_match_first_letter | select_match_first_line)))
				{
					if(apply & select_match_pseudo_class)
					{
						if(select(*usel_selector, true))
						{
							if(apply & select_match_with_after)
							{
								element::ptr el = get_element_after(*usel_selector->rule_style(), false);
								if(el)
								{
									el->add_style(*usel_selector->rule_style());
								}

								usel_used = true;
							}
							else if(apply & select_match_with_before)
							{
								element::ptr el = get_element_before(*usel_selector->rule_style(), false);
								if(el)
								{
									el->add_style(*usel_selector->rule_style());
								}

								usel_used = true;
							}
							else
							{
								queue_style(usel_selector->rule_style());
								usel_used = true;
							}
						}
					}
					else if(apply & select_match_with_after)
					{
						element::ptr el = get_element_after(*usel_selector->rule_style(), false);
						if(el)
						{
							el->add_style(*usel_selector->rule_style());
						}

						usel_used = true;
					}
					else if(apply & select_match_with_before)
					{
						element::ptr el = get_element_before(*usel_selector->rule_style(), false);
						if(el)
						{
							el->add_style(*usel_selector->rule_style());
						}

						usel_used = true;
					}
					else
					{
						queue_style(usel_selector->rule_style());
						usel_used = true;
					}
				}
			}

			if(m_used_styles[used_index].m_used != usel_used) m_used_styles.edit()[used_index].m_used = usel_used;
		}

		if(m_hints && m_master_styles >= m_used_styles.size())
		{
			m_style.combine(*m_hints);
		}
	}

	void html_tag::save_presentational_hints()
	{
		if(!m_style.empty())
		{
			m_hints = std::make_unique<style>(m_style);
			m_style.clear();
		}

		for(auto& el : m_children)
		{
			if(auto tag = dynamic_cast<html_tag*>(el.get()); tag && !keeps_style(tag))
			{
				tag->save_presentational_hints();
			}
		}
	}

	void html_tag::apply_presentational_hints_self()
	{
		m_master_styles = m_used_styles.size();
		if(m_hints)
		{
			m_style.combine(*m_hints);
		}
	}

	void html_tag::apply_presentational_hints()
	{
		apply_presentational_hints_self();
		for(auto& el : m_children)
		{
			auto tag = dynamic_cast<html_tag*>(el.get());
			if(tag && !keeps_style(tag)) tag->apply_presentational_hints();
		}
	}
} // namespace yurba::html
