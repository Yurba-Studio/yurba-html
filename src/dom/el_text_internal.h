#pragma once
#include <string>
#include <vector>

namespace yurba::html
{
	namespace el_text_detail
	{
		struct code_point
		{
				char32_t c;
				size_t pos; // byte offset
				size_t len;
		};

		template<class F>
		void each_code_point(const std::string& s, F&& found)
		{
			for(size_t i = 0; i < s.size();)
			{
				unsigned char b = static_cast<unsigned char>(s[i]);
				size_t len = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
				if(i + len > s.size()) len = 1;

				char32_t c = len == 1 ? b : len == 2 ? (b & 0x1F) : len == 3 ? (b & 0x0F) : (b & 0x07);
				for(size_t k = 1; k < len; k++)
					c = (c << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);

				found(code_point{c, i, len});
				i += len;
			}
		}

		std::vector<code_point> decode_utf8(const std::string& s);

		// combining marks and joiners: no break before them
		inline bool extends(char32_t c)
		{
			return (c >= 0x300 && c <= 0x36F) || (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x1DC0 && c <= 0x1DFF) ||
			       (c >= 0x20D0 && c <= 0x20FF) || (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x200D ||
			       (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0100 && c <= 0xE01EF);
		}
	} // namespace el_text_detail

	using namespace el_text_detail;
} // namespace yurba::html
