#include "render_item.h"
#include "html_tag.h"
#include "document.h"
#include "types.h"
#include <algorithm>
#include <cmath>

#include "render_item_abspos.h"

namespace yurba::html
{
	// css-anchor-position-1 for the box being placed

	bool render_item::abspos::uses_anchors(const css_properties& c)
	{
		auto uses = [](const css_length& l)
		{
			return l.calc() && l.calc()->uses_anchor();
		};

		return !c.get_position_anchor().empty() || c.get_position_area_x() || c.get_position_area_y() || uses(c.get_offsets().left) ||
		       uses(c.get_offsets().right) || uses(c.get_offsets().top) || uses(c.get_offsets().bottom);
	}

	// position in the document, or in the viewport for a fixed box
	void render_item::abspos::abs_origin(const render_item* r, pixel_t& x, pixel_t& y) const
	{
		x = y = 0_px;
		std::shared_ptr<render_item> keep;

		for(const render_item* it = r; it;)
		{
			x += it->m_pos.x;
			y += it->m_pos.y;
			if(it->css().get_position() == element_position_fixed)
			{
				if(fixed_vp)
				{
					x += view_port.x;
					y += view_port.y;
				}

				break;
			}

			keep = it->parent();
			if(keep)
			{
				x -= keep->get_scroll_left();
				y -= keep->get_scroll_top();
			}

			it = keep.get();
		}
	}

	// the box of an anchor in containing block coordinates; an empty name is the implicit anchor
	bool render_item::abspos::anchor_rect(const std::string& name, position& out) const
	{
		auto a = name.empty() ? implicit_anchor : owner.src_el()->get_document()->find_anchor(name, el->src_el().get());
		if(!a) return false;

		auto ari = a->get_render_item();
		if(!ari) return false;

		pixel_t ax;
		pixel_t ay;
		abs_origin(ari.get(), ax, ay);

		out = position(ax - ari->bx().m_padding.left - ari->bx().m_borders.left, ay - ari->bx().m_padding.top - ari->bx().m_borders.top,
		               ari->m_pos.width + ari->bx().m_padding.width() + ari->bx().m_borders.width(),
		               ari->m_pos.height + ari->bx().m_padding.height() + ari->bx().m_borders.height());

		if(fixed_vp)
		{
			out.x -= view_port.x;
			out.y -= view_port.y;
		}
		else if(inline_cb_valid)
		{
			auto block = el->parent();
			while(block && block->src_el()->css().get_display() == display_inline)
				block = block->parent();

			pixel_t cx;
			pixel_t cy;
			abs_origin(block.get(), cx, cy);

			out.x -= cx + inline_cb.x;
			out.y -= cy + inline_cb.y;
		}
		else
		{
			pixel_t cx;
			pixel_t cy;
			abs_origin(&owner, cx, cy);

			out.x -= cx - owner.bx().m_padding.left;
			out.y -= cy - owner.bx().m_padding.top;

			// moves with the scroller's content
			out.x += owner.get_scroll_left();
			out.y += owner.get_scroll_top();
		}

		return true;
	}

	// anchor() and anchor-size() of the inset being resolved (anchor_axis, anchor_end)
	bool render_item::abspos::resolve_anchor(const calc_expr& e, float& v)
	{
		const std::string& name = e.anchor_name().empty() ? css().get_position_anchor() : e.anchor_name();
		position a;
		if(!anchor_rect(name, a))
		{
			if(e.anchor_name().empty()) default_missing = true;
			return false;
		}

		if(e.kind() == calc_expr::k_anchor_size)
		{
			int az = e.anchor_size();
			bool height = az == calc_expr::az_height || (az == calc_expr::az_default && anchor_axis == 1);

			v = (float) (height ? a.height : a.width);
			return true;
		}

		float lo = (float) (anchor_axis ? a.y : a.x);
		float hi = lo + (float) (anchor_axis ? a.height : a.width);
		float edge;

		switch(e.anchor_side())
		{
		case calc_expr::as_left:
			if(anchor_axis) return false;
			edge = lo;
			break;

		case calc_expr::as_right:
			if(anchor_axis) return false;
			edge = hi;
			break;

		case calc_expr::as_top:
			if(!anchor_axis) return false;
			edge = lo;
			break;

		case calc_expr::as_bottom:
			if(!anchor_axis) return false;
			edge = hi;
			break;

		case calc_expr::as_center:
			edge = (lo + hi) / 2;
			break;

		case calc_expr::as_start:
			edge = lo;
			break;

		case calc_expr::as_end:
			edge = hi;
			break;

		case calc_expr::as_inside:
			edge = anchor_end ? hi : lo;
			break;

		case calc_expr::as_outside:
			edge = anchor_end ? lo : hi;
			break;

		default:
			edge = lo + e.anchor_percent() / 100 * (hi - lo);
			break;
		}

		float cs = (float) (anchor_axis ? cb.y : cb.x);
		float ce = cs + (float) (anchor_axis ? cb.height : cb.width);
		v = anchor_end ? ce - edge : edge - cs;
		return true;
	}

	void render_item::abspos::resolve_inset(css_length& l, int axis, bool end)
	{
		if(!l.calc() || !l.calc()->uses_anchor()) return;

		anchor_axis = axis;
		anchor_end = end;

		float v = (float) l.calc_percent(axis ? cb.height : cb.width);
		l = std::isnan(v) ? css_length::predef_value(0) : css_length(v, css_units_px);
	}

	static void widen(const css_length& s, const css_length& e, pixel_t start, pixel_t size, pixel_t& lo, pixel_t& hi)
	{
		if(s.is_predefined() || e.is_predefined()) return;

		lo = std::min(lo, start + s.calc_percent(size));
		hi = std::max(hi, start + size - e.calc_percent(size));
	}

	// justify-self and align-self: anchor-center
	void render_item::abspos::center_on_anchor()
	{
		const bool center_x = (j_self & 0xFF) == flex_align_items_anchor_center;
		const bool center_y = (a_self & 0xFF) == flex_align_items_anchor_center;
		if(!center_x && !center_y) return;

		position a;
		const bool found = has_default && anchor_rect(css().get_position_anchor(), a);
		if(!found) default_missing = true;

		auto center_on =
			[&](bool on, int& self, css_length& s, css_length& e, pixel_t start, pixel_t size, pixel_t lo, pixel_t hi, bool& by_default)
		{
			if(!on) return;

			const int overflow = self & ~0xFF;
			self = flex_align_items_center | overflow;

			if(!found) return;

			const pixel_t i0 = start + (s.is_predefined() ? 0_px : s.calc_percent(size));
			const pixel_t i1 = start + size - (e.is_predefined() ? 0_px : e.calc_percent(size));
			const pixel_t middle = (lo + hi) / 2;
			const pixel_t room = std::max(std::min(middle - i0, i1 - middle), 0_px);

			s = css_length((float) (middle - room - start), css_units_px);
			e = css_length((float) (start + size - middle - room), css_units_px);
			by_default = !overflow;
		};

		center_on(center_x, j_self, offsets.left, offsets.right, cb.x, cb.width, a.x, a.right(), area_default_x);
		center_on(center_y, a_self, offsets.top, offsets.bottom, cb.y, cb.height, a.y, a.bottom(), area_default_y);

		if(found && center_x) widen(offsets.left, offsets.right, cb.x, cb.width, keep_x0, keep_x1);
		if(found && center_y) widen(offsets.top, offsets.bottom, cb.y, cb.height, keep_y0, keep_y1);
	}

	// one axis of position-area: the insets of its part of the grid around the anchor
	static void area_insets(int code, pixel_t cs, pixel_t ce, pixel_t lo, pixel_t hi, css_length& s, css_length& e, int& align,
	                        bool& by_default)
	{
		pixel_t rs = cs;
		pixel_t re = ce;
		int al = flex_align_items_center;

		switch(code)
		{
		case 1:
			rs = cs;
			re = lo;
			al = flex_align_items_end;
			break;

		case 2:
			rs = lo;
			re = hi;
			al = flex_align_items_center;
			break;

		case 3:
			rs = hi;
			re = ce;
			al = flex_align_items_start;
			break;

		case 4:
			rs = cs;
			re = hi;
			al = flex_align_items_end;
			break;

		case 5:
			rs = lo;
			re = ce;
			al = flex_align_items_start;
			break;

		case 6:
		{
			const pixel_t middle = (lo + hi) / 2;
			const pixel_t room = std::max(std::min(middle - cs, ce - middle), 0_px);
			rs = middle - room;
			re = middle + room;

			if(align != flex_align_items_normal && align != flex_align_items_auto)
			{
				rs = cs;
				re = ce;
			}

			al = flex_align_items_center;
		}
		break;

		default:
			return;
		}

		s = css_length((float) (rs - cs), css_units_px);
		e = css_length((float) (ce - re), css_units_px);

		if(align == flex_align_items_normal || align == flex_align_items_auto)
		{
			align = al;
			by_default = true;
		}
	}

	void render_item::abspos::apply_position_area()
	{
		if(!css().get_position_area_x() && !css().get_position_area_y()) return;

		position a;
		if(!has_default || !anchor_rect(css().get_position_anchor(), a))
		{
			default_missing = true;
			return;
		}

		area_insets(css().get_position_area_x(), cb.x, cb.x + cb.width, a.x, a.right(), offsets.left, offsets.right, j_self,
		            area_default_x);
		area_insets(css().get_position_area_y(), cb.y, cb.y + cb.height, a.y, a.bottom(), offsets.top, offsets.bottom, a_self,
		            area_default_y);

		if(css().get_position_area_x()) widen(offsets.left, offsets.right, cb.x, cb.width, keep_x0, keep_x1);
		if(css().get_position_area_y()) widen(offsets.top, offsets.bottom, cb.y, cb.height, keep_y0, keep_y1);
	}
} // namespace yurba::html
