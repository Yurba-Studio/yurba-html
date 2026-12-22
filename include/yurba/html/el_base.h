#ifndef YURBA_HTML_EL_BASE_H
#define YURBA_HTML_EL_BASE_H

#include "html_tag.h"

namespace yurba::html
{
	class el_base : public html_tag
	{
			bool m_had_href = false;

		public:
			explicit el_base(const std::shared_ptr<html::document>& doc);
			~el_base() override;

			void parse_attributes() override;
	};
} // namespace yurba::html

#endif // YURBA_HTML_EL_BASE_H
