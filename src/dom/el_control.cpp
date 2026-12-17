#include "html.h"
#include "el_control.h"
#include "document.h"
#include "document_container.h"
#include "render_item.h"
#include "render_inline.h"
#include "utf8_strings.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace yurba::html
{
    el_control::el_control(const std::shared_ptr<document>& doc) : html_tag(doc) {}

    std::string el_control::type() const
    {
        if(m_tag == _textarea_) return "textarea";
        if(m_tag == _select_) return "select";
        std::string type = lowcase(get_attr("type", "text"));
        if(type.empty()) type = "text";
        return type;
    }

    bool el_control::is_text_field() const
    {
        if(m_tag == _textarea_) return true;
        if(m_tag != _input_) return false;
        std::string t = type();
        return is_one_of(t, "text", "email", "search", "password", "tel", "url", "number", "date", "time", "month",
                         "week", "datetime-local");
    }

    bool el_control::is_checkable() const
    {
        if(m_tag != _input_) return false;
        std::string t = type();
        return t == "checkbox" || t == "radio";
    }

    bool el_control::is_select() const
    {
        return m_tag == _select_;
    }

    bool el_control::is_submit() const
    {
        if(m_tag != _input_) return false;
        std::string t = type();
        return t == "submit" || t == "image";
    }

    bool el_control::is_password() const
    {
        return m_tag == _input_ && type() == "password";
    }

    bool el_control::disabled() const
    {
        if(get_attr("disabled")) return true;
        // a disabled fieldset disables all but its first legend's controls
        const element* from = this;
        for(auto el = parent(); el; from = el.get(), el = el->parent())
        {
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

    bool el_control::read_only() const
    {
        return get_attr("readonly") != nullptr;
    }

    bool el_control::focusable() const
    {
        if(disabled()) return false;
        if(m_tag == _input_ && type() == "hidden") return false;
        return true;
    }

    std::shared_ptr<element> el_control::form() const
    {
        // the form attribute wins; an unknown id means no owner
        if(const char* id = get_attr("form"))
        {
            auto doc = get_document();
            if(doc && doc->root())
            {
                for(const auto& f : doc->root()->select_all("form"))
                {
                    if(f->get_attr("id") && !strcmp(f->get_attr("id"), id)) return f;
                }
            }
            return nullptr;
        }
        for(auto el = parent(); el; el = el->parent())
        {
            if(el->tag() == _form_) return el;
        }
        return nullptr;
    }

    void el_control::parse_attributes()
    {
        html_tag::parse_attributes();
        if(!m_value_dirty && m_tag == _input_)
        {
            m_value = get_attr("value", "");
            m_caret = m_anchor = m_value.size();
        }
        sanitize_range();
        // size/cols characters of 7px plus padding; a hint, so an author width wins
        const char* type_attr = get_attr("type");
        bool        text_like = m_tag == _input_ && (!type_attr || !*type_attr || t_strcasecmp(type_attr, "text") == 0 ||
                                              t_strcasecmp(type_attr, "search") == 0 || t_strcasecmp(type_attr, "email") == 0 ||
                                              t_strcasecmp(type_attr, "password") == 0 || t_strcasecmp(type_attr, "tel") == 0 ||
                                              t_strcasecmp(type_attr, "url") == 0 || t_strcasecmp(type_attr, "number") == 0);
        if(text_like)
        {
            const char* size = get_attr("size");
            int         n    = size ? std::atoi(size) : 0;
            map_to_dimension_property(_width_, std::to_string(7 * (n > 0 ? n : 20) + 31));
        } else if(m_tag == _textarea_)
        {
            const char* cols = get_attr("cols");
            int         n    = cols ? std::atoi(cols) : 0;
            map_to_dimension_property(_width_, std::to_string(7 * (n > 0 ? n : 20) + 22));
            const char* rows = get_attr("rows");
            int         r    = rows ? std::atoi(rows) : 0;
            css_token rows_tok = {DIMENSION, float(r > 0 ? r : 2), css_number_number, "lh"};
            m_style.add_property(_height_, {rows_tok});
        }
    }

    void el_control::set_attr(const char* name, const char* val)
    {
        html_tag::set_attr(name, val);
        // the attribute sets the value until the user or a script changes it
        if(!m_value_dirty && m_tag == _input_ && name && t_strcasecmp(name, "value") == 0)
        {
            m_value = val ? val : "";
            m_caret = m_anchor = m_value.size();
        }
        sanitize_range();
    }

    double el_control::range_attr(const char* name, double fallback) const
    {
        const char* v = get_attr(name);
        if(!v || !*v) return fallback;
        char*  end = nullptr;
        double d   = std::strtod(v, &end);
        return end != v && std::isfinite(d) ? d : fallback;
    }

    void el_control::range_limits(double& min, double& max, double& step) const
    {
        min  = range_attr("min", 0);
        max  = range_attr("max", 100);
        step = range_attr("step", 1);
        const char* s = get_attr("step");
        if(s && t_strcasecmp(s, "any") == 0) step = 0;
        else if(step <= 0) step = 1;
        if(max < min) max = min;
    }

    void el_control::sanitize_range()
    {
        if(!is_range()) return;
        double min, max, step;
        range_limits(min, max, step);
        char*  end = nullptr;
        double v   = std::strtod(m_value.c_str(), &end);
        if(m_value.empty() || end == m_value.c_str() || !std::isfinite(v)) v = min + (max - min) / 2;
        v = std::max(min, std::min(max, v));
        if(step > 0)
        {
            v = min + std::round((v - min) / step) * step;
            if(v > max) v -= step;
        }
        char text[64];
        std::snprintf(text, sizeof(text), "%.12g", v);
        m_value = text;
        m_caret = m_anchor = m_value.size();
    }

    double el_control::range_fraction() const
    {
        double min, max, step;
        range_limits(min, max, step);
        if(max <= min) return 0;
        return std::max(0.0, std::min(1.0, (std::strtod(m_value.c_str(), nullptr) - min) / (max - min)));
    }

    void el_control::update_thumb()
    {
        auto doc = get_document();
        auto track = std::dynamic_pointer_cast<html_tag>(find_slider_part(__tag_slider_track_));
        if(!doc || !track) return;
        double f     = range_fraction();
        int    index = 0;
        for(const auto& child : track->children())
        {
            auto gap = std::dynamic_pointer_cast<html_tag>(child);
            if(!gap || gap->tag() != __tag_slider_gap_) continue;
            gap->update_presentational_hint(_flex_grow_, std::to_string(index++ == 0 ? f : 1 - f));
            doc->refresh_style(gap, true);
        }
        // the native look and a styled thumb paint outside any child box
        doc->repaint_element(shared_from_this());
        doc->repaint_element(find_slider_part(__tag_slider_thumb_));
    }

    bool el_control::set_range(double value, bool user)
    {
        std::string old = m_value;
        char        text[64];
        std::snprintf(text, sizeof(text), "%.15g", value);
        m_value       = text;
        m_value_dirty = true;
        sanitize_range();
        if(m_value == old) return false;
        update_thumb();
        if(user) notify("input");
        return true;
    }

    bool el_control::range_from_point(pixel_t x)
    {
        auto track = find_slider_part(__tag_slider_track_);
        auto thumb = find_slider_part(__tag_slider_thumb_);
        if(!track || !thumb || disabled()) return false;
        auto track_ri = track->get_render_item(), thumb_ri = thumb->get_render_item();
        if(!track_ri || !thumb_ri) return false;
        position box   = track_ri->get_placement();
        float    width = (float) thumb_ri->pos().width;
        float    room  = (float) box.width - width;
        if(room <= 0) return false;
        double min, max, step;
        range_limits(min, max, step);
        double f = ((float) x - (float) box.x - width / 2) / room;
        f = std::max(0.0, std::min(1.0, f));
        return set_range(min + f * (max - min), true);
    }

    void el_control::range_end()
    {
        if(m_range_start != m_value) notify("change");
        m_range_start.clear();
    }

    static void normalize_newlines(std::string& text)
    {
        std::string out;
        out.reserve(text.size());
        for(size_t i = 0; i < text.size(); i++)
        {
            if(text[i] == '\r')
            {
                out += '\n';
                if(i + 1 < text.size() && text[i + 1] == '\n') i++;
            } else
            {
                out += text[i];
            }
        }
        text.swap(out);
    }

    void el_control::set_value(const std::string& value, bool user)
    {
        if(is_range())
        {
            std::string old = m_value;
            m_value         = value;
            m_value_dirty   = true;
            sanitize_range();
            if(m_value != old)
            {
                update_thumb();
                if(user) notify("input");
            }
            return;
        }
        std::string v = value;
        if(multi_line()) normalize_newlines(v);
        else std::erase_if(v, [](char c) { return c == '\n' || c == '\r'; });
        bool changed  = v != m_value;
        // As in Chrome, a script's value takes the field's undo steps with it; a value the user gave in one go (an
        // autofill, an accessibility client) is a step of its own.
        if(changed && !user) clear_history();
        else if(changed && is_text_field())
        {
            if(!m_history) m_history = std::make_unique<edit_history>();
            m_history->record(0, m_value, v, {m_caret, m_anchor}, {v.size(), v.size()}, edit_history::kind::other);
        }
        // a script's value is no change of the user's: without an edit before it, blur fires no change event for it
        const bool unedited = !user && m_value == m_change_base;
        m_value       = std::move(v);
        m_value_dirty = true;
        if(unedited) m_change_base = m_value;
        // HTML: only a new value moves the caret to its end; the same one keeps the selection
        if(changed)
        {
            m_caret = m_anchor = m_value.size();
            m_scroll           = 0;
        }
        if(changed || !user)
        {
            rebuild_text();
        }
        if(changed)
        {
            if(auto doc = get_document()) doc->validity_changed(shared_from_this());
        }
        if(changed && user) notify("input");
    }

    void el_control::selection(size_t& start, size_t& end) const
    {
        start = std::min(m_caret, m_anchor);
        end   = std::max(m_caret, m_anchor);
    }

    void el_control::set_selection(size_t start, size_t end)
    {
        start    = std::min(start, m_value.size());
        end      = std::min(end, m_value.size());
        m_anchor = start;
        m_caret  = end;
    }

    std::string el_control::selected_text() const
    {
        size_t start, end;
        selection(start, end);
        return m_value.substr(start, end - start);
    }

    size_t el_control::prev_char(size_t pos) const
    {
        if(pos == 0) return 0;
        pos--;
        while(pos > 0 && (static_cast<unsigned char>(m_value[pos]) & 0xC0) == 0x80) pos--;
        return pos;
    }

    size_t el_control::next_char(size_t pos) const
    {
        if(pos >= m_value.size()) return m_value.size();
        pos++;
        while(pos < m_value.size() && (static_cast<unsigned char>(m_value[pos]) & 0xC0) == 0x80) pos++;
        return pos;
    }

    static bool is_word_char(unsigned char c)
    {
        return c > ' ' && !strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^`{|}~", c);
    }

    size_t el_control::word_start(size_t pos) const
    {
        while(pos > 0 && !is_word_char(m_value[pos - 1])) pos--;
        while(pos > 0 && is_word_char(m_value[pos - 1])) pos--;
        return pos;
    }

    size_t el_control::word_end(size_t pos) const
    {
        while(pos < m_value.size() && is_word_char(m_value[pos])) pos++;
        while(pos < m_value.size() && !is_word_char(m_value[pos])) pos++;
        return pos;
    }

    size_t el_control::line_start(size_t pos) const
    {
        while(pos > 0 && m_value[pos - 1] != '\n') pos--;
        return pos;
    }

    size_t el_control::line_end(size_t pos) const
    {
        while(pos < m_value.size() && m_value[pos] != '\n') pos++;
        return pos;
    }

    void el_control::move_caret(size_t pos, bool extend)
    {
        const size_t caret = m_caret, anchor = m_anchor;
        m_caret = std::min(pos, m_value.size());
        if(!extend) m_anchor = m_caret;
        if(m_caret != caret || m_anchor != anchor) notify("selectionchange");
    }

    void el_control::replace_selection(const std::string& text, const char* input_type, const edit_history::selection* before)
    {
        // beforeinput first: a page may cancel the edit, or change the value and selection
        const bool has_data = !strncmp(input_type, "insert", 6) && strcmp(input_type, "insertLineBreak") != 0 &&
                              strcmp(input_type, "insertParagraph") != 0;
        if(auto doc = get_document())
        {
            auto keep = shared_from_this();
            if(doc->container() && doc->container()->on_control_before_input(keep, input_type, has_data ? &text : nullptr)) return;
        }
        size_t start, end;
        selection(start, end);
        std::string t = text;
        if(multi_line()) normalize_newlines(t);
        else std::erase_if(t, [](char c) { return c == '\n' || c == '\r'; });
        // maxlength counts code points; an invalid value means no limit
        const char* maxlength     = get_attr("maxlength");
        char*       maxlength_end = nullptr;
        long        limit         = maxlength ? std::strtol(maxlength, &maxlength_end, 10) : -1;
        if(maxlength && maxlength_end != maxlength && limit >= 0)
        {
            size_t count = 0;
            for(size_t i = 0; i < m_value.size(); i++)
            {
                if(i >= start && i < end) continue;
                if((static_cast<unsigned char>(m_value[i]) & 0xC0) != 0x80) count++;
            }
            size_t keep = 0;
            for(size_t i = 0; i < t.size(); i++)
            {
                if((static_cast<unsigned char>(t[i]) & 0xC0) != 0x80)
                {
                    if(count >= static_cast<size_t>(limit)) break;
                    count++;
                }
                keep = i + 1;
            }
            t.resize(keep);
        }
        if(t.empty() && start == end) return;
        if(!m_history) m_history = std::make_unique<edit_history>();
        m_history->record(start, m_value.substr(start, end - start), t, before ? *before : edit_history::selection{m_caret, m_anchor},
                          {start + t.size(), start + t.size()}, edit_history::kind_of(input_type));
        m_value.replace(start, end - start, t);
        m_caret = m_anchor = start + t.size();
        m_input_type     = input_type;
        m_input_has_data = has_data;
        m_input_data     = has_data ? t : std::string();
        value_changed(true);
        notify("selectionchange");
    }

    void el_control::value_changed(bool user)
    {
        m_value_dirty = true;
        rebuild_text();
        if(auto doc = get_document()) doc->validity_changed(shared_from_this());
        if(css().get_field_sizing() == field_sizing_content)
        {
            if(auto doc = get_document())
            {
                doc->restyle_element(shared_from_this());
            }
        }
        if(user) notify("input");
    }

    void el_control::fit_field_width()
    {
        if(css().get_field_sizing() != field_sizing_content)
        {
            return;
        }
        std::string text = m_value.empty() ? get_attr("placeholder", "") : m_value;
        pixel_t     width = text.empty() ? 0_px : get_document()->container()->text_width(text.c_str(), css().get_font());
        css_w().set_width(css_length(static_cast<float>(width), css_units_px));
    }

    // rows is the height of the content. As the height property it was the height of the border box under
    // box-sizing: border-box, less by the padding than the text box inside, which is rows tall: an empty <textarea>
    // had a scrollbar.
    void el_control::fit_rows_height()
    {
        if(!multi_line() || css().get_box_sizing() != box_sizing_border_box || !from_presentational_hint(_height_)) return;
        const css_length& height = css().get_height();
        if(height.is_predefined() || height.has_percentage()) return;
        const css_margins& pad  = css().get_padding();
        const css_borders& bord = css().get_borders();
        float edges = 0;
        for(const css_length* side : {&pad.top, &pad.bottom})
        {
            if(!side->is_predefined() && !side->has_percentage()) edges += (float) side->calc_percent(0_px);
        }
        for(const css_border* side : {&bord.top, &bord.bottom})
        {
            if(side->style > border_style_hidden) edges += (float) side->width.calc_percent(0_px);
        }
        if(edges > 0) css_w().set_height(css_length((float) height.calc_percent(0_px) + edges, css_units_px));
    }

    void el_control::mark_user_changed(bool on)
    {
        if(m_user_changed == on) return;
        m_user_changed = on;
        if(auto doc = get_document())
        {
            doc->pseudo_class_changed(shared_from_this(), _user_valid_);
            doc->pseudo_class_changed(shared_from_this(), _user_invalid_);
        }
    }

    void el_control::notify(const char* type)
    {
        if(!strcmp(type, "change")) mark_user_changed();
        auto doc = get_document();
        if(doc && doc->container()) doc->container()->on_control_event(shared_from_this(), type);
    }

    bool el_control::on_key(control_key key, bool ctrl, bool shift)
    {
        if(is_checkable())
        {
            return false; // space toggles it in on_char
        }
        if(is_range())
        {
            if(disabled()) return false;
            double min, max, step;
            range_limits(min, max, step);
            double value = std::strtod(m_value.c_str(), nullptr);
            double delta = step > 0 ? step : (max - min) / 100;
            switch(key)
            {
            case key_left:
            case key_down:
                value -= delta;
                break;
            case key_right:
            case key_up:
                value += delta;
                break;
            case key_home:
                value = min;
                break;
            case key_end:
                value = max;
                break;
            default:
                return false;
            }
            if(set_range(value, true)) notify("change");
            return true;
        }
        if(!is_text_field()) return false;
        bool editable = !read_only() && !disabled();
        switch(key)
        {
        case key_left:
            if(has_selection() && !shift)
            {
                size_t start, end;
                selection(start, end);
                move_caret(start, false);
            } else
            {
                move_caret(ctrl ? word_start(m_caret) : prev_char(m_caret), shift);
            }
            break;
        case key_right:
            if(has_selection() && !shift)
            {
                size_t start, end;
                selection(start, end);
                move_caret(end, false);
            } else
            {
                move_caret(ctrl ? word_end(m_caret) : next_char(m_caret), shift);
            }
            break;
        case key_home:
            move_caret(ctrl || !multi_line() ? 0 : line_start(m_caret), shift);
            break;
        case key_end:
            move_caret(ctrl || !multi_line() ? m_value.size() : line_end(m_caret), shift);
            break;
        case key_up:
        case key_down:
            {
                if(!multi_line()) return false;
                position rc;
                if(!offset_rect(m_caret, rc)) return false;
                pixel_t y = key == key_up ? rc.y - rc.height / 2 : rc.y + rc.height + rc.height / 2;
                move_caret(offset_from_point(rc.x, y), shift);
            }
            break;
        case key_backspace:
            {
                if(!editable) return false;
                const edit_history::selection seen{m_caret, m_anchor};
                if(!has_selection())
                {
                    if(m_caret == 0) return true;
                    m_anchor = ctrl ? word_start(m_caret) : prev_char(m_caret);
                }
                replace_selection("", ctrl ? "deleteWordBackward" : "deleteContentBackward", &seen);
            }
            break;
        case key_delete:
            {
                if(!editable) return false;
                const edit_history::selection seen{m_caret, m_anchor};
                if(!has_selection())
                {
                    if(m_caret >= m_value.size()) return true;
                    m_anchor = ctrl ? word_end(m_caret) : next_char(m_caret);
                }
                replace_selection("", ctrl ? "deleteWordForward" : "deleteContentForward", &seen);
            }
            break;
        case key_enter:
            if(multi_line())
            {
                if(editable) replace_selection("\n", "insertLineBreak");
            } else
            {
                auto doc = get_document();
                if(doc) doc->request_submit(form(), nullptr);
            }
            break;
        case key_a:
            if(!ctrl) return false;
            m_anchor = 0;
            m_caret  = m_value.size();
            break;
        case key_c:
        case key_x:
            {
                if(!ctrl) return false;
                if(!has_selection() || is_password()) return true;
                auto doc = get_document();
                if(doc && doc->container()) doc->container()->set_clipboard_text(selected_text());
                if(key == key_x && editable) replace_selection("", "deleteByCut");
            }
            break;
        case key_v:
            {
                if(!ctrl) return false;
                if(!editable) return true;
                auto doc = get_document();
                if(doc && doc->container())
                {
                    std::string text = doc->container()->get_clipboard_text();
                    if(!text.empty()) replace_selection(text, "insertFromPaste");
                }
            }
            break;
        // Ctrl+Z undoes, Ctrl+Y and Ctrl+Shift+Z redo. The key is taken even with nothing to undo, as in Chrome.
        case key_z:
        case key_y:
            if(!ctrl) return false;
            if(editable) undo(key == key_y || shift);
            break;
        default:
            return false;
        }
        return true;
    }

    bool el_control::undo(bool redo)
    {
        if(!is_text_field() || read_only() || disabled()) return false;
        if(!(redo ? can_redo() : can_undo())) return false;
        const char* input_type = redo ? "historyRedo" : "historyUndo";
        if(auto doc = get_document())
        {
            auto keep = shared_from_this();
            if(doc->container() && doc->container()->on_control_before_input(keep, input_type, nullptr)) return true;
        }
        // a beforeinput listener may have set the value, which drops the history
        if(!m_history) return true;
        edit_history::selection sel;
        if(!(redo ? m_history->redo(m_value, sel) : m_history->undo(m_value, sel))) return true;
        m_caret          = sel.caret;
        m_anchor         = sel.anchor;
        m_input_type     = input_type;
        m_input_has_data = false;
        m_input_data.clear();
        value_changed(true);
        notify("selectionchange");
        return true;
    }

    bool el_control::on_char(char32_t ch)
    {
        if(is_checkable())
        {
            if(ch == ' ' && !disabled())
            {
                set_checked(type() == "radio" ? true : !checked(), true);
                return true;
            }
            return false;
        }
        if(!is_text_field() || read_only() || disabled()) return false;
        if(ch < ' ' || ch == 0x7F) return false;
        std::string text;
        append_char(text, ch);
        replace_selection(text);
        return true;
    }

    bool el_control::insert_text(const std::string& text, const char* input_type)
    {
        if(!is_text_field() || read_only() || disabled() || text.empty()) return false;
        replace_selection(text, input_type);
        return true;
    }

    std::shared_ptr<element> el_control::text_box() const
    {
        for(const auto& child : m_children)
        {
            if(child->tag() == __tag_field_text_) return child;
        }
        return nullptr;
    }

    // a password shows a 3-byte dot per character
    static size_t to_display_offset(const el_control* ctl, size_t offset)
    {
        if(!ctl->is_password()) return offset;
        size_t chars = 0;
        for(size_t i = 0; i < offset && i < ctl->value().size(); i++)
        {
            if((static_cast<unsigned char>(ctl->value()[i]) & 0xC0) != 0x80) chars++;
        }
        return chars * 3;
    }

    static size_t from_display_offset(const el_control* ctl, size_t offset)
    {
        if(!ctl->is_password()) return offset;
        size_t chars = offset / 3;
        size_t i     = 0;
        while(chars > 0 && i < ctl->value().size())
        {
            i++;
            while(i < ctl->value().size() && (static_cast<unsigned char>(ctl->value()[i]) & 0xC0) == 0x80) i++;
            chars--;
        }
        return i;
    }

    static pixel_t text_width(const el_control* ctl, const std::string& text)
    {
        if(text.empty()) return 0;
        auto doc = ctl->get_document();
        if(!doc || !doc->container()) return 0;
        return doc->container()->text_width(text.c_str(), ctl->css().get_font());
    }

    struct text_run
    {
        std::string text;
        position    pos;
        bool        laid_out;
    };

    // The text of a field is one text node, laid out in pieces: a word, a space, a tab, a line break. A run is one
    // piece with its place, so a caret, a selection and a click are found on the line the piece is on. The whole node
    // as one run put them all on the first line of a <textarea>.
    static void text_runs(const std::shared_ptr<element>& box, std::vector<text_run>& runs)
    {
        for(const auto& child : box->children())
        {
            if(child->tag() == __tag_placeholder_) continue;
            std::string text;
            child->get_text(text);
            auto  ri    = child->get_render_item();
            auto* first = ri ? ri->as_text() : nullptr;
            if(first && (first->has_piece() || first->is_fragment()))
            {
                struct part
                {
                    size_t   begin, end;
                    position pos;
                };
                std::vector<part> parts;
                for(const auto& weak : child->render_items())
                {
                    auto  item = weak.lock();
                    auto* t    = item ? item->as_text() : nullptr;
                    if(!t || item->skip()) continue;
                    if(const auto* pieces = t->line_pieces())
                    {
                        // a line item: a part per piece, as its own item gave
                        for(const auto& p : *pieces)
                        {
                            const size_t pe = std::min<size_t>(p.end, text.size());
                            if(p.skip || p.begin >= pe) continue;
                            position place = item->placement_of(t->line_piece_pos(p));
                            if(text[p.begin] == '\n' || place.height <= 0_px) continue;
                            parts.push_back({p.begin, pe, place});
                        }
                        continue;
                    }
                    size_t b = t->is_fragment() ? t->m_frag_begin : t->has_piece() ? t->m_piece_begin : 0;
                    size_t e = t->is_fragment() ? t->m_frag_end : t->has_piece() ? t->m_piece_end : text.size();
                    e        = std::min(e, text.size());
                    if(b >= e) continue;
                    // a line break is counted, not placed: the one that ends the text has a box without a height
                    position place = item->get_placement();
                    if(text[b] == '\n' || place.height <= 0_px) continue;
                    parts.push_back({b, e, place});
                }
                std::stable_sort(parts.begin(), parts.end(), [](const part& a, const part& b) { return a.begin < b.begin; });
                size_t at = 0;
                // text between the pieces has no box (it is not laid out yet)
                auto gap = [&](size_t to) {
                    if(to <= at) return;
                    text_run run;
                    run.text     = text.substr(at, to - at);
                    run.laid_out = false;
                    runs.push_back(std::move(run));
                    at = to;
                };
                for(const auto& p : parts)
                {
                    if(p.begin < at) continue;
                    gap(p.begin);
                    text_run run;
                    run.text     = text.substr(p.begin, p.end - p.begin);
                    run.pos      = p.pos;
                    run.laid_out = true;
                    runs.push_back(std::move(run));
                    at = p.end;
                }
                gap(text.size());
                continue;
            }
            text_run run;
            run.text     = std::move(text);
            run.laid_out = ri != nullptr;
            if(ri) run.pos = ri->get_placement();
            runs.push_back(std::move(run));
        }
    }

    bool el_control::offset_rect(size_t offset, position& rc) const
    {
        auto box = text_box();
        if(!box) return false;
        auto box_ri = box->get_render_item();
        if(!box_ri) return false;
        position box_pos = box_ri->get_placement();
        std::vector<text_run> runs;
        text_runs(box, runs);
        size_t off   = to_display_offset(this, offset);
        size_t start = 0;
        const text_run* prev = nullptr; // the last run with a box
        // a line of a multi-line field without text on it: the box is as tall as all the rows
        pixel_t line_h = box->css().line_height().computed_value;
        pixel_t font_h = css().get_font_metrics().height;
        if(line_h <= 0_px) line_h = font_h;
        if(font_h <= 0_px || font_h > line_h) font_h = line_h;
        auto empty_line = [&](pixel_t y) { return position(box_pos.x, y + (line_h - font_h) / 2, 1, font_h); };
        for(size_t i = 0; i < runs.size(); i++)
        {
            const text_run& run = runs[i];
            size_t len          = run.text.size();
            if(off < start + len || (off == start + len && i + 1 == runs.size()))
            {
                // a line break has no box: the line of the caret is counted from the last piece that has one
                size_t breaks = (size_t) std::count(run.text.begin(), run.text.begin() + (off - start), '\n');
                if(run.laid_out && !breaks)
                {
                    pixel_t w = text_width(this, run.text.substr(0, off - start));
                    rc        = position(run.pos.x + w, run.pos.y, 1, run.pos.height);
                    return true;
                }
                if(run.laid_out) prev = &run;
                if(!prev && !multi_line()) break;
                if(!prev) rc = empty_line(box_pos.y + line_h * (float) breaks);
                else if(!breaks) rc = position(prev->pos.right(), prev->pos.y, 1, prev->pos.height);
                else rc = position(box_pos.x, prev->pos.y + line_h * (float) breaks, 1, prev->pos.height);
                return true;
            }
            start += len;
            if(run.laid_out) prev = &run;
        }
        if(multi_line())
        {
            // an empty field, or one that shows its placeholder: the first line, not the middle of the box
            rc = empty_line(box_pos.y);
            return true;
        }
        // an empty field: the inline box has no place of its own, the placeholder (or its no-break space) has one
        for(const auto& child : box->children())
        {
            if(child->tag() != __tag_placeholder_) continue;
            for(const auto& text : child->children())
            {
                for(const auto& weak : text->render_items())
                {
                    auto item = weak.lock();
                    if(!item || item->skip()) continue;
                    position place = item->get_placement();
                    if(place.height <= 0_px) continue;
                    rc = position(place.x, place.y, 1, place.height);
                    // the caret of a centered or right-aligned field is where typed text would start, not the placeholder
                    auto ri = const_cast<el_control*>(this)->get_render_item();
                    const auto align = css().get_text_align();
                    if(ri && (align == text_align_center || align == text_align_right))
                    {
                        position content = ri->get_placement();
                        rc.x = align == text_align_center ? content.x + content.width / 2 : content.right() - 1;
                    }
                    return true;
                }
            }
        }
        pixel_t h = css().get_font_metrics().height;
        if(h <= 0_px || h > box_pos.height) h = box_pos.height;
        rc = position(box_pos.x, box_pos.y + (box_pos.height - h) / 2, 1, h);
        return true;
    }

    size_t el_control::offset_from_point(pixel_t x, pixel_t y) const
    {
        auto box = text_box();
        if(!box) return 0;
        std::vector<text_run> runs;
        text_runs(box, runs);
        size_t start = 0, best_start = 0;
        const text_run* best = nullptr;
        pixel_t best_dy = 0, best_dx = 0;
        if(auto box_ri = multi_line() ? box->get_render_item() : nullptr)
        {
            // a click on a line without text: no piece is there to take it, the place is after the break before it
            pixel_t line_h = box->css().line_height().computed_value;
            if(line_h <= 0_px) line_h = css().get_font_metrics().height;
            const pixel_t   top  = box_ri->get_placement().y;
            const text_run* prev = nullptr;
            size_t          at   = 0;
            for(size_t i = 0; i < runs.size() && line_h > 0_px; i++)
            {
                const text_run& run = runs[i];
                if(run.laid_out) prev = &run;
                else
                {
                    const pixel_t base = prev ? prev->pos.y : top;
                    if(!prev && !run.text.empty() && run.text[0] == '\n' && y < top + line_h) return 0;
                    size_t breaks = 0;
                    for(size_t j = 0; j < run.text.size(); j++)
                    {
                        if(run.text[j] != '\n') continue;
                        breaks++;
                        const bool    empty = j + 1 < run.text.size() ? run.text[j + 1] == '\n' : i + 1 == runs.size();
                        const pixel_t line  = base + line_h * (float) breaks;
                        if(empty && y >= line && (y < line + line_h || (i + 1 == runs.size() && j + 1 == run.text.size())))
                            return from_display_offset(this, at + j + 1);
                    }
                }
                at += run.text.size();
            }
        }
        for(const auto& run : runs)
        {
            if(run.laid_out && run.text != "\n")
            {
                pixel_t dy = y < run.pos.y ? run.pos.y - y : (y >= run.pos.bottom() ? y - run.pos.bottom() + 1 : 0_px);
                pixel_t dx = x < run.pos.x ? run.pos.x - x : (x > run.pos.right() ? x - run.pos.right() : 0_px);
                if(!best || dy < best_dy || (dy == best_dy && dx < best_dx))
                {
                    best       = &run;
                    best_dy    = dy;
                    best_dx    = dx;
                    best_start = start;
                }
            }
            start += run.text.size();
        }
        if(!best) return 0;
        size_t  off  = 0;
        pixel_t prev = 0;
        const std::string& t = best->text;
        while(off < t.size())
        {
            size_t next = off + 1;
            while(next < t.size() && (static_cast<unsigned char>(t[next]) & 0xC0) == 0x80) next++;
            pixel_t w = text_width(this, t.substr(0, next));
            if(x < best->pos.x + (prev + w) / 2) break;
            prev = w;
            off  = next;
        }
        return from_display_offset(this, best_start + off);
    }

    bool el_control::caret_rect(position& rc) const
    {
        if(!is_text_field()) return false;
        return offset_rect(m_caret, rc);
    }

    bool el_control::selected_text_bytes(size_t& start, size_t& end) const
    {
        if(!is_text_field() || !has_selection()) return false;
        size_t a, b;
        selection(a, b);
        start = to_display_offset(this, a);
        end   = to_display_offset(this, b);
        return start < end;
    }

    void el_control::selection_rects(position::vector& rects) const
    {
        rects.clear();
        if(!has_selection()) return;
        size_t start, end;
        selection(start, end);
        auto box = text_box();
        if(!box) return;
        std::vector<text_run> runs;
        text_runs(box, runs);
        size_t sel_start = to_display_offset(this, start), sel_end = to_display_offset(this, end);
        size_t off = 0;
        for(const auto& run : runs)
        {
            size_t len = run.text.size();
            if(run.laid_out && run.text != "\n" && off < sel_end && off + len > sel_start)
            {
                size_t  from = std::max(off, sel_start) - off, to = std::min(off + len, sel_end) - off;
                pixel_t x1 = text_width(this, run.text.substr(0, from));
                pixel_t x2 = text_width(this, run.text.substr(0, to));
                position rc(run.pos.x + x1, run.pos.y, x2 - x1, run.pos.height);
                if(!rects.empty() && rects.back().y == rc.y && rects.back().height == rc.height &&
                   rects.back().right() >= rc.x - 1)
                {
                    rects.back().width = rc.right() - rects.back().x;
                } else
                {
                    rects.push_back(rc);
                }
            }
            off += len;
        }
    }

    bool el_control::padding_box(position& rc) const
    {
        auto ri = const_cast<el_control*>(this)->get_render_item();
        if(!ri) return false;
        position    p   = ri->get_placement();
        const auto& pad = ri->get_paddings();
        rc = position(p.x - pad.left, p.y - pad.top, p.width + pad.width(), p.height + pad.height());
        return true;
    }

    void el_control::set_caret_from_point(pixel_t x, pixel_t y, bool extend)
    {
        if(!is_text_field()) return;
        move_caret(offset_from_point(x, y), extend);
    }

    bool el_control::scroll_to_caret()
    {
        if(!is_text_field()) return false;
        if(multi_line())
        {
            auto doc = get_document();
            if(!doc) return false;
            doc->ensure_layout();
            auto     ri = get_render_item();
            position rc;
            if(!ri || !ri->get_scroll_view() || !offset_rect(m_caret, rc)) return false;
            position content = ri->get_placement();
            pixel_t  dy      = 0_px;
            if(rc.y < content.y) dy = rc.y - content.y;
            else if(rc.bottom() > content.bottom()) dy = rc.bottom() - content.bottom();
            return dy != 0_px && ri->v_scroll(dy) != 0_px;
        }
        auto doc = get_document();
        if(!doc) return false;
        doc->ensure_layout();
        auto ri = get_render_item();
        auto box = text_box();
        if(!ri || !box) return false;
        auto box_ri = box->get_render_item();
        if(!box_ri) return false;
        position content = ri->get_placement();
        position rc;
        if(!offset_rect(m_caret, rc)) return false;
        pixel_t scroll = m_scroll;
        if(rc.x < content.x)
        {
            scroll -= content.x - rc.x;
        } else if(rc.x + 1 > content.right())
        {
            scroll += rc.x + 1 - content.right();
        }
        pixel_t text_w = box_ri->get_placement().width;
        if(scroll > 0_px && text_w - scroll < content.width) scroll = std::max(pixel_t(0), text_w - content.width);
        if(scroll < 0_px) scroll = 0_px;
        if(scroll == m_scroll) return false;
        m_scroll = scroll;
        if(auto tag = std::dynamic_pointer_cast<html_tag>(box))
        {
            tag->update_presentational_hint(_margin_left_, "-" + std::to_string((float) m_scroll) + "px");
            doc->refresh_style(box, true);
        }
        return true;
    }

    // a radio group is the same name and the same form owner
    static elements_list checked_group_radios(const el_control* ctl)
    {
        elements_list ret;
        const char*   name = ctl->get_attr("name");
        auto          doc  = ctl->get_document();
        if(ctl->type() != "radio" || !name || !doc || !doc->root()) return ret;
        auto owner = ctl->form();
        for(const auto& el : doc->root()->select_all("input[type=radio]"))
        {
            if(el.get() == ctl || !el->get_attr("checked")) continue;
            const char* other = el->get_attr("name");
            if(!other || strcmp(name, other) != 0) continue;
            auto radio = std::dynamic_pointer_cast<el_control>(el);
            if(radio && radio->form() == owner) ret.push_back(el);
        }
        return ret;
    }

    void el_control::keep_default()
    {
        if(m_default_kept) return;
        if(is_checkable())
        {
            m_default_checked = checked();
        } else if(is_select())
        {
            for(const auto& option : options())
            {
                if(option->get_attr("selected")) m_default_selected.push_back(option);
            }
        } else
        {
            return;
        }
        m_default_kept = true;
    }

    int el_control::default_state(const element* option) const
    {
        if(!m_default_kept) return -1;
        if(!option) return m_default_checked ? 1 : 0;
        for(const auto& kept : m_default_selected)
        {
            if(kept.lock().get() == option) return 1;
        }
        return 0;
    }

    bool el_control::set_default_state(bool on, const std::shared_ptr<element>& option)
    {
        if(!m_default_kept) return false;
        if(!option)
        {
            m_default_checked = on;
            return true;
        }
        std::erase_if(m_default_selected, [&](const std::weak_ptr<element>& kept) {
                                                    auto el = kept.lock();
                                                    return !el || el == option;
                                                });
        if(on) m_default_selected.push_back(option);
        return true;
    }

    void el_control::set_checked(bool checked, bool notify_scripts)
    {
        auto doc = get_document();
        keep_default();
        if(checked)
        {
            for(const auto& el : checked_group_radios(this))
            {
                if(auto radio = dynamic_cast<el_control*>(el.get())) radio->keep_default();
                el->remove_attr("checked");
                if(doc) doc->attribute_changed(el, "checked", "", "");
            }
            if(get_attr("checked")) return;
            set_attr("checked", "");
        } else
        {
            if(!get_attr("checked")) return;
            remove_attr("checked");
        }
        if(doc) doc->attribute_changed(shared_from_this(), "checked", "", "");
        if(notify_scripts)
        {
            notify("input");
            notify("change");
        }
    }

    el_control::activation el_control::begin_activation()
    {
        activation state;
        state.was_checked = checked();
        auto others       = checked_group_radios(this);
        if(!others.empty()) state.was_radio = others.back();
        set_checked(type() == "radio" ? true : !state.was_checked, false);
        return state;
    }

    void el_control::end_activation(const activation& state, bool cancelled)
    {
        if(cancelled)
        {
            set_checked(state.was_checked, false);
            if(auto radio = dynamic_cast<el_control*>(state.was_radio.get())) radio->set_checked(true, false);
            return;
        }
        if(checked() != state.was_checked)
        {
            notify("input");
            notify("change");
        }
    }

    elements_list el_control::options() const
    {
        elements_list ret;
        if(!is_select()) return ret;
        for(const auto& child : m_children)
        {
            if(child->tag() == _option_)
            {
                ret.push_back(child);
            } else if(child->tag() == _optgroup_)
            {
                for(const auto& sub : child->children())
                {
                    if(sub->tag() == _option_) ret.push_back(sub);
                }
            }
        }
        return ret;
    }

    // a single select shows its last selected option (the parser keeps only the last one in Chrome), or with none
    // the first that is not disabled; a multiple select reports its first
    int el_control::selected_index() const
    {
        const bool multiple = get_attr("multiple") != nullptr;
        int        index = 0, found = -1, enabled = -1;
        for(const auto& option : options())
        {
            if(option->get_attr("selected"))
            {
                found = index;
                if(multiple) return index;
            }
            if(enabled < 0 && !option->get_attr("disabled")) enabled = index;
            index++;
        }
        if(found >= 0 || multiple) return found;
        return enabled;
    }

    std::string el_control::option_label(const std::shared_ptr<element>& option)
    {
        if(const char* label = option->get_attr("label"))
        {
            if(*label) return label;
        }
        std::string text;
        option->get_text(text);
        trim(text);
        std::string out;
        bool        space = false;
        for(char c : text)
        {
            if(c == ' ' || c == '\t' || c == '\n' || c == '\r')
            {
                space = true;
            } else
            {
                if(space && !out.empty()) out += ' ';
                space = false;
                out += c;
            }
        }
        return out;
    }

    void el_control::select_option(int index, bool notify_scripts)
    {
        auto doc  = get_document();
        keep_default();
        int  i    = 0;
        bool same = false;
        for(const auto& option : options())
        {
            bool selected = i == index;
            bool was      = option->get_attr("selected") != nullptr;
            if(selected && was) same = true;
            if(selected != was)
            {
                if(selected) option->set_attr("selected", "");
                else option->remove_attr("selected");
                if(doc) doc->attribute_changed(option, "selected", "", "");
            }
            i++;
        }
        rebuild_text();
        if(notify_scripts && !same)
        {
            notify("input");
            notify("change");
        }
    }

    void el_control::rebuild_text()
    {
        auto doc = get_document();
        if(!doc || m_rebuilding) return;
        struct guard
        {
            bool& flag;
            guard(bool& f) : flag(f) { flag = true; }
            ~guard() { flag = false; }
        } busy(m_rebuilding);
        elements_list internal;
        for(const auto& child : m_children)
        {
            if(child->tag() == __tag_field_text_ || child->tag() == __tag_placeholder_ ||
               child->tag() == __tag_select_arrow_)
            {
                internal.push_back(child);
            }
        }
        for(const auto& child : internal)
        {
            removeChild(child);
        }
        doc->add_field_text(shared_from_this());
        if(!doc->is_finalized()) return;
        for(const auto& child : m_children)
        {
            if(child->tag() == __tag_field_text_ || child->tag() == __tag_placeholder_ ||
               child->tag() == __tag_select_arrow_)
            {
                if(!child->initialized())
                {
                    // Internal elements' hints survive a style reset only if saved.
                    if(auto tag = std::dynamic_pointer_cast<html_tag>(child)) tag->save_presentational_hints();
                    doc->restyle(child);
                }
            }
        }
        // ::placeholder rules match through the field's own styles
        if(find_placeholder()) doc->restyle(shared_from_this());
        if(m_scroll != 0_px)
        {
            if(auto tag = std::dynamic_pointer_cast<html_tag>(text_box()))
            {
                tag->update_presentational_hint(_margin_left_, "-" + std::to_string((float) m_scroll) + "px");
                doc->refresh_style(tag, true);
            }
        }
        doc->children_changed(shared_from_this());
    }

    bool el_control::attribute_changed(const std::string& name)
    {
        bool value = name == "value" && m_tag == _input_ && !m_value_dirty;
        if(value)
        {
            m_value = get_attr("value", "");
            m_caret = m_anchor = m_value.size();
        }
        if(is_range() && (value || name == "min" || name == "max" || name == "step"))
        {
            sanitize_range();
            update_thumb();
            return false;
        }
        if(name == "type") sanitize_range();
        if(!value && name != "type" && name != "placeholder" && name != "rows") return false;
        if(initialized())
        {
            rebuild_text();
            return true;
        }
        // parser-made internal elements are set up when the document is finalized
        auto doc = get_document();
        if(doc && !doc->is_finalized())
        {
            for(const auto& child : m_children)
            {
                if(child->tag() == __tag_field_text_)
                {
                    rebuild_text();
                    break;
                }
            }
        }
        return false;
    }

    void el_control::set_default_value(const std::string& value)
    {
        m_default = value;
        normalize_newlines(m_default);
        // A leading newline in the content isn't part of the value.
        if(!m_default.empty() && m_default[0] == '\n') m_default.erase(0, 1);
        if(!m_value_dirty)
        {
            m_value = m_default;
            m_caret = m_anchor = m_value.size();
        }
    }

    void el_control::reset()
    {
        m_value_dirty = false;
        mark_user_changed(false);
        auto doc = get_document();
        auto put = [&](const element::ptr& el, const char* name, bool on) {
            if((el->get_attr(name) != nullptr) == on) return;
            if(on) el->set_attr(name, "");
            else el->remove_attr(name);
            if(doc) doc->attribute_changed(el, name, "", "");
        };
        if(is_checkable())
        {
            // checkedness lives in the attribute: it goes back to what the attribute was before the first change
            if(m_default_kept) put(shared_from_this(), "checked", m_default_checked);
            m_default_kept = false;
            return;
        }
        if(is_select())
        {
            if(m_default_kept)
            {
                for(const auto& option : options()) put(option, "selected", default_state(option.get()) == 1);
            }
            m_default_kept = false;
            m_default_selected.clear();
            if(initialized()) rebuild_text();
            return;
        }
        if(m_tag == _input_)
        {
            m_value = get_attr("value", "");
        } else if(m_tag == _textarea_)
        {
            m_value = m_default;
        }
        sanitize_range();
        if(is_range()) update_thumb();
        m_caret = m_anchor = m_value.size();
        m_scroll           = 0;
        clear_history();
        if(initialized()) rebuild_text();
    }

    void el_control::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri)
    {
        html_tag::draw(hdc, x, y, clip, ri);
        if(is_range() && css().get_appearance() != appearance_none && !get_document()->text_mask_mode())
        {
            auto*    container = get_document()->container();
            position box       = ri->pos();
            box.x += x;
            box.y += y;
            web_color accent = css().get_accent_color();
            if(accent.alpha == 0) accent = web_color(0x00, 0x75, 0xff);
            if(disabled()) accent = web_color(0xc0, 0xc0, 0xc0);
            auto fill = [&](const position& rc, pixel_t radius, const web_color& color) {
                background_layer layer;
                layer.border_box = layer.clip_box = layer.origin_box = rc;
                layer.border_radius.top_left_x = layer.border_radius.top_left_y = layer.border_radius.top_right_x =
                    layer.border_radius.top_right_y = layer.border_radius.bottom_left_x = layer.border_radius.bottom_left_y =
                        layer.border_radius.bottom_right_x = layer.border_radius.bottom_right_y = radius;
                container->draw_solid_fill(hdc, layer, color);
            };
            pixel_t  thumb = 16_px, track = 8_px;
            pixel_t  mid   = box.y + box.height / 2_px;
            pixel_t  left  = box.x + (box.width - thumb) * (float) range_fraction();
            fill(position(box.x, mid - track / 2_px, box.width, track), track / 2_px, web_color(0xef, 0xef, 0xef));
            fill(position(box.x, mid - track / 2_px, left - box.x + thumb / 2_px, track), track / 2_px, accent);
            fill(position(left, mid - thumb / 2_px, thumb, thumb), thumb / 2_px, accent);
            return;
        }
        if(!is_checkable() || !checked() || css().get_appearance() == appearance_none) return;
        if(get_document()->text_mask_mode()) return;
        auto*    container = get_document()->container();
        position box       = ri->pos();
        box.x += x;
        box.y += y;
        web_color white(0xff, 0xff, 0xff);
        if(type() == "radio")
        {
            pixel_t  d = std::max(1_px, std::min(box.width, box.height) * 5.0f / 11.0f);
            position dot(box.x + (box.width - d) / 2_px, box.y + (box.height - d) / 2_px, d, d);
            background_layer layer;
            layer.border_box = layer.clip_box = layer.origin_box = dot;
            layer.border_radius.top_left_x = layer.border_radius.top_left_y = layer.border_radius.top_right_x =
                layer.border_radius.top_right_y = layer.border_radius.bottom_left_x = layer.border_radius.bottom_left_y =
                    layer.border_radius.bottom_right_x = layer.border_radius.bottom_right_y = d / 2_px;
            container->draw_solid_fill(hdc, layer, white);
            return;
        }
        // checkmark: right and bottom borders of a 3x7 box rotated 45 degrees
        float    k  = (float) std::min(box.width, box.height) / 11.0f;
        position mark(box.x + (box.width - pixel_t(5 * k)) / 2_px, box.y, pixel_t(5 * k), pixel_t(9 * k));
        borders  b;
        b.right.width = b.bottom.width = pixel_t(2 * k);
        b.right.style = b.bottom.style = border_style_solid;
        b.right.color = b.bottom.color = white;
        float cx = (float) (mark.x + mark.width / 2_px), cy = (float) (mark.y + mark.height / 2_px);
        transform_matrix t = transform_matrix::translate(cx, cy) * transform_matrix::rotate(3.14159265358979 / 4) *
                             transform_matrix::translate(-cx, -cy);
        container->push_layer(hdc, 1.0f, &t, false);
        container->draw_borders(hdc, b, mark, false);
        container->pop_layer(hdc);
    }

    void el_control::compute_styles(bool recursive)
    {
        html_tag::compute_styles(recursive);
        fit_field_width();
        fit_rows_height();
        if(is_text_field() && css().get_overflow() == overflow_visible) css_w().clip_text_field(m_tag == _textarea_);
        // appearance: auto ignores author background, border and padding
        if(is_checkable() && css().get_appearance() != appearance_none)
        {
            bool      on     = checked();
            bool      off    = disabled();
            web_color accent = css().get_accent_color();
            if(accent.alpha == 0) accent = web_color(0x00, 0x75, 0xff);
            web_color edge = off ? (on ? web_color(0xa0, 0xc4, 0xff) : web_color(0xc0, 0xc0, 0xc0)) : (on ? accent : web_color(0x76, 0x76, 0x76));
            web_color fill = off ? (on ? web_color(0xa0, 0xc4, 0xff) : web_color(0xf5, 0xf5, 0xf5)) : (on ? accent : web_color(0xff, 0xff, 0xff));
            css_borders borders = css().get_borders();
            for(css_border* side : {&borders.left, &borders.top, &borders.right, &borders.bottom})
            {
                side->width = css_length(1, css_units_px);
                side->style = border_style_solid;
                side->color = edge;
            }
            css_length radius = type() == "radio" ? css_length(50, css_units_percentage) : css_length(2, css_units_px);
            borders.radius.top_left_x = borders.radius.top_left_y = radius;
            borders.radius.top_right_x = borders.radius.top_right_y = radius;
            borders.radius.bottom_right_x = borders.radius.bottom_right_y = radius;
            borders.radius.bottom_left_x = borders.radius.bottom_left_y = radius;
            css_w().set_borders(borders);
            background bg = css().get_bg();
            bg.m_color = fill;
            bg.m_image.clear();
            css_w().set_bg(bg);
            css_margins padding;
            padding.left = padding.right = padding.top = padding.bottom = css_length(0, css_units_px);
            css_w().set_padding(padding);
        }
        if(is_select())
        {
            bool none = css().get_appearance() == appearance_none;
            for(const auto& child : m_children)
            {
                if(child->tag() == __tag_select_arrow_)
                {
                    if((child->css().get_display() == display_none) != none)
                    {
                        if(auto tag = std::dynamic_pointer_cast<html_tag>(child))
                        {
                            tag->update_presentational_hint(_display_, none ? "none" : "inline-block");
                            tag->refresh_styles();
                            tag->compute_styles();
                        }
                    }
                }
            }
        }
    }

    void el_control::on_click()
    {
        if(disabled()) return;
        auto doc = get_document();
        if(is_checkable())
        {
            set_checked(type() == "radio" ? true : !checked(), true);
        } else if(is_select())
        {
            if(doc && doc->container()) doc->container()->show_select_popup(shared_from_this());
        } else if(m_tag == _input_)
        {
            std::string t = type();
            if(t == "submit" || t == "image")
            {
                if(doc) doc->request_submit(form(), shared_from_this());
            } else if(t == "reset")
            {
                if(doc) doc->reset_form(form());
            }
        }
        // no bubbling, so a surrounding <label> can't activate it again
    }
} // namespace yurba::html
