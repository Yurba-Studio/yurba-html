#include "html.h"
#include "stylesheet.h"
#include <algorithm>
#include <set>
#include <unordered_set>

namespace yurba::html
{
	void css::note_pseudo_transition(const css_selector& selector)
	{
		const bool pseudo =
			std::ranges::any_of(selector.right().m_attrs, [](const css_attribute_selector& attr)
		                        { return attr.type == select_pseudo_element && (attr.name == _before_ || attr.name == _after_); });
		const rule_source* source = pseudo ? selector.source_ptr() : nullptr;
		if(!source) return;

		// in the text: the declarations are parsed when the rule first matches
		static constexpr std::string_view name = "transition";
		m_pseudo_transitions = !std::ranges::search(source->packed, name, [](char a, char b) { return (a | 0x20) == b; }).empty();
	}

	void css::remove_sheet(int sheet, css_selector::vector& removed)
	{
		bool layers = false;
		for(auto it = m_layers.begin(); it != m_layers.end();)
		{
			if(it->second.decl.erase(sheet))
			{
				layers = true;
				if(it->second.decl.empty())
				{
					it = m_layers.erase(it);
					continue;
				}
			}

			++it;
		}

		if(layers) rank_layers();

		size_t kept_sorted = m_sorted;
		for(size_t i = 0; i < m_sorted && i < m_selectors.size(); i++)
		{
			if(m_selectors[i]->m_sheet == sheet) kept_sorted--;
		}

		auto end = std::stable_partition(m_selectors.begin(), m_selectors.end(),
		                                 [sheet](const css_selector::ptr& s) { return s->m_sheet != sheet; });
		if(end == m_selectors.end()) return;

		size_t first_removed = removed.size();
		removed.insert(removed.end(), end, m_selectors.end());
		m_selectors.erase(end, m_selectors.end());

		// the others keep their order, so the index only drops the sheet's entries instead of a full rebuild; the name
		// sets keep them, which only over-invalidates
		if(layers) m_index.valid = false;
		if(m_index.valid) drop_from_index(removed, first_removed);

		for(size_t i = 0; i < m_selectors.size(); i++)
			m_selectors[i]->m_pos = static_cast<int>(i);

		m_sorted = kept_sorted;
		m_version = m_removal_version = next_version();
	}

	void css::drop_from_index(const css_selector::vector& removed, size_t first_removed)
	{
		std::unordered_set<const css_selector*> gone;
		std::set<int> scopes;
		bool cross = false;
		for(size_t i = first_removed; i < removed.size(); i++)
		{
			if(!removed[i]->m_indexed) continue;

			gone.insert(removed[i].get());
			if(removed[i]->m_cross_scope)
				cross = true;
			else
				scopes.insert(removed[i]->m_scope);

			removed[i]->m_indexed = false;
		}

		auto drop = [&](selector_list& list)
		{
			std::erase_if(list, [&](const css_selector* s) { return gone.contains(s); });
		};

		auto drop_map = [&](id_map<selector_list>& map)
		{
			map.erase_if(
				[&](id_map<selector_list>::value_type& entry)
				{
					drop(entry.second);
					return entry.second.empty();
				});
		};

		if(cross)
		{
			drop(m_index.slotted);
			drop(m_index.part);
		}

		for(int scope : scopes)
		{
			auto it = m_index.scopes.find(scope);
			if(it == m_index.scopes.end()) continue;

			auto& b = it->second;
			drop_map(b.by_id);
			drop_map(b.by_class);
			drop_map(b.by_tag);
			drop_map(b.by_attr);
			drop(b.root);
			drop(b.host);
			drop(b.other);

			if(b.by_id.empty() && b.by_class.empty() && b.by_tag.empty() && b.by_attr.empty() && b.root.empty() && b.host.empty() &&
			   b.other.empty())
			{
				m_index.scopes.erase(it);
			}
		}
	}

	void css::add_copies(const css_selector::vector& originals, int scope, int sheet, css_selector::vector& added)
	{
		for(const auto& original : originals)
		{
			auto copy = std::make_shared<css_selector>(*original);
			copy->m_scope = scope;
			copy->m_sheet = sheet;
			copy->m_cross_scope = false;
			copy->m_share_scanned = false;

			add_selector(copy);
			added.push_back(copy);
		}
	}

	bool css::clone_selectors(const css_selector::vector& from, document_container* container, css_selector::vector& out)
	{
		std::unordered_map<const css_rule_info*, std::shared_ptr<const css_rule_info>> infos;
		std::unordered_map<const media_query_list_list*, media_query_list_list::ptr> medias;
		out.reserve(out.size() + from.size());

		for(const auto& sel : from)
		{
			auto copy = std::make_shared<css_selector>(*sel);
			if(sel->m_rule)
			{
				auto& info = infos[sel->m_rule.get()];
				if(!info)
				{
					const css_rule_info& from_rule = *sel->m_rule;
					auto fresh = std::make_shared<css_rule_info>();
					fresh->containers = from_rule.containers;
					if(from_rule.media)
					{
						// which queries match is the document's own (m_is_used)
						auto& media = medias[from_rule.media.get()];
						if(!media) media = std::make_shared<media_query_list_list>(*from_rule.media);
						fresh->media = media;
					}

					fresh->source = from_rule.source;
					fresh->decls.init(&fresh->source, container, from_rule.decls.rank());
					info = std::move(fresh);
				}

				copy->m_rule = info;
			}

			copy->m_share_scanned = false;

			// once for a cached sheet, whose copies share them (a ::slotted() or ::part() selector has none; indexing
			// drops them)
			note_ancestor_names(copy.get());
			out.push_back(std::move(copy));
		}

		return true;
	}

	void css::replace_rule_selectors(const rule_source* src, int sheet, const css_selector::vector& fresh, css_selector::vector& removed)
	{
		auto of_rule = [src, sheet](const css_selector::ptr& s)
		{
			return s->source_ptr() == src && s->m_sheet == sheet;
		};

		int order = -1;
		for(const auto& sel : m_selectors)
		{
			if(of_rule(sel) && (order < 0 || sel->m_order < order)) order = sel->m_order;
		}

		auto end = std::stable_partition(m_selectors.begin(), m_selectors.end(), [&](const css_selector::ptr& s) { return !of_rule(s); });
		removed.insert(removed.end(), end, m_selectors.end());
		m_selectors.erase(end, m_selectors.end());

		m_version = m_removal_version = next_version();

		for(const auto& sel : fresh)
		{
			add_selector(sel);
			if(order >= 0) sel->m_order = order;
		}

		// the rule keeps its old place: full sort and index
		m_sorted = 0;
		m_index.valid = false;
		sort_selectors();
	}

	void css::renumber(const std::vector<std::vector<css_selector*>>& blocks)
	{
		for(const auto& block : blocks)
		{
			for(css_selector* sel : block)
				sel->m_order = m_next_order++;
		}

		m_sorted = 0;
		m_index.valid = false;
		m_version = next_version();
	}

	void css::place_after(int after, const css_selector::vector& fresh)
	{
		if(fresh.empty()) return;

		std::unordered_set<const css_selector*> mine;
		for(const auto& sel : fresh)
			mine.insert(sel.get());

		const bool later =
			std::ranges::any_of(m_selectors, [&](const css_selector::ptr& s) { return !mine.contains(s.get()) && s->m_order > after; });
		if(!later) return;

		std::vector<css_selector*> moved;
		for(const auto& sel : fresh)
			moved.push_back(sel.get());

		std::stable_sort(moved.begin(), moved.end(), [](const css_selector* a, const css_selector* b) { return a->m_order < b->m_order; });

		const int k = static_cast<int>(moved.size());
		int top = after + k;

		// the others keep their relative order, so the sorted part of m_selectors stays sorted
		for(const auto& sel : m_selectors)
		{
			if(mine.contains(sel.get()) || sel->m_order <= after) continue;

			sel->m_order += k;
			top = std::max(top, sel->m_order);
		}

		bool in_sorted = false;
		for(int i = 0; i < k; i++)
		{
			moved[i]->m_order = after + 1 + i;
			if(static_cast<size_t>(moved[i]->m_pos) < m_sorted) in_sorted = true;
		}

		if(in_sorted) m_sorted = 0;
		m_next_order = std::max(m_next_order, top + 1);
		m_version = next_version();
	}

	void css::sort_selectors()
	{
		auto less = [](const css_selector::ptr& v1, const css_selector::ptr& v2)
		{
			return (*v1) < (*v2);
		};

		if(!m_layers.empty() || !m_layer_rank.empty())
		{
			// layer ranks can move selectors already in place
			rank_layers();
			m_sorted = 0;
			m_index.valid = false;
		}

		if(m_sorted < m_selectors.size())
		{
			auto mid = m_selectors.begin() + static_cast<std::ptrdiff_t>(m_sorted);
			std::sort(mid, m_selectors.end(), less);
			std::inplace_merge(m_selectors.begin(), mid, m_selectors.end(), less);
			m_sorted = m_selectors.size();
		}

		// the merge keeps the indexed selectors' relative order, so their lists stay ascending
		for(size_t i = 0; i < m_selectors.size(); i++)
			m_selectors[i]->m_pos = static_cast<int>(i);

		m_version = next_version();
	}
} // namespace yurba::html
