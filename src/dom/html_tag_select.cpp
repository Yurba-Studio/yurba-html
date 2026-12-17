// html_tag selector matching: compound and complex selectors, pseudo-classes, :has(), attributes, siblings.
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>

#include "html.h"
#include "document.h"
#include "document_container.h"
#include "el_meter.h"
#include "el_svg.h"
#include "unicode_tables.h"
#include "el_before_after.h"
#include "el_text.h"
#include "el_break.h"
#include "el_control.h"
#include "element_animations.h"
#include "html_microsyntaxes.h"
#include "html_tag.h"
#include "iterators.h"
#include "line_box.h"
#include "num_cvt.h"
#include "render_item.h"
#include "render_inline_context.h"
#include "render_inline.h"
#include "stylesheet.h"
#include "table.h"
#include "utf8_strings.h"
#include "internal.h"
#include "html_tag_internal.h"

namespace yurba::html
{
    // nullptr past the scope's host
    static element::ptr scoped_parent(const element* el)
    {
        if(t_rule_scope < 0) return el->parent();
        if(el->shadow_scope() != 0 && el->shadow_scope() == t_rule_scope && el->tree_scope() != t_rule_scope)
        {
            return nullptr;
        }
        for(auto p = el->parent(); p; p = p->parent())
        {
            if(p->tree_scope() == t_rule_scope || (p->shadow_scope() != 0 && p->shadow_scope() == t_rule_scope))
            {
                return p;
            }
        }
        return nullptr;
    }

    static bool has_host_pseudo(const css_element_selector& sel)
    {
        for(const auto& attr : sel.m_attrs)
        {
            if(attr.type == select_pseudo_class && (attr.name == _host_ || attr.name == _host_context_)) return true;
        }
        return false;
    }

    // The tree a scoped rule matches this element for: the rule's scope, or for a scope group rule the tree it
    // serves here (own tree, shadow tree for :host, slot's for ::slotted(), host's for ::part()). -1 if none.
    int html_tag::rule_tree(const css_selector& selector) const
    {
        const int rule = selector.m_scope;
        if(rule < document::scope_group_base) return rule;
        for(const auto& attr : selector.right().m_attrs)
        {
            if(attr.type != select_pseudo_element) continue;
            if(attr.name == _slotted_)
            {
                auto slot = parent();
                return slot && uses_rule_scope(this, scope_class_of(this, slot->tree_scope()), rule) ? slot->tree_scope() : -1;
            }
            if(attr.name == _part_)
            {
                const int    own  = tree_scope();
                element::ptr host = parent();
                while(host && host->shadow_scope() != own) host = host->parent();
                return own != 0 && host && uses_rule_scope(this, scope_class_of(this, host->tree_scope()), rule) ? host->tree_scope() : -1;
            }
        }
        const bool in_own    = uses_rule_scope(this, scope_class_of(this, tree_scope()), rule);
        const bool in_shadow = m_shadow_scope != 0 && uses_rule_scope(this, scope_class_of(this, m_shadow_scope), rule);
        // both when a component contains one of its own kind: a :host compound belongs to the shadow tree
        if(in_shadow && (!in_own || has_host_pseudo(selector.right()))) return m_shadow_scope;
        return in_own ? tree_scope() : -1;
    }

    // a scoped rule matches in its scope, plus the host via :host, ::slotted() and ::part()
    int html_tag::select_scoped(const css_selector& selector, bool apply_pseudo)
    {
        const bool grouped = selector.m_scope >= document::scope_group_base;
        const int  rule    = grouped ? rule_tree(selector) : selector.m_scope;
        if(rule < 0) return select_no_match;
        const int own = tree_scope();
        const css_attr_span attrs = selector.right().m_attrs;
        for(size_t i = 0; i < attrs.size(); i++)
        {
            const auto& attr = attrs[i];
            if(attr.type != select_pseudo_element) continue;
            if(attr.name == _slotted_)
            {
                auto slot = parent();
                if(!m_slotted || !slot || slot->tag() != _slot_ || slot->tree_scope() != rule) return select_no_match;
                if(attr.selector_list().empty()) return select_no_match;
                int res;
                {
                    rule_scope_guard unscoped(-1);
                    res = select(*attr.selector_list()[0], apply_pseudo);
                }
                if(res == select_no_match) return select_no_match;
                css_selector rest = selector;
                rest.m_body       = selector.chain().body()->without_rightmost_attr(i);
                rule_scope_guard scoped(rule);
                int slot_res = slot->select(rest, apply_pseudo);
                if(slot_res == select_no_match) return select_no_match;
                return slot_res | (res & select_match_pseudo_class);
            }
            if(attr.name == _part_)
            {
                if(own == 0 || own == rule) return select_no_match;
                element::ptr host = parent();
                while(host && host->shadow_scope() != own) host = host->parent();
                if(!host || host->tree_scope() != rule) return select_no_match;
                const char* parts = get_attr("part");
                if(!parts) return select_no_match;
                string_vector own_parts, names;
                split_string(parts, own_parts, " \t\n\r\f");
                split_string(attr.value(), names, " ");
                for(const auto& name : names)
                {
                    if(!std::ranges::contains(own_parts, name)) return select_no_match;
                }
                css_selector rest = selector;
                rest.m_body       = selector.chain().body()->without_rightmost_attr(i);
                rule_scope_guard scoped(rule);
                return host->select(rest, apply_pseudo);
            }
        }
        if(own != rule && !(m_shadow_scope != 0 && m_shadow_scope == rule)) return select_no_match;
        rule_scope_guard scoped(rule);
        return select(selector, apply_pseudo);
    }

    int html_tag::select(const css_selector::vector& selector_list, bool apply_pseudo)
    {
        for(const auto& sel : selector_list)
        {
            if(int result = select(*sel, apply_pseudo))
            {
                return result;
            }
        }
        return select_no_match;
    }

    int html::html_tag::select(const std::string& selector)
    {
        css_selector sel;
        sel.parse(selector, get_document()->mode());
        return select(sel, true);
    }

    // no ancestor can match either; stops descendant walks that would be exponential
    static thread_local bool t_select_fails_completely = false;
    // matching another element's compound; a :has() there needs its subtree restyled
    static thread_local int t_left_level = 0;
    // same, through a sibling combinator
    static thread_local int t_sibling_level = 0;

    static void mark_structure(const element::ptr& el, uint16_t flags)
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

    int html::html_tag::select(const css_selector& selector, bool apply_pseudo)
    {
        // the ::backdrop box matches through its dialog, nothing else does
        if(m_tag == __tag_backdrop_)
        {
            const css_attr_span attrs = selector.right().m_attrs;
            bool backdrop_rule = std::any_of(attrs.begin(), attrs.end(), [](const css_attribute_selector& a) {
                return a.type == select_pseudo_element && a.name == _backdrop_;
            });
            html_tag* origin = backdrop_rule ? backdrop_origin(this) : nullptr;
            if(!origin) return select_no_match;
            bool saved          = t_matching_backdrop;
            t_matching_backdrop = true;
            int res             = origin->select(selector, apply_pseudo);
            t_matching_backdrop = saved;
            return res;
        }
        if(t_rule_scope < 0 && selector.m_scope >= 0)
        {
            bool shadow;
            if(t_doc_shadow >= 0) shadow = t_doc_shadow == 1;
            else
            {
                auto doc = get_document();
                shadow   = doc && doc->has_shadow_trees();
            }
            if(shadow) return select_scoped(selector, apply_pseudo);
        }
        return select_chain(selector.chain(), apply_pseudo);
    }

    // a compound and the ones on its left; the rightmost one through select(css_selector), which checks scopes first
    int html::html_tag::select_chain(css_compound_ref selector, bool apply_pseudo)
    {
        const css_element_selector right = selector.right();
        // the ::backdrop box matches through its dialog, nothing else does (here for a compound on the left)
        if(m_tag == __tag_backdrop_)
        {
            bool backdrop_rule = std::any_of(right.m_attrs.begin(), right.m_attrs.end(), [](const css_attribute_selector& a) {
                return a.type == select_pseudo_element && a.name == _backdrop_;
            });
            html_tag* origin = backdrop_rule ? backdrop_origin(this) : nullptr;
            if(!origin) return select_no_match;
            bool saved          = t_matching_backdrop;
            t_matching_backdrop = true;
            int res             = origin->select_chain(selector, apply_pseudo);
            t_matching_backdrop = saved;
            return res;
        }
        int right_res = select(right, apply_pseudo);
        if(right_res == select_no_match)
        {
            t_select_fails_completely = false;
            return select_no_match;
        }
        element::ptr el_parent = parent();
        element::ptr up        = t_rule_scope < 0 ? el_parent : scoped_parent(this);
        if(const css_compound_ref left_part = selector.left())
        {
            const css_combinator combinator = selector.combinator();
            bool sibling = combinator == combinator_adjacent_sibling || combinator == combinator_general_sibling;
            if(!(sibling ? el_parent : up))
            {
                t_select_fails_completely = true;
                return select_no_match;
            }
            if(sibling)
            {
                mark_structure(el_parent, combinator == combinator_adjacent_sibling ? sf_children_adjacent : sf_children_forward);
            }
            struct left_level
            {
                bool sibling;
                explicit left_level(bool s) : sibling(s)
                {
                    t_left_level++;
                    if(sibling) t_sibling_level++;
                }
                ~left_level()
                {
                    t_left_level--;
                    if(sibling) t_sibling_level--;
                }
            } left(sibling);
            switch(combinator)
            {
            case combinator_descendant:
                {
                    int res = select_no_match;
                    for(element::ptr el = up; el; el = t_rule_scope < 0 ? el->parent() : scoped_parent(el.get()))
                    {
                        t_select_fails_completely = false;
                        res                       = el->select_chain(left_part, apply_pseudo);
                        if(res != select_no_match || t_select_fails_completely) break;
                    }
                    if(res == select_no_match)
                    {
                        t_select_fails_completely = true;
                        return select_no_match;
                    }
                    if(res & select_match_pseudo_class)
                    {
                        right_res |= select_match_pseudo_class;
                    }
                }
                break;
            case combinator_child:
                {
                    t_select_fails_completely = false;
                    int res = up->select_chain(left_part, apply_pseudo);
                    if(res == select_no_match)
                    {
                        return select_no_match;
                    }
                    if(right_res != select_match_pseudo_class)
                    {
                        right_res |= res;
                    }
                }
                break;
            case combinator_adjacent_sibling:
                {
                    bool         is_pseudo = false;
                    element::ptr res       = el_parent->find_adjacent_sibling(shared_from_this(), left_part,
                                                                              apply_pseudo, &is_pseudo);
                    if(!res)
                    {
                        t_select_fails_completely = false; // not tracked through siblings
                        return select_no_match;
                    }
                    if(is_pseudo)
                    {
                        right_res |= select_match_pseudo_class;
                    }
                }
                break;
            case combinator_general_sibling:
                {
                    bool         is_pseudo = false;
                    element::ptr res =
                        el_parent->find_sibling(shared_from_this(), left_part, apply_pseudo, &is_pseudo);
                    if(!res)
                    {
                        t_select_fails_completely = false;
                        return select_no_match;
                    }
                    if(is_pseudo)
                    {
                        right_res |= select_match_pseudo_class;
                    }
                }
                break;
            default:
                t_select_fails_completely = false;
                right_res                 = select_no_match;
            }
        }
        return right_res;
    }

    int html::html_tag::select(const css_element_selector& selector, bool apply_pseudo)
    {
        if(selector.m_tag != star_id && selector.m_tag != m_tag)
        {
            return select_no_match;
        }
        // the host is featureless for its shadow tree's rules
        if(t_rule_scope >= 0 && tree_scope() != t_rule_scope &&
           (m_shadow_scope == 0 || m_shadow_scope != t_rule_scope || !has_host_pseudo(selector)))
        {
            return select_no_match;
        }

        int  res     = select_match;
        bool sb_part = false; // past a scrollbar pseudo-element

        for(const auto& attr : selector.m_attrs)
        {
            switch(attr.type)
            {
            case select_class:
                if(!(attr.name in m_classes))
                {
                    return select_no_match;
                }
                break;
            case select_id:
                if(attr.name != m_id)
                {
                    return select_no_match;
                }
                break;
            case select_pseudo_element:
                if(attr.name == __webkit_slider_thumb_ || attr.name == __webkit_slider_runnable_track_)
                {
                    if(!is_range_input()) return select_no_match;
                    res |= attr.name == __webkit_slider_thumb_ ? select_match_with_before : select_match_with_after;
                } else if(attr.name >= __webkit_progress_bar_ && attr.name <= __moz_meter_bar_)
                {
                    // the bar is "after", its fill "before" (el_meter); a meter's fill matches the pseudo-element of
                    // its zone
                    const bool progress = attr.name <= __moz_progress_bar_;
                    if(m_tag != (progress ? _progress_ : _meter_)) return select_no_match;
                    if(attr.name == __webkit_progress_bar_ || attr.name == __webkit_meter_bar_)
                    {
                        res |= select_match_with_after;
                        break;
                    }
                    if(attr.name == __webkit_meter_optimum_value_ || attr.name == __webkit_meter_suboptimum_value_ ||
                       attr.name == __webkit_meter_even_less_good_value_)
                    {
                        auto meter = dynamic_cast<const el_meter*>(this);
                        if(!meter) return select_no_match;
                        const auto zone = meter->zone();
                        const auto want = attr.name == __webkit_meter_optimum_value_      ? el_meter::zone_optimum
                                          : attr.name == __webkit_meter_suboptimum_value_ ? el_meter::zone_suboptimum
                                                                                          : el_meter::zone_even_less_good;
                        if(zone != want) return select_no_match;
                    }
                    res |= select_match_with_before;
                } else if(attr.name == _placeholder_)
                {
                    if((m_tag != _input_ && m_tag != _textarea_) || !find_placeholder())
                    {
                        return select_no_match;
                    }
                    res |= select_match_with_before;
                } else if((attr.name == _after_ || attr.name == _before_) && (m_tag == _input_ || m_tag == _textarea_))
                {
                    // checkbox and radio marks are the UA sheet's ::before
                    const char* type = get_attr("type");
                    if(m_tag == _textarea_ || !type ||
                       (t_strcasecmp(type, "checkbox") != 0 && t_strcasecmp(type, "radio") != 0))
                    {
                        return select_no_match;
                    }
                    res |= attr.name == _after_ ? select_match_with_after : select_match_with_before;
                } else if(attr.name == _after_)
                {
                    if(selector.m_attrs.size() == 1 && selector.m_tag == star_id && m_tag != __tag_after_)
                    {
                        return select_no_match;
                    }
                    res |= select_match_with_after;
                } else if(attr.name == _before_)
                {
                    if(selector.m_attrs.size() == 1 && selector.m_tag == star_id && m_tag != __tag_before_)
                    {
                        return select_no_match;
                    }
                    res |= select_match_with_before;
                } else if(attr.name == first_letter_name())
                {
                    res |= select_match_first_letter;
                } else if(attr.name == first_line_name())
                {
                    res |= select_match_first_line;
                } else if(attr.name == _backdrop_)
                {
                    if(!t_matching_backdrop) return select_no_match;
                } else if(attr.name == selection_name())
                {
                    if(!t_matching_selection) return select_no_match;
                } else if(attr.name >= __webkit_scrollbar_ && attr.name <= __webkit_resizer_)
                {
                    if(t_matching_scrollbar != (int) attr.name) return select_no_match;
                    sb_part = true;
                } else
                {
                    return select_no_match;
                }
                break;
            case select_pseudo_class:
                if(sb_part && (attr.name == _hover_ || attr.name == _active_))
                {
                    if(!(t_scrollbar_state & (attr.name == _hover_ ? 1 : 2))) return select_no_match;
                    break;
                }
                if(apply_pseudo || attr.static_list)
                {
                    if(select_pseudoclass(attr) == select_no_match)
                    {
                        return select_no_match;
                    }
                } else
                {
                    // :is() can't match if no argument matches even with all pseudo-classes assumed true
                    if((attr.name == _is_ || attr.name == _where_) && !attr.selector_list().empty() &&
                       select(attr.selector_list(), false) == select_no_match)
                    {
                        return select_no_match;
                    }
                    res |= select_match_pseudo_class;
                }
                break;
            default:
                if(select_attribute(attr) == select_no_match)
                {
                    return select_no_match;
                }
            }
        }
        return res;
    }

    static thread_local const element* t_query_scope = nullptr;
    query_scope::query_scope(const element* el) :
        m_saved(t_query_scope)
    {
        t_query_scope = el;
    }
    query_scope::~query_scope() { t_query_scope = m_saved; }

    tree_query::tree_query(int scope) :
        m_saved(t_rule_scope)
    {
        t_rule_scope = scope;
    }
    tree_query::~tree_query() { t_rule_scope = m_saved; }
    element::ptr tree_query_parent(const element* el)
    {
        if(t_rule_scope < 0) return el->parent();
        auto p = scoped_parent(el);
        return p && p->tree_scope() == t_rule_scope ? p : nullptr;
    }

    int html_tag::select_pseudoclass(const css_attribute_selector& sel)
    {
        element::ptr el_parent = parent();

        switch(sel.name)
        {
        case _scope_:
            if(t_query_scope) return t_query_scope == this ? select_match : select_no_match;
            [[fallthrough]];
        case _root_:
            {
                // fallback for scripts running before the document is finalized
                if(_root_ in m_pseudo_classes) return select_match;
                auto doc = get_document();
                return doc && doc->root().get() == this ? select_match : select_no_match;
            }
        case _host_:
        case _host_context_:
            {
                if(t_rule_scope < 0 || m_shadow_scope == 0 || m_shadow_scope != t_rule_scope) return select_no_match;
                if(sel.selector_list().empty()) return select_match;
                rule_scope_guard unscoped(-1);
                if(sel.name == _host_) return select(*sel.selector_list()[0], true) != select_no_match ? select_match : select_no_match;
                for(element::ptr el = shared_from_this(); el; el = el->parent())
                {
                    if(el->select(*sel.selector_list()[0], true) != select_no_match) return select_match;
                }
                return select_no_match;
            }
        case _only_child_:
            mark_structure(el_parent, sf_children_adjacent | sf_children_last);
            if(!el_parent || !el_parent->is_only_child(shared_from_this(), false))
            {
                return select_no_match;
            }
            break;
        case _only_of_type_:
            mark_structure(el_parent, sf_children_forward | sf_children_backward);
            if(!el_parent || !el_parent->is_only_child(shared_from_this(), true))
            {
                return select_no_match;
            }
            break;
        case _first_child_:
            mark_structure(el_parent, sf_children_adjacent);
            if(!el_parent || !el_parent->is_nth_child(shared_from_this(), 0, 1, false))
            {
                return select_no_match;
            }
            break;
        case _first_of_type_:
            mark_structure(el_parent, sf_children_forward);
            if(!el_parent || !el_parent->is_nth_child(shared_from_this(), 0, 1, true))
            {
                return select_no_match;
            }
            break;
        case _last_child_:
            mark_structure(el_parent, sf_children_last);
            if(!el_parent || !el_parent->is_nth_last_child(shared_from_this(), 0, 1, false))
            {
                return select_no_match;
            }
            break;
        case _last_of_type_:
            mark_structure(el_parent, sf_children_backward);
            if(!el_parent || !el_parent->is_nth_last_child(shared_from_this(), 0, 1, true))
            {
                return select_no_match;
            }
            break;
        case _nth_child_:
        case _nth_of_type_:
        case _nth_last_child_:
        case _nth_last_of_type_:
            {
                mark_structure(el_parent, sel.name == _nth_child_ || sel.name == _nth_of_type_ ? sf_children_forward
                                                                                                : sf_children_backward);
                if(!el_parent)
                {
                    return select_no_match;
                }

                int num = sel.a();
                int off = sel.b();
                if(!num && !off)
                {
                    return select_no_match;
                }

                switch(sel.name)
                {
                case _nth_child_:
                    if(!el_parent->is_nth_child(shared_from_this(), num, off, false, sel.selector_list()))
                    {
                        return select_no_match;
                    }
                    break;
                case _nth_of_type_:
                    if(!el_parent->is_nth_child(shared_from_this(), num, off, true))
                    {
                        return select_no_match;
                    }
                    break;
                case _nth_last_child_:
                    if(!el_parent->is_nth_last_child(shared_from_this(), num, off, false, sel.selector_list()))
                    {
                        return select_no_match;
                    }
                    break;
                case _nth_last_of_type_:
                    if(!el_parent->is_nth_last_child(shared_from_this(), num, off, true))
                    {
                        return select_no_match;
                    }
                    break;
                default:
                    break;
                }
            }
            break;
        case _dir_:
            {
                // the direction the nearest dir attribute gives; dir="auto" takes it from the first letter inside
                bool rtl = false;
                for(const element* el = this; el; el = el->parent().get())
                {
                    const char* dir = el->get_attr("dir");
                    if(!dir) continue;
                    const std::string value = lowcase(std::string(dir));
                    if(value == "auto")
                    {
                        std::string text;
                        el->get_text(text);
                        for(size_t i = 0; i + 1 < text.size(); i++)
                        {
                            const unsigned char c = (unsigned char) text[i];
                            if(isalpha(c)) break;
                            // Hebrew and Arabic: U+0590 to U+07FF, the lead bytes D6 to DF
                            if(c >= 0xD6 && c <= 0xDF)
                            {
                                rtl = true;
                                break;
                            }
                            if(c >= 0xC2) break;
                        }
                    } else if(value == "rtl") rtl = true;
                    else if(value != "ltr") continue;
                    break;
                }
                if(sel.value() != (rtl ? "rtl" : "ltr")) return select_no_match;
            }
            break;
        case _is_:
        case _where_:
            if(!select(sel.selector_list(), true))
            {
                return select_no_match;
            }
            break;
        case _not_:
            if(select(sel.selector_list(), true))
            {
                return select_no_match;
            }
            break;
        case _lang_:
            {
                const char* lang = nullptr;
                for(const element* el = this; el && !lang; el = el->parent().get())
                {
                    lang = el->get_attr("xml:lang");
                    if(!lang) lang = el->get_attr("lang");
                }
                if(lang ? !lang_matches(lang, sel.value()) : !get_document()->match_lang(sel.value()))
                {
                    return select_no_match;
                }
            }
            break;
        case _has_:
            {
                mark_structure(shared_from_this(), !t_left_level ? sf_has_self : t_sibling_level ? sf_has_subtree | sf_has_following : sf_has_subtree);
                for(const auto& s : sel.selector_list())
                {
                    const css_combinator leading = s->chain().leftmost().combinator();
                    if(leading == combinator_adjacent_sibling || leading == combinator_general_sibling)
                    {
                        mark_structure(el_parent, sf_children_has_sibling);
                    }
                }
            }
            {
                bool found = match_has(sel.selector_list());
                record_has(&sel.selector_list(), found);
                if(!found) return select_no_match;
            }
            break;
        default:
            if(sel.name == _empty_) mark_structure(shared_from_this(), sf_empty);
            if(int state = select_state_pseudoclass(sel.name); state >= 0)
            {
                if(!state)
                {
                    return select_no_match;
                }
            } else if(!(sel.name in m_pseudo_classes))
            {
                return select_no_match;
            }
            break;
        }
        return select_match;
    }

    bool html_tag::control_disabled() const
    {
        if(get_attr("disabled")) return true;
        const element* from = this;
        for(auto el = parent(); el; from = el.get(), el = el->parent())
        {
            if(m_tag == _option_ && el->tag() == _optgroup_ && el->get_attr("disabled")) return true;
            if(el->tag() != _fieldset_ || !el->get_attr("disabled")) continue;
            const element* legend = nullptr;
            for(const auto& child : el->children())
            {
                if(child->tag() == _legend_)
                {
                    legend = child.get();
                    break;
                }
            }
            if(from != legend) return true;
        }
        return false;
    }

    // -1 if the pseudo-class depends on more than the element and its attributes
    int html_tag::select_state_pseudoclass(string_id name) const
    {
        auto has_attr  = [this](const char* attr) { return get_attr(attr) != nullptr; };
        bool is_input  = m_tag == _input_;
        bool is_button = m_tag == _button_;
        bool is_form_control =
            is_input || is_button || m_tag == _select_ || m_tag == _textarea_ || m_tag == _option_ ||
            m_tag == _optgroup_ || m_tag == _fieldset_;
        std::string type = is_input && get_attr("type") ? lowcase(get_attr("type")) : std::string();
        bool is_checkable = is_input && (type == "checkbox" || type == "radio");
        bool is_text_field =
            m_tag == _textarea_ || (is_input && !is_checkable && type != "button" && type != "submit" &&
                                    type != "reset" && type != "image" && type != "hidden" && type != "file" &&
                                    type != "range" && type != "color");

        auto disabled = [&]() -> bool { return control_disabled(); };

        switch(name)
        {
        case _link_:
        case _any_link_:
            return (m_tag == _a_ || m_tag == _area_) && has_attr("href") ? 1 : 0;
        case _checked_:
            return (is_checkable && has_attr("checked")) || (m_tag == _option_ && has_attr("selected")) ? 1 : 0;
        case _indeterminate_:
            // a progress without a value (the indeterminate state of checkboxes is not kept)
            return m_tag == _progress_ && !has_attr("value") ? 1 : 0;
        case _default_:
            return (is_checkable && has_attr("checked")) || (m_tag == _option_ && has_attr("selected")) ||
                           (type == "submit" || (is_button && (!get_attr("type") || lowcase(get_attr("type")) == "submit")))
                       ? 1
                       : 0;
        case _disabled_:
            return is_form_control && disabled() ? 1 : 0;
        case _enabled_:
            return is_form_control && !disabled() ? 1 : 0;
        case _required_:
            return (is_input || m_tag == _select_ || m_tag == _textarea_) && has_attr("required") ? 1 : 0;
        case _optional_:
            return (is_input || m_tag == _select_ || m_tag == _textarea_) && !has_attr("required") ? 1 : 0;
        case _read_write_:
            return is_text_field && !has_attr("readonly") && !disabled() ? 1 : 0;
        case _read_only_:
            return is_text_field && !has_attr("readonly") && !has_attr("disabled") ? 0 : 1;
        case _placeholder_shown_:
            {
                if(!is_text_field || !has_attr("placeholder")) return 0;
                if(auto ctl = dynamic_cast<const el_control*>(this)) return ctl->value().empty() ? 1 : 0;
                const char* value = get_attr("value");
                return !value || !*value ? 1 : 0;
            }
        case _valid_:
        case _invalid_:
            {
                int state = validity();
                return state >= 0 && (state == 1) == (name == _invalid_) ? 1 : 0;
            }
        case _user_valid_:
        case _user_invalid_:
            {
                auto ctl = dynamic_cast<const el_control*>(this);
                if(!ctl || !ctl->user_changed()) return 0;
                int state = validity();
                return state >= 0 && (state == 1) == (name == _user_invalid_) ? 1 : 0;
            }
        case _in_range_:
        case _out_of_range_:
            {
                int range = -1;
                if(validity(&range) < 0 || range < 0) return 0;
                return (range == 1) == (name == _in_range_) ? 1 : 0;
            }
        case _defined_:
            return !_s(m_tag).contains('-') || (_defined_ in m_pseudo_classes) ? 1 : 0;
        case _empty_:
            for(const auto& child : m_children)
            {
                // any text, even whitespace, makes it non-empty
                if(!child->is_text()) return 0;
                std::string text;
                child->get_text(text);
                if(!text.empty()) return 0;
            }
            return 1;
        default:
            return -1;
        }
    }

    // longer relative chains only check the subtree and can give false positives
    void html_tag::record_has(const css_selector::vector* list, bool result)
    {
        for(auto& r : rare_w().m_has_results)
        {
            if(r.list != list) continue;
            if(r.result != result) rare_w().m_has_changed = true;
            r.result = result;
            // a freed list's address reused by another list
            if(r.keep != *list) r.keep = *list;
            return;
        }
        rare_w().m_has_results.push_back({list, *list, result});
    }

    bool html_tag::has_results_changed()
    {
        if(rare().m_has_changed || rare().m_has_results.empty())
        {
            if(m_rare_part) m_rare_part->m_has_changed = false;
            return true;
        }
        bool changed = false;
        for(auto& r : rare_w().m_has_results)
        {
            bool now = match_has(r.keep);
            if(now != r.result) changed = true;
            r.result = now;
        }
        return changed;
    }

    bool html_tag::match_has(const css_selector::vector& selector_list)
    {
        std::function<bool(const element::ptr&, const css_selector&)> match_subtree =
            [&](const element::ptr& el, const css_selector& sel) -> bool {
            for(const auto& child : el->children())
            {
                if(child->is_text() || child->is_comment()) continue;
                if(child->select(sel, true)) return true;
                if(match_subtree(child, sel)) return true;
            }
            return false;
        };

        for(const auto& sel : selector_list)
        {
            const css_combinator leading  = sel->chain().leftmost().combinator();
            bool                 compound = !sel->has_left();

            switch(leading)
            {
            case combinator_child:
                for(const auto& child : m_children)
                {
                    if(child->is_text() || child->is_comment()) continue;
                    if(child->select(*sel, true)) return true;
                    if(!compound && match_subtree(child, *sel)) return true;
                }
                break;
            case combinator_adjacent_sibling:
            case combinator_general_sibling:
                {
                    auto par = parent();
                    if(!par) break;
                    bool found_self = false;
                    for(const auto& sibling : par->children())
                    {
                        if(!found_self)
                        {
                            found_self = sibling.get() == this;
                            continue;
                        }
                        if(sibling->is_text() || sibling->is_comment()) continue;
                        if(sibling->select(*sel, true)) return true;
                        if(!compound && match_subtree(sibling, *sel)) return true;
                        if(leading == combinator_adjacent_sibling) break;
                    }
                }
                break;
            default:
                if(match_subtree(shared_from_this(), *sel)) return true;
                break;
            }
        }
        return false;
    }

    namespace
    {
        // properties covered by box_signature and the own-box colors, generously (shorthands and logical names too):
        // "margin-top: inherit" in a child needs them, "color: inherit" doesn't
        bool own_box_property(string_id id)
        {
            thread_local std::unordered_map<string_id, bool> known;
            auto it = known.find(id);
            if(it != known.end()) return it->second;
            const std::string& n = _s(id);
            static const char* const prefixes[] = {"margin", "padding", "border", "inset", "width", "height", "min-", "max-",
                                                   "left", "right", "top", "bottom", "inline-size", "block-size", "position",
                                                   "float", "clear", "aspect-ratio", "field-sizing", "overflow",
                                                   "contain-intrinsic", "scrollbar-", "flex", "align-self", "justify-self",
                                                   "order", "grid-row", "grid-column", "grid-area", "background", "box-shadow"};
            bool own = false;
            for(const char* p : prefixes)
            {
                if(n.compare(0, strlen(p), p) == 0)
                {
                    own = true;
                    break;
                }
            }
            known.emplace(id, own);
            return own;
        }
    }

    bool html_tag::reads_parent_box() const
    {
        if(m_animations) return true;
        for(const auto& prop : m_style.properties())
        {
            if(prop.second.is<inherit>() && own_box_property(prop.first)) return true;
        }
        return false;
    }

    uint64_t html_tag::children_style_signature() const
    {
        // nothing inherits from a leaf (a map's tiles and markers): no hashing of its style before and after a restyle.
        // 0 is what an element not yet styled gives
        if(m_children.empty()) return 0;
        bool own_box = css().get_display() == display_inline;
        for(const auto& child : m_children)
        {
            if(own_box) break;
            auto tag = child->as_html_tag();
            if(!tag) continue;
            // keyframes can use inherit too (web-animations/responsive)
            if(tag->m_animations)
            {
                own_box = true;
                break;
            }
            for(const auto& prop : tag->m_style.properties())
            {
                // unset means initial for these, so it doesn't read the parent
                if(prop.second.is<inherit>() && own_box_property(prop.first))
                {
                    own_box = true;
                    break;
                }
            }
        }
        // <body> takes the viewport's overflow from the root's
        const uint64_t viewport = is_root() ? css().viewport_overflow_signature() : 0;
        return (own_box ? css().inherit_signature() : css().child_signature() ^ 0x9e3779b97f4a7c15ull) ^ viewport;
    }

    void html_tag::restore_vars()
    {
        for(const auto& child : m_children)
        {
            auto tag = child->as_html_tag();
            if(!tag) continue;
            if(!tag->m_var_decls.empty()) tag->m_style.restore_vars(tag->m_var_decls.get());
            tag->restore_vars();
        }
    }

    bool html_tag::has_selector_key(const key_set& keys) const
    {
        auto has = [&](selector_key_kind kind, string_id name) { return keys.contains(selector_key(kind, name)); };
        if(m_id != empty_id && has(key_id, m_id)) return true;
        for(string_id cls : m_classes)
        {
            if(has(key_class, cls)) return true;
        }
        if(has(key_tag, m_tag)) return true;
        // interning each attribute's name was most of a focus change's walk on YouTube
        if(keys.has_kind(key_attr))
        {
            for(const auto& attr : m_attrs)
            {
                if(has(key_attr, _id(attr.first))) return true;
            }
        }
        if(_root_ in m_pseudo_classes && has(key_root, empty_id)) return true;
        return m_shadow_scope != 0 && has(key_host, empty_id);
    }

    int html_tag::select_attribute(const css_attribute_selector& sel) const
    {
        const char* sz_attr_value = get_attr(_s(sel.name).c_str());
        // [*|href]: the parser keeps prefixes in names (xlink:href)
        if(!sz_attr_value && sel.prefix != empty_id && _s(sel.prefix) == "*")
        {
            for(const char* p : {"xlink:", "xml:", "xmlns:"})
            {
                if((sz_attr_value = get_attr((p + _s(sel.name)).c_str()))) break;
            }
        }

        if(!sz_attr_value)
        {
            return select_no_match;
        }

        std::string attr_value = sel.caseless_match ? lowcase(sz_attr_value) : sz_attr_value;

        switch(sel.matcher)
        {
        case attribute_exists:
            return select_match;

        case attribute_equals:
            if(attr_value == sel.value())
            {
                return select_match;
            }
            break;

        case attribute_contains_string: // *=
            if(sel.value() != "" && contains(attr_value, sel.value()))
            {
                return select_match;
            }
            break;

        case attribute_contains_word: // ~=
            if(sel.value() != "" && contains(split_string(attr_value), sel.value()))
            {
                return select_match;
            }
            break;

        case attribute_starts_with_string: // ^=
            if(sel.value() != "" && match(attr_value, 0, sel.value()))
            {
                return select_match;
            }
            break;

        case attribute_starts_with_string_hyphen: // |=
            if(attr_value == sel.value() || match(attr_value, 0, sel.value() + '-'))
            {
                return select_match;
            }
            break;

        case attribute_ends_with_string: // $=
            if(sel.value() != "" && match(attr_value, -static_cast<int>(sel.value().size()), sel.value()))
            {
                return select_match;
            }
            break;
        }
        return select_no_match;
    }

    element::ptr html_tag::find_ancestor(const css_selector& selector, bool apply_pseudo, bool* is_pseudo)
    {
        element::ptr el_parent = parent();
        if(!el_parent)
        {
            return nullptr;
        }
        int res = el_parent->select(selector, apply_pseudo);
        if(res != select_no_match)
        {
            if(is_pseudo) *is_pseudo = (res & select_match_pseudo_class) != 0;
            return el_parent;
        }
        return el_parent->find_ancestor(selector, apply_pseudo, is_pseudo);
    }

    namespace
    {
        // what the sibling selectors (:nth-child, :first-child, +, ~ ...) count: elements, not text or comments
        // (www.daum.net: a comment Svelte leaves before the first column made it not :first-child, the columns swapped)
        bool sibling_node(const element::ptr& e)
        {
            return e->css().get_display() != display_inline_text && !e->is_comment();
        }
    } // namespace

    bool html_tag::is_nth_child(const element::ptr& el, int num, int off, bool of_type,
                                const css_selector::vector& selector_list) const
    {
        int idx = 1;
        for(const auto& child : m_children)
        {
            if(sibling_node(child))
            {
                if((!of_type && selector_list.empty()) || (of_type && child->tag() == el->tag()) ||
                   child->select(selector_list))
                {
                    if(el == child)
                    {
                        if(num != 0)
                        {
                            // An+B can be near int's limits
                            long long d = static_cast<long long>(idx) - off;
                            if(d * num >= 0 && d % num == 0)
                            {
                                return true;
                            }

                        } else if(idx == off)
                        {
                            return true;
                        }
                        return false;
                    }
                    idx++;
                }
                if(el == child)
                {
                    break;
                }
            }
        }
        return false;
    }

    bool html_tag::is_nth_last_child(const element::ptr& el, int num, int off, bool of_type,
                                     const css_selector::vector& selector_list) const
    {
        int idx = 1;
        for(auto child = m_children.rbegin(); child != m_children.rend(); child++)
        {
            if(sibling_node(*child))
            {
                if((!of_type && selector_list.empty()) || (of_type && (*child)->tag() == el->tag()) ||
                   (*child)->select(selector_list))
                {
                    if(el == (*child))
                    {
                        if(num != 0)
                        {
                            // An+B can be near int's limits
                            long long d = static_cast<long long>(idx) - off;
                            if(d * num >= 0 && d % num == 0)
                            {
                                return true;
                            }

                        } else if(idx == off)
                        {
                            return true;
                        }
                        return false;
                    }
                    idx++;
                }
                if(el == (*child))
                {
                    break;
                }
            }
        }
        return false;
    }

    html::element::ptr html::html_tag::find_adjacent_sibling(const element::ptr& el,
                                                                     css_compound_ref    selector,
                                                                     bool                apply_pseudo /*= true*/,
                                                                     bool*               is_pseudo /*= 0*/)
    {
        element::ptr ret;
        for(auto& e : m_children)
        {
            if(sibling_node(e))
            {
                // for a scoped rule, nodes in another scope aren't siblings
                if(t_rule_scope >= 0 && e != el && e->tree_scope() != el->tree_scope()) continue;
                if(e == el)
                {
                    if(ret)
                    {
                        int res = ret->select_chain(selector, apply_pseudo);
                        if(res != select_no_match)
                        {
                            if(is_pseudo) *is_pseudo = (res & select_match_pseudo_class) != 0;
                            return ret;
                        }
                    }
                    return nullptr;
                }
                ret = e;
            }
        }
        return nullptr;
    }

    html::element::ptr html::html_tag::find_sibling(const element::ptr& el, css_compound_ref selector,
                                                            bool apply_pseudo /*= true*/, bool* is_pseudo /*= 0*/)
    {
        element::ptr ret = nullptr;
        for(auto& e : m_children)
        {
            if(sibling_node(e))
            {
                if(t_rule_scope >= 0 && e != el && e->tree_scope() != el->tree_scope()) continue;
                if(e == el)
                {
                    return ret;
                }
                if(!ret)
                {
                    int res = e->select_chain(selector, apply_pseudo);
                    if(res != select_no_match)
                    {
                        if(is_pseudo) *is_pseudo = (res & select_match_pseudo_class) != 0;
                        ret = e;
                    }
                }
            }
        }
        return nullptr;
    }

    bool html::html_tag::is_only_child(const element::ptr& el, bool of_type) const
    {
        int child_count = 0;
        for(const auto& child : m_children)
        {
            if(sibling_node(child))
            {
                if(!of_type || el->tag() == child->tag())
                {
                    child_count++;
                }
                if(child_count > 1)
                {
                    break;
                }
            }
        }
        return child_count <= 1;
    }
} // namespace yurba::html
