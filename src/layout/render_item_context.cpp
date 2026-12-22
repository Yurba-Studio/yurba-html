#include "render_item.h"
#include "document.h"
#include "types.h"
#include <algorithm>

void yurba::html::render_item::calc_cb_length(const css_length& len, pixel_t percent_base, containing_block_context::typed_pixel& out_value,
                                              bool height) const
{
	if(!len.is_predefined())
	{
		if(len.has_percentage())
		{
			// a definite length, or layouts cached under the two types would miss
			out_value.value = len.calc_percent(percent_base);
			out_value.type =
				height ? containing_block_context::cbc_value_type_absolute : containing_block_context::cbc_value_type_percentage;
		}
		else
		{
			out_value.value = src_el()->get_document()->to_pixels(len, css().get_font_metrics(), 0_px);
			out_value.type = containing_block_context::cbc_value_type_absolute;
		}
	}
}

yurba::html::rendered_width yurba::html::render_item::render_fit(pixel_t x, pixel_t y, const containing_block_context& cb, pixel_t box,
                                                                 formatting_context* fmt_ctx)
{
	pixel_t base = cb.percent_base >= 0_px ? cb.percent_base : static_cast<pixel_t>(cb.width);
	calc_outlines(base);
	containing_block_context self = calculate_containing_block_context(cb);

	pixel_t content = box - content_offset_width();
	if(self.max_width.type != containing_block_context::cbc_value_type_none) content = std::min(content, self.max_width.value);
	if(self.min_width.type != containing_block_context::cbc_value_type_none) content = std::max(content, self.min_width.value);
	content = std::max(content, 0_px);

	containing_block_context exact = cb.new_width(
		content + box_sizing_width(), (cb.size_mode & containing_block_context::size_mode_content) |
										  containing_block_context::size_mode_exact_width | containing_block_context::size_mode_used_width);

	exact.percent_base = base;
	return render(x, y, exact, fmt_ctx);
}

bool yurba::html::render_item::width_keyword_resolved() const
{
	const auto& c = css();
	return intrinsic_used("keywords") && is_content_keyword(c.get_width()) && !src_el()->is_replaced() &&
	       !is_one_of(c.get_display(), display_table, display_inline_table, display_table_cell) && c.vertical_direction() == 0 &&
	       !fx().m_in_vertical;
}

// css-sizing-3 §3.2 content keywords
void yurba::html::render_item::resolve_width_keywords(const containing_block_context& cb_context, containing_block_context& ret)
{
	const auto& c = css();
	auto keyword = &render_item::is_content_keyword;

	// not for tables, cells, replaced elements, or a width set by a flex container
	bool width = width_keyword_resolved() && ret.width.type == containing_block_context::cbc_value_type_auto &&
	             (cb_context.size_mode & containing_block_context::size_mode_exact_width) == 0;
	if(fx().m_resolving_keywords || c.vertical_direction() != 0 || fx().m_in_vertical ||
	   !(width || keyword(c.get_min_width()) || keyword(c.get_max_width())))
	{
		return;
	}

	fxw().m_resolving_keywords = true;

	// intrinsic() may lay the box out with other outlines
	auto margins = bx().m_margins;
	auto padding = bx().m_padding;
	auto borders = bx().m_borders;

	auto s = intrinsic(cb_context, nullptr);

	bxw().m_margins = margins;
	bxw().m_padding = padding;
	bxw().m_borders = borders;

	fxw().m_resolving_keywords = false;

	auto size_of = [&](const css_length& l)
	{
		switch(l.predef())
		{
		case width_min_content:
			return s.box_min;
		case width_max_content:
			return s.box_max;
		default:
		{
			pixel_t avail = cb_context.width.value - content_offset_width();
			return std::min(s.box_max, std::max(s.box_min, avail));
		}
		}
	};

	// box-sizing box; box_sizing_width is subtracted later
	if(width)
	{
		ret.width = {size_of(c.get_width()) + box_sizing_width(), containing_block_context::cbc_value_type_absolute};
		ret.render_width = ret.width;
	}

	if(keyword(c.get_min_width()))
	{
		ret.min_width = {size_of(c.get_min_width()) + box_sizing_width(), containing_block_context::cbc_value_type_absolute};
	}

	if(keyword(c.get_max_width()))
	{
		ret.max_width = {size_of(c.get_max_width()) + box_sizing_width(), containing_block_context::cbc_value_type_absolute};
	}
}

bool yurba::html::render_item::is_indefinite_percentage(const css_length& len, const containing_block_context& cb_context) const
{
	if(len.is_predefined() || !len.has_percentage())
	{
		return false;
	}

	if(src_el()->css().get_position() == element_position_absolute || src_el()->css().get_position() == element_position_fixed)
	{
		return false;
	}

	if(cb_context.height_indefinite) return true;

	return cb_context.height.type == containing_block_context::cbc_value_type_auto;
}

// the steps that size a box's containing_block_context from its parent's
struct yurba::html::render_item::context_sizer
{
		render_item& ri;
		const containing_block_context& cb_context;
		containing_block_context& ret;
		const std::shared_ptr<render_item>& par;
		const bool stretch_w;
		const bool stretch_h;

		void set_width();
		void set_height();
		void stretch_limits();
		void limits_to_content_box();
		void width_from_ratio();
		void height_from_ratio();
		void clamp_to_limits();
};

void yurba::html::render_item::context_sizer::set_width()
{
	if((cb_context.size_mode & containing_block_context::size_mode_exact_width) != 0)
	{
		ret.width.value = cb_context.width;
		ret.width.type = containing_block_context::cbc_value_type_absolute;
	}
	else
	{
		const auto* width = &ri.css().get_width();

		if(par && (par->css().get_display() == display_flex || par->css().get_display() == display_inline_flex))
		{
			if(!ri.css().get_flex_basis().is_predefined() && ri.css().get_flex_basis().val() >= 0)
			{
				if(par->css().get_flex_direction() == flex_direction_row || par->css().get_flex_direction() == flex_direction_row_reverse)
				{
					ret.width.type = containing_block_context::cbc_value_type_auto;
					ret.width.value = 0;
					width = nullptr;
				}
			}
		}

		if(width != nullptr)
		{
			ri.calc_cb_length(*width, cb_context.width, ret.width);
			if(is_stretch(*width) && stretch_w)
			{
				ret.width.value = std::max(cb_context.width.value - ri.content_offset_width(), 0_px) + ri.box_sizing_width();
				ret.width.type = containing_block_context::cbc_value_type_absolute;
			}
		}
	}
}

void yurba::html::render_item::context_sizer::set_height()
{
	if((cb_context.size_mode & containing_block_context::size_mode_exact_height) != 0)
	{
		ret.height.value = cb_context.height;
		ret.height.type = containing_block_context::cbc_value_type_absolute;
	}
	else
	{
		const auto* height = &ri.css().get_height();

		if(par && (par->css().get_display() == display_flex || par->css().get_display() == display_inline_flex))
		{
			if(!ri.css().get_flex_basis().is_predefined() && ri.css().get_flex_basis().val() >= 0)
			{
				if(par->css().get_flex_direction() == flex_direction_column ||
				   par->css().get_flex_direction() == flex_direction_column_reverse)
				{
					ret.height.type = containing_block_context::cbc_value_type_auto;
					ret.height.value = 0;
					height = nullptr;
				}
			}
		}

		// CSS 2.2 §10.5: a percentage of an unspecified height is auto
		if(height != nullptr && !ri.is_indefinite_percentage(*height, cb_context))
		{
			ri.calc_cb_length(*height, cb_context.height, ret.height, true);
		}

		if(height != nullptr && is_stretch(*height) && stretch_h && cb_context.height.type != containing_block_context::cbc_value_type_auto)
		{
			ret.height.value = std::max(cb_context.height.value - ri.content_offset_height(), 0_px) + ri.box_sizing_height();
			ret.height.type = containing_block_context::cbc_value_type_absolute;
		}
	}
}

void yurba::html::render_item::context_sizer::stretch_limits()
{
	const auto& c = ri.css();

	pixel_t w = std::max(cb_context.width.value - ri.content_offset_width(), 0_px) + ri.box_sizing_width();
	bool defh = stretch_h && cb_context.height.type != containing_block_context::cbc_value_type_auto;
	pixel_t h = std::max(cb_context.height.value - ri.content_offset_height(), 0_px) + ri.box_sizing_height();

	auto set = [](containing_block_context::typed_pixel& v, pixel_t val)
	{
		v = {val, containing_block_context::cbc_value_type_absolute};
	};

	if(stretch_w && is_stretch(c.get_min_width())) set(ret.min_width, w);
	if(stretch_w && is_stretch(c.get_max_width())) set(ret.max_width, w);
	if(defh && is_stretch(c.get_min_height())) set(ret.min_height, h);
	if(defh && is_stretch(c.get_max_height())) set(ret.max_height, h);
}

void yurba::html::render_item::context_sizer::limits_to_content_box()
{
	if(ret.min_width.type != containing_block_context::cbc_value_type_none)
	{
		ret.min_width.value -= ri.box_sizing_width();
	}

	if(ret.max_width.type != containing_block_context::cbc_value_type_none)
	{
		ret.max_width.value -= ri.box_sizing_width();
	}

	if(ret.min_height.type != containing_block_context::cbc_value_type_none)
	{
		ret.min_height.value -= ri.box_sizing_height();
	}

	if(ret.max_height.type != containing_block_context::cbc_value_type_none)
	{
		ret.max_height.value -= ri.box_sizing_height();
	}
}

void yurba::html::render_item::context_sizer::width_from_ratio()
{
	if(ri.css().get_aspect_ratio() > 0 && ret.width.type == containing_block_context::cbc_value_type_auto &&
	   ret.height.type == containing_block_context::cbc_value_type_absolute && !ri.css().get_height().is_predefined() &&
	   (cb_context.size_mode & containing_block_context::size_mode_content) == 0 && !ri.src_el()->is_replaced() && !ri.is_flex_item() &&
	   !ri.is_grid_item() && is_one_of(ri.css().get_display(), display_block, display_flex, display_grid, display_list_item) &&
	   ri.css().get_float() == float_none && is_one_of(ri.css().get_position(), element_position_static, element_position_relative))
	{
		pixel_t box_width = ret.height.value * pixel_t(ri.css().get_aspect_ratio());

		if(ri.css().get_min_width().is_predefined() && ri.css().get_overflow() <= overflow_visible)
		{
			auto* self = &ri;
			const position place = ri.m_pos;
			const pixel_t least =
				self->measure(0_px, 0_px, cb_context.new_width(ri.content_offset_width(), containing_block_context::size_mode_content),
			                  nullptr)
					.natural_width;

			self->m_pos = place;
			box_width = std::max(box_width, least - ri.content_offset_width() + ri.box_sizing_width());
		}

		if(ret.max_width.type != containing_block_context::cbc_value_type_none)
		{
			box_width = std::min(box_width, ret.max_width.value + ri.box_sizing_width());
		}

		if(ret.min_width.type != containing_block_context::cbc_value_type_none)
		{
			box_width = std::max(box_width, ret.min_width.value + ri.box_sizing_width());
		}

		ret.width = containing_block_context::typed_pixel(box_width, containing_block_context::cbc_value_type_absolute);
		ret.render_width = box_width - ri.box_sizing_width();
	}
}

// makes the auto height definite for children's percentages
void yurba::html::render_item::context_sizer::height_from_ratio()
{
	if(ri.css().get_aspect_ratio() > 0 && ret.height.type == containing_block_context::cbc_value_type_auto &&
	   (cb_context.size_mode & containing_block_context::size_mode_content) == 0)
	{
		pixel_t box_width = -1_px;

		if(ret.width.type == containing_block_context::cbc_value_type_absolute)
		{
			box_width = ret.width.value;
		}
		else if(ret.width.type == containing_block_context::cbc_value_type_auto &&
		        is_one_of(ri.css().get_display(), display_block, display_flex, display_grid, display_list_item) &&
		        ri.css().get_float() == float_none &&
		        (ri.css().get_position() == element_position_static || ri.css().get_position() == element_position_relative))
		{
			box_width = ret.width.value + ri.box_sizing_width();
		}

		if(box_width > 0_px)
		{
			if(ret.max_width.type != containing_block_context::cbc_value_type_none)
			{
				box_width = std::min(box_width, ret.max_width.value + ri.box_sizing_width());
			}

			if(ret.min_width.type != containing_block_context::cbc_value_type_none)
			{
				box_width = std::max(box_width, ret.min_width.value + ri.box_sizing_width());
			}

			ret.height.value = box_width / pixel_t(ri.css().get_aspect_ratio());
			ret.height.type = containing_block_context::cbc_value_type_absolute;
		}
	}
}

void yurba::html::render_item::context_sizer::clamp_to_limits()
{
	// clamp before layout, so the content isn't laid out wider
	if((cb_context.size_mode & containing_block_context::size_mode_content) == 0 && !ri.is_root() &&
	   is_one_of(ri.css().get_display(), display_block, display_flex, display_grid, display_list_item, display_inline_block,
	             display_inline_flex, display_inline_grid))
	{
		pixel_t w = ret.render_width;

		if(ret.max_width.type != containing_block_context::cbc_value_type_none && w > ret.max_width.value)
		{
			w = ret.max_width.value;
		}

		if(ret.min_width.type != containing_block_context::cbc_value_type_none && w < ret.min_width.value)
		{
			w = ret.min_width.value;
		}

		if(w != ret.render_width)
		{
			ret.width.value += w - ret.render_width;
			ret.render_width = w;
		}
	}

	// The children's percentages are of the height the box ends up with: height: 100% under max-height: 23px gave
	// the icons of bing.com's search box the 52 px of the form. An exact height is clamped by whoever set it.
	if(ret.height.type == containing_block_context::cbc_value_type_absolute &&
	   (cb_context.size_mode & containing_block_context::size_mode_exact_height) == 0 && !ri.is_root())
	{
		const pixel_t content = ret.height.value - ri.box_sizing_height();
		pixel_t h = content;

		if(ret.max_height.type != containing_block_context::cbc_value_type_none && h > ret.max_height.value) h = ret.max_height.value;
		if(ret.min_height.type != containing_block_context::cbc_value_type_none && h < ret.min_height.value) h = ret.min_height.value;
		if(h != content) ret.height.value += h - content;
	}
}

yurba::html::containing_block_context
yurba::html::render_item::calculate_containing_block_context(const containing_block_context& cb_context)
{
	containing_block_context ret;
	ret.context_idx = cb_context.context_idx + 1;
	ret.intrinsic = cb_context.intrinsic;

	ret.width.value = ret.max_width.value = cb_context.width.value - content_offset_width();

	if(src_el()->css().get_position() != element_position_absolute && src_el()->css().get_position() != element_position_fixed)
	{
		ret.height.value = cb_context.height.value - content_offset_height();
	}

	// table cells use auto; flex/grid containers stretch their items themselves
	auto par = parent();
	bool par_flex = par && is_one_of(par->css().get_display(), display_flex, display_inline_flex);
	bool par_grid = par && is_one_of(par->css().get_display(), display_grid, display_inline_grid);

	bool stretch_w =
		!(par_grid || (par_flex && !is_one_of(par->css().get_flex_direction(), flex_direction_row, flex_direction_row_reverse)));
	bool stretch_h = !(par_grid || par_flex);

	context_sizer sizer{*this, cb_context, ret, par, stretch_w, stretch_h};

	if(src_el()->css().get_display() != display_table_cell)
	{
		sizer.set_width();
		sizer.set_height();

		if(ret.width.type != containing_block_context::cbc_value_type_auto && src_el()->is_root())
		{
			ret.width.value -= content_offset_width();
		}

		if(ret.height.type != containing_block_context::cbc_value_type_auto && src_el()->is_root())
		{
			ret.height.value -= content_offset_height();
		}
	}

	ret.render_width = ret.width;

	const css_length& height_size = css().calc_size(1);
	ret.height_indefinite = height_size.is_calc_size() && height_size.size_basis() != width_stretch;

	if((cb_context.size_mode & containing_block_context::size_mode_exact_height) != 0 &&
	   (cb_context.size_mode & containing_block_context::size_mode_indefinite_height) != 0)
	{
		ret.height_indefinite = true;
	}

	{
		// A grid gives its item the width it found (shrink-to-fit, or a later layout at the same width), while the
		// percentages are of the grid area: max-width: calc(100% - 40px) took 40 px off the item's own width, and
		// again on every layout after the first.
		const pixel_t base = par_grid && cb_context.percent_base >= 0_px ? cb_context.percent_base : static_cast<pixel_t>(cb_context.width);
		calc_cb_length(src_el()->css().get_min_width(), base, ret.min_width);
		calc_cb_length(src_el()->css().get_max_width(), base, ret.max_width);
	}

	resolve_width_keywords(cb_context, ret);
	sizer.stretch_limits();

	// CSS 2.2 §10.7: percentages of an indefinite height are 0/none
	if(!is_indefinite_percentage(src_el()->css().get_min_height(), cb_context))
	{
		calc_cb_length(src_el()->css().get_min_height(), cb_context.height, ret.min_height, true);
	}

	if(!is_indefinite_percentage(src_el()->css().get_max_height(), cb_context))
	{
		calc_cb_length(src_el()->css().get_max_height(), cb_context.height, ret.max_height, true);
	}

	if(ret.width.type != containing_block_context::cbc_value_type_auto)
	{
		ret.render_width = ret.width.value - box_sizing_width();
	}

	sizer.limits_to_content_box();

	// an exact width is clamped already; again would compound on every re-render
	if((cb_context.size_mode & containing_block_context::size_mode_exact_width) != 0)
	{
		auto par = parent();

		if((par && (par->css().get_display() == display_flex || par->css().get_display() == display_inline_flex)) ||
		   css().get_position() == element_position_absolute || css().get_position() == element_position_fixed ||
		   (cb_context.size_mode & containing_block_context::size_mode_used_width) != 0)
		{
			ret.min_width.type = containing_block_context::cbc_value_type_none;
			ret.max_width.type = containing_block_context::cbc_value_type_none;
		}
	}

	sizer.width_from_ratio();
	sizer.height_from_ratio();

	// CSS 2.2 §10.1: an anonymous block's parent resolves percentage heights
	if(src_el()->is_anonymous() && ret.height.type == containing_block_context::cbc_value_type_auto &&
	   cb_context.height.type != containing_block_context::cbc_value_type_auto)
	{
		ret.height = cb_context.height;
	}

	sizer.clamp_to_limits();
	return ret;
}
