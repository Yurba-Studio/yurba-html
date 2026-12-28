#include "types.h"
#include "render_fieldset.h"
#include <optional>
#include "render_flex.h"
#include "render_inline_context.h"
#include "html_tag.h"
#include <cstring>

struct yurba::html::render_item_flex::layout_pass
{
		render_item_flex& flex;
		const containing_block_context& self_size;
		formatting_context* fmt_ctx;

		bool is_row_direction = true;
		bool reverse = false;
		pixel_t container_main_size = self_size.render_width;

		bool single_line = flex.css().get_flex_wrap() == flex_wrap_nowrap;
		bool fit_container = false;

		pixel_t main_gap = 0_px;
		pixel_t cross_gap = 0_px;

		pixel_t sum_cross_size = 0_px;
		pixel_t sum_main_size = 0_px;
		pixel_t ret_width = 0_px;
		pixel_t free_cross_size = 0_px;

		void set_direction();
		void set_column_size();
		void set_gaps();
		pixel_t measure_min_content() const;
		void init_lines();
		void set_main_size();
		void set_cross_size();
		void place_lines();
};

void yurba::html::render_item_flex::layout_pass::set_direction()
{
	switch(flex.css().get_flex_direction())
	{
	case flex_direction_column:
		is_row_direction = false;
		reverse = false;
		break;

	case flex_direction_column_reverse:
		is_row_direction = false;
		reverse = true;
		break;

	case flex_direction_row:
		is_row_direction = true;
		reverse = false;
		break;

	case flex_direction_row_reverse:
		is_row_direction = true;
		reverse = true;
		break;
	}
}

// a column's main size is its height, if it has one
void yurba::html::render_item_flex::layout_pass::set_column_size()
{
	if(self_size.height.type != containing_block_context::cbc_value_type_auto)
	{
		container_main_size = self_size.height.value;
	}
	else
	{
		container_main_size = 0;
		single_line = true;
		fit_container = true;
	}

	if(self_size.min_height.type != containing_block_context::cbc_value_type_auto && self_size.min_height.value > container_main_size)
	{
		container_main_size = self_size.min_height;
	}

	bool has_max = self_size.max_height.type != containing_block_context::cbc_value_type_auto &&
	               self_size.max_height.type != containing_block_context::cbc_value_type_none;

	if(has_max && self_size.height.type != containing_block_context::cbc_value_type_auto)
	{
		if(container_main_size > self_size.max_height.value) container_main_size = self_size.max_height;

		if(self_size.min_height.type != containing_block_context::cbc_value_type_auto &&
		   self_size.min_height.type != containing_block_context::cbc_value_type_none && self_size.min_height.value > container_main_size)
		{
			container_main_size = self_size.min_height;
		}
	}
	else if(self_size.max_height.type != containing_block_context::cbc_value_type_auto && self_size.max_height.value > container_main_size)
	{
		// a wrapping column breaks at max-height; nowrap overflows
		container_main_size = self_size.max_height;
		single_line = flex.css().get_flex_wrap() == flex_wrap_nowrap;
	}
}

void yurba::html::render_item_flex::layout_pass::set_gaps()
{
	pixel_t column_gap = flex.css().get_column_gap().calc_percent(self_size.render_width);
	pixel_t row_gap = 0_px;

	if(!flex.css().get_row_gap().has_percentage())
	{
		row_gap = flex.css().get_row_gap().calc_percent(0_px);
	}
	else if(self_size.height.type != containing_block_context::cbc_value_type_auto)
	{
		row_gap = flex.css().get_row_gap().calc_percent(self_size.height.value);
	}

	main_gap = is_row_direction ? column_gap : row_gap;
	cross_gap = is_row_direction ? row_gap : column_gap;
}

yurba::html::pixel_t yurba::html::render_item_flex::layout_pass::measure_min_content() const
{
	bool side_by_side = is_row_direction && flex.css().get_flex_wrap() == flex_wrap_nowrap;

	int count = 0;
	pixel_t min_content = 0_px;
	for(const auto& child : flex.m_children)
	{
		auto position = child->src_el()->css().get_position();
		if(position == element_position_absolute || position == element_position_fixed ||
		   child->src_el()->css().get_display() == display_none)
		{
			continue;
		}

		auto rw =
			child->measure(0_px, 0_px, self_size.new_width(self_size.render_width, containing_block_context::size_mode_content), fmt_ctx);

		pixel_t w = rw.min_width;
		min_content = side_by_side ? min_content + w : std::max(min_content, w);

		count++;
	}

	if(side_by_side && count > 1) min_content += main_gap * pixel_t(count - 1);

	return min_content;
}

void yurba::html::render_item_flex::layout_pass::init_lines()
{
	for(auto& ln : flex.m_lines)
	{
		if(is_row_direction)
		{
			ret_width += ln.main_size + ln.gaps();
		}

		// items of an auto-height column grow up to min-height, not max-height
		bool fit = fit_container;
		pixel_t line_size = container_main_size;

		if(fit && !is_row_direction && self_size.min_height.type != containing_block_context::cbc_value_type_auto &&
		   self_size.min_height.type != containing_block_context::cbc_value_type_none &&
		   self_size.min_height.value > ln.main_size + ln.gaps())
		{
			fit = false;
			line_size = self_size.min_height;
		}

		// and shrink down to max-height: the container is that tall, its items are flexed into it (Chrome; YouTube's
		// playlist panel scrolls its list inside a max-height instead of running over the videos below it)
		if(fit && !is_row_direction && self_size.max_height.type != containing_block_context::cbc_value_type_auto &&
		   self_size.max_height.type != containing_block_context::cbc_value_type_none &&
		   self_size.max_height.value < ln.main_size + ln.gaps() && single_line)
		{
			fit = false;
			line_size = std::max(pixel_t(self_size.max_height.value),
			                     self_size.min_height.type != containing_block_context::cbc_value_type_auto &&
			                             self_size.min_height.type != containing_block_context::cbc_value_type_none
			                         ? pixel_t(self_size.min_height.value)
			                         : 0_px);
		}

		ln.stretch_cross = !is_row_direction && flex.css().get_flex_wrap() == flex_wrap_nowrap &&
		                   (self_size.size_mode & containing_block_context::size_mode_content) == 0 && self_size.render_width.value > 0_px;
		ln.multi_line = flex.css().get_flex_wrap() != flex_wrap_nowrap;

		ln.init(line_size - ln.gaps(), fit, is_row_direction, self_size, fmt_ctx);

		sum_cross_size += ln.cross_size;
		sum_main_size = std::max(sum_main_size, ln.main_size + ln.gaps());

		if(reverse)
		{
			ln.items.reverse();
		}
	}

	if(flex.m_lines.size() > 1)
	{
		sum_cross_size += cross_gap * pixel_t(static_cast<int>(flex.m_lines.size() - 1));
	}
}

void yurba::html::render_item_flex::layout_pass::set_main_size()
{
	// 0 means unknown for a column's auto height, but a specified zero row width is real
	if(fit_container)
	{
		container_main_size = sum_main_size;
		if(self_size.max_height.type != containing_block_context::cbc_value_type_auto &&
		   self_size.max_height.type != containing_block_context::cbc_value_type_none && container_main_size > self_size.max_height.value)
		{
			container_main_size = self_size.max_height;
		}

		if(self_size.min_height.type != containing_block_context::cbc_value_type_auto &&
		   self_size.min_height.type != containing_block_context::cbc_value_type_none && container_main_size < self_size.min_height.value)
		{
			container_main_size = self_size.min_height;
		}
	}
	else if(container_main_size == 0_px && !(is_row_direction && self_size.width.type != containing_block_context::cbc_value_type_auto))
	{
		container_main_size = sum_main_size;
	}
}

void yurba::html::render_item_flex::layout_pass::set_cross_size()
{
	if(is_row_direction)
	{
		if(self_size.height.type != containing_block_context::cbc_value_type_auto)
		{
			pixel_t height = self_size.height.value;

			if(self_size.max_height.type != containing_block_context::cbc_value_type_auto &&
			   self_size.max_height.type != containing_block_context::cbc_value_type_none && height > self_size.max_height.value)
				height = self_size.max_height.value;

			if(self_size.min_height.type != containing_block_context::cbc_value_type_auto &&
			   self_size.min_height.type != containing_block_context::cbc_value_type_none && height < self_size.min_height.value)
				height = self_size.min_height.value;

			// css-flexbox-1 §9.4 step 15
			if(flex.m_lines.size() == 1 && flex.css().get_flex_wrap() == flex_wrap_nowrap && flex.m_lines.front().cross_size > height &&
			   height >= 0_px)
			{
				flex.m_lines.front().cross_size = height;
				sum_cross_size = height;
			}

			free_cross_size = height - sum_cross_size;
		}
		else if(self_size.min_height.type != containing_block_context::cbc_value_type_none && self_size.min_height.value > sum_cross_size)
		{
			free_cross_size = self_size.min_height.value - sum_cross_size;
		}
	}
	else
	{
		if(flex.m_lines.size() == 1 && flex.css().get_flex_wrap() == flex_wrap_nowrap &&
		   (self_size.size_mode & containing_block_context::size_mode_content) == 0 &&
		   flex.m_lines.front().cross_size > self_size.render_width.value)
		{
			flex.m_lines.front().cross_size = self_size.render_width.value;
			sum_cross_size = flex.m_lines.front().cross_size;
		}

		free_cross_size = self_size.render_width.value - sum_cross_size;
		ret_width = sum_cross_size;
	}
}

void yurba::html::render_item_flex::layout_pass::place_lines()
{
	bool is_wrap_reverse = flex.css().get_flex_wrap() == flex_wrap_wrap_reverse;

	// the line of a nowrap container is as wide as the container, and align-content does nothing
	const bool nowrap = flex.css().get_flex_wrap() == flex_wrap_nowrap;
	flex_align_content align_content = nowrap ? flex_align_content_stretch : flex.css().get_flex_align_content();
	const bool stretch = align_content == flex_align_content_stretch;

	if(flex.m_lines.size() == 1 || free_cross_size < 0_px)
	{
		if(align_content == flex_align_content_space_between)
		{
			align_content = flex_align_content_flex_start;
		}
		else if(align_content == flex_align_content_space_evenly || align_content == flex_align_content_space_around)
		{
			align_content = flex_align_content_center;
		}
	}

	if(!nowrap && flex.css().align_content_safe() && free_cross_size < 0_px) align_content = flex_align_content_flex_start;

	if(stretch && free_cross_size > 0_px)
	{
		pixel_t add = free_cross_size / pixel_t(static_cast<int>(flex.m_lines.size()));

		if(add > 0_px)
		{
			for(auto& ln : flex.m_lines)
			{
				ln.cross_size += add;
				free_cross_size -= add;
			}
		}

		if(!flex.m_lines.empty())
		{
			// the leftover is rounding error
			flex.m_lines.back().cross_size += free_cross_size;
			free_cross_size = 0_px;
		}
	}

	if(flex.css().get_flex_wrap() == flex_wrap_wrap_reverse)
	{
		flex.m_lines.reverse();
	}

	pixel_t line_pos = 0_px;
	pixel_t add_before_line = 0_px;
	pixel_t add_after_line = 0_px;

	switch(align_content)
	{
	case flex_align_content_flex_start:
		if(is_wrap_reverse)
		{
			line_pos = free_cross_size;
		}
		break;

	case flex_align_content_flex_end:
		if(!is_wrap_reverse)
		{
			line_pos = free_cross_size;
		}
		break;

	case flex_align_content_end:
		line_pos = free_cross_size;
		break;

	case flex_align_content_center:
		line_pos = free_cross_size / 2_px;
		break;

	case flex_align_content_space_between:
		add_after_line = free_cross_size / pixel_t(static_cast<int>(flex.m_lines.size() - 1));
		break;

	case flex_align_content_space_around:
		add_before_line = add_after_line = free_cross_size / pixel_t(static_cast<int>(flex.m_lines.size() * 2));
		break;

	case flex_align_content_space_evenly:
		add_before_line = free_cross_size / pixel_t(static_cast<int>(flex.m_lines.size() + 1));
		break;

	default:
		if(is_wrap_reverse)
		{
			line_pos = free_cross_size;
		}
		break;
	}

	for(auto& ln : flex.m_lines)
	{
		line_pos += add_before_line;
		ln.cross_start = line_pos;
		line_pos += ln.cross_size + add_after_line + cross_gap;
	}
}

yurba::html::rendered_width yurba::html::render_item_flex::_render_content(pixel_t x, pixel_t y, bool /*second_pass*/,
                                                                           const containing_block_context& size_arg,
                                                                           formatting_context* fmt_ctx)
{
	// the context may hold the border-box height; min/max-height are content-box already
	containing_block_context self_size = size_arg;
	if(self_size.height.type != containing_block_context::cbc_value_type_auto)
	{
		self_size.height.value = std::max(0_px, self_size.height.value - box_sizing_height());
	}

	// and the border-box width: items' percentages are of the content box. In a box-sizing: border-box column with
	// padding, a width: 100% item that isn't stretched was as wide as the border box (skyscanner.net's date fields
	// lost their left padding).
	if(self_size.width.type != containing_block_context::cbc_value_type_auto)
	{
		self_size.width.value = self_size.render_width.value;
	}

	layout_pass p{*this, self_size, fmt_ctx};
	p.set_direction();
	if(!p.is_row_direction) p.set_column_size();
	p.set_gaps();

	// measured before layout, so layout leaves the items in their final state
	pixel_t min_content = -1_px;
	if((self_size.size_mode & containing_block_context::size_mode_content) != 0 || self_size.render_width.value <= 0_px)
	{
		min_content = p.measure_min_content();
	}

	m_lines = get_lines(self_size, fmt_ctx, p.is_row_direction, p.container_main_size,
	                    p.single_line || (!p.is_row_direction && self_size.height_indefinite), p.main_gap);

	p.init_lines();
	p.set_main_size();
	p.set_cross_size();
	p.place_lines();

	flex_justify_content justify_content = css().get_flex_justify_content();
	if((justify_content == flex_justify_content_right || justify_content == flex_justify_content_left) && !p.is_row_direction)
	{
		justify_content = flex_justify_content_start;
	}

	for(auto& ln : m_lines)
	{
		ln.safe_main = css().justify_content_safe();
		pixel_t height =
			ln.calculate_items_position(p.container_main_size - ln.gaps(), justify_content, p.is_row_direction, self_size, fmt_ctx);

		m_pos.height = std::max(m_pos.height, height);
	}

	m_pos.move_to(x, y);
	m_pos.x += content_offset_left();
	m_pos.y += content_offset_top();

	// a zero-width probe gets the min-content width as the natural width
	if(min_content >= 0_px && self_size.render_width.value <= 0_px)
	{
		p.ret_width = std::min(min_content, p.ret_width);
	}

	return {p.ret_width, min_content >= 0_px ? std::min(min_content, p.ret_width) : p.ret_width};
}

std::list<yurba::html::flex_line> yurba::html::render_item_flex::get_lines(const yurba::html::containing_block_context& self_size,
                                                                           yurba::html::formatting_context* fmt_ctx, bool is_row_direction,
                                                                           pixel_t container_main_size, bool single_line, pixel_t main_gap)
{
	bool reverse_main;
	bool reverse_cross = css().get_flex_wrap() == flex_wrap_wrap_reverse;

	if(is_row_direction)
	{
		reverse_main = css().get_flex_direction() == flex_direction_row_reverse;
	}
	else
	{
		reverse_main = css().get_flex_direction() == flex_direction_column_reverse;
	}

	std::list<flex_line> lines;
	flex_line line(reverse_main, reverse_cross);
	line.main_gap = main_gap;

	std::list<std::shared_ptr<flex_item>> items;
	int src_order = 0;
	bool sort_required = false;
	def_value<int> prev_order(0);

	for(auto& el : m_children)
	{
		auto el_position = el->src_el()->css().get_position();
		if(el_position == element_position_absolute || el_position == element_position_fixed)
		{
			if(el->src_el()->css().get_display() != display_none) el->defer_static_render(0_px, 0_px, self_size);
			continue;
		}

		std::shared_ptr<flex_item> item = nullptr;
		if(is_row_direction)
		{
			item = std::make_shared<flex_item_row_direction>(el);
		}
		else
		{
			item = std::make_shared<flex_item_column_direction>(el);
		}

		item->init(self_size, fmt_ctx, css().get_flex_align_items());
		item->src_order = src_order++;

		if(prev_order.is_default())
		{
			prev_order = item->order;
		}
		else if(!sort_required && item->order != prev_order)
		{
			sort_required = true;
		}

		items.emplace_back(item);
	}

	if(sort_required)
	{
		items.sort(
			[](const std::shared_ptr<flex_item>& item1, const std::shared_ptr<flex_item>& item2)
			{
				if(item1->order < item2->order)
				{
					return true;
				}

				if(item1->order == item2->order)
				{
					return item1->src_order < item2->src_order;
				}

				return false;
			});
	}

	for(auto& item : items)
	{
		// 1/64px slack so percentages summing to 100% stay on one line
		if(!line.items.empty() && !single_line &&
		   line.main_size + line.gaps() + main_gap + item->main_size > container_main_size + pixel_t(1.0f / 64.0f))
		{
			lines.emplace_back(line);
			line = flex_line(reverse_main, reverse_cross);
			line.main_gap = main_gap;
		}

		line.base_size += item->base_size;
		line.main_size += item->main_size;
		if(!item->auto_margin_main_start.is_default())
		{
			line.num_auto_margin_main_start++;
		}

		if(!item->auto_margin_main_end.is_default())
		{
			line.num_auto_margin_main_end++;
		}

		line.items.push_back(item);
	}

	if(!line.items.empty())
	{
		lines.emplace_back(line);
	}

	return lines;
}

std::shared_ptr<yurba::html::render_item> yurba::html::render_item_flex::init()
{
	if(m_reused)
	{
		m_reused = false;
		return shared_from_this();
	}

	src_el()->add_render(shared_from_this());

	decltype(m_children) new_children;
	decltype(m_children) inlines;

	auto convert_inlines = [&]()
	{
		if(!inlines.empty())
		{
			auto not_space =
				std::find_if(inlines.rbegin(), inlines.rend(), [&](const std::shared_ptr<render_item>& el) { return !el->is_space(); });
			if(not_space != inlines.rend())
			{
				inlines.erase(not_space.base(), inlines.end());
			}
			else
			{
				// not rendered even with white-space: pre, css-flexbox-1 §4
				inlines.clear();
				return;
			}

			auto anon_el = std::make_shared<html_tag>(src_el());
			auto anon_ri = new_render<render_item_inline_context>(anon_el);

			for(const auto& inl : inlines)
			{
				anon_ri->add_child(inl);
			}

			anon_ri->parent(shared_from_this());

			new_children.push_back(anon_ri->init());
			inlines.clear();
		}
	};

	for(const auto& el : m_children)
	{
		if(el->src_el()->css().get_display() == display_inline_text)
		{
			if(!inlines.empty())
			{
				inlines.push_back(el);
			}
			else
			{
				if(!el->is_white_space())
				{
					inlines.push_back(el);
				}
			}
		}
		else
		{
			convert_inlines();

			if(el->src_el()->is_block_box())
			{
				el->parent(shared_from_this());
				new_children.push_back(el->init());
			}
			else
			{
				auto anon_el = std::make_shared<html_tag>(el->src_el());
				auto anon_ri = new_render<render_item_inline_context>(anon_el);

				anon_ri->add_child(el->init());
				anon_ri->parent(shared_from_this());
				new_children.push_back(anon_ri->init());
			}
		}
	}

	convert_inlines();
	children() = new_children;

	return shared_from_this();
}

yurba::html::pixel_t yurba::html::render_item_flex::get_first_baseline()
{
	if(css().get_flex_direction() == flex_direction_row || css().get_flex_direction() == flex_direction_row_reverse)
	{
		if(!m_lines.empty())
		{
			const auto& first_line = m_lines.front();
			if(first_line.first_baseline.type() != baseline::baseline_type_none)
			{
				return first_line.cross_start + first_line.first_baseline.get_offset_from_top(first_line.cross_size) + content_offset_top();
			}

			if(first_line.last_baseline.type() != baseline::baseline_type_none)
			{
				return first_line.cross_start + first_line.last_baseline.get_offset_from_top(first_line.cross_size) + content_offset_top();
			}
		}
	}

	if(!m_lines.empty())
	{
		if(!m_lines.front().items.empty())
		{
			const auto& el = m_lines.front().items.front()->el;
			return el->top() + el->get_first_baseline() + content_offset_top();
		}
	}

	return height();
}

yurba::html::pixel_t yurba::html::render_item_flex::get_last_baseline()
{
	if(css().get_flex_direction() == flex_direction_row || css().get_flex_direction() == flex_direction_row_reverse)
	{
		if(!m_lines.empty())
		{
			const auto& last_line = m_lines.back();
			if(last_line.last_baseline.type() != baseline::baseline_type_none)
			{
				return last_line.cross_start + last_line.last_baseline.get_offset_from_top(last_line.cross_size) + content_offset_top();
			}

			if(last_line.first_baseline.type() != baseline::baseline_type_none)
			{
				return last_line.cross_start + last_line.first_baseline.get_offset_from_top(last_line.cross_size) + content_offset_top();
			}
		}
	}

	if(!m_lines.empty())
	{
		if(!m_lines.back().items.empty())
		{
			const auto& el = m_lines.back().items.back()->el;
			return el->top() + el->get_last_baseline() + content_offset_top();
		}
	}

	return height();
}

// css-flexbox-1 §9.9.1
void yurba::html::render_item_flex::compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
                                                      pixel_t& max_content, pixel_t& content_min)
{
	bool row = is_one_of(css().get_flex_direction(), flex_direction_row, flex_direction_row_reverse);
	bool wrap = css().get_flex_wrap() != flex_wrap_nowrap;

	if(!computes_intrinsic() || vertical_flow() != 0 || fx().m_in_vertical)
	{
		render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
		return;
	}

	// the legend isn't an item
	std::optional<legend_scope> legend;
	if(src_el()->tag() == _fieldset_) legend.emplace(*this);

	calc_outlines(cb.render_width);

	containing_block_context inner = calculate_containing_block_context(cb).new_width(0_px, containing_block_context::size_mode_content);
	inner.intrinsic = true; // cyclic percentages act as auto
	inner.width = 0_px;
	inner.render_width = 0_px;

	pixel_t gap = css().get_column_gap().has_percentage() ? 0_px : css().get_column_gap().calc_percent(0_px);

	pixel_t min_w = 0_px;
	pixel_t max_w = 0_px;
	int count = 0;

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
				fprintf(stderr, "INTRINSIC-FLEX child %s display %d min %.2f max %.2f [%s]\n", intrinsic_path(child->src_el()).c_str(),
				        (int) c.get_display(), (float) s.min_content, (float) s.max_content, typeid(*child).name());
			}
		}

		if(row)
		{
			// a definite basis caps a non-growing item and floors a non-shrinking one
			const css_length& basis = c.get_flex_basis();
			const css_length* b = !basis.is_predefined()                                                ? &basis
			                      : basis.predef() == flex_basis_auto && !c.get_width().is_predefined() ? &c.get_width()
			                                                                                            : nullptr;

			if(b && !b->has_percentage() && (c.get_flex_grow() == 0 || c.get_flex_shrink() == 0))
			{
				child->calc_outlines(0_px);
				pixel_t box = child->content_offset_width() - child->box_sizing_width();
				pixel_t outer = std::max(0_px, b->calc_percent(0_px) - child->box_sizing_width()) + child->content_offset_width();

				auto limit = [&](pixel_t v)
				{
					if(c.get_flex_grow() == 0) v = std::min(v, outer);
					if(c.get_flex_shrink() == 0) v = std::max(v, outer);

					const css_length& mx = c.get_max_width();
					if(!mx.is_predefined() && !mx.has_percentage())
					{
						v = std::min(v, mx.calc_percent(0_px) + box);
					}

					const css_length& mn = c.get_min_width();
					if(!mn.is_predefined() && !mn.has_percentage())
					{
						v = std::max(v, mn.calc_percent(0_px) + box);
					}
					else if(mn.is_predefined() && mn.predef() == width_auto && c.get_overflow() == overflow_visible)
					{
						// css-flexbox-1 §4.5: the automatic minimum is no more than a width that is given (the
						// label of bing.com's feedback button has width: 0 until the button is hovered)
						pixel_t least = s.content_min;
						const css_length& given = c.get_width();
						if(!given.is_predefined() && !given.has_percentage())
						{
							least = std::min(least, std::max(0_px, given.calc_percent(0_px) - child->box_sizing_width()) +
							                            child->content_offset_width());
						}

						v = std::max(v, least);
					}

					return v;
				};

				s.min_content = limit(s.min_content);
				s.max_content = limit(s.max_content);
			}

			max_w += s.max_content;
			min_w = wrap ? std::max(min_w, s.min_content) : min_w + s.min_content;
		}
		else
		{
			max_w = std::max(max_w, s.max_content);
			min_w = std::max(min_w, s.min_content);
		}

		count++;
	}

	if(row && count > 1)
	{
		max_w += gap * pixel_t(count - 1);
		if(!wrap) min_w += gap * pixel_t(count - 1);
	}

	if(legend)
	{
		legend->measure(inner, fmt_ctx);
		legend->widen(max_w, min_w);
	}

	finish_intrinsic(min_w, max_w, min_content, max_content, content_min);
}

bool yurba::html::render_item_flex::fits_own_height() const
{
	const auto& c = css();
	const bool wrapping_column =
		c.get_flex_wrap() != flex_wrap_nowrap && is_one_of(c.get_flex_direction(), flex_direction_column, flex_direction_column_reverse);

	return !wrapping_column && c.get_aspect_ratio() <= 0 && !c.get_row_gap().has_percentage() && !src_el()->is_replaced() &&
	       src_el()->tag() != _button_ && !is_one_of(c.overflow_x(), overflow_auto, overflow_scroll) &&
	       !is_one_of(c.overflow_y(), overflow_auto, overflow_scroll) && !is_content_keyword(c.get_min_height()) &&
	       !is_content_keyword(c.get_max_height());
}

bool yurba::html::render_item_flex::computes_intrinsic() const
{
	// a wrapping column has one line unless something limits its height
	bool column_wrap = css().get_flex_wrap() != flex_wrap_nowrap &&
	                   is_one_of(css().get_flex_direction(), flex_direction_column, flex_direction_column_reverse) &&
	                   !(css().get_height().is_predefined() && !is_stretch(css().get_height()) && css().get_max_height().is_predefined() &&
	                     !is_stretch(css().get_max_height()));
	return intrinsic_used("flexbox") && css().get_writing_mode() == writing_mode_horizontal_tb && !column_wrap;
}
