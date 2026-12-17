// document mouse and scroll input: hover, scroll snapping, scrollbars, resize grips, modal dialogs, buttons.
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
#include "document_internal.h"

namespace yurba::html
{
    bool document::on_mouse_over(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                 const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render)
        {
            return false;
        }

        element::ptr over_el = m_root_render->get_element_by_point(x, y, client_x, client_y, nullptr);

        bool state_was_changed = false;

        if(over_el != m_over_element)
        {
            if(m_over_element)
            {
                if(m_over_element->on_mouse_leave())
                {
                    m_container->on_mouse_event(m_over_element, mouse_event_leave);
                    state_was_changed = true;
                }
            }
            m_over_element = over_el;
        }

        if(m_over_element)
        {
            if(m_over_element->on_mouse_over())
            {
                state_was_changed = true;
            }
        }

        bool selection_changed = false;
        if(auto range = m_range_drag.lock())
        {
            if(as_control(range)->range_from_point(x))
            {
                selection_changed = true;
                redraw_slider(range, redraw_box);
            }
        }
        if(auto ctl = as_control(m_focused))
        {
            if(ctl->selecting())
            {
                position before = caret_box();
                ctl->set_caret_from_point(x, y, true);
                ctl->scroll_to_caret();
                if(!before.empty()) redraw_box(before);
                selection_changed = true;
            }
        }
        if(m_text_selecting && m_selection.start_el)
        {
            element::ptr el;
            size_t       offset;
            if(text_position_at(x, y, el, offset, editing() ? m_focused : nullptr) && (el != m_selection.end_el || offset != m_selection.end))
            {
                position caret   = caret_box();
                if(!caret.empty()) redraw_box(caret);
                text_range range = m_selection;
                range.end_el     = el;
                range.end        = offset;
                set_selection(range, redraw_box);
                selection_changed = true;
            }
        }
        if(state_was_changed)
        {
            m_container->on_mouse_event(m_over_element, mouse_event_enter);
            bool changed = update_changed_styles(redraw_box) || selection_changed;
            // after the styles: a :hover rule may set the cursor
            show_cursor(x, y);
            return changed;
        }
        show_cursor(x, y);
        return selection_changed;
    }

    void document::show_cursor(pixel_t x, pixel_t y)
    {
        std::string cursor;
        if(m_over_element) cursor = m_over_element->css().get_cursor();
        if(m_sb_hover_part == render_item::sb_resizer && !m_sb_hover.expired())
        {
            auto ri   = m_sb_hover.lock();
            int  axes = ri->resizer_axes();
            cursor    = axes == 1 ? "ew-resize" : axes == 2 ? "ns-resize"
                        : ri->css().get_direction() == direction_rtl ? "nesw-resize" : "nwse-resize";
        }
        else if(m_sb_hover_part != 0 && !m_sb_hover.expired()) cursor = "default";
        else if((cursor.empty() || cursor == "auto") && m_over_element && !as_control(m_over_element) &&
                (is_text_at(m_over_element, x, y) || editing_host(m_over_element))) cursor = "text";
        m_container->set_cursor(cursor.c_str());
    }

    // proximity snaps only within a third of the box
    pixel_t document::snap_scroll(const std::shared_ptr<element>& el, bool vertical) const
    {
        if(!el)
        {
            return 0_px;
        }
        auto box = el->get_render_item();
        if(!box)
        {
            return 0_px;
        }
        const int  type = box->css().get_scroll_snap_type();
        const int  axis = vertical ? scroll_snap_y : scroll_snap_x;
        const auto sv   = box->get_scroll_view();
        if(!(type & axis) || !sv)
        {
            return 0_px;
        }
        const bool  mandatory = (type & scroll_snap_mandatory) != 0;
        const int   shift     = vertical ? 0 : 2; // block align in bits 0-1, inline align in bits 2-3
        const float viewport  = vertical ? sv->get_viewport().height.value() : sv->get_viewport().width.value();
        const float max_scroll = vertical ? sv->get_max_v_scroll().value() : sv->get_max_h_scroll().value();
        const float current   = vertical ? box->get_scroll_top().value() : box->get_scroll_left().value();
        const position origin = box->get_placement();
        const float    origin_pos = vertical ? origin.y.value() : origin.x.value();

        std::vector<float> targets;
        std::function<void(render_item&)> collect = [&](render_item& ri) {
            for(const auto& child : ri.children())
            {
                const int align = (child->css().get_scroll_snap_align() >> shift) & 3;
                if(align != 0)
                {
                    // unscrolled scroll coordinates
                    const position area   = child->get_placement();
                    const margins  pad    = child->get_paddings();
                    const margins  bor    = child->get_borders();
                    const float    start  = vertical ? area.y.value() - pad.top.value() - bor.top.value() - origin_pos + current
                                                     : area.x.value() - pad.left.value() - bor.left.value() - origin_pos + current;
                    const float    length = vertical ? (area.height + pad.top + pad.bottom + bor.top + bor.bottom).value()
                                                     : (area.width + pad.left + pad.right + bor.left + bor.right).value();
                    float target = start;
                    if(align == 2) // end
                    {
                        target = start + length - viewport;
                    } else if(align == 3) // center
                    {
                        target = start + length / 2 - viewport / 2;
                    }
                    targets.push_back(std::clamp(target, 0.0f, max_scroll));
                }
                collect(*child);
            }
        };
        collect(*box);
        if(targets.empty())
        {
            return 0_px;
        }

        float best = targets[0];
        for(float t : targets)
        {
            if(std::abs(t - current) < std::abs(best - current))
            {
                best = t;
            }
        }
        if(!mandatory && std::abs(best - current) > viewport / 3)
        {
            return 0_px;
        }
        const pixel_t delta = pixel_t(best - current);
        if(delta == 0_px)
        {
            return 0_px;
        }
        return vertical ? box->v_scroll(delta) : box->h_scroll(delta);
    }

    void document::elements_in_area(const position& area, const std::function<void(const std::shared_ptr<element>&)>& cb)
    {
        if(!m_root_render) return;
        cb(m_root_render->src_el());
        m_root_render->visit_area(area, [&](const std::shared_ptr<render_item>& ri) { cb(ri->src_el()); });
    }

    pixel_t document::snap_viewport_top(pixel_t top, pixel_t viewport, pixel_t max_top) const
    {
        if(!m_root || !m_root_render)
        {
            return top;
        }
        const int type = m_root->css().get_scroll_snap_type();
        if(!(type & scroll_snap_y))
        {
            return top;
        }
        const bool mandatory = (type & scroll_snap_mandatory) != 0;
        const float view = viewport.value();
        const float current = top.value();

        std::vector<float> targets;
        std::function<void(render_item&)> collect = [&](render_item& ri) {
            for(const auto& child : ri.children())
            {
                const int align = child->css().get_scroll_snap_align() & 3;
                if(align != 0)
                {
                    const position area = child->get_placement();
                    const margins  pad  = child->get_paddings();
                    const margins  bor  = child->get_borders();
                    const float    start = area.y.value() - pad.top.value() - bor.top.value();
                    const float    length = (area.height + pad.top + pad.bottom + bor.top + bor.bottom).value();
                    float          target = start;
                    if(align == 2)
                    {
                        target = start + length - view;
                    } else if(align == 3)
                    {
                        target = start + length / 2 - view / 2;
                    }
                    targets.push_back(std::clamp(target, 0.0f, max_top.value()));
                }
                collect(*child);
            }
        };
        collect(*m_root_render);
        if(targets.empty())
        {
            return top;
        }

        float best = targets[0];
        for(float t : targets)
        {
            if(std::abs(t - current) < std::abs(best - current))
            {
                best = t;
            }
        }
        if(!mandatory && std::abs(best - current) > view / 3)
        {
            return top;
        }
        return pixel_t(best);
    }

    std::vector<scroll_values> document::on_scroll(pixel_t dx, pixel_t dy, pixel_t x, pixel_t y, pixel_t client_x,
                                                   pixel_t client_y) const
    {
        if((dy == 0_px && dx == 0_px) || !m_root_render)
        {
            return {};
        }

        element::ptr vscroll_el;
        element::ptr hscroll_el;

        if(dy != 0_px)
        {
            vscroll_el = m_root_render->get_element_by_point(
                x, y, client_x, client_y,
                [dy](const std::shared_ptr<render_item>& el) -> bool { return el->is_v_scrollable(dy); });
        }

        if(dx != 0_px)
        {
            hscroll_el = m_root_render->get_element_by_point(
                x, y, client_x, client_y,
                [dx](const std::shared_ptr<render_item>& el) -> bool { return el->is_h_scrollable(dx); });
        }

        if(!vscroll_el && !hscroll_el)
        {
            return {};
        }

        // content scrolls under the padding too
        auto padding_box = [](const element::ptr& el) {
            position box = el->get_placement();
            auto ri = el->get_render_item();
            if(!ri) return box;
            const auto& pad = ri->get_paddings();
            const auto& bdr = ri->get_borders();
            box.x -= pad.left + bdr.left;
            box.y -= pad.top + bdr.top;
            box.width += pad.width() + bdr.width();
            box.height += pad.height() + bdr.height();
            return box;
        };

        if(vscroll_el) note_user_scroll(vscroll_el);
        if(hscroll_el) note_user_scroll(hscroll_el);
        if(vscroll_el == hscroll_el)
        {
            scroll_values sv;
            sv.dx         = hscroll_el->h_scroll(dx) + snap_scroll(hscroll_el, false);
            sv.dy         = vscroll_el->v_scroll(dy) + snap_scroll(vscroll_el, true);
            sv.scroll_box = padding_box(hscroll_el);
            return {sv};
        }

        std::vector<scroll_values> ret;
        ret.reserve(2);

        if(vscroll_el)
        {
            scroll_values sv;
            sv.dy         = vscroll_el->v_scroll(dy) + snap_scroll(vscroll_el, true);
            sv.scroll_box = padding_box(vscroll_el);
            ret.push_back(sv);
        }

        if(hscroll_el)
        {
            scroll_values sv;
            sv.dx         = hscroll_el->h_scroll(dx) + snap_scroll(hscroll_el, false);
            sv.scroll_box = padding_box(hscroll_el);
            ret.push_back(sv);
        }

        return ret;
    }

    static position scrollbar_border_box(const std::shared_ptr<render_item>& ri)
    {
        position b = ri->get_placement();
        b += ri->get_paddings();
        b += ri->get_borders();
        return b;
    }

    std::shared_ptr<render_item> document::scrollbar_box_at(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                                            int& part) const
    {
        part = render_item::sb_none;
        if(!m_has_scrollbars || !m_root_render) return nullptr;
        // The walk below accepts only a box whose scrollbar_part_at(x, y) finds a part. Asked of every listed box
        // first, it tells when none can be found, which is nearly every mouse move; the walk then decides which of
        // the boxes found here is on top.
        if(!m_scrollbar_boxes_incomplete)
        {
            bool on_one = false;
            std::erase_if(m_scrollbar_boxes, [&](const std::weak_ptr<render_item>& w) {
                auto ri = w.lock();
                if(!ri) return true;
                if(!on_one && (ri->has_scrollbars() || ri->has_resizer()) && ri->scrollbar_part_at(x, y) != render_item::sb_none)
                    on_one = true;
                return false;
            });
            if(!on_one) return nullptr;
        }
        std::shared_ptr<render_item> found;
        m_root_render->get_element_by_point(x, y, client_x, client_y, [&](const std::shared_ptr<render_item>& ri) -> bool {
            if(found || (!ri->has_scrollbars() && !ri->has_resizer())) return false;
            int p = ri->scrollbar_part_at(x, y);
            if(p == render_item::sb_none) return false;
            found = ri;
            part  = p;
            return true;
        });
        return found;
    }

    void document::modal_changed(const std::shared_ptr<element>& dialog, bool open)
    {
        std::erase_if(m_modals, [&](const std::weak_ptr<element>& w) {
                                          auto el = w.lock();
                                          return !el || el == dialog;
                                      });
        if(open && dialog) m_modals.push_back(dialog);
    }

    bool document::blocked_by_modal(const element* el) const
    {
        if(m_modals.empty()) return false;
        element::ptr top;
        for(auto it = m_modals.rbegin(); it != m_modals.rend() && !top; ++it)
        {
            auto dialog = it->lock();
            // a dialog taken out of the document blocks nothing
            if(dialog && dialog->get_render_item()) top = dialog;
        }
        if(!top) return false;
        for(const element* e = el; e; e = e->parent().get())
        {
            if(e == top.get() || e->tag() == __tag_backdrop_) return false;
        }
        return true;
    }

    void document::blur_removed(bool silent)
    {
        element::ptr old = m_focused;
        if(old && leave_focus(nullptr, silent) && !silent) m_container->on_focus_changed(old, nullptr);
    }

    bool document::leave_focus(const std::shared_ptr<element>& next, bool silent)
    {
        element::ptr old     = m_focused;
        m_focused            = nullptr;
        m_focus_check_posted = false;
        old->set_pseudo_class(_focus_, false);
        old->set_pseudo_class(_focus_visible_, false);
        for(auto cur = old; cur; cur = cur->parent()) cur->set_pseudo_class(_focus_within_, false);
        auto ctl = as_control(old);
        if(ctl) ctl->end_selecting();
        if(silent) return true;
        if(ctl && ctl->is_text_field())
        {
            // the user edited it (:user-invalid), even back to what it was
            if(ctl->value_dirty()) ctl->mark_user_changed();
            // change only when the value differs from the one at the focus (or at Enter's change)
            if(ctl->take_change()) m_container->on_control_event(old, "change");
        }
        m_container->on_focus_leaving(old, next);
        return !m_focused;
    }

    void document::focus_removed(const std::shared_ptr<element>& parent)
    {
        if(!m_focused) return;
        element::ptr top = m_focused;
        while(auto p = top->parent()) top = p;
        if(top == m_root) return;
        blur_removed(true);
        // what stayed in the document no longer has the focus within
        for(auto cur = parent; cur; cur = cur->parent())
        {
            if(cur->set_pseudo_class(_focus_within_, false)) pseudo_class_changed(cur, _focus_within_);
        }
    }

    void document::check_focus()
    {
        if(!m_focused || m_focus_check_posted || !m_container || can_focus(m_focused)) return;
        // out of the document: focus_removed's, and no blur event says so
        element::ptr top = m_focused;
        while(auto p = top->parent()) top = p;
        if(top != m_root) return;
        m_focus_check_posted = true;
        m_container->on_focus_unfocusable();
    }

    void document::note_user_scroll(const std::shared_ptr<element>& el) const
    {
        for(const auto& w : m_user_scrolled)
        {
            if(w.lock() == el) return;
        }
        m_user_scrolled.push_back(el);
    }

    std::vector<std::shared_ptr<element>> document::take_user_scrolled()
    {
        std::vector<std::shared_ptr<element>> ret;
        for(const auto& w : m_user_scrolled)
        {
            if(auto el = w.lock()) ret.push_back(el);
        }
        m_user_scrolled.clear();
        return ret;
    }

    int document::scrollbar_state(const render_item* ri, bool active) const
    {
        if(active) return m_sb_press.box.lock().get() == ri ? m_sb_press.part : 0;
        return m_sb_hover.lock().get() == ri ? m_sb_hover_part : 0;
    }

    // an arrow scrolls 40px, the track 7/8 of the box
    void document::scrollbar_step(const std::shared_ptr<render_item>& ri, int part,
                                  const std::function<void(const position&)>& redraw_box)
    {
        const position& pos  = ri->pos();
        const auto&     pad  = ri->get_paddings();
        pixel_t         page_v = std::max(1_px, pixel_t((float) (pos.height + pad.height() - ri->scrollbar_h()) * 0.875f));
        pixel_t         page_h = std::max(1_px, pixel_t((float) (pos.width + pad.width() - ri->scrollbar_v()) * 0.875f));
        pixel_t         moved  = 0_px;
        switch(part)
        {
        case render_item::sb_up: moved = ri->v_scroll(-40_px); break;
        case render_item::sb_down: moved = ri->v_scroll(40_px); break;
        case render_item::sb_left: moved = ri->h_scroll(-40_px); break;
        case render_item::sb_right: moved = ri->h_scroll(40_px); break;
        case render_item::sb_v_before: moved = ri->v_scroll(-page_v); break;
        case render_item::sb_v_after: moved = ri->v_scroll(page_v); break;
        case render_item::sb_h_before: moved = ri->h_scroll(-page_h); break;
        case render_item::sb_h_after: moved = ri->h_scroll(page_h); break;
        default: break;
        }
        if(moved == 0_px) return;
        redraw_box(scrollbar_border_box(ri));
        note_user_scroll(ri->src_el());
    }

    static double scrollbar_clock()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    bool document::scrollbar_down(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                  const std::function<void(const position&)>& redraw_box)
    {
        int  part = 0;
        auto ri   = scrollbar_box_at(x, y, client_x, client_y, part);
        if(!ri) return false;
        m_sb_press      = scrollbar_press();
        m_sb_press.box  = ri;
        m_sb_press.part = part;
        m_sb_press.x    = x;
        m_sb_press.y    = y;
        render_item::scrollbar_parts p;
        ri->scrollbar_part_at(x, y, &p);
        if(part == render_item::sb_v_thumb) m_sb_press.grab = y - p.vthumb.y;
        else if(part == render_item::sb_h_thumb) m_sb_press.grab = x - p.hthumb.x;
        else if(part == render_item::sb_resizer)
        {
            // the size the width and height properties stand for: scrollbars are part of the padding here
            const bool border_box = ri->css().get_box_sizing() == box_sizing_border_box;
            m_sb_press.from_x = x;
            m_sb_press.from_y = y;
            m_sb_press.width  = ri->pos().width + (border_box ? ri->get_paddings().width() + ri->get_borders().width() : ri->scrollbar_v());
            m_sb_press.height = ri->pos().height + (border_box ? ri->get_paddings().height() + ri->get_borders().height() : ri->scrollbar_h());
        }
        else if(part != render_item::sb_corner)
        {
            scrollbar_step(ri, part, redraw_box);
            m_sb_press.next = scrollbar_clock() + 0.35;
        }
        redraw_box(scrollbar_border_box(ri));
        return true;
    }

    bool document::scrollbar_move(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                  const std::function<void(const position&)>& redraw_box, bool& pressed)
    {
        pressed = false;
        if(auto ri = m_sb_press.box.lock())
        {
            pressed      = true;
            m_sb_press.x = x;
            m_sb_press.y = y;
            if(m_sb_press.part == render_item::sb_resizer) return resize_by_grip(ri, x, y);
            const bool vertical = m_sb_press.part == render_item::sb_v_thumb;
            if(!vertical && m_sb_press.part != render_item::sb_h_thumb) return false;
            render_item::scrollbar_parts p;
            ri->scrollbar_part_at(x, y, &p);
            const auto& sv = ri->get_scroll_view();
            if(!sv) return false;
            float start = (float) (vertical ? p.vtrack.y : p.htrack.x);
            float track = (float) (vertical ? p.vtrack.height : p.htrack.width);
            float thumb = (float) (vertical ? p.vthumb.height : p.hthumb.width);
            float min   = vertical ? 0.0f : (float) sv->get_min_h_scroll();
            float max   = (float) (vertical ? sv->get_max_v_scroll() : sv->get_max_h_scroll()) - min;
            if(track - thumb <= 0 || max <= 0) return false;
            float at     = (float) ((vertical ? y : x) - m_sb_press.grab) - start;
            float target = std::clamp(at / (track - thumb), 0.0f, 1.0f) * max + min;
            float cur    = (float) (vertical ? sv->get_top() : sv->get_left());
            pixel_t moved = vertical ? ri->v_scroll(pixel_t(target - cur)) : ri->h_scroll(pixel_t(target - cur));
            if(moved == 0_px) return false;
            redraw_box(scrollbar_border_box(ri));
            note_user_scroll(ri->src_el());
            return true;
        }
        int  part = 0;
        auto ri   = scrollbar_box_at(x, y, client_x, client_y, part);
        auto old  = m_sb_hover.lock();
        if(ri == old && part == m_sb_hover_part) return false;
        if(old) redraw_box(scrollbar_border_box(old));
        if(ri && ri != old) redraw_box(scrollbar_border_box(ri));
        m_sb_hover      = ri;
        m_sb_hover_part = part;
        return true;
    }

    // one declaration of an inline style replaced: "width: 10px; color: red" + height -> "width: 10px; color: red; height: ..."
    static std::string with_declaration(const std::string& style, const std::string& name, const std::string& value)
    {
        std::string out, cur;
        int         depth = 0;
        char        quote = 0;
        auto flush = [&]() {
            size_t a = cur.find_first_not_of(" \t\r\n"), colon = cur.find(':');
            std::string prop = a == std::string::npos || colon == std::string::npos ? "" : cur.substr(a, colon - a);
            while(!prop.empty() && isspace((unsigned char) prop.back())) prop.pop_back();
            for(auto& ch : prop) ch = (char) tolower((unsigned char) ch);
            if(a != std::string::npos && prop != name)
            {
                size_t b = cur.find_last_not_of(" \t\r\n");
                if(!out.empty()) out += "; ";
                out += cur.substr(a, b - a + 1);
            }
            cur.clear();
        };
        for(char ch : style)
        {
            if(quote)
            {
                if(ch == quote) quote = 0;
            } else if(ch == '"' || ch == '\'') quote = ch;
            else if(ch == '(') depth++;
            else if(ch == ')') depth--;
            else if(ch == ';' && depth <= 0)
            {
                flush();
                continue;
            }
            cur += ch;
        }
        flush();
        if(!out.empty()) out += "; ";
        return out + name + ": " + value + ";";
    }

    bool document::resize_by_grip(const std::shared_ptr<render_item>& ri, pixel_t x, pixel_t y)
    {
        auto el   = ri->src_el();
        int  axes = ri->resizer_axes();
        if(!el || !axes) return false;
        const bool border_box = ri->css().get_box_sizing() == box_sizing_border_box;
        const bool rtl        = ri->css().get_direction() == direction_rtl;
        // the grip stays inside the box: its border box is never smaller than the grip
        pixel_t extra_w = border_box ? 0_px : ri->get_paddings().width() + ri->get_borders().width() - ri->scrollbar_v();
        pixel_t extra_h = border_box ? 0_px : ri->get_paddings().height() + ri->get_borders().height() - ri->scrollbar_h();
        pixel_t w = std::max(m_sb_press.width + (rtl ? m_sb_press.from_x - x : x - m_sb_press.from_x), std::max(0_px, 15_px - extra_w));
        pixel_t h = std::max(m_sb_press.height + (y - m_sb_press.from_y), std::max(0_px, 15_px - extra_h));
        auto px = [](pixel_t v) {
            char buf[32];
            snprintf(buf, sizeof buf, "%gpx", std::round((float) v));
            return std::string(buf);
        };
        std::string style = el->get_attr("style", ""), old = style;
        if(axes & 1) style = with_declaration(style, "width", px(w));
        if(axes & 2) style = with_declaration(style, "height", px(h));
        if(style == old) return false;
        el->set_attr("style", style.c_str());
        queue_inline_style(el);
        return true;
    }

    bool document::scrollbar_up(const std::function<void(const position&)>& redraw_box)
    {
        auto ri    = m_sb_press.box.lock();
        m_sb_press = scrollbar_press();
        if(!ri) return false;
        redraw_box(scrollbar_border_box(ri));
        return true;
    }

    bool document::scrollbar_repeat(const std::function<void(const position&)>& redraw_box)
    {
        auto ri = m_sb_press.box.lock();
        if(!ri) return false;
        int part = m_sb_press.part;
        if(part == render_item::sb_v_thumb || part == render_item::sb_h_thumb || part == render_item::sb_corner ||
           part == render_item::sb_resizer) return false;
        double now = scrollbar_clock();
        if(now < m_sb_press.next) return true;
        m_sb_press.next = now + 0.05;
        if(part == render_item::sb_v_before || part == render_item::sb_v_after || part == render_item::sb_h_before ||
           part == render_item::sb_h_after)
        {
            if(ri->scrollbar_part_at(m_sb_press.x, m_sb_press.y) != part) return true;
        }
        scrollbar_step(ri, part, redraw_box);
        return true;
    }

    bool document::on_mouse_leave(const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render)
        {
            return false;
        }
        if(m_over_element)
        {
            auto el        = m_over_element;
            m_over_element = nullptr;
            if(el->on_mouse_leave())
            {
                m_container->on_mouse_event(el, mouse_event_leave);
                return update_changed_styles(redraw_box);
            }
        }
        return false;
    }

    // the element a pointer event on el targets: a ::before/::after box stands for its host, which outlives the
    // pseudo element (a restyle replaces it)
    static element::ptr event_host(element::ptr el)
    {
        while(el && el->parent() && (el->tag() == __tag_before_ || el->tag() == __tag_after_)) el = el->parent();
        return el;
    }

    bool document::on_lbutton_down(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                   const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render)
        {
            return false;
        }

        element::ptr over_el = m_root_render->get_element_by_point(x, y, client_x, client_y, nullptr);
        // a press on the canvas below the body hits no box: as in Chrome it is a press on the root, which clicks
        m_active_element = over_el ? event_host(over_el) : m_root;

        bool state_was_changed = false;

        if(over_el != m_over_element)
        {
            if(m_over_element)
            {
                if(m_over_element->on_mouse_leave())
                {
                    m_container->on_mouse_event(m_over_element, mouse_event_leave);
                    state_was_changed = true;
                }
            }
            m_over_element = over_el;
            if(m_over_element)
            {
                if(m_over_element->on_mouse_over())
                {
                    state_was_changed = true;
                }
            }
        }

        if(m_over_element)
        {
            if(m_over_element->on_lbutton_down())
            {
                state_was_changed = true;
            }
        }

        show_cursor(x, y);

        for(element::ptr el = over_el; el; el = el->parent())
        {
            auto ctl = as_control(el);
            if(!ctl) continue;
            if(ctl->is_range() && !ctl->disabled())
            {
                m_range_drag = el;
                ctl->range_begin();
                if(ctl->range_from_point(x)) state_was_changed = true;
            }
            break;
        }

        bool focus_changed = false;
        bool keep_focus    = m_keep_focus;
        m_keep_focus       = false;
        if(!keep_focus)
        {
            element::ptr target = focus_target(over_el);
            m_focus_start       = over_el;
            // a <label> focuses its control on click, not on button down
            if(target != m_focused) focus_changed = set_focus(target, false, redraw_box);
            bool in_field = false;
            if(auto ctl = as_control(m_focused))
            {
                if(ctl->is_text_field() && target == m_focused)
                {
                    position before = caret_box();
                    ctl->set_caret_from_point(x, y, false);
                    ctl->begin_selecting();
                    m_caret_visible = true;
                    if(!before.empty()) redraw_box(before);
                    focus_changed = true;
                    in_field      = true;
                }
            }
            if(clear_selection(redraw_box)) focus_changed = true;
            if(!in_field && editing() && target == m_focused)
            {
                element::ptr el;
                size_t       offset;
                if(!text_position_at(x, y, el, offset, m_focused))
                {
                    // ::before and ::after aren't content
                    el                 = m_focused;
                    const auto& kids   = m_focused->children();
                    offset             = kids.size();
                    auto        before = kids.end();
                    while(offset > 0)
                    {
                        --before;
                        if((*before)->tag() != __tag_before_ && (*before)->tag() != __tag_after_) break;
                        offset--;
                    }
                }
                text_range range;
                range.start_el = range.end_el = el;
                range.start = range.end = offset;
                position before = caret_box();
                m_selection     = range;
                m_selection_version++;
                m_text_selecting = true;
                m_caret_visible  = true;
                if(!before.empty()) redraw_box(before);
                position after = caret_box();
                if(!after.empty()) redraw_box(after);
                focus_changed = true;
                in_field      = true;
            }
            if(!in_field)
            {
                element::ptr el;
                size_t       offset;
                // A press on user-select: none starts no selection (a map's tiles), not even of the nearest text;
                // auto takes the parent's, as the used value does in Chrome
                bool selectable = true;
                for(auto p = over_el; p; p = p->parent())
                {
                    if(p->is_text()) continue;
                    int us = p->css().get_user_select();
                    if(us == user_select_auto) continue;
                    selectable = us != user_select_none;
                    break;
                }
                // Leaflet cancels selectstart while the map is dragged; a selection that stayed made every
                // repaint walk the page's text for its highlight
                bool started = selectable && text_position_at(x, y, el, offset) && !m_container->on_select_start(el);
                // the event's listeners may have taken the node out
                for(auto p = started ? el : nullptr; p; p = p->parent())
                {
                    if(p == m_root) break;
                    if(!p->parent()) started = false;
                }
                if(started)
                {
                    m_selection.start_el = m_selection.end_el = el;
                    m_selection.start = m_selection.end = offset;
                    m_text_selecting                    = true;
                    m_selection_version++;
                }
            }
        }

        if(state_was_changed)
        {
            m_container->on_mouse_event(m_over_element, mouse_event_enter);
            return update_changed_styles(redraw_box) || focus_changed;
        }

        return focus_changed;
    }

    void document::begin_drag()
    {
        if(auto ctl = as_control(m_focused)) ctl->end_selecting();
        m_text_selecting = false;
        m_html_drag      = true;
    }

    bool document::on_lbutton_up(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                 const std::function<void(const position&)>& redraw_box)
    {
        if(!m_root || !m_root_render)
        {
            return false;
        }
        if(auto ctl = as_control(m_focused)) ctl->end_selecting();
        m_text_selecting = false;
        if(auto range = m_range_drag.lock()) as_control(range)->range_end();
        m_range_drag.reset();
        if(m_html_drag)
        {
            m_html_drag      = false;
            m_active_element = nullptr;
            return update_changed_styles(redraw_box);
        }
        if(m_over_element || m_active_element)
        {
            // As in Chrome, the release target is hit-tested anew and the click goes to the nearest common ancestor of
            // the press and the release targets. The box under the pointer can change in between: an :active rule
            // restyles a ::before/::after ripple, which replaces the pseudo element the press hit.
            element::ptr released = event_host(m_root_render->get_element_by_point(x, y, client_x, client_y, nullptr));
            if(!released) released = m_over_element ? event_host(m_over_element) : m_root;
            element::ptr click_target;
            if(m_active_element && released)
            {
                std::unordered_set<const element*> pressed;
                for(auto e = m_active_element; e; e = e->parent()) pressed.insert(e.get());
                for(auto e = released; e; e = e->parent())
                {
                    if(pressed.contains(e.get()))
                    {
                        click_target = e;
                        break;
                    }
                }
            }
            bool changed = m_over_element && m_over_element->on_lbutton_up(false);
            for(const auto& e : {m_active_element, released})
            {
                if(e && e != m_over_element && e->on_lbutton_up(false)) changed = true;
            }
            m_active_element = nullptr;	// a release without a press clicks nothing
            if(click_target) click_element(click_target);
            if(changed) return update_changed_styles(redraw_box);
        }
        return false;
    }

    bool document::on_button_cancel(const std::function<void(const position&)>& redraw_box)
    {
        m_active_element = nullptr;
        return on_mouse_leave(redraw_box);
    }
} // namespace yurba::html
