// style cascade: var() substitution, queued rules, combining styles, property lookups.
#include "gradient.h"
#include "html.h"
#include "css_transform.h"
#include "css_filter.h"
#include "css_clip_path.h"
#include "css_border_image.h"
#include "css_animation.h"
#include <cstring>
#include <chrono>
#include "style.h"
#include "css_parser.h"
#include <set>
#include "html_tag.h"
#include "document.h"
#include "document_container.h"
#include "url.h"
#include "internal.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{

    thread_local std::vector<string_id>* style::s_touched = nullptr;
    // while set, add_parsed_property records each property's value before its first write
    static thread_local std::vector<std::pair<string_id, property_value>>* s_old_values = nullptr;
    // Custom property names looked up while it's set.
    static thread_local std::vector<string_id>* s_var_reads = nullptr;

    bool style::subst_vars(const html_tag* el, subst_delta& delta)
    {
        if(!has_var_declarations()) return false;
        if(std::none_of(cprops().begin(), cprops().end(), [](const auto& p) { return p.second.m_has_var; }))
        {
            return false;
        }
        std::vector<string_id> touched, reads;
        auto*                  saved       = s_touched;
        auto*                  saved_reads = s_var_reads;
        s_touched                          = &touched;
        s_var_reads                        = &reads;
        subst_vars(el);
        s_touched   = saved;
        s_var_reads = saved_reads;
        std::sort(touched.begin(), touched.end());
        touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
        delta = subst_delta();
        for(auto name : touched)
        {
            auto p = cprops().find(name);
            delta.props.emplace_back(name, p != cprops().end() ? std::optional<property_value>(p->second) : std::nullopt);
            const property_value* u = nullptr;
            if(m_ua_values)
            {
                auto it = m_ua_values->find(name);
                if(it != m_ua_values->end()) u = &it->second;
            }
            delta.ua_values.emplace_back(name, u ? std::optional<property_value>(*u) : std::nullopt);
        }
        delta.order_counter = m_order_counter;
        delta.has_logical   = m_has_logical;
        delta.has_vars      = m_has_vars;
        std::sort(reads.begin(), reads.end());
        reads.erase(std::unique(reads.begin(), reads.end()), reads.end());
        auto par = el->parent() ? el->parent()->as_html_tag() : nullptr;
        for(auto name : reads)
        {
            css_token_vector value;
            if(par && par->get_custom_property(name, value)) delta.vars.emplace_back(name, get_repr(value));
            else delta.vars.emplace_back(name, std::nullopt);
        }
        return true;
    }

    bool style::subst_vars_still(const html_tag* el, const subst_delta& delta)
    {
        if(delta.vars.empty()) return true;
        auto par = el->parent() ? el->parent()->as_html_tag() : nullptr;
        for(const auto& [name, repr] : delta.vars)
        {
            css_token_vector value;
            bool             found = par && par->get_custom_property(name, value);
            if(found != repr.has_value() || (found && get_repr(value) != *repr)) return false;
        }
        return true;
    }

    void style::apply_delta(const subst_delta& delta)
    {
        auto apply = [](props_map& map, const std::vector<std::pair<string_id, std::optional<property_value>>>& list) {
            for(const auto& [name, value] : list)
            {
                if(value) map[name] = *value;
                else map.erase(name);
            }
        };
        apply(props(), delta.props);
        if(m_ua_values || std::any_of(delta.ua_values.begin(), delta.ua_values.end(), [](const auto& v) { return v.second.has_value(); }))
        {
            apply(ua_values_w(), delta.ua_values);
        }
        m_order_counter = delta.order_counter;
        m_has_logical   = delta.has_logical;
        m_has_vars      = delta.has_vars;
    }

    // among !important declarations the lower cascade order wins; on a tie, the later one
    namespace
    {
        bool logical_name(string_id name)
        {
            return (logical_rename(name) == name && name != physical_property(name) && name != _word_wrap_ &&
                    name != __webkit_hyphens_ && name != __webkit_text_orientation_) ||
                   (name >= _border_start_start_radius_x_ && name <= _border_end_end_radius_y_);
        }
        int origin_of(int cascade) { return cascade < 0 ? -1 : (cascade / cascade_origin_span - 1) / 2; }
    } // namespace

    void style::add_parsed_property(string_id name, const property_value& propval)
    {
        m_add_calls++;
        if(s_logical_declaration) name = logical_rename(name);
        if(s_touched) s_touched->push_back(name);
        if(!m_has_logical && logical_name(name)) m_has_logical = true;
        // the style attribute's !important beats the author layers' !important
        const int cascade = propval.m_cascade >= 0 ? propval.m_cascade
                          : m_element_attached && propval.m_important ? cascade_order(cascade_origin_author, 0) - 1
                                                                       : m_cascade_rank;
        if(propval.m_has_var) m_has_vars = true;
        auto [prop, inserted] = props().try_emplace(name);
        if(s_old_values && !inserted &&
           std::none_of(s_old_values->begin(), s_old_values->end(), [&](const auto& v) { return v.first == name; }))
        {
            s_old_values->emplace_back(name, prop->second);
        }
        if(!inserted)
        {
            const property_value& old = prop->second;
            bool                  wins = true;
            if(old.m_important != propval.m_important)
            {
                wins = propval.m_important;
            } else if(old.m_cascade != cascade)
            {
                wins = propval.m_important ? cascade < old.m_cascade : cascade > old.m_cascade;
            }
            if(!wins)
            {
                return;
            }
        }
        // revert restores the kept user-agent value, else acts as unset
        if(propval.m_revert && origin_of(cascade) > cascade_origin_ua)
        {
            const property_value* ua = nullptr;
            if(!inserted && origin_of(prop->second.m_cascade) == cascade_origin_ua) ua = &prop->second;
            else
            {
                if(m_ua_values)
                {
                    auto it = m_ua_values->find(name);
                    if(it != m_ua_values->end()) ua = &it->second;
                }
            }
            if(ua)
            {
                property_value value = *ua;
                value.m_important    = propval.m_important;
                prop->second         = std::move(value);
                prop->second.m_cascade = cascade;
                prop->second.m_order   = ++m_order_counter;
                return;
            }
        } else if(!inserted && origin_of(prop->second.m_cascade) == cascade_origin_ua && origin_of(cascade) > cascade_origin_ua)
        {
            // kept for revert
            ua_values_w()[name] = prop->second;
        }
        prop->second           = propval;
        prop->second.m_cascade = cascade;
        prop->second.m_order   = ++m_order_counter;
    }

    void style::remove_property(string_id name, bool important)
    {
        auto prop = props().find(name);
        if(s_touched) s_touched->push_back(name);
        if(prop != props().end())
        {
            if(!prop->second.m_important || (important && prop->second.m_important))
            {
                props().erase(prop);
            }
        }
    }

    void style::queue(const std::shared_ptr<const style>& src, rule_context context)
    {
        static const bool off = getenv("YURBA_HTML_NO_STYLE_QUEUE") != nullptr;
        // a write that's being recorded, or a declaration being parsed, sees the combined declarations now
        if(off || s_touched || s_old_values || s_logical_declaration)
        {
            if(inner_context(context)) combine_inner_context(*src, context);
            else combine(*src, context);
            return;
        }
        m_queue.push_back({src, m_cascade_rank, m_element_attached, context});
    }

    // flush() into an empty map: the same cascade as combine() one declaration after another, but the winner of each
    // name is found first and copied once, into a map built in one go. Combining copied every declaration of every
    // matched rule (a property set by five rules five times) and inserted each into the middle of a sorted array.
    // False, with nothing changed, for what only the one-by-one path does (revert, :host and ::slotted() rules).
    bool style::flush_fresh()
    {
        if(m_props && !m_props->empty()) return false;
        for(const auto& q : m_queue)
        {
            if(inner_context(q.context)) return false;
        }
        // the sources' own queues first: a nested flush uses the same scratch lists
        for(const auto& q : m_queue)
        {
            if(!q.src->m_queue.empty()) q.src->flush();
        }
        struct candidate
        {
            const property_value* value;
            int                   cascade;
            int                   order;
            rule_context          context;
        };
        struct keep
        {
            string_id name;
            candidate was;
        };
        thread_local std::vector<int32_t> slot_of; // name -> index in winners + 1
        thread_local std::vector<std::pair<string_id, candidate>> winners;
        thread_local std::vector<keep> ua_keeps;
        winners.clear();
        ua_keeps.clear();
        const int      order_before = m_order_counter;
        const unsigned adds_before  = m_add_calls;
        const bool     logical_before = m_has_logical, vars_before = m_has_vars;
        auto reset_slots = [&] {
            for(const auto& w : winners) slot_of[w.first] = 0;
        };
        auto give_up = [&] {
            reset_slots();
            m_order_counter = order_before;
            m_add_calls     = adds_before;
            m_has_logical   = logical_before;
            m_has_vars      = vars_before;
            return false;
        };
        std::vector<const props_map::value_type*> ordered;
        for(const auto& q : m_queue)
        {
            const style& src = *q.src;
            auto add = [&](string_id name, const property_value& propval) {
                m_add_calls++;
                if(!m_has_logical && logical_name(name)) m_has_logical = true;
                const int cascade = propval.m_cascade >= 0 ? propval.m_cascade
                                  : q.attached && propval.m_important ? cascade_order(cascade_origin_author, 0) - 1
                                                                       : q.rank;
                if(propval.m_has_var) m_has_vars = true;
                if(static_cast<size_t>(name) >= slot_of.size()) slot_of.resize(static_cast<size_t>(name) + 64, 0);
                int32_t& slot = slot_of[name];
                if(slot)
                {
                    const candidate& old  = winners[slot - 1].second;
                    bool             wins = true;
                    if(old.value->m_important != propval.m_important) wins = propval.m_important;
                    else if(old.cascade != cascade) wins = propval.m_important ? cascade < old.cascade : cascade > old.cascade;
                    if(!wins) return true;
                }
                if(propval.m_revert && origin_of(cascade) > cascade_origin_ua) return false;
                candidate c{&propval, cascade, ++m_order_counter, q.context == context_own ? propval.m_context : q.context};
                if(slot)
                {
                    candidate& cur = winners[slot - 1].second;
                    if(origin_of(cur.cascade) == cascade_origin_ua && origin_of(cascade) > cascade_origin_ua) ua_keeps.push_back({name, cur});
                    cur = c;
                } else
                {
                    winners.emplace_back(name, c);
                    slot = static_cast<int32_t>(winners.size());
                }
                return true;
            };
            if(src.m_has_logical || src.m_has_vars)
            {
                ordered.clear();
                for(const auto& property : src.props()) ordered.push_back(&property);
                std::sort(ordered.begin(), ordered.end(), [](auto* a, auto* b) { return a->second.m_order < b->second.m_order; });
                for(auto* property : ordered)
                {
                    if(!add(property->first, property->second)) return give_up();
                }
            } else
            {
                for(const auto& property : src.props())
                {
                    if(!add(property.first, property.second)) return give_up();
                }
            }
        }
        reset_slots();
        auto make = [](const candidate& c) {
            property_value v = *c.value;
            v.m_cascade      = c.cascade;
            v.m_order        = c.order;
            v.m_context      = c.context;
            return v;
        };
        std::sort(winners.begin(), winners.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<props_map::value_type> items;
        items.reserve(winners.size());
        for(const auto& w : winners) items.emplace_back(w.first, make(w.second));
        auto map = std::make_shared<props_map>();
        map->adopt_sorted(std::move(items));
        m_props = std::move(map);
        for(const auto& k : ua_keeps) ua_values_w()[k.name] = make(k.was);
        winners.clear();
        ua_keeps.clear();
        return true;
    }

    void style::flush() const
    {
        auto* self  = const_cast<style*>(this);
        static const bool fresh_off = getenv("YURBA_HTML_NO_FRESH_FLUSH") != nullptr;
        if(!fresh_off && !s_touched && !s_old_values && !s_logical_declaration && self->flush_fresh())
        {
            self->m_queue.clear();
            return;
        }
        auto  queue = std::move(self->m_queue);
        self->m_queue.clear();
        const int  rank     = m_cascade_rank;
        const bool attached = m_element_attached;
        // the declarations were queued with none of these set (queue())
        auto* touched    = s_touched;
        auto* old_values = s_old_values;
        bool  logical    = s_logical_declaration;
        s_touched             = nullptr;
        s_old_values          = nullptr;
        s_logical_declaration = false;
        for(const auto& q : queue)
        {
            self->m_cascade_rank     = q.rank;
            self->m_element_attached = q.attached;
            if(inner_context(q.context)) self->combine_inner_context(*q.src, q.context);
            else self->combine(*q.src, q.context);
        }
        s_touched                = touched;
        s_old_values             = old_values;
        s_logical_declaration    = logical;
        self->m_cascade_rank     = rank;
        self->m_element_attached = attached;
    }

    bool style::has_var_declarations() const
    {
        return queue_has_vars() || (m_props && std::ranges::any_of(*m_props, [](const auto& p) { return p.second.m_has_var; }));
    }

    bool style::queue_has_vars() const
    {
        return std::ranges::any_of(m_queue, [](const queued_source& q) { return q.src->m_has_vars || q.src->queue_has_vars(); });
    }

    bool style::has_custom() const
    {
        if(m_custom_state < 0)
        {
            m_custom_state = 0;
            if(m_props)
            {
                for(const auto& p : *m_props)
                {
                    const std::string& n = _s(p.first);
                    if(n.size() > 2 && n[0] == '-' && n[1] == '-')
                    {
                        m_custom_state = 1;
                        break;
                    }
                }
            }
        }
        return m_custom_state > 0 || std::ranges::any_of(m_queue, [](const queued_source& q) { return q.src->has_custom(); });
    }

    bool style::share_props_except(const std::shared_ptr<props_map>& from, const std::shared_ptr<props_map>& ua_values,
                                   const build_state& st, std::initializer_list<string_id> names,
                                   std::shared_ptr<props_map> spare)
    {
        // all of this element's declarations must be in the queue
        if(m_queue.empty() || (m_props && !m_props->empty())) return false;
        for(auto name : names)
        {
            if(ua_values && ua_values->find(name) != ua_values->end()) return false;
            for(const auto& q : m_queue)
            {
                if(!q.src->m_queue.empty()) return false;
                const auto& p = q.src->get_property(name);
                if(!p.is<invalid>() && (p.m_revert || p.m_has_var)) return false;
            }
        }
        auto queue = std::move(m_queue);
        m_queue.clear();
        // a map this call made from the same entry before, which nothing else holds: only the names change
        m_props        = spare ? std::move(spare) : from;
        m_ua_values    = ua_values;
        m_custom_state = -1;
        m_order_counter = st.order_counter;
        m_has_logical   = st.has_logical;
        m_has_vars      = st.has_vars;
        // the other element's own declarations of names go; this one's come in the order they were queued
        for(auto name : names)
        {
            if(cprops().find(name) != cprops().end()) props().erase(name);
        }
        const int  rank     = m_cascade_rank;
        const bool attached = m_element_attached;
        for(const auto& q : queue)
        {
            m_cascade_rank     = q.rank;
            m_element_attached = q.attached;
            for(auto name : names)
            {
                auto it = q.src->cprops().find(name);
                if(it == q.src->cprops().end()) continue;
                property_value v = it->second;
                if(inner_context(q.context)) v.m_cascade = (v.m_cascade < 0 ? m_cascade_rank : v.m_cascade) - cascade_inner_context_shift;
                v.m_context = q.context;
                add_parsed_property(name, v);
            }
        }
        m_cascade_rank     = rank;
        m_element_attached = attached;
        return true;
    }

    void style::combine(const style& src, rule_context context)
    {
        if(!src.m_queue.empty()) src.flush();
        // a rule's declarations are its tree's; one from another tree (::part()) is stamped on a copy
        auto add = [&](string_id name, const property_value& value) {
            if(context == context_own)
            {
                add_parsed_property(name, value);
                return;
            }
            property_value v = value;
            v.m_context      = context;
            add_parsed_property(name, v);
        };
        // declaration order decides between logical/physical and var() shorthand/longhand pairs; the map is unordered
        if(src.m_has_logical || src.m_has_vars)
        {
            std::vector<const props_map::value_type*> list;
            list.reserve(src.props().size());
            for(const auto& property : src.props()) list.push_back(&property);
            std::sort(list.begin(), list.end(), [](auto* a, auto* b) { return a->second.m_order < b->second.m_order; });
            for(auto* property : list) add(property->first, property->second);
            return;
        }
        for(const auto& property : src.props())
        {
            add(property.first, property.second);
        }
    }

    void style::combine_inner_context(const style& src, rule_context context)
    {
        for(const auto& property : src.props())
        {
            property_value v = property.second;
            v.m_cascade      = (v.m_cascade < 0 ? m_cascade_rank : v.m_cascade) - cascade_inner_context_shift;
            v.m_context      = context;
            add_parsed_property(property.first, v);
        }
    }

    const property_value& style::get_property(string_id name) const
    {
        auto it = props().find(name);
        if(it != props().end())
        {
            return it->second;
        }
        static property_value dummy;
        return dummy;
    }

    std::string style::custom_properties_text() const
    {
        std::string ret;
        if(!has_custom()) return ret;
        for(const auto& prop : props())
        {
            const std::string& name = _s(prop.first);
            if(name.size() < 3 || name[0] != '-' || name[1] != '-' || !prop.second.is<css_token_vector>()) continue;
            ret += name;
            ret += ':';
            ret += get_repr(prop.second.get<css_token_vector>());
            ret += ';';
        }
        return ret;
    }

    bool check_var_syntax(const css_token_vector& args)
    {
        if(args.empty())
        {
            return false;
        }

        std::string name = args[0].ident();
        if(!name.starts_with("--") || name.size() <= 2)
        {
            return false;
        }

        if(args.size() > 1 && args[1].ch != ',')
        {
            return false;
        }
        if(args.size() > 2 && !is_declaration_value(args, 2))
        {
            return false;
        }

        return true;
    }

    // Copied tokens are budgeted per element, since chained var()s grow exponentially; past the budget or
    // css_max_nesting the property is invalid at computed-value time.
    namespace
    {
        struct var_subst
        {
            std::vector<string_id> stack;             // custom properties being substituted
            size_t                 budget = 1u << 17; // tokens that can still be copied for the element
            bool                   failed = false;    // a limit was exceeded
        };
    } // namespace

    // a length that depends on the element's own font (em, ex, ch, cap, ic, lh)
    static bool has_font_relative_unit(const css_token_vector& tokens)
    {
        for(const auto& t : tokens)
        {
            if(t.type == DIMENSION &&
               is_one_of(lowcase(t.unit()), "em", "ex", "ch", "cap", "ic", "lh"))
            {
                return true;
            }
            if(t.is_component_value() && !t.value.empty() && has_font_relative_unit(t.value.get())) return true;
        }
        return false;
    }

    // is_any_value of the tokens with their whitespace removed
    static bool any_value_ignoring_spaces(const css_token_vector& tokens)
    {
        bool any = false;
        for(const auto& tok : tokens)
        {
            if(tok.type == ' ') continue;
            if(is_one_of(tok.type, BAD_STRING, BAD_URL, ')', ']', '}')) return false;
            if(tok.is_component_value() && !any_value_ignoring_spaces(tok.value)) return false;
            any = true;
        }
        return any;
    }

    // check_var_syntax of a var()'s arguments with their whitespace removed, read in place: the copy that removing
    // the whitespace needs is only made for a fallback that is used. The custom property's name token, or null.
    static const css_token* var_name_token(const css_token_vector& raw)
    {
        size_t i = 0;
        auto   next = [&]() -> const css_token* {
            while(i < raw.size() && raw[i].type == ' ') i++;
            return i < raw.size() ? &raw[i++] : nullptr;
        };
        const css_token* name = next();
        if(!name || name->type != IDENT) return nullptr;
        const std::string& text = name->name();
        if(text.size() <= 2 || text[0] != '-' || text[1] != '-') return nullptr;
        const css_token* comma = next();
        if(!comma) return name;
        if(comma->ch != ',') return nullptr;
        // is_declaration_value from the third argument on; an empty fallback (var(--a,)) is valid
        while(const css_token* tok = next())
        {
            if(is_one_of(tok->type, BAD_STRING, BAD_URL, ')', ']', '}', ';', '!')) return nullptr;
            if(tok->is_component_value() && !any_value_ignoring_spaces(tok->value)) return nullptr;
        }
        return name;
    }

    static size_t token_count(const css_token_vector& tokens)
    {
        size_t n = tokens.size();
        for(const auto& tok : tokens)
        {
            if(tok.is_component_value()) n += token_count(tok.value);
        }
        return n;
    }

    static bool subst_var_tokens(css_token_vector& tokens, const html_tag* el, var_subst& ctx, int depth)
    {
        if(depth > css_max_nesting)
        {
            ctx.failed = true;
            return false;
        }
        css_token_vector out;
        bool             substituted = false;
        size_t           i           = 0;
        // on failure the unsubstituted var() stays in tokens
        auto fail = [&]() {
            if(substituted)
            {
                for(size_t j = i; j < tokens.size(); j++) out.push_back(std::move(tokens[j]));
                tokens.swap(out);
            }
            return false;
        };
        for(; i < tokens.size(); i++)
        {
            auto& tok = tokens[i];
            if(is_var_function(tok))
            {
                const css_token* name_token = var_name_token(tok.value);
                if(!name_token)
                {
                    return fail();
                }
                auto name = _id(name_token->name());
                if(std::ranges::contains(ctx.stack, name))
                {
                    return fail(); // a cycle doesn't use the fallback
                }
                css_token_vector value;
                bool             found = false;
                if(s_var_reads) s_var_reads->push_back(name);
                if(el->get_custom_property(name, value))
                {
                    size_t n = token_count(value);
                    if(n > ctx.budget)
                    {
                        ctx.failed = true;
                        return fail();
                    }
                    ctx.budget -= n;
                    ctx.stack.push_back(name);
                    found = subst_var_tokens(value, el, ctx, depth + 1);
                    ctx.stack.pop_back();
                    if(ctx.failed)
                    {
                        return fail();
                    }
                    // a registered length computes against the element's font: in font-size that is a cycle, and
                    // font-size is invalid at computed-value time (inherits), as in Chrome
                    if(found && ctx.stack.front() == _font_size_ && has_font_relative_unit(value))
                    {
                        auto doc = el->get_document();
                        auto reg = doc ? doc->get_registered_property(name) : nullptr;
                        if(reg && reg->kind != registered_property::k_any) return fail();
                    }
                }
                if(!found)
                {
                    css_token_vector args = tok.value;
                    // custom property values keep their whitespace
                    remove_whitespace(args);
                    if(args.size() == 1)
                    {
                        return fail();
                    }
                    remove(args, 0, 2);
                    value = std::move(args);
                    if(!subst_var_tokens(value, el, ctx, depth + 1))
                    {
                        return fail();
                    }
                }
                if(!substituted)
                {
                    substituted = true;
                    out.reserve(tokens.size() + value.size());
                    for(size_t j = 0; j < i; j++) out.push_back(std::move(tokens[j]));
                }
                for(auto& t : value) out.push_back(std::move(t));
                continue;
            }
            if(tok.is_component_value() && !tok.value.empty() && !subst_var_tokens(tok.value.vec(), el, ctx, depth + 1))
            {
                return fail();
            }
            if(substituted) out.push_back(std::move(tok));
        }
        if(substituted) tokens.swap(out);
        return true;
    }

    static void subst_vars_(string_id name, css_token_vector& tokens, const html_tag* el, var_subst& ctx)
    {
        ctx.stack.assign(1, name);
        subst_var_tokens(tokens, el, ctx, 0);
        ctx.failed = false; // the budget stays used
    }

    void style::subst_vars(const html_tag* el)
    {
        // custom properties first: ones in a cycle are removed, so var()s on them use the fallback
        if(!has_var_declarations()) return;
        if(std::none_of(cprops().begin(), cprops().end(), [](const auto& p) { return p.second.m_has_var; }))
        {
            return;
        }
        var_subst ctx; // limits apply to the whole element
        {
            // custom properties in place: each writes only itself, so substitute and move the value back instead of
            // re-adding through add_property (theme rules give elements a thousand var()-using custom properties).
            // The pointers stay valid: a keyword value is re-added under its own name, which inserts nothing.
            std::vector<props_map::value_type*> list;
            for(auto& prop : props())
            {
                if(!prop.second.m_has_var) continue;
                const std::string& name = _s(prop.first);
                if(name.size() >= 2 && name[0] == '-' && name[1] == '-') list.push_back(&prop);
            }
            std::sort(list.begin(), list.end(), [](const auto* a, const auto* b) { return a->second.m_order < b->second.m_order; });
            std::vector<string_id> invalid;
            for(auto* prop : list)
            {
                css_token_vector value = prop->second.get<css_token_vector>();
                subst_vars_(prop->first, value, el, ctx);
                if(has_var(value))
                {
                    invalid.push_back(prop->first);
                    continue;
                }
                const bool keyword = value.size() == 1 && value[0].type == IDENT &&
                                     is_one_of(lowcase(value[0].ident()), "inherit", "initial", "unset", "revert", "revert-layer");
                if(keyword)
                {
                    const int order = prop->second.m_order;
                    int       rank  = m_cascade_rank;
                    m_cascade_rank  = prop->second.m_cascade;
                    add_property(prop->first, value, "", prop->second.m_important, el->get_document()->container());
                    m_cascade_rank = rank;
                    auto it = props().find(prop->first);
                    if(it != props().end()) it->second.m_order = order;
                    continue;
                }
                // only what add_property would keep: a declaration value
                if(!value.empty() && !is_declaration_value(value)) continue;
                prop->second.get<css_token_vector>() = std::move(value);
                prop->second.m_has_var = false;
                m_add_calls++;
                if(s_touched) s_touched->push_back(prop->first);
            }
            for(auto name : invalid)
            {
                if(s_touched) s_touched->push_back(name);
                props().erase(name);
            }
        }
        // then the other properties in cascade order: re-adding a shorthand replaces its longhands
        {
            std::vector<std::pair<string_id, property_value>> vars;
            for(auto& prop : props())
            {
                if(!prop.second.m_has_var) continue;
                const std::string& name = _s(prop.first);
                if(!(name.size() >= 2 && name[0] == '-' && name[1] == '-')) vars.push_back(prop);
            }
            std::sort(vars.begin(), vars.end(),
                      [](const auto& a, const auto& b) { return a.second.m_order < b.second.m_order; });
            for(auto& prop : vars)
            {
                auto& value = prop.second.get<css_token_vector>();
                subst_vars_(prop.first, value, el, ctx);
                remove_whitespace(value);
                // old values of what the re-add overwrites: ones declared later than this one are restored
                std::vector<std::pair<string_id, property_value>> before;
                const int counter_before = m_order_counter;
                int rank        = m_cascade_rank;
                m_cascade_rank  = prop.second.m_cascade;
                {
                    auto* saved_old = s_old_values;
                    s_old_values    = &before;
                    add_property(prop.first, value, "", prop.second.m_important, el->get_document()->container());
                    s_old_values = saved_old;
                }
                m_cascade_rank = rank;
                std::erase_if(before, [&](const auto& b) { return b.first == prop.first || b.second.m_order <= prop.second.m_order; });
                // invalid at computed-value time: drop longhands left from an earlier substitution
                if(has_var(value) || value.empty())
                {
                    std::vector<string_id> longhands;
                    std::vector<string_id> todo = {prop.first};
                    while(!todo.empty())
                    {
                        string_id name = todo.back();
                        todo.pop_back();
                        auto sh = shorthands.find(name);
                        if(sh == shorthands.end()) continue;
                        for(auto l : sh->second)
                        {
                            longhands.push_back(l);
                            todo.push_back(l);
                        }
                    }
                    for(auto l : longhands)
                    {
                        auto it = props().find(l);
                        if(it != props().end() && !it->second.m_has_var && it->second.m_order < prop.second.m_order)
                        {
                            if(s_touched) s_touched->push_back(l);
                            props().erase(it);
                        }
                    }
                }
                for(auto& p : props())
                {
                    if(p.second.m_order <= counter_before) continue; // not written now
                    auto kept = std::find_if(before.begin(), before.end(), [&](const auto& b) { return b.first == p.first; });
                    if(kept != before.end())
                    {
                        const property_value& old = kept->second;
                        bool                  old_wins = true;
                        if(old.m_important != p.second.m_important) old_wins = old.m_important;
                        else if(old.m_cascade != p.second.m_cascade)
                            old_wins = old.m_important ? old.m_cascade < p.second.m_cascade : old.m_cascade > p.second.m_cascade;
                        if(old_wins)
                        {
                            p.second = old;
                            continue;
                        }
                    }
                    // so the next substitution doesn't mistake them for later declarations
                    p.second.m_order = prop.second.m_order;
                }
            }
        }
    }
} // namespace yurba::html
