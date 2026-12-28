#ifndef YURBA_HTML_CSS_PROPERTIES_H
#define YURBA_HTML_CSS_PROPERTIES_H

#include "style_groups.h"

namespace yurba::html
{
	class html_tag;
	class document;
	struct font_description;

	class css_properties
	{
			friend class element_animations;

		public:
			YH_NO_UNIQUE_ADDRESS live_count<live_kind::css_properties> m_live_count;

		private:
			element_position m_el_position = element_position_static;
			overflow m_overflow = overflow_visible;
			overflow m_overflow_computed = overflow_visible; // before "doesn't apply" and propagation
			bool m_overflow_clip_x = false;                  // overflow-x: clip; overflow-y: visible
			bool m_overflow_clip_y = false;                  // overflow-y: clip; overflow-x: visible
			bool m_overflow_clip_both = false;               // overflow: clip (both axes)
			uint8_t m_overflow_clip_axes = 0;                // 1 x, 2 y: written as clip, used as hidden next to a scrolling axis
			int m_viewport_overflow = -1;                    // root or <body>: overflow propagated to the viewport, -1 none
			int m_viewport_overflow_x = -1;
			int m_viewport_overflow_y = -1;
			int m_overflow_anchor = 0; // overflow-anchor: 0 auto, 1 none
			style_display m_display = display_inline;
			bool m_flow_root = false;  // display: flow-root, computed as display_block
			int m_box_orient = 0;      // -webkit-box-orient (box_orient_strings)
			bool m_legacy_box = false; // display: -webkit-box laid out as a row flex box
			int m_box_pack = 0;
			int m_box_align = 0;
			// line-clamp, or -webkit-line-clamp on a vertical -webkit-box: lines shown, 0 none
			int m_line_clamp = 0;
			bool m_line_clamp_std = false; // line-clamp: content after the lines is not drawn
			appearance m_appearance = appearance_none;
			bool m_native_look = false;
			bool m_fitted_width = false;
			box_sizing m_box_sizing = box_sizing_content_box;
			container_type m_container_type = container_type_normal;
			// a value is in cq units: a container resizing changes it
			bool m_container_units = false;
			// container-type adds size or inline-size
			int m_contain = 0;
			bool m_paint_clip = false;                          // paint containment clips content to the padding box
			int m_content_visibility = 0;                       // content_visibility
			bool m_skip_contents = false;                       // content-visibility: hidden; content isn't drawn or hit
			css_length m_z_index = css_length::predef_value(0); // auto, also that of a text
			vertical_align m_vertical_align = va_baseline;
			element_float m_float = float_none;
			element_clear m_clear = clear_none;

			float m_flex_grow = 0;
			float m_flex_shrink = 1;
			css_length m_flex_basis;
			flex_direction m_flex_direction = flex_direction_row;
			flex_wrap m_flex_wrap = flex_wrap_nowrap;
			bool m_justify_content_safe = false;
			bool m_align_content_safe = false;
			flex_justify_content m_flex_justify_content = flex_justify_content_flex_start;
			flex_align_items m_flex_align_items = flex_align_items_stretch;
			flex_align_items m_flex_align_self = flex_align_items_auto;
			flex_align_content m_flex_align_content = flex_align_content_stretch;

			int m_order = 0;

			css_length m_row_gap;    // row-gap, 'normal' is stored as 0
			css_length m_column_gap; // column-gap

			float m_opacity = 1;
			float m_zoom_own = 1; // the element's zoom property
			float m_zoom = 1;     // effective zoom: product of its own and all ancestors' zoom
			int m_mix_blend_mode = mix_blend_mode_normal;
			int m_field_sizing = field_sizing_fixed;
			// inline-level before blockification: an absolute box keeps its static position in the line
			bool m_inline_origin = false;
			int m_table_layout = table_layout_auto;
			int m_turned = 0;
			int m_scrollbar_width = scrollbar_width_auto;
			int m_scrollbar_gutter = scrollbar_gutter_auto;
			int m_overflow_x = overflow_visible;
			int m_overflow_y = overflow_visible;
			css_length m_va_shift = css_length::predef_value(0); // vertical-align length, predefined if none
			bool m_row_gap_normal = true;
			bool m_column_gap_normal = true;

			// groups of fields, shared copy-on-write between styles (see style_group)
			style_group<style_box> m_box;
			style_group<style_paint> m_paint;
			style_group<style_text> m_text;
			style_group<style_grid> m_grid;
			style_group<style_anim> m_anim;
			style_group<style_rare> m_rare;
			style_group<style_ext> m_ext;
			style_group<style_xform> m_xform;

			const style_box& g_box() const { return m_box.get(); }

			style_box& g_box() { return m_box.w(); }

			const style_paint& g_paint() const { return m_paint.get(); }

			style_paint& g_paint() { return m_paint.w(); }

			const style_text& g_text() const { return m_text.get(); }

			style_text& g_text() { return m_text.w(); }

			const style_grid& g_grid() const { return m_grid.get(); }

			style_grid& g_grid() { return m_grid.w(); }

			const style_anim& g_anim() const { return m_anim.get(); }

			style_anim& g_anim() { return m_anim.w(); }

			const style_rare& g_rare() const { return m_rare.get(); }

			style_rare& g_rare() { return m_rare.w(); }

			const style_ext& g_ext() const { return m_ext.get(); }

			style_ext& g_ext() { return m_ext.w(); }

			const style_xform& g_xform() const { return m_xform.get(); }

			style_xform& g_xform() { return m_xform.w(); }

			// the steps of compute, in its order: later ones read what earlier ones set
			void compute_colors(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_display(const html_tag* el);
			void compute_float(const html_tag* el);
			void compute_overflow(const html_tag* el);
			void compute_text_flow(const html_tag* el);
			void compute_used_display(const html_tag* el);
			void drop_column_effects();
			void blockify_item(const html_tag* el);
			void compute_font(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_viewport_overflow(const html_tag* el);
			void compute_containment(const html_tag* el, const std::shared_ptr<document>& doc, pixel_t font_size);
			void compute_line_height(const html_tag* el, const std::shared_ptr<document>& doc, pixel_t font_size);
			void compute_size(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_keywords(const html_tag* el);
			void compute_shadows(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_animation_values(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_timelines(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_anchor(const html_tag* el);
			void compute_filters(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_clip_path(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_border_image(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_object_fit(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_min_max_size(const std::shared_ptr<document>& doc);
			void compute_margins_padding(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_borders(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_offsets(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_svg_paint(const html_tag* el);
			void compute_list_style(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_background(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_mask(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_flex(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_extra(const html_tag* el, const std::shared_ptr<document>& doc);

			// their parts
			pixel_t compute_font_size(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_text_decoration(const html_tag* el, const std::shared_ptr<document>& doc);
			float baseline_above(const css_properties& parent) const;
			text_decorations own_text_decoration(document* doc, const text_decorations& outer) const;
			void compute_text_emphasis(const html_tag* el);
			void compute_font_weight(const html_tag* el);
			void compute_spacing(const html_tag* el, const std::shared_ptr<document>& doc, pixel_t font_size);
			void compute_columns(const html_tag* el, const std::shared_ptr<document>& doc, pixel_t font_size);
			void compute_font_extra(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_position_area();
			void compute_flex_container(const html_tag* el, const std::shared_ptr<document>& doc, bool is_grid);
			void compute_grid_container(const html_tag* el);
			// calc-size() of a size (its index in m_calc_size): value keeps the basis
			void take_calc_size(css_length& value, int i);

			font_description font_descr() const;
			web_color get_color_property(const html_tag* el, string_id name, bool inherited, web_color default_value,
			                             uint_ptr member_offset) const;
			void snap_border_width(css_length& width, const std::shared_ptr<document>& doc);
			static double snap_to_device(double px, const std::shared_ptr<document>& doc);
			uint64_t box_signature() const;
			uint64_t flow_signature() const;
			uint64_t inherited_signature(uint64_t layout, bool own_box) const;

			void share_groups(const css_properties* parent);

		public:
			// field location for get_property: group << 16 | offset in the group
			enum group_id
			{
				grp_base,
				grp_box,
				grp_paint,
				grp_text,
				grp_grid,
				grp_anim,
				grp_rare,
				grp_ext,
				grp_xform,
			};

			static constexpr uint_ptr group_offset(group_id g, size_t offset) { return (uint_ptr(g) << 16) | offset; }

			const byte* field_at(uint_ptr offset) const;

			void compute(const html_tag* el, const std::shared_ptr<document>& doc);
			// parts of compute: translate, rotate, scale, transform and the 3D part; transform-origin
			// prev: the element's style before this one, whose values are taken over when the declarations are the same
			void compute_transform(const html_tag* el, const std::shared_ptr<document>& doc, const css_properties* prev = nullptr);
			void compute_transform_origin(const html_tag* el, const std::shared_ptr<document>& doc);
			void compute_native_look(const html_tag* el);
			// the rest came from a style cache entry that differs only in these (inline_style_entry::near_text)
			void compute_transform_and_z(const html_tag* el, const std::shared_ptr<document>& doc, const css_properties* prev = nullptr);
			uint64_t layout_signature() const;
			// includes everything descendants can inherit: unchanged means they keep their styles
			uint64_t inherit_signature() const;
			// inherit_signature and child_signature at once
			std::pair<uint64_t, uint64_t> inherit_signatures() const;
			// inherit_signature minus the element's own box (size, margins, offsets, background...), which children
			// read only through inherit/unset (see html_tag::children_style_signature)
			uint64_t child_signature() const;
			// the overflow <body> or the root give the viewport
			uint64_t viewport_overflow_signature() const;

			// const: a write would take the groups from the style cache, which knows them by address
			std::vector<std::tuple<std::string, std::string>> dump_get_attrs() const;

			element_position get_position() const;
			void set_position(element_position mElPosition);

			text_align get_text_align() const;

			text_align get_text_align_keyword() const { return g_text().m_text_align; }

			overflow get_overflow() const;

			overflow get_overflow_computed() const { return m_overflow_computed; }

			bool overflow_clip_x() const { return m_overflow_clip_x; }

			// used values: visible next to a scrolling axis becomes auto
			int overflow_x() const { return m_overflow_x; }

			int overflow_y() const { return m_overflow_y; }

			bool overflow_clip_y() const { return m_overflow_clip_y; }

			// the box scrolls in this axis: overflow-x: hidden with overflow-y: clip clips y but doesn't scroll it
			bool scrolls_x() const { return m_overflow_x != overflow_visible && !(m_overflow_clip_axes & 1); }

			bool scrolls_y() const { return m_overflow_y != overflow_visible && !(m_overflow_clip_axes & 2); }

			white_space get_white_space() const;
			void set_white_space(white_space mWhiteSpace);

			style_display get_display() const;
			void set_display(style_display mDisplay);

			bool is_flow_root() const { return m_flow_root; }

			visibility get_visibility() const;
			void set_visibility(visibility mVisibility);

			appearance get_appearance() const;

			// a button, text field or list with the look of the system: the author styled neither its background nor its border
			bool native_look() const { return m_native_look; }

			box_sizing get_box_sizing() const;

			container_type get_container_type() const { return m_container_type; }

			bool uses_container_units() const { return m_container_units; }

			int get_contain() const { return m_contain; }

			int get_content_visibility() const { return m_content_visibility; }

			bool contains_inline_size() const { return (m_contain & (contain_size | contain_inline_size)) != 0; }

			bool contains_block_size() const { return (m_contain & contain_size) != 0; }

			// layout or paint containment
			bool contains_layout() const { return (m_contain & (contain_layout | contain_paint)) != 0; }

			bool paint_clip() const { return m_paint_clip; }

			int get_line_clamp() const { return m_line_clamp; }

			int get_viewport_overflow() const { return m_viewport_overflow; }

			int get_viewport_overflow_x() const { return m_viewport_overflow_x; }

			int get_viewport_overflow_y() const { return m_viewport_overflow_y; }

			bool overflow_clip_both() const { return m_overflow_clip_both; }

			// a text field's inner editor clips and scrolls its text whatever overflow says (normalize.css sets
			// input { overflow: visible }); a textarea's visible acts as auto, as in Chrome
			void clip_text_field(bool textarea)
			{
				if(m_overflow != overflow_visible) return;

				m_overflow = textarea ? overflow_auto : overflow_hidden;
				m_overflow_x = m_overflow_y = m_overflow;
				m_overflow_clip_x = m_overflow_clip_y = m_overflow_clip_both = false;
				m_overflow_clip_axes = 0;
			}

			bool overflow_anchor_none() const { return m_overflow_anchor == 1; }

			bool line_clamp_discards() const { return m_line_clamp_std; }

			bool skips_contents() const { return m_skip_contents; }

			// px; <= 0 or none means empty
			const css_length& get_contain_intrinsic_width() const { return g_box().m_contain_intrinsic_width; }

			const css_length& get_contain_intrinsic_height() const { return g_box().m_contain_intrinsic_height; }

			bool cis_auto_width() const { return g_box().m_cis_auto_width; }

			bool cis_auto_height() const { return g_box().m_cis_auto_height; }

			bool is_independent_fc() const { return m_flow_root || contains_layout(); }

			const std::vector<std::string>& get_container_names() const { return g_rare().m_container_names; }

			int get_z_index() const;

			bool is_z_index_auto() const { return m_z_index.is_predefined(); }

			vertical_align get_vertical_align() const;

			element_float get_float() const;
			void set_float(element_float mFloat);

			element_clear get_clear() const;

			const css_margins& get_margins() const;

			const css_margins& get_padding() const;
			void set_padding(const css_margins& mCssPadding);

			const css_borders& get_borders() const;
			void set_borders(const css_borders& mCssBorders);

			const css_length& get_width() const;
			void set_width(const css_length& mCssWidth);
			void set_height(const css_length& height);

			const css_length& get_height() const;

			const css_length& get_min_width() const;

			const css_length& get_min_height() const;

			const css_length& get_max_width() const;

			const css_length& get_max_height() const;

			const css_offsets& get_offsets() const;
			void set_offsets(const css_offsets& mCssOffsets);

			const css_length& get_text_indent() const;

			const css_line_height_t& line_height() const;
			css_line_height_t& line_height_w();

			list_style_type get_list_style_type() const;

			list_style_position get_list_style_position() const;

			const std::string& get_list_style_image() const;

			const std::string& get_list_style_image_baseurl() const;

			const background& get_bg() const;
			void set_bg(const background& mBg);

			pixel_t get_font_size() const;

			uint_ptr get_font() const;
			void set_font(uint_ptr mFont);
			// The font again from the computed values (a new face of a family in use), and the normal line height that
			// comes from it; no restyle. False when the font stays.
			bool refresh_font(document* doc);

			const font_metrics& get_font_metrics() const;
			void set_font_metrics(const font_metrics& mFontMetrics);

			text_transform get_text_transform() const;
			void set_text_transform(text_transform mTextTransform);

			const std::string& get_font_family() const { return g_text().m_font_family; }

			const css_length& get_font_weight() const { return g_text().m_font_weight; }

			font_style get_font_style() const { return g_text().m_font_style; }

			const css_length& get_letter_spacing() const { return g_text().m_letter_spacing; }

			web_color get_color() const;

			web_color get_text_fill_color() const { return g_text().m_text_fill_color; }

			web_color get_text_stroke_color() const { return g_text().m_text_stroke_color; }

			const css_length& get_text_stroke_width() const { return g_text().m_text_stroke_width; }

			// and the colors that are currentcolor
			void set_color(web_color color);

			const std::string& get_cursor() const;
			void set_cursor(const std::string& cursor);

			const std::string& get_svg_paint() const { return g_text().m_svg_paint; }

			const std::string& get_content() const;

			border_collapse get_border_collapse() const;

			const css_length& get_border_spacing_x() const;

			const css_length& get_border_spacing_y() const;

			caption_side get_caption_side() const;

			float get_flex_grow() const;
			float get_flex_shrink() const;
			const css_length& get_flex_basis() const;
			flex_direction get_flex_direction() const;
			flex_wrap get_flex_wrap() const;
			flex_justify_content get_flex_justify_content() const;
			flex_align_items get_flex_align_items() const;
			flex_align_items get_flex_align_self() const;
			flex_align_content get_flex_align_content() const;

			int get_order() const;

			const css_length& get_row_gap() const { return m_row_gap; }

			bool row_gap_normal() const { return m_row_gap_normal; }

			bool column_gap_normal() const { return m_column_gap_normal; }

			const css_length& get_column_gap() const { return m_column_gap; }

			// only block containers can be multicol
			bool is_multicol() const
			{
				return (g_rare().m_column_count > 0 || !g_rare().m_column_width.is_predefined()) &&
				       (m_display == display_block || m_display == display_inline_block || m_display == display_list_item ||
				        m_display == display_table_cell || m_display == display_table_caption);
			}

			int get_column_count() const { return g_rare().m_column_count; }

			const css_length& get_column_width() const { return g_rare().m_column_width; }

			int get_column_fill() const { return g_rare().m_column_fill; }

			int get_column_span() const { return g_rare().m_column_span; }

			int get_break_inside() const { return g_rare().m_break_inside; }

			int get_break_before() const { return g_rare().m_break_before; }

			int get_break_after() const { return g_rare().m_break_after; }

			int get_column_rule_style() const { return g_rare().m_column_rule_style; }

			const web_color& get_column_rule_color() const { return g_rare().m_column_rule_color; }

			const css_length& get_column_rule_width() const { return g_rare().m_column_rule_width; }

			const css_length& get_multicol_gap() const { return g_rare().m_multicol_gap; }

			float get_aspect_ratio() const { return g_box().m_aspect_ratio; }

			bool aspect_ratio_auto() const { return g_box().m_aspect_ratio_auto; }

			void set_aspect_ratio(float value) { g_box().m_aspect_ratio = value; }

			object_fit get_object_fit() const { return static_cast<object_fit>(g_box().m_object_fit); }

			const css_length& get_object_position_x() const { return g_box().m_object_position_x; }

			const css_length& get_object_position_y() const { return g_box().m_object_position_y; }

			text_overflow get_text_overflow() const { return static_cast<text_overflow>(g_paint().m_text_overflow); }

			float get_opacity() const { return m_opacity; }

			// get_zoom(): effective, scales absolute lengths; get_own_zoom(): relative to the parent, scales inherited ones
			float get_zoom() const { return m_zoom; }

			float get_own_zoom() const { return m_zoom_own; }

			int get_mix_blend_mode() const { return m_mix_blend_mode; }

			int get_field_sizing() const { return m_field_sizing; }

			int get_text_wrap() const { return g_text().m_text_wrap; }

			int get_word_break() const { return g_text().m_word_break; }

			int get_line_break() const { return g_text().m_line_break; }

			int get_overflow_wrap() const { return g_text().m_overflow_wrap; }

			void set_text_breaks(int word_break, int overflow_wrap)
			{
				g_text().m_word_break = word_break;
				g_text().m_overflow_wrap = overflow_wrap;
			}

			int get_hyphens() const { return g_text().m_hyphens; }

			int get_text_orientation() const { return g_text().m_text_orientation; }

			bool is_dark_scheme() const { return g_text().m_dark_scheme; }

			bool is_inline_origin() const { return m_inline_origin; }

			const std::string& get_hyphenate_character() const { return g_text().m_hyphenate_character; }

			int get_pointer_events() const { return g_text().m_pointer_events; }

			int get_user_select() const { return g_text().m_user_select; }

			int get_image_rendering() const { return g_text().m_image_rendering; }

			int get_table_layout() const { return m_table_layout; }

			int get_print_color_adjust() const { return g_text().m_print_color_adjust; }

			int get_writing_mode() const { return g_text().m_writing_mode; }

			int get_direction() const { return g_text().m_direction; }

			bool justify_content_safe() const { return m_justify_content_safe; }

			bool align_content_safe() const { return m_align_content_safe; }

			int get_lang_script() const { return g_text().m_lang_script; }

			// +1: a clockwise quarter turn, -1: counterclockwise (sideways-lr), 0: horizontal
			int vertical_direction() const
			{
				if(g_text().m_writing_mode == writing_mode_sideways_lr) return -1;
				return g_text().m_writing_mode == writing_mode_horizontal_tb ? 0 : 1;
			}

			// call with -dir to undo
			void rotate_axes(int dir);

			// direction the sizes, sides and offsets were turned in when computed, or 0
			int turned() const { return m_turned; }

			void rotate_offsets(int dir);

			int get_tab_size() const { return static_cast<int>(g_text().m_tab_size.val()); }

			// a number of spaces (css_units_none) or px
			const css_length& get_tab_stops() const { return g_text().m_tab_size; }

			int get_orphans() const { return std::max(1, static_cast<int>(g_text().m_orphans.val())); }

			int get_widows() const { return std::max(1, static_cast<int>(g_text().m_widows.val())); }

			const web_color& get_accent_color() const { return g_text().m_accent_color; }

			const web_color& get_scrollbar_thumb() const { return g_text().m_scrollbar_thumb; }

			const web_color& get_scrollbar_track() const { return g_text().m_scrollbar_track; }

			int get_scrollbar_width() const { return m_scrollbar_width; }

			int get_scrollbar_gutter() const { return m_scrollbar_gutter; }

			bool dark_scheme() const { return g_text().m_dark_scheme; }

			const css_length& get_word_spacing() const { return g_text().m_word_spacing; }

			int get_outline_style() const { return g_paint().m_outline_style; }

			const css_length& get_outline_width() const { return g_paint().m_outline_width; }

			// of a <select> with width: auto: as wide as its widest option (el_control::fit_select_width)
			bool fitted_width() const { return m_fitted_width; }

			void fit_width(const css_length& width)
			{
				set_width(width);
				m_fitted_width = true;
			}

			// vertical-align as a length
			void raise_from_baseline(const css_length& by)
			{
				m_vertical_align = va_length;
				m_va_shift = by;
			}

			// the focus ring of outline-style: auto has a width of its own
			bool has_outline() const
			{
				const int style = get_outline_style();
				return style == outline_style_auto || (style > border_style_hidden && get_outline_width().val() > 0);
			}

			const web_color& get_outline_color() const { return g_paint().m_outline_color; }

			const css_length& get_outline_offset() const { return g_paint().m_outline_offset; }

			const std::vector<css_transition>& get_transitions() const { return g_anim().m_transitions; }

			const std::vector<css_animation>& get_animations() const { return g_anim().m_animations; }

			const std::vector<css_box_shadow>& get_box_shadows() const { return g_paint().m_box_shadows; }

			const std::vector<css_text_shadow>& get_text_shadows() const { return g_text().m_text_shadows; }

			const css_extra& extra() const { return g_ext().m_extra; }

			const std::string& get_list_marker_string() const { return g_paint().m_list_marker; }

			int get_ws_collapse() const { return g_text().m_ws_collapse; }

			int get_text_wrap_mode() const { return g_text().m_text_wrap_mode; }

			// px or a percentage of the line height
			const css_length& get_va_shift() const { return m_va_shift; }

			// What a child's compute reads from this style when the child declares no inherit: the inherited groups (by
			// address; equal values share one) and the few other fields compute looks at. Equal keys give children equal
			// styles, so the style cache can share a style between cousins, as Chrome's matched properties cache does.
			// Valid only while both styles are alive (the cache holds them).
			uint64_t parent_value_key() const
			{
				uint64_t h = 1469598103934665603ull;
				auto mix = [&h](uint64_t v)
				{
					h = (h ^ v) * 1099511628211ull;
				};

				mix((uint64_t) (uintptr_t) &m_text.get());
				mix((uint64_t) (uintptr_t) &m_ext.get());

				uint32_t zoom = 0;
				static_assert(sizeof(zoom) == sizeof(m_zoom));
				std::memcpy(&zoom, &m_zoom, sizeof(zoom));
				mix((uint64_t) m_display | (uint64_t) m_legacy_box << 8 | (uint64_t) zoom << 16);

				if(g_paint().m_text_decorations) mix(text_decorations_print(g_paint().m_text_decorations));
				if(!g_paint().m_list_marker.empty()) mix(std::hash<std::string>()(g_paint().m_list_marker));

				return h;
			}

			// what fetch_positioned and is_layer()/is_z_index_item() read: unchanged means the positioned lists stay valid
			uint64_t positioned_key() const
			{
				uint64_t k = (uint64_t) m_el_position | ((uint64_t) m_display << 4) | ((uint64_t) g_text().m_writing_mode << 12);

				k |= (uint64_t) is_z_index_auto() << 16 | (uint64_t) (m_opacity < 1.0f) << 17 |
				     (uint64_t) !g_xform().m_transform.empty() << 18;
				k |= (uint64_t) has_mask() << 19 | (uint64_t) !g_rare().m_filter.empty() << 20 |
				     (uint64_t) !g_rare().m_backdrop_filter.empty() << 21;
				k |= (uint64_t) (m_mix_blend_mode != mix_blend_mode_normal) << 22 | (uint64_t) !g_rare().m_clip_path.empty() << 23;
				k |= (uint64_t) contains_layout() << 24 | (uint64_t) extra_stacking_context() << 25 |
				     (uint64_t) extra_containing_block() << 26;

				return k;
			}

			bool extra_stacking_context() const
			{
				return g_ext().m_extra.isolation == isolation_isolate || (g_ext().m_extra.will_change & will_change_stacking) ||
				       !g_ext().m_extra.perspective.is_predefined() || g_ext().m_extra.transform_style == 1 ||
				       g_ext().m_extra.backface_skip;
			}

			bool extra_containing_block() const
			{
				return (g_ext().m_extra.will_change & will_change_containing) || !g_ext().m_extra.perspective.is_predefined() ||
				       g_ext().m_extra.transform_style == 1;
			}

			int get_resize() const { return g_ext().m_extra.resize; } // resize_strings

			int get_scroll_snap_type() const { return g_rare().m_scroll_snap_type; }

			int get_scroll_snap_align() const { return g_rare().m_scroll_snap_align; }

			const css_transform& get_transform() const { return g_xform().m_transform; }

			// translate, rotate, scale and transform as the rules have them, whatever an animation makes of them
			css_transform rule_transform(const std::shared_ptr<document>& doc) const;

			void clear_transform()
			{
				if(!get_transform().empty()) g_xform().m_transform.clear();
			}

			const css_filter& get_filter() const { return g_rare().m_filter; }

			const css_filter& get_backdrop_filter() const { return g_rare().m_backdrop_filter; }

			// as specified, for url() filters, which aren't parsed
			const css_token_vector& get_filter_tokens(bool backdrop) const
			{
				return backdrop ? g_rare().m_backdrop_filter_tokens : g_rare().m_filter_tokens;
			}

			const css_clip_path& get_clip_path() const { return g_rare().m_clip_path; }

			// top, right, bottom, left in px; empty for auto
			const length_vector& get_clip_rect() const { return g_box().m_clip_rect; }

			const css_border_image& get_border_image() const { return g_rare().m_border_image; }

			const std::string& get_scroll_timeline_name() const { return g_rare().m_scroll_timeline_name; }

			int get_scroll_timeline_axis() const { return g_rare().m_scroll_timeline_axis; }

			const std::string& get_view_timeline_name() const { return g_rare().m_view_timeline_name; }

			int get_view_timeline_axis() const { return g_rare().m_view_timeline_axis; }

			const css_length& get_view_timeline_inset(int i) const { return g_rare().m_view_timeline_inset[i]; }

			const std::string& get_view_transition_name() const { return g_rare().m_view_transition_name; }

			const std::vector<std::string>& get_anchor_names() const { return g_rare().m_anchor_names; }

			const std::string& get_position_anchor() const { return g_rare().m_position_anchor; }

			int get_position_area_x() const { return g_rare().m_position_area_x; }

			int get_position_area_y() const { return g_rare().m_position_area_y; }

			int get_position_visibility() const { return g_rare().m_position_visibility; }

			// a size property with a keyword-basis calc-size() holds the keyword until the layout sets the used length
			bool has_calc_size() const { return g_box().m_has_calc_size; }

			const css_length& calc_size(int i) const { return g_box().m_calc_size[i]; }

			void set_used_size(int i, const css_length& value);
			void set_calc_size(int i, const css_length& value);
			bool calc_size_unresolved() const;

			const int_vector& get_mask_composite() const { return g_rare().m_mask_composite; }

			const background& get_mask() const { return g_rare().m_mask; }

			bool has_mask() const
			{
				for(const auto& img : g_rare().m_mask.m_image)
				{
					if(!img.is_empty()) return true;
				}

				return false;
			}

			const css_length& get_transform_origin_x() const { return g_xform().m_transform_origin_x; }

			const css_length& get_transform_origin_y() const { return g_xform().m_transform_origin_y; }

			const css_token_vector& get_grid_template_columns() const { return g_grid().m_grid_template_columns; }

			const css_token_vector& get_grid_template_rows() const { return g_grid().m_grid_template_rows; }

			const css_token_vector& get_grid_template_areas() const { return g_grid().m_grid_template_areas; }

			const css_token_vector& get_grid_auto_columns() const { return g_grid().m_grid_auto_columns; }

			const css_token_vector& get_grid_auto_rows() const { return g_grid().m_grid_auto_rows; }

			int get_grid_auto_flow() const { return g_grid().m_grid_auto_flow; }

			flex_align_items get_justify_items() const { return g_grid().m_justify_items; }

			const css_token_vector& get_grid_row_start() const { return g_grid().m_grid_row_start; }

			const css_token_vector& get_grid_row_end() const { return g_grid().m_grid_row_end; }

			const css_token_vector& get_grid_column_start() const { return g_grid().m_grid_column_start; }

			const css_token_vector& get_grid_column_end() const { return g_grid().m_grid_column_end; }

			flex_align_items get_justify_self() const { return g_grid().m_justify_self; }

			int get_text_decoration_line() const;
			text_decoration_style get_text_decoration_style() const;
			const css_length& get_text_decoration_thickness() const;
			const web_color& get_text_decoration_color() const;

			// all the lines to draw with the text; null if none
			const text_decorations& get_text_decorations() const { return g_paint().m_text_decorations; }

			// takes the parent's lines again, and the own ones with the font as it is now
			void refresh_text_decorations(document* doc, const css_properties* parent);

			// what currentcolor is in text-decoration-color: the outline's or the fill's colour of the text
			web_color current_decoration_color() const;

			const std::string& get_text_emphasis_style() const;
			web_color get_text_emphasis_color() const;
			int get_text_emphasis_position() const;
	};

	inline const byte* css_properties::field_at(uint_ptr offset) const
	{
		const void* base = this;
		switch(offset >> 16)
		{
		case grp_box:
			base = &g_box();
			break;

		case grp_paint:
			base = &g_paint();
			break;

		case grp_text:
			base = &g_text();
			break;

		case grp_grid:
			base = &g_grid();
			break;

		case grp_anim:
			base = &g_anim();
			break;

		case grp_rare:
			base = &g_rare();
			break;

		case grp_ext:
			base = &g_ext();
			break;

		case grp_xform:
			base = &g_xform();
			break;

		default:
			break;
		}

		return static_cast<const byte*>(base) + (offset & 0xffff);
	}

	inline element_position css_properties::get_position() const
	{
		return m_el_position;
	}

	inline void css_properties::set_position(element_position mElPosition)
	{
		m_el_position = mElPosition;
	}

	inline text_align css_properties::get_text_align() const
	{
		switch(g_text().m_text_align)
		{
		case text_align_start:
			return g_text().m_direction == direction_rtl ? text_align_right : text_align_left;
		case text_align_end:
			return g_text().m_direction == direction_rtl ? text_align_left : text_align_right;
		case text_align_webkit_left:
			return text_align_left;
		case text_align_webkit_right:
			return text_align_right;
		case text_align_webkit_center:
			return text_align_center;
		default:
			return g_text().m_text_align;
		}
	}

	inline overflow css_properties::get_overflow() const
	{
		return m_overflow;
	}

	inline white_space css_properties::get_white_space() const
	{
		return g_text().m_white_space;
	}

	inline void css_properties::set_white_space(white_space mWhiteSpace)
	{
		g_text().m_white_space = mWhiteSpace;
	}

	inline style_display css_properties::get_display() const
	{
		return m_display;
	}

	inline void css_properties::set_display(style_display mDisplay)
	{
		m_display = mDisplay;
	}

	inline visibility css_properties::get_visibility() const
	{
		return g_text().m_visibility;
	}

	inline void css_properties::set_visibility(visibility mVisibility)
	{
		g_text().m_visibility = mVisibility;
	}

	inline appearance css_properties::get_appearance() const
	{
		return m_appearance;
	}

	inline box_sizing css_properties::get_box_sizing() const
	{
		return m_box_sizing;
	}

	inline int css_properties::get_z_index() const
	{
		// the float holds 2147483648.0f for the top layer's z-index, past int range
		const double z = m_z_index.val();
		if(z >= 2147483647.0) return 2147483647;
		if(z <= -2147483648.0) return -2147483647 - 1;
		return static_cast<int>(z);
	}

	inline vertical_align css_properties::get_vertical_align() const
	{
		return m_vertical_align;
	}

	inline element_float css_properties::get_float() const
	{
		return m_float;
	}

	inline void css_properties::set_float(element_float mFloat)
	{
		m_float = mFloat;
	}

	inline element_clear css_properties::get_clear() const
	{
		return m_clear;
	}

	inline const css_margins& css_properties::get_margins() const
	{
		return g_box().m_css_margins;
	}

	inline const css_margins& css_properties::get_padding() const
	{
		return g_box().m_css_padding;
	}

	inline void css_properties::set_padding(const css_margins& mCssPadding)
	{
		g_box().m_css_padding = mCssPadding;
	}

	inline const css_borders& css_properties::get_borders() const
	{
		return g_box().m_css_borders;
	}

	inline void css_properties::set_borders(const css_borders& mCssBorders)
	{
		g_box().m_css_borders = mCssBorders;
	}

	inline const css_length& css_properties::get_width() const
	{
		return g_box().m_css_width;
	}

	inline void css_properties::set_width(const css_length& mCssWidth)
	{
		g_box().m_css_width = mCssWidth;
	}

	inline void css_properties::set_height(const css_length& height)
	{
		g_box().m_css_height = height;
	}

	inline const css_length& css_properties::get_height() const
	{
		return g_box().m_css_height;
	}

	inline const css_length& css_properties::get_min_width() const
	{
		return g_box().m_css_min_width;
	}

	inline const css_length& css_properties::get_min_height() const
	{
		return g_box().m_css_min_height;
	}

	inline const css_length& css_properties::get_max_width() const
	{
		return g_box().m_css_max_width;
	}

	inline const css_length& css_properties::get_max_height() const
	{
		return g_box().m_css_max_height;
	}

	inline const css_offsets& css_properties::get_offsets() const
	{
		return g_box().m_css_offsets;
	}

	inline void css_properties::set_offsets(const css_offsets& mCssOffsets)
	{
		g_box().m_css_offsets = mCssOffsets;
	}

	inline const css_length& css_properties::get_text_indent() const
	{
		return g_text().m_css_text_indent;
	}

	inline const css_line_height_t& css_properties::line_height() const
	{
		return g_text().m_line_height;
	}

	inline css_line_height_t& css_properties::line_height_w()
	{
		return g_text().m_line_height;
	}

	inline list_style_type css_properties::get_list_style_type() const
	{
		return g_text().m_list_style_type;
	}

	inline list_style_position css_properties::get_list_style_position() const
	{
		return g_text().m_list_style_position;
	}

	inline const std::string& css_properties::get_list_style_image() const
	{
		return g_text().m_list_style_image;
	}

	inline const std::string& css_properties::get_list_style_image_baseurl() const
	{
		return g_text().m_list_style_image_baseurl;
	}

	inline const background& css_properties::get_bg() const
	{
		return g_paint().m_bg;
	}

	inline void css_properties::set_bg(const background& mBg)
	{
		g_paint().m_bg = mBg;
	}

	inline pixel_t css_properties::get_font_size() const
	{
		return {g_text().m_font_size.val()};
	}

	inline uint_ptr css_properties::get_font() const
	{
		return g_text().m_font;
	}

	inline void css_properties::set_font(uint_ptr mFont)
	{
		g_text().m_font = mFont;
	}

	inline const font_metrics& css_properties::get_font_metrics() const
	{
		return g_text().m_font_metrics;
	}

	inline void css_properties::set_font_metrics(const font_metrics& mFontMetrics)
	{
		g_text().m_font_metrics = mFontMetrics;
	}

	inline text_transform css_properties::get_text_transform() const
	{
		return g_text().m_text_transform;
	}

	inline void css_properties::set_text_transform(text_transform mTextTransform)
	{
		g_text().m_text_transform = mTextTransform;
	}

	inline web_color css_properties::get_color() const
	{
		return g_text().m_color;
	}

	inline const std::string& css_properties::get_cursor() const
	{
		return g_text().m_cursor;
	}

	inline void css_properties::set_cursor(const std::string& cursor)
	{
		g_text().m_cursor = cursor;
	}

	inline const std::string& css_properties::get_content() const
	{
		return g_paint().m_content;
	}

	inline border_collapse css_properties::get_border_collapse() const
	{
		return g_text().m_border_collapse;
	}

	inline const css_length& css_properties::get_border_spacing_x() const
	{
		return g_text().m_css_border_spacing_x;
	}

	inline const css_length& css_properties::get_border_spacing_y() const
	{
		return g_text().m_css_border_spacing_y;
	}

	inline float css_properties::get_flex_grow() const
	{
		return m_flex_grow;
	}

	inline float css_properties::get_flex_shrink() const
	{
		return m_flex_shrink;
	}

	inline const css_length& css_properties::get_flex_basis() const
	{
		return m_flex_basis;
	}

	inline flex_direction css_properties::get_flex_direction() const
	{
		return m_flex_direction;
	}

	inline flex_wrap css_properties::get_flex_wrap() const
	{
		return m_flex_wrap;
	}

	inline flex_justify_content css_properties::get_flex_justify_content() const
	{
		return m_flex_justify_content;
	}

	inline flex_align_items css_properties::get_flex_align_items() const
	{
		return m_flex_align_items;
	}

	inline flex_align_items css_properties::get_flex_align_self() const
	{
		return m_flex_align_self;
	}

	inline flex_align_content css_properties::get_flex_align_content() const
	{
		return m_flex_align_content;
	}

	inline caption_side css_properties::get_caption_side() const
	{
		return g_text().m_caption_side;
	}

	inline int css_properties::get_order() const
	{
		return m_order;
	}

	inline int css_properties::get_text_decoration_line() const
	{
		return g_paint().m_text_decoration_line;
	}

	inline text_decoration_style css_properties::get_text_decoration_style() const
	{
		return g_paint().m_text_decoration_style;
	}

	inline const css_length& css_properties::get_text_decoration_thickness() const
	{
		return g_paint().m_text_decoration_thickness;
	}

	inline const web_color& css_properties::get_text_decoration_color() const
	{
		return g_paint().m_text_decoration_color;
	}

	inline const std::string& css_properties::get_text_emphasis_style() const
	{
		return g_text().m_text_emphasis_style;
	}

	inline web_color css_properties::get_text_emphasis_color() const
	{
		return g_text().m_text_emphasis_color;
	}

	inline int css_properties::get_text_emphasis_position() const
	{
		return g_text().m_text_emphasis_position;
	}
} // namespace yurba::html

#endif // YURBA_HTML_CSS_PROPERTIES_H
