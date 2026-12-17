// Constraint validation of form controls, as :valid, :invalid, :in-range and :out-of-range see it.
#include "html.h"
#include "html_tag.h"
#include "el_control.h"
#include "document.h"
#include "utf8_strings.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <regex>
#include <unordered_map>

namespace yurba::html
{
    namespace
    {
        std::string attr_lower(const element* el, const char* name)
        {
            const char* v = el->get_attr(name);
            return v ? lowcase(std::string(v)) : std::string();
        }

        bool to_number(const std::string& text, double& out)
        {
            if(text.empty() || text[0] == '+' || is_whitespace(text[0])) return false;
            char* end = nullptr;
            out       = strtod(text.c_str(), &end);
            return end && *end == 0 && std::isfinite(out);
        }

        // one address: a local part, "@", and labels of letters, digits and hyphens joined by dots
        bool is_email(const std::string& v)
        {
            size_t at = v.find('@');
            if(at == std::string::npos || at == 0 || at + 1 >= v.size()) return false;
            for(size_t i = 0; i < at; i++)
            {
                unsigned char c = (unsigned char) v[i];
                if(!(isalnum(c) || strchr(".!#$%&'*+/=?^_`{|}~-", c))) return false;
            }
            size_t label = 0;
            for(size_t i = at + 1; i <= v.size(); i++)
            {
                if(i == v.size() || v[i] == '.')
                {
                    if(label == 0 || label > 63 || v[i - 1] == '-') return false;
                    label = 0;
                    continue;
                }
                unsigned char c = (unsigned char) v[i];
                if(!(isalnum(c) || (c == '-' && label > 0))) return false;
                label++;
            }
            return true;
        }

        // an absolute URL: it starts with a scheme
        bool is_url(const std::string& v)
        {
            if(v.empty() || !isalpha((unsigned char) v[0])) return false;
            for(size_t i = 1; i < v.size(); i++)
            {
                unsigned char c = (unsigned char) v[i];
                if(c == ':') return true;
                if(!(isalnum(c) || c == '+' || c == '-' || c == '.')) return false;
            }
            return false;
        }

        std::wstring wide(const std::string& text)
        {
            std::wstring   out;
            std::u32string s = (const char32_t*) utf8_to_utf32(text);
            for(char32_t c : s)
            {
                if(c < 0x10000) out += (wchar_t) c;
                else
                {
                    c -= 0x10000;
                    out += (wchar_t) (0xD800 + (c >> 10));
                    out += (wchar_t) (0xDC00 + (c & 0x3FF));
                }
            }
            return out;
        }

        // The whole value against the pattern attribute. A pattern the library cannot compile or run, and a very
        // long value, count as a match: the control stays valid.
        bool pattern_matches(const std::string& pattern, const std::string& value)
        {
            if(value.size() > 1024) return true;
            thread_local std::unordered_map<std::string, std::shared_ptr<std::wregex>> compiled;
            auto it = compiled.find(pattern);
            if(it == compiled.end())
            {
                if(compiled.size() > 200) compiled.clear();
                std::shared_ptr<std::wregex> re;
                try
                {
                    re = std::make_shared<std::wregex>(L"(?:" + wide(pattern) + L")", std::regex::ECMAScript);
                } catch(const std::regex_error&)
                {
                }
                it = compiled.emplace(pattern, re).first;
            }
            if(!it->second) return true;
            try
            {
                return std::regex_match(wide(value), *it->second);
            } catch(const std::regex_error&)
            {
                return true;
            }
        }

        // the form a control belongs to by the tree, or the top of the tree
        const element* group_scope(const element* el)
        {
            const element* top = el;
            for(auto p = el->parent(); p; p = p->parent())
            {
                if(p->tag() == _form_) return p.get();
                top = p.get();
            }
            return top;
        }

        bool radio_checked(const element* scope, const std::string& name)
        {
            for(const auto& child : scope->children())
            {
                if(child->is_text() || child->is_comment()) continue;
                if(child->tag() == _input_ && child->get_attr("checked") && attr_lower(child.get(), "type") == "radio" &&
                   name == child->get_attr("name", ""))
                {
                    return true;
                }
                if(radio_checked(child.get(), name)) return true;
            }
            return false;
        }

        void options_of(const element* el, std::vector<const element*>& out)
        {
            for(const auto& child : el->children())
            {
                if(child->tag() == _option_) out.push_back(child.get());
                else if(child->tag() == _optgroup_) options_of(child.get(), out);
            }
        }

        bool any_invalid(const element* el)
        {
            for(const auto& child : el->children())
            {
                if(child->is_text() || child->is_comment()) continue;
                string_id t = child->tag();
                if(t == _input_ || t == _select_ || t == _textarea_ || t == _button_)
                {
                    auto tag = child->as_html_tag();
                    if(tag && tag->validity() == 1) return true;
                }
                if(any_invalid(child.get())) return true;
            }
            return false;
        }
    } // namespace

    int html_tag::validity(int* range) const
    {
        if(range) *range = -1;
        if(m_tag == _form_ || m_tag == _fieldset_) return any_invalid(this) ? 1 : 0;
        const bool is_input = m_tag == _input_;
        if(!is_input && m_tag != _select_ && m_tag != _textarea_ && m_tag != _button_) return -1;
        const std::string type = attr_lower(this, "type");
        if(m_tag == _button_ && !type.empty() && type != "submit") return -1;
        if(is_input && (type == "hidden" || type == "reset" || type == "button")) return -1;
        const bool checkable = is_input && (type == "checkbox" || type == "radio");
        const bool text_like = m_tag == _textarea_ ||
                               (is_input && !checkable && type != "submit" && type != "image" && type != "file" &&
                                type != "range" && type != "color");
        if(control_disabled() || (text_like && get_attr("readonly"))) return -1;
        for(auto p = parent(); p; p = p->parent())
        {
            if(p->tag() == _datalist_) return -1;
        }
        // a message set by setCustomValidity()
        static const string_id custom = _id("custom-invalid");
        if(std::ranges::contains(m_pseudo_classes, custom)) return 1;
        if(m_tag == _button_) return 0;

        const bool required = get_attr("required") != nullptr;
        if(m_tag == _select_)
        {
            if(!required) return 0;
            std::vector<const element*> options;
            options_of(this, options);
            const bool list = get_attr("multiple") || atoi(get_attr("size", "1")) > 1;
            const element* chosen = nullptr;
            for(const element* o : options)
            {
                if(!o->get_attr("selected")) continue;
                // a list box is filled by any selected option
                if(list) return 0;
                chosen = o;
            }
            if(list) return 1;
            if(!chosen && !options.empty()) chosen = options[0];
            if(!chosen) return 1;
            // the first option with an empty value is the "choose one" label, not a choice
            const char* v = chosen->get_attr("value");
            return chosen == options[0] && chosen->parent().get() == this && v && !*v ? 1 : 0;
        }
        if(checkable)
        {
            if(!required) return 0;
            if(type == "checkbox") return get_attr("checked") ? 0 : 1;
            const char* name = get_attr("name");
            if(!name || !*name) return get_attr("checked") ? 0 : 1;
            return radio_checked(group_scope(this), name) ? 0 : 1;
        }
        if(is_input && (type == "submit" || type == "image" || type == "file" || type == "color")) return 0;

        auto              ctl   = dynamic_cast<const el_control*>(this);
        const std::string value = ctl && (ctl->value_dirty() || m_tag == _textarea_) ? ctl->value() : get_attr("value", "");
        if(value.empty()) return required ? 1 : 0;
        if(m_tag == _textarea_) return 0;

        if(type == "email")
        {
            if(get_attr("multiple"))
            {
                string_vector parts;
                split_string(value, parts, ",");
                for(auto& part : parts)
                {
                    if(!is_email(trim(part))) return 1;
                }
            } else if(!is_email(value)) return 1;
        } else if(type == "url")
        {
            if(!is_url(trim(value))) return 1;
        }
        if(type.empty() || type == "text" || type == "search" || type == "url" || type == "tel" || type == "email" ||
           type == "password")
        {
            const char* pattern = get_attr("pattern");
            if(pattern && *pattern && !pattern_matches(pattern, value)) return 1;
            return 0;
        }
        const char* min = get_attr("min");
        const char* max = get_attr("max");
        if(type == "number" || type == "range")
        {
            double v = 0, lo = 0, hi = 0;
            // text that is no number is what the field shows as empty
            if(!to_number(value, v)) return type == "number" ? 1 : 0;
            const bool has_lo = min && to_number(min, lo), has_hi = max && to_number(max, hi);
            if(has_lo || has_hi)
            {
                const bool out = (has_lo && v < lo) || (has_hi && v > hi);
                if(range) *range = out ? 0 : 1;
                if(out) return type == "number" ? 1 : 0;
            }
            if(type == "number")
            {
                const std::string step_text = attr_lower(this, "step");
                if(step_text == "any") return 0;
                double step = 1, base = 0;
                if(!to_number(step_text, step) || step <= 0) step = 1;
                if(!has_lo && !to_number(get_attr("value", ""), base)) base = 0;
                if(has_lo) base = lo;
                const double steps = (v - base) / step;
                if(std::fabs(steps - std::round(steps)) > 1e-7 * std::max(1.0, std::fabs(steps))) return 1;
            }
            return 0;
        }
        if(type == "date" || type == "month" || type == "week" || type == "time" || type == "datetime-local")
        {
            // values of one of these types are written so that text order is time order
            const bool has_lo = min && *min, has_hi = max && *max;
            if(has_lo || has_hi)
            {
                const bool out = (has_lo && value < min) || (has_hi && value > max);
                if(range) *range = out ? 0 : 1;
                if(out) return 1;
            }
        }
        return 0;
    }

    int document::validity_changed(const element::ptr& el)
    {
        if(!el || !m_finalized || !m_root) return 0;
        auto ctl = dynamic_cast<el_control*>(el.get());
        auto tag = el->as_html_tag();
        if(!tag) return 0;
        int range = -1;
        int now   = tag->validity(&range) * 3 + range;
        if(ctl)
        {
            if(ctl->validity_seen(now) == now) return 0;
        }
        static const string_id classes[] = {_valid_, _invalid_, _in_range_, _out_of_range_, _user_valid_, _user_invalid_};
        int level = 0;
        for(string_id cls : classes) level = std::max(level, pseudo_class_changed(el, cls));
        for(auto p = el->parent(); p; p = p->parent())
        {
            if(p->tag() != _form_ && p->tag() != _fieldset_) continue;
            level = std::max({level, pseudo_class_changed(p, _valid_), pseudo_class_changed(p, _invalid_)});
        }
        return level;
    }

    void document::validity_inputs_changed(const element::ptr& el, const std::string& name)
    {
        if(!el || !m_finalized) return;
        string_id t = el->tag();
        if(t == _option_)
        {
            if(name != "selected" && name != "value") return;
            for(auto p = el->parent(); p; p = p->parent())
            {
                if(p->tag() == _select_)
                {
                    validity_changed(p);
                    break;
                }
            }
            return;
        }
        if(t != _input_ && t != _select_ && t != _textarea_ && t != _button_ && t != _fieldset_) return;
        static const char* const inputs[] = {"required", "pattern", "min",      "max",      "step", "type",
                                             "value",    "checked", "disabled", "readonly", "name", "multiple"};
        if(std::none_of(std::begin(inputs), std::end(inputs), [&](const char* n) { return name == n; })) return;
        if(t == _fieldset_)
        {
            // its controls stop or start being validated
            if(name == "disabled")
            {
                pseudo_class_changed(el, _valid_);
                pseudo_class_changed(el, _invalid_);
            }
            return;
        }
        if(t == _input_ && name == "checked" && lowcase(std::string(el->get_attr("type", ""))) == "radio")
        {
            // one button checked makes the whole required group valid
            const std::string group = el->get_attr("name", "");
            std::function<void(const element::ptr&)> each = [&](const element::ptr& from) {
                for(const auto& child : from->children())
                {
                    if(child->is_text() || child->is_comment()) continue;
                    if(child->tag() == _input_ && child != el && group == child->get_attr("name", "") &&
                       lowcase(std::string(child->get_attr("type", ""))) == "radio")
                    {
                        validity_changed(child);
                    }
                    each(child);
                }
            };
            element::ptr scope = el;
            for(auto p = el->parent(); p; p = p->parent())
            {
                scope = p;
                if(p->tag() == _form_) break;
            }
            if(!group.empty()) each(scope);
        }
        validity_changed(el);
    }
} // namespace yurba::html
