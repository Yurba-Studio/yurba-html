#ifndef YURBA_HTML_DOCUMENT_TYPES_H
#define YURBA_HTML_DOCUMENT_TYPES_H

#include <cstring>
#include <future>
#include <memory>
#include <string>
#include <vector>
#include "stylesheet.h"
#include "types.h"

namespace yurba::html
{
	struct sheet_clone;

	struct css_text
	{
			using vector = std::vector<css_text>;

			std::string text;
			std::string baseurl;
			std::string media;
			// 0 for the document, else a shadow tree id
			int scope = 0;
			int sheet = 0; // 0 if permanent
			// parsed on a pool thread while the document loads
			std::shared_future<raw_rule::vector> rules;
			// a sheet an earlier document parsed: the copies of its rules, made on a pool thread while the document loads
			std::shared_ptr<sheet_clone> clone;
			// earlier m_css entry with the same text (before finalize): reuse copies of its rules if it had only rules
			int copy_of = -1;
			// of the text, which goes to the parser before the rules are counted
			size_t size = 0;
			// set before finalize: the text's hash when the sheet can go to the cache of parsed sheets, which keeps the text
			uint64_t cache_hash = 0;

			css_text() = default;

			css_text(const char* txt, const char* url, const char* media_str, int scope_id = 0)
				: text(txt ? txt : ""),
				  size(txt ? strlen(txt) : 0),
				  baseurl(url ? url : ""),
				  media(media_str ? media_str : ""),
				  scope(scope_id)
			{
			}
	};

	class dumper
	{
		public:
			virtual ~dumper() = default;
			virtual void begin_node(const std::string& descr) = 0;
			virtual void end_node() = 0;
			virtual void begin_attrs_group(const std::string& descr) = 0;
			virtual void end_attrs_group() = 0;
			virtual void add_attr(const std::string& name, const std::string& value) = 0;
	};

	class html_tag;
	class render_item;
	class el_image;

	// byte offsets into el_text nodes; end is exclusive
	struct text_range
	{
			std::shared_ptr<element> start_el;
			std::shared_ptr<element> end_el;
			size_t start = 0;
			size_t end = 0;

			bool empty() const { return !start_el || !end_el || (start_el == end_el && start == end); }
	};

	// a find-in-page match in one text node: its bytes; current: the match the find bar is on
	struct text_mark
	{
			size_t start = 0;
			size_t end = 0;
			bool current = false;
	};

	struct page_text_run
	{
			std::shared_ptr<element> el;
			size_t base = 0; // byte offset of text in the node's text
			std::string text;
			position box; // document coordinates, after CSS transforms
			position layout;
			uint_ptr font = 0;
			bool space = false;
	};

	// name: the animation name, or the CSS property for transition events
	struct animation_event
	{
			std::shared_ptr<element> target; // for ::before/::after, the element they belong to
			std::string type;
			std::string name;
			double elapsed = 0; // seconds
			std::string pseudo;
	};

	class css_properties;
	class css_selector;

	// a style attribute, parsed (document::inline_style)
	struct inline_style_entry
	{
			std::shared_ptr<const style> parsed;
			// the text without its transform and z-index declarations, when it has any: elements whose style differs only
			// in those share a style cache entry (html_tag::compute_styles); a map gives each marker its own
			std::string near_text;
			bool has_near = false;
	};

	struct style_cache_entry
	{
			std::shared_ptr<css_properties> parent; // held, so a write to it makes a copy
			// the parent's css_properties::parent_value_key, or its address where the element reads more of it
			uint64_t parent_key = 0;
			// other parents with the same key match too (the element declares no inherit)
			bool by_value = false;
			// held because an entry kept for a whole script task compares them by address
			used_list selectors;
			// the element's declarations after var() substitution, shared with the elements that hit the entry
			std::shared_ptr<props_map> props;
			std::shared_ptr<props_map> ua_values;
			style::build_state state;
			std::string style_attr;
			string_id tag = empty_id;
			bool replaced = false;
			int scope = 0;
			std::shared_ptr<css_properties> result;
			uint64_t layout_sig = 0;
			std::shared_ptr<const style::subst_delta> subst;
			// keyed by inline_style_entry::near_text (style_attr): only transform and z-index are computed again
			bool is_near = false;
	};
} // namespace yurba::html

#endif // YURBA_HTML_DOCUMENT_TYPES_H
