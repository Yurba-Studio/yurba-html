// document style sheets: sheet ids, web fonts, replacing and grouping sheets, the parsed sheet cache, media lists.
#include <atomic>
#include <climits>
#include <queue>
#include <set>
#include <chrono>
#include <mutex>
#include <thread>
#include "html.h"
#include "document.h"
#include "css_parser.h"
#include "document_container.h"
#include "element_animations.h"
#include "el_anchor.h"
#include "el_base.h"
#include "el_body.h"
#include "el_break.h"
#include "el_cdata.h"
#include "el_comment.h"
#include "el_control.h"
#include "el_meter.h"
#include "el_div.h"
#include "el_font.h"
#include "el_image.h"
#include "el_canvas.h"
#include "el_media.h"
#include "el_iframe.h"
#include "el_embed.h"
#include "el_svg.h"
#include "el_link.h"
#include "el_para.h"
#include "el_script.h"
#include "el_space.h"
#include "el_style.h"
#include "el_table.h"
#include "el_td.h"
#include "el_text.h"
#include "el_title.h"
#include "el_tr.h"
#include <lexbor/dom/interfaces/character_data.h>
#include <lexbor/dom/interfaces/processing_instruction.h>
#include <lexbor/html/html.h>
#include <lexbor/html/interfaces/template_element.h>
#include <lexbor/html/tag.h>
#include "html_tag.h"
#include "render_block.h"
#include "render_inline_context.h"
#include "render_inline.h"
#include "render_item.h"
#include "render_table.h"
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
        if(families.empty()) return;
        for(auto it = m_fonts.begin(); it != m_fonts.end();)
        {
            // the key starts with the family list
            std::string list = lowcase(it->first.substr(0, it->first.find('\0')));
            bool        uses = std::any_of(families.begin(), families.end(),
                                           [&](const std::string& f) { return !f.empty() && list.contains(f); });
            if(uses)
            {
                if(it->second.font) m_retired_fonts.push_back(it->second.font);
                if(m_last_font == &it->second) m_last_font = nullptr;
                it = m_fonts.erase(it);
            } else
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
            } else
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
            for(auto& css : m_css) css.copy_of = -1;
            m_early_sheets.clear();
        }
        // a grouped tree's sheet has no own selectors
        if(remove_grouped_sheet(sheet)) return;
        css_selector::vector removed;
        m_styles.remove_sheet(sheet, removed);
        if(m_styles.take_layers_changed())
        {
            m_restyle_all  = true;
            m_layout_dirty = true;
        }
        if(removed.empty()) return;
        // Those removed now leave the queue of the added ones; they are queued again below as removed. The sheet's
        // id is not the test: a sheet replaced twice before a render keeps its id, and the selectors its first
        // replacement removed were dropped from the queue here, so their elements kept the old styles.
        std::unordered_set<const css_selector*> gone;
        for(const auto& s : removed) gone.insert(s.get());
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
        m_replace_after  = INT_MIN;
        m_replace_css_at = -1;
        for(const auto& sel : m_styles.selectors())
        {
            if(sel->m_sheet == sheet && (m_replace_after == INT_MIN || sel->m_order - 1 < m_replace_after)) m_replace_after = sel->m_order - 1;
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
        m_replace_after  = INT_MIN;
        m_replace_css_at = -1;
    }

    namespace
    {
        // 1: a comes before b in tree order, 0: after, -1: not in one tree
        int tree_precedes(const element* a, const element* b)
        {
            std::vector<const element*> pa, pb;
            for(const element* e = a; e; e = e->parent().get()) pa.push_back(e);
            for(const element* e = b; e; e = e->parent().get()) pb.push_back(e);
            if(pa.empty() || pb.empty() || pa.back() != pb.back()) return -1;
            // from the root down to the first ancestors that differ
            size_t i = pa.size(), j = pb.size();
            while(i > 0 && j > 0 && pa[i - 1] == pb[j - 1]) i--, j--;
            if(i == 0) return 1; // a is an ancestor of b
            if(j == 0) return 0;
            const element* common = pa[i]; // the first shared ancestor
            for(const auto& child : common->children())
            {
                if(child.get() == pa[i - 1]) return 1;
                if(child.get() == pb[j - 1]) return 0;
            }
            return -1;
        }
    }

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
            scope     = host ? host->tree_scope() : 0;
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
        auto it = m_sheet_owners.find(other);
        if(it == m_sheet_owners.end()) return false;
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
            for(const auto& sel : fresh) mine.insert(sel.get());
            std::unordered_map<int, bool> follows;
            int  first_later = INT_MAX;
            bool any_later   = false;
            const int scope  = fresh.front()->m_scope;
            for(const auto& sel : m_styles.selectors())
            {
                // other trees' rules (a shadow root's, the user agent's) keep their places
                if(mine.contains(sel.get()) || sel->m_scope != scope) continue;
                auto it = follows.find(sel->m_sheet);
                if(it == follows.end()) it = follows.emplace(sel->m_sheet, sel->m_sheet != sheet && sheet_follows(owner.get(), sel->m_sheet)).first;
                if(it->second)
                {
                    any_later   = true;
                    first_later = std::min(first_later, sel->m_order);
                } else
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

    const std::vector<std::shared_ptr<css_selector>>& document::selection_selectors() const
    {
        const auto& all = m_styles.selectors();
        if(m_styles.version() != m_selection_selectors_count)
        {
            static const string_id selection = _id("selection");
            m_selection_selectors.clear();
            for(const auto& sel : all)
            {
                for(const auto& a : sel->right().m_attrs)
                {
                    if(a.type == select_pseudo_element && a.name == selection)
                    {
                        m_selection_selectors.push_back(sel);
                        break;
                    }
                }
            }
            m_selection_selectors_count = m_styles.version();
        }
        return m_selection_selectors;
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
            sel->m_rule        = model->m_rule;
            sel->m_scope       = model->m_scope;
            sel->m_sheet       = model->m_sheet;
            sel->m_layer       = model->m_layer;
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

    // YURBA_HTML_SHEET_JOURNAL=<file>: the sheet journal's lines, for tests and diagnostics
    static void journal_line(const char* line)
    {
        static const char* journal_file = getenv("YURBA_HTML_SHEET_JOURNAL");
        if(!journal_file || !*journal_file) return;
        if(FILE* f = fopen(journal_file, "ab"))
        {
            fprintf(f, "%s\n", line);
            fclose(f);
        }
    }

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
                if(t[i] == '\\') i++;
                else if(t[i] == '{') depth++;
                else if(t[i] == '}' && --depth == 0) return i + 1;
                i++;
            }
            return t.size();
        }

        // Counts the style rules of a list of rules from i to its '}' (or the end), up to limit: the rules at its top
        // and in the at-rules that hold rules (@media and the like); the blocks of other at-rules (@font-face,
        // @keyframes, @property, @page) are skipped. i ends past the list's '}'.
        void count_style_rules(const std::string& t, size_t& i, size_t& count, size_t limit, int depth)
        {
            static const char* const holders[] = {"media", "supports", "layer", "container", "scope", "document", "-moz-document", "starting-style"};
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
                    while(n < t.size() && (isalnum((unsigned char) t[n]) || t[n] == '-' || t[n] == '_')) n++;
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
                } else if(depth < 16 && std::find(std::begin(holders), std::end(holders), name) != std::end(holders))
                {
                    i = p + 1;
                    count_style_rules(t, i, count, limit, depth + 1);
                } else
                {
                    i = skip_block(t, p);
                }
            }
        }

        size_t style_rules_in(const std::string& text, size_t limit)
        {
            size_t i = 0, count = 0;
            // a stray '}' at the top ends nothing
            while(i < text.size() && count < limit) count_style_rules(text, i, count, limit, 0);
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
        if(removed) snprintf(line, sizeof line, "sheet %d removed", sheet);
        else snprintf(line, sizeof line, "sheet %d %s: %zu bytes, %zu rules%s", sheet, how, text_size, selectors, other ? ", other rules" : "");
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
        std::vector<element::ptr>             stack{m_root};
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
            for(auto it = children.rbegin(); it != children.rend(); ++it) stack.push_back(*it);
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
            const int   sheet = link->m_sheet;
            if(!sheet) problem = "has no sheet";
            else if(auto rec = m_sheet_records.find(sheet); rec != m_sheet_records.end())
            {
                auto have = now.find(sheet);
                if(rec->second.selectors > 0 && have == now.end())
                {
                    problem = "lost its " + std::to_string(rec->second.selectors) + " rules";
                } else if(rec->second.selectors == 0 && !rec->second.other && rec->second.text_size > 2048)
                {
                    problem = "gave no rules";
                } else if(rec->second.selectors == 0 && rec->second.other && rec->second.text_size > 2048)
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
            report += std::string(report.empty() ? "" : "; ") + std::to_string(missing) + " selectors were missing from the index, made anew";
            m_styles.reindex();
            m_restyle_all  = true;
            m_layout_dirty = true;
        }
        if(report.empty() && !needs_layout()) report = check_styles();
        if(report.empty()) return report;
        report += " | before:";
        for(const auto& line : m_sheet_journal) report += " [" + line + "]";
        return report;
    }

    // The other way a page can lose its styles: the rules are there and elements styled before they came never got them.
    // The first laid-out elements (the page's outer boxes) are matched again; one that misses a rule restyles all.
    std::string document::check_styles()
    {
        constexpr size_t          limit   = 64;
        size_t                    checked = 0, stale = 0;
        std::string               example;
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
            for(auto it = children.rbegin(); it != children.rend(); ++it) stack.push_back(*it);
        }
        if(!stale) return {};
        m_restyle_all  = true;
        m_layout_dirty = true;
        return std::to_string(stale) + " of " + std::to_string(checked) + " elements were styled without rules that match them (" +
               example + "), restyled all";
    }

    std::string document::sheet_stats() const
    {
        size_t selectors = 0, compounds = 0, attrs = 0, plain = 0, valued = 0, listed = 0, inner = 0, with_names = 0, name_ids = 0;
        size_t text = 0, parsed = 0, with_media = 0, lone = 0, body_bytes = 0, in_groups = 0, in_trees = 0;
        std::unordered_set<const void*> rules, bodies;
        // compounds and parts of each body once: copies of a selector share it
        std::function<void(const css_selector&, bool)> walk = [&](const css_selector& top, bool nested) {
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
                        for(const auto& s : a.selector_list()) walk(*s, true);
                    } else if(!a.value().empty() || a.a() || a.b()) valued++;
                    else plain++;
                }
            }
        };
        for(const auto& sel : m_styles.selectors())
        {
            selectors++;
            if(sel->m_scope >= scope_group_base) in_groups++;
            else if(sel->m_scope > 0) in_trees++;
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
        int  n = snprintf(buf, sizeof buf,
                 "selectors %zu (in scope groups %zu, in trees of their own %zu; groups %zu, grouped trees %zu, trees of their own %zu; "
                 "one compound with at most one part: %zu), bodies %zu (%zu KB): compounds %zu + %zu inside :is()/:not(), parts %zu (plain %zu, with a value %zu, "
                 "with a list %zu), ancestor names on %zu (%zu ids); rules %zu (with media %zu), declarations parsed for %zu, "
                 "rule text %zu KB; index %zu KB; bytes each: selector %zu, part %zu, rule %zu (declarations %zu, source %zu)",
                 selectors, in_groups, in_trees, m_groups.size(), m_grouped.size(), m_direct_scopes.size(), lone, bodies.size(), body_bytes / 1024, compounds, inner, attrs, plain, valued, listed, with_names, name_ids,
                 rules.size(), with_media, parsed, text / 1024, m_styles.index_bytes() / 1024,
                 sizeof(css_selector), sizeof(css_attribute_selector), sizeof(css_rule_info), sizeof(rule_declarations), sizeof(rule_source));
        // groups no tree uses any more (kept for components on their way to their full set) and groups that borrow
        // another group's selectors instead of copying them (see scope groups)
        size_t empty_groups = 0, in_empty = 0, borrowing = 0;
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
            snprintf(buf + n, sizeof buf - n, "; groups not used %zu (%zu selectors), groups borrowing %zu", empty_groups, in_empty, borrowing);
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
            m_layout_dirty   = true;
            return;
        }
    }

    // a node moved within the same task keeps its sheet
    void document::check_sheets()
    {
        clear_style_cache();
        if(!m_check_sheets) return;
        m_check_sheets = false;
        std::vector<std::pair<int, element::ptr>> gone;
        for(auto it = m_sheet_owners.begin(); it != m_sheet_owners.end(); ++it)
        {
            auto el = it->second.lock();
            element::ptr top = el;
            while(top && top->parent()) top = top->parent();
            if(!el || top != m_root) gone.emplace_back(it->first, el);
        }
        for(const auto& [sheet, el] : gone)
        {
            if(auto style = dynamic_cast<el_style*>(el.get())) style->sheet_removed();
            else if(auto link = dynamic_cast<el_link*>(el.get())) link->sheet_removed();
            else remove_stylesheet(sheet);
        }
    }

    void document::sweep_sheet_hosts()
    {
        std::vector<int> gone;
        for(const auto& [sheet, host] : m_sheet_hosts)
        {
            if(host.expired()) gone.push_back(sheet);
        }
        for(int sheet : gone) remove_stylesheet(sheet);
        for(auto it = m_shadow_hosts.begin(); it != m_shadow_hosts.end();)
        {
            if(it->second.expired())
            {
                m_keyframes.erase(it->first);
                it = m_shadow_hosts.erase(it);
            } else
            {
                ++it;
            }
        }
        m_sheet_hosts_sweep = std::max<size_t>(64, m_sheet_hosts.size() * 2);
    }

    namespace
    {
        // sheets parsed ahead (preload scanner), or once for several identical <link>s; kept briefly
        struct preparsed_entry
        {
            std::shared_ptr<const std::string>    text;
            std::string                           baseurl;
            document_mode                         mode;
            std::shared_future<raw_rule::vector>  rules;
            std::chrono::steady_clock::time_point made;
        };
        std::mutex                   g_preparsed_mutex;
        std::vector<preparsed_entry> g_preparsed;

        // unclaimed parses expire after 10 s, oldest first past 32 MB of text; under g_preparsed_mutex
        void prune_preparsed()
        {
            const auto now   = std::chrono::steady_clock::now();
            size_t     bytes = 0;
            for(size_t i = g_preparsed.size(); i-- > 0;)
            {
                bytes += g_preparsed[i].text->size();
                if(now - g_preparsed[i].made > std::chrono::seconds(5) || bytes > (32u << 20))
                    g_preparsed.erase(g_preparsed.begin() + (std::ptrdiff_t) i);
            }
        }

        // Where a sheet can be cut into about `parts` pieces that parse to the same rules as the whole: right after a
        // '}' that closes a top-level rule's block. Comments, strings, escapes and unquoted url() are skipped; a closer
        // that doesn't match the innermost open block is an ordinary token, as in the parser (":is(a{b}) {}" has a
        // block inside the parentheses), and so is a '}' at the top level.
        std::vector<size_t> sheet_cuts(const std::string& text, size_t parts)
        {
            std::vector<size_t> cuts;
            if(parts < 2) return cuts;
            const size_t step = text.size() / parts;
            size_t       next = step;
            std::string  open; // the blocks open at the scan position
            for(size_t i = 0; i < text.size(); i++)
            {
                const char c = text[i];
                switch(c)
                {
                case '\\':
                    i++;
                    break;
                case '/':
                    if(i + 1 < text.size() && text[i + 1] == '*')
                    {
                        size_t end = text.find("*/", i + 2);
                        if(end == std::string::npos) return cuts;
                        i = end + 1;
                    }
                    break;
                case '"':
                case '\'':
                    // to the quote, or to a newline (a bad string)
                    for(i++; i < text.size() && text[i] != c && text[i] != '\n'; i++)
                    {
                        if(text[i] == '\\') i++;
                    }
                    break;
                case '(':
                    // an unquoted url() may hold braces
                    if(i >= 3 && (text[i - 3] | 0x20) == 'u' && (text[i - 2] | 0x20) == 'r' && (text[i - 1] | 0x20) == 'l')
                    {
                        size_t j = i + 1;
                        while(j < text.size() && (text[j] == ' ' || text[j] == '\t' || text[j] == '\n' || text[j] == '\r' || text[j] == '\f')) j++;
                        if(j < text.size() && text[j] != '"' && text[j] != '\'')
                        {
                            for(; j < text.size() && text[j] != ')'; j++)
                            {
                                if(text[j] == '\\') j++;
                            }
                            i = j;
                            break;
                        }
                    }
                    open.push_back('(');
                    break;
                case '[':
                case '{':
                    open.push_back(c);
                    break;
                case ')':
                case ']':
                case '}':
                    if(!open.empty() && open.back() == (c == ')' ? '(' : c == ']' ? '[' : '{'))
                    {
                        open.pop_back();
                        if(c == '}' && open.empty() && i + 1 >= next && i + 1 < text.size())
                        {
                            cuts.push_back(i + 1);
                            if(cuts.size() + 1 >= parts) return cuts;
                            next = i + 1 + step;
                        }
                    }
                    break;
                }
            }
            return cuts;
        }

        // A sheet's raw rules with their selectors parsed; a big sheet in pieces on several threads (YouTube's 3.2 MB
        // one took 75 ms on one, the first layout after the browser's start waited ~40 ms of it).
        raw_rule::vector parse_raw_rules(const std::string& text, const std::string& baseurl, document_mode mode, unsigned tag)
        {
            constexpr size_t piece = 512u << 10;
            const size_t     cores = std::max(1u, std::thread::hardware_concurrency());
            const size_t     parts = std::min<size_t>({text.size() / piece + 1, 4, cores > 2 ? cores - 1 : 1});
            const auto       cuts  = sheet_cuts(text, parts);
            auto parse = [&baseurl, mode](const std::string& part) {
                raw_rule::vector rules;
                {
                    scratch_scope scratch;
                    rules = css_parser::parse_stylesheet(part, true);
                }
                css::preparse_rules(rules, baseurl, mode);
                return rules;
            };
            if(cuts.empty()) return parse(text);
            std::vector<std::future<raw_rule::vector>> rest;
            for(size_t i = 0; i < cuts.size(); i++)
            {
                const size_t end = i + 1 < cuts.size() ? cuts[i + 1] : text.size();
                rest.push_back(std::async(std::launch::async, [&parse, &text, from = cuts[i], end, tag]() {
                    struct untag
                    {
                        ~untag() { set_thread_tag(0); }
                    } after_done; // destroyed after worker_done
                    set_thread_tag(tag);
                    worker_done done;
                    return parse(text.substr(from, end - from));
                }));
            }
            raw_rule::vector rules = parse(text.substr(0, cuts[0]));
            for(auto& f : rest)
            {
                raw_rule::vector more = f.get();
                rules.insert(rules.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
            }
            return rules;
        }

        std::shared_future<raw_rule::vector> start_preparse(std::shared_ptr<const std::string> text, std::string baseurl,
                                                            document_mode mode, unsigned tag)
        {
            return std::async(std::launch::async,
                              [text = std::move(text), baseurl = std::move(baseurl), mode, tag]() {
                                  struct untag
                                  {
                                      ~untag() { set_thread_tag(0); }
                                  } after_done; // destroyed after worker_done
                                  // allocate under the starting thread's tag, so the memory is charged to the tab
                                  set_thread_tag(tag);
                                  worker_done done;
                                  return parse_raw_rules(*text, baseurl, mode, tag);
                              })
                .share();
        }
    } // namespace

    // Takes the preparse for this text, or with start begins a new one. Each parse serves one sheet only:
    // parse_style_rule moves the selectors and declarations out of the rules.
    std::shared_future<raw_rule::vector> document::preparsed_sheet(std::string text, const std::string& baseurl,
                                                                    document_mode mode, bool start)
    {
        {
            std::lock_guard<std::mutex> guard(g_preparsed_mutex);
            prune_preparsed();
            for(auto it = g_preparsed.begin(); it != g_preparsed.end(); ++it)
            {
                if(it->mode == mode && it->text->size() == text.size() && it->baseurl == baseurl && *it->text == text)
                {
                    auto rules = it->rules;
                    g_preparsed.erase(it);
                    return rules;
                }
            }
        }
        if(!start) return {};
        return start_preparse(std::make_shared<const std::string>(std::move(text)), baseurl, mode, thread_tag());
    }

    void document::trim_preparsed()
    {
        {
            std::lock_guard<std::mutex> g(g_preparsed_mutex);
            prune_preparsed();
        }
        std::vector<preclone_entry> gone;
        std::lock_guard<std::mutex> g(g_preclone_mutex);
        prune_preclones(gone);
    }

    void document::preparse_stylesheet(std::string text, const std::string& baseurl, document_mode mode, unsigned tag)
    {
        if(text.size() <= 4096) return;
        // parsed by an earlier document: copies of its rules instead of a parse
        if(only_rule_sheet(text) && !has_layer_rule(text))
        {
            if(auto cached = find_cached_sheet(std::hash<std::string>()(text), text, baseurl, "", mode))
            {
                auto                        clone = start_clone(std::move(cached), tag);
                clone->preload                    = true;
                std::vector<preclone_entry> gone;
                std::lock_guard<std::mutex> guard(g_preclone_mutex);
                prune_preclones(gone);
                g_preclones.push_back({std::move(clone), std::chrono::steady_clock::now()});
                return;
            }
        }
        auto shared = std::make_shared<const std::string>(std::move(text));
        auto rules  = start_preparse(shared, baseurl, mode, tag);
        std::lock_guard<std::mutex> guard(g_preparsed_mutex);
        prune_preparsed();
        g_preparsed.push_back({std::move(shared), baseurl, mode, std::move(rules), std::chrono::steady_clock::now()});
    }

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
        const int            id    = new_group_on(base);
        const int            sheet = new_sheet_id();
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
            g.base         = base;
            g.borrowed     = borrowed;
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
        int before = INT_MIN, after = INT_MAX;
        for(const auto& sel : m_styles.selectors())
        {
            if(sel->m_scope == home) after = std::min(after, sel->m_order);
            else if(sel->m_scope >= scope_group_base && std::ranges::contains(*below, sel->m_scope)) before = std::max(before, sel->m_order);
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
        std::unordered_map<int, int>              first;   // scope -> its lowest order now
        std::unordered_map<int, std::vector<int>> after_it; // scope -> scopes that must come after it
        std::unordered_map<int, int>              waiting; // scope -> scopes before it not placed yet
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
        const int id        = new_group(key);
        m_groups[id].key    = key;
        m_group_by_key[key] = id;
        return id;
    }

    // group 0 = none; an empty group is dropped with its selectors
    void document::move_to_group(int scope, int group)
    {
        int old = 0;
        {
            auto& gs = m_grouped[scope];
            old      = gs.group;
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
            const int base = it->second.base, borrowed = it->second.borrowed;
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
        css_text&           css   = m_css.back();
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
            for(const auto& s : it->second.sheets) key.push_back(s.second);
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
        } else
        {
            // new text: parse into a new group based on the group of the tree's earlier sheets
            target                 = new_group_on(key.empty() ? 0 : group_for(key));
            const int    sheet     = new_sheet_id();
            const size_t first     = m_styles.selectors().size();
            auto&           tree_keyframes = m_keyframes[css.scope];
            auto            keyframes      = tree_keyframes;
            keyframes_scope kf_scope(this, css.scope);
            m_styles.set_parsing_sheet(sheet);
            auto pre = css.text.size() > 4096 ? preparsed_sheet(css.text, css.baseurl, m_mode, false)
                                              : std::shared_future<raw_rule::vector>();
            if(pre.valid()) m_styles.parse_css_rules(pre.get(), css.baseurl, shared_from_this(), media_list);
            else m_styles.parse_css_stylesheet(css.text, css.baseurl, shared_from_this(), media_list);
            m_styles.set_parsing_sheet(0);
            shared_sheet fresh{css.text, css.baseurl, css.media, {}, {}};
            for(size_t i = first; i < m_styles.selectors().size(); i++)
            {
                const auto& s = m_styles.selectors()[i];
                s->m_scope    = target;
                s->m_sheet    = sheet;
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
            entry               = &m_shared_sheets.emplace(hash, std::move(fresh))->second;
            key.push_back(entry);
            scope_group& g = m_groups[target];
            g.key          = key;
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
        element::ptr host = shadow_host(scope), top = host;
        while(top && top->parent()) top = top->parent();
        if(!host || top != m_root)
        {
            for(const auto& s : m_grouped[scope].sheets) m_grouped_sheets.erase(s.first);
            m_grouped[scope].sheets.clear();
            move_to_group(scope, 0);
            return true;
        }
        std::vector<const shared_sheet*> key;
        auto& sheets = m_grouped[scope].sheets;
        std::erase_if(sheets, [sheet](const auto& s) { return s.first == sheet; });
        for(const auto& s : sheets) key.push_back(s.second);
        move_to_group(scope, key.empty() ? 0 : group_for(key));
        return true;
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
        for(size_t i = first; i < m_user_css.selectors().size(); i++) m_new_selectors.push_back(m_user_css.selectors()[i]);
        m_user_css.sort_selectors();
    }

    void document::add_stylesheet(const char* str, const char* baseurl, const char* media, int scope, int sheet)
    {
        clear_style_cache();
        if(scope > 0 && sheet && !m_sheet_owners.contains(sheet) && !m_sheet_hosts.contains(sheet))
        {
            if(auto host = shadow_host(scope))
            {
                m_sheet_hosts[sheet] = host;
                if(m_sheet_hosts.size() >= m_sheet_hosts_sweep) sweep_sheet_hosts();
            }
        }
        if(str && str[0])
        {
            // before the first parse m_css is the cascade order: rules added to a sheet, or its new text, go to the
            // sheet's place
            if(!m_styles_parsed && sheet)
            {
                int at = m_replace_css_at;
                if(at < 0)
                {
                    // before the first sheet of the same tree after this <style>: a shadow root's sheets keep their
                    // place against the document's
                    if(auto owner = style_sheet_owner(sheet))
                    {
                        for(size_t i = 0; i < m_css.size(); i++)
                        {
                            if(m_css[i].sheet == sheet || !m_css[i].sheet || m_css[i].scope != scope ||
                               !sheet_follows(owner.get(), m_css[i].sheet))
                                continue;
                            at = static_cast<int>(i);
                            break;
                        }
                    }
                }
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
                    m_early_sheets.emplace(h, early_sheet{m_css.size() - 1, pre ? std::shared_ptr<const std::string>(pre->cached, &pre->cached->text)
                                                                                : std::make_shared<const std::string>(css.text)});
                }
                if(css.text.size() > 4096)
                {
                    // a sheet an earlier document parsed: its rules are copied on the pool for finalize; one that may go
                    // to the cache keeps its text for it
                    if(pre) css.clone = std::move(pre);
                    else if(!css.cache_hash) css.rules = preparsed_sheet(std::move(css.text), css.baseurl, m_mode, true), css.text.clear();
                    else if(auto cached = find_cached_sheet(css.cache_hash, css.text, css.baseurl, css.media, m_mode))
                        css.clone = start_clone(std::move(cached), thread_tag());
                    else css.rules = preparsed_sheet(css.text, css.baseurl, m_mode, true);
                }
            } else
            {
                // new fonts or keyframes can affect any element
                const auto&                css = m_css.back();
                media_query_list_list::ptr media_list;
                if(css.media != "")
                {
                    auto mq_list = parse_media_query_list(css.media, shared_from_this());
                    media_list   = std::make_shared<media_query_list_list>();
                    media_list->add(mq_list);
                }
                static const bool no_sharing = getenv("YURBA_HTML_NO_SHEET_SHARING") != nullptr;
                static const bool no_groups  = no_sharing || getenv("YURBA_HTML_NO_SCOPE_GROUPS") != nullptr;
                if(css.scope > 0 && !no_groups && !m_direct_scopes.contains(css.scope) && add_grouped_sheet(media_list))
                {
                    std::string().swap(m_css.back().text);
                    m_layout_dirty = true;
                    return;
                }
                // same text in another shadow tree: copy the rules parsed for the first one
                uint64_t text_hash = 0;
                if(!no_sharing && css.text.size() > 256)
                {
                    text_hash = std::hash<std::string>()(css.text);
                    auto range = m_shared_sheets.equal_range(text_hash);
                    for(auto it = range.first; it != range.second; ++it)
                    {
                        const shared_sheet& shared = it->second;
                        if(shared.text != css.text || shared.baseurl != css.baseurl || shared.media != css.media) continue;
                        css_selector::vector added;
                        m_styles.add_copies(shared.selectors, css.scope, css.sheet, added);
                        for(const auto& [name, rule] : shared.keyframes)
                        {
                            auto& current = m_keyframes[css.scope][name];
                            if(current != rule)
                            {
                                current = rule;
                                m_new_keyframes.push_back(name);
                            }
                        }
                        m_new_selectors.insert(m_new_selectors.end(), added.begin(), added.end());
                        place_sheet_rules(css.sheet, added);
                        note_sheet("copied", css.sheet, css.scope, added.size(), css.size, !shared.keyframes.empty());
                        std::string().swap(m_css.back().text);
                        m_styles.sort_selectors();
                        m_layout_dirty = true;
                        return;
                    }
                }
                // the same sheet in an earlier document
                if(text_hash != 0 && only_rule_sheet(css.text) && !has_layer_rule(css.text))
                {
                    auto cached = find_cached_sheet(text_hash, css.text, css.baseurl, css.media, m_mode);
                    css_selector::vector added;
                    if(cached && css::clone_selectors(cached->selectors, m_container, added))
                    {
                        for(const auto& sel : added)
                        {
                            sel->m_scope = css.scope;
                            sel->m_sheet = css.sheet;
                            sel->add_media_to_doc(this);
                        }
                        m_styles.add_cloned(added);
                        for(const auto& [name, rule] : cached->keyframes)
                        {
                            auto& current = m_keyframes[css.scope][name];
                            if(current != rule)
                            {
                                current = rule;
                                m_new_keyframes.push_back(name);
                            }
                        }
                        for(const auto& [name, prop] : cached->properties) register_property(name, prop, true);
                        m_new_selectors.insert(m_new_selectors.end(), added.begin(), added.end());
                        place_sheet_rules(css.sheet, added);
                        note_sheet("copied from an earlier page", css.sheet, css.scope, added.size(), css.size,
                                   !cached->keyframes.empty() || !cached->properties.empty());
                        m_shared_sheets.emplace(text_hash, shared_sheet{css.text, css.baseurl, css.media, added, cached->keyframes});
                        std::string().swap(m_css.back().text);
                        m_styles.sort_selectors();
                        m_layout_dirty = true;
                        return;
                    }
                }
                const bool  shareable  = text_hash != 0 && only_rule_sheet(css.text);
                std::string share_text = shareable ? css.text : std::string();
                size_t first     = m_styles.selectors().size();
                size_t fonts     = m_font_faces.size();
                auto&  tree_keyframes = m_keyframes[css.scope];
                auto   keyframes = tree_keyframes;
                keyframes_scope kf_scope(this, css.scope);
                size_t properties = m_registered_properties.size();
                std::vector<std::pair<string_id, registered_property>> registered;
                m_property_record = shareable ? &registered : nullptr;
                m_styles.set_parsing_sheet(css.sheet);
                // script-added sheets are parsed on the pool
                auto pre = css.text.size() > 4096 ? preparsed_sheet(css.text, css.baseurl, m_mode, false)
                                                  : std::shared_future<raw_rule::vector>();
                if(pre.valid()) m_styles.parse_css_rules(pre.get(), css.baseurl, shared_from_this(), media_list);
                else m_styles.parse_css_stylesheet(css.text, css.baseurl, shared_from_this(), media_list);
                std::string().swap(m_css.back().text);
                m_styles.set_parsing_sheet(0);
                m_property_record = nullptr;
                note_sheet(pre.valid() ? "parsed ahead, applied" : "parsed", css.sheet, css.scope, m_styles.selectors().size() - first, css.size,
                           m_font_faces.size() != fonts || m_registered_properties.size() != properties || tree_keyframes.size() != keyframes.size());
                css_selector::vector parsed;
                for(size_t i = first; i < m_styles.selectors().size(); i++)
                {
                    m_styles.selectors()[i]->m_scope = css.scope;
                    m_styles.selectors()[i]->m_sheet = css.sheet;
                    m_new_selectors.push_back(m_styles.selectors()[i]);
                    parsed.push_back(m_styles.selectors()[i]);
                }
                place_sheet_rules(css.sheet, parsed);
                // the registered properties are the document's already: copies in other trees need only the selectors
                if(shareable && m_font_faces.size() == fonts)
                {
                    shared_sheet entry{std::move(share_text), css.baseurl, css.media, std::move(parsed), {}};
                    for(const auto& kf : tree_keyframes)
                    {
                        auto old = keyframes.find(kf.first);
                        if(old == keyframes.end() || old->second != kf.second) entry.keyframes.emplace_back(kf.first, kf.second);
                    }
                    // layers are numbered per document: a sheet with @layer is parsed again
                    if(!has_layer_rule(entry.text))
                    {
                        auto       cached = std::make_shared<cached_sheet>();
                        const bool cloned = css::clone_selectors(entry.selectors, nullptr, cached->selectors);
                        char       note[96];
                        snprintf(note, sizeof note, "sheet %d %s the cache of parsed sheets: %zu bytes", css.sheet, cloned ? "put in" : "can't go to",
                                 entry.text.size());
                        journal_line(note);
                        if(cloned)
                        {
                            cached->hash      = text_hash;
                            cached->text      = entry.text;
                            cached->baseurl   = entry.baseurl;
                            cached->media     = entry.media;
                            cached->mode       = m_mode;
                            cached->keyframes  = entry.keyframes;
                            cached->properties = std::move(registered);
                            store_cached_sheet(std::move(cached));
                        }
                    }
                    m_shared_sheets.emplace(text_hash, std::move(entry));
                }
                m_styles.sort_selectors();
                // a new layer renumbers the others but keeps their order, so restyling what the new rules match is enough
                // (each restyle re-matches the element whole)
                static const bool layers_all = getenv("YURBA_HTML_LAYERS_RESTYLE_ALL") != nullptr;
                if(m_styles.take_layers_changed() && layers_all) m_restyle_all = true;
                for(const auto& kf : tree_keyframes)
                {
                    auto old = keyframes.find(kf.first);
                    if(old == keyframes.end() || old->second != kf.second) m_new_keyframes.push_back(kf.first);
                }
                for(size_t i = fonts; i < m_font_faces.size(); i++)
                {
                    m_new_font_families.push_back(lowcase(m_font_faces[i].family));
                }
                m_layout_dirty = true;
            }
        }
    }

    bool document::media_changed()
    {
        float old_width = m_media.width.value(), old_height = m_media.height.value();
        float old_resolution = m_media.resolution.value();
        container()->get_media_features(m_media);
        // viewport units become pixels at style time
        bool viewport = m_viewport_units && (m_media.width.value() != old_width || m_media.height.value() != old_height);
        // so do border widths snapped to device px, and fonts carry metrics rounded in device px
        bool device_scale = old_resolution != 0 && m_media.resolution.value() != old_resolution;
        if(update_media_lists(m_media) || viewport || device_scale)
        {
            // restyle_new_siblings' kept styles belong to the old media.
            m_share_sources.clear();
            m_inline_styles.clear();
            if(m_root_render && m_finalized)
            {
                std::vector<intptr_t>       display_before;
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
            } else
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
            if(m_media_lists[i].use_count() == 1) m_media_list_set.erase(m_media_lists[i].get());
            else if(kept++ != i) m_media_lists[kept - 1] = std::move(m_media_lists[i]);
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
