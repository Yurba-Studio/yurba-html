#pragma once

#include <string_view>
#include <vector>

namespace yurba::html
{
	class html_tag;

	struct fragment_attr
	{
			std::string_view name; // in lower case
			std::string_view value;
	};

	// Makes the elements as their markup is read. The views are valid during the call.
	class fragment_builder
	{
		public:
			virtual ~fragment_builder() = default;

			// the tag in lower case, no attribute twice; returns the element, which copy() may take while the builder lives
			virtual const html_tag* open(std::string_view tag, const std::vector<fragment_attr>& attrs) = 0;
			// opens an element with the tag and the attributes of that one
			virtual void copy(const html_tag& from) = 0;
			virtual void close() = 0;
			virtual void text(std::string_view text) = 0;
			virtual void comment(std::string_view text) = 0;

			bool names = false;   // had an id or a name
			bool sources = false; // had a <source>; other tags of players and frames are not simple
	};

	// Reads simple, well-formed markup in one pass. False if it has anything the tree builder of the HTML parser may change or
	// that is not known here: what was built is dropped then, and the full parser takes all of it.
	bool scan_fragment(std::string_view context, std::string_view html, fragment_builder& out);
} // namespace yurba::html
