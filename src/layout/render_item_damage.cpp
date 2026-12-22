#include "render_item.h"
#include "render_inline.h"
#include "line_box.h"
#include "html_tag.h"
#include "el_svg.h"
#include "document.h"
#include "types.h"
#include <algorithm>
#include <cmath>

#include "render_item_util.h"

void yurba::html::layout_damage::add(const position& r, bool in_fixed)
{
	if(full || quiet || r.width <= 0_px || r.height <= 0_px) return;

	adds++;

	if(touched_layers)
	{
		// consecutive areas are mostly in the same boxes
		for(const render_item* ri : roots)
		{
			const element* el = ri->src_el().get();
			auto from = touched_layers->size() > 8 ? touched_layers->end() - 8 : touched_layers->begin();

			if(std::find(from, touched_layers->end(), el) == touched_layers->end()) touched_layers->push_back(el);
		}
	}

	if(r.width >= 1000000_px || r.height >= 1000000_px)
	{
		set_full("unbounded area", adding);
		return;
	}

	position d = r;
	if(in_fixed)
	{
		d.x += viewport.left();
		d.y += viewport.top();
	}

	// too many areas: merge them into one bounding area
	if(out->size() >= 256)
	{
		position all = (*out)[0];
		for(const auto& b : *out)
			unite(all, b);

		unite(all, d);
		out->assign(1, all);
		return;
	}

	out->push_back(d);
}

bool yurba::html::render_item::subtree_invisible() const
{
	if(css().get_visibility() == visibility_visible) return false;

	for(const auto& child : m_children)
	{
		if(!child->m_skip && child->src_el()->css().get_display() != display_none && !child->subtree_invisible()) return false;
	}

	return true;
}

uint64_t yurba::html::render_item::filter_content_version() const
{
	uint64_t h = 1469598103934665603ull;

	auto mix = [&h](uint64_t v)
	{
		h = (h ^ v) * 1099511628211ull;
	};

	auto mixf = [&mix](pixel_t v)
	{
		float f = static_cast<float>(v);
		uint32_t b = 0;
		memcpy(&b, &f, sizeof(b));
		mix(b);
	};

	int boxes = 0;

	// A restyle bumps the element's style epoch, a repaint of it or of something under it its paint version, a new
	// SVG source the SVG's source version; geometry is each box's own. Whatever else can change pixels (text and
	// its selection, images, canvases, scrolling, animations) gives up.
	std::function<bool(const render_item*)> walk = [&](const render_item* ri)
	{
		if(++boxes > 32) return false;

		const auto& el = ri->src_el();

		if(!el || el->is_text() || el->is_animated() || ri->has_scrollbars()) return false;

		auto tag = el->as_html_tag();
		if(!tag) return false;

		if(el->is_replaced())
		{
			auto svg = dynamic_cast<const el_svg*>(el.get());
			if(!svg || !svg->foreign_objects().empty()) return false;

			mix(svg->source_version());
		}

		const auto& bg = el->css().get_bg();
		for(const auto& img : bg.m_image)
		{
			if(img.type == image::type_url) return false;
		}

		mix(ri->m_serial);
		mix(tag->style_epoch());
		mix(el->paint_version());
		mixf(ri->m_pos.x);
		mixf(ri->m_pos.y);
		mixf(ri->m_pos.width);
		mixf(ri->m_pos.height);
		mixf(ri->bx().m_padding.left);
		mixf(ri->bx().m_padding.top);
		mixf(ri->bx().m_padding.right);
		mixf(ri->bx().m_padding.bottom);
		mixf(ri->bx().m_borders.left);
		mixf(ri->bx().m_borders.top);
		mixf(ri->bx().m_borders.right);
		mixf(ri->bx().m_borders.bottom);

		for(const auto& child : ri->m_children)
		{
			if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;
			if(!walk(child.get())) return false;
		}

		mix(0x2f); // end of the children
		return true;
	};

	if(!walk(this)) return 0;

	return h ? h : 1;
}

size_t yurba::html::render_item::subtree_paint_signature() const
{
	const auto& c = src_el()->css();
	size_t sig = 0;

	auto mix = [&](size_t v)
	{
		sig = sig * 1000003u ^ v;
	};

	float opacity = c.get_opacity();
	uint32_t bits = 0;
	memcpy(&bits, &opacity, sizeof(bits));
	mix(bits);
	mix(c.get_transform().size());
	mix(c.get_filter().size());
	mix((size_t) c.get_mix_blend_mode());
	mix((size_t) c.get_position());
	mix((size_t) (int64_t) c.get_z_index());
	mix((size_t) c.overflow_x());
	mix((size_t) c.overflow_y());
	mix(c.overflow_clip_x() ? 1 : 0);
	mix(c.overflow_clip_y() ? 1 : 0);
	mix(c.get_clip_rect().size());
	mix((size_t) c.get_visibility());
	mix((size_t) c.get_clip_path().kind);
	mix(c.has_mask() ? 1 : 0);
	mix(c.get_backdrop_filter().size());
	if(is_one_of(src_el()->tag(), _html_, _body_))

	{
		const auto& bg = c.get_bg();

		mix(((size_t) bg.m_color.red << 24) | ((size_t) bg.m_color.green << 16) | ((size_t) bg.m_color.blue << 8) | bg.m_color.alpha);
		mix(bg.m_image.size());
		for(const auto& img : bg.m_image)
			mix(std::hash<std::string>()(img.url) ^ (size_t) img.type);
	}

	return sig;
}

// the damage check of one box that may have changed since the last one
struct yurba::html::render_item::damage_step
{
		render_item& ri;
		layout_damage& d;
		const pixel_t ox;
		const pixel_t oy;
		const bool in_fixed;
		const element_position pos_type;
		const bool valid;
		const bool unit;
		const size_t sig;
		const position self;
		const bool huge_ink;
		const pixel_t sx;
		const pixel_t sy;
		const bool moved;
		bool kids;
		const bool scrolled;

		size_t paint_sig = ri.bx().m_dmg_paint_sig;
		bool restyle_tree = false;
		bool hidden = false;
		bool quiet = false;

		position tree = self;
		bool overlay_tree = false;

		layout_damage inner;
		std::vector<position> inner_out;
		layout_damage& cd = unit ? inner : d;

		std::vector<dmg_kid> kids_now;
		bool kids_known = true;
		bool overlay_kids_known = true;

		position run();
		void check_styles();
		void keep_children();
		void visit_children();
		void drop_removed_children();
		void store();
};

yurba::html::position yurba::html::render_item::update_damage(layout_damage& d, pixel_t ox, pixel_t oy, bool in_fixed, bool fresh)
{
	element_position pos_type = src_el()->css().get_position();
	if(pos_type == element_position_fixed)
	{
		ox = 0_px;
		oy = 0_px;
		in_fixed = true;
	}

	bool valid = !fresh && m_dmg_epoch == d.epoch;
	d.adding = this;

	// a damage unit's descendants paint outside their boxes, so it's repainted whole
	bool unit = !css().get_transform().empty() || !css().get_filter().empty() || fx().m_vertical != 0 ||
	            (src_el()->css().get_display() == display_inline && pos_type != element_position_static);

	size_t sig = dmg_children_sig(nullptr);

	position self;
	if(unit)
	{
		self = pos_type == element_position_fixed ? position(0_px, 0_px, d.viewport.width, d.viewport.height) : ink_bounds();
	}
	else
	{
		bool unbounded = false;
		self = self_ink_bounds(unbounded);
		if(unbounded) d.set_full("unbounded", this);
	}

	// repaints everything only once something in it changed: YouTube's closed side drawer did so on every layout
	bool huge_ink = false;
	if(self.width >= 1000000_px || self.height >= 1000000_px)
	{
		if(m_ink_fixed)
		{
			self = m_pos;
			self += bx().m_padding;
			self += bx().m_borders;
		}
		else
		{
			huge_ink = true;
		}
	}

	bool self_empty = self.width <= 0_px || self.height <= 0_px;
	if(!self_empty)
	{
		self.x += ox;
		self.y += oy;
	}
	else
	{
		// paints nothing, but its children move with it
		self = m_text_leaf ? position() : position(ox + m_pos.x, oy + m_pos.y, 0_px, 0_px);
	}

	pixel_t sx = get_scroll_left();
	pixel_t sy = get_scroll_top();
	bool moved = !valid || !(self == m_dmg_self) || in_fixed != m_dmg_in_fixed;
	bool kids = valid && sig != bx().m_dmg_children;
	bool scrolled = valid && (sx != fx().m_dmg_scroll_x || sy != fx().m_dmg_scroll_y);

	if(valid && !m_dmg_dirty && !moved && !kids && !scrolled)
	{
		return dmg_tree();
	}

	damage_step step{.ri = *this,
	                 .d = d,
	                 .ox = ox,
	                 .oy = oy,
	                 .in_fixed = in_fixed,
	                 .pos_type = pos_type,
	                 .valid = valid,
	                 .unit = unit,
	                 .sig = sig,
	                 .self = self,
	                 .huge_ink = huge_ink,
	                 .sx = sx,
	                 .sy = sy,
	                 .moved = moved,
	                 .kids = kids,
	                 .scrolled = scrolled};
	return step.run();
}

yurba::html::position yurba::html::render_item::damage_step::run()
{
	check_styles();

	// its own area too (an inner damage record copies the count)
	if(quiet) d.quiet++;

	// fixed and sticky boxes are compositor layers: changing one repaints the view
	bool overlay = pos_type == element_position_fixed || pos_type == element_position_sticky;
	const bool layer_root = overlay || ri.is_promoted();
	if(layer_root) d.roots.push_back(&ri);

	if(overlay && moved && !quiet)
		d.set_full("layer box moved", &ri);
	else if(overlay && kids && !quiet)
		d.set_full("layer box children", &ri);

	// a sticky box's areas are where it would be unstuck, so damage in it repaints the view; only real damage: after
	// a rebuild of its parent block it's visited with nothing changed
	const bool sticky_view = pos_type == element_position_sticky && !d.full;
	const unsigned adds_before = d.adds;

	if(huge_ink && !quiet && (moved || kids || scrolled || restyle_tree))
		d.set_full(moved ? "huge ink, moved" : kids ? "huge ink, children" : "huge ink, restyled", &ri);

	if(moved)
	{
		if(valid) d.add(ri.m_dmg_self, ri.m_dmg_in_fixed);
		d.add(self, in_fixed);
	}

	if(scrolled) d.add(self, in_fixed);
	if(!moved && ri.m_dmg_restyled) d.add(self, in_fixed);
	if(restyle_tree) d.add(ri.dmg_tree(), ri.m_dmg_in_fixed);
	if(restyle_tree && is_one_of(ri.src_el()->tag(), _html_, _body_)) d.set_full("root restyled", &ri);

	overlay_tree = overlay;

	if(unit)
	{
		inner.out = &inner_out;
		inner.viewport = d.viewport;
		inner.epoch = d.epoch;
		inner.quiet = d.quiet;
		inner.roots = d.roots;
		inner.touched_layers = d.touched_layers;
	}

	if(quiet)
		keep_children();
	else
		visit_children();

	if(kids) drop_removed_children();

	if(hidden) tree = position();

	if(unit && !moved && (kids || inner.full || !inner_out.empty())) d.add(self, in_fixed);

	// damage inside: a layout of something in it that came out the same adds none
	if(huge_ink && (d.adds != adds_before || (unit && (inner.full || inner.adds)))) d.set_full("huge ink, inside", &ri);
	if(restyle_tree) d.add(tree, in_fixed);
	if(sticky_view && (d.adds != adds_before || (unit && inner.adds)))
	{
		d.add(position(0_px, 0_px, d.viewport.width, d.viewport.height), true);
	}

	if(quiet) d.quiet--;

	store();

	if(layer_root) d.roots.pop_back();
	return tree;
}

void yurba::html::render_item::damage_step::check_styles()
{
	// restyles that paint the whole subtree damage it before and after; a text item's subtree is itself
	if(!ri.m_text_leaf && (!valid || ri.m_dmg_restyled))
	{
		paint_sig = ri.subtree_paint_signature();
		restyle_tree = valid && ri.m_dmg_restyled &&
		               (paint_sig != ri.bx().m_dmg_paint_sig || ri.css().get_clip_path().kind != css_clip_path::k_none ||
		                ri.css().has_mask() || !ri.css().get_backdrop_filter().empty());
	}

	// Opacity: 0, or visibility: hidden with nothing visible under it, before and now paints nothing, so changes
	// inside aren't damage. YouTube fills its closed side drawer (a fixed box) while the page scrolls, and each change
	// repainted the whole view.
	hidden = ri.css().get_opacity() <= 0 || (ri.css().get_visibility() != visibility_visible && ri.subtree_invisible());
	quiet = hidden && valid && ri.m_dmg_hidden && !restyle_tree;
}

void yurba::html::render_item::damage_step::keep_children()
{
	for(const auto& child : ri.m_children)
	{
		if(child->m_dmg_dirty) child->clear_damage_marks();
	}

	kids_known = ri.m_dmg_kids_known;
	overlay_kids_known = ri.m_dmg_overlay_kids_known;
	kids_now = ri.bx().m_dmg_kids;
	kids = false;
}

void yurba::html::render_item::damage_step::visit_children()
{
	const bool child_fresh = !valid;
	const pixel_t cx = ox + ri.m_pos.x - sx;
	const pixel_t cy = oy + ri.m_pos.y - sy;

	const size_t max_kids = 64;
	size_t overlay_kids = 0;

	for(const auto& child : ri.m_children)
	{
		if(child->m_skip || child->src_el()->css().get_display() == display_none)
		{
			child->m_dmg_epoch = 0;
			if(child->m_dmg_dirty) child->clear_damage_marks();
			continue;
		}

		bool was = valid && child->m_dmg_epoch == d.epoch;
		position t = child->update_damage(cd, cx, cy, in_fixed, child_fresh);

		if(!was && kids && ri.m_dmg_kids_known)
		{
			for(const auto& k : ri.bx().m_dmg_kids)
			{
				if(k.el == child->src_el().get())
				{
					cd.add(k.tree, k.in_fixed);
					break;
				}
			}
		}

		const dmg_kid kid{child->src_el().get(), t, child->m_dmg_in_fixed, child->m_dmg_overlay};
		if(kids_known && kids_now.size() < max_kids)
		{
			kids_now.push_back(kid);
			if(kid.overlay) overlay_kids++;
		}
		else
		{
			kids_known = false;
			if(kid.overlay && overlay_kids_known)
			{
				if(overlay_kids++ < max_kids)
					kids_now.push_back(kid);
				else
					overlay_kids_known = false;
			}
		}

		if(!unit && child->m_dmg_in_fixed == in_fixed && t.width > 0_px && t.height > 0_px)
		{
			if(tree.width <= 0_px || tree.height <= 0_px)
			{
				tree = t;
			}
			else
			{
				unite(tree, t);
			}
		}

		overlay_tree = overlay_tree || child->m_dmg_overlay;
	}
}

void yurba::html::render_item::damage_step::drop_removed_children()
{
	// a removed box that held fixed or sticky boxes may have painted them outside its tree's area; a new one
	// that holds some has new layer boxes, which repaint the view themselves
	if(!ri.m_dmg_kids_known)
	{
		// many children (Google's AI mode appends its answer to <body>): only those that held layer boxes count
		bool removed = ri.m_dmg_overlay && !ri.m_dmg_overlay_kids_known;

		for(const auto& k : ri.bx().m_dmg_kids)
		{
			if(removed) break;
			if(!k.overlay) continue;

			removed = std::none_of(kids_now.begin(), kids_now.end(), [&](const dmg_kid& n) { return n.el == k.el; });
		}

		if(removed) d.set_full("removed layer box", &ri);

		cd.add(ri.dmg_tree(), ri.m_dmg_in_fixed);
	}
	else
	{
		for(const auto& k : ri.bx().m_dmg_kids)
		{
			bool still = false;
			for(const auto& n : kids_now)
			{
				if(n.el == k.el)
				{
					still = true;
					break;
				}
			}

			if(still) continue;

			if(k.overlay) d.set_full("removed layer child", &ri);

			cd.add(k.tree, k.in_fixed);
		}
	}
}

void yurba::html::render_item::damage_step::store()
{
	ri.m_dmg_kids_known = kids_known;
	ri.m_dmg_overlay_kids_known = kids_known || overlay_kids_known;

	if(!kids_known)
	{
		std::erase_if(kids_now, [](const dmg_kid& k) { return !k.overlay; });
	}

	// a box without children (every text item) keeps none
	if(ri.m_dmg_overlay_kids_known && (!kids_now.empty() || !ri.bx().m_dmg_kids.empty()))
		ri.bxw().m_dmg_kids.swap(kids_now);
	else if(!ri.m_dmg_overlay_kids_known && !ri.bx().m_dmg_kids.empty())
		ri.bxw().m_dmg_kids.clear();

	ri.m_dmg_hidden = hidden;
	ri.m_dmg_self = self;
	if(!ri.m_text_leaf)
	{
		ri.bx_set(&box_part::m_dmg_paint_sig, paint_sig);
		ri.bx_set(&box_part::m_dmg_tree, tree);
	}

	ri.bx_set(&box_part::m_dmg_children, sig);
	ri.fx_set(&flow_part::m_dmg_scroll_x, sx);
	ri.fx_set(&flow_part::m_dmg_scroll_y, sy);
	ri.m_dmg_epoch = d.epoch;
	ri.m_dmg_in_fixed = in_fixed;
	ri.m_dmg_overlay = overlay_tree;
	ri.m_dmg_dirty = false;
	ri.m_dmg_restyled = false;
}

size_t yurba::html::render_item::dmg_children_sig(const std::unordered_map<const render_item*, uint32_t>* was) const
{
	size_t sig = 0;
	uint32_t prev = 0;

	for(const auto& child : m_children)
	{
		if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;

		uint32_t id = child->m_serial;
		if(was)
		{
			auto it = was->find(child.get());
			if(it != was->end())
			{
				id = it->second;

				// the pieces of one old line item stand for it once
				if(id == prev) continue;
			}
		}

		prev = id;
		sig = sig * 1000003u ^ (size_t(id) * 0x9e3779b97f4a7c15ull);
	}

	return sig;
}

yurba::html::render_item::damage_state yurba::html::render_item::damage_snapshot() const
{
	damage_state s;
	s.self = m_dmg_self;
	s.tree = bx().m_dmg_tree;
	s.epoch = m_dmg_epoch;
	s.in_fixed = m_dmg_in_fixed;
	s.overlay = m_dmg_overlay;
	s.hidden = m_dmg_hidden;
	s.kids_known = m_dmg_kids_known;
	s.overlay_kids_known = m_dmg_overlay_kids_known;
	s.restyled = m_dmg_restyled;
	s.children = bx().m_dmg_children;
	s.paint_sig = bx().m_dmg_paint_sig;
	s.kids = bx().m_dmg_kids;
	s.scroll_x = fx().m_dmg_scroll_x;
	s.scroll_y = fx().m_dmg_scroll_y;
	return s;
}

yurba::html::render_item::damage_state yurba::html::render_item::line_piece_damage(size_t i) const
{
	damage_state s = damage_snapshot();
	auto* t = const_cast<render_item*>(this)->as_text();
	const auto* pieces = t ? t->line_pieces() : nullptr;
	if(!pieces || i >= pieces->size()) return s;

	const auto& p = (*pieces)[i];
	if(p.skip)
	{
		s.epoch = 0;
		return s;
	}

	if(s.self.width > 0_px && s.self.height > 0_px)
	{
		s.self.x += pixel_t(p.x) - t->line_base_x();
		s.self.width -= m_pos.width - pixel_t(p.width);
	}

	return s;
}

void yurba::html::render_item::adopt_damage(const damage_state& old)
{
	m_dmg_self = old.self;
	m_dmg_epoch = old.epoch;
	m_dmg_in_fixed = old.in_fixed;
	m_dmg_overlay = old.overlay;
	m_dmg_hidden = old.hidden;
	m_dmg_kids_known = old.kids_known;
	m_dmg_overlay_kids_known = old.overlay_kids_known;
	m_dmg_restyled = m_dmg_restyled || old.restyled;
	m_dmg_dirty = true;
	bx_set(&box_part::m_dmg_children, old.children);
	bx_set(&box_part::m_dmg_tree, old.tree);
	bx_set(&box_part::m_dmg_paint_sig, old.paint_sig);
	if(!old.kids.empty() || !bx().m_dmg_kids.empty()) bxw().m_dmg_kids = old.kids;
	fx_set(&flow_part::m_dmg_scroll_x, old.scroll_x);
	fx_set(&flow_part::m_dmg_scroll_y, old.scroll_y);
}

void yurba::html::render_item::dmg_children_replaced(const std::unordered_map<const render_item*, uint32_t>& was)
{
	if(dmg_children_sig(&was) == bx().m_dmg_children) bx_set(&box_part::m_dmg_children, dmg_children_sig(nullptr));
}

void yurba::html::render_item::clear_damage_marks()
{
	m_dmg_dirty = false;
	m_dmg_restyled = false;

	for(const auto& child : m_children)
	{
		if(child->m_dmg_dirty) child->clear_damage_marks();
	}
}
