#pragma once
#include "render_item.h"

namespace yurba::html
{
	// YURBA_HTML_LAYOUT_CHECK=<file>: after a layout that used kept results everything is laid out anew, and the boxes that
	// come out otherwise are added to the file. A sandboxed content process can't write it: use yhrender or one process.
	namespace layout_check
	{
		struct box
		{
				std::shared_ptr<render_item> item;
				position pos;
		};

		bool on();
		std::vector<box> take(const std::shared_ptr<render_item>& root);
		void compare(const std::vector<box>& kept, const std::vector<box>& anew);
	} // namespace layout_check
} // namespace yurba::html
