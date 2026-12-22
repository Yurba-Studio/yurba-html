#include "html.h"
#include "line_box_internal.h"
#include "render_inline.h"
#include "document_container.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace yurba::html
{
	// vertical-align length; a percentage is of the box's line height
	static pixel_t va_raise(const css_properties& css)
	{
		if(css.get_vertical_align() != va_length) return 0;
		return css.get_va_shift().calc_percent(css.line_height().computed_value);
	}

	// An inline box's extent above and below its baseline with its half-leading (CSS 2.2 §10.8.1): vertical-align top,
	// bottom, text-top and text-bottom align this box, not the glyphs (Chrome's). As Blink: the leading is the line height
	// less the font's ascent + descent without the line gap (our ascent and descent carry its halves), its upper half
	// floored in device px, so it may be negative (css21 vertical-align-117/118: Times 0.5in/1em). False for line-height:
	// normal, where the line gap already sits in the font's ascent.
	static bool leading_box(const css_properties& css, double dpr, pixel_t& over, pixel_t& under)
	{
		if(css.line_height().css_value.is_predefined()) return false;

		const auto& fm = css.get_font_metrics();
		const pixel_t lh = css.line_height().computed_value;
		const double ascent = float(fm.ascent - fm.content_inset_top);
		const double descent = float(fm.descent - fm.content_inset_bottom);
		const double half = std::floor((float(lh) - ascent - descent) * dpr / 2 + 1e-4) / dpr;

		over = pixel_t(float(ascent + half));
		under = lh - over;
		return true;
	}

	bool line_box::has_strut() const
	{
		if(m_items.empty()) return false;

		auto el = m_items.front()->get_el()->src_el();
		auto doc = el->get_document();
		if(!doc || doc->mode() == quirks_mode) return false;

		// the block's writing mode; an inline-block inside may differ
		auto block = el->parent();
		while(block && is_one_of(block->css().get_display(), display_inline, display_inline_text))
			block = block->parent();

		return block && block->css().get_writing_mode() == writing_mode_horizontal_tb;
	}

	pixel_t line_box::calc_va_baseline(const va_context& current, vertical_align va, const font_metrics& new_font, pixel_t top,
	                                   pixel_t bottom, pixel_t raise)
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
			// the box's middle (half of ascent - descent above its baseline) at half the parent's x-height, as Blink
			return current.baseline - current.fm.x_height / 2_px + (new_font.ascent - new_font.descent) / 2_px;
		case va_text_top:
			return current.baseline - (current.fm.height - current.fm.base_line()) + new_font.height - new_font.base_line();
		case va_text_bottom:
			return current.baseline + current.fm.base_line() - new_font.base_line();
		case va_bottom:
			return bottom - new_font.base_line();
		case va_top:
			return top + new_font.height - new_font.base_line();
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
			struct items_dimensions
			{
					pixel_t top = 0_px;
					pixel_t bottom = 0_px;
					int count = 0;
					pixel_t max_height = 0_px;

					void add_item(const line_box_item* item)
					{
						top = std::min(top, item->top());
						bottom = std::max(bottom, item->bottom());
						max_height = std::max(max_height, item->height());
						count++;
					}

					void add_range(pixel_t t, pixel_t b)
					{
						top = std::min(top, t);
						bottom = std::max(bottom, b);
						max_height = std::max(max_height, b - t);
						count++;
					}

					pixel_t height() const { return bottom - top; }
			};

			struct inline_item_box
			{
					std::shared_ptr<render_item> element;
					position box;
					lbi_start* lbi = nullptr;

					inline_item_box() = default;

					explicit inline_item_box(const std::shared_ptr<render_item>& el) : element(el) {}
			};

			line_box& line;
			const containing_block_context& containing_block_size;

			pixel_t spacing_x = 0_px; // pixels to distribute between items
			pixel_t shift_x = 0_px;   // shift applied for text-align
			int counter = 0;
			float offj = 0;
			float cixx = 0.0f;
			pixel_t unbreakable_run = 0_px;

			std::optional<pixel_t> line_height;
			va_context current_context;
			std::list<va_context> contexts;
			double va_dpr = 1;

			items_dimensions line_max_height;
			items_dimensions top_aligned_max_height;
			items_dimensions bottom_aligned_max_height;
			items_dimensions inline_boxes_dims;
			pixel_t top_shift = 0_px;

			std::list<inline_item_box> inlines;

			finisher(line_box& l, const containing_block_context& cb) : line(l), containing_block_size(cb) {}

			void align_text(bool may_justify);
			void align_baselines();
			void add_widths(const line_box_item* lbi);
			void place_x(line_box_item* lbi);
			void enter_box(line_box_item* lbi);
			bool place_on_baseline(line_box_item* lbi);
			void add_extent(line_box_item* lbi, bool is_top_bottom_box);
			void leave_box();
			void set_fixed_height();
			void set_inline_only_height();
			void set_normal_height();
			void place_boxes();
			void enter_aligned_box(line_box_item* lbi);
			void place_y(line_box_item* lbi);
			void open_inline_box(line_box_item* lbi);
			void close_inline_box(const line_box_item* lbi);
			void continue_open_boxes(std::list<std::unique_ptr<line_box_item>>& next_line);

			static void add_box(inline_item_box& ib)
			{
				ib.element->add_inline_box(ib.box);
				if(ib.lbi) ib.lbi->set_box_index(ib.element->inline_box_count() - 1);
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
			break;

		default:
			shift_x = 0_px;
		}

		offj = static_cast<float>(spacing_x) / std::max(1.f, static_cast<float>(line.m_items.size()) - 1.f);
	}

	// justify, baseline alignment, line top and bottom
	void line_box::finisher::align_baselines()
	{
		if(!line.m_default_line_height.css_value.is_predefined())
		{
			line_height = line.m_default_line_height.computed_value;
		}

		if(!line.m_items.empty())
		{
			auto doc = line.m_items.front()->get_el()->src_el()->get_document();
			if(doc && doc->container()) va_dpr = doc->container()->device_pixel_ratio();
		}

		current_context.baseline = 0;
		current_context.fm = line.m_font_metrics;
		current_context.start_lbi = nullptr;
		current_context.line_height = line.m_default_line_height.computed_value;

		line.m_rendered_width.reset();

		for(const auto& item : line.m_items)
		{
			line_box_item* lbi = item.get();

			add_widths(lbi);
			place_x(lbi);

			if(lbi->get_type() == line_box_item::type_inline_start || lbi->get_type() == line_box_item::type_inline_continue)
			{
				enter_box(lbi);
			}

			add_extent(lbi, place_on_baseline(lbi));

			if(lbi->get_type() == line_box_item::type_inline_end) leave_box();
		}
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

		if((line.m_text_align == text_align_right || spacing_x != 0_px) && counter == static_cast<int>(line.m_items.size()) &&
		   lbi->get_type() != line_box_item::type_inline_start)
		{
			lbi->pos().x = line.m_right + (line.m_text_align == text_align_right ? line.m_align_extra : 0_px) - lbi->pos().width;
		}
		else if(shift_x != 0_px)
		{
			lbi->pos().x += shift_x;
		}
	}

	void line_box::finisher::enter_box(line_box_item* lbi)
	{
		contexts.push_back(current_context);

		const auto& ecss = lbi->get_el()->css();
		pixel_t over = 0_px;
		pixel_t under = 0_px;
		if(is_one_of(ecss.get_vertical_align(), va_top, va_bottom))
		{
			current_context.baseline = 0;
			current_context.start_lbi = lbi;
			current_context.start_lbi->reset_items_height();

			// the group spans the box's own leading too
			if(leading_box(ecss, va_dpr, over, under))
			{
				current_context.start_lbi->add_item_height(-over, under);
				(ecss.get_vertical_align() == va_top ? top_aligned_max_height : bottom_aligned_max_height).add_range(-over, under);
			}
		}
		else if(current_context.start_lbi)
		{
			current_context.baseline =
				calc_va_baseline(current_context, lbi->get_el()->css().get_vertical_align(), lbi->get_el()->css().get_font_metrics(),
			                     current_context.start_lbi->top(), current_context.start_lbi->bottom(), va_raise(lbi->get_el()->css()));
		}
		else
		{
			current_context.start_lbi = nullptr;
			current_context.baseline =
				calc_va_baseline(current_context, lbi->get_el()->css().get_vertical_align(), lbi->get_el()->css().get_font_metrics(),
			                     line_max_height.top, line_max_height.bottom, va_raise(lbi->get_el()->css()));
		}

		// text-top/text-bottom put the leading box's edge, not the glyphs', on the parent's content edge, the
		// parent font's ascent/descent without the line gap (calc_va_baseline aligned both fonts' height above and
		// descent below the baseline, gap halves included)
		if(is_one_of(ecss.get_vertical_align(), va_text_top, va_text_bottom) && leading_box(ecss, va_dpr, over, under))
		{
			const auto& nfm = ecss.get_font_metrics();
			const auto& pfm = current_context.fm;

			current_context.baseline += ecss.get_vertical_align() == va_text_top
			                                ? pfm.content_inset_top + over - (nfm.height - nfm.base_line())
			                                : nfm.base_line() - under - pfm.content_inset_bottom;
		}

		current_context.fm = lbi->get_el()->css().get_font_metrics();
		current_context.line_height = lbi->get_el()->css().line_height().computed_value;
	}

	// true for a box aligned to the line's top or bottom
	bool line_box::finisher::place_on_baseline(line_box_item* lbi)
	{
		pixel_t bl = current_context.baseline;
		pixel_t content_offset = 0_px;
		bool is_top_bottom_box = false;
		bool ignore = false;

		if(!is_one_of(lbi->get_el()->src_el()->css().get_display(), display_inline_text, display_inline))
		{
			content_offset = lbi->get_el()->content_offset_top();

			switch(lbi->get_el()->css().get_vertical_align())
			{
			case va_bottom:
			case va_top:
				bl = 0;
				is_top_bottom_box = true;
				break;

			case va_text_bottom:
				lbi->pos().y = bl + current_context.fm.base_line() - lbi->get_el()->height() + content_offset;
				ignore = true;
				break;

			case va_text_top:
				lbi->pos().y = bl - current_context.fm.ascent + content_offset;
				ignore = true;
				break;

			case va_middle:
				lbi->pos().y = bl - current_context.fm.x_height / 2_px - lbi->get_el()->height() / 2_px + content_offset;
				ignore = true;
				break;

			default:
				bl = calc_va_baseline(current_context, lbi->get_el()->css().get_vertical_align(), lbi->get_el()->css().get_font_metrics(),
				                      line_max_height.top, line_max_height.bottom, va_raise(lbi->get_el()->css()));
				break;
			}
		}

		if(!ignore)
		{
			// baseline-source: auto takes an inline-block's last baseline and an inline flex, grid or table's first
			const auto& ri = lbi->get_el();
			const int disp = ri->src_el()->css().get_display();
			const bool first = disp == display_inline_flex || disp == display_inline_grid || disp == display_inline_table;
			lbi->pos().y = bl - (first ? ri->get_first_baseline() : ri->get_last_baseline()) + content_offset;
		}

		return is_top_bottom_box;
	}

	void line_box::finisher::add_extent(line_box_item* lbi, bool is_top_bottom_box)
	{
		if(is_top_bottom_box)
		{
			switch(lbi->get_el()->css().get_vertical_align())
			{
			case va_top:
				top_aligned_max_height.add_item(lbi);
				break;

			case va_bottom:
				bottom_aligned_max_height.add_item(lbi);
				break;

			default:
				break;
			}
		}
		else if(current_context.start_lbi)
		{
			current_context.start_lbi->add_item_height(lbi->top(), lbi->bottom());

			switch(current_context.start_lbi->get_el()->css().get_vertical_align())
			{
			case va_top:
				top_aligned_max_height.add_item(lbi);
				break;

			case va_bottom:
				bottom_aligned_max_height.add_item(lbi);
				break;

			default:
				break;
			}
		}
		else
		{
			if(!lbi->get_el()->src_el()->is_inline_box())
			{
				line_max_height.add_item(lbi);
			}
			else
			{
				inline_boxes_dims.add_item(lbi);
			}
		}

		if(!lbi->get_el()->src_el()->is_inline_box() && !lbi->get_el()->css().line_height().css_value.is_predefined())
		{
			if(line_height.has_value())
			{
				line_height = std::max(line_height.value(), lbi->get_el()->css().line_height().computed_value);
			}
			else
			{
				line_height = lbi->get_el()->css().line_height().computed_value;
			}
		}
	}

	void line_box::finisher::leave_box()
	{
		if(contexts.empty()) return;

		current_context = contexts.back();
		contexts.pop_back();
	}

	void line_box::finisher::set_fixed_height()
	{
		line.m_height = line_height.value();

		if(line_max_height.count != 0)
		{
			top_shift = std::abs(line_max_height.top.value());

			const pixel_t top_shift_correction = (line_height.value() - line_max_height.height()) / 2_px;

			// from the line's top to avoid rounding errors
			line.m_baseline = line_height.value() - (top_shift_correction + line_max_height.height()) + line_max_height.bottom;
			top_shift += top_shift_correction;

			if(inline_boxes_dims.count)
			{
				const pixel_t diff2(std::abs(inline_boxes_dims.top.value()) - std::abs(top_shift.value()));
				if(diff2 > 0_px)
				{
					line.m_height += diff2;
					top_shift += diff2;
					line.m_baseline += diff2;
				}

				const pixel_t diff1 = inline_boxes_dims.bottom - (line_max_height.bottom + top_shift_correction);
				if(diff1 > 0_px)
				{
					line.m_height += diff1;
				}
			}
		}
		else if(inline_boxes_dims.count != 0)
			set_inline_only_height();

		const pixel_t top_down_height = std::max(top_aligned_max_height.max_height, bottom_aligned_max_height.max_height);
		if(top_down_height > line.m_height)
		{
			if(bottom_aligned_max_height.count)
			{
				top_shift += bottom_aligned_max_height.height() - line.m_height;
			}

			line.m_height = top_down_height;
		}
	}

	// a line with nothing but inline boxes
	void line_box::finisher::set_inline_only_height()
	{
		// the block's strut applies except in quirks mode, CSS 2.2 §10.8.1
		if(line.has_strut())
		{
			// matches Chrome: half-leading above the baseline is floored, in device px (Chrome lays out zoomed)
			auto doc = line.m_items.front()->get_el()->src_el()->get_document();
			const double dpr = doc && doc->container() ? doc->container()->device_pixel_ratio() : 1;

			const double leading = float(line_height.value() - (line.m_font_metrics.ascent + line.m_font_metrics.descent));
			pixel_t half = pixel_t(float(std::floor(leading * dpr / 2 + 1e-4) / dpr));

			pixel_t top = std::min(inline_boxes_dims.top, -(line.m_font_metrics.ascent + half));
			pixel_t bottom = std::max(inline_boxes_dims.bottom, line_height.value() - (line.m_font_metrics.ascent + half));

			line.m_height = bottom - top;
			top_shift = -top;
			line.m_baseline = bottom;
		}
		else
		{
			line.m_height = inline_boxes_dims.height();
			top_shift = std::abs(inline_boxes_dims.top.value());
			line.m_baseline = inline_boxes_dims.bottom;
		}
	}

	void line_box::finisher::set_normal_height()
	{
		// line-height: normal puts the line gap above the baseline
		if((line_max_height.count != 0 || inline_boxes_dims.count != 0) && line.has_strut())
		{
			line_max_height.top = std::min(line_max_height.top, -(line.m_font_metrics.height - line.m_font_metrics.descent));
			line_max_height.bottom = std::max(line_max_height.bottom, line.m_font_metrics.descent);
		}

		line_max_height.top = std::min(line_max_height.top, inline_boxes_dims.top);
		line_max_height.bottom = std::max(line_max_height.bottom, inline_boxes_dims.bottom);

		line.m_height = std::max({line_max_height.height(), top_aligned_max_height.height(), bottom_aligned_max_height.height()});

		top_shift = -std::min(line_max_height.top, line_max_height.bottom - bottom_aligned_max_height.height());
		line.m_baseline = line_max_height.bottom;
	}

	// vertical-align top/bottom, relative shifts, inline boxes
	void line_box::finisher::place_boxes()
	{
		contexts.clear();

		current_context.baseline = 0;
		current_context.fm = line.m_font_metrics;
		current_context.start_lbi = nullptr;

		for(const auto& item : line.m_items)
		{
			line_box_item* lbi = item.get();

			if(is_one_of(lbi->get_type(), line_box_item::type_inline_start, line_box_item::type_inline_continue))
				enter_aligned_box(lbi);
			else if(lbi->get_type() == line_box_item::type_inline_end)
				leave_box();

			place_y(lbi);

			lbi->get_el()->apply_relative_shift(containing_block_size);

			if(lbi->get_type() == line_box_item::type_inline_start || lbi->get_type() == line_box_item::type_inline_continue)
				open_inline_box(lbi);
			else if(lbi->get_type() == line_box_item::type_inline_end)
				close_inline_box(lbi);
		}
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
		if(current_context.start_lbi)
		{
			lbi->pos().y = current_context.baseline - lbi->get_el()->get_last_baseline() + lbi->get_el()->content_offset_top();
		}
		else if(is_one_of(lbi->get_el()->css().get_vertical_align(), va_top, va_bottom) && lbi->get_type() == line_box_item::type_text_part)
		{
			if(lbi->get_el()->css().get_vertical_align() == va_top)
			{
				lbi->pos().y = line.m_top + lbi->get_el()->content_offset_top();
			}
			else
			{
				lbi->pos().y = line.m_top + line.m_height - (lbi->bottom() - lbi->top()) + lbi->get_el()->content_offset_bottom();
			}
		}
		else
		{
			lbi->pos().y += line.m_top + top_shift;
		}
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
		inlines.back().box.x = lbi->left();
		if(lbi->get_type() == line_box_item::type_inline_start) inlines.back().box.x += lbi->get_el()->margin_left();

		inlines.back().box.y = lbi->top() - (lbi->get_el()->content_offset_top() - mt) + efm.content_inset_top;
		inlines.back().box.height = lbi->bottom() - lbi->top() + lbi->get_el()->content_offset_height() - mt - mb - efm.content_inset_top -
		                            efm.content_inset_bottom;
	}

	void line_box::finisher::close_inline_box(const line_box_item* lbi)
	{
		if(!inlines.empty())
		{
			inlines.back().box.width = lbi->right() - lbi->get_el()->margin_right() - inlines.back().box.x;
			add_box(inlines.back());
			inlines.pop_back();
		}
	}

	void line_box::finisher::continue_open_boxes(std::list<std::unique_ptr<line_box_item>>& next_line)
	{
		for(auto iter = inlines.rbegin(); iter != inlines.rend(); ++iter)
		{
			iter->box.width = line.m_items.back()->right() - iter->box.x;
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

		std::list<std::unique_ptr<line_box_item>> ret_items;
		bool finished_with_break = false;

		if(!last_box)
		{
			if(!is_empty())
			{
				finished_with_break = m_items.back()->get_el()->is_break();
			}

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
			m_height = m_default_line_height.computed_value;
			m_baseline = m_font_metrics.base_line();
			if(!last_box) carry_open_boxes(ret_items);
			return ret_items;
		}

		if(needs_bidi()) reorder_bidi();

		finisher f(*this, containing_block_size);

		f.align_text(!last_box && !finished_with_break);
		f.align_baselines();

		if(f.line_height.has_value())
			f.set_fixed_height();
		else
			f.set_normal_height();

		f.place_boxes();
		f.continue_open_boxes(ret_items);

		return ret_items;
	}
} // namespace yurba::html
