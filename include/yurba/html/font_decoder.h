#pragma once

#include <string>

namespace yurba::html
{
	// WOFF, WOFF2 or sfnt to an sfnt AddFontMemResourceEx can load
	bool decode_web_font(const std::string& data, std::string& sfnt);
} // namespace yurba::html
