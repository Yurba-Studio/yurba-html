#include "document.h"
#include "html_tag.h"
#include "render_block.h"
#include "render_item.h"
#include "render_inline.h"
#include "types.h"
#include "render_inline_context.h"
#include "document_internal.h"

namespace yurba::html
{
	// nullptr means rebuild the whole render tree
	element::ptr document::render_block_of(const element::ptr& parent)
	{
		element::ptr target = parent;
		while(target)
		{
			std::erase_if(target->m_renders, [](const std::weak_ptr<render_item>& r) { return r.expired(); });

			style_display d = target->css().get_display();
			bool block = d == display_block || d == display_flex || d == display_grid || d == display_list_item ||
			             d == display_inline_block || d == display_inline_flex || d == display_inline_grid;
			if(block && target->m_renders.size() == 1 && !target->is_root() && !block_in_inline_context(target)) break;
			if(target->is_root()) break;

			target = target->parent();
		}

		if(!target || target->is_root()) return nullptr;
		return target;
	}

	// the old boxes of a block rebuild, as the damage check needs them after they are gone
	struct document::old_box_list
	{
			struct entry
			{
					uint32_t serial = 0;
					bool anonymous = false;
					bool line = false; // a line item: pieces stand for it
					bool word = false; // one of a text's many
					bool skip = false;
					std::vector<text_line_piece> shown;
					render_item::damage_state state;
					std::vector<render_item::damage_state> pieces;
					std::vector<size_t> anonymous_children; // indices in boxes
			};

			std::vector<entry> boxes;
			std::unordered_map<const element*, std::vector<size_t>> by_element;
	};

	bool document::rebuild_render_block(const element::ptr& target, const std::vector<element::ptr>& changed)
	{
		auto old_ri = target->m_renders.front().lock();
		auto parent_ri = old_ri ? old_ri->parent() : nullptr;
		if(!old_ri || !parent_ri) return false;

		auto& siblings = parent_ri->children();
		auto it = std::find(siblings.begin(), siblings.end(), old_ri);
		if(it == siblings.end()) return false;

		collect_reusable_renders(target, old_ri, changed);
		keep_scrolls(old_ri);

		// The old boxes by element, for the damage check: Google's AI mode appends to <body> while its answer
		// streams, each append made <body> and its fixed boxes new, and new layer boxes repaint the whole view.
		// Reused subtrees stay as they are and aren't entered.
		std::unordered_set<const render_item*> reusable;
		for(const auto& [el, ri] : m_reusable_renders)
			reusable.insert(ri.get());

		using old_box = old_box_list::entry;
		old_box_list old;

		std::function<size_t(const std::shared_ptr<render_item>&)> collect = [&](const std::shared_ptr<render_item>& ri)
		{
			const size_t i = old.boxes.size();
			old.boxes.emplace_back();
			{
				old_box& b = old.boxes[i];
				b.serial = ri->serial();
				b.anonymous = ri->src_el()->is_anonymous();
				b.state = ri->damage_snapshot();

				auto* t = ri->as_text();
				const auto* pieces = t ? t->line_pieces() : nullptr;
				if(t)
				{
					b.word = t->m_scratch;
					b.skip = t->skip();
					if(!b.word) b.shown = t->shown_pieces();
				}

				if(pieces)
				{
					b.line = true;
					for(size_t k = 0; k < pieces->size(); k++)
						b.pieces.push_back(ri->line_piece_damage(k));
				}
			}

			old.by_element[ri->src_el().get()].push_back(i);
			if(reusable.contains(ri.get())) return i;

			for(const auto& child : ri->children())
			{
				// taken out of the document: no new box stands for it
				if(!child->src_el()->parent_ptr()) continue;

				const size_t c = collect(child);
				if(old.boxes[c].anonymous) old.boxes[i].anonymous_children.push_back(c);
			}

			return i;
		};

		collect(old_ri);

		// The old boxes go before the new ones are made, so these take their places in the heap: made while the old
		// were alive, each rebuild left the size classes of the boxes with holes (Reddit: ~13 MB in 256-byte blocks).
		// Kept subtrees stay in m_reusable_renders; the old root goes when its place takes the new one.
		old_ri->children().clear();

		bool ok = rebuild_render_block_all(target, parent_ri, it);

		for(auto& [el, ri] : m_reusable_renders)
			ri->m_reused = false;

		m_reusable_renders.clear();

		if(ok)
		{
			adopt_damage(*it, parent_ri, old);
			parent_ri->invalidate_ink();
		}

		return ok;
	}

	// gives the fresh boxes the damage state of the old ones they stand for
	struct document::damage_adoption
	{
			using old_box = old_box_list::entry;

			const old_box_list& old;
			std::unordered_map<const render_item*, uint32_t> was;
			std::vector<render_item*> adopted;

			// An element with several boxes (the words of a text, an inline split around a block) has them in tree order:
			// with as many as before, the k-th stands for the old k-th. A changed text is a new element.
			std::unordered_map<const element*, size_t> fresh_count;
			std::unordered_map<const element*, size_t> taken;

			// a text's old boxes as pieces: a line item (render_text::line_pieces) stands for each of its pieces
			using piece = std::pair<const render_item::damage_state*, uint32_t>;
			std::unordered_map<const element*, std::vector<piece>> old_pieces;

			explicit damage_adoption(const old_box_list& o) : old(o) {}

			bool reused(const std::shared_ptr<render_item>& ri, const std::vector<size_t>& olds) const;
			void count(const std::shared_ptr<render_item>& ri);
			const std::vector<piece>* pieces_of(const element* el, const std::vector<size_t>& olds);
			std::unique_ptr<text_boxes_before> boxes_before(const std::vector<size_t>& olds) const;
			const old_box* old_anonymous(render_item& parent, const old_box* old_parent, const render_item* ri) const;
			void walk(const std::shared_ptr<render_item>& ri, const old_box* old_parent);
	};

	void document::adopt_damage(const std::shared_ptr<render_item>& fresh, const std::shared_ptr<render_item>& parent_ri,
	                            const old_box_list& old)
	{
		damage_adoption pass(old);
		pass.count(fresh);
		pass.walk(fresh, nullptr);
		if(pass.was.empty()) return;

		parent_ri->dmg_children_replaced(pass.was);
		for(render_item* ri : pass.adopted)
			ri->dmg_children_replaced(pass.was);
	}

	bool document::damage_adoption::reused(const std::shared_ptr<render_item>& ri, const std::vector<size_t>& olds) const
	{
		for(size_t i : olds)
		{
			if(old.boxes[i].serial == ri->serial()) return true;
		}

		return false;
	}

	void document::damage_adoption::count(const std::shared_ptr<render_item>& ri)
	{
		const element* el = ri->src_el().get();
		auto it = old.by_element.find(el);
		if(it != old.by_element.end() ? reused(ri, it->second) : !el->is_anonymous()) return;

		fresh_count[el]++;
		for(const auto& child : ri->children())
			count(child);
	}

	const std::vector<document::damage_adoption::piece>* document::damage_adoption::pieces_of(const element* el,
	                                                                                          const std::vector<size_t>& olds)
	{
		auto at = old_pieces.find(el);
		if(at != old_pieces.end()) return &at->second;

		bool lines = false;
		for(size_t i : olds)
			lines = lines || old.boxes[i].line;

		if(!lines) return nullptr;

		auto& out = old_pieces[el];
		for(size_t i : olds)
		{
			const old_box& b = old.boxes[i];
			if(!b.line)
				out.emplace_back(&b.state, b.serial);
			else
				for(const auto& p : b.pieces)
					out.emplace_back(&p, b.serial);
		}

		return &out;
	}

	std::unique_ptr<text_boxes_before> document::damage_adoption::boxes_before(const std::vector<size_t>& olds) const
	{
		auto ret = std::make_unique<text_boxes_before>();
		const bool words = std::ranges::any_of(olds, [&](size_t i) { return old.boxes[i].word; });

		for(size_t i : olds)
		{
			const old_box& b = old.boxes[i];
			if(b.line)
				ret->pieces.insert(ret->pieces.end(), b.pieces.begin(), b.pieces.end());
			else
				ret->pieces.push_back(b.state);

			if(b.skip) continue;

			ret->serials.push_back(b.serial);
			if(!words) ret->lines.push_back({b.state, b.shown});
		}

		return ret;
	}

	// anonymous wrappers are new elements every build: the one at the same place among the old box's anonymous
	// children stands for it, or everything in it would be new
	const document::old_box_list::entry* document::damage_adoption::old_anonymous(render_item& parent, const old_box* old_parent,
	                                                                              const render_item* ri) const
	{
		if(!old_parent) return nullptr;

		size_t k = 0;
		for(const auto& child : parent.children())
		{
			if(child.get() == ri) break;

			if(child->src_el()->is_anonymous()) k++;
		}

		return k < old_parent->anonymous_children.size() ? &old.boxes[old_parent->anonymous_children[k]] : nullptr;
	}

	void document::damage_adoption::walk(const std::shared_ptr<render_item>& ri, const old_box* old_parent)
	{
		const element* el = ri->src_el().get();
		const old_box* match = nullptr;
		auto it = old.by_element.find(el);
		if(it != old.by_element.end())
		{
			if(reused(ri, it->second)) return;

			size_t k = taken[el]++;

			// its layout tells which line stands for which
			auto* text = ri->as_text();
			if(text && !text->has_piece() && !text->is_fragment() && fresh_count[el] == 1)
			{
				text->set_before(boxes_before(it->second));
				was[ri.get()] = old.boxes[it->second.front()].serial;
				return;
			}

			if(auto* pieces = pieces_of(el, it->second))
			{
				if(pieces->size() == fresh_count[el])
				{
					const auto& [state, serial] = (*pieces)[k];
					ri->adopt_damage(*state);
					was[ri.get()] = serial;
					adopted.push_back(ri.get());
				}

				return;
			}

			if(it->second.size() == fresh_count[el]) match = &old.boxes[it->second[k]];
		}
		else if(ri->src_el()->is_anonymous())
		{
			auto parent = ri->parent();
			if(parent) match = old_anonymous(*parent, old_parent, ri.get());
		}
		else
			return; // a new element: all in it is painted as new

		if(match)
		{
			ri->adopt_damage(match->state);
			was[ri.get()] = match->serial;
			adopted.push_back(ri.get());
		}

		for(const auto& child : ri->children())
			walk(child, match);
	}

	// in-flow block children off the paths from target to the changed elements
	void document::collect_reusable_renders(const element::ptr& target, const std::shared_ptr<render_item>& old_ri,
	                                        const std::vector<element::ptr>& changed)
	{
		m_reusable_renders.clear();
		{
			std::unordered_set<const element*> dirty;
			std::vector<element*> path_nodes{target.get()};

			for(const auto& p : changed)
			{
				std::vector<element*> path;
				element::ptr c = p;

				while(c && c != target)
				{
					path.push_back(c.get());
					c = c->parent();
				}

				if(!c) continue;

				for(element* e : path)
				{
					if(dirty.insert(e).second) path_nodes.push_back(e);
				}
			}

			auto live_single = [](element* el) -> std::shared_ptr<render_item>
			{
				std::erase_if(el->m_renders, [](const std::weak_ptr<render_item>& r) { return r.expired(); });

				return el->m_renders.size() == 1 ? el->m_renders.front().lock() : nullptr;
			};

			// A slot or another display: contents element between them passes its children to the node's box. Reddit
			// slots nearly everything: its posts were never kept, and each rebuild of <body> made the whole feed anew.
			auto child_of = [](const element* el, const element* node)
			{
				for(auto p = el->parent(); p; p = p->parent())
				{
					if(p.get() == node) return true;
					if(p->css().get_display() != display_contents) return false;
				}

				return false;
			};

			for(element* node : path_nodes)
			{
				auto node_ri = node == target.get() ? old_ri : live_single(node);
				if(!node_ri) continue;

				for(const auto& child : node_ri->children())
				{
					element* el = child->src_el().get();
					if(!el || !child_of(el, node) || el->is_anonymous() || dirty.contains(el)) continue;
					if(live_single(el) != child || child->m_made_display != el->css().get_display()) continue;
					if(!el->is_block_box() || el->css().get_float() != float_none) continue;

					auto pos = el->css().get_position();
					if(pos == element_position_absolute || pos == element_position_fixed) continue;

					m_reusable_renders[el] = child;
				}
			}

			if(render_item::layout_log_on())
			{
				char buf[64];
				snprintf(buf, sizeof(buf), "  kept %zu, path %zu", m_reusable_renders.size(), path_nodes.size());
				log_rebuild(buf, target);
			}
		}
	}

	void document::rebuild_root_render(const std::vector<element::ptr>& changed)
	{
		if(!m_root_render)
		{
			rebuild_render_tree();
			return;
		}

		log_rebuild("root (kept subtrees)", m_root);
		collect_reusable_renders(m_root, m_root_render, changed);
		keep_scrolls(m_root_render);

		m_backdrop_boxes.clear();
		m_tabular_elements.clear();

		auto fresh = m_root->create_render_item(nullptr);
		append_top_layer(fresh);

		fix_tables_layout();
		m_tabular_elements.clear();

		if(fresh)
		{
			fresh = fresh->init();
			restore_scrolls(fresh);
		}

		for(auto& [el, ri] : m_reusable_renders)
			ri->m_reused = false;

		m_reusable_renders.clear();
		m_root_render = fresh;

		clear_fixed_boxes();

		m_paint_generation++;
		invalidate_content();

		if(m_root_render)
		{
			m_root_render->mark_layout_dirty();
			invalidate_positioned();
		}

		m_layout_dirty = true;
	}

	std::shared_ptr<render_item> document::take_reusable_render(const element* el)
	{
		if(m_reusable_renders.empty()) return nullptr;

		auto it = m_reusable_renders.find(el);
		if(it == m_reusable_renders.end()) return nullptr;

		auto ri = it->second;
		m_reusable_renders.erase(it);
		ri->m_reused = true;
		render_item_block::renumber(ri);
		return ri;
	}

	void document::forget_reusable_renders(const element* owner, const element* built)
	{
		if(m_reusable_renders.empty()) return;

		for(const element* el = owner; el && el != built; el = el->parent_ptr())
			m_reusable_renders.erase(el);
	}

	bool document::rebuild_render_block_all(const element::ptr& target, const std::shared_ptr<render_item>& parent_ri,
	                                        std::list<std::shared_ptr<render_item>>::iterator it)
	{
		target->m_renders.clear();
		m_tabular_elements.clear();

		auto fresh = target->create_render_item(parent_ri);
		if(!fresh)
		{
			m_reusable_renders.clear();
			return false;
		}

		fix_tables_layout();
		m_tabular_elements.clear();

		fresh = fresh->init();
		restore_scrolls(fresh);
		*it = fresh;
		fresh->mark_layout_dirty();
		return true;
	}

	void document::flush_pseudo_owners()
	{
		if(m_pseudo_owners.empty()) return;

		auto owners = std::move(m_pseudo_owners);
		m_pseudo_owners.clear();

		for(const auto& rec : owners)
		{
			auto owner = rec.owner.lock();
			if(!owner) continue;

			// logs restyles that left a removed pseudo-element drawn
			if(render_item::layout_log_on())
			{
				bool scheduled = m_tree_dirty;
				for(const auto& w : m_pending_children)
				{
					auto p = w.lock();
					for(auto a = owner; p && a && !scheduled; a = a->parent())
						scheduled = a == p;

					if(scheduled) break;
				}

				if(!scheduled) log_rebuild((std::string("pseudo kept by ") + rec.reason).c_str(), owner);
			}

			children_changed(owner);
		}
	}

	void document::flush_children_changes()
	{
		flush_pseudo_owners();
		if(m_pending_children.empty()) return;

		auto pending = std::move(m_pending_children);
		m_pending_children.clear();

		if(m_tree_dirty || !m_root_render || !m_root) return;

		std::vector<std::pair<size_t, element::ptr>> parents; // with the depth
		std::unordered_set<const element*> seen;
		for(const auto& weak : pending)
		{
			auto parent = weak.lock();
			if(!parent || !seen.insert(parent.get()).second) continue;

			const element* top = parent.get();
			bool hidden = parent->css().get_display() == display_none;
			size_t depth = 0;

			while(const element* up = top->parent_ptr())
			{
				top = up;
				depth++;
				if(top->css().get_display() == display_none) hidden = true;
			}

			if(top == m_root.get() && !hidden) parents.emplace_back(depth, parent);
		}

		// The outer ones first: the boxes they make for new children are made from what is inside by now.
		std::stable_sort(parents.begin(), parents.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

		static const bool update_off = []
		{
			const char* v = getenv("YURBA_HTML_BOX_UPDATE");
			return v && *v == '0';
		}();
		static const bool check = getenv("YURBA_HTML_BOX_CHECK") != nullptr;

		const uint32_t first_new = render_item::s_serial.load(std::memory_order_relaxed);
		std::vector<element::ptr> updated;

		auto box_owner = [](element::ptr el)
		{
			while(el && el->css().get_display() == display_contents)
				el = el->parent();

			return el;
		};

		auto made_now = [&](const element::ptr& el)
		{
			const auto ri = el->get_render_item();
			return ri && ri->serial() >= first_new;
		};

		if(!update_off)
		{
			std::erase_if(parents,
			              [&](const auto& p)
			              {
							  const auto owner = box_owner(p.second);
							  if(!owner) return false;
							  if(!updated.empty() && made_now(owner)) return true;
							  if(!update_block_children(owner)) return false;

							  if(render_item::layout_log_on()) log_rebuild("children updated", owner);
							  updated.push_back(owner);
							  return true;
						  });
		}

		// each target with the parents changed under it
		std::vector<std::pair<element::ptr, std::vector<element::ptr>>> targets;
		std::unordered_map<const element*, size_t> target_index;
		for(const auto& [parent_depth, parent] : parents)
		{
			auto target = render_block_of(parent);
			if(!target)
			{
				log_rebuild("no block of", parent);

				std::vector<element::ptr> all;
				for(const auto& w : pending)
				{
					if(auto p = w.lock()) all.push_back(p);
				}

				rebuild_root_render(all);
				return;
			}

			const auto [at, added] = target_index.emplace(target.get(), targets.size());
			if(added)
				targets.push_back({target, {parent}});
			else
				targets[at->second].second.push_back(parent);

			if(render_item::layout_log_on())
			{
				log_rebuild("block of", parent);
				log_rebuild("  -> block", target);
			}
		}

		if(targets.empty() && updated.empty()) return;

		// The deepest first, each with only its own changes: a target inside another is then an unchanged subtree the
		// outer rebuild keeps. With all changes given to the outermost one, a node added to <body> (Reddit's hover
		// cards and toasts) rebuilt the paths to every other change on the page too, ~400 boxes each time.
		std::vector<std::pair<size_t, size_t>> order; // depth, index
		for(size_t i = 0; i < targets.size(); i++)
		{
			size_t depth = 0;
			for(auto a = targets[i].first->parent(); a; a = a->parent())
				depth++;

			order.emplace_back(depth, i);
		}

		std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

		for(const auto& [depth, i] : order)
		{
			const auto& [target, changed] = targets[i];
			if(!rebuild_render_block(target, changed))
			{
				log_rebuild("block rebuild failed", target);
				tree_changed();
				return;
			}
		}

		if(check)
		{
			for(const auto& owner : updated)
				check_block_children(owner);
		}

		// only the rebuilt paths lost their ink (rebuild_render_block): a new paint generation made the next hit test
		// measure the whole page again (YouTube rebuilds its seek tooltip on every mouse move)
		m_rebuild_generation++;
		invalidate_positioned();
		invalidate_content();
		m_layout_dirty = true;
	}
} // namespace yurba::html
