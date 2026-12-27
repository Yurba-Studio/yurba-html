#include "render_item.h"
#include "html_tag.h"
#include "document.h"
#include "types.h"
#include <algorithm>
#include <cmath>

#include "render_item_abspos.h"

namespace yurba::html
{
	render_item::abspos::logical_scope::logical_scope(render_item* r) : ri(r && r->fx().m_vertical ? r : nullptr)
	{
		if(!ri) return;

		m = ri->bx().m_margins;
		p = ri->bx().m_padding;
		b = ri->bx().m_borders;
		pos = ri->m_pos;

		auto back = [&](margins& x)
		{
			margins ph = x;

			if(ri->fx().m_vertical > 0)
			{
				x.top = ph.right;
				x.right = ph.bottom;
				x.bottom = ph.left;
				x.left = ph.top;
			}
			else
			{
				x.top = ph.left;
				x.right = ph.top;
				x.bottom = ph.right;
				x.left = ph.bottom;
			}
		};

		back(ri->bxw().m_margins);
		back(ri->bxw().m_padding);
		back(ri->bxw().m_borders);

		ri->m_pos.width = ri->fx().m_vlog_width;
		ri->m_pos.height = ri->fx().m_vlog_height;
	}

	render_item::abspos::logical_scope::~logical_scope()
	{
		if(!ri) return;

		ri->bxw().m_margins = m;
		ri->bxw().m_padding = p;
		ri->bxw().m_borders = b;
		ri->m_pos = pos;
	}

	render_item::abspos::turn_scope::turn_scope(render_item* e, int d) : el(e)
	{
		if(!d || el->css().turned()) return;

		auto& c = el->src_el()->css_w();
		dir = d;
		c.rotate_axes(dir);
		c.rotate_offsets(dir);
		el->fxw().m_turned_abs = dir;
		el->init_outlines();
	}

	render_item::abspos::turn_scope::~turn_scope()
	{
		if(!dir) return;

		auto& c = el->src_el()->css_w();
		c.rotate_axes(-dir);
		c.rotate_offsets(-dir);
	}

	namespace
	{
		// the first and last fragments of an inline box
		struct inline_fragments
		{
				bool rtl;
				// vertical-lr lines are laid out as vertical-rl and then mirrored in the block axis
				// (flip_block_axis), so there the first line is the lowest
				bool flipped = false;
				bool valid = false;
				position first;
				position last;

				void add(const position& box)
				{
					if(!valid)
					{
						first = last = box;
						valid = true;
						return;
					}

					const bool before_first = flipped ? box.bottom() > first.bottom() : box.y < first.y;
					const bool after_last = flipped ? box.bottom() < last.bottom() : box.y > last.y;
					const bool same_first = flipped ? box.bottom() == first.bottom() : box.y == first.y;
					const bool same_last = flipped ? box.bottom() == last.bottom() : box.y == last.y;

					if(before_first || (same_first && (rtl ? box.right() > first.right() : box.x < first.x))) first = box;
					if(after_last || (same_last && (rtl ? box.x < last.x : box.right() > last.right()))) last = box;
				}

				// can be empty when the fragments are on different lines
				position bounds(const css_borders& border) const
				{
					pixel_t left = (rtl ? last.x : first.x) + border.left.width.calc_percent(0_px);
					pixel_t right = (rtl ? first.right() : last.right()) - border.right.width.calc_percent(0_px);
					pixel_t top = std::min(first.y, last.y) + border.top.width.calc_percent(0_px);
					pixel_t bottom = std::max(first.bottom(), last.bottom()) - border.bottom.width.calc_percent(0_px);

					if(right < left) (rtl ? left : right) = rtl ? right : left;
					return position(left, top, right - left, std::max(bottom - top, 0_px));
				}
		};

		// blocks inside an inline box
		void find_blocks(const std::shared_ptr<element>& parent, std::vector<std::shared_ptr<render_item>>& blocks)
		{
			for(const auto& child : parent->children())
			{
				const auto& cc = child->css();
				if(cc.get_display() == display_inline)
					find_blocks(child, blocks);
				else if(child->is_inline() || cc.get_display() == display_none || cc.get_float() != float_none ||
				        cc.get_position() == element_position_absolute || cc.get_position() == element_position_fixed)
					continue;
				else if(auto ri = child->get_render_item())
					blocks.push_back(ri);
			}
		}

		std::shared_ptr<render_item> holder(std::shared_ptr<render_item> ri)
		{
			for(ri = ri->parent(); ri && ri->src_el()->css().get_display() == display_inline; ri = ri->parent())
			{
			}

			return ri;
		}

		// only differences are used, so boxes above needn't be placed yet
		void origin(std::shared_ptr<render_item> ri, pixel_t& x, pixel_t& y)
		{
			x = y = 0_px;
			for(ri = holder(ri); ri; ri = holder(ri))
			{
				x += ri->pos().x;
				y += ri->pos().y;
			}
		}
	} // namespace

	// a positioned inline ancestor is the containing block: its fragments' box
	void render_item::abspos::find_inline_cb()
	{
		if(el_position != element_position_absolute) return;

		const bool part = owner.src_el()->css().get_display() == display_inline;
		for(auto p = el->src_el()->parent(); p && (part || p != owner.src_el()); p = p->parent())
		{
			if(p->css().get_position() == element_position_static)
			{
				if(p == owner.src_el()) break;

				continue;
			}

			if(p->css().get_display() == display_inline) measure_inline_cb(p);
			break;
		}
	}

	void render_item::abspos::measure_inline_cb(const std::shared_ptr<element>& p)
	{
		inline_fragments fragments{p->css().get_direction() == direction_rtl};

		// a block inside counts as a fragment as wide as its line
		std::vector<std::shared_ptr<render_item>> blocks;
		find_blocks(p, blocks);

		for(const auto& weak_ri : p->render_items())
		{
			auto ri = weak_ri.lock();
			if(!ri) continue;

			auto block = holder(ri);
			fragments.flipped = block && block->fx().m_block_flipped;
			break;
		}

		pixel_t el_x = 0_px;
		pixel_t el_y = 0_px;
		if(!blocks.empty()) origin(el, el_x, el_y);

		for(const auto& ri : blocks)
		{
			pixel_t x;
			pixel_t y;
			origin(ri, x, y);

			position box = ri->pos();
			box += ri->get_paddings();
			box += ri->get_borders();
			box.x = x - el_x;
			box.y += y - el_y;
			if(auto line = holder(ri)) box.width = line->m_pos.width;

			fragments.add(box);
		}

		for(const auto& weak_ri : p->render_items())
		{
			auto ri = weak_ri.lock();
			if(!ri) continue;

			pixel_t x = 0_px;
			pixel_t y = 0_px;
			bool lines = true;
			if(!blocks.empty())
			{
				origin(ri, x, y);
				auto block = holder(ri);
				lines = block && block->m_pos.height > 0_px;
			}

			ri->for_inline_boxes(
				[&](const position& box, bool, bool)
				{
					if(lines || box.width > 0_px)
					{
						position b = box;
						b.x += x - el_x;
						b.y += y - el_y;
						fragments.add(b);
					}

					return true;
				});
		}

		if(!fragments.valid) return;

		inline_cb_valid = true;
		inline_cb = fragments.bounds(p->css().get_borders());
	}

	void render_item::abspos::find_containing_block()
	{
		find_inline_cb();

		fixed_vp = el_position == element_position_fixed && !owner.contains_fixed();
		if(fixed_vp || (owner.is_root() && !owner.src_el()->is_positioned()))
		{
			cb = position(0_px, 0_px, view_port.width, view_port.height);
		}
		else if(inline_cb_valid)
		{
			cb = position(0_px, 0_px, inline_cb.width, inline_cb.height);
		}
		else
		{
			// the padding box holds the scrollbars (add_scrollbar_room), the containing block doesn't: right: 0 in an
			// overflow-y: scroll box sat under its scrollbar and made it scroll sideways
			cb = position(owner.fx().m_sb_vl, 0_px, owner.m_pos.width + owner.bx().m_padding.width() - owner.fx().m_sb_v,
			              owner.m_pos.height + owner.bx().m_padding.height() - owner.fx().m_sb_h);

			position area;
			if(owner.containing_block_area(el, area))
			{
				cb = area;
				area_cb = true;
			}
		}

		std::tie(off_x, off_y) = owner.element_static_offset(el, fixed_vp);
		if(inline_cb_valid)
		{
			off_x = -inline_cb.x;
			off_y = -inline_cb.y;
		}
	}

	// A clean box placed from the same inputs stays where it is: a pass for one changed box re-solved every
	// positioned box of YouTube's page. Anchors, an inline containing block, turned flows and a fixed box
	// under a transform are solved every time, and so is every box of a document with anchored boxes: one may be
	// inside a kept box, whose positioned boxes are not placed again, while its anchor moved.
	bool render_item::abspos::unchanged()
	{
		const bool keyable = !anchored && !inline_cb_valid && !turned && !owner.fx().m_vertical &&
		                     !(el_position == element_position_fixed && !fixed_vp) && css().get_position_anchor().empty() &&
		                     !(css().get_position_visibility() & position_visibility_no_overflow) && !el->src_el()->is_replaced() &&
		                     !owner.src_el()->get_document()->popover_invoker(el->src_el()) && !el->cold_or_empty().static_pos.pending &&
		                     !owner.src_el()->get_document()->has_anchored();
		if(!keyable) return false;

		auto doc_ptr = owner.src_el()->get_document();
		key.valid = true;
		key.generation = doc_ptr->layout_generation();

		if(auto tag = el->src_el()->as_html_tag()) key.epoch = tag->style_epoch();

		auto par0 = el->parent();
		if(par0)
		{
			if(auto ptag = par0->src_el()->as_html_tag()) key.parent_epoch = ptag->style_epoch();
			key.parent_box = par0->m_pos;
		}

		key.cb = cb;
		key.viewport = view_port;
		key.off_x = off_x;
		key.off_y = off_y;
		key.static_x = el->cold_or_empty().static_pos.x;
		key.static_y = el->cold_or_empty().static_pos.y;
		key.static_other_edge = el->cold_or_empty().static_pos.other_edge;

		if(!fixed_vp)
		{
			for(auto p = el->parent(); p && p.get() != &owner; p = p->parent())
			{
				if(!p->fx().m_scroll_view) continue;

				key.scroll_x += p->get_scroll_left();
				key.scroll_y += p->get_scroll_top();
			}
		}

		const auto& was = el->cold_or_empty().placed;
		return !el->is_layout_dirty() && key.same_inputs(was) && el->m_pos == was.pos && el->bx().m_margins == was.margins;
	}

	// start 0, center 1, end 2, normal 3, stretch 4
	static int align_of(int v)
	{
		if((v & 0xFF) == flex_align_items_baseline && (v & flex_align_items_last) != 0) return 2;

		switch(v & 0xFF)
		{
		case flex_align_items_center:
			return 1;
		case flex_align_items_end:
		case flex_align_items_self_end:
		case flex_align_items_flex_end:
		case flex_align_items_right:
			return 2;
		case flex_align_items_start:
		case flex_align_items_self_start:
		case flex_align_items_flex_start:
		case flex_align_items_left:
		case flex_align_items_baseline:
			return 0;
		case flex_align_items_stretch:
			return 4;
		default:
			return 3;
		}
	}

	static int start_if_normal(int a)
	{
		return a >= 3 ? 0 : a;
	}

	// css-position-3 §4.1: in a flex or grid container the box is aligned as a sole item
	void render_item::abspos::find_static_position()
	{
		const auto par = el->parent();
		const bool flexgrid =
			par && is_one_of(par->css().get_display(), display_flex, display_inline_flex, display_grid, display_inline_grid);
		if(!flexgrid)
		{
			spot.x = el->cold_or_empty().static_pos.x + off_x;
			spot.y = el->cold_or_empty().static_pos.y + off_y;

			// rtl block flow: the static x is the flow's right edge
			spot.rtl = par && par->css().get_direction() == direction_rtl && (el->css().vertical_direction() == 0 || turn_el.dir != 0);
			if(spot.rtl)
			{
				// an inline box has no width of its own
				const render_item* block = par.get();
				while(block->css().get_display() == display_inline && !block->src_el()->is_replaced() && block->parent_ptr())
					block = block->parent_ptr();

				spot.x += block->m_pos.width;
			}

			if(el->cold_or_empty().static_pos.other_edge) spot.rtl = !spot.rtl;
			return;
		}

		const auto& pc = par->css();
		spot.x = off_x;
		spot.y = off_y;
		spot.w = par->m_pos.width;
		spot.h = par->m_pos.height;
		if(area_cb && par.get() == &owner)
		{
			spot.x = cb.x;
			spot.y = cb.y;
			spot.w = cb.width;
			spot.h = cb.height;
		}

		const int self_v =
			(css().get_flex_align_self() & 0xFF) == flex_align_items_auto ? pc.get_flex_align_items() : css().get_flex_align_self();
		if(is_one_of(pc.get_display(), display_grid, display_inline_grid))
			align_in_grid(pc, self_v);
		else
			align_in_flex(pc, self_v);

		if(pc.vertical_direction() != 0) spot.ah = spot.av = 0;
	}

	void render_item::abspos::align_in_grid(const css_properties& pc, int self_v)
	{
		int self_h = (css().get_justify_self() & 0xFF) == flex_align_items_auto ? pc.get_justify_items() : css().get_justify_self();

		spot.ah = start_if_normal(align_of(self_h));
		spot.av = start_if_normal(align_of(self_v));

		auto safe_of = [](int v)
		{
			return (v & flex_align_items_safe) != 0 || ((v & 0xFF) == flex_align_items_baseline && (v & flex_align_items_last) != 0);
		};

		spot.safe_h = safe_of(self_h);
		spot.safe_v = safe_of(self_v);

		if(pc.get_direction() == direction_rtl && !is_one_of(self_h & 0xFF, flex_align_items_left, flex_align_items_right) && spot.ah != 1)
		{
			spot.ah = 2 - spot.ah;
		}
	}

	// the main axis follows justify-content: 0 start, 1 center, 2 end
	static int flex_main_align(const css_properties& pc, bool reverse)
	{
		switch(pc.get_flex_justify_content())
		{
		case flex_justify_content_center:
		case flex_justify_content_space_around:
		case flex_justify_content_space_evenly:
			return 1;

		case flex_justify_content_end:
		case flex_justify_content_right:
			return 2;

		case flex_justify_content_flex_end:
			return reverse ? 0 : 2;

		case flex_justify_content_flex_start:
		case flex_justify_content_normal:
		case flex_justify_content_space_between:
		case flex_justify_content_stretch:
			return reverse ? 2 : 0;

		default:
			return 0;
		}
	}

	void render_item::abspos::align_in_flex(const css_properties& pc, int self_v)
	{
		bool row = is_one_of(pc.get_flex_direction(), flex_direction_row, flex_direction_row_reverse);
		bool reverse = is_one_of(pc.get_flex_direction(), flex_direction_row_reverse, flex_direction_column_reverse);

		const int main = flex_main_align(pc, reverse);

		int cross = start_if_normal(align_of(self_v));
		if(pc.get_flex_wrap() == flex_wrap_wrap_reverse &&
		   is_one_of(self_v & 0xFF, flex_align_items_flex_start, flex_align_items_flex_end, flex_align_items_normal,
		             flex_align_items_stretch, flex_align_items_auto))
		{
			cross = 2 - cross;
		}

		spot.ah = row ? main : cross;
		spot.av = row ? cross : main;
		(row ? spot.safe_v : spot.safe_h) = (self_v & flex_align_items_safe) != 0;

		bool physical = row ? is_one_of(pc.get_flex_justify_content(), flex_justify_content_left, flex_justify_content_right)
		                    : is_one_of(self_v & 0xFF, flex_align_items_left, flex_align_items_right);
		if(pc.get_direction() == direction_rtl && !physical && spot.ah != 1) spot.ah = 2 - spot.ah;
	}

	// the inset-modified containing block, or the static position's rectangle without insets
	render_item::abspos::axis_range render_item::abspos::range_of(const axis_input& a)
	{
		const bool s_auto = a.start.is_predefined();
		const bool e_auto = a.end.is_predefined();
		const int self = align_of(a.self);

		if(!s_auto || !e_auto)
		{
			pixel_t i0 = a.cb_start + (s_auto ? 0_px : a.start.calc_percent(a.cb_size));
			pixel_t i1 = a.cb_start + a.cb_size - (e_auto ? 0_px : a.end.calc_percent(a.cb_size));

			// negative size: the weaker inset gives way
			if(i1 < i0) (s_auto ? i0 : i1) = s_auto ? i1 : i0;

			return {i0, i1, self < 3 ? self : s_auto ? 2 : 0, (a.self & flex_align_items_safe) != 0, self <= 2};
		}

		if(a.static_size >= 0_px) return {a.static_pos, a.static_pos + a.static_size, a.static_align, a.static_safe, false};

		const bool safe = (a.self & flex_align_items_safe) != 0;
		if(a.static_end) return {a.cb_start, std::max(a.cb_start, a.static_pos), 2, safe, false};

		return {a.static_pos, std::max(a.static_pos, a.cb_start + a.cb_size), 0, safe, false};
	}

	// one axis of css-position-3 §5
	render_item::abspos::axis_result render_item::abspos::solve(const axis_input& a)
	{
		bool s_auto = a.start.is_predefined();
		bool e_auto = a.end.is_predefined();
		bool ms_auto = a.margin_start.is_predefined();
		bool me_auto = a.margin_end.is_predefined();
		const bool unsafe = (a.self & flex_align_items_unsafe) != 0;
		const int self = align_of(a.self);

		const axis_range range = range_of(a);
		int align = range.align;

		pixel_t imcb = range.i1 - range.i0;
		pixel_t m0 = ms_auto ? 0_px : a.ms;
		pixel_t m1 = me_auto ? 0_px : a.me;

		// a table doesn't stretch: it's as big as its content
		bool stretch = !s_auto && !e_auto && self >= 3 && !is_one_of(css().get_display(), display_table, display_inline_table);

		axis_result r;
		r.box = a.inline_axis ? width_of(imcb - m0 - m1, stretch) : height_of(imcb - m0 - m1, stretch);

		r.m_start = m0;
		r.m_end = m1;

		pixel_t free = imcb - r.box - m0 - m1;
		if(!s_auto && !e_auto && (ms_auto || me_auto))
		{
			// two auto margins center; if it doesn't fit, the end one takes the overflow
			if(ms_auto && me_auto)
			{
				if(free >= 0_px || !a.inline_axis)
					r.m_start = r.m_end = free / 2;
				else if(a.rtl_margins)
					r.m_start = free;
				else
					r.m_end = free;
			}
			else if(ms_auto)
			{
				r.m_start = free;
			}
			else
			{
				r.m_end = free;
			}

			r.pos = range.i0;
			return r;
		}

		pixel_t pos = range.i0;

		// static-position rectangle: overflow is against the containing block
		bool static_rect = (s_auto && e_auto && a.static_size >= 0_px);
		if(range.safe && free < 0_px && !static_rect) align = 0;
		if(align == 1)
			pos += free / 2;
		else if(align == 2)
			pos += free;

		if(range.safe && static_rect && align != 0 && (pos < a.cb_start || pos + r.box + m0 + m1 > a.cb_start + a.cb_size))
		{
			pos = range.i0;
		}

		// css-position-3 §5.4: overflowing explicit alignment moves it back inside
		if(free < 0_px && range.explicit_align && align != 0 && !unsafe)
		{
			pixel_t mb = r.box + m0 + m1;
			if(mb <= a.cb_size)
				pos = std::max(a.cb_start, std::min(pos, a.cb_start + a.cb_size - mb));
			else
				pos = a.cb_start;
		}

		r.pos = pos;
		return r;
	}

	pixel_t render_item::abspos::width_of(pixel_t avail, bool stretch)
	{
		const css_length& el_width = css().get_width();
		pixel_t content;

		if(replaced)
		{
			el->render(0_px, 0_px, cbc, nullptr);
			el->calc_outlines(cb.width);
			return el->m_pos.width + bp_w;
		}
		else if(is_stretch(el_width))
		{
			content = avail - bp_w;
		}
		else if(!el_width.is_predefined())
		{
			content = el_width.calc_percent(cb.width) - el->box_sizing_width();
		}
		else if(stretch && !is_content_keyword(el_width))
		{
			content = avail - bp_w;
		}
		else if(el->computes_intrinsic() && el->vertical_flow() == 0)
		{
			auto s = el->intrinsic(cbc, nullptr);
			el->calc_outlines(cb.width);

			pixel_t a = avail - bp_w;
			if(el_width.is_predefined() && el_width.predef() == width_min_content)
				content = s.box_min;
			else if(el_width.is_predefined() && el_width.predef() == width_max_content)
				content = s.box_max;
			else
				content = std::min(s.box_max, std::max(s.box_min, a));
		}
		else
		{
			pixel_t mb = std::max(avail, 0_px) + el->bx().m_margins.width();
			rendered_width rw = el->render(0_px, 0_px, cbc.new_width(mb), nullptr);

			pixel_t t = std::min(std::max(rw.min_width, el->width()), rw.natural_width);
			if(el_width.is_predefined() && el_width.predef() == width_min_content)
				t = rw.min_width;
			else if(el_width.is_predefined() && el_width.predef() == width_max_content)
				t = rw.natural_width;

			el->calc_outlines(cb.width);
			content = t - el->content_offset_width();
		}

		if(is_stretch(css().get_max_width()))
			content = std::min(content, avail - bp_w);
		else if(limits.max_width.type != containing_block_context::cbc_value_type_none)
		{
			content = std::min(content, limits.max_width.value);
		}

		if(is_stretch(css().get_min_width()))
			content = std::max(content, avail - bp_w);
		else if(limits.min_width.type != containing_block_context::cbc_value_type_none)
		{
			content = std::max(content, limits.min_width.value);
		}

		return std::max(content, 0_px) + bp_w;
	}

	pixel_t render_item::abspos::height_of(pixel_t avail, bool stretch)
	{
		const css_length& el_height = css().get_height();
		pixel_t content;

		if(is_stretch(el_height))
		{
			content = avail - bp_h;
		}
		else if(!el_height.is_predefined())
		{
			content = el_height.calc_percent(cb.height) - el->box_sizing_height();
		}
		else if(stretch && !replaced && !is_content_keyword(el_height))
		{
			content = avail - bp_h;
		}
		else
		{
			content = el->m_pos.height;
		}

		if(is_stretch(css().get_max_height()))
			content = std::min(content, avail - bp_h);
		else if(limits.max_height.type != containing_block_context::cbc_value_type_none)
		{
			content = std::min(content, limits.max_height.value);
		}

		if(is_stretch(css().get_min_height()))
			content = std::max(content, avail - bp_h);
		else if(limits.min_height.type != containing_block_context::cbc_value_type_none)
		{
			content = std::max(content, limits.min_height.value);
		}

		return std::max(content, 0_px) + bp_h;
	}

	void render_item::abspos::resolve_offsets()
	{
		offsets = css().get_offsets();
		resolve_inset(offsets.left, 0, false);
		resolve_inset(offsets.right, 0, true);
		resolve_inset(offsets.top, 1, false);
		resolve_inset(offsets.bottom, 1, true);

		j_self = css().get_justify_self();
		a_self = css().get_flex_align_self();

		keep_x0 = cb.x;
		keep_x1 = cb.x + cb.width;
		keep_y0 = cb.y;
		keep_y1 = cb.y + cb.height;

		center_on_anchor();
		apply_position_area();
	}

	void render_item::abspos::layout(pixel_t content_w, pixel_t content_h)
	{
		if(replaced) return;

		containing_block_context c =
			content_h >= 0_px
				? cbc.new_width_height(content_w + el->box_sizing_width(), content_h + el->box_sizing_height(),
		                               containing_block_context::size_mode_exact_width | containing_block_context::size_mode_used_width |
		                                   containing_block_context::size_mode_exact_height)
				: cbc.new_width(content_w + el->box_sizing_width(),
		                        containing_block_context::size_mode_exact_width | containing_block_context::size_mode_used_width);

		c.percent_base = cb.width;
		el->render(0_px, 0_px, c, nullptr, true);
	}

	void render_item::abspos::solve_axes()
	{
		const css_length& el_height = css().get_height();
		const auto& margins = css().get_margins();

		anchor_axis = 0;
		h = solve({.cb_start = cb.x,
		           .cb_size = cb.width,
		           .start = offsets.left,
		           .end = offsets.right,
		           .static_pos = spot.x,
		           .static_size = spot.w,
		           .static_align = spot.ah,
		           .static_safe = spot.safe_h,
		           .static_end = spot.rtl,
		           .self = j_self,
		           .margin_start = margins.left,
		           .ms = el->bx().m_margins.left,
		           .margin_end = margins.right,
		           .me = el->bx().m_margins.right,
		           .inline_axis = true,
		           .rtl_margins = owner.src_el()->css().get_direction() == direction_rtl});

		const pixel_t content_w = h.box - bp_w;

		// a definite height lays out the content with it, so percentages resolve
		const bool height_set = (!el_height.is_predefined() || is_stretch(el_height)) && !replaced;
		const bool height_stretch = !replaced && el_height.is_predefined() && !is_content_keyword(el_height) &&
		                            !offsets.top.is_predefined() && !offsets.bottom.is_predefined() && align_of(a_self) >= 3;

		if(!height_set && !height_stretch) layout(content_w, -1_px);

		bp_h = el->bx().m_padding.height() + el->bx().m_borders.height();

		anchor_axis = 1;
		v = solve({.cb_start = cb.y,
		           .cb_size = cb.height,
		           .start = offsets.top,
		           .end = offsets.bottom,
		           .static_pos = spot.y,
		           .static_size = spot.h,
		           .static_align = spot.av,
		           .static_safe = spot.safe_v,
		           .static_end = false,
		           .self = a_self,
		           .margin_start = margins.top,
		           .ms = el->bx().m_margins.top,
		           .margin_end = margins.bottom,
		           .me = el->bx().m_margins.bottom,
		           .inline_axis = false,
		           .rtl_margins = false});

		const pixel_t content_h = v.box - bp_h;
		if(height_set || height_stretch || std::fabs((float) (content_h - el->m_pos.height)) > 0.01f) layout(content_w, content_h);

		// the block-axis static position predates the mirroring, so mirror it too
		if(lr_flow && offsets.top.is_predefined() && offsets.bottom.is_predefined())
		{
			auto par_ri = el->parent();

			const pixel_t height = par_ri.get() == &owner ? owner.m_pos.height : par_ri ? par_ri->m_pos.height : owner.m_pos.height;
			v.pos = off_y + height - el->cold_or_empty().static_pos.y - (v.box + v.m_start + v.m_end);
		}

		// position-area defaults to safe: a too-big box stays in the containing block
		auto keep_in = [](axis_result& r, pixel_t start, pixel_t end)
		{
			const pixel_t whole = r.box + r.m_start + r.m_end;
			r.pos = std::max(std::min(r.pos, end - whole), start);
		};

		if(fixed_vp || (!owner.is_root() && owner.css().get_overflow() <= overflow_visible))
		{
			if(area_default_x) keep_in(h, keep_x0, keep_x1);
			if(area_default_y) keep_in(v, keep_y0, keep_y1);
		}

		// a scrollbar may have come or gone since the sizes were taken
		store(content_w + bp_w - el->bx().m_padding.width() - el->bx().m_borders.width(),
		      content_h + bp_h - el->bx().m_padding.height() - el->bx().m_borders.height());
	}

	void render_item::abspos::store(pixel_t content_w, pixel_t content_h)
	{
		el->bxw().m_margins.left = h.m_start;
		el->bxw().m_margins.right = h.m_end;
		el->bxw().m_margins.top = v.m_start;
		el->bxw().m_margins.bottom = v.m_end;

		el->m_pos.width = content_w;
		el->m_pos.height = content_h;
		el->m_pos.x = h.pos + el->content_offset_left();
		el->m_pos.y = v.pos + el->content_offset_top();

		if(lr_flow) el->flip_block_axis();

		const bool held = el_position == element_position_fixed && !fixed_vp;
		if(held)
			el->cold().held = {true, view_port.left(), view_port.top()};
		else if(el->m_cold)
			el->m_cold->held.held = false;

		if(held)
		{
			// fixed box under a transform: add owner's padding box origin in the viewport
			position here = owner.get_placement();
			el->m_pos.x += here.x - owner.bx().m_padding.left - view_port.left();
			el->m_pos.y += here.y - owner.bx().m_padding.top - view_port.top();
		}
		else if(!fixed_vp)
		{
			el->m_pos.x -= off_x;
			el->m_pos.y -= off_y;
			for(auto p = el->parent(); p && p.get() != &owner; p = p->parent())
			{
				// a new box gets its scroll view after this
				if(!p->fx().m_scroll_view && !is_one_of(p->css().get_overflow(), overflow_scroll, overflow_auto, overflow_hidden)) continue;

				el->m_pos.x += p->get_scroll_left();
				el->m_pos.y += p->get_scroll_top();
				p->track_escaped(el);
			}
		}

		if(el->m_cold) el->m_cold->static_pos.pending = false;
	}

	// position-visibility
	void render_item::abspos::update_hidden()
	{
		bool force_hidden = false;
		const int visibility = css().get_position_visibility();
		const auto& anchor_name = css().get_position_anchor();

		if(has_default)
		{
			auto anchor = implicit_anchor ? implicit_anchor : owner.src_el()->get_document()->find_anchor(anchor_name, el->src_el().get());

			if(anchor && (visibility & position_visibility_anchors_visible))
			{
				auto anchor_ri = anchor->get_render_item();
				force_hidden = !anchor_ri || anchor->css().get_visibility() != visibility_visible || owner.anchor_clipped(anchor_ri);
			}

			if(!el->m_anchored)
			{
				el->m_anchored = true;
				owner.src_el()->get_document()->add_anchored(el->src_el());
			}
		}

		if(default_missing && (visibility & position_visibility_anchors_valid)) force_hidden = true;

		if(!force_hidden && (visibility & position_visibility_no_overflow))
		{
			auto inset = [](const css_length& l, pixel_t size)
			{
				return l.is_predefined() ? 0_px : l.calc_percent(size);
			};

			pixel_t left = cb.x + inset(offsets.left, cb.width);
			pixel_t right = cb.x + cb.width - inset(offsets.right, cb.width);
			pixel_t top = cb.y + inset(offsets.top, cb.height);
			pixel_t bottom = cb.y + cb.height - inset(offsets.bottom, cb.height);
			const pixel_t slack = 0.01f;

			force_hidden = h.pos < left - slack || h.pos + h.box + h.m_start + h.m_end > right + slack || v.pos < top - slack ||
			               v.pos + v.box + v.m_start + v.m_end > bottom + slack;
		}

		if(force_hidden != el->m_force_hidden)
		{
			el->m_force_hidden = force_hidden;
			owner.src_el()->get_document()->mark_paint_all();
			owner.src_el()->get_document()->mark_layout_damage_unknown();
		}
	}

	bool render_item::abspos::place()
	{
		find_containing_block();
		if(unchanged()) return false;

		// solved again below; a box that leaves early isn't kept by an old key
		if(el->m_cold) el->m_cold->placed.valid = false;

		s_place_stats[1]++;

		cbc.width = containing_block_context::typed_pixel(cb.width, containing_block_context::cbc_value_type_absolute);
		cbc.render_width = cbc.width;
		cbc.height = containing_block_context::typed_pixel(cb.height, containing_block_context::cbc_value_type_absolute);

		if(el->css().has_calc_size()) el->resolve_calc_size(cbc);
		el->calc_outlines(cb.width);

		replaced = el->src_el()->is_replaced();
		find_static_position();
		const position was = el->m_pos;

		limits = el->calculate_containing_block_context(cbc);
		bp_w = el->bx().m_padding.width() + el->bx().m_borders.width();

		// without position-anchor, the button that showed a popover is its anchor
		if(css().get_position_anchor().empty()) implicit_anchor = owner.src_el()->get_document()->popover_invoker(el->src_el());

		has_default = implicit_anchor || !css().get_position_anchor().empty();

		const calc_expr::anchor_resolver resolver = [this](const calc_expr& e, float& out)
		{
			return resolve_anchor(e, out);
		};

		struct resolver_scope
		{
				explicit resolver_scope(const calc_expr::anchor_resolver* r) { calc_expr::set_anchor_resolver(r); }

				~resolver_scope() { calc_expr::set_anchor_resolver(nullptr); }
		} anchor_scope(&resolver);

		resolve_offsets();
		solve_axes();
		update_hidden();

		// no layout marked it
		if(replaced && !(el->m_pos == was)) el->invalidate_ink();

		key.pos = el->m_pos;
		key.margins = el->bx().m_margins;
		key.fixed_below = el->cold_or_empty().placed.fixed_below;
		el->cold().placed = key;
		return true;
	}
} // namespace yurba::html
