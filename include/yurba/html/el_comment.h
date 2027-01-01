#ifndef YURBA_HTML_EL_COMMENT_H
#define YURBA_HTML_EL_COMMENT_H

#include "element.h"

namespace yurba::html
{
	class el_comment : public element
	{
			std::string m_text;
			std::string m_target;

		public:
			explicit el_comment(const std::shared_ptr<document>& doc);

			void get_text(std::string& text) const override;
			void set_data(const char* data) override;

			// a processing instruction (<?target data?>) is a comment with a target
			const std::string& target() const { return m_target; }

			void set_target(std::string target) { m_target = std::move(target); }

			std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& /*parent_ri*/) override { return nullptr; }
	};
} // namespace yurba::html

#endif // YURBA_HTML_EL_COMMENT_H
