#include "render_fieldset.h"
#include "document.h"
#include "types.h"
#include <algorithm>

namespace yurba::html
{
	std::shared_ptr<render_item> render_item::legend_box() const
	{
		// in a vertical writing mode it stays an ordinary block
		if(!m_fieldset || css().vertical_direction() != 0 || fx().m_in_vertical) return nullptr;

		for(const auto& child : m_children)
		{
			const auto& el = child->src_el();
			if(el->tag() != _legend_ || el->parent_ptr() != src_el().get()) continue;

			const auto& c = el->css();
			if(c.get_float() == float_none && c.get_display() != display_none &&
			   !is_one_of(c.get_position(), element_position_absolute, element_position_fixed))
			{
				return child;
			}
		}

		return nullptr;
	}

	pixel_t render_item::fieldset_room() const
	{
		if(css().vertical_direction() != 0 || fx().m_in_vertical) return 0_px;
		return std::max(0_px, bx().m_borders.top - css().get_borders().top.width.calc_percent(0_px));
	}

	legend_scope::legend_scope(render_item_block& box) : m_box(box), m_next(box.m_children.end())
	{
		const auto legend = box.legend_box();
		if(!legend) return;

		const auto at = std::find(box.m_children.begin(), box.m_children.end(), legend);
		m_next = std::next(at);
		m_taken.splice(m_taken.begin(), box.m_children, at);
	}

	legend_scope::~legend_scope()
	{
		m_box.m_children.splice(m_next, m_taken);
	}

	void legend_scope::measure(const containing_block_context& cb, formatting_context* fmt_ctx)
	{
		if(m_taken.empty()) return;

		const auto sizes = m_taken.front()->intrinsic(cb, fmt_ctx);
		m_max_content = sizes.max_content;
		m_min_content = sizes.min_content;
	}

	void legend_scope::widen(pixel_t& max_content, pixel_t& min_content) const
	{
		max_content = std::max(max_content, m_max_content);
		min_content = std::max(min_content, m_min_content);
	}

	// an automatic width is fit-content
	void legend_scope::lay_out(render_item& el, const containing_block_context& cb, formatting_context* fmt_ctx)
	{
		const css_length& given = el.css().get_width();
		const bool fits = given.is_predefined() && given.predef() == width_auto;

		if(fits && render_item::intrinsic_used("float") && el.fits_by_intrinsic())
		{
			measure(cb, fmt_ctx);
			const pixel_t fit = std::min(m_max_content, std::max(m_min_content, static_cast<pixel_t>(cb.width)));
			el.render_fit(0_px, 0_px, cb, fit, fmt_ctx);
			return;
		}

		const rendered_width natural = el.render(0_px, 0_px, cb, fmt_ctx);

		// a percentage is of the width being looked for
		if(!given.has_percentage())
		{
			m_max_content = natural.natural_width;
			m_min_content = natural.min_width;
		}

		if(fits && natural.natural_width < el.width())
		{
			containing_block_context narrow = cb.new_width(natural.natural_width);
			narrow.render_width = natural.natural_width;
			el.render(0_px, 0_px, narrow, fmt_ctx);
		}
	}

	// automatic margins first, then text-align of the legend itself
	pixel_t legend_scope::inline_shift(const render_item& el, pixel_t width) const
	{
		const pixel_t free = width - el.width();
		const bool rtl = m_box.css().get_direction() == direction_rtl;

		if(free > 0_px)
		{
			const auto& margins = el.css().get_margins();
			const bool left = margins.left.is_predefined();
			const bool right = margins.right.is_predefined();
			if(left && right) return free / 2_px;
			if(left) return free;
			if(right) return 0_px;

			switch(el.css().get_text_align_keyword())
			{
			case text_align_left:
				return 0_px;
			case text_align_right:
				return free;
			case text_align_center:
				return free / 2_px;
			default:
				break;
			}
		}

		return rtl ? free : 0_px;
	}

	bool legend_scope::place(const containing_block_context& self_size, pixel_t width, formatting_context* fmt_ctx)
	{
		const pixel_t border = m_box.css().get_borders().top.width.calc_percent(0_px);
		const pixel_t before = m_box.border_top();
		pixel_t area = border;

		if(!m_taken.empty())
		{
			render_item& el = *m_taken.front();
			// a percentage height is of the whole height, the legend's room too
			containing_block_context cb = self_size.new_width(width);
			cb.render_width = width;
			if(cb.height.type == containing_block_context::cbc_value_type_absolute)
				cb.height.value = std::max(0_px, cb.height.value - (m_box.box_sizing_height() - m_box.legend_room()));

			lay_out(el, cb, fmt_ctx);

			// The middle of a lower legend is on the middle of the border, a higher one starts at the top of the box.
			// The margin above it counts for nothing.
			const pixel_t height = el.height() - el.get_margins().height();
			const pixel_t top = std::max(0_px, (border - height) / 2_px);
			area = std::max(border, top + height + el.margin_bottom());

			el.pos().x = inline_shift(el, width) + el.content_offset_left();
			el.pos().y = top + el.border_top() + el.padding_top() - area - m_box.padding_top();
			el.apply_relative_shift(cb);
		}

		if(area == before) return false;

		m_box.bxw().m_borders.top = area;
		return true;
	}
} // namespace yurba::html
