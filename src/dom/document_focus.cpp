// document editing and focus: editing hosts, focus moves, keys, caret, form submission.
#include <atomic>
#include <climits>
#include <queue>
#include <set>
#include <chrono>
#include <mutex>
#include <thread>
#include "html.h"
#include "document.h"
#include "css_parser.h"
#include "document_container.h"
#include "element_animations.h"
#include "el_anchor.h"
#include "el_base.h"
#include "el_body.h"
#include "el_break.h"
#include "el_cdata.h"
#include "el_comment.h"
#include "el_control.h"
#include "el_meter.h"
#include "el_div.h"
#include "el_font.h"
#include "el_image.h"
#include "el_canvas.h"
#include "el_media.h"
#include "el_iframe.h"
#include "el_embed.h"
#include "el_svg.h"
#include "el_link.h"
#include "el_para.h"
#include "el_script.h"
#include "el_space.h"
#include "el_style.h"
#include "el_table.h"
#include "el_td.h"
#include "el_text.h"
#include "el_title.h"
#include "el_tr.h"
#include <lexbor/dom/interfaces/character_data.h>
#include <lexbor/dom/interfaces/processing_instruction.h>
#include <lexbor/html/html.h>
#include <lexbor/html/interfaces/template_element.h>
#include <lexbor/html/tag.h>
#include "html_tag.h"
#include "render_block.h"
#include "render_inline_context.h"
#include "render_inline.h"
#include "render_item.h"
#include "render_table.h"
#include "stylesheet.h"
#include "types.h"
#include "codec.h"
#include "document_internal.h"

namespace yurba::html
{
    // -1 inherits
    static int editable_attr(const element::ptr& el)
    {
        const char* v = el->get_attr("contenteditable");
        if(!v) return -1;
        std::string s = lowcase(v);
        if(s == "false") return 0;
        if(s.empty() || s == "true" || s == "plaintext-only") return 1;
        return -1;
    }

    element::ptr document::editing_host(const element::ptr& el) const
    {
        element::ptr host;
        for(auto cur = el; cur; cur = cur->parent())
        {
            if(cur->is_text() || cur->is_comment()) continue;
            int e = editable_attr(cur);
            if(e == 0) break;
            if(e == 1) host = cur;
        }
        if(host) return host;
        if(m_design_mode && el && m_root)
        {
            for(const auto& c : m_root->children())
            {
                if(c->tag() == _body_) return c;
            }
        }
        return nullptr;
    }

    bool document::editing() const
    {
        return m_focused && editing_host(m_focused) == m_focused;
    }

    // its frame takes the focus; it matches :focus-within then, never :focus (as in Chrome)
    static bool is_frame_owner(const element::ptr& el) { return el->tag() == _iframe_ || el->tag() == _frame_; }

    static bool is_focusable(const element::ptr& el)
    {
        if(!el || el->is_text()) return false;
        if(is_frame_owner(el)) return true;
        if(auto doc = el->get_document(); doc && doc->editing_host(el) == el) return true;
        if(auto ctl = as_control(el)) return ctl->focusable();
        string_id tag = el->tag();
        if((tag == _a_ || tag == _area_) && el->link_href()) return true;
        // a disabled <fieldset> around it disables it too
        if(tag == _button_)
        {
            auto t = el->as_html_tag();
            return t ? !t->control_disabled() : !el->get_attr("disabled");
        }
        if(tag == _summary_ && el->parent() && el->parent()->tag() == _details_) return true;
        // Without a summary its own default one has the focus.
        if(tag == _details_)
        {
            const auto& kids = el->children();
            if(std::none_of(kids.begin(), kids.end(), [](const element::ptr& c) { return c->tag() == _summary_; })) return true;
        }
        // a negative tabindex only keeps it out of the Tab order
        if(const char* tabindex = el->get_attr("tabindex"))
        {
            char* end = nullptr;
            strtol(tabindex, &end, 10);
            if(end != tabindex) return true;
        }
        return tag == _dialog_;
    }

    bool document::can_focus(const element::ptr& el) const
    {
        if(m_frame_hidden || !is_focusable(el) || el->css().get_visibility() != visibility_visible) return false;
        for(auto cur = el; cur; cur = cur->parent())
        {
            if(cur->css().get_display() == display_none || cur->get_attr("inert")) return false;
        }
        return true;
    }

    element::ptr document::focus_target(const element::ptr& el) const
    {
        if(auto host = editing_host(el)) return host;
        for(auto cur = el; cur; cur = cur->parent())
        {
            // a click on a frame focuses what is in it (page_view takes the frame focus there)
            if(is_frame_owner(cur)) return nullptr;
            if(is_focusable(cur)) return cur;
        }
        return nullptr;
    }

    bool document::set_focus(const element::ptr& el, bool keyboard, const std::function<void(const position&)>& redraw_box,
                             bool script)
    {
        element::ptr target = el && is_focusable(el) ? el : nullptr;
        // this document's frame takes the focus first, from what has it in another frame
        if(target && target != m_focused && m_container)
        {
            m_container->on_focus_frame(nullptr);
            if(target == m_focused) return false;
        }
        if(!script) m_focus_by_mouse = !keyboard;
        // Blink's MatchesFocusVisiblePseudoClass: a field that would bring up a virtual keyboard always shows it
        bool visible = keyboard || (script && !m_focus_by_mouse);
        if(target && !visible)
        {
            if(auto ctl = as_control(target))
                visible = ctl->tag() == _textarea_ ||
                          (ctl->tag() == _input_ &&
                           is_one_of(ctl->type(), "text", "email", "search", "password", "tel", "url", "number"));
            else visible = editing_host(target) == target;
        }
        if(target == m_focused)
        {
            if(m_focused && visible != m_focus_visible)
            {
                m_focus_visible = visible;
                m_focused->set_pseudo_class(_focus_visible_, visible);
            } else
            {
                return false;
            }
        } else
        {
            element::ptr old = m_focused;
            // a handler that gave the focus to something else has the last word
            if(!old || leave_focus(target, false))
            {
                // an <iframe>: its frame gets it now, between this document's blur and focus
                if(target && is_frame_owner(target) && m_container) m_container->on_focus_frame(target);
                if(target)
                {
                    // a handler may also have taken the target away
                    element::ptr top = target;
                    while(auto p = top->parent()) top = p;
                    if(top != m_root || !is_focusable(target)) target = nullptr;
                }
                m_focused            = target;
                m_focus_check_posted = false;
                m_focus_visible      = visible;
                m_caret_visible = true;
                if(target)
                {
                    if(auto ctl = as_control(target)) ctl->remember_change_base();
                    if(!is_frame_owner(target))
                    {
                        target->set_pseudo_class(_focus_, true);
                        if(visible) target->set_pseudo_class(_focus_visible_, true);
                    }
                    for(auto cur = target; cur; cur = cur->parent()) cur->set_pseudo_class(_focus_within_, true);
                }
                m_container->on_focus_changed(old, target);
            }
        }
        if(!m_root || !m_root_render) return false;
        bool changed = update_changed_styles(redraw_box ? redraw_box : [](const position&) {});
        if(redraw_box)
        {
            position box = caret_box();
            if(!box.empty()) redraw_box(box);
        }
        return changed || m_focused != nullptr;
    }

    void document::set_popover_invoker(const element::ptr& popover, const element::ptr& invoker)
    {
        std::erase_if(m_popover_invokers, [&](const auto& e) { return e.first.expired() || e.second.expired() || e.first.lock() == popover; });
        if(invoker) m_popover_invokers.emplace_back(popover, invoker);
    }

    element::ptr document::popover_invoker(const element::ptr& popover) const
    {
        for(const auto& entry : m_popover_invokers)
        {
            if(entry.first.lock() == popover) return entry.second.lock();
        }
        return nullptr;
    }

    bool document::focus_next(bool backward, const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root) return false;
        std::vector<element::ptr> list;
        // otherwise Tab continues from the focused or clicked element
        const element::ptr        start = m_focused ? m_focused : m_focus_start.lock();
        element::ptr              before_start, after_start;
        bool                      started = false;
        std::unordered_map<const element*, int> tree_order;
        std::function<void(const element::ptr&)> walk = [&](const element::ptr& el) {
            if(el->is_text() || el->is_comment()) return;
            if(!m_popover_invokers.empty()) tree_order.emplace(el.get(), (int) tree_order.size());
            if(el == start)
            {
                started      = true;
                before_start = list.empty() ? nullptr : list.back();
            }
            if(el->css().get_display() == display_none || el->get_attr("inert")) return;
            // not into frames yet: Tab would stay in one
            if(is_focusable(el) && !is_frame_owner(el))
            {
                const char* tabindex = el->get_attr("tabindex");
                if(tabindex ? atoi(tabindex) >= 0 : el->tag() != _dialog_)
                {
                    list.push_back(el);
                    if(started && !after_start && el != start) after_start = el;
                }
            }
            for(const auto& child : el->children()) walk(child);
        };
        walk(m_root);
        auto tab_order = [](const element::ptr& el) {
            const char* tabindex = el->get_attr("tabindex");
            const int   value    = tabindex ? atoi(tabindex) : 0;
            return value > 0 ? value : INT_MAX;
        };
        std::stable_sort(list.begin(), list.end(), [&](const element::ptr& a, const element::ptr& b) { return tab_order(a) < tab_order(b); });
        for(const auto& entry : m_popover_invokers)
        {
            auto popover = entry.first.lock(), invoker = entry.second.lock();
            if(!popover || !invoker || !tree_order.contains(invoker.get())) continue;
            auto inside = [&](const element::ptr& el) {
                for(auto p = el; p; p = p->parent())
                {
                    if(p == popover) return true;
                }
                return false;
            };
            if(inside(invoker)) continue;
            std::vector<element::ptr> contents;
            std::copy_if(list.begin(), list.end(), std::back_inserter(contents), inside);
            std::erase_if(list, inside);
            auto at = std::find(list.begin(), list.end(), invoker);
            if(at != list.end()) ++at;
            else at = std::find_if(list.begin(), list.end(), [&](const element::ptr& el) { return tree_order[el.get()] > tree_order[invoker.get()]; });
            list.insert(at, contents.begin(), contents.end());
        }
        if(list.empty()) return set_focus(nullptr, true, redraw_box);
        auto it   = std::find(list.begin(), list.end(), m_focused);
        size_t at = it == list.end() ? (backward ? 0 : list.size() - 1) : it - list.begin();
        size_t next = backward ? (at + list.size() - 1) % list.size() : (at + 1) % list.size();
        element::ptr target = list[next];
        if(it == list.end() && started)
        {
            if(backward && before_start) target = before_start;
            else if(!backward && after_start) target = after_start;
        }
        bool ret = set_focus(target, true, redraw_box);
        if(auto ctl = as_control(target))
        {
            if(ctl->is_text_field())
            {
                ctl->set_selection(0, ctl->value().size());
                if(ctl->scroll_to_caret()) ret = true;
            }
        }
        return ret;
    }

    bool document::on_key_down(control_key key, bool ctrl, bool shift, const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render) return false;
        if(key == key_tab && !ctrl)
        {
            focus_next(shift, redraw_box);
            return true;
        }
        auto ctl = as_control(m_focused);
        if(ctl && ctl->is_range() && ctl->on_key(key, ctrl, shift))
        {
            redraw_slider(m_focused, redraw_box);
            return true;
        }
        if(!ctl || !ctl->is_text_field())
        {
            if(key == key_a && ctrl) return select_all(redraw_box);
            if(key == key_c && ctrl)
            {
                if(has_selection()) m_container->set_clipboard_text(selection_text());
                return has_selection();
            }
            if(key == key_escape && has_selection()) return clear_selection(redraw_box);
        }
        if(!m_focused) return false;
        if(ctl)
        {
            position before = caret_box();
            if(ctl->on_key(key, ctrl, shift))
            {
                m_caret_visible = true;
                if(!before.empty()) redraw_box(before);
                ctl->scroll_to_caret();
                position after = caret_box();
                if(!after.empty()) redraw_box(after);
                return true;
            }
            if(key == key_enter && (ctl->is_checkable() || ctl->is_select() || ctl->type() == "submit" ||
                                    ctl->type() == "reset" || ctl->type() == "button"))
            {
                click_element(m_focused);
                return true;
            }
            return false;
        }
        // Enter activates what it does in Chrome: a link, a button, a summary (or a details' own default one); an
        // element focusable only by its tabindex (a div with role=button) gets no click
        if(key == key_enter)
        {
            string_id tag = m_focused->tag();
            if(((tag == _a_ || tag == _area_) && m_focused->link_href()) || tag == _button_ || tag == _summary_ || tag == _details_)
            {
                click_element(m_focused);
                return true;
            }
        }
        return false;
    }

    void document::click_element(const element::ptr& el)
    {
        if(!el) return;
        // clicks on a control's internal parts go to the control
        element::ptr target = el;
        while(target && target->parent() &&
              (target->is_anonymous() || target->tag() == __tag_before_ || target->tag() == __tag_after_ ||
               target->tag() == __tag_field_text_ || target->tag() == __tag_placeholder_ ||
               target->tag() == __tag_slider_track_ || target->tag() == __tag_slider_gap_ || target->tag() == __tag_slider_thumb_ ||
               el_meter::is_part(target->tag())))
        {
            target = target->parent();
        }
        auto ctl = as_control(target);
        if(ctl && ctl->is_checkable() && !ctl->disabled())
        {
            auto state     = ctl->begin_activation();
            bool cancelled = m_container->on_element_click(target);	// the change recreates the check mark
            ctl->end_activation(state, cancelled);
            return;
        }
        if(!m_container->on_element_click(el)) el->on_click();
    }

    bool document::on_char(char32_t ch, const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render || !m_focused) return false;
        auto ctl = as_control(m_focused);
        if(ctl)
        {
            position before = caret_box();
            if(ctl->on_char(ch))
            {
                m_caret_visible = true;
                if(!before.empty()) redraw_box(before);
                ctl->scroll_to_caret();
                position after = caret_box();
                if(!after.empty()) redraw_box(after);
                return true;
            }
            return false;
        }
        if(ch == ' ' && m_focused->tag() == _button_)
        {
            click_element(m_focused);
            return true;
        }
        return false;
    }

    bool document::on_text(const std::string& text, const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render || !m_focused) return false;
        auto ctl = as_control(m_focused);
        if(!ctl) return false;
        position before = caret_box();
        if(!ctl->insert_text(text)) return false;
        m_caret_visible = true;
        if(!before.empty()) redraw_box(before);
        ctl->scroll_to_caret();
        position after = caret_box();
        if(!after.empty()) redraw_box(after);
        return true;
    }

    bool document::has_caret() const
    {
        if(editing()) return m_selection.start_el && m_selection.start_el == m_selection.end_el && m_selection.start == m_selection.end;
        auto ctl = as_control(m_focused);
        return ctl && ctl->is_text_field();
    }

    position document::caret_box() const
    {
        if(editing())
        {
            position rc;
            if(!has_caret() || !caret_rect(m_selection.end_el, m_selection.end, rc)) return position();
            rc.x -= 1;
            rc.width = 3;
            return rc;
        }
        auto ctl = as_control(m_focused);
        if(!ctl || !ctl->is_text_field()) return position();
        position box;
        if(!ctl->padding_box(box)) return position();
        return box;
    }

    // caret-color; auto is the text color
    static web_color caret_color_of(const element::ptr& el)
    {
        const web_color& c = el->css().extra().caret_color;
        return c.is_current_color ? el->css().get_color() : c;
    }

    void document::draw_focus(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip)
    {
        // its selection is drawn with the page selection
        if(editing())
        {
            position rc;
            if(!m_caret_visible || !has_caret() || !caret_rect(m_selection.end_el, m_selection.end, rc)) return;
            rc.width = 1;
            if(clip && !rc.does_intersect(clip)) return;
            background_layer layer;
            layer.border_box = rc;
            layer.border_box.x += x;
            layer.border_box.y += y;
            layer.clip_box   = layer.border_box;
            layer.origin_box = layer.border_box;
            web_color color  = caret_color_of(m_focused);
            if(auto parent = m_selection.end_el->is_text() ? m_selection.end_el->parent() : m_selection.end_el) color = caret_color_of(parent);
            m_container->draw_solid_fill(hdc, layer, color);
            return;
        }
        auto ctl = as_control(m_focused);
        if(!ctl || !ctl->is_text_field()) return;
        position box;
        if(!ctl->padding_box(box)) return;
        if(clip && !box.does_intersect(clip)) return;
        auto fill = [&](const position& rc, web_color color) {
            background_layer layer;
            layer.border_box = rc;
            layer.border_box.x += x;
            layer.border_box.y += y;
            layer.clip_box = box;
            layer.clip_box.x += x;
            layer.clip_box.y += y;
            layer.clip_box   = layer.clip_box.intersect(layer.border_box);
            layer.origin_box = layer.border_box;
            if(layer.clip_box.width <= 0_px || layer.clip_box.height <= 0_px) return;
            m_container->draw_solid_fill(hdc, layer, color);
        };
        // the selection is painted with the field's text (el_text::draw)
        position::vector rects;
        ctl->selection_rects(rects);
        if(m_caret_visible && rects.empty() && !ctl->read_only())
        {
            position rc;
            if(ctl->caret_rect(rc))
            {
                rc.width = 1;
                fill(rc, caret_color_of(m_focused));
            }
        }
    }

    void document::request_submit(const element::ptr& form, const element::ptr& submitter)
    {
        if(!form || form->tag() != _form_) return;
        if(m_container->on_form_submit(form, submitter)) return;
        submit_form(form, submitter);
    }

    static void form_urlencode(std::string& out, const std::string& text)
    {
        static const char* hex = "0123456789ABCDEF";
        for(unsigned char c : text)
        {
            if(isalnum(c) || c == '*' || c == '-' || c == '.' || c == '_')
            {
                out += (char) c;
            } else if(c == ' ')
            {
                out += '+';
            } else
            {
                out += '%';
                out += hex[c >> 4];
                out += hex[c & 15];
            }
        }
    }

    static std::string crlf(const std::string& text)
    {
        std::string out;
        for(size_t i = 0; i < text.size(); i++)
        {
            if(text[i] == '\r')
            {
                out += "\r\n";
                if(i + 1 < text.size() && text[i + 1] == '\n') i++;
            } else if(text[i] == '\n')
            {
                out += "\r\n";
            } else
            {
                out += text[i];
            }
        }
        return out;
    }

    void document::submit_form(const element::ptr& form, const element::ptr& submitter)
    {
        if(!form || form->tag() != _form_) return;
        std::vector<std::pair<std::string, std::string>> data;
        std::function<void(const element::ptr&)> walk = [&](const element::ptr& el) {
            if(el->is_text() || el->is_comment()) return;
            string_id tag = el->tag();
            if(tag == _input_ || tag == _textarea_ || tag == _select_ || tag == _button_)
            {
                const char* name = el->get_attr("name");
                auto        ctl  = as_control(el);
                bool        disabled = ctl ? ctl->disabled() : el->get_attr("disabled") != nullptr;
                if(name && *name && !disabled)
                {
                    if(tag == _button_)
                    {
                        if(el == submitter) data.emplace_back(name, el->get_attr("value", ""));
                    } else if(tag == _select_ && ctl)
                    {
                        bool multiple = el->get_attr("multiple") != nullptr;
                        int  index    = 0;
                        int  selected = ctl->selected_index();
                        for(const auto& option : ctl->options())
                        {
                            bool on = multiple ? option->get_attr("selected") != nullptr : index == selected;
                            if(on && !option->get_attr("disabled"))
                            {
                                const char* value = option->get_attr("value");
                                data.emplace_back(name, value ? std::string(value) : el_control::option_label(option));
                            }
                            index++;
                        }
                    } else if(tag == _textarea_ && ctl)
                    {
                        data.emplace_back(name, crlf(ctl->value()));
                    } else if(ctl)
                    {
                        std::string type = ctl->type();
                        if(type == "checkbox" || type == "radio")
                        {
                            if(ctl->checked()) data.emplace_back(name, el->get_attr("value", "on"));
                        } else if(type == "submit" || type == "image" || type == "reset" || type == "button")
                        {
                            if(el == submitter && type != "reset" && type != "button")
                            {
                                if(type == "image")
                                {
                                    data.emplace_back(std::string(name) + ".x", "0");
                                    data.emplace_back(std::string(name) + ".y", "0");
                                } else
                                {
                                    data.emplace_back(name, el->get_attr("value", ""));
                                }
                            }
                        } else if(type == "file")
                        {
                            // files can't be chosen: empty part
                            data.emplace_back(name, "");
                        } else if(type == "hidden" && !strcmp(name, "_charset_"))
                        {
                            data.emplace_back(name, "UTF-8");
                        } else
                        {
                            data.emplace_back(name, ctl->value());
                        }
                    }
                }
            }
            for(const auto& child : el->children()) walk(child);
        };
        walk(form);
        if(submitter && submitter->get_attr("name") && !submitter->is_ancestor(form))
        {
            if(!as_control(submitter) || !as_control(submitter)->disabled())
            {
                data.emplace_back(submitter->get_attr("name"), submitter->get_attr("value", ""));
            }
        }

        auto attr = [&](const char* button_attr, const char* form_attr, const char* def) -> std::string {
            if(submitter && submitter->get_attr(button_attr)) return submitter->get_attr(button_attr);
            if(form->get_attr(form_attr)) return form->get_attr(form_attr);
            return def;
        };
        std::string method  = lowcase(attr("formmethod", "method", "get"));
        std::string action  = attr("formaction", "action", "");
        std::string enctype = lowcase(attr("formenctype", "enctype", "application/x-www-form-urlencoded"));
        if(method != "post") method = "get";
        trim(action);

        std::string body, content_type;
        if(method == "get" || enctype == "application/x-www-form-urlencoded")
        {
            for(const auto& item : data)
            {
                if(!body.empty()) body += '&';
                form_urlencode(body, crlf(item.first));
                body += '=';
                form_urlencode(body, crlf(item.second));
            }
            content_type = "application/x-www-form-urlencoded";
        } else if(enctype == "multipart/form-data")
        {
            std::string boundary = "----yurbahtmlFormBoundary";
            boundary += codec::random_hex(8); // unpredictable, so a field value can't contain it on purpose
            auto escape = [](const std::string& s) {
                std::string out;
                for(char c : s)
                {
                    if(c == '"') out += "%22";
                    else if(c == '\r') out += "%0D";
                    else if(c == '\n') out += "%0A";
                    else out += c;
                }
                return out;
            };
            for(const auto& item : data)
            {
                body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + escape(item.first) + "\"\r\n\r\n";
                body += crlf(item.second) + "\r\n";
            }
            body += "--" + boundary + "--\r\n";
            content_type = "multipart/form-data; boundary=" + boundary;
        } else
        {
            // text/plain
            for(const auto& item : data) body += item.first + "=" + item.second + "\r\n";
            content_type = "text/plain";
        }
        m_container->navigate_form(action.c_str(), method.c_str(), content_type.c_str(), body, form, submitter);
    }

    void document::reset_form(const element::ptr& form)
    {
        if(!form) return;
        std::function<void(const element::ptr&)> walk = [&](const element::ptr& el) {
            if(auto ctl = as_control(el)) ctl->reset();
            for(const auto& child : el->children()) walk(child);
        };
        walk(form);
    }

    void document::select_option(const element::ptr& select, int index)
    {
        if(auto ctl = as_control(select))
        {
            if(ctl->is_select()) ctl->select_option(index, true);
        }
    }
} // namespace yurba::html
