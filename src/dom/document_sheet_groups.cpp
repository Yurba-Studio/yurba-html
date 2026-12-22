#include <climits>
#include <queue>
#include "document.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "html_tag.h"
#include "document_internal.h"

namespace yurba::html
{
	const document::shared_sheet* document::find_shared_sheet(const std::string& text, const std::string& baseurl,
	                                                          const std::string& media) const
	{
		auto range = m_shared_sheets.equal_range(std::hash<std::string>()(text));
		for(auto it = range.first; it != range.second; ++it)
		{
			const shared_sheet& s = it->second;
			if(s.text == text && s.baseurl == baseurl && s.media == media) return &s;
		}

		return nullptr;
	}

	// The group's selectors are copies of its key's last sheet's rules with its scope and sheet ids; the earlier sheets'
	// are its base group's, made first, so its copies come after them in the cascade (group_for registers the key).
	int document::new_group(const std::vector<const shared_sheet*>& key)
	{
		const int base = key.size() > 1 ? group_for(std::vector<const shared_sheet*>(key.begin(), key.end() - 1)) : 0;

		if(key.empty()) return new_group_on(base);

		static const bool no_borrow = getenv("YURBA_HTML_NO_GROUP_BORROW") != nullptr;
		if(auto home = m_sheet_home.find(key.back()); !no_borrow && home != m_sheet_home.end() && borrow_order(home->second, base))
		{
			return new_group_on(base, home->second);
		}

		const int id = new_group_on(base);
		const int sheet = new_sheet_id();

		css_selector::vector added;
		m_styles.add_copies(key.back()->selectors, id, sheet, added);

		m_groups[id].sheets.push_back(sheet);
		m_sheet_home.emplace(key.back(), id);
		m_styles.sort_selectors();
		return id;
	}

	int document::new_group_on(int base, int borrowed)
	{
		const int id = scope_group_base + m_next_group++;
		{
			scope_group& g = m_groups[id];
			g.base = base;
			g.borrowed = borrowed;
		}

		if(base) m_groups[base].derived++;
		if(borrowed) m_groups[borrowed].derived++;

		std::vector<int> chain{borrowed ? borrowed : id};
		if(const std::vector<int>* below = base ? group_chain(base) : nullptr) chain.insert(chain.end(), below->begin(), below->end());

		const size_t at = (size_t) (id - scope_group_base);
		if(m_group_chains.size() <= at) m_group_chains.resize(at + 1);
		m_group_chains[at] = std::move(chain);

		return id;
	}

	// Can a group on base borrow home's selectors? They must come after the selectors of base's chain in the cascade.
	// If they don't, the groups' selectors get new orders: a topological order of the chains (each chain's later
	// scopes, its bases, first), the old order between scopes where the chains leave it open. false if the chains
	// can't all hold (a sheet before another in one key and after it in another): the group copies then.
	bool document::borrow_order(int home, int base)
	{
		const std::vector<int>* below = base ? group_chain(base) : nullptr;
		if(!below) return true;
		if(std::ranges::contains(*below, home)) return false; // the same sheet twice in a key

		int before = INT_MIN;
		int after = INT_MAX;
		for(const auto& sel : m_styles.selectors())
		{
			if(sel->m_scope == home)
				after = std::min(after, sel->m_order);
			else if(sel->m_scope >= scope_group_base && std::ranges::contains(*below, sel->m_scope))
				before = std::max(before, sel->m_order);
		}

		if(before < after) return true;

		// the chains as edges: a scope after the ones that must come before it
		std::vector<std::vector<int>> chains;
		for(const auto& [id, g] : m_groups)
		{
			if(const std::vector<int>* chain = group_chain(id)) chains.push_back(*chain);
		}

		std::vector<int> wanted{home};
		wanted.insert(wanted.end(), below->begin(), below->end());
		chains.push_back(std::move(wanted));

		std::unordered_map<int, int> first;                 // scope -> its lowest order now
		std::unordered_map<int, std::vector<int>> after_it; // scope -> scopes that must come after it
		std::unordered_map<int, int> waiting;               // scope -> scopes before it not placed yet
		for(const auto& chain : chains)
		{
			for(size_t i = 0; i < chain.size(); i++)
			{
				first.emplace(chain[i], INT_MAX);
				waiting.emplace(chain[i], 0);
				if(i + 1 < chain.size())
				{
					auto& next = after_it[chain[i + 1]];
					if(!std::ranges::contains(next, chain[i]))
					{
						next.push_back(chain[i]);
						waiting[chain[i]]++;
					}
				}
			}
		}

		std::unordered_map<int, std::vector<css_selector*>> own;
		for(const auto& sel : m_styles.selectors())
		{
			auto it = first.find(sel->m_scope);
			if(it == first.end()) continue;

			it->second = std::min(it->second, sel->m_order);
			own[sel->m_scope].push_back(sel.get());
		}

		// Kahn's algorithm, the scope with the lowest order first
		using item = std::pair<int, int>; // order, scope
		std::priority_queue<item, std::vector<item>, std::greater<item>> ready;
		for(const auto& [scope, n] : waiting)
		{
			if(n == 0) ready.emplace(first[scope], scope);
		}

		std::vector<std::vector<css_selector*>> blocks;
		while(!ready.empty())
		{
			const int scope = ready.top().second;
			ready.pop();

			auto& block = own[scope];
			std::sort(block.begin(), block.end(), [](const css_selector* a, const css_selector* b) { return a->m_order < b->m_order; });
			blocks.push_back(std::move(block));

			for(int next : after_it[scope])
			{
				if(--waiting[next] == 0) ready.emplace(first[next], next);
			}
		}

		if(blocks.size() < waiting.size()) return false;

		m_styles.renumber(blocks);
		m_styles.sort_selectors();
		return true;
	}

	int document::group_for(const std::vector<const shared_sheet*>& key)
	{
		auto it = m_group_by_key.find(key);
		if(it != m_group_by_key.end()) return it->second;

		const int id = new_group(key);
		m_groups[id].key = key;
		m_group_by_key[key] = id;
		return id;
	}

	// group 0 = none; an empty group is dropped with its selectors
	void document::move_to_group(int scope, int group)
	{
		int old = 0;
		{
			auto& gs = m_grouped[scope];
			old = gs.group;
			gs.group = group;
			if(gs.sheets.empty()) m_grouped.erase(scope);
		}

		if(old == group) return;

		if((size_t) scope >= m_scope_groups.size()) m_scope_groups.resize((size_t) scope + 1, 0);
		m_scope_groups[(size_t) scope] = group;

		if(group) m_groups[group].members++;
		if(old)
		{
			auto it = m_groups.find(old);
			if(it != m_groups.end() && --it->second.members <= 0) m_empty_groups.push_back(old);
		}

		// drop the oldest empty groups with their selectors
		while(m_empty_groups.size() > 32)
		{
			const int id = m_empty_groups.front();
			m_empty_groups.pop_front();

			auto it = m_groups.find(id);
			if(it == m_groups.end() || it->second.members > 0 || it->second.derived > 0) continue;

			for(int sheet : it->second.sheets)
			{
				css_selector::vector removed;
				m_styles.remove_sheet(sheet, removed);
			}

			const int base = it->second.base;
			const int borrowed = it->second.borrowed;

			m_group_by_key.erase(it->second.key);
			std::erase_if(m_sheet_home, [id](const auto& home) { return home.second == id; });
			m_groups.erase(it);
			m_group_chains[(size_t) (id - scope_group_base)].clear();

			// a base or a home no group needs any more waits with the empty ones
			for(int up : {base, borrowed})
			{
				auto b = up ? m_groups.find(up) : m_groups.end();
				if(b != m_groups.end() && --b->second.derived <= 0 && b->second.members <= 0) m_empty_groups.push_back(up);
			}
		}

		// the tree's rules changed: restyle its host's subtree
		if(m_regrouped.empty()) m_new_selectors.push_back(regroup_marker());
		m_regrouped.push_back(scope);
		m_layout_dirty = true;
	}

	// the tree leaves its group for good: its sheets get their own selectors
	void document::make_direct(int scope)
	{
		m_direct_scopes.insert(scope);

		auto it = m_grouped.find(scope);
		if(it == m_grouped.end()) return;

		for(const auto& [sheet, entry] : it->second.sheets)
		{
			css_selector::vector added;
			m_styles.add_copies(entry->selectors, scope, sheet, added);
			m_grouped_sheets.erase(sheet);
		}

		m_styles.sort_selectors();
		it->second.sheets.clear();
		move_to_group(scope, 0);
	}

	// Moves m_css.back(), a late shadow tree sheet, into the tree's group. false for sheets with effects beyond
	// rules (fonts, @property, @import, layers): the tree then gets its own selectors.
	bool document::add_grouped_sheet(const media_query_list_list::ptr& media_list)
	{
		css_text& css = m_css.back();
		const shared_sheet* entry = find_shared_sheet(css.text, css.baseurl, css.media);
		const bool groupable = entry ? std::none_of(entry->selectors.begin(), entry->selectors.end(),
		                                            [](const css_selector::ptr& s) { return s->m_layer != 0; })
		                             : only_rule_sheet(css.text) && !has_layer_rule(css.text);

		if(!groupable)
		{
			make_direct(css.scope);
			return false;
		}

		std::vector<const shared_sheet*> key;
		if(auto it = m_grouped.find(css.scope); it != m_grouped.end())
		{
			for(const auto& s : it->second.sheets)
				key.push_back(s.second);
		}

		int target = 0;
		if(entry)
		{
			key.push_back(entry);
			target = group_for(key);

			// last definition in the tree wins, as when a sheet is parsed again
			for(const auto& [name, rule] : entry->keyframes)
			{
				auto& current = m_keyframes[css.scope][name];
				if(current != rule)
				{
					current = rule;
					m_new_keyframes.push_back(name);
				}
			}
		}
		else
		{
			// new text: parse into a new group based on the group of the tree's earlier sheets
			target = new_group_on(key.empty() ? 0 : group_for(key));
			const int sheet = new_sheet_id();
			const size_t first = m_styles.selectors().size();

			auto& tree_keyframes = m_keyframes[css.scope];
			auto keyframes = tree_keyframes;
			keyframes_scope kf_scope(this, css.scope);

			m_styles.set_parsing_sheet(sheet);
			auto pre =
				css.text.size() > 4096 ? preparsed_sheet(css.text, css.baseurl, m_mode, false) : std::shared_future<raw_rule::vector>();

			if(pre.valid())
				m_styles.parse_css_rules(pre.get(), css.baseurl, shared_from_this(), media_list);
			else
				m_styles.parse_css_stylesheet(css.text, css.baseurl, shared_from_this(), media_list);

			m_styles.set_parsing_sheet(0);

			shared_sheet fresh{css.text, css.baseurl, css.media, {}, {}};
			for(size_t i = first; i < m_styles.selectors().size(); i++)
			{
				const auto& s = m_styles.selectors()[i];
				s->m_scope = target;
				s->m_sheet = sheet;
				fresh.selectors.push_back(s);
			}

			for(const auto& kf : tree_keyframes)
			{
				auto old = keyframes.find(kf.first);
				if(old == keyframes.end() || old->second != kf.second)
				{
					fresh.keyframes.emplace_back(kf.first, kf.second);
					m_new_keyframes.push_back(kf.first);
				}
			}

			const uint64_t hash = std::hash<std::string>()(fresh.text);
			entry = &m_shared_sheets.emplace(hash, std::move(fresh))->second;
			key.push_back(entry);

			scope_group& g = m_groups[target];
			g.key = key;
			g.sheets.push_back(sheet);
			m_group_by_key[key] = target;
			m_sheet_home.emplace(entry, target);
			m_styles.sort_selectors();
		}

		m_grouped[css.scope].sheets.emplace_back(css.sheet, entry);
		m_grouped_sheets[css.sheet] = css.scope;
		move_to_group(css.scope, target);
		return true;
	}

	// a grouped tree loses a sheet: move the tree to the group of the remaining ones
	bool document::remove_grouped_sheet(int sheet)
	{
		auto at = m_grouped_sheets.find(sheet);
		if(at == m_grouped_sheets.end()) return false;

		const int scope = at->second;
		m_grouped_sheets.erase(at);

		// a detached tree loses its sheets one by one: leave the group instead of passing through one per remaining set
		element::ptr host = shadow_host(scope);
		element::ptr top = host;
		while(top && top->parent())
			top = top->parent();

		if(!host || top != m_root)
		{
			for(const auto& s : m_grouped[scope].sheets)
				m_grouped_sheets.erase(s.first);

			m_grouped[scope].sheets.clear();
			move_to_group(scope, 0);
			return true;
		}

		std::vector<const shared_sheet*> key;
		auto& sheets = m_grouped[scope].sheets;
		std::erase_if(sheets, [sheet](const auto& s) { return s.first == sheet; });
		for(const auto& s : sheets)
			key.push_back(s.second);

		move_to_group(scope, key.empty() ? 0 : group_for(key));
		return true;
	}
} // namespace yurba::html
