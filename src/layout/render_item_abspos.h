#pragma once
#include "render_item.h"
#include "html_tag.h"
#include "document.h"
#include "css_calc.h"

namespace yurba::html
{
	// An absolute or fixed box placed in its containing block. owner is the item whose list holds it.
	struct render_item::abspos
	{
			// owner's box in logical coordinates while the positioned boxes of its turned flow are placed
			struct logical_scope
			{
					render_item* ri;
					margins m;
					margins p;
					margins b;
					position pos;

					explicit logical_scope(render_item* r);
					~logical_scope();
			};

			// the box's css turned into its flow's logical axes
			struct turn_scope
			{
					render_item* el;
					int dir = 0;

					turn_scope(render_item* e, int d);
					~turn_scope();
			};

			// where the box would be without insets, and its alignment there: 0 start, 1 center, 2 end
			struct static_place
			{
					pixel_t x;
					pixel_t y;
					pixel_t w = -1_px;
					pixel_t h = -1_px;
					int ah = 0;
					int av = 0;
					bool safe_h = false; // safe: an overflowing box goes to the start
					bool safe_v = false;
					bool rtl = false; // x is the right edge
			};

			struct axis_input
			{
					pixel_t cb_start;
					pixel_t cb_size;
					const css_length& start;
					const css_length& end;
					pixel_t static_pos;
					pixel_t static_size;
					int static_align;
					bool static_safe;
					bool static_end;
					int self;
					const css_length& margin_start;
					pixel_t ms;
					const css_length& margin_end;
					pixel_t me;
					bool inline_axis;
					bool rtl_margins;
			};

			struct axis_range
			{
					pixel_t i0;
					pixel_t i1;
					int align;
					bool safe;
					bool explicit_align;
			};

			// the margin box start, the border box size and the margins
			struct axis_result
			{
					pixel_t pos;
					pixel_t box;
					pixel_t m_start;
					pixel_t m_end;
			};

			abspos(render_item& o, const std::shared_ptr<render_item>& box, const position& viewport, int turned_dir)
				: owner(o),
				  el(box),
				  view_port(viewport),
				  el_position(css().get_position()),
				  turned(turned_dir),
				  anchored(uses_anchors(css())),
				  logical(anchored ? nullptr : &o),
				  turn_el(box.get(), anchored ? 0 : turned_dir),
				  lr_flow(turn_el.dir > 0 && css().get_writing_mode() == writing_mode_vertical_lr)
			{
			}

			// false if the box stays where it was
			bool place();

		private:
			render_item& owner;
			const std::shared_ptr<render_item>& el;
			const position& view_port;
			const element_position el_position;
			const int turned;
			const bool anchored; // anchor positioning works in physical coordinates
			logical_scope logical;
			turn_scope turn_el;
			const bool lr_flow;

			position inline_cb;
			bool inline_cb_valid = false;
			bool fixed_vp = false;
			bool area_cb = false;
			position cb;
			pixel_t off_x = 0_px;
			pixel_t off_y = 0_px;
			placement_key key;

			containing_block_context cbc;
			containing_block_context limits;
			bool replaced = false;
			pixel_t bp_w; // padding and borders
			pixel_t bp_h;
			static_place spot;

			element::ptr implicit_anchor;
			bool has_default = false;
			bool default_missing = false; // what depends on the default anchor has none
			int anchor_axis = 0;
			bool anchor_end = false;

			css_offsets offsets;
			int j_self = 0;
			int a_self = 0;
			bool area_default_x = false;
			bool area_default_y = false;
			pixel_t keep_x0;
			pixel_t keep_x1;
			pixel_t keep_y0;
			pixel_t keep_y1;
			axis_result h;
			axis_result v;

			// not kept: writing to the style (css_w) may move it
			const css_properties& css() const { return el->src_el()->css(); }

			static bool uses_anchors(const css_properties& c);
			void find_inline_cb();
			void measure_inline_cb(const std::shared_ptr<element>& p);
			void find_containing_block();
			bool unchanged();
			void find_static_position();
			void align_in_grid(const css_properties& pc, int self_v);
			void align_in_flex(const css_properties& pc, int self_v);
			static axis_range range_of(const axis_input& a);
			axis_result solve(const axis_input& a);
			pixel_t width_of(pixel_t avail, bool stretch);
			pixel_t height_of(pixel_t avail, bool stretch);
			void abs_origin(const render_item* r, pixel_t& x, pixel_t& y) const;
			bool anchor_rect(const std::string& name, position& out) const;
			bool resolve_anchor(const calc_expr& e, float& v);
			void resolve_inset(css_length& l, int axis, bool end);
			void center_on_anchor();
			void apply_position_area();
			void resolve_offsets();
			void layout(pixel_t content_w, pixel_t content_h);
			void solve_axes();
			void store(pixel_t content_w, pixel_t content_h);
			void update_hidden();
	};
} // namespace yurba::html
