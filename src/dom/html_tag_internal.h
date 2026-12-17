// Helpers the html_tag*.cpp files share: selector matching state, scope groups, pseudo-element names.
#pragma once
#include "html_tag.h"
#include "document.h"
#include <optional>

namespace yurba::html
{
    namespace html_tag_detail
    {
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
        inline thread_local const std::vector<int>*              t_scope_groups = nullptr;
        inline thread_local const std::vector<std::vector<int>>* t_group_chains = nullptr;

        struct shadow_doc_guard
        {
            int                                    saved;
            const std::vector<int>*                saved_groups;
            const std::vector<std::vector<int>>*   saved_chains;
            explicit shadow_doc_guard(const element* el) :
                saved(t_doc_shadow),
                saved_groups(t_scope_groups),
                saved_chains(t_group_chains)
            {
                auto doc       = el->get_document();
                t_doc_shadow   = doc && doc->has_shadow_trees() ? 1 : 0;
                t_scope_groups = doc ? &doc->scope_groups() : nullptr;
                t_group_chains = doc ? &doc->group_chains() : nullptr;
            }
            ~shadow_doc_guard()
            {
                t_doc_shadow   = saved;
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
            if(const std::vector<int>* chain = group_chain_of(el, cls)) out.insert(out.end(), chain->begin(), chain->end());
            else out.push_back(cls);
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

        inline thread_local bool t_matching_backdrop = false;
        inline thread_local int t_matching_scrollbar = -1;
        // ::selection matches only while html_tag::selection_style asks
        inline thread_local bool t_matching_selection = false;
        // :hover/:active after a scrollbar pseudo-element mean the part's state, not the element's: bit 0 hovered, bit 1 pressed
        inline thread_local int t_scrollbar_state = 0;

        // tree scope of the rule being matched, -1 if unscoped
        inline thread_local int t_rule_scope = -1;

        struct rule_scope_guard
        {
            int saved;
            explicit rule_scope_guard(int scope) :
                saved(t_rule_scope)
            {
                t_rule_scope = scope;
            }
            ~rule_scope_guard() { t_rule_scope = saved; }
        };

        // remake_presentational_hints(): the element's own hints only
        inline thread_local bool t_own_hints_only = false;
    } // namespace html_tag_detail
    using namespace html_tag_detail;
} // namespace yurba::html
