#ifndef YURBA_HTML_EL_TEXT_H
#define YURBA_HTML_EL_TEXT_H

#include "element.h"
#include "document.h"
#include "line_box.h"
#include "line_break.h"
#include <map>

namespace yurba::html
{
	class render_text;
	struct text_line_piece;

	// A word, a part of a word with breaks inside, or a space of a text
	struct text_piece
	{
			// bytes of the displayed text
			uint32_t begin = 0;
			uint32_t end = 0;
			float width = -1; // < 0: not measured
			// room for fallback fonts (el_text::used_extent)
			float above = 0;
			float below = 0;
			// a part: its word starts this many bytes before begin and ends this many after end
			uint16_t word_back = 0;
			uint16_t word_ahead = 0;
			uint8_t kind = 0; // render_text::piece_kind

			bool part() const { return word_back != 0 || word_ahead != 0; }
	};

	// bidi class R or AL
	bool bidi_strong_rtl(char32_t c);

	// by the first strong letter; without one: none
	enum class text_direction
	{
		none,
		ltr,
		rtl,
	};
	text_direction direction_of(const std::string& text);

	class el_text : public element
	{
		protected:
			std::string m_text;
			void apply_hidden();

			// the laid-out text starts with a 3-byte joiner
			bool joined_shown() const
			{
				return rare().m_letter_joined && !rare().m_first_letter.empty() && rare().m_first_letter.size() == rare().m_letter_bytes;
			}

			size m_size;
			// the width is measured lazily: most text is laid out by fragments
			bool m_width_valid = true;
			uint_ptr m_width_font = 0;
			bool m_use_transformed;
			bool m_draw_spaces;
			bool m_has_shy = false;
			// false when the element is itself one piece (a word element, el_space)
			bool m_pieces = false;
			mutable int8_t m_rtl = -1; // -1 if unknown

			// The pieces of the text with their sizes, so that boxes made anew are not measured again. Joined lines keep
			// the widths themselves (text_line_piece::measured): joining drops the table.
			struct piece_table
			{
					// what it was made for
					uint_ptr font = 0;
					white_space spaces = white_space_normal;
					bool normal_line = false;
					bool parts = false; // words are cut at the breaks inside
					line_break_options breaks;
					// a word too long for text_piece's fields
					bool too_long = false;
					// the piece asked for last: they are asked for in order
					size_t at = 0;
					std::vector<text_piece> pieces;
			};

			std::unique_ptr<piece_table> m_piece_table;
			// for the font and the style fields sizes depend on
			bool table_fits(uint_ptr font) const;
			piece_table& pieces_for(uint_ptr font);
			void fill_piece_table(piece_table& table) const;
			void measure_piece(text_piece& p, const piece_table& table) const;
			void measure_words(piece_table& table) const;
			void add_used_extent(text_piece& p, const piece_table& table, const std::string& text) const;
			// the whole piece a box stands for; nullptr: none in the table
			const text_piece* measured_piece(const render_text& t, uint_ptr font);

			void share_parent_style(const element::ptr& el_parent);
			void apply_text_transform();
			bool word_breaks(const element::ptr& par, const std::shared_ptr<render_item>& parent_ri, size_t begin, size_t end,
			                 std::map<size_t, int>& points) const;
			void add_word_items(const std::shared_ptr<render_item>& parent_ri, std::shared_ptr<render_item> ri, size_t begin, size_t end,
			                    bool scratch = false);
			bool breaks_only_by_table() const;
			// its line may be reordered
			bool goes_right_to_left() const;

		public:
			el_text(const char* text, const document::ptr& doc);
			// keeps NUL characters
			el_text(const std::string& text, const document::ptr& doc);

			void get_text(std::string& text) const override;

			// includes the bytes ::first-letter and ::first-line took
			const std::string& text() const { return rare().m_first_letter.empty() ? m_text : rare().m_whole_text; }

			// joined: the letter stays joined to the text after it, as in Arabic
			void set_first_letter(size_t bytes, bool joined = false);
			void set_first_line(size_t bytes);

			size_t first_line_bytes() const { return rare().m_line_bytes; }

			size_t hidden_bytes() const { return rare().m_first_letter.size(); }

			// display_text offset to text() offset
			size_t source_offset(size_t offset) const
			{
				size_t at = offset;
				if(joined_shown()) at = at >= 3 ? at - 3 : 0;

				return std::min(at + (rare().m_first_letter.empty() ? 0 : rare().m_first_letter.size()), text().size());
			}

			void set_text(const std::string& text)
			{
				if(m_rare_part)
				{
					m_rare_part->m_letter_bytes = m_rare_part->m_line_bytes = 0;
					m_rare_part->m_letter_joined = false;
					m_rare_part->m_first_letter.clear();
				}

				m_text = text;
				m_width_valid = m_width_font == 0;
				text_changed();
			}

			void text_changed();
			bool has_rtl() const;

			const std::string& display_text() const { return m_use_transformed ? rare().m_transformed_text : m_text; }

			void use_pieces() { m_pieces = true; }

			bool uses_pieces() const { return m_pieces; }

			void drop_piece_table() { m_piece_table.reset(); }

			void add_render_items(const std::shared_ptr<render_item>& parent_ri);
			// a box per word and space at the end of parent_ri's children; whole: the text's one box, taken out of them
			void add_piece_items(const std::shared_ptr<render_item>& parent_ri, const std::shared_ptr<render_item>& whole);
			// the pieces, measured; nullptr when they can't be laid out without boxes: hyphens, breaks between any two
			// characters, right-to-left text, a part taken by ::first-letter or ::first-line
			const std::vector<text_piece>* flow_pieces();
			// soft hyphens removed
			std::string fragment_text(const render_text& frag, bool with_hyphen) const;
			void measure_fragment(render_text& frag) const;
			// per byte offset of display_text, the lb_* break before it; 0 inside a character
			const std::vector<uint8_t>& line_breaks() const;
			static line_break_options break_options(const element* par);
			bool wraps_anywhere() const;
			// mid-word breaks count toward min-content width
			bool wraps_in_min_content() const;
			pixel_t widest_character_width() const;
			// Per-item variants, for a text piece or the whole element.
			std::string piece_text(const render_item* ri) const;
			// white: the piece is collapsible white space (render_item::is_white_space)
			std::string piece_text(int kind, size_t begin, size_t end, bool white) const;
			// a line item's piece (render_text::line_pieces), as piece_text gives it for the piece's own item
			std::string line_piece_text(const text_line_piece& p) const;
			bool collapses_spaces() const;
			// a tab's width is a space's until its line gives it another (tab_width)
			void piece_size(const std::shared_ptr<render_item>& ri, size& sz);
			// from a place this far from the start edge of the text's block to the next tab stop
			pixel_t tab_width(pixel_t at) const;
			// line-height: normal: sz grows by the room fallback fonts need, t keeps the part above the baseline
			void used_extent(render_text* t, const std::string& text, uint_ptr font, size& sz) const;
			bool wraps_anywhere(const render_item* ri) const;
			bool wraps_in_min_content(const render_item* ri) const;
			pixel_t widest_character_width(const render_item* ri) const;
			// glued one-character fragments that break only where the word doesn't fit
			void split_for_overflow(const std::shared_ptr<render_item>& ri, pixel_t width);
			void join_overflow_split(const std::shared_ptr<render_item>& ri);
			void compute_styles(bool recursive) override;

			bool is_white_space() const override;
			bool is_space() const override;

			void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri) override;
			std::string dump_get_name() override;

			std::vector<std::tuple<std::string, std::string>> dump_get_attrs() override;

			// The line box holding a text item, in document coordinates: the page selection is painted that high, as
			// Chrome does. last: the item ends its line. False outside an inline formatting context.
			static bool line_extent(const render_item* ri, pixel_t& top, pixel_t& bottom, bool* last = nullptr);
			// an image or another box on a line, past the ellipsis
			static bool hides_box(const render_item& ri);

		protected:
			void get_content_size(size& sz, pixel_t max_width) override;

		private:
			struct marked_text;

			// the part of the line this text takes, in drawing coordinates
			struct text_span
			{
					pixel_t left;
					pixel_t right;
					// the text's top before rounding, from the rounded one
					pixel_t cut_y = 0;
			};

			// The ellipsis of the line a text is on, in drawing coordinates; place.after is null when there is none.
			struct line_ellipsis
			{
					line_box::ellipsis_place place;
					const css_properties* css = nullptr;
					pixel_t width = 0_px;
					bool rtl = false;
			};

			line_ellipsis find_ellipsis(const render_item& ri, pixel_t x) const;
			// one item's text, or one piece of a line item; last: the ellipsis goes after it
			void draw_placed(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color, const position& pos,
			                 const line_ellipsis& ellipsis, bool last, const css_properties& css, const text_span& span) const;
			void draw_before_ellipsis(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color, const position& pos,
			                          const line_ellipsis& ellipsis, const css_properties& css, const text_span& span) const;
			void draw_text_run(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color, const position& pos,
			                   const css_properties& css, const text_span& span, bool with_lines = true) const;
			void draw_shadows(uint_ptr hdc, const std::string& text, uint_ptr font, const position& pos, const css_properties& css,
			                  const text_span& span) const;
			// color: the text's; whole: the lines are that colour too (a shadow, a mask)
			void draw_decorations(uint_ptr hdc, int lines, web_color color, bool whole, const position& pos, const css_properties& css,
			                      const text_span& span) const;
			text_span span_on_line(const render_item& ri, const position& pos, pixel_t x) const;

		private:
			// What ::first-letter, ::first-line, soft hyphens, text-transform and breaks inside words need, allocated at
			// the first write: most text has none of them. Reads of a missing part see the defaults.
			struct rare_part
			{
					std::string m_first_letter; // what ::first-letter and ::first-line took from the start of the text
					std::string m_whole_text;   // m_text with it
					size_t m_letter_bytes = 0;  // taken by ::first-letter
					size_t m_line_bytes = 0;    // taken by ::first-line, the letter's included
					bool m_letter_joined = false;
					std::string m_shy_free_text; // the displayed text without soft hyphens, when it has any
					std::string m_transformed_text;
					std::vector<uint8_t> m_breaks; // empty: to be found again
					line_break_options m_breaks_for;
					bool m_breaks_ascii = false;
			};

			mutable std::unique_ptr<rare_part> m_rare_part;
			static const rare_part& empty_rare_part();

			const rare_part& rare() const { return m_rare_part ? *m_rare_part : empty_rare_part(); }

			rare_part& rare_w() const
			{
				if(!m_rare_part) m_rare_part = std::make_unique<rare_part>();
				return *m_rare_part;
			}

			void drop_breaks()
			{
				if(m_rare_part) m_rare_part->m_breaks.clear();
			}
	};
} // namespace yurba::html

#endif // YURBA_HTML_EL_TEXT_H
