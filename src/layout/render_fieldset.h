#ifndef YURBA_HTML_RENDER_FIELDSET_H
#define YURBA_HTML_RENDER_FIELDSET_H

#include "render_block.h"

namespace yurba::html
{
	// The legend of a fieldset. It is out of the children while this lives: the contents, items of a flex or a grid box
	// too, are laid out without it.
	class legend_scope
	{
			using box_list = std::list<std::shared_ptr<render_item>>;

			render_item_block& m_box;
			box_list m_taken;
			box_list::iterator m_next;
			pixel_t m_max_content = 0_px;
			pixel_t m_min_content = 0_px;

			void lay_out(render_item& el, const containing_block_context& cb, formatting_context* fmt_ctx);
			pixel_t inline_shift(const render_item& el, pixel_t width) const;

		public:
			explicit legend_scope(render_item_block& box);
			~legend_scope();
			legend_scope(const legend_scope&) = delete;
			legend_scope& operator=(const legend_scope&) = delete;

			// Lays the legend out in the content width and sets the top border of the fieldset. true: the border changed
			bool place(const containing_block_context& self_size, pixel_t width, formatting_context* fmt_ctx);
			// its min-content and max-content width, for widen(); place() finds them too
			void measure(const containing_block_context& cb, formatting_context* fmt_ctx);
			void widen(pixel_t& max_content, pixel_t& min_content) const;
	};
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_FIELDSET_H
