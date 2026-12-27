#include "render_item.h"
#include "render_inline.h"
#include "html_tag.h"
#include "el_control.h"
#include "document.h"
#include "types.h"
#include "css_calc.h"
#include <algorithm>
#include <cmath>

// css-contain-2 size containment
bool yurba::html::render_item::size_contained() const
{
	return (css().get_contain() & (contain_size | contain_inline_size)) && !src_el()->is_replaced() &&
	       !is_one_of(src_el()->tag(), _select_, _input_, _textarea_) &&
	       !is_one_of(css().get_display(), display_table, display_inline_table, display_grid, display_inline_grid) &&
	       css().vertical_direction() == 0 && !fx().m_in_vertical;
}

yurba::html::pixel_t yurba::html::render_item::contain_intrinsic(const css_length& l)
{
	return l.is_predefined() ? 0_px : std::max(0_px, l.calc_percent(0_px));
}

// auto <length>: the last size laid out without containment, else the length
yurba::html::pixel_t yurba::html::render_item::contain_intrinsic_width() const
{
	if(css().cis_auto_width() && src_el()->remembered_width() >= 0) return pixel_t(src_el()->remembered_width());
	return contain_intrinsic(css().get_contain_intrinsic_width());
}

yurba::html::pixel_t yurba::html::render_item::contain_intrinsic_height() const
{
	if(css().cis_auto_height() && src_el()->remembered_height() >= 0) return pixel_t(src_el()->remembered_height());
	return contain_intrinsic(css().get_contain_intrinsic_height());
}

void yurba::html::render_item::remember_size(const containing_block_context& cb)
{
	if((cb.size_mode & containing_block_context::size_mode_content) || measuring_min_content()) return;

	if(css().cis_auto_width()) src_el()->set_remembered_width((float) m_pos.width);
	if(css().cis_auto_height()) src_el()->set_remembered_height((float) m_pos.height);
}

void yurba::html::render_item::apply_size_containment(rendered_width& ret, const containing_block_context& cb)
{
	if(!size_contained()) return;

	const auto& c = css();
	{
		pixel_t keep_min = fx().m_box_min;
		pixel_t keep_max = fx().m_box_max;

		pixel_t w = contain_intrinsic_width();
		pixel_t mn = 0_px;
		pixel_t mx = 0_px;
		pixel_t cm = 0_px;

		finish_intrinsic(w, w, mn, mx, cm);

		fx_set(&flow_part::m_box_min, keep_min);
		fx_set(&flow_part::m_box_max, keep_max);

		ret.min_width = mn;
		ret.natural_width = mx;
	}

	if(c.contains_block_size() && c.get_height().is_predefined() && !is_stretch(c.get_height()) &&
	   !(cb.size_mode & containing_block_context::size_mode_exact_height))
	{
		pixel_t h = contain_intrinsic_height();

		// Containment takes the content's height away, not the box's own ratio: a size container with
		// aspect-ratio: 16 / 15 and a width is that tall (github.com's feature cards were 0 px).
		if(c.get_aspect_ratio() > 0 && !(cb.size_mode & containing_block_context::size_mode_content))
		{
			h = std::max(h, (m_pos.width + box_sizing_width()) / pixel_t(c.get_aspect_ratio()) - box_sizing_height());
		}

		if(!c.get_max_height().is_predefined() && !is_indefinite_percentage(c.get_max_height(), cb))
		{
			h = std::min(h, c.get_max_height().calc_percent(cb.height) - box_sizing_height());
		}

		if(!c.get_min_height().is_predefined() && !is_indefinite_percentage(c.get_min_height(), cb))
		{
			h = std::max(h, c.get_min_height().calc_percent(cb.height) - box_sizing_height());
		}

		m_pos.height = std::max(0_px, h);
	}
}

yurba::html::render_item::intrinsic_sizes yurba::html::render_item::intrinsic(const containing_block_context& cb,
                                                                              formatting_context* fmt_ctx)
{
	if(css().has_calc_size() && !fx().m_calc_size_busy && calc_size_stale(cb)) resolve_calc_size(cb);

	const int gen = src_el()->get_document()->layout_generation();

	// a width from the ratio and a percentage height depends on the containing block's height, which is not in the key
	const bool by_cb_height = css().get_aspect_ratio() > 0 && css().get_height().has_percentage();
	for(const auto& c : cold_or_empty().intrinsic)
	{
		if(by_cb_height) break;

		if(c.generation == gen && c.cb_width == cb.render_width.value && c.intrinsic == cb.intrinsic)
		{
			return {c.min_content, c.max_content, c.content_min, c.box_min, c.box_max};
		}
	}

	if(fx().m_sb_v_auto) fxw().m_sb_v_on = fx().m_sb_v_used;

	pixel_t min_content = 0_px;
	pixel_t max_content = 0_px;
	pixel_t content_min = 0_px;

	if(size_contained())
	{
		calc_outlines(cb.render_width);

		pixel_t w = contain_intrinsic_width();
		finish_intrinsic(w, w, min_content, max_content, content_min);
	}
	else
	{
		if(css().calc_size(0).is_calc_size() && !fx().m_calc_size_busy)
			calc_size_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
		else
			compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);

		aspect_ratio_intrinsic(cb, min_content, max_content);
	}

	const pixel_t box_min = fx().m_box_min;
	const pixel_t box_max = fx().m_box_max;

	// YURBA_HTML_INTRINSIC_CHECK=1 prints differences from measured sizes
	static const bool check = getenv("YURBA_HTML_INTRINSIC_CHECK") != nullptr;
	if(check)
	{
		pixel_t mn = 0_px;
		pixel_t mx = 0_px;
		pixel_t cm = 0_px;

		render_item::compute_intrinsic(cb, fmt_ctx, mn, mx, cm);

		if(std::fabs((float) (mn - min_content)) > 0.5f || std::fabs((float) (mx - max_content)) > 0.5f)
		{
			std::string path = intrinsic_path(src_el());
			std::string text;
			src_el()->get_text(text);

			if(text.size() > 40) text = text.substr(0, 40);

			for(auto& ch : text)
				if(ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';

			fprintf(stderr, "INTRINSIC %s min %.2f / measured %.2f, max %.2f / measured %.2f \"%s\" [%s]\n", path.c_str(),
			        (float) min_content, (float) mn, (float) max_content, (float) mx, text.c_str(), typeid(*this).name());
		}
	}

	if(by_cb_height) return {min_content, max_content, content_min, box_min, box_max};

	auto& icache = cold().intrinsic;
	if(icache.size() >= 4) icache.erase(icache.begin());
	icache.push_back({gen, cb.render_width.value, cb.intrinsic, min_content, max_content, content_min, box_min, box_max});
	return {min_content, max_content, content_min, box_min, box_max};
}

bool yurba::html::render_item::intrinsic_used(const char* what)
{
	// whole names only; cached, since every box asks
	static const std::string list = []
	{
		const char* v = getenv("YURBA_HTML_INTRINSIC_USE");
		return "," + std::string(v ? v : "float,inline,flex,abspos,keywords,flexbox,gridbox") + ",";
	}();

	static thread_local std::unordered_map<const char*, bool> answers;

	auto it = answers.find(what);
	if(it != answers.end()) return it->second;

	bool used = list.contains("," + std::string(what) + ",");
	answers[what] = used;
	return used;
}

const char* yurba::html::render_item::intrinsic_trace()
{
	static const char* t = getenv("YURBA_HTML_INTRINSIC_TRACE");
	return t;
}

bool yurba::html::render_item::fits_by_intrinsic() const
{
	const auto& c = css();

	if(src_el()->is_replaced()) return false;
	if(c.vertical_direction() != 0 || fx().m_in_vertical) return false;
	if(c.get_aspect_ratio() > 0) return false;

	if(!is_one_of(c.get_display(), display_block, display_inline_block, display_list_item, display_flow_root, display_flex,
	              display_inline_flex, display_grid, display_inline_grid))
	{
		return false;
	}

	if(!computes_intrinsic()) return false;

	auto keyword = &render_item::is_content_keyword;
	if(keyword(c.get_min_width()) || keyword(c.get_max_width())) return false;

	return true;
}

void yurba::html::render_item::compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
                                                 pixel_t& max_content, pixel_t& content_min)
{
	calc_outlines(cb.render_width);

	// an orthogonal flow's width is its block size, from the ratio
	const uint32_t mode = css().vertical_direction() != 0 && !fx().m_in_vertical && css().get_aspect_ratio() > 0
	                          ? containing_block_context::size_mode_normal
	                          : containing_block_context::size_mode_content;

	// min-content: laid out into zero width
	rendered_width zero = measure(0_px, 0_px, cb.new_width(content_offset_width(), mode), fmt_ctx);
	min_content = zero.natural_width;
	content_min = min_content;
	fx_set(&flow_part::m_box_min, std::max(0_px, min_content - content_offset_width()));

	pixel_t avail = std::max(cb.render_width.value, pixel_t(100000));
	max_content = measure(0_px, 0_px, cb.new_width(avail + content_offset_width(), mode), fmt_ctx).natural_width;
	fx_set(&flow_part::m_box_max, std::max(fx().m_box_min, max_content - content_offset_width()));

	// a definite width is both; a table's width is only its minimum
	if(!css().get_width().is_predefined() && !css().get_width().has_percentage() && !src_el()->is_replaced())
	{
		pixel_t w = css().get_width().calc_percent(0_px) + render_offset_width();
		if(is_one_of(css().get_display(), display_table, display_inline_table))
		{
			min_content = std::max(min_content, w);
			max_content = std::max(max_content, w);
		}
		else
		{
			min_content = max_content = w;
		}
	}

	compressible_min(min_content);
	max_content = std::max(max_content, min_content);
}

void yurba::html::render_item::aspect_ratio_intrinsic(const containing_block_context& cb, pixel_t& min_content, pixel_t& max_content)
{
	const css_properties& style = css();
	const css_length& height = style.get_height();

	// a percentage of a definite height is as good as a length (a toolbar's square buttons, height: 100%)
	const bool percent = height.has_percentage();
	if(style.get_aspect_ratio() > 0 && style.get_width().is_predefined() && style.get_width().predef() == width_auto &&
	   !height.is_predefined() && (!percent || cb.height.type == containing_block_context::cbc_value_type_absolute) &&
	   !src_el()->is_replaced() && style.vertical_direction() == 0)
	{
		const bool border_box = style.get_box_sizing() == box_sizing_border_box;
		const pixel_t edges = bx().m_padding.width() + bx().m_borders.width();
		pixel_t w = pixel_t(height.calc_percent(percent ? cb.height.value : 0_px)) * pixel_t(style.get_aspect_ratio()) -
		            (border_box ? edges : 0_px);

		const css_length& least = style.get_min_width();
		if(least.is_predefined())
			w = std::max(w, fx().m_box_min);
		else if(!least.has_percentage())
			w = std::max(w, pixel_t(least.calc_percent(0_px)) - box_sizing_width());

		const css_length& most = style.get_max_width();
		if(!most.is_predefined() && !most.has_percentage()) w = std::min(w, pixel_t(most.calc_percent(0_px)) - box_sizing_width());

		w = std::max(w, 0_px);

		fxw().m_box_min = fxw().m_box_max = w;
		min_content = max_content = w + render_offset_width();
	}
}

// css-sizing-3 §5.2.2 compressible replaced elements
void yurba::html::render_item::compressible_min(pixel_t& min_content) const
{
	const auto& c = css();
	if(!compressible_control() && (!src_el()->is_replaced() || !(c.get_width().has_percentage() || c.get_max_width().has_percentage())))
		return;

	auto parent_el = src_el()->parent();
	if(c.vertical_direction() != 0 && !fx().m_in_vertical && parent_el && parent_el->css().vertical_direction() == 0) return;

	pixel_t w = 0_px;
	if(!c.get_min_width().is_predefined() && !c.get_min_width().has_percentage())
	{
		w = std::max(0_px, c.get_min_width().calc_percent(0_px) - box_sizing_width());
	}

	min_content = std::min(min_content, w + content_offset_width());
}

// Text fields, selects and textareas with a percentage width, as in Chrome (only width: with max-width: 100% a text
// field keeps its size). Their min-content was their value or placeholder: skyscanner.net's destination field pushed
// the next one aside. Date and time fields and buttons keep theirs.
bool yurba::html::render_item::compressible_control() const
{
	const auto& el = src_el();
	if(!is_one_of(el->tag(), _input_, _select_, _textarea_) || !css().get_width().has_percentage()) return false;

	auto ctl = dynamic_cast<const el_control*>(el.get());
	if(!ctl) return false;
	if(el->tag() != _input_) return true;

	return is_one_of(ctl->type(), "text", "email", "search", "password", "tel", "url", "number", "file", "color");
}

// tag#id or tag[n]; must match tools/conf/layoutdump.js
std::string yurba::html::render_item::intrinsic_path(const std::shared_ptr<element>& el)
{
	std::string path;
	for(auto e = el; e && !e->is_root(); e = e->parent())
	{
		std::string seg = e->get_tagName();
		const char* id = e->get_attr("id");
		if(id && *id)
		{
			seg += std::string("#") + id;
		}
		else if(auto par = e->parent())
		{
			int n = 0;
			for(const auto& sib : par->children())
			{
				if(sib == e) break;

				const char* sid = sib->get_attr("id");
				if(!sib->is_text() && !sib->is_comment() && !sib->is_anonymous() && !(sid && *sid) &&
				   !strcmp(sib->get_tagName(), e->get_tagName()))
				{
					n++;
				}
			}

			seg += "[" + std::to_string(n) + "]";
		}

		path = "/" + seg + path;
	}

	return path;
}

void yurba::html::render_item::finish_intrinsic(pixel_t content_min_width, pixel_t content_max_width, pixel_t& min_content,
                                                pixel_t& max_content, pixel_t& content_min)
{
	// percentages are of the size being found, so they don't apply
	const auto& c = css();

	// round up to 1/64px, or words summing to the line width wrap
	auto up = [](pixel_t w)
	{
		return pixel_t(std::ceil((float) w * 64.0f - 0.01f) / 64.0f);
	};

	pixel_t cmin = up(content_min_width);
	pixel_t cmax = up(std::max(content_max_width, content_min_width));

	fx_set(&flow_part::m_box_min, cmin);
	fx_set(&flow_part::m_box_max, cmax);

	// content-box size, -1 for none
	auto size_of = [&](const css_length& l, bool for_max) -> pixel_t
	{
		if(l.is_predefined())
		{
			switch(l.predef())
			{
			case width_min_content:
				return cmin;
			case width_max_content:
				return cmax;
			case width_fit_content:
				return for_max ? cmax : cmin;
			default:
				return -1_px;
			}
		}

		if(l.has_percentage()) return -1_px;

		return std::max(0_px, l.calc_percent(0_px) - box_sizing_width());
	};

	// matches Chrome: a percentage-width slider contributes its default width
	auto* tag = src_el()->as_html_tag();
	const bool slider = c.get_width().has_percentage() && tag && tag->is_range_input();

	auto contribution = [&](bool for_max)
	{
		pixel_t w = size_of(c.get_width(), for_max);
		if(w < 0_px) w = slider ? (for_max ? 129_px : 0_px) : for_max ? cmax : cmin;

		pixel_t mx = size_of(c.get_max_width(), for_max);
		if(mx >= 0_px) w = std::min(w, mx);

		pixel_t mn = size_of(c.get_min_width(), for_max);
		if(mn >= 0_px) w = std::max(w, mn);

		return w + content_offset_width();
	};

	min_content = contribution(false);
	max_content = contribution(true);
	{
		pixel_t w = cmin;
		pixel_t mx = size_of(c.get_max_width(), false);
		if(mx >= 0_px) w = std::min(w, mx);

		content_min = w + content_offset_width();
	}

	compressible_min(min_content);
	max_content = std::max(max_content, min_content);
}

bool yurba::html::render_item::calc_size_stale(const containing_block_context& cb) const
{
	if(css().calc_size_unresolved()) return true;
	if(cb.size_mode & containing_block_context::size_mode_exact_width) return false;

	pixel_t box = m_pos.width + bx().m_padding.width() + bx().m_borders.width() + bx().m_margins.width();
	return cb.render_width.value != fx().m_calc_size_base && std::fabs((float) (cb.render_width.value - box)) > 0.01f;
}

yurba::html::rendered_width yurba::html::render_item::render_calc_sized(pixel_t x, pixel_t y, const containing_block_context& cb,
                                                                        formatting_context* fmt_ctx, bool second_pass)
{
	fxw().m_calc_size_busy = true;
	auto ret = render(x, y, cb, fmt_ctx, second_pass);
	fxw().m_calc_size_busy = false;
	return ret;
}

void yurba::html::render_item::drop_layout_caches()
{
	m_layout_dirty = true;
	if(m_cold)
	{
		m_cold->layout.generation = -1;
		m_cold->measure.clear();
		m_cold->intrinsic.clear();
		m_cold->heights_generation = -1;
	}
}

yurba::html::pixel_t yurba::html::render_item::table_least(const containing_block_context& cb, pixel_t min_content)
{
	pixel_t least = min_content;

	// a table reports its min-content only when measured
	if(is_one_of(css().get_display(), display_table, display_inline_table))
	{
		least =
			std::max(least, measure(0_px, 0_px,
		                            cb.new_width(std::max(cb.width.value, 100000_px), containing_block_context::size_mode_content), nullptr)
		                        .min_width);
	}

	return std::max(least - content_offset_width(), 0_px);
}

void yurba::html::render_item::calc_size_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
                                                   pixel_t& max_content, pixel_t& content_min)
{
	auto& c = src_el()->css_w();
	const css_length used = c.get_width();

	fxw().m_calc_size_busy = true;
	c.set_used_size(0, css_length::predef_value(width_auto));
	drop_layout_caches();
	compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);

	// not every box type sets fx().m_box_min and fx().m_box_max
	const pixel_t box_min = table_least(cb, min_content);

	c.set_used_size(0, used);
	drop_layout_caches();
	fxw().m_calc_size_busy = false;

	const pixel_t extra = c.get_box_sizing() == box_sizing_border_box ? bx().m_padding.width() + bx().m_borders.width() : 0_px;
	const int basis = c.calc_size(0).size_basis();

	auto width = [&](pixel_t size)
	{
		calc_expr::set_size((float) (size + extra));
		return std::max(pixel_t(c.calc_size(0).calc_percent(0_px)) - extra, 0_px);
	};

	const pixel_t box_max = std::max(max_content - content_offset_width(), box_min);
	fxw().m_box_min = width(basis == width_max_content ? box_max : box_min);
	fxw().m_box_max = width(basis == width_min_content ? box_min : box_max);

	min_content = fx().m_box_min + content_offset_width();
	max_content = fx().m_box_max + content_offset_width();
	content_min = min_content;
}

// the used values of calc-size() sizes. Indexes: width, height, min-width, min-height, max-width, max-height
struct yurba::html::render_item::calc_sizer
{
		render_item& ri;
		css_properties& c;
		const containing_block_context& cb;
		const bool border_box = c.get_box_sizing() == box_sizing_border_box;
		const pixel_t width_base = cb.render_width.value;
		const pixel_t height_base = cb.height.type == containing_block_context::cbc_value_type_absolute ? cb.height.value : 0_px;
		const float ratio = c.get_aspect_ratio();

		void set_width_limits();
		void set_width();
		void set_heights();

		void stale() { ri.drop_layout_caches(); }

		// size is the box-sizing box
		void value(int i, pixel_t size, pixel_t base)
		{
			calc_expr::set_size((float) size);
			c.set_used_size(i, css_length(std::max((float) c.calc_size(i).calc_percent(base), 0.0f), css_units_px));
		}

		bool flex_row() const
		{
			return ri.is_flex_item() &&
			       is_one_of(ri.src_el()->parent()->css().get_flex_direction(), flex_direction_row, flex_direction_row_reverse);
		}

		// render() alone leaves shrink-to-fit to render_fit
		bool shrinks() const
		{
			if(is_one_of(c.get_position(), element_position_absolute, element_position_fixed))
			{
				return c.get_offsets().left.is_predefined() || c.get_offsets().right.is_predefined();
			}

			return is_one_of(c.get_display(), display_inline_block, display_inline_flex, display_inline_grid, display_inline_table) ||
			       c.get_float() != float_none;
		}
};

void yurba::html::render_item::calc_sizer::set_width_limits()
{
	stale();

	// the ratio mustn't limit the automatic minimum
	c.set_aspect_ratio(0);
	auto sizes = ri.intrinsic(cb, nullptr);
	c.set_aspect_ratio(ratio);

	stale();
	ri.calc_outlines(cb.render_width);
	const pixel_t extra = border_box ? ri.bx().m_padding.width() + ri.bx().m_borders.width() : 0_px;

	for(int i : {2, 4})
	{
		if(!c.calc_size(i).is_calc_size()) continue;

		int basis = c.calc_size(i).size_basis();

		// min-width: auto: the content, or the width if less
		pixel_t automatic = 0_px;
		if(i == 2 && (ri.is_flex_item() || ratio > 0))
		{
			const css_length& width = c.get_width();
			automatic = sizes.box_min;
			if(!width.is_predefined() && !width.has_percentage())
				automatic = std::min(automatic, pixel_t(width.calc_percent(0_px)) - extra);
		}

		pixel_t size = basis == width_min_content   ? sizes.box_min
		               : basis == width_max_content ? sizes.box_max
		               : basis == width_fit_content
		                   ? std::min(sizes.box_max, std::max(sizes.box_min, width_base - ri.content_offset_width()))
		                   : automatic;
		value(i, size + extra, width_base);
	}
}

void yurba::html::render_item::calc_sizer::set_width()
{
	stale();

	const int basis = c.calc_size(0).size_basis();
	const pixel_t box_edge = border_box ? ri.bx().m_padding.width() + ri.bx().m_borders.width() : 0_px;
	const css_length& height = c.get_height();

	if(basis == width_auto && ratio > 0 && !height.is_predefined() && !height.has_percentage())
	{
		ri.calc_outlines(cb.render_width);
		const pixel_t edges = ri.bx().m_padding.width() + ri.bx().m_borders.width();
		const pixel_t tall =
			pixel_t(height.calc_percent(0_px)) + (border_box ? 0_px : ri.bx().m_padding.height() + ri.bx().m_borders.height());

		value(0, tall * pixel_t(ratio) - (border_box ? 0_px : edges), width_base);
	}
	else if(basis != width_stretch && (basis != width_auto || flex_row() || shrinks()))
	{
		auto sizes = ri.intrinsic(cb, nullptr);
		ri.calc_outlines(cb.render_width);

		const pixel_t least = ri.table_least(cb, sizes.min_content);
		const pixel_t most = std::max(sizes.max_content - ri.content_offset_width(), least);
		const pixel_t fit = basis == width_min_content ? least
		                    : basis == width_max_content || (basis == width_auto && flex_row())
		                        ? most
		                        : std::min(most, std::max(least, width_base - ri.content_offset_width()));

		value(0, fit + (border_box ? ri.bx().m_padding.width() + ri.bx().m_borders.width() : 0_px), width_base);
	}
	else
	{
		ri.render(0_px, 0_px, cb, nullptr, true);
		value(0, ri.m_pos.width + box_edge, width_base);
	}
}

void yurba::html::render_item::calc_sizer::set_heights()
{
	stale();

	const css_length height = c.get_height();
	if(!c.calc_size(1).is_calc_size()) c.set_used_size(1, css_length::predef_value(width_auto));

	const bool content = c.calc_size(3).is_calc_size() && c.calc_size(3).size_basis() == width_auto && !c.calc_size(1).is_calc_size();
	if(content) c.set_aspect_ratio(0);

	ri.render(0_px, 0_px, cb, nullptr, true);
	c.set_aspect_ratio(ratio);
	if(!c.calc_size(1).is_calc_size()) c.set_used_size(1, height);

	const pixel_t size = ri.m_pos.height + (border_box ? ri.bx().m_padding.height() + ri.bx().m_borders.height() : 0_px);

	for(int i : {1, 3, 5})
	{
		if(!c.calc_size(i).is_calc_size()) continue;

		pixel_t basis_size = size;
		if(i == 3 && c.calc_size(3).size_basis() == width_auto)
		{
			const bool automatic = ratio > 0 || (ri.is_flex_item() && !flex_row());
			if(!automatic)
				basis_size = 0_px;
			else if(!height.is_predefined() && !height.has_percentage() && ratio <= 0)
				basis_size = std::min(basis_size, pixel_t(height.calc_percent(0_px)));
		}

		value(i, basis_size, height_base);
	}
}

void yurba::html::render_item::resolve_calc_size(const containing_block_context& containing_block)
{
	fxw().m_calc_size_base = containing_block.render_width.value;

	auto& c = src_el()->css_w();
	containing_block_context cb = containing_block;
	cb.size_mode &= ~(containing_block_context::size_mode_exact_width | containing_block_context::size_mode_exact_height |
	                  containing_block_context::size_mode_used_width);

	fxw().m_calc_size_busy = true;

	for(int i = 0; i < 6; i++)
	{
		if(c.calc_size(i).is_calc_size()) c.set_used_size(i, css_length::predef_value(c.calc_size(i).size_basis()));
	}

	calc_sizer sizer{*this, c, cb};

	if(c.calc_size(2).is_calc_size() || c.calc_size(4).is_calc_size()) sizer.set_width_limits();
	if(c.calc_size(0).is_calc_size()) sizer.set_width();
	if(c.calc_size(1).is_calc_size() || c.calc_size(3).is_calc_size() || c.calc_size(5).is_calc_size()) sizer.set_heights();

	drop_layout_caches();
	fxw().m_calc_size_busy = false;
}
