#pragma once
#include "document.h"
#include "el_text.h"
#include "css_transform.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace yurba::html
{
	namespace text_selection_detail
	{
		// not in the DOM: the caret doesn't stop at them
		inline bool generated(const element::ptr& el)
		{
			return el->tag() == __tag_before_ || el->tag() == __tag_after_;
		}

		struct text_run
		{
				element::ptr el;
				std::string text;
				position pos;
				uint_ptr font;
				size_t base = 0; // byte offset within the node's text
				bool space = false;
				bool rtl = false;      // from right to left
				bool unplaced = false; // a text with no box, only collected with all
				// the ancestors' transforms; pos and text measuring stay untransformed
				transform_matrix xform;
				bool transformed = false;
		};

		position run_box(const text_run& run);

		// false for a degenerate transform
		bool unmap_point(const transform_matrix& m, pixel_t& x, pixel_t& y);

		// An element's effect on the runs inside it; false: none are collected. An overflow clip goes to clip_box and
		// clip points to it.
		bool enter_element(const element::ptr& el, position& clip_box, const position*& clip, bool& visible, transform_matrix& xform,
		                   bool& transformed, bool all);

		// all: include user-select: none text and texts without a box
		void collect_runs(const element::ptr& el, std::vector<text_run>& runs, const position* clip, bool visible,
		                  const transform_matrix& xform, bool transformed, bool all = false);
		void collect_runs(const element::ptr& el, std::vector<text_run>& runs);

		pixel_t width_of(document_container* container, const text_run& run, size_t bytes);
		// the edge before the character at this byte, from the left of the run
		pixel_t x_of(document_container* container, const text_run& run, size_t bytes);
		bool order_range(const std::vector<text_run>& runs, const text_range& range, size_t& from, size_t& from_off, size_t& to,
		                 size_t& to_off);

		size_t next_char_of(const std::string& s, size_t pos);
		size_t prev_char_of(const std::string& s, size_t pos);

		// The word at pos as a double click picks it (ICU-like): letters and digits with an apostrophe between
		// letters ("don't") or a point or comma between digits ("3.14"); spaces after it go with it, as Chrome on
		// Windows selects them. On a space or punctuation: the run of them.
		void word_at(const std::string& s, size_t pos, size_t& a, size_t& b);

		inline bool same_line(const position& a, const position& b)
		{
			return a.y < b.bottom() && b.y < a.bottom();
		}

		using run_map = std::unordered_map<const element*, size_t>;

		run_map make_run_map(const std::vector<text_run>& runs);

		// what a highlight over vertical text paints; a range with no runs inside the clip gets no boxes
		void vertical_highlight_rects(document_container* container, const std::vector<text_run>& runs, const run_map& index,
		                              const text_range& range, position::vector& rects, const position* clip);
		// Range.getClientRects of the texts; texts: the one of each rect
		void client_rects(document_container* container, const std::vector<text_run>& runs, const text_range& range,
		                  position::vector& rects, std::vector<element::ptr>* texts);

		// false when the node has no run on the page
		bool text_caret(document_container* container, const element::ptr& el, size_t offset, position& rc);
	} // namespace text_selection_detail

	using namespace text_selection_detail;
} // namespace yurba::html
