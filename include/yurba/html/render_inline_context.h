#ifndef YURBA_HTML_RENDER_INLINE_CONTEXT_H
#define YURBA_HTML_RENDER_INLINE_CONTEXT_H

#include "render_block.h"

namespace yurba::html
{
	class render_text;
	struct text_line_piece;
	struct text_flow;

	class render_item_inline_context : public render_item_block
	{
			// one box per line the inline spans; start_box: where the box being built starts
			struct inlines_item
			{
					std::shared_ptr<render_item> element;
					position::vector boxes;
					position start_box;

					explicit inlines_item(const std::shared_ptr<render_item>& el) : element(el) {}
			};

		protected:
			std::vector<std::unique_ptr<html::line_box>> m_line_boxes;
			// laying out a balance probe width; don't balance recursively
			bool m_balancing = false;
			// re-placing a line after a float narrowed it; words don't move down
			bool m_refitting = false;
			// balanced lines break narrower and align within this much extra width
			pixel_t m_align_extra = 0_px;
			// before: the formatting context without the content's floats
			void balance_lines(pixel_t x, pixel_t y, bool second_pass, const containing_block_context& self_size,
			                   formatting_context* fmt_ctx, size_t lines, const formatting_context& before);
			rendered_width m_rendered_width;
			// some lines' text items are joined (join_text); queued for joining after this layout
			bool m_text_joined = false;
			bool m_join_queued = false;
			// the last layout made line items itself (lay_out_flow)
			bool m_flowed = false;
			// when it was last laid out (document::join_settled_text's clock): text that keeps changing stays split
			uint32_t m_laid_out_ms = 0;
			// when it was joined, and how long its layout must stay put first: doubled each time it is split again soon
			// after a join (a page that relayouts everything every few seconds), back to a second once it stays
			uint32_t m_joined_ms = 0;
			uint32_t m_settle_ms = 1000;
			// before anything lays out or measures the text: back to one item per piece, queued to join again
			// lines: keep the line boxes valid (not when they are about to be rebuilt)
			void split_for_layout(bool lines = true);
			// texts that have one box get a box per word again, as the old layout and measuring need them
			static void expand_texts(const std::shared_ptr<render_item>& holder);
			static void replace_boxes(element& text, const std::vector<std::shared_ptr<render_item>>& old,
			                          const std::vector<std::shared_ptr<render_item>>& made);
			struct join_holder;
			struct join_run;
			struct join_state;
			struct split_state;
			static join_holder& holder_of(const std::shared_ptr<render_item>& parent, join_state& s);
			void join_line(std::list<std::unique_ptr<line_box_item>>& items, join_state& s);
			static void collect_pieces(join_run& run, join_state& s);
			static std::shared_ptr<render_text> make_line_item(const join_run& run, join_state& s);
			static void split_children(render_item* holder, split_state& s);
			static void restore_pieces(const render_text& item, const std::vector<text_line_piece>& pieces,
			                           std::vector<std::shared_ptr<render_item>>& made);
			static void restore_line_entries(std::list<std::unique_ptr<line_box_item>>& items,
			                                 std::list<std::unique_ptr<line_box_item>>::iterator li,
			                                 const std::vector<text_line_piece>& pieces,
			                                 const std::vector<std::shared_ptr<render_item>>& made);

			rendered_width _render_content(pixel_t x, pixel_t y, bool second_pass, const containing_block_context& self_size,
			                               formatting_context* fmt_ctx) override;
			void fix_line_width(element_float flt, const containing_block_context& self_size, formatting_context* fmt_ctx) override;

			struct content_builder;
			// from the words' boxes
			void lay_out_words(content_builder& content, const containing_block_context& self_size);

			struct flow_box;
			struct flow_text;
			struct flow_filler;
			// whether the lines can be filled from the texts' pieces, collected in flow
			bool can_flow(text_flow& flow, const containing_block_context& self_size, const formatting_context* fmt_ctx);
			void lay_out_flow(text_flow& flow, const containing_block_context& self_size, const containing_block_context& kids,
			                  formatting_context* fmt_ctx);
			static bool settle_flow_text(flow_text& text);
			static void claim_area(render_item& box, const damage_state& old);
			static void drop_piece_tables(const render_item& holder);
			std::list<std::unique_ptr<line_box_item>> finish_last_box(bool end_of_render, const containing_block_context& self_size);
			void place_inline(std::unique_ptr<line_box_item> item, const containing_block_context& self_size, formatting_context* fmt_ctx);
			void measure_atomic(line_box_item& item, const containing_block_context& self_size, formatting_context* fmt_ctx);
			void measure_text(line_box_item& item, const containing_block_context& self_size);
			void move_below_floats(const line_box_item& item, const containing_block_context& self_size, formatting_context* fmt_ctx);
			// what an inside marker and text-indent take at the start of the first line
			pixel_t first_line_space(const containing_block_context& self_size) const;
			void add_line(pixel_t top, pixel_t left, pixel_t width, const containing_block_context& self_size);
			pixel_t new_box(const std::unique_ptr<line_box_item>& el, const containing_block_context& self_size,
			                formatting_context* fmt_ctx);
			void apply_vertical_align() override;
			void compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx, pixel_t& min_content,
			                       pixel_t& max_content, pixel_t& content_min) override;

		public:
			void line_spans(std::vector<std::pair<pixel_t, pixel_t>>& out) const override
			{
				for(const auto& lb : m_line_boxes)
					out.emplace_back(lb->top(), lb->bottom());
			}

			bool has_lines() const override { return true; }

			const std::vector<std::unique_ptr<html::line_box>>& line_boxes() const { return m_line_boxes; }

			bool predict_empty(pixel_t cb_width) override;
			// After layout: a line's run of words and spaces of one text becomes one item (render_text::line_pieces);
			// a long article's text takes a fraction of the memory. Before the next layout split_text undoes it, items,
			// places and line boxes as they were.
			void join_text();
			void split_text(bool lines = true);

			uint32_t laid_out_ms() const { return m_laid_out_ms; }

			uint32_t settle_ms() const { return m_settle_ms; }

			explicit render_item_inline_context(std::shared_ptr<element> src_el) : render_item_block(std::move(src_el)) {}

			std::shared_ptr<render_item> clone() override { return new_render<render_item_inline_context>(src_el()); }

			pixel_t get_first_baseline() override;
			pixel_t get_last_baseline() override;

			bool line_baseline(bool last, pixel_t& bl) override
			{
				if(m_line_boxes.empty()) return false;

				bl = last ? get_last_baseline() : get_first_baseline();
				return true;
			}
	};
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_INLINE_CONTEXT_H
