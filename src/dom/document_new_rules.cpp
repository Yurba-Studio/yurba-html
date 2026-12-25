#include <chrono>
#include "html.h"
#include "document.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

namespace yurba::html
{
	// The rules, keyframes and font families added (or removed) since the last restyle, and the elements they reach.
	struct document::new_rules
	{
			using clock = std::chrono::steady_clock;

			// YURBA_HTML_LAYOUTLOG: the ones of 1 ms or more
			struct report
			{
					bool log = render_item::layout_log_on();
					clock::time_point start = log ? clock::now() : clock::time_point();
					clock::time_point walked_at;
					size_t walked = 0;
					size_t rules = 0;
					int scope = 0;
					std::string families;
					size_t matched = 0;

					~report()
					{
						if(!log) return;

						const double ms = std::chrono::duration<double, std::milli>(clock::now() - start).count();
						if(ms < 1) return;

						const double walk =
							walked_at == clock::time_point() ? 0 : std::chrono::duration<double, std::milli>(walked_at - start).count();
						char buf[192];
						snprintf(buf, sizeof(buf),
						         "new selectors %.1f ms: %zu rules (%s), walked %zu elements in %.1f, restyled %zu, families %.60s", ms,
						         rules, scope > 0 ? "one tree" : "document", walked, walk, matched, families.c_str());
						log_rebuild(buf, nullptr);
					}
			};

			// keyed by the last compound's id, else first class, else tag
			struct candidate
			{
					const css_selector* sel;
					std::vector<string_id> ancestors;
			};

			struct bucket
			{
					std::unordered_map<string_id, std::vector<candidate>> by_name;
					std::vector<candidate> any;
			};

			document& doc;
			report& rep;

			css_selector::vector selectors;
			std::vector<std::string> keyframes;
			std::vector<std::string> families;
			std::vector<int> regrouped;
			const bool shadow_trees;

			// A shadow tree's rules match only in that tree and on its host (:host): an element tries only the buckets of
			// its own scope and its shadow root's.
			bucket general; // unscoped
			std::unordered_map<int, bucket> scoped;

			// ::slotted() rules match only slotted light children (keyed by the rule's scope, since they match only
			// through a slot of that tree), ::part() rules only elements with a part attribute
			std::unordered_map<int, std::vector<candidate>> slotted;
			std::vector<candidate> parts;

			// :host and :host-context() match only the host, not elements in the tree
			std::unordered_map<int, std::vector<candidate>> hosts;

			css_ancestor_filter filter; // the names of the ancestors of the element being walked
			std::vector<element::ptr> matched;

			new_rules(document& d, report& r) : doc(d), rep(r), shadow_trees(d.has_shadow_trees()) {}

			void restyle();
			void index();
			bool uses_new_rules(const element::ptr& el) const;
			bool try_list(const std::vector<candidate>& list, const element::ptr& el) const;
			bool try_bucket(const bucket& b, const html_tag* tag, const element::ptr& el) const;
			void filter_names(const html_tag* tag, bool add);
			bool matches(const element::ptr& el, const html_tag* tag) const;
			void walk(const element::ptr& el);
			void find_matches();
			void take(const element::ptr& el, std::unordered_set<const element*>& seen);
			void take_regrouped();
			void first_fonts();
			void refresh_fonts();
	};

	void document::restyle_new_selectors()
	{
		restyle_reason_scope reason_scope(this, "restyle_new_selectors");
		style_source_scope src_scope("restyle_new_selectors");
		style_cache_scope cache(this);

		new_rules::report rep;
		new_rules(*this, rep).restyle();
	}

	void document::new_rules::restyle()
	{
		rep.rules = doc.m_new_selectors.size();
		selectors.swap(doc.m_new_selectors);
		keyframes.swap(doc.m_new_keyframes);
		families.swap(doc.m_new_font_families);

		if(rep.log)
		{
			for(const auto& f : families)
				rep.families += (rep.families.empty() ? "" : ",") + f;
		}

		regrouped.swap(doc.m_regrouped);
		std::erase(selectors, regroup_marker());

		// fonts are keyed by description, so a new @font-face wouldn't be noticed
		doc.retire_fonts(families);

		if(!doc.m_finalized || !doc.m_root) return;

		// YURBA_HTML_TEST_STALE_STYLES=1: the first rules added after the first styling restyle nothing, for check_styles'
		// test (regress/stale-styles.html)
		static bool test_stale = getenv("YURBA_HTML_TEST_STALE_STYLES") != nullptr;
		if(test_stale && !selectors.empty())
		{
			test_stale = false;
			return;
		}

		index();
		find_matches();
		if(!regrouped.empty()) take_regrouped();

		if(rep.log) rep.walked_at = clock::now();
		rep.matched = matched.size();
		if(matched.empty()) return;

		// Only deferred web fonts arrived before the first layout: matched rules are unchanged, so each user just
		// recomputes, parents first, with its text.
		static const bool font_rematch = getenv("YURBA_HTML_FONT_REMATCH") != nullptr;
		if(selectors.empty() && keyframes.empty() && regrouped.empty() && !doc.m_rendered && !font_rematch)
		{
			first_fonts();
			return;
		}

		if(selectors.empty() && keyframes.empty() && regrouped.empty() && !font_rematch)
		{
			refresh_fonts();
			return;
		}

		doc.update_media_lists(doc.m_media);

		// Re-match only the matched elements, in one pass: restyling each match's subtree recomputed nested elements
		// once per matched ancestor when a late sheet came (github: 37k computes for 2k elements).
		std::vector<element::ptr> batch;
		for(const auto& el : matched)
		{
			if(el->as_html_tag() && el->initialized())
				batch.push_back(el);
			else
				doc.restyle_element(el);
		}

		if(batch.size() == 1)
			doc.restyle_element(batch[0]);
		else if(!batch.empty())
			doc.restyle_targets(batch, nullptr);
	}

	// family names compare lowercase, with or without quotes
	bool document::new_rules::uses_new_rules(const element::ptr& el) const
	{
		for(const auto& anim : el->css().get_animations())
		{
			if(std::ranges::contains(keyframes, anim.name)) return true;
		}

		if(!families.empty())
		{
			std::string list = lowcase(el->css().get_font_family());
			for(const auto& family : families)
			{
				if(!family.empty() && list.contains(family)) return true;
			}
		}

		return false;
	}

	void document::new_rules::index()
	{
		for(const auto& sel : selectors)
		{
			candidate c{sel.get(), {}};
			string_id key = empty_id;

			// the first one decides, as in html_tag::select_scoped (m_cross_scope is set only after indexing)
			string_id cross = empty_id;
			const css_element_selector right = sel->right();
			for(const auto& attr : right.m_attrs)
			{
				if(attr.type == select_pseudo_element && (attr.name == _slotted_ || attr.name == _part_))
				{
					cross = attr.name;
					break;
				}
			}

			if(cross != empty_id)
			{
				(cross == _slotted_ ? slotted[sel->m_scope] : parts).push_back(std::move(c));
				continue;
			}

			if(shadow_trees && sel->m_scope > 0 &&
			   std::any_of(right.m_attrs.begin(), right.m_attrs.end(), [](const css_attribute_selector& a)
			               { return a.type == select_pseudo_class && (a.name == _host_ || a.name == _host_context_); }))
			{
				hosts[sel->m_scope].push_back(std::move(c));
				continue;
			}

			// ::slotted() and ::part() compounds belong to other elements
			if(!sel->m_cross_scope)
			{
				for(css_compound_ref cur = sel->chain();
				    cur.has_left() && (cur.combinator() == combinator_descendant || cur.combinator() == combinator_child); cur = cur.left())
				{
					const css_element_selector compound = cur.left().right();
					if(compound.m_tag != star_id) c.ancestors.push_back(compound.m_tag);

					for(const auto& attr : compound.m_attrs)
					{
						if(attr.type == select_id || attr.type == select_class) c.ancestors.push_back(attr.name);
					}
				}

				for(const auto& attr : right.m_attrs)
				{
					if(attr.type == select_id) key = attr.name;
				}

				if(key == empty_id)
				{
					for(const auto& attr : right.m_attrs)
					{
						if(attr.type == select_class)
						{
							key = attr.name;
							break;
						}
					}
				}

				if(key == empty_id && right.m_tag != star_id) key = right.m_tag;
			}

			bucket& b = shadow_trees && sel->m_scope >= 0 && !sel->m_cross_scope ? scoped[sel->m_scope] : general;
			(key == empty_id ? b.any : b.by_name[key]).push_back(std::move(c));
		}
	}

	bool document::new_rules::try_list(const std::vector<candidate>& list, const element::ptr& el) const
	{
		for(const auto& c : list)
		{
			if(!c.ancestors.empty() && !filter.may_have_all(c.ancestors)) continue;

			// pseudo-classes aside, as apply_stylesheet_self keeps rules: a state rule (:hover, :focus-within, :has())
			// the element doesn't match now must still be among its rules, since a state change looks only at those
			// (adobe.com: check_styles found 62 of 64 elements without such a rule)
			if(el->select(*c.sel, false) != select_no_match) return true;
		}

		return false;
	}

	bool document::new_rules::try_bucket(const bucket& b, const html_tag* tag, const element::ptr& el) const
	{
		if(try_list(b.any, el)) return true;
		if(b.by_name.empty()) return false;

		auto try_name = [&](string_id name)
		{
			auto it = b.by_name.find(name);
			return it != b.by_name.end() && try_list(it->second, el);
		};

		if(try_name(tag->tag()) || (tag->id() != empty_id && try_name(tag->id()))) return true;

		for(string_id cls : tag->classes())
		{
			if(try_name(cls)) return true;
		}

		return false;
	}

	void document::new_rules::filter_names(const html_tag* tag, bool add)
	{
		auto apply = [&](string_id id)
		{
			if(add)
				filter.add(id);
			else
				filter.remove(id);
		};

		apply(tag->tag());
		if(tag->id() != empty_id) apply(tag->id());
		for(string_id cls : tag->classes())
			apply(cls);
	}

	bool document::new_rules::matches(const element::ptr& el, const html_tag* tag) const
	{
		if(!tag)
			return std::any_of(selectors.begin(), selectors.end(),
			                   [&](const auto& sel) { return el->select(*sel, true) != select_no_match; });

		auto try_slotted = [&]
		{
			element::ptr slot = el->parent();
			if(!slot || slot->tag() != _slot_) return false;

			bool found = false;
			doc.for_rule_scopes(doc.scope_class(slot->tree_scope()),
			                    [&](int s)
			                    {
									auto it = slotted.find(s);
									found = found || (it != slotted.end() && try_list(it->second, el));
								});
			return found;
		};

		bool hit = try_bucket(general, tag, el) || (!slotted.empty() && el->is_slotted() && try_slotted()) ||
		           (!parts.empty() && el->get_attr("part") && try_list(parts, el));

		if(!hit && !scoped.empty())
		{
			auto try_scopes = [&](int cls)
			{
				doc.for_rule_scopes(cls,
				                    [&](int s)
				                    {
										auto it = hit ? scoped.end() : scoped.find(s);
										hit = hit || (it != scoped.end() && try_bucket(it->second, tag, el));
									});
			};

			const int own = doc.scope_class(el->tree_scope());
			try_scopes(own);

			const int shadow = el->shadow_scope() != 0 ? doc.scope_class(el->shadow_scope()) : 0;
			if(!hit && shadow != 0 && shadow != own) try_scopes(shadow);
		}

		if(!hit && !hosts.empty() && el->shadow_scope() != 0)
		{
			doc.for_rule_scopes(doc.scope_class(el->shadow_scope()),
			                    [&](int s)
			                    {
									auto it = hit ? hosts.end() : hosts.find(s);
									hit = hit || (it != hosts.end() && try_list(it->second, el));
								});
		}

		return hit;
	}

	void document::new_rules::walk(const element::ptr& el)
	{
		if(el->is_text() || el->is_comment()) return;

		rep.walked++;

		if(uses_new_rules(el))
		{
			matched.push_back(el);
			for(const auto& child : el->children())
				walk(child);
			return;
		}

		const html_tag* tag = el->as_html_tag();
		if(matches(el, tag)) matched.push_back(el);

		if(tag) filter_names(tag, true);
		for(const auto& child : el->children())
		{
			walk(child);
		}

		if(tag) filter_names(tag, false);
	}

	void document::new_rules::find_matches()
	{
		// all rules from one shadow tree: they match only in its host's subtree (the tree, :host, ::slotted()
		// children, ::part() of nested trees), so the rest of the document isn't walked
		int only_scope = 0;
		for(const auto& sel : selectors)
		{
			if(sel->m_scope <= 0 || (only_scope != 0 && only_scope != sel->m_scope))
			{
				only_scope = -1;
				break;
			}

			only_scope = sel->m_scope;
		}

		const bool rules_changed = !selectors.empty() || !keyframes.empty() || !families.empty();
		element::ptr host = only_scope > 0 && keyframes.empty() && families.empty() ? doc.shadow_host(only_scope) : nullptr;
		rep.scope = only_scope;

		if(host)
		{
			element::ptr top = host;
			while(top->parent())
				top = top->parent();

			if(top != doc.m_root) host = nullptr; // not in the document: walk everything
		}

		if(!rules_changed) return; // only trees that changed scope groups

		if(host)
		{
			// ancestors' names, for rules like :host-context(.dark) span
			for(auto p = host->parent(); p; p = p->parent())
			{
				if(const html_tag* tag = p->as_html_tag()) filter_names(tag, true);
			}

			walk(host);
		}
		else
		{
			walk(doc.m_root);
		}
	}

	void document::new_rules::take(const element::ptr& el, std::unordered_set<const element*>& seen)
	{
		if(el->is_text() || el->is_comment()) return;
		if(seen.insert(el.get()).second) matched.push_back(el);

		for(const auto& child : el->children())
			take(child, seen);
	}

	// a tree that changed groups has different rules: restyle its host, the tree, its light children (::slotted())
	// and nested trees (::part())
	void document::new_rules::take_regrouped()
	{
		std::unordered_set<const element*> seen;
		for(const auto& el : matched)
			seen.insert(el.get());

		for(int scope : regrouped)
		{
			element::ptr tree_host = doc.shadow_host(scope);
			element::ptr top = tree_host;
			while(top && top->parent())
				top = top->parent();

			if(tree_host && top == doc.m_root) take(tree_host, seen);
		}
	}

	// the users of the new families take their fonts before the first layout
	void document::new_rules::first_fonts()
	{
		style_cache_scope fonts_cache(&doc);
		for(const auto& el : matched)
		{
			auto tag = el->as_html_tag();
			if(!tag || !tag->initialized() || !tag->m_styles_computed) continue;

			if(!tag->m_var_decls.empty()) tag->m_style.restore_vars(tag->m_var_decls.get());
			tag->compute_styles(false);

			for(const auto& child : tag->children())
			{
				if(!child->as_html_tag()) child->compute_styles(false);
			}
		}

		doc.m_layout_dirty = true;
	}

	// Only new faces of families in use (a web font loaded, an @font-face added): the matched rules and computed
	// values stay, so each user takes its font again and its text is laid out again, as Chrome does without a
	// style recalc. YouTube adds Roboto faces while it runs; each one re-matched 5000 elements (100 ms).
	void document::new_rules::refresh_fonts()
	{
		doc.clear_style_cache();
		doc.clear_anonymous_styles();
		for(const auto& el : matched)
		{
			auto tag = el->as_html_tag();
			if(!tag || !tag->initialized() || !tag->m_styles_computed) continue;

			// in place: elements that share the style object have the same font description
			auto& css = const_cast<css_properties&>(tag->css());
			css.refresh_font(&doc);
			if(css.get_text_decorations())
			{
				const auto parent = el->parent();
				css.refresh_text_decorations(&doc, parent ? &parent->css() : nullptr);
			}

			el->m_text_css.reset();

			auto dirty = [](const std::shared_ptr<render_item>& ri)
			{
				ri->note_restyled();
				ri->mark_layout_dirty();
				return true;
			};

			el->run_on_renderers(dirty);
			refresh_anonymous_boxes(el);

			for(const auto& child : el->children())
			{
				if(child->as_html_tag()) continue;

				child->compute_styles(false);
				child->run_on_renderers(dirty);
			}
		}

		doc.m_layout_dirty = true;
	}
} // namespace yurba::html
