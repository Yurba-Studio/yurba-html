#include "html.h"
#include "css_properties.h"
#include <cmath>
#include "document.h"
#include "html_tag.h"
#include "document_container.h"
#include "types.h"
#include "css_properties_internal.h"

namespace
{
	// dir > 0: top takes right, right takes bottom, and so on
	template<class T>
	void rotate_sides(T& top, T& right, T& bottom, T& left, int dir)
	{
		T t = top;
		T r = right;
		T b = bottom;
		T l = left;

		if(dir > 0)
		{
			top = r;
			right = b;
			bottom = l;
			left = t;
		}
		else
		{
			top = l;
			left = b;
			bottom = r;
			right = t;
		}
	}
} // namespace

void yurba::html::css_properties::rotate_axes(int dir)
{
	std::swap(g_box().m_css_width, g_box().m_css_height);
	std::swap(g_box().m_css_min_width, g_box().m_css_min_height);
	std::swap(g_box().m_css_max_width, g_box().m_css_max_height);

	rotate_sides(g_box().m_css_margins.top, g_box().m_css_margins.right, g_box().m_css_margins.bottom, g_box().m_css_margins.left, dir);
	rotate_sides(g_box().m_css_padding.top, g_box().m_css_padding.right, g_box().m_css_padding.bottom, g_box().m_css_padding.left, dir);
	rotate_sides(g_box().m_css_borders.top, g_box().m_css_borders.right, g_box().m_css_borders.bottom, g_box().m_css_borders.left, dir);
}

void yurba::html::css_properties::rotate_offsets(int dir)
{
	rotate_sides(g_box().m_css_offsets.top, g_box().m_css_offsets.right, g_box().m_css_offsets.bottom, g_box().m_css_offsets.left, dir);
}

void yurba::html::css_properties::set_used_size(int i, const css_length& value)
{
	css_length* const field[] = {&g_box().m_css_width,      &g_box().m_css_height,    &g_box().m_css_min_width,
	                             &g_box().m_css_min_height, &g_box().m_css_max_width, &g_box().m_css_max_height};
	*field[i] = value;
}

void yurba::html::css_properties::set_calc_size(int i, const css_length& value)
{
	g_box().m_calc_size[i] = value.is_calc_size() ? value : css_length();
	g_box().m_has_calc_size = false;

	for(const auto& l : g_box().m_calc_size)
		g_box().m_has_calc_size = g_box().m_has_calc_size || l.is_calc_size();
}

bool yurba::html::css_properties::calc_size_unresolved() const
{
	const css_length* const field[] = {&g_box().m_css_width,      &g_box().m_css_height,    &g_box().m_css_min_width,
	                                   &g_box().m_css_min_height, &g_box().m_css_max_width, &g_box().m_css_max_height};

	for(int i = 0; i < 6; i++)
	{
		if(g_box().m_calc_size[i].is_calc_size() && field[i]->is_predefined()) return true;
	}

	return false;
}

void yurba::html::css_properties::compute(const html_tag* el, const document::ptr& doc)
{
	// groups written below copy into the thread's scratch holders; share_groups settles them
	struct group_scratch_guard
	{
			bool saved = t_group_scratch;

			group_scratch_guard() { t_group_scratch = true; }

			~group_scratch_guard() { t_group_scratch = saved; }
	} group_scratch;

	// cq and lh units need the current element
	struct unit_element_guard
	{
			const element* saved = document::unit_element();

			explicit unit_element_guard(const element* el) { document::set_unit_element(el); }

			~unit_element_guard() { document::set_unit_element(saved); }
	} unit_element(el);

	// whether a cq unit was resolved for this element, for document::restyle_container_rules
	struct container_units_guard
	{
			css_properties* props;
			bool saved = document::swap_container_units_used(false);

			~container_units_guard() { props->m_container_units = document::swap_container_units_used(saved); }
	} container_units{this};

	// zoom first: it scales the element's lengths
	m_zoom_own = el->get_property<float>(_zoom_, false, 1.0f, offset(m_zoom_own));
	m_zoom = (el->parent() ? el->parent()->css().get_zoom() : 1.0f) * m_zoom_own;

	compute_colors(el, doc);
	compute_display(el);

	g_text().m_visibility =
		static_cast<visibility>(el->get_property<int>(_visibility_, true, visibility_visible, goffset(text, m_visibility)));

	compute_float(el);

	m_appearance = static_cast<appearance>(el->get_property<int>(_appearance_, false, appearance_auto, offset(m_appearance)));
	m_box_sizing = static_cast<box_sizing>(el->get_property<int>(_box_sizing_, false, box_sizing_content_box, offset(m_box_sizing)));
	m_container_type =
		static_cast<container_type>(el->get_property<int>(_container_type_, false, container_type_normal, offset(m_container_type)));
	g_rare().m_container_names =
		el->get_property<std::vector<std::string>>(_container_name_, false, std::vector<std::string>(), goffset(rare, m_container_names));

	// descendants' cq units depend on this box, which turns off the style cache
	if(m_container_type != container_type_normal && doc) doc->note_size_container();

	compute_overflow(el);
	compute_text_flow(el);
	compute_used_display(el);
	blockify_item(el);

	compute_font(el, doc);
	pixel_t font_size = get_font_size();

	for(auto& l : g_box().m_clip_rect)
	{
		if(!l.is_predefined()) doc->cvt_units(l, g_text().m_font_metrics, 0_px);
	}

	m_overflow_anchor = el->get_property<int>(_overflow_anchor_, false, 0, offset(m_overflow_anchor));

	if(!el->is_replaced() && is_one_of(m_display, display_inline, display_table_row_group, display_table_header_group,
	                                   display_table_footer_group, display_table_row, display_table_column, display_table_column_group))
	{
		m_overflow = overflow_visible;
		m_overflow_clip_x = m_overflow_clip_y = m_overflow_clip_both = false;
	}

	compute_viewport_overflow(el);
	compute_containment(el, doc, font_size);
	compute_line_height(el, doc, font_size);
	compute_size(el, doc);
	compute_keywords(el);
	compute_shadows(el, doc);
	compute_animation_values(el, doc);
	compute_timelines(el, doc);
	compute_anchor(el);

	compute_transform(el, doc);
	compute_filters(el, doc);
	compute_clip_path(el, doc);
	compute_border_image(el, doc);
	compute_transform_origin(el, doc);
	compute_native_look(el);
	m_fitted_width = false;

	if(el->is_replaced()) compute_object_fit(el, doc);
	compute_min_max_size(doc);
	compute_margins_padding(el, doc);
	compute_borders(el, doc);
	compute_offsets(el, doc);

	g_paint().m_content = el->get_property<std::string>(_content_, false, "", goffset(paint, m_content));
	g_text().m_cursor = el->get_property<std::string>(_cursor_, true, "auto", goffset(text, m_cursor));

	compute_svg_paint(el);

	g_text().m_css_text_indent = el->get_property<css_length>(_text_indent_, true, 0, goffset(text, m_css_text_indent));
	doc->cvt_units(g_text().m_css_text_indent, g_text().m_font_metrics, 0_px);

	compute_list_style(el, doc);
	m_order = el->get_property<int>(_order_, false, 0, offset(m_order));

	compute_background(el, doc);
	compute_mask(el, doc);
	compute_flex(el, doc);
	compute_extra(el, doc);
	compute_text_decoration(el, doc);

	// in a turned vertical flow, physical sizes and sides become logical
	m_turned = el->turned_flow_dir();
	if(m_turned)
	{
		rotate_axes(m_turned);
		rotate_sides(g_box().m_css_offsets.top, g_box().m_css_offsets.right, g_box().m_css_offsets.bottom, g_box().m_css_offsets.left,
		             m_turned);
	}

	if(is_one_of(m_display, display_table_column, display_table_column_group)) drop_column_effects();

	auto parent = el->parent();
	share_groups(parent ? &parent->css() : nullptr);
}

// a column is only a background behind its cells
void yurba::html::css_properties::drop_column_effects()
{
	m_el_position = element_position_static;
	m_opacity = 1;
	m_mix_blend_mode = mix_blend_mode_normal;
	m_z_index = css_length::predef_value(0);

	const css_properties& now = *this;
	if(now.get_visibility() == visibility_hidden) g_text().m_visibility = visibility_visible;
	if(!now.get_transform().empty()) g_xform().m_transform.clear();
	if(!now.get_filter().empty()) g_rare().m_filter.clear();
	if(!now.get_backdrop_filter().empty()) g_rare().m_backdrop_filter.clear();
	if(!now.get_clip_path().empty()) g_rare().m_clip_path = css_clip_path();
	if(now.has_mask()) g_rare().m_mask.m_image.clear();
	if(now.extra_stacking_context() || now.extra_containing_block())
	{
		auto& extra = g_ext().m_extra;
		extra.isolation = 0;
		extra.will_change = 0;
		extra.perspective = css_length::predef_value(0);
		extra.transform_style = 0;
		extra.backface_skip = false;
	}
}

void yurba::html::css_properties::compute_colors(const html_tag* el, const document::ptr& doc)
{
	g_text().m_color_scheme = el->get_property<int>(_color_scheme_, true, 0, goffset(text, m_color_scheme));
	g_text().m_dark_scheme = (g_text().m_color_scheme & 2) && (!(g_text().m_color_scheme & 1) || (doc && doc->prefers_dark()));

	g_text().m_color =
		el->get_property<web_color>(_color_, true, web_color::black, goffset(text, m_color)).for_scheme(g_text().m_dark_scheme);

	// stays currentcolor; text resolves it with its own color
	g_text().m_text_fill_color =
		el->get_property<web_color>(_text_fill_color_, true, web_color::current_color, goffset(text, m_text_fill_color))
			.for_scheme(g_text().m_dark_scheme);
	g_text().m_text_stroke_color =
		el->get_property<web_color>(_text_stroke_color_, true, web_color::current_color, goffset(text, m_text_stroke_color))
			.for_scheme(g_text().m_dark_scheme);
	g_text().m_text_stroke_width =
		el->get_property<css_length>(_text_stroke_width_, true, css_length(0, css_units_px), goffset(text, m_text_stroke_width));
}

void yurba::html::css_properties::compute_display(const html_tag* el)
{
	m_el_position = static_cast<element_position>(el->get_property<int>(_position_, false, element_position_static, offset(m_el_position)));
	m_display = static_cast<style_display>(el->get_property<int>(_display_, false, display_inline, offset(m_display)));

	// -webkit-box is a row flex box; a vertical one is laid out as flow-root
	m_line_clamp = 0;
	m_line_clamp_std = false;
	if(m_display == display_webkit_box || m_display == display_webkit_inline_box)
	{
		m_box_orient = el->get_property<int>(__webkit_box_orient_, false, 0, offset(m_box_orient));
		bool vertical = m_box_orient == 1 || m_box_orient == 3;
		if(vertical)
		{
			int v = el->get_property<int>(_line_clamp_, false, 0, offset(m_line_clamp));
			if(!(v & 1)) m_line_clamp = v / 2;
		}

		if(m_display == display_webkit_box)
			m_display = vertical ? display_flow_root : display_flex;
		else
			m_display = vertical ? display_inline_block : display_inline_flex;

		m_legacy_box = !vertical;
	}
	else
	{
		m_legacy_box = false;
	}

	g_box().m_clip_rect.clear();
	if(m_el_position == element_position_absolute || m_el_position == element_position_fixed)
	{
		g_box().m_clip_rect = el->get_property<length_vector>(_clip_, false, length_vector(), goffset(box, m_clip_rect));
		if(g_box().m_clip_rect.size() != 4) g_box().m_clip_rect.clear();
	}

	int v = el->get_property<int>(_line_clamp_, false, 0, offset(m_line_clamp));
	if(v & 1)
	{
		m_line_clamp = v / 2;
		m_line_clamp_std = true;
	}

	m_flow_root = m_display == display_flow_root;
	if(m_flow_root) m_display = display_block;
}

void yurba::html::css_properties::compute_float(const html_tag* el)
{
	m_float = static_cast<element_float>(el->get_property<int>(_float_, false, float_none, offset(m_float)));
	m_clear = static_cast<element_clear>(el->get_property<int>(_clear_, false, clear_none, offset(m_clear)));

	if(m_float >= float_inline_start || m_clear >= clear_inline_start)
	{
		const bool rtl = el->get_property<int>(_direction_, true, direction_ltr, goffset(text, m_direction)) == direction_rtl;
		if(m_float == float_inline_start)
			m_float = rtl ? float_right : float_left;
		else if(m_float == float_inline_end)
			m_float = rtl ? float_left : float_right;

		if(m_clear == clear_inline_start)
			m_clear = rtl ? clear_right : clear_left;
		else if(m_clear == clear_inline_end)
			m_clear = rtl ? clear_left : clear_right;
	}
}

void yurba::html::css_properties::compute_overflow(const html_tag* el)
{
	// m_overflow holds a single value, so take the axis that allows more scrolling
	auto rank = [](int v)
	{
		switch(v)
		{
		case overflow_hidden:
			return 1;
		case overflow_auto:
			return 2;
		case overflow_scroll:
			return 3;
		default:
			return 0;
		}
	};

	int ox = el->get_property<int>(_overflow_x_, false, overflow_visible, offset(m_overflow));
	int oy = el->get_property<int>(_overflow_y_, false, overflow_visible, offset(m_overflow));

	// clip next to visible clips one axis without changing layout; next to any other value it acts as hidden
	m_overflow_clip_x = ox == overflow_clip && oy == overflow_visible;
	m_overflow_clip_y = oy == overflow_clip && ox == overflow_visible;

	// clip on both axes clips like paint containment: no scroll container, no new formatting context
	m_overflow_clip_both = ox == overflow_clip && oy == overflow_clip;

	if(m_overflow_clip_x || m_overflow_clip_y || m_overflow_clip_both)
	{
		ox = oy = overflow_visible;
	}

	m_overflow_clip_axes = static_cast<uint8_t>((ox == overflow_clip ? 1 : 0) | (oy == overflow_clip ? 2 : 0));
	if(ox == overflow_clip) ox = overflow_hidden;
	if(oy == overflow_clip) oy = overflow_hidden;

	m_overflow = static_cast<overflow>(rank(ox) >= rank(oy) ? ox : oy);
	m_overflow_x = ox == overflow_visible && oy != overflow_visible ? overflow_auto : ox;
	m_overflow_y = oy == overflow_visible && ox != overflow_visible ? overflow_auto : oy;

	// m_overflow may change below for boxes it doesn't apply to and for viewport propagation
	m_overflow_computed = m_overflow;
}

void yurba::html::css_properties::compute_text_flow(const html_tag* el)
{
	g_text().m_text_align =
		static_cast<text_align>(el->get_property<int>(_text_align_, true, text_align_start, goffset(text, m_text_align)));

	// match-parent takes the parent's value with start/end resolved against the parent's direction
	if(g_text().m_text_align == text_align_match_parent || g_text().m_text_align == text_align_webkit_match_parent)
	{
		auto parent = el->parent();
		if(!parent)
		{
			g_text().m_text_align = text_align_start;
		}
		else
		{
			text_align from = parent->css().get_text_align_keyword();
			// start/end stay keywords unless the directions differ; matches Chrome
			g_text().m_text_align =
				(from == text_align_start || from == text_align_end) &&
						parent->css().get_direction() != el->get_property<int>(_direction_, true, direction_ltr, goffset(text, m_direction))
					? parent->css().get_text_align()
					: from;
		}
	}

	if(g_text().m_text_align == text_align_internal_center)
	{
		const auto parent = el->parent();
		const text_align from = parent ? parent->css().get_text_align_keyword() : text_align_start;
		g_text().m_text_align = from == text_align_start ? text_align_center : from;
	}

	// <center> and align= move the table itself, not what is in it
	if(el->tag() == _table_ &&
	   is_one_of(g_text().m_text_align, text_align_webkit_center, text_align_webkit_left, text_align_webkit_right) &&
	   el->cascaded_property(_text_align_).is<invalid>())
	{
		g_text().m_text_align = text_align_start;
	}

	m_vertical_align = static_cast<vertical_align>(el->get_property<int>(_vertical_align_, false, va_baseline, offset(m_vertical_align)));
	m_va_shift = el->get_property<css_length>(_vertical_align_, false, css_length::predef_value(0), offset(m_va_shift));
	if(!m_va_shift.is_predefined()) m_vertical_align = va_length;

	g_text().m_text_transform =
		static_cast<text_transform>(el->get_property<int>(_text_transform_, true, text_transform_none, goffset(text, m_text_transform)));

	// layout knows only the CSS 2 white-space values
	g_text().m_ws_collapse = el->get_property<int>(_white_space_collapse_, true, ws_collapse_collapse, goffset(text, m_ws_collapse));
	g_text().m_text_wrap_mode = el->get_property<int>(_text_wrap_mode_, true, 0, goffset(text, m_text_wrap_mode));
	switch(g_text().m_ws_collapse)
	{
	case ws_collapse_preserve:
	case ws_collapse_preserve_spaces:
	case ws_collapse_break_spaces:
		g_text().m_white_space = g_text().m_text_wrap_mode == 1 ? white_space_pre : white_space_pre_wrap;
		break;

	case ws_collapse_preserve_breaks:
		g_text().m_white_space = white_space_pre_line;
		break;

	default:
		g_text().m_white_space = g_text().m_text_wrap_mode == 1 ? white_space_nowrap : white_space_normal;
		break;
	}

	g_text().m_caption_side =
		static_cast<caption_side>(el->get_property<int>(_caption_side_, true, caption_side_top, goffset(text, m_caption_side)));
}

// CSS 2.2 §9.7
void yurba::html::css_properties::compute_used_display(const html_tag* el)
{
	auto blockify = [this](bool list_item_too)
	{
		if(m_display == display_inline_table)
		{
			m_display = display_table;
		}
		else if(is_one_of(m_display, display_inline, display_table_row_group, display_table_column, display_table_column_group,
		                  display_table_header_group, display_table_footer_group, display_table_row, display_table_cell,
		                  display_table_caption, display_inline_block) ||
		        (list_item_too && m_display == display_list_item))
		{
			m_display = display_block;
		}
	};

	// a fieldset is a box with a formatting context of its own, never an inline or a table
	if(el->tag() == _fieldset_)
	{
		if(is_one_of(m_display, display_inline, display_inline_table))
			m_display = display_inline_block;
		else if(is_one_of(m_display, display_table, display_table_row_group, display_table_header_group, display_table_footer_group,
		                  display_table_row, display_table_cell, display_table_caption, display_table_column, display_table_column_group))
			m_display = display_block;
	}

	if(m_display == display_none || m_display == display_contents)
	{
		m_float = float_none;
	}
	else
	{
		m_inline_origin =
			is_one_of(m_display, display_inline, display_inline_block, display_inline_table, display_inline_flex, display_inline_grid);

		if(m_el_position == element_position_absolute || m_el_position == element_position_fixed)
		{
			m_float = float_none;
			blockify(false);
		}
		else if(m_float != float_none)
		{
			blockify(false);
		}
		else if(el->is_root())
		{
			blockify(true);
		}
		else if(el->is_replaced() && m_display == display_inline)
		{
			m_display = display_inline_block;
		}

		if((m_display == display_inline_flex || m_display == display_inline_grid) &&
		   (m_el_position == element_position_absolute || m_el_position == element_position_fixed || m_float != float_none ||
		    el->is_root()))
		{
			m_display = m_display == display_inline_flex ? display_flex : display_grid;
		}
	}
}

// CSS Display 3 §2.7: flex and grid items are blockified
void yurba::html::css_properties::blockify_item(const html_tag* el)
{
	if(m_display != display_none && m_display != display_contents && el->as_html_tag() && m_el_position != element_position_absolute &&
	   m_el_position != element_position_fixed)
	{
		auto container = el->parent();
		while(container && container->css().m_display == display_contents)
			container = container->parent();

		// the legend of a fieldset is a block too
		const auto parent = el->parent();
		const bool legend = el->tag() == _legend_ && parent && parent->tag() == _fieldset_;

		if(legend ||
		   (container && is_one_of(container->css().m_display, display_flex, display_inline_flex, display_grid, display_inline_grid)))
		{
			switch(m_display)
			{
			case display_inline:
			case display_inline_block:
			case display_table_row_group:
			case display_table_column:
			case display_table_column_group:
			case display_table_header_group:
			case display_table_footer_group:
			case display_table_row:
			case display_table_cell:
			case display_table_caption:
				m_display = display_block;
				break;

			case display_inline_table:
				m_display = display_table;
				break;

			case display_inline_flex:
				m_display = display_flex;
				break;

			case display_inline_grid:
				m_display = display_grid;
				break;

			default:
				break;
			}
		}
	}
}

// the viewport takes the root's overflow, or body's when the root's is visible
void yurba::html::css_properties::compute_viewport_overflow(const html_tag* el)
{
	m_viewport_overflow = m_viewport_overflow_x = m_viewport_overflow_y = -1;

	int own = m_overflow_clip_both ? overflow_hidden : (int) m_overflow;
	int own_x = m_overflow_clip_x || m_overflow_clip_both ? (int) overflow_hidden : m_overflow_x;
	int own_y = m_overflow_clip_y || m_overflow_clip_both ? (int) overflow_hidden : m_overflow_y;

	if(el->is_root())
	{
		m_viewport_overflow = own;
		m_viewport_overflow_x = own_x;
		m_viewport_overflow_y = own_y;
		m_overflow = overflow_visible;
		m_overflow_clip_both = false;
	}
	else if(el->tag() == _body_)
	{
		auto par = el->parent();

		// not when the root or body has containment
		bool contained = el->get_property<int>(_contain_, false, 0, offset(m_contain)) != 0 ||
		                 el->get_property<int>(_content_visibility_, false, content_visibility_visible, offset(m_content_visibility)) !=
		                     content_visibility_visible ||
		                 m_container_type != container_type_normal || (par && par->css().get_contain() != 0);

		bool first_body = false;
		if(par)
		{
			for(const auto& c : par->children())
			{
				if(c->tag() == _body_)
				{
					first_body = c.get() == el;
					break;
				}
			}
		}

		if(par && par->is_root() && par->css().m_viewport_overflow == overflow_visible && own != overflow_visible && !contained &&
		   first_body && m_display != display_none)
		{
			m_viewport_overflow = own;
			m_viewport_overflow_x = own_x;
			m_viewport_overflow_y = own_y;
			m_overflow = overflow_visible;
			m_overflow_clip_both = false;
		}
	}
}

// containment doesn't apply to internal table boxes or non-atomic inline boxes
void yurba::html::css_properties::compute_containment(const html_tag* el, const document::ptr& doc, pixel_t font_size)
{
	int c = el->get_property<int>(_contain_, false, 0, offset(m_contain));

	// TODO: content-visibility: auto should add size containment while off screen
	int cv = m_content_visibility =
		el->get_property<int>(_content_visibility_, false, content_visibility_visible, offset(m_content_visibility));

	if(cv == content_visibility_auto)
		c |= contain_layout | contain_style | contain_paint;
	else if(cv == content_visibility_hidden)
		c |= contain_size | contain_layout | contain_style | contain_paint;

	if(m_container_type == container_type_size)
		c |= contain_size | contain_style;
	else if(m_container_type == container_type_inline_size)
		c |= contain_inline_size | contain_style;

	if(c & contain_size) c &= ~contain_inline_size;

	if(is_one_of(m_display, display_none, display_contents, display_inline, display_table_row_group, display_table_header_group,
	             display_table_footer_group, display_table_row, display_table_column, display_table_column_group))
	{
		c &= contain_style;
	}
	else if(m_display == display_table_cell)
	{
		c &= ~(contain_size | contain_inline_size);
	}

	m_contain = c;
	m_skip_contents = cv == content_visibility_hidden && (c & contain_paint);
	m_paint_clip =
		((c & contain_paint) || m_overflow_clip_both) && m_overflow == overflow_visible && !m_overflow_clip_x && !m_overflow_clip_y;

	g_box().m_cis_auto_width = el->get_property<int>(_contain_intrinsic_inline_size_, false, 0, goffset(box, m_cis_auto_width));
	g_box().m_cis_auto_height = el->get_property<int>(_contain_intrinsic_block_size_, false, 0, goffset(box, m_cis_auto_height));

	if(c & (contain_size | contain_inline_size))
	{
		font_metrics fm = metrics_for_size(font_size);

		g_box().m_contain_intrinsic_width = el->get_property<css_length>(_contain_intrinsic_width_, false, css_length::predef_value(0),
		                                                                 goffset(box, m_contain_intrinsic_width));
		g_box().m_contain_intrinsic_height = el->get_property<css_length>(_contain_intrinsic_height_, false, css_length::predef_value(0),
		                                                                  goffset(box, m_contain_intrinsic_height));

		if(!g_box().m_contain_intrinsic_width.is_predefined()) doc->cvt_units(g_box().m_contain_intrinsic_width, fm, 0_px);
		if(!g_box().m_contain_intrinsic_height.is_predefined()) doc->cvt_units(g_box().m_contain_intrinsic_height, fm, 0_px);
	}
}

// computed early because lh units depend on it
void yurba::html::css_properties::compute_line_height(const html_tag* el, const document::ptr& doc, pixel_t font_size)
{
	g_text().m_line_height.computed_value = 0_px;
	g_text().m_line_height.css_value =
		el->get_property<css_length>(_line_height_, true, css_length::predef_value(0), goffset(text, m_line_height.css_value));

	if(g_text().m_line_height.css_value.is_predefined())
	{
		g_text().m_line_height.computed_value = g_text().m_font_metrics.height;
	}
	else if(g_text().m_line_height.css_value.units() == css_units_none)
	{
		g_text().m_line_height.computed_value = pixel_t(g_text().m_line_height.css_value.val() * font_size.value());
	}
	else
	{
		g_text().m_line_height.computed_value =
			doc->to_pixels(g_text().m_line_height.css_value, g_text().m_font_metrics, g_text().m_font_metrics.font_size);
		g_text().m_line_height.css_value = static_cast<float>(g_text().m_line_height.computed_value);
	}
}

void yurba::html::css_properties::take_calc_size(css_length& value, int i)
{
	g_box().m_calc_size[i] = css_length();
	if(!value.is_calc_size()) return;

	g_box().m_calc_size[i] = value;
	g_box().m_has_calc_size = true;
	value = css_length::predef_value(value.size_basis());
}

void yurba::html::css_properties::compute_size(const html_tag* el, const document::ptr& doc)
{
	const css_length _auto = css_length::predef_value(0);
	const css_length none = _auto;

	g_box().m_css_width = el->get_property<css_length>(_width_, false, _auto, goffset(box, m_css_width));
	g_box().m_css_height = el->get_property<css_length>(_height_, false, _auto, goffset(box, m_css_height));

	g_box().m_css_min_width = el->get_property<css_length>(_min_width_, false, _auto, goffset(box, m_css_min_width));
	g_box().m_css_min_height = el->get_property<css_length>(_min_height_, false, _auto, goffset(box, m_css_min_height));

	g_box().m_css_max_width = el->get_property<css_length>(_max_width_, false, none, goffset(box, m_css_max_width));
	g_box().m_css_max_height = el->get_property<css_length>(_max_height_, false, none, goffset(box, m_css_max_height));

	doc->cvt_units(g_box().m_css_width, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_height, g_text().m_font_metrics, 0_px);

	g_box().m_has_calc_size = false;
	take_calc_size(g_box().m_css_width, 0);
	take_calc_size(g_box().m_css_height, 1);

	g_box().m_aspect_ratio = el->get_property<float>(_aspect_ratio_, false, 0.0f, goffset(box, m_aspect_ratio));
	g_box().m_aspect_ratio_auto = g_box().m_aspect_ratio < 0;
	if(g_box().m_aspect_ratio_auto) g_box().m_aspect_ratio = -g_box().m_aspect_ratio;
}

void yurba::html::css_properties::compute_min_max_size(const document::ptr& doc)
{
	doc->cvt_units(g_box().m_css_min_width, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_min_height, g_text().m_font_metrics, 0_px);

	doc->cvt_units(g_box().m_css_max_width, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_max_height, g_text().m_font_metrics, 0_px);

	if(is_one_of(m_display, display_table_row, display_table_row_group, display_table_header_group, display_table_footer_group,
	             display_table_column, display_table_column_group))
	{
		g_box().m_css_min_width = g_box().m_css_min_height = css_length::predef_value(0);
		g_box().m_css_max_width = g_box().m_css_max_height = css_length::predef_value(0);
	}

	take_calc_size(g_box().m_css_min_width, 2);
	take_calc_size(g_box().m_css_min_height, 3);
	take_calc_size(g_box().m_css_max_width, 4);
	take_calc_size(g_box().m_css_max_height, 5);
}

void yurba::html::css_properties::compute_keywords(const html_tag* el)
{
	g_paint().m_text_overflow = el->get_property<int>(_text_overflow_, false, text_overflow_clip, goffset(paint, m_text_overflow));
	m_opacity = el->get_property<float>(_opacity_, false, 1.0f, offset(m_opacity));
	m_mix_blend_mode = el->get_property<int>(_mix_blend_mode_, false, mix_blend_mode_normal, offset(m_mix_blend_mode));
	m_field_sizing = el->get_property<int>(_field_sizing_, false, field_sizing_fixed, offset(m_field_sizing));

	g_text().m_text_wrap = el->get_property<int>(_text_wrap_style_, true, text_wrap_wrap, goffset(text, m_text_wrap));
	g_text().m_word_break = el->get_property<int>(_word_break_, true, word_break_normal, goffset(text, m_word_break));
	g_text().m_line_break = el->get_property<int>(_line_break_, true, line_break_auto, goffset(text, m_line_break));
	g_text().m_overflow_wrap = el->get_property<int>(_overflow_wrap_, true, overflow_wrap_normal, goffset(text, m_overflow_wrap));
	g_text().m_hyphens = el->get_property<int>(_hyphens_, true, hyphens_manual, goffset(text, m_hyphens));
	g_text().m_text_orientation =
		el->get_property<int>(_text_orientation_, true, text_orientation_mixed, goffset(text, m_text_orientation));
	g_text().m_hyphenate_character = el->get_property<std::string>(_hyphenate_character_, true, "", goffset(text, m_hyphenate_character));
	g_text().m_pointer_events = el->get_property<int>(_pointer_events_, true, pointer_events_auto, goffset(text, m_pointer_events));
	g_text().m_user_select = el->get_property<int>(_user_select_, true, user_select_auto, goffset(text, m_user_select));
	g_text().m_image_rendering = el->get_property<int>(_image_rendering_, true, image_rendering_auto, goffset(text, m_image_rendering));
	m_table_layout = el->get_property<int>(_table_layout_, false, table_layout_auto, offset(m_table_layout));
	g_text().m_print_color_adjust =
		el->get_property<int>(_print_color_adjust_, true, print_color_adjust_economy, goffset(text, m_print_color_adjust));
	g_text().m_writing_mode = el->get_property<int>(_writing_mode_, true, writing_mode_horizontal_tb, goffset(text, m_writing_mode));
	g_text().m_direction = el->get_property<int>(_direction_, true, direction_ltr, goffset(text, m_direction));
	g_text().m_tab_size = el->get_property<css_length>(_tab_size_, true, css_length(8, css_units_none), goffset(text, m_tab_size));
	g_text().m_orphans = el->get_property<css_length>(_orphans_, true, css_length(2, css_units_none), goffset(text, m_orphans));
	g_text().m_widows = el->get_property<css_length>(_widows_, true, css_length(2, css_units_none), goffset(text, m_widows));

	g_text().m_accent_color = el->get_property<web_color>(_accent_color_, true, web_color::transparent, goffset(text, m_accent_color))
	                              .for_scheme(g_text().m_dark_scheme);
	g_text().m_scrollbar_thumb =
		el->get_property<web_color>(_scrollbar_thumb_color_, true, scrollbar_color_auto, goffset(text, m_scrollbar_thumb))
			.for_scheme(g_text().m_dark_scheme);
	g_text().m_scrollbar_track =
		el->get_property<web_color>(_scrollbar_track_color_, true, scrollbar_color_auto, goffset(text, m_scrollbar_track))
			.for_scheme(g_text().m_dark_scheme);

	m_scrollbar_width = el->get_property<int>(_scrollbar_width_, false, scrollbar_width_auto, offset(m_scrollbar_width));
	m_scrollbar_gutter = el->get_property<int>(_scrollbar_gutter_, false, scrollbar_gutter_auto, offset(m_scrollbar_gutter));

	g_paint().m_outline_style = el->get_property<int>(_outline_style_, false, border_style_none, goffset(paint, m_outline_style));
	g_paint().m_outline_color =
		el->get_property<web_color>(_outline_color_, false, web_color::current_color, goffset(paint, m_outline_color))
			.for_scheme(g_text().m_dark_scheme);

	g_rare().m_scroll_snap_type = el->get_property<int>(_scroll_snap_type_, false, 0, goffset(rare, m_scroll_snap_type));
	g_rare().m_scroll_snap_align = el->get_property<int>(_scroll_snap_align_, false, 0, goffset(rare, m_scroll_snap_align));
}

void yurba::html::css_properties::compute_object_fit(const html_tag* el, const document::ptr& doc)
{
	g_box().m_object_fit = el->get_property<int>(_object_fit_, false, object_fit_fill, goffset(box, m_object_fit));

	static const length_vector default_position = {css_length(50, css_units_percentage), css_length(50, css_units_percentage)};
	g_box().m_object_position =
		el->get_property<length_vector>(_object_position_, false, default_position, goffset(box, m_object_position));

	const auto& position = g_box().m_object_position;
	if(position.size() == 2)
	{
		g_box().m_object_position_x = position[0];
		g_box().m_object_position_y = position[1];
		doc->cvt_units(g_box().m_object_position_x, g_text().m_font_metrics, 0_px);
		doc->cvt_units(g_box().m_object_position_y, g_text().m_font_metrics, 0_px);
	}
}

void yurba::html::css_properties::compute_margins_padding(const html_tag* el, const document::ptr& doc)
{
	g_box().m_css_margins.left = el->get_property<css_length>(_margin_left_, false, 0.0, goffset(box, m_css_margins.left));
	g_box().m_css_margins.right = el->get_property<css_length>(_margin_right_, false, 0.0, goffset(box, m_css_margins.right));
	g_box().m_css_margins.top = el->get_property<css_length>(_margin_top_, false, 0.0, goffset(box, m_css_margins.top));
	g_box().m_css_margins.bottom = el->get_property<css_length>(_margin_bottom_, false, 0.0, goffset(box, m_css_margins.bottom));

	doc->cvt_units(g_box().m_css_margins.left, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_margins.right, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_margins.top, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_margins.bottom, g_text().m_font_metrics, 0_px);

	g_box().m_css_padding.left = el->get_property<css_length>(_padding_left_, false, 0.0, goffset(box, m_css_padding.left));
	g_box().m_css_padding.right = el->get_property<css_length>(_padding_right_, false, 0.0, goffset(box, m_css_padding.right));
	g_box().m_css_padding.top = el->get_property<css_length>(_padding_top_, false, 0.0, goffset(box, m_css_padding.top));
	g_box().m_css_padding.bottom = el->get_property<css_length>(_padding_bottom_, false, 0.0, goffset(box, m_css_padding.bottom));

	doc->cvt_units(g_box().m_css_padding.left, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_padding.right, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_padding.top, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_padding.bottom, g_text().m_font_metrics, 0_px);
}

void yurba::html::css_properties::compute_borders(const html_tag* el, const document::ptr& doc)
{
	g_box().m_css_borders.left.color =
		get_color_property(el, _border_left_color_, false, web_color::current_color, goffset(box, m_css_borders.left.color));
	g_box().m_css_borders.right.color =
		get_color_property(el, _border_right_color_, false, web_color::current_color, goffset(box, m_css_borders.right.color));
	g_box().m_css_borders.top.color =
		get_color_property(el, _border_top_color_, false, web_color::current_color, goffset(box, m_css_borders.top.color));
	g_box().m_css_borders.bottom.color =
		get_color_property(el, _border_bottom_color_, false, web_color::current_color, goffset(box, m_css_borders.bottom.color));

	g_box().m_css_borders.left.style = static_cast<border_style>(
		el->get_property<int>(_border_left_style_, false, border_style_none, goffset(box, m_css_borders.left.style)));
	g_box().m_css_borders.right.style = static_cast<border_style>(
		el->get_property<int>(_border_right_style_, false, border_style_none, goffset(box, m_css_borders.right.style)));
	g_box().m_css_borders.top.style = static_cast<border_style>(
		el->get_property<int>(_border_top_style_, false, border_style_none, goffset(box, m_css_borders.top.style)));
	g_box().m_css_borders.bottom.style = static_cast<border_style>(
		el->get_property<int>(_border_bottom_style_, false, border_style_none, goffset(box, m_css_borders.bottom.style)));

	g_box().m_css_borders.left.width =
		el->get_property<css_length>(_border_left_width_, false, border_width_medium_value, goffset(box, m_css_borders.left.width));
	g_box().m_css_borders.right.width =
		el->get_property<css_length>(_border_right_width_, false, border_width_medium_value, goffset(box, m_css_borders.right.width));
	g_box().m_css_borders.top.width =
		el->get_property<css_length>(_border_top_width_, false, border_width_medium_value, goffset(box, m_css_borders.top.width));
	g_box().m_css_borders.bottom.width =
		el->get_property<css_length>(_border_bottom_width_, false, border_width_medium_value, goffset(box, m_css_borders.bottom.width));

	if(g_box().m_css_borders.left.style == border_style_none || g_box().m_css_borders.left.style == border_style_hidden)
	{
		g_box().m_css_borders.left.width = 0;
	}
	if(g_box().m_css_borders.right.style == border_style_none || g_box().m_css_borders.right.style == border_style_hidden)
	{
		g_box().m_css_borders.right.width = 0;
	}
	if(g_box().m_css_borders.top.style == border_style_none || g_box().m_css_borders.top.style == border_style_hidden)
	{
		g_box().m_css_borders.top.width = 0;
	}
	if(g_box().m_css_borders.bottom.style == border_style_none || g_box().m_css_borders.bottom.style == border_style_hidden)
	{
		g_box().m_css_borders.bottom.width = 0;
	}

	snap_border_width(g_box().m_css_borders.left.width, doc);
	snap_border_width(g_box().m_css_borders.right.width, doc);
	snap_border_width(g_box().m_css_borders.top.width, doc);
	snap_border_width(g_box().m_css_borders.bottom.width, doc);

	g_box().m_css_borders.radius.top_left_x =
		el->get_property<css_length>(_border_top_left_radius_x_, false, 0.0, goffset(box, m_css_borders.radius.top_left_x));
	g_box().m_css_borders.radius.top_left_y =
		el->get_property<css_length>(_border_top_left_radius_y_, false, 0.0, goffset(box, m_css_borders.radius.top_left_y));

	g_box().m_css_borders.radius.top_right_x =
		el->get_property<css_length>(_border_top_right_radius_x_, false, 0.0, goffset(box, m_css_borders.radius.top_right_x));
	g_box().m_css_borders.radius.top_right_y =
		el->get_property<css_length>(_border_top_right_radius_y_, false, 0.0, goffset(box, m_css_borders.radius.top_right_y));

	g_box().m_css_borders.radius.bottom_left_x =
		el->get_property<css_length>(_border_bottom_left_radius_x_, false, 0.0, goffset(box, m_css_borders.radius.bottom_left_x));
	g_box().m_css_borders.radius.bottom_left_y =
		el->get_property<css_length>(_border_bottom_left_radius_y_, false, 0.0, goffset(box, m_css_borders.radius.bottom_left_y));

	g_box().m_css_borders.radius.bottom_right_x =
		el->get_property<css_length>(_border_bottom_right_radius_x_, false, 0.0, goffset(box, m_css_borders.radius.bottom_right_x));
	g_box().m_css_borders.radius.bottom_right_y =
		el->get_property<css_length>(_border_bottom_right_radius_y_, false, 0.0, goffset(box, m_css_borders.radius.bottom_right_y));

	doc->cvt_units(g_box().m_css_borders.radius.top_left_x, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_borders.radius.top_left_y, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_borders.radius.top_right_x, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_borders.radius.top_right_y, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_borders.radius.bottom_left_x, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_borders.radius.bottom_left_y, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_borders.radius.bottom_right_x, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_borders.radius.bottom_right_y, g_text().m_font_metrics, 0_px);

	g_text().m_border_collapse = static_cast<border_collapse>(
		el->get_property<int>(_border_collapse_, true, border_collapse_separate, goffset(text, m_border_collapse)));

	g_text().m_css_border_spacing_x =
		el->get_property<css_length>(__yurbahtml_border_spacing_x_, true, 0, goffset(text, m_css_border_spacing_x));
	g_text().m_css_border_spacing_y =
		el->get_property<css_length>(__yurbahtml_border_spacing_y_, true, 0, goffset(text, m_css_border_spacing_y));

	doc->cvt_units(g_text().m_css_border_spacing_x, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_text().m_css_border_spacing_y, g_text().m_font_metrics, 0_px);
}

void yurba::html::css_properties::compute_offsets(const html_tag* el, const document::ptr& doc)
{
	const css_length _auto = css_length::predef_value(0);

	g_box().m_css_offsets.left = el->get_property<css_length>(_left_, false, _auto, goffset(box, m_css_offsets.left));
	g_box().m_css_offsets.right = el->get_property<css_length>(_right_, false, _auto, goffset(box, m_css_offsets.right));
	g_box().m_css_offsets.top = el->get_property<css_length>(_top_, false, _auto, goffset(box, m_css_offsets.top));
	g_box().m_css_offsets.bottom = el->get_property<css_length>(_bottom_, false, _auto, goffset(box, m_css_offsets.bottom));

	doc->cvt_units(g_box().m_css_offsets.left, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_offsets.right, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_offsets.top, g_text().m_font_metrics, 0_px);
	doc->cvt_units(g_box().m_css_offsets.bottom, g_text().m_font_metrics, 0_px);

	m_z_index = el->get_property<css_length>(_z_index_, false, _auto, offset(m_z_index));
}

void yurba::html::css_properties::compute_list_style(const html_tag* el, const document::ptr& doc)
{
	g_text().m_list_style_type = static_cast<list_style_type>(
		el->get_property<int>(_list_style_type_, true, list_style_type_disc, goffset(text, m_list_style_type)));

	// a <string> type is inherited together with its string
	const property_value& v = el->get_declared_property(_list_style_type_);
	if(v.is<std::string>())
	{
		g_text().m_list_style_type = list_style_type_string;
		g_paint().m_list_marker = v.get<std::string>();
	}
	else if(v.is<css_token_vector>())
	{
		// a name without a @counter-style here is decimal
		g_text().m_list_style_type = list_style_type_decimal;
		g_paint().m_list_marker.clear();
	}
	else
	{
		g_paint().m_list_marker =
			g_text().m_list_style_type == list_style_type_string && el->parent() ? el->parent()->css().g_paint().m_list_marker : "";
	}

	g_text().m_list_style_position = static_cast<list_style_position>(
		el->get_property<int>(_list_style_position_, true, list_style_position_outside, goffset(text, m_list_style_position)));

	g_text().m_list_style_image = el->get_property<std::string>(_list_style_image_, true, "", goffset(text, m_list_style_image));
	if(!g_text().m_list_style_image.empty())
	{
		g_text().m_list_style_image_baseurl =
			el->get_property<std::string>(_list_style_image_baseurl_, true, "", goffset(text, m_list_style_image_baseurl));
		doc->container()->load_image(g_text().m_list_style_image.c_str(), g_text().m_list_style_image_baseurl.c_str(), false);
	}
}

// not for `color` itself, whose currentcolor is parsed as inherit
yurba::html::web_color yurba::html::css_properties::get_color_property(const html_tag* el, string_id name, bool inherited,
                                                                       web_color default_value, uint_ptr member_offset) const
{
	web_color color = el->get_property<web_color>(name, inherited, default_value, member_offset).for_scheme(g_text().m_dark_scheme);

	// currentcolor inherits as a keyword
	if(color.is_current_color || color.follows_color) return g_text().m_color.followed();

	return color;
}

void yurba::html::css_properties::snap_border_width(css_length& width, const std::shared_ptr<document>& doc)
{
	if(width.is_predefined() || width.units() == css_units_percentage)
	{
		return;
	}

	pixel_t px = doc->to_pixels(width, g_text().m_font_metrics, 0_px);
	width.set_value((float) snap_to_device(px.value(), doc), css_units_px);
}

// Chrome snaps border widths and outline offsets to whole device pixels: at 125% a 1px border is 0.8px
double yurba::html::css_properties::snap_to_device(double px, const std::shared_ptr<document>& doc)
{
	const double dpr = doc && doc->container() ? doc->container()->device_pixel_ratio() : 1;
	const double d = std::abs(px) * (dpr > 0 ? dpr : 1);
	const double s = d > 0 && d < 1 ? 1 : std::floor(d + 1e-6);
	return std::copysign(s / (dpr > 0 ? dpr : 1), px);
}

void yurba::html::css_properties::compute_extra(const html_tag* el, const document::ptr& doc)
{
	css_extra& x = g_ext().m_extra;
	css_extra defaults;

	// offset within css_properties, so get_property can read the parent's value
#define EXTRA(member) (goffset(ext, m_extra) + offsetof(yurba::html::css_extra, member))

	x.resize = el->get_property<int>(_resize_, false, 0, EXTRA(resize));
	x.scroll_behavior = el->get_property<int>(_scroll_behavior_, false, 0, EXTRA(scroll_behavior));
	x.isolation = el->get_property<int>(_isolation_, false, isolation_auto, EXTRA(isolation));
	{
		// stored as "flags:list"
		x.will_change_text = el->get_property<std::string>(_will_change_, false, defaults.will_change_text, EXTRA(will_change_text));
		x.will_change = !x.will_change_text.contains(':') ? 0 : atoi(x.will_change_text.c_str());
	}

	x.backface_visibility = el->get_property<int>(_backface_visibility_, false, backface_visible, EXTRA(backface_visibility));
	{
		// back-facing when the normal's z (inverse transpose: cofactor / determinant) is negative
		const float* m = x.m3d;
		const float cof = m[0] * m[4] - m[1] * m[3];
		const float det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
		x.backface_skip = x.backface_visibility == backface_hidden && det != 0 && cof / det < 0;
	}

	x.transform_style = el->get_property<int>(_transform_style_, false, 0, EXTRA(transform_style));
	x.perspective = el->get_property<css_length>(_perspective_, false, css_length::predef_value(0), EXTRA(perspective));
	if(!x.perspective.is_predefined()) doc->cvt_units(x.perspective, g_text().m_font_metrics, 0_px);

	x.perspective_origin = el->get_property<length_vector>(_perspective_origin_, false, length_vector(), EXTRA(perspective_origin));
	for(auto& l : x.perspective_origin)
		doc->cvt_units(l, g_text().m_font_metrics, 0_px);

	x.transform_box = el->get_property<int>(_transform_box_, false, transform_box_view, EXTRA(transform_box));
	x.overscroll_x = el->get_property<int>(_overscroll_behavior_x_, false, overscroll_auto, EXTRA(overscroll_x));
	x.overscroll_y = el->get_property<int>(_overscroll_behavior_y_, false, overscroll_auto, EXTRA(overscroll_y));
	x.unicode_bidi = el->get_property<int>(_unicode_bidi_, false, 0, EXTRA(unicode_bidi));
	x.scroll_snap_stop = el->get_property<int>(_scroll_snap_stop_, false, 0, EXTRA(scroll_snap_stop));
	x.box_decoration_break = el->get_property<int>(_box_decoration_break_, false, 0, EXTRA(box_decoration_break));
	x.user_drag = el->get_property<int>(__webkit_user_drag_, false, 0, EXTRA(user_drag));
	x.touch_action = el->get_property<std::string>(_touch_action_, false, defaults.touch_action, EXTRA(touch_action));

	static const string_id margins[] = {_scroll_margin_top_, _scroll_margin_right_, _scroll_margin_bottom_, _scroll_margin_left_};
	static const string_id paddings[] = {_scroll_padding_top_, _scroll_padding_right_, _scroll_padding_bottom_, _scroll_padding_left_};
	for(int i = 0; i < 4; i++)
	{
		x.scroll_margin[i] =
			el->get_property<css_length>(margins[i], false, css_length(0, css_units_px), EXTRA(scroll_margin) + i * sizeof(css_length));
		doc->cvt_units(x.scroll_margin[i], g_text().m_font_metrics, 0_px);

		x.scroll_padding[i] =
			el->get_property<css_length>(paddings[i], false, css_length::predef_value(0), EXTRA(scroll_padding) + i * sizeof(css_length));
		if(!x.scroll_padding[i].is_predefined()) doc->cvt_units(x.scroll_padding[i], g_text().m_font_metrics, 0_px);
	}

	x.text_align_last = el->get_property<int>(_text_align_last_, true, 0, EXTRA(text_align_last));
	x.skip_ink = el->get_property<int>(_text_decoration_skip_ink_, true, 0, EXTRA(skip_ink));
	x.text_rendering = el->get_property<int>(_text_rendering_, true, 0, EXTRA(text_rendering));
	x.text_size_adjust = el->get_property<std::string>(_text_size_adjust_, true, defaults.text_size_adjust, EXTRA(text_size_adjust));
	x.tap_highlight = el->get_property<web_color>(__webkit_tap_highlight_color_, true, defaults.tap_highlight, EXTRA(tap_highlight));
	x.font_smoothing = el->get_property<int>(__webkit_font_smoothing_, true, 0, EXTRA(font_smoothing));
	x.caret_color =
		el->get_property<web_color>(_caret_color_, true, web_color::current_color, EXTRA(caret_color)).for_scheme(g_text().m_dark_scheme);
	x.quotes = el->get_property<std::string>(_quotes_, true, defaults.quotes, EXTRA(quotes));
	x.forced_color_adjust = el->get_property<int>(_forced_color_adjust_, true, 0, EXTRA(forced_color_adjust));
	x.speak = el->get_property<int>(_speak_, true, 1, EXTRA(speak));
	x.interpolate_size = el->get_property<int>(_interpolate_size_, true, 0, EXTRA(interpolate_size));

	if(m_vertical_align == va_length && m_va_shift.units() != css_units_percentage)
		doc->cvt_units(m_va_shift, g_text().m_font_metrics, 0_px);

	if(g_text().m_tab_size.units() != css_units_none && !g_text().m_tab_size.is_predefined())
		doc->cvt_units(g_text().m_tab_size, g_text().m_font_metrics, 0_px);
#undef EXTRA
}

std::vector<std::tuple<std::string, std::string>> yurba::html::css_properties::dump_get_attrs() const
{
	std::vector<std::tuple<std::string, std::string>> ret;

	ret.emplace_back("display", css_values(style_display_strings).value_by_index(m_display));
	ret.emplace_back("el_position", css_values(element_position_strings).value_by_index(m_el_position));
	ret.emplace_back("text_align", css_values(text_align_strings).value_by_index(g_text().m_text_align));
	ret.emplace_back("font_size", g_text().m_font_size.to_string());
	ret.emplace_back("overflow", css_values(overflow_strings).value_by_index(m_overflow));
	ret.emplace_back("white_space", css_values(white_space_strings).value_by_index(g_text().m_white_space));
	ret.emplace_back("visibility", css_values(visibility_strings).value_by_index(g_text().m_visibility));
	ret.emplace_back("appearance", css_values(appearance_strings).value_by_index(m_appearance));
	ret.emplace_back("box_sizing", css_values(box_sizing_strings).value_by_index(m_box_sizing));
	ret.emplace_back("z_index", m_z_index.to_string());
	ret.emplace_back("vertical_align", css_values(vertical_align_strings).value_by_index(m_vertical_align));
	ret.emplace_back("float", css_values(element_float_strings).value_by_index(m_float));
	ret.emplace_back("clear", css_values(element_clear_strings).value_by_index(m_clear));
	ret.emplace_back("margins", g_box().m_css_margins.to_string());
	ret.emplace_back("padding", g_box().m_css_padding.to_string());
	ret.emplace_back("borders", g_box().m_css_borders.to_string());
	ret.emplace_back("width", g_box().m_css_width.to_string());
	ret.emplace_back("height", g_box().m_css_height.to_string());
	ret.emplace_back("min_width", g_box().m_css_min_width.to_string());
	ret.emplace_back("min_height", g_box().m_css_min_height.to_string());
	ret.emplace_back("max_width", g_box().m_css_max_width.to_string());
	ret.emplace_back("max_height", g_box().m_css_max_height.to_string());
	ret.emplace_back("offsets", g_box().m_css_offsets.to_string());
	ret.emplace_back("text_indent", g_text().m_css_text_indent.to_string());
	ret.emplace_back("line_height", std::to_string(g_text().m_line_height.computed_value.value()));
	ret.emplace_back("list_style_type", css_values(list_style_type_strings).value_by_index(g_text().m_list_style_type));
	ret.emplace_back("list_style_position", css_values(list_style_position_strings).value_by_index(g_text().m_list_style_position));
	ret.emplace_back("border_spacing_x", g_text().m_css_border_spacing_x.to_string());
	ret.emplace_back("border_spacing_y", g_text().m_css_border_spacing_y.to_string());

	return ret;
}
