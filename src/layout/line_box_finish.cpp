#include "html.h"
#include "line_box_internal.h"
#include "render_inline.h"
#include "document_container.h"
#include <algorithm>
#include <cmath>

namespace yurba::html
{
	// vertical-align length; a percentage is of the box's line height
	static pixel_t va_raise(const css_properties& css)
	{
		if(css.get_vertical_align() != va_length) return 0;
		return css.get_va_shift().calc_percent(css.line_height().computed_value);
	}

	static double line_scale(const std::list<std::unique_ptr<line_box_item>>& items)
	{
		return items.empty() ? 1 : items.front()->get_el()->src_el()->device_pixel_ratio();
	}

	bool line_box::has_strut() const
	{
		if(m_items.empty()) return false;

		auto doc = m_items.front()->get_el()->src_el()->get_document();
		return doc && doc->mode() == no_quirks_mode;
	}

	// vertical lines align the middles of their fonts and boxes, not the alphabetic baselines
	static bool has_central_baseline(const std::list<std::unique_ptr<line_box_item>>& items)
	{
		if(items.empty()) return false;

		// the block's writing mode; an inline-block inside may differ
		auto block = items.front()->get_el()->src_el()->parent();
		while(block && is_one_of(block->css().get_display(), display_inline, display_inline_text))
			block = block->parent();

		return block && is_one_of(block->css().get_writing_mode(), writing_mode_vertical_rl, writing_mode_vertical_lr) &&
		       is_one_of(block->css().get_text_orientation(), text_orientation_mixed, text_orientation_upright);
	}

	pixel_t line_box::calc_va_baseline(const va_context& current, vertical_align va, pixel_t over, pixel_t under, pixel_t raise)
	{
		switch(va)
		{
		case va_length:
			return current.baseline - raise;
		case va_super:
			return current.baseline - current.fm.super_shift;
		case va_sub:
			return current.baseline + current.fm.sub_shift;
		case va_middle:
			// the box's middle at half the parent's x-height
			return current.baseline - current.fm.x_height / 2_px + (over - under) / 2_px;
		case va_baseline_middle:
			return current.baseline + (over - under) / 2_px;
		case va_text_top:
			return current.baseline - (current.fm.ascent - current.fm.content_inset_top) + over;
		case va_text_bottom:
			return current.baseline + (current.fm.descent - current.fm.content_inset_bottom) - under;
		default:
			return current.baseline;
		}
	}

	void line_box::drop_line_end(std::list<std::unique_ptr<line_box_item>>& next_line)
	{
		bool break_dropped = false;

		while(!m_items.empty())
		{
			if(m_items.back()->get_type() == line_box_item::type_text_part)
			{
				if(m_items.back()->get_el()->is_break() || m_items.back()->get_el()->is_white_space())
				{
					break_dropped = break_dropped || m_items.back()->get_el()->is_break();
					m_width -= m_items.back()->width();
					m_items.back()->get_el()->skip(true);
					m_items.pop_back();
				}
				else
				{
					break;
				}
			}
			// a box with a break in it starts on this line
			else if(m_items.back()->get_type() == line_box_item::type_inline_start && !break_dropped)
			{
				m_width -= m_items.back()->width();

				// taken from the back, so to the front: reversed, the first end closed the outermost box
				next_line.emplace_front(std::move(m_items.back()));
				m_items.pop_back();
			}
			else
			{
				break;
			}
		}

		// a trailing space inside an inline box that ends with the line, "<b>word </b>"
		for(auto it = m_items.end(); it != m_items.begin();)
		{
			--it;
			if((*it)->get_type() == line_box_item::type_inline_end || (*it)->get_el()->is_break()) continue;
			if((*it)->get_type() != line_box_item::type_text_part || !(*it)->get_el()->is_white_space()) break;

			const pixel_t w = (*it)->width();
			(*it)->get_el()->skip(true);
			m_width -= w;
			it = m_items.erase(it);

			for(auto after = it; after != m_items.end(); ++after)
				(*after)->pos().x -= w;
		}
	}

	void line_box::drop_last_line_end()
	{
		auto iter = m_items.rbegin();
		while(iter != m_items.rend())
		{
			if((*iter)->get_type() == line_box_item::type_text_part && !(*iter)->get_el()->is_break())
			{
				if((*iter)->get_el()->is_white_space())
				{
					(*iter)->get_el()->skip(true);
					m_width -= (*iter)->width();

					// a space may sit before an inline_end marker
					if(iter != m_items.rbegin())
					{
						auto r_iter = iter;
						r_iter--;

						while(true)
						{
							(*r_iter)->pos().x -= (*iter)->width();
							if(r_iter == m_items.rbegin())
							{
								break;
							}

							r_iter--;
						}
					}

					iter = decltype(iter)(m_items.erase(std::next(iter).base()));
				}
				else
				{
					break;
				}
			}
			else
			{
				iter++;
			}
		}
	}

	// a line that ends at a soft hyphen shows the hyphen; the block's last line does too when its text ends with one,
	// not one a <br> ends (Chrome's). There the hyphen is the line's alone: no rect of the text or its inline has it.
	void line_box::show_hyphen(bool last_box)
	{
		for(auto it = m_items.rbegin(); it != m_items.rend(); ++it)
		{
			if((*it)->get_type() == line_box_item::type_inline_end) continue;

			if((*it)->get_type() == line_box_item::type_text_part)
			{
				auto* frag = (*it)->get_el()->text_fragment();
				if(frag && (frag->m_frag_flags & render_text::frag_hyphen) && frag->m_hyphen_width > 0_px)
				{
					frag->m_frag_flags |= render_text::frag_show_hyphen;
					m_width += frag->m_hyphen_width;

					if(last_box)
					{
						frag->m_frag_flags |= render_text::frag_hyphen_outside;
					}
					else
					{
						(*it)->get_el()->pos().width += frag->m_hyphen_width;
						for(auto after = m_items.rbegin(); after != it; ++after)
						{
							(*after)->pos().x += frag->m_hyphen_width;
						}
					}
				}
			}

			break;
		}
	}

	struct line_box::finisher
	{
			struct extent
			{
					pixel_t top = 0_px;
					pixel_t bottom = 0_px;
					bool empty = true;

					void add(pixel_t t, pixel_t b)
					{
						top = empty ? t : std::min(top, t);
						bottom = empty ? b : std::max(bottom, b);
						empty = false;
					}
			};

			struct inline_item_box
			{
					std::shared_ptr<render_item> element;
					position box;
					lbi_start* lbi = nullptr;

					inline_item_box() = default;

					explicit inline_item_box(const std::shared_ptr<render_item>& el) : element(el) {}

					// in a reordered line: from and to of what is in the box
					std::vector<std::pair<pixel_t, pixel_t>> parts;
			};

			line_box& line;
			const containing_block_context& containing_block_size;

			pixel_t spacing_x = 0_px; // pixels to distribute between items
			pixel_t shift_x = 0_px;   // shift applied for text-align
			int counter = 0;
			float offj = 0;
			float cixx = 0.0f;
			pixel_t unbreakable_run = 0_px;

			va_context current_context;
			std::list<va_context> contexts;
			double va_dpr;

			// boxes without text or edges count: not in quirks mode
			bool strut = false;
			bool central = false;
			// around the baseline; the boxes aligned to the line's top and bottom aren't in it
			extent line_extent;
			pixel_t top_aligned_height = 0_px;
			pixel_t bottom_aligned_height = 0_px;
			// taken from the end of the line, inside the boxes still open there
			std::shared_ptr<render_item> dropped_break;
			pixel_t top_shift = 0_px;

			std::list<inline_item_box> inlines;

			// the items of a reordered line as the text has them, with what is inside a box between its edges
			std::vector<line_box_item*> logical;

			finisher(line_box& l, const containing_block_context& cb, double dpr) : line(l), containing_block_size(cb), va_dpr(dpr) {}

			template<class Call>
			void in_logical_order(Call call)
			{
				for(line_box_item* lbi : logical)
					call(lbi);

				if(!line.m_reordered)
				{
					for(const auto& item : line.m_items)
						call(item.get());
				}
			}

			void align_text(bool may_justify);
			void align_baselines();
			void add_widths(const line_box_item* lbi);
			void place_x(line_box_item* lbi);
			void enter_box(line_box_item* lbi);
			bool place_on_baseline(line_box_item* lbi);
			void use_box(const css_line_height_t& line_height, const font_metrics& fm);
			// the central baseline above the alphabetic one
			pixel_t central_shift(const font_metrics& fm) const;
			pixel_t aligned_baseline(const va_context& parent, vertical_align va, pixel_t over, pixel_t under, pixel_t raise) const;
			void count_box();
			void count_break(const render_item& line_break);
			void unite(pixel_t top, pixel_t bottom);
			void add_aligned(vertical_align va, pixel_t height);
			void add_extent(line_box_item* lbi, bool is_top_bottom_box);
			void leave_box();
			void set_height();
			void place_boxes();
			void enter_aligned_box(line_box_item* lbi);
			void place_y(line_box_item* lbi);
			void open_inline_box(line_box_item* lbi);
			void close_inline_box(const line_box_item* lbi);
			// the open boxes, in a line that isn't in the order of the text
			void widen_boxes(pixel_t left, pixel_t right);
			void continue_open_boxes(std::list<std::unique_ptr<line_box_item>>& next_line);

			static void add_box(inline_item_box& ib)
			{
				const int first = ib.element->inline_box_count();
				if(ib.parts.empty()) ib.element->add_inline_box(ib.box);

				// one box where they touch, as Chrome
				std::ranges::sort(ib.parts);
				for(size_t i = 0; i < ib.parts.size();)
				{
					ib.box.x = ib.parts[i].first;
					pixel_t right = ib.parts[i].second;
					for(i++; i < ib.parts.size() && ib.parts[i].first <= right + 0.5_px; i++)
						right = std::max(right, ib.parts[i].second);

					ib.box.width = right - ib.box.x;
					ib.element->add_inline_box(ib.box);
				}

				if(ib.lbi) ib.lbi->set_boxes(first, ib.element->inline_box_count());
			}
	};

	void line_box::finisher::align_text(bool may_justify)
	{
		switch(line.m_text_align)
		{
		case text_align_right:
			if(line.m_width < (line.m_right - line.m_left + line.m_align_extra))
			{
				shift_x = (line.m_right - line.m_left + line.m_align_extra) - line.m_width;
			}
			break;

		case text_align_center:
			if(line.m_width < (line.m_right - line.m_left + line.m_align_extra))
			{
				shift_x = ((line.m_right - line.m_left + line.m_align_extra) - line.m_width) / 2_px;
			}
			break;

		case text_align_justify:
			if(line.m_width < (line.m_right - line.m_left) && may_justify)
			{
				shift_x = 0_px;
				spacing_x = (line.m_right - line.m_left) - line.m_width;
			}
			else if(line.m_rtl)
				shift_x = std::max(0_px, line.m_right - line.m_left + line.m_align_extra - line.m_width);
			break;

		default:
			shift_x = 0_px;
		}

		// a wide line goes past the end
		const pixel_t room = line.m_right - line.m_left + line.m_align_extra - line.m_width;
		if(line.m_rtl && room < 0_px) shift_x = room;

		offj = static_cast<float>(spacing_x) / std::max(1.f, static_cast<float>(line.m_items.size()) - 1.f);
	}

	// justify, baseline alignment, line top and bottom
	void line_box::finisher::align_baselines()
	{
		current_context.baseline = 0;
		current_context.start_lbi = nullptr;
		strut = line.has_strut();
		central = has_central_baseline(line.m_items);
		use_box(line.m_default_line_height, line.m_font_metrics);
		if(strut) count_box();

		if(line.m_marker)
		{
			pixel_t over;
			pixel_t under;
			leading_box(line.m_marker->line_height, line.m_marker->fm, va_dpr, over, under);
			line_extent.add(-over, line.m_marker->inside ? under : 0_px);
		}

		line.m_rendered_width.reset();

		if(line.m_reordered)
		{
			for(const auto& item : line.m_items)
				logical.push_back(item.get());

			std::ranges::sort(logical, {}, &line_box_item::m_logical);

			for(const auto& item : line.m_items)
			{
				add_widths(item.get());
				place_x(item.get());
			}
		}

		in_logical_order(
			[&](line_box_item* lbi)
			{
				if(!line.m_reordered)
				{
					add_widths(lbi);
					place_x(lbi);
				}

				if(lbi->get_type() == line_box_item::type_inline_start || lbi->get_type() == line_box_item::type_inline_continue)
				{
					enter_box(lbi);
				}

				add_extent(lbi, place_on_baseline(lbi));

				if(lbi->get_type() == line_box_item::type_inline_end) leave_box();
			});

		if(dropped_break) count_break(*dropped_break);
	}

	void line_box::finisher::add_widths(const line_box_item* lbi)
	{
		line.m_rendered_width.natural_width += lbi->get_rendered_natural_width();

		const auto item_ws = break_white_space(lbi->get_el());
		if(item_ws == white_space_nowrap || item_ws == white_space_pre)
		{
			unbreakable_run += lbi->get_rendered_natural_width();
		}
		else
		{
			unbreakable_run = lbi->get_el()->is_white_space() ? 0_px : lbi->get_rendered_min_width();
		}

		line.m_rendered_width.min_width = std::max(line.m_rendered_width.min_width, unbreakable_run);
	}

	void line_box::finisher::place_x(line_box_item* lbi)
	{
		if(spacing_x != 0_px && counter)
		{
			cixx += offj;
			if((counter + 1) == static_cast<int>(line.m_items.size()))
			{
				cixx += 0.99f;
			}

			lbi->pos().x += pixel_t(cixx);
		}

		counter++;

		if(((line.m_text_align == text_align_right && shift_x != 0_px) || spacing_x != 0_px) &&
		   counter == static_cast<int>(line.m_items.size()) && lbi->get_type() != line_box_item::type_inline_start)
		{
			lbi->pos().x = line.m_right + (line.m_text_align == text_align_right ? line.m_align_extra : 0_px) - lbi->pos().width;
		}
		else if(shift_x != 0_px)
		{
			lbi->pos().x += shift_x;
		}
	}

	void line_box::finisher::use_box(const css_line_height_t& line_height, const font_metrics& fm)
	{
		current_context.fm = fm;
		current_context.counted = false;
		leading_box(line_height, fm, va_dpr, current_context.over, current_context.under);

		const pixel_t shift = central_shift(fm);
		current_context.over -= shift;
		current_context.under += shift;
	}

	pixel_t line_box::finisher::central_shift(const font_metrics& fm) const
	{
		if(!central) return 0_px;

		const double descent = float(fm.descent - fm.content_inset_bottom);
		const double height = float(fm.ascent - fm.content_inset_top) + descent;
		return pixel_t(float(std::floor(height * va_dpr / 2 + 1e-4) / va_dpr - descent));
	}

	pixel_t line_box::finisher::aligned_baseline(const va_context& parent, vertical_align va, pixel_t over, pixel_t under,
	                                             pixel_t raise) const
	{
		const pixel_t baseline = calc_va_baseline(parent, va, over, under, raise);
		return is_one_of(va, va_text_top, va_text_bottom) ? baseline + central_shift(parent.fm) : baseline;
	}

	void line_box::finisher::count_box()
	{
		if(current_context.counted) return;

		current_context.counted = true;
		unite(current_context.baseline - current_context.over, current_context.baseline + current_context.under);
	}

	// In quirks mode a break has a line height of its own; outside inline boxes it counts only when nothing else does.
	void line_box::finisher::count_break(const render_item& line_break)
	{
		if(strut) return;
		if(contexts.empty() && (!line_extent.empty || top_aligned_height != 0_px || bottom_aligned_height != 0_px)) return;

		const font_metrics& fm = line_break.css().get_font_metrics();
		const pixel_t shift = central_shift(fm);
		pixel_t over;
		pixel_t under;
		leading_box(line_break.css().line_height(), fm, va_dpr, over, under);
		unite(current_context.baseline - over + shift, current_context.baseline + under + shift);
	}

	void line_box::finisher::unite(pixel_t top, pixel_t bottom)
	{
		line_box_item* group = current_context.start_lbi;
		if(!group)
		{
			line_extent.add(top, bottom);
			return;
		}

		group->add_item_height(top, bottom);
		add_aligned(group->get_el()->css().get_vertical_align(), group->get_items_bottom() - group->get_items_top());
	}

	void line_box::finisher::add_aligned(vertical_align va, pixel_t height)
	{
		pixel_t& tallest = va == va_top ? top_aligned_height : bottom_aligned_height;
		tallest = std::max(tallest, height);
	}

	void line_box::finisher::enter_box(line_box_item* lbi)
	{
		contexts.push_back(current_context);

		const auto& ecss = lbi->get_el()->css();
		const vertical_align va = ecss.get_vertical_align();
		use_box(ecss.line_height(), ecss.get_font_metrics());

		if(is_one_of(va, va_top, va_bottom))
		{
			current_context.baseline = 0;
			current_context.start_lbi = lbi;
			lbi->reset_items_height();
		}
		else
			current_context.baseline = aligned_baseline(contexts.back(), va, current_context.over, current_context.under, va_raise(ecss));

		if(strut || lbi->width() != 0_px) count_box();
	}

	// true for a box aligned to the line's top or bottom
	bool line_box::finisher::place_on_baseline(line_box_item* lbi)
	{
		const auto& ri = lbi->get_el();
		const int display = ri->src_el()->css().get_display();
		if(is_one_of(display, display_inline_text, display_inline))
		{
			lbi->pos().y = current_context.baseline - ri->get_last_baseline() + central_shift(ri->css().get_font_metrics());
			return false;
		}

		// baseline-source: auto takes an inline-block's last baseline and an inline flex, grid or table's first
		const bool first = is_one_of(display, display_inline_flex, display_inline_grid, display_inline_table);
		pixel_t over = first ? ri->get_first_baseline() : ri->get_last_baseline();
		if(central)
		{
			// without a baseline of its own the box stands on its middle
			const bool own = over != ri->height() - ri->margin_bottom();
			over = own ? over - central_shift(ri->css().get_font_metrics()) : ri->height() / 2_px;
		}

		const vertical_align va = ri->css().get_vertical_align();
		const bool to_line_edge = is_one_of(va, va_top, va_bottom);

		const pixel_t bl = to_line_edge ? 0_px : aligned_baseline(current_context, va, over, ri->height() - over, va_raise(ri->css()));
		lbi->pos().y = bl - over + ri->content_offset_top();
		return to_line_edge;
	}

	void line_box::finisher::add_extent(line_box_item* lbi, bool is_top_bottom_box)
	{
		if(lbi->get_type() != line_box_item::type_text_part)
		{
			// the end edge of a box without text; the start is counted in enter_box
			if(lbi->get_type() == line_box_item::type_inline_end && lbi->width() != 0_px) count_box();
			return;
		}

		const auto& ri = lbi->get_el();
		if(ri->is_break())
		{
			count_break(*ri);
			return;
		}

		if(is_top_bottom_box)
			add_aligned(ri->css().get_vertical_align(), lbi->bottom() - lbi->top());
		else if(ri->src_el()->is_inline_box())
			unite(lbi->top(), lbi->bottom());
		else
		{
			count_box();

			// with the fallback fonts' room
			if(ri->css().line_height().css_value.is_predefined()) unite(lbi->top(), lbi->bottom());
		}
	}

	void line_box::finisher::leave_box()
	{
		if(contexts.empty()) return;

		current_context = contexts.back();
		contexts.pop_back();
	}

	void line_box::finisher::set_height()
	{
		// what is aligned to the top makes the line longer below, to the bottom above; the taller one goes first
		auto fit_top = [&]
		{
			line_extent.bottom = std::max(line_extent.bottom, line_extent.top + top_aligned_height);
		};
		auto fit_bottom = [&]
		{
			line_extent.top = std::min(line_extent.top, line_extent.bottom - bottom_aligned_height);
		};

		if(bottom_aligned_height > top_aligned_height)
		{
			fit_bottom();
			fit_top();
		}
		else
		{
			fit_top();
			fit_bottom();
		}

		line.m_height = line_extent.bottom - line_extent.top;
		// others take the alphabetic one
		line.m_baseline = line_extent.bottom - central_shift(line.m_font_metrics);
		top_shift = -line_extent.top;
	}

	// vertical-align top/bottom, relative shifts, inline boxes
	void line_box::finisher::place_boxes()
	{
		contexts.clear();

		current_context.baseline = 0;
		current_context.fm = line.m_font_metrics;
		current_context.start_lbi = nullptr;

		in_logical_order(
			[&](line_box_item* lbi)
			{
				if(is_one_of(lbi->get_type(), line_box_item::type_inline_start, line_box_item::type_inline_continue))
					enter_aligned_box(lbi);

				place_y(lbi);
				if(lbi->get_type() == line_box_item::type_inline_end) leave_box();

				lbi->get_el()->apply_relative_shift(containing_block_size);

				if(lbi->get_type() == line_box_item::type_inline_start || lbi->get_type() == line_box_item::type_inline_continue)
					open_inline_box(lbi);
				else if(lbi->get_type() == line_box_item::type_inline_end)
					close_inline_box(lbi);
				else if(line.m_reordered)
					widen_boxes(lbi->left(), lbi->right());
			});
	}

	void line_box::finisher::enter_aligned_box(line_box_item* lbi)
	{
		contexts.push_back(current_context);
		current_context.fm = lbi->get_el()->css().get_font_metrics();

		if(lbi->get_el()->css().get_vertical_align() == va_top)
		{
			current_context.baseline = line.m_top - lbi->get_items_top();
			current_context.start_lbi = lbi;
		}
		else if(lbi->get_el()->css().get_vertical_align() == va_bottom)
		{
			current_context.baseline = line.m_top + line.m_height - lbi->get_items_bottom();
			current_context.start_lbi = lbi;
		}
	}

	void line_box::finisher::place_y(line_box_item* lbi)
	{
		const auto& ri = lbi->get_el();
		const vertical_align va = ri->css().get_vertical_align();

		if(ri->src_el()->is_inline_box() && va == va_top)
			lbi->pos().y = line.m_top + ri->content_offset_top();
		else if(ri->src_el()->is_inline_box() && va == va_bottom)
			lbi->pos().y = line.m_top + line.m_height - (lbi->bottom() - lbi->top()) + ri->content_offset_top();
		else if(current_context.start_lbi)
			lbi->pos().y += current_context.baseline;
		else
			lbi->pos().y += line.m_top + top_shift;
	}

	void line_box::finisher::open_inline_box(line_box_item* lbi)
	{
		if(lbi->get_type() == line_box_item::type_inline_start)
		{
			lbi->get_el()->clear_inline_boxes();
		}

		inlines.emplace_back(lbi->get_el());
		inlines.back().lbi = static_cast<lbi_start*>(lbi);

		// the content area: the font's ascent and descent without the line gap (Chrome's)
		const font_metrics& efm = lbi->get_el()->css().get_font_metrics();

		// vertical margins don't apply to an inline box (CSS 2.1 10.6.1): an inline <p> keeps its 1em ones
		const pixel_t mt = lbi->get_el()->margin_top();
		const pixel_t mb = lbi->get_el()->margin_bottom();

		// nor are the horizontal ones part of it: its background ends at the border
		const auto* edge = static_cast<const lbi_start*>(lbi);
		const bool starts = lbi->get_type() == line_box_item::type_inline_start;
		inlines.back().box.x = starts ? edge->border_left() : lbi->left();
		if(starts && line.m_reordered) inlines.back().parts.emplace_back(edge->border_left(), edge->border_right());

		inlines.back().box.y = lbi->top() - (lbi->get_el()->content_offset_top() - mt) + efm.content_inset_top;
		inlines.back().box.height = lbi->bottom() - lbi->top() + lbi->get_el()->content_offset_height() - mt - mb - efm.content_inset_top -
		                            efm.content_inset_bottom;
	}

	void line_box::finisher::close_inline_box(const line_box_item* lbi)
	{
		if(!inlines.empty())
		{
			const auto* edge = static_cast<const lbi_start*>(lbi);
			if(line.m_reordered)
				inlines.back().parts.emplace_back(edge->border_left(), edge->border_right());
			else
				inlines.back().box.width = edge->border_right() - inlines.back().box.x;
			add_box(inlines.back());
			inlines.pop_back();
			if(line.m_reordered) widen_boxes(lbi->left(), lbi->right());
		}
	}

	void line_box::finisher::widen_boxes(pixel_t left, pixel_t right)
	{
		for(auto& open : inlines)
			open.parts.emplace_back(left, right);
	}

	void line_box::finisher::continue_open_boxes(std::list<std::unique_ptr<line_box_item>>& next_line)
	{
		for(auto iter = inlines.rbegin(); iter != inlines.rend(); ++iter)
		{
			if(!line.m_reordered) iter->box.width = line.m_items.back()->right() - iter->box.x;
			add_box(*iter);

			next_line.emplace_front(std::unique_ptr<line_box_item>(new lbi_continue(iter->element)));
		}
	}

	// of a line without content; what still starts there with no width goes on in the next line as well
	void line_box::carry_open_boxes(std::list<std::unique_ptr<line_box_item>>& next_line) const
	{
		int closed = 0;
		for(auto it = m_items.rbegin(); it != m_items.rend(); ++it)
		{
			const auto type = (*it)->get_type();
			if(type == line_box_item::type_text_part) continue;

			if(type == line_box_item::type_inline_end)
				closed++;
			else if(closed > 0)
				closed--;
			else
				next_line.emplace_front(std::make_unique<lbi_continue>((*it)->get_el()));
		}
	}

	std::list<std::unique_ptr<line_box_item>> line_box::finish(bool last_box, const containing_block_context& containing_block_size)
	{
		restore_logical();

		const double dpr = line_scale(m_items);
		std::list<std::unique_ptr<line_box_item>> ret_items;
		std::shared_ptr<render_item> line_break;

		if(!m_items.empty() && m_items.back()->get_el()->is_break()) line_break = m_items.back()->get_el();
		const bool finished_with_break = !last_box && line_break && !is_empty();

		if(!last_box)
		{
			drop_line_end(ret_items);
		}
		else
			drop_last_line_end();

		if(!finished_with_break) show_hyphen(last_box);

		// the break is gone from the items, but the boxes around it are on the line
		const bool blank_with_boxes = finished_with_break && !m_items.empty();
		const bool boxes = std::ranges::any_of(
			m_items, [](const auto& item)
			{ return item->get_type() == line_box_item::type_inline_start || item->get_type() == line_box_item::type_inline_continue; });

		if((is_empty() && !blank_with_boxes) || (last_box && is_break_only() && !boxes))
		{
			const bool own_height = line_break && line_break->src_el()->get_document()->mode() != no_quirks_mode;
			const css_line_height_t& line_height = own_height ? line_break->css().line_height() : m_default_line_height;
			pixel_t over;
			leading_box(line_height, own_height ? line_break->css().get_font_metrics() : m_font_metrics, dpr, over, m_baseline);
			m_height = line_height.computed_value;
			if(!last_box) carry_open_boxes(ret_items);
			return ret_items;
		}

		if(needs_bidi())
			reorder_bidi();
		else
			forget_bidi();

		finisher f(*this, containing_block_size, dpr);
		if(finished_with_break) f.dropped_break = line_break;

		f.align_text(!last_box && !finished_with_break);
		f.align_baselines();

		f.set_height();
		f.place_boxes();
		f.continue_open_boxes(ret_items);

		return ret_items;
	}
} // namespace yurba::html
