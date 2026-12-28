#include "render_item.h"
#include "line_box.h"
#include "html_tag.h"
#include "document.h"
#include "document_container.h"
#include "types.h"
#include <algorithm>
#include <cmath>

#include "render_item_abspos.h"
#include "render_item_util.h"

uint64_t yurba::html::render_item::positioned_lists_signature() const
{
	uint64_t sig = 0;

	if(has_flow() && !m_box->m_flow->m_positioned.empty())
	{
		std::vector<uintptr_t> list;
		for(const auto& p : m_box->m_flow->m_positioned)
			list.push_back((uintptr_t) p.get());

		std::sort(list.begin(), list.end());
		uint64_t h = (uintptr_t) this;
		for(uintptr_t p : list)
			h = (h ^ p) * 0x100000001b3ull;

		sig += h;
	}

	for(const auto& el : m_children)
		sig += el->positioned_lists_signature();

	return sig;
}

void yurba::html::render_item::positioned_lists_dump(positioned_lists& out) const
{
	if(has_flow() && !m_box->m_flow->m_positioned.empty())
	{
		auto& list = out[this];
		for(const auto& p : m_box->m_flow->m_positioned)
			list.push_back(p);
	}

	for(const auto& el : m_children)
		el->positioned_lists_dump(out);
}

std::string yurba::html::render_item::positioned_list_text(const render_item* owner, const std::vector<std::shared_ptr<render_item>>& list)
{
	std::vector<std::string> names;
	for(const auto& p : list)
		names.push_back(p->src_el() ? intrinsic_path(p->src_el()) : std::string("?"));

	std::sort(names.begin(), names.end());

	std::string s = owner && owner->src_el() ? intrinsic_path(owner->src_el()) : std::string("?");
	s += ":";
	for(const auto& n : names)
		s += " [" + n + "]";

	return s;
}

bool yurba::html::render_item::scrollbars_stay()
{
	if(m_layout_dirty || m_inside_moved || !m_cold || m_cold->layout.generation != src_el()->get_document()->layout_generation())
		return false;

	const bool v_on = fx().m_sb_v_on;
	const bool h_on = fx().m_sb_h_on;
	if(!update_auto_scrollbars()) return true;

	// the layout starts from the old ones
	fxw().m_sb_v_on = v_on;
	fxw().m_sb_h_on = h_on;
	return false;
}

void yurba::html::render_item::out_of_flow_changed()
{
	for(auto ri = shared_from_this(); ri; ri = ri->parent())
	{
		const auto& style = ri->css();
		const bool scrolls = style.overflow_x() == overflow_auto || style.overflow_y() == overflow_auto;

		// Clamped lines and columns are made from the boxes inside. The boxes in an absolute box that stays where it is are
		// not placed again, and a turned box moves the ones in it.
		if(style.get_line_clamp() > 0 || style.is_multicol() || (scrolls && !ri->scrollbars_stay()) ||
		   is_one_of(style.get_position(), element_position_absolute, element_position_fixed) || style.turned() || ri->fx().m_vertical ||
		   ri->fx().m_in_vertical)
		{
			ri->mark_layout_dirty();
			return;
		}

		ri->m_ext_dirty = true;
		ri->m_place_mod = s_place_clock.load(std::memory_order_relaxed);
		ri->m_lists_mod = s_lists_clock.load(std::memory_order_relaxed);
	}
}

bool yurba::html::render_item::fetch_positioned(bool all)
{
	bool ret = false;
	bool none = true;

	if(has_flow()) m_box->m_flow->m_positioned.clear();

	for(auto& el : m_children)
	{
		if(!all && el->m_none_positioned && el->m_not_listed) continue;

		yurba::html::element_position el_pos = el->src_el()->css().get_position();

		// most items are words
		if(el_pos == element_position_static && el->as_text())
		{
			el->m_none_positioned = el->m_not_listed = true;
			continue;
		}

		// a z-index counts once the parent becomes a flex or grid container
		el->m_not_listed = el->src_el()->css().is_z_index_auto();

		if(el_pos != element_position_static || el->is_layer() || el->is_z_index_item() || el->src_el()->css().contains_layout() ||
		   el->src_el()->css().extra_stacking_context())
		{
			add_positioned(el);
			el->m_not_listed = false;
			none = false;
		}

		if(!ret && (el_pos == element_position_absolute || el_pos == element_position_fixed))
		{
			ret = true;
		}

		if(!all && el->m_none_positioned) continue;

		// nothing inside it changed, and its boxes are in its own lists
		if(!all && !el->m_lists_mod && el->contains_absolute())
		{
			ret = ret || el->m_out_of_flow_below;
			none = false;
			continue;
		}

		if(el->fetch_positioned(all)) ret = true;
		if(!el->m_none_positioned) none = false;
	}

	m_none_positioned = none;
	m_out_of_flow_below = ret;
	m_lists_mod = 0;
	if(!parent_ptr()) s_lists_clock++;

	return ret;
}

void yurba::html::render_item::do_static_render(pixel_t avail, pixel_t cb_width)
{
	if(!m_cold || !m_cold->static_pos.pending) return;

	m_cold->static_pos.pending = false;

	const static_render& r = m_cold->static_pos;

	if(cb_width < 0_px) cb_width = r.cb.width;

	auto render_at = [&](pixel_t box)
	{
		render_fit(r.x, r.y, r.cb.new_width(cb_width, r.cb.size_mode), box, nullptr);
	};

	// shrink-to-fit, CSS 2.2 §10.3.7
	const css_length& w = src_el()->css().get_width();
	if(intrinsic_used("abspos") && w.is_predefined() && w.predef() == width_auto && fits_by_intrinsic())
	{
		pixel_t avail_box = avail >= 0_px ? avail : static_cast<pixel_t>(r.cb.width);
		auto s = intrinsic(r.cb.new_width(cb_width), nullptr);
		calc_outlines(cb_width); // sizes may come from the cache

		render_at(std::min(std::max(s.min_content, avail_box), s.max_content));
		return;
	}

	rendered_width rw = render(r.x, r.y, avail >= 0_px ? r.cb.new_width(avail) : r.cb, nullptr);
	if(w.is_predefined() && width_keyword_resolved())
	{
		return;
	}

	if(w.is_predefined() && (w.predef() == width_max_content || w.predef() == width_min_content))
	{
		// measured: a grid reports its max-content width only then
		rendered_width mrw = measure(0_px, 0_px, r.cb.new_width(r.cb.width, containing_block_context::size_mode_content), nullptr);
		pixel_t content = w.predef() == width_max_content ? mrw.natural_width : mrw.min_width;
		render(r.x, r.y, r.cb.new_width(content), nullptr); // measuring moved the box
	}
	else if(w.is_predefined())
	{
		pixel_t fill = width();
		pixel_t target = std::min(std::max(rw.min_width, fill), rw.natural_width);

		const css_properties& c = src_el()->css();
		bool percent_limits = avail >= 0_px && (c.get_max_width().has_percentage() || c.get_min_width().has_percentage());

		if(target != fill || percent_limits) render_at(target);
	}
}

void yurba::html::render_item::add_positioned(const std::shared_ptr<yurba::html::render_item>& el)
{
	// a transformed element contains its fixed descendants, so they're drawn inside
	if(src_el()->css().get_position() != element_position_static || is_root() || contains_fixed())
	{
		fxw().m_positioned.push_back(el);
	}
	else
	{
		auto el_parent = parent();
		if(el_parent)
		{
			el_parent->add_positioned(el);
		}
	}
}

void yurba::html::render_item::render_positioned(render_type rt)
{
	// what changes while the boxes are placed is this pass's; what changes after is the next one's
	struct clock_scope
	{
			bool top;

			explicit clock_scope(bool t) : top(t)
			{
				if(top) s_place_clock++;
			}

			~clock_scope()
			{
				if(top) s_place_clock++;
			}
	} clock(is_root());

	position view_port;
	src_el()->get_document()->container()->get_viewport(view_port);

	const int turned_dir = fx().m_vertical ? fx().m_vertical : css().turned() ? css().turned() : fx().m_turned_abs;

	for(const auto& el : fx().m_positioned)
	{
		s_place_stats[0]++;

		const auto& c = el->src_el()->css();
		const bool fixed = c.get_position() == element_position_fixed;
		const bool process = c.get_display() != display_none &&
		                     (c.get_position() == element_position_absolute ? rt != render_fixed_only : fixed && rt != render_no_fixed);
		const bool kept = process && !abspos(*this, el, view_port, turned_dir).place();

		place_inner_positioned(el, process, kept);

		// after its own positioned boxes are placed: a fixed box that only holds them painted nothing before, was
		// left out of the fixed boxes and so never drawn
		if(process && fixed)
		{
			// so an invisible full-window overlay doesn't redraw on every scroll
			position fixed_pos;
			bool any = false;
			el->painted_bounds(fixed_pos, any, 0_px, 0_px);
			if(any)
				src_el()->get_document()->add_fixed_box(fixed_pos, el->is_overlay_box(), el);
			else
				src_el()->get_document()->add_hidden_fixed_box(el);
		}
	}

	if(!fx().m_positioned.empty())
	{
		auto& positioned = fxw().m_positioned;

		auto by_z = [](const std::shared_ptr<render_item>& Left, const std::shared_ptr<render_item>& Right)
		{
			return (Left->paint_z_index() < Right->paint_z_index());
		};

		// stable_sort takes a buffer from the heap on each call, and the list is almost always in order already
		if(!std::is_sorted(positioned.begin(), positioned.end(), by_z)) std::stable_sort(positioned.begin(), positioned.end(), by_z);
	}
}

// the positioned boxes inside el, placed after it; placed: el is placed by this item, kept: it stayed where it was
void yurba::html::render_item::place_inner_positioned(const std::shared_ptr<render_item>& el, bool placed, bool kept)
{
	// A box that is no containing block of its own placement (relative, sticky) and in which nothing changed since
	// its positioned boxes were placed keeps them where they are: they are placed in it, and the scroll positions
	// between them and their containing blocks didn't move. YouTube's page has ~550 such boxes, walked on every
	// pass a script forced.
	if(!placed && !kept && el->m_cold && !el->is_layout_dirty() && !el->m_cold->placed.fixed_below &&
	   el->m_cold->subtree.at > el->m_place_mod &&
	   el->m_cold->subtree.scroll_moves == scroll_view::s_moves.load(std::memory_order_relaxed) &&
	   el->m_cold->subtree.generation == src_el()->get_document()->layout_generation() && !src_el()->get_document()->has_anchored())
	{
		kept = true;
		s_place_stats[2]++;
	}

	if(!kept || el->cold_or_empty().placed.fixed_below)
	{
		el->render_positioned();

		if(!placed)
		{
			auto& sp = el->cold().subtree;
			sp.at = s_place_clock.load(std::memory_order_relaxed) + 1;
			sp.scroll_moves = scroll_view::s_moves.load(std::memory_order_relaxed);
			sp.generation = src_el()->get_document()->layout_generation();
		}

		if(el->m_cold)
		{
			bool fixed_below = false;
			for(const auto& inner : el->fx().m_positioned)
			{
				if(inner->src_el()->css().get_position() == element_position_fixed || inner->cold_or_empty().placed.fixed_below)
				{
					fixed_below = true;
					break;
				}
			}

			el->m_cold->placed.fixed_below = fixed_below;
		}
	}
}

void yurba::html::render_item::track_escaped(const std::shared_ptr<render_item>& box)
{
	for(auto& e : fxw().m_escaped)
	{
		if(e.box.lock() != box) continue;

		e.left = get_scroll_left();
		e.top = get_scroll_top();
		return;
	}

	fxw().m_escaped.push_back({box, get_scroll_left(), get_scroll_top()});
}

bool yurba::html::render_item::escaped(const render_item* box) const
{
	if(src_el()->is_positioned()) return false;

	for(const auto& e : fx().m_escaped)
	{
		if(e.box.lock().get() == box) return box->css().get_position() == element_position_absolute;
	}

	return false;
}

void yurba::html::render_item::scrolled()
{
	auto doc = src_el()->get_document();

	if(!fx().m_escaped.empty())
	{
		auto& escaped_boxes = fxw().m_escaped;
		std::erase_if(escaped_boxes,
		              [this](const escaped_box& e)
		              {
						  auto box = e.box.lock();
						  return !box || !escaped(box.get());
					  });

		for(auto& e : escaped_boxes)
		{
			auto box = e.box.lock();

			box->m_pos.x += get_scroll_left() - e.left;
			box->m_pos.y += get_scroll_top() - e.top;

			e.left = get_scroll_left();
			e.top = get_scroll_top();
		}

		if(!escaped_boxes.empty())
		{
			doc->mark_paint_all();
			doc->mark_layout_damage_unknown();
		}
	}

	doc->anchors_scrolled();
}

bool yurba::html::render_item::anchor_clipped(const std::shared_ptr<render_item>& anchor) const
{
	if(anchor->m_force_hidden) return true;

	position box = anchor->m_pos;
	box += anchor->bx().m_padding;
	box += anchor->bx().m_borders;

	const render_item* child = anchor.get();
	for(auto p = anchor->parent(); p && p.get() != this; child = p.get(), p = p->parent())
	{
		if(p->m_force_hidden) return true;

		box.x -= p->get_scroll_left();
		box.y -= p->get_scroll_top();

		if((p->css().get_overflow() > overflow_visible || p->css().paint_clip()) && !p->escaped(child))
		{
			position clip(-p->bx().m_padding.left, -p->bx().m_padding.top, p->m_pos.width + p->bx().m_padding.width(),
			              p->m_pos.height + p->bx().m_padding.height());
			if(!box.does_intersect(&clip, true)) return true;
		}

		box.x += p->m_pos.x;
		box.y += p->m_pos.y;
	}

	return false;
}

// css-position-3 §3.4; depends on scroll positions, so computed on every use
void yurba::html::render_item::sticky_offset(pixel_t& dx, pixel_t& dy) const
{
	dx = dy = 0_px;

	const auto& c = css();
	if(c.get_position() != element_position_sticky) return;

	const auto& off = c.get_offsets();
	if(off.top.is_predefined() && off.bottom.is_predefined() && off.left.is_predefined() && off.right.is_predefined())
	{
		return;
	}

	const auto par = sticky_holder(*this);
	if(!par) return;

	// document coordinates
	position scrollport;
	bool found = false;
	for(auto a = par; a; a = a->parent())
	{
		if(!is_sticky_scroller(*a)) continue;

		position p = a->get_placement(false);
		scrollport = position(p.x - a->bx().m_padding.left, p.y - a->bx().m_padding.top, p.width + a->bx().m_padding.width(),
		                      p.height + a->bx().m_padding.height());
		found = true;
		break;
	}

	if(!found)
	{
		position vp;
		src_el()->get_document()->container()->get_viewport(vp);
		scrollport = vp;
	}

	position b = get_placement(false);
	b.x -= bx().m_padding.left + bx().m_borders.left;
	b.y -= bx().m_padding.top + bx().m_borders.top;
	b.width += bx().m_padding.width() + bx().m_borders.width();
	b.height += bx().m_padding.height() + bx().m_borders.height();

	position cb = par->get_placement(false);

	// top first, since it wins over bottom
	{
		pixel_t room_down = cb.bottom() - b.bottom() - bx().m_margins.bottom; // how far it can move down in its block
		pixel_t room_up = cb.top() - b.top() + bx().m_margins.top;            // how far up (negative)
		pixel_t v = 0_px;

		if(!off.bottom.is_predefined())
		{
			pixel_t limit = scrollport.bottom() - off.bottom.calc_percent(scrollport.height);
			if(b.bottom() > limit) v = std::max(limit - b.bottom(), std::min(0_px, room_up));
		}

		if(!off.top.is_predefined())
		{
			pixel_t limit = scrollport.top() + off.top.calc_percent(scrollport.height);
			if(b.top() + v < limit) v = std::min(limit - b.top(), std::max(0_px, room_down));
		}

		dy = v;
	}

	{
		pixel_t room_right = cb.right() - b.right() - bx().m_margins.right;
		pixel_t room_left = cb.left() - b.left() + bx().m_margins.left;
		pixel_t h = 0_px;

		if(!off.right.is_predefined())
		{
			pixel_t limit = scrollport.right() - off.right.calc_percent(scrollport.width);
			if(b.right() > limit) h = std::max(limit - b.right(), std::min(0_px, room_left));
		}

		if(!off.left.is_predefined())
		{
			pixel_t limit = scrollport.left() + off.left.calc_percent(scrollport.width);
			if(b.left() + h < limit) h = std::min(limit - b.left(), std::max(0_px, room_right));
		}

		dx = h;
	}
}

bool yurba::html::render_item::sticks_to_viewport() const
{
	for(auto a = parent(); a; a = a->parent())
	{
		if(is_sticky_scroller(*a)) return false;
	}

	return true;
}

bool yurba::html::render_item::get_sticky_rules(sticky_rules& rules) const
{
	const auto& c = css();
	if(c.get_position() != element_position_sticky) return false;

	const auto& off = c.get_offsets();

	const auto par = sticky_holder(*this);
	if(!par) return false;

	position vp;
	src_el()->get_document()->container()->get_viewport(vp);

	position b = get_placement(false);
	b.x -= bx().m_padding.left + bx().m_borders.left;
	b.y -= bx().m_padding.top + bx().m_borders.top;
	b.width += bx().m_padding.width() + bx().m_borders.width();
	b.height += bx().m_padding.height() + bx().m_borders.height();

	position cb = par->get_placement(false);

	rules.top = b.top();
	rules.bottom = b.bottom();
	rules.room_down = cb.bottom() - b.bottom() - bx().m_margins.bottom;
	rules.room_up = cb.top() - b.top() + bx().m_margins.top;
	rules.has_top = !off.top.is_predefined();
	rules.has_bottom = !off.bottom.is_predefined();
	rules.inset_top = rules.has_top ? off.top.calc_percent(vp.height) : 0_px;
	rules.inset_bottom = rules.has_bottom ? off.bottom.calc_percent(vp.height) : 0_px;
	return true;
}
