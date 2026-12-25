#pragma once
#include "line_box.h"
#include "render_item.h"

namespace yurba::html
{
	// YURBA_HTML_TEXT_CHECK=<file>: every context that can flow is laid out from its words' boxes as well, and the
	// differences are added to the file. A sandboxed content process can't write it: use yhrender or one process.
	namespace text_check
	{
		struct placed
		{
				const element* el;
				size_t begin; // a text's piece; npos: an inline box
				size_t end;
				position pos;
		};

		struct line
		{
				float top;
				float left;
				float width;
				float height;
				float baseline;
				float min_width;
				float natural_width;
				std::vector<placed> parts;
		};

		struct snapshot
		{
				std::vector<line> lines;
				std::vector<placed> boxes; // of the inline elements
				rendered_width widths;
		};

		bool on();
		snapshot take(const std::vector<std::unique_ptr<line_box>>& lines, const rendered_width& widths);
		void compare(const element& block, float width, const snapshot& words, const snapshot& flow);
		void compare_widths(const element& block, float min_words, float max_words, float min_flow, float max_flow);
	} // namespace text_check
} // namespace yurba::html
