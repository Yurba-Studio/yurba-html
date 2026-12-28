#include "render_block_context.h"

#include "document.h"
#include "types.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
	// What a layout pass found out about a box; without it a deep chain of empty boxes takes quadratic time. A box whose
	// place another one took is asked again.
	struct pass_memo
	{
			uint32_t box = 0; // render_item::serial
			unsigned pass = 0;
			yurba::html::pixel_t cb_width = 0;
			bool floats_before = false;
			bool value = false;
			yurba::html::pixel_t pos = 0;
			yurba::html::pixel_t neg = 0;

			// a pass counts from 1
			bool of(uint32_t serial, unsigned now) const { return box == serial && pass == now && pass != 0; }
	};

	using memo_table = std::array<pass_memo, 512>;
	thread_local memo_table strut_memos;
	thread_local memo_table empty_memos;
	thread_local memo_table floats_memos;

	pass_memo& memo_of(memo_table& table, uint32_t serial)
	{
		return table[serial % table.size()];
	}
} // namespace

// a box that floats can't reach into: it stands beside them or below
static bool avoids_floats(const yurba::html::render_item& box)
{
	const auto& el = box.src_el();
	return el->is_replaced() || el->is_block_formatting_context() || box.css().get_display() == yurba::html::display_table ||
	       el->tag() == yurba::html::_hr_;
}

static bool is_auto_width(const yurba::html::render_item& box)
{
	const auto& width = box.css().get_width();
	return width.is_predefined() && width.predef() == yurba::html::width_auto && box.src_el()->tag() != yurba::html::_button_;
}

// a guess before layout, the layout corrects it: does the box have room beside the floats before it
static bool may_fit_beside_floats(const yurba::html::render_item& box, yurba::html::pixel_t width)
{
	if(box.css().get_display() == yurba::html::display_table) return false;
	if(is_auto_width(box)) return true;

	const auto& own = box.css().get_width();
	return !own.is_predefined() && own.calc_percent(width) * 2 <= width;
}

static bool starts_with_word(const yurba::html::render_item& box)
{
	const auto& children = box.children();
	if(!box.has_lines() || children.empty()) return false;

	const auto& first = *children.front();
	return first.src_el()->is_text() && !first.is_white_space() && first.css().get_display() != yurba::html::display_none;
}

static bool floats_inside(const std::shared_ptr<yurba::html::render_item>& el)
{
	using namespace yurba::html;

	const unsigned pass = el->src_el()->get_document()->layout_pass();

	const auto& memo = memo_of(floats_memos, el->serial());
	if(memo.of(el->serial(), pass)) return memo.value;

	bool ret = false;
	for(const auto& ch : el->children())
	{
		const auto& c = ch->src_el()->css();
		if(c.get_float() != float_none)
		{
			ret = true;
			break;
		}

		if(c.get_display() == display_none || c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
		{
			continue;
		}

		if(floats_inside(ch))
		{
			ret = true;
			break;
		}
	}

	memo_of(floats_memos, el->serial()) = {.box = el->serial(), .pass = pass, .value = ret};
	return ret;
}

struct yurba::html::render_item_block_context::block_flow
{
		render_item_block_context& box;
		const containing_block_context& self_size;
		formatting_context* fmt_ctx;
		const containing_block_context kids;
		const bool top_adj;

		rendered_width ret_width;
		pixel_t cursor = 0_px; // bottom border edge of the last in-flow box with content
		margin_strut strut;    // margins after it, not yet collapsed into a position
		margin_strut own_top;
		bool at_top = true; // only empty boxes so far

		// pending margins after an empty cleared box; they don't collapse with this box's bottom margin
		bool strut_cleared = false;
		bool floats_at_top = top_adj && box.fx().m_floats_before;
		const bool clamped = in_line_clamp(box); // the layouts inside are not kept (in_flow_cacheable)

		struct child
		{
				const std::shared_ptr<render_item>& el;
				pixel_t child_x = 0_px;
				pixel_t child_width;
				// a spanner's margins don't collapse with the columns around it
				bool spanner = false;
				margin_strut el_top;
				margin_strut joined;        // the pending margins and el_top
				bool beside_floats = false; // its margin joins the parent's only if it fits beside the floats before it
				pixel_t border_top = 0_px;
				bool cleared = false;
				rendered_width rw;
				pixel_t child_top = 0_px;
				bool again = false; // its top margin was not the predicted one
		};

		static bool in_line_clamp(const render_item& box);

		pixel_t flow_top() const { return at_top && top_adj ? cursor : cursor + strut.sum(); }

		pixel_t static_left(const render_item& el) const;

		void find_top(child& c);
		void render(child& c);
		pixel_t least_width(const child& c) const;
		void render_fit_content(child& c);
		void place_beside_floats(child& c);
		void advance(child& c);
		// a child that is as the last pass left it
		bool add_kept(const std::shared_ptr<render_item>& el);
		void keep(const child& c) const;
		void add(const std::shared_ptr<render_item>& el);
		void add_checked(const std::shared_ptr<render_item>& el, FILE* out);
};

bool yurba::html::render_item_block_context::block_flow::in_line_clamp(const render_item& box)
{
	if(box.css().get_line_clamp() != 0) return true;
	if(box.src_el()->is_block_formatting_context()) return false;

	const render_item* par = box.parent_ptr();
	return par && in_line_clamp(*par);
}

// an inline-level box stands where a line of its own would start
yurba::html::pixel_t yurba::html::render_item_block_context::block_flow::static_left(const render_item& el) const
{
	if(!el.css().is_inline_origin()) return 0_px;

	empty_line room{.right = self_size.render_width};
	if(fmt_ctx && fmt_ctx->has_floats()) fmt_ctx->get_line_left_right(flow_top(), self_size.render_width, room.left, room.right);

	return box.empty_line_start(room, self_size);
}

void yurba::html::render_item_block_context::block_flow::find_top(child& c)
{
	const auto& el = c.el;

	c.spanner = box.fx().m_span_width > 0_px && is_column_spanner(*el);
	if(c.spanner) c.child_width = box.fx().m_span_width;

	el->fx_set(&flow_part::m_floats_before, at_top && top_adj && floats_at_top);

	c.el_top = el->top_strut(self_size.width);
	c.joined = strut;
	c.joined.add(c.el_top);

	c.beside_floats = at_top && top_adj && floats_at_top && avoids_floats(*el);
	c.border_top = at_top && top_adj ? cursor : cursor + c.joined.sum();
	if(c.spanner)
	{
		c.border_top = cursor + strut.sum() + c.el_top.sum();
		c.joined = c.el_top;
	}

	if(el->src_el()->css().get_clear() != clear_none)
	{
		pixel_t below = fmt_ctx->get_cleared_top(el, c.border_top);
		if(below > c.border_top)
		{
			// an empty box gets clearance only if its hypothetical position, without its bottom margin, is above the floats
			bool empty = el->predict_empty(self_size.width);
			margin_strut through = strut;
			if(empty) through.add(el->through_strut(self_size.width, false));

			pixel_t hypothetical = at_top && top_adj ? cursor : cursor + through.sum();
			if(!empty || hypothetical < below)
			{
				c.border_top = std::max(below, cursor + strut.sum());
				c.cleared = true;
			}
		}
	}
}

// the narrowest room beside floats that takes it
yurba::html::pixel_t yurba::html::render_item_block_context::block_flow::least_width(const child& c) const
{
	const auto& el = c.el;
	const auto& style = el->css();
	const auto& width = style.get_width();

	if(style.get_display() == display_table) return width.is_predefined() ? c.rw.min_width : std::max(c.rw.min_width, el->width());
	if(el->src_el()->is_replaced() || !width.is_predefined()) return c.rw.min_width;
	if(!is_auto_width(*el) && style.get_overflow() <= overflow_visible) return c.rw.min_width;

	// it takes the width there is, and its content may overflow
	pixel_t least = 0_px;
	const auto& min_width = style.get_min_width();
	if(!min_width.is_predefined()) least = std::max(0_px, min_width.calc_percent(self_size.width) - el->box_sizing_width());

	return least + el->content_offset_width();
}

void yurba::html::render_item_block_context::block_flow::render(child& c)
{
	const auto& el = c.el;

	pixel_t predicted = c.el_top.sum();
	c.rw = el->render(c.child_x, c.border_top - predicted, kids.new_width(c.child_width), fmt_ctx);

	if(el->get_margins().top != predicted)
	{
		c.again = true;
		pixel_t actual = el->get_margins().top;
		c.el_top = margin_strut();
		c.el_top.add(actual);
		c.joined = strut;
		c.joined.add(c.el_top);
		if(!c.cleared) c.border_top = at_top && top_adj ? cursor : cursor + c.joined.sum();
		if(c.spanner) c.border_top = cursor + strut.sum() + actual;

		// or its floats would be there twice
		fmt_ctx->drop_floats_in(*el);
		c.rw = el->render(c.child_x, c.border_top - actual, kids.new_width(c.child_width), fmt_ctx);
	}

	if(c.beside_floats && !c.cleared)
	{
		pixel_t ln_left = 0_px;
		pixel_t ln_right = self_size.render_width;
		fmt_ctx->get_line_left_right(cursor, self_size.render_width, ln_left, ln_right);

		if(least_width(c) > ln_right - ln_left)
		{
			c.cleared = true;
			c.border_top = std::max(cursor, fmt_ctx->get_floats_height());
			c.rw = el->render(c.child_x, c.border_top - el->get_margins().top, kids.new_width(c.child_width), fmt_ctx);
		}
	}
}

// a table, a button and a width keyword: laid out again at the width of the content
void yurba::html::render_item_block_context::block_flow::render_fit_content(child& c)
{
	const auto& el = c.el;

	const css_length& el_width = el->css().get_width();
	bool content_size = render_item::is_content_keyword(el_width) && !el->width_keyword_resolved();

	// a button's auto width is fit-content even in block flow
	if(el_width.is_predefined() && el_width.predef() == width_auto && el->src_el()->tag() == _button_)
	{
		content_size = true;
	}

	if((el->css().get_display() == display_table && el_width.is_predefined() && !is_stretch(el_width)) || content_size)
	{
		// measured: a grid reports its max-content width only when measured
		bool keyword = el_width.is_predefined() && (el_width.predef() == width_max_content || el_width.predef() == width_min_content);
		rendered_width cw = c.rw;
		if(keyword)
		{
			cw = el->measure(c.child_x, c.child_top, kids.new_width(c.child_width, containing_block_context::size_mode_content), fmt_ctx);
		}

		pixel_t w = el_width.is_predefined() && el_width.predef() == width_min_content ? cw.min_width : cw.natural_width;
		if(w < c.child_width || keyword)
		{
			el->render(c.child_x, c.child_top, kids.new_width(w), fmt_ctx);
		}
	}
}

void yurba::html::render_item_block_context::block_flow::place_beside_floats(child& c)
{
	const auto& el = c.el;

	formatting_context::el_position el_pos;
	el_pos.el_pos = el->pos();
	el_pos.el_pos += el->get_margins();
	el_pos.el_pos += el->get_paddings();
	el_pos.el_pos += el->get_borders();
	el_pos.el_pos.width = least_width(c);
	el_pos.container_width = self_size.render_width;
	el_pos.el_margins = el->get_margins();

	auto new_pos = fmt_ctx->place_to_left(el_pos);
	if(new_pos.found)
	{
		c.child_top = new_pos.top;
		el->pos().x = new_pos.left + el->content_offset_left();
		el->pos().y = c.child_top + el->content_offset_top();
		c.border_top = c.child_top + el->get_margins().top;
		if(new_pos.new_line) c.cleared = true;
	}

	if(new_pos.width != self_size.render_width && el->css().get_width().is_predefined())
	{
		c.rw = el->render(new_pos.left, new_pos.top, kids.new_width(new_pos.width), fmt_ctx);
	}

	c.rw.natural_width = self_size.render_width.value - new_pos.width + c.rw.natural_width;
}

void yurba::html::render_item_block_context::block_flow::advance(child& c)
{
	const auto& el = c.el;

	if(c.spanner)
	{
		at_top = false;
		cursor = c.border_top + el->pos().height + el->get_paddings().height() + el->get_borders().height() + el->get_margins().bottom;
		strut = margin_strut();
		strut_cleared = false;
	}
	else if(el->fx().m_collapsed_through && c.cleared)
	{
		// the next margins stay inside this box; its own go on from the place its top margin was taken off
		at_top = false;
		cursor = c.border_top - c.el_top.sum();
		strut = c.el_top;
		strut.add(el->fx().m_bottom_strut);
		strut_cleared = true;
	}
	else if(el->fx().m_collapsed_through)
	{
		if(at_top && top_adj)
		{
			own_top.add(c.el_top);
			own_top.add(el->fx().m_bottom_strut);
			if(floats_inside(el)) floats_at_top = true;
		}
		else
		{
			strut = c.joined;
			strut.add(el->fx().m_bottom_strut);
		}
	}
	else
	{
		if(at_top && top_adj && !c.cleared) own_top.add(c.el_top);
		at_top = false;
		cursor = c.border_top + el->pos().height + el->get_paddings().height() + el->get_borders().height();
		strut = el->fx().m_bottom_strut;
		strut_cleared = false;
	}
}

bool yurba::html::render_item_block_context::block_flow::add_kept(const std::shared_ptr<render_item>& el)
{
	const auto& style = el->css();
	if(clamped || box.fx().m_span_width > 0_px || style.get_clear() != clear_none) return false;
	if(!is_one_of(style.get_position(), element_position_static, element_position_relative)) return false;

	const bool floats_before = at_top && top_adj && floats_at_top;
	child c{el, 0_px, self_size.render_width};
	if(!el->kept_flow(c.el_top, self_size.width, floats_before)) return false;

	c.joined = strut;
	c.joined.add(c.el_top);
	c.border_top = at_top && top_adj ? cursor : cursor + c.joined.sum();
	c.child_top = c.border_top - c.el_top.sum();

	if(!el->place_kept(c.child_x, c.child_top, kids.new_width(c.child_width), kids, *fmt_ctx, c.rw)) return false;

	el->fx_set(&flow_part::m_floats_before, floats_before);
	ret_width.merge(c.rw);
	advance(c);
	return true;
}

// Only what add_kept does again: a child laid out once, with nothing to clear, no floats to sit beside and no width of its
// content's. A change of any of this makes the child dirty.
void yurba::html::render_item_block_context::block_flow::keep(const child& c) const
{
	const auto& el = c.el;
	const auto& style = el->css();

	if(clamped || c.spanner || c.again || style.get_clear() != clear_none || style.has_calc_size()) return;
	if(!is_one_of(style.get_position(), element_position_static, element_position_relative)) return;
	if(!is_one_of(style.get_display(), display_block, display_list_item) || el->src_el()->tag() == _button_) return;
	if(render_item::is_content_keyword(style.get_width())) return;
	if(avoids_floats(*el)) return;

	el->keep_flow(c.el_top, self_size.width, el->fx().m_floats_before);
}

void yurba::html::render_item_block_context::block_flow::add_checked(const std::shared_ptr<render_item>& el, FILE* out)
{
	block_flow kept(*this);
	const bool done = kept.add_kept(el);
	const position pos = el->pos();
	const margins m = el->get_margins();

	add(el);
	if(!done) return;

	static size_t checked = 0;
	static size_t differ = 0;
	checked++;

	const position& now = el->pos();
	const bool same_flow = kept.cursor == cursor && kept.strut == strut && kept.own_top == own_top && kept.at_top == at_top &&
	                       kept.strut_cleared == strut_cleared && kept.floats_at_top == floats_at_top &&
	                       kept.ret_width.natural_width == ret_width.natural_width && kept.ret_width.min_width == ret_width.min_width;
	const bool same_box = pos == now && m == el->get_margins();

	if(!same_flow || !same_box)
	{
		differ++;
		fprintf(out, "DIFFERS <%s> %s kept %.2f,%.2f %.2fx%.2f laid out %.2f,%.2f %.2fx%.2f\n", el->src_el()->get_tagName(),
		        same_flow ? "box" : "flow", (float) pos.x, (float) pos.y, (float) pos.width, (float) pos.height, (float) now.x,
		        (float) now.y, (float) now.width, (float) now.height);
	}

	if(!same_flow || !same_box || checked % 1000 == 0)
	{
		fprintf(out, "checked %zu, differ %zu\n", checked, differ);
		fflush(out);
	}
}

void yurba::html::render_item_block_context::block_flow::add(const std::shared_ptr<render_item>& el)
{
	child c{el, 0_px, self_size.render_width};
	find_top(c);
	render(c);

	c.child_top = c.border_top - el->get_margins().top;
	render_fit_content(c);

	if(avoids_floats(*el)) place_beside_floats(c);

	pixel_t auto_margin = el->calc_auto_margins(c.child_width);
	if(auto_margin != 0_px)
	{
		el->pos().x += auto_margin;
	}

	ret_width.merge(c.rw);

	advance(c);
	keep(c);

	if(el->src_el()->css().get_position() == element_position_relative)
	{
		el->apply_relative_shift(kids);
	}
}

// block flow with margin collapsing, CSS 2.2 §8.3.1; top margins are found beforehand by top_strut
yurba::html::rendered_width yurba::html::render_item_block_context::_render_content(pixel_t /*x*/, pixel_t /*y*/, bool second_pass,
                                                                                    const containing_block_context& self_size,
                                                                                    formatting_context* fmt_ctx)
{
	block_flow s{*this, self_size, fmt_ctx, children_cb(self_size), margins_adjoin_children(true)};
	s.own_top.add(fx().m_own_margin_top);

	static const char* mode = getenv("YURBA_HTML_KEPT_FLOW");
	static const bool off = mode && strcmp(mode, "0") == 0;
	static FILE* check = mode && !off ? fopen(mode, "a") : nullptr;

	for(const auto& el : m_children)
	{
		auto el_position = el->src_el()->css().get_position();

		if(second_pass && (el_position == element_position_absolute || el_position == element_position_fixed))
		{
			el->set_static_position(s.static_left(*el), s.flow_top());
			continue;
		}

		if(el->src_el()->css().get_float() != float_none)
		{
			if(s.at_top) s.floats_at_top = true;

			auto rw = place_float(el, s.flow_top(), s.kids, fmt_ctx);
			s.ret_width.merge(rw);
			continue;
		}

		if(el->src_el()->css().get_display() == display_none) continue;

		if(el_position == element_position_absolute || el_position == element_position_fixed)
		{
			el->defer_static_render(s.static_left(*el), s.flow_top(), self_size);
			continue;
		}

		if(check)
			s.add_checked(el, check);
		else if(off || !s.add_kept(el))
			s.add(el);
	}

	if(s.top_adj)
	{
		bxw().m_margins.top = s.own_top.sum();

		// a wrong guess isn't repeated in this pass
		auto& memo = memo_of(strut_memos, serial());
		if(memo.of(serial(), src_el()->get_document()->layout_pass()) && memo.floats_before == fx().m_floats_before)
		{
			memo.pos = s.own_top.pos;
			memo.neg = s.own_top.neg;
		}
	}

	margin_strut own_bottom;
	own_bottom.add(bx().m_margins.bottom);

	const bool bottom_adj = margins_adjoin_children(false, &self_size) && !s.strut_cleared;

	// an anonymous box has its parent's height only for its content's percentages
	if(self_size.height.type != containing_block_context::cbc_value_type_auto && self_size.height.value > 0_px && !src_el()->is_anonymous())
	{
		m_pos.height = self_size.height;
		fx_set(&flow_part::m_bottom_strut, own_bottom);
	}
	else if(s.at_top && s.top_adj && bottom_adj &&
	        (self_size.min_height.type == containing_block_context::cbc_value_type_none || self_size.min_height.value <= 0_px))
	{
		m_pos.height = 0_px;
		fxw().m_collapsed_through = true;
		fxw().m_bottom_strut = s.own_top;
		fxw().m_bottom_strut.add(own_bottom);
		fxw().m_bottom_strut.add(s.strut);
	}
	else if(bottom_adj)
	{
		m_pos.height = s.cursor;

		// matches Chrome: with a height of its own, or one that min-height or max-height changed, children's margins end inside
		const auto none = containing_block_context::cbc_value_type_none;
		const bool sized = (self_size.height.type != containing_block_context::cbc_value_type_auto && !src_el()->is_anonymous()) ||
		                   (self_size.min_height.type != none && self_size.min_height.value > s.cursor) ||
		                   (self_size.max_height.type != none && self_size.max_height.value < s.cursor);
		if(!sized) own_bottom.add(s.strut);

		fx_set(&flow_part::m_bottom_strut, own_bottom);
		bxw().m_margins.bottom = fx().m_bottom_strut.sum();
	}
	else
	{
		m_pos.height = std::max(0_px, s.cursor + s.strut.sum());
		fx_set(&flow_part::m_bottom_strut, own_bottom);
	}

	return s.ret_width;
}

static bool known_strut(const yurba::html::render_item& box, yurba::html::pixel_t cb_width, yurba::html::render_item::margin_strut& s)
{
	const auto& memo = memo_of(strut_memos, box.serial());
	if(!memo.of(box.serial(), box.src_el()->get_document()->layout_pass()) || memo.cb_width != cb_width ||
	   memo.floats_before != box.fx().m_floats_before)
	{
		return false;
	}

	s.pos = memo.pos;
	s.neg = memo.neg;
	return true;
}

// the outlines are only up to date when the strut wasn't known; a layout computes them itself
yurba::html::render_item::margin_strut yurba::html::render_item_block_context::top_strut(pixel_t cb_width)
{
	margin_strut s;
	if(known_strut(*this, cb_width, s)) return s;

	calc_outlines(cb_width);
	return adjoined_top(cb_width);
}

// own top margin plus the first children's top margins that collapse with it
yurba::html::render_item::margin_strut yurba::html::render_item_block_context::adjoined_top(pixel_t cb_width)
{
	margin_strut s;
	if(known_strut(*this, cb_width, s)) return s;

	s = adjoined_top_uncached(cb_width);
	memo_of(strut_memos, serial()) = {.box = serial(),
	                                  .pass = src_el()->get_document()->layout_pass(),
	                                  .cb_width = cb_width,
	                                  .floats_before = fx().m_floats_before,
	                                  .pos = s.pos,
	                                  .neg = s.neg};
	return s;
}

yurba::html::render_item::margin_strut yurba::html::render_item_block_context::adjoined_top_uncached(pixel_t cb_width)
{
	margin_strut s;
	s.add(bx().m_margins.top);
	if(!margins_adjoin_children(true)) return s;

	pixel_t cw = cb_width - content_offset_width();
	const auto& w = css().get_width();
	if(!w.is_predefined()) cw = w.calc_percent(cb_width) - box_sizing_width();

	bool floats = fx().m_floats_before;
	for(const auto& el : m_children)
	{
		const auto& c = el->src_el()->css();
		if(c.get_float() != float_none)
		{
			floats = true;
			continue;
		}

		if(c.get_display() == display_none || c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
		{
			continue;
		}

		if(floats && (c.get_clear() != clear_none || (avoids_floats(*el) && !may_fit_beside_floats(*el, cw)))) break;

		el->fx_set(&flow_part::m_floats_before, floats);
		s.add(el->top_strut(cw));
		if(starts_with_word(*el) || !el->predict_empty(cw)) break;

		if(floats_inside(el)) floats = true;
	}

	return s;
}

bool yurba::html::render_item_block_context::predict_empty(pixel_t cb_width)
{
	const unsigned pass = src_el()->get_document()->layout_pass();
	const auto& memo = memo_of(empty_memos, serial());
	if(memo.of(serial(), pass) && memo.cb_width == cb_width)
	{
		calc_outlines(cb_width);
		return memo.value;
	}

	const bool ret = predict_empty_uncached(cb_width);
	memo_of(empty_memos, serial()) = {.box = serial(), .pass = pass, .cb_width = cb_width, .value = ret};
	return ret;
}

bool yurba::html::render_item_block_context::predict_empty_uncached(pixel_t cb_width)
{
	calc_outlines(cb_width);
	if(!margins_adjoin_children(true) || !margins_adjoin_children(false)) return false;

	const auto& mh = css().get_min_height();
	if(!mh.is_predefined() && mh.val() != 0) return false;

	pixel_t cw = is_content_keyword(css().get_width()) ? 0_px : cb_width - content_offset_width();

	for(const auto& el : m_children)
	{
		const auto& c = el->src_el()->css();
		if(c.get_float() != float_none || c.get_display() == display_none || c.get_position() == element_position_absolute ||
		   c.get_position() == element_position_fixed)
		{
			continue;
		}

		if(!el->predict_empty(cw)) return false;
	}

	return true;
}

bool yurba::html::render_item_block_context::line_baseline(bool last, pixel_t& bl)
{
	// the legend stands in the border, its text is no line of the box
	const auto legend = legend_box();
	auto check = [&](const std::shared_ptr<render_item>& item)
	{
		const auto& c = item->css();
		if(item == legend || c.get_display() == display_none || c.get_float() != float_none ||
		   c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
		{
			return false;
		}

		pixel_t child = 0_px;
		if(!item->line_baseline(last, child)) return false;

		bl = content_offset_top() + item->top() + child;
		return true;
	};

	if(last)
	{
		for(auto it = m_children.rbegin(); it != m_children.rend(); ++it)
		{
			if(check(*it)) return true;
		}
	}
	else
	{
		for(const auto& item : m_children)
		{
			if(check(item)) return true;
		}
	}

	return false;
}

void yurba::html::render_item_block_context::apply_vertical_align()
{
	const int va = src_el()->css().get_vertical_align();
	if(va != va_middle && va != va_bottom) return;

	// out of flow boxes aren't part of the content's height, but their static position moves with it (as in Chrome)
	auto in_flow = [](const std::shared_ptr<render_item>& child)
	{
		const auto pos = child->src_el()->css().get_position();
		return pos != element_position_absolute && pos != element_position_fixed;
	};

	// children kept from the last layout are still moved by its shift: where the first starts, so this can run again
	bool any = false;
	pixel_t start = 0_px;
	pixel_t end = 0_px;
	for(const auto& child : m_children)
	{
		if(!in_flow(child)) continue;

		start = any ? std::min(start, child->top()) : child->top();
		end = any ? std::max(end, child->bottom()) : child->bottom();
		any = true;
	}

	if(!any) return;

	const pixel_t moved = std::max(start, 0_px);
	const pixel_t content = end - moved;
	if(content <= 0_px) return;

	const pixel_t room = std::max(m_pos.height - content, 0_px);
	const pixel_t add = (va == va_middle ? room / 2 : room) - moved;
	if(add == 0_px) return;

	for(auto& child : m_children)
	{
		if(in_flow(child))
			child->pos().y += add;
		else
			child->shift_static_position(add);
	}
}

yurba::html::pixel_t yurba::html::render_item_block_context::get_first_baseline()
{
	pixel_t bl;
	if(line_baseline(false, bl)) return bl;
	return height() - margin_bottom();
}

yurba::html::pixel_t yurba::html::render_item_block_context::get_last_baseline()
{
	pixel_t bl;
	if(!baseline_is_bottom_edge() && line_baseline(true, bl)) return bl;
	return height() - margin_bottom();
}

// floats on a line sit side by side; a new BFC sits beside the floats before it
void yurba::html::render_item_block_context::compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx,
                                                               pixel_t& min_content, pixel_t& max_content, pixel_t& content_min)
{
	// YURBA_HTML_INTRINSIC_BLOCK=0 always measures by layout
	static const bool off = []
	{
		const char* v = getenv("YURBA_HTML_INTRINSIC_BLOCK");
		return v && *v == '0';
	}();

	if(off || css().get_writing_mode() != writing_mode_horizontal_tb || vertical_flow() != 0 || fx().m_in_vertical || css().is_multicol())
	{
		render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
		return;
	}

	calc_outlines(cb.render_width);

	containing_block_context inner = calculate_containing_block_context(cb).new_width(0_px, containing_block_context::size_mode_content);
	inner.intrinsic = true; // cyclic percentages act as auto
	inner.width = 0_px;
	inner.render_width = 0_px;

	pixel_t min_w = 0_px;
	pixel_t max_w = 0_px;
	pixel_t floats = 0_px;
	for(const auto& child : m_children)
	{
		const auto& c = child->src_el()->css();
		if(c.get_display() == display_none || c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
		{
			continue;
		}

		auto s = child->intrinsic(inner, fmt_ctx);

		if(const char* t = yurba::html::render_item::intrinsic_trace())
		{
			std::string p = intrinsic_path(src_el());
			if(t[0] == '/' && p.size() >= strlen(t) && p.compare(p.size() - strlen(t), strlen(t), t) == 0)
			{
				fprintf(stderr, "INTRINSIC-BLOCK child %s display %d float %d min %.2f max %.2f\n", intrinsic_path(child->src_el()).c_str(),
				        (int) c.get_display(), (int) c.get_float(), (float) s.min_content, (float) s.max_content);
			}
		}

		min_w = std::max(min_w, s.min_content);

		if(c.get_clear() != clear_none)
		{
			max_w = std::max(max_w, floats);
			floats = 0_px;
		}

		if(c.get_float() != float_none)
		{
			floats += s.max_content;
			continue;
		}

		pixel_t w = s.max_content;
		if(child->src_el()->is_block_formatting_context()) w += floats;
		max_w = std::max({max_w, floats, w});
	}

	max_w = std::max(max_w, floats);
	finish_intrinsic(min_w, max_w, min_content, max_content, content_min);
}

yurba::html::render_item::margin_strut yurba::html::render_item_block_context::through_strut(pixel_t cb_width, bool own_bottom)
{
	margin_strut s = render_item::through_strut(cb_width, own_bottom);
	pixel_t cw = is_content_keyword(css().get_width()) ? 0_px : cb_width - content_offset_width();

	for(const auto& el : m_children)
	{
		const auto& c = el->src_el()->css();
		if(c.get_float() != float_none || c.get_display() == display_none || c.get_position() == element_position_absolute ||
		   c.get_position() == element_position_fixed)
		{
			continue;
		}

		s.add(el->through_strut(cw));
	}

	return s;
}
