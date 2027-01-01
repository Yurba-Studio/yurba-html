#include "render_inline_context.h"
#include "document.h"
#include "formatting_context.h"
#include "html_tag.h"
#include "html_tag_internal.h"
#include "inline_context_internal.h"
#include "types.h"
#include "el_text.h"
#include "line_box_internal.h"
#include "render_inline.h"
#include "text_check.h"
#include "text_flow.h"

// clear applies to block-level boxes and <br>, not to other inline ones
static bool clears_floats(const yurba::html::render_item& item)
{
	return item.is_break() || !item.src_el()->is_inline();
}

// the list item whose first line this one's first is: the item itself, or the one around an anonymous block beside its blocks
static yurba::html::html_tag* marked_item(const yurba::html::render_item& ri)
{
	using namespace yurba::html;

	if(ri.src_el()->css().get_display() == display_list_item) return ri.src_el()->as_html_tag();

	const auto parent = ri.src_el()->is_anonymous() ? ri.parent() : nullptr;
	if(!parent || parent->src_el()->css().get_display() != display_list_item || parent->children().front().get() != &ri) return nullptr;
	return parent->src_el()->as_html_tag();
}

struct yurba::html::render_item_inline_context::content_builder
{
		struct positioned_static
		{
				std::shared_ptr<render_item> el;
				size_t line = 0;
				// what stands before it in the line, only compared: the line may drop or move it
				const line_box_item* after = nullptr;
				const line_box_item* after_word = nullptr; // without the space at the end, which hangs
				bool followed = false;                     // more came into the line
				bool line_empty = true;
				empty_line room; // for a line that stays empty
				// the text around it is right-to-left, before it: the nearest text
				bool rtl = false;
				bool rtl_before = false;
		};

		render_item_inline_context& owner;
		const containing_block_context& self_size;
		formatting_context* fmt_ctx;
		const bool skip_spaces;

		const containing_block_context kids = owner.children_cb(self_size);
		bool was_space = false;
		std::vector<positioned_static> positioned;

		void add(const std::shared_ptr<render_item>& el, iterator_item_type item_type);
		void add_child(const std::shared_ptr<render_item>& el);
		void note_positioned(const std::shared_ptr<render_item>& el);
		void find_directions();
		pixel_t edge_after(const line_box& line, const line_box_item& after, const positioned_static& st) const;
		void place_positioned(const positioned_static& st);
		bool collapse_space(const std::shared_ptr<render_item>& el);
		void split_word(const std::shared_ptr<render_item>& el) const;
};

// static position: after preceding content if inline-level, else next line
void yurba::html::render_item_inline_context::content_builder::note_positioned(const std::shared_ptr<render_item>& el)
{
	positioned_static st{el};
	pixel_t top = 0_px;

	if(!owner.m_line_boxes.empty())
	{
		const auto& line = owner.m_line_boxes.back();
		const auto& items = line->items();

		if(!items.empty() && items.back()->get_el()->is_break())
		{
			st.line = owner.m_line_boxes.size();
			top = line->bottom();
		}
		else
		{
			st.line = owner.m_line_boxes.size() - 1;
			st.line_empty = line->is_empty();
			st.room.used = line->width();
			st.room.line = !items.empty();
			top = line->top();

			if(!items.empty()) st.after = items.back().get();
			for(auto it = items.rbegin(); it != items.rend() && !st.after_word; ++it)
				if(!(*it)->get_el()->is_white_space()) st.after_word = it->get();
		}
	}

	st.room.first = st.line == 0;
	st.room.right = self_size.render_width;
	if(fmt_ctx->has_floats()) fmt_ctx->get_line_left_right(top, self_size.render_width, st.room.left, st.room.right);

	positioned.push_back(st);
}

// As a neutral character in the text (UAX #9 W7, N1, N2): between two words of one direction it has theirs, otherwise the
// block's.
void yurba::html::render_item_inline_context::content_builder::find_directions()
{
	const bool rtl = owner.css().get_direction() == direction_rtl;
	if(positioned.empty() || (!rtl && !owner.src_el()->get_document()->has_rtl_text())) return;

	const bidi_class base = rtl ? bc_r : bc_l;
	bidi_class strong = base;
	bidi_class before = base;
	size_t waiting = 0; // the first of those whose next word hasn't come
	size_t noted = 0;

	auto next_word = [&](bidi_class dir)
	{
		for(; waiting < noted; waiting++)
		{
			auto& st = positioned[waiting];
			st.rtl = (st.rtl_before == (dir == bc_r) ? dir : base) == bc_r;
		}
	};

	go_inside_inline go_inside_inlines_selector;
	inline_or_positioned_selector select_inlines;
	elements_iterator inlines_iter(true, &go_inside_inlines_selector, &select_inlines);

	inlines_iter.process(owner.shared_from_this(),
	                     [&](const std::shared_ptr<render_item>& el, iterator_item_type item_type)
	                     {
							 if(item_type != iterator_item_type_child) return;

							 if(noted < positioned.size() && positioned[noted].el == el)
							 {
								 positioned[noted++].rtl_before = before == bc_r;
								 return;
							 }

							 if(el->is_break())
							 {
								 next_word(base);
								 strong = before = base;
								 return;
							 }

							 bidi_class dir = bidi_class_of(el);
							 if(dir == bc_n) return;

							 if(dir == bc_en)
								 dir = strong == bc_l ? bc_l : bc_r;
							 else
								 strong = dir;

							 next_word(dir);
							 before = dir;
						 });

	next_word(base);
}

// where the text goes on after this item of the line
yurba::html::pixel_t yurba::html::render_item_inline_context::content_builder::edge_after(const line_box& line, const line_box_item& after,
                                                                                          const positioned_static& st) const
{
	const line_box_item* last = &after;

	// the edges of an inline box are placed by its own direction
	const bool box_rtl = after.get_el()->css().get_direction() == direction_rtl;
	if(after.get_type() != line_box_item::type_text_part && st.rtl != box_rtl)
	{
		const bool end = after.get_type() == line_box_item::type_inline_end;
		for(const auto& item : line.m_items)
		{
			if(item->get_el() != after.get_el() || item.get() == &after) continue;
			if(end != (item->get_type() == line_box_item::type_inline_end)) last = item.get();
		}
	}

	pixel_t edge = st.rtl ? last->left() : last->right();
	if(st.rtl_before == st.rtl) return edge;

	// after words of the other direction: past all of them
	std::vector<const line_box_item*> items;
	for(const auto& item : line.m_items)
	{
		if(item->m_logical <= after.m_logical && item->get_type() == line_box_item::type_text_part) items.push_back(item.get());
	}

	std::ranges::sort(items, std::ranges::greater{}, &line_box_item::m_logical);
	for(const auto* item : items)
	{
		if(bidi_class_of(item->get_el()) == (st.rtl ? bc_r : bc_l)) break;
		if(item->get_el()->is_white_space()) continue;

		edge = st.rtl ? std::min(edge, item->left()) : std::max(edge, item->right());
	}

	return edge;
}

// once the lines are aligned
void yurba::html::render_item_inline_context::content_builder::place_positioned(const positioned_static& st)
{
	const auto& lines = owner.m_line_boxes;
	const bool rtl = owner.css().get_direction() == direction_rtl;

	auto put = [&](pixel_t x, pixel_t y, bool other_edge = false)
	{
		st.el->defer_static_render(x, y, self_size, other_edge);
	};

	const pixel_t end = lines.empty() ? 0_px : lines.back()->bottom();

	if(!st.el->css().is_inline_origin())
	{
		if(st.line >= lines.size()) return put(0_px, end);
		return put(0_px, st.line_empty ? lines[st.line]->top() : lines[st.line]->bottom());
	}

	const line_box_item* after = st.followed ? st.after : st.after_word;
	if(after)
	{
		// a float that came later may have moved it down
		for(size_t i = st.line; i < lines.size(); i++)
		{
			for(const auto& item : lines[i]->items())
			{
				if(item.get() != after) continue;

				const pixel_t edge = edge_after(*lines[i], *after, st);
				return put(rtl ? edge - self_size.render_width : edge, lines[i]->top(), st.rtl != rtl);
			}
		}
	}
	else if(st.line < lines.size())
	{
		const line_box_item* first = nullptr;
		for(const auto& item : lines[st.line]->items())
		{
			if(item->get_el()->is_white_space()) continue;
			if(!first || (rtl ? item->right() > first->right() : item->left() < first->left())) first = item.get();
		}

		if(first) return put(rtl ? first->right() - self_size.render_width : first->left(), lines[st.line]->top());
	}

	put(owner.empty_line_start(st.room, self_size), st.line < lines.size() ? lines[st.line]->top() : end);
}

// true if the space is dropped after another one
bool yurba::html::render_item_inline_context::content_builder::collapse_space(const std::shared_ptr<render_item>& el)
{
	// a pre-line newline is white space too, but never dropped
	if(el->is_break())
		was_space = true;
	else if(el->is_white_space())
	{
		if(was_space)
		{
			el->skip(true);
			if(!owner.m_line_boxes.empty()) owner.m_line_boxes.back()->collapsed_space(el);
			return true;
		}

		was_space = true;
	}
	else
		was_space = false;

	return false;
}

// rejoins splits made for another width: fragments shaped apart are wider
void yurba::html::render_item_inline_context::content_builder::split_word(const std::shared_ptr<render_item>& el) const
{
	auto* text = static_cast<el_text*>(el->src_el().get());
	const bool measuring = (self_size.size_mode & containing_block_context::size_mode_content) != 0 || render_item::measuring_min_content();
	const bool can_split = measuring ? text->wraps_in_min_content(el.get()) : text->wraps_anywhere(el.get());

	if(el->text_fragment())
	{
		size sz;
		text->piece_size(el, sz);

		if(!(sz.width > self_size.render_width && can_split) || el->text_fragment()->m_split_width != self_size.render_width)
		{
			text->join_overflow_split(el);
		}
	}

	if(!el->text_fragment() && can_split)
	{
		size sz;
		text->piece_size(el, sz);
		if(sz.width > self_size.render_width) text->split_for_overflow(el, self_size.render_width);
	}
}

void yurba::html::render_item_inline_context::content_builder::add_child(const std::shared_ptr<render_item>& el)
{
	auto pos = el->src_el()->css().get_position();
	if(pos == element_position_absolute || pos == element_position_fixed)
	{
		note_positioned(el);
		return;
	}

	if(skip_spaces && collapse_space(el)) return;

	if(el->src_el()->is_text() && (!el->text_fragment() || el->text_fragment()->m_overflow_split)) split_word(el);

	owner.place_inline(std::make_unique<line_box_item>(el), kids, fmt_ctx);

	if(!el->is_white_space() && !owner.m_line_boxes.empty())
	{
		for(auto& st : positioned)
		{
			if(st.line == owner.m_line_boxes.size() - 1) st.followed = true;
		}
	}
}

void yurba::html::render_item_inline_context::content_builder::add(const std::shared_ptr<render_item>& el, iterator_item_type item_type)
{
	switch(item_type)
	{
	case iterator_item_type_child:
		add_child(el);
		break;

	case iterator_item_type_start_parent:
		el->clear_inline_boxes();
		el->calc_outlines(self_size.render_width);
		owner.place_inline(std::make_unique<lbi_start>(el), kids, fmt_ctx);
		break;

	case iterator_item_type_end_parent:
		owner.place_inline(std::make_unique<lbi_end>(el), kids, fmt_ctx);
		break;
	}
}

void yurba::html::render_item_inline_context::lay_out_words(content_builder& content, const containing_block_context& self_size)
{
	split_for_layout(false);
	m_line_boxes.clear();

	go_inside_inline go_inside_inlines_selector;
	inline_or_positioned_selector select_inlines;
	elements_iterator inlines_iter(true, &go_inside_inlines_selector, &select_inlines);

	inlines_iter.process(shared_from_this(),
	                     [&](const std::shared_ptr<render_item>& el, iterator_item_type item_type) { content.add(el, item_type); });

	finish_last_box(true, self_size);
}

yurba::html::rendered_width yurba::html::render_item_inline_context::_render_content(pixel_t x, pixel_t y, bool second_pass,
                                                                                     const containing_block_context& self_size,
                                                                                     formatting_context* fmt_ctx)
{
	m_line_boxes.clear();
	m_rendered_width.reset();

	// balance/pretty relayout from this copy, so floats aren't added twice
	std::unique_ptr<formatting_context> before;
	{
		const int wrap = src_el()->css().get_text_wrap();

		if(!m_balancing && (wrap == text_wrap_balance || wrap == text_wrap_pretty))
		{
			before = std::make_unique<formatting_context>(*fmt_ctx);
		}
	}

	white_space ws = src_el()->css().get_white_space();
	bool skip_spaces = false;
	if(ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line)
	{
		skip_spaces = true;
	}

	content_builder content{*this, self_size, fmt_ctx, skip_spaces};

	text_flow flow;
	if(!can_flow(flow, self_size, fmt_ctx))
	{
		lay_out_words(content, self_size);
	}
	else if(text_check::on())
	{
		formatting_context same = *fmt_ctx;
		content_builder by_words{*this, self_size, &same, skip_spaces};
		lay_out_words(by_words, self_size);
		const auto words = text_check::take(m_line_boxes, m_rendered_width);

		flow = {};
		if(can_flow(flow, self_size, fmt_ctx))
		{
			m_line_boxes.clear();
			m_rendered_width.reset();
			lay_out_flow(flow, self_size, content.kids, fmt_ctx);
		}

		text_check::compare(*src_el(), static_cast<float>(self_size.render_width.value), words,
		                    text_check::take(m_line_boxes, m_rendered_width));
	}
	else
	{
		lay_out_flow(flow, self_size, content.kids, fmt_ctx);
	}

	content.find_directions();
	for(const auto& st : content.positioned)
		content.place_positioned(st);

	if(!m_line_boxes.empty())
	{
		if(collapse_top_margin())
		{
			pixel_t old_top = bx().m_margins.top;
			bxw().m_margins.top = std::max(m_line_boxes.front()->top_margin(), bx().m_margins.top);

			if(bx().m_margins.top != old_top)
			{
				fmt_ctx->update_floats(bx().m_margins.top - old_top, shared_from_this());
			}
		}

		if(collapse_bottom_margin())
		{
			bxw().m_margins.bottom = std::max(m_line_boxes.back()->bottom_margin(), bx().m_margins.bottom);
			m_pos.height = m_line_boxes.back()->bottom() - m_line_boxes.back()->bottom_margin();
		}
		else
		{
			m_pos.height = m_line_boxes.back()->bottom();
		}
	}

	{
		margin_strut own_bottom;
		own_bottom.add(bx().m_margins.bottom);
		fx_set(&flow_part::m_bottom_strut, own_bottom);
	}

	fx_set(&flow_part::m_collapsed_through,
	       m_line_boxes.empty() && m_pos.height == 0_px && margins_adjoin_children(true) && margins_adjoin_children(false, &self_size));

	// pretty is approximated by balancing when the last line is short
	const size_t lines = m_line_boxes.size();
	const int wrap = src_el()->css().get_text_wrap();
	const bool short_end = !m_line_boxes.empty() && m_line_boxes.back()->width() * 3 < self_size.render_width.value;

	if(before && (wrap == text_wrap_balance || (wrap == text_wrap_pretty && short_end)) && lines >= 2 && lines <= 6 &&
	   (ws == white_space_normal || ws == white_space_pre_line))
	{
		rendered_width ret = m_rendered_width;
		balance_lines(x, y, second_pass, self_size, fmt_ctx, lines, *before);
		return ret;
	}

	return m_rendered_width;
}

void yurba::html::render_item_inline_context::balance_lines(pixel_t x, pixel_t y, bool second_pass,
                                                            const containing_block_context& self_size, formatting_context* fmt_ctx,
                                                            size_t lines, const formatting_context& before)
{
	// probes use a copy of the context from before the first layout
	auto layout_with = [&](pixel_t width, formatting_context* ctx)
	{
		containing_block_context probe = self_size;
		probe.render_width = containing_block_context::typed_pixel(width, self_size.render_width.type);

		m_balancing = true;
		_render_content(x, y, second_pass, probe, ctx);
		m_balancing = false;

		return m_line_boxes.size();
	};

	const int gen = src_el()->get_document()->layout_generation();
	const pixel_t in_w = self_size.render_width.value;

	if(fx().m_balance_valid && fx().m_balance_gen == gen && fx().m_balance_in == in_w && fx().m_balance_lines == lines &&
	   !before.has_floats())
	{
		*fmt_ctx = before;
		m_align_extra = in_w - fx().m_balance_out;
		layout_with(fx().m_balance_out, fmt_ctx);
		m_align_extra = 0_px;
		return;
	}

	// the line count doesn't grow with width, so binary search
	pixel_t total = 0_px;
	pixel_t widest = 0_px;
	for(const auto& line : m_line_boxes)
	{
		total += line->width();
		widest = std::max(widest, line->width());
	}

	pixel_t low = std::max(0_px, total / pixel_t((float) lines) - 2_px);
	pixel_t high = self_size.render_width.value;
	if(widest + 1_px < high)
	{
		formatting_context probe_ctx = before;
		if(layout_with(widest + 1_px, &probe_ctx) <= lines) high = widest + 1_px;
	}

	if(low >= high) low = 0_px;

	for(int i = 0; i < 12 && high - low > 4_px; i++)
	{
		pixel_t mid = pixel_t((low.value() + high.value()) / 2);
		formatting_context probe_ctx = before;
		if(layout_with(mid, &probe_ctx) <= lines)
		{
			high = mid;
		}
		else
		{
			low = mid;
		}
	}

	*fmt_ctx = before;
	m_align_extra = self_size.render_width.value - high;
	layout_with(high, fmt_ctx);
	m_align_extra = 0_px;

	fxw().m_balance_valid = !before.has_floats();
	fxw().m_balance_gen = gen;
	fxw().m_balance_in = in_w;
	fxw().m_balance_lines = lines;
	fxw().m_balance_out = high;
}

void yurba::html::render_item_inline_context::fix_line_width(element_float flt, const containing_block_context& self_size,
                                                             formatting_context* fmt_ctx)
{
	split_for_layout();

	if(!m_line_boxes.empty())
	{
		auto el_front = m_line_boxes.back()->get_first_text_part();

		bool was_cleared = false;
		if(el_front && clears_floats(*el_front) && el_front->src_el()->css().get_clear() != clear_none)
		{
			if(el_front->src_el()->css().get_clear() == clear_both)
			{
				was_cleared = true;
			}
			else
			{
				if((flt == float_left && el_front->src_el()->css().get_clear() == clear_left) ||
				   (flt == float_right && el_front->src_el()->css().get_clear() == clear_right))
				{
					was_cleared = true;
				}
			}
		}

		if(!was_cleared)
		{
			std::list<std::unique_ptr<line_box_item>> items = m_line_boxes.back()->take_items();
			m_line_boxes.pop_back();

			bool saved = m_refitting;
			m_refitting = true;
			for(auto& item : items)
			{
				place_inline(std::move(item), self_size, fmt_ctx);
			}

			m_refitting = saved;
		}
		else
		{
			const pixel_t line_top = m_line_boxes.back()->top();

			pixel_t line_left = 0_px;
			pixel_t line_right = self_size.render_width;
			fmt_ctx->get_line_left_right(line_top, self_size.render_width, line_left, line_right);

			if(m_line_boxes.size() == 1)
			{
				const pixel_t space = first_line_space(self_size);
				if(css().get_direction() == direction_rtl)
					line_right -= space;
				else
					line_left += space;
			}

			auto items = m_line_boxes.back()->new_width(line_left, line_right);

			bool saved = m_refitting;
			m_refitting = true;
			for(auto& item : items)
			{
				place_inline(std::move(item), self_size, fmt_ctx);
			}

			m_refitting = saved;
		}
	}
}

std::list<std::unique_ptr<yurba::html::line_box_item>>
yurba::html::render_item_inline_context::finish_last_box(bool end_of_render, const containing_block_context& self_size)
{
	std::list<std::unique_ptr<line_box_item>> ret;

	if(!m_line_boxes.empty())
	{
		ret = m_line_boxes.back()->finish(end_of_render, self_size);

		if(m_line_boxes.back()->is_empty() && end_of_render)
		{
			m_line_boxes.pop_back();
		}
		else
		{
			m_rendered_width.merge(m_line_boxes.back()->get_rendered_width());
		}
	}

	return ret;
}

yurba::html::pixel_t yurba::html::render_item_inline_context::first_line_space(const containing_block_context& self_size) const
{
	pixel_t space = 0_px;
	if(auto* item = css().get_list_style_position() == list_style_position_inside ? marked_item(*this) : nullptr)
		space = item->inside_marker_width();

	if(pixel_t(css().get_text_indent().val()) != 0_px && has_first_line())
	{
		space += css().get_text_indent().calc_percent(self_size.width);
	}

	return space;
}

void yurba::html::render_item_inline_context::add_line(pixel_t top, pixel_t left, pixel_t width, const containing_block_context& self_size)
{
	const bool rtl = css().get_direction() == direction_rtl;
	const pixel_t space = m_line_boxes.empty() ? first_line_space(self_size) : 0_px;
	const pixel_t right = left + width;

	const bool first = m_line_boxes.empty();
	std::shared_ptr<html_tag> line_style;
	if(html_tag* tag = first ? src_el()->as_html_tag() : nullptr; tag && tag->has_first_line_rules())
		line_style = tag->pseudo_style(first_line_name(), true);

	const css_properties& style = line_style ? line_style->css() : css();
	m_line_boxes.emplace_back(std::make_unique<line_box>(top, rtl ? left : left + space, rtl ? right - space : right, style.line_height(),
	                                                     style.get_font_metrics(), css().get_text_align()));

	if(html_tag* item = first ? marked_item(*this) : nullptr)
	{
		if(const auto look = item->list_marker_look(); look.own && look.shown)
		{
			const bool inside = item->css().get_list_style_position() == list_style_position_inside;
			m_line_boxes.back()->set_marker(look.own->css().line_height(), look.own->css().get_font_metrics(), inside);
		}
	}
	if(m_align_extra != 0_px) m_line_boxes.back()->set_align_extra(m_align_extra);
	m_line_boxes.back()->set_rtl(rtl, self_size.render_width.value - right + space);
}

yurba::html::pixel_t yurba::html::render_item_inline_context::new_box(const std::unique_ptr<line_box_item>& el,
                                                                      const containing_block_context& self_size,
                                                                      formatting_context* fmt_ctx)
{
	auto items = finish_last_box(false, self_size);

	pixel_t line_top = 0_px;
	if(!m_line_boxes.empty())
	{
		line_top = m_line_boxes.back()->bottom();
	}

	if(clears_floats(*el->get_el())) line_top = fmt_ctx->get_cleared_top(el->get_el(), line_top);

	formatting_context::el_position el_pos;
	el_pos.container_width = self_size.render_width;
	el_pos.el_pos = el->pos();
	el_pos.el_pos.y = line_top;
	el_pos.el_pos.x = 0;
	if(m_line_boxes.empty()) el_pos.el_pos.width += first_line_space(self_size);

	auto new_pos = fmt_ctx->place_to_left(el_pos);

	add_line(new_pos.top, new_pos.left, new_pos.width, self_size);

	for(auto& it : items)
	{
		m_line_boxes.back()->add_item(std::move(it));
	}

	return new_pos.top;
}

// content box: render_width, not width, with border-box sizing
void yurba::html::render_item_inline_context::measure_atomic(line_box_item& item, const containing_block_context& self_size,
                                                             formatting_context* fmt_ctx)
{
	// the line reads the box's baseline
	const size_only_scope whole(false);

	pixel_t min_rendered_width;
	const auto& el_width = item.get_el()->src_el()->css().get_width();

	if(el_width.is_predefined() && el_width.predef() == width_auto && intrinsic_used("inline") && item.get_el()->fits_by_intrinsic())
	{
		auto s = item.get_el()->intrinsic(self_size, fmt_ctx);
		pixel_t fit = std::min(s.max_content, std::max(s.min_content, static_cast<pixel_t>(self_size.render_width)));

		min_rendered_width = item.get_el()->render_fit(0_px, 0_px, self_size, fit, fmt_ctx).natural_width;
	}
	else
	{
		min_rendered_width = item.get_el()->render(0_px, 0_px, self_size.new_width(self_size.render_width), fmt_ctx).natural_width;

		if(min_rendered_width < item.get_el()->width() && el_width.is_predefined())
		{
			item.get_el()->render(0_px, 0_px, self_size.new_width(min_rendered_width), fmt_ctx);
		}
	}

	item.set_rendered_min_width(min_rendered_width);
}

// a nowrap span's whole text moves to the next line
static void set_nowrap_run(yurba::html::line_box_item& item, const yurba::html::el_text* text, const yurba::html::element& par,
                           yurba::html::pixel_t avail)
{
	using namespace yurba::html;

	pixel_t run = 0_px;
	bool first = true;
	for(const auto& child : par.children())
	{
		if(!child->is_text()) continue;
		if(first && child->is_white_space()) continue;
		if(first && child.get() != text) break;

		auto* piece = item.get_el()->as_text();
		if(first && piece && piece->has_piece())
		{
			const std::string& t = text->display_text();
			size_t lead = t.find_first_not_of(" \t\n\r\f");
			if(piece->m_piece != render_text::piece_word || piece->m_piece_begin != lead) break;
		}

		first = false;

		size csz;
		child->get_content_size(csz, avail);
		run += csz.width;
	}

	item.set_run_width(run);
}

void yurba::html::render_item_inline_context::measure_text(line_box_item& item, const containing_block_context& self_size)
{
	yurba::html::size sz;

	if(auto* frag = item.get_el()->text_fragment())
	{
		auto* text = static_cast<el_text*>(item.get_el()->src_el().get());
		text->measure_fragment(*frag);
		frag->m_frag_flags &= ~(render_text::frag_show_hyphen | render_text::frag_hyphen_outside);
		sz = frag->m_frag_size;

		frag->m_glued_width = 0_px;
		if(!frag->glue_next().empty())
		{
			pixel_t w = sz.width;
			for(const auto& weak : frag->glue_next())
			{
				if(auto next = weak.lock())
				{
					text->measure_fragment(*next);
					w += next->m_frag_size.width;
				}
			}

			frag->m_glued_width = w;
		}

		item.set_rendered_min_width(sz.width + frag->m_hyphen_width);
	}
	else
	{
		auto* text = dynamic_cast<el_text*>(item.get_el()->src_el().get());
		if(text)
			text->piece_size(item.get_el(), sz);
		else
			item.get_el()->src_el()->get_content_size(sz, self_size.render_width);

		item.set_rendered_min_width(text && text->wraps_in_min_content(item.get_el().get())
		                                ? std::min(sz.width, text->widest_character_width(item.get_el().get()))
		                                : sz.width);
		item.set_rendered_natural_width(sz.width);

		auto par = text ? text->parent() : nullptr;
		auto ws = src_el()->css().get_white_space();

		if(par && !item.get_el()->is_white_space() && ws != white_space_nowrap && ws != white_space_pre &&
		   (par->css().get_white_space() == white_space_nowrap || par->css().get_white_space() == white_space_pre))
			set_nowrap_run(item, text, *par, self_size.render_width);
	}

	item.get_el()->pos() = sz;
}

// a first word that doesn't fit beside floats moves the line down, CSS 2.2 §9.5
void yurba::html::render_item_inline_context::move_below_floats(const line_box_item& item, const containing_block_context& self_size,
                                                                formatting_context* fmt_ctx)
{
	auto& line = m_line_boxes.back();
	pixel_t need = line->width() + item.width();
	pixel_t avail = line->line_right() - line->left();

	if(need > avail && avail < self_size.render_width)
	{
		formatting_context::el_position el_pos;
		el_pos.container_width = self_size.render_width;
		el_pos.el_pos = item.get_el()->pos();
		el_pos.el_pos.y = line->top();
		el_pos.el_pos.x = 0;
		el_pos.el_pos.width = need;

		auto new_pos = fmt_ctx->place_to_left(el_pos);
		if(new_pos.top > line->top())
		{
			auto carried = line->take_items();
			m_line_boxes.pop_back();
			add_line(new_pos.top, new_pos.left, new_pos.width, self_size);

			for(auto& it : carried)
				m_line_boxes.back()->add_item(std::move(it));
		}
	}
}

void yurba::html::render_item_inline_context::place_inline(std::unique_ptr<line_box_item> item, const containing_block_context& self_size,
                                                           formatting_context* fmt_ctx)
{
	if(item->get_el()->src_el()->css().get_display() == display_none)
	{
		return;
	}

	if(item->get_el()->src_el()->is_float())
	{
		pixel_t line_top = 0_px;
		if(!m_line_boxes.empty())
		{
			line_top = m_line_boxes.back()->top();
		}

		auto rw = place_float(item->get_el(), line_top, self_size, fmt_ctx);
		m_rendered_width.merge(rw);
		return;
	}

	if(item->get_type() == line_box_item::type_text_part)
	{
		if(item->get_el()->src_el()->is_inline_box())
			measure_atomic(*item, self_size, fmt_ctx);
		else if(item->get_el()->src_el()->css().get_display() == display_inline_text)
			measure_text(*item, self_size);
	}

	// an inline box's end edge stays with the word before it: when the edge doesn't fit, both go to the next line
	if(item->get_type() == line_box_item::type_inline_end && item->width() > 0_px && !m_line_boxes.empty() &&
	   !is_one_of(src_el()->css().get_white_space(), white_space_nowrap, white_space_pre))
	{
		auto tail = m_line_boxes.back()->take_tail_for_edge(item->width());
		if(!tail.empty())
		{
			new_box(item, self_size, fmt_ctx);

			for(auto& t : tail)
				m_line_boxes.back()->add_item(std::move(t));
		}
	}

	bool add_box = true;

	if(!m_line_boxes.empty() && item->get_type() == line_box_item::type_text_part && !m_line_boxes.back()->get_last_text_part() &&
	   !item->get_el()->is_break() && !item->get_el()->is_white_space() && !m_balancing && !m_refitting &&
	   (self_size.size_mode & containing_block_context::size_mode_content) == 0 && !render_item::measuring_min_content())
	{
		move_below_floats(*item, self_size, fmt_ctx);
	}

	if(!m_line_boxes.empty())
	{
		m_line_boxes.back()->fit_tab(*item);
		if(m_line_boxes.back()->can_hold(item, src_el()->css().get_white_space()))
		{
			add_box = false;
		}
		else if(((self_size.size_mode & containing_block_context::size_mode_content) || render_item::measuring_min_content()) &&
		        item->get_type() == line_box_item::type_text_part)
		{
			// for min-content only overflow-wrap: anywhere breaks an earlier split
			auto* frag = item->get_el()->text_fragment();
			if(frag && (frag->m_frag_flags & render_text::frag_glue) && item->get_el()->src_el()->is_text() &&
			   !static_cast<el_text*>(item->get_el()->src_el().get())->wraps_in_min_content(item->get_el().get()))
			{
				add_box = false;
			}
		}
	}

	if(add_box)
	{
		std::list<std::unique_ptr<line_box_item>> tail;
		auto ws = src_el()->css().get_white_space();

		if(!m_line_boxes.empty() && ws != white_space_nowrap && ws != white_space_pre)
		{
			tail = m_line_boxes.back()->take_glued_tail(item);
		}

		new_box(item, self_size, fmt_ctx);

		for(auto& t : tail)
			m_line_boxes.back()->add_item(std::move(t));

		// the word it took along fills the line
		m_line_boxes.back()->fit_tab(*item);
		if(breaks_after_itself(item->get_el()) && !m_line_boxes.back()->can_hold(item, ws)) new_box(item, self_size, fmt_ctx);
	}

	if(!item->get_el()->src_el()->is_inline())
	{
		if(m_line_boxes.size() == 1)
		{
			if(collapse_top_margin())
			{
				pixel_t shift = item->get_el()->margin_top();

				if(shift >= 0_px)
				{
					m_line_boxes.back()->y_shift(-shift);
				}
			}
		}
		else
		{
			const pixel_t prev_margin = m_line_boxes[m_line_boxes.size() - 2]->bottom_margin();
			const pixel_t shift = std::min(prev_margin, item->get_el()->margin_top());

			if(shift >= 0_px)
			{
				m_line_boxes.back()->y_shift(-shift);
			}
		}
	}

	m_line_boxes.back()->add_item(std::move(item));
}

void yurba::html::render_item_inline_context::apply_vertical_align()
{
	const int va = src_el()->css().get_vertical_align();
	if(va != va_middle && va != va_bottom) return;

	// floats are content too: they move with the lines, and a cell holding only a float centres it (Chrome; YouTube's
	// settings toggles)
	auto is_float = [](const std::shared_ptr<render_item>& child)
	{
		return child->src_el()->css().get_float() != float_none;
	};

	bool any = !m_line_boxes.empty();
	pixel_t content_height = any ? m_line_boxes.back()->bottom() : 0_px;
	for(const auto& child : m_children)
	{
		if(!is_float(child)) continue;

		content_height = std::max(content_height, child->bottom());
		any = true;
	}

	if(!any || m_pos.height <= content_height) return;

	const pixel_t add = va == va_middle ? (m_pos.height - content_height) / 2 : m_pos.height - content_height;
	for(auto& box : m_line_boxes)
		box->y_shift(add);

	for(auto& child : m_children)
	{
		if(is_float(child)) child->pos().y += add;
	}
}

yurba::html::pixel_t yurba::html::render_item_inline_context::get_first_baseline()
{
	pixel_t bl;
	if(!m_line_boxes.empty())
	{
		const auto& line = m_line_boxes.front();
		bl = line->bottom() - line->baseline() + content_offset_top();
	}
	else
	{
		bl = height() - margin_bottom();
	}

	return bl;
}

yurba::html::pixel_t yurba::html::render_item_inline_context::get_last_baseline()
{
	pixel_t bl;

	if(baseline_is_bottom_edge()) return height() - margin_bottom();

	if(!m_line_boxes.empty())
	{
		const auto& line = m_line_boxes.back();
		bl = line->bottom() - line->baseline() + content_offset_top();
	}
	else
	{
		bl = height();
	}

	return bl;
}

bool yurba::html::render_item_inline_context::predict_empty(pixel_t cb_width)
{
	calc_outlines(cb_width);
	if(!margins_adjoin_children(true) || !margins_adjoin_children(false)) return false;

	const auto& mh = css().get_min_height();
	if(!mh.is_predefined() && mh.val() != 0) return false;

	std::function<bool(const std::shared_ptr<render_item>&)> empty = [&](const std::shared_ptr<render_item>& el)
	{
		const auto& c = el->src_el()->css();

		if(c.get_display() == display_none || c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
		{
			return true;
		}

		if(c.get_float() != float_none) return true;

		if(el->src_el()->is_text())
		{
			return el->is_white_space() && is_one_of(c.get_white_space(), white_space_normal, white_space_nowrap);
		}

		if(c.get_display() != display_inline || el->src_el()->is_replaced() || el->src_el()->tag() == _br_) return false;

		el->calc_outlines(cb_width);

		if(el->get_paddings().left != 0_px || el->get_paddings().right != 0_px || el->get_borders().left != 0_px ||
		   el->get_borders().right != 0_px || el->get_margins().left != 0_px || el->get_margins().right != 0_px)
		{
			return false;
		}

		for(const auto& ch : el->children())
		{
			if(!empty(ch)) return false;
		}

		return true;
	};

	for(const auto& el : m_children)
	{
		if(!empty(el)) return false;
	}

	return true;
}
