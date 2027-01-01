#pragma once
#include "html.h"
#include "html_tag.h"
#include "document.h"
#include "el_before_after.h"
#include <optional>

namespace yurba::html
{
	// the name is a class, an id or the attribute of one: nothing of an element but its rules reads it
	bool own_name(const std::pair<attr_select_type, string_id>& name);

	// the style compute_styles() makes for the element, before a transition writes to it (document::keep_known_restyle)
	struct made_style
	{
			const html_tag* el = nullptr;
			std::shared_ptr<css_properties> style;
			std::string custom_before;                       // style::custom_properties_text
			std::shared_ptr<const style::subst_delta> reads; // null: nothing read through var(), or not known
	};

	inline thread_local made_style t_made_style;

	// what html_tag::make_rules makes; with what a known restyle by these rules needs where they use var()
	struct rules_with_vars : matched_rules
	{
			struct var_use
			{
					std::shared_ptr<css_properties> style; // known_restyle::after
					const css_properties* before = nullptr;
					const css_properties* parent = nullptr;
					std::vector<std::pair<string_id, property_value>> decls; // html_tag::m_var_decls
					std::shared_ptr<const style::subst_delta> reads;
			};

			mutable std::vector<var_use> var_uses;

			static const var_use* of(const known_restyle& known)
			{
				for(const auto& use : static_cast<const rules_with_vars&>(*known.rules).var_uses)
				{
					if(use.style == known.after && use.before == known.before.get() && use.parent == known.parent.get()) return &use;
				}

				return nullptr;
			}
	};

	// whether the lists give one style: they differ only in rules of the element itself that are not in use
	bool same_in_use(const used_list& a, const used_list& b);

	// what [name=value] and the like ask of a value; it comes in lower case for a selector that takes any case
	bool attribute_value_matches(const std::string& written, attr_matcher matcher, const std::string& value);

	namespace html_tag_detail
	{
		// what the boxes of a text are made by: which spaces get one (el_text::is_white_space) and where words are cut
		inline uint32_t text_boxes_key(const css_properties& c)
		{
			const white_space ws = c.get_white_space();
			const bool keeps_spaces = !is_one_of(ws, white_space_normal, white_space_nowrap, white_space_pre_line);
			const bool wraps = ws != white_space_nowrap && ws != white_space_pre;

			const bool rtl = c.get_direction() == direction_rtl;

			return (keeps_spaces ? 1u : 0u) | (wraps ? 2u : 0u) | (rtl ? 4u : 0u) | static_cast<uint32_t>(c.get_word_break()) << 8 |
			       static_cast<uint32_t>(c.get_line_break()) << 16 | static_cast<uint32_t>(c.get_hyphens()) << 24;
		}

		// The scratch heap for an element's cascade (html_tag::add_style). YURBA_HTML_NO_SCRATCH_CASCADE=1 turns it off.
		struct cascade_scratch
		{
				std::optional<scratch_scope> scope;

				cascade_scratch()
				{
					static const bool off = getenv("YURBA_HTML_NO_SCRATCH_CASCADE") != nullptr;
					if(!off) scope.emplace();
				}
		};

		// 1, 0, -1 = unknown; cached so selectors don't lock the document each time
		inline thread_local int t_doc_shadow = -1;

		// the document's scope groups (document::scope_class) and their chains (document::group_chain), cached with
		// t_doc_shadow
		inline thread_local const std::vector<int>* t_scope_groups = nullptr;
		inline thread_local const std::vector<std::vector<int>>* t_group_chains = nullptr;

		struct shadow_doc_guard
		{
				int saved;
				const std::vector<int>* saved_groups;
				const std::vector<std::vector<int>>* saved_chains;

				explicit shadow_doc_guard(const element* el)
					: saved(t_doc_shadow), saved_groups(t_scope_groups), saved_chains(t_group_chains)
				{
					auto doc = el->get_document();
					t_doc_shadow = doc && doc->has_shadow_trees() ? 1 : 0;
					t_scope_groups = doc ? &doc->scope_groups() : nullptr;
					t_group_chains = doc ? &doc->group_chains() : nullptr;
				}

				~shadow_doc_guard()
				{
					t_doc_shadow = saved;
					t_scope_groups = saved_groups;
					t_group_chains = saved_chains;
				}
		};

		// selector scope of a tree scope: its group id if it has one
		inline int scope_class_of(const element* el, int scope)
		{
			if(scope <= 0) return scope;

			if(t_scope_groups)
			{
				const auto& groups = *t_scope_groups;
				return (size_t) scope < groups.size() && groups[(size_t) scope] ? groups[(size_t) scope] : scope;
			}

			auto doc = el->get_document();
			return doc ? doc->scope_class(scope) : scope;
		}

		inline const std::vector<int>* group_chain_of(const element* el, int group)
		{
			if(group < document::scope_group_base) return nullptr;

			if(t_group_chains)
			{
				const size_t at = (size_t) (group - document::scope_group_base);
				return at < t_group_chains->size() && !(*t_group_chains)[at].empty() ? &(*t_group_chains)[at] : nullptr;
			}

			auto doc = el->get_document();
			return doc ? doc->group_chain(group) : nullptr;
		}

		// a tree of selector scope cls (scope_class_of) uses the rules of scope rule: its own or its group's chain's
		inline bool uses_rule_scope(const element* el, int cls, int rule)
		{
			if(const std::vector<int>* chain = group_chain_of(el, cls)) return std::ranges::contains(*chain, rule);
			return cls == rule;
		}

		inline void add_rule_scopes(const element* el, int cls, std::vector<int>& out)
		{
			if(const std::vector<int>* chain = group_chain_of(el, cls))
				out.insert(out.end(), chain->begin(), chain->end());
			else
				out.push_back(cls);
		}

		// any of the comma-separated ranges, by extended filtering
		inline bool lang_matches(const std::string& element_lang, const std::string& ranges)
		{
			const std::string lang = lowcase(element_lang);
			if(lang.empty()) return false;

			size_t start = 0;
			while(start <= ranges.size())
			{
				size_t end = ranges.find(',', start);
				if(end == std::string::npos) end = ranges.size();

				std::string range = lowcase(ranges.substr(start, end - start));
				start = end + 1;
				trim(range);
				if(range.size() >= 2 && (range.front() == '"' || range.front() == '\'')) range = range.substr(1, range.size() - 2);

				if(range.empty()) continue;
				if(range == "*") return true;

				if(range.starts_with("*-"))
				{
					// *-CH: that subtag anywhere
					if(("-" + lang + "-").contains(range.substr(1) + "-")) return true;
					continue;
				}

				if(lang == range || lang.compare(0, range.size() + 1, range + "-") == 0) return true;
			}

			return false;
		}

		inline string_id first_letter_name()
		{
			static const string_id id = _id("first-letter");
			return id;
		}

		inline string_id first_line_name()
		{
			static const string_id id = _id("first-line");
			return id;
		}

		inline string_id selection_name()
		{
			static const string_id id = _id("selection");
			return id;
		}

		inline html_tag* backdrop_origin(const html_tag* backdrop)
		{
			auto par = backdrop->parent();
			if(!par) return nullptr;

			const auto& siblings = par->children();
			for(auto it = siblings.begin(); it != siblings.end(); ++it)
			{
				if(it->get() != backdrop) continue;

				++it;
				return it == siblings.end() ? nullptr : dynamic_cast<html_tag*>(it->get());
			}

			return nullptr;
		}

		inline thread_local rule_context t_rule_context = context_own;

		inline el_before_after_base* pseudo_element(element* el)
		{
			if(el->tag() != __tag_before_ && el->tag() != __tag_after_) return nullptr;
			return dynamic_cast<el_before_after_base*>(el);
		}

		inline thread_local bool t_matching_backdrop = false;
		inline thread_local int t_matching_scrollbar = -1;

		// the pseudo-element html_tag::pseudo_style asks for, which matches only then
		inline thread_local string_id t_matching_pseudo = empty_id;

		inline string_id marker_name()
		{
			static const string_id name = _id("marker");
			return name;
		}

		// :hover/:active after a scrollbar pseudo-element mean the part's state, not the element's: bit 0 hovered, bit 1 pressed
		inline thread_local int t_scrollbar_state = 0;

		// tree scope of the rule being matched, -1 if unscoped
		inline thread_local int t_rule_scope = -1;

		struct rule_scope_guard
		{
				int saved;

				explicit rule_scope_guard(int scope) : saved(t_rule_scope) { t_rule_scope = scope; }

				~rule_scope_guard() { t_rule_scope = saved; }
		};

		// matching another element's compound; a :has() there needs its subtree restyled
		inline thread_local int t_left_level = 0;

		// same, through a sibling combinator
		inline thread_local int t_sibling_level = 0;

		inline void mark_structure(const element::ptr& el, uint16_t flags)
		{
			if(auto tag = el ? el->as_html_tag() : nullptr)
			{
				if((tag->structure_flags() & flags) != flags)
				{
					tag->add_structure_flags(flags);
					if(flags & (html_tag::sf_has_self | html_tag::sf_has_subtree))
					{
						if(auto doc = tag->get_document()) doc->note_has_subjects();
					}
				}
			}
		}

		// Elements re-matched outside a walk: the ancestor names of the last parent, for the three sheets and for
		// siblings. The tree and its names must not change while the scope is open.
		struct rematch_scope
		{
				rematch_scope* saved;
				const element* parent = nullptr;
				css_bloom names;
				std::vector<int> candidates;

				inline static thread_local rematch_scope* t_current = nullptr;

				rematch_scope() : saved(t_current) { t_current = this; }

				~rematch_scope() { t_current = saved; }

				rematch_scope(const rematch_scope&) = delete;
				rematch_scope& operator=(const rematch_scope&) = delete;

				const css_bloom& names_above(const element* par)
				{
					if(par == parent) return names;

					names = css_bloom();
					parent = par;
					for(const element* p = par; p; p = p->parent_ptr())
						p->add_names(names);

					return names;
				}
		};

		// YURBA_HTML_RESTYLE_CHECK: the elements restyled since the last layout, for document::check_restyled, which
		// computes without the style cache
		inline thread_local bool t_checking_styles = false;
		inline thread_local std::vector<std::weak_ptr<element>> t_restyled;

		// remake_presentational_hints(): the element's own hints only
		inline thread_local bool t_own_hints_only = false;
	} // namespace html_tag_detail

	using namespace html_tag_detail;
} // namespace yurba::html
