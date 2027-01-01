#include <atomic>
#include <chrono>
#include <ranges>
#include "document.h"
#include "document_container.h"
#include "el_control.h"
#include "element_animations.h"
#include "el_image.h"
#include "el_media.h"
#include "el_svg.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"
#include "html_tag_internal.h"

namespace yurba::html
{
	static bool is_element_node(const element::ptr& e)
	{
		return e->as_html_tag() && !e->is_text() && !e->is_comment() && e->tag() != __tag_before_ && e->tag() != __tag_after_;
	}

	void document::child_list_changed(const element::ptr& parent, const element::ptr& first, const element::ptr& last)
	{
		if(!m_finalized || !m_root || !parent) return;
		if(m_counter_text) counters_changed();

		// another <legend> can be the first one now, whose fields stay enabled
		if(parent->tag() == _fieldset_ && parent->get_attr("disabled"))
		{
			for(const auto& child : parent->children())
			{
				if(child->tag() != _legend_) continue;

				fields_disabled_changed(*this, child);
				clear_share_sources();
			}
		}

		static const bool off = getenv("YURBA_HTML_NO_STRUCTURE") != nullptr;
		if(off) return;

		auto ptag = parent->as_html_tag();
		if(!ptag) return;
		if(!m_has_subjects && (ptag->m_structure_flags & ~(html_tag::sf_has_self | html_tag::sf_has_subtree)) == 0) return;

		const auto& children = parent->children();
		element::ptr prev;
		element::ptr next;
		if(first && last)
		{
			// searched from the end since appends are common
			auto it = std::find(children.rbegin(), children.rend(), first);
			if(it != children.rend())
			{
				for(auto p = std::next(it); p != children.rend(); ++p)
				{
					if(is_element_node(*p))
					{
						prev = *p;
						break;
					}
				}
			}

			auto jt = std::find(children.rbegin(), children.rend(), last);
			if(jt != children.rend())
			{
				for(auto n = jt.base(); n != children.end(); ++n)
				{
					if(is_element_node(*n))
					{
						next = *n;
						break;
					}
				}
			}
		}

		m_pending_structure.push_back({parent, prev, next, false, ++m_structure_clock});
	}

	// collect_structure_changes: the elements whose structural rules (:first-child, +, :has()) can match differently now
	struct document::structure_scan
	{
			document& doc;
			std::unordered_set<const element*> seen_subtree;
			std::unordered_set<const element*> seen_self;

			// The change of the entry being read (its m_structure_clock). An element inserted after it, or inside one, was
			// matched with the change in place: appending 20 items to a list with :last-child rules restyled each item's
			// subtree again as the "last" one before the next (YouTube's related videos and comments).
			unsigned change_at = 0;
			std::unordered_map<const element*, bool> has_changed;

			explicit structure_scan(document& d) : doc(d) {}

			bool matched_after(const element::ptr& el) const;
			void add(const element::ptr& el, bool whole, const char* why);
			static uint16_t flags_of(const element::ptr& el);
			void add_subject(const element::ptr& el);
			void add_subjects_in(const element::ptr& e);
			void read(const pending_structure& p);
			void read_subjects(const pending_structure& p, const element::ptr& parent);
	};

	void document::collect_structure_changes()
	{
		if(m_pending_structure.empty()) return;

		std::vector<pending_structure> pending;
		pending.swap(m_pending_structure);

		structure_scan scan(*this);
		for(const auto& p : pending)
			scan.read(p);
	}

	bool document::structure_scan::matched_after(const element::ptr& el) const
	{
		if(!doc.m_inserted_since) return false;

		for(const element* e = el.get(); e; e = e->parent_ptr())
		{
			auto t = e->as_html_tag();
			if(t && t->m_inserted_at > change_at) return true;
		}

		return false;
	}

	void document::structure_scan::add(const element::ptr& el, bool whole, const char* why)
	{
		if(!el || !el->as_html_tag()) return;
		if(matched_after(el)) return;

		if(whole ? seen_subtree.insert(el.get()).second : seen_self.insert(el.get()).second)
		{
			doc.m_structure_restyles.push_back({el, whole, why});
		}
	}

	uint16_t document::structure_scan::flags_of(const element::ptr& el)
	{
		auto t = el ? el->as_html_tag() : nullptr;
		return t ? t->m_structure_flags : 0;
	}

	void document::structure_scan::add_subject(const element::ptr& el)
	{
		uint16_t f = flags_of(el);
		if(f & (html_tag::sf_has_self | html_tag::sf_has_subtree | html_tag::sf_has_following))
		{
			auto it = has_changed.find(el.get());
			if(it == has_changed.end()) it = has_changed.emplace(el.get(), el->as_html_tag()->has_results_changed()).first;
			if(!it->second) return;
		}

		if(f & html_tag::sf_has_subtree)
			add(el, true, "has-subtree");
		else if(f & html_tag::sf_has_self)
			add(el, false, "has-self");

		if((f & html_tag::sf_has_following) && el->parent())
		{
			// div:has(x) ~ p: the elements after it
			const auto& sibs = el->parent()->children();
			for(auto it = std::find(sibs.begin(), sibs.end(), el); it != sibs.end(); ++it)
			{
				if(is_element_node(*it)) add(*it, true, "has-following");
			}
		}
	}

	void document::structure_scan::add_subjects_in(const element::ptr& e)
	{
		add_subject(e);
		for(const auto& c : e->children())
			add_subjects_in(c);
	}

	void document::structure_scan::read(const pending_structure& p)
	{
		auto parent = p.parent.lock();
		if(!parent) return;

		change_at = p.at;

		auto prev = p.prev.lock();
		auto next = p.next.lock();
		if(prev && prev->parent() != parent) prev = nullptr;
		if(next && next->parent() != parent) next = nullptr;

		uint16_t f = flags_of(parent);
		const auto& ch = parent->children();

		if(next && (f & (html_tag::sf_children_adjacent | html_tag::sf_children_forward)))
		{
			bool all = (f & html_tag::sf_children_forward) != 0;
			for(auto it = std::find(ch.begin(), ch.end(), next); it != ch.end(); ++it)
			{
				if(!is_element_node(*it)) continue;

				add(*it, true, all ? "forward" : "adjacent");
				if(!all) break;
			}
		}

		if(prev && (f & (html_tag::sf_children_last | html_tag::sf_children_backward)))
		{
			bool all = (f & html_tag::sf_children_backward) != 0;
			for(auto it = std::find(ch.rbegin(), ch.rend(), prev); it != ch.rend(); ++it)
			{
				if(!is_element_node(*it)) continue;

				add(*it, true, all ? "backward" : "last");
				if(!all) break;
			}
		}

		if(f & html_tag::sf_empty) add(parent, false, "empty");
		if(doc.m_has_subjects) read_subjects(p, parent);
	}

	void document::structure_scan::read_subjects(const pending_structure& p, const element::ptr& parent)
	{
		uint16_t f = flags_of(parent);
		const auto& ch = parent->children();

		if(p.following && parent->parent())
		{
			const auto& sibs = parent->parent()->children();
			auto it = std::find(sibs.begin(), sibs.end(), parent);
			if(it != sibs.end())
			{
				for(++it; it != sibs.end(); ++it)
					add_subjects_in(*it);
			}
		}

		// :has() subjects: ancestors and the siblings before them
		for(element::ptr a = parent; a; a = a->parent())
		{
			add_subject(a);
			if(a == parent && (f & html_tag::sf_children_has_sibling))
			{
				for(const auto& c : ch)
					add_subject(c);
			}

			auto up = a->parent();
			if(up && (flags_of(up) & html_tag::sf_children_has_sibling))
			{
				for(const auto& c : up->children())
				{
					if(c == a) break;

					add_subject(c);
				}
			}
		}
	}

	void document::apply_structure_restyles(const std::vector<const element*>* chain)
	{
		if(m_structure_restyles.empty()) return;

		style_source_scope src(chain ? "structure-read" : "structure");
		style_cache_scope cache(this);

		std::vector<element::ptr> subtree;
		std::vector<element::ptr> self;

		// for YURBA_HTML_RESTYLE_STATS: what queued each restyle
		static const bool stats = getenv("YURBA_HTML_RESTYLE_STATS") != nullptr;
		std::unordered_map<const element*, const char*> why_of;
		for(auto& r : m_structure_restyles)
		{
			if(!stats) break;

			if(auto el = r.el.lock()) why_of.emplace(el.get(), r.why);
		}

		if(chain)
		{
			// only el and its ancestors; others stay pending
			std::vector<structure_restyle> rest;
			for(auto& r : m_structure_restyles)
			{
				auto el = r.el.lock();
				if(!el) continue;

				if(std::ranges::contains(*chain, el.get()))
					(r.whole ? subtree : self).push_back(el);
				else
					rest.push_back(std::move(r));
			}

			m_structure_restyles.swap(rest);
		}
		else
		{
			for(auto& r : m_structure_restyles)
			{
				if(auto el = r.el.lock()) (r.whole ? subtree : self).push_back(el);
			}

			m_structure_restyles.clear();
		}

		std::unordered_set<const element*> seen_subtree;
		std::unordered_set<const element*> seen_self;

		for(const auto& el : subtree)
			seen_subtree.insert(el.get());

		auto inside = [&](const element::ptr& el, bool self_too)
		{
			for(auto a = self_too ? el : el->parent(); a; a = a->parent())
			{
				if(seen_subtree.contains(a.get())) return true;
			}

			return false;
		};

		auto connected = [&](const element::ptr& el)
		{
			element::ptr top = el;
			while(top->parent())
				top = top->parent();

			return top == m_root;
		};

		std::unordered_set<const element*> done;
		for(const auto& el : subtree)
		{
			if(!done.insert(el.get()).second) continue;

			if(!inside(el, false) && el->initialized() && connected(el))
			{
				style_source_scope why(stats ? why_of[el.get()] : t_style_source);
				restyle(el);
			}
		}

		for(const auto& el : self)
		{
			if(!seen_self.insert(el.get()).second) continue;

			if(!inside(el, true) && el->initialized() && connected(el)) restyle_element(el);
		}
	}

	void document::queue_inserted(const std::vector<element::ptr>& roots)
	{
		join_radio_groups();
		if(!m_drawn) m_undrawn_inserts.insert(m_undrawn_inserts.end(), roots.begin(), roots.end());

		// before the first render, finalize() styles the whole tree anyway
		if(!m_finalized || !m_root) return;

		// YURBA_HTML_EAGER_INSERT: style immediately (for comparisons)
		static const bool eager = getenv("YURBA_HTML_EAGER_INSERT") != nullptr;
		if(eager)
		{
			style_source_scope src("insert");
			restyle_new_siblings(roots);
			return;
		}

		for(const auto& el : roots)
		{
			if(el) m_pending_inserts.push_back(el);
		}

		m_layout_dirty = true;
	}

	void document::note_layout_read()
	{
		if(m_undrawn_inserts.empty()) return;

		const auto list = std::exchange(m_undrawn_inserts, {});
		if(m_drawn) return;

		auto mark = [this](const auto& again, const element::ptr& el) -> void
		{
			if(auto tag = el->as_html_tag())
			{
				// nothing in it has a style yet: again when it is shown
				if(!tag->styles_computed() || tag->css().get_display() == display_none)
				{
					m_undrawn_inserts.push_back(el);
					return;
				}
				tag->note_style_read();
			}

			for(const auto& child : el->children())
				again(again, child);
		};

		for(const auto& w : list)
		{
			if(auto el = w.lock()) mark(mark, el);
		}
	}

	void document::queue_slotted(const element::ptr& el)
	{
		if(!m_finalized || !m_root || !el) return;

		m_pending_slotted.push_back(el);
		m_layout_dirty = true;
	}

	void document::flush_inserted()
	{
		if(m_pending_inserts.empty() && m_pending_slotted.empty()) return;

		auto slotted = std::move(m_pending_slotted);
		m_pending_slotted.clear();

		auto list = std::move(m_pending_inserts);
		m_pending_inserts.clear();

		std::unordered_set<const element*> pending;
		std::vector<element::ptr> roots;
		for(const auto& w : list)
		{
			if(auto el = w.lock())
			{
				if(pending.insert(el.get()).second) roots.push_back(el);
			}
		}

		// a root inside another root is styled with it; one removed meanwhile is skipped
		std::vector<element::ptr> todo;
		for(const auto& el : roots)
		{
			bool covered = false;
			element::ptr top = el;
			for(auto p = el->parent(); p; p = p->parent())
			{
				if(pending.contains(p.get()))
				{
					covered = true;
					break;
				}

				top = p;
			}

			if(!covered && top == m_root) todo.push_back(el);
		}

		// stamped first: a structure change queued from here on is newer than their matching
		static const bool stamp_off = getenv("YURBA_HTML_NO_INSERT_STAMP") != nullptr;
		for(const auto& el : todo)
		{
			if(auto t = el->as_html_tag(); t && !stamp_off)
			{
				t->m_inserted_at = ++m_structure_clock;
				m_inserted_since = true;
			}
		}

		// The trees that changed groups before this and whose hosts are styled for the first time here, with the new rules.
		// An older element inside a new one keeps its styles (document::restyle), and so do the trees below it.
		if(!m_regrouped.empty() && !todo.empty())
		{
			std::unordered_set<const element*> tops;
			for(const auto& el : todo)
				tops.insert(el.get());

			std::erase_if(m_regrouped,
			              [&](int scope)
			              {
							  for(auto p = shadow_host(scope); p && !p->initialized(); p = p->parent())
							  {
								  if(tops.contains(p.get())) return true;
							  }

							  return false;
						  });

			if(m_regrouped.empty()) std::erase(m_new_selectors, regroup_marker());
		}

		style_source_scope src("insert");
		if(!todo.empty()) restyle_new_siblings(todo);

		// after the inserted ones, which already styled the slotted elements inside them
		std::unordered_set<const element*> done;
		for(const auto& w : slotted)
		{
			auto el = w.lock();
			if(!el || !el->initialized() || !done.insert(el.get()).second) continue;

			bool covered = false;
			element::ptr top = el;
			for(auto p = el->parent(); p; p = p->parent())
			{
				if(pending.contains(p.get())) covered = true;
				top = p;
			}

			if(covered || top != m_root) continue;

			style_source_scope slot_src("slotted");
			restyle_element(el);
		}
	}

	void document::queue_inline_style(const element::ptr& el, bool checked_only)
	{
		if(!el) return;

		// still queued for insertion: it gets its current inline style then
		if(!m_finalized || !el->initialized()) return;

		auto it = m_pending_inline_index.find(el.get());
		if(it != m_pending_inline_index.end() && m_pending_inline[it->second].el.lock() == el)
		{
			m_pending_inline[it->second].checked_only &= checked_only;
			return;
		}

		m_pending_inline_index[el.get()] = m_pending_inline.size();
		m_pending_inline.push_back({el, checked_only});
		m_layout_dirty = true;
	}

	void document::queue_paint_style(const element::ptr& el, bool layer_only)
	{
		if(!el || !m_finalized || !el->initialized()) return;

		auto it = m_pending_paint_index.find(el.get());
		if(it != m_pending_paint_index.end() && m_pending_paint[it->second].el.lock() == el)
		{
			m_pending_paint[it->second].layer_only &= layer_only;
			return;
		}

		m_pending_paint_index[el.get()] = m_pending_paint.size();
		m_pending_paint.push_back({el, layer_only});
	}

	void document::flush_paint_styles()
	{
		if(m_pending_paint.empty()) return;

		auto list = std::move(m_pending_paint);
		m_pending_paint.clear();
		m_pending_paint_index.clear();

		style_cache_scope cache(this);
		for(const auto& p : list)
		{
			auto el = p.el.lock();
			if(!el) continue;

			// still connected; the element may be another frame's, as when it was applied on the write
			element::ptr top = el;
			while(top->parent())
				top = top->parent();

			auto doc = el->get_document();
			if(top == m_root || (doc && top == doc->root())) refresh_style(el, false, p.layer_only, true);
		}

		check_focus();
	}

	void document::flush_inline_styles()
	{
		flush_paint_styles();
		if(m_pending_inline.empty()) return;

		auto list = std::move(m_pending_inline);
		m_pending_inline.clear();
		m_pending_inline_index.clear();

		style_cache_scope cache(this);
		for(const auto& pending : list)
		{
			auto el = pending.el.lock();
			if(!el) continue;

			const element* top = el.get();
			while(top->parent_ptr())
				top = top->parent_ptr();

			if(top != m_root.get()) continue;

			if(pending.checked_only)
				refresh_checked(el);
			else
				refresh_style(el, true, false, true);
		}
	}

	void document::add_stale_field(const std::shared_ptr<el_control>& field)
	{
		m_stale_fields.push_back(field);
	}

	void document::join_radio_groups()
	{
		if(m_checked_radios.empty() || !m_root) return;

		std::vector<std::weak_ptr<el_control>> outside;
		const auto waiting = std::exchange(m_checked_radios, {});
		for(const auto& weak : std::views::reverse(waiting))
		{
			const auto radio = weak.lock();
			if(!radio || !radio->checked() || radio->type() != "radio") continue;

			const element* top = radio.get();
			while(const element* up = top->parent_ptr())
				top = up;

			if(top != m_root.get())
			{
				outside.push_back(weak);
				continue;
			}

			for(const auto& el : radio->uncheck_group())
			{
				if(m_finalized) attribute_changed(el, "checked", "", "");
			}
		}

		m_checked_radios.insert(m_checked_radios.begin(), outside.rbegin(), outside.rend());
	}

	static bool is_in_tree(const element* el, const element* root)
	{
		while(el && el != root)
			el = el->parent_ptr();

		return el;
	}

	void document::add_changed_option(const element::ptr& option)
	{
		// one outside the document is styled when it comes in
		if(is_in_tree(option.get(), m_root.get())) m_changed_options.push_back(option);
	}

	void document::scroll_list_later(const element::ptr& list, const element::ptr& option)
	{
		for(auto& one : m_list_scrolls)
		{
			if(one.list.lock() != list) continue;

			one.option = option;
			return;
		}

		m_list_scrolls.push_back({list, option});
	}

	void document::scroll_lists()
	{
		for(const auto& one : std::exchange(m_list_scrolls, {}))
		{
			const element::ptr list = one.list.lock();
			auto ctl = as_control(list);
			if(ctl && is_in_tree(list.get(), m_root.get()) && ctl->scroll_to_selected(one.option.lock())) repaint_element(list);
		}
	}

	elements_list document::take_changed_options()
	{
		elements_list ret;
		for(const auto& weak : std::exchange(m_changed_options, {}))
		{
			auto option = weak.lock();
			if(is_in_tree(option.get(), m_root.get())) ret.push_back(std::move(option));
		}

		return ret;
	}

	void document::tell_changed_options()
	{
		if(m_changed_options.empty()) return;

		for(const auto& option : take_changed_options())
			attribute_changed(option, "selected", "", "");
	}

	void document::note_auto_dir(const html_tag& el, bool rtl)
	{
		auto_dir& kept = m_auto_dirs[&el];
		if(!kept.el.expired()) return;

		kept = {std::const_pointer_cast<element>(el.shared_from_this()), rtl};
		m_auto_dir_fields = m_auto_dir_fields || is_one_of(el.tag(), _input_, _textarea_);
	}

	void document::check_auto_dirs()
	{
		if(m_auto_dirs.empty() || (!m_has_rtl_text && !m_auto_dir_fields)) return;

		std::vector<element::ptr> changed;
		for(auto it = m_auto_dirs.begin(); it != m_auto_dirs.end();)
		{
			const element::ptr el = it->second.el.lock();
			const html_tag* tag = el ? el->as_html_tag() : nullptr;
			if(!tag || !tag->has_auto_dir())
			{
				it = m_auto_dirs.erase(it);
				continue;
			}

			if(const bool rtl = tag->auto_dir_is_rtl(); rtl != it->second.rtl)
			{
				it->second.rtl = rtl;
				changed.push_back(el);
			}

			++it;
		}

		for(const auto& el : changed)
			pseudo_class_changed(el, _dir_);
	}

	void document::flush_restyles()
	{
		check_auto_dirs();
		tell_changed_options();

		if(!m_stale_fields.empty())
		{
			for(const auto& weak : std::exchange(m_stale_fields, {}))
			{
				if(auto field = weak.lock()) field->build_stale_text();
			}
		}

		apply_state_notes();
		flush_inserted();
		flush_inline_styles();
		collect_structure_changes();
		apply_structure_restyles(nullptr);
		apply_pending_restyles(nullptr);
		flush_unhidden();
		apply_animated_vars();
		m_just_shown.clear();
	}

	bool document::in_undisplayed(const element* el) const
	{
		for(const element* p = el->parent_ptr(); p; p = p->parent_ptr())
		{
			if(p->css().get_display() == display_none || m_just_shown.contains(p)) return true;
		}

		return false;
	}

	namespace
	{
		// a definition another inline <svg> borrows (<use href="#icon">) is drawn from its element's styles
		bool has_svg_definitions(const element::ptr& el, bool in_svg)
		{
			for(const auto& c : el->children())
			{
				auto t = c->as_html_tag();
				if(!t) continue;

				bool svg = in_svg || dynamic_cast<el_svg*>(c.get()) != nullptr;
				if(svg && c->get_attr("id")) return true;
				if(has_svg_definitions(c, svg)) return true;
			}

			return false;
		}

		// what styling starts besides the styles: image and poster loads (load events)
		void start_hidden_loads(const element::ptr& el)
		{
			if(auto img = dynamic_cast<el_image*>(el.get()))
				img->request_image();
			else if(auto media = dynamic_cast<el_media*>(el.get()); media && !media->poster().empty())
			{
				el->get_document()->container()->load_image(media->poster().c_str(), nullptr, true);
			}

			for(const auto& c : el->children())
				start_hidden_loads(c);
		}
	} // namespace

	bool document::defer_hidden(const element::ptr& el)
	{
		static const bool off = getenv("YURBA_HTML_NO_HIDDEN_DEFER") != nullptr;
		if(off || !m_finalized || !m_rendered || !el || !el->as_html_tag()) return false;

		// the topmost display: none ancestor; none inside an <svg> (its picture is built from its elements' styles)
		html_tag* top = nullptr;
		const element* last = el.get();

		// the tag first: a cast is tens of ns, and this runs for each element restyled and all above it
		auto is_svg = [](const element* e)
		{
			return e->tag() == _svg_ && dynamic_cast<const el_svg*>(e);
		};

		if(is_svg(el.get())) return false;

		for(element* p = el->parent_ptr(); p; p = p->parent_ptr())
		{
			last = p;
			if(is_svg(p)) return false;

			auto t = p->as_html_tag();
			if(t && t->m_styles_computed && p->css().get_display() == display_none && p->tag() != _option_ && p->tag() != _optgroup_ &&
			   p->tag() != _datalist_)
			{
				top = t;
			}
		}

		if(!top || last != m_root.get()) return false;

		if(!el->initialized() && has_svg_definitions(el, false)) return false;

		if(el->initialized() && dynamic_cast<el_image*>(el.get()))
		{
			start_hidden_loads(el);
		}
		else
		{
			std::vector<element::ptr> found;
			prepare_new(el, &found);

			// a new definition is used outside: styled now, as in a new element
			for(const auto& e : found)
			{
				if(has_svg_definitions(e, false)) return false;
			}

			for(const auto& e : found)
				start_hidden_loads(e);
		}

		top->m_hidden_stale = true;
		m_hidden_epoch++;
		return true;
	}

	// A restyle made tag display: none. Its descendants keep the styles they had: nothing shows them, and the restyle
	// that shows tag again recomputes them, since tag's display is in what its children read. Chrome keeps no styles
	// in a display: none subtree either. YouTube hides and shows menus, dialogs and whole sections by attribute, and
	// each hide restyled everything inside. A read inside (getComputedStyle) recomputes the chain it reads
	// (ensure_hidden_style), as for the restyles defer_hidden puts off.
	bool document::skip_hidden_children(html_tag* tag, int display_before)
	{
		static const bool off = getenv("YURBA_HTML_NO_HIDDEN_DEFER") != nullptr || getenv("YURBA_HTML_NO_HIDDEN_SKIP") != nullptr;
		if(off || !m_finalized || !m_rendered || !tag || display_before == display_none) return false;
		if(tag->css().get_display() != display_none || tag->children().empty()) return false;

		// as defer_hidden: <option> and the like stay styled for the control drawing them; an <svg> picture is built
		// from its elements' styles
		if(tag->tag() == _option_ || tag->tag() == _optgroup_ || tag->tag() == _datalist_) return false;

		for(const element* e = tag; e; e = e->parent_ptr())
		{
			if(dynamic_cast<const el_svg*>(e)) return false;
		}

		tag->m_children_skipped = true;
		m_hidden_epoch++;
		return true;
	}

	// Shown again with restyles put off inside: flush_unhidden restyles the whole subtree, so the restyle that showed
	// it leaves the children to that (they were computed twice per show of YouTube's related videos)
	bool document::unhidden_pending(const html_tag* tag) const
	{
		static const bool off = getenv("YURBA_HTML_NO_HIDDEN_SKIP") != nullptr;
		return !off && tag && tag->m_hidden_stale && tag->css().get_display() != display_none;
	}

	void document::note_unhidden(const element::ptr& el)
	{
		m_unhidden.push_back(el);
		m_layout_dirty = true;
	}

	void document::flush_unhidden()
	{
		// a restyle can show another one
		for(int round = 0; round < 8 && !m_unhidden.empty(); round++)
		{
			auto list = std::move(m_unhidden);
			m_unhidden.clear();

			for(const auto& w : list)
			{
				auto el = w.lock();
				auto tag = el ? el->as_html_tag() : nullptr;
				if(!tag || !tag->m_hidden_stale || el->css().get_display() == display_none) continue;

				tag->m_hidden_stale = false;

				bool in_doc = false;
				for(auto e = el; e; e = e->parent())
				{
					if(e == m_root) in_doc = true;
				}

				if(!in_doc) continue;

				style_source_scope src("unhidden");
				if(render_item::layout_log_on()) log_rebuild("shown: the restyles put off inside", el);

				const bool quiet = m_quiet_restyle;
				m_quiet_restyle = true;
				restyle(el, true);
				m_quiet_restyle = quiet;
			}
		}
	}

	void document::ensure_hidden_style(const element::ptr& el)
	{
		if(!m_hidden_epoch || !el) return;

		flush_unhidden();

		// the topmost deferred subtree el is in, and the elements from below its top down to el
		element::ptr top;
		for(auto e = el->parent(); e; e = e->parent())
		{
			auto t = e->as_html_tag();
			if(t && (t->m_hidden_stale || t->m_children_skipped)) top = e;
		}

		if(!top) return;

		std::vector<element::ptr> down;
		for(auto e = el; e && e != top; e = e->parent())
			down.push_back(e);

		style_source_scope src("hidden-read");
		style_cache_scope cache(this);

		const bool quiet = m_quiet_restyle;
		m_quiet_restyle = true;

		bool below_changed = false;
		for(auto it = down.rbegin(); it != down.rend(); ++it)
		{
			auto tag = (*it)->as_html_tag();
			if(!tag) continue;
			if(!below_changed && tag->m_hidden_fresh == m_hidden_epoch && tag->m_styles_computed) continue;

			below_changed = true;

			std::string custom_before = tag->m_style.custom_properties_text();
			tag->match_rules(m_master_css, m_styles, m_user_css);
			if(tag->m_style.custom_properties_text() != custom_before) tag->restore_vars();

			(*it)->compute_styles(false);
			for(const auto& child : (*it)->children())
			{
				if(child->tag() == __tag_before_ || child->tag() == __tag_after_) child->compute_styles();
			}

			tag->m_hidden_fresh = m_hidden_epoch;
		}

		m_quiet_restyle = quiet;
	}

	bool document::ensure_style(const element::ptr& el)
	{
		// removed elements' sheets are dropped here
		if(el && m_finalized && m_check_sheets) check_sheets();

		if(el && m_finalized) check_auto_dirs();

		// inserted subtrees first: el may be in one, with new sheets
		if(el && m_finalized)
		{
			flush_inserted();
			flush_inline_styles();
		}

		// new sheets restyle only what they match, not the whole document (components add styles and then read
		// getComputedStyle())
		if(el && m_finalized && m_rendered && !m_restyle_all && !m_check_sheets &&
		   (!m_new_selectors.empty() || !m_new_keyframes.empty() || !m_new_font_families.empty()))
		{
			restyle_new_selectors();
		}

		if(!el || !m_finalized || !m_rendered || m_restyle_all || m_check_sheets || !m_new_selectors.empty() || !m_new_keyframes.empty() ||
		   !m_new_font_families.empty())
		{
			static const bool stats = getenv("YURBA_HTML_STYLE_READ_STATS") != nullptr;
			if(stats && el && needs_layout())
			{
				fprintf(stderr,
				        "style read: layout (finalized %d rendered %d all %d tree %d sheets %d selectors %zu keyframes %zu fonts %zu "
				        "containers %d queries %d units %d)\n",
				        (int) m_finalized, (int) m_rendered, (int) m_restyle_all, (int) m_tree_dirty, (int) m_check_sheets,
				        m_new_selectors.size(), m_new_keyframes.size(), m_new_font_families.size(), (int) m_size_containers,
				        (int) m_container_queries, (int) m_container_units);
			}

			return false;
		}

		if(!needs_layout()) return true;

		// el depends only on its rules and ancestors; other restyles wait
		std::vector<const element*> chain;
		for(auto e = el; e; e = e->parent())
			chain.push_back(e.get());

		// a size container among the ancestors means the read needs layout
		auto in_container = [&]()
		{
			if(!m_container_queries && !m_container_units) return false;

			for(size_t i = 1; i < chain.size(); i++)
			{
				if(chain[i]->css().get_container_type() != container_type_normal) return true;
			}

			return false;
		};

		if(in_container()) return false;

		tell_changed_options();
		apply_state_notes();
		if(m_pending_structure.empty() && m_structure_restyles.empty() && m_pending_restyles.empty()) return true;

		collect_structure_changes();
		apply_structure_restyles(&chain);
		apply_pending_restyles(&chain);
		m_just_shown.clear();
		return !in_container();
	}

	void document::note_style_cache(bool hit)
	{
		static const bool on = getenv("YURBA_HTML_STYLE_CACHE_STATS") != nullptr;
		if(!on) return;

		static std::atomic<uint64_t> hits{0};
		static std::atomic<uint64_t> misses{0};

		struct report
		{
				~report()
				{
					fprintf(stderr, "style cache: %llu hits, %llu misses\n", (unsigned long long) hits.load(),
					        (unsigned long long) misses.load());
				}
		};

		static report at_exit;

		(hit ? hits : misses)++;
	}

	void document::apply_pending_restyles(const std::vector<const element*>* chain)
	{
		if(m_pending_restyles.empty()) return;

		style_source_scope src(chain ? "pending-read" : "pending");
		style_cache_scope cache(this);

		std::vector<pending_restyle> pending;
		if(chain)
		{
			// only restyles on the chain or of a child of it matter
			auto on_chain = [&](const element* e)
			{
				return e && std::ranges::contains(*chain, e);
			};

			std::vector<pending_restyle> rest;
			for(auto& p : m_pending_restyles)
			{
				element::ptr el = p.el.lock();
				if(!el) continue;

				const bool siblings = p.set.siblings || !p.set.sibling_keys.empty();
				if(on_chain(el.get()) || (siblings && on_chain(el->parent().get())))
					pending.push_back(std::move(p));
				else
					rest.push_back(std::move(p));
			}

			m_pending_restyles.swap(rest);

			m_pending_restyle_index.clear();
			for(size_t i = 0; i < m_pending_restyles.size(); i++)
			{
				if(auto e = m_pending_restyles[i].el.lock()) m_pending_restyle_index[e.get()] = i;
			}

			if(pending.empty()) return;
		}
		else
		{
			pending.swap(m_pending_restyles);
			m_pending_restyle_index.clear();
		}

		for(auto& p : pending)
		{
			element::ptr el = p.el.lock();
			if(!el) continue;

			const element* top = el.get();
			while(top->parent_ptr())
				top = top->parent_ptr();

			if(top != m_root.get()) continue;

			auto t0 = render_item::layout_log_on() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
			const uint64_t computed_before = stats() ? stats()->computes : 0;

			const name_changes* names = p.by_names ? &p.names : nullptr;
			if(p.set.only_self())
				restyle_element(el, names);
			else
				restyle_invalidated(el, p.set, names);

			if(auto* t = stats())
			{
				// what each kind of change cost: element, names, scope of the invalidation
				std::string key = std::string("why ") + _s(el->tag());
				key += p.why.empty() ? std::string(" (other)") : p.why;
				key += p.set.whole ? " [whole " + std::to_string(p.set.whole_depth) + "]" : "";
				if(!p.set.keys.empty()) key += " [keys " + std::to_string(p.set.keys.size()) + "]";
				if(p.set.siblings) key += " [siblings]";
				if(!p.set.sibling_keys.empty()) key += " [sibling keys " + std::to_string(p.set.sibling_keys.size()) + "]";

				t->add(key, t->computes - computed_before);
			}

			if(render_item::layout_log_on())
			{
				double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
				if(ms >= 2)
				{
					char buf[128];
					snprintf(buf, sizeof(buf), "restyle %.1f ms whole=%d keys=%zu self=%d", ms, (int) p.set.whole, p.set.keys.size(),
					         (int) p.set.self);
					log_rebuild(buf, el);
				}
			}
		}
	}

	void document::note_computed(const void* el, const std::string& what)
	{
		auto* t = stats();
		if(!t) return;

		t->computed.insert(el);
		t->computes++;
		t->per[el][t_style_source]++;
		t->names[el] = what;
		t->add(std::string("compute_styles:") + t_style_source, 1);
	}
} // namespace yurba::html
