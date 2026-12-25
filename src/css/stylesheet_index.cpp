#include "html.h"
#include "attr_key.h"
#include "stylesheet.h"

namespace yurba::html
{
	namespace
	{
		struct index_key
		{
				selector_key_kind kind = key_other;
				string_id name = empty_id;
		};

		index_key compound_key(const css_element_selector& compound, int depth = 0)
		{
			for(const auto& attr : compound.m_attrs)
			{
				if(attr.type == select_id) return {key_id, attr.name};
			}

			for(const auto& attr : compound.m_attrs)
			{
				if(attr.type == select_class) return {key_class, attr.name};
			}

			if(compound.m_tag != star_id) return {key_tag, compound.m_tag};

			index_key best;
			for(const auto& attr : compound.m_attrs)
			{
				index_key key;
				if(attr.type == select_attr)
				{
					key = {key_attr, attr.name};
				}
				else if(attr.type == select_pseudo_class)
				{
					if(attr.name == _root_)
						key.kind = key_root;
					else if(attr.name == _host_ || attr.name == _host_context_)
						key.kind = key_host;
					else if(attr.name == _is_ || attr.name == _where_)
					{
						if(attr.selector_list().empty())
							key.kind = key_never;
						else if(attr.selector_list().size() == 1 && !attr.selector_list()[0]->has_left() && depth < 4)
						{
							key = compound_key(attr.selector_list()[0]->right(), depth + 1);
						}
					}
				}

				if(key.kind < best.kind) best = key;
			}

			return best;
		}
	} // namespace

	size_t css::unindexed() const
	{
		ensure_index();

		size_t n = 0;
		for(const auto& sel : m_selectors)
		{
			if(!sel->m_indexed) n++;
		}

		return n;
	}

	size_t css::index_bytes() const
	{
		auto list = [](const selector_list& l)
		{
			return l.capacity() * sizeof(const css_selector*);
		};

		auto lists = [&](const id_map<selector_list>& m)
		{
			size_t n = m.bytes();
			for(const auto& [name, l] : m)
				n += list(l);

			return n;
		};

		size_t n = list(m_index.slotted) + list(m_index.part);
		for(const auto& [scope, s] : m_index.scopes)
		{
			n += sizeof(s) + lists(s.by_id) + lists(s.by_class) + lists(s.by_tag) + lists(s.by_attr) + list(s.root) + list(s.host) +
			     list(s.other);
		}

		for(int i = 0; i < 3; i++)
		{
			n += m_index.self_names[i].bytes() + m_index.other_names[i].bytes() + m_index.has_names[i].bytes() +
			     m_index.has_sibling_names[i].bytes() + m_index.invalidations[i].bytes();

			for(const auto& [name, set] : m_index.invalidations[i])
				n += set.keys.bytes();
		}

		return n;
	}

	void css::build_index() const
	{
		m_index = selector_index();
		m_unindexed.clear();

		for(const auto& sel : m_selectors)
		{
			sel->m_indexed = false;
			index_selector(sel.get());
		}

		m_index.valid = true;
		m_index.pending = false;
	}

	// adds new selectors to their lists; lists merged per element must stay in m_selectors order
	void css::ensure_index() const
	{
		if(!m_index.valid)
		{
			build_index();
			return;
		}

		if(!m_index.pending) return;

		m_index.pending = false;
		auto added = std::move(m_unindexed);
		m_unindexed.clear();
		for(const auto& sel : added)
		{
			// still in m_selectors, i.e. not removed before indexing
			const size_t pos = static_cast<size_t>(sel->m_pos);
			if(!sel->m_indexed && pos < m_selectors.size() && m_selectors[pos] == sel) index_selector(sel.get());
		}

		auto by_pos = [](const css_selector* a, const css_selector* b)
		{
			return a->m_pos < b->m_pos;
		};

		for(auto& [scope, b] : m_index.scopes)
		{
			if(b.sorted) continue;

			std::sort(b.root.begin(), b.root.end(), by_pos);
			std::sort(b.host.begin(), b.host.end(), by_pos);
			std::sort(b.other.begin(), b.other.end(), by_pos);
			b.sorted = true;
		}

		if(!m_index.cross_sorted)
		{
			std::sort(m_index.slotted.begin(), m_index.slotted.end(), by_pos);
			std::sort(m_index.part.begin(), m_index.part.end(), by_pos);
			m_index.cross_sorted = true;
		}
	}

	void css::index_selector(css_selector* sel) const
	{
		sel->m_indexed = true;
		const bool append = m_index.valid; // incremental: lists may lose their order
		const css_element_selector right = sel->right();

		// the first one decides, as in html_tag::select_scoped
		string_id cross = empty_id;
		for(const auto& attr : right.m_attrs)
		{
			if(attr.type == select_pseudo_element && (attr.name == _slotted_ || attr.name == _part_))
			{
				cross = attr.name;
				break;
			}
		}

		sel->m_cross_scope = cross != empty_id;
		if(cross != empty_id)
		{
			index_cross_scope(sel, right, cross);
			return;
		}

		index_key key = compound_key(right);
		auto& b = m_index.scopes[sel->m_scope];

		switch(key.kind)
		{
		case key_never:
			break;

		case key_id:
			b.by_id[key.name].push_back(sel);
			break;

		case key_class:
			b.by_class[key.name].push_back(sel);
			break;

		case key_tag:
			b.by_tag[key.name].push_back(sel);
			break;

		case key_attr:
			b.by_attr[key.name].push_back(sel);
			break;

		case key_root:
			b.root.push_back(sel);
			if(append) b.sorted = false;
			break;

		case key_host:
			b.host.push_back(sel);
			if(append) b.sorted = false;
			break;

		default:
			b.other.push_back(sel);
			if(append) b.sorted = false;
			break;
		}

		index_compound(right, true, invalidation_target());

		// with only child combinators, a generic subject is at most a few levels down
		int child_depth = 0;
		bool unbounded = false;
		for(css_compound_ref cur = sel->chain(); cur.has_left(); cur = cur.left())
		{
			const css_combinator combinator = cur.combinator();
			if(combinator == combinator_child)
				child_depth++;
			else
				unbounded = true;

			invalidation_target target;
			target.record = key.kind != key_never;
			target.whole = key.kind == key_other;
			target.siblings = combinator == combinator_adjacent_sibling || combinator == combinator_general_sibling;
			target.key = selector_key(key.kind, key.name);
			target.depth = unbounded ? 0 : child_depth;

			index_compound(cur.left().right(), false, target);
		}

		note_ancestor_names(sel);
	}

	// a ::slotted() or ::part() selector
	void css::index_cross_scope(css_selector* sel, const css_element_selector& right, string_id cross) const
	{
		// the compound's names are the slot's or the host's
		(cross == _slotted_ ? m_index.slotted : m_index.part).push_back(sel);
		if(m_index.valid) m_index.cross_sorted = false; // incremental: the lists may lose their order

		invalidation_target whole;
		whole.record = whole.whole = true;

		// ::slotted(): the argument is the element's own compound; the slot's and ancestors' names only affect the
		// slotted elements below them
		invalidation_target slots;
		slots.record = slots.slotted = true;

		const bool slotted_rule = cross == _slotted_;
		index_compound(right, false, slotted_rule ? slots : whole);
		for(const auto& attr : right.m_attrs)
		{
			if(attr.selector_list().empty()) continue;

			if(slotted_rule && attr.name == _slotted_)
				index_compound(attr.selector_list()[0]->right(), true, invalidation_target());
			else
				index_compound(attr.selector_list()[0]->right(), true, whole);
		}

		for(css_compound_ref left = sel->chain().left(); left; left = left.left())
		{
			index_compound(left.right(), false, slotted_rule ? slots : whole);
		}

		sel->m_ancestor_names.reset();
	}

	void css::note_ancestor_names(css_selector* sel)
	{
		if(sel->m_names_known) return;

		sel->m_names_known = true;

		css_bloom names;
		std::vector<string_id> ids;
		auto add_name = [&](string_id id)
		{
			names.add(id);
			if(ids.size() < 16 && !std::ranges::contains(ids, id)) ids.push_back(id);
		};

		// the left side of every descendant or child combinator is an ancestor of the subject, even past sibling
		// combinators (in ".prose h2 + *", .prose is an ancestor too)
		for(css_compound_ref cur = sel->chain(); cur.has_left(); cur = cur.left())
		{
			if(cur.combinator() != combinator_descendant && cur.combinator() != combinator_child) continue;

			const css_element_selector compound = cur.left().right();
			if(compound.m_tag != star_id) add_name(compound.m_tag);

			for(const auto& attr : compound.m_attrs)
			{
				if(attr.type == select_id || attr.type == select_class) add_name(attr.name);
			}
		}

		if(names.empty())
			sel->m_ancestor_names.reset();
		else
			sel->m_ancestor_names = css_names_ptr(new css_ancestor_names{names, std::move(ids)});
	}

	void css::record_invalidation(int kind, string_id name, const invalidation_target& target) const
	{
		if(!target.record) return;

		auto& set = m_index.invalidations[kind][name];

		// :is(.x .a) + b: .x is above the sibling, so what is below it is restyled too
		if(target.nested_left)
		{
			set.whole = true;
			set.whole_depth = 0;
			set.siblings = set.siblings || target.siblings;
			set.slotted = set.slotted || target.slotted;
		}
		else if(target.siblings)
		{
			if(target.whole)
				set.siblings = true;
			else
				set.sibling_keys.insert(target.key);
		}
		else if(target.slotted)
			set.slotted = true;
		else if(target.whole)
		{
			set.whole = true;
			set.whole_depth = set.whole_depth == -1                         ? target.depth
			                  : (set.whole_depth == 0 || target.depth == 0) ? 0
			                                                                : std::max(set.whole_depth, target.depth);
		}
		else if(!set.whole || set.whole_depth > 0)
			set.keys.insert(target.key);
	}

	void css::index_compound(const css_element_selector& compound, bool self, const invalidation_target& target) const
	{
		auto& names = self ? m_index.self_names : m_index.other_names;
		auto add = [&](int kind, string_id name)
		{
			// inside :has() a name affects its subjects, ancestors or earlier siblings, restyled through the :has() names
			// (document::names_changed -> m_pending_structure), not the changed element's whole subtree
			if(m_index.indexing_has)
			{
				m_index.has_names[kind].insert(name);
				if(m_index.indexing_has_sibling) m_index.has_sibling_names[kind].insert(name);
				return;
			}

			names[kind].insert(name);
			record_invalidation(kind, name, target);
		};

		// nested selectors don't follow the outer combinators, so restyle the whole subtree
		invalidation_target whole_target = target;
		whole_target.record = true;
		whole_target.whole = true;
		whole_target.depth = 0;

		for(const auto& attr : compound.m_attrs)
		{
			switch(attr.type)
			{
			case select_class:
				add(0, attr.name);
				break;

			case select_id:
				add(1, attr.name);
				break;

			case select_attr:
				add(2, attr.name);
				break;

			case select_pseudo_element:
				// the fill of a <meter> matches the pseudo-element of its zone (el_meter::zone)
				if(attr.name == __webkit_meter_optimum_value_ || attr.name == __webkit_meter_suboptimum_value_ ||
				   attr.name == __webkit_meter_even_less_good_value_)
				{
					for(const char* name : {"value", "min", "max", "low", "high", "optimum"})
						add(2, _id(name));
				}

				break;

			case select_pseudo_class:
			{
				// as ":name" for document::pseudo_class_changed
				if(attr.selector_list().empty()) add(2, _id(":" + _s(attr.name)));

				static const std::pair<string_id, const char*> states[] = {
					{_checked_, "checked"},    {_checked_, "selected"},    {_disabled_, "disabled"},  {_enabled_, "disabled"},
					{_link_, "href"},          {_any_link_, "href"},       {_required_, "required"},  {_optional_, "required"},
					{_read_only_, "readonly"}, {_read_write_, "readonly"}, {_indeterminate_, "value"}};

				for(const auto& state : states)
				{
					if(attr.name == state.first) add(2, _id(state.second));
				}

				// a lone compound in :is(), :where() or :not() is the element itself
				bool same = attr.name == _is_ || attr.name == _where_ || attr.name == _not_;
				bool saved_has = m_index.indexing_has;
				if(attr.name == _has_) m_index.indexing_has = true;

				struct restore_has
				{
						bool& flag;
						bool value;

						~restore_has() { flag = value; }
				} restore{m_index.indexing_has, saved_has};

				for(const auto& nested : attr.selector_list())
				{
					invalidation_target nested_target = whole_target;
					if(same && !nested->has_left())
					{
						index_compound(nested->right(), self, target);
						continue;
					}

					bool via_sibling = false;
					for(css_compound_ref sel = nested->chain(); sel; sel = sel.left())
					{
						bool saved_sibling = m_index.indexing_has_sibling;
						m_index.indexing_has_sibling = saved_sibling || via_sibling;
						index_compound(sel.right(), false, nested_target);
						m_index.indexing_has_sibling = saved_sibling;
						via_sibling = sel.combinator() == combinator_adjacent_sibling || sel.combinator() == combinator_general_sibling;
						nested_target.nested_left = true;
						nested_target.siblings = nested_target.siblings || via_sibling;
					}
				}
			}

			break;

			default:
				break;
			}
		}
	}

	int css::used_in_has(attr_select_type type, string_id name) const
	{
		ensure_index();
		int kind = type == select_class ? 0 : type == select_id ? 1 : 2;

		if(m_index.has_sibling_names[kind].contains(name)) return 2;

		return m_index.has_names[kind].contains(name) ? 1 : 0;
	}

	int css::dependency(attr_select_type type, string_id name) const
	{
		ensure_index();
		int kind = type == select_class ? 0 : type == select_id ? 1 : 2;

		if(m_index.other_names[kind].contains(name)) return 2;
		if(m_index.self_names[kind].contains(name)) return 1;

		return 0;
	}

	void css::invalidation_of(attr_select_type type, string_id name, invalidation_set& out) const
	{
		ensure_index();
		int kind = type == select_class ? 0 : type == select_id ? 1 : 2;

		if(m_index.self_names[kind].contains(name)) out.self = true;

		auto it = m_index.invalidations[kind].find(name);

		auto merge_whole = [&](int depth)
		{
			out.whole = true;
			out.whole_depth = out.whole_depth == -1 ? depth : (out.whole_depth == 0 || depth == 0) ? 0 : std::max(out.whole_depth, depth);
		};

		if(it == m_index.invalidations[kind].end())
		{
			if(m_index.other_names[kind].contains(name)) merge_whole(0);
			return;
		}

		const auto& set = it->second;
		if(set.whole) merge_whole(set.whole_depth == -1 ? 0 : set.whole_depth);
		if(set.siblings) out.siblings = true;
		out.sibling_keys.insert(set.sibling_keys.begin(), set.sibling_keys.end());
		if(set.slotted) out.slotted = true;
		if(!out.whole || out.whole_depth > 0) out.keys.insert(set.keys.begin(), set.keys.end());
	}

	void css::candidates(string_id id, std::span<const string_id> classes, string_id tag, const string_map& attrs, bool is_root,
	                     const std::vector<int>& scopes, const std::vector<int>& host_scopes, bool slotted, std::vector<int>& out) const
	{
		ensure_index();
		out.clear();

		// the long "other" lists are the same for every element of a scope: merge, don't sort
		thread_local std::vector<int> named;
		thread_local std::vector<int> merged;
		named.clear();

		auto add_list = [&](const selector_list& list)
		{
			for(const css_selector* s : list)
				named.push_back(s->m_pos);
		};

		auto add = [&](const id_map<selector_list>& map, string_id key)
		{
			auto it = map.find(key);
			if(it != map.end()) add_list(it->second);
		};

		auto merge_in = [&](const selector_list& list)
		{
			if(list.empty()) return;

			merged.resize(out.size() + list.size());
			auto o = merged.begin();
			auto a = out.begin();
			auto b = list.begin();

			while(a != out.end() && b != list.end())
			{
				if((*b)->m_pos < *a)
					*o++ = (*b++)->m_pos;
				else
					*o++ = *a++;
			}

			o = std::copy(a, out.end(), o);
			for(; b != list.end(); ++b)
				*o++ = (*b)->m_pos;

			out.swap(merged);
		};

		// its tree's rules, the all-tree ones (-1) and, for a host, its shadow tree's :host rules
		auto from_scope = [&](const scope_index& b)
		{
			if(id != empty_id) add(b.by_id, id);

			for(size_t i = 0; i < classes.size(); i++)
			{
				// a class can repeat in the attribute
				if(std::find(classes.begin(), classes.begin() + i, classes[i]) == classes.begin() + i)
				{
					add(b.by_class, classes[i]);
				}
			}

			add(b.by_tag, tag);
			if(!b.by_attr.empty())
			{
				std::string buf;
				for(const auto& attr : attrs)
				{
					if(!attr_key::encoded(attr.first))
					{
						add(b.by_attr, _id(attr.first));
						continue;
					}

					const std::string_view name = attr_key::style_name(attr.first, buf);
					if(!name.empty()) add(b.by_attr, _id(std::string(name)));

					// [*|href]
					const std::string_view local = attr_key::local(attr.first);
					if(local != name && !attrs.contains(local)) add(b.by_attr, _id(std::string(local)));
				}
			}

			if(is_root) add_list(b.root);
		};

		thread_local std::vector<const selector_list*> others;
		others.clear();

		if(scopes.size() == 1 && scopes[0] == -2)
		{
			// no shadow trees: scopes aren't checked (an unscoped page has only scope 0)
			for(auto& [s, b] : m_index.scopes)
			{
				from_scope(b);
				if(!host_scopes.empty()) add_list(b.host);
				others.push_back(&b.other);
			}
		}
		else
		{
			// look up, don't scan: there's a scope per component
			auto from = [&](int s)
			{
				auto it = m_index.scopes.find(s);
				if(it == m_index.scopes.end()) return;

				from_scope(it->second);
				others.push_back(&it->second.other);
			};

			for(int s : scopes)
				from(s);

			if(!std::ranges::contains(scopes, -1)) from(-1);

			for(int s : host_scopes)
			{
				auto it = m_index.scopes.find(s);
				if(it != m_index.scopes.end()) add_list(it->second.host);
			}
		}

		// each selector is in one list, so sorting restores stylesheet order
		std::sort(named.begin(), named.end());
		out.assign(named.begin(), named.end());

		for(const selector_list* list : others)
			merge_in(*list);

		if(slotted) merge_in(m_index.slotted);
		if(!m_index.part.empty() && attrs.contains("part")) merge_in(m_index.part);
	}
} // namespace yurba::html
