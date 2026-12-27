#ifndef YURBA_HTML_DOCUMENT_TYPES_H
#define YURBA_HTML_DOCUMENT_TYPES_H

#include <array>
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

	// what a restyle is for: the classes, ids and attributes that changed
	using name_changes = std::vector<std::pair<attr_select_type, string_id>>;

	// an element's rules after a change of names
	struct matched_rules
	{
			used_list used;
			uint32_t master = 0; // how many of them are the browser's own
			// the declarations of those in use, in order; presentational hints go after the first master_sources
			std::vector<std::pair<std::shared_ptr<style>, rule_context>> sources;
			size_t master_sources = 0;
			bool same = false; // as before the change
	};

	// The rules to test after a change of names, for elements alike in all that picks an element's rules: the rows of a list
	// share them, and the lists they lead to. Lives as long as the style cache.
	struct rule_changes
	{
			struct test
			{
					int sheet = 0;
					css_selector::ptr sel;
			};

			static constexpr size_t max_tests = 24;
			// of each test: 0 no match, 1 matches but a state or a media query is off, 2 in use
			using outcome = std::array<int8_t, max_tests>;

			used_list before;
			std::vector<int8_t> before_sheets; // of each rule before
			name_changes names;
			std::array<size_t, 3> versions{}; // of the sheets
			string_id tag = empty_id;
			string_id id = empty_id;
			std::vector<string_id> classes;
			std::vector<std::string> attrs;
			int scope = 0;
			int shadow = 0;
			bool slotted = false;

			bool usable = false;
			std::vector<test> tests;
			std::vector<std::pair<outcome, std::shared_ptr<const matched_rules>>> results;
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

	// What a restyle by changed names made of one element (document::keep_known_restyle), for the others with the same style
	// before, the same parent's style and the same new rules. Only of a change that needs no more than a repaint or a layout.
	struct known_restyle
	{
			// what it asks of the boxes; a change of display, white space or positioning is never kept here
			enum change_kind : uint8_t
			{
				change_paint,
				change_layout
			};

			std::shared_ptr<const matched_rules> rules;
			std::shared_ptr<css_properties> parent;
			std::shared_ptr<css_properties> before;

			std::shared_ptr<css_properties> after;
			used_list used;
			std::shared_ptr<props_map> props;
			std::shared_ptr<props_map> ua_values;
			style::build_state state;
			uint64_t layout_sig = 0;

			change_kind change = change_layout;
			bool same_inherited = false;    // the values children get without asking for them
			bool same_for_children = false; // and all others they can read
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
			std::shared_ptr<props_map> hints;          // of the presentational attributes, the pool's copy
			std::vector<std::shared_ptr<style>> rules; // html_tag::pseudo_rules
			string_id tag = empty_id;
			bool replaced = false;
			int scope = 0;
			std::shared_ptr<css_properties> result;
			uint64_t layout_sig = 0;
			std::shared_ptr<const style::subst_delta> subst;
			// keyed by inline_style_entry::near_text (style_attr): only transform and z-index are computed again
			bool is_near = false;
	};

	struct doctype_names
	{
			std::string name;
			std::string public_id;
			std::string system_id;
	};
} // namespace yurba::html

#endif // YURBA_HTML_DOCUMENT_TYPES_H
