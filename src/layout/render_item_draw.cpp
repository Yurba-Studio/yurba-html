#include <chrono>
#include "render_item.h"
#include "line_box.h"
#include "document.h"
#include "el_text.h"
#include "document_container.h"
#include "types.h"
#include <algorithm>
#include <cmath>

#include "render_item_util.h"

// YURBA_HTML_DRAWLOG=<file>: the layers whose drawing took 2 ms or more, with the time of what they hold
static FILE* layer_draw_log()
{
	static FILE* draw_log = []
	{
		const char* p = getenv("YURBA_HTML_DRAWLOG");
		return p ? fopen(p, "a") : nullptr;
	}();

	return draw_log;
}

static bool has_backdrop_below(const yurba::html::render_item& ri)
{
	for(const auto& child : ri.children())
	{
		if(!child->src_el()->css().get_backdrop_filter().empty() || has_backdrop_below(*child)) return true;
	}
	return false;
}

// a box drawn with its transform, opacity, filters and mask, once it is known not to be culled
struct yurba::html::render_item::layer_painter
{
		struct draw_timer
		{
				const render_item* ri = nullptr;
				const position* clip = nullptr;
				std::chrono::steady_clock::time_point start;

				~draw_timer()
				{
					if(!ri) return;

					const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
					if(ms < 2) return;

					const auto& el = ri->src_el();
					std::string who = _s(el->tag());
					if(const char* id = el->get_attr("id")) who += "#" + std::string(id);
					if(const char* c = el->get_attr("class")) who += "." + std::string(c).substr(0, 60);

					fprintf(layer_draw_log(), "%.1f ms %s%s%s%s clip %.0fx%.0f\n", ms, who.c_str(), ri->is_layer() ? " layer" : "",
					        el->css().get_filter().empty() ? "" : " filter", el->css().has_mask() ? " mask" : "",
					        clip ? (double) clip->width : -1.0, clip ? (double) clip->height : -1.0);

					fflush(layer_draw_log());
				}
		};

		render_item& ri;
		const uint_ptr hdc;
		const pixel_t x;
		const pixel_t y;
		const position* clip;
		const bool layer;
		const bool masked;
		document_container* const container;
		const css_filter& filter;
		const css_transform& transform;
		const float opacity;

		transform_matrix m;

		void draw();
		bool find_transform();
		bool draw_cached();
		void draw_backdrop();
		void draw_content(const position* clip, uint64_t version, filter_draw draw);
		void draw_clipped_group(const position* clip, const position& bounds);
		const position* widened(const position* clip, position& out) const;
};

void yurba::html::render_item::layer_painter::draw()
{
	if(!find_transform()) return;
	if(draw_cached()) return;

	position bounds;
	const position* layer_bounds = nullptr;
	if(layer && ri.src_el()->css().get_position() != element_position_fixed)
	{
		bounds = ri.ink_bounds();
		if(bounds.width < 1000000_px)
		{
			bounds.x += x;
			bounds.y += y;
			layer_bounds = &bounds;
		}
	}

	if(layer && !ri.css().get_backdrop_filter().empty()) draw_backdrop();

	if(layer)
	{
		container->push_layer(hdc, opacity, transform.empty() ? nullptr : &m, masked, layer_bounds,
		                      ri.src_el()->css().get_mix_blend_mode());

		// the clip is in untransformed coordinates
		if(!transform.empty()) clip = nullptr;
	}

	// only a version that says the content is the same lets the container keep the result
	draw_content(clip, filter.empty() ? 0 : ri.filter_content_version(), filter_draw_clip);

	if(layer) container->pop_layer(hdc);
}

// Inside the element's transform, in the order CSS gives: the content, its filter, clip-path, the mask.
void yurba::html::render_item::layer_painter::draw_content(const position* clip, uint64_t version, filter_draw draw)
{
	const bool clipped = !ri.css().get_clip_path().empty();

	if(filter.empty())
	{
		if(clipped && ri.src_el()->get_document()->has_backdrop_filters() && has_backdrop_below(ri))
		{
			position bounds = ri.ink_bounds_local();
			if(bounds.width < 1000000_px)
			{
				bounds.x += x;
				bounds.y += y;
				draw_clipped_group(clip, bounds);
				if(layer && masked) ri.draw_mask(hdc, x, y);
				return;
			}
		}

		if(clipped) ri.set_clip_path(x, y);
		ri.draw_layer_content(hdc, x, y, clip);
	}
	else
	{
		position bounds = ri.ink_bounds_local();
		bounds.x += x;
		bounds.y += y;

		position filter_clip;
		uint_ptr content_hdc = container->push_filter(hdc, filter, bounds, &ri, version, draw);

		if(draw == filter_draw_clip) clip = widened(clip, filter_clip);
		if(draw != filter_draw_none) ri.draw_layer_content(content_hdc, x, y, draw == filter_draw_all ? nullptr : clip);

		// what is set here cuts the filter's result and not what it filters
		if(clipped) ri.set_clip_path(x, y);
		container->pop_filter(hdc, content_hdc);
	}

	if(clipped) container->del_clip();
	if(layer && masked) ri.draw_mask(hdc, x, y);
}

// A backdrop filter below a clip-path sees the content uncut, and nothing from outside the element. So the content is
// drawn whole and the shape is its mask.
void yurba::html::render_item::layer_painter::draw_clipped_group(const position* clip, const position& bounds)
{
	container->push_layer(hdc, 1.0f, nullptr, true, &bounds, mix_blend_mode_normal);
	ri.draw_layer_content(hdc, x, y, clip);

	container->begin_mask(hdc);
	ri.set_clip_path(x, y);

	background_layer shape;
	shape.border_box = bounds;
	shape.clip_box = bounds;
	shape.origin_box = bounds;
	container->draw_solid_fill(hdc, shape, web_color(255, 255, 255));

	container->del_clip();
	container->pop_layer(hdc);
}

// a blur pulls in pixels from around the drawn area
const yurba::html::position* yurba::html::render_item::layer_painter::widened(const position* clip, position& out) const
{
	pixel_t l;
	pixel_t t;
	pixel_t r;
	pixel_t b;
	filter_extent(filter, l, t, r, b);

	const pixel_t margin = std::max({l, t, r, b});
	if(!clip || margin <= 0_px) return clip;

	out = *clip;
	out.x -= margin;
	out.y -= margin;
	out.width += margin * 2_px;
	out.height += margin * 2_px;
	return &out;
}

// false: nothing shows
bool yurba::html::render_item::layer_painter::find_transform()
{
	if(layer && !transform.empty())
	{
		position border_box = ri.m_pos;
		border_box.x += x;
		border_box.y += y;
		border_box += ri.bx().m_padding;
		border_box += ri.bx().m_borders;

		double ox = static_cast<float>(border_box.x + ri.src_el()->css().get_transform_origin_x().calc_percent(border_box.width));
		double oy = static_cast<float>(border_box.y + ri.src_el()->css().get_transform_origin_y().calc_percent(border_box.height));

		m = transform_matrix::translate(ox, oy) * transform_to_matrix(transform, border_box.width, border_box.height) *
		    transform_matrix::translate(-ox, -oy);

		// a non-invertible transform draws nothing, not hairline borders
		if(std::abs(m.a * m.d - m.b * m.c) < 1e-9) return false;
	}

	return true;
}

// Animated transform/opacity and sticky boxes: the container may cache the layer. false: it doesn't keep this one
bool yurba::html::render_item::layer_painter::draw_cached()
{
	static const bool sticky_layers = []
	{
		const char* v = getenv("YURBA_HTML_STICKY_LAYER");
		return v && *v == '1';
	}();

	// the overlay is drawn every frame, so its boxes are kept as layers
	bool overlay_pass = ri.src_el()->get_document()->draw_mode() == document::draw_overlay;
	bool sticky_layer = (sticky_layers || overlay_pass) && !layer &&
	                    is_one_of(ri.css().get_position(), element_position_sticky, element_position_fixed) && !masked &&
	                    ri.css().get_mix_blend_mode() == mix_blend_mode_normal && ri.css().get_clip_rect().size() != 4;

	if(((layer && ri.src_el()->is_animated()) || sticky_layer) && ri.src_el()->css().get_mix_blend_mode() == mix_blend_mode_normal &&
	   ri.css().get_backdrop_filter().empty())
	{
		position local = ri.ink_bounds_local();
		if(local.width < 1000000_px)
		{
			// A child that moves inside the layer (a cover rotating over a spinner) moves these bounds, and the bitmap
			// is made for the bounds of that moment. The container compares only its size, so where the bounds start
			// is a part of the version: the bitmap of other bounds was drawn shifted, and stayed so.
			const float at[2] = {static_cast<float>(local.x - ri.m_pos.x), static_cast<float>(local.y - ri.m_pos.y)};
			uint32_t at_bits[2];
			memcpy(at_bits, at, sizeof(at_bits));

			local.x += x;
			local.y += y;

			const auto& doc = ri.src_el()->get_document();
			uint64_t version =
				(static_cast<uint64_t>(static_cast<unsigned>(doc->content_generation())) << 32) | ri.src_el()->content_version();
			version ^= ((static_cast<uint64_t>(at_bits[0]) << 32) | at_bits[1]) * 0x9E3779B97F4A7C15ull;

			// the selection is painted with the text (el_text::draw), and grey in an unfocused view
			if(doc->has_selection())
				version ^=
					(static_cast<uint64_t>(doc->selection_version()) * 2 + (container->view_active() ? 1 : 0)) * 0xC2B2AE3D27D4EB4Full;

			layer_cache cache = container->begin_cached_layer(hdc, &ri, version, local, opacity, transform.empty() ? nullptr : &m);
			if(cache == layer_cache_record)
			{
				if(masked) container->push_layer(hdc, 1.0f, nullptr, true, &local, mix_blend_mode_normal);
				draw_content(nullptr, version, filter_draw_all);
				if(masked) container->pop_layer(hdc);
				container->end_cached_layer(hdc);
			}

			if(cache != layer_cache_none) return true;
		}
	}

	return false;
}

void yurba::html::render_item::layer_painter::draw_backdrop()
{
	background_layer area;
	area.border_box = ri.m_pos;
	area.border_box.x += x;
	area.border_box.y += y;
	area.border_box += ri.bx().m_padding;
	area.border_box += ri.bx().m_borders;

	area.border_radius = ri.css().get_borders().radius.calc_percents(area.border_box.width, area.border_box.height);

	container->draw_backdrop_filter(hdc, ri.css().get_backdrop_filter(), area);

	pixel_t l;
	pixel_t t;
	pixel_t r;
	pixel_t b;
	filter_extent(ri.css().get_backdrop_filter(), l, t, r, b);

	position reach = area.border_box;
	reach.x -= l;
	reach.y -= t;
	reach.width += l + r;
	reach.height += t + b;

	ri.src_el()->get_document()->note_backdrop(&ri, reach);
}

void yurba::html::render_item::draw_layer(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip)
{
	layer_painter::draw_timer timer;
	if(layer_draw_log())
	{
		timer.ri = this;
		timer.clip = clip;
		timer.start = std::chrono::steady_clock::now();
	}

	// backface-visibility: hidden; preserve-3d is only approximated
	if(src_el()->css().extra().backface_skip && src_el()->css().extra().transform_style != 1) return;

	const auto& clip_rect = src_el()->css().get_clip_rect();

	struct rect_clip
	{
			document_container* c = nullptr;

			~rect_clip()
			{
				if(c) c->del_clip();
			}
	} rclip;

	if(clip_rect.size() == 4)
	{
		position bb = m_pos;
		bb.x += x;
		bb.y += y;
		bb += bx().m_padding;
		bb += bx().m_borders;

		auto edge = [&](int i, pixel_t def)
		{
			return clip_rect[i].is_predefined() ? def : clip_rect[i].calc_percent(0_px);
		};

		pixel_t t = edge(0, 0_px);
		pixel_t r = edge(1, bb.width);
		pixel_t b = edge(2, bb.height);
		pixel_t l = edge(3, 0_px);

		position rc(bb.x + l, bb.y + t, std::max(0_px, r - l), std::max(0_px, b - t));

		if(rc.width <= 0_px || rc.height <= 0_px) return;

		rclip.c = src_el()->get_document()->container();
		rclip.c->set_clip(rc, border_radiuses());
	}

	// the compositing host applies transform and opacity itself
	const bool host_effects = src_el()->get_document()->host_effects() == this;
	if(host_effects) src_el()->get_document()->note_host_effects_origin(x, y);

	// creating a layer is expensive
	if(clip && !host_effects && src_el()->css().get_position() != element_position_fixed)
	{
		position ink = ink_bounds();
		ink.x += x;
		ink.y += y;

		if(!ink.does_intersect(clip)) return;
	}

	bool layer = is_layer();
	bool masked = src_el()->css().has_mask();
	document_container* container = src_el()->get_document()->container();

	static const css_filter no_filter;
	const css_filter& filter = layer ? src_el()->css().get_filter() : no_filter;

	static const css_transform no_transform;
	const auto& transform = host_effects ? no_transform : src_el()->css().get_transform();
	const float opacity = host_effects ? 1.0f : src_el()->css().get_opacity();

	// nothing of it shows: YouTube keeps a hover ring at opacity 0 with will-change: opacity in each of its buttons,
	// and drawing one made a layer for it, 20 ms for the masthead's few on every scroll frame
	if(layer && opacity <= 0.0f) return;

	layer_painter painter{*this, hdc, x, y, clip, layer, masked, container, filter, transform, opacity};
	painter.draw();
}

// to be taken off with del_clip()
void yurba::html::render_item::set_clip_path(pixel_t x, pixel_t y)
{
	position content = m_pos;
	content.x += x;
	content.y += y;

	position padding = content;
	padding += bx().m_padding;

	position border = padding;
	border += bx().m_borders;

	position margin = border;
	margin += bx().m_margins;

	border_radiuses radius = css().get_borders().radius.calc_percents(border.width, border.height);
	src_el()->get_document()->container()->set_clip_shape(
		resolve_clip_path(src_el()->css().get_clip_path(), border, padding, content, margin, radius));
}

void yurba::html::render_item::draw_layer_content(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip)
{
	src_el()->draw(hdc, x, y, clip, shared_from_this());

	if(fx().m_vertical)
	{
		transform_matrix t = vertical_matrix(x, y);
		document_container* container = src_el()->get_document()->container();
		container->push_layer(hdc, 1.0f, &t, false);
		draw_stacking_context(hdc, x, y, nullptr, creates_stacking_context());
		container->pop_layer(hdc);
	}
	else
	{
		// with z-index: auto, the ancestor context draws positioned descendants
		draw_stacking_context(hdc, x, y, clip, creates_stacking_context());
	}

	if(has_scrollbars() || has_resizer()) draw_scrollbars(hdc, x, y);
}

// into the masked layer the content is in
void yurba::html::render_item::draw_mask(uint_ptr hdc, pixel_t x, pixel_t y)
{
	document_container* container = src_el()->get_document()->container();
	container->begin_mask(hdc);

	const background& mask = src_el()->css().get_mask();
	position pos = m_pos;
	pos.x += x;
	pos.y += y;

	for(int i = mask.get_layers_number() - 1; i >= 0; i--)
	{
		background_layer mask_layer;
		if(!mask.get_layer(i, pos, src_el().get(), shared_from_this(), mask_layer))
		{
			continue;
		}

		const double dpr = src_el()->device_pixel_ratio();
		mask_layer.border_box.round(dpr);
		mask_layer.clip_box.round(dpr);
		mask_layer.origin_box.round(dpr);

		const int_vector& composite = src_el()->css().get_mask_composite();
		container->set_mask_composite(hdc, i == mask.get_layers_number() - 1 || composite.empty() ? mask_composite_add
		                                                                                          : composite[i % composite.size()]);
		mask.draw_layer(hdc, i, mask_layer, container);
	}

	container->set_mask_composite(hdc, mask_composite_add);
}

bool yurba::html::render_item::composites_transparently() const
{
	const auto& c = css();
	return c.get_opacity() >= 1.0f && c.get_transform().empty() && c.get_filter().empty() && c.get_backdrop_filter().empty() &&
	       c.get_mix_blend_mode() == mix_blend_mode_normal && !c.has_mask() && c.get_clip_path().empty() && !fx().m_vertical;
}

bool yurba::html::render_item::is_overlay_box() const
{
	const auto& c = css();
	auto pos = c.get_position();

	if(pos != element_position_fixed && pos != element_position_sticky) return false;
	if(paint_z_index() < 0 || m_overlay_blocked) return false;

	// a fixed box inside a transform belongs to the transform
	for(auto a = parent(); a; a = a->parent())
	{
		if(a->is_root()) break;
		if(pos == element_position_fixed && a->contains_fixed()) return false;

		// a stacking context that only orders its content doesn't block compositing
		if(a->creates_stacking_context() && !(a->is_painted_positioned() && a->composites_transparently())) return false;
		if(pos == element_position_sticky && a->css().get_position() == element_position_fixed) return false;
		if(pos == element_position_sticky && is_sticky_scroller(*a)) return false;
	}

	return true;
}

void yurba::html::render_item::draw_stacking_context(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, bool with_positioned)
{
	if(!is_visible())
	{
		return;
	}

	// outer clips are under this context's layers; its fixed boxes can't escape them
	document::stacking_scope scope(*src_el()->get_document());

	// overlay: root-context positioned boxes with z-index >= 0
	if(is_root() && src_el()->get_document()->draw_mode() == document::draw_overlay)
	{
		for(int z_index : painted_z_indexes())
		{
			if(z_index >= 0) draw_children(hdc, x, y, clip, draw_positioned, z_index);
		}

		return;
	}

	if(with_positioned)
	{
		for(int z_index : painted_z_indexes())
		{
			if(z_index < 0)
			{
				draw_children(hdc, x, y, clip, draw_positioned, z_index);
			}
		}
	}

	draw_children(hdc, x, y, clip, draw_block, 0);
	draw_children(hdc, x, y, clip, draw_floats, 0);
	draw_children(hdc, x, y, clip, draw_inlines, 0);

	if(with_positioned)
	{
		for(int z_index : painted_z_indexes())
		{
			if(z_index >= 0)
			{
				draw_children(hdc, x, y, clip, draw_positioned, z_index);
			}
		}
	}
}

// order-modified document order; out-of-flow boxes count as order 0
const std::list<std::shared_ptr<yurba::html::render_item>>&
yurba::html::render_item::paint_order(std::list<std::shared_ptr<render_item>>& store) const
{
	if(!is_one_of(css().get_display(), display_flex, display_inline_flex, display_grid, display_inline_grid)) return m_children;

	auto order_of = [](const std::shared_ptr<render_item>& el)
	{
		const auto& c = el->src_el()->css();
		return c.get_position() == element_position_absolute || c.get_position() == element_position_fixed ? 0 : c.get_order();
	};

	bool any = false;
	for(const auto& el : m_children)
	{
		if(order_of(el) != 0)
		{
			any = true;
			break;
		}
	}

	if(!any) return m_children;

	store = m_children;
	store.sort([&](const std::shared_ptr<render_item>& a, const std::shared_ptr<render_item>& b) { return order_of(a) < order_of(b); });
	return store;
}

// what draw_children draws its children with in one phase
struct yurba::html::render_item::children_painter
{
		struct shift_guard
		{
				position& p;
				pixel_t dx = 0_px;
				pixel_t dy = 0_px;

				shift_guard(position& p, const std::shared_ptr<render_item>& el) : p(p)
				{
					if(el->src_el()->css().get_position() != element_position_sticky) return;

					el->sticky_offset(dx, dy);
					p.x += dx;
					p.y += dy;
				}

				~shift_guard()
				{
					p.x -= dx;
					p.y -= dy;
				}
		};

		render_item& ri;
		const uint_ptr hdc;
		const position* const clip;
		const draw_flag flag;
		const int zindex;
		const document::ptr doc;
		position pos;

		void push_clip(pixel_t x, pixel_t y);
		void draw(const std::shared_ptr<render_item>& el);
		bool draw_phase(const std::shared_ptr<render_item>& el);
		bool draw_positioned_box(const std::shared_ptr<render_item>& el);
};

void yurba::html::render_item::children_painter::push_clip(pixel_t x, pixel_t y)
{
	position clip_box = ri.m_pos;
	clip_box.x += x;
	clip_box.y += y;
	clip_box += ri.bx().m_padding;

	position border_box = clip_box;
	border_box += ri.bx().m_borders;

	const pixel_t unlimited = 1000000;
	if(ri.src_el()->css().overflow_clip_x())
	{
		clip_box.y -= unlimited;
		clip_box.height += unlimited * 2;
	}
	else if(ri.src_el()->css().overflow_clip_y())
	{
		clip_box.x -= unlimited;
		clip_box.width += unlimited * 2;
	}

	border_radiuses bdr_radius = ri.src_el()->css().get_borders().radius.calc_percents(border_box.width, border_box.height);
	bdr_radius -= ri.bx().m_borders;

	if(ri.src_el()->css().overflow_clip_x() || ri.src_el()->css().overflow_clip_y())
	{
		bdr_radius = border_radiuses();
	}

	// fixed descendants escape it unless this box contains them
	doc->push_drawn_clip(clip_box, bdr_radius, ri.contains_fixed());
}

void yurba::html::render_item::children_painter::draw(const std::shared_ptr<render_item>& el)
{
	if(clip)
	{
		position ink = el->ink_bounds();
		ink.x += pos.x;
		ink.y += pos.y;

		if(!ink.does_intersect(clip)) return;
	}

	if(!draw_phase(el)) return;

	if(flag == draw_positioned)
	{
		if(!el->creates_stacking_context())
		{
			const int clips = el->src_el()->css().get_position() == element_position_absolute ? el->escaped_clips() : 0;
			auto out = doc->escape_drawn_clips(clips);

			el->draw_children(hdc, pos.x, pos.y, clip, flag, zindex);
			doc->restore_drawn_clips(out);
		}
	}
	else
	{
		if(el->src_el()->css().get_float() == float_none && el->src_el()->css().get_display() != display_inline_block &&
		   !el->is_painted_positioned())
		{
			el->draw_children(hdc, pos.x, pos.y, clip, flag, zindex);

			// scrollbars go over the content, after its last phase
			if(flag == draw_inlines && (el->has_scrollbars() || el->has_resizer())) el->draw_scrollbars(hdc, pos.x, pos.y);
		}
	}
}

// false: the children are drawn already, or not in this phase
bool yurba::html::render_item::children_painter::draw_phase(const std::shared_ptr<render_item>& el)
{
	bool process = true;
	switch(flag)
	{
	case draw_positioned:
		if(el->is_painted_positioned() && el->paint_z_index() == zindex) process = draw_positioned_box(el);
		break;

	case draw_block:
		if(!el->src_el()->is_inline() && el->src_el()->css().get_float() == float_none && !el->is_painted_positioned())
		{
			el->src_el()->draw(hdc, pos.x, pos.y, clip, el);
		}
		break;

	case draw_floats:
		if(el->src_el()->css().get_float() != float_none && !el->is_painted_positioned())
		{
			el->src_el()->draw(hdc, pos.x, pos.y, clip, el);
			el->draw_stacking_context(hdc, pos.x, pos.y, clip, false);
			if(el->has_scrollbars() || el->has_resizer()) el->draw_scrollbars(hdc, pos.x, pos.y);
			process = false;
		}
		break;

	case draw_inlines:
		if(el->src_el()->is_inline() && el->src_el()->css().get_float() == float_none && !el->is_painted_positioned())
		{
			const bool box = el->src_el()->is_replaced() ||
			                 is_one_of(el->src_el()->css().get_display(), display_inline_block, display_inline_flex, display_inline_grid);
			if(box && el_text::hides_box(*el)) return false;

			el->src_el()->draw(hdc, pos.x, pos.y, clip, el);
			if(el->src_el()->css().get_display() == display_inline_block || el->src_el()->css().get_display() == display_inline_flex ||
			   el->src_el()->css().get_display() == display_inline_grid)
			{
				el->draw_stacking_context(hdc, pos.x, pos.y, clip, false);
				if(el->has_scrollbars() || el->has_resizer()) el->draw_scrollbars(hdc, pos.x, pos.y);
				process = false;
			}
		}
		break;

	default:
		break;
	}

	return process;
}

bool yurba::html::render_item::children_painter::draw_positioned_box(const std::shared_ptr<render_item>& el)
{
	// viewport-attached boxes go to the overlay, the rest to the content
	auto mode = ri.src_el()->get_document()->draw_mode();

	if(mode != document::draw_all && !(mode == document::draw_overlay && doc->in_overlay_box()))
	{
		bool overlay = el->is_overlay_box() || el->is_promoted();
		if((mode == document::draw_content) == overlay)
		{
			if(mode == document::draw_overlay && el->creates_stacking_context() && el->composites_transparently())
			{
				for(int z : el->painted_z_indexes())
					el->draw_children(hdc, pos.x, pos.y, clip, draw_positioned, z);

				return false;
			}

			return !overlay && !el->creates_stacking_context();
		}

		if(mode == document::draw_overlay)
		{
			if(auto* out = doc->overlay_collect())
			{
				out->push_back(el);
				return !el->creates_stacking_context();
			}

			if(doc->overlay_only() && doc->overlay_only() != el.get()) return !el->creates_stacking_context();
		}
	}

	document::overlay_scope inside(*doc, mode == document::draw_overlay);
	if(el->src_el()->css().get_position() == element_position_fixed)
	{
		// ancestors' overflow clips up to the containing block don't apply
		auto escaped = doc->escape_drawn_clips();

		pixel_t shift_x;
		pixel_t shift_y;
		el->fixed_shift(shift_x, shift_y);

		el->draw_layer(hdc, doc->fixed_origin_x() + shift_x, doc->fixed_origin_y() + shift_y, clip);
		doc->restore_drawn_clips(escaped);
	}
	else if(int clips = el->src_el()->css().get_position() == element_position_absolute ? el->escaped_clips() : 0)
	{
		auto escaped = doc->escape_drawn_clips(clips);

		el->draw_layer(hdc, pos.x, pos.y, clip);
		doc->restore_drawn_clips(escaped);
	}
	else
	{
		el->draw_layer(hdc, pos.x, pos.y, clip);
	}

	return !el->creates_stacking_context();
}

// multicol: the content is drawn once per column, clipped to its part
void yurba::html::render_item::draw_columns(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, draw_flag flag, int zindex)
{
	document_container* container = src_el()->get_document()->container();
	const pixel_t big = 1000000;

	for(const auto& p : fx().m_multicol->parts)
	{
		// a column overflows sideways, not down
		position part(x + m_pos.x + p.x - big, y + m_pos.y + p.top, (p.spanner ? m_pos.width : fx().m_multicol->width) + big * 2,
		              p.end - p.start);
		if(clip && !part.does_intersect(clip)) continue;

		src_el()->get_document()->push_drawn_clip(part, border_radiuses(), true);

		fxw().m_drawing_column = true;
		draw_children(hdc, x + p.x, y + p.top - p.start, clip, flag, zindex);
		fxw().m_drawing_column = false;
		src_el()->get_document()->pop_drawn_clip();
	}

	if(flag == draw_block && css().get_column_rule_style() > border_style_hidden && css().get_column_rule_width().val() > 0)
	{
		borders rule;
		rule.left.width = css().get_column_rule_width().calc_percent(0_px);
		rule.left.style = (border_style) css().get_column_rule_style();
		rule.left.color = css().get_column_rule_color().is_current_color ? css().get_color() : css().get_column_rule_color();

		for(const auto& s : fx().m_multicol->sets)
		{
			for(size_t i = 1; i < s.count; i++)
			{
				const auto& p = fx().m_multicol->parts[s.first + i];
				position at(x + m_pos.x + p.x - fx().m_multicol->gap / 2_px - rule.left.width / 2_px, y + m_pos.y + s.top, rule.left.width,
				            s.height);

				container->draw_borders(hdc, rule, at, false);
			}
		}
	}
}

void yurba::html::render_item::draw_children(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, draw_flag flag, int zindex)
{
	if(src_el()->css().skips_contents()) return;

	const auto other_pass = [&](const std::shared_ptr<render_item>& el)
	{
		return el->is_painted_positioned() &&
		       (flag != draw_positioned || (el->paint_z_index() != zindex && el->creates_stacking_context()));
	};

	const auto legend = legend_apart();
	if(legend && !fx().m_drawing_column && legend->is_visible() && !other_pass(legend))
	{
		position pos = m_pos;
		pos.x += x;
		pos.y += y;

		children_painter painter{*this, hdc, clip, flag, zindex, src_el()->get_document(), pos};
		children_painter::shift_guard shifted(painter.pos, legend);
		painter.draw(legend);
	}

	if(fx().m_multicol && !fx().m_drawing_column)
	{
		draw_columns(hdc, x, y, clip, flag, zindex);
		return;
	}

	position pos = m_pos;
	pos.x += x - get_scroll_left();
	pos.y += y - get_scroll_top();

	children_painter painter{*this, hdc, clip, flag, zindex, src_el()->get_document(), pos};

	// TODO: overflow clipping for inline elements
	bool clip_children = clips_overflow() && src_el()->css().get_display() != display_inline;
	if(clip_children) painter.push_clip(x, y);

	std::list<std::shared_ptr<render_item>> ordered;
	const auto& painted = paint_order(ordered);

	const z_pass_list* pass = nullptr;
	const auto keep_pass = flag == draw_positioned ? z_pass(zindex, &painted == &m_children, pass) : nullptr;

	const bool lists_current = flag == draw_positioned && painter.doc->positioned_lists_current();

	size_t next = 0;
	auto it = painted.cbegin();
	while(true)
	{
		const std::shared_ptr<render_item>* elp;

		if(pass)
		{
			if(next == pass->size()) break;

			elp = (*pass)[next++];
		}
		else
		{
			if(it == painted.cend()) break;

			elp = &*it++;
		}

		const auto& el = *elp;

		if(el->m_text_leaf && (flag == draw_positioned || flag == draw_floats)) continue;
		if(lists_current && el->m_none_positioned && el->m_not_listed) continue;
		if(el == legend) continue;

		// nothing of a positioned box is drawn in another phase, nor of a stacking context in another z-index's pass;
		// checked before the ink bounds: Leaflet gives each map marker its own z-index, one pass per value
		if(other_pass(el)) continue;

		children_painter::shift_guard shifted(painter.pos, el);
		if(el->is_visible() && !el->m_clamp_hidden) painter.draw(el);
	}

	if(clip_children)
	{
		painter.doc->pop_drawn_clip();
	}
}

// What draw_positioned passes look at, per z-index value: a box with markers at hundreds of z-indexes (Leaflet) ran a
// pass per value over every child, even with each child's check cheap ~5 ms per hit test for 1500 of them.
struct yurba::html::render_item::z_passes
{
		int generation = -1;
		size_t children = 0;
		bool off = false;               // walk the children: few values, or many children every pass visits
		std::vector<int> zs;            // sorted
		std::vector<z_pass_list> lists; // per value in zs: its stacking contexts and the rest, in tree order
		z_pass_list rest;               // the other children but texts: any other value
};

std::shared_ptr<yurba::html::render_item::z_passes> yurba::html::render_item::z_pass(int zindex, bool tree_order, const z_pass_list*& list)
{
	list = nullptr;

	// flex and grid order: the walk follows a copy
	if(!tree_order || m_children.size() < 32) return nullptr;

	const int generation = src_el()->get_document()->z_generation();
	std::shared_ptr<z_passes> zp = fx().m_z_passes;

	if(!zp || zp->generation != generation || zp->children != m_children.size())
	{
		zp = std::make_shared<z_passes>();
		zp->generation = generation;
		zp->children = m_children.size();

		std::vector<std::pair<int, size_t>> own; // z, index
		std::vector<size_t> rest_at;
		std::vector<const std::shared_ptr<render_item>*> all;

		all.reserve(m_children.size());
		for(const auto& c : m_children)
		{
			// nothing of a text is drawn or hit in these passes, and joined lines and overflow splits replace its boxes
			// without a new generation
			if(c->m_text_leaf) continue;

			if(c->is_painted_positioned() && c->creates_stacking_context())
				own.emplace_back(c->paint_z_index(), all.size());
			else
				rest_at.push_back(all.size());

			all.push_back(&c);
		}

		std::stable_sort(own.begin(), own.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

		size_t values = 0;
		for(size_t i = 0; i < own.size(); i++)
		{
			if(i == 0 || own[i].first != own[i - 1].first) values++;
		}

		// each list repeats the rest: only worth it while that stays small
		if(values < 8 || rest_at.size() * values > m_children.size() * 4)
			zp->off = true;
		else
		{
			for(size_t i : rest_at)
				zp->rest.push_back(all[i]);

			for(size_t i = 0; i < own.size();)
			{
				size_t end = i;
				while(end < own.size() && own[end].first == own[i].first)
					end++;

				z_pass_list merged;
				merged.reserve(end - i + rest_at.size());
				size_t a = i;
				size_t b = 0;

				while(a < end || b < rest_at.size())
				{
					if(b == rest_at.size() || (a < end && own[a].second < rest_at[b]))
						merged.push_back(all[own[a++].second]);
					else
						merged.push_back(all[rest_at[b++]]);
				}

				zp->zs.push_back(own[i].first);
				zp->lists.push_back(std::move(merged));
				i = end;
			}
		}

		fxw().m_z_passes = zp;
	}

	if(zp->off) return nullptr;

	auto at = std::lower_bound(zp->zs.begin(), zp->zs.end(), zindex);
	list = at != zp->zs.end() && *at == zindex ? &zp->lists[at - zp->zs.begin()] : &zp->rest;
	return zp;
}

bool yurba::html::render_item::listed_z_indexes(std::vector<int>& z_indexes) const
{
	if(!contains_absolute()) return false;

	for(const auto& el : fx().m_positioned)
	{
		z_indexes.push_back(el->paint_z_index());

		// what is inside a layer that contains no absolute boxes is in this list too
		if(el->creates_stacking_context() ? !el->contains_absolute() : !el->listed_z_indexes(z_indexes)) return false;
	}

	return true;
}

const std::vector<int>& yurba::html::render_item::painted_z_indexes()
{
	auto sort_unique = [](std::vector<int>& list)
	{
		std::ranges::sort(list);
		const auto rest = std::ranges::unique(list);
		list.erase(rest.begin(), rest.end());
	};

	// cached per z generation
	int generation = src_el()->get_document()->z_generation();

	if(fx().m_z_generation != generation)
	{
		fxw().m_z_generation = generation;

		auto& z_indexes = fxw().m_z_indexes;
		z_indexes.clear();
		const bool listed = src_el()->get_document()->positioned_lists_current() && listed_z_indexes(z_indexes);
		if(!listed)
		{
			z_indexes.clear();
			collect_z_indexes(z_indexes);
		}

		sort_unique(z_indexes);

		static const char* const check = getenv("YURBA_HTML_EXTENT_CHECK");
		if(check && *check && listed)
		{
			std::vector<int> walked;
			collect_z_indexes(walked);
			sort_unique(walked);

			if(walked != z_indexes)
			{
				if(FILE* f = fopen(check, "a"))
				{
					fprintf(f, "z-indexes of the lists differ from a walk: %s\n", intrinsic_path(src_el()).c_str());
					fclose(f);
				}
			}
		}
	}

	return fx().m_z_indexes;
}
