#include "url.h"
#include <ada.h>

namespace yurba::html
{
	std::string resolve_url(std::string_view base, std::string_view ref)
	{
		auto b = ada::parse(base);
		auto u = b ? ada::parse(ref, &*b) : ada::parse(ref);
		return u ? std::string(u->get_href()) : std::string(ref);
	}

	std::string url_origin(std::string_view url)
	{
		auto u = ada::parse(url);
		if(!u) return "null";
		if(u->type == ada::scheme::type::FILE) return "file://";

		return u->get_origin();
	}
} // namespace yurba::html
