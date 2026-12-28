#ifndef YURBA_HTML_LINE_BREAK_H
#define YURBA_HTML_LINE_BREAK_H

#include <cstdint>
#include <string>
#include <vector>

namespace yurba::html
{
	// UAX #14 with the CSS Text 3 tailorings
	struct line_break_options
	{
			int line_break = 0; // line_break_*
			int word_break = 0; // word_break_*
			bool cjk = false;   // the content language is Chinese or Japanese (line-break: normal and loose rules)
			bool css = true;    // false: plain UAX #14, for its conformance test
	};

	enum : uint8_t
	{
		lb_no_break = 0,
		lb_allowed = 1,
		lb_mandatory = 2,
	};

	// out[i]: the break before text[i]; text.size() + 1 entries
	void line_breaks(const std::u32string& text, std::vector<uint8_t>& out, const line_break_options& opt);
	// the same for UTF-8, per byte; lb_no_break inside a character
	void line_breaks(const std::string& text, std::vector<uint8_t>& out, const line_break_options& opt);

	// runs LineBreakTest.txt; returns the failed lines, -1 if the file can't be read
	int line_break_test(const char* path);
} // namespace yurba::html

#endif
