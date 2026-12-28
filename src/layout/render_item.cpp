#include <chrono>
#include "render_item.h"
#include "render_inline.h"
#include "render_inline_context.h"
#include "line_box.h"
#include "html_tag.h"
#include "document.h"
#include "document_container.h"
#include "types.h"
#include <algorithm>
#include <cmath>

const yurba::html::render_item::flow_part& yurba::html::render_item::empty_flow()
{
	static const flow_part defaults;
	return defaults;
}

const yurba::html::render_item::box_part& yurba::html::render_item::empty_box()
{
	static const box_part defaults;
	return defaults;
}

yurba::html::render_item::render_item(std::shared_ptr<element> _src_el) : m_element(std::move(_src_el))
{
	s_created.fetch_add(1, std::memory_order_relaxed);
	m_made_display = (int8_t) m_element->css().get_display();
	m_fieldset = m_element->tag() == _fieldset_;
	init_outlines();
}

void yurba::html::render_item::init_outlines()
{
	calc_outlines(0_px);
}

yurba::html::transform_matrix yurba::html::render_item::vertical_matrix(pixel_t x, pixel_t y) const
{
	double cx = (double) (float) (x + m_pos.x);
	double cy = (double) (float) (y + m_pos.y);

	if(fx().m_vertical > 0)
	{
		return transform_matrix::translate(cx + (float) fx().m_vlog_height, cy) * transform_matrix::rotate(3.14159265358979 / 2) *
		       transform_matrix::translate(-cx, -cy);
	}

	return transform_matrix::translate(cx, cy + (float) fx().m_vlog_width) * transform_matrix::rotate(-3.14159265358979 / 2) *
	       transform_matrix::translate(-cx, -cy);
}

void yurba::html::render_item::flip_block_axis()
{
	const bool inline_box = dynamic_cast<render_item_inline*>(this) != nullptr;
	if(!inline_box)
	{
		if(fx().m_block_flipped) return; // laid out before and not since: already mirrored

		fxw().m_block_flipped = true;
		const pixel_t height = m_pos.height;

		if(auto* ic = dynamic_cast<render_item_inline_context*>(this))
		{
			for(const auto& lb : ic->line_boxes())
				lb->y_shift(height - lb->top() - lb->bottom());
		}

		for(const auto& child : m_children)
		{
			const auto& c = child->src_el()->css();
			if(is_one_of(c.get_position(), element_position_absolute, element_position_fixed)) continue;

			if(dynamic_cast<render_item_inline*>(child.get()) ||
			   (c.get_float() == float_none &&
			    is_one_of(c.get_display(), display_inline_block, display_inline_flex, display_inline_grid, display_inline_table) &&
			    dynamic_cast<render_item_inline_context*>(this)))
			{
				continue;
			}

			const pixel_t top = child->pos().y - child->content_offset_top();
			child->pos().y = height - top - child->height() + child->content_offset_top();
		}
	}

	for(const auto& child : m_children)
	{
		if(child->src_el()->is_text()) continue;

		child->flip_block_axis();
	}
}

int yurba::html::render_item::vertical_flow() const
{
	const auto& c = src_el()->css();
	int dir = c.vertical_direction();

	if(!dir || src_el()->is_root() || src_el()->is_replaced() || src_el()->is_text()) return 0;

	if(!is_one_of(c.get_display(), display_block, display_inline_block, display_flex, display_inline_flex, display_grid,
	              display_inline_grid, display_list_item, display_table_cell, display_flow_root))
	{
		return 0;
	}

	auto p = src_el()->parent();
	return p && p->css().vertical_direction() == dir ? 0 : dir;
}

yurba::html::rendered_width yurba::html::render_item::render(pixel_t x, pixel_t y, const containing_block_context& containing_block_size,
                                                             formatting_context* fmt_ctx, bool second_pass)
{
	if(css().has_calc_size() && !fx().m_calc_size_busy && calc_size_stale(containing_block_size))
	{
		resolve_calc_size(containing_block_size);

		// The parent gave an auto width as exact; now it's the used one.
		containing_block_context cb = containing_block_size;
		if(!(css().calc_size(0).is_calc_size())) return render_calc_sized(x, y, cb, fmt_ctx, second_pass);

		cb.size_mode &= ~(containing_block_context::size_mode_exact_width | containing_block_context::size_mode_used_width);
		return render_calc_sized(x, y, cb, fmt_ctx, second_pass);
	}

	// a layout restored from the cache isn't layout damage
	const bool dmg_was_dirty = m_dmg_dirty;
	invalidate_ink();

	// a vertical box in a horizontal flow is laid out with its axes swapped
	const int vdir = fx().m_in_vertical ? 0 : vertical_flow();
	if(vdir) return render_vertical(x, y, containing_block_size, fmt_ctx, second_pass, vdir);

	if(!fx().m_in_vertical) fx_set(&flow_part::m_vertical, 0);

	if(s_size_only) note_moved();

	const pixel_t outline_base =
		containing_block_size.percent_base >= 0_px ? containing_block_size.percent_base : static_cast<pixel_t>(containing_block_size.width);

	// the constructor had no parent to tell the box from the root, which has no scrollbars of its own
	if(css().overflow_y() == overflow_auto && cold_or_empty().layout.generation < 0) calc_outlines(outline_base);

	if(fx().m_sb_v_auto && fx().m_sb_pass == 0) start_scrollbar(containing_block_size);

	calc_outlines(outline_base);

	m_pos.clear();
	m_pos.move_to(x, y);

	fx_set(&flow_part::m_own_margin_top, bx().m_margins.top);

	if(css().get_position() == element_position_sticky) src_el()->get_document()->add_sticky(shared_from_this());

	fx_set(&flow_part::m_collapsed_through, false);
	{
		margin_strut own_bottom;
		own_bottom.add(bx().m_margins.bottom);
		fx_set(&flow_part::m_bottom_strut, own_bottom);
	}

	if(margins_adjoin_children(true))
	{
		bxw().m_margins.top = adjoined_top(containing_block_size.percent_base >= 0_px ? containing_block_size.percent_base
		                                                                              : static_cast<pixel_t>(containing_block_size.width))
		                          .sum();
	}

	pixel_t content_left = content_offset_left();
	pixel_t content_top = content_offset_top();

	m_pos.x += content_left;
	m_pos.y += content_top;

	if(src_el()->is_block_formatting_context() || (fmt_ctx == nullptr))
	{
		return render_own_context(x, y, containing_block_size, fmt_ctx, second_pass, dmg_was_dirty);
	}

	// an in-flow block untouched by floats keeps its layout too
	const bool in_flow_cache = in_flow_cacheable();
	const bool float_free = in_flow_cache && fmt_ctx->get_floats_height() <= y;
	if(float_free && m_cold && m_cold->layout.float_free && (!m_inside_moved || s_size_only) &&
	   restore_layout(m_cold->layout, x, y, containing_block_size, second_pass))
	{
		if(layout_log_on())
		{
			char why[96];
			snprintf(why, sizeof(why), "in-flow restored floats %.1f top %.1f+%.1f", (float) fmt_ctx->get_floats_height(),
			         (float) fmt_ctx->current_top(), (float) y);
			log_layout_time(0, why);
		}

		if(!dmg_was_dirty) m_dmg_dirty = false;
		m_moved = m_inside_moved;
		return m_cold->layout.ret;
	}

	if(float_free && s_size_only)
	{
		if(const auto* c = restore_measured(x, y, containing_block_size, second_pass, true)) return c->ret;
	}

	m_inside_moved = true;
	const int float_adds = fmt_ctx->float_adds();

	fmt_ctx->push_position(x + content_left, y + content_top);
	fx_set(&flow_part::m_block_flipped, false);
	auto ret = _render(x, y, containing_block_size, fmt_ctx, second_pass);
	fmt_ctx->pop_position(x + content_left, y + content_top);

	if(css().get_contain() & (contain_size | contain_inline_size))
		apply_size_containment(ret, containing_block_size);
	else if(css().cis_auto_width() || css().cis_auto_height())
		remember_size(containing_block_size);

	check_collapsed_through();
	m_layout_dirty = false;
	note_laid_out();

	if(in_flow_cache)
	{
		auto& lc = cold().layout;
		lc.float_free = float_free && fmt_ctx->float_adds() == float_adds;
		store_layout(lc, x, y, containing_block_size, ret, second_pass);
		if(lc.float_free && s_size_only) keep_measured(lc);
	}

	return ret;
}

yurba::html::rendered_width yurba::html::render_item::render_vertical(pixel_t x, pixel_t y,
                                                                      const containing_block_context& containing_block_size,
                                                                      formatting_context* fmt_ctx, bool second_pass, int vdir)
{
	auto& c = src_el()->css_w();

	position vp;
	src_el()->get_document()->container()->get_viewport(vp);

	pixel_t avail =
		containing_block_size.height.type == containing_block_context::cbc_value_type_absolute && containing_block_size.height.value > 0_px
			? containing_block_size.height.value
			: vp.height;

	containing_block_context cb = containing_block_size;
	cb.width = containing_block_context::typed_pixel(avail, containing_block_context::cbc_value_type_absolute);
	cb.render_width = cb.width;
	cb.height = containing_block_context::typed_pixel(containing_block_size.width.value, containing_block_context::cbc_value_type_absolute);
	cb.min_width = cb.max_width = cb.min_height = cb.max_height =
		containing_block_context::typed_pixel(0_px, containing_block_context::cbc_value_type_none);

	cb.size_mode &= ~(containing_block_context::size_mode_exact_width | containing_block_context::size_mode_exact_height);

	fxw().m_in_vertical = true;
	c.rotate_axes(vdir);
	init_outlines();

	rendered_width ret = render(x, y, cb, fmt_ctx, second_pass);
	if(c.get_width().is_predefined() && !(cb.size_mode & containing_block_context::size_mode_content))
	{
		// by value: MSVC 14.52 compiled std::max(a, std::min(b, avail)) here into a load through a stack slot it
		// never wrote (orthogonal flex and grid items crashed)
		const pixel_t natural = avail < ret.natural_width ? avail : ret.natural_width;
		const pixel_t fit = ret.min_width < natural ? natural : ret.min_width;
		if(fit < width())
		{
			ret = render(x, y, cb.new_width(fit, cb.size_mode), fmt_ctx, second_pass);
		}
	}

	// vertical-lr: laid out as vertical-rl, then mirrored in the block axis
	if(c.get_writing_mode() == writing_mode_vertical_lr && vdir > 0) flip_block_axis();

	c.rotate_axes(-vdir);
	fxw().m_in_vertical = false;

	if(fx().m_vertical != vdir) note_positioned_below();
	fxw().m_vertical = vdir;
	fxw().m_vlog_width = m_pos.width;
	fxw().m_vlog_height = m_pos.height;

	auto turn = [&](margins& m)
	{
		margins l = m;
		if(vdir > 0)
		{
			m.right = l.top;
			m.bottom = l.right;
			m.left = l.bottom;
			m.top = l.left;
		}
		else
		{
			m.left = l.top;
			m.top = l.right;
			m.right = l.bottom;
			m.bottom = l.left;
		}
	};

	turn(bxw().m_margins);
	turn(bxw().m_padding);
	turn(bxw().m_borders);

	// The margin struts the parent collapses with were set in the turned layout. A vertical box is a formatting context
	// of its own, so they are just its own margins (a vertical-rl div's margin-bottom: 10px moved the next block 0px).
	fx_set(&flow_part::m_own_margin_top, bx().m_margins.top);
	fx_set(&flow_part::m_collapsed_through, false);
	{
		margin_strut own_bottom;
		own_bottom.add(bx().m_margins.bottom);
		fx_set(&flow_part::m_bottom_strut, own_bottom);
	}

	m_pos.width = fx().m_vlog_height;
	m_pos.height = fx().m_vlog_width;
	m_pos.x = x + content_offset_left();
	m_pos.y = y + content_offset_top();

	ret.natural_width = ret.min_width = width();
	return ret;
}

// a block formatting context: its layout depends only on its containing block, so it's cached
yurba::html::rendered_width yurba::html::render_item::render_own_context(pixel_t x, pixel_t y,
                                                                         const containing_block_context& containing_block_size,
                                                                         formatting_context* fmt_ctx, bool second_pass, bool dmg_was_dirty)
{
	auto& lc = cold().layout;

	if((!m_inside_moved || s_size_only) && restore_layout(lc, x, y, containing_block_size, second_pass))
	{
		if(lc.pos.height == m_pos.height)
		{
			if(!dmg_was_dirty) m_dmg_dirty = false;
		}
		else
		{
			lc.cb = containing_block_size;
			lc.x = x;
			lc.y = y;
			lc.pos = m_pos;
		}

		m_moved = m_inside_moved;
		return lc.ret;
	}

	// the entries of a turned box would be for its swapped axes
	const bool measured = s_size_only && !fx().m_in_vertical;
	if(measured)
	{
		if(const auto* c = restore_measured(x, y, containing_block_size, second_pass, false)) return c->ret;
	}

	// these read their content's boxes after laying it out
	const auto& style = css();
	const bool reads_content =
		style.overflow_x() == overflow_auto || style.overflow_y() == overflow_auto || style.get_line_clamp() > 0 || style.is_multicol();

	formatting_context fmt;

	auto log_start = layout_log_on() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
	char log_gen[64] = {};
	if(layout_log_on() && !m_layout_dirty && lc.generation != src_el()->get_document()->layout_generation())
		snprintf(log_gen, sizeof(log_gen), "generation %d/%d", lc.generation, src_el()->get_document()->layout_generation());

	const char* log_why = !layout_log_on()                                                 ? ""
	                      : m_layout_dirty                                                 ? "dirty"
	                      : lc.generation != src_el()->get_document()->layout_generation() ? log_gen
	                      : lc.second_pass != second_pass                                  ? "pass"
	                                                                                       : "cb";

	// YURBA_HTML_LAYOUTLOG_CB also logs the layout's containing block.
	static const bool log_cb = getenv("YURBA_HTML_LAYOUTLOG_CB") != nullptr;
	char log_cb_text[160] = {};
	if(layout_log_on() && log_cb)
	{
		snprintf(log_cb_text, sizeof(log_cb_text), "%s w%.2f/%d rw%.2f h%.2f/%d mode%d", log_why, (float) containing_block_size.width.value,
		         (int) containing_block_size.width.type, (float) containing_block_size.render_width.value,
		         (float) containing_block_size.height.value, (int) containing_block_size.height.type,
		         (int) containing_block_size.size_mode);
		log_why = log_cb_text;
	}

	fx_set(&flow_part::m_block_flipped, false);
	m_inside_moved = true;
	rendered_width ret;
	{
		size_only_scope scope(s_size_only && !reads_content);
		ret = _render(x, y, containing_block_size, &fmt, second_pass);
	}

	if(layout_log_on())
	{
		double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - log_start).count();
		static const bool log_all = getenv("YURBA_HTML_LAYOUTLOG_ALL") != nullptr;
		if(ms >= (log_all ? 0 : 1)) log_layout_time(ms, log_why);
	}

	fmt.apply_relative_shift(containing_block_size);
	if(css().get_contain() & (contain_size | contain_inline_size))
		apply_size_containment(ret, containing_block_size);
	else if(css().cis_auto_width() || css().cis_auto_height())
		remember_size(containing_block_size);

	check_collapsed_through();
	m_layout_dirty = false;
	note_laid_out();

	store_layout(lc, x, y, containing_block_size, ret, second_pass);

	// shown scrollbars take space, so lay the box out again with them
	const bool sb_h0 = fx().m_sb_h_on;
	if((fx().m_sb_v_auto || fx().m_sb_h_auto) && fx().m_sb_pass < 2 && update_auto_scrollbars())
	{
		if(fx().m_sb_pass == 0 && fx().m_sb_h_on && !sb_h0 && !measuring_min_content() &&
		   !(containing_block_size.size_mode & containing_block_context::size_mode_content))
		{
			src_el()->get_document()->scrollbar_shown(shared_from_this());
		}

		fxw().m_sb_pass++;
		m_layout_dirty = true;
		ret = render(x, y, containing_block_size, fmt_ctx, second_pass);
		fxw().m_sb_pass--;
	}
	else if(measured)
	{
		keep_measured(lc);
	}

	if(fx().m_sb_v_auto && fx().m_sb_pass == 0) finish_scrollbar(containing_block_size);

	return ret;
}

void yurba::html::render_item::store_layout(layout_cache& lc, pixel_t x, pixel_t y, const containing_block_context& cb,
                                            const rendered_width& ret, bool second_pass) const
{
	lc.generation = src_el()->get_document()->layout_generation();
	lc.second_pass = second_pass;
	lc.cb = cb;
	lc.x = x;
	lc.y = y;

	lc.pos = m_pos;
	lc.margin_box = bx().m_margins;
	lc.padding_box = bx().m_padding;
	lc.border_box = bx().m_borders;
	lc.bars = {fx().m_sb_v, fx().m_sb_h, fx().m_sb_vl, fx().m_sb_vw, fx().m_sb_v_on, fx().m_sb_h_on};
	lc.ret = ret;

	lc.bottom_strut_pos = fx().m_bottom_strut.pos;
	lc.bottom_strut_neg = fx().m_bottom_strut.neg;
	lc.collapsed_through = fx().m_collapsed_through;
	lc.min_content = measuring_min_content();
	lc.flow_kept = false;
}

void yurba::html::render_item::keep_flow(const margin_strut& top, pixel_t cb_width, bool floats_before)
{
	if(!m_cold || s_size_only || m_inside_moved || !m_cold->layout.float_free) return;

	auto& lc = m_cold->layout;
	lc.flow_kept = true;
	lc.floats_before = floats_before;
	lc.flow_width = cb_width;
	lc.own_top = fx().m_own_margin_top;
	lc.top_strut_pos = top.pos;
	lc.top_strut_neg = top.neg;
}

bool yurba::html::render_item::kept_flow(margin_strut& top, pixel_t cb_width, bool floats_before) const
{
	if(!m_cold || m_layout_dirty || m_inside_moved || s_size_only) return false;

	const auto& lc = m_cold->layout;
	if(!lc.flow_kept || !lc.float_free || lc.floats_before != floats_before || lc.flow_width != cb_width) return false;

	top.pos = lc.top_strut_pos;
	top.neg = lc.top_strut_neg;
	return top.sum() == lc.margin_box.top;
}

bool yurba::html::render_item::place_kept(pixel_t x, pixel_t y, const containing_block_context& cb, const containing_block_context& kids,
                                          const formatting_context& fmt_ctx, rendered_width& width)
{
	if(fmt_ctx.get_floats_height() > y) return false;

	const position was = m_pos;
	if(!restore_layout(m_cold->layout, x, y, cb, false)) return false;

	fx_set(&flow_part::m_own_margin_top, m_cold->layout.own_top);
	m_moved = false;
	width = m_cold->layout.ret;

	m_pos.x += calc_auto_margins(kids.render_width);
	apply_relative_shift(kids);

	if(!(m_pos == was))
	{
		// moved, not laid out
		const bool dmg_was_dirty = m_dmg_dirty;
		invalidate_ink();
		m_dmg_dirty = dmg_was_dirty;
	}

	return true;
}

const yurba::html::render_item::layout_cache*
yurba::html::render_item::restore_measured(pixel_t x, pixel_t y, const containing_block_context& cb, bool second_pass, bool float_free)
{
	if(!m_cold) return nullptr;

	for(const auto& c : m_cold->measure)
	{
		if((!float_free || c.float_free) && restore_layout(c, x, y, cb, second_pass)) return &c;
	}

	return nullptr;
}

static bool is_inline_text(const yurba::html::render_item& ri)
{
	return ri.css().get_display() == yurba::html::display_inline && !ri.src_el()->is_replaced();
}

void yurba::html::render_item::note_moved()
{
	m_moved = true;

	// a box that is being laid out has the mark, and so has everything around it
	const render_item* child = this;
	for(auto p = parent(); p; p = p->parent())
	{
		if(is_one_of(child->css().get_position(), element_position_absolute, element_position_fixed)) return;

		child = p.get();
		if(is_inline_text(*p)) continue;
		if(p->m_inside_moved && p->m_moved) return;

		p->m_inside_moved = true;
		p->m_moved = true;
	}
}

void yurba::html::render_item::note_laid_out()
{
	m_inside_moved = s_size_only && !lays_out_whole() && (fx().m_in_vertical || moved_inside());
	m_moved = m_inside_moved;
}

bool yurba::html::render_item::moved_inside() const
{
	for(const auto& child : m_children)
	{
		if(is_one_of(child->css().get_position(), element_position_absolute, element_position_fixed) ||
		   child->css().get_display() == display_none)
		{
			continue;
		}

		if(is_inline_text(*child) ? child->moved_inside() : child->m_moved) return true;
	}

	return false;
}

void yurba::html::render_item::keep_measured(const layout_cache& lc)
{
	const size_t max_entries = 64;

	auto& list = cold().measure;
	if(!list.empty() && list.front().generation != lc.generation) list.clear();
	if(list.size() >= max_entries) list.erase(list.begin());

	list.push_back(lc);
}

// not inside a line-clamp, which changes descendants' boxes afterwards
bool yurba::html::render_item::in_flow_cacheable() const
{
	static const bool off = []
	{
		const char* v = getenv("YURBA_HTML_INFLOW_CACHE");
		return v && *v == '0';
	}();
	if(off) return false;

	const auto& c = css();
	if(c.get_display() != display_block && c.get_display() != display_list_item) return false;

	if(c.get_float() != float_none || c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
	{
		return false;
	}

	if(fx().m_vertical != 0 || fx().m_in_vertical || src_el()->is_replaced()) return false;

	for(auto p = parent(); p; p = p->parent())
	{
		if(p->css().get_line_clamp() != 0) return false;
		if(p->src_el()->is_block_formatting_context()) break;
	}

	return c.get_line_clamp() == 0;
}

// Whether a box given another height would be laid out as in c; height is then its own height, or negative for c's.
bool yurba::html::render_item::same_layout_height(const layout_cache& c, const containing_block_context& cb, pixel_t& height)
{
	using cbc = containing_block_context;

	height = -1_px;

	// An auto height carries the outer box's available height down, which nothing reads unless the height is made
	// exact: github.com's footer grid was laid out at 693 and then 642.9 px of it on every frame, and each pass missed
	// the cache of all 24 cards below it.
	const bool was_exact = (c.cb.size_mode & cbc::size_mode_exact_height) != 0;
	const bool exact = (cb.size_mode & cbc::size_mode_exact_height) != 0;

	auto same = [&](const cbc::typed_pixel& a, const cbc::typed_pixel& b)
	{
		return a.type == b.type &&
		       (a.type == cbc::cbc_value_type_none || a.value == b.value || (!exact && !was_exact && a.type == cbc::cbc_value_type_auto));
	};

	if(c.cb.size_mode == cb.size_mode && same(c.cb.height, cb.height) && same(c.cb.min_height, cb.min_height) &&
	   same(c.cb.max_height, cb.max_height) && c.cb.height_indefinite == cb.height_indefinite)
	{
		return true;
	}

	const auto& style = css();
	auto of_container = [](const css_length& l)
	{
		return l.has_percentage() || is_stretch(l);
	};

	if(of_container(style.get_height()) || of_container(style.get_min_height()) || of_container(style.get_max_height()) || is_root() ||
	   style.has_calc_size() || style.vertical_direction() != 0 || fx().m_in_vertical)
	{
		return false;
	}

	// an anonymous box hands its container's height to the content
	if(!exact && !was_exact) return c.cb.size_mode == cb.size_mode && !src_el()->is_anonymous();

	// The box takes the height it is given and its content stays: a card's text was laid out again for each height its
	// column tried.
	const uint32_t height_bits = cbc::size_mode_exact_height | cbc::size_mode_indefinite_height;
	if(!exact || (c.cb.size_mode & ~height_bits) != (cb.size_mode & ~height_bits) || (cb.size_mode & cbc::size_mode_content) != 0 ||
	   (!was_exact && style.get_line_clamp() > 0))
	{
		return false;
	}

	const pixel_t given = std::max(cb.height.value - box_sizing_height() + fx().m_sb_h - c.bars.h, 0_px);

	if(!content_ignores_height())
	{
		// a column's item usually gets the height it was measured with
		const bool own = !was_exact && std::fabs((float) (given - c.pos.height)) < 0.01f;
		if(!own || !fits_own_height() || relative_heights_inside()) return false;
	}

	height = given;
	return true;
}

bool yurba::html::render_item::relative_heights_inside()
{
	const int generation = src_el()->get_document()->layout_generation();
	if(m_cold && m_cold->heights_generation == generation) return m_cold->relative_heights;

	// flex: 1 is a basis of 0% too: the content's height in a column of an auto height, nothing in one of a given height
	const bool column = is_one_of(css().get_display(), display_flex, display_inline_flex) &&
	                    is_one_of(css().get_flex_direction(), flex_direction_column, flex_direction_column_reverse);

	bool ret = false;
	for(const auto& child : m_children)
	{
		if(child->src_el()->is_text()) continue;

		const auto& c = child->css();
		ret = ret || (column && c.get_flex_basis().has_percentage());

		for(const css_length* l : {&c.get_height(), &c.get_min_height(), &c.get_max_height()})
			ret = ret || l->has_percentage() || is_stretch(*l);

		ret = ret || c.has_calc_size() || c.vertical_direction() != 0 || child->relative_heights_inside();
		if(ret) break;
	}

	// a box without layouts of its own keeps no answer
	if(m_cold)
	{
		m_cold->heights_generation = generation;
		m_cold->relative_heights = ret;
	}

	return ret;
}

bool yurba::html::render_item::restore_layout(const layout_cache& c, pixel_t x, pixel_t y, const containing_block_context& cb,
                                              bool second_pass)
{
	if(m_layout_dirty || c.generation != src_el()->get_document()->layout_generation() || c.second_pass != second_pass ||
	   c.min_content != measuring_min_content())
	{
		return false;
	}

	// a BFC doesn't see outer floats, so context_idx doesn't matter
	auto same = [](const containing_block_context::typed_pixel& a, const containing_block_context::typed_pixel& b)
	{
		return a.type == b.type && (a.type == containing_block_context::cbc_value_type_none || a.value == b.value);
	};

	if(!(same(c.cb.width, cb.width) && same(c.cb.render_width, cb.render_width) && same(c.cb.min_width, cb.min_width) &&
	     same(c.cb.max_width, cb.max_width) && c.cb.intrinsic == cb.intrinsic && c.cb.percent_base == cb.percent_base))
	{
		return false;
	}

	pixel_t height;
	if(!same_layout_height(c, cb, height)) return false;

	m_pos = c.pos;
	m_pos.x += x - c.x;
	m_pos.y += y - c.y;

	bx_set(&box_part::m_margins, c.margin_box);
	{
		margin_strut cached;
		cached.pos = c.bottom_strut_pos;
		cached.neg = c.bottom_strut_neg;
		fx_set(&flow_part::m_bottom_strut, cached);
	}

	fx_set(&flow_part::m_collapsed_through, c.collapsed_through);
	bx_set(&box_part::m_padding, c.padding_box);
	bx_set(&box_part::m_borders, c.border_box);

	fx_set(&flow_part::m_sb_v, c.bars.v);
	fx_set(&flow_part::m_sb_h, c.bars.h);
	fx_set(&flow_part::m_sb_vl, c.bars.left);
	fx_set(&flow_part::m_sb_vw, c.bars.bar);
	fx_set(&flow_part::m_sb_v_on, c.bars.v_on);
	fx_set(&flow_part::m_sb_h_on, c.bars.h_on);

	if(height >= 0_px) m_pos.height = height;

	return true;
}

thread_local int yurba::html::render_item::s_min_content_depth = 0;
thread_local bool yurba::html::render_item::s_size_only = false;
thread_local int yurba::html::render_item::s_scrollbar_probe_depth = 0;

bool yurba::html::render_item::margins_adjoin_children(bool top, const containing_block_context* self_size) const
{
	const auto& el = src_el();
	if(!is_one_of(css().get_display(), display_block, display_list_item)) return false;

	const auto& box = bx();
	if((top ? box.m_borders.top : box.m_borders.bottom) != 0_px || (top ? box.m_padding.top : box.m_padding.bottom) != 0_px) return false;
	if(fx().m_vertical != 0 || fx().m_in_vertical) return false;

	const render_item* par = parent_ptr();
	if(!par || is_one_of(par->css().get_display(), display_flex, display_inline_flex, display_grid, display_inline_grid)) return false;

	// floats, absolute boxes and columns are contexts too
	if(el->is_block_formatting_context() || el->is_replaced()) return false;

	if(top) return true;

	// an anonymous box is given its parent's height but has none of its own
	if(el->is_anonymous()) return true;

	if(self_size)
	{
		if(self_size->height.type != containing_block_context::cbc_value_type_auto && self_size->height.value > 0_px) return false;
	}
	else
	{
		const auto& h = css().get_height();
		if(!(h.is_predefined() || h.has_percentage())) return false;
	}

	return true;
}

yurba::html::render_item::margin_strut yurba::html::render_item::top_strut(pixel_t cb_width)
{
	margin_strut s;
	s.add(css().get_margins().top.calc_percent(cb_width));
	return s;
}

yurba::html::render_item::margin_strut yurba::html::render_item::adjoined_top(pixel_t /*cb_width*/)
{
	margin_strut s;
	s.add(bx().m_margins.top);
	return s;
}

// margins collapse through a box only if its used height is zero
void yurba::html::render_item::check_collapsed_through()
{
	if(fx().m_collapsed_through && m_pos.height > 0_px)
	{
		fxw().m_collapsed_through = false;
		fxw().m_bottom_strut = margin_strut();
		fxw().m_bottom_strut.add(bx().m_margins.bottom);
	}
}

yurba::html::render_item::margin_strut yurba::html::render_item::through_strut(pixel_t cb_width, bool own_bottom)
{
	calc_outlines(cb_width);
	margin_strut s;
	s.add(bx().m_margins.top);
	if(own_bottom) s.add(bx().m_margins.bottom);
	return s;
}

bool yurba::html::render_item::predict_empty(pixel_t /*cb_width*/)
{
	return false;
}

yurba::html::rendered_width yurba::html::render_item::measure(pixel_t x, pixel_t y, const containing_block_context& containing_block_size,
                                                              formatting_context* fmt_ctx, bool second_pass)
{
	if(!src_el()->is_block_formatting_context() && fmt_ctx)
	{
		return render(x, y, containing_block_size, fmt_ctx, second_pass);
	}

	// zero-width measuring keeps overflow-wrap: break-word words whole
	struct min_content_scope
	{
			bool on;

			explicit min_content_scope(bool on) : on(on)
			{
				if(on) s_min_content_depth++;
			}

			~min_content_scope()
			{
				if(on) s_min_content_depth--;
			}
	} scope((containing_block_size.size_mode & containing_block_context::size_mode_content) != 0 &&
	        containing_block_size.render_width.value <= content_offset_width() + pixel_t(0.01f));

	size_only_scope sizes(true);

	// a turned box's entry is for its swapped axes
	const bool turned = fx().m_in_vertical || vertical_flow() != 0;
	if(turned)
	{
		if(const auto* c = restore_measured(x, y, containing_block_size, second_pass, false)) return c->ret;
	}

	auto ret = render(x, y, containing_block_size, fmt_ctx, second_pass);
	if(turned) keep_measured(cold().layout);

	return ret;
}

void yurba::html::render_item::calc_outlines(pixel_t parent_width)
{
	margins m;
	margins p;
	margins b;

	p.left = m_element->css().get_padding().left.calc_percent(parent_width);
	p.right = m_element->css().get_padding().right.calc_percent(parent_width);

	b.left = m_element->css().get_borders().left.width.calc_percent(parent_width);
	b.right = m_element->css().get_borders().right.width.calc_percent(parent_width);

	// top and bottom too, or a border-box height keeps stale ones
	b.top = m_element->css().get_borders().top.width.calc_percent(parent_width);
	b.bottom = m_element->css().get_borders().bottom.width.calc_percent(parent_width);

	m.left = m_element->css().get_margins().left.calc_percent(parent_width);
	m.right = m_element->css().get_margins().right.calc_percent(parent_width);

	m.top = m_element->css().get_margins().top.calc_percent(parent_width);
	m.bottom = m_element->css().get_margins().bottom.calc_percent(parent_width);

	p.top = m_element->css().get_padding().top.calc_percent(parent_width);
	p.bottom = m_element->css().get_padding().bottom.calc_percent(parent_width);

	// a table with collapsed borders has no padding, whatever its style says
	if(is_one_of(m_made_display, display_table, display_inline_table) && m_element->css().get_border_collapse() == border_collapse_collapse)
	{
		p = margins();
	}

	if(bx().m_no_start_edge || bx().m_no_end_edge)
	{
		const bool rtl = m_element->css().get_direction() == direction_rtl;
		if(rtl ? bx().m_no_end_edge : bx().m_no_start_edge) p.left = b.left = m.left = 0_px;
		if(rtl ? bx().m_no_start_edge : bx().m_no_end_edge) p.right = b.right = m.right = 0_px;
	}

	// until the next layout of the legend
	b.top += legend_room();

	// a text item has none: its box part stays missing (bx_set)
	bx_set(&box_part::m_margins, m);
	bx_set(&box_part::m_padding, p);
	bx_set(&box_part::m_borders, b);

	add_scrollbar_room();
}

// scrollbars take space between the padding box and the borders
void yurba::html::render_item::add_scrollbar_room()
{
	if(has_flow())
	{
		m_box->m_flow->m_sb_v = m_box->m_flow->m_sb_h = m_box->m_flow->m_sb_vl = m_box->m_flow->m_sb_vw = 0_px;
		m_box->m_flow->m_sb_v_auto = m_box->m_flow->m_sb_h_auto = false;
	}

	const auto& c = css();
	if(c.get_overflow() == overflow_visible || fx().m_vertical || fx().m_in_vertical || is_root()) return;

	if(!is_one_of(c.get_display(), display_block, display_inline_block, display_flex, display_inline_flex, display_grid,
	              display_inline_grid, display_list_item, display_flow_root))
		return;

	if(src_el()->is_replaced() || src_el()->is_anonymous()) return;

	const int ox = c.overflow_x();
	const int oy = c.overflow_y();

	const bool both = c.get_scrollbar_gutter() == scrollbar_gutter_stable_both;
	const bool stable = c.get_scrollbar_gutter() == scrollbar_gutter_stable || both;

	auto has_bar = [](int overflow)
	{
		return overflow == overflow_scroll || overflow == overflow_auto;
	};

	if(!has_bar(ox) && !has_bar(oy) && !stable && !has_resizer()) return;

	auto* tag = src_el()->as_html_tag();
	if(!tag) return;

	const auto& sb = tag->scrollbars();

	if(oy == overflow_scroll || (oy == overflow_auto && (fx().m_sb_v_on || stable)) || (oy == overflow_hidden && stable))
		fxw().m_sb_vw = sb.vertical;

	fxw().m_sb_rtl = c.get_direction() == direction_rtl;
	fxw().m_sb_v = fx().m_sb_vw * (both && stable ? 2_px : 1_px);
	fxw().m_sb_vl = fx().m_sb_rtl || both ? fx().m_sb_vw : 0_px;

	if(ox == overflow_scroll || (ox == overflow_auto && fx().m_sb_h_on)) fxw().m_sb_h = sb.horizontal;

	fxw().m_sb_v_auto = oy == overflow_auto && sb.vertical > 0_px;
	fxw().m_sb_h_auto = ox == overflow_auto && sb.horizontal > 0_px;

	bxw().m_padding.left += fx().m_sb_vl;
	bxw().m_padding.right += fx().m_sb_v - fx().m_sb_vl;
	bxw().m_padding.bottom += fx().m_sb_h;

	if((fx().m_sb_v_auto || fx().m_sb_h_auto || fx().m_sb_v > 0_px || fx().m_sb_h > 0_px || has_resizer()) && !m_sb_noted)
	{
		m_sb_noted = true;
		src_el()->get_document()->note_scrollbars(weak_from_this());
	}
}

int yurba::html::render_item::resizer_axes() const
{
	const auto& c = css();
	const int r = c.get_resize();
	if(r <= 0 || r >= 6) return 0; // none, auto

	if((c.overflow_x() == overflow_visible && c.overflow_y() == overflow_visible) || fx().m_vertical || fx().m_in_vertical || is_root())
		return 0;

	if(!is_one_of(c.get_display(), display_block, display_inline_block, display_flex, display_inline_flex, display_grid,
	              display_inline_grid, display_list_item, display_flow_root))
		return 0;

	if(src_el()->is_replaced() || src_el()->is_anonymous()) return 0;

	// both; horizontal, inline; vertical, block
	return r == 1 ? 3 : (r == 2 || r == 5 ? 1 : 2);
}

bool yurba::html::render_item::resizer_box(position& rc, pixel_t x, pixel_t y) const
{
	if(!has_resizer() || !resizer_axes()) return false;

	position pad = m_pos;
	pad.x += x;
	pad.y += y;
	pad += bx().m_padding;

	const pixel_t w = std::min(std::max(fx().m_sb_vw, 15_px), pad.width);
	const pixel_t h = std::min(std::max(fx().m_sb_h, 15_px), pad.height);
	if(w <= 0_px || h <= 0_px) return false;

	rc = position(css().get_direction() == direction_rtl ? pad.x : pad.right() - w, pad.bottom() - h, w, h);
	return true;
}

bool yurba::html::render_item::is_hanging_space() const
{
	auto* t = const_cast<render_item*>(this)->as_text();
	if(!t || !t->has_piece()) return false;
	if((t->m_piece != render_text::piece_space && t->m_piece != render_text::piece_tab) || css().get_white_space() == white_space_pre)
		return false;

	const element* par = src_el()->parent_ptr();
	return !par || par->css().get_ws_collapse() != ws_collapse_break_spaces;
}

bool yurba::html::render_item::baseline_is_bottom_edge() const
{
	const auto& c = css();

	// a <progress> or <meter> has no baseline of its own, as in Chrome: its bar's inner flex box mustn't give one
	if(c.get_display() == display_inline_block && is_one_of(src_el()->tag(), _progress_, _meter_)) return true;
	// nor has a range
	if(c.get_display() == display_inline_block && src_el()->tag() == _input_ && !t_strcasecmp(src_el()->get_attr("type", ""), "range"))
		return true;
	if(c.get_display() != display_inline_block || c.get_overflow() == overflow_visible) return false;

	return !is_one_of(src_el()->tag(), _input_, _select_, _textarea_, _button_);
}

yurba::html::pixel_t yurba::html::render_item::left_overflow() const
{
	pixel_t min_left = 0_px;
	if(css().get_direction() != direction_rtl) return min_left;

	for(const auto& el : m_children)
	{
		const auto& c = el->src_el()->css();
		if(c.get_display() == display_none || c.get_position() == element_position_fixed || escaped(el.get())) continue;

		min_left = std::min(min_left, el->left() + el->get_margins().left);
	}

	return min_left;
}

yurba::html::pixel_t yurba::html::render_item::calc_auto_margins(pixel_t parent_width)
{
	if(is_one_of(src_el()->css().get_display(), display_block, display_table, display_flex, display_grid, display_list_item) &&
	   src_el()->css().get_position() != element_position_absolute && src_el()->css().get_float() == float_none)
	{
		if(src_el()->css().get_margins().left.is_predefined() && src_el()->css().get_margins().right.is_predefined())
		{
			pixel_t el_width = m_pos.width + bx().m_borders.left + bx().m_borders.right + bx().m_padding.left + bx().m_padding.right;

			if(el_width <= parent_width)
			{
				bxw().m_margins.left = (parent_width - el_width) / 2_px;
				bxw().m_margins.right = (parent_width - el_width) - bx().m_margins.left;
			}
			else
			{
				bxw().m_margins.left = 0;
				bxw().m_margins.right = 0;
			}

			return bx().m_margins.left;
		}

		if(src_el()->css().get_margins().left.is_predefined() && !src_el()->css().get_margins().right.is_predefined())
		{
			pixel_t el_width = m_pos.width + bx().m_borders.left + bx().m_borders.right + bx().m_padding.left + bx().m_padding.right +
			                   bx().m_margins.right;

			bxw().m_margins.left = parent_width - el_width;
			bxw().m_margins.left = std::max<pixel_t>(bx().m_margins.left, 0_px);

			return bx().m_margins.left;
		}

		if(!src_el()->css().get_margins().left.is_predefined() && src_el()->css().get_margins().right.is_predefined())
		{
			pixel_t el_width =
				m_pos.width + bx().m_borders.left + bx().m_borders.right + bx().m_padding.left + bx().m_padding.right + bx().m_margins.left;

			bxw().m_margins.right = parent_width - el_width;
			bxw().m_margins.right = std::max<pixel_t>(bx().m_margins.right, 0_px);

			return 0_px;
		}

		// matches Chrome: for normal/stretch, text-align -webkit-center moves the box
		auto parent = src_el()->parent();
		pixel_t box = m_pos.width + bx().m_borders.left + bx().m_borders.right + bx().m_padding.left + bx().m_padding.right +
		              bx().m_margins.left + bx().m_margins.right;
		pixel_t free = parent_width - box;
		const bool rtl_parent = parent && parent->css().get_direction() == direction_rtl;

		if(parent && (free > 0_px || (rtl_parent && free < 0_px)))
		{
			int js = src_el()->css().get_justify_self() & 0xFF;
			if(js == flex_align_items_auto) js = parent->css().get_justify_items() & 0xFF;
			if(js == flex_align_items_anchor_center) js = flex_align_items_center;

			pixel_t shift = -1_px;

			// rtl: an over-constrained box goes to the right, CSS 2.2 §10.3.3
			const bool rtl = parent->css().get_direction() == direction_rtl;
			switch(js)
			{
			case flex_align_items_center:
				shift = free / 2_px;
				break;

			case flex_align_items_end:
			case flex_align_items_self_end:
			case flex_align_items_flex_end:
				shift = rtl ? 0_px : free;
				break;

			case flex_align_items_right:
				shift = free;
				break;

			case flex_align_items_start:
			case flex_align_items_self_start:
			case flex_align_items_flex_start:
				shift = rtl ? free : 0_px;
				break;

			case flex_align_items_left:
				shift = 0_px;
				break;

			default:
			{
				text_align ta = parent->css().get_text_align_keyword();
				if(ta == text_align_webkit_center)
					shift = free / 2_px;
				else if(ta == text_align_webkit_right)
					shift = free;
				else if(ta == text_align_webkit_left)
					shift = 0_px;
				else if(rtl)
					shift = free;
			}
			break;
			}

			if(shift > 0_px || (free < 0_px && shift == free))
			{
				bxw().m_margins.left += shift;
				bxw().m_margins.right -= shift;
				return shift;
			}
		}
	}

	return 0_px;
}

void yurba::html::render_item::apply_relative_shift(const containing_block_context& containing_block_size)
{
	if(src_el()->css().get_position() == element_position_relative)
	{
		css_offsets offsets = src_el()->css().get_offsets();

		if(!offsets.left.is_predefined())
		{
			m_pos.x += offsets.left.calc_percent(containing_block_size.width);
		}
		else if(!offsets.right.is_predefined())
		{
			m_pos.x -= offsets.right.calc_percent(containing_block_size.width);
		}

		// CSS 2.2 §9.4.3: a percentage of a height that depends on the content is auto, so the box stays where it
		// is (bing.com's feed has top: calc(100% - 47px) inside a block as tall as the feed)
		const bool no_height =
			containing_block_size.height.type == containing_block_context::cbc_value_type_auto || containing_block_size.height_indefinite;

		if(!offsets.top.is_predefined())
		{
			if(!no_height || !offsets.top.has_percentage()) m_pos.y += offsets.top.calc_percent(containing_block_size.height);
		}
		else if(!offsets.bottom.is_predefined())
		{
			if(!no_height || !offsets.bottom.has_percentage()) m_pos.y -= offsets.bottom.calc_percent(containing_block_size.height);
		}
	}
}

std::tuple<std::shared_ptr<yurba::html::render_item>, std::shared_ptr<yurba::html::render_item>, std::shared_ptr<yurba::html::render_item>>
yurba::html::render_item::split_inlines()
{
	std::tuple<std::shared_ptr<yurba::html::render_item>, std::shared_ptr<yurba::html::render_item>,
	           std::shared_ptr<yurba::html::render_item>>
		ret;

	for(const auto& child : m_children)
	{
		auto child_position = child->src_el()->css().get_position();

		if(child->src_el()->is_block_box() && child->src_el()->css().get_float() == float_none &&
		   child_position != element_position_absolute && child_position != element_position_fixed)
		{
			std::get<0>(ret) = clone();
			std::get<1>(ret) = child;
			std::get<2>(ret) = clone();

			std::get<0>(ret)->bxw().m_no_start_edge = bx().m_no_start_edge;
			std::get<0>(ret)->bxw().m_no_end_edge = true;
			std::get<2>(ret)->bxw().m_no_start_edge = true;
			std::get<2>(ret)->bxw().m_no_end_edge = bx().m_no_end_edge;

			std::get<1>(ret)->parent(std::get<0>(ret));
			std::get<2>(ret)->parent(std::get<0>(ret));

			bool found = false;
			for(const auto& ch : m_children)
			{
				if(ch == child)
				{
					found = true;
					continue;
				}

				if(!found)
				{
					std::get<0>(ret)->add_child(ch);
				}
				else
				{
					std::get<2>(ret)->add_child(ch);
				}
			}

			break;
		}

		if(!child->children().empty() && child->src_el()->css().get_display() == display_inline)
		{
			auto child_split = child->split_inlines();
			if(std::get<0>(child_split))
			{
				std::get<0>(ret) = clone();
				std::get<1>(ret) = std::get<1>(child_split);
				std::get<2>(ret) = clone();

				std::get<0>(ret)->bxw().m_no_start_edge = bx().m_no_start_edge;
				std::get<0>(ret)->bxw().m_no_end_edge = true;
				std::get<2>(ret)->bxw().m_no_start_edge = true;
				std::get<2>(ret)->bxw().m_no_end_edge = bx().m_no_end_edge;

				std::get<2>(ret)->parent(std::get<0>(ret));

				bool found = false;
				for(const auto& ch : m_children)
				{
					if(ch == child)
					{
						found = true;
						continue;
					}

					if(!found)
					{
						std::get<0>(ret)->add_child(ch);
					}
					else
					{
						std::get<2>(ret)->add_child(ch);
					}
				}

				std::get<0>(ret)->add_child(std::get<0>(child_split));
				std::get<2>(ret)->add_child(std::get<2>(child_split));

				break;
			}
		}
	}

	return ret;
}

yurba::html::transform_matrix yurba::html::render_item::own_transform(pixel_t x, pixel_t y) const
{
	const auto& transform = src_el()->css().get_transform();
	if(transform.empty()) return transform_matrix();

	position border_box = m_pos;
	border_box.x += x;
	border_box.y += y;
	border_box += bx().m_padding;
	border_box += bx().m_borders;

	double ox = static_cast<float>(border_box.x + src_el()->css().get_transform_origin_x().calc_percent(border_box.width));
	double oy = static_cast<float>(border_box.y + src_el()->css().get_transform_origin_y().calc_percent(border_box.height));

	return transform_matrix::translate(ox, oy) * transform_to_matrix(transform, border_box.width, border_box.height) *
	       transform_matrix::translate(-ox, -oy);
}

std::shared_ptr<yurba::html::render_item> yurba::html::render_item::init()
{
	if(m_reused)
	{
		m_reused = false;
		return shared_from_this();
	}

	src_el()->add_render(shared_from_this());

	for(auto& el : children())
	{
		el = el->init();
	}

	return shared_from_this();
}

std::tuple<yurba::html::pixel_t, yurba::html::pixel_t>
yurba::html::render_item::element_static_offset(const std::shared_ptr<yurba::html::render_item>& el, bool to_viewport)
{
	pixel_t offset_x = 0_px;
	pixel_t offset_y = 0_px;

	auto cur_el = el->parent();
	auto this_el = !to_viewport ? shared_from_this() : src_el()->get_document()->root_render();

	while(cur_el && cur_el != this_el)
	{
		offset_x += cur_el->m_pos.x;
		offset_y += cur_el->m_pos.y;
		cur_el = cur_el->parent();
	}

	if(to_viewport || (is_root() && !src_el()->is_positioned()))
	{
		offset_x += this_el->m_pos.x;
		offset_y += this_el->m_pos.y;
	}
	else
	{
		offset_x += bx().m_padding.left;
		offset_y += bx().m_padding.top;
	}

	return {offset_x, offset_y};
}

void yurba::html::render_item::y_shift(pixel_t delta)
{
	m_pos.y += delta;
}

bool yurba::html::render_item::is_white_space() const
{
	auto* t = const_cast<render_item*>(this)->as_text();
	if(t && t->has_piece())
	{
		if(t->m_piece == render_text::piece_word) return false;

		white_space ws = m_element->css().get_white_space();
		return ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line;
	}

	return m_element->is_white_space();
}

bool yurba::html::render_item::is_break() const
{
	auto* t = const_cast<render_item*>(this)->as_text();
	if(t && t->has_piece())
	{
		if(t->m_piece != render_text::piece_newline) return false;

		white_space ws = m_element->css().get_white_space();
		return ws == white_space_pre || ws == white_space_pre_line || ws == white_space_pre_wrap;
	}

	return m_element->is_break();
}

bool yurba::html::render_item::is_space() const
{
	auto* t = const_cast<render_item*>(this)->as_text();
	if(t && t->has_piece()) return t->m_piece != render_text::piece_word;
	return m_element->is_space();
}
