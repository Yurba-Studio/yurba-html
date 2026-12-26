#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace yurba::html
{
	struct fragment_attr
	{
			std::string_view name; // in lower case
			std::string_view value;
	};

	struct fragment_item
	{
			enum kind_type : uint8_t
			{
				open,
				close,
				text,
				comment
			};

			kind_type kind;
			std::string_view text_or_tag; // the tag in lower case
			uint32_t first_attr = 0;      // the same for tags written alike
			uint32_t attr_count = 0;
	};

	// Markup as a flat list. The views point into the markup or into decoded.
	struct fragment_items
	{
			std::vector<fragment_item> items;
			std::vector<fragment_attr> attrs;
			std::string decoded;
	};

	// Reads simple, well-formed markup in one pass. False if it has anything the tree builder of the HTML parser may change or
	// that is not known here: the full parser takes it then.
	bool scan_fragment(std::string_view context, std::string_view html, fragment_items& out);
} // namespace yurba::html
