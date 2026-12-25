#include <optional>
#include "document.h"
#include "document_container.h"
#include "render_item.h"
#include "types.h"

namespace yurba::html
{
	// overlay_boxes: the boxes drawn as layers over the content, in paint order
	struct document::overlay_scan
	{
			// painting order: per stacking context from the root's down, z-index, then the order of the render tree
			struct entry
			{
					std::shared_ptr<render_item> ri;
					std::vector<std::pair<int, size_t>> path; // the box and its stacking contexts: z-index, preorder
			};

			document& doc;
			std::vector<entry> found;
			std::unordered_map<render_item*, size_t> tree_order;
			std::unordered_set<render_item*> seen;

			// one round of lift()
			entry lowest;
			std::vector<std::pair<entry, std::optional<position>>> lifted;
			std::optional<entry> blocker;
			std::unordered_set<render_item*> holds_overlay;
			position vp;

			explicit overlay_scan(document& d) : doc(d) {}

			void number(const std::shared_ptr<render_item>& r, size_t& next);
			size_t order_of(const std::shared_ptr<render_item>& ri);
			std::vector<std::pair<int, size_t>> path_of(const std::shared_ptr<render_item>& ri);
			static bool before(const entry& a, const entry& b);
			void consider(const std::shared_ptr<render_item>& ri);
			void collect();
			void walk(const std::shared_ptr<render_item>& ri, const position* clip);
			void walk_stacking_context(const std::shared_ptr<render_item>& ch, const position* clip);
			bool walk_clipping(const std::shared_ptr<render_item>& ch, const position* clip);
			void lift();
	};

	bool document::overlay_boxes(std::vector<std::shared_ptr<render_item>>& boxes)
	{
		boxes.clear();

		std::vector<render_item*> old_promoted;
		for(const auto& w : m_promoted)
		{
			if(auto ri = w.lock())
			{
				ri->set_promoted(false);
				old_promoted.push_back(ri.get());
			}
		}

		m_promoted.clear();
		m_promoted_clip.clear();

		std::vector<render_item*> old_blocked;
		for(const auto& w : m_overlay_blocked)
		{
			if(auto ri = w.lock())
			{
				ri->set_overlay_blocked(false);
				old_blocked.push_back(ri.get());
			}
		}

		m_overlay_blocked.clear();

		if(!m_root || !m_root_render) return !old_promoted.empty() || !old_blocked.empty();

		overlay_scan scan(*this);
		scan.collect();
		scan.lift();

		for(auto& e : scan.found)
			boxes.push_back(std::move(e.ri));

		if(old_blocked.size() != m_overlay_blocked.size()) return true;

		for(size_t i = 0; i < old_blocked.size(); i++)
		{
			if(old_blocked[i] != m_overlay_blocked[i].lock().get()) return true;
		}

		if(old_promoted.size() != m_promoted.size()) return true;

		for(size_t i = 0; i < old_promoted.size(); i++)
		{
			if(old_promoted[i] != m_promoted[i].lock().get()) return true;
		}

		return false;
	}

	void document::overlay_scan::number(const std::shared_ptr<render_item>& r, size_t& next)
	{
		tree_order.emplace(r.get(), next++);
		for(const auto& ch : r->children())
			number(ch, next);
	}

	// Sticky, fixed and promoted boxes of one z-index are painted in tree order: Google's AI mode has a fixed
	// rail after a relative top bar, both z-index 150, and the bar was drawn over the rail.
	size_t document::overlay_scan::order_of(const std::shared_ptr<render_item>& ri)
	{
		if(tree_order.empty())
		{
			size_t next = 0;
			number(doc.m_root_render, next);
		}

		auto it = tree_order.find(ri.get());
		return it == tree_order.end() ? tree_order.size() : it->second;
	}

	// Google Maps' menu is a z-index 1 drawer next to a fixed scrim, both in a z-index 10 box, and its rail is a
	// z-index 1 box beside that one: keyed by the outermost context and their own z-index, the rail's buttons
	// were made layers over the scrim, and the drawer stayed in the content under both
	std::vector<std::pair<int, size_t>> document::overlay_scan::path_of(const std::shared_ptr<render_item>& ri)
	{
		std::vector<std::pair<int, size_t>> path{{ri->paint_z_index(), order_of(ri)}};

		for(auto a = ri->parent(); a && !a->is_root(); a = a->parent())
		{
			if(a->creates_stacking_context()) path.emplace_back(a->paint_z_index(), order_of(a));
		}

		std::reverse(path.begin(), path.end());
		return path;
	}

	bool document::overlay_scan::before(const entry& a, const entry& b)
	{
		const size_t n = std::min(a.path.size(), b.path.size());
		for(size_t i = 0; i < n; i++)
		{
			if(a.path[i] != b.path[i]) return a.path[i] < b.path[i];
		}

		return a.path.size() < b.path.size();
	}

	void document::overlay_scan::consider(const std::shared_ptr<render_item>& ri)
	{
		if(!ri || ri->src_el()->get_render_item() != ri || !ri->is_visible()) return;

		auto pos = ri->css().get_position();
		if(pos != element_position_fixed && pos != element_position_sticky) return;
		if(!seen.insert(ri.get()).second || !ri->is_overlay_box()) return;

		// nested viewport-attached boxes are drawn with their outer box
		for(auto a = ri->parent(); a && !a->is_root(); a = a->parent())
		{
			auto ap = a->css().get_position();
			if(ap == element_position_fixed || ap == element_position_sticky) return;
		}

		found.push_back({ri, path_of(ri)});
	}

	void document::overlay_scan::collect()
	{
		for(auto it = doc.m_sticky.begin(); it != doc.m_sticky.end(); ++it)
			consider(it->lock());
		for(const auto& w : doc.m_fixed_items)
			consider(w.lock());

		std::stable_sort(found.begin(), found.end(), before);
	}

	// in document coordinates
	void document::overlay_scan::walk(const std::shared_ptr<render_item>& ri, const position* clip)
	{
		for(const auto& ch : ri->children())
		{
			if(found.size() + lifted.size() > 64) return;
			if(!ch->is_visible() || ch->css().get_display() == display_none) continue;

			auto pos = ch->css().get_position();
			if(pos == element_position_fixed || pos == element_position_sticky) continue;

			const bool sc = ch->creates_stacking_context();
			if(sc && ch->is_painted_positioned())
			{
				walk_stacking_context(ch, clip);
				continue;
			}

			if(sc || ch->css().skips_contents()) continue;

			if(!walk_clipping(ch, clip)) walk(ch, clip);
		}
	}

	void document::overlay_scan::walk_stacking_context(const std::shared_ptr<render_item>& ch, const position* clip)
	{
		entry e{ch, path_of(ch)};
		bool holds = holds_overlay.contains(ch.get());
		if(!holds && before(lowest, e))
		{
			position p = ch->get_placement(true);
			position b;
			bool any = false;
			ch->painted_bounds(b, any, p.x - ch->pos().x, p.y - ch->pos().y);

			if(any && b.height <= vp.height * 3_px)
			{
				lifted.push_back({e, clip ? std::optional<position>(*clip) : std::nullopt});
			}
			else if(any && (!blocker || before(*blocker, e)))
			{
				blocker = e;
			}
		}
		else if(holds && ch->composites_transparently())
		{
			walk(ch, clip);
		}
	}

	// A box that clips has no scroll view while nothing overflows it by layout, and a transform is
	// not layout: the icons of bing.com's related searches are a sprite scaled inside a 20 px
	// box with overflow: hidden, and as layers of their own they were drawn whole.
	bool document::overlay_scan::walk_clipping(const std::shared_ptr<render_item>& ch, const position* clip)
	{
		const auto& sv = ch->get_scroll_view();
		const auto& ccss = ch->css();

		// overflow: clip keeps overflow-x/y visible and sets flags of its own; Google's collapsed AI
		// overview (max-height, overflow-y: clip) let its source cards out as layers of their own
		const bool clip_x = ccss.overflow_clip_x() || ccss.overflow_clip_both();
		const bool clip_y = ccss.overflow_clip_y() || ccss.overflow_clip_both();
		const bool clips = ccss.overflow_x() != overflow_visible || ccss.overflow_y() != overflow_visible || clip_x || clip_y;

		if(!sv && !clips) return false;

		const bool hidden = ccss.overflow_x() == overflow_hidden && ccss.overflow_y() == overflow_hidden;
		const bool clip_only = ccss.overflow_x() == overflow_visible && ccss.overflow_y() == overflow_visible;

		// an overflow: hidden or clip box at its origin clips but doesn't move content
		if(!holds_overlay.contains(ch.get()) || !(hidden || clip_only) || (sv && (sv->get_left() != 0_px || sv->get_top() != 0_px)))
		{
			return true;
		}

		position c = ch->get_placement(true);
		c += ch->get_paddings();

		// overflow: clip on one axis leaves the other open
		if(clip_only && !clip_x)
		{
			c.x = -1000000_px;
			c.width = 2000000_px;
		}

		if(clip_only && !clip_y)
		{
			c.y = -1000000_px;
			c.height = 2000000_px;
		}

		if(clip) c = c.intersect(*clip);
		walk(ch, &c);
		return true;
	}

	// Positioned boxes above an overlay box become layers too, since content draws under layers. One too tall for
	// a layer stays in the content, and so do the overlay boxes under it: uaserials.my's whole page is a z-index
	// 561 box over a fixed z-index 560 advert backdrop, and as a layer the backdrop covered the page.
	void document::overlay_scan::lift()
	{
		while(!found.empty())
		{
			lowest = found.front();
			lifted.clear();
			blocker.reset();

			holds_overlay.clear();
			for(const auto& e : found)
			{
				for(auto a = e.ri->parent(); a; a = a->parent())
				{
					if(!holds_overlay.insert(a.get()).second) break;
				}
			}

			doc.m_container->get_viewport(vp);

			walk(doc.m_root_render, nullptr);

			if(blocker)
			{
				// the lowest is always under the blocker, so each round takes at least one
				std::erase_if(found,
				              [&](const entry& f)
				              {
								  if(!before(f, *blocker)) return false;

								  f.ri->set_overlay_blocked(true);
								  doc.m_overlay_blocked.push_back(f.ri);
								  return true;
							  });
				continue;
			}

			for(auto& [e, clip] : lifted)
			{
				e.ri->set_promoted(true);
				doc.m_promoted.push_back(e.ri);
				if(clip) doc.m_promoted_clip[e.ri.get()] = *clip;
				found.push_back(std::move(e));
			}

			std::stable_sort(found.begin(), found.end(), before);
			break;
		}
	}

	void document::draw_overlay_box(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const render_item* box)
	{
		if(!box || !m_root_render) return;

		// overlay boxes have no transform or effect around them
		int saved_mode = m_draw_mode;
		m_draw_mode = draw_overlay;
		m_drawn = true;
		{
			overlay_scope inside(*this, true);
			auto ri = const_cast<render_item*>(box)->shared_from_this();

			if(ri->css().get_position() == element_position_fixed)
			{
				ri->draw_layer(hdc, m_fixed_x, m_fixed_y, clip);
			}
			else
			{
				position p = ri->get_placement(true);

				// Google Maps' menu is at left: -340px, moved in by translateX(340px) inside an overflow: hidden box:
				// clipped before the host's transform, nothing of it was left
				auto it = m_host_effects == box ? m_promoted_clip.end() : m_promoted_clip.find(box);
				if(it != m_promoted_clip.end())
				{
					position c = it->second;
					c.x += x;
					c.y += y;

					m_container->set_clip(c, border_radiuses());
				}

				ri->draw_layer(hdc, x + p.x - ri->pos().x, y + p.y - ri->pos().y, clip);

				if(it != m_promoted_clip.end()) m_container->del_clip();
			}
		}

		m_draw_mode = saved_mode;
	}

	void document::get_fixed_boxes(position::vector& fixed_boxes, bool without_overlay)
	{
		if(!without_overlay)
		{
			fixed_boxes = m_fixed_boxes;
			return;
		}

		fixed_boxes.clear();
		for(size_t i = 0; i < m_fixed_boxes.size(); i++)
		{
			bool overlay = i < m_fixed_overlay.size() && m_fixed_overlay[i];

			// kept out of the layers since this layout (overlay_boxes)
			if(overlay && i < m_fixed_items.size())
			{
				if(auto ri = m_fixed_items[i].lock()) overlay = ri->is_overlay_box();
			}

			if(!overlay) fixed_boxes.push_back(m_fixed_boxes[i]);
		}
	}

	void document::add_fixed_box(const position& pos, bool overlay, const std::shared_ptr<render_item>& ri)
	{
		m_fixed_boxes.push_back(pos);
		m_fixed_overlay.push_back(overlay);
		m_fixed_items.push_back(ri);
	}

	void document::clear_fixed_boxes()
	{
		m_fixed_boxes.clear();
		m_fixed_overlay.clear();
		m_fixed_items.clear();
		m_fixed_hidden.clear();
	}

	// A dialog that opens transparent and then fades in changes no layout when it starts to show.
	bool document::show_fixed_boxes()
	{
		const size_t shown = m_fixed_items.size();
		std::erase_if(m_fixed_hidden,
		              [&](const std::weak_ptr<render_item>& w)
		              {
						  auto ri = w.lock();
						  if(!ri || ri->src_el()->get_render_item() != ri) return true;

						  position pos;
						  bool any = false;
						  ri->painted_bounds(pos, any, 0_px, 0_px);
						  if(any) add_fixed_box(pos, ri->is_overlay_box(), ri);
						  return any;
					  });
		return m_fixed_items.size() != shown;
	}

	void document::add_sticky(const std::shared_ptr<render_item>& ri)
	{
		for(const auto& w : m_sticky)
		{
			if(w.lock() == ri) return;
		}

		m_sticky.push_back(ri);
	}

	void document::get_sticky_boxes(position::vector& boxes, bool without_overlay, bool viewport_only)
	{
		boxes.clear();

		position vp;
		m_container->get_viewport(vp);

		// persists across layouts: a cached subtree doesn't re-render its sticky boxes
		for(auto it = m_sticky.begin(); it != m_sticky.end();)
		{
			auto ri = it->lock();
			if(!ri || ri->src_el()->get_render_item() != ri || ri->css().get_position() != element_position_sticky)
			{
				it = m_sticky.erase(it);
				continue;
			}

			++it;
		}

		for(const auto& w : m_sticky)
		{
			auto ri = w.lock();
			if(!ri || (without_overlay && ri->is_overlay_box())) continue;
			if(viewport_only && !ri->sticks_to_viewport()) continue;

			position p = ri->get_placement();
			const pixel_t extra = 16_px;
			p.x -= ri->get_paddings().left + ri->get_borders().left + extra + vp.left();
			p.y -= ri->get_paddings().top + ri->get_borders().top + extra + vp.top();
			p.width += ri->get_paddings().width() + ri->get_borders().width() + extra * 2_px;
			p.height += ri->get_paddings().height() + ri->get_borders().height() + extra * 2_px;

			boxes.push_back(p);
		}
	}
} // namespace yurba::html
