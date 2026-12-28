#ifndef YURBA_HTML_STYLE_GROUPS_H
#define YURBA_HTML_STYLE_GROUPS_H

#include "string_id.h"
#include "live_count.h"
#include "background.h"
#include "borders.h"
#include "css_margins.h"
#include "css_offsets.h"
#include "types.h"
#include "css_transform.h"
#include "css_filter.h"
#include "css_clip_path.h"
#include "css_border_image.h"
#include "css_animation.h"
#include "style_same.h"
#include "text_decoration.h"
#include <atomic>
#include <cstring>

namespace yurba::html
{
	// scrollbar-color: auto. A value no color is likely to be: transparent stays a color of its own.
	inline const web_color scrollbar_color_auto = web_color(1, 2, 3, 0);

	struct css_box_shadow
	{
			css_length x;
			css_length y;
			css_length blur;
			css_length spread;
			web_color color = web_color::current_color;
			bool inset = false;
	};

	bool parse_box_shadows(const css_token_vector& tokens, document_container* container, std::vector<css_box_shadow>& out);

	struct css_text_shadow
	{
			css_length x;
			css_length y;
			css_length blur;
			web_color color = web_color::current_color;
	};

	bool parse_text_shadows(const css_token_vector& tokens, document_container* container, std::vector<css_text_shadow>& out);

	// scroll-snap-type value: axis bits plus scroll_snap_mandatory, 0 for none
	enum scroll_snap_flags
	{
		scroll_snap_x = 1,
		scroll_snap_y = 2,
		scroll_snap_mandatory = 4,
	};

	bool parse_scroll_snap_type(const css_token_vector& tokens, int& value);
	// block axis in bits 0-1, inline axis in bits 2-3 (0 none, 1 start, 2 end, 3 center)
	bool parse_scroll_snap_align(const css_token_vector& tokens, int& value);

	struct css_extra
	{
			// Not inherited:
			int resize = 0;          // resize_strings
			int scroll_behavior = 0; // scroll_behavior_strings
			int isolation = isolation_auto;
			int will_change = 0; // will_change_flags
			std::string will_change_text = "auto";
			int backface_visibility = backface_visible;
			// linear part of the 3D transform in its rendering context, row-major
			float m3d[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
			bool backface_skip = false;
			int transform_style = 0;                              // flat, preserve-3d
			css_length perspective = css_length::predef_value(0); // none; px
			length_vector perspective_origin;                     // empty: 50% 50%
			int transform_box = transform_box_view;
			int overscroll_x = overscroll_auto;
			int overscroll_y = overscroll_auto;
			int unicode_bidi = 0;         // unicode_bidi_strings
			css_length scroll_margin[4];  // top, right, bottom, left; px
			css_length scroll_padding[4]; // auto is predefined; px or a percentage
			int scroll_snap_stop = 0;
			int box_decoration_break = 0; // slice, clone
			int user_drag = 0;            // -webkit-user-drag
			std::string touch_action = "auto";

			// Inherited:
			int text_align_last = 0;                                        // text_align_last_strings
			css_length text_underline_offset = css_length::predef_value(0); // auto; px
			int text_underline_position = 0;                                // bits: 1 under, 2 left, 4 right, 8 from-font
			int skip_ink = 0;                                               // skip_ink_strings
			int text_rendering = 0;                                         // text_rendering_strings
			std::string text_size_adjust = "auto";
			web_color tap_highlight = web_color(0, 0, 0, 46); // rgba(0, 0, 0, 0.18)
			int font_smoothing = 0;
			web_color caret_color = web_color::current_color; // auto
			std::string quotes = "auto";                      // none, auto or the strings ""-terminated
			int forced_color_adjust = 0;
			int speak = 1; // normal
			int interpolate_size = 0;
			std::string font_feature_settings;
			int font_variant_ligatures = 0;
			int font_variant_numeric = 0;
			int font_variant_east_asian = 0;
			int font_variant_caps = 0;
			int font_variant_position = 0;
			int font_variant_emoji = 0;
			std::string font_variant_alternates = "normal";
			int font_kerning = 0;
			int font_optical_sizing = 0;
			// 0 auto
			int font_synthesis_weight = 0;
			int font_synthesis_style = 0;
			int font_synthesis_small_caps = 0;
			float font_stretch = 100; // percent
			std::string font_features;
	};

	template<class CssT, class CompT>
	class css_property
	{
		public:
			CssT css_value;
			CompT computed_value;

			css_property(const CssT& css_val, const CompT& computed_val) : css_value(css_val), computed_value(computed_val) {}
	};

	using css_line_height_t = css_property<css_length, pixel_t>;

	// position-visibility flags
	enum : int
	{
		position_visibility_anchors_valid = 1,
		position_visibility_anchors_visible = 2,
		position_visibility_no_overflow = 4,
	};

	YH_STYLE_SAME_SIZE(css_extra, 624);

	inline bool style_same(const css_extra& a, const css_extra& b)
	{
		return style_same(a.resize, b.resize) && style_same(a.scroll_behavior, b.scroll_behavior) && style_same(a.isolation, b.isolation) &&
		       style_same(a.will_change, b.will_change) && style_same(a.will_change_text, b.will_change_text) &&
		       style_same(a.backface_visibility, b.backface_visibility) && style_same(a.m3d, b.m3d) &&
		       style_same(a.backface_skip, b.backface_skip) && style_same(a.transform_style, b.transform_style) &&
		       style_same(a.perspective, b.perspective) && style_same(a.perspective_origin, b.perspective_origin) &&
		       style_same(a.transform_box, b.transform_box) && style_same(a.overscroll_x, b.overscroll_x) &&
		       style_same(a.overscroll_y, b.overscroll_y) && style_same(a.unicode_bidi, b.unicode_bidi) &&
		       style_same(a.scroll_margin, b.scroll_margin) && style_same(a.scroll_padding, b.scroll_padding) &&
		       style_same(a.scroll_snap_stop, b.scroll_snap_stop) && style_same(a.box_decoration_break, b.box_decoration_break) &&
		       style_same(a.user_drag, b.user_drag) && style_same(a.touch_action, b.touch_action) &&
		       style_same(a.text_align_last, b.text_align_last) && style_same(a.text_underline_offset, b.text_underline_offset) &&
		       style_same(a.text_underline_position, b.text_underline_position) && style_same(a.skip_ink, b.skip_ink) &&
		       style_same(a.text_rendering, b.text_rendering) && style_same(a.text_size_adjust, b.text_size_adjust) &&
		       style_same(a.tap_highlight, b.tap_highlight) && style_same(a.font_smoothing, b.font_smoothing) &&
		       style_same(a.caret_color, b.caret_color) && style_same(a.quotes, b.quotes) &&
		       style_same(a.forced_color_adjust, b.forced_color_adjust) && style_same(a.speak, b.speak) &&
		       style_same(a.interpolate_size, b.interpolate_size) && style_same(a.font_feature_settings, b.font_feature_settings) &&
		       style_same(a.font_variant_ligatures, b.font_variant_ligatures) &&
		       style_same(a.font_variant_numeric, b.font_variant_numeric) &&
		       style_same(a.font_variant_east_asian, b.font_variant_east_asian) && style_same(a.font_variant_caps, b.font_variant_caps) &&
		       style_same(a.font_variant_position, b.font_variant_position) && style_same(a.font_variant_emoji, b.font_variant_emoji) &&
		       style_same(a.font_variant_alternates, b.font_variant_alternates) && style_same(a.font_kerning, b.font_kerning) &&
		       style_same(a.font_optical_sizing, b.font_optical_sizing) && style_same(a.font_synthesis_weight, b.font_synthesis_weight) &&
		       style_same(a.font_synthesis_style, b.font_synthesis_style) &&
		       style_same(a.font_synthesis_small_caps, b.font_synthesis_small_caps) && style_same(a.font_stretch, b.font_stretch) &&
		       style_same(a.font_features, b.font_features);
	}

	inline bool style_same(const css_box_shadow& a, const css_box_shadow& b)
	{
		return style_same(a.x, b.x) && style_same(a.y, b.y) && style_same(a.blur, b.blur) && style_same(a.spread, b.spread) &&
		       style_same(a.color, b.color) && a.inset == b.inset;
	}

	inline bool style_same(const css_text_shadow& a, const css_text_shadow& b)
	{
		return style_same(a.x, b.x) && style_same(a.y, b.y) && style_same(a.blur, b.blur) && style_same(a.color, b.color);
	}

	template<class A, class B>
	bool style_same(const css_property<A, B>& a, const css_property<A, B>& b)
	{
		return style_same(a.css_value, b.css_value) && style_same(a.computed_value, b.computed_value);
	}

	// Set while css_properties::compute runs on this thread: style_group::w() then copies into the thread's scratch
	// holder (style_group::settle).
	inline thread_local bool t_group_scratch = false;

	// Copy-on-write group of style fields: copying a style copies a pointer, the first w() makes a private copy.
	// After compute, share_groups switches back to the initial or parent group when the values match, so most
	// elements own few groups.
	//
	// Most of the copies compute makes are dropped again for a matching group, so during compute the first w() copies
	// into a holder the thread reuses (assigning reuses its vectors and strings), and share_groups either drops it or
	// moves the value into a holder of the group's own (settle). The scratch holders live as long as their thread: a host
	// may run each document on a thread of its own, and a few blocks left by every such thread add up.
	template<class T>
	class style_group
	{
			struct holder
			{
					std::atomic<int> refs{1};
					bool scratch = false; // the thread's scratch holder: free again at no references, not deleted
					T value;

					holder() = default;

					explicit holder(const T& v) : value(v) {}

					explicit holder(T&& v) : value(std::move(v)) {}
			};

			holder* m_h;

			static holder*& thread_scratch()
			{
				thread_local holder* h = nullptr;
				return h;
			}

			// frees the thread's scratch holder when the thread ends. Not the holder of thread_scratch itself: a
			// thread_local with a destructor is checked on every use.
			struct scratch_guard
			{
					~scratch_guard()
					{
						holder*& s = thread_scratch();
						// still held by an unsettled group: left to it
						if(s && s->refs.load(std::memory_order_acquire) == 0) delete s;
						s = nullptr;
					}
			};

			static holder* copy_of(const T& v)
			{
				if(!t_group_scratch) return new holder(v);

				holder*& s = thread_scratch();
				if(!s)
				{
					thread_local scratch_guard guard; // set up on first use, runs at thread end
					(void) guard;
					s = new holder(v);
					s->scratch = true;
					return s;
				}

				// still held (a group compute left unsettled): a holder of its own
				if(s->refs.load(std::memory_order_acquire) != 0) return new holder(v);

				s->value = v;
				s->refs.store(1, std::memory_order_relaxed);
				return s;
			}

			static holder* initial_holder()
			{
				static holder* const h = new holder(); // never freed, this reference keeps the count above zero
				return h;
			}

			void release()
			{
				// read first: at no references a scratch holder is its thread's to free
				const bool scratch = m_h->scratch;
				if(m_h->refs.fetch_sub(1, std::memory_order_acq_rel) == 1 && !scratch) delete m_h;
			}

		public:
			style_group() : m_h(initial_holder()) { m_h->refs.fetch_add(1, std::memory_order_relaxed); }

			style_group(const style_group& o) : m_h(o.m_h) { m_h->refs.fetch_add(1, std::memory_order_relaxed); }

			style_group& operator=(const style_group& o)
			{
				o.m_h->refs.fetch_add(1, std::memory_order_relaxed);
				release();
				m_h = o.m_h;
				return *this;
			}

			~style_group() { release(); }

			const T& get() const { return m_h->value; }

			T& w()
			{
				if(m_h->refs.load(std::memory_order_acquire) != 1)
				{
					holder* own = copy_of(m_h->value);
					release();
					m_h = own;
				}

				return m_h->value;
			}

			// after compute: a group in the thread's scratch holder moves into a holder of its own
			void settle()
			{
				if(!m_h->scratch) return;

				holder* own = m_h->refs.load(std::memory_order_acquire) == 1 ? new holder(std::move(m_h->value)) : new holder(m_h->value);
				release();
				m_h = own;
			}

			// takes o's group if the values match
			bool share_if_same(const style_group& o)
			{
				if(m_h == o.m_h) return true;
				if(!style_same(m_h->value, o.m_h->value)) return false;

				*this = o;
				return true;
			}

			bool is_initial() const { return m_h == initial_holder(); }

			static const style_group& initial()
			{
				static const style_group g;
				return g;
			}
	};

	// size, margins, padding, borders and offsets: not inherited
	struct style_box
	{
			length_vector m_clip_rect; // clip: rect(), absolutely positioned boxes only
			int m_cis_auto_width = 0;  // contain-intrinsic-width: auto, use the last remembered size
			int m_cis_auto_height = 0;
			css_length m_contain_intrinsic_width = css_length::predef_value(0);
			css_length m_contain_intrinsic_height = css_length::predef_value(0);
			css_margins m_css_margins;
			css_margins m_css_padding;
			css_borders m_css_borders;
			css_length m_css_width;
			css_length m_css_height;
			css_length m_css_min_width;
			css_length m_css_min_height;
			css_length m_css_max_width;
			css_length m_css_max_height;
			css_offsets m_css_offsets;
			float m_aspect_ratio = 0;         // width / height, 0 if auto
			bool m_aspect_ratio_auto = false; // auto <ratio>: a natural ratio goes first, and it's of the content box
			int m_object_fit = object_fit_fill;
			css_length m_object_position_x = css_length(50, css_units_percentage);
			css_length m_object_position_y = css_length(50, css_units_percentage);
			length_vector m_object_position; // as specified, for inheritance
			css_length m_calc_size[6];
			bool m_has_calc_size = false;
	};

	inline bool style_same(const style_box& a, const style_box& b)
	{
		return style_same(a.m_clip_rect, b.m_clip_rect) && style_same(a.m_cis_auto_width, b.m_cis_auto_width) &&
		       style_same(a.m_cis_auto_height, b.m_cis_auto_height) &&
		       style_same(a.m_contain_intrinsic_width, b.m_contain_intrinsic_width) &&
		       style_same(a.m_contain_intrinsic_height, b.m_contain_intrinsic_height) && style_same(a.m_css_margins, b.m_css_margins) &&
		       style_same(a.m_css_padding, b.m_css_padding) && style_same(a.m_css_borders, b.m_css_borders) &&
		       style_same(a.m_css_width, b.m_css_width) && style_same(a.m_css_height, b.m_css_height) &&
		       style_same(a.m_css_min_width, b.m_css_min_width) && style_same(a.m_css_min_height, b.m_css_min_height) &&
		       style_same(a.m_css_max_width, b.m_css_max_width) && style_same(a.m_css_max_height, b.m_css_max_height) &&
		       style_same(a.m_css_offsets, b.m_css_offsets) && style_same(a.m_aspect_ratio, b.m_aspect_ratio) &&
		       style_same(a.m_aspect_ratio_auto, b.m_aspect_ratio_auto) && style_same(a.m_object_fit, b.m_object_fit) &&
		       style_same(a.m_object_position_x, b.m_object_position_x) && style_same(a.m_object_position_y, b.m_object_position_y) &&
		       style_same(a.m_object_position, b.m_object_position) && style_same(a.m_calc_size, b.m_calc_size) &&
		       style_same(a.m_has_calc_size, b.m_has_calc_size);
	}

	// background, outline, shadows, decorations: not inherited
	struct style_paint
	{
			std::string m_list_marker; // list-style-type: <string> (list_style_type_string)
			background m_bg;
			int m_text_decoration_line = text_decoration_line_none;
			text_decoration_style m_text_decoration_style = text_decoration_style_solid;
			css_length m_text_decoration_thickness;
			web_color m_text_decoration_color;
			// the box's own lines, from the four above, and those of the boxes around it; null if none
			text_decorations m_text_decorations;
			std::string m_content;
			int m_text_overflow = text_overflow_clip;
			int m_outline_style = border_style_none;
			css_length m_outline_width = border_width_medium_value;
			web_color m_outline_color = web_color::current_color;
			css_length m_outline_offset = css_length(0, css_units_px);

			css_token_vector m_box_shadow_tokens;      // as specified, for inheritance
			std::vector<css_box_shadow> m_box_shadows; // computed: lengths in px, colors resolved
	};

	inline bool style_same(const style_paint& a, const style_paint& b)
	{
		return style_same(a.m_list_marker, b.m_list_marker) && style_same(a.m_bg, b.m_bg) &&
		       style_same(a.m_text_decoration_line, b.m_text_decoration_line) &&
		       style_same(a.m_text_decoration_style, b.m_text_decoration_style) &&
		       style_same(a.m_text_decoration_thickness, b.m_text_decoration_thickness) &&
		       style_same(a.m_text_decoration_color, b.m_text_decoration_color) && style_same(a.m_text_decorations, b.m_text_decorations) &&
		       style_same(a.m_content, b.m_content) && style_same(a.m_text_overflow, b.m_text_overflow) &&
		       style_same(a.m_outline_style, b.m_outline_style) && style_same(a.m_outline_width, b.m_outline_width) &&
		       style_same(a.m_outline_color, b.m_outline_color) && style_same(a.m_outline_offset, b.m_outline_offset) &&
		       style_same(a.m_box_shadow_tokens, b.m_box_shadow_tokens) && style_same(a.m_box_shadows, b.m_box_shadows);
	}

	// inherited text, font and color properties, plus a few non-inherited text ones
	// style_text::m_font_size_kind when it is not a keyword (font_size_medium and so on)
	inline constexpr int font_size_kind_relative = -1; // to a keyword: em, %, smaller, larger
	inline constexpr int font_size_kind_absolute = -2; // a length: the same in every family

	struct style_text
	{
			text_align m_text_align = text_align_start;
			white_space m_white_space = white_space_normal;
			int m_box_direction = 0; // -webkit-box-direction (inherited), -pack, -align
			visibility m_visibility = visibility_visible;
			css_length m_css_text_indent;
			css_length m_letter_spacing; // in px after compute, inherited as px
			css_line_height_t m_line_height{{}, 0_px};
			list_style_type m_list_style_type = list_style_type_none;
			list_style_position m_list_style_position = list_style_position_outside;
			std::string m_list_style_image;
			std::string m_list_style_image_baseurl;
			uint_ptr m_font = 0;
			css_length m_font_size = 0;
			// where the size comes from: keywords are smaller in font-family: monospace, 13px and not 16px
			int m_font_size_kind = font_size_medium;
			std::string m_font_family;
			css_length m_font_weight;
			font_style m_font_style;
			std::string m_text_emphasis_style;
			std::string m_font_variation_settings; // see font_description::variation_settings
			web_color m_text_emphasis_color;
			int m_text_emphasis_position = 0;
			font_metrics m_font_metrics;
			text_transform m_text_transform = text_transform_none;
			web_color m_color;
			web_color m_text_fill_color = web_color::current_color; // -webkit-text-fill-color
			// -webkit-text-stroke: the outline of the glyphs, drawn over their fill
			web_color m_text_stroke_color = web_color::current_color;
			css_length m_text_stroke_width = css_length(0, css_units_px);
			std::string m_cursor;
			std::string m_svg_paint; // inherited SVG paint properties as ";name:value" declarations
			border_collapse m_border_collapse = border_collapse_separate;
			css_length m_css_border_spacing_x;
			css_length m_css_border_spacing_y;

			caption_side m_caption_side = caption_side_top;
			int m_text_wrap = text_wrap_wrap;                // inherited
			int m_word_break = word_break_normal;            // inherited
			int m_line_break = line_break_auto;              // inherited
			int m_overflow_wrap = overflow_wrap_normal;      // inherited
			int m_hyphens = hyphens_manual;                  // inherited
			int m_text_orientation = text_orientation_mixed; // inherited
			// bit 1 light, bit 2 dark, 0 normal; m_dark_scheme is the used scheme
			int m_color_scheme = 0;
			bool m_dark_scheme = false;
			std::string m_hyphenate_character;                     // inherited, empty means a hyphen
			int m_pointer_events = pointer_events_auto;            // inherited
			int m_user_select = user_select_auto;                  // inherited, as in Chrome
			int m_image_rendering = image_rendering_auto;          // inherited
			int m_print_color_adjust = print_color_adjust_economy; // inherited
			int m_writing_mode = writing_mode_horizontal_tb;       // inherited; layout is horizontal only
			int m_direction = direction_ltr;                       // inherited; only flips text-align sides
			int m_lang_script = 0;                                 // inherited: font_script of the lang attribute
			css_length m_tab_size = css_length(8, css_units_none); // inherited, spaces or px
			css_length m_orphans = css_length(2, css_units_none);  // inherited, min lines before a break
			css_length m_widows = css_length(2, css_units_none);   // inherited, min lines after a break
			web_color m_accent_color = web_color::transparent;     // inherited; transparent is auto
			// scrollbar_color_auto until scrollbar-color is given; transparent is a color a page asks for (a bar hidden
			// until :hover)
			web_color m_scrollbar_thumb = scrollbar_color_auto;
			web_color m_scrollbar_track = scrollbar_color_auto;
			css_length m_word_spacing = css_length(0, css_units_px); // inherited, absolute
			int m_ws_collapse = ws_collapse_collapse;                // white-space-collapse, inherited
			int m_text_wrap_mode = 0;                                // text-wrap-mode, inherited: 1 nowrap
			css_token_vector m_text_shadow_tokens;                   // as specified, for inheritance
			std::vector<css_text_shadow> m_text_shadows;             // computed: lengths in px, colors resolved
	};

	inline bool style_same(const style_text& a, const style_text& b)
	{
		return style_same(a.m_text_align, b.m_text_align) && style_same(a.m_white_space, b.m_white_space) &&
		       style_same(a.m_box_direction, b.m_box_direction) && style_same(a.m_visibility, b.m_visibility) &&
		       style_same(a.m_css_text_indent, b.m_css_text_indent) && style_same(a.m_letter_spacing, b.m_letter_spacing) &&
		       style_same(a.m_line_height, b.m_line_height) && style_same(a.m_list_style_type, b.m_list_style_type) &&
		       style_same(a.m_list_style_position, b.m_list_style_position) && style_same(a.m_list_style_image, b.m_list_style_image) &&
		       style_same(a.m_list_style_image_baseurl, b.m_list_style_image_baseurl) && style_same(a.m_font, b.m_font) &&
		       style_same(a.m_font_size, b.m_font_size) && a.m_font_size_kind == b.m_font_size_kind &&
		       style_same(a.m_font_family, b.m_font_family) && style_same(a.m_font_weight, b.m_font_weight) &&
		       style_same(a.m_font_style, b.m_font_style) && style_same(a.m_text_emphasis_style, b.m_text_emphasis_style) &&
		       style_same(a.m_font_variation_settings, b.m_font_variation_settings) &&
		       style_same(a.m_text_emphasis_color, b.m_text_emphasis_color) &&
		       style_same(a.m_text_emphasis_position, b.m_text_emphasis_position) && style_same(a.m_font_metrics, b.m_font_metrics) &&
		       style_same(a.m_text_transform, b.m_text_transform) && style_same(a.m_color, b.m_color) &&
		       style_same(a.m_text_fill_color, b.m_text_fill_color) && style_same(a.m_text_stroke_color, b.m_text_stroke_color) &&
		       style_same(a.m_text_stroke_width, b.m_text_stroke_width) && style_same(a.m_cursor, b.m_cursor) &&
		       style_same(a.m_svg_paint, b.m_svg_paint) && style_same(a.m_border_collapse, b.m_border_collapse) &&
		       style_same(a.m_css_border_spacing_x, b.m_css_border_spacing_x) &&
		       style_same(a.m_css_border_spacing_y, b.m_css_border_spacing_y) && style_same(a.m_caption_side, b.m_caption_side) &&
		       style_same(a.m_text_wrap, b.m_text_wrap) && style_same(a.m_word_break, b.m_word_break) &&
		       style_same(a.m_line_break, b.m_line_break) && style_same(a.m_overflow_wrap, b.m_overflow_wrap) &&
		       style_same(a.m_hyphens, b.m_hyphens) && style_same(a.m_text_orientation, b.m_text_orientation) &&
		       style_same(a.m_color_scheme, b.m_color_scheme) && style_same(a.m_dark_scheme, b.m_dark_scheme) &&
		       style_same(a.m_hyphenate_character, b.m_hyphenate_character) && style_same(a.m_pointer_events, b.m_pointer_events) &&
		       style_same(a.m_user_select, b.m_user_select) && style_same(a.m_image_rendering, b.m_image_rendering) &&
		       style_same(a.m_print_color_adjust, b.m_print_color_adjust) && style_same(a.m_writing_mode, b.m_writing_mode) &&
		       style_same(a.m_direction, b.m_direction) && style_same(a.m_lang_script, b.m_lang_script) &&
		       style_same(a.m_tab_size, b.m_tab_size) && style_same(a.m_orphans, b.m_orphans) && style_same(a.m_widows, b.m_widows) &&
		       style_same(a.m_accent_color, b.m_accent_color) && style_same(a.m_scrollbar_thumb, b.m_scrollbar_thumb) &&
		       style_same(a.m_scrollbar_track, b.m_scrollbar_track) && style_same(a.m_word_spacing, b.m_word_spacing) &&
		       style_same(a.m_ws_collapse, b.m_ws_collapse) && style_same(a.m_text_wrap_mode, b.m_text_wrap_mode) &&
		       style_same(a.m_text_shadow_tokens, b.m_text_shadow_tokens) && style_same(a.m_text_shadows, b.m_text_shadows);
	}

	// grid container and item placement: not inherited
	struct style_grid
	{
			css_token_vector m_grid_template_columns;
			css_token_vector m_grid_template_rows;
			css_token_vector m_grid_template_areas;
			css_token_vector m_grid_auto_columns;
			css_token_vector m_grid_auto_rows;
			int m_grid_auto_flow = grid_auto_flow_row;
			flex_align_items m_justify_items = flex_align_items_normal;
			css_token_vector m_grid_row_start;
			css_token_vector m_grid_row_end;
			css_token_vector m_grid_column_start;
			css_token_vector m_grid_column_end;
			flex_align_items m_justify_self = flex_align_items_auto;
	};

	inline bool style_same(const style_grid& a, const style_grid& b)
	{
		return style_same(a.m_grid_template_columns, b.m_grid_template_columns) &&
		       style_same(a.m_grid_template_rows, b.m_grid_template_rows) && style_same(a.m_grid_template_areas, b.m_grid_template_areas) &&
		       style_same(a.m_grid_auto_columns, b.m_grid_auto_columns) && style_same(a.m_grid_auto_rows, b.m_grid_auto_rows) &&
		       style_same(a.m_grid_auto_flow, b.m_grid_auto_flow) && style_same(a.m_justify_items, b.m_justify_items) &&
		       style_same(a.m_grid_row_start, b.m_grid_row_start) && style_same(a.m_grid_row_end, b.m_grid_row_end) &&
		       style_same(a.m_grid_column_start, b.m_grid_column_start) && style_same(a.m_grid_column_end, b.m_grid_column_end) &&
		       style_same(a.m_justify_self, b.m_justify_self);
	}

	// transitions and animations: not inherited
	struct style_anim
	{
			css_token_vector m_animation_timeline_tokens[4]; // timeline, range start and end, composition
			css_token_vector m_timeline_tokens[6];           // as specified (inheritance offsets)

			css_token_vector m_transition_tokens[5];
			css_token_vector m_animation_tokens[8];
			std::vector<css_transition> m_transitions;
			std::vector<css_animation> m_animations;
	};

	// the lists first: any transition or animation makes the groups different, before comparing token lists
	inline bool style_same(const style_anim& a, const style_anim& b)
	{
		return style_same(a.m_transitions, b.m_transitions) && style_same(a.m_animations, b.m_animations) &&
		       style_same(a.m_animation_timeline_tokens, b.m_animation_timeline_tokens) &&
		       style_same(a.m_timeline_tokens, b.m_timeline_tokens) && style_same(a.m_transition_tokens, b.m_transition_tokens) &&
		       style_same(a.m_animation_tokens, b.m_animation_tokens);
	}

	// transforms, not inherited. A group of its own: a map gives each marker and tile its own transform, and each
	// restyle then copied the whole of style_rare for it.
	struct style_xform
	{
			css_token_vector m_transform_tokens; // as specified, for inheritance
			css_token_vector m_translate_tokens; // translate, rotate and scale as transform functions
			css_token_vector m_rotate_tokens;
			css_token_vector m_scale_tokens;
			css_transform m_transform;        // empty if none; includes translate, rotate and scale
			length_vector m_transform_origin; // as specified, for inheritance
			css_length m_transform_origin_x = css_length(50, css_units_percentage);
			css_length m_transform_origin_y = css_length(50, css_units_percentage);
	};

	inline bool style_same(const style_xform& a, const style_xform& b)
	{
		return style_same(a.m_transform_tokens, b.m_transform_tokens) && style_same(a.m_translate_tokens, b.m_translate_tokens) &&
		       style_same(a.m_rotate_tokens, b.m_rotate_tokens) && style_same(a.m_scale_tokens, b.m_scale_tokens) &&
		       style_same(a.m_transform, b.m_transform) && style_same(a.m_transform_origin, b.m_transform_origin) &&
		       style_same(a.m_transform_origin_x, b.m_transform_origin_x) && style_same(a.m_transform_origin_y, b.m_transform_origin_y);
	}

	// rarely set and not inherited: filters, clipping, masks, border images, columns, anchors, timelines
	struct style_rare
	{
			std::vector<std::string> m_container_names;
			css_length m_column_count_value; // as specified (auto is predefined)
			int m_column_count = 0;          // 0: auto
			css_length m_column_width;       // auto is predefined; px
			int m_column_fill = column_fill_balance;
			int m_column_span = column_span_none;
			int m_break_inside = break_inside_auto;
			int m_break_before = break_between_auto;
			int m_break_after = break_between_auto;
			int m_column_rule_style = border_style_none;
			web_color m_column_rule_color = web_color::current_color;
			css_length m_column_rule_width;
			css_length m_multicol_gap;                 // px, normal = 1em
			css_token_vector m_filter_tokens;          // as specified
			css_filter m_filter;                       // empty if none, lengths in px
			css_token_vector m_backdrop_filter_tokens; // as specified
			css_filter m_backdrop_filter;              // empty if none, lengths in px
			css_token_vector m_clip_path_tokens;       // as specified
			css_clip_path m_clip_path;                 // clip-path, lengths in px (percentages stay)
			// timeline names are dashed idents, empty for none
			std::string m_scroll_timeline_name;
			int m_scroll_timeline_axis = 0;
			std::string m_view_timeline_name;
			int m_view_timeline_axis = 0;
			css_length m_view_timeline_inset[2];
			std::string m_view_transition_name;
			css_token_vector m_anchor_tokens[4];
			int m_position_visibility = position_visibility_anchors_visible;
			std::vector<std::string> m_anchor_names;
			std::string m_position_anchor;
			// position-area per axis: 0 none, 1 start, 2 center, 3 end, 4 span-start, 5 span-end, 6 span-all
			int m_position_area_x = 0;
			int m_position_area_y = 0;
			css_token_vector m_border_image_source_tokens; // border-image-* longhands as specified
			css_token_vector m_border_image_slice_tokens;
			css_token_vector m_border_image_width_tokens;
			css_token_vector m_border_image_outset_tokens;
			css_token_vector m_border_image_repeat_tokens;
			std::string m_border_image_baseurl;
			css_border_image m_border_image; // lengths in px
			int_vector m_mask_composite;     // per mask layer
			background m_mask;               // mask-* properties; color is unused
			int m_scroll_snap_type = 0;      // parse_scroll_snap_type
			int m_scroll_snap_align = 0;     // parse_scroll_snap_align
	};

	inline bool style_same(const style_rare& a, const style_rare& b)
	{
		return style_same(a.m_container_names, b.m_container_names) && style_same(a.m_column_count_value, b.m_column_count_value) &&
		       style_same(a.m_column_count, b.m_column_count) && style_same(a.m_column_width, b.m_column_width) &&
		       style_same(a.m_column_fill, b.m_column_fill) && style_same(a.m_column_span, b.m_column_span) &&
		       style_same(a.m_break_inside, b.m_break_inside) && style_same(a.m_break_before, b.m_break_before) &&
		       style_same(a.m_break_after, b.m_break_after) && style_same(a.m_column_rule_style, b.m_column_rule_style) &&
		       style_same(a.m_column_rule_color, b.m_column_rule_color) && style_same(a.m_column_rule_width, b.m_column_rule_width) &&
		       style_same(a.m_multicol_gap, b.m_multicol_gap) && style_same(a.m_filter_tokens, b.m_filter_tokens) &&
		       style_same(a.m_filter, b.m_filter) && style_same(a.m_backdrop_filter_tokens, b.m_backdrop_filter_tokens) &&
		       style_same(a.m_backdrop_filter, b.m_backdrop_filter) && style_same(a.m_clip_path_tokens, b.m_clip_path_tokens) &&
		       style_same(a.m_clip_path, b.m_clip_path) && style_same(a.m_scroll_timeline_name, b.m_scroll_timeline_name) &&
		       style_same(a.m_scroll_timeline_axis, b.m_scroll_timeline_axis) &&
		       style_same(a.m_view_timeline_name, b.m_view_timeline_name) && style_same(a.m_view_timeline_axis, b.m_view_timeline_axis) &&
		       style_same(a.m_view_timeline_inset, b.m_view_timeline_inset) &&
		       style_same(a.m_view_transition_name, b.m_view_transition_name) && style_same(a.m_anchor_tokens, b.m_anchor_tokens) &&
		       style_same(a.m_position_visibility, b.m_position_visibility) && style_same(a.m_anchor_names, b.m_anchor_names) &&
		       style_same(a.m_position_anchor, b.m_position_anchor) && style_same(a.m_position_area_x, b.m_position_area_x) &&
		       style_same(a.m_position_area_y, b.m_position_area_y) &&
		       style_same(a.m_border_image_source_tokens, b.m_border_image_source_tokens) &&
		       style_same(a.m_border_image_slice_tokens, b.m_border_image_slice_tokens) &&
		       style_same(a.m_border_image_width_tokens, b.m_border_image_width_tokens) &&
		       style_same(a.m_border_image_outset_tokens, b.m_border_image_outset_tokens) &&
		       style_same(a.m_border_image_repeat_tokens, b.m_border_image_repeat_tokens) &&
		       style_same(a.m_border_image_baseurl, b.m_border_image_baseurl) && style_same(a.m_border_image, b.m_border_image) &&
		       style_same(a.m_mask_composite, b.m_mask_composite) && style_same(a.m_mask, b.m_mask) &&
		       style_same(a.m_scroll_snap_type, b.m_scroll_snap_type) && style_same(a.m_scroll_snap_align, b.m_scroll_snap_align);
	}

	// css_extra: newer properties, both kinds
	struct style_ext
	{
			css_extra m_extra;
	};

	inline bool style_same(const style_ext& a, const style_ext& b)
	{
		return style_same(a.m_extra, b.m_extra);
	}
} // namespace yurba::html

#endif // YURBA_HTML_STYLE_GROUPS_H
