#include "document.h"
#include "el_svg.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"
#include <utility>

namespace yurba::html
{
	void document::note_state(const element::ptr& el, string_id cls, bool was)
	{
		if(!m_finalized || !el) return;
		m_state_notes.push_back({el, cls, was});
	}

	namespace
	{
		bool compound_uses(const css_element_selector& c, string_id cls);

		bool selector_uses(const css_selector& sel, string_id cls)
		{
			for(css_compound_ref cur = sel.chain(); cur; cur = cur.left())
			{
				if(compound_uses(cur.right(), cls)) return true;
			}

			return false;
		}

		bool compound_uses(const css_element_selector& c, string_id cls)
		{
			for(const auto& attr : c.m_attrs)
			{
				if(attr.type != select_pseudo_class) continue;
				if(attr.name == cls) return true;

				for(const auto& nested : attr.selector_list())
				{
					if(nested && selector_uses(*nested, cls)) return true;
				}
			}

			return false;
		}

		// the selector names the state anywhere, :is() and :not() included
		bool uses_state(const css_selector& sel, string_id cls)
		{
			static const string_id states[] = {_hover_, _active_, _focus_, _focus_visible_, _focus_within_};

			for(int i = 0; i < 5; i++)
			{
				if(states[i] != cls) continue;

				const uint32_t known = 1u << (i * 2);
				const uint32_t used = known << 1;
				if(!(sel.m_state_uses & known)) sel.m_state_uses |= known | (selector_uses(sel, cls) ? used : 0);

				return (sel.m_state_uses & used) != 0;
			}

			return selector_uses(sel, cls);
		}

		// a rule naming the state matches el now and didn't, or the other way round
		bool state_rules_changed(element* el, string_id cls)
		{
			const int matched =
				select_match | select_match_with_before | select_match_with_after | select_match_first_letter | select_match_first_line;

			for(const auto& used : el->used_styles())
			{
				const css_selector& sel = *used.m_selector;
				if(!uses_state(sel, cls) || !sel.is_media_valid()) continue;
				if(((el->select(sel, true) & matched) != 0) != used.m_used) return true;
			}

			return false;
		}
	} // namespace

	// apply_state_notes: the elements whose rules match differently now
	struct document::state_restyle
	{
			document& doc;
			std::vector<std::pair<const element*, string_id>> seen;
			std::vector<element::ptr> targets;

			struct checked_hash
			{
					size_t operator()(const std::pair<const element*, string_id>& k) const
					{
						return std::hash<const void*>()(k.first) ^ (size_t) k.second * 0x9e3779b97f4a7c15ull;
					}
			};

			std::unordered_set<std::pair<const element*, string_id>, checked_hash> checked;
			std::unordered_set<const element*> targeted;

			// the subtree walks, done after all notes are read: see below
			struct walk
			{
					element::ptr el;
					string_id cls;
					invalidation_set set;
					int depth;
			};

			std::vector<walk> walks;

			explicit state_restyle(document& d) : doc(d) {}

			void check(const element::ptr& e, string_id cls);
			void check_subtree(const element::ptr& e, string_id cls);
			void read(const state_note& note);
			void walk_below(const walk& w, const element::ptr& parent, int depth);
			void walk_subtrees();
	};

	void document::state_restyle::check(const element::ptr& e, string_id cls)
	{
		if(!e->as_html_tag() || !e->initialized() || targeted.contains(e.get())) return;
		if(!checked.insert({e.get(), cls}).second || !state_rules_changed(e.get(), cls)) return;

		targeted.insert(e.get());
		targets.push_back(e);
	}

	void document::state_restyle::check_subtree(const element::ptr& e, string_id cls)
	{
		check(e, cls);
		for(const auto& child : e->children())
			check_subtree(child, cls);
	}

	void document::state_restyle::read(const state_note& note)
	{
		auto el = note.el.lock();
		if(!el || !el->initialized()) return;

		// the first note has the state before
		if(std::ranges::contains(seen, std::make_pair((const element*) el.get(), note.cls))) return;

		seen.emplace_back(el.get(), note.cls);
		if(el->has_pseudo_class(note.cls) == note.was) return;

		const string_id id = _id(":" + _s(note.cls));
		if(doc.m_has_subjects)
		{
			int use = std::max({doc.m_styles.used_in_has(select_attr, id), doc.m_master_css.used_in_has(select_attr, id),
			                    doc.m_user_css.used_in_has(select_attr, id)});
			if(use) doc.m_pending_structure.push_back({el, {}, {}, use == 2, ++doc.m_structure_clock});
		}

		int level = std::max({doc.m_master_css.dependency(select_attr, id), doc.m_styles.dependency(select_attr, id),
		                      doc.m_user_css.dependency(select_attr, id)});
		if(level < 1) return;

		invalidation_set set;
		set.self = true;
		if(level >= 2)
		{
			for(const css* sheet : {&doc.m_master_css, &doc.m_styles, &doc.m_user_css})
				sheet->invalidation_of(select_attr, id, set);
		}

		check(el, note.cls);

		if(set.whole || set.slotted || !set.keys.empty())
		{
			walks.push_back(
				{el, note.cls, set, set.whole && set.whole_depth > 0 && set.keys.empty() && !set.slotted ? set.whole_depth : 0});
		}

		if((set.siblings || !set.sibling_keys.empty()) && el->parent())
		{
			invalidation_set below;
			below.keys = set.sibling_keys;
			const walk keyed{el, note.cls, below, 0};

			bool after = false;
			for(const auto& sibling : el->parent()->children())
			{
				if(after && set.siblings)
					check_subtree(sibling, note.cls);
				else if(after)
				{
					if(auto tag = sibling->as_html_tag(); tag && tag->has_selector_key(set.sibling_keys)) check(sibling, note.cls);
					walk_below(keyed, sibling, 0);
				}

				if(sibling == el) after = true;
			}
		}
	}

	void document::state_restyle::walk_below(const walk& w, const element::ptr& parent, int depth)
	{
		const invalidation_set& set = w.set;

		for(const auto& child : parent->children())
		{
			auto tag = child->as_html_tag();
			if(!tag) continue;

			if(set.whole || (set.slotted && child->is_slotted()) || (!set.keys.empty() && tag->has_selector_key(set.keys)))
			{
				check(child, w.cls);
			}

			if(depth != 1) walk_below(w, child, depth - 1);
		}
	}

	// A focus change notes :focus-within on every ancestor up to <html>, and each walked its whole subtree: YouTube's
	// page was walked a dozen times over per focus change (10 ms; Chrome 0.2). One state's notes share the
	// invalidation set (it comes from the state alone), so a noted ancestor's unlimited walk covers the subtree of a
	// noted descendant.
	void document::state_restyle::walk_subtrees()
	{
		std::unordered_map<string_id, std::unordered_set<const element*>> whole_walks;
		for(const auto& w : walks)
		{
			if(w.depth == 0) whole_walks[w.cls].insert(w.el.get());
		}

		for(const auto& w : walks)
		{
			if(w.depth == 0)
			{
				const auto& mine = whole_walks[w.cls];
				bool covered = false;
				for(const element* p = w.el->parent_ptr(); p && !covered; p = p->parent_ptr())
					covered = mine.contains(p);

				if(covered) continue;
			}

			walk_below(w, w.el, w.depth);
		}
	}

	// Matching every rule of every element again took Google's pages 100 ms and more per pointer move. Only the
	// elements the rules naming the state can reach (the invalidation set of ":hover") are looked at, and of those only
	// the ones where such a rule now matches differently are restyled. A state taken away and given back (the
	// ancestors shared by the old and the new element under the pointer) is no change.
	bool document::apply_state_notes()
	{
		if(m_state_notes.empty()) return false;

		auto notes = std::move(m_state_notes);
		m_state_notes.clear();
		if(!m_finalized || !m_root) return false;

		const size_t structure = m_pending_structure.size();

		// a native look shows these states without a rule
		bool repainted = false;
		std::vector<std::pair<const element*, string_id>> seen;
		for(const auto& note : notes)
		{
			const element::ptr el = note.el.lock();
			if(!el || !is_one_of(note.cls, _hover_, _active_) || !el->css().native_look()) continue;

			// the first note of a state has the value it had
			const std::pair<const element*, string_id> key(el.get(), note.cls);
			if(std::ranges::contains(seen, key)) continue;

			seen.push_back(key);
			if(el->has_pseudo_class(note.cls) == note.was) continue;

			repaint_element(el);
			repainted = true;
		}

		state_restyle pass(*this);
		for(const auto& note : notes)
			pass.read(note);

		pass.walk_subtrees();

		const std::vector<element::ptr>& targets = pass.targets;
		if(render_item::layout_log_on())
		{
			for(const auto& t : targets)
				log_rebuild("state restyle", t);
		}

		if(targets.size() == 1)
			restyle_element(targets[0]);
		else if(!targets.empty())
			restyle_targets(targets, nullptr);

		return repainted || !targets.empty() || m_pending_structure.size() != structure;
	}

	void document::note_svg_restyled(element* el)
	{
		// the outermost one draws
		el_svg* found = nullptr;
		for(element* e = el; e; e = e->parent_ptr())
		{
			if(e->tag() != _svg_) continue;
			if(auto svg = dynamic_cast<el_svg*>(e)) found = svg;
		}

		if(found && found->note_restyled()) m_restyled_svgs.push_back(found->shared_from_this());
	}

	void document::refresh_restyled_svgs(const std::function<void(const position&)>& redraw_box)
	{
		for(const auto& weak : std::exchange(m_restyled_svgs, {}))
		{
			if(auto svg = weak.lock()) svg->descendant_styles_changed(redraw_box);
		}
	}

	bool document::update_changed_styles(const std::function<void(const position&)>& redraw_box)
	{
		if(!apply_state_notes()) return false;

		refresh_restyled_svgs(redraw_box);

		m_paint_generation++;
		invalidate_content();
		check_focus();
		return true;
	}
} // namespace yurba::html
