#include <algorithm>
#include <climits>
#include "html.h"
#include "document.h"
#include "css_parser.h"
#include "document_container.h"
#include "el_link.h"
#include "el_style.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

namespace yurba::html
{
	int document::new_sheet_id(const std::shared_ptr<element>& owner)
	{
		++m_next_sheet;
		if(owner) m_sheet_owners[m_next_sheet] = owner;
		return m_next_sheet;
	}

	void document::web_fonts_loaded(const std::vector<std::string>& families)
	{
		for(const auto& family : families)
		{
			if(!family.empty()) m_new_font_families.push_back(lowcase(family));
		}

		if(!families.empty()) m_layout_dirty = true;
	}

	void document::retire_fonts(const std::vector<std::string>& families)
	{
		clear_anonymous_styles();
		if(families.empty()) return;

		auto uses = [&families](const std::string& key)
		{
			// the key starts with the family list
			const std::string list = lowcase(key.substr(0, key.find('\0')));
			return std::any_of(families.begin(), families.end(), [&](const std::string& f) { return !f.empty() && list.contains(f); });
		};

		for(auto it = m_fonts.begin(); it != m_fonts.end();)
		{
			if(uses(it->first))
			{
				if(it->second.font) m_retired_fonts.push_back(it->second.font);
				if(m_last_font == &it->second) m_last_font = nullptr;
				it = m_fonts.erase(it);
			}
			else
			{
				++it;
			}
		}
	}

	void document::remove_stylesheet(int sheet)
	{
		clear_style_cache();
		if(!sheet) return;

		m_sheet_owners.erase(sheet);
		m_sheet_hosts.erase(sheet);

		for(auto it = m_font_faces.begin(); it != m_font_faces.end();)
		{
			if(it->sheet == sheet)
			{
				m_new_font_families.push_back(lowcase(it->family));
				it = m_font_faces.erase(it);
				m_layout_dirty = true;
			}
			else
			{
				++it;
			}
		}

		if(m_sheet_records.erase(sheet)) note_sheet("removed", sheet, 0, 0, 0, false);

		const size_t sheets_before = m_css.size();
		std::erase_if(m_css, [sheet](const css_text& c) { return c.sheet == sheet; });

		// copy_of and m_early_sheets hold m_css indexes: copies keep their text and get parsed themselves
		if(m_css.size() != sheets_before && !m_styles_parsed)
		{
			for(auto& css : m_css)
				css.copy_of = -1;

			m_early_sheets.clear();
		}

		// a grouped tree's sheet has no own selectors
		if(remove_grouped_sheet(sheet)) return;

		css_selector::vector removed;
		m_styles.remove_sheet(sheet, removed);

		if(m_styles.take_layers_changed())
		{
			m_restyle_all = true;
			m_layout_dirty = true;
		}

		if(removed.empty()) return;

		// Those removed now leave the queue of the added ones; they are queued again below as removed. The sheet's
		// id is not the test: a sheet replaced twice before a render keeps its id, and the selectors its first
		// replacement removed were dropped from the queue here, so their elements kept the old styles.
		std::unordered_set<const css_selector*> gone;
		for(const auto& s : removed)
			gone.insert(s.get());

		std::erase_if(m_new_selectors, [&](const css_selector::ptr& s) { return gone.contains(s.get()); });
		if(m_styles_parsed) m_new_selectors.insert(m_new_selectors.end(), removed.begin(), removed.end());
		m_layout_dirty = true;
	}

	void document::replace_stylesheet(int sheet, const char* str, const char* baseurl, const char* media, int scope)
	{
		clear_style_cache();
		if(!sheet) return;

		auto owner = m_sheet_owners.find(sheet);
		std::weak_ptr<element> keep = owner != m_sheet_owners.end() ? owner->second : std::weak_ptr<element>();

		// the new text takes the old one's place in the cascade, not the last one
		m_replace_after = INT_MIN;
		m_replace_css_at = -1;
		for(const auto& sel : m_styles.selectors())
		{
			if(sel->m_sheet == sheet && (m_replace_after == INT_MIN || sel->m_order - 1 < m_replace_after))
				m_replace_after = sel->m_order - 1;
		}

		if(!m_styles_parsed)
		{
			for(size_t i = 0; i < m_css.size(); i++)
			{
				if(m_css[i].sheet != sheet) continue;

				m_replace_css_at = static_cast<int>(i);
				break;
			}
		}

		remove_stylesheet(sheet);
		if(!keep.expired()) m_sheet_owners[sheet] = keep;
		add_stylesheet(str, baseurl, media, scope, sheet);

		m_replace_after = INT_MIN;
		m_replace_css_at = -1;
	}

	namespace
	{
		// 1: a comes before b in tree order, 0: after, -1: not in one tree
		int tree_precedes(const element* a, const element* b)
		{
			std::vector<const element*> pa;
			std::vector<const element*> pb;
			for(const element* e = a; e; e = e->parent_ptr())
				pa.push_back(e);
			for(const element* e = b; e; e = e->parent_ptr())
				pb.push_back(e);

			if(pa.empty() || pb.empty() || pa.back() != pb.back()) return -1;

			// from the root down to the first ancestors that differ
			size_t i = pa.size();
			size_t j = pb.size();
			while(i > 0 && j > 0 && pa[i - 1] == pb[j - 1])
			{
				i--;
				j--;
			}

			if(i == 0) return 1; // a is an ancestor of b
			if(j == 0) return 0;

			// from the end: a new sheet is among the last children
			const auto& children = pa[i]->children(); // of the first shared ancestor
			for(auto it = children.rbegin(); it != children.rend(); ++it)
			{
				if(it->get() == pa[i - 1]) return 0;
				if(it->get() == pb[j - 1]) return 1;
			}

			return -1;
		}
	} // namespace

	keyframes_rule::ptr document::get_keyframes(const std::string& name, int scope) const
	{
		// a host's tree is that of its own host, if it has one: the depth is the nesting of shadow trees
		for(int depth = 0; depth < 64; depth++)
		{
			if(auto tree = m_keyframes.find(scope); tree != m_keyframes.end())
			{
				if(auto it = tree->second.find(name); it != tree->second.end()) return it->second;
			}

			if(scope <= 0) return nullptr;

			auto host = shadow_host(scope);
			scope = host ? host->tree_scope() : 0;
		}

		return nullptr;
	}

	std::shared_ptr<element> document::style_sheet_owner(int sheet) const
	{
		auto it = m_sheet_owners.find(sheet);
		if(it == m_sheet_owners.end()) return nullptr;

		auto owner = it->second.lock();

		// a <style>'s rules come in pieces (insertRule): those of a <link> come whole
		return owner && owner->tag() == _style_ ? owner : nullptr;
	}

	bool document::sheet_follows(const element* owner, int other) const
	{
		if(!other) return false;

		// one without an owner is adopted by the tree: those come after its elements' sheets
		auto it = m_sheet_owners.find(other);
		if(it == m_sheet_owners.end()) return true;

		auto el = it->second.lock();
		return el && tree_precedes(owner, el.get()) == 1;
	}

	void document::place_sheet_rules(int sheet, const css_selector::vector& fresh)
	{
		if(!sheet || fresh.empty()) return;

		int after = m_replace_after;
		if(after == INT_MIN)
		{
			// CSS-in-JS fills empty <style> elements with insertRule (Fluent UI's Griffel: base styles in the first,
			// atomic classes in later ones), in the order components render: the rules go before those of the sheets
			// after their <style> in the document, not last
			auto owner = style_sheet_owner(sheet);
			if(!owner) return;

			std::unordered_set<const css_selector*> mine;
			for(const auto& sel : fresh)
				mine.insert(sel.get());

			std::unordered_map<int, bool> follows;
			int first_later = INT_MAX;
			bool any_later = false;
			const int scope = fresh.front()->m_scope;
			for(const auto& sel : m_styles.selectors())
			{
				// other trees' rules (a shadow root's, the user agent's) keep their places
				if(mine.contains(sel.get()) || sel->m_scope != scope) continue;

				auto it = follows.find(sel->m_sheet);
				if(it == follows.end())
					it = follows.emplace(sel->m_sheet, sel->m_sheet != sheet && sheet_follows(owner.get(), sel->m_sheet)).first;

				if(it->second)
				{
					any_later = true;
					first_later = std::min(first_later, sel->m_order);
				}
				else
				{
					after = std::max(after, sel->m_order);
				}
			}

			if(!any_later) return;

			// the cascade so far had the later sheets after the earlier ones: right before the first of them
			if(after == INT_MIN || after > first_later) after = first_later - 1;
		}

		m_styles.place_after(after, fresh);
	}

	void document::insert_css_at(size_t pos, css_text&& css)
	{
		pos = std::min(pos, m_css.size());
		for(auto& c : m_css)
		{
			if(c.copy_of >= static_cast<int>(pos)) c.copy_of++;
		}

		for(auto& [hash, early] : m_early_sheets)
		{
			if(early.index >= pos) early.index++;
		}

		m_css.insert(m_css.begin() + static_cast<std::ptrdiff_t>(pos), std::move(css));
	}

	const std::vector<std::shared_ptr<css_selector>>& document::author_selectors() const
	{
		return m_styles.selectors();
	}

	const std::vector<std::shared_ptr<css_selector>>& document::scrollbar_selectors() const
	{
		const auto& all = m_styles.selectors();

		if(m_styles.version() != m_sb_selectors_count)
		{
			m_sb_selectors.clear();
			for(const auto& sel : all)
			{
				for(const auto& a : sel->right().m_attrs)
				{
					if(a.type == select_pseudo_element && a.name >= __webkit_scrollbar_ && a.name <= __webkit_resizer_)
					{
						m_sb_selectors.push_back(sel);
						break;
					}
				}
			}

			m_sb_selectors_count = m_styles.version();
		}

		return m_sb_selectors;
	}

	const std::vector<std::shared_ptr<css_selector>>& document::pseudo_element_selectors(string_id name) const
	{
		if(m_styles.version() != m_pseudo_selectors_version)
		{
			m_pseudo_selectors.clear();
			m_pseudo_selectors_version = m_styles.version();
		}

		const auto [it, fresh] = m_pseudo_selectors.try_emplace(name);
		if(fresh)
		{
			for(const auto& sel : m_styles.selectors())
			{
				const css_attr_span attrs = sel->right().m_attrs;
				if(std::ranges::any_of(attrs, [name](const auto& a) { return a.type == select_pseudo_element && a.name == name; }))
					it->second.push_back(sel);
			}
		}

		return it->second;
	}

	void document::rule_changed(const rule_source* src)
	{
		clear_style_cache();
		if(!src) return;

		for(const auto& sel : m_styles.selectors())
		{
			if(sel->source_ptr() == src) m_new_selectors.push_back(sel);
		}

		m_layout_dirty = true;
	}

	bool document::set_rule_selector(const rule_source* src, const std::string& text)
	{
		css_selector::ptr model;
		for(const auto& sel : m_styles.selectors())
		{
			if(sel->source_ptr() == src)
			{
				model = sel;
				break;
			}
		}

		if(!model) return false;

		auto parsed = css_parser::parse_stylesheet(text + " {}", false);
		if(parsed.empty() || parsed[0]->type != raw_rule::qualified) return false;

		auto list = parse_selector_list(parsed[0]->prelude, strict_mode, m_mode);
		if(list.empty()) return false;

		for(auto& sel : list)
		{
			sel->m_rule = model->m_rule;
			sel->m_scope = model->m_scope;
			sel->m_sheet = model->m_sheet;
			sel->m_layer = model->m_layer;
			sel->calc_specificity();
		}

		css_selector::vector removed;
		m_styles.replace_rule_selectors(src, model->m_sheet, list, removed);
		model->source()->set_selector(trim(text));

		m_new_selectors.insert(m_new_selectors.end(), removed.begin(), removed.end());
		m_new_selectors.insert(m_new_selectors.end(), list.begin(), list.end());
		m_layout_dirty = true;
		return true;
	}

	std::vector<std::shared_ptr<css_selector>> document::sheet_selectors(int sheet) const
	{
		std::vector<std::shared_ptr<css_selector>> ret;
		for(const auto& sel : m_styles.selectors())
		{
			if(sel->m_sheet == sheet) ret.push_back(sel);
		}

		return ret;
	}

	void document::nodes_removed(const element* child)
	{
		if(m_check_sheets || m_sheet_owners.empty() || child->is_text()) return;

		auto left = [this](const auto& owner)
		{
			const auto el = owner.second.lock();
			const element* top = el.get();
			while(top && top->parent_ptr())
				top = top->parent_ptr();

			return !top || top != m_root.get();
		};

		if(m_sheet_owners.size() <= 64)
		{
			m_check_sheets = std::ranges::any_of(m_sheet_owners, left);
			return;
		}

		// with many owners what was removed is the smaller part
		std::vector<const element*> open{child};
		while(!open.empty() && !m_check_sheets)
		{
			const element* el = open.back();
			open.pop_back();

			m_check_sheets = el->owns_sheet();
			for(const auto& inner : el->children())
			{
				if(!inner->is_text()) open.push_back(inner.get());
			}
		}
	}

	// a node moved within the same task keeps its sheet
	void document::check_sheets()
	{
		// kept from layout to layout while a script runs
		if(m_check_sheets || m_style_cache.size() > 4096) clear_style_cache();
		if(!m_check_sheets) return;

		m_check_sheets = false;

		std::vector<std::pair<int, element::ptr>> gone;
		for(auto it = m_sheet_owners.begin(); it != m_sheet_owners.end(); ++it)
		{
			auto el = it->second.lock();
			const element* top = el.get();
			while(top && top->parent_ptr())
				top = top->parent_ptr();

			if(!el || top != m_root.get()) gone.emplace_back(it->first, el);
		}

		for(const auto& [sheet, el] : gone)
		{
			if(auto style = dynamic_cast<el_style*>(el.get()))
				style->sheet_removed();
			else if(auto link = dynamic_cast<el_link*>(el.get()))
				link->sheet_removed();
			else
				remove_stylesheet(sheet);
		}
	}

	void document::note_sheet_host(int scope, int sheet)
	{
		if(m_sheet_hosts.contains(sheet)) return;

		auto host = shadow_host(scope);
		if(!host) return;

		m_sheet_hosts[sheet] = host;
		if(m_sheet_hosts.size() >= m_sheet_hosts_sweep) sweep_sheet_hosts();
	}

	void document::sweep_sheet_hosts()
	{
		std::vector<int> gone;
		for(const auto& [sheet, host] : m_sheet_hosts)
		{
			if(host.expired()) gone.push_back(sheet);
		}

		for(int sheet : gone)
			remove_stylesheet(sheet);

		for(auto it = m_shadow_hosts.begin(); it != m_shadow_hosts.end();)
		{
			if(it->second.expired())
			{
				m_keyframes.erase(it->first);
				it = m_shadow_hosts.erase(it);
			}
			else
			{
				++it;
			}
		}

		m_sheet_hosts_sweep = std::max<size_t>(64, m_sheet_hosts.size() * 2);
	}

	void document::add_user_styles(const std::string& text)
	{
		if(text.empty()) return;

		if(!m_finalized)
		{
			m_user_styles_text += text;
			return;
		}

		clear_style_cache();
		m_user_css.set_origin(cascade_origin_user);
		const size_t first = m_user_css.selectors().size();
		m_user_css.parse_css_stylesheet(text, "", shared_from_this());

		// the new rules are at the end until sorted in
		for(size_t i = first; i < m_user_css.selectors().size(); i++)
			m_new_selectors.push_back(m_user_css.selectors()[i]);

		m_user_css.sort_selectors();
	}

	// where in m_css a sheet with an owner goes before the first parse, or -1 for the end
	int document::early_sheet_place(int scope, int sheet) const
	{
		int at = m_replace_css_at;
		if(at < 0)
		{
			// before the first sheet of the same tree after this <style>: a shadow root's sheets keep their
			// place against the document's
			if(auto owner = style_sheet_owner(sheet))
			{
				// the sheets are in the document's order, and a new one is mostly the last
				for(size_t i = m_css.size(); i-- > 0;)
				{
					if(m_css[i].sheet == sheet || !m_css[i].sheet || m_css[i].scope != scope) continue;
					if(!sheet_follows(owner.get(), m_css[i].sheet)) break;

					at = static_cast<int>(i);
				}
			}
		}

		return at;
	}

	// m_css.back(), before the first parse: what can be parsed or copied ahead is started on the pool
	void document::add_early_sheet()
	{
		// parsing doesn't touch the document, so large sheets go to the pool
		auto& css = m_css.back();

		static const bool no_sharing = getenv("YURBA_HTML_NO_SHEET_SHARING") != nullptr;

		// copies the preload scanner started: the text went to the cache, so it was checked and hashed then
		// (YouTube's 3.2 MB sheet: the checks, the hash and a copy took 10 ms of the first layout)
		std::shared_ptr<sheet_clone> pre;
		if(!no_sharing && css.text.size() > 4096) pre = claim_preclone(css.text, css.baseurl, css.media, m_mode);

		if(!no_sharing && css.text.size() > 256 && (pre || only_rule_sheet(css.text)))
		{
			const uint64_t h = pre ? pre->cached->hash : std::hash<std::string>()(css.text);
			if(pre || !has_layer_rule(css.text)) css.cache_hash = h;

			auto range = m_early_sheets.equal_range(h);
			for(auto it = range.first; it != range.second; ++it)
			{
				const css_text& original = m_css[it->second.index];
				if(*it->second.text != css.text || original.baseurl != css.baseurl || original.media != css.media) continue;

				// kept: finalize parses it if the original turns out to have other effects
				css.copy_of = (int) it->second.index;
				return;
			}

			m_early_sheets.emplace(h,
			                       early_sheet{m_css.size() - 1, pre ? std::shared_ptr<const std::string>(pre->cached, &pre->cached->text)
			                                                         : std::make_shared<const std::string>(css.text)});
		}

		if(css.text.size() > 4096)
		{
			// a sheet an earlier document parsed: its rules are copied on the pool for finalize; one that may go
			// to the cache keeps its text for it
			if(pre)
				css.clone = std::move(pre);
			else if(!css.cache_hash)
			{
				css.rules = preparsed_sheet(std::move(css.text), css.baseurl, m_mode, true);
				css.text.clear();
			}
			else if(auto cached = find_cached_sheet(css.cache_hash, css.text, css.baseurl, css.media, m_mode))
				css.clone = start_clone(std::move(cached), thread_tag());
			else
				css.rules = preparsed_sheet(css.text, css.baseurl, m_mode, true);
		}
	}

	// m_css.back(), a sheet added after the first styling, when new fonts or keyframes can affect any element
	struct document::late_sheet
	{
			document& doc;
			const css_text& css;
			media_query_list_list::ptr media_list;
			uint64_t text_hash = 0;

			explicit late_sheet(document& d) : doc(d), css(d.m_css.back()) {}

			static bool no_sharing();
			void add();
			bool copy_shared();
			bool copy_cached();
			void use_keyframes(const std::string& name, const keyframes_rule::ptr& rule);
			void parse();
			void share(std::string&& text, css_selector::vector&& parsed, const keyframes_map& keyframes_before,
			           std::vector<std::pair<string_id, registered_property>>&& registered);
	};

	void document::add_stylesheet(const char* str, const char* baseurl, const char* media, int scope, int sheet)
	{
		clear_style_cache();

		if(scope > 0 && sheet && !m_sheet_owners.contains(sheet)) note_sheet_host(scope, sheet);

		if(!str || !str[0]) return;

		// before the first parse m_css is the cascade order: rules added to a sheet, or its new text, go to the
		// sheet's place
		if(!m_styles_parsed && sheet)
		{
			const int at = early_sheet_place(scope, sheet);
			if(at >= 0 && static_cast<size_t>(at) < m_css.size())
			{
				css_text css(str, baseurl, media, scope);
				css.sheet = sheet;
				insert_css_at(static_cast<size_t>(at), std::move(css));
				return;
			}
		}

		m_css.emplace_back(str, baseurl, media, scope);
		m_css.back().sheet = sheet;

		// m_finalized is set before finalize() parses sheets, so it can't be the test
		if(!m_styles_parsed)
			add_early_sheet();
		else
			late_sheet(*this).add();
	}

	bool document::late_sheet::no_sharing()
	{
		static const bool off = getenv("YURBA_HTML_NO_SHEET_SHARING") != nullptr;
		return off;
	}

	void document::late_sheet::add()
	{
		if(css.media != "")
		{
			auto mq_list = parse_media_query_list(css.media, doc.shared_from_this());
			media_list = std::make_shared<media_query_list_list>();
			media_list->add(mq_list);
		}

		static const bool no_groups = no_sharing() || getenv("YURBA_HTML_NO_SCOPE_GROUPS") != nullptr;
		if(css.scope > 0 && !no_groups && !doc.m_direct_scopes.contains(css.scope) && doc.add_grouped_sheet(media_list))
		{
			// the group has its rules, and m_css is read before the first styling only
			doc.m_css.pop_back();
			doc.m_layout_dirty = true;
			return;
		}

		if(!copy_shared() && !copy_cached()) parse();
	}

	// last definition in the tree wins, as when a sheet is parsed again
	void document::late_sheet::use_keyframes(const std::string& name, const keyframes_rule::ptr& rule)
	{
		auto& current = doc.m_keyframes[css.scope][name];
		if(current != rule)
		{
			current = rule;
			doc.m_new_keyframes.push_back(name);
		}
	}

	// same text in another shadow tree: copy the rules parsed for the first one
	bool document::late_sheet::copy_shared()
	{
		if(no_sharing() || css.text.size() <= 256) return false;

		text_hash = std::hash<std::string>()(css.text);
		auto range = doc.m_shared_sheets.equal_range(text_hash);

		for(auto it = range.first; it != range.second; ++it)
		{
			const shared_sheet& shared = it->second;
			if(shared.text != css.text || shared.baseurl != css.baseurl || shared.media != css.media) continue;

			css_selector::vector added;
			doc.m_styles.add_copies(shared.selectors, css.scope, css.sheet, added);

			for(const auto& [name, rule] : shared.keyframes)
				use_keyframes(name, rule);

			doc.m_new_selectors.insert(doc.m_new_selectors.end(), added.begin(), added.end());
			doc.place_sheet_rules(css.sheet, added);
			doc.note_sheet("copied", css.sheet, css.scope, added.size(), css.size, !shared.keyframes.empty());

			std::string().swap(doc.m_css.back().text);
			doc.m_styles.sort_selectors();
			doc.m_layout_dirty = true;
			return true;
		}

		return false;
	}

	// the same sheet in an earlier document
	bool document::late_sheet::copy_cached()
	{
		if(text_hash == 0 || !only_rule_sheet(css.text) || has_layer_rule(css.text)) return false;

		auto cached = find_cached_sheet(text_hash, css.text, css.baseurl, css.media, doc.m_mode);
		css_selector::vector added;
		if(!cached || !css::clone_selectors(cached->selectors, doc.m_container, added)) return false;

		for(const auto& sel : added)
		{
			sel->m_scope = css.scope;
			sel->m_sheet = css.sheet;
			sel->add_media_to_doc(&doc);
		}

		doc.m_styles.add_cloned(added);

		for(const auto& [name, rule] : cached->keyframes)
			use_keyframes(name, rule);

		for(const auto& [name, prop] : cached->properties)
			doc.register_property(name, prop, true);

		doc.m_new_selectors.insert(doc.m_new_selectors.end(), added.begin(), added.end());
		doc.place_sheet_rules(css.sheet, added);
		doc.note_sheet("copied from an earlier page", css.sheet, css.scope, added.size(), css.size,
		               !cached->keyframes.empty() || !cached->properties.empty());
		doc.m_shared_sheets.emplace(text_hash, shared_sheet{css.text, css.baseurl, css.media, added, cached->keyframes});

		std::string().swap(doc.m_css.back().text);
		doc.m_styles.sort_selectors();
		doc.m_layout_dirty = true;
		return true;
	}

	void document::late_sheet::parse()
	{
		const bool shareable = text_hash != 0 && only_rule_sheet(css.text);
		std::string share_text = shareable ? css.text : std::string();

		size_t first = doc.m_styles.selectors().size();
		size_t fonts = doc.m_font_faces.size();
		auto& tree_keyframes = doc.m_keyframes[css.scope];
		auto keyframes = tree_keyframes;
		keyframes_scope kf_scope(&doc, css.scope);
		size_t properties = doc.m_registered_properties.size();

		std::vector<std::pair<string_id, registered_property>> registered;
		doc.m_property_record = shareable ? &registered : nullptr;

		doc.m_styles.set_parsing_sheet(css.sheet);

		// script-added sheets are parsed on the pool
		auto pre =
			css.text.size() > 4096 ? doc.preparsed_sheet(css.text, css.baseurl, doc.m_mode, false) : std::shared_future<raw_rule::vector>();
		if(pre.valid())
			doc.m_styles.parse_css_rules(pre.get(), css.baseurl, doc.shared_from_this(), media_list);
		else
			doc.m_styles.parse_css_stylesheet(css.text, css.baseurl, doc.shared_from_this(), media_list);

		std::string().swap(doc.m_css.back().text);
		doc.m_styles.set_parsing_sheet(0);
		doc.m_property_record = nullptr;

		doc.note_sheet(pre.valid() ? "parsed ahead, applied" : "parsed", css.sheet, css.scope, doc.m_styles.selectors().size() - first,
		               css.size,
		               doc.m_font_faces.size() != fonts || doc.m_registered_properties.size() != properties ||
		                   tree_keyframes.size() != keyframes.size());

		css_selector::vector parsed;
		for(size_t i = first; i < doc.m_styles.selectors().size(); i++)
		{
			doc.m_styles.selectors()[i]->m_scope = css.scope;
			doc.m_styles.selectors()[i]->m_sheet = css.sheet;
			doc.m_new_selectors.push_back(doc.m_styles.selectors()[i]);
			parsed.push_back(doc.m_styles.selectors()[i]);
		}

		doc.place_sheet_rules(css.sheet, parsed);

		// the registered properties are the document's already: copies in other trees need only the selectors
		if(shareable && doc.m_font_faces.size() == fonts) share(std::move(share_text), std::move(parsed), keyframes, std::move(registered));

		doc.m_styles.sort_selectors();

		// a new layer renumbers the others but keeps their order, so restyling what the new rules match is enough
		// (each restyle re-matches the element whole)
		static const bool layers_all = getenv("YURBA_HTML_LAYERS_RESTYLE_ALL") != nullptr;
		if(doc.m_styles.take_layers_changed() && layers_all) doc.m_restyle_all = true;

		for(const auto& kf : tree_keyframes)
		{
			auto old = keyframes.find(kf.first);
			if(old == keyframes.end() || old->second != kf.second) doc.m_new_keyframes.push_back(kf.first);
		}

		for(size_t i = fonts; i < doc.m_font_faces.size(); i++)
		{
			doc.m_new_font_families.push_back(lowcase(doc.m_font_faces[i].family));
		}

		doc.m_layout_dirty = true;
	}

	// the rules just parsed, for the same text in another shadow tree or in a later document
	void document::late_sheet::share(std::string&& text, css_selector::vector&& parsed, const keyframes_map& keyframes_before,
	                                 std::vector<std::pair<string_id, registered_property>>&& registered)
	{
		const keyframes_map& tree_keyframes = doc.m_keyframes[css.scope];

		shared_sheet entry{std::move(text), css.baseurl, css.media, std::move(parsed), {}};
		for(const auto& kf : tree_keyframes)
		{
			auto old = keyframes_before.find(kf.first);
			if(old == keyframes_before.end() || old->second != kf.second) entry.keyframes.emplace_back(kf.first, kf.second);
		}

		// layers are numbered per document: a sheet with @layer is parsed again
		if(!has_layer_rule(entry.text))
		{
			auto cached = std::make_shared<cached_sheet>();
			const bool cloned = css::clone_selectors(entry.selectors, nullptr, cached->selectors);

			char note[96];
			snprintf(note, sizeof note, "sheet %d %s the cache of parsed sheets: %zu bytes", css.sheet, cloned ? "put in" : "can't go to",
			         entry.text.size());
			journal_line(note);

			if(cloned)
			{
				cached->hash = text_hash;
				cached->text = entry.text;
				cached->baseurl = entry.baseurl;
				cached->media = entry.media;
				cached->mode = doc.m_mode;
				cached->keyframes = entry.keyframes;
				cached->properties = std::move(registered);

				store_cached_sheet(std::move(cached));
			}
		}

		doc.m_shared_sheets.emplace(text_hash, std::move(entry));
	}

	void document::set_titlebar_area(const position* area)
	{
		m_titlebar_area_changed = true;

		if(area)
			m_titlebar_area = *area;
		else
			m_titlebar_area.reset();
	}

	bool document::titlebar_area(string_id name, css_token_vector& value) const
	{
		static const string_id names[] = {_id("--env titlebar-area-x"), _id("--env titlebar-area-y"), _id("--env titlebar-area-width"),
		                                  _id("--env titlebar-area-height")};

		const auto it = std::ranges::find(names, name);
		if(it == std::end(names)) return false;

		m_titlebar_area_read = true;
		if(!m_titlebar_area) return false;

		const position& area = *m_titlebar_area;
		const pixel_t sides[] = {area.x, area.y, area.width, area.height};
		value.assign(1, css_token(DIMENSION, (float) sides[it - std::begin(names)], css_number_number, "px"));

		return true;
	}

	bool document::media_changed()
	{
		clear_anonymous_styles();

		float old_width = m_media.width.value();
		float old_height = m_media.height.value();
		float old_resolution = m_media.resolution.value();
		bool old_dark = m_media.dark_color_scheme;

		container()->get_media_features(m_media);

		// viewport units become pixels at style time
		bool viewport = m_viewport_units && (m_media.width.value() != old_width || m_media.height.value() != old_height);

		// so do border widths snapped to device px, and fonts carry metrics rounded in device px
		bool device_scale = old_resolution != 0 && m_media.resolution.value() != old_resolution;

		// color-scheme: light dark, for light-dark(), system colors and the browser's own controls
		bool scheme = m_scheme_styles && m_media.dark_color_scheme != old_dark;

		const bool titlebar = std::exchange(m_titlebar_area_changed, false) && m_titlebar_area_read;
		if(titlebar) clear_style_cache();

		if(update_media_lists(m_media) || viewport || device_scale || scheme || titlebar)
		{
			// restyle_new_siblings' kept styles belong to the old media.
			clear_share_sources();
			m_inline_styles.clear();

			if(m_root_render && m_finalized)
			{
				std::vector<intptr_t> display_before;
				std::vector<std::shared_ptr<const element>> pseudo_before;
				collect_display(m_root, display_before);
				collect_pseudo(m_root, pseudo_before, true);

				m_root->refresh_styles();
				m_root->compute_styles();
				layout_changed(m_root, display_before, &pseudo_before, true);
				return true;
			}

			log_rebuild("media", m_root);

			m_root->refresh_styles();
			m_root->compute_styles();
			rebuild_render_tree();
			return true;
		}

		return false;
	}

	bool document::lang_changed()
	{
		if(!m_media_lists.empty())
		{
			std::string culture;
			container()->get_language(m_lang, culture);
			if(!culture.empty())
			{
				m_culture = m_lang + '-' + culture;
			}
			else
			{
				m_culture.clear();
			}

			m_root->refresh_styles();
			m_root->compute_styles();
			invalidate_layout();
			return true;
		}

		return false;
	}

	void document::prune_media_lists()
	{
		size_t kept = 0;
		for(size_t i = 0; i < m_media_lists.size(); i++)
		{
			if(m_media_lists[i].use_count() == 1)
				m_media_list_set.erase(m_media_lists[i].get());
			else if(kept++ != i)
				m_media_lists[kept - 1] = std::move(m_media_lists[i]);
		}

		m_media_lists.resize(kept);
		m_media_lists_kept = kept;
	}

	bool document::update_media_lists(const media_features& features)
	{
		prune_media_lists();

		bool update_styles = false;
		for(auto& media_list : m_media_lists)
		{
			if(media_list->apply_media_features(features))
			{
				update_styles = true;
			}
		}

		return update_styles;
	}

	void document::add_media_list(const media_query_list_list::ptr& list)
	{
		if(list && m_media_list_set.insert(list.get()).second)
		{
			// pages that add and remove sheets over and over
			if(m_media_lists.size() >= 2 * std::max<size_t>(256, m_media_lists_kept)) prune_media_lists();

			m_media_lists.push_back(list);

			// A sheet added after the first styling: its lists start unmatched (copies carry another document's
			// state), and restyle_new_selectors evaluates them only when an element matches the new rules. Elements
			// made later (skyscanner.net renders its search bar after its sheet came) missed every @media rule.
			if(m_styles_parsed) list->apply_media_features(m_media);
		}
	}
} // namespace yurba::html
