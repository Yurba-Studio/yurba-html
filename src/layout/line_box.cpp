#include "html.h"
#include "line_box_internal.h"
#include "el_text.h"
#include "render_inline.h"
#include "element.h"
#include "types.h"
#include <algorithm>

yurba::html::line_box_item::~line_box_item() = default;

void yurba::html::line_box_item::place_to(pixel_t x, pixel_t y)
{
	m_element->pos().x = x + m_element->content_offset_left();
	m_element->pos().y = y + m_element->content_offset_top();
}

yurba::html::position& yurba::html::line_box_item::pos()
{
	return m_element->pos();
}

yurba::html::pixel_t yurba::html::line_box_item::width() const
{
	return m_element->width();
}

yurba::html::pixel_t yurba::html::line_box_item::top() const
{
	return m_element->top();
}

yurba::html::pixel_t yurba::html::line_box_item::bottom() const
{
	return m_element->bottom();
}

yurba::html::pixel_t yurba::html::line_box_item::right() const
{
	return m_element->right();
}

yurba::html::pixel_t yurba::html::line_box_item::left() const
{
	return m_element->left();
}

yurba::html::pixel_t yurba::html::line_box_item::height() const
{
	return m_element->height();
}

void yurba::html::line_box_item::y_shift(pixel_t shift)
{
	m_element->y_shift(shift);
}

yurba::html::lbi_start::lbi_start(const std::shared_ptr<render_item>& element, bool end) : line_box_item(element)
{
	const css_properties& css = m_element->src_el()->css();
	const bool rtl = css.get_direction() == direction_rtl;
	if(rtl) m_element->src_el()->get_document()->note_rtl_text();

	m_on_left = end == rtl;
	m_pos.height = css.get_font_metrics().height;
	m_pos.width = m_on_left ? m_element->content_offset_left() : m_element->content_offset_right();
}

yurba::html::lbi_start::~lbi_start() = default;

void yurba::html::lbi_start::y_shift(pixel_t shift)
{
	for(int i = m_first_box; i < m_end_box; i++)
		m_element->shift_inline_box(i, shift);
}

void yurba::html::lbi_start::place_to(pixel_t x, pixel_t y)
{
	m_pos.x = m_on_left ? x + m_element->content_offset_left() : x;
	m_pos.y = y;
}

yurba::html::pixel_t yurba::html::lbi_start::width() const
{
	return m_pos.width;
}

yurba::html::pixel_t yurba::html::lbi_start::top() const
{
	return m_pos.y;
}

yurba::html::pixel_t yurba::html::lbi_start::bottom() const
{
	return m_pos.y + m_pos.height;
}

yurba::html::pixel_t yurba::html::lbi_start::right() const
{
	return m_on_left ? m_pos.x : m_pos.x + m_pos.width;
}

yurba::html::pixel_t yurba::html::lbi_start::left() const
{
	return m_on_left ? m_pos.x - m_element->content_offset_left() : m_pos.x;
}

yurba::html::pixel_t yurba::html::lbi_start::border_left() const
{
	return m_on_left ? left() + m_element->margin_left() : left();
}

yurba::html::pixel_t yurba::html::lbi_start::border_right() const
{
	return m_on_left ? right() : right() - m_element->margin_right();
}

yurba::html::pixel_t yurba::html::lbi_start::height() const
{
	return m_pos.height;
}

yurba::html::lbi_end::lbi_end(const std::shared_ptr<render_item>& element) : lbi_start(element, true)
{
}

yurba::html::lbi_end::~lbi_end() = default;

yurba::html::lbi_continue::lbi_continue(const std::shared_ptr<render_item>& element) : lbi_start(element)
{
	m_pos.height = m_element->src_el()->css().get_font_metrics().height;
	m_pos.width = 0;
}

yurba::html::lbi_continue::~lbi_continue() = default;

void yurba::html::lbi_continue::place_to(pixel_t x, pixel_t y)
{
	m_pos.x = x;
	m_pos.y = y;
}

yurba::html::pixel_t yurba::html::lbi_continue::right() const
{
	return m_pos.x;
}

yurba::html::pixel_t yurba::html::lbi_continue::left() const
{
	return m_pos.x;
}

yurba::html::pixel_t yurba::html::lbi_continue::width() const
{
	return 0_px;
}

void yurba::html::line_box::fit_tab(line_box_item& item) const
{
	if(item.get_type() != line_box_item::type_text_part) return;

	const auto& ri = item.get_el();
	const auto* t = ri->as_text();
	if(!t || t->m_piece != render_text::piece_tab || t->line_pieces() || ri->is_white_space()) return;

	const auto* text = dynamic_cast<const el_text*>(ri->src_el().get());
	if(!text) return;

	const pixel_t width = text->tab_width((m_rtl ? m_rtl_start : m_left) + m_width);
	ri->pos().width = width;
	item.set_rendered_min_width(width);
	item.set_rendered_natural_width(width);
}

void yurba::html::line_box::add_item(std::unique_ptr<line_box_item> item)
{
	item->get_el()->skip(false);

	bool add = true;
	switch(item->get_type())
	{
	case line_box_item::type_text_part:
		if(item->get_el()->is_white_space() && !item->get_el()->is_break())
		{
			add = !has_no_text() && !have_last_space();
		}
		break;

	case line_box_item::type_inline_start:
	case line_box_item::type_inline_end:
	case line_box_item::type_inline_continue:
		add = true;
		break;
	}

	if(add)
	{
		restore_logical();
		fit_tab(*item);

		item->m_logical = m_next_logical++;
		item->place_to(m_left + m_width, m_top);

		m_width += item->width();
		m_height = std::max(m_height, item->get_el()->height());
		m_items.emplace_back(std::move(item));
	}
	else
	{
		item->get_el()->skip(true);
		collapsed_space(item->get_el());
	}
}

void yurba::html::line_box::collapsed_space(const std::shared_ptr<render_item>& space)
{
	if(is_one_of(break_white_space(space), white_space_nowrap, white_space_pre)) return;

	for(auto it = m_items.rbegin(); it != m_items.rend(); ++it)
	{
		if((*it)->get_type() != line_box_item::type_text_part) continue;

		(*it)->m_wraps_after = true;
		break;
	}
}

void yurba::html::line_box::restore_logical()
{
	if(!m_reordered) return;

	m_reordered = false;
	m_items.sort([](const std::unique_ptr<line_box_item>& a, const std::unique_ptr<line_box_item>& b)
	             { return a->m_logical < b->m_logical; });

	pixel_t x = m_left;
	for(auto& it : m_items)
	{
		it->place_to(x, it->pos().y);
		x += it->width();
	}
}

std::shared_ptr<yurba::html::render_item> yurba::html::line_box::get_first_text_part() const
{
	for(const auto& item : m_items)
	{
		if(item->get_type() == line_box_item::type_text_part)
		{
			return item->get_el();
		}
	}

	return nullptr;
}

std::shared_ptr<yurba::html::render_item> yurba::html::line_box::get_last_text_part() const
{
	for(auto iter = m_items.rbegin(); iter != m_items.rend(); iter++)
	{
		if((*iter)->get_type() == line_box_item::type_text_part)
		{
			return (*iter)->get_el();
		}
	}

	return nullptr;
}

bool yurba::html::line_box::text_extent(const element* text, pixel_t& left, pixel_t& right) const
{
	bool found = false;
	for(const auto& item : m_items)
	{
		const auto& ri = item->get_el();
		if(item->get_type() != line_box_item::type_text_part || !ri || ri->skip() || ri->src_el().get() != text) continue;

		left = found ? std::min(left, ri->pos().left()) : ri->pos().left();
		right = found ? std::max(right, ri->pos().right()) : ri->pos().right();
		found = true;
	}
	return found;
}

std::optional<yurba::html::line_box::ellipsis_place> yurba::html::line_box::find_ellipsis(pixel_t left, pixel_t right, bool rtl,
                                                                                          pixel_t width, bool always) const
{
	if(m_right > m_left)
	{
		left = std::max(left, m_left);
		right = std::min(right, m_right);
	}

	// under a pixel of overflow is rounding
	const auto too_long = [&](const std::unique_ptr<line_box_item>& item)
	{
		const auto& ri = item->get_el();
		if(item->get_type() != line_box_item::type_text_part || ri->skip() || ri->is_white_space()) return false;

		return rtl ? ri->pos().left() < left - 1_px : ri->pos().right() > right + 1_px;
	};
	if(!always && std::ranges::none_of(m_items, too_long)) return std::nullopt;

	ellipsis_place place;
	place.at = rtl ? left + width : right - width;

	// the distances are from the line's start
	const pixel_t limit = rtl ? right - place.at : place.at - left;
	pixel_t best = 0_px;
	pixel_t first = 0_px;
	bool any = false;
	auto consider = [&](const render_item* ri, const position& box, size_t begin)
	{
		const pixel_t from = rtl ? right - box.right() : box.left() - left;
		first = any ? std::min(first, from) : from;
		if(!any || (from <= limit && (from >= best || best > limit)) || (best > limit && from < best))
		{
			place.after = ri;
			place.after_begin = begin;
			best = from;
		}
		any = true;
	};

	for(const auto& item : m_items)
	{
		const auto& ri = item->get_el();
		if(item->get_type() != line_box_item::type_text_part || ri->skip() || !ri->src_el()->is_text()) continue;

		const auto* text = ri->as_text();
		const auto* pieces = text ? text->line_pieces() : nullptr;
		if(!pieces)
		{
			consider(ri.get(), ri->pos(), 0);
			continue;
		}

		for(const auto& piece : *pieces)
		{
			if(!piece.skip) consider(ri.get(), text->line_piece_pos(piece), piece.begin);
		}
	}

	if(!any) return std::nullopt;

	place.after_is_first = best == first;
	return place;
}

bool yurba::html::line_box::can_hold(const std::unique_ptr<line_box_item>& item, white_space ws) const
{
	if(!item->get_el()->src_el()->is_inline())
	{
		return false;
	}

	if(item->get_type() == line_box_item::type_text_part)
	{
		if(item->get_el()->is_break() && item->get_el()->css().get_clear() != clear_none)
		{
			return false;
		}

		auto last_el = get_last_text_part();

		if(!last_el)
		{
			return true;
		}

		if(last_el->is_break() && last_el->css().get_clear() == clear_none)
		{
			return false;
		}

		if(item->get_el()->is_break())
		{
			return true;
		}

		const bool space_breaks = breaks_after_itself(item->get_el());
		if(ws == white_space_nowrap || ws == white_space_pre ||
		   (item->get_el()->is_space() && !space_breaks &&
		    (ws == white_space_pre_wrap || break_white_space(item->get_el()) == white_space_pre_wrap)))
		{
			return true;
		}

		if(auto* part = item->get_el()->text_fragment(); part && (part->m_frag_flags & render_text::frag_direction)) return true;

		// a collapsible space at the line's end hangs and is removed
		if((ws == white_space_normal || ws == white_space_pre_line) && item->get_el()->is_white_space() &&
		   item->get_el()->src_el()->is_text())
		{
			// except a segment break, which would add scrollable overflow
			auto* t = item->get_el()->as_text();
			if(!t || !t->has_piece() || t->m_piece != render_text::piece_newline) return true;
		}

		// a nowrap inline doesn't break at its spaces, the one it ends with included
		auto no_wrap = [](const std::shared_ptr<render_item>& ri)
		{
			auto w = break_white_space(ri);
			return w == white_space_nowrap || w == white_space_pre;
		};

		bool last_space = last_el->is_white_space();
		bool item_no_wrap = no_wrap(item->get_el());
		bool last_holds = no_wrap(last_el);

		if(last_holds && last_space)
		{
			for(auto it = m_items.rbegin(); it != m_items.rend(); ++it)
			{
				if((*it)->get_type() != line_box_item::type_text_part) continue;
				if((*it)->m_wraps_after) last_holds = false;

				break;
			}
		}

		const bool unbroken = last_holds || (item_no_wrap && !last_space);
		if(unbroken && !is_word(item) && !is_atomic(item->get_el()))
		{
			return true;
		}

		pixel_t width = item->width();
		if(auto* frag = item->get_el()->text_fragment())
		{
			if(frag->m_frag_flags & render_text::frag_hyphen) width += frag->m_hyphen_width;
			if(frag->m_glued_width > width) width = frag->m_glued_width;
		}

		width = std::max(width, item->get_run_width());

		// 1/64px slack: a line as wide as its max-content must hold its words
		if(m_left + m_width + width > m_right + pixel_t(1.0f / 64))
		{
			// what can't break off here goes to the next line with what it is glued to, from the last opportunity on
			if(unbroken) return !has_break_before(item->get_el());

			const auto& css = item->get_el()->css();
			if(space_breaks && (css.get_overflow_wrap() != overflow_wrap_normal || css.get_word_break() == word_break_break_word))
				return false;

			// a word glued to all before it overflows, unless overflow-wrap may break it anywhere; so does the first
			// part of a word with breaks inside ("/b-" after "a")
			auto* frag = item->get_el()->text_fragment();
			const bool first = !frag || frag->m_frag_begin == (frag->has_piece() ? frag->m_piece_begin : 0);
			auto* text = is_word(item) && first ? dynamic_cast<el_text*>(item->get_el()->src_el().get()) : nullptr;

			return text && !text->wraps_anywhere(item->get_el().get()) && !has_break_before(item->get_el());
		}
	}

	return true;
}

bool yurba::html::line_box::have_last_space() const
{
	auto last_el = get_last_text_part();

	if(last_el)
	{
		return last_el->is_white_space() || last_el->is_break();
	}

	return false;
}

bool yurba::html::line_box::is_empty() const
{
	if(!has_no_text()) return false;

	for(const auto& item : m_items)
	{
		const auto type = item->get_type();
		if((type == line_box_item::type_inline_start || type == line_box_item::type_inline_end) && item->width() > 0_px) return false;
	}

	return true;
}

bool yurba::html::line_box::has_no_text() const
{
	if(m_items.empty())
	{
		return true;
	}

	if(m_items.size() == 1 && m_items.front()->get_el()->is_break() && m_items.front()->get_el()->src_el()->css().get_clear() != clear_none)
	{
		return true;
	}

	for(const auto& el : m_items)
	{
		if(el->get_type() == line_box_item::type_text_part)
		{
			if(!el->get_el()->skip() || el->get_el()->is_break())
			{
				return false;
			}
		}
	}

	return true;
}

yurba::html::pixel_t yurba::html::line_box::baseline() const
{
	return m_baseline;
}

yurba::html::pixel_t yurba::html::line_box::top_margin() const
{
	return 0_px;
}

yurba::html::pixel_t yurba::html::line_box::bottom_margin() const
{
	return 0_px;
}

void yurba::html::line_box::y_shift(pixel_t shift)
{
	m_top += shift;

	for(auto& el : m_items)
	{
		el->y_shift(shift);
	}
}

bool yurba::html::line_box::is_break_only() const
{
	if(m_items.empty())
	{
		return false;
	}

	bool break_found = false;

	for(auto iter = m_items.rbegin(); iter != m_items.rend(); iter++)
	{
		if((*iter)->get_type() == line_box_item::type_text_part)
		{
			if((*iter)->get_el()->is_break())
			{
				break_found = true;
			}
			else if(!(*iter)->get_el()->skip())
			{
				return false;
			}
		}
	}

	return break_found;
}

std::list<std::unique_ptr<yurba::html::line_box_item>> yurba::html::line_box::new_width(pixel_t left, pixel_t right)
{
	std::list<std::unique_ptr<line_box_item>> ret_items;
	pixel_t add = left - m_left;

	if(add != 0_px)
	{
		m_rtl_start += m_right - right;
		m_left = left;
		m_right = right;
		m_width = 0_px;

		auto remove_begin = m_items.end();
		auto i = m_items.begin();
		i++;

		while(i != m_items.end())
		{
			if(!(*i)->get_el()->skip())
			{
				if(m_left + m_width + (*i)->width() > m_right)
				{
					remove_begin = i;
					break;
				}

				(*i)->pos().x += add;
				m_width += (*i)->get_el()->width();
			}

			i++;
		}

		ret_items.splice(ret_items.end(), m_items, remove_begin, m_items.end());
	}

	return ret_items;
}
