#include "render_item.h"
#include "line_box.h"
#include "html_tag.h"
#include "el_text.h"
#include "render_inline.h"
#include "document.h"
#include "document_container.h"
#include "types.h"
#include <algorithm>
#include <cmath>

// at its content's height the box needs no vertical scrollbar
bool yurba::html::render_item::as_tall_as_content(const containing_block_context& cb) const
{
	if((cb.size_mode & containing_block_context::size_mode_exact_height) != 0)
	{
		return (cb.size_mode & containing_block_context::size_mode_indefinite_height) != 0;
	}

	const auto& c = css();
	return c.get_height().is_predefined() && c.get_max_height().is_predefined() && c.get_aspect_ratio() <= 0 &&
	       !is_one_of(c.get_position(), element_position_absolute, element_position_fixed);
}

namespace
{
	using namespace yurba::html;

	// Rather too little: a letter of two or three bytes counts as so many of these. Counting stops at enough.
	float text_area(const render_item& item, float width, float size, float enough)
	{
		const auto* text = dynamic_cast<const el_text*>(item.src_el().get());
		const auto* box = dynamic_cast<const render_text*>(&item);
		const float one = size * size * 0.25f;
		if(!text || !box || one <= 0) return 0;

		const std::string& s = text->display_text();
		const size_t begin = box->has_piece() ? std::min(box->m_piece_begin, s.size()) : 0;
		const size_t end = box->has_piece() ? std::min(box->m_piece_end, s.size()) : s.size();

		const white_space spaces = item.css().get_white_space();
		const bool wraps = spaces != white_space_nowrap && spaces != white_space_pre;
		const float line = spaces == white_space_pre ? width * size : 0;

		float area = 0;
		for(size_t i = begin; i < end && area < enough; i++)
		{
			if(wraps && static_cast<unsigned char>(s[i]) > ' ')
				area += one;
			else if(s[i] == '\n')
				area += line;
		}

		return area;
	}

	// Adds up a rough area of the text in a box until there is more than enough of it. Too little is fine, too much is not.
	void add_content_area(const render_item& item, float width, float enough, float& area)
	{
		const bool rows = is_one_of(item.css().get_display(), display_block, display_list_item, display_flow_root);

		for(const auto& child : item.children())
		{
			if(area >= enough) return;

			const auto& el = child->src_el();
			const auto& c = child->css();
			const float size = (float) c.get_font_size();

			if(el->is_break())
			{
				area += width * size;
				continue;
			}

			if(el->is_text())
			{
				area += text_area(*child, width, size, enough - area);
				continue;
			}

			if(is_one_of(c.get_position(), element_position_absolute, element_position_fixed)) continue;
			if(!c.get_height().is_predefined() || !c.get_max_height().is_predefined() || c.get_overflow() != overflow_visible) continue;

			const float before = area;
			add_content_area(*child, width, enough, area);

			// a paragraph takes whole lines
			if(rows && area > before && c.get_float() == float_none && is_one_of(c.get_display(), display_block, display_list_item))
				area = std::max(area, before + width * size);
		}
	}

	// The height a box gets from its container or its CSS, 0 if it isn't known before the layout. Rather too much: borders,
	// padding and max-height are left in.
	float known_height(const render_item& item, const containing_block_context& cb)
	{
		if((cb.size_mode & containing_block_context::size_mode_exact_height) != 0) return (float) cb.height.value;

		const auto& c = item.css();
		const auto& height = c.get_height();
		if(height.is_predefined() || is_one_of(c.get_position(), element_position_absolute, element_position_fixed)) return 0;

		if(!height.has_percentage()) return (float) item.src_el()->get_document()->to_pixels(height, c.get_font_metrics(), 0_px);
		if(cb.height_indefinite || cb.height.type == containing_block_context::cbc_value_type_auto) return 0;

		return (float) height.calc_percent(cb.height);
	}

	// A long text clearly needs a scrollbar in a box of a given height. Without this it was laid out whole, only to be laid
	// out again a scrollbar narrower.
	bool clearly_overflows(const render_item& item, const containing_block_context& cb)
	{
		const float width = (float) cb.render_width.value;
		const float height = known_height(item, cb);
		if(width <= 0 || height <= 0) return false;

		const float enough = width * height * 4;
		float area = 0;
		add_content_area(item, width, enough, area);
		return area >= enough;
	}

	// The width may come from the content's, which was measured without a guessed scrollbar
	bool width_may_follow_content(const render_item& item)
	{
		for(const render_item* box = &item; !box->is_root(); box = box->parent().get())
		{
			const auto around = box->parent();
			if(!around) return true;

			const auto& c = box->css();
			if(c.get_float() != float_none || is_one_of(c.get_position(), element_position_absolute, element_position_fixed)) return true;
			if(!is_one_of(c.get_display(), display_block, display_flex, display_grid, display_flow_root, display_list_item)) return true;

			const auto& p = around->css();
			const bool in_flex = is_one_of(p.get_display(), display_flex, display_inline_flex);
			if(is_one_of(p.get_display(), display_grid, display_inline_grid)) return true;

			if(in_flex && is_one_of(p.get_flex_direction(), flex_direction_row, flex_direction_row_reverse)) return true;
			if(!c.get_width().is_predefined())
			{
				if(c.get_width().units() != css_units_percentage) return false;
				continue;
			}

			if(c.get_width().predef() != width_auto) return true;
			if(!in_flex) continue;

			auto align = c.get_flex_align_self();
			if(align == flex_align_items_auto) align = p.get_flex_align_items();
			if(!is_one_of(align, flex_align_items_normal, flex_align_items_stretch)) return true;
		}
		return false;
	}
} // namespace

// A flex container measures its item as tall as its content and then gives it its height. Each layout starts with the
// scrollbar it had at the same kind of height, or both would lay the content out twice.
void yurba::html::render_item::start_scrollbar(const containing_block_context& cb)
{
	// the width by the content has the bar's room in it
	const bool by_content = (cb.size_mode & containing_block_context::size_mode_content) != 0;

	// A new box starts with the scrollbar the last box of its tag and classes had: a single-page app makes the page's
	// scroller anew for each address, and finding the scrollbar laid the page out twice.
	auto doc = src_el()->get_document();
	if(!fx().m_sb_v_used && !by_content && !as_tall_as_content(cb) &&
	   ((doc->has_scrollbar_shapes() && cold().layout.generation < 0 && doc->scrollbar_shape_known(scrollbar_shape())) ||
	    ((m_layout_dirty || cold().layout.generation < 0) && clearly_overflows(*this, cb))))
	{
		fxw().m_sb_v_used = true;
		fxw().m_sb_v_guess = true;
	}

	fxw().m_sb_v_on = (by_content || !as_tall_as_content(cb)) && fx().m_sb_v_used;
}

std::string yurba::html::render_item::scrollbar_shape() const
{
	const auto& el = src_el();
	const char* classes = el->get_attr("class");
	return std::string(el->get_tagName()) + "." + (classes ? classes : "");
}

void yurba::html::render_item::finish_scrollbar(const containing_block_context& cb)
{
	if(measuring_min_content() || (cb.size_mode & containing_block_context::size_mode_content) != 0) return;
	if(s_size_only && as_tall_as_content(cb)) return;

	const bool found = fx().m_sb_v_on != fx().m_sb_v_used || (fx().m_sb_v_guess && fx().m_sb_v_on && width_may_follow_content(*this));
	fx_set(&flow_part::m_sb_v_guess, false);
	if(!found) return;

	fxw().m_sb_v_used = fx().m_sb_v_on;
	src_el()->get_document()->note_scrollbar_shape(scrollbar_shape(), fx().m_sb_v_on);
	src_el()->get_document()->scrollbar_shown(shared_from_this());
}

void yurba::html::render_item::mark_scrollbar_shown()
{
	const uint32_t exact = containing_block_context::size_mode_exact_width;
	auto around = parent();
	if(!around || !m_cold || m_layout_dirty || (m_cold->layout.cb.size_mode & exact) == 0)
	{
		mark_layout_dirty();
		return;
	}

	around->mark_layout_dirty();
	m_cold->intrinsic.clear();

	// A measurement finds its scrollbars itself; only a width taken from the content's was found without this one.
	const auto& c = css();
	const bool fills = c.get_width().is_predefined() && !is_content_keyword(c.get_width()) && c.get_float() == float_none &&
	                   !is_one_of(c.get_position(), element_position_absolute, element_position_fixed) &&
	                   is_one_of(c.get_display(), display_block, display_flex, display_grid, display_flow_root);
	if(!fills) std::erase_if(m_cold->measure, [&](const layout_cache& m) { return (m.cb.size_mode & exact) == 0; });
}

bool yurba::html::render_item::update_auto_scrollbars()
{
	if(!fx().m_sb_v_auto && !fx().m_sb_h_auto) return false;

	s_scrollbar_probe_depth++;
	size content = scrollable_content_size();
	s_scrollbar_probe_depth--;

	bool v = fx().m_sb_v_auto && content.height > m_pos.height + 0.5_px;
	bool h = fx().m_sb_h_auto && (content.width > m_pos.width + 0.5_px || left_overflow() < -0.5_px);

	// a scrollbar that only its own room makes necessary is not to come from a guess
	if(fx().m_sb_pass == 0 && fx().m_sb_v_guess && fx().m_sb_v_on && content.height < m_pos.height * 2) v = false;

	if(fx().m_sb_pass > 0)
	{
		// later passes only add bars, so they don't flicker
		v = v || fx().m_sb_v_on;
		h = h || fx().m_sb_h_on;
	}
	else if(fx().m_sb_v_on && !v)
	{
		// the bar that goes leaves its room
		h = h && (content.width > m_pos.width + fx().m_sb_v + 0.5_px || left_overflow() < -0.5_px);
	}
	else if(fx().m_sb_h_on && !h)
	{
		v = v && content.height > m_pos.height + fx().m_sb_h + 0.5_px;
	}

	if(v == fx().m_sb_v_on && h == fx().m_sb_h_on) return false;

	fxw().m_sb_v_on = v;
	fxw().m_sb_h_on = h;
	return true;
}

bool yurba::html::render_item::get_scrollbar_parts(scrollbar_parts& p, pixel_t x, pixel_t y) const
{
	p = scrollbar_parts();

	if(!has_scrollbars()) return false;

	const auto& c = css();
	const bool v = fx().m_sb_vw > 0_px && (c.overflow_y() == overflow_scroll || (c.overflow_y() == overflow_auto && fx().m_sb_v_on));
	const bool h = fx().m_sb_h > 0_px;
	if(!v && !h) return false;

	auto* tag = dynamic_cast<html_tag*>(src_el().get());
	if(!tag) return false;

	const auto& sb = tag->scrollbars();

	position pad = m_pos;
	pad.x += x;
	pad.y += y;
	pad += bx().m_padding;

	const pixel_t bar_x = fx().m_sb_rtl ? pad.x : pad.right() - fx().m_sb_vw;

	// a bar alone ends before the resize grip
	position grip;
	const bool grip_on = resizer_box(grip, x, y);
	const pixel_t cut_v = grip_on && !h ? grip.height : 0_px;
	const pixel_t cut_h = grip_on && !v ? grip.width : 0_px;

	if(v) p.vbar = position(bar_x, pad.y, fx().m_sb_vw, std::max(0_px, pad.height - fx().m_sb_h - cut_v));

	if(h)
		p.hbar = position(pad.x + fx().m_sb_vl + (fx().m_sb_rtl ? cut_h : 0_px), pad.bottom() - fx().m_sb_h,
		                  std::max(0_px, pad.width - fx().m_sb_v - cut_h), fx().m_sb_h);

	if(v && h) p.corner = position(bar_x, pad.bottom() - fx().m_sb_h, fx().m_sb_vw, fx().m_sb_h);

	auto axis = [&](bool vertical, const position& bar, position& start, position& end, position& track, position& thumb)
	{
		float view =
			(float) (vertical ? m_pos.height + bx().m_padding.height() - fx().m_sb_h : m_pos.width + bx().m_padding.width() - fx().m_sb_v);

		// rtl boxes scroll into negative offsets
		float min = !fx().m_scroll_view || vertical ? 0 : (float) fx().m_scroll_view->get_min_h_scroll();
		float max = !fx().m_scroll_view
		                ? 0
		                : (float) (vertical ? fx().m_scroll_view->get_max_v_scroll() : fx().m_scroll_view->get_max_h_scroll()) - min;
		float cur = !fx().m_scroll_view ? 0 : (float) (vertical ? fx().m_scroll_view->get_top() : fx().m_scroll_view->get_left()) - min;

		scrollbar_axis a;
		scrollbar_layout(sb, vertical, bar, view, max, cur, a);

		start = a.start;
		end = a.end;
		track = a.track;
		thumb = a.thumb;
	};

	if(v) axis(true, p.vbar, p.up, p.down, p.vtrack, p.vthumb);
	if(h) axis(false, p.hbar, p.left, p.right, p.htrack, p.hthumb);
	return true;
}

void yurba::html::scrollbar_layout(const scrollbar_style& sb, bool vertical, const position& bar, float view, float max, float cur,
                                   scrollbar_axis& out)
{
	out = scrollbar_axis();
	out.bar = bar;

	float len = (float) (vertical ? bar.height : bar.width);
	float thick = (float) (vertical ? bar.width : bar.height);

	// default arrow buttons are 1.2x the thickness: 18px on a 15px bar
	float btn = !sb.buttons ? 0 : sb.custom ? (float) (vertical ? sb.button_v : sb.button_h) : std::round(thick * 1.2f);
	if(len < btn * 2) btn = 0;

	if(btn > 0)
	{
		out.start = vertical ? position(bar.x, bar.y, bar.width, pixel_t(btn)) : position(bar.x, bar.y, pixel_t(btn), bar.height);
		out.end = vertical ? position(bar.x, bar.bottom() - pixel_t(btn), bar.width, pixel_t(btn))
		                   : position(bar.right() - pixel_t(btn), bar.y, pixel_t(btn), bar.height);
	}

	float before = btn + (float) (vertical ? sb.track_margin.top : sb.track_margin.left);
	float track = len - before - btn - (float) (vertical ? sb.track_margin.bottom : sb.track_margin.right);
	if(track <= 0) return;

	out.track = vertical ? position(bar.x, bar.y + pixel_t(before), bar.width, pixel_t(track))
	                     : position(bar.x + pixel_t(before), bar.y, pixel_t(track), bar.height);

	if(max <= 0 || view <= 0) return;

	float min_len = (float) (vertical ? sb.thumb_min_v : sb.thumb_min_h);
	if(min_len <= 0) min_len = sb.custom ? thick : std::max(thick, 17.0f);
	float tl = std::max(min_len, track * view / (view + max));

	if(tl > track) return;

	float tp = (track - tl) * std::clamp(cur / max, 0.0f, 1.0f);
	out.thumb = vertical ? position(bar.x, bar.y + pixel_t(before + tp), bar.width, pixel_t(tl))
	                     : position(bar.x + pixel_t(before + tp), bar.y, pixel_t(tl), bar.height);
}

yurba::html::scrollbar_fill yurba::html::scrollbar_thumb(const scrollbar_style& sb, bool vertical, const scrollbar_axis& axis, int hover,
                                                         int active)
{
	scrollbar_fill f;
	f.radius = 0_px;

	position t = axis.thumb;
	if(t.width <= 0_px || t.height <= 0_px) return f;

	if(sb.custom)
	{
		t.x += sb.thumb_inset.left;
		t.y += sb.thumb_inset.top;
		t.width -= sb.thumb_inset.left + sb.thumb_inset.right;
		t.height -= sb.thumb_inset.top + sb.thumb_inset.bottom;
		f.radius = sb.thumb_radius;
	}
	else
	{
		// a pill 60% of the thickness: 9px on a 15px bar
		pixel_t thick = vertical ? t.width : t.height;
		pixel_t m = pixel_t(std::round((float) thick * 0.2f));

		if(vertical)
		{
			t.x += m;
			t.width -= m * 2_px;
		}
		else
		{
			t.y += m;
			t.height -= m * 2_px;
		}

		f.radius = thick;
	}

	if(t.width <= 0_px || t.height <= 0_px) return f;

	f.box = t;
	f.radius = std::min(f.radius, std::min(t.width, t.height) / 2_px);
	f.color = active == scrollbar_hot_thumb ? sb.thumb_active : hover == scrollbar_hot_thumb ? sb.thumb_hover : sb.thumb;
	return f;
}

void yurba::html::scrollbar_fills(const scrollbar_style& sb, bool vertical, const scrollbar_axis& axis, int hover, int active,
                                  std::vector<scrollbar_fill>& out, bool thumb)
{
	const position& b = axis.bar;
	if(b.width <= 0_px || b.height <= 0_px) return;

	auto add = [&](const position& r, const web_color& color, pixel_t radius)
	{
		if(r.width <= 0_px || r.height <= 0_px || color.alpha == 0) return;
		out.push_back({r, std::min(radius, std::min(r.width, r.height) / 2_px), color});
	};

	add(b, sb.bar, 0_px);
	add(axis.track, sb.track, sb.track_radius);

	// An outward-pointing triangle drawn in 1px rows; each row's end pixels are faded by coverage. 9x7 on a 15px bar.
	auto arrow = [&](const position& btn, bool at_end, const web_color& color)
	{
		if(btn.width <= 0_px || btn.height <= 0_px) return;

		float thick = (float) (vertical ? btn.width : btn.height);
		float len = (float) (vertical ? btn.height : btn.width);
		float w = std::round(thick * 0.6f);
		int rows = std::max(3, (int) std::lround(thick * 0.47f));
		float mid = (float) (vertical ? btn.x : btn.y) + thick / 2;
		float first = (float) (vertical ? btn.y : btn.x) + std::floor((len - (float) rows) / 2);

		for(int i = 0; i < rows; i++)
		{
			float row_w = std::min(w, w * ((float) i + 1.5f) / (float) rows);
			float at = first + (float) (at_end ? rows - 1 - i : i);
			float from = mid - row_w / 2;
			float to = mid + row_w / 2;
			float full_from = std::ceil(from - 0.01f);
			float full_to = std::floor(to + 0.01f);

			auto piece = [&](float p0, float p1, float cover)
			{
				if(p1 - p0 <= 0 || cover <= 0.02f) return;

				web_color c = color;
				c.alpha = (byte) std::lround((float) c.alpha * std::min(1.0f, cover));
				add(vertical ? position(pixel_t(p0), pixel_t(at), pixel_t(p1 - p0), 1_px)
				             : position(pixel_t(at), pixel_t(p0), 1_px, pixel_t(p1 - p0)),
				    c, 0_px);
			};

			if(full_to <= full_from)
			{
				piece(std::floor(from), std::floor(from) + 1, row_w);
				continue;
			}

			piece(full_from - 1, full_from, full_from - from);
			piece(full_from, full_to, 1);
			piece(full_to, full_to + 1, to - full_to);
		}
	};

	if(sb.buttons && sb.custom)
	{
		add(axis.start, sb.button, 0_px);
		add(axis.end, sb.button, 0_px);
	}
	else if(sb.buttons)
	{
		arrow(axis.start, false, hover == scrollbar_hot_start || active == scrollbar_hot_start ? sb.arrow_hover : sb.arrow);
		arrow(axis.end, true, hover == scrollbar_hot_end || active == scrollbar_hot_end ? sb.arrow_hover : sb.arrow);
	}

	if(thumb)
	{
		scrollbar_fill t = scrollbar_thumb(sb, vertical, axis, hover, active);
		add(t.box, t.color, t.radius);
	}
}

int yurba::html::render_item::scrollbar_part_at(pixel_t x, pixel_t y, scrollbar_parts* parts) const
{
	const bool grip_on = has_resizer();
	if(!has_scrollbars() && !grip_on) return sb_none;

	position place = get_placement();
	scrollbar_parts p;
	const bool bars = has_scrollbars() && get_scrollbar_parts(p, place.x - m_pos.x, place.y - m_pos.y);
	if(parts) *parts = p;

	auto in = [&](const position& r)
	{
		return r.width > 0_px && r.height > 0_px && r.is_point_inside(x, y);
	};

	position grip;
	if(grip_on && resizer_box(grip, place.x - m_pos.x, place.y - m_pos.y) && in(grip)) return sb_resizer;
	if(!bars) return sb_none;
	if(in(p.corner)) return sb_corner;

	if(in(p.vbar))
	{
		if(in(p.up)) return sb_up;
		if(in(p.down)) return sb_down;
		if(in(p.vthumb)) return sb_v_thumb;
		if(p.vthumb.height <= 0_px) return sb_corner; // no thumb, so the bar does nothing

		return y < p.vthumb.y ? sb_v_before : sb_v_after;
	}

	if(in(p.hbar))
	{
		if(in(p.left)) return sb_left;
		if(in(p.right)) return sb_right;
		if(in(p.hthumb)) return sb_h_thumb;
		if(p.hthumb.width <= 0_px) return sb_corner;

		return x < p.hthumb.x ? sb_h_before : sb_h_after;
	}

	return sb_none;
}

void yurba::html::render_item::draw_resizer(uint_ptr hdc, pixel_t x, pixel_t y) const
{
	position grip;
	if(!resizer_box(grip, x, y)) return;

	document_container* container = src_el()->get_document()->container();

	// two diagonal strokes in the corner, in the text color
	web_color color = css().get_color();
	color.alpha = (byte) (color.alpha * 0.55f);

	const bool rtl = css().get_direction() == direction_rtl;

	auto dot = [&](pixel_t dx, pixel_t dy)
	{
		background_layer layer;
		position r(rtl ? grip.x + dx : grip.right() - dx - 1_px, grip.bottom() - dy - 1_px, 1_px, 1_px);

		layer.border_box = layer.clip_box = layer.origin_box = r;
		container->draw_solid_fill(hdc, layer, color);
	};

	for(int len : {10, 5})
	{
		for(int i = 0; i <= len; i++)
			dot(pixel_t(2 + i), pixel_t(2 + len - i));
	}
}

void yurba::html::render_item::draw_scrollbars(uint_ptr hdc, pixel_t x, pixel_t y) const
{
	if(has_resizer()) draw_resizer(hdc, x, y);

	scrollbar_parts p;
	if(!get_scrollbar_parts(p, x, y)) return;

	auto* tag = dynamic_cast<html_tag*>(src_el().get());
	const auto& sb = tag->scrollbars();

	document::ptr doc = src_el()->get_document();
	document_container* container = doc->container();

	const int hover = doc->scrollbar_state(this, false);
	const int active = doc->scrollbar_state(this, true);

	auto fill = [&](const position& r, const web_color& color, pixel_t radius)
	{
		if(r.width <= 0_px || r.height <= 0_px || color.alpha == 0) return;

		background_layer layer;
		layer.border_box = layer.clip_box = layer.origin_box = r;
		radius = std::min(radius, std::min(r.width, r.height) / 2_px);

		if(radius > 0_px)
		{
			auto& br = layer.border_radius;
			br.top_left_x = br.top_left_y = br.top_right_x = br.top_right_y = radius;
			br.bottom_left_x = br.bottom_left_y = br.bottom_right_x = br.bottom_right_y = radius;
		}

		container->draw_solid_fill(hdc, layer, color);
	};

	// a thumb with a gradient or image is drawn as a full background
	const auto& images = tag->scrollbar_thumb_images();

	auto bar = [&](bool vertical, const position& b, const position& start, const position& end, const position& track,
	               const position& thumb, int part_thumb, int part_start, int part_end)
	{
		if(b.width <= 0_px || b.height <= 0_px) return;

		scrollbar_axis a;
		a.bar = b;
		a.start = start;
		a.end = end;
		a.track = track;
		a.thumb = thumb;

		auto hot = [&](int part)
		{
			return part == part_thumb   ? scrollbar_hot_thumb
			       : part == part_start ? scrollbar_hot_start
			       : part == part_end   ? scrollbar_hot_end
			                            : scrollbar_hot_none;
		};

		std::vector<scrollbar_fill> fills;
		scrollbar_fills(sb, vertical, a, hot(hover), hot(active), fills, !images);

		for(const auto& f : fills)
			fill(f.box, f.color, f.radius);

		if(!images) return;

		scrollbar_fill t = scrollbar_thumb(sb, vertical, a, hot(hover), hot(active));
		if(t.box.width <= 0_px || t.box.height <= 0_px) return;

		fill(t.box, t.color, t.radius);

		const auto& bg = images->css().get_bg();
		for(int i = (int) bg.m_image.size() - 1; i >= 0; i--)
		{
			background_layer layer;
			layer.border_box = layer.clip_box = layer.origin_box = t.box;

			auto& br = layer.border_radius;
			br.top_left_x = br.top_left_y = br.top_right_x = br.top_right_y = t.radius;
			br.bottom_left_x = br.bottom_left_y = br.bottom_right_x = br.bottom_right_y = t.radius;

			bg.draw_layer(hdc, i, layer, container);
		}
	};

	bar(true, p.vbar, p.up, p.down, p.vtrack, p.vthumb, sb_v_thumb, sb_up, sb_down);
	bar(false, p.hbar, p.left, p.right, p.htrack, p.hthumb, sb_h_thumb, sb_left, sb_right);
	fill(p.corner, sb.corner, 0_px);
}

namespace
{
	// calc_document_size keeps what it found for a subtree of at least this many boxes
	constexpr int extent_min_boxes = 24;
	constexpr float extent_none = -1e30f;
	thread_local int extent_visits = 0;
	thread_local int extent_check_off = 0;

	bool holds_positioned(const render_item& box)
	{
		for(const auto& child : box.children())
		{
			const auto position = child->css().get_position();
			if(is_one_of(position, element_position_absolute, element_position_fixed) || holds_positioned(*child)) return true;
		}

		return false;
	}

	// YURBA_HTML_EXTENT_CHECK=file: walks each kept subtree anyway and logs where the kept extent differs
	FILE* extent_check_log()
	{
		static FILE* f = []
		{
			const char* p = getenv("YURBA_HTML_EXTENT_CHECK");
			return p && *p ? fopen(p, "a") : nullptr;
		}();

		return f;
	}
} // namespace

// The walk over the whole tree after each layout took a sixth of YouTube's frame while it plays: a subtree no layout,
// restyle or move touched since its last walk, at the same place, gives what it gave then (m_ext_dirty, doc_extent).
void yurba::html::render_item::calc_document_size(yurba::html::size& sz, pixel_t x /*= 0*/, pixel_t y /*= 0*/)
{
	const unsigned epoch = s_ext_epoch.load(std::memory_order_relaxed);
	if(!m_ext_dirty && m_cold && m_cold->extent.epoch == epoch && m_cold->extent.x == x && m_cold->extent.y == y &&
	   m_cold->extent.pos_x == m_pos.x && m_cold->extent.pos_y == m_pos.y)
	{
		const auto& e = m_cold->extent;

		if(FILE* log = extent_check_log(); log && !extent_check_off)
		{
			size walked{pixel_t(extent_none), pixel_t(extent_none)};

			extent_check_off++;
			calc_document_size_self(walked, x, y);
			extent_check_off--;

			if(walked.width != e.width || walked.height != e.height)
			{
				fprintf(log, "extent %.3f x %.3f kept, %.3f x %.3f walked: %s\n", (float) e.width, (float) e.height, (float) walked.width,
				        (float) walked.height, intrinsic_path(src_el()).c_str());
				fflush(log);
			}
		}

		sz.width = std::max(sz.width, e.width);
		sz.height = std::max(sz.height, e.height);
		return;
	}

	if(m_text_leaf)
	{
		extent_visits++;
		calc_document_size_raw(sz, x, y);
		if(!s_scrollbar_probe_depth && !extent_check_off) m_ext_dirty = false;
		return;
	}

	const int visits = extent_visits++;
	size own{pixel_t(extent_none), pixel_t(extent_none)};
	calc_document_size_self(own, x, y);

	sz.width = std::max(sz.width, own.width);
	sz.height = std::max(sz.height, own.height);

	// a walk while a box decides on its scrollbars skips the scroll views; the document's pass sets them
	if(s_scrollbar_probe_depth || extent_check_off) return;

	if(FILE* log = extent_check_log(); log && extent_visits - visits >= 500)
	{
		const char* why = m_ext_dirty                        ? "dirty"
		                  : !m_cold || !m_cold->extent.epoch ? "no entry"
		                  : m_cold->extent.epoch != epoch    ? "dropped"
		                                                     : "moved";

		fprintf(log, "walked %d boxes (%s): %s\n", extent_visits - visits, why, intrinsic_path(src_el()).c_str());
	}

	m_ext_dirty = false;

	// an inline box's extent is its line boxes, laid out by its block, which a layout of the block doesn't mark here
	if(extent_visits - visits >= extent_min_boxes && !for_inline_boxes([](const position&, bool, bool) { return false; }))
	{
		auto& e = cold().extent;
		e.epoch = epoch;
		e.x = x;
		e.y = y;
		e.pos_x = m_pos.x;
		e.pos_y = m_pos.y;
		e.width = own.width;
		e.height = own.height;
	}
	else if(m_cold)
	{
		m_cold->extent.epoch = 0;
	}
}

void yurba::html::render_item::calc_document_size_self(yurba::html::size& sz, pixel_t x, pixel_t y)
{
	extent_visits++;

	const auto& transform = src_el()->css().get_transform();
	if(transform.empty() || !is_visible() || src_el()->css().get_position() == element_position_fixed)
	{
		calc_document_size_raw(sz, x, y);
		return;
	}

	float bx = (float) (x + left());
	float by = (float) (y + top());
	float bw = (float) width();
	float bh = (float) height();

	// extents start at the box, so it isn't stretched to the origin
	size sub;
	sub.width = pixel_t(bx + bw);
	sub.height = pixel_t(by + bh);
	calc_document_size_raw(sub, x, y);

	float ox = bx + (float) css().get_transform_origin_x().calc_percent(pixel_t(bw));
	float oy = by + (float) css().get_transform_origin_y().calc_percent(pixel_t(bh));
	transform_matrix m = transform_matrix::translate(ox, oy) * transform_to_matrix(transform, pixel_t(bw), pixel_t(bh)) *
	                     transform_matrix::translate(-ox, -oy);

	float xs[4] = {bx, (float) sub.width, (float) sub.width, bx};
	float ys[4] = {by, by, (float) sub.height, (float) sub.height};

	for(int i = 0; i < 4; i++)
	{
		float tx = (float) (m.a * xs[i] + m.c * ys[i] + m.e);
		float ty = (float) (m.b * xs[i] + m.d * ys[i] + m.f);
		sz.width = std::max(sz.width, pixel_t(tx));
		sz.height = std::max(sz.height, pixel_t(ty));
	}
}

void yurba::html::render_item::calc_document_size_raw(yurba::html::size& result, pixel_t x, pixel_t y)
{
	if(is_hanging_space()) return;

	if(as_text())
	{
		if(is_visible() && (m_pos.width > 0_px || m_pos.height > 0_px))
		{
			result.width = std::max(result.width, x + right());
			result.height = std::max(result.height, y + bottom());
		}

		return;
	}

	// what is fixed to the viewport is nobody's overflow, but its scroll containers still need their sizes
	bool to_viewport = css().get_position() == element_position_fixed && !is_root();
	for(auto p = parent(); to_viewport && p; p = p->parent())
		to_viewport = !p->contains_fixed();

	// one inside a transformed box keeps its place in the document
	if(css().get_position() == element_position_fixed && !to_viewport && parent())
	{
		const position at = parent()->get_placement();
		x -= at.x;
		y -= at.y;
	}

	bool not_counted = to_viewport;
	if(css().get_position() == element_position_absolute)
	{
		for(auto p = parent(); !not_counted && p && !p->contains_absolute(); p = p->parent())
			not_counted = p->escaped(this);
	}

	size outside;
	size& sz = not_counted ? outside : result;

	auto inline_processed = for_inline_boxes(
		[&sz, &x, &y](const position& box, bool, bool)
		{
			if(box.width <= 0_px && box.height <= 0_px) return true;

			sz.width = std::max(sz.width, x + box.x + box.width);
			sz.height = std::max(sz.height, y + box.y + box.height);
			return true;
		});

	if(!inline_processed)
	{
		// visibility: hidden keeps the place and the scrolling
		if(!m_skip && !m_force_hidden && css().get_display() != display_none)
		{
			// border boxes; flex/grid items and floats with margins, css-overflow-3 §2.2
			const bool empty_box = ((m_pos.width + bx().m_padding.width() + bx().m_borders.width() <= 0_px &&
			                         m_pos.height + bx().m_padding.height() + bx().m_borders.height() <= 0_px) ||
			                        (src_el()->is_anonymous() && m_pos.height <= 0_px)) &&
			                       !is_root();
			if(!to_viewport && !empty_box)
			{
				bool margin_box = is_root() || is_flex_item() || is_grid_item() || css().get_float() != float_none;

				sz.width = std::max(sz.width, x + right() - (margin_box ? 0_px : bx().m_margins.right));
				sz.height = std::max(sz.height, y + bottom() - (margin_box ? 0_px : bx().m_margins.bottom));
			}

			// overflow: hidden is scrollable by scripts
			if(is_one_of(src_el()->css().get_overflow(), overflow_scroll, overflow_auto, overflow_hidden))
			{
				size child_size = scrollable_content_size();
				pixel_t min_left = left_overflow();

				// Positioned content is placed after the layout has decided on the scrollbars, by where that content was
				// before. Another layout knows its new place.
				if((fx().m_sb_v_auto || fx().m_sb_h_auto) && !s_scrollbar_probe_depth && !extent_check_off)
				{
					const bool v = child_size.height > m_pos.height + 0.5_px;
					const bool h = child_size.width > m_pos.width + 0.5_px || min_left < -0.5_px;
					const bool new_v = fx().m_sb_v_auto && v && !fx().m_sb_v_on && !fx().m_sb_v_used;
					const bool wrong = new_v || (fx().m_sb_v_auto && !v && fx().m_sb_v_on) || (fx().m_sb_h_auto && h != fx().m_sb_h_on);

					if(wrong && (new_v || holds_positioned(*this)))
					{
						if(new_v) fxw().m_sb_v_used = true;
						m_layout_dirty = true;
						src_el()->get_document()->scrollbar_shown(shared_from_this());
					}
				}

				// the ends of the scrolling are at whole device pixels: the difference of the two rounded sizes
				const float dpr = (float) src_el()->device_pixel_ratio();
				const auto scroll_range = [dpr](pixel_t content, pixel_t shown, pixel_t padding)
				{
					const float all = std::round((float) (content + padding) * dpr);
					const float seen = std::round((float) (shown + padding) * dpr);
					return pixel_t(std::max(0.0f, all - seen) / dpr);
				};

				child_size.width = m_pos.width + scroll_range(child_size.width, m_pos.width, bx().m_padding.width());
				child_size.height = m_pos.height + scroll_range(child_size.height, m_pos.height, bx().m_padding.height());

				if(!fx().m_scroll_view)
				{
					fxw().m_scroll_view = std::make_shared<scroll_view>(m_pos, child_size);
					fx().m_scroll_view->set(m_pos, child_size, min_left);
				}
				else if(!s_scrollbar_probe_depth)
				{
					// Not while an ancestor decides on its scrollbars: this box may be at a size it won't keep (a
					// flex item measured at its content height), and the clamp would lose its scroll position. The
					// document's pass sets it. Google Maps' results list went back to the top on every wheel turn:
					// its scroll handler adds a ::before, the list is rebuilt and laid out again.
					fx().m_scroll_view->set(m_pos, child_size, min_left);
				}
			}
			else
			{
				if(has_flow()) m_box->m_flow->m_scroll_view.reset();

				if(src_el()->css().overflow_clip_x() || src_el()->css().overflow_clip_y())
				{
					size child_size = sz;

					for(const auto& el : m_children)
					{
						el->calc_document_size(child_size, x + m_pos.x, y + m_pos.y);
					}

					if(src_el()->css().overflow_clip_x())
					{
						sz.height = std::max(sz.height, child_size.height);
					}
					else
					{
						sz.width = std::max(sz.width, child_size.width);
					}
				}
				else if(src_el()->css().get_overflow() == overflow_visible && src_el()->css().get_display() != display_table)
				{
					for(const auto& el : m_children)
					{
						el->calc_document_size(sz, x + m_pos.x, y + m_pos.y);
					}
				}
				else
				{
					size child_size;

					for(const auto& el : m_children)
					{
						el->calc_document_size(child_size, 0_px, 0_px);
					}
				}
			}
		}
	}
}

void yurba::html::render_item::update_scroll_extent()
{
	if(!fx().m_scroll_view || m_skip || m_force_hidden || css().get_display() == display_none) return;
	if(!is_one_of(src_el()->css().get_overflow(), overflow_scroll, overflow_auto, overflow_hidden)) return;

	fx().m_scroll_view->set(m_pos, scrollable_content_size(), left_overflow());
}

void yurba::html::render_item::collect_scroll_boxes(std::vector<std::pair<position, bool>>& out, bool in_fixed)
{
	if(!is_visible() || src_el()->css().get_display() == display_none) return;

	if(css().get_position() == element_position_fixed) in_fixed = true;

	bool scroller = (is_v_scrollable(1_px) || is_v_scrollable(-1_px) || is_h_scrollable(1_px) || is_h_scrollable(-1_px));

	if(scroller || src_el()->tag() == _iframe_)
	{
		position b = get_placement();
		b.x -= bx().m_padding.left + bx().m_borders.left;
		b.y -= bx().m_padding.top + bx().m_borders.top;
		b.width += bx().m_padding.width() + bx().m_borders.width();
		b.height += bx().m_padding.height() + bx().m_borders.height();
		if(in_fixed)
		{
			position vp;
			src_el()->get_document()->container()->get_viewport(vp);

			b.x -= vp.x;
			b.y -= vp.y;
		}

		out.emplace_back(b, in_fixed);
	}

	if(src_el()->css().skips_contents()) return;

	for(const auto& ch : m_children)
		ch->collect_scroll_boxes(out, in_fixed);
}

yurba::html::size yurba::html::render_item::scrollable_content_size()
{
	// multicol: the columns, not the content laid out as one column
	if(fx().m_multicol && !fx().m_multicol->parts.empty())
	{
		size ret;
		for(const auto& p : fx().m_multicol->parts)
		{
			ret.width = std::max(ret.width, p.x + (p.spanner ? m_pos.width : fx().m_multicol->width));
			ret.height = std::max(ret.height, p.top + (p.end - p.start));
		}

		return ret;
	}

	pixel_t inflow_w = 0_px;
	pixel_t inflow_h = 0_px;
	size deep;

	// bottom margins collapsing through this box's bottom are outside it
	const bool collapse_out = margins_adjoin_children(false);
	const bool rtl = css().get_direction() == direction_rtl;

	for(const auto& el : m_children)
	{
		const auto& c = el->src_el()->css();
		if(c.get_display() == display_none || el->is_hanging_space()) continue;

		// not our overflow, but its scroll containers still need their sizes
		if(escaped(el.get()))
		{
			size outside;
			el->calc_document_size(outside, 0_px, 0_px);
			continue;
		}

		const bool empty_box = (el->pos().width + el->get_paddings().width() + el->get_borders().width() <= 0_px &&
		                        el->pos().height + el->get_paddings().height() + el->get_borders().height() <= 0_px) ||
		                       (el->src_el()->is_anonymous() && el->pos().height <= 0_px);
		if(c.get_position() != element_position_absolute && c.get_position() != element_position_fixed && c.get_float() == float_none &&
		   !empty_box && c.get_transform().empty())
		{
			// in rtl the right margin is what the box didn't fill
			inflow_w = std::max(inflow_w, el->right() - (rtl ? el->get_margins().right : 0_px));
			inflow_h = std::max(inflow_h, el->bottom() - (collapse_out ? el->get_margins().bottom : 0_px));
		}

		el->calc_document_size(deep, 0_px, 0_px);
	}

	// end padding follows in-flow content; other overflow may reach into it
	size ret;
	ret.width = std::max(inflow_w, deep.width - (bx().m_padding.right - (fx().m_sb_v - fx().m_sb_vl)));
	ret.height = std::max(inflow_h, deep.height - (bx().m_padding.bottom - fx().m_sb_h));
	return ret;
}
