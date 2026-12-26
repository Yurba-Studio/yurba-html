#include "style_pool.h"
#include <algorithm>
#include <type_traits>
#include <variant>
#include "style_same.h"

namespace yurba::html
{
	bool same_declared(const property_value& a, const property_value& b)
	{
		if(a.index() != b.index()) return false;

		return std::visit(
			[&b](const auto& x)
			{
				using T = std::decay_t<decltype(x)>;
				if constexpr(std::is_empty_v<T>)
					return true;
				else
					return style_same(x, std::get<T>(b));
			},
			a);
	}

	namespace
	{
		uint64_t mix(uint64_t h, uint64_t v)
		{
			return (h ^ v) * 1099511628211ull;
		}

		bool same_value(const property_value& a, const property_value& b)
		{
			return a.m_important == b.m_important && a.m_has_var == b.m_has_var && a.m_order == b.m_order && a.m_cascade == b.m_cascade &&
			       a.m_revert == b.m_revert && a.m_context == b.m_context && same_declared(a, b);
		}

		bool same_map(const props_map& a, const props_map& b)
		{
			return std::equal(a.begin(), a.end(), b.begin(), b.end(),
			                  [](const auto& x, const auto& y) { return x.first == y.first && same_value(x.second, y.second); });
		}
	} // namespace

	template<class T>
	template<class Same>
	std::shared_ptr<T> style_pool::table<T>::keep(uint64_t hash, const std::shared_ptr<T>& value, Same&& same)
	{
		const auto [first, last] = items.equal_range(hash);
		for(auto it = first; it != last; ++it)
		{
			auto have = it->second.lock();
			if(have && same(*have, *value)) return have;
		}

		// the entries of maps nobody has any more
		if(items.size() >= sweep_at)
		{
			std::erase_if(items, [](const auto& e) { return e.second.expired(); });
			sweep_at = std::max<size_t>(1024, items.size() * 2);
		}

		auto copy = std::make_shared<T>(*value);
		items.emplace(hash, copy);
		return copy;
	}

	std::shared_ptr<props_map> style_pool::keep(const std::shared_ptr<props_map>& map)
	{
		if(!map) return nullptr;

		// the values themselves are only compared
		uint64_t h = 1469598103934665603ull;
		for(const auto& [name, value] : *map)
			h = mix(mix(h, static_cast<uint64_t>(name) << 8 | value.index()), static_cast<uint64_t>(static_cast<uint32_t>(value.m_order)));

		return m_maps.keep(h, map, same_map);
	}

	std::shared_ptr<std::vector<used_selector>> style_pool::keep(const std::shared_ptr<std::vector<used_selector>>& list)
	{
		if(!list) return nullptr;

		uint64_t h = 1469598103934665603ull;
		for(const auto& s : *list)
			h = mix(h, reinterpret_cast<uintptr_t>(s.m_selector.get()) * 2 + (s.m_used ? 1 : 0));

		return m_lists.keep(h, list, [](const auto& a, const auto& b) { return a == b; });
	}
} // namespace yurba::html
