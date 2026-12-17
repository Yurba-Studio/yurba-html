#include <cstring>
#include "html.h"
#include "css_properties.h"
#include <cmath>
#include "document.h"
#include "html_tag.h"
#include "document_container.h"
#include "types.h"
#include <cstddef>

#define offset(member) css_properties::group_offset(css_properties::grp_base, offsetof(yurba::html::css_properties, member))
#define goffset(group, member) css_properties::group_offset(css_properties::grp_##group, offsetof(yurba::html::style_##group, member))

namespace
{
    // dir > 0: top takes right, right takes bottom, and so on
    template <class T> void rotate_sides(T& top, T& right, T& bottom, T& left, int dir)
    {
        T t = top, r = right, b = bottom, l = left;
        if(dir > 0)
        {
            top    = r;
            right  = b;
            bottom = l;
            left   = t;
        } else
        {
            top    = l;
            left   = b;
            bottom = r;
            right  = t;
        }
    }

    yurba::html::font_metrics metrics_for_size(yurba::html::pixel_t font_size)
    {
        yurba::html::font_metrics fm = {};
        fm.font_size               = font_size;
        fm.x_height                = font_size / 2;
        fm.ch_width                = font_size / 2;
        return fm;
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
    css_length* const field[] = {&g_box().m_css_width, &g_box().m_css_height, &g_box().m_css_min_width, &g_box().m_css_min_height, &g_box().m_css_max_width, &g_box().m_css_max_height};
    *field[i]                 = value;
}

void yurba::html::css_properties::set_calc_size(int i, const css_length& value)
{
    g_box().m_calc_size[i] = value.is_calc_size() ? value : css_length();
    g_box().m_has_calc_size = false;
    for(const auto& l : g_box().m_calc_size) g_box().m_has_calc_size = g_box().m_has_calc_size || l.is_calc_size();
}

bool yurba::html::css_properties::calc_size_unresolved() const
{
    const css_length* const field[] = {&g_box().m_css_width, &g_box().m_css_height, &g_box().m_css_min_width, &g_box().m_css_min_height, &g_box().m_css_max_width, &g_box().m_css_max_height};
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
        bool            saved = document::swap_container_units_used(false);
        ~container_units_guard() { props->m_container_units = document::swap_container_units_used(saved); }
    } container_units{this};
    // zoom first: it scales the element's lengths
    m_zoom_own = el->get_property<float>(_zoom_, false, 1.0f, offset(m_zoom_own));
    m_zoom     = (el->parent() ? el->parent()->css().get_zoom() : 1.0f) * m_zoom_own;
    g_text().m_color_scheme = el->get_property<int>(_color_scheme_, true, 0, goffset(text, m_color_scheme));
    g_text().m_dark_scheme  = (g_text().m_color_scheme & 2) && (!(g_text().m_color_scheme & 1) || (doc && doc->prefers_dark()));
    g_text().m_color = el->get_property<web_color>(_color_, true, web_color::black, goffset(text, m_color)).for_scheme(g_text().m_dark_scheme);
    // stays currentcolor; text resolves it with its own color
    g_text().m_text_fill_color =
        el->get_property<web_color>(_text_fill_color_, true, web_color::current_color, goffset(text, m_text_fill_color)).for_scheme(g_text().m_dark_scheme);
    g_text().m_text_stroke_color =
        el->get_property<web_color>(_text_stroke_color_, true, web_color::current_color, goffset(text, m_text_stroke_color)).for_scheme(g_text().m_dark_scheme);
    g_text().m_text_stroke_width =
        el->get_property<css_length>(_text_stroke_width_, true, css_length(0, css_units_px), goffset(text, m_text_stroke_width));

    m_el_position = static_cast<element_position>(
        el->get_property<int>(_position_, false, element_position_static, offset(m_el_position)));
    m_display = static_cast<style_display>(el->get_property<int>(_display_, false, display_inline, offset(m_display)));
    // -webkit-box is a row flex box; a vertical one is laid out as flow-root
    m_line_clamp     = 0;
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
        if(m_display == display_webkit_box) m_display = vertical ? display_flow_root : display_flex;
        else m_display = vertical ? display_inline_block : display_inline_flex;
        m_legacy_box = !vertical;
    } else
    {
        m_legacy_box = false;
    }
    g_box().m_clip_rect.clear();
    if(m_el_position == element_position_absolute || m_el_position == element_position_fixed)
    {
        g_box().m_clip_rect = el->get_property<length_vector>(_clip_, false, length_vector(), goffset(box, m_clip_rect));
        if(g_box().m_clip_rect.size() == 4)
        {
            font_metrics fm = metrics_for_size(get_font_size());
            for(auto& l : g_box().m_clip_rect)
            {
                if(!l.is_predefined()) doc->cvt_units(l, fm, 0_px);
            }
        } else
        {
            g_box().m_clip_rect.clear();
        }
    }
    {
        int v = el->get_property<int>(_line_clamp_, false, 0, offset(m_line_clamp));
        if(v & 1)
        {
            m_line_clamp     = v / 2;
            m_line_clamp_std = true;
        }
    }
    m_flow_root = m_display == display_flow_root;
    if(m_flow_root) m_display = display_block;
    g_text().m_visibility =
        static_cast<visibility>(el->get_property<int>(_visibility_, true, visibility_visible, goffset(text, m_visibility)));
    m_float = static_cast<element_float>(el->get_property<int>(_float_, false, float_none, offset(m_float)));
    m_clear = static_cast<element_clear>(el->get_property<int>(_clear_, false, clear_none, offset(m_clear)));
    if(m_float >= float_inline_start || m_clear >= clear_inline_start)
    {
        const bool rtl = el->get_property<int>(_direction_, true, direction_ltr, goffset(text, m_direction)) == direction_rtl;
        if(m_float == float_inline_start) m_float = rtl ? float_right : float_left;
        else if(m_float == float_inline_end) m_float = rtl ? float_left : float_right;
        if(m_clear == clear_inline_start) m_clear = rtl ? clear_right : clear_left;
        else if(m_clear == clear_inline_end) m_clear = rtl ? clear_left : clear_right;
    }
    m_appearance =
        static_cast<appearance>(el->get_property<int>(_appearance_, false, appearance_auto, offset(m_appearance)));
    m_box_sizing = static_cast<box_sizing>(
        el->get_property<int>(_box_sizing_, false, box_sizing_content_box, offset(m_box_sizing)));
    m_container_type = static_cast<container_type>(
        el->get_property<int>(_container_type_, false, container_type_normal, offset(m_container_type)));
    g_rare().m_container_names = el->get_property<std::vector<std::string>>(_container_name_, false,
                                                                  std::vector<std::string>(), goffset(rare, m_container_names));
    // descendants' cq units depend on this box, which turns off the style cache
    if(m_container_type != container_type_normal && doc) doc->note_size_container();
    {
        // m_overflow holds a single value, so take the axis that allows more scrolling
        auto rank = [](int v) {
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
    g_text().m_text_align =
        static_cast<text_align>(el->get_property<int>(_text_align_, true, text_align_start, goffset(text, m_text_align)));
    // match-parent takes the parent's value with start/end resolved against the parent's direction
    if(g_text().m_text_align == text_align_match_parent || g_text().m_text_align == text_align_webkit_match_parent)
    {
        auto parent = el->parent();
        if(!parent)
        {
            g_text().m_text_align = text_align_start;
        } else
        {
            text_align from = parent->css().get_text_align_keyword();
            // start/end stay keywords unless the directions differ; matches Chrome
            g_text().m_text_align    = (from == text_align_start || from == text_align_end) &&
                                   parent->css().get_direction() != el->get_property<int>(_direction_, true, direction_ltr, goffset(text, m_direction))
                                  ? parent->css().get_text_align()
                                  : from;
        }
    }
    m_vertical_align = static_cast<vertical_align>(
        el->get_property<int>(_vertical_align_, false, va_baseline, offset(m_vertical_align)));
    m_va_shift = el->get_property<css_length>(_vertical_align_, false, css_length::predef_value(0), offset(m_va_shift));
    if(!m_va_shift.is_predefined()) m_vertical_align = va_length;
    g_text().m_text_transform = static_cast<text_transform>(
        el->get_property<int>(_text_transform_, true, text_transform_none, goffset(text, m_text_transform)));
    // layout knows only the CSS 2 white-space values
    g_text().m_ws_collapse    = el->get_property<int>(_white_space_collapse_, true, ws_collapse_collapse, goffset(text, m_ws_collapse));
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
    g_text().m_caption_side = static_cast<caption_side>(
        el->get_property<int>(_caption_side_, true, caption_side_top, goffset(text, m_caption_side)));

    // CSS 2.2 §9.7
    auto blockify = [this](bool list_item_too) {
        if(m_display == display_inline_table)
        {
            m_display = display_table;
        } else if(is_one_of(m_display, display_inline, display_table_row_group, display_table_column,
                            display_table_column_group, display_table_header_group, display_table_footer_group,
                            display_table_row, display_table_cell, display_table_caption, display_inline_block) ||
                  (list_item_too && m_display == display_list_item))
        {
            m_display = display_block;
        }
    };
    if(m_display == display_none || m_display == display_contents)
    {
        m_float = float_none;
    } else
    {
        m_inline_origin = is_one_of(m_display, display_inline, display_inline_block, display_inline_table,
                                    display_inline_flex, display_inline_grid);
        if(m_el_position == element_position_absolute || m_el_position == element_position_fixed)
        {
            m_float = float_none;
            blockify(false);
        } else if(m_float != float_none)
        {
            blockify(false);
        } else if(el->is_root())
        {
            blockify(true);
        } else if(el->is_replaced() && m_display == display_inline)
        {
            m_display = display_inline_block;
        }

        if((m_display == display_inline_flex || m_display == display_inline_grid) &&
           (m_el_position == element_position_absolute || m_el_position == element_position_fixed ||
            m_float != float_none || el->is_root()))
        {
            m_display = m_display == display_inline_flex ? display_flex : display_grid;
        }
    }
    // CSS Display 3 §2.7: flex and grid items are blockified
    if(m_display != display_none && m_display != display_contents && el->as_html_tag() &&
       m_el_position != element_position_absolute && m_el_position != element_position_fixed)
    {
        auto container = el->parent();
        while(container && container->css().m_display == display_contents) container = container->parent();
        if(container && is_one_of(container->css().m_display, display_flex, display_inline_flex, display_grid, display_inline_grid))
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
    compute_font(el, doc);
    pixel_t font_size = get_font_size();

    m_overflow_anchor = el->get_property<int>(_overflow_anchor_, false, 0, offset(m_overflow_anchor));
    if(!el->is_replaced() &&
       is_one_of(m_display, display_inline, display_table_row_group, display_table_header_group, display_table_footer_group,
                 display_table_row, display_table_column, display_table_column_group))
    {
        m_overflow        = overflow_visible;
        m_overflow_clip_x = m_overflow_clip_y = m_overflow_clip_both = false;
    }
    // the viewport takes the root's overflow, or body's when the root's is visible
    m_viewport_overflow = m_viewport_overflow_x = m_viewport_overflow_y = -1;
    {
        int own = m_overflow_clip_both ? overflow_hidden : (int) m_overflow;
        int own_x = m_overflow_clip_x || m_overflow_clip_both ? (int) overflow_hidden : m_overflow_x;
        int own_y = m_overflow_clip_y || m_overflow_clip_both ? (int) overflow_hidden : m_overflow_y;
        if(el->is_root())
        {
            m_viewport_overflow   = own;
            m_viewport_overflow_x = own_x;
            m_viewport_overflow_y = own_y;
            m_overflow            = overflow_visible;
            m_overflow_clip_both = false;
        } else if(el->tag() == _body_)
        {
            auto par = el->parent();
            // not when the root or body has containment
            bool contained = el->get_property<int>(_contain_, false, 0, offset(m_contain)) != 0 ||
                             el->get_property<int>(_content_visibility_, false, content_visibility_visible,
                                                   offset(m_content_visibility)) != content_visibility_visible ||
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
            if(par && par->is_root() && par->css().m_viewport_overflow == overflow_visible && own != overflow_visible &&
               !contained && first_body && m_display != display_none)
            {
                m_viewport_overflow   = own;
                m_viewport_overflow_x = own_x;
                m_viewport_overflow_y = own_y;
                m_overflow            = overflow_visible;
                m_overflow_clip_both  = false;
            }
        }
    }
    // containment doesn't apply to internal table boxes or non-atomic inline boxes
    {
        int c = el->get_property<int>(_contain_, false, 0, offset(m_contain));
        // TODO: content-visibility: auto should add size containment while off screen
        int cv = m_content_visibility =
            el->get_property<int>(_content_visibility_, false, content_visibility_visible, offset(m_content_visibility));
        if(cv == content_visibility_auto) c |= contain_layout | contain_style | contain_paint;
        else if(cv == content_visibility_hidden) c |= contain_size | contain_layout | contain_style | contain_paint;
        if(m_container_type == container_type_size) c |= contain_size | contain_style;
        else if(m_container_type == container_type_inline_size) c |= contain_inline_size | contain_style;
        if(c & contain_size) c &= ~contain_inline_size;
        if(is_one_of(m_display, display_none, display_contents, display_inline, display_table_row_group,
                     display_table_header_group, display_table_footer_group, display_table_row,
                     display_table_column, display_table_column_group))
        {
            c &= contain_style;
        } else if(m_display == display_table_cell)
        {
            c &= ~(contain_size | contain_inline_size);
        }
        m_contain    = c;
        m_skip_contents = cv == content_visibility_hidden && (c & contain_paint);
        m_paint_clip = ((c & contain_paint) || m_overflow_clip_both) && m_overflow == overflow_visible && !m_overflow_clip_x &&
                       !m_overflow_clip_y;
        g_box().m_cis_auto_width  = el->get_property<int>(_contain_intrinsic_inline_size_, false, 0, goffset(box, m_cis_auto_width));
        g_box().m_cis_auto_height = el->get_property<int>(_contain_intrinsic_block_size_, false, 0, goffset(box, m_cis_auto_height));
        if(c & (contain_size | contain_inline_size))
        {
            font_metrics fm = metrics_for_size(font_size);
            g_box().m_contain_intrinsic_width =
                el->get_property<css_length>(_contain_intrinsic_width_, false, css_length::predef_value(0), goffset(box, m_contain_intrinsic_width));
            g_box().m_contain_intrinsic_height =
                el->get_property<css_length>(_contain_intrinsic_height_, false, css_length::predef_value(0), goffset(box, m_contain_intrinsic_height));
            if(!g_box().m_contain_intrinsic_width.is_predefined()) doc->cvt_units(g_box().m_contain_intrinsic_width, fm, 0_px);

            if(!g_box().m_contain_intrinsic_height.is_predefined()) doc->cvt_units(g_box().m_contain_intrinsic_height, fm, 0_px);
        }
    }

    // computed early because lh units depend on it
    g_text().m_line_height.computed_value = 0_px;
    g_text().m_line_height.css_value =
        el->get_property<css_length>(_line_height_, true, css_length::predef_value(0), goffset(text, m_line_height.css_value));
    if(g_text().m_line_height.css_value.is_predefined())
    {
        g_text().m_line_height.computed_value = g_text().m_font_metrics.height;
    } else if(g_text().m_line_height.css_value.units() == css_units_none)
    {
        g_text().m_line_height.computed_value = pixel_t(g_text().m_line_height.css_value.val() * font_size.value());
    } else
    {
        g_text().m_line_height.computed_value =
            doc->to_pixels(g_text().m_line_height.css_value, g_text().m_font_metrics, g_text().m_font_metrics.font_size);
        g_text().m_line_height.css_value = static_cast<float>(g_text().m_line_height.computed_value);
    }


    const css_length _auto = css_length::predef_value(0);
    const css_length none = _auto, normal = _auto;

    g_box().m_css_width  = el->get_property<css_length>(_width_, false, _auto, goffset(box, m_css_width));
    g_box().m_css_height = el->get_property<css_length>(_height_, false, _auto, goffset(box, m_css_height));

    g_box().m_css_min_width  = el->get_property<css_length>(_min_width_, false, _auto, goffset(box, m_css_min_width));
    g_box().m_css_min_height = el->get_property<css_length>(_min_height_, false, _auto, goffset(box, m_css_min_height));

    g_box().m_css_max_width  = el->get_property<css_length>(_max_width_, false, none, goffset(box, m_css_max_width));
    g_box().m_css_max_height = el->get_property<css_length>(_max_height_, false, none, goffset(box, m_css_max_height));

    doc->cvt_units(g_box().m_css_width, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_height, g_text().m_font_metrics, 0_px);
    g_box().m_has_calc_size = false;
    auto calc_size_of = [this](css_length& value, int i) {
        g_box().m_calc_size[i] = css_length();
        if(!value.is_calc_size()) return;
        g_box().m_calc_size[i]  = value;
        g_box().m_has_calc_size = true;
        value           = css_length::predef_value(value.size_basis());
    };
    calc_size_of(g_box().m_css_width, 0);
    calc_size_of(g_box().m_css_height, 1);

    g_box().m_aspect_ratio  = el->get_property<float>(_aspect_ratio_, false, 0.0f, goffset(box, m_aspect_ratio));
    g_box().m_aspect_ratio_auto = g_box().m_aspect_ratio < 0;
    if(g_box().m_aspect_ratio_auto) g_box().m_aspect_ratio = -g_box().m_aspect_ratio;
    g_paint().m_text_overflow = el->get_property<int>(_text_overflow_, false, text_overflow_clip, goffset(paint, m_text_overflow));
    m_opacity       = el->get_property<float>(_opacity_, false, 1.0f, offset(m_opacity));
    m_mix_blend_mode =
        el->get_property<int>(_mix_blend_mode_, false, mix_blend_mode_normal, offset(m_mix_blend_mode));
    m_field_sizing      = el->get_property<int>(_field_sizing_, false, field_sizing_fixed, offset(m_field_sizing));
    g_text().m_text_wrap         = el->get_property<int>(_text_wrap_style_, true, text_wrap_wrap, goffset(text, m_text_wrap));
    g_text().m_word_break        = el->get_property<int>(_word_break_, true, word_break_normal, goffset(text, m_word_break));
    g_text().m_line_break        = el->get_property<int>(_line_break_, true, line_break_auto, goffset(text, m_line_break));
    g_text().m_overflow_wrap     = el->get_property<int>(_overflow_wrap_, true, overflow_wrap_normal, goffset(text, m_overflow_wrap));
    g_text().m_hyphens           = el->get_property<int>(_hyphens_, true, hyphens_manual, goffset(text, m_hyphens));
    g_text().m_text_orientation  = el->get_property<int>(_text_orientation_, true, text_orientation_mixed, goffset(text, m_text_orientation));
    g_text().m_hyphenate_character =
        el->get_property<std::string>(_hyphenate_character_, true, "", goffset(text, m_hyphenate_character));
    g_text().m_pointer_events    = el->get_property<int>(_pointer_events_, true, pointer_events_auto, goffset(text, m_pointer_events));
    g_text().m_user_select = el->get_property<int>(_user_select_, true, user_select_auto, goffset(text, m_user_select));
    g_text().m_image_rendering   = el->get_property<int>(_image_rendering_, true, image_rendering_auto, goffset(text, m_image_rendering));
    m_table_layout      = el->get_property<int>(_table_layout_, false, table_layout_auto, offset(m_table_layout));
    g_text().m_print_color_adjust = el->get_property<int>(_print_color_adjust_, true, print_color_adjust_economy, goffset(text, m_print_color_adjust));
    g_text().m_writing_mode      = el->get_property<int>(_writing_mode_, true, writing_mode_horizontal_tb, goffset(text, m_writing_mode));
    g_text().m_direction         = el->get_property<int>(_direction_, true, direction_ltr, goffset(text, m_direction));
    g_text().m_tab_size          = el->get_property<css_length>(_tab_size_, true, css_length(8, css_units_none), goffset(text, m_tab_size));
    g_text().m_orphans           = el->get_property<css_length>(_orphans_, true, css_length(2, css_units_none), goffset(text, m_orphans));
    g_text().m_widows            = el->get_property<css_length>(_widows_, true, css_length(2, css_units_none), goffset(text, m_widows));
    g_text().m_accent_color      = el->get_property<web_color>(_accent_color_, true, web_color::transparent, goffset(text, m_accent_color)).for_scheme(g_text().m_dark_scheme);
    g_text().m_scrollbar_thumb   = el->get_property<web_color>(_scrollbar_thumb_color_, true, scrollbar_color_auto, goffset(text, m_scrollbar_thumb)).for_scheme(g_text().m_dark_scheme);
    g_text().m_scrollbar_track   = el->get_property<web_color>(_scrollbar_track_color_, true, scrollbar_color_auto, goffset(text, m_scrollbar_track)).for_scheme(g_text().m_dark_scheme);
    m_scrollbar_width   = el->get_property<int>(_scrollbar_width_, false, scrollbar_width_auto, offset(m_scrollbar_width));
    m_scrollbar_gutter  = el->get_property<int>(_scrollbar_gutter_, false, scrollbar_gutter_auto, offset(m_scrollbar_gutter));
    g_paint().m_outline_style     = el->get_property<int>(_outline_style_, false, border_style_none, goffset(paint, m_outline_style));
    g_paint().m_outline_color     = el->get_property<web_color>(_outline_color_, false, web_color::current_color, goffset(paint, m_outline_color)).for_scheme(g_text().m_dark_scheme);
    g_rare().m_scroll_snap_type  = el->get_property<int>(_scroll_snap_type_, false, 0, goffset(rare, m_scroll_snap_type));
    g_rare().m_scroll_snap_align = el->get_property<int>(_scroll_snap_align_, false, 0, goffset(rare, m_scroll_snap_align));
    {
        static const css_token_vector none;
        g_paint().m_box_shadow_tokens = el->get_property<css_token_vector>(_box_shadow_, false, none, goffset(paint, m_box_shadow_tokens));
        g_paint().m_box_shadows.clear();
        if(!g_paint().m_box_shadow_tokens.empty() && parse_box_shadows(g_paint().m_box_shadow_tokens, doc->container(), g_paint().m_box_shadows))
        {
            for(auto& sh : g_paint().m_box_shadows)
            {
                doc->cvt_units(sh.x, g_text().m_font_metrics, 0_px);
                doc->cvt_units(sh.y, g_text().m_font_metrics, 0_px);
                doc->cvt_units(sh.blur, g_text().m_font_metrics, 0_px);
                doc->cvt_units(sh.spread, g_text().m_font_metrics, 0_px);
                if(sh.color.is_current_color) sh.color = g_text().m_color;
            }
        }
    }
    {
        static const css_token_vector none;
        g_text().m_text_shadow_tokens = el->get_property<css_token_vector>(_text_shadow_, true, none, goffset(text, m_text_shadow_tokens));
        g_text().m_text_shadows.clear();
        if(!g_text().m_text_shadow_tokens.empty() && parse_text_shadows(g_text().m_text_shadow_tokens, doc->container(), g_text().m_text_shadows))
        {
            for(auto& sh : g_text().m_text_shadows)
            {
                doc->cvt_units(sh.x, g_text().m_font_metrics, 0_px);
                doc->cvt_units(sh.y, g_text().m_font_metrics, 0_px);
                doc->cvt_units(sh.blur, g_text().m_font_metrics, 0_px);
                if(sh.color.is_current_color) sh.color = g_text().m_color;
            }
        }
    }
    {
        static const css_token_vector none;
        static const string_id transition_ids[] = {_transition_property_, _transition_duration_,
                                                   _transition_timing_function_, _transition_delay_, _transition_behavior_};
        static const string_id animation_ids[]  = {_animation_name_,           _animation_duration_,
                                                   _animation_timing_function_, _animation_delay_,
                                                   _animation_iteration_count_, _animation_direction_,
                                                   _animation_fill_mode_,       _animation_play_state_};
        for(int i = 0; i < 5; i++)
        {
            g_anim().m_transition_tokens[i] = el->get_property<css_token_vector>(
                transition_ids[i], false, none, goffset(anim, m_transition_tokens) + i * sizeof(css_token_vector));
        }
        for(int i = 0; i < 8; i++)
        {
            g_anim().m_animation_tokens[i] = el->get_property<css_token_vector>(
                animation_ids[i], false, none, goffset(anim, m_animation_tokens) + i * sizeof(css_token_vector));
        }
        g_anim().m_transitions = compute_transitions(g_anim().m_transition_tokens);
        g_anim().m_animations  = compute_animations(g_anim().m_animation_tokens);
        static const string_id timeline_ids[] = {_animation_timeline_, _animation_range_start_, _animation_range_end_, _animation_composition_};
        for(int i = 0; i < 4; i++)
        {
            g_anim().m_animation_timeline_tokens[i] = el->get_property<css_token_vector>(
                timeline_ids[i], false, none, goffset(anim, m_animation_timeline_tokens) + i * sizeof(css_token_vector));
        }
        if(!g_anim().m_animations.empty())
        {
            std::vector<anim_timeline>   timelines;
            std::vector<anim_range_edge> starts, ends;
            if(!g_anim().m_animation_timeline_tokens[0].empty()) parse_animation_timelines(g_anim().m_animation_timeline_tokens[0], timelines);
            if(!g_anim().m_animation_timeline_tokens[1].empty()) parse_animation_range_edges(g_anim().m_animation_timeline_tokens[1], false, starts);
            if(!g_anim().m_animation_timeline_tokens[2].empty()) parse_animation_range_edges(g_anim().m_animation_timeline_tokens[2], true, ends);
            std::vector<int> composites;
            for(const auto& tok : g_anim().m_animation_timeline_tokens[3])
            {
                if(tok.type == IDENT) composites.push_back(animation_composite(tok.ident()));
            }
            for(size_t i = 0; i < g_anim().m_animations.size(); i++)
            {
                auto& a = g_anim().m_animations[i];
                if(!composites.empty()) a.composite = composites[i % composites.size()];
                if(!timelines.empty()) a.timeline = timelines[i % timelines.size()];
                a.range_start.offset = css_length(0, css_units_percentage);
                a.range_end.offset   = css_length(100, css_units_percentage);
                if(!starts.empty()) a.range_start = starts[i % starts.size()];
                if(!ends.empty()) a.range_end = ends[i % ends.size()];
                for(css_length* l : {&a.timeline.inset_start, &a.timeline.inset_end, &a.range_start.offset, &a.range_end.offset})
                {
                    if(!l->is_predefined() && l->units() != css_units_percentage) doc->cvt_units(*l, g_text().m_font_metrics, 0_px);
                }
            }
        }
        static const string_id own_ids[] = {_scroll_timeline_name_, _scroll_timeline_axis_, _view_timeline_name_,
                                            _view_timeline_axis_, _view_timeline_inset_, _view_transition_name_};
        for(int i = 0; i < 6; i++)
        {
            g_anim().m_timeline_tokens[i] = el->get_property<css_token_vector>(own_ids[i], false, none,
                                                                      goffset(anim, m_timeline_tokens) + i * sizeof(css_token_vector));
        }
        auto dashed = [](const css_token_vector& t) {
            return t.size() == 1 && t[0].type == IDENT && t[0].name().starts_with("--") ? t[0].name() : std::string();
        };
        g_rare().m_scroll_timeline_name = dashed(g_anim().m_timeline_tokens[0]);
        g_rare().m_scroll_timeline_axis = g_anim().m_timeline_tokens[1].size() == 1 ? std::max(0, parse_timeline_axis(g_anim().m_timeline_tokens[1][0])) : 0;
        g_rare().m_view_timeline_name   = dashed(g_anim().m_timeline_tokens[2]);
        g_rare().m_view_timeline_axis   = g_anim().m_timeline_tokens[3].size() == 1 ? std::max(0, parse_timeline_axis(g_anim().m_timeline_tokens[3][0])) : 0;
        g_rare().m_view_timeline_inset[0].predef(0);
        g_rare().m_view_timeline_inset[1].predef(0);
        static constexpr auto auto_kw = split_css_values<1>("auto");
        for(size_t i = 0; i < g_anim().m_timeline_tokens[4].size() && i < 2; i++)
        {
            css_length l;
            if(l.from_token(g_anim().m_timeline_tokens[4][i], f_length_percentage, auto_kw))
            {
                if(!l.is_predefined() && l.units() != css_units_percentage) doc->cvt_units(l, g_text().m_font_metrics, 0_px);
                g_rare().m_view_timeline_inset[i] = l;
                if(i == 0) g_rare().m_view_timeline_inset[1] = l;
            }
        }
        g_rare().m_view_transition_name =
            g_anim().m_timeline_tokens[5].size() == 1 && g_anim().m_timeline_tokens[5][0].ident() != "none" ? g_anim().m_timeline_tokens[5][0].name() : std::string();
    }
    {
        static const css_token_vector none;
        static const string_id ids[] = {_anchor_name_, _position_anchor_, _position_area_, _position_visibility_};
        for(int i = 0; i < 4; i++)
        {
            g_rare().m_anchor_tokens[i] = el->get_property<css_token_vector>(ids[i], false, none, goffset(rare, m_anchor_tokens) + i * sizeof(css_token_vector));
        }
        g_rare().m_position_visibility = position_visibility_anchors_visible;
        if(!g_rare().m_anchor_tokens[3].empty())
        {
            g_rare().m_position_visibility = 0;
            for(const auto& t : g_rare().m_anchor_tokens[3])
            {
                if(t.type != IDENT) continue;
                if(t.ident() == "anchor-valid" || t.ident() == "anchors-valid") g_rare().m_position_visibility |= position_visibility_anchors_valid;
                else if(t.ident() == "anchor-visible" || t.ident() == "anchors-visible") g_rare().m_position_visibility |= position_visibility_anchors_visible;
                else if(t.ident() == "no-overflow") g_rare().m_position_visibility |= position_visibility_no_overflow;
            }
        }
        g_rare().m_anchor_names.clear();
        for(const auto& t : g_rare().m_anchor_tokens[0])
        {
            if(t.type == IDENT && t.name().starts_with("--")) g_rare().m_anchor_names.push_back(t.name());
        }
        g_rare().m_position_anchor.clear();
        if(g_rare().m_anchor_tokens[1].size() == 1 && g_rare().m_anchor_tokens[1][0].name().starts_with("--"))
        {
            g_rare().m_position_anchor = g_rare().m_anchor_tokens[1][0].name();
        }
        // position-area: logical keywords assume horizontal ltr flow
        g_rare().m_position_area_x = g_rare().m_position_area_y = 0;
        std::vector<std::string> kw;
        for(const auto& t : g_rare().m_anchor_tokens[2])
        {
            if(t.type == IDENT) kw.push_back(lowcase(t.name()));
        }
        auto axis_of = [](const std::string& k, int& axis, int& v) {
            static const struct { const char* name; int axis; int v; } table[] = {
                {"left", 0, 1}, {"right", 0, 3}, {"span-left", 0, 4}, {"span-right", 0, 5},
                {"x-start", 0, 1}, {"x-end", 0, 3}, {"span-x-start", 0, 4}, {"span-x-end", 0, 5},
                {"inline-start", 0, 1}, {"inline-end", 0, 3}, {"span-inline-start", 0, 4}, {"span-inline-end", 0, 5},
                {"top", 1, 1}, {"bottom", 1, 3}, {"span-top", 1, 4}, {"span-bottom", 1, 5},
                {"y-start", 1, 1}, {"y-end", 1, 3}, {"span-y-start", 1, 4}, {"span-y-end", 1, 5},
                {"block-start", 1, 1}, {"block-end", 1, 3}, {"span-block-start", 1, 4}, {"span-block-end", 1, 5},
                {"center", -1, 2}, {"span-all", -1, 6},
            };
            for(const auto& e : table)
            {
                if(k == e.name)
                {
                    axis = e.axis;
                    v    = e.v;
                    return true;
                }
            }
            return false;
        };
        if(!kw.empty() && kw[0] != "none" && kw.size() <= 2)
        {
            int ax[2] = {-2, -2}, v[2] = {0, 0};
            bool ok = true;
            for(size_t i = 0; i < kw.size(); i++) ok = ok && axis_of(kw[i], ax[i], v[i]);
            if(ok)
            {
                if(kw.size() == 1)
                {
                    // one keyword: the other axis spans all; center alone centers both
                    if(ax[0] == 0) { g_rare().m_position_area_x = v[0]; g_rare().m_position_area_y = 6; }
                    else if(ax[0] == 1) { g_rare().m_position_area_y = v[0]; g_rare().m_position_area_x = 6; }
                    else g_rare().m_position_area_x = g_rare().m_position_area_y = v[0];
                } else
                {
                    // an axis-less keyword takes the axis the other one leaves
                    int a0 = ax[0], a1 = ax[1];
                    if(a0 < 0 && a1 < 0) { a0 = 1; a1 = 0; }
                    else if(a0 < 0) a0 = 1 - a1;
                    else if(a1 < 0) a1 = 1 - a0;
                    if(a0 != a1)
                    {
                        (a0 == 0 ? g_rare().m_position_area_x : g_rare().m_position_area_y) = v[0];
                        (a1 == 0 ? g_rare().m_position_area_x : g_rare().m_position_area_y) = v[1];
                    }
                }
            }
        }
    }
    {
        static const css_token_vector none;
        compute_transform(el, doc);
        g_rare().m_filter_tokens = el->get_property<css_token_vector>(_filter_, false, none, goffset(rare, m_filter_tokens));
        g_rare().m_filter.clear();
        if(!g_rare().m_filter_tokens.empty() && parse_filter(g_rare().m_filter_tokens, g_rare().m_filter, doc->container()))
        {
            for(auto& fn : g_rare().m_filter)
            {
                doc->cvt_units(fn.x, g_text().m_font_metrics, 0_px);
                doc->cvt_units(fn.y, g_text().m_font_metrics, 0_px);
                doc->cvt_units(fn.blur, g_text().m_font_metrics, 0_px);
                if(fn.color.is_current_color) fn.color = g_text().m_color;
            }
        } else
        {
            g_rare().m_filter.clear();
        }
        g_rare().m_backdrop_filter_tokens = el->get_property<css_token_vector>(_backdrop_filter_, false, none, goffset(rare, m_backdrop_filter_tokens));
        g_rare().m_backdrop_filter.clear();
        if(!g_rare().m_backdrop_filter_tokens.empty() && parse_filter(g_rare().m_backdrop_filter_tokens, g_rare().m_backdrop_filter, doc->container()))
        {
            for(auto& fn : g_rare().m_backdrop_filter)
            {
                doc->cvt_units(fn.x, g_text().m_font_metrics, 0_px);
                doc->cvt_units(fn.y, g_text().m_font_metrics, 0_px);
                doc->cvt_units(fn.blur, g_text().m_font_metrics, 0_px);
                if(fn.color.is_current_color) fn.color = g_text().m_color;
            }
        } else
        {
            g_rare().m_backdrop_filter.clear();
        }
        {
            g_rare().m_clip_path_tokens = el->get_property<css_token_vector>(_clip_path_, false, none, goffset(rare, m_clip_path_tokens));
            if(g_rare().m_clip_path_tokens.empty() || !parse_clip_path(g_rare().m_clip_path_tokens, g_rare().m_clip_path))
            {
                g_rare().m_clip_path = css_clip_path();
            } else
            {
                g_rare().m_clip_path.for_each_length([&](css_length& l) { doc->cvt_units(l, g_text().m_font_metrics, 0_px); });
            }
        }
        // an invalid longhand falls back to the initial value
        {
            static const css_token_vector initial;
            g_rare().m_border_image_source_tokens = el->get_property<css_token_vector>(_border_image_source_, false, initial,
                                                                              goffset(rare, m_border_image_source_tokens));
            g_rare().m_border_image = css_border_image();
            if(!g_rare().m_border_image_source_tokens.empty() &&
               parse_border_image_source(g_rare().m_border_image_source_tokens, g_rare().m_border_image.source, doc->container()) &&
               g_rare().m_border_image.is_set())
            {
                g_rare().m_border_image_baseurl = el->get_property<std::string>(_border_image_baseurl_, false, "",
                                                                       goffset(rare, m_border_image_baseurl));
                g_rare().m_border_image.baseurl = g_rare().m_border_image_baseurl;
                g_rare().m_border_image_slice_tokens  = el->get_property<css_token_vector>(_border_image_slice_, false, initial,
                                                                                  goffset(rare, m_border_image_slice_tokens));
                g_rare().m_border_image_width_tokens  = el->get_property<css_token_vector>(_border_image_width_, false, initial,
                                                                                  goffset(rare, m_border_image_width_tokens));
                g_rare().m_border_image_outset_tokens = el->get_property<css_token_vector>(_border_image_outset_, false, initial,
                                                                                  goffset(rare, m_border_image_outset_tokens));
                g_rare().m_border_image_repeat_tokens = el->get_property<css_token_vector>(_border_image_repeat_, false, initial,
                                                                                  goffset(rare, m_border_image_repeat_tokens));
                css_border_image& bi = g_rare().m_border_image;
                css_length        l4[4];
                bool              fill = false;
                if(!g_rare().m_border_image_slice_tokens.empty() && parse_border_image_slice(g_rare().m_border_image_slice_tokens, l4, fill))
                {
                    std::copy(l4, l4 + 4, bi.slice);
                    bi.fill = fill;
                }
                if(!g_rare().m_border_image_width_tokens.empty() && parse_border_image_width(g_rare().m_border_image_width_tokens, l4))
                {
                    std::copy(l4, l4 + 4, bi.width);
                }
                if(!g_rare().m_border_image_outset_tokens.empty() && parse_border_image_outset(g_rare().m_border_image_outset_tokens, l4))
                {
                    std::copy(l4, l4 + 4, bi.outset);
                }
                if(!g_rare().m_border_image_repeat_tokens.empty()) parse_border_image_repeat(g_rare().m_border_image_repeat_tokens, bi.repeat);
                for(int i = 0; i < 4; i++)
                {
                    if(!bi.width[i].is_predefined() && bi.width[i].units() != css_units_none)
                    {
                        doc->cvt_units(bi.width[i], g_text().m_font_metrics, 0_px);
                    }
                    if(bi.outset[i].units() != css_units_none) doc->cvt_units(bi.outset[i], g_text().m_font_metrics, 0_px);
                }
                if(bi.source.type == image::type_url)
                {
                    doc->container()->load_image(bi.source.url.c_str(), bi.baseurl.c_str(), true);
                }
            } else
            {
                g_rare().m_border_image = css_border_image();
            }
        }
        compute_transform_origin(el, doc);
    }
    if(el->is_replaced())
    {
        g_box().m_object_fit = el->get_property<int>(_object_fit_, false, object_fit_fill, goffset(box, m_object_fit));
        static const length_vector default_position = {css_length(50, css_units_percentage),
                                                       css_length(50, css_units_percentage)};
        g_box().m_object_position = el->get_property<length_vector>(_object_position_, false, default_position,
                                                            goffset(box, m_object_position));
        const auto& position = g_box().m_object_position;
        if(position.size() == 2)
        {
            g_box().m_object_position_x = position[0];
            g_box().m_object_position_y = position[1];
            doc->cvt_units(g_box().m_object_position_x, g_text().m_font_metrics, 0_px);
            doc->cvt_units(g_box().m_object_position_y, g_text().m_font_metrics, 0_px);
        }
    }

    doc->cvt_units(g_box().m_css_min_width, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_min_height, g_text().m_font_metrics, 0_px);

    doc->cvt_units(g_box().m_css_max_width, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_max_height, g_text().m_font_metrics, 0_px);
    if(is_one_of(m_display, display_table_row, display_table_row_group, display_table_header_group, display_table_footer_group,
                 display_table_column, display_table_column_group))
    {
        g_box().m_css_min_width = g_box().m_css_min_height = _auto;
        g_box().m_css_max_width = g_box().m_css_max_height = none;
    }
    calc_size_of(g_box().m_css_min_width, 2);
    calc_size_of(g_box().m_css_min_height, 3);
    calc_size_of(g_box().m_css_max_width, 4);
    calc_size_of(g_box().m_css_max_height, 5);

    g_box().m_css_margins.left   = el->get_property<css_length>(_margin_left_, false, 0.0, goffset(box, m_css_margins.left));
    g_box().m_css_margins.right  = el->get_property<css_length>(_margin_right_, false, 0.0, goffset(box, m_css_margins.right));
    g_box().m_css_margins.top    = el->get_property<css_length>(_margin_top_, false, 0.0, goffset(box, m_css_margins.top));
    g_box().m_css_margins.bottom = el->get_property<css_length>(_margin_bottom_, false, 0.0, goffset(box, m_css_margins.bottom));

    doc->cvt_units(g_box().m_css_margins.left, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_margins.right, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_margins.top, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_margins.bottom, g_text().m_font_metrics, 0_px);

    g_box().m_css_padding.left   = el->get_property<css_length>(_padding_left_, false, 0.0, goffset(box, m_css_padding.left));
    g_box().m_css_padding.right  = el->get_property<css_length>(_padding_right_, false, 0.0, goffset(box, m_css_padding.right));
    g_box().m_css_padding.top    = el->get_property<css_length>(_padding_top_, false, 0.0, goffset(box, m_css_padding.top));
    g_box().m_css_padding.bottom = el->get_property<css_length>(_padding_bottom_, false, 0.0, goffset(box, m_css_padding.bottom));

    doc->cvt_units(g_box().m_css_padding.left, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_padding.right, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_padding.top, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_padding.bottom, g_text().m_font_metrics, 0_px);

    g_box().m_css_borders.left.color =
        get_color_property(el, _border_left_color_, false, g_text().m_color, goffset(box, m_css_borders.left.color));
    g_box().m_css_borders.right.color =
        get_color_property(el, _border_right_color_, false, g_text().m_color, goffset(box, m_css_borders.right.color));
    g_box().m_css_borders.top.color =
        get_color_property(el, _border_top_color_, false, g_text().m_color, goffset(box, m_css_borders.top.color));
    g_box().m_css_borders.bottom.color =
        get_color_property(el, _border_bottom_color_, false, g_text().m_color, goffset(box, m_css_borders.bottom.color));

    g_box().m_css_borders.left.style = static_cast<border_style>(
        el->get_property<int>(_border_left_style_, false, border_style_none, goffset(box, m_css_borders.left.style)));
    g_box().m_css_borders.right.style = static_cast<border_style>(
        el->get_property<int>(_border_right_style_, false, border_style_none, goffset(box, m_css_borders.right.style)));
    g_box().m_css_borders.top.style = static_cast<border_style>(
        el->get_property<int>(_border_top_style_, false, border_style_none, goffset(box, m_css_borders.top.style)));
    g_box().m_css_borders.bottom.style = static_cast<border_style>(
        el->get_property<int>(_border_bottom_style_, false, border_style_none, goffset(box, m_css_borders.bottom.style)));

    g_box().m_css_borders.left.width   = el->get_property<css_length>(_border_left_width_, false, border_width_medium_value,
                                                              goffset(box, m_css_borders.left.width));
    g_box().m_css_borders.right.width  = el->get_property<css_length>(_border_right_width_, false, border_width_medium_value,
                                                              goffset(box, m_css_borders.right.width));
    g_box().m_css_borders.top.width    = el->get_property<css_length>(_border_top_width_, false, border_width_medium_value,
                                                              goffset(box, m_css_borders.top.width));
    g_box().m_css_borders.bottom.width = el->get_property<css_length>(_border_bottom_width_, false, border_width_medium_value,
                                                              goffset(box, m_css_borders.bottom.width));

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

    g_box().m_css_borders.radius.bottom_left_x = el->get_property<css_length>(_border_bottom_left_radius_x_, false, 0.0,
                                                                      goffset(box, m_css_borders.radius.bottom_left_x));
    g_box().m_css_borders.radius.bottom_left_y = el->get_property<css_length>(_border_bottom_left_radius_y_, false, 0.0,
                                                                      goffset(box, m_css_borders.radius.bottom_left_y));

    g_box().m_css_borders.radius.bottom_right_x = el->get_property<css_length>(_border_bottom_right_radius_x_, false, 0.0,
                                                                       goffset(box, m_css_borders.radius.bottom_right_x));
    g_box().m_css_borders.radius.bottom_right_y = el->get_property<css_length>(_border_bottom_right_radius_y_, false, 0.0,
                                                                       goffset(box, m_css_borders.radius.bottom_right_y));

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

    g_box().m_css_offsets.left   = el->get_property<css_length>(_left_, false, _auto, goffset(box, m_css_offsets.left));
    g_box().m_css_offsets.right  = el->get_property<css_length>(_right_, false, _auto, goffset(box, m_css_offsets.right));
    g_box().m_css_offsets.top    = el->get_property<css_length>(_top_, false, _auto, goffset(box, m_css_offsets.top));
    g_box().m_css_offsets.bottom = el->get_property<css_length>(_bottom_, false, _auto, goffset(box, m_css_offsets.bottom));

    doc->cvt_units(g_box().m_css_offsets.left, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_offsets.right, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_offsets.top, g_text().m_font_metrics, 0_px);
    doc->cvt_units(g_box().m_css_offsets.bottom, g_text().m_font_metrics, 0_px);

    m_z_index = el->get_property<css_length>(_z_index_, false, _auto, offset(m_z_index));
    g_paint().m_content = el->get_property<std::string>(_content_, false, "", goffset(paint, m_content));
    g_text().m_cursor  = el->get_property<std::string>(_cursor_, true, "auto", goffset(text, m_cursor));
    compute_svg_paint(el);

    g_text().m_css_text_indent = el->get_property<css_length>(_text_indent_, true, 0, goffset(text, m_css_text_indent));
    doc->cvt_units(g_text().m_css_text_indent, g_text().m_font_metrics, 0_px);

    g_text().m_list_style_type = static_cast<list_style_type>(
        el->get_property<int>(_list_style_type_, true, list_style_type_disc, goffset(text, m_list_style_type)));
    // a <string> type is inherited together with its string
    {
        const property_value& v = el->get_declared_property(_list_style_type_);
        if(v.is<std::string>())
        {
            g_text().m_list_style_type = list_style_type_string;
            g_paint().m_list_marker     = v.get<std::string>();
        } else if(v.is<css_token_vector>())
        {
            // a name without a @counter-style here is decimal
            g_text().m_list_style_type = list_style_type_decimal;
            g_paint().m_list_marker.clear();
        } else
        {
            g_paint().m_list_marker = g_text().m_list_style_type == list_style_type_string && el->parent() ? el->parent()->css().g_paint().m_list_marker : "";
        }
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

    m_order = el->get_property<int>(_order_, false, 0, offset(m_order));

    compute_background(el, doc);
    compute_mask(el, doc);
    compute_flex(el, doc);
    compute_extra(el, doc);

    // in a turned vertical flow, physical sizes and sides become logical
    m_turned = el->turned_flow_dir();
    if(m_turned)
    {
        rotate_axes(m_turned);
        rotate_sides(g_box().m_css_offsets.top, g_box().m_css_offsets.right, g_box().m_css_offsets.bottom, g_box().m_css_offsets.left, m_turned);
    }

    auto parent = el->parent();
    share_groups(parent ? &parent->css() : nullptr);
}

namespace
{
    // Groups this thread computed recently. Elements with no rules for a group compute identical values, which differ
    // from a default-constructed group (width auto, not 0), so these are what they match.
    template <class T> struct recent_groups
    {
        static constexpr int     count = 8;
        yurba::html::style_group<T> groups[count];
        int                       next = 0;
    };

    template <class T> void share_group(yurba::html::style_group<T>& own, const yurba::html::style_group<T>* parent = nullptr)
    {
        if(parent && own.share_if_same(*parent)) return;
        thread_local recent_groups<T> recent;
        for(const auto& g : recent.groups)
        {
            if(own.share_if_same(g)) return;
        }
        own.settle();
        recent.groups[recent.next] = own;
        recent.next                = (recent.next + 1) % recent_groups<T>::count;
    }

    // The inherited groups are kept longer, found by a few of their values first. The style cache tells parents apart
    // by these groups' addresses (css_properties::parent_value_key): a list item whose text group was a copy of its
    // previous sibling's made every element below it miss the cache. A YouTube list item has more distinct text groups
    // than the eight recent ones, so inserted items computed nearly every element in full.
    uint64_t group_print(const yurba::html::style_text& t)
    {
        uint64_t h   = 1469598103934665603ull;
        auto     mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
        auto     col = [](const yurba::html::web_color& c) {
            return (uint64_t) c.red | (uint64_t) c.green << 8 | (uint64_t) c.blue << 16 | (uint64_t) c.alpha << 24 |
                   (uint64_t) c.is_current_color << 32 | (uint64_t) c.has_dark << 33;
        };
        auto len = [](const yurba::html::css_length& l) {
            uint32_t bits = 0;
            float    v    = l.val();
            static_assert(sizeof(bits) == sizeof(v));
            std::memcpy(&bits, &v, sizeof(bits));
            return (uint64_t) bits | (uint64_t) l.units() << 32;
        };
        mix((uint64_t) t.m_font);
        mix(col(t.m_color));
        mix(len(t.m_font_size));
        mix(len(t.m_css_line_height));
        mix((uint64_t) t.m_visibility | (uint64_t) t.m_white_space << 8 | (uint64_t) t.m_text_align << 16 |
            (uint64_t) (uint32_t) t.m_pointer_events << 24 | (uint64_t) (uint32_t) t.m_user_select << 32);
        mix(t.m_cursor.size() | (uint64_t) t.m_font_family.size() << 16 | (uint64_t) t.m_svg_paint.size() << 32);
        mix(len(t.m_letter_spacing));
        return h;
    }
    uint64_t group_print(const yurba::html::style_ext& g)
    {
        const auto& e   = g.m_extra;
        uint64_t    h   = 1469598103934665603ull;
        auto        mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
        mix((uint64_t) (uint32_t) e.isolation | (uint64_t) (uint32_t) e.will_change << 32);
        mix((uint64_t) (uint32_t) e.transform_style | (uint64_t) (uint32_t) e.backface_visibility << 32);
        mix((uint64_t) (uint32_t) e.transform_box | (uint64_t) (uint32_t) e.unicode_bidi << 32);
        mix((uint64_t) (uint32_t) e.user_drag | (uint64_t) (uint32_t) e.text_align_last << 32);
        mix((uint64_t) (uint32_t) e.font_smoothing | (uint64_t) (uint32_t) e.font_variant_ligatures << 32);
        mix(e.touch_action.size() | (uint64_t) e.quotes.size() << 16 | (uint64_t) e.will_change_text.size() << 32 |
            (uint64_t) e.font_feature_settings.size() << 48);
        return h;
    }

    template <class T> struct kept_groups
    {
        static constexpr int     count = 64;
        yurba::html::style_group<T> groups[count];
        uint64_t                  prints[count] = {};
        int                       next          = 0;
    };

    template <class T> void share_inherited_group(yurba::html::style_group<T>& own, const yurba::html::style_group<T>* parent)
    {
        if(parent && own.share_if_same(*parent)) return;
        if(own.is_initial()) return;
        thread_local kept_groups<T> kept;
        const uint64_t print = group_print(own.get());
        for(int i = 0; i < kept_groups<T>::count; i++)
        {
            if(kept.prints[i] == print && own.share_if_same(kept.groups[i])) return;
        }
        own.settle();
        kept.groups[kept.next] = own;
        kept.prints[kept.next] = print;
        kept.next              = (kept.next + 1) % kept_groups<T>::count;
    }
} // namespace

// after compute: switch to the parent's group (inherited ones) or a recent one wherever the values match
// translate, rotate, scale and transform into m_transform, and the linear 3D part through preserve-3d parents
namespace
{
    // the same tokens, as far as cheaply known (shared blocks)
    bool same_tokens(const yurba::html::css_token_vector& a, const yurba::html::css_token_vector& b)
    {
        if(a.size() != b.size()) return false;
        for(size_t i = 0; i < a.size(); i++)
        {
            if(!a[i].identical(b[i])) return false;
        }
        return true;
    }

    // no unit that depends on the font or the viewport: the computed functions are the same for the same tokens
    bool absolute_units(const yurba::html::css_token_vector& v)
    {
        for(const auto& t : v)
        {
            if(t.type == yurba::html::DIMENSION)
            {
                const std::string u = t.unit();
                const char*       s = u.c_str();
                if(yurba::html::t_strcasecmp(s, "px") && yurba::html::t_strcasecmp(s, "deg") && yurba::html::t_strcasecmp(s, "rad") &&
                   yurba::html::t_strcasecmp(s, "grad") && yurba::html::t_strcasecmp(s, "turn"))
                {
                    return false;
                }
            } else if(t.type == yurba::html::CV_FUNCTION && !absolute_units(t.value.get()))
            {
                return false;
            }
        }
        return true;
    }
} // namespace

void yurba::html::css_properties::compute_transform(const html_tag* el, const document::ptr& doc, const css_properties* prev)
{
    static const css_token_vector none;
    const auto& transform = el->get_property<css_token_vector>(_transform_, false, none, goffset(xform, m_transform_tokens));
    const auto& translate = el->get_property<css_token_vector>(_translate_, false, none, goffset(xform, m_translate_tokens));
    const auto& rotate    = el->get_property<css_token_vector>(_rotate_, false, none, goffset(xform, m_rotate_tokens));
    const auto& scale     = el->get_property<css_token_vector>(_scale_, false, none, goffset(xform, m_scale_tokens));
    // A map's markers keep their transform while a class on the map restyles them all: the element's last values
    // are taken over, without parsing the functions again
    const style_xform* last = prev ? &prev->g_xform() : nullptr;
    const bool reuse = last && same_tokens(last->m_transform_tokens, transform) && same_tokens(last->m_translate_tokens, translate) &&
                       same_tokens(last->m_rotate_tokens, rotate) && same_tokens(last->m_scale_tokens, scale) &&
                       absolute_units(transform) && absolute_units(translate) && absolute_units(rotate) && absolute_units(scale);
    // written only when they differ: the group stays shared
    const auto put = [this](css_token_vector style_xform::* field, const css_token_vector& v) {
        if(!same_tokens(std::as_const(*this).g_xform().*field, v)) g_xform().*field = v;
    };
    put(&style_xform::m_transform_tokens, transform);
    put(&style_xform::m_translate_tokens, translate);
    put(&style_xform::m_rotate_tokens, rotate);
    put(&style_xform::m_scale_tokens, scale);
    // translate * rotate * scale * transform
    css_token_vector all;
    const bool       transform_none = transform.size() == 1 && transform[0].ident() == "none";
    if(!reuse || !last->m_transform.empty())
    {
        all = translate;
        all.insert(all.end(), rotate.begin(), rotate.end());
        all.insert(all.end(), scale.begin(), scale.end());
        if(!transform_none) all.insert(all.end(), transform.begin(), transform.end());
    }
    if(reuse)
    {
        g_xform().m_transform = last->m_transform;
    } else
    {
        g_xform().m_transform.clear();
        if(!all.empty() && parse_transform(all, g_xform().m_transform))
        {
            // read through const: g_text() would copy the text group of a style shared with others
            const font_metrics& fm = std::as_const(*this).g_text().m_font_metrics;
            for(auto& fn : g_xform().m_transform)
            {
                doc->cvt_units(fn.tx, fm, 0_px);
                doc->cvt_units(fn.ty, fm, 0_px);
            }
        }
    }
    // linear 3D part accumulated through preserve-3d parents, for backface-visibility
    {
        float own[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        // translations have none (a map's panes and markers)
        bool  moves_only = true;
        for(const auto& fn : std::as_const(*this).g_xform().m_transform) moves_only = moves_only && fn.kind == css_transform_function::k_translate;
        if(!moves_only) transform_linear_3d(all, own);
        float m3d[9];
        auto  parent = el->parent();
        if(parent && parent->css().g_ext().m_extra.transform_style == 1)
        {
            const float* a = parent->css().g_ext().m_extra.m3d;
            for(int i = 0; i < 3; i++)
            {
                for(int j = 0; j < 3; j++)
                {
                    m3d[i * 3 + j] = a[i * 3] * own[j] + a[i * 3 + 1] * own[3 + j] + a[i * 3 + 2] * own[6 + j];
                }
            }
        } else
        {
            std::copy(own, own + 9, m3d);
        }
        // written only when it differs: the group stays shared
        if(memcmp(m3d, std::as_const(*this).g_ext().m_extra.m3d, sizeof(m3d)) != 0) std::copy(m3d, m3d + 9, g_ext().m_extra.m3d);
    }
}

void yurba::html::css_properties::compute_transform_origin(const html_tag* el, const document::ptr& doc)
{
    // an animation can add a transform (read through const: the groups stay shared)
    const css_properties& self = *this;
    if(!self.g_xform().m_transform.empty() || !self.g_anim().m_animations.empty() || !self.g_anim().m_transitions.empty())
    {
        static const length_vector default_origin = {css_length(50, css_units_percentage),
                                                     css_length(50, css_units_percentage)};
        const length_vector& origin =
            el->get_property<length_vector>(_transform_origin_, false, default_origin, goffset(xform, m_transform_origin));
        // written only when it differs: the group stays shared
        if(!style_same(self.g_xform().m_transform_origin, origin)) g_xform().m_transform_origin = origin;
        if(origin.size() >= 2)
        {
            css_length x = origin[0], y = origin[1];
            doc->cvt_units(x, self.g_text().m_font_metrics, 0_px);
            doc->cvt_units(y, self.g_text().m_font_metrics, 0_px);
            if(!style_same(self.g_xform().m_transform_origin_x, x)) g_xform().m_transform_origin_x = x;
            if(!style_same(self.g_xform().m_transform_origin_y, y)) g_xform().m_transform_origin_y = y;
        }
    }
}

void yurba::html::css_properties::compute_transform_and_z(const html_tag* el, const document::ptr& doc, const css_properties* prev)
{
    compute_transform(el, doc, prev);
    compute_transform_origin(el, doc);
    m_z_index = el->get_property<css_length>(_z_index_, false, css_length::predef_value(0), offset(m_z_index));
}

void yurba::html::css_properties::share_groups(const css_properties* parent)
{
    static const bool off = getenv("YURBA_HTML_NO_STYLE_GROUP_SHARING") != nullptr; // for comparisons
    if(off)
    {
        m_text.settle();
        m_ext.settle();
        m_box.settle();
        m_paint.settle();
        m_grid.settle();
        m_anim.settle();
        m_rare.settle();
        m_xform.settle();
        return;
    }
    share_inherited_group(m_text, parent ? &parent->m_text : nullptr);
    share_inherited_group(m_ext, parent ? &parent->m_ext : nullptr);
    share_group(m_box);
    share_group(m_paint);
    share_group(m_grid);
    share_group(m_anim);
    share_group(m_rare);
    share_group(m_xform);
}

void yurba::html::css_properties::compute_mask(const html_tag* el, const document::ptr& doc)
{
    g_rare().m_mask.m_color = web_color::transparent;
    g_rare().m_mask.m_image = el->get_property<std::vector<image>>(_mask_image_, false, {image()}, goffset(rare, m_mask.m_image));
    if(!has_mask())
    {
        return;
    }
    g_rare().m_mask.m_baseurl = el->get_property<std::string>(_mask_image_baseurl_, false, "", goffset(rare, m_mask.m_baseurl));

    const css_size auto_auto(css_length::predef_value(background_size_auto),
                             css_length::predef_value(background_size_auto));
    g_rare().m_mask.m_position_x = el->get_property<length_vector>(_mask_position_x_, false,
                                                          {css_length(0, css_units_percentage)}, goffset(rare, m_mask.m_position_x));
    g_rare().m_mask.m_position_y = el->get_property<length_vector>(_mask_position_y_, false,
                                                          {css_length(0, css_units_percentage)}, goffset(rare, m_mask.m_position_y));
    g_rare().m_mask.m_size       = el->get_property<size_vector>(_mask_size_, false, {auto_auto}, goffset(rare, m_mask.m_size));
    for(auto& x : g_rare().m_mask.m_position_x)
    {
        doc->cvt_units(x, g_text().m_font_metrics, 0_px);
    }
    for(auto& y : g_rare().m_mask.m_position_y)
    {
        doc->cvt_units(y, g_text().m_font_metrics, 0_px);
    }
    for(auto& size : g_rare().m_mask.m_size)
    {
        doc->cvt_units(size.width, g_text().m_font_metrics, 0_px);
        doc->cvt_units(size.height, g_text().m_font_metrics, 0_px);
    }
    g_rare().m_mask.m_attachment = {background_attachment_scroll};
    g_rare().m_mask.m_repeat =
        el->get_property<int_vector>(_mask_repeat_, false, {background_repeat_repeat}, goffset(rare, m_mask.m_repeat));
    g_rare().m_mask.m_clip = el->get_property<int_vector>(_mask_clip_, false, {background_box_border}, goffset(rare, m_mask.m_clip));
    g_rare().m_mask_composite = el->get_property<int_vector>(_mask_composite_, false, {mask_composite_add}, goffset(rare, m_mask_composite));
    g_rare().m_mask.m_origin =
        el->get_property<int_vector>(_mask_origin_, false, {background_box_border}, goffset(rare, m_mask.m_origin));
    // what they are drawn as: the rest of a value is for scripts, which read it from the cascade
    for(auto& v : g_rare().m_mask.m_repeat) v &= background_repeat_drawn;
    for(auto& v : g_rare().m_mask_composite) v &= mask_composite_drawn;
    for(auto* boxes : {&g_rare().m_mask.m_clip, &g_rare().m_mask.m_origin})
    {
        for(auto& v : *boxes)
        {
            if(v == mask_box_fill) v = background_box_content;
            else if(v >= mask_box_no_clip) v = background_box_border;
        }
    }

    for(auto& image : g_rare().m_mask.m_image)
    {
        if(image.type == image::type_url && !image.url.empty())
        {
            doc->container()->load_image(image.url.c_str(), g_rare().m_mask.m_baseurl.c_str(), true);
        } else if(image.type == image::type_gradient)
        {
            for(auto& item : image.m_gradient.m_colors)
            {
                if(item.length)
                {
                    doc->cvt_units(*item.length, g_text().m_font_metrics, 0_px);
                }
                // the element's own color, as in Chrome (Google's rating stars are currentcolor under a star mask)
                if(!item.is_color_hint && item.color.is_current_color) item.color = g_text().m_color;
            }
        }
    }
}

// not for `color` itself, whose currentcolor is parsed as inherit
yurba::html::web_color yurba::html::css_properties::get_color_property(const html_tag* el, string_id name, bool inherited,
                                                                 web_color default_value, uint_ptr member_offset) const
{
    web_color color = el->get_property<web_color>(name, inherited, default_value, member_offset).for_scheme(g_text().m_dark_scheme);
    if(color.is_current_color)
    {
        color = g_text().m_color;
    }
    return color;
}

namespace yurba::html
{
    static const html::pixel_t font_size_table[8][7] = {
        {9_px, 9_px,  9_px,  9_px,  11_px, 14_px, 18_px},
        {9_px, 9_px,  9_px,  10_px, 12_px, 15_px, 20_px},
        {9_px, 9_px,  9_px,  11_px, 13_px, 17_px, 22_px},
        {9_px, 9_px,  10_px, 12_px, 14_px, 18_px, 24_px},
        {9_px, 9_px,  10_px, 13_px, 16_px, 20_px, 26_px},
        {9_px, 9_px,  11_px, 14_px, 17_px, 21_px, 28_px},
        {9_px, 10_px, 12_px, 15_px, 17_px, 23_px, 30_px},
        {9_px, 10_px, 13_px, 16_px, 18_px, 24_px, 32_px}
    };
} // namespace yurba::html

int yurba::html::font_script_of_lang(const char* lang)
{
    std::string l = lang ? lang : "";
    for(auto& c : l) c = static_cast<char>(c == '_' ? '-' : tolower(static_cast<unsigned char>(c)));
    std::string primary = l.substr(0, l.find('-'));
    auto has = [&](const char* s) { return l.contains(s); };
    if(primary == "ar" || primary == "fa" || primary == "ur" || primary == "ps" || primary == "ckb" || primary == "sd" ||
       primary == "ug" || has("-arab"))
        return font_script_arabic;
    if(primary == "he" || primary == "iw" || primary == "yi") return font_script_hebrew;
    if(primary == "ja") return font_script_japanese;
    if(primary == "ko") return font_script_korean;
    if(primary == "zh" || primary == "yue")
    {
        if(has("hant") || has("-tw") || has("-hk") || has("-mo") || primary == "yue") return font_script_traditional_chinese;
        return font_script_simplified_chinese;
    }
    return font_script_none;
}

void yurba::html::css_properties::compute_font(const html_tag* el, const document::ptr& doc)
{
    css_length sz = el->get_property<css_length>(_font_size_, true, css_length::predef_value(font_size_medium),
                                                 goffset(text, m_font_size));

    pixel_t      parent_sz     = 0_px;
    pixel_t      doc_font_size = doc->container()->get_default_font_size();
    element::ptr el_parent     = el->parent();
    if(el_parent)
    {
        parent_sz = el_parent->css().get_font_size();
    } else
    {
        parent_sz = doc_font_size;
    }

    pixel_t font_size = parent_sz;
    // rem in the root's own font-size uses the initial font size
    if(!el_parent)
    {
        g_text().m_font_size = doc_font_size;
    }

    if(sz.is_predefined())
    {
        int idx_in_table = round_f(doc_font_size.value() - 9);
        if(idx_in_table >= 0 && idx_in_table <= 7)
        {
            if(sz.predef() >= font_size_xx_small && sz.predef() <= font_size_xx_large)
            {
                font_size = font_size_table[idx_in_table][sz.predef()];
            } else if(sz.predef() == font_size_smaller)
            {
                font_size = parent_sz / 1.2_px;
            } else if(sz.predef() == font_size_larger)
            {
                font_size = parent_sz * 1.2_px;
            } else
            {
                font_size = parent_sz;
            }
        } else
        {
            switch(sz.predef())
            {
            case font_size_xx_small:
                font_size = doc_font_size * 3_px / 5_px;
                break;
            case font_size_x_small:
                font_size = doc_font_size * 3_px / 4_px;
                break;
            case font_size_small:
                font_size = doc_font_size * 8_px / 9_px;
                break;
            case font_size_large:
                font_size = doc_font_size * 6_px / 5_px;
                break;
            case font_size_x_large:
                font_size = doc_font_size * 3_px / 2_px;
                break;
            case font_size_xx_large:
                font_size = doc_font_size * 2_px;
                break;
            case font_size_smaller:
                font_size = parent_sz / 1.2_px;
                break;
            case font_size_larger:
                font_size = parent_sz * 1.2_px;
                break;
            default:
                font_size = parent_sz;
                break;
            }
        }
    } else
    {
        if(sz.units() == css_units_percentage)
        {
            font_size = sz.calc_percent(parent_sz);
        } else
        {
            font_metrics fm;
            fm.x_height = fm.font_size = parent_sz;
            font_size                  = doc->to_pixels(sz, fm, parent_sz);
        }
    }

    // sizes relative to the already zoomed parent take only the own zoom
    if(m_zoom != 1 || m_zoom_own != 1)
    {
        if(sz.is_predefined())
        {
            bool relative = sz.predef() == font_size_smaller || sz.predef() == font_size_larger || sz.predef() > font_size_xx_large;
            font_size     = font_size * pixel_t(relative ? m_zoom_own : m_zoom);
        } else if(sz.units() == css_units_percentage || sz.units() == css_units_em || sz.units() == css_units_ex ||
                  sz.units() == css_units_ch)
        {
            font_size = font_size * pixel_t(m_zoom_own);
        }
    }
    g_text().m_font_size = static_cast<float>(font_size);

    g_text().m_font_family = el->get_property<std::string>(_font_family_, true, doc->container()->get_default_font_name(),
                                                  goffset(text, m_font_family));
    g_text().m_font_weight = el->get_property<css_length>(_font_weight_, true, css_length::predef_value(font_weight_normal),
                                                 goffset(text, m_font_weight));
    g_text().m_font_style =
        static_cast<font_style>(el->get_property<int>(_font_style_, true, font_style_normal, goffset(text, m_font_style)));
    bool propagate_decoration =
        !is_one_of(m_display, display_inline_block, display_inline_table, display_inline_flex, display_inline_grid) &&
        m_float == float_none && !is_one_of(m_el_position, element_position_absolute, element_position_fixed);

    g_paint().m_text_decoration_line = el->get_property<int>(_text_decoration_line_, propagate_decoration,
                                                   text_decoration_line_none, goffset(paint, m_text_decoration_line));

    if(propagate_decoration && el->parent())
    {
        g_paint().m_text_decoration_line |= el->parent()->css().get_text_decoration_line();
    }

    if(g_paint().m_text_decoration_line)
    {
        g_paint().m_text_decoration_thickness = el->get_property<css_length>(
            _text_decoration_thickness_, propagate_decoration, css_length::predef_value(text_decoration_thickness_auto),
            goffset(paint, m_text_decoration_thickness));
        // a percentage stays relative to 1em
        if(!g_paint().m_text_decoration_thickness.is_predefined() && g_paint().m_text_decoration_thickness.units() != css_units_percentage)
        {
            doc->cvt_units(g_paint().m_text_decoration_thickness, metrics_for_size(font_size), 0_px);
            g_paint().m_text_decoration_thickness = css_length((float) g_paint().m_text_decoration_thickness.calc_percent(font_size), css_units_px);
        }
        g_paint().m_text_decoration_style = static_cast<text_decoration_style>(
            el->get_property<int>(_text_decoration_style_, propagate_decoration, text_decoration_style_solid,
                                  goffset(paint, m_text_decoration_style)));
        g_paint().m_text_decoration_color = get_color_property(el, _text_decoration_color_, propagate_decoration,
                                                     web_color::current_color, goffset(paint, m_text_decoration_color));
    } else
    {
        g_paint().m_text_decoration_thickness = css_length::predef_value(text_decoration_thickness_auto);
        g_paint().m_text_decoration_color     = web_color::current_color;
    }

    g_text().m_text_emphasis_style =
        el->get_property<std::string>(_text_emphasis_style_, true, "", goffset(text, m_text_emphasis_style));
    g_text().m_text_emphasis_position = el->get_property<int>(_text_emphasis_position_, true, text_emphasis_position_over,
                                                     goffset(text, m_text_emphasis_position));
    g_text().m_text_emphasis_color =
        get_color_property(el, _text_emphasis_color_, true, web_color::current_color, goffset(text, m_text_emphasis_color));

    if(el->parent())
    {
        if(g_text().m_text_emphasis_style.empty() || g_text().m_text_emphasis_style == "initial" || g_text().m_text_emphasis_style == "unset")
        {
            g_text().m_text_emphasis_style = el->parent()->css().get_text_emphasis_style();
        }
        if(g_text().m_text_emphasis_color == web_color::current_color)
        {
            g_text().m_text_emphasis_color = el->parent()->css().get_text_emphasis_color();
        }
        g_text().m_text_emphasis_position |= el->parent()->css().get_text_emphasis_position();
    }

    if(g_text().m_font_weight.is_predefined())
    {
        // the root inherits the initial weight
        const int inherited = el->parent() ? static_cast<int>(el->parent()->css().g_text().m_font_weight.val()) : 400;
        switch(g_text().m_font_weight.predef())
        {
        case font_weight_bold:
            g_text().m_font_weight = 700;
            break;
        case font_weight_bolder:
            if(inherited < 400) g_text().m_font_weight = 400;
            else if(inherited < 600) g_text().m_font_weight = 700;
            else g_text().m_font_weight = 900;
            break;
        case font_weight_lighter:
            if(inherited < 600) g_text().m_font_weight = 100;
            else if(inherited < 800) g_text().m_font_weight = 400;
            else g_text().m_font_weight = 700;
            break;
        default:
            g_text().m_font_weight = 400;
            break;
        }
    }

    // computed as px so children inherit px
    g_text().m_letter_spacing =
        el->get_property<css_length>(_letter_spacing_, true, css_length(0, css_units_px), goffset(text, m_letter_spacing));
    if(g_text().m_letter_spacing.is_predefined())
    {
        g_text().m_letter_spacing = css_length(0, css_units_px);
    } else
    {
        doc->cvt_units(g_text().m_letter_spacing, metrics_for_size(font_size), 0_px);
        g_text().m_letter_spacing = css_length(static_cast<float>(g_text().m_letter_spacing.calc_percent(font_size).value()), css_units_px);
    }

    g_text().m_word_spacing = el->get_property<css_length>(_word_spacing_, true, css_length(0, css_units_px), goffset(text, m_word_spacing));
    if(g_text().m_word_spacing.is_predefined())
    {
        g_text().m_word_spacing = css_length(0, css_units_px);
    } else
    {
        doc->cvt_units(g_text().m_word_spacing, metrics_for_size(font_size), 0_px);
        g_text().m_word_spacing = css_length(static_cast<float>(g_text().m_word_spacing.calc_percent(font_size).value()), css_units_px);
    }

    g_paint().m_outline_width = el->get_property<css_length>(_outline_width_, false, css_length(border_width_medium_value, css_units_px),
        goffset(paint, m_outline_width));
    snap_border_width(g_paint().m_outline_width, doc);
    g_paint().m_outline_offset = el->get_property<css_length>(_outline_offset_, false, css_length(0, css_units_px), goffset(paint, m_outline_offset));
    doc->cvt_units(g_paint().m_outline_offset, metrics_for_size(font_size), 0_px);
    g_paint().m_outline_offset = css_length(
        static_cast<float>(snap_to_device(g_paint().m_outline_offset.calc_percent(font_size).value(), doc)), css_units_px);

    {
        css_length count = el->get_property<css_length>(_column_count_, false, css_length::predef_value(0), goffset(rare, m_column_count_value));
        g_rare().m_column_count_value = count;
        g_rare().m_column_count       = count.is_predefined() ? 0 : std::max(1, (int) std::min(1000.0f, count.val()));
        g_rare().m_column_width       = el->get_property<css_length>(_column_width_, false, css_length::predef_value(0), goffset(rare, m_column_width));
        font_metrics fm      = metrics_for_size(font_size);
        doc->cvt_units(g_rare().m_column_width, fm, 0_px);
        g_rare().m_column_fill  = el->get_property<int>(_column_fill_, false, column_fill_balance, goffset(rare, m_column_fill));
        g_rare().m_column_span  = el->get_property<int>(_column_span_, false, column_span_none, goffset(rare, m_column_span));
        g_rare().m_break_inside = el->get_property<int>(_break_inside_, false, break_inside_auto, goffset(rare, m_break_inside));
        g_rare().m_break_before = el->get_property<int>(_break_before_, false, break_between_auto, goffset(rare, m_break_before));
        g_rare().m_break_after  = el->get_property<int>(_break_after_, false, break_between_auto, goffset(rare, m_break_after));
        g_rare().m_column_rule_style = el->get_property<int>(_column_rule_style_, false, border_style_none, goffset(rare, m_column_rule_style));
        g_rare().m_column_rule_color = el->get_property<web_color>(_column_rule_color_, false, web_color::current_color, goffset(rare, m_column_rule_color)).for_scheme(g_text().m_dark_scheme);
        g_rare().m_column_rule_width = el->get_property<css_length>(_column_rule_width_, false, css_length(border_width_medium_value, css_units_px),
            goffset(rare, m_column_rule_width));
        snap_border_width(g_rare().m_column_rule_width, doc);
        if(is_multicol())
        {
            css_length gap = el->get_property<css_length>(_column_gap_, false, css_length::predef_value(0), offset(m_column_gap));
            if(gap.is_predefined()) gap = css_length(1, css_units_em);
            doc->cvt_units(gap, fm, 0_px);
            g_rare().m_multicol_gap = gap;
        }
    }

    g_text().m_font_variation_settings =
        el->get_property<std::string>(_font_variation_settings_, true, "", goffset(text, m_font_variation_settings));

    {
        const char* lang = el->get_attr("lang");
        if(!lang) lang = el->get_attr("xml:lang");
        if(lang) g_text().m_lang_script = font_script_of_lang(lang);
        else if(auto p = el->parent()) g_text().m_lang_script = p->css().get_lang_script();
        else g_text().m_lang_script = font_script_none;
    }
    compute_font_extra(el, doc);
    g_text().m_font = doc->get_font(font_descr(), &g_text().m_font_metrics);
}

bool yurba::html::css_properties::refresh_font(document* doc)
{
    font_metrics fm;
    uint_ptr     font = doc->get_font(font_descr(), &fm);
    if(font == g_text().m_font) return false;
    g_text().m_font         = font;
    g_text().m_font_metrics = fm;
    if(g_text().m_line_height.css_value.is_predefined()) g_text().m_line_height.computed_value = fm.height;
    return true;
}

yurba::html::font_description yurba::html::css_properties::font_descr() const
{
    font_description descr;
    descr.family               = g_text().m_font_family;
    descr.script               = g_text().m_lang_script;
    descr.size                 = get_font_size().value();
    descr.style                = g_text().m_font_style;
    descr.weight               = static_cast<int>(g_text().m_font_weight.val());
    descr.decoration_line      = g_paint().m_text_decoration_line & ~text_decoration_line_blink;
    descr.decoration_thickness = g_paint().m_text_decoration_thickness;
    descr.decoration_style     = g_paint().m_text_decoration_style;
    descr.decoration_color     = g_paint().m_text_decoration_color;
    descr.emphasis_style       = g_text().m_text_emphasis_style;
    descr.emphasis_color       = g_text().m_text_emphasis_color;
    descr.emphasis_position    = g_text().m_text_emphasis_position;
    descr.letter_spacing       = g_text().m_letter_spacing.val();
    descr.word_spacing         = g_text().m_word_spacing.val();
    descr.variation_settings   = g_text().m_font_variation_settings;
    descr.features             = g_ext().m_extra.font_features;
    {
        static const float widths[] = {50, 62.5f, 75, 87.5f, 100, 112.5f, 125, 150, 200};
        float              best     = 1e9f;
        for(int i = 0; i < 9; i++)
        {
            float d = std::abs(g_ext().m_extra.font_stretch - widths[i]);
            if(d < best)
            {
                best          = d;
                descr.stretch = i + 1;
            }
        }
    }
    descr.synthesis            = (g_ext().m_extra.font_synthesis_weight == 0 ? 1 : 0) | (g_ext().m_extra.font_synthesis_style == 0 ? 2 : 0);
    if(!g_ext().m_extra.text_underline_offset.is_predefined()) descr.underline_offset = g_ext().m_extra.text_underline_offset.val();
    descr.underline_under      = (g_ext().m_extra.text_underline_position & 1) != 0;
    return descr;
}

void yurba::html::css_properties::compute_background(const html_tag* el, const document::ptr& doc)
{
    g_paint().m_bg.m_color = get_color_property(el, _background_color_, false, web_color::transparent, goffset(paint, m_bg.m_color));

    const css_size auto_auto(css_length::predef_value(background_size_auto),
                             css_length::predef_value(background_size_auto));
    g_paint().m_bg.m_position_x = el->get_property<length_vector>(
        _background_position_x_, false, {css_length(0, css_units_percentage)}, goffset(paint, m_bg.m_position_x));
    g_paint().m_bg.m_position_y = el->get_property<length_vector>(
        _background_position_y_, false, {css_length(0, css_units_percentage)}, goffset(paint, m_bg.m_position_y));
    g_paint().m_bg.m_size = el->get_property<size_vector>(_background_size_, false, {auto_auto}, goffset(paint, m_bg.m_size));

    for(auto& x : g_paint().m_bg.m_position_x)
    {
        doc->cvt_units(x, g_text().m_font_metrics, 0_px);
    }
    for(auto& y : g_paint().m_bg.m_position_y)
    {
        doc->cvt_units(y, g_text().m_font_metrics, 0_px);
    }
    for(auto& size : g_paint().m_bg.m_size)
    {
        doc->cvt_units(size.width, g_text().m_font_metrics, 0_px);
        doc->cvt_units(size.height, g_text().m_font_metrics, 0_px);
    }

    g_paint().m_bg.m_attachment = el->get_property<int_vector>(_background_attachment_, false, {background_attachment_scroll},
                                                     goffset(paint, m_bg.m_attachment));
    g_paint().m_bg.m_repeat =
        el->get_property<int_vector>(_background_repeat_, false, {background_repeat_repeat}, goffset(paint, m_bg.m_repeat));
    for(auto& v : g_paint().m_bg.m_repeat) v &= background_repeat_drawn;
    g_paint().m_bg.m_clip = el->get_property<int_vector>(_background_clip_, false, {background_box_border}, goffset(paint, m_bg.m_clip));
    g_paint().m_bg.m_origin =
        el->get_property<int_vector>(_background_origin_, false, {background_box_padding}, goffset(paint, m_bg.m_origin));

    g_paint().m_bg.m_image   = el->get_property<std::vector<image>>(_background_image_, false, {image()}, goffset(paint, m_bg.m_image));
    g_paint().m_bg.m_baseurl = el->get_property<std::string>(_background_image_baseurl_, false, "", goffset(paint, m_bg.m_baseurl));

    for(auto& image : g_paint().m_bg.m_image)
    {
        switch(image.type)
        {

        case image::type_none:
            break;
        case image::type_url:
            if(!image.url.empty())
            {
                doc->container()->load_image(image.url.c_str(), g_paint().m_bg.m_baseurl.c_str(), true);
            }
            break;
        case image::type_gradient:
            for(auto& item : image.m_gradient.m_colors)
            {
                if(item.length)
                {
                    doc->cvt_units(*item.length, g_text().m_font_metrics, 0_px);
                }
                // the element's own color, as in Chrome (Google's rating stars are currentcolor under a star mask)
                if(!item.is_color_hint && item.color.is_current_color) item.color = g_text().m_color;
            }
            break;
        }
    }
}

namespace
{
    // Writes a group's field only when the value differs: a write copies a shared group (style_group::w), and
    // share_groups drops the copy again when it ends up the same. compute_flex wrote justify-items and justify-self
    // of every element, so each restyle made and freed a ~250-byte grid group per element (on Reddit the busiest
    // allocation of that size, and with the freed ones between live render items, half-empty heap pages).
    template <class T, class V, class X> void set_group(yurba::html::style_group<T>& group, V T::*member, X&& value)
    {
        if(yurba::html::style_same(group.get().*member, static_cast<const V&>(value))) return;
        group.w().*member = std::forward<X>(value);
    }
}

void yurba::html::css_properties::compute_flex(const html_tag* el, const document::ptr& doc)
{
    bool is_grid = m_display == display_grid || m_display == display_inline_grid;
    // on any element, since getComputedStyle reports them there too
    m_flex_direction = static_cast<flex_direction>(
        el->get_property<int>(_flex_direction_, false, flex_direction_row, offset(m_flex_direction)));
    m_flex_wrap =
        static_cast<flex_wrap>(el->get_property<int>(_flex_wrap_, false, flex_wrap_nowrap, offset(m_flex_wrap)));

    int justify_content    = el->get_property<int>(_justify_content_, false,
                                                   is_grid ? flex_justify_content_normal : flex_justify_content_flex_start,
                                                   offset(m_flex_justify_content));
    m_justify_content_safe = (justify_content & content_position_safe) != 0;
    m_flex_justify_content = static_cast<flex_justify_content>(justify_content & ~content_position_safe);
    m_flex_align_items     = static_cast<flex_align_items>(
        el->get_property<int>(_align_items_, false, flex_align_items_normal, offset(m_flex_align_items)));
    int align_content    = el->get_property<int>(_align_content_, false, flex_align_content_stretch, offset(m_flex_align_content));
    m_align_content_safe = (align_content & content_position_safe) != 0;
    m_flex_align_content = static_cast<flex_align_content>(align_content & ~content_position_safe);
    if(m_display == display_flex || m_display == display_inline_flex || is_grid)
    {
        // -webkit-box-direction/pack/align replace flex-*, justify-content and align-items
        if(m_legacy_box)
        {
            int dir   = el->get_property<int>(__webkit_box_direction_, true, 0, goffset(text, m_box_direction));
            int pack  = el->get_property<int>(__webkit_box_pack_, false, 0, offset(m_box_pack));
            int align = el->get_property<int>(__webkit_box_align_, false, 0, offset(m_box_align));
            g_text().m_box_direction = dir;
            m_box_pack      = pack;
            m_box_align     = align;
            m_flex_direction = dir == 1 ? flex_direction_row_reverse : flex_direction_row;
            m_flex_wrap      = flex_wrap_nowrap;
            static const flex_justify_content packs[] = {flex_justify_content_flex_start, flex_justify_content_flex_end,
                                                         flex_justify_content_center, flex_justify_content_space_between};
            static const flex_align_items aligns[] = {flex_align_items_stretch, flex_align_items_flex_start,
                                                      flex_align_items_flex_end, flex_align_items_center,
                                                      flex_align_items_baseline};
            m_flex_justify_content = packs[std::clamp(pack, 0, 3)];
            m_flex_align_items     = aligns[std::clamp(align, 0, 4)];
        }

        m_row_gap    = el->get_property<css_length>(_row_gap_, false, css_length::predef_value(0), offset(m_row_gap));
        m_column_gap = el->get_property<css_length>(_column_gap_, false, css_length::predef_value(0), offset(m_column_gap));
        // a subgrid with normal gaps takes its parent's
        m_row_gap_normal    = m_row_gap.is_predefined();
        m_column_gap_normal = m_column_gap.is_predefined();
        if(m_row_gap.is_predefined()) m_row_gap = 0;
        if(m_column_gap.is_predefined()) m_column_gap = 0;
        doc->cvt_units(m_row_gap, g_text().m_font_metrics, 0_px);
        doc->cvt_units(m_column_gap, g_text().m_font_metrics, 0_px);
    }
    if(is_grid)
    {
        static const css_token_vector empty;
        set_group(m_grid, &style_grid::m_grid_template_columns, el->get_property<css_token_vector>(_grid_template_columns_, false, empty,
                                                                     goffset(grid, m_grid_template_columns)));
        set_group(m_grid, &style_grid::m_grid_template_rows, el->get_property<css_token_vector>(_grid_template_rows_, false, empty, goffset(grid, m_grid_template_rows)));
        set_group(m_grid, &style_grid::m_grid_template_areas, el->get_property<css_token_vector>(_grid_template_areas_, false, empty, goffset(grid, m_grid_template_areas)));
        // inherit from a non-grid parent takes its declared value, since its computed one isn't kept
        auto declared_inherit = [&](string_id id, css_token_vector style_grid::*member) {
            if(!(m_grid.get().*member).empty() || !el->cascaded_property(id).is<inherit>()) return;
            for(auto p = el->parent(); p; p = p->parent())
            {
                auto tag = dynamic_cast<const html_tag*>(p.get());
                if(!tag) break;
                const auto& d = tag->cascaded_property(id);
                if(d.is<css_token_vector>())
                {
                    set_group(m_grid, member, d.get<css_token_vector>());
                    break;
                }
                if(!d.is<inherit>()) break;
            }
        };
        declared_inherit(_grid_template_columns_, &style_grid::m_grid_template_columns);
        declared_inherit(_grid_template_rows_, &style_grid::m_grid_template_rows);
        declared_inherit(_grid_template_areas_, &style_grid::m_grid_template_areas);
        set_group(m_grid, &style_grid::m_grid_auto_columns, el->get_property<css_token_vector>(_grid_auto_columns_, false, empty, goffset(grid, m_grid_auto_columns)));
        set_group(m_grid, &style_grid::m_grid_auto_rows, el->get_property<css_token_vector>(_grid_auto_rows_, false, empty, goffset(grid, m_grid_auto_rows)));
        set_group(m_grid, &style_grid::m_grid_auto_flow, el->get_property<int>(_grid_auto_flow_, false, grid_auto_flow_row, goffset(grid, m_grid_auto_flow)));
    }
    // block containers also use this to align block-level children
    set_group(m_grid, &style_grid::m_justify_items, static_cast<flex_align_items>(
        el->get_property<int>(_justify_items_, false, flex_align_items_normal, goffset(grid, m_justify_items))));
    set_group(m_grid, &style_grid::m_justify_self, static_cast<flex_align_items>(
        el->get_property<int>(_justify_self_, false, flex_align_items_auto, goffset(grid, m_justify_self))));
    m_flex_align_self = static_cast<flex_align_items>(
        el->get_property<int>(_align_self_, false, flex_align_items_auto, offset(m_flex_align_self)));
    auto parent = el->parent();
    while(parent && parent->css().m_display == display_contents) parent = parent->parent();
    bool parent_is_grid =
        parent && (parent->css().m_display == display_grid || parent->css().m_display == display_inline_grid);
    if(parent_is_grid)
    {
        static const css_token_vector empty;
        set_group(m_grid, &style_grid::m_grid_row_start, el->get_property<css_token_vector>(_grid_row_start_, false, empty, goffset(grid, m_grid_row_start)));
        set_group(m_grid, &style_grid::m_grid_row_end, el->get_property<css_token_vector>(_grid_row_end_, false, empty, goffset(grid, m_grid_row_end)));
        set_group(m_grid, &style_grid::m_grid_column_start, el->get_property<css_token_vector>(_grid_column_start_, false, empty, goffset(grid, m_grid_column_start)));
        set_group(m_grid, &style_grid::m_grid_column_end, el->get_property<css_token_vector>(_grid_column_end_, false, empty, goffset(grid, m_grid_column_end)));
    }
    m_flex_grow   = el->get_property<float>(_flex_grow_, false, 0, offset(m_flex_grow));
    m_flex_shrink = el->get_property<float>(_flex_shrink_, false, 1, offset(m_flex_shrink));
    m_flex_basis  = el->get_property<css_length>(_flex_basis_, false, css_length::predef_value(flex_basis_auto),
                                                 offset(m_flex_basis));
    if(!m_flex_basis.is_predefined() && m_flex_basis.units() == css_units_none &&
       pixel_t(m_flex_basis.val()) != 0_px)
    {
        m_flex_basis.predef(flex_basis_auto);
    }
    doc->cvt_units(m_flex_basis, g_text().m_font_metrics, 0_px);
    if(parent && (parent->css().m_display == display_flex || parent->css().m_display == display_inline_flex ||
                  parent_is_grid))
    {
        // -webkit-box-flex sets both grow and shrink
        if(parent->css().m_legacy_box && !parent_is_grid)
        {
            m_flex_grow   = el->get_property<float>(__webkit_box_flex_, false, 0.0f, offset(m_flex_grow));
            m_flex_shrink = m_flex_grow;
            m_flex_basis  = css_length::predef_value(flex_basis_auto);
            m_order       = el->get_property<int>(__webkit_box_ordinal_group_, false, 1, offset(m_order));
        }
        if(m_display == display_inline || m_display == display_inline_block)
        {
            m_display = display_block;
        } else if(m_display == display_inline_table)
        {
            m_display = display_table;
        } else if(m_display == display_inline_flex)
        {
            m_display = display_flex;
        } else if(m_display == display_inline_grid)
        {
            m_display = display_grid;
        }
    }
}

bool yurba::html::parse_box_shadows(const css_token_vector& tokens, document_container* container,
                                 std::vector<css_box_shadow>& out)
{
    out.clear();
    if(tokens.size() == 1 && tokens[0].ident() == "none")
    {
        return true;
    }
    css_box_shadow shadow;
    int            lengths   = 0;
    bool           has_color = false;
    auto           finish    = [&]() {
        if(lengths < 2) return false;
        out.push_back(shadow);
        shadow    = css_box_shadow();
        lengths   = 0;
        has_color = false;
        return true;
    };
    for(const auto& tok : tokens)
    {
        if(tok.type == COMMA)
        {
            if(!finish()) return false;
            continue;
        }
        if(tok.ident() == "inset")
        {
            if(shadow.inset) return false;
            shadow.inset = true;
            continue;
        }
        css_length len;
        if(lengths < 4 && len.from_token(tok, f_length))
        {
            css_length* dst[] = {&shadow.x, &shadow.y, &shadow.blur, &shadow.spread};
            if(lengths == 2 && len.val() < 0) return false; // negative blur
            *dst[lengths++] = len;
            continue;
        }
        web_color color;
        if(!has_color && parse_color(tok, color, container))
        {
            shadow.color = color;
            has_color    = true;
            continue;
        }
        return false;
    }
    return finish();
}

bool yurba::html::parse_text_shadows(const css_token_vector& tokens, document_container* container,
                                   std::vector<css_text_shadow>& out)
{
    out.clear();
    if(tokens.size() == 1 && tokens[0].ident() == "none")
    {
        return true;
    }
    css_text_shadow shadow;
    int             lengths   = 0;
    bool            has_color = false;
    auto            finish    = [&]() {
        if(lengths < 2) return false;
        out.push_back(shadow);
        shadow    = css_text_shadow();
        lengths   = 0;
        has_color = false;
        return true;
    };
    for(const auto& tok : tokens)
    {
        if(tok.type == COMMA)
        {
            if(!finish()) return false;
            continue;
        }
        css_length len;
        if(lengths < 3 && len.from_token(tok, f_length))
        {
            css_length* dst[] = {&shadow.x, &shadow.y, &shadow.blur};
            if(lengths == 2 && len.val() < 0) return false; // negative blur
            *dst[lengths++] = len;
            continue;
        }
        web_color color;
        if(!has_color && parse_color(tok, color, container))
        {
            shadow.color = color;
            has_color    = true;
            continue;
        }
        return false;
    }
    return finish();
}

static bool get_idents(const yurba::html::css_token_vector& tokens, std::vector<std::string>& idents)
{
    idents.clear();
    for(const auto& tok : tokens)
    {
        if(tok.type == yurba::html::WHITESPACE)
        {
            continue;
        }
        if(tok.type != yurba::html::IDENT)
        {
            return false;
        }
        idents.push_back(tok.ident());
    }
    return !idents.empty();
}

bool yurba::html::parse_scroll_snap_type(const css_token_vector& tokens, int& value)
{
    std::vector<std::string> idents;
    if(!get_idents(tokens, idents))
    {
        return false;
    }
    value = 0;
    if(idents.size() == 1 && idents[0] == "none")
    {
        return true;
    }
    int  axes      = 0;
    bool strictness = false;
    for(const auto& id : idents)
    {
        if(id == "x" || id == "inline" || id == "y" || id == "block" || id == "both")
        {
            if(axes != 0)
            {
                return false;
            }
            axes = id == "x" || id == "inline" ? scroll_snap_x : id == "y" || id == "block" ? scroll_snap_y
                                                                                          : scroll_snap_x | scroll_snap_y;
        } else if(id == "mandatory" || id == "proximity")
        {
            if(strictness)
            {
                return false;
            }
            strictness = true;
            if(id == "mandatory")
            {
                value |= scroll_snap_mandatory;
            }
        } else
        {
            return false;
        }
    }
    if(axes == 0)
    {
        return false;
    }
    value |= axes;
    return true;
}

bool yurba::html::parse_scroll_snap_align(const css_token_vector& tokens, int& value)
{
    std::vector<std::string> idents;
    if(!get_idents(tokens, idents) || idents.size() > 2)
    {
        return false;
    }
    auto align_value = [](const std::string& id, int& v) {
        if(id == "none") v = 0;
        else if(id == "start") v = 1;
        else if(id == "end") v = 2;
        else if(id == "center") v = 3;
        else return false;
        return true;
    };
    int block = 0, inl = 0;
    if(!align_value(idents[0], block))
    {
        return false;
    }
    if(idents.size() == 2 && !align_value(idents[1], inl))
    {
        return false;
    }
    if(idents.size() == 1)
    {
        inl = block;
    }
    value = block | (inl << 2);
    return true;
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
    const double d   = std::abs(px) * (dpr > 0 ? dpr : 1);
    const double s   = d > 0 && d < 1 ? 1 : std::floor(d + 1e-6);
    return std::copysign(s / (dpr > 0 ? dpr : 1), px);
}

std::vector<std::tuple<std::string, std::string>> yurba::html::css_properties::dump_get_attrs()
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
    ret.emplace_back("list_style_position",
                     css_values(list_style_position_strings).value_by_index(g_text().m_list_style_position));
    ret.emplace_back("border_spacing_x", g_text().m_css_border_spacing_x.to_string());
    ret.emplace_back("border_spacing_y", g_text().m_css_border_spacing_y.to_string());

    return ret;
}

void yurba::html::css_properties::compute_extra(const html_tag* el, const document::ptr& doc)
{
    css_extra&       x      = g_ext().m_extra;
    css_extra        defaults;
    // offset within css_properties, so get_property can read the parent's value
#define EXTRA(member) (goffset(ext, m_extra) + offsetof(yurba::html::css_extra, member))
    x.resize          = el->get_property<int>(_resize_, false, 0, EXTRA(resize));
    x.scroll_behavior = el->get_property<int>(_scroll_behavior_, false, 0, EXTRA(scroll_behavior));
    x.isolation       = el->get_property<int>(_isolation_, false, isolation_auto, EXTRA(isolation));
    {
        // stored as "flags:list"
        x.will_change_text = el->get_property<std::string>(_will_change_, false, defaults.will_change_text, EXTRA(will_change_text));
        x.will_change      = !x.will_change_text.contains(':') ? 0 : atoi(x.will_change_text.c_str());
    }
    x.backface_visibility = el->get_property<int>(_backface_visibility_, false, backface_visible, EXTRA(backface_visibility));
    {
        // back-facing when the normal's z (inverse transpose: cofactor / determinant) is negative
        const float* m   = x.m3d;
        const float  cof = m[0] * m[4] - m[1] * m[3];
        const float  det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
        x.backface_skip  = x.backface_visibility == backface_hidden && det != 0 && cof / det < 0;
    }
    x.transform_style     = el->get_property<int>(_transform_style_, false, 0, EXTRA(transform_style));
    x.perspective         = el->get_property<css_length>(_perspective_, false, css_length::predef_value(0), EXTRA(perspective));
    if(!x.perspective.is_predefined()) doc->cvt_units(x.perspective, g_text().m_font_metrics, 0_px);
    x.perspective_origin = el->get_property<length_vector>(_perspective_origin_, false, length_vector(), EXTRA(perspective_origin));
    for(auto& l : x.perspective_origin) doc->cvt_units(l, g_text().m_font_metrics, 0_px);
    x.transform_box    = el->get_property<int>(_transform_box_, false, transform_box_view, EXTRA(transform_box));
    x.overscroll_x     = el->get_property<int>(_overscroll_behavior_x_, false, overscroll_auto, EXTRA(overscroll_x));
    x.overscroll_y     = el->get_property<int>(_overscroll_behavior_y_, false, overscroll_auto, EXTRA(overscroll_y));
    x.unicode_bidi     = el->get_property<int>(_unicode_bidi_, false, 0, EXTRA(unicode_bidi));
    x.scroll_snap_stop = el->get_property<int>(_scroll_snap_stop_, false, 0, EXTRA(scroll_snap_stop));
    x.box_decoration_break = el->get_property<int>(_box_decoration_break_, false, 0, EXTRA(box_decoration_break));
    x.user_drag        = el->get_property<int>(__webkit_user_drag_, false, 0, EXTRA(user_drag));
    x.touch_action     = el->get_property<std::string>(_touch_action_, false, defaults.touch_action, EXTRA(touch_action));
    static const string_id margins[]  = {_scroll_margin_top_, _scroll_margin_right_, _scroll_margin_bottom_, _scroll_margin_left_};
    static const string_id paddings[] = {_scroll_padding_top_, _scroll_padding_right_, _scroll_padding_bottom_, _scroll_padding_left_};
    for(int i = 0; i < 4; i++)
    {
        x.scroll_margin[i] = el->get_property<css_length>(margins[i], false, css_length(0, css_units_px),
                                                          EXTRA(scroll_margin) + i * sizeof(css_length));
        doc->cvt_units(x.scroll_margin[i], g_text().m_font_metrics, 0_px);
        x.scroll_padding[i] = el->get_property<css_length>(paddings[i], false, css_length::predef_value(0),
                                                           EXTRA(scroll_padding) + i * sizeof(css_length));
        if(!x.scroll_padding[i].is_predefined()) doc->cvt_units(x.scroll_padding[i], g_text().m_font_metrics, 0_px);
    }
    x.text_align_last = el->get_property<int>(_text_align_last_, true, 0, EXTRA(text_align_last));
    x.skip_ink          = el->get_property<int>(_text_decoration_skip_ink_, true, 0, EXTRA(skip_ink));
    x.text_rendering    = el->get_property<int>(_text_rendering_, true, 0, EXTRA(text_rendering));
    x.text_size_adjust  = el->get_property<std::string>(_text_size_adjust_, true, defaults.text_size_adjust, EXTRA(text_size_adjust));
    x.tap_highlight     = el->get_property<web_color>(__webkit_tap_highlight_color_, true, defaults.tap_highlight, EXTRA(tap_highlight));
    x.font_smoothing    = el->get_property<int>(__webkit_font_smoothing_, true, 0, EXTRA(font_smoothing));
    x.caret_color       = el->get_property<web_color>(_caret_color_, true, web_color::current_color, EXTRA(caret_color)).for_scheme(g_text().m_dark_scheme);
    x.quotes            = el->get_property<std::string>(_quotes_, true, defaults.quotes, EXTRA(quotes));
    x.forced_color_adjust = el->get_property<int>(_forced_color_adjust_, true, 0, EXTRA(forced_color_adjust));
    x.speak             = el->get_property<int>(_speak_, true, 1, EXTRA(speak));
    x.interpolate_size  = el->get_property<int>(_interpolate_size_, true, 0, EXTRA(interpolate_size));

    if(m_vertical_align == va_length && m_va_shift.units() != css_units_percentage) doc->cvt_units(m_va_shift, g_text().m_font_metrics, 0_px);
    // tabs are drawn as spaces, so a length becomes a space count
    if(g_text().m_tab_size.units() != css_units_none && !g_text().m_tab_size.is_predefined())
    {
        css_length len = g_text().m_tab_size;
        doc->cvt_units(len, g_text().m_font_metrics, 0_px);
        pixel_t space = g_text().m_font ? doc->container()->text_width(" ", g_text().m_font) : pixel_t(get_font_size().value() / 4);
        float   n     = space > 0_px ? std::round((float) len.val() / (float) space) : 0.0f;
        g_text().m_tab_size    = css_length(std::max(0.0f, n), css_units_none);
    }
#undef EXTRA
}

void yurba::html::css_properties::compute_font_extra(const html_tag* el, const document::ptr& doc)
{
    css_extra& x = g_ext().m_extra;
    css_extra  defaults;
#define EXTRA(member) (goffset(ext, m_extra) + offsetof(yurba::html::css_extra, member))
    x.text_underline_offset =
        el->get_property<css_length>(_text_underline_offset_, true, css_length::predef_value(0), EXTRA(text_underline_offset));
    if(!x.text_underline_offset.is_predefined())
    {
        // a percentage is of 1em; inherited as px
        doc->cvt_units(x.text_underline_offset, metrics_for_size(get_font_size()), 0_px);
        x.text_underline_offset = css_length((float) x.text_underline_offset.calc_percent(get_font_size()), css_units_px);
    }
    x.text_underline_position = el->get_property<int>(_text_underline_position_, true, 0, EXTRA(text_underline_position));
    x.font_feature_settings   = el->get_property<std::string>(_font_feature_settings_, true, "", EXTRA(font_feature_settings));
    x.font_variant_ligatures  = el->get_property<int>(_font_variant_ligatures_, true, 0, EXTRA(font_variant_ligatures));
    x.font_variant_numeric    = el->get_property<int>(_font_variant_numeric_, true, 0, EXTRA(font_variant_numeric));
    x.font_variant_east_asian = el->get_property<int>(_font_variant_east_asian_, true, 0, EXTRA(font_variant_east_asian));
    x.font_variant_caps       = el->get_property<int>(_font_variant_caps_, true, 0, EXTRA(font_variant_caps));
    x.font_variant_position   = el->get_property<int>(_font_variant_position_, true, 0, EXTRA(font_variant_position));
    x.font_variant_emoji      = el->get_property<int>(_font_variant_emoji_, true, 0, EXTRA(font_variant_emoji));
    x.font_variant_alternates =
        el->get_property<std::string>(_font_variant_alternates_, true, defaults.font_variant_alternates, EXTRA(font_variant_alternates));
    x.font_kerning            = el->get_property<int>(_font_kerning_, true, 0, EXTRA(font_kerning));
    x.font_optical_sizing     = el->get_property<int>(_font_optical_sizing_, true, 0, EXTRA(font_optical_sizing));
    x.font_synthesis_weight   = el->get_property<int>(_font_synthesis_weight_, true, 0, EXTRA(font_synthesis_weight));
    x.font_synthesis_style    = el->get_property<int>(_font_synthesis_style_, true, 0, EXTRA(font_synthesis_style));
    x.font_synthesis_small_caps = el->get_property<int>(_font_synthesis_small_caps_, true, 0, EXTRA(font_synthesis_small_caps));
    x.font_stretch            = el->get_property<float>(_font_stretch_, true, 100.0f, EXTRA(font_stretch));
    x.text_rendering          = el->get_property<int>(_text_rendering_, true, 0, EXTRA(text_rendering));
#undef EXTRA

    // css-fonts-4 feature precedence: properties first, then font-feature-settings
    std::map<std::string, int> f;
    // letter spacing turns off optional ligatures
    if(g_text().m_letter_spacing.val() != 0)
    {
        f["liga"] = f["clig"] = f["dlig"] = f["hlig"] = 0;
    }
    // optimizeSpeed: matches Chrome
    if(x.text_rendering == 1)
    {
        f["kern"] = 0;
        f["liga"] = f["clig"] = 0;
    }
    if(x.font_kerning == 2) f["kern"] = 0;
    if(x.font_kerning == 1) f["kern"] = 1;
    const int lig = x.font_variant_ligatures;
    if(lig == 256)
    {
        f["liga"] = f["clig"] = f["dlig"] = f["hlig"] = f["calt"] = 0;
    } else
    {
        if(lig & 1) f["liga"] = f["clig"] = 1;
        if(lig & 2) f["liga"] = f["clig"] = 0;
        if(lig & 4) f["dlig"] = 1;
        if(lig & 8) f["dlig"] = 0;
        if(lig & 16) f["hlig"] = 1;
        if(lig & 32) f["hlig"] = 0;
        if(lig & 64) f["calt"] = 1;
        if(lig & 128) f["calt"] = 0;
    }
    static const char* numeric[] = {"lnum", "onum", "pnum", "tnum", "frac", "afrc", "ordn", "zero"};
    for(int i = 0; i < 8; i++)
    {
        if(x.font_variant_numeric & (1 << i)) f[numeric[i]] = 1;
    }
    static const char* east_variant[] = {"", "jp78", "jp83", "jp90", "jp04", "smpl", "trad"};
    if(int v = x.font_variant_east_asian & 7) f[east_variant[v]] = 1;
    if(x.font_variant_east_asian & 8) f["fwid"] = 1;
    if(x.font_variant_east_asian & 16) f["pwid"] = 1;
    if(x.font_variant_east_asian & 32) f["ruby"] = 1;
    switch(x.font_variant_caps)
    {
    case 1: f["smcp"] = 1; break;
    case 2: f["smcp"] = f["c2sc"] = 1; break;
    case 3: f["pcap"] = 1; break;
    case 4: f["pcap"] = f["c2pc"] = 1; break;
    case 5: f["unic"] = 1; break;
    case 6: f["titl"] = 1; break;
    default: break;
    }
    if(x.font_variant_position == 1) f["subs"] = 1;
    if(x.font_variant_position == 2) f["sups"] = 1;
    if(x.font_variant_alternates.contains("historical-forms")) f["hist"] = 1;
    // stored as "tag=value,..."
    for(size_t pos = 0; pos < x.font_feature_settings.size();)
    {
        size_t end = x.font_feature_settings.find(',', pos);
        if(end == std::string::npos) end = x.font_feature_settings.size();
        std::string item = x.font_feature_settings.substr(pos, end - pos);
        size_t      eq   = item.find('=');
        if(eq == 4) f[item.substr(0, 4)] = atoi(item.c_str() + 5);
        pos = end + 1;
    }
    x.font_features.clear();
    for(const auto& [tag, v] : f)
    {
        if(!x.font_features.empty()) x.font_features += ",";
        x.font_features += tag + "=" + std::to_string(v);
    }
}

// inherited SVG paint as ";name:value" declarations for the SVG renderer
void yurba::html::css_properties::compute_svg_paint(const html_tag* el)
{
    static const string_id ids[] = {_fill_,           _fill_opacity_,    _fill_rule_,         _stroke_,
                                    _stroke_width_,   _stroke_opacity_,  _stroke_linecap_,    _stroke_linejoin_,
                                    _stroke_miterlimit_, _stroke_dasharray_, _stroke_dashoffset_};

    auto parent = el->parent();
    g_text().m_svg_paint = parent ? parent->css().g_text().m_svg_paint : std::string();
    for(string_id id : ids)
    {
        const property_value& value = el->get_declared_property(id);
        if(!value.is<std::string>())
        {
            continue; // Not set, or inherit.
        }
        std::string decl = ";" + _s(id) + ":";
        auto        pos  = g_text().m_svg_paint.find(decl);
        if(pos != std::string::npos)
        {
            auto end = g_text().m_svg_paint.find(';', pos + 1);
            g_text().m_svg_paint.erase(pos, end == std::string::npos ? std::string::npos : end - pos);
        }
        std::string val = value.get<std::string>();
        std::string lower_val = lowcase(val);
        if(lower_val == "initial" || lower_val == "unset" || lower_val == "revert" || val.empty())
        {
            continue;
        }
        // the SVG renderer only knows this spelling
        for(auto p = lower_val.find("currentcolor"); p != std::string::npos; p = lower_val.find("currentcolor", p + 1))
        {
            val.replace(p, 12, "currentColor");
        }
        g_text().m_svg_paint += decl + val;
    }
}

namespace yurba::html
{
    namespace
    {
        struct sig_hash
        {
            uint64_t h = 1469598103934665603ull;
            void     add(uint64_t v)
            {
                h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
                h *= 1099511628211ull;
            }
            void add_f(float f)
            {
                uint32_t u = 0;
                std::memcpy(&u, &f, sizeof(u));
                add(u);
            }
            void add_s(const std::string& str) { add(std::hash<std::string>()(str)); }
            void add_len(const css_length& l)
            {
                if(l.calc())
                {
                    add_s(l.to_string());
                    return;
                }
                add(l.is_predefined() ? 1 : 2);
                if(l.is_predefined()) add((uint64_t) (int64_t) l.predef());
                else
                {
                    add_f(l.val());
                    add((uint64_t) l.units());
                }
            }
            void add_tokens(const css_token_vector& t)
            {
                add(t.size());
                if(!t.empty()) add_s(get_repr(t));
            }
            void add_margins(const css_margins& m)
            {
                add_len(m.left);
                add_len(m.right);
                add_len(m.top);
                add_len(m.bottom);
            }
            void add_border(const css_border& b)
            {
                add_len(b.width);
                add((uint64_t) b.style);
            }
        };
    } // namespace

    // the element's own box: geometry its children never read, unless one of them inherits it explicitly
    // Without transform and z-index: elements that share a near style cache entry (html_tag::compute_styles) take its
    // signature.
    uint64_t css_properties::box_signature() const
    {
        sig_hash s;
        s.add(m_el_position);
        s.add(m_float);
        s.add(m_clear);
        s.add_margins(g_box().m_css_margins);
        s.add_margins(g_box().m_css_padding);
        s.add_border(g_box().m_css_borders.left);
        s.add_border(g_box().m_css_borders.right);
        s.add_border(g_box().m_css_borders.top);
        s.add_border(g_box().m_css_borders.bottom);
        s.add((uint64_t) g_rare().m_position_visibility);
        s.add((uint64_t) g_rare().m_position_area_x);
        s.add((uint64_t) g_rare().m_position_area_y);
        s.add_s(g_rare().m_position_anchor);
        // hash the calc-size() expressions, since width: auto and calc-size(auto, size / 2) store the same length
        if(g_box().m_has_calc_size)
        {
            for(const auto& l : g_box().m_calc_size) s.add((uint64_t) std::hash<std::string>()(l.is_calc_size() ? l.to_string() : std::string()));
        } else
        {
            s.add_len(g_box().m_css_width);
            s.add_len(g_box().m_css_height);
        }
        s.add_len(g_box().m_css_min_width);
        s.add_len(g_box().m_css_min_height);
        s.add_len(g_box().m_css_max_width);
        s.add_len(g_box().m_css_max_height);
        s.add_len(g_box().m_css_offsets.left);
        s.add_len(g_box().m_css_offsets.right);
        s.add_len(g_box().m_css_offsets.top);
        s.add_len(g_box().m_css_offsets.bottom);
        s.add_f(g_box().m_aspect_ratio_auto ? -g_box().m_aspect_ratio : g_box().m_aspect_ratio);
        s.add(m_field_sizing);
        s.add(m_inline_origin); // affects an absolutely positioned box's static position
        s.add(m_overflow);
        s.add(m_overflow_clip_x);
        s.add(m_overflow_clip_y);
        s.add(m_overflow_clip_both);
        s.add(m_overflow_clip_axes);
        s.add((uint64_t) g_box().m_cis_auto_width);
        s.add((uint64_t) g_box().m_cis_auto_height);
        s.add_len(g_box().m_contain_intrinsic_width);
        s.add_len(g_box().m_contain_intrinsic_height);
        s.add((uint64_t) m_scrollbar_width);
        s.add((uint64_t) m_scrollbar_gutter);
        s.add((uint64_t) m_overflow_x);
        s.add((uint64_t) m_overflow_y);
        s.add_f(m_flex_grow);
        s.add_f(m_flex_shrink);
        s.add_len(m_flex_basis);
        s.add(m_flex_align_self);
        s.add(g_grid().m_justify_self);
        s.add((uint64_t) (int64_t) m_order);
        s.add_tokens(g_grid().m_grid_row_start);
        s.add_tokens(g_grid().m_grid_row_end);
        s.add_tokens(g_grid().m_grid_column_start);
        s.add_tokens(g_grid().m_grid_column_end);
        return s.h;
    }

    // the rest of what lays the element out: what its children can read as well
    uint64_t css_properties::flow_signature() const
    {
        sig_hash s;
        // not in the box group: "* { box-sizing: inherit }" is common and would make every child read the box
        s.add(m_box_sizing);
        s.add(m_display);
        s.add(m_flow_root);
        s.add(m_appearance);
        s.add(g_text().m_visibility);
        s.add(g_text().m_writing_mode);
        s.add(g_text().m_direction);
        s.add(m_box_orient);
        s.add((uint64_t) m_legacy_box | ((uint64_t) m_box_pack << 1) | ((uint64_t) m_box_align << 4) | ((uint64_t) g_text().m_box_direction << 8));
        s.add((uint64_t) (int64_t) m_line_clamp);
        s.add(m_line_clamp_std);
        s.add(m_container_type);
        for(const auto& n : g_rare().m_container_names) s.add_s(n);
        s.add((uint64_t) m_contain);
        s.add(m_paint_clip);
        s.add((uint64_t) m_content_visibility);
        s.add(m_skip_contents);
        s.add((uint64_t) g_text().m_font);
        s.add_len(g_text().m_font_size);
        s.add_s(g_text().m_font_family);
        s.add_len(g_text().m_font_weight);
        s.add(g_text().m_font_style);
        s.add_s(g_text().m_font_variation_settings);
        s.add_len(g_text().m_css_line_height);
        s.add_len(g_text().m_css_text_indent);
        s.add_len(g_text().m_letter_spacing);
        s.add_len(g_text().m_word_spacing);
        s.add_len(g_text().m_tab_size);
        s.add_len(g_text().m_orphans);
        s.add_len(g_text().m_widows);
        s.add(g_text().m_text_align);
        s.add(g_text().m_white_space);
        s.add((uint64_t) g_text().m_ws_collapse);
        s.add((uint64_t) g_text().m_text_wrap_mode);
        s.add_len(m_va_shift);
        s.add_s(g_ext().m_extra.font_features);
        s.add_f(g_ext().m_extra.font_stretch);
        s.add((uint64_t) extra_containing_block());
        s.add((uint64_t) extra_stacking_context());
        s.add((uint64_t) g_ext().m_extra.backface_skip);
        s.add(g_text().m_text_transform);
        s.add(m_vertical_align);
        s.add((uint64_t) g_text().m_text_wrap);
        s.add((uint64_t) g_text().m_word_break);
        s.add((uint64_t) g_text().m_line_break);
        s.add((uint64_t) g_text().m_overflow_wrap);
        s.add((uint64_t) g_text().m_hyphens);
        s.add_s(g_text().m_hyphenate_character);
        s.add_s(g_text().m_text_emphasis_style);
        s.add_s(g_paint().m_content);
        s.add(g_text().m_list_style_type);
        s.add_s(g_paint().m_list_marker);
        s.add(g_text().m_list_style_position);
        s.add_s(g_text().m_list_style_image);
        s.add(g_text().m_border_collapse);
        s.add_len(g_text().m_css_border_spacing_x);
        s.add_len(g_text().m_css_border_spacing_y);
        s.add(g_text().m_caption_side);
        s.add((uint64_t) m_table_layout);
        s.add(m_flex_direction);
        s.add(m_flex_wrap);
        s.add(m_flex_justify_content);
        s.add(m_justify_content_safe + m_align_content_safe * 2);
        s.add(m_flex_align_items);
        s.add(m_flex_align_content);
        s.add(g_grid().m_justify_items);
        s.add_len(m_row_gap);
        s.add_len(m_column_gap);
        s.add(m_row_gap_normal);
        s.add(m_column_gap_normal);
        s.add_len(g_rare().m_column_count_value);
        s.add((uint64_t) (int64_t) g_rare().m_column_count);
        s.add_len(g_rare().m_column_width);
        s.add((uint64_t) g_rare().m_column_fill);
        s.add((uint64_t) g_rare().m_column_span);
        s.add((uint64_t) g_rare().m_break_inside);
        s.add((uint64_t) g_rare().m_break_before);
        s.add((uint64_t) g_rare().m_break_after);
        s.add_len(g_rare().m_multicol_gap);
        s.add_tokens(g_grid().m_grid_template_columns);
        s.add_tokens(g_grid().m_grid_template_rows);
        s.add_tokens(g_grid().m_grid_template_areas);
        s.add_tokens(g_grid().m_grid_auto_columns);
        s.add_tokens(g_grid().m_grid_auto_rows);
        s.add((uint64_t) g_grid().m_grid_auto_flow);
        return s.h;
    }

    uint64_t css_properties::layout_signature() const
    {
        sig_hash s;
        s.add(flow_signature());
        s.add(box_signature());
        s.add(viewport_overflow_signature());
        return s.h;
    }

    // Not in flow_signature, which children's restyles compare: only <body> reads it, from the root (see
    // html_tag::children_style_signature). YouTube's menus lock the page with body { overflow: hidden }, and every
    // element under <body> was restyled on each open and close.
    uint64_t css_properties::viewport_overflow_signature() const
    {
        sig_hash s;
        s.add((uint64_t) (int64_t) m_viewport_overflow);
        s.add((uint64_t) (int64_t) m_viewport_overflow_x);
        s.add((uint64_t) (int64_t) m_viewport_overflow_y);
        return s.h;
    }
} // namespace yurba::html

namespace yurba::html
{
    uint64_t css_properties::inherit_signature() const { return inherited_signature(layout_signature(), true); }

    uint64_t css_properties::child_signature() const { return inherited_signature(flow_signature(), false); }

    uint64_t css_properties::inherited_signature(uint64_t h, bool own_box) const
    {
        auto add = [&h](uint64_t v) {
            h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
            h *= 1099511628211ull;
        };
        auto add_color = [&](const web_color& c) {
            add(((uint64_t) c.red << 24) | ((uint64_t) c.green << 16) | ((uint64_t) c.blue << 8) | c.alpha);
            add((uint64_t) c.is_current_color | ((uint64_t) c.has_dark << 1));
        };
        auto add_s = [&](const std::string& s) { add(std::hash<std::string>()(s)); };
        auto add_f_bits = [&](float f) {
            uint32_t u = 0;
            std::memcpy(&u, &f, sizeof(u));
            add(u);
        };
        add_color(g_text().m_color);
        add_color(g_text().m_text_fill_color);
        add_color(g_text().m_text_stroke_color);
        add((uint64_t) (g_text().m_text_stroke_width.val() * 64));
        add_color(g_text().m_accent_color);
        add_color(g_text().m_scrollbar_thumb);
        add_color(g_text().m_scrollbar_track);
        add_color(g_paint().m_text_decoration_color);
        add_color(g_text().m_text_emphasis_color);
        if(own_box)
        {
            add_color(g_paint().m_bg.m_color);
            add_color(g_box().m_css_borders.left.color);
            add_color(g_box().m_css_borders.right.color);
            add_color(g_box().m_css_borders.top.color);
            add_color(g_box().m_css_borders.bottom.color);
        }
        add(g_text().m_visibility);
        add_s(g_text().m_cursor);
        add((uint64_t) g_text().m_pointer_events);
        add((uint64_t) g_text().m_user_select);
        add((uint64_t) g_text().m_color_scheme);
        add(g_text().m_dark_scheme);
        add((uint64_t) g_text().m_image_rendering);
        add((uint64_t) g_text().m_print_color_adjust);
        add((uint64_t) (m_zoom * 1000));
        add((uint64_t) g_paint().m_text_decoration_line);
        add(g_paint().m_text_decoration_style);
        add((uint64_t) g_text().m_text_emphasis_position);
        add_s(g_text().m_svg_paint);
        {
            const css_extra& x = g_ext().m_extra;
            add((uint64_t) x.text_align_last | ((uint64_t) x.text_underline_position << 8) | ((uint64_t) x.skip_ink << 16) |
                ((uint64_t) x.text_rendering << 24) | ((uint64_t) x.font_smoothing << 32) | ((uint64_t) x.forced_color_adjust << 40) |
                ((uint64_t) x.speak << 48) | ((uint64_t) x.interpolate_size << 56));
            add_f_bits(x.text_underline_offset.is_predefined() ? -1e9f : x.text_underline_offset.val());
            add_s(x.text_size_adjust);
            add_color(x.tap_highlight);
            add_color(x.caret_color);
            add_s(x.quotes);
            add_s(x.font_feature_settings + "|" + x.font_variant_alternates);
            add((uint64_t) x.font_variant_ligatures | ((uint64_t) x.font_variant_numeric << 10) |
                ((uint64_t) x.font_variant_east_asian << 20) | ((uint64_t) x.font_variant_caps << 28) |
                ((uint64_t) x.font_variant_position << 32) | ((uint64_t) x.font_variant_emoji << 36) |
                ((uint64_t) x.font_kerning << 40) | ((uint64_t) x.font_optical_sizing << 44) |
                ((uint64_t) x.font_synthesis_weight << 48) | ((uint64_t) x.font_synthesis_style << 50) |
                ((uint64_t) x.font_synthesis_small_caps << 52));
        }
        add(g_text().m_text_shadow_tokens.size());
        if(!g_text().m_text_shadow_tokens.empty()) add_s(get_repr(g_text().m_text_shadow_tokens));
        if(own_box) add(g_paint().m_box_shadow_tokens.size());
        return h;
    }
} // namespace yurba::html
