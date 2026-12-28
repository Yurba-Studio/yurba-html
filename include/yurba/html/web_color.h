#ifndef YURBA_HTML_WEB_COLOR_H
#define YURBA_HTML_WEB_COLOR_H

#include "css_tokenizer.h"
#include "types.h"

namespace yurba::html
{
	class document_container;

	struct web_color
	{
			byte red = 0;
			byte green = 0;
			byte blue = 0;
			byte alpha = 255;
			bool is_current_color = false;
			// light-dark(): the color scheme picks one at compute time
			bool has_dark = false;
			byte dark_red = 0;
			byte dark_green = 0;
			byte dark_blue = 0;
			byte dark_alpha = 255;
			// was currentcolor: changes with the element's color. == compares only what is drawn
			bool follows_color = false;

			static const web_color transparent;
			static const web_color black;
			static const web_color white;
			static const web_color current_color;

			web_color() = default;

			web_color(byte r, byte g, byte b, byte a = 255) : red(r), green(g), blue(b), alpha(a) {}

			web_color(bool is_current_color) : is_current_color(is_current_color) {}

			bool operator==(web_color color) const
			{
				return red == color.red && green == color.green && blue == color.blue && alpha == color.alpha &&
				       is_current_color == color.is_current_color && has_dark == color.has_dark &&
				       (!has_dark || (dark_red == color.dark_red && dark_green == color.dark_green && dark_blue == color.dark_blue &&
				                      dark_alpha == color.dark_alpha));
			}

			bool operator!=(web_color color) const { return !(*this == color); }

			// currentcolor of an element with this color
			web_color followed() const
			{
				web_color c = *this;
				c.follows_color = true;
				return c;
			}

			web_color darken(double fraction) const;

			web_color for_scheme(bool dark) const
			{
				if(!has_dark) return *this;
				if(dark) return web_color(dark_red, dark_green, dark_blue, dark_alpha);

				web_color c = *this;
				c.has_dark = false;
				return c;
			}

			std::string to_string() const;
	};

	bool parse_color(const css_token& token, web_color& color, document_container* container);
} // namespace yurba::html

#endif // YURBA_HTML_WEB_COLOR_H
