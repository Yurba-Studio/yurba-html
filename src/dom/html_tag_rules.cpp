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

	static void add_pseudo_rule(element& el, const css_selector& sel)
	{
		if(auto* pseudo = pseudo_element(&el))
			pseudo->add_rule(sel.rule_style(), t_rule_context == context_own);
		else
			el.add_style(*sel.rule_style());
	}

	// *::before: alone it makes no box
	static bool any_element(const css_selector& sel)
	{
		return sel.right().m_attrs.size() <= 1 && sel.right().m_tag == star_id;
	}

	// a rule of ::before, ::after or a part drawn as one; whether it was used
	bool html_tag::apply_before_after_rule(const css_selector& sel, uint32_t apply)
	{
		const auto& content_property = sel.rule_style()->get_property(_content_);
		bool content_none = content_property.is<std::string>() && content_property.get<std::string>() == "none";
		const uint32_t which = apply & select_match_with_after ? select_match_with_after : apply & select_match_with_before;
		if(!which) return false;

		const auto find = [&](bool create)
		{
			const style& rule = *sel.rule_style();
			return which == select_match_with_after ? get_element_after(rule, create) : get_element_before(rule, create);
		};

		element::ptr el = find(false);
		if(!el && !content_none && !any_element(sel))
		{
			el = find(true);

			// the rules for any element that came first have waited for it
			const rule_context context = t_rule_context;
			for(const auto& used : m_used_styles)
			{
				const css_selector& waiting = *used.m_selector;
				if(!el || !used.m_used || !any_element(waiting) || !(select(waiting, false) & which)) continue;

				t_rule_context = context_of_rule(waiting);
				add_pseudo_rule(*el, waiting);
			}

			t_rule_context = context;
		}

		// none: not made yet, or an element that has none (img)
		if(el && content_none)
			el->parent()->removeChild(el);
		else if(el)
			add_pseudo_rule(*el, sel);

		return true;
	}

	rule_context html_tag::context_of_rule(const css_selector& sel) const
	{
		if(sel.m_scope < 0) return context_own;

		const int rule = rule_tree(sel);
		if(rule < 0 || rule == tree_scope()) return context_own;
		if(m_shadow_scope != 0 && rule == m_shadow_scope) return context_host;
		return m_slotted ? context_slot : context_part;
	}

	// a rule that matches, unless one of its :hover and the like does not now
	void html_tag::apply_matched_rule(const css_selector::ptr& sel, uint32_t apply)
	{
		used_selector used_item(sel, false);
		used_selector* const us = &used_item;

		// :host and ::slotted() rules lose to rules from the element's own tree
		struct context_guard
		{
				rule_context saved = t_rule_context;

				explicit context_guard(rule_context c) { t_rule_context = c; }

				~context_guard() { t_rule_context = saved; }
		} context(context_of_rule(*sel));

		if(sel->is_media_valid() && container_queries_match(*sel) && (apply & select_match_first_line))
		{
			if(!(apply & select_match_pseudo_class) || select(*sel, true))
			{
				rare_w().m_first_line_rules.push_back(sel->rule_style());
				us->m_used = true;
				remake_drawn_box();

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
				remake_drawn_box();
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
		// their rules come through their parent: a universal selector does not match them
		if(m_tag == __tag_before_ || m_tag == __tag_after_ || is_field_part(m_tag)) return;

		const html_tag* origin = this;
		if(m_tag == __tag_backdrop_)
		{
			origin = backdrop_origin(this);
			if(!origin) return;
		}

		shadow_doc_guard shadow_doc(this);
		std::optional<rematch_scope> own_scope;
		if(!rematch_scope::t_current) own_scope.emplace();

		rematch_scope& scope = *rematch_scope::t_current;
		std::vector<int>& candidates = scope.candidates;
		origin->rule_candidates(stylesheet, candidates);

		// ancestor name filter: during a walk it's ready
		const element* par = parent_ptr();
		const bool walk_filter = t_walk.active && t_walk.top == par;
		static const css_bloom no_names;
		const css_bloom& ancestors = walk_filter ? no_names : scope.names_above(par);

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

	namespace
	{
		constexpr uint32_t pseudo_element_match =
			select_match_with_before | select_match_with_after | select_match_first_letter | select_match_first_line;

		// the pseudo-classes a change of the names can switch
		enum state_names
		{
			no_states,
			checked_states, // those that may read "checked"
			all_states
		};

		state_names states_of(const name_changes& names)
		{
			static const string_id checked_attr = _id("checked");
			state_names states = no_states;
			for(const auto& name : names)
			{
				if(own_name(name)) continue;
				if(name.second != checked_attr) return all_states;

				states = checked_states;
			}

			return states;
		}

		bool reads_state(string_id cls, state_names states)
		{
			if(states != checked_states) return states == all_states;

			// the selectors inside :is() and the like are looked at themselves
			return !is_one_of(cls, _hover_, _active_, _focus_, _focus_within_, _focus_visible_, _disabled_, _enabled_, _root_, _any_link_,
			                  _first_child_, _last_child_, _only_child_, _first_of_type_, _last_of_type_, _only_of_type_, _nth_child_,
			                  _nth_last_child_, _nth_of_type_, _nth_last_of_type_, _is_, _where_, _not_);
		}

		// can a change of the names switch the selector
		bool selector_names(const css_selector& sel, const name_changes& names, state_names states)
		{
			for(css_compound_ref ref = sel.chain(); ref; ref = ref.left())
			{
				for(const auto& attr : ref.attrs())
				{
					if(attr.type == select_pseudo_class)
					{
						if(reads_state(attr.name, states)) return true;
					}
					else if(std::ranges::contains(names, std::pair<attr_select_type, string_id>(attr.type, attr.name)))
					{
						return true;
					}

					for(const auto& nested : attr.selector_list())
					{
						if(selector_names(*nested, names, states)) return true;
					}
				}
			}

			return false;
		}

		// the rule's pseudo-element, empty_id if none
		string_id pseudo_element_of(const css_selector& sel)
		{
			for(const auto& attr : sel.right().m_attrs)
			{
				if(attr.type == select_pseudo_element) return attr.name;
			}

			return empty_id;
		}

		// whether the rules of the outcome make no box of their own and are all for the element itself
		bool rules_tell_all(const rule_changes& c, const rule_changes::outcome& now)
		{
			for(size_t i = 0; i < c.tests.size(); i++)
			{
				if(now[i] != 0 && pseudo_element_of(*c.tests[i].sel) != empty_id) return false;
			}

			// an input's or a meter's ::before rules are for its parts
			const bool plain_box = !is_one_of(c.tag, _input_, _textarea_, _progress_, _meter_);
			return std::ranges::all_of(c.before,
			                           [&](const used_selector& used)
			                           {
										   const string_id pseudo = pseudo_element_of(*used.m_selector);
										   return pseudo == empty_id || (plain_box && (pseudo == _before_ || pseudo == _after_));
									   });
		}

		bool holds(const css& sheet, const css_selector& sel)
		{
			const size_t pos = static_cast<size_t>(sel.m_pos);
			return pos < sheet.selectors().size() && sheet.selectors()[pos].get() == &sel;
		}
	} // namespace

	bool same_in_use(const used_list& a, const used_list& b)
	{
		auto counts = [](const used_selector& used)
		{
			return used.m_used || pseudo_element_of(*used.m_selector) != empty_id;
		};

		auto x = a.begin();
		auto y = b.begin();
		while(true)
		{
			x = std::find_if(x, a.end(), counts);
			y = std::find_if(y, b.end(), counts);
			if(x == a.end() || y == b.end()) return x == a.end() && y == b.end();
			if(x->m_selector != y->m_selector || x->m_used != y->m_used) return false;

			++x;
			++y;
		}
	}

	bool own_name(const std::pair<attr_select_type, string_id>& name)
	{
		static const string_id class_attr = _id("class");
		static const string_id id_attr = _id("id");
		return name.first != select_attr || name.second == class_attr || name.second == id_attr;
	}

	// no boxes of its own made from rules (::before, ::first-letter, ::first-line), which only matching again keeps right
	bool html_tag::only_plain_rules() const
	{
		if(may_have_pseudo_children() || is_one_of(m_tag, __tag_before_, __tag_after_, __tag_backdrop_)) return false;

		const auto& r = rare();
		if(!r.m_first_letter_rules.empty() || !r.m_first_line_rules.empty() || !r.m_first_letter.expired()) return false;

		return std::ranges::none_of(m_children, [](const element::ptr& child) { return child->tag() == __tag_first_line_; });
	}

	// c.usable stays false where the rules can't be told from the names
	void html_tag::find_tests(const html::css* const (&sheets)[3], rule_changes& c) const
	{
		for(size_t i = 0; i < c.before.size(); i++)
		{
			const css_selector& sel = *c.before[i].m_selector;
			const int sheet = i < m_master_styles ? 0 : holds(*sheets[1], sel) ? 1 : 2;
			if(!holds(*sheets[sheet], sel)) return; // its sheet was changed since
			if(!c.before_sheets.empty() && sheet < c.before_sheets.back()) return;

			c.before_sheets.push_back(static_cast<int8_t>(sheet));
		}

		// ::placeholder and the like match by what is in the field, which no name tells
		const bool field = is_one_of(m_tag, _input_, _textarea_, _progress_, _meter_);
		const state_names states = states_of(c.names);
		std::vector<int> found;

		for(int s = 0; s < 3; s++)
		{
			rule_candidates(*sheets[s], found);

			// a rule it matched may be no candidate any more: the class it is found by is gone
			for(size_t i = 0; i < c.before.size(); i++)
			{
				if(c.before_sheets[i] == s) found.push_back(c.before[i].m_selector->m_pos);
			}

			std::ranges::sort(found);
			found.erase(std::unique(found.begin(), found.end()), found.end());

			for(int pos : found)
			{
				const auto& sel = sheets[s]->selectors()[static_cast<size_t>(pos)];
				const bool part = field && pseudo_element_of(*sel) != empty_id;
				if(!part && !sel->m_cross_scope && !selector_names(*sel, c.names, states)) continue;
				if(sel->containers() || c.tests.size() == rule_changes::max_tests) return;

				c.tests.push_back({s, sel});
			}
		}

		c.usable = true;
	}

	std::shared_ptr<const matched_rules> html_tag::make_rules(const rule_changes& c, const rule_changes::outcome& now,
	                                                          style_pool& pool) const
	{
		auto out = std::make_shared<rules_with_vars>();
		auto& list = out->used.edit();

		auto add = [&](const css_selector::ptr& sel, bool used)
		{
			list.emplace_back(sel, used);
			if(!used) return;

			// a rule of ::before that made no box gives the element nothing
			if(pseudo_element_of(*sel) == empty_id) out->sources.emplace_back(sel->rule_style(), context_of_rule(*sel));
		};

		size_t old = 0;
		size_t test = 0;
		for(int s = 0; s < 3; s++)
		{
			while(true)
			{
				const css_selector* had = old < c.before.size() && c.before_sheets[old] == s ? c.before[old].m_selector.get() : nullptr;
				const css_selector* tested = test < c.tests.size() && c.tests[test].sheet == s ? c.tests[test].sel.get() : nullptr;
				if(!had && !tested) break;

				if(!tested || (had && had->m_pos < tested->m_pos))
				{
					add(c.before[old].m_selector, c.before[old].m_used);
					old++;
					continue;
				}

				if(now[test] != 0) add(c.tests[test].sel, now[test] == 2);
				if(had == tested) old++;
				test++;
			}

			if(s == 0)
			{
				out->master = static_cast<uint32_t>(list.size());
				out->master_sources = out->sources.size();
			}
		}

		out->same = out->used.same(c.before);
		if(out->same)
			out->used = c.before;
		else
			out->used.rehome(pool);

		return out;
	}

	std::shared_ptr<const matched_rules> html_tag::changed_rules(const html::css* const (&sheets)[3], std::vector<rule_changes>& kept,
	                                                             style_pool& pool, const name_changes& names)
	{
		if(!m_styles_computed || is_one_of(m_tag, __tag_before_, __tag_after_, __tag_backdrop_)) return nullptr;

		// with boxes made from rules only the answer that nothing switched is good
		const bool plain = only_plain_rules();
		shadow_doc_guard shadow_doc(this);

		const std::array<size_t, 3> versions = {sheets[0]->version(), sheets[1]->version(), sheets[2]->version()};
		const int scope = scope_class_of(this, tree_scope());
		const int shadow = scope_class_of(this, m_shadow_scope);

		auto alike = [&](const rule_changes& c)
		{
			if(c.tag != m_tag || c.id != m_id || c.scope != scope || c.shadow != shadow || c.slotted != m_slotted) return false;
			if(c.versions != versions || c.names != names || !c.before.same(m_used_styles)) return false;
			if(!std::equal(c.classes.begin(), c.classes.end(), m_classes.begin(), m_classes.end())) return false;

			return std::equal(c.attrs.begin(), c.attrs.end(), m_attrs.begin(), m_attrs.end(),
			                  [](const std::string& name, const auto& attr) { return name == attr.first; });
		};

		auto it = std::ranges::find_if(kept, alike);
		if(it == kept.end())
		{
			rule_changes c;
			c.before = m_used_styles;
			c.names = names;
			c.versions = versions;
			c.tag = m_tag;
			c.id = m_id;
			c.classes.assign(m_classes.begin(), m_classes.end());
			for(const auto& attr : m_attrs)
				c.attrs.push_back(attr.first);

			c.scope = scope;
			c.shadow = shadow;
			c.slotted = m_slotted;
			find_tests(sheets, c);

			if(kept.size() >= 64) kept.erase(kept.begin());
			it = kept.insert(kept.end(), std::move(c));
		}

		if(!it->usable) return nullptr;

		std::optional<rematch_scope> own_scope;
		if(!rematch_scope::t_current) own_scope.emplace();

		rule_changes::outcome now{};
		for(size_t i = 0; i < it->tests.size(); i++)
		{
			const css_selector& sel = *it->tests[i].sel;
			if(sel.m_ancestor_names && !rematch_scope::t_current->names_above(parent_ptr()).may_have_all(sel.m_ancestor_names->bloom))
				continue;

			const uint32_t apply = select(sel, false);
			if(apply == select_no_match) continue;

			now[i] = sel.is_media_valid() && (!(apply & select_match_pseudo_class) || select(sel, true) != select_no_match) ? 2 : 1;
		}

		auto usable = [&](const std::shared_ptr<const matched_rules>& rules)
		{
			return rules && (plain || rules->same || same_in_use(rules->used, m_used_styles)) ? rules : nullptr;
		};

		for(const auto& [outcome, rules] : it->results)
		{
			if(outcome == now) return usable(rules);
		}

		std::shared_ptr<const matched_rules> rules = make_rules(*it, now, pool);
		if(!rules->same && !same_in_use(rules->used, it->before) && !rules_tell_all(*it, now)) rules.reset();

		it->results.emplace_back(now, rules);
		return usable(rules);
	}

	void html_tag::take_rules(const matched_rules& rules)
	{
		m_used_styles = rules.used;
		m_master_styles = rules.master;
		m_style.clear();
		m_var_decls.clear();

		for(size_t i = 0; i <= rules.sources.size(); i++)
		{
			if(i == rules.master_sources && m_hints) m_style.queue(m_hints, context_own);
			if(i < rules.sources.size()) m_style.queue(rules.sources[i].first, rules.sources[i].second);
		}
	}

	html::element::ptr html::html_tag::get_element_before(const style& style, bool create)
	{
		if(is_range_input()) return find_slider_part(__tag_slider_thumb_);
		if(is_file_input()) return find_file_button();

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

	uint64_t html::html_tag::counter_declarations() const
	{
		uint64_t sig = 0;
		for(string_id name : {_counter_reset_, _counter_increment_})
		{
			const auto& prop = m_style.get_property(name);
			if(!prop.is<string_vector>()) continue;

			sig = sig * 31 + (uint64_t) name;
			for(const auto& token : prop.get<string_vector>())
				sig = sig * 1099511628211ull + std::hash<std::string>()(token);

			sig |= 1;
		}

		return sig;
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
	}

	void html::html_tag::queue_style(const style::ptr& rule)
	{
		m_style.queue(rule, t_rule_context);
	}

	void html::html_tag::refresh_styles(bool recursive)
	{
		for(auto& el : m_children)
		{
			if(el->css().get_display() != display_inline_text &&
			   (recursive || el->tag() == __tag_before_ || el->tag() == __tag_after_ ||
			    (el->tag() == __tag_field_text_ && (is_range_input() || is_file_input()))))
			{
				el->refresh_styles();
			}
		}

		// prepare_box gave these boxes their rules: no selector matches them
		if(m_tag == __tag_first_line_ || rare().m_is_first_letter_box)
		{
			if(!m_var_decls.empty()) m_style.restore_vars(m_var_decls.get());
			return;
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
				m_style.queue(m_hints, context_own);
			}

			if(usel_selector->is_media_valid() && container_queries_match(*usel_selector))
			{
				int apply = select(*usel_selector, false);

				if(apply & (select_match_first_letter | select_match_first_line))
				{
					// m_first_letter_rules and m_first_line_rules stay as they are
					usel_used = m_used_styles[used_index].m_used;
				}
				else if(apply != select_no_match)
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
									add_pseudo_rule(*el, *usel_selector);
								}

								usel_used = true;
							}
							else if(apply & select_match_with_before)
							{
								element::ptr el = get_element_before(*usel_selector->rule_style(), false);
								if(el)
								{
									add_pseudo_rule(*el, *usel_selector);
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
							add_pseudo_rule(*el, *usel_selector);
						}

						usel_used = true;
					}
					else if(apply & select_match_with_before)
					{
						element::ptr el = get_element_before(*usel_selector->rule_style(), false);
						if(el)
						{
							add_pseudo_rule(*el, *usel_selector);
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
			m_style.queue(m_hints, context_own);
		}
	}

	void html_tag::save_presentational_hints()
	{
		if(!m_style.empty())
		{
			m_hints = std::make_shared<style>(m_style);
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
			m_style.queue(m_hints, context_own);
		}
	}

	void html_tag::match_rules(const html::css& master, const html::css& page, const html::css& user)
	{
		reset_styles_self();

		html_tag* parts[2] = {};
		if(is_one_of(m_tag, _input_, _textarea_, _progress_, _meter_))
		{
			const element::ptr found[2] = {get_element_before(style(), false), get_element_after(style(), false)};
			for(size_t i = 0; i < 2; i++)
			{
				if(!found[i] || !is_field_part(found[i]->tag())) continue;

				parts[i] = found[i]->as_html_tag();
				parts[i]->m_style.clear();
				parts[i]->m_var_decls.clear();
			}
		}

		apply_stylesheet_self(master);
		apply_presentational_hints_self();
		for(html_tag* part : parts)
		{
			if(part) part->apply_presentational_hints_self();
		}

		apply_stylesheet_self(page);
		apply_stylesheet_self(user);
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
