#include "html.h"
#include "document.h"
#include "el_link.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

namespace yurba::html
{
	namespace
	{
		// the end of a comment or string that starts at i, or i itself
		size_t skip_comment_or_string(const std::string& t, size_t i)
		{
			if(t[i] == '/' && i + 1 < t.size() && t[i + 1] == '*')
			{
				size_t end = t.find("*/", i + 2);
				return end == std::string::npos ? t.size() : end + 2;
			}

			if(t[i] == '"' || t[i] == '\'')
			{
				const char q = t[i];
				for(i++; i < t.size() && t[i] != q && t[i] != '\n'; i++)
				{
					if(t[i] == '\\') i++;
				}

				return std::min(i + 1, t.size());
			}

			return i;
		}

		// from the '{' at i to past its '}'
		size_t skip_block(const std::string& t, size_t i)
		{
			int depth = 0;
			while(i < t.size())
			{
				size_t next = skip_comment_or_string(t, i);
				if(next != i)
				{
					i = next;
					continue;
				}

				if(t[i] == '\\')
					i++;
				else if(t[i] == '{')
					depth++;
				else if(t[i] == '}' && --depth == 0)
					return i + 1;

				i++;
			}

			return t.size();
		}

		// Counts the style rules of a list of rules from i to its '}' (or the end), up to limit: the rules at its top
		// and in the at-rules that hold rules (@media and the like); the blocks of other at-rules (@font-face,
		// @keyframes, @property, @page) are skipped. i ends past the list's '}'.
		void count_style_rules(const std::string& t, size_t& i, size_t& count, size_t limit, int depth)
		{
			static const char* const holders[] = {"media", "supports", "layer",         "container",
			                                      "scope", "document", "-moz-document", "starting-style"};

			while(i < t.size() && count < limit)
			{
				size_t next = skip_comment_or_string(t, i);
				if(next != i)
				{
					i = next;
					continue;
				}

				const char c = t[i];
				if(c == '}')
				{
					i++;
					return;
				}

				if(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == ';')
				{
					i++;
					continue;
				}

				std::string name;
				if(c == '@')
				{
					size_t n = i + 1;
					while(n < t.size() && (isalnum((unsigned char) t[n]) || t[n] == '-' || t[n] == '_'))
						n++;

					name = lowcase(t.substr(i + 1, n - i - 1));
				}

				// the prelude: to the block or, for a statement, to ';'
				size_t p = i;
				while(p < t.size() && t[p] != '{' && t[p] != ';' && t[p] != '}')
				{
					size_t skipped = skip_comment_or_string(t, p);
					p = skipped != p ? skipped : p + (t[p] == '\\' ? 2 : 1);
				}

				if(p >= t.size() || t[p] != '{')
				{
					i = p < t.size() && t[p] == ';' ? p + 1 : p;
					continue;
				}

				if(c != '@')
				{
					count++;
					i = skip_block(t, p);
				}
				else if(depth < 16 && std::find(std::begin(holders), std::end(holders), name) != std::end(holders))
				{
					i = p + 1;
					count_style_rules(t, i, count, limit, depth + 1);
				}
				else
				{
					i = skip_block(t, p);
				}
			}
		}

		size_t style_rules_in(const std::string& text, size_t limit)
		{
			size_t i = 0;
			size_t count = 0;

			// a stray '}' at the top ends nothing
			while(i < text.size() && count < limit)
				count_style_rules(text, i, count, limit, 0);

			return count;
		}
	} // namespace

	void document::note_sheet(const char* how, int sheet, int scope, size_t selectors, size_t text_size, bool other)
	{
		if(!sheet || scope != 0) return;

		m_sheets_touched = true;

		const bool removed = !strcmp(how, "removed");
		if(!removed) m_sheet_records[sheet] = {selectors, text_size, other};

		char line[160];
		if(removed)
			snprintf(line, sizeof line, "sheet %d removed", sheet);
		else
			snprintf(line, sizeof line, "sheet %d %s: %zu bytes, %zu rules%s", sheet, how, text_size, selectors,
			         other ? ", other rules" : "");

		m_sheet_journal.emplace_back(line);
		if(m_sheet_journal.size() > 40) m_sheet_journal.pop_front();

		journal_line(line);
	}

	std::string document::repair_sheets()
	{
		if(!m_styles_parsed || !m_root) return {};

		std::unordered_map<int, size_t> now;
		for(const auto& sel : m_styles.selectors())
		{
			if(sel->m_scope == 0 && sel->m_sheet) now[sel->m_sheet]++;
		}

		std::vector<std::shared_ptr<el_link>> links;
		std::vector<element::ptr> stack{m_root};
		while(!stack.empty())
		{
			element::ptr el = stack.back();
			stack.pop_back();
			if(el->is_text() || el->is_comment()) continue;

			if(el->tag() == _link_)
			{
				if(auto link = std::dynamic_pointer_cast<el_link>(el)) links.push_back(link);
				continue;
			}

			// links there load nothing on purpose
			if(el->tag() == _noscript_ || el->tag() == _template_) continue;

			const auto& children = el->children();
			for(auto it = children.rbegin(); it != children.rend(); ++it)
				stack.push_back(*it);
		}

		std::string report;
		for(const auto& link : links)
		{
			// no text and nobody was told why: the result was dropped, or the load never started. Once per href.
			if(const char* why = nullptr; link->lost_load(&why))
			{
				const std::string href = link->get_attr("href", "");
				if(link->reload_sheet()) report += std::string(report.empty() ? "" : "; ") + href + " " + why + ", loaded again";
				continue;
			}

			if(!link->wants_sheet()) continue;

			std::string problem;
			const int sheet = link->m_sheet;
			if(!sheet)
				problem = "has no sheet";
			else if(auto rec = m_sheet_records.find(sheet); rec != m_sheet_records.end())
			{
				auto have = now.find(sheet);
				if(rec->second.selectors > 0 && have == now.end())
				{
					problem = "lost its " + std::to_string(rec->second.selectors) + " rules";
				}
				else if(rec->second.selectors == 0 && !rec->second.other && rec->second.text_size > 2048)
				{
					problem = "gave no rules";
				}
				else if(rec->second.selectors == 0 && rec->second.other && rec->second.text_size > 2048)
				{
					// fonts or keyframes came, the style rules did not (only the start of the text was parsed). A few
					// rules a browser drops (selectors of other engines) next to fonts are no loss.
					if(size_t rules = style_rules_in(link->css_text(), 8); rules >= 8)
						problem = "gave only its at-rules (fonts, keyframes), none of its " + std::to_string(rules) + "+ style rules";
				}
			}

			if(problem.empty()) continue;

			// the start of the text tells a page served in place of a sheet from a sheet
			std::string start = link->css_text().substr(0, 60);
			for(char& c : start)
			{
				if((unsigned char) c < 0x20) c = ' ';
			}

			// once for a text: a sheet that gives nothing the second time too is what it is
			if(!link->restore_sheet()) continue;

			report += std::string(report.empty() ? "" : "; ") + link->get_attr("href", "") + " (sheet " + std::to_string(sheet) + ", " +
			          std::to_string(link->css_text().size()) + " bytes, starts \"" + start + "\") " + problem + ", applied again";
		}

		if(size_t missing = m_styles.unindexed())
		{
			report +=
				std::string(report.empty() ? "" : "; ") + std::to_string(missing) + " selectors were missing from the index, made anew";
			m_styles.reindex();
			m_restyle_all = true;
			m_layout_dirty = true;
		}

		if(report.empty() && !needs_layout()) report = check_styles();
		if(report.empty()) return report;

		report += " | before:";
		for(const auto& line : m_sheet_journal)
			report += " [" + line + "]";

		return report;
	}

	// The other way a page can lose its styles: the rules are there and elements styled before they came never got them.
	// The first laid-out elements (the page's outer boxes) are matched again; one that misses a rule restyles all.
	std::string document::check_styles()
	{
		constexpr size_t limit = 64;
		size_t checked = 0;
		size_t stale = 0;
		std::string example;
		std::vector<element::ptr> stack{m_root};
		while(!stack.empty() && checked < limit)
		{
			element::ptr el = stack.back();
			stack.pop_back();

			html_tag* tag = el->as_html_tag();
			if(!tag || el->is_text() || el->is_comment() || el->is_anonymous()) continue;

			// no box: not styled yet (hidden subtrees wait) or not shown
			if(!el->get_render_item()) continue;

			checked++;
			const css_selector* first = nullptr;
			if(size_t n = tag->missing_rules(m_styles, &first))
			{
				if(stale++ == 0)
				{
					example = "<" + _s(el->tag());
					if(const char* cls = el->get_attr("class")) example += std::string(" class=\"") + cls + "\"";
					example += "> misses " + std::to_string(n) + " rules";
					if(first && first->source()) example += ", e.g. " + first->source()->selector();
				}
			}

			const auto& children = el->children();
			for(auto it = children.rbegin(); it != children.rend(); ++it)
				stack.push_back(*it);
		}

		if(!stale) return {};

		m_restyle_all = true;
		m_layout_dirty = true;
		return std::to_string(stale) + " of " + std::to_string(checked) + " elements were styled without rules that match them (" +
		       example + "), restyled all";
	}

	std::string document::sheet_stats() const
	{
		size_t selectors = 0;
		size_t compounds = 0;
		size_t attrs = 0;
		size_t plain = 0;
		size_t valued = 0;
		size_t listed = 0;
		size_t inner = 0;
		size_t with_names = 0;
		size_t name_ids = 0;
		size_t text = 0;
		size_t parsed = 0;
		size_t with_media = 0;
		size_t lone = 0;
		size_t body_bytes = 0;
		size_t in_groups = 0;
		size_t in_trees = 0;
		std::unordered_set<const void*> rules;
		std::unordered_set<const void*> bodies;

		// compounds and parts of each body once: copies of a selector share it
		std::function<void(const css_selector&, bool)> walk = [&](const css_selector& top, bool nested)
		{
			const css_selector_body* body = top.chain().body();
			if(!bodies.insert(body).second) return;

			body_bytes += body->bytes();
			for(css_compound_ref c = top.chain(); c; c = c.left())
			{
				(nested ? inner : compounds)++;
				for(const auto& a : c.attrs())
				{
					attrs++;
					if(!a.selector_list().empty())
					{
						listed++;
						for(const auto& s : a.selector_list())
							walk(*s, true);
					}
					else if(!a.value().empty() || a.a() || a.b())
						valued++;
					else
						plain++;
				}
			}
		};

		for(const auto& sel : m_styles.selectors())
		{
			selectors++;

			if(sel->m_scope >= scope_group_base)
				in_groups++;
			else if(sel->m_scope > 0)
				in_trees++;

			if(!sel->has_left() && sel->right().m_attrs.size() <= 1) lone++;
			if(sel->m_ancestor_names)
			{
				with_names++;
				name_ids += sel->m_ancestor_names->ids.size();
			}

			walk(*sel, false);
			if(!sel->m_rule || !rules.insert(sel->m_rule.get()).second) continue;

			if(sel->m_rule->media) with_media++;
			text += sel->m_rule->source.packed.size();
			if(sel->m_rule->decls.parsed()) parsed++;
		}

		char buf[1000];
		int n = snprintf(
			buf, sizeof buf,
			"selectors %zu (in scope groups %zu, in trees of their own %zu; groups %zu, grouped trees %zu, trees of their own %zu; "
			"one compound with at most one part: %zu), bodies %zu (%zu KB): compounds %zu + %zu inside :is()/:not(), parts %zu (plain %zu, "
			"with a value %zu, "
			"with a list %zu), ancestor names on %zu (%zu ids); rules %zu (with media %zu), declarations parsed for %zu, "
			"rule text %zu KB; index %zu KB; bytes each: selector %zu, part %zu, rule %zu (declarations %zu, source %zu)",
			selectors, in_groups, in_trees, m_groups.size(), m_grouped.size(), m_direct_scopes.size(), lone, bodies.size(),
			body_bytes / 1024, compounds, inner, attrs, plain, valued, listed, with_names, name_ids, rules.size(), with_media, parsed,
			text / 1024, m_styles.index_bytes() / 1024, sizeof(css_selector), sizeof(css_attribute_selector), sizeof(css_rule_info),
			sizeof(rule_declarations), sizeof(rule_source));

		// groups no tree uses any more (kept for components on their way to their full set) and groups that borrow
		// another group's selectors instead of copying them (see scope groups)
		size_t empty_groups = 0;
		size_t in_empty = 0;
		size_t borrowing = 0;

		std::unordered_map<int, size_t> per_scope;
		for(const auto& sel : m_styles.selectors())
		{
			if(sel->m_scope >= scope_group_base) per_scope[sel->m_scope]++;
		}

		for(const auto& [id, g] : m_groups)
		{
			if(g.members <= 0)
			{
				empty_groups++;
				in_empty += per_scope[id];
			}

			borrowing += g.borrowed != 0;
		}

		if(n > 0 && (size_t) n < sizeof buf)
			snprintf(buf + n, sizeof buf - n, "; groups not used %zu (%zu selectors), groups borrowing %zu", empty_groups, in_empty,
			         borrowing);

		return buf;
	}

	void document::debug_lose_sheet(bool fonts_only)
	{
		for(auto& [sheet, rec] : m_sheet_records)
		{
			if(!rec.selectors || (fonts_only && !rec.other)) continue;

			// as if the parse had given no style rules: the record says so too
			if(fonts_only) rec.selectors = 0;

			css_selector::vector removed;
			m_styles.remove_sheet(sheet, removed);
			m_new_selectors.insert(m_new_selectors.end(), removed.begin(), removed.end());

			m_sheets_touched = true;
			m_layout_dirty = true;
			return;
		}
	}
} // namespace yurba::html
