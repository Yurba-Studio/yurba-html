#ifndef YURBA_HTML_URL_H
#define YURBA_HTML_URL_H

#include <string>
#include <string_view>

// WHATWG URLs, parsed by ada (third_party/ada)
namespace yurba::html
{
	// ref resolved against base; ref unchanged when either doesn't parse
	std::string resolve_url(std::string_view base, std::string_view ref);

	// the serialized origin ("https://example.com", "null"); file URLs give "file://"
	std::string url_origin(std::string_view url);
} // namespace yurba::html

#endif // YURBA_HTML_URL_H
