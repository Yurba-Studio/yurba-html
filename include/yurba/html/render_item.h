#ifndef YURBA_HTML_RENDER_ITEM_H
#define YURBA_HTML_RENDER_ITEM_H

#include <atomic>
#include <memory>
#include <list>
#include <tuple>
#include <unordered_map>
#include "html.h"
#include "types.h"
#include "line_box.h"
#include "table.h"
#include "formatting_context.h"
#include "element.h"
#include "scroll_view.h"
#include "scrollbar.h"
#include <climits>

namespace yurba::html
{
	// Render items are not made with make_shared: elements and other items keep weak references to them
	// (element::m_renders, parents, glue), and a make_shared block stays allocated until the last of those goes,
	// long after the item was dropped. On Reddit ~35k dead items stayed so (~9 MB), and the pages of each
	// rebuilt generation were left with holes. With a separate control block only those 24 bytes wait.
	template<class T, class... Args>
	std::shared_ptr<T> new_render(Args&&... args)
	{
		return std::shared_ptr<T>(new T(std::forward<Args>(args)...));
	}

	class element;

	struct layout_damage
	{
			std::vector<position>* out = nullptr;
			position viewport;
			unsigned epoch = 0;
			bool full = false;
			// every box is walked, not only the marked ones (check_damage)
			bool whole = false;
			// nonzero inside a subtree that paints nothing
			int quiet = 0;
			// areas added so far, merged or not
			unsigned adds = 0;
			// the boxes the browser draws as layers of their own (fixed, sticky, promoted) that the walk is in, outermost
			// first; damage added in them puts their elements in *touched_layers, and other layers stay as they are
			std::vector<const class render_item*> roots;
			std::vector<const element*>* touched_layers = nullptr;
			// r: document coordinates, or viewport coordinates inside a fixed box
			void add(const position& r, bool in_fixed);
			// why and who: the first box that made it full, for YURBA_HTML_DAMAGE_FULL_LOG
			const char* full_why = nullptr;
			const class render_item* full_who = nullptr;
			// the box whose damage is being added, for full_who
			const class render_item* adding = nullptr;

			void set_full(const char* why = "", const class render_item* who = nullptr)
			{
				if(quiet) return;

				if(!full)
				{
					full_why = why;
					full_who = who;
				}

				full = true;
			}
	};

	class render_item : public std::enable_shared_from_this<render_item>
	{
			// joins and splits text items in place (render_item_inline_context::join_text)
			friend class render_item_inline_context;

		protected:
			std::shared_ptr<element> m_element;
			std::weak_ptr<render_item> m_parent;
			render_item* m_parent_raw = nullptr; // m_parent's object, while it lives
			std::list<std::shared_ptr<render_item>> m_children;
			position m_pos;
			bool m_skip = false;
			bool m_force_hidden = false; // position-visibility

			// absolute boxes whose containing block is outside this scroller, and the scroll position they're placed for
			struct escaped_box
			{
					std::weak_ptr<render_item> box;
					pixel_t left;
					pixel_t top;
			};

			bool m_anchored = false;
			bool m_promoted = false;
			// under a positioned box too tall for a layer: drawn with the content, not as a layer (document::overlay_boxes)
			bool m_overlay_blocked = false;
			// in the document's list of boxes with scrollbars (document::note_scrollbars)
			bool m_sb_noted = false;
			// a word or a space: no children, and what it paints is recomputed, not kept
			bool m_text_leaf = false;
			// the last fetch_positioned found nothing to list below this box; clearing it clears it in every box above
			bool m_none_positioned = false;
			// the box is fixed, or holds a fixed box its overflow doesn't clip
			bool m_ink_fixed = false;
			// holds an absolute box whose containing block may be above this box
			bool m_ink_abs = false;
			// Layouts made while measuring. The boxes inside are not where the latest one (m_cold->layout) has them, as they
			// took kept sizes or were measured again since:
			bool m_inside_moved = false;
			// this box isn't where its container's latest layout has it, or its inside is not
			bool m_moved = false;

			// deferred until render_positioned(): flex and grid measure their items many times
			struct static_render
			{
					bool pending = false;
					pixel_t x = 0_px;
					pixel_t y = 0_px;
					containing_block_context cb;
					bool other_edge = false;
			};

			int m_ink_generation = -1;
			// ancestors of a dirty item are dirty too
			bool m_ink_dirty = true;
			// the subtree may have changed since calc_document_size last walked it; a clean item's ancestors may be dirty,
			// but a dirty item never has a clean ancestor whose walk reached it
			bool m_ext_dirty = true;
			// ancestors of a dirty item are dirty too; a new item starts clean, its cache generation won't match anyway
			bool m_layout_dirty = false;
			// the last fetch_positioned didn't list the box itself; means something only while m_none_positioned is set
			bool m_not_listed = false;
			// the last fetch_positioned found an absolute or fixed box below this one
			bool m_out_of_flow_below = false;
			// the last damage check (m_dmg_self)
			bool m_dmg_in_fixed = false;
			bool m_dmg_overlay = false;
			bool m_dmg_hidden = false;
			// s_lists_clock when the positioned lists of the subtree may have last changed; 0: not since fetch_positioned
			unsigned m_lists_mod = ~0u;
			// the placement pass during or before which the subtree last changed (s_place_clock)
			unsigned m_place_mod = 0;
			// What the box and its subtree painted at the last damage check, document coordinates (viewport coordinates
			// inside a fixed box). Valid while m_dmg_epoch matches the document's.
			position m_dmg_self;
			unsigned m_dmg_epoch = 0;
			// the box in damage checks (m_dmg_children): an address repeats once a rebuild has freed the old boxes
			uint32_t m_serial = s_serial.fetch_add(1, std::memory_order_relaxed);

			struct dmg_kid
			{
					const element* el;
					position tree;
					bool in_fixed;
					bool overlay; // holds fixed or sticky boxes
			};

			bool m_dmg_kids_known = false;
			// with too many children to keep, the ones holding fixed or sticky boxes are still kept
			bool m_dmg_overlay_kids_known = false;
			// Laid out since the last check, or something in it was: its children may have moved. Ancestors have the mark too,
			// so a check can stop at unmarked boxes.
			bool m_dmg_dirty = true;
			// it or something in it was restyled, the ancestors marked too
			bool m_dmg_inside = false;
			bool m_dmg_restyled = false;

		public:
			// init() skips a reused item; its caches stay
			bool m_reused = false;
			bool m_clamp_ellipsis : 1 = false;
			bool m_clamp_hidden : 1 = false;
			bool m_fieldset : 1 = false;
			// its container's last layout left it out of the flow; unset when the box changes, until the next layout
			bool m_out_of_flow : 1 = false;
			int8_t m_made_display = -1;

		protected:
			struct scrollbar_room
			{
					pixel_t v = 0_px;
					pixel_t h = 0_px;
					pixel_t left = 0_px; // of v
					pixel_t bar = 0_px;
					bool v_on = false;
					bool h_on = false;
			};

			struct layout_cache
			{
					int generation = -1;
					bool second_pass = false;
					containing_block_context cb;
					pixel_t x;
					pixel_t y;
					position pos;
					html::margins margin_box;
					html::margins padding_box;
					html::margins border_box;
					scrollbar_room bars; // in padding_box
					rendered_width ret;
					pixel_t bottom_strut_pos = 0_px;
					pixel_t bottom_strut_neg = 0_px;
					bool collapsed_through = false;
					// doesn't depend on its formatting context's floats
					bool float_free = false;
					// min-content measuring breaks words differently at the same width
					bool min_content = false;

					// what the parent's block flow needs besides (keep_flow)
					bool flow_kept = false;
					bool floats_before = false;
					pixel_t flow_width = 0_px;
					pixel_t own_top = 0_px;
					pixel_t top_strut_pos = 0_px;
					pixel_t top_strut_neg = 0_px;
			};

			struct intrinsic_cache
			{
					int generation = -1;
					pixel_t cb_width = 0_px;
					bool intrinsic = false;
					pixel_t min_content = 0_px;
					pixel_t max_content = 0_px;
					pixel_t content_min = 0_px;
					pixel_t box_min = 0_px;
					pixel_t box_max = 0_px;
			};

			// what an absolutely positioned box was placed from, and where: render_positioned keeps a clean box whose
			// inputs are the same
			struct placement_key
			{
					bool valid = false;
					int generation = 0;
					unsigned epoch = 0;
					unsigned parent_epoch = 0;
					position cb;
					position viewport;
					position parent_box;
					position pos;
					pixel_t off_x = 0_px;
					pixel_t off_y = 0_px;
					pixel_t static_x = 0_px;
					pixel_t static_y = 0_px;
					pixel_t scroll_x = 0_px;
					pixel_t scroll_y = 0_px;
					html::margins margins;
					// a fixed box among its own positioned boxes, at any depth: those are listed again on every pass
					bool fixed_below = false;
					bool static_other_edge = false;

					bool same_inputs(const placement_key& o) const
					{
						return valid && o.valid && generation == o.generation && epoch == o.epoch && parent_epoch == o.parent_epoch &&
						       cb == o.cb && viewport == o.viewport && parent_box == o.parent_box && off_x == o.off_x && off_y == o.off_y &&
						       static_x == o.static_x && static_y == o.static_y && static_other_edge == o.static_other_edge &&
						       scroll_x == o.scroll_x && scroll_y == o.scroll_y;
					}
			};

			// what calc_document_size found for a large subtree, for these inputs and m_pos
			struct doc_extent
			{
					unsigned epoch = 0;
					pixel_t x;
					pixel_t y;
					pixel_t pos_x;
					pixel_t pos_y;
					pixel_t width;
					pixel_t height;
			};

			// a box that is no containing block of its own placement (relative, sticky): when its positioned boxes were
			// last placed, for skipping them while nothing in it changed
			struct subtree_placed
			{
					unsigned at = 0;
					unsigned scroll_moves = 0;
					int generation = 0;
			};

			// A fixed box whose containing block is an ancestor with a transform: m_pos is still in viewport coordinates,
			// those of the viewport as it was scrolled at the layout. The box scrolls with the page from there.
			struct held_position
			{
					bool held = false;
					pixel_t left = 0_px;
					pixel_t top = 0_px;
			};

			// allocated on first write, so text items (one per word) don't carry it
			struct cold_state
			{
					static_render static_pos;
					held_position held;
					doc_extent extent;
					subtree_placed subtree;
					placement_key placed;
					layout_cache layout;
					std::vector<layout_cache> measure;
					std::vector<intrinsic_cache> intrinsic;
					// relative_heights_inside() of this layout generation, until something inside changes
					int heights_generation = -1;
					bool relative_heights = false;
			};

			std::unique_ptr<cold_state> m_cold;

			cold_state& cold()
			{
				if(!m_cold) m_cold = std::make_unique<cold_state>();
				return *m_cold;
			}

			const cold_state& cold_or_empty() const
			{
				static const cold_state empty;
				return m_cold ? *m_cold : empty;
			}

			// content box
			void resolve_width_keywords(const containing_block_context& cb_context, containing_block_context& ret);
			// the default lays the content out at zero and unlimited width
			virtual void compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
			                               pixel_t& max_content, pixel_t& content_min);
			// content-box widths to margin-box contributions; call calc_outlines first
			void finish_intrinsic(pixel_t content_min_width, pixel_t content_max_width, pixel_t& min_content, pixel_t& max_content,
			                      pixel_t& content_min);
			bool size_contained() const;
			static pixel_t contain_intrinsic(const css_length& l);
			pixel_t contain_intrinsic_width() const;
			pixel_t contain_intrinsic_height() const;
			void remember_size(const containing_block_context& cb);
			void check_collapsed_through();
			void apply_size_containment(rendered_width& ret, const containing_block_context& cb);
			void compressible_min(pixel_t& min_content) const;
			bool compressible_control() const;
			static std::string intrinsic_path(const std::shared_ptr<element>& el);
			// before a layout or a restored one, while measuring
			void note_moved();
			// after its content is laid out
			void note_laid_out();
			bool moved_inside() const;
			bool restore_layout(const layout_cache& c, pixel_t x, pixel_t y, const containing_block_context& cb, bool second_pass);
			bool same_layout_height(const layout_cache& c, const containing_block_context& cb, pixel_t& height);
			// a layout kept by measuring, while only sizes are asked for
			const layout_cache* restore_measured(pixel_t x, pixel_t y, const containing_block_context& cb, bool second_pass,
			                                     bool float_free);
			void keep_measured(const layout_cache& lc);

			// the content is laid out the same whatever height the box is given
			virtual bool content_ignores_height() const { return false; }

			// a box given the height its content made is laid out as it was with an auto height
			virtual bool fits_own_height() const { return false; }

			// its content is laid out for real even while it is measured
			virtual bool lays_out_whole() const { return false; }

			// some box inside has a height that depends on its container's
			bool relative_heights_inside();

			containing_block_context calculate_containing_block_context(const containing_block_context& cb_context);
			void calc_cb_length(const css_length& len, pixel_t percent_base, containing_block_context::typed_pixel& out_value,
			                    bool height = false) const;
			void aspect_ratio_intrinsic(const containing_block_context& cb, pixel_t& min_content, pixel_t& max_content);
			bool is_indefinite_percentage(const css_length& len, const containing_block_context& cb_context) const;

			virtual rendered_width _render(pixel_t /*x*/, pixel_t /*y*/, const containing_block_context& /*containing_block_size*/,
			                               formatting_context* /*fmt_ctx*/, bool /*second_pass = false*/)
			{
				return {0_px, 0_px};
			}

			rendered_width render_vertical(pixel_t x, pixel_t y, const containing_block_context& containing_block_size,
			                               formatting_context* fmt_ctx, bool second_pass, int vdir);
			rendered_width render_own_context(pixel_t x, pixel_t y, const containing_block_context& containing_block_size,
			                                  formatting_context* fmt_ctx, bool second_pass, bool dmg_was_dirty);
			void store_layout(layout_cache& lc, pixel_t x, pixel_t y, const containing_block_context& cb, const rendered_width& ret,
			                  bool second_pass) const;
			void draw_columns(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, draw_flag flag, int zindex);

			// the state of one pass, each in the .cpp that uses it
			struct calc_sizer;
			struct context_sizer;
			struct child_hit;
			struct children_painter;
			struct damage_step;
			struct damage_check;
			struct ink_area;
			struct layer_painter;

		public:
			YH_NO_UNIQUE_ADDRESS live_count<live_kind::render_item> m_live_count;

			explicit render_item(std::shared_ptr<element> src_el);

			// render items created so far in all documents; a new one may be positioned
			static uint64_t created() { return s_created.load(std::memory_order_relaxed); }

			static inline std::atomic<uint64_t> s_created{0};
			static inline std::atomic<uint32_t> s_serial{1};

			virtual ~render_item()
			{
				if(m_box) s_box_parts.fetch_sub(1, std::memory_order_relaxed);
			}

			// items that have a box part now, in any document (diagnostics: text items should have none)
			static long box_parts() { return s_box_parts.load(std::memory_order_relaxed); }

			static inline std::atomic<long> s_box_parts{0};

			// flow parts made so far (diagnostics)
			static long flow_parts() { return s_flow_parts.load(std::memory_order_relaxed); }

			static inline std::atomic<long> s_flow_parts{0};

			bool resolving_keywords() const { return fx().m_resolving_keywords; }

			void set_scroll_view(std::shared_ptr<scroll_view> view) { fxw().m_scroll_view = std::move(view); }

			const std::shared_ptr<scroll_view>& get_scroll_view() const { return fx().m_scroll_view; }

			bool uses_scrollbar() const { return fx().m_sb_v_used; }

			void use_scrollbar() { fxw().m_sb_v_used = true; }

			// part of the padding
			pixel_t scrollbar_v() const { return fx().m_sb_v; }

			pixel_t scrollbar_h() const { return fx().m_sb_h; }

			enum scrollbar_part
			{
				sb_none,
				sb_v_thumb,
				sb_v_before,
				sb_v_after,
				sb_up,
				sb_down, // before/after: track on each side of the thumb
				sb_h_thumb,
				sb_h_before,
				sb_h_after,
				sb_left,
				sb_right,
				sb_corner,
				sb_resizer, // the grip of a box with resize
			};

			struct scrollbar_parts
			{
					// empty if absent
					position vbar;
					position hbar;
					position corner;
					position up;
					position down;
					position left;
					position right;
					position vthumb;
					position hthumb;
					// where the thumbs move
					position vtrack;
					position htrack;
			};

			bool get_scrollbar_parts(scrollbar_parts& p, pixel_t x, pixel_t y) const;
			// x, y and parts in document coordinates
			int scrollbar_part_at(pixel_t x, pixel_t y, scrollbar_parts* parts = nullptr) const;

			bool has_scrollbars() const { return fx().m_sb_v > 0_px || fx().m_sb_h > 0_px; }

			// resize: the user drags the grip in the corner of a box that clips its content, and the box gets that size as
			// its inline width and height. resizer_axes(): bit 0 the width, bit 1 the height, 0 for a box without a grip.
			bool has_resizer() const { return css().get_resize() != 0; }

			int resizer_axes() const;
			bool resizer_box(position& rc, pixel_t x, pixel_t y) const; // x, y: as get_scrollbar_parts()

			bool has_auto_scrollbars() const { return fx().m_sb_v_auto || fx().m_sb_h_auto; }

			void draw_scrollbars(uint_ptr hdc, pixel_t x, pixel_t y) const; // and the resize grip
			void draw_resizer(uint_ptr hdc, pixel_t x, pixel_t y) const;

			void mark_layout_dirty()
			{
				if(layout_log_on()) log_layout_dirty();
				m_out_of_flow = false;

				// items that aren't block formatting contexts are never cleaned, so mark every ancestor
				for(auto ri = shared_from_this(); ri; ri = ri->parent())
				{
					ri->m_layout_dirty = true;
					ri->m_ext_dirty = true;
					ri->m_place_mod = s_place_clock.load(std::memory_order_relaxed);
					ri->m_lists_mod = s_lists_clock.load(std::memory_order_relaxed);
					ri->fx_set(&flow_part::m_balance_valid, false);

					if(ri->m_cold)
					{
						ri->m_cold->measure.clear();
						ri->m_cold->intrinsic.clear();
						ri->m_cold->heights_generation = -1;
					}
				}
			}

			// an absolute or fixed child came or went: the flow stays as it is
			void out_of_flow_changed();
			// laid out again after it, the box would have the same scrollbars
			bool scrollbars_stay();

			// its automatic scrollbar appeared: the boxes around may be wider, its own layouts at a given width stay
			void mark_scrollbar_shown();

			bool is_layout_dirty() const { return m_layout_dirty; }

			// the next render() lays this box out even at the same containing block; its measured sizes stay
			void layout_again() { m_layout_dirty = true; }

			// YURBA_HTML_LAYOUTLOG=file
			static bool layout_log_on();
			void log_layout_dirty();
			void log_layout_time(double ms, const char* why);
			bool can_hit() const;

			void resolve_calc_size(const containing_block_context& cb);
			void calc_size_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
			                         pixel_t& max_content, pixel_t& content_min);
			void drop_layout_caches();
			pixel_t table_least(const containing_block_context& cb, pixel_t min_content);
			bool calc_size_stale(const containing_block_context& cb) const;
			rendered_width render_calc_sized(pixel_t x, pixel_t y, const containing_block_context& cb, formatting_context* fmt_ctx,
			                                 bool second_pass);

			bool no_start_edge() const { return bx().m_no_start_edge; }

			bool no_end_edge() const { return bx().m_no_end_edge; }

			void scrolled();
			void track_escaped(const std::shared_ptr<render_item>& box);
			bool escaped(const render_item* box) const;
			// clipped by a box between it and this containing block
			bool anchor_clipped(const std::shared_ptr<render_item>& anchor) const;

			pixel_t get_scroll_left() const { return fx().m_scroll_view ? fx().m_scroll_view->get_left() : 0_px; }

			pixel_t get_scroll_top() const { return fx().m_scroll_view ? fx().m_scroll_view->get_top() : 0_px; }

			void scroll_box(position& box) const
			{
				if(fx().m_scroll_view)
				{
					box.x -= fx().m_scroll_view->get_left();
					box.y -= fx().m_scroll_view->get_top();
				}
			}

			pixel_t h_scroll(pixel_t dx)
			{
				pixel_t moved = fx().m_scroll_view ? fx().m_scroll_view->h_scroll(dx) : 0_px;
				if(moved != 0_px) scrolled();

				return moved;
			}

			pixel_t v_scroll(pixel_t dy)
			{
				pixel_t moved = fx().m_scroll_view ? fx().m_scroll_view->v_scroll(dy) : 0_px;
				if(moved != 0_px) scrolled();

				return moved;
			}

			// user scrolling only; overflow: hidden boxes scroll only from scripts
			bool is_h_scrollable(const pixel_t dx) const
			{
				return fx().m_scroll_view && css().get_overflow() != overflow_hidden ? fx().m_scroll_view->is_h_scrollable(dx) : false;
			}

			bool is_v_scrollable(const pixel_t dy) const
			{
				return fx().m_scroll_view && css().get_overflow() != overflow_hidden ? fx().m_scroll_view->is_v_scrollable(dy) : false;
			}

			// flex and grid items by order; store holds the list when it differs
			const std::list<std::shared_ptr<render_item>>& paint_order(std::list<std::shared_ptr<render_item>>& store) const;

			std::list<std::shared_ptr<render_item>>& children()
			{
				note_positioned_below();
				return m_children;
			}

			const std::list<std::shared_ptr<render_item>>& children() const { return m_children; }

			position& pos() { return m_pos; }

			const position& pos() const { return m_pos; }

			position calc_placement(int x = 0, int y = 0) const
			{
				position pos = m_pos;
				pos.x += pixel_t(x) - get_scroll_left();
				pos.y += pixel_t(y) - get_scroll_top();
				return pos;
			}

			bool skip() const { return m_skip; }

			void skip(bool val) { m_skip = val; }

			pixel_t right() const { return left() + width(); }

			pixel_t left() const { return m_pos.left() - bx().m_margins.left - bx().m_padding.left - bx().m_borders.left; }

			pixel_t top() const { return m_pos.top() - bx().m_margins.top - bx().m_padding.top - bx().m_borders.top; }

			pixel_t bottom() const { return top() + height(); }

			pixel_t height() const { return m_pos.height + bx().m_margins.height() + bx().m_padding.height() + bx().m_borders.height(); }

			pixel_t width() const { return m_pos.width + bx().m_margins.width() + bx().m_padding.width() + bx().m_borders.width(); }

			pixel_t padding_top() const { return bx().m_padding.top; }

			pixel_t padding_bottom() const { return bx().m_padding.bottom; }

			pixel_t padding_left() const { return bx().m_padding.left; }

			pixel_t padding_right() const { return bx().m_padding.right; }

			pixel_t border_top() const { return bx().m_borders.top; }

			pixel_t border_bottom() const { return bx().m_borders.bottom; }

			pixel_t border_left() const { return bx().m_borders.left; }

			pixel_t border_right() const { return bx().m_borders.right; }

			pixel_t margin_top() const { return bx().m_margins.top; }

			pixel_t margin_bottom() const { return bx().m_margins.bottom; }

			pixel_t margin_left() const { return bx().m_margins.left; }

			pixel_t margin_right() const { return bx().m_margins.right; }

			std::shared_ptr<render_item> parent() const { return m_parent.lock(); }

			// parent() without taking a reference
			render_item* parent_ptr() const { return m_parent.expired() ? nullptr : m_parent_raw; }

			const margins& get_margins() const { return bx().m_margins; }

			// to change them; makes the box part
			margins& margins_w() { return bxw().m_margins; }

			const margins& get_paddings() const { return bx().m_padding; }

			const margins& get_borders() const { return bx().m_borders; }

			pixel_t content_offset_top() const { return bx().m_margins.top + bx().m_padding.top + bx().m_borders.top; }

			pixel_t content_offset_bottom() const { return bx().m_margins.bottom + bx().m_padding.bottom + bx().m_borders.bottom; }

			pixel_t content_offset_left() const { return bx().m_margins.left + bx().m_padding.left + bx().m_borders.left; }

			pixel_t content_offset_right() const { return bx().m_margins.right + bx().m_padding.right + bx().m_borders.right; }

			pixel_t content_offset_width() const { return content_offset_left() + content_offset_right(); }

			pixel_t content_offset_height() const { return content_offset_top() + content_offset_bottom(); }

			// The legend in the top border of a fieldset, null without one. m_borders.top goes down to the end of it, and
			// what this adds to the border of the style, the room, is a part of the CSS height.
			std::shared_ptr<render_item> legend_box() const;

			pixel_t legend_room() const { return m_fieldset ? fieldset_room() : 0_px; }

			// the legend, if it isn't drawn as the other children are: it isn't clipped, scrolled or cut into columns
			std::shared_ptr<render_item> legend_apart() const
			{
				return m_fieldset && (clips_overflow() || fx().m_multicol) ? legend_box() : nullptr;
			}

			// what is around the CSS width: the room of a scrollbar is inside it
			pixel_t render_offset_left() const
			{
				if(css().get_box_sizing() == box_sizing_content_box)
				{
					return bx().m_margins.left + bx().m_borders.left + bx().m_padding.left - fx().m_sb_vl;
				}

				return bx().m_margins.left;
			}

			pixel_t render_offset_right() const
			{
				if(css().get_box_sizing() == box_sizing_content_box)
				{
					return bx().m_margins.right + bx().m_borders.right + bx().m_padding.right - (fx().m_sb_v - fx().m_sb_vl);
				}

				return bx().m_margins.right;
			}

			pixel_t render_offset_width() const { return render_offset_left() + render_offset_right(); }

			pixel_t render_offset_top() const
			{
				if(css().get_box_sizing() == box_sizing_content_box)
				{
					return bx().m_margins.top + bx().m_borders.top + bx().m_padding.top - legend_room();
				}

				return bx().m_margins.top;
			}

			pixel_t render_offset_bottom() const
			{
				if(css().get_box_sizing() == box_sizing_content_box)
				{
					return bx().m_margins.bottom + bx().m_borders.bottom + bx().m_padding.bottom - fx().m_sb_h;
				}

				return bx().m_margins.bottom;
			}

			pixel_t render_offset_height() const { return render_offset_top() + render_offset_bottom(); }

			pixel_t box_sizing_left() const
			{
				if(css().get_box_sizing() == box_sizing_border_box)
				{
					return bx().m_padding.left + bx().m_borders.left;
				}

				return fx().m_sb_vl;
			}

			pixel_t box_sizing_right() const
			{
				if(css().get_box_sizing() == box_sizing_border_box)
				{
					return bx().m_padding.right + bx().m_borders.right;
				}

				// a scrollbar takes its room from the content box
				return fx().m_sb_v - fx().m_sb_vl;
			}

			pixel_t box_sizing_width() const { return box_sizing_left() + box_sizing_right(); }

			pixel_t box_sizing_top() const
			{
				if(css().get_box_sizing() == box_sizing_border_box)
				{
					return bx().m_padding.top + bx().m_borders.top;
				}

				return legend_room();
			}

			pixel_t box_sizing_bottom() const
			{
				if(css().get_box_sizing() == box_sizing_border_box)
				{
					return bx().m_padding.bottom + bx().m_borders.bottom;
				}

				return fx().m_sb_h;
			}

			pixel_t box_sizing_height() const { return box_sizing_top() + box_sizing_bottom(); }

			// self_size has the box-sizing box's height; children need the content box's
			containing_block_context children_cb(const containing_block_context& self_size) const
			{
				containing_block_context cb = self_size;

				// a percentage height is already resolved here
				if(cb.height.type == containing_block_context::cbc_value_type_absolute ||
				   (cb.height.type == containing_block_context::cbc_value_type_percentage && cb.height.value > 0_px))
				{
					cb.height.value = std::max(0_px, cb.height.value - box_sizing_height());
				}

				return cb;
			}

			void parent(const std::shared_ptr<render_item>& par)
			{
				m_parent = par;
				m_parent_raw = par.get();
			}

			void take_parent_of(const render_item& other)
			{
				m_parent = other.m_parent;
				m_parent_raw = other.m_parent_raw;
			}

			const std::shared_ptr<element>& src_el() const { return m_element; }

			const css_properties& css() const { return m_element->css(); }

			void add_child(const std::shared_ptr<render_item>& ri)
			{
				note_positioned_below();
				m_children.push_back(ri);
				ri->parent(shared_from_this());
			}

			bool is_root() const { return m_parent.expired(); }

			bool collapse_top_margin() const
			{
				return bx().m_borders.top == 0_px && bx().m_padding.top == 0_px && m_element->in_normal_flow() &&
				       m_element->css().get_float() == float_none && bx().m_margins.top >= 0_px && !is_flex_item() && !is_grid_item() &&
				       !is_root() && !is_one_of(css().get_overflow(), overflow_hidden, overflow_scroll, overflow_auto) &&
				       !css().is_independent_fc() && !css().is_multicol() && m_element->tag() != _fieldset_;
			}

			bool collapse_bottom_margin() const
			{
				return bx().m_borders.bottom == 0_px && bx().m_padding.bottom == 0_px && m_element->in_normal_flow() &&
				       m_element->css().get_float() == float_none && bx().m_margins.bottom >= 0_px && !is_root() && !is_flex_item() &&
				       !is_grid_item() && !is_one_of(css().get_overflow(), overflow_hidden, overflow_scroll, overflow_auto) &&
				       !css().is_independent_fc() && !css().is_multicol() && m_element->tag() != _fieldset_;
			}

			bool is_visible() const
			{
				if(m_skip || m_force_hidden || src_el()->css().get_display() == display_none) return false;

				// an anonymous box's style is a copy that animations and restyles don't update
				const element* el = src_el().get();
				while(el->is_anonymous() && el->parent())
					el = el->parent().get();

				return el->css().get_visibility() == visibility_visible;
			}

			// Vertical writing modes are laid out horizontally and drawn rotated (+1 clockwise, -1 counter). m_pos and
			// the outlines are physical.
			// vertical-lr: children mirrored in the block axis
			void flip_block_axis();
			int vertical_flow() const;
			void init_outlines();
			transform_matrix vertical_matrix(pixel_t x, pixel_t y) const;

			// drawn as one layer at the stacking context's z-index 0 level
			bool is_layer() const
			{
				return fx().m_vertical != 0 || src_el()->css().get_opacity() < 1.0f || !src_el()->css().get_transform().empty() ||
				       src_el()->css().has_mask() || !src_el()->css().get_filter().empty() ||
				       !src_el()->css().get_backdrop_filter().empty() || src_el()->css().get_mix_blend_mode() != mix_blend_mode_normal ||
				       !src_el()->css().get_clip_path().empty();
			}

			bool clips_overflow() const
			{
				return src_el()->css().get_overflow() > overflow_visible || src_el()->css().overflow_clip_x() ||
				       src_el()->css().overflow_clip_y() || src_el()->css().paint_clip();
			}

			bool is_z_index_item() const
			{
				if(src_el()->css().is_z_index_auto() || src_el()->is_positioned()) return false;

				auto parent = src_el()->parent();
				if(!parent) return false;

				auto display = parent->css().get_display();
				return display == display_flex || display == display_inline_flex || display == display_grid ||
				       display == display_inline_grid;
			}

			// also contains absolute descendants when not positioned
			bool contains_fixed() const
			{
				const auto& c = src_el()->css();
				return !c.get_transform().empty() || !c.get_filter().empty() || !c.get_backdrop_filter().empty() || c.contains_layout() ||
				       c.extra_containing_block();
			}

			bool contains_absolute() const
			{
				return src_el()->css().get_position() != element_position_static || is_root() || contains_fixed();
			}

			// an absolute box, or one holding an absolute box it doesn't contain
			bool escapes_as_absolute() const
			{
				return src_el()->css().get_position() == element_position_absolute || (m_ink_abs && !contains_absolute());
			}

			// how many ancestor overflow clips don't apply to this absolute box
			int escaped_clips() const;

			bool is_painted_positioned() const
			{
				return src_el()->is_positioned() || is_layer() || is_z_index_item() || src_el()->css().contains_layout() ||
				       src_el()->css().extra_stacking_context();
			}

			int paint_z_index() const
			{
				// the top layer is ordered by when elements were shown
				if(src_el()->top_layer_box()) return INT_MAX;

				return src_el()->is_positioned() || is_z_index_item() ? src_el()->css().get_z_index() : 0;
			}

			bool creates_stacking_context() const
			{
				if(is_root() || is_layer()) return true;

				auto position = src_el()->css().get_position();
				if(position == element_position_fixed || position == element_position_sticky) return true;
				if(src_el()->css().contains_layout() || src_el()->css().extra_stacking_context()) return true;

				return (src_el()->is_positioned() && !src_el()->css().is_z_index_auto()) || is_z_index_item();
			}

			// walks descendants: a layer's positioned descendants sit in their containing block's fx().m_positioned
			void collect_z_indexes(std::vector<int>& z_indexes) const
			{
				for(const auto& el : m_children)
				{
					if(el->m_text_leaf) continue;
					if(el->is_painted_positioned()) z_indexes.push_back(el->paint_z_index());
					if(!el->creates_stacking_context()) el->collect_z_indexes(z_indexes);
				}
			}

			// the same from the positioned lists; false: they don't tell
			bool listed_z_indexes(std::vector<int>& z_indexes) const;

			const std::vector<int>& painted_z_indexes();
			// The children a draw_positioned pass for zindex visits, in tree order: that value's stacking contexts and the
			// children that are no stacking context. null list: walk them all. The result keeps the list alive.
			using z_pass_list = std::vector<const std::shared_ptr<render_item>*>;
			struct z_passes;
			std::shared_ptr<z_passes> z_pass(int zindex, bool tree_order, const z_pass_list*& list);
			void draw_layer(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip);
			void draw_layer_content(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip);
			void set_clip_path(pixel_t x, pixel_t y);
			void draw_mask(uint_ptr hdc, pixel_t x, pixel_t y);
			// m_pos coordinates, shadows and transforms included
			position ink_bounds(bool local = false);
			bool in_flow_cacheable() const;
			// area in m_pos coordinates
			void visit_area(const position& area, const std::function<void(const std::shared_ptr<render_item>&)>& cb);

			void note_extent_change()
			{
				for(render_item* p = this; p && !p->m_ext_dirty; p = p->parent_ptr())
					p->m_ext_dirty = true;

				const unsigned now = s_place_clock.load(std::memory_order_relaxed);
				for(render_item* p = this; p && p->m_place_mod != now; p = p->parent_ptr())
					p->m_place_mod = now;
			}

			// tree updates and other changes the flags don't follow drop every kept extent
			static void drop_extents() { s_ext_epoch++; }

			void invalidate_ink()
			{
				note_extent_change();
				if(m_ink_dirty && m_dmg_dirty) return;

				m_ink_dirty = true;
				m_dmg_dirty = true;

				for(auto p = parent_ptr(); p && !(p->m_ink_dirty && p->m_dmg_dirty); p = p->parent_ptr())
				{
					p->m_ink_dirty = true;
					p->m_dmg_dirty = true;
				}
			}

			void note_restyled()
			{
				note_extent_change();
				m_dmg_restyled = true;

				for(render_item* p = this; p && !p->m_dmg_inside; p = p->parent_ptr())
					p->m_dmg_inside = true;
			}

			bool damage_marked() const { return m_dmg_dirty || m_dmg_inside; }

			// (ox, oy): the parent's content box. fresh: a new subtree with nothing to compare. settled: nothing around the box
			// was laid out, so it is where it was. Returns the subtree's area.
			position update_damage(layout_damage& d, pixel_t ox, pixel_t oy, bool in_fixed, bool fresh, bool settled);
			static bool damage_check_on();
			void check_damage(layout_damage& d);
			size_t subtree_paint_signature() const;
			// visibility: hidden here and in every box under it: nothing of the subtree paints
			bool subtree_invisible() const;
			// For a cached filter result: changes whenever anything its subtree draws may have changed, 0 when that
			// can't be told (text, images, scrolling, animations, more than a few boxes)
			uint64_t filter_content_version() const;
			// without children, m_pos coordinates
			position self_ink_bounds(bool& unbounded);
			// what the item's text paints when it is in this box: its glyphs, decorations and shadows
			position text_ink(const position& box) const;
			void clear_damage_marks();

			// What a box painted at the last damage check, taken from an old box before a rebuild frees it
			struct damage_state
			{
					position self;
					position tree;
					unsigned epoch = 0;
					bool in_fixed = false;
					bool overlay = false;
					bool hidden = false;
					bool kids_known = false;
					bool overlay_kids_known = false;
					bool restyled = false;
					uint32_t parts = 0;
					size_t children = 0;
					size_t paint_sig = 0;
					std::vector<dmg_kid> kids;
					pixel_t scroll_x = 0_px;
					pixel_t scroll_y = 0_px;
			};

			damage_state damage_snapshot() const;

			uint32_t serial() const { return m_serial; }

			// of a line item (render_text::line_pieces): what its piece i painted, its part of the line
			damage_state line_piece_damage(size_t i) const;
			// A rebuild made this box for an element that had old: it takes what old painted at the last damage check,
			// so the check compares with that instead of repainting the box as new (and the view, if it holds layers).
			void adopt_damage(const damage_state& old);
			// After a rebuild replaced children: a box whose children are the same elements as at the last check, each
			// replaced box in place of the one it replaced (was: new box -> the old box's m_serial), keeps them as unchanged.
			void dmg_children_replaced(const std::unordered_map<const render_item*, uint32_t>& was);

			// without the element's own transform
			position ink_bounds_local() { return ink_bounds(true); }

			bool is_flex_item() const
			{
				auto par = parent();
				return par && (par->css().get_display() == display_inline_flex || par->css().get_display() == display_flex);
			}

			bool is_grid_item() const
			{
				auto par = parent();
				return par && (par->css().get_display() == display_inline_grid || par->css().get_display() == display_grid);
			}

			// CSS 2.2 §8.3.1: adjoining margins collapse to the largest positive plus the most negative.
			struct margin_strut
			{
					pixel_t pos = 0_px;
					pixel_t neg = 0_px;

					void add(pixel_t m)
					{
						if(m > 0_px)
							pos = std::max(pos, m);
						else
							neg = std::min(neg, m);
					}

					void add(const margin_strut& o)
					{
						pos = std::max(pos, o.pos);
						neg = std::min(neg, o.neg);
					}

					pixel_t sum() const { return pos + neg; }

					bool empty() const { return pos == 0_px && neg == 0_px; }

					bool operator==(const margin_strut& o) const { return pos == o.pos && neg == o.neg; }
			};

			// margins adjoining the top margin edge, known before layout
			virtual margin_strut top_strut(pixel_t cb_width);
			// the same after calc_outlines(cb_width)
			virtual margin_strut adjoined_top(pixel_t cb_width);
			virtual bool predict_empty(pixel_t cb_width);
			virtual margin_strut through_strut(pixel_t cb_width, bool own_bottom = true);
			bool margins_adjoin_children(bool top, const containing_block_context* self_size = nullptr) const;

			// For the block flow of the parent. An in-flow child laid out in the plain way keeps its top strut with its
			// layout; while the child is clean, place_kept puts it in its place instead of render().
			void keep_flow(const margin_strut& top, pixel_t cb_width, bool floats_before);
			bool kept_flow(margin_strut& top, pixel_t cb_width, bool floats_before) const;
			// kids: the containing block of relative offsets. false: render() is needed, nothing changed.
			bool place_kept(pixel_t x, pixel_t y, const containing_block_context& cb, const containing_block_context& kids,
			                const formatting_context& fmt_ctx, rendered_width& width);

			rendered_width render(pixel_t x, pixel_t y, const containing_block_context& containing_block_size, formatting_context* fmt_ctx,
			                      bool second_pass = false);
			// may leave descendants in another render's state, so a final render() must follow
			rendered_width measure(pixel_t x, pixel_t y, const containing_block_context& containing_block_size, formatting_context* fmt_ctx,
			                       bool second_pass = false);

			// margin-box contributions; cb resolves padding and margin percentages
			struct intrinsic_sizes
			{
					pixel_t min_content = 0_px;
					pixel_t max_content = 0_px;
					// min-content of the content even with a definite width
					pixel_t content_min = 0_px;
					// content box, ignoring width, min-width and max-width
					pixel_t box_min = 0_px;
					pixel_t box_max = 0_px;
			};

			intrinsic_sizes intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx);
			// YURBA_HTML_INTRINSIC_USE=float,inline,flex,abspos,keywords,flexbox,gridbox (default all)
			static bool intrinsic_used(const char* what);
			static const char* intrinsic_trace();

			// stretch is -webkit-fill-available
			static bool is_stretch(const css_length& l) { return l.is_predefined() && l.predef() == width_stretch; }

			static bool is_content_keyword(const css_length& l)
			{
				return l.is_predefined() && l.predef() >= width_min_content && l.predef() <= width_fit_content;
			}

			bool width_keyword_resolved() const;
			// box: margin-box width; percentages still resolve against cb
			rendered_width render_fit(pixel_t x, pixel_t y, const containing_block_context& cb, pixel_t box, formatting_context* fmt_ctx);
			bool fits_by_intrinsic() const;

			virtual bool computes_intrinsic() const { return true; }

			static bool measuring_min_content() { return s_min_content_depth > 0; }

			static thread_local int s_min_content_depth;
			// inside measure(): the caller reads this box's size and nothing inside it
			static thread_local bool s_size_only;

			struct size_only_scope
			{
					const bool before = s_size_only;

					explicit size_only_scope(bool on) { s_size_only = on; }

					~size_only_scope() { s_size_only = before; }

					size_only_scope(const size_only_scope&) = delete;
					size_only_scope& operator=(const size_only_scope&) = delete;
			};

			// set while a box decides on its auto scrollbars in the middle of its layout
			static thread_local int s_scrollbar_probe_depth;
			static inline std::atomic<unsigned> s_ext_epoch{1};
			static inline std::atomic<unsigned> s_place_clock{1};
			static inline std::atomic<unsigned> s_lists_clock{1};
			// YURBA_HTML_LAYOUTLOG: boxes render_positioned visited, solved and kept with their subtrees, this pass
			static inline thread_local int s_place_stats[3] = {};
			void calc_document_size_self(html::size& sz, pixel_t x, pixel_t y);
			void apply_relative_shift(const containing_block_context& containing_block_size);
			void calc_outlines(pixel_t parent_width);
			// call after calc_outlines
			void add_scrollbar_room();
			// true if the bars changed and the box was laid out again
			bool update_auto_scrollbars();
			void start_scrollbar(const containing_block_context& cb);
			void finish_scrollbar(const containing_block_context& cb);
			std::string scrollbar_shape() const;
			bool as_tall_as_content(const containing_block_context& cb) const;
			pixel_t calc_auto_margins(pixel_t parent_width); // returns left margin

			virtual std::shared_ptr<render_item> init();

			// the tree is made anew without this item: styles that layout changed in the elements go back
			virtual void before_rebuild() {}

			virtual void apply_vertical_align() {}

			// from the element's top
			virtual pixel_t get_first_baseline() { return height() - margin_bottom(); }

			virtual pixel_t get_last_baseline() { return height() - margin_bottom(); }

			// false if there's no line box; the caller then uses the bottom margin edge
			virtual bool line_baseline(bool /*last*/, pixel_t& /*bl*/) { return false; }

			// form controls keep their text baseline despite CSS 2; matches Chrome
			bool baseline_is_bottom_edge() const;
			bool is_hanging_space() const;

			virtual std::shared_ptr<render_item> clone() { return new_render<render_item>(src_el()); }

			std::tuple<std::shared_ptr<html::render_item>, std::shared_ptr<html::render_item>, std::shared_ptr<html::render_item>>
			split_inlines();
			// all: also walks the subtrees that had nothing to list the last time
			bool fetch_positioned(bool all);

			void note_positioned_below()
			{
				for(render_item* p = this; p && p->m_none_positioned; p = p->parent_ptr())
					p->m_none_positioned = false;

				const unsigned now = s_lists_clock.load(std::memory_order_relaxed);
				for(render_item* p = this; p && p->m_lists_mod != now; p = p->parent_ptr())
					p->m_lists_mod = now;
			}

			// the boxes in each list, in any order: YURBA_HTML_EXTENT_CHECK compares kept lists with fetched ones
			uint64_t positioned_lists_signature() const;
			// for YURBA_HTML_EXTENT_CHECK: each box's positioned list, and one as "path: [element] ..." text
			using positioned_lists = std::map<const render_item*, std::vector<std::shared_ptr<render_item>>>;
			void positioned_lists_dump(positioned_lists& out) const;
			static std::string positioned_list_text(const render_item* owner, const std::vector<std::shared_ptr<render_item>>& list);
			void render_positioned(render_type rt = render_all);
			struct abspos;
			void place_inner_positioned(const std::shared_ptr<render_item>& el, bool placed, bool kept);

			// x is where the box starts; other_edge: where it ends, between words that run against the block's direction
			void defer_static_render(pixel_t x, pixel_t y, const containing_block_context& cb, bool other_edge = false)
			{
				m_out_of_flow = true;
				auto& r = cold().static_pos;
				r.pending = true;
				r.x = x;
				r.y = y;
				r.cb = cb;
				r.other_edge = other_edge;
			}

			void set_static_position(pixel_t x, pixel_t y)
			{
				cold().static_pos.x = x;
				cold().static_pos.y = y;
				cold().static_pos.other_edge = false;
			}

			// a table cell's vertical-align moves its content
			void shift_static_position(pixel_t dy) { cold().static_pos.y += dy; }

			// avail, cb_width < 0: use the in-flow parent
			void do_static_render(pixel_t avail = -1_px, pixel_t cb_width = -1_px);
			// in this box's padding box, or the viewport with to_viewport
			std::tuple<pixel_t, pixel_t> element_static_offset(const std::shared_ptr<html::render_item>& el, bool to_viewport);

			// area in padding-box coordinates
			virtual bool containing_block_area(const std::shared_ptr<render_item>& /*el*/, position& /*area*/) { return false; }

			void add_positioned(const std::shared_ptr<html::render_item>& el);
			void get_redraw_box(html::position& pos, pixel_t x = 0_px, pixel_t y = 0_px);
			// (x, y): the m_pos origin; any is set if acc is valid. Fixed descendants have layers of their own and are left
			// out, except inside a fixed box (in_fixed), whose layer draws them: a dialog's full-window scrim is a fixed
			// child of the fixed dialog.
			void painted_bounds(position& acc, bool& any, pixel_t x = 0_px, pixel_t y = 0_px, bool in_fixed = false);
			void calc_document_size(html::size& sz, pixel_t x = 0_px, pixel_t y = 0_px);
			// without this box's transform
			void calc_document_size_raw(html::size& sz, pixel_t x, pixel_t y);
			// content-box size
			size scrollable_content_size();
			// the scroll view's extent measured again, as the document size pass does; nothing is laid out
			void update_scroll_extent();
			// 0 or negative
			pixel_t left_overflow() const;

			// Multicol content is laid out as one column, then shown in parts: [start, end) of that layout moved to
			// (x, top). Drawing, hit testing and placements apply the move.
			struct multicol_part
			{
					pixel_t start = 0_px;
					pixel_t end = 0_px;
					pixel_t x = 0_px;
					pixel_t top = 0_px;
					bool spanner = false;
			};

			struct multicol_set
			{
					pixel_t top = 0_px;
					pixel_t height = 0_px;
					// range in parts
					size_t first = 0;
					size_t count = 0;
			};

			struct multicol_layout
			{
					pixel_t width = 0_px; // column width
					pixel_t gap = 0_px;
					pixel_t height = 0_px; // of all parts
					std::vector<multicol_part> parts;
					std::vector<multicol_set> sets;
			};

			// without balance, the last set fills up to max_height
			void layout_columns(pixel_t content_height, int count, pixel_t width, pixel_t gap, pixel_t max_height, bool balance);
			// picks the part a little below the top: an inline box's top may be above its line
			void multicol_map(pixel_t& x, pixel_t& y, pixel_t height = 0_px) const;
			// where the columns show an area of the content
			position multicol_ink(const position& ink) const;
			static bool is_column_spanner(const render_item& child);

			// false if the item has no inline boxes
			virtual bool
			for_inline_boxes([[maybe_unused]] const std::function<bool(const position& box, bool first, bool last)>& process) const
			{
				return false;
			}

			virtual void set_inline_boxes(position::vector& /*boxes*/) {};
			virtual void add_inline_box(const position& /*box*/) {};

			virtual int inline_box_count() const { return 0; }

			// moves one line's box of an inline element (a line box moves only its own fragments)
			virtual void shift_inline_box(int /*index*/, pixel_t /*shift*/) {}

			virtual void clear_inline_boxes() {};
			void draw_stacking_context(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, bool with_positioned);
			virtual void draw_children(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, draw_flag flag, int zindex);

			virtual pixel_t get_draw_vertical_offset() { return 0_px; }

			virtual std::shared_ptr<element> get_child_by_point(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y, draw_flag flag,
			                                                    int zindex,
			                                                    const std::function<bool(const std::shared_ptr<render_item>&)>& check);
			std::shared_ptr<element> get_element_by_point(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
			                                              const std::function<bool(const std::shared_ptr<render_item>&)>& check);
			virtual bool is_point_inside(pixel_t x, pixel_t y) const;
			// The element a point of this box is over (x, y in the coordinates of m_pos): the box's element, or what
			// that element has at the point inside itself (a shape of an inline SVG).
			std::shared_ptr<element> hit_target(pixel_t x, pixel_t y);
			void dump(html::dumper& cout);
			// document coordinates
			position get_placement(bool sticky = true) const;
			// box in this item's coordinates, like m_pos
			position placement_of(position box, bool sticky = true) const;
			// of a fixed box: the document position its m_pos starts from
			void fixed_origin(pixel_t& x, pixel_t& y) const;
			// of a fixed box: how far it has scrolled in the viewport since its layout, 0 unless an ancestor holds it
			void fixed_shift(pixel_t& x, pixel_t& y) const;
			position border_box_placement(bool sticky = true) const;
			void sticky_offset(pixel_t& dx, pixel_t& dy) const;

			// For hosts that move a viewport-sticky box themselves; document coordinates of the unshifted border box.
			// For viewport top s, start with v = 0. Bottom inset: if
			// bottom > s + view - inset_bottom then v = max(s + view - inset_bottom - bottom, min(0, room_up)).
			// Top inset: if top + v < s + inset_top then v = min(s + inset_top - top, max(0, room_down)).
			struct sticky_rules
			{
					pixel_t top = 0_px;
					pixel_t bottom = 0_px;
					pixel_t room_up = 0_px;
					pixel_t room_down = 0_px;
					pixel_t inset_top = 0_px;
					pixel_t inset_bottom = 0_px;
					bool has_top = false;
					bool has_bottom = false;
			};

			bool get_sticky_rules(sticky_rules& rules) const;
			bool sticks_to_viewport() const;
			void collect_scroll_boxes(std::vector<std::pair<position, bool>>& out, bool in_fixed);
			// viewport-attached, z-index >= 0, no stacking context above it but the root's
			bool is_overlay_box() const;

			// painted above an overlay box, so it gets its own layer too
			bool is_promoted() const { return m_promoted; }

			transform_matrix own_transform(pixel_t x, pixel_t y) const;

			void set_promoted(bool on) { m_promoted = on; }

			void set_overlay_blocked(bool on) { m_overlay_blocked = on; }

			// a viewport-attached box inside can be composited separately
			bool composites_transparently() const;
			virtual void y_shift(pixel_t delta);

			// content box coordinates
			virtual void line_spans(std::vector<std::pair<pixel_t, pixel_t>>& /*out*/) const {}

			virtual bool has_lines() const { return false; }

			virtual class render_text* text_fragment() { return nullptr; }

			virtual class render_text* as_text() { return nullptr; }

			// a text piece item answers for its piece, other items for their element
			bool is_white_space() const;
			bool is_break() const;
			bool is_space() const;
			void get_rendering_boxes(const std::function<void(const position&)>& redraw_box) const;

			// the children's coordinates aren't the ones they are painted at
			bool remaps_children() const { return fx().m_multicol || fx().m_vertical != 0; }

			void redraw_children(const std::function<void(const position&)>& document_box,
			                     const std::function<void(const position&)>& redraw_box, pixel_t add_x, pixel_t add_y,
			                     const position& covered) const;
			// how far glyphs and text decorations extend past the line box, up or down
			pixel_t glyph_reach() const;

		public:
			// The part of box_part that block layout, scrolling and stacking use: an inline box usually has none.
			struct flow_part
			{
					std::vector<escaped_box> m_escaped;
					bool m_calc_size_busy = false;
					pixel_t m_calc_size_base = -1_px;

					std::vector<std::shared_ptr<render_item>> m_positioned;
					std::shared_ptr<scroll_view> m_scroll_view;

					// scrollbar room, part of the padding; m_sb_vl: the left part of m_sb_v, m_sb_vw: the bar itself
					pixel_t m_sb_v = 0_px;
					pixel_t m_sb_h = 0_px;
					pixel_t m_sb_vl = 0_px;
					pixel_t m_sb_vw = 0_px;
					bool m_sb_rtl = false;
					bool m_sb_v_on = false;
					bool m_sb_h_on = false;
					bool m_sb_v_used = false;  // the one the box was last given its size with, not one of a measurement
					bool m_sb_v_guess = false; // m_sb_v_on is a guess from a box like this one
					bool m_sb_v_auto = false;
					bool m_sb_h_auto = false;
					int m_sb_pass = 0;

					bool m_balance_valid = false;
					int m_balance_gen = 0;
					size_t m_balance_lines = 0;
					pixel_t m_balance_in = 0_px;
					pixel_t m_balance_out = 0_px;

					std::vector<int> m_z_indexes;
					int m_z_generation = -1;
					std::shared_ptr<z_passes> m_z_passes; // z_pass()

					pixel_t m_box_min = 0_px;
					pixel_t m_box_max = 0_px;
					bool m_resolving_keywords = false;

					int m_vertical = 0;
					bool m_in_vertical = false;
					bool m_block_flipped = false;
					int m_turned_abs = 0;
					pixel_t m_vlog_width = 0;
					pixel_t m_vlog_height = 0;

					// margins adjoining the bottom margin edge, set by the block's layout
					margin_strut m_bottom_strut;
					bool m_collapsed_through = false;
					// before children's margins collapse into it
					pixel_t m_own_margin_top = 0_px;
					// set by the parent before layout
					bool m_floats_before = false;
					// the scroll bars or the lines of an inline box at the last damage check, 0: none
					uint32_t m_dmg_parts = 0;

					std::shared_ptr<multicol_layout> m_multicol;
					bool m_drawing_column = false;
					// during a multicol layout, 0 otherwise
					pixel_t m_span_width = 0_px;

					pixel_t m_dmg_scroll_x = 0_px;
					pixel_t m_dmg_scroll_y = 0_px;
			};

			// What only boxes use, allocated at the first write: a text item, one per word and per space, never has one.
			// Reads of a missing part see the defaults. Outlines and painting state are here; scrolling, positioned
			// children, margin collapsing, columns and vertical flows are in m_flow (fx(), fxw(), fx_set()).
			struct box_part
			{
					// parts of an inline box split around a block
					bool m_no_start_edge = false;
					bool m_no_end_edge = false;
					margins m_margins = {};
					margins m_padding = {};
					margins m_borders = {};

					size_t m_dmg_children = 0;
					// empty when there are too many children; the whole subtree is repainted then
					std::vector<dmg_kid> m_dmg_kids;

					// an inline box's boxes, one per line
					position::vector m_inline_boxes;

					position m_ink;
					position m_ink_local; // without the element's own transform
					position m_ink_pos;   // m_pos when m_ink was computed
					// what the subtree painted at the last damage check
					position m_dmg_tree;
					// styles that affect the whole subtree's painting
					size_t m_dmg_paint_sig = 0;
					std::unique_ptr<flow_part> m_flow;
			};

			const box_part& bx() const { return m_box ? *m_box : empty_box(); }

			box_part& bxw()
			{
				if(!m_box)
				{
					m_box = std::make_unique<box_part>();
					s_box_parts.fetch_add(1, std::memory_order_relaxed);
				}

				return *m_box;
			}

			const flow_part& fx() const { return m_box && m_box->m_flow ? *m_box->m_flow : empty_flow(); }

			flow_part& fxw()
			{
				box_part& b = bxw();
				if(!b.m_flow)
				{
					b.m_flow = std::make_unique<flow_part>();
					s_flow_parts.fetch_add(1, std::memory_order_relaxed);
				}

				return *b.m_flow;
			}

			bool has_flow() const { return m_box && m_box->m_flow; }

			// fx_set and bx_set: a write that leaves a missing part missing when the value is the default one
			template<class T, class V>
			void fx_set(T flow_part::* field, const V& value)
			{
				if(!has_flow() && empty_flow().*field == T(value)) return;
				fxw().*field = T(value);
			}

			template<class T, class V>
			void bx_set(T box_part::* field, const V& value)
			{
				if(!m_box && empty_box().*field == T(value)) return;
				bxw().*field = T(value);
			}

		private:
			pixel_t fieldset_room() const;
			void compute_ink(position& out, position& out_local);
			// the identity of the children at a damage check; was maps a box to the one it replaced
			size_t dmg_children_sig(const std::unordered_map<const render_item*, uint32_t>* was) const;

			position dmg_tree() const
			{
				if(m_text_leaf) return m_dmg_hidden ? position() : m_dmg_self;

				return bx().m_dmg_tree;
			}

			std::unique_ptr<box_part> m_box;
			static const box_part& empty_box();
			static const flow_part& empty_flow();
	};
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_ITEM_H
