#include "document.h"
#include "el_control.h"
#include "el_meter.h"
#include "html_tag.h"
#include "render_inline_context.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

namespace yurba::html
{
	// An in-flow block box in an inline formatting context: it was made out of flow or inline-level, and the
	// context never lays it out, so its parent's boxes must be made anew. YouTube's comments header is
	// position: absolute until its screen-reader-only attribute goes.
	bool document_detail::block_in_inline_context(const element::ptr& el)
	{
		if(!el->is_block_box() || el->css().get_float() != float_none) return false;

		auto pos = el->css().get_position();
		if(pos == element_position_absolute || pos == element_position_fixed) return false;

		auto ri = el->get_render_item();
		auto pr = ri ? ri->parent() : nullptr;
		return dynamic_cast<render_item_inline_context*>(pr.get()) != nullptr;
	}

	void document::set_render_cutoff(const std::vector<element::ptr>& hidden)
	{
		if(hidden.empty() && m_render_cutoff.empty()) return;

		m_render_cutoff.clear();
		for(const auto& el : hidden)
			m_render_cutoff.insert(el.get());

		if(m_root) rebuild_render_tree();
	}

	void document::rebuild_render_tree()
	{
		log_rebuild("tree", m_root);
		if(m_root_render) keep_scrolls(m_root_render);

		m_backdrop_boxes.clear();
		m_tabular_elements.clear();

		m_root_render = m_root->create_render_item(nullptr);
		append_top_layer(m_root_render);

		fix_tables_layout();

		// init() can change the item's type
		if(m_root_render)
		{
			m_root_render = m_root_render->init();
			restore_scrolls(m_root_render);
		}

		clear_fixed_boxes();

		m_paint_generation++;
		invalidate_content();
		invalidate_layout();
	}

	void document::keep_scrolls(const std::shared_ptr<render_item>& ri)
	{
		const auto el = ri->src_el();
		if(!el->parent_ptr() && el != m_root)
		{
			drop_renders(ri);
			return;
		}

		auto kept = m_reusable_renders.find(el.get());
		if(kept != m_reusable_renders.end() && kept->second == ri) return;

		ri->before_rebuild();
		if(ri->uses_scrollbar()) el->set_kept_bar_pass(m_layout_pass);

		if(const auto& sv = ri->get_scroll_view())
		{
			auto top = el;
			while(top->parent())
				top = top->parent();

			el->set_kept_scroll(top == m_root && (sv->get_left() != 0_px || sv->get_top() != 0_px) ? sv : nullptr);
		}

		for(const auto& child : ri->children())
			keep_scrolls(child);
	}

	void document::restore_scrolls(const std::shared_ptr<render_item>& ri)
	{
		if(ri->m_reused) return;

		const auto el = ri->src_el();
		if(el->has_kept_scroll()) ri->set_scroll_view(el->take_kept_scroll());

		// not one from before the element was hidden: shown again it starts without
		if(el->kept_bar_pass() == m_layout_pass) ri->use_scrollbar();

		for(const auto& child : ri->children())
			restore_scrolls(child);
	}

	void document::anchors_scrolled()
	{
		std::erase_if(m_anchored, [](const std::weak_ptr<element>& w) { return w.expired(); });

		for(const auto& weak_el : m_anchored)
		{
			if(auto el = weak_el.lock()) mark_layout_dirty(el);
		}
	}

	namespace
	{
		void refresh_anonymous_box(const element* parent, const std::shared_ptr<render_item>& box)
		{
			const element::ptr el = box->src_el();
			if(!el->is_anonymous() || el->parent_ptr() != parent) return;

			el->compute_styles(false);
			box->mark_layout_dirty();

			// a table's are inside one another
			for(const auto& child : box->children())
				refresh_anonymous_box(el.get(), child);
		}
	} // namespace

	// They are nobody's children, so a restyle doesn't reach them: text beside a block kept the text-align, line-height and
	// direction its parent had when the box was made.
	void document::refresh_anonymous_boxes(const element::ptr& el)
	{
		if(!el->as_html_tag()) return;

		el->run_on_renderers(
			[&](const std::shared_ptr<render_item>& ri)
			{
				for(const auto& child : ri->children())
					refresh_anonymous_box(el.get(), child);

				// an inline item of a flex or grid container is inside its own
				if(const auto around = ri->parent()) refresh_anonymous_box(el.get(), around);
				return true;
			});

		// the box of a row or a row group isn't among its element's: its cells are found from what is in them
		if(!is_one_of(el->css().get_display(), display_table_row, display_table_row_group, display_table_header_group,
		              display_table_footer_group))
			return;

		for(const auto& child : el->children())
		{
			child->run_on_renderers(
				[&](const std::shared_ptr<render_item>& ri)
				{
					for(auto box = ri->parent(); box && box->src_el()->is_anonymous(); box = box->parent())
					{
						if(box->src_el()->parent_ptr() != el.get()) continue;

						refresh_anonymous_box(el.get(), box);
						break;
					}

					return true;
				});
		}
	}

	void document::mark_layout_dirty(const element::ptr& el)
	{
		refresh_anonymous_boxes(el);

		el->run_on_renderers(
			[](const std::shared_ptr<render_item>& ri)
			{
				ri->mark_layout_dirty();
				return true;
			});

		for(const auto& child : el->children())
		{
			mark_layout_dirty(child);
		}

		m_layout_dirty = true;
	}

	namespace
	{
		bool is_pseudo(const element* e)
		{
			return e->tag() == __tag_before_ || e->tag() == __tag_after_;
		}
	} // namespace

	// what layout_changed does for el after a restyle
	struct document::layout_change
	{
			document& doc;
			const element::ptr& el;
			const std::vector<std::shared_ptr<const element>>* pseudo_before;
			bool deep;
			bool computed_subtree;
			bool box_only;

			bool display_changed(const std::vector<intptr_t>& display_before, int display_depth);
			void rebuild_pseudo_hosts();
			void rebuild_below(bool displays);
			static void find_changed(const element::ptr& e, bool displays, std::vector<element::ptr>& changed);
			void pseudo_changed();
			static bool in_flow(const element::ptr& e);
			static void clear_marks(const element::ptr& x);
			void mark(const element::ptr& e, bool top);
	};

	void document::layout_changed(const element::ptr& el, const std::vector<intptr_t>& display_before,
	                              const std::vector<std::shared_ptr<const element>>* pseudo_before, bool deep, int display_depth,
	                              bool computed_subtree, bool box_only)
	{
		layout_change change{*this, el, pseudo_before, deep, computed_subtree, box_only};
		if(change.display_changed(display_before, display_depth))
		{
			mark_restyled(el, computed_subtree, box_only);
			return;
		}

		if(auto parent = el->parent(); parent && block_in_inline_context(el)) children_changed(parent);

		const auto own = el->as_html_tag();
		if(computed_subtree || (own && own->m_spaces_changed)) change.rebuild_below(computed_subtree && display_depth >= 0);

		// its rebuild covers the pseudo-elements, not the other children
		if(pseudo_before) change.pseudo_changed();

		mark_restyled(el, computed_subtree, box_only);
	}

	void document::mark_restyled(const element::ptr& el, bool computed_subtree, bool box_only)
	{
		layout_change change{*this, el, nullptr, false, computed_subtree, box_only};
		change.mark(el, true);
		m_layout_dirty = true;
	}

	// true when boxes are made anew for it, so nothing else is left to do
	bool document::layout_change::display_changed(const std::vector<intptr_t>& display_before, int display_depth)
	{
		borrowed_list<intptr_t> after(doc.m_display_lists[1]);
		borrowed_list<element*> els(doc.m_display_els);
		auto& display_after = after.list;
		auto& display_els = els.list;
		collect_display(el, display_after, &display_els, display_depth);

		if(display_after == display_before) return false;

		bool targeted = false;
		if(display_after.size() == display_before.size())
		{
			targeted = true;
			for(size_t i = 0; i < display_after.size() && targeted; i++)
			{
				if(display_after[i] == display_before[i] || !display_els[i]) continue;

				if(auto parent = display_els[i]->parent())
					doc.children_changed(parent);
				else
					targeted = false;
			}
		}

		if(targeted) return false;

		if(auto parent = el->parent())
		{
			doc.children_changed(parent);

			if(pseudo_before) rebuild_pseudo_hosts();
		}
		else
		{
			log_rebuild("root display", el);
			doc.tree_changed();
		}

		return true;
	}

	// the parent's rebuild keeps the boxes of the children it takes for unchanged: the host of a
	// ::before or ::after that came or went is made again too (hovering a box with a :hover::after
	// rule restyled along with another one showed no ::after)
	void document::layout_change::rebuild_pseudo_hosts()
	{
		std::vector<std::shared_ptr<const element>> pseudo_after;
		collect_pseudo(el, pseudo_after, deep);

		std::unordered_set<const element*> before;
		std::unordered_set<const element*> after;
		for(const auto& p : *pseudo_before)
			before.insert(p.get());
		for(const auto& p : pseudo_after)
			after.insert(p.get());

		for(const auto& p : pseudo_after)
		{
			if(before.contains(p.get()) || !is_pseudo(p.get())) continue;

			if(auto host = p->parent()) doc.children_changed(host);
		}

		for(const auto& p : *pseudo_before)
		{
			if(after.contains(p.get()) || !is_pseudo(p.get())) continue;

			auto ri = const_cast<element*>(p.get())->get_render_item();
			auto pr = ri ? ri->parent() : nullptr;
			if(pr && pr->src_el()) doc.children_changed(pr->src_el());
		}
	}

	// displays: false when display_changed compared those of the whole subtree
	void document::layout_change::find_changed(const element::ptr& e, bool displays, std::vector<element::ptr>& changed)
	{
		if(e->is_replaced()) return;

		if(auto own = e->as_html_tag(); own && own->m_spaces_changed)
		{
			own->m_spaces_changed = false;
			changed.push_back(e);
		}

		for(const auto& child : e->children())
		{
			auto t = child->as_html_tag();
			if(!t) continue;

			if(displays && t->m_display_changed && (changed.empty() || changed.back() != e)) changed.push_back(e);

			find_changed(child, displays, changed);
		}
	}

	void document::layout_change::rebuild_below(bool displays)
	{
		// children_changed runs after the walk: for a <select> it replaces the children
		std::vector<element::ptr> changed;
		find_changed(el, displays, changed);

		for(const auto& e : changed)
			doc.children_changed(e);
	}

	// makes the boxes anew where a pseudo-element came or went
	void document::layout_change::pseudo_changed()
	{
		std::vector<std::shared_ptr<const element>> pseudo_after;
		collect_pseudo(el, pseudo_after, deep);
		if(pseudo_after == *pseudo_before) return;

		if(el->parent())
		{
			doc.children_changed(el);
			return;
		}

		std::unordered_set<const element*> before;
		std::unordered_set<const element*> after;
		for(const auto& p : *pseudo_before)
			before.insert(p.get());
		for(const auto& p : pseudo_after)
			after.insert(p.get());

		for(const auto& p : pseudo_after)
		{
			if(!before.contains(p.get()) && is_pseudo(p.get()))
			{
				if(auto host = p->parent()) doc.children_changed(host);
			}
		}

		for(const auto& p : *pseudo_before)
		{
			if(after.contains(p.get()) || !is_pseudo(p.get())) continue;

			// without a box (its host hidden or not built yet) it leaves nothing to rebuild: a class change on
			// <html> makes the pseudo-elements of Google's closed menus anew, and each one rebuilt the whole tree
			auto ri = const_cast<element*>(p.get())->get_render_item();
			if(!ri) continue;

			auto pr = ri->parent();
			if(pr && pr->src_el())
				doc.children_changed(pr->src_el());
			else
			{
				log_rebuild("root pseudo", el);
				doc.tree_changed();
				return;
			}
		}
	}

	// one of its boxes is in the flow, as far as is known
	bool document::layout_change::in_flow(const element::ptr& e)
	{
		bool found = false;
		e->run_on_renderers(
			[&](const std::shared_ptr<render_item>& ri)
			{
				found = found || !ri->m_out_of_flow;
				return true;
			});

		return found;
	}

	void document::layout_change::clear_marks(const element::ptr& x)
	{
		if(auto t = x->as_html_tag()) t->m_layout_style_changed = t->m_display_changed = false;

		for(const auto& c : x->children())
			clear_marks(c);
	}

	void document::layout_change::mark(const element::ptr& e, bool top)
	{
		if(auto tag = e->as_html_tag())
		{
			tag->m_display_changed = false;

			// A hidden box goes when its parent's boxes are updated. The flow around doesn't change when it was out of it.
			if(tag->m_layout_style_changed && e->css().get_display() == display_none && !in_flow(e))
			{
				clear_marks(e);
				doc.m_layout_dirty = true;
				return;
			}

			if(tag->m_layout_style_changed && box_only && top)
			{
				// Its descendants are laid out again against its new box when it is: their layouts are kept for
				// the containing block they were made for. YouTube's menus set body { position: fixed }, and the
				// whole page was laid out anew on each open and close.
				tag->m_layout_style_changed = false;
				e->run_on_renderers(
					[](const std::shared_ptr<render_item>& ri)
					{
						ri->mark_layout_dirty();
						return true;
					});

				doc.m_layout_dirty = true;
			}
			else if(tag->m_layout_style_changed)
			{
				// descendant sizes measured against it are stale too
				clear_marks(e);
				doc.mark_layout_dirty(e);
				return;
			}
		}
		else if(!e->is_text())
		{
			e->run_on_renderers(
				[](const std::shared_ptr<render_item>& ri)
				{
					ri->mark_layout_dirty();
					return true;
				});
		}

		if(!computed_subtree && top && !e->may_have_pseudo_children()) return;

		for(const auto& child : e->children())
		{
			if(computed_subtree || !top || child->tag() == __tag_before_ || child->tag() == __tag_after_) mark(child, false);
		}
	}

	void document::apply_styles(const element::ptr& el)
	{
		auto tag = dynamic_cast<html_tag*>(el.get());

		el->apply_stylesheet(m_master_css);
		if(tag) tag->apply_presentational_hints();
		el->apply_stylesheet(m_styles);
		el->apply_stylesheet(m_user_css);
		el->compute_styles();
	}

	void document::restyle(const element::ptr& el, bool shown)
	{
		restyle_reason_scope reason_scope(this, "restyle");
		style_cache_scope cache(this);

		if(!m_finalized || !el || !m_root) return;
		if(defer_hidden(el)) return;

		if(auto t = el->as_html_tag()) t->m_hidden_stale = false;

		note_svg_restyled(el.get());

		bool fresh = !el->initialized();
		note_styled(fresh ? "restyle-fresh" : "restyle", el, true);

		std::vector<intptr_t> display_before;
		std::vector<std::shared_ptr<const element>> pseudo_before;
		if(!fresh)
		{
			collect_display(el, display_before);
			collect_pseudo(el, pseudo_before, true);
		}

		size_t children_before = el->children().size();

		// A new subtree (a component's shadow content) can hold styled light children moved into its slots. They keep
		// their styles and are restyled alone below; otherwise nested components restyle once per level.
		std::vector<element::ptr> kept;
		std::unordered_set<const element*> keep;
		if(fresh && has_shadow_trees())
		{
			std::function<void(const element::ptr&)> find = [&](const element::ptr& e)
			{
				for(const auto& c : e->children())
				{
					auto t = c->as_html_tag();
					if(!t) continue;

					if(c->initialized() && c->is_slotted() && t->m_styles_computed)
					{
						kept.push_back(c);
						keep.insert(c.get());
					}
					else
					{
						find(c);
					}
				}
			};

			find(el);
		}

		// Nor are rows of the same shape styled with it, but as rows put into it later are: one, whose styles the others take
		std::vector<element::ptr> rows;
		if(shown || (fresh && !has_shadow_trees()))
		{
			find_new_rows(el, rows);
			for(const auto& row : rows)
				keep.insert(row.get());
		}

		struct keep_scope
		{
				const std::unordered_set<const element*>* saved = t_keep_styles;

				explicit keep_scope(const std::unordered_set<const element*>* k)
				{
					if(k) t_keep_styles = k;
				}

				~keep_scope() { t_keep_styles = saved; }
		};

		{
			keep_scope keeping(keep.empty() ? nullptr : &keep);
			el->reset_styles();

			prepare_new(el);

			apply_styles(el);
		}

		for(const auto& k : kept)
			restyle_element(k);

		if(!rows.empty()) restyle_new_siblings(rows);

		if(fresh)
			m_layout_dirty = true; // caller updates the render tree with children_changed()
		else if(el->children().size() != children_before)
		{
			children_changed(el);
			mark_restyled(el, true, false);
		}
		else
		{
			layout_changed(el, display_before, &pseudo_before, true);
		}
	}

	// Reads the attributes of an element that had no styles yet, with all inside it. An older one can hold such elements
	// too: moved, and given new content before anything was styled. The top ones go into found
	void document::prepare_new(const element::ptr& el, std::vector<element::ptr>* found)
	{
		if(keeps_style(el.get())) return;

		if(el->initialized())
		{
			for(const auto& child : el->children())
				prepare_new(child, found);

			return;
		}

		if(found) found->push_back(el);

		el->parse_attributes();
		if(auto tag = el->as_html_tag()) tag->save_presentational_hints();
		add_field_texts(this, el);
		mark_initialized(el);
	}

	void document::children_changed(const element::ptr& parent)
	{
		invalidate_positioned();
		if(parent && parent->tag() == _style_ && parent->initialized()) parent->parse_attributes();
		if(parent && parent->tag() == _textarea_)
		{
			if(auto ctl = dynamic_cast<el_control*>(parent.get())) ctl->text_children_changed();
		}

		if(!m_finalized || !m_root_render) return;

		m_layout_dirty = true;
		if(!m_top_layer.empty()) prune_top_layer();

		// a script replaced the fallback content of a <progress> or <meter> (textContent, innerHTML) and took the
		// bar's boxes with it
		if(auto meter = parent && (parent->tag() == _progress_ || parent->tag() == _meter_) && parent->initialized()
		                    ? dynamic_cast<el_meter*>(parent.get())
		                    : nullptr;
		   meter && !meter->part(__tag_meter_bar_))
		{
			meter->ensure_parts();
			for(const auto& child : parent->children())
			{
				if(el_meter::is_part(child->tag())) mark_initialized(child);
			}

			restyle(parent);
		}

		if(parent && (parent->tag() == _select_ || parent->tag() == _optgroup_ || parent->tag() == _option_))
		{
			for(auto p = parent; p; p = p->parent())
			{
				if(auto sel = dynamic_cast<el_control*>(p.get()))
				{
					if(sel->is_select() && sel->initialized() && !sel->rebuilding()) sel->rebuild_text();
					break;
				}
			}
		}

		if(m_tree_dirty || !parent) return;

		if(m_pending_children.empty() || m_pending_children.back().lock() != parent) m_pending_children.push_back(parent);
	}

	std::shared_ptr<element> document::find_anchor(const std::string& name, const element* for_el) const
	{
		element::ptr found;
		std::function<void(const element::ptr&)> walk = [&](const element::ptr& e)
		{
			if(e.get() == for_el) return;
			if(e->css().get_display() == display_none) return;

			for(const auto& n : e->css().get_anchor_names())
			{
				if(n == name)
				{
					found = e;
					break;
				}
			}

			for(const auto& c : e->children())
			{
				if(!c->is_text()) walk(c);
			}
		};

		if(m_root) walk(m_root);
		return found;
	}

	bool document::in_top_layer(const element* el) const
	{
		for(const auto& w : m_top_layer)
		{
			if(w.lock().get() == el) return true;
		}

		return false;
	}

	void document::top_layer_set(const element::ptr& el, bool on)
	{
		if(!el) return;

		bool was = in_top_layer(el.get());
		std::erase_if(m_top_layer,
		              [&](const std::weak_ptr<element>& w)
		              {
						  auto e = w.lock();
						  return !e || e == el;
					  });

		if(on) m_top_layer.push_back(el);
		el->m_top_layer_box = on;

		if(was == on && !on) return;
		if(!m_finalized || !m_root_render) return;

		if(auto parent = el->parent()) children_changed(parent);
		children_changed(m_root);
		m_layout_dirty = true;
	}

	void document::prune_top_layer()
	{
		bool gone = false;
		auto drop = [&](const std::function<bool(const element::ptr&)>& pred)
		{
			std::erase_if(m_top_layer,
			              [&](const std::weak_ptr<element>& w)
			              {
							  auto e = w.lock();
							  if(!e) return true;
							  if(!pred(e)) return false;

							  gone = true;
							  e->m_top_layer_box = false;
							  return true;
						  });
		};

		drop(
			[&](const element::ptr& e)
			{
				element::ptr top = e;
				while(top->parent())
					top = top->parent();

				return top != m_root;
			});

		if(!gone) return;

		std::vector<element::ptr> boxes;
		drop(
			[&](const element::ptr& e)
			{
				if(e->tag() != __tag_backdrop_) return false;

				auto par = e->parent();
				if(!par) return true;

				const auto& kids = par->children();
				auto it = std::find(kids.begin(), kids.end(), e);
				if(it != kids.end() && ++it != kids.end() && in_top_layer(it->get())) return false;

				boxes.push_back(e);
				return true;
			});

		for(const auto& box : boxes)
		{
			auto par = box->parent();
			par->removeChild(box);
			children_changed(par);
		}

		children_changed(m_root);
	}

	void document::append_top_layer(const std::shared_ptr<render_item>& root_ri)
	{
		if(m_top_layer.empty() || !root_ri) return;

		for(const auto& w : m_top_layer)
		{
			auto el = w.lock();
			if(!el || el->css().get_display() == display_none) continue;

			element::ptr top = el;
			bool hidden = false;
			while(top->parent())
			{
				top = top->parent();
				if(top->css().get_display() == display_none || top->is_replaced() || // <iframe> children have no boxes
				   top->css().get_content_visibility() == content_visibility_hidden)
				{
					hidden = true;
				}
			}

			if(top != m_root || hidden) continue;

			if(auto ri = el->create_render_item(root_ri)) root_ri->add_child(ri);
		}
	}
} // namespace yurba::html
