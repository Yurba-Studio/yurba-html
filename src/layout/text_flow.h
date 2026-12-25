#pragma once
#include "el_text.h"
#include "render_inline.h"

namespace yurba::html
{
	// The content of an inline context that has nothing but text and plain inline boxes, as the texts' pieces and the
	// boxes' edges in order. Measuring and line filling read it instead of a box per word.
	struct text_flow
	{
			static constexpr size_t none = static_cast<size_t>(-1);

			enum token_type : uint8_t
			{
				word, // or a part of one
				space,
				line_break,
				box_start,
				box_end,
			};

			struct token
			{
					token_type type;
					bool white = false;  // a collapsible space
					bool skip = false;   // a space that collapsed
					uint32_t source = 0; // in texts or inlines
					uint32_t piece = 0;  // in the text's pieces
					pixel_t width = 0_px;

					bool is_text() const { return type <= line_break; }
			};

			struct text
			{
					std::shared_ptr<el_text> el;
					std::shared_ptr<render_item> holder;
					// valid until the text changes or is asked for its pieces again
					const std::vector<text_piece>* pieces = nullptr;
					// the text's boxes now, in order
					std::vector<std::shared_ptr<render_item>> boxes;
			};

			std::vector<token> tokens;
			std::vector<text> texts;
			std::vector<std::shared_ptr<render_item>> inlines;
			white_space spaces = white_space_normal; // the same in all of it
			bool break_spaces = false;               // white-space: break-spaces

			// YURBA_HTML_TEXT_FLOW=0 turns it off
			static bool enabled();

			// false: something here needs the boxes of its words
			bool collect(const std::shared_ptr<render_item>& context);

			bool wraps() const { return spaces != white_space_nowrap && spaces != white_space_pre; }

			bool collapses() const { return is_one_of(spaces, white_space_normal, white_space_nowrap, white_space_pre_line); }

			// a kept space of break-spaces
			bool breaks_after_itself(const token& t) const { return break_spaces && t.type == space; }

			// one that goes on to a tab stop
			bool is_tab(const token& t) const { return t.type == space && !t.white && piece_of(t).kind == render_text::piece_tab; }

			const text_piece& piece_of(const token& t) const { return (*texts[t.source].pieces)[t.piece]; }

			// line_box::break_between of two neighbours; before: the word right before prev, or none
			bool break_between(size_t prev, size_t next, size_t before) const;

		private:
			std::string word_text(const token& t) const;
			bool collect_children(const std::shared_ptr<render_item>& holder);
			bool add_pieces();
	};
} // namespace yurba::html
