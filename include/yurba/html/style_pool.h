#ifndef YURBA_HTML_STYLE_POOL_H
#define YURBA_HTML_STYLE_POOL_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include "css_selector.h"
#include "style.h"

namespace yurba::html
{
	// One copy per document of equal declaration maps and matched rule lists. Elements that miss the computed style
	// cache (their parents' styles differ) mostly end up with declarations another element has: on github.com four of
	// five. Holders copy before they write (style::props, used_list::edit), so sharing changes nothing for them. The
	// pool keeps nothing alive.
	class style_pool
	{
		public:
			// an equal map that stays, or a copy of this one, which may be on the scratch heap
			std::shared_ptr<props_map> keep(const std::shared_ptr<props_map>& map);
			std::shared_ptr<std::vector<used_selector>> keep(const std::shared_ptr<std::vector<used_selector>>& list);

		private:
			template<class T>
			struct table
			{
					std::unordered_multimap<uint64_t, std::weak_ptr<T>> items;
					size_t sweep_at = 1024;

					template<class Same>
					std::shared_ptr<T> keep(uint64_t hash, const std::shared_ptr<T>& value, Same&& same);
			};

			table<props_map> m_maps;
			table<std::vector<used_selector>> m_lists;
	};
} // namespace yurba::html

#endif // YURBA_HTML_STYLE_POOL_H
