#ifndef YURBA_HTML_LINE_BOX_H
#define YURBA_HTML_LINE_BOX_H

#include <memory>
#include <string>
#include "css_properties.h"
#include "types.h"

namespace yurba::html
{
	class render_item;

	class line_box_item
	{
			friend class render_item_inline_context;

		public:
			enum element_type
			{
				type_text_part,
				type_inline_start,
				type_inline_continue,
				type_inline_end
			};

		protected:
			std::shared_ptr<render_item> m_element;
			pixel_t m_rendered_min_width;
			pixel_t m_rendered_natural_width = -1_px;
			pixel_t m_run_width = 0_px;
			pixel_t m_items_top;
			pixel_t m_items_bottom;
			bool m_has_items_height = false;

		public:
			// index in logical order
			int m_logical = 0;
			// a nowrap space a wrapping one was collapsed into: the line may break after it all the same
			bool m_wraps_after = false;

			explicit line_box_item(const std::shared_ptr<render_item>& element) : m_element(element) {}

			line_box_item(const line_box_item& el) = default;
			line_box_item(line_box_item&&) = default;
			virtual ~line_box_item();

			virtual pixel_t height() const;

			const std::shared_ptr<render_item>& get_el() const { return m_element; }

			virtual position& pos();
			virtual void place_to(pixel_t x, pixel_t y);
			virtual pixel_t width() const;
			virtual pixel_t top() const;
			virtual pixel_t bottom() const;
			virtual pixel_t right() const;
			virtual pixel_t left() const;

			virtual element_type get_type() const { return type_text_part; }

			virtual pixel_t get_rendered_min_width() const { return m_rendered_min_width; }

			virtual void set_rendered_min_width(pixel_t min_width) { m_rendered_min_width = min_width; }

			// max-content contribution when it differs from min-content
			pixel_t get_rendered_natural_width() const
			{
				return m_rendered_natural_width >= 0_px ? m_rendered_natural_width : get_rendered_min_width();
			}

			void set_rendered_natural_width(pixel_t w) { m_rendered_natural_width = w; }

			// first word of a nowrap inline: the width of its whole text
			pixel_t get_run_width() const { return m_run_width; }

			void set_run_width(pixel_t w) { m_run_width = w; }

			virtual void y_shift(pixel_t shift);

			void reset_items_height()
			{
				m_items_top = m_items_bottom = 0_px;
				m_has_items_height = false;
			}

			void add_item_height(pixel_t item_top, pixel_t item_bottom)
			{
				m_items_top = m_has_items_height ? std::min(m_items_top, item_top) : item_top;
				m_items_bottom = m_has_items_height ? std::max(m_items_bottom, item_bottom) : item_bottom;
				m_has_items_height = true;
			}

			pixel_t get_items_top() const { return m_items_top; }

			pixel_t get_items_bottom() const { return m_items_bottom; }
	};

	class lbi_start : public line_box_item
	{
		protected:
			position m_pos;
			// the element's inline boxes made for this line (line_box::finish)
			int m_first_box = 0;
			int m_end_box = 0;
			// the start of a left-to-right box, the end of a right-to-left one
			bool m_on_left = true;

		public:
			explicit lbi_start(const std::shared_ptr<render_item>& element, bool end = false);
			~lbi_start() override;

			void set_boxes(int first, int end)
			{
				m_first_box = first;
				m_end_box = end;
			}

			// only this line's boxes: shifting all of them per line moved a span over n lines n times (a 2-line span in
			// a vertical-align: middle cell; vertical-lr lines mirrored one by one)
			void y_shift(pixel_t shift) override;

			void place_to(pixel_t x, pixel_t y) override;
			pixel_t height() const override;
			pixel_t width() const override;

			position& pos() override { return m_pos; }

			pixel_t top() const override;
			pixel_t bottom() const override;
			pixel_t right() const override;
			pixel_t left() const override;

			// without the margin
			pixel_t border_left() const;
			pixel_t border_right() const;

			element_type get_type() const override { return type_inline_start; }

			pixel_t get_rendered_min_width() const override { return width(); }
	};

	class lbi_end : public lbi_start
	{
		public:
			explicit lbi_end(const std::shared_ptr<render_item>& element);
			~lbi_end() override;

			element_type get_type() const override { return type_inline_end; }

			void y_shift(pixel_t) override {}
	};

	class lbi_continue : public lbi_start
	{
		public:
			explicit lbi_continue(const std::shared_ptr<render_item>& element);
			~lbi_continue() override;

			void place_to(pixel_t x, pixel_t y) override;
			pixel_t right() const override;
			pixel_t left() const override;
			pixel_t width() const override;

			element_type get_type() const override { return type_inline_continue; }
	};

	class line_box
	{
			friend class render_item_inline_context;

			struct list_marker_box
			{
					css_line_height_t line_height;
					font_metrics fm;
					bool inside = false;
			};

			struct va_context
			{
					pixel_t baseline;
					// the box's extent around its baseline with the half-leading
					pixel_t over;
					pixel_t under;
					// it is in the line's height
					bool counted = false;
					font_metrics fm;
					line_box_item* start_lbi = nullptr;
			};

			pixel_t m_top;
			pixel_t m_left;
			pixel_t m_right;
			pixel_t m_height;
			pixel_t m_width;
			css_line_height_t m_default_line_height;
			font_metrics m_font_metrics;
			pixel_t m_baseline;
			text_align m_text_align;
			std::optional<list_marker_box> m_marker;
			rendered_width m_rendered_width;
			pixel_t m_align_extra = 0_px;
			// from the block's right edge, with the indent: where a right-to-left line starts
			pixel_t m_rtl_start = 0_px;

			std::list<std::unique_ptr<line_box_item>> m_items;
			// m_reordered: items are in visual order
			bool m_rtl = false;
			bool m_reordered = false;
			int m_next_logical = 0;
			// UAX #9 simplified to whole items
			void reorder_bidi();
			bool needs_bidi() const;
			// what an earlier reorder_bidi() left on the texts
			void forget_bidi();
			void restore_logical();

		public:
			void set_align_extra(pixel_t extra) { m_align_extra = extra; }

			// start: see m_rtl_start
			void set_rtl(bool rtl, pixel_t start)
			{
				m_rtl = rtl;
				m_rtl_start = start;
			}

			line_box(pixel_t top, pixel_t left, pixel_t right, const css_line_height_t& line_height, const font_metrics& fm,
			         text_align align)
				: m_top(top),
				  m_left(left),
				  m_right(right),
				  m_height(0),
				  m_width(0),
				  m_default_line_height(line_height),
				  m_font_metrics(fm),
				  m_baseline(0),
				  m_text_align(align)
			{
			}

			// of a list marker with a style of its own beside the line
			void set_marker(const css_line_height_t& line_height, const font_metrics& fm, bool inside)
			{
				m_marker = {line_height, fm, inside};
			}

			pixel_t bottom() const { return m_top + height(); }

			pixel_t top() const { return m_top; }

			pixel_t right() const { return m_left + width(); }

			pixel_t left() const { return m_left; }

			pixel_t height() const { return m_height; }

			pixel_t width() const { return m_width; }

			pixel_t line_right() const { return m_right; }

			rendered_width get_rendered_width() const { return m_rendered_width; }

			void add_item(std::unique_ptr<line_box_item> item);
			// a tab gets the width it has at the line's end
			void fit_tab(line_box_item& item) const;
			// a space dropped after the one the line ends with; it still lets the line break there if it wraps
			void collapsed_space(const std::shared_ptr<render_item>& space);
			bool can_hold(const std::unique_ptr<line_box_item>& item, white_space ws) const;
			// a white space at the start of such a line is dropped
			bool has_no_text() const;
			// nor inline box edges: the line takes no height (CSS 2 §9.4.2)
			bool is_empty() const;
			pixel_t baseline() const;
			pixel_t top_margin() const;
			pixel_t bottom_margin() const;
			void y_shift(pixel_t shift);

			std::list<std::unique_ptr<line_box_item>> finish(bool last_box, const containing_block_context& containing_block_size);
			std::list<std::unique_ptr<line_box_item>> new_width(pixel_t left, pixel_t right);
			std::shared_ptr<render_item> get_last_text_part() const;
			std::shared_ptr<render_item> get_first_text_part() const;
			// from the first to the last item of this text on the line, as render_item::pos() has them; false if there are none
			bool text_extent(const element* text, pixel_t& left, pixel_t& right) const;

			// where an ellipsis goes on a line that is too long, in the coordinates of the items
			struct ellipsis_place
			{
					// the text ends (in a right-to-left line starts) here
					pixel_t at = 0_px;
					// the text it stands after, and the piece of a joined one
					const render_item* after = nullptr;
					size_t after_begin = 0;
					bool after_is_first = false;
			};

			// always: also when the line fits, after its end
			std::optional<ellipsis_place> find_ellipsis(pixel_t left, pixel_t right, bool rtl, pixel_t width, bool always) const;

			// of a finished line: from left to right
			const std::list<std::unique_ptr<line_box_item>>& items() const { return m_items; }

			// in the order of the text
			std::list<std::unique_ptr<line_box_item>> take_items()
			{
				restore_logical();
				return std::move(m_items);
			}

			// trailing words with no break before next move to the next line with it
			std::list<std::unique_ptr<line_box_item>> take_glued_tail(const std::unique_ptr<line_box_item>& next);
			// the same for an inline box's end edge this wide that doesn't fit after the line's last word
			std::list<std::unique_ptr<line_box_item>> take_tail_for_edge(pixel_t edge);
			static bool is_word(const std::unique_ptr<line_box_item>& item);
			// before: the word right before prev, if any: "-" after a letter ends a word, at a word's start it doesn't (LB20a)
			static bool break_between(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next,
			                          const std::shared_ptr<render_item>& before = nullptr);
			static bool junction_wraps(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next);
			// break_between for two words of different texts; before: the word right before prev; par: next's parent
			static bool text_breaks(std::string prev, const std::string& next, const std::string& before, const element* par);

		private:
			static bool is_atomic(const std::shared_ptr<render_item>& ri);
			static bool opportunity(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next,
			                        const std::shared_ptr<render_item>& before, bool wraps_after);
			// what comes after the last opportunity before the item at it, with that item; after is the word it ends at
			std::list<std::unique_ptr<line_box_item>> take_tail(std::shared_ptr<render_item> after,
			                                                    std::list<std::unique_ptr<line_box_item>>::iterator it);
			std::shared_ptr<render_item> word_before(std::list<std::unique_ptr<line_box_item>>::const_iterator it) const;
			bool has_break_before(const std::shared_ptr<render_item>& next) const;
			bool have_last_space() const;
			bool is_break_only() const;
			// standards mode, horizontal writing: a vertical line's central baseline isn't modeled
			bool has_strut() const;
			// what finish() does: what stays at the line's end, then the items' places and the line's height
			struct finisher;
			void drop_line_end(std::list<std::unique_ptr<line_box_item>>& next_line);
			void drop_last_line_end();
			void carry_open_boxes(std::list<std::unique_ptr<line_box_item>>& next_line) const;
			void show_hyphen(bool last_box);
			// over, under: the aligned box's extent around its baseline
			static pixel_t calc_va_baseline(const va_context& current, vertical_align va, pixel_t over, pixel_t under, pixel_t raise);
	};
} // namespace yurba::html

#endif // YURBA_HTML_LINE_BOX_H
