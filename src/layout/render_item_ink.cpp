#include "render_item.h"
#include "html_tag.h"
#include "document.h"
#include "types.h"
#include <algorithm>
#include <cmath>

#include "render_item_util.h"
#include "render_table.h"

static bool paints_nothing_itself(const yurba::html::render_item& ri)
{
	using namespace yurba::html;

	const auto& el = ri.src_el();
	const auto& c = ri.css();

	if(!ri.is_visible()) return true;

	if(!is_one_of(c.get_display(), display_block, display_flex, display_grid, display_inline_block, display_inline_flex,
	              display_inline_grid))
	{
		return false;
	}

	if(el->is_replaced() || el->is_text() || is_one_of(el->tag(), _input_, _select_, _textarea_, _button_, _html_, _body_))
	{
		return false;
	}

	if(!c.get_bg().is_empty() || !c.get_box_shadows().empty() || c.get_border_image().is_set() || !c.get_backdrop_filter().empty())
	{
		return false;
	}

	const auto& bd = c.get_borders();
	if((bd.left.width.val() > 0 && bd.left.style > border_style_hidden) ||
	   (bd.right.width.val() > 0 && bd.right.style > border_style_hidden) ||
	   (bd.top.width.val() > 0 && bd.top.style > border_style_hidden) ||
	   (bd.bottom.width.val() > 0 && bd.bottom.style > border_style_hidden))
	{
		return false;
	}

	if(c.has_outline()) return false;
	if(c.overflow_x() != overflow_visible || c.overflow_y() != overflow_visible) return false;
	if(c.is_multicol() && c.get_column_rule_style() > border_style_hidden) return false;

	return true;
}

namespace
{
	struct box_span
	{
			const yurba::html::position* first;
			size_t count;

			const yurba::html::position* begin() const { return first; }

			const yurba::html::position* end() const { return first + count; }
	};
} // namespace

// the area a box paints, grown part by part
struct yurba::html::render_item::ink_area
{
		render_item& ri;
		const bool is_inline;
		position box;
		position ink;
		bool empty = false;

		// one box without a heap block unless the item is an inline box
		std::vector<position> inline_boxes;

		explicit ink_area(render_item& r) : ri(r), is_inline(r.src_el()->css().get_display() == display_inline), box(r.m_pos)
		{
			box += ri.bx().m_padding;
			box += ri.bx().m_borders;
			ink = box;

			if(is_inline) add_inline_boxes();

			// a cell of several rows is higher than its row
			if(ri.css().get_display() == display_table_row) for_cell_boxes(ri, [this](const position& cell) { add(cell); });
		}

		void add(const position& b)
		{
			if(empty)
			{
				ink = b;
				empty = false;
				return;
			}

			unite(ink, b);
		}

		box_span boxes() const { return is_inline ? box_span{inline_boxes.data(), inline_boxes.size()} : box_span{&box, 1}; }

		void add_inline_boxes()
		{
			empty = true;
			ri.for_inline_boxes(
				[&](const position& b, bool, bool)
				{
					inline_boxes.push_back(b);
					add(b);
					return true;
				});
		}

		void add_glyphs();
		void add_shadows();
		void add_border_image();
		void add_outline();
		void add_marker();
		void add_sticky_room(const render_item& child);
		bool add_children();
		bool add_escaped(const render_item& from, pixel_t dx, pixel_t dy);
		static bool note_escaping_children(render_item& ri);
};

// a text's own style has no font size, decorations or shadows: they are its parent's
static const yurba::html::css_properties& text_style(const yurba::html::render_item& ri)
{
	const yurba::html::element* el = ri.src_el().get();
	const yurba::html::element* parent = el->is_text() ? el->parent_ptr() : nullptr;
	return (parent ? parent : el)->css();
}

yurba::html::pixel_t yurba::html::render_item::glyph_reach() const
{
	const css_properties& style = text_style(*this);
	const pixel_t reach = style.get_font_size() * 0.35f;
	if(!style.get_text_decorations()) return reach;

	return std::max(reach, pixel_t(text_decorations_reach(style.get_text_decorations())));
}

yurba::html::position yurba::html::render_item::text_ink(const position& box) const
{
	const css_properties& style = text_style(*this);
	const pixel_t gy = glyph_reach();
	const pixel_t gx = style.get_font_size() * 0.2f;

	position ink(box.x - gx, box.y - gy, box.width + gx * 2, box.height + gy * 2);
	for(const auto& sh : style.get_text_shadows())
	{
		const pixel_t blur = sh.blur.calc_percent(0_px) * 3_px;
		const pixel_t dx = sh.x.calc_percent(0_px);
		const pixel_t dy = sh.y.calc_percent(0_px);

		unite(ink,
		      position(box.x + dx - blur - gx, box.y + dy - blur - gy, box.width + (blur + gx) * 2_px, box.height + (blur + gy) * 2_px));
	}

	return ink;
}

void yurba::html::render_item::ink_area::add_glyphs()
{
	if(!ri.src_el()->is_text() && !is_inline) return;

	for(const auto& bx : boxes())
	{
		add(ri.text_ink(bx));
	}
}

void yurba::html::render_item::ink_area::add_shadows()
{
	for(const auto& sh : ri.css().get_box_shadows())
	{
		if(sh.inset) continue;

		pixel_t extent = sh.blur.calc_percent(0_px) + sh.spread.calc_percent(0_px);
		for(const auto& bx : boxes())
		{
			position b = bx;
			b.x += sh.x.calc_percent(0_px) - extent;
			b.y += sh.y.calc_percent(0_px) - extent;
			b.width += extent * 2_px;
			b.height += extent * 2_px;
			add(b);
		}
	}
}

void yurba::html::render_item::ink_area::add_border_image()
{
	const auto& image = ri.css().get_border_image();
	if(!image.is_set()) return;

	for(const auto& bx : boxes())
	{
		add(border_image_area(image, bx, ri.get_borders()));
	}
}

void yurba::html::render_item::ink_area::add_outline()
{
	const auto& css = ri.css();
	if(!css.has_outline()) return;

	// the focus ring of outline-style: auto reaches 2px out whatever the width (html_tag::draw)
	const float width = css.get_outline_style() == outline_style_auto ? 2.0f : css.get_outline_width().val();

	const pixel_t reach = static_cast<pixel_t>(std::max(0.0f, css.get_outline_offset().val()) + width) + 1_px;
	for(const auto& bx : boxes())
	{
		add(position(bx.x - reach, bx.y - reach, bx.width + reach * 2_px, bx.height + reach * 2_px));
	}
}

void yurba::html::render_item::ink_area::add_marker()
{
	if(ri.css().get_display() != display_list_item) return;

	pixel_t marker = ri.css().get_font_size() * 8_px;

	position b = box;
	b.x -= marker;
	b.width += marker;
	add(b);
}

void yurba::html::render_item::ink_area::add_sticky_room(const render_item& child)
{
	const auto holder = sticky_holder(child);
	if(!holder || holder.get() == &ri) return;

	position room(0_px, 0_px, holder->pos().width, holder->pos().height);
	for(const render_item* part = ri.parent_ptr(); part && part != holder.get(); part = part->parent_ptr())
	{
		room.x -= part->pos().x;
		room.y -= part->pos().y;
	}

	add(room);
}

// what the children paint outside the box's clip; false: anywhere
bool yurba::html::render_item::ink_area::add_children()
{
	bool clip_x = ri.css().overflow_clip_x();
	bool clip_y = ri.css().overflow_clip_y();

	if(!ri.clips_overflow() || is_inline || clip_x || clip_y)
	{
		bool clip_one = ri.clips_overflow() && !is_inline;
		for(const auto& child : ri.m_children)
		{
			if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;

			position c = child->ink_bounds();
			if(c.width >= 1000000_px && !clip_one) return false;

			if(ri.fx().m_vertical > 0)
				c = position(ri.fx().m_vlog_height - c.y - c.height, c.x, c.height, c.width);
			else if(ri.fx().m_vertical < 0)
				c = position(c.y, ri.fx().m_vlog_width - c.x - c.width, c.height, c.width);

			if(ri.fx().m_multicol) c = ri.multicol_ink(c);

			// a sticky cell or row leaves its row and its row group
			if(child->css().get_position() == element_position_sticky) add_sticky_room(*child);

			c.x += ri.m_pos.x;
			c.y += ri.m_pos.y;

			if(clip_one)
			{
				pixel_t l = c.left();
				pixel_t t = c.top();
				pixel_t r = c.right();
				pixel_t b = c.bottom();

				if(clip_x)
				{
					l = std::max(l, box.left());
					r = std::min(r, box.right());
				}
				else
				{
					t = std::max(t, box.top());
					b = std::min(b, box.bottom());
				}

				if(r <= l || b <= t) continue;

				c = position(l, t, r - l, b - t);
			}

			add(c);
		}
	}

	return true;
}

// the absolute boxes inside it whose containing block is above it; false: they paint anywhere
bool yurba::html::render_item::ink_area::add_escaped(const render_item& from, pixel_t dx, pixel_t dy)
{
	for(const auto& child : from.m_children)
	{
		if(child->m_skip || child->src_el()->css().get_display() == display_none || !child->escapes_as_absolute()) continue;

		if(child->src_el()->css().get_position() == element_position_absolute)
		{
			position c = child->ink_bounds();
			if(c.width >= 1000000_px) return false;

			c.x += dx;
			c.y += dy;
			add(c);
		}
		else if(!add_escaped(*child, dx + child->m_pos.x, dy + child->m_pos.y))
		{
			return false;
		}
	}

	return true;
}

// sets m_ink_fixed and m_ink_abs; true if a fixed box under this one isn't contained by it
bool yurba::html::render_item::ink_area::note_escaping_children(render_item& ri)
{
	bool holds_fixed = false;
	if(!ri.contains_fixed())
	{
		for(const auto& child : ri.m_children)
		{
			if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;

			child->ink_bounds();
			if(child->m_ink_fixed)
			{
				holds_fixed = true;
				break;
			}
		}
	}

	ri.m_ink_fixed = holds_fixed || ri.src_el()->css().get_position() == element_position_fixed;

	ri.m_ink_abs = false;
	for(const auto& child : ri.m_children)
	{
		if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;

		child->ink_bounds();
		if(child->escapes_as_absolute())
		{
			ri.m_ink_abs = true;
			break;
		}
	}

	return holds_fixed;
}

// how far the offsets of a relative inline box move it; false if that isn't known here
static bool relative_reach(const yurba::html::css_offsets& off, yurba::html::pixel_t& rel_dx, yurba::html::pixel_t& rel_dy)
{
	using namespace yurba::html;

	bool known = true;

	auto grow = [&](const css_length& l, pixel_t& d)
	{
		if(l.is_predefined()) return;

		if(l.units() == css_units_percentage)
			known = false;
		else
			d = std::max(d, (pixel_t) std::abs((float) l.calc_percent(0_px)));
	};

	grow(off.left, rel_dx);
	grow(off.right, rel_dx);
	grow(off.top, rel_dy);
	grow(off.bottom, rel_dy);

	return known;
}

// the bounds of ink under the transform of a box
static yurba::html::position transformed_ink(const yurba::html::css_properties& style, const yurba::html::position& box,
                                             const yurba::html::position& ink)
{
	using namespace yurba::html;

	const auto& transform = style.get_transform();
	float ox = (float) (box.x + style.get_transform_origin_x().calc_percent(box.width));
	float oy = (float) (box.y + style.get_transform_origin_y().calc_percent(box.height));
	transform_matrix m =
		transform_matrix::translate(ox, oy) * transform_to_matrix(transform, box.width, box.height) * transform_matrix::translate(-ox, -oy);

	float xs[4] = {(float) ink.left(), (float) ink.right(), (float) ink.right(), (float) ink.left()};
	float ys[4] = {(float) ink.top(), (float) ink.top(), (float) ink.bottom(), (float) ink.bottom()};

	float min_x = 0;
	float min_y = 0;
	float max_x = 0;
	float max_y = 0;
	for(int i = 0; i < 4; i++)
	{
		float tx = (float) (m.a * xs[i] + m.c * ys[i] + m.e);
		float ty = (float) (m.b * xs[i] + m.d * ys[i] + m.f);
		if(i == 0 || tx < min_x) min_x = tx;
		if(i == 0 || ty < min_y) min_y = ty;
		if(i == 0 || tx > max_x) max_x = tx;
		if(i == 0 || ty > max_y) max_y = ty;
	}

	return position(pixel_t(min_x), pixel_t(min_y), pixel_t(max_x - min_x), pixel_t(max_y - min_y));
}

yurba::html::position yurba::html::render_item::self_ink_bounds(bool& unbounded)
{
	// so an empty full-screen layer isn't repainted when a child changes
	unbounded = false;

	// most of the boxes, and only the glyphs count
	if(m_text_leaf && !m_box && src_el()->is_text() && css().get_display() == display_inline_text)
	{
		if(!is_visible()) return position();

		position ink = m_pos;
		unite(ink, text_ink(m_pos));
		return position(ink.x - 1_px, ink.y - 1_px, ink.width + 2_px, ink.height + 2_px);
	}

	if(paints_nothing_itself(*this)) return position();

	ink_area area(*this);
	if(area.empty) return position();

	area.add_glyphs();
	area.add_shadows();
	area.add_border_image();
	area.add_outline();
	area.add_marker();

	// antialiased edges can cover one more pixel
	position ink = area.ink;
	ink.x -= 1_px;
	ink.y -= 1_px;
	ink.width += 2_px;
	ink.height += 2_px;
	return ink;
}

yurba::html::position yurba::html::render_item::ink_bounds(bool local)
{
	int generation = src_el()->get_document()->paint_generation();

	if(m_text_leaf)
	{
		// cheap to compute, and there's one such item per word: nothing is kept
		m_ink_generation = generation;
		m_ink_dirty = false;

		position ink;
		position ink_local;
		compute_ink(ink, ink_local);
		return local ? ink_local : ink;
	}

	// cached until paint_generation changes or the element is laid out again
	if(m_box && m_ink_generation == generation && !m_ink_dirty)
	{
		box_part& b = *m_box;
		if(b.m_ink.width >= 1000000_px) return local ? b.m_ink_local : b.m_ink;

		if(m_pos.width == b.m_ink_pos.width && m_pos.height == b.m_ink_pos.height)
		{
			if(m_pos.x == b.m_ink_pos.x && m_pos.y == b.m_ink_pos.y) return local ? b.m_ink_local : b.m_ink;

			if(src_el()->css().get_display() != display_inline)
			{
				pixel_t dx = m_pos.x - b.m_ink_pos.x;
				pixel_t dy = m_pos.y - b.m_ink_pos.y;

				b.m_ink.x += dx;
				b.m_ink.y += dy;
				b.m_ink_local.x += dx;
				b.m_ink_local.y += dy;
				b.m_ink_pos = m_pos;
				return local ? b.m_ink_local : b.m_ink;
			}
		}
	}

	m_ink_generation = generation;
	m_ink_dirty = false;

	box_part& b = bxw();
	b.m_ink_pos = m_pos;
	compute_ink(b.m_ink, b.m_ink_local);
	return local ? b.m_ink_local : b.m_ink;
}

// out_local: without the element's own transform
void yurba::html::render_item::compute_ink(position& out, position& out_local)
{
	bool is_inline = src_el()->css().get_display() == display_inline;

	// fixed, sticky and relative inline boxes move by their own rules: not culled
	const position everything(-1000000_px, -1000000_px, 2000000_px, 2000000_px);
	const bool holds_fixed = ink_area::note_escaping_children(*this);

	if(holds_fixed && clips_overflow())
	{
		out = everything;
		out_local = everything;
		return;
	}

	// a sticky box's ink is in layout coordinates; drawing adds its shift
	pixel_t rel_dx = 0_px;
	pixel_t rel_dy = 0_px;
	bool unbounded = src_el()->css().get_position() == element_position_fixed;
	if(is_inline && src_el()->css().get_position() != element_position_static)
	{
		if(src_el()->css().get_position() != element_position_relative)
			unbounded = true;
		else
			unbounded = !relative_reach(src_el()->css().get_offsets(), rel_dx, rel_dy);
	}

	if(unbounded)
	{
		out = everything;
		out_local = everything;
		return;
	}

	ink_area area(*this);
	area.add_glyphs();
	area.add_shadows();
	area.add_border_image();
	area.add_outline();
	area.add_marker();

	const bool escaping = m_ink_abs && !contains_absolute() && clips_overflow() && !is_inline;
	if(!area.add_children() || (escaping && !area.add_escaped(*this, m_pos.x, m_pos.y)))
	{
		out = everything;
		out_local = everything;
		return;
	}

	position ink = area.ink;
	if(!css().get_filter().empty())
	{
		pixel_t l;
		pixel_t t;
		pixel_t r;
		pixel_t b;
		filter_extent(css().get_filter(), l, t, r, b);

		ink.x -= l;
		ink.y -= t;
		ink.width += l + r;
		ink.height += t + b;
	}

	ink.x -= rel_dx;
	ink.y -= rel_dy;
	ink.width += rel_dx * 2;
	ink.height += rel_dy * 2;

	out_local = ink;
	out_local.x -= 1_px;
	out_local.y -= 1_px;
	out_local.width += 2_px;
	out_local.height += 2_px;

	if(!css().get_transform().empty()) ink = transformed_ink(css(), area.box, ink);

	// antialiased edges can cover one more pixel
	ink.x -= 1_px;
	ink.y -= 1_px;
	ink.width += 2_px;
	ink.height += 2_px;
	out = ink;
	return;
}

void yurba::html::render_item::painted_bounds(position& acc, bool& any, pixel_t x, pixel_t y, bool in_fixed)
{
	const auto& c = css();

	// host-applied effects: measured untransformed, even while transparent
	const bool host_effects = src_el()->get_document()->host_effects() == this;
	if(m_skip || c.get_display() == display_none || (c.get_opacity() <= 0.0f && !host_effects)) return;

	position box = m_pos;
	box.x += x;
	box.y += y;
	box += bx().m_padding;
	box += bx().m_borders;

	auto add = [&](position b)
	{
		if(b.width <= 0_px && b.height <= 0_px) return;

		if(!any)
		{
			acc = b;
			any = true;
			return;
		}

		unite(acc, b);
	};

	if((!c.get_transform().empty() && !host_effects) || !c.get_filter().empty())
	{
		position all = m_pos;
		all.x += x;
		all.y += y;
		get_redraw_box(all, x, y);

		// A filter draws past the box: the glow of dev.yurba.one's header is a strip blurred by 140 px inside a
		// fixed header, and the header's layer ended where the strip did.
		if(!c.get_filter().empty())
		{
			pixel_t l;
			pixel_t t;
			pixel_t r;
			pixel_t b;
			filter_extent(c.get_filter(), l, t, r, b);

			all.x -= l;
			all.y -= t;
			all.width += l + r;
			all.height += t + b;
		}

		if(!c.get_transform().empty() && !host_effects)
		{
			position bb = box;

			double ox = (double) (float) (bb.x + c.get_transform_origin_x().calc_percent(bb.width));
			double oy = (double) (float) (bb.y + c.get_transform_origin_y().calc_percent(bb.height));
			transform_matrix m = transform_matrix::translate(ox, oy) * transform_to_matrix(c.get_transform(), bb.width, bb.height) *
			                     transform_matrix::translate(-ox, -oy);

			double xs[4] = {(double) (float) all.left(), (double) (float) all.right(), (double) (float) all.right(),
			                (double) (float) all.left()};
			double ys[4] = {(double) (float) all.top(), (double) (float) all.top(), (double) (float) all.bottom(),
			                (double) (float) all.bottom()};

			double x0 = 0;
			double y0 = 0;
			double x1 = 0;
			double y1 = 0;
			for(int i = 0; i < 4; i++)
			{
				double tx = m.a * xs[i] + m.c * ys[i] + m.e;
				double ty = m.b * xs[i] + m.d * ys[i] + m.f;
				if(i == 0 || tx < x0) x0 = tx;
				if(i == 0 || ty < y0) y0 = ty;
				if(i == 0 || tx > x1) x1 = tx;
				if(i == 0 || ty > y1) y1 = ty;
			}

			all = position(pixel_t((float) x0), pixel_t((float) y0), pixel_t((float) (x1 - x0)), pixel_t((float) (y1 - y0)));
		}

		add(all);
		return;
	}

	if(is_visible())
	{
		const auto& bd = c.get_borders();

		bool bord = (bd.left.width.val() > 0 && bd.left.style > border_style_hidden) ||
		            (bd.right.width.val() > 0 && bd.right.style > border_style_hidden) ||
		            (bd.top.width.val() > 0 && bd.top.style > border_style_hidden) ||
		            (bd.bottom.width.val() > 0 && bd.bottom.style > border_style_hidden);

		bool paints = src_el()->is_replaced() || (src_el()->is_text() && !is_white_space()) || bord || !c.get_bg().is_empty() ||
		              !c.get_box_shadows().empty() || c.has_outline() ||
		              is_one_of(src_el()->tag(), _input_, _select_, _textarea_, _button_);

		if(paints)
		{
			position b = box;
			pixel_t e = (!c.get_box_shadows().empty() || c.get_outline_style() > border_style_hidden) ? 32_px : 0_px;

			b.x -= e;
			b.y -= e;
			b.width += e * 2_px;
			b.height += e * 2_px;
			add(b);
		}
	}

	in_fixed = in_fixed || c.get_position() == element_position_fixed;

	// A list scrolled far down reaches thousands of pixels above its box. Boxes that aren't contained by this one
	// aren't clipped by it.
	ink_bounds();
	const bool clip =
		c.get_overflow() > overflow_visible && c.get_display() != display_inline && !m_ink_fixed && (!m_ink_abs || contains_absolute());
	position inner;
	bool any_inner = false;

	for(const auto& el : m_children)
	{
		if(el->css().get_position() == element_position_fixed)
		{
			// drawn at the fixed origin, as draw_children does
			if(in_fixed) el->painted_bounds(acc, any, 0_px, 0_px, true);
			continue;
		}

		el->painted_bounds(clip ? inner : acc, clip ? any_inner : any, x + m_pos.x - get_scroll_left(), y + m_pos.y - get_scroll_top(),
		                   in_fixed);
	}

	if(any_inner)
	{
		const pixel_t left = std::max(inner.left(), box.left());
		const pixel_t top = std::max(inner.top(), box.top());
		const pixel_t right = std::min(inner.right(), box.right());
		const pixel_t bottom = std::min(inner.bottom(), box.bottom());
		if(right > left && bottom > top) add(position(left, top, right - left, bottom - top));
	}
}

void yurba::html::render_item::get_redraw_box(yurba::html::position& pos, pixel_t x /*= 0*/, pixel_t y /*= 0*/)
{
	if(is_visible())
	{
		pixel_t p_left = std::min(pos.left(), x + m_pos.left() - bx().m_padding.left - bx().m_borders.left);
		pixel_t p_right = std::max(pos.right(), x + m_pos.right() + bx().m_padding.right + bx().m_borders.right);
		pixel_t p_top = std::min(pos.top(), y + m_pos.top() - bx().m_padding.top - bx().m_borders.top);
		pixel_t p_bottom = std::max(pos.bottom(), y + m_pos.bottom() + bx().m_padding.bottom + bx().m_borders.bottom);

		pos.x = p_left;
		pos.y = p_top;
		pos.width = p_right - p_left;
		pos.height = p_bottom - p_top;

		if(src_el()->css().get_overflow() == overflow_visible)
		{
			for(auto& el : m_children)
			{
				if(el->src_el()->css().get_position() != element_position_fixed)
				{
					el->get_redraw_box(pos, x + m_pos.x, y + m_pos.y);
				}
			}
		}
	}
}
