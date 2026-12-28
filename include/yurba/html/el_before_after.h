#ifndef YURBA_HTML_EL_BEFORE_AFTER_H
#define YURBA_HTML_EL_BEFORE_AFTER_H

#include "html_tag.h"

namespace yurba::html
{
	// a counter in scope (document::update_counters)
	struct counter_scope
	{
			string_id name = empty_id;
			int depth = 0; // of the element that made it
			int value = 0;
	};

	class el_before_after_base : public html_tag
	{
		public:
			el_before_after_base(const std::shared_ptr<document>& doc, bool before);

			void add_style(const style& style) override;
			// add_style() of a rule: combined when the declarations are first read
			void add_rule(const std::shared_ptr<style>& rule, bool own_tree);
			void compute_styles(bool recursive = true) override;
			void refresh_styles(bool recursive = true) override;
			void forget_rules();
			void take_rules(const el_before_after_base& src);
			// false: content is none, there is no such pseudo-element
			bool has_content() const;

			// the text of open-quote and close-quote; the style has to be known
			void fill_quotes();

			const std::vector<std::shared_ptr<style>>* pseudo_rules() const override { return m_rules_known ? &m_rules : nullptr; }

			// scopes: outer counters first; true if a text changed
			bool fill_counters(const std::vector<counter_scope>& scopes);

		private:
			struct counter_text
			{
					std::weak_ptr<element> text;
					string_id name = empty_id;
					int style = 0;    // a list_style_type
					bool all = false; // counters()
					std::string separator;
			};

			void add_content(const style& style);
			void add_text(const std::string& txt);
			void add_function(const std::string& fnc, const std::string& params);
			void add_keywords(const std::string& words);
			void add_counter(const std::string& params, bool all);
			static void add_escape(const std::string& txt, size_t& i, std::string& out);
			static std::string convert_escape(const char* txt);
			// true: open quote; compute_styles fills them from the quotes property
			std::vector<std::pair<std::weak_ptr<element>, bool>> m_quotes;
			std::vector<counter_text> m_counters;
			std::vector<std::shared_ptr<style>> m_rules;
			bool m_rules_known = true;
	};

	class el_before : public el_before_after_base
	{
		public:
			explicit el_before(const std::shared_ptr<document>& doc) : el_before_after_base(doc, true) {}
	};

	class el_after : public el_before_after_base
	{
		public:
			explicit el_after(const std::shared_ptr<document>& doc) : el_before_after_base(doc, false) {}
	};
} // namespace yurba::html

#endif // YURBA_HTML_EL_BEFORE_AFTER_H
