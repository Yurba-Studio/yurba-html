#include "render_block.h"

#include "document.h"
#include "document_container.h"
#include "formatting_context.h"
#include "html_tag.h"
#include "el_control.h"
#include "render_block_context.h"
#include "render_inline_context.h"
#include "types.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <vector>

yurba::html::rendered_width yurba::html::render_item_block::place_float(const std::shared_ptr<render_item>& el, pixel_t top,
                                                                  const containing_block_context& self_size,
                                                                  formatting_context*             fmt_ctx)
{
    pixel_t line_top  = fmt_ctx->get_cleared_top(el, top);
    pixel_t line_left = 0_px;

    rendered_width nv;
    if(el->src_el()->css().get_width().is_predefined() && el->src_el()->css().get_width().predef() == width_auto &&
       intrinsic_used("float") && el->fits_by_intrinsic())
    {
        auto    s   = el->intrinsic(self_size, fmt_ctx);
        pixel_t fit = std::min(s.max_content, std::max(s.min_content, static_cast<pixel_t>(self_size.render_width)));
        nv          = el->render_fit(line_left, line_top, self_size, fit, fmt_ctx);
    } else
    {
        nv = el->render(line_left, line_top, self_size.new_width(self_size.render_width), fmt_ctx);
        if(nv.natural_width < el->width() && el->src_el()->css().get_width().is_predefined())
        {
            el->render(line_left, line_top, self_size.new_width(nv.natural_width), fmt_ctx);
        }
    }

    formatting_context::new_position new_pos;
    formatting_context::el_position  el_pos;
    el_pos.el_pos           = el->pos();
    el_pos.el_pos          += el->get_margins();
    el_pos.el_pos          += el->get_paddings();
    el_pos.el_pos          += el->get_borders();
    el_pos.container_width  = self_size.render_width;
    if(el->src_el()->css().get_float() == float_left)
    {
        new_pos = fmt_ctx->place_to_left(el_pos);
    } else if(el->src_el()->css().get_float() == float_right)
    {
        el->pos().x     = self_size.render_width.value - el_pos.el_pos.width + el->content_offset_left();
        el_pos.el_pos.x = self_size.render_width.value - el_pos.el_pos.width;
        new_pos         = fmt_ctx->place_to_right(el_pos);
    }
    nv.min_width = nv.natural_width;
    if(new_pos.found)
    {
        el->pos().x = new_pos.left + el->content_offset_left();
        el->pos().y = new_pos.top + el->content_offset_top();
    }
    nv.natural_width = self_size.render_width.value - new_pos.width + nv.natural_width;
    fmt_ctx->add_float(el, nv.min_width, self_size.context_idx);
    fix_line_width(el->src_el()->css().get_float(), self_size, fmt_ctx);

    return nv;
}

namespace
{
    using yurba::html::element;

    // ol, ul and menu reset the list-item counter (HTML's UA style): the items inside belong to them
    bool is_list_owner(const element* el)
    {
        const auto t = el->tag();
        return t == yurba::html::_ol_ || t == yurba::html::_ul_ || strcmp(el->get_tagName(), "menu") == 0;
    }

    bool is_list_item(const element* el)
    {
        return el->css().get_display() == yurba::html::display_list_item;
    }

    // How much a list item adds to the list-item counter: 1, or what its counter-increment says for list-item
    // (HTML's UA style has summary { counter-increment: list-item 0 }, so a <details> in an <ol> is not counted)
    int item_step(const element* el)
    {
        const auto* tag = dynamic_cast<const yurba::html::html_tag*>(el);
        if(!tag) return 1;
        const auto& prop = tag->cascaded_property(yurba::html::_counter_increment_);
        if(!prop.is<yurba::html::string_vector>()) return 1;
        std::vector<std::string> tokens;
        for(const auto& t : prop.get<yurba::html::string_vector>())
        {
            if(t.find_first_not_of(" \t\r\n") != std::string::npos) tokens.push_back(t);
        }
        for(size_t i = 0; i < tokens.size(); i++)
        {
            if(tokens[i] != "list-item") continue;
            return i + 1 < tokens.size() && yurba::html::is_number(tokens[i + 1], false) ? atoi(tokens[i + 1].c_str()) : 1;
        }
        return 1;
    }

    // The last list item of el's subtree in tree order (el itself comes before its descendants).
    // Nested lists and display:none subtrees are not entered.
    element* last_item_in(element* el)
    {
        if(el->css().get_display() == yurba::html::display_none) return nullptr;
        if(!is_list_owner(el))
        {
            const auto& ch = el->children();
            for(auto it = ch.rbegin(); it != ch.rend(); ++it)
            {
                if(auto r = last_item_in(it->get())) return r;
            }
        }
        return is_list_item(el) ? el : nullptr;
    }

    int count_items(element* el, element* owner)
    {
        if(el->css().get_display() == yurba::html::display_none) return 0;
        int n = el != owner && is_list_item(el) ? item_step(el) : 0;
        if(el == owner || !is_list_owner(el))
        {
            for(const auto& c : el->children()) n += count_items(c.get(), owner);
        }
        return n;
    }

    element* list_owner(element* item)
    {
        for(auto p = item->parent(); p; p = p->parent())
        {
            if(is_list_owner(p.get())) return p.get();
        }
        return item->parent().get();
    }

    // the list item before item in owner's list, in tree order
    element* previous_item(element* item, element* owner)
    {
        element* cur = item;
        while(cur != owner)
        {
            auto parent = cur->parent();
            if(!parent) return nullptr;
            const auto& ch = parent->children();
            auto it = std::find_if(ch.begin(), ch.end(), [&](const element::ptr& c) { return c.get() == cur; });
            while(it != ch.begin())
            {
                --it;
                if(auto r = last_item_in(it->get())) return r;
            }
            cur = parent.get();
            if(cur != owner && is_list_item(cur)) return cur;
        }
        return nullptr;
    }

    // HTML's rules for parsing integers: leading whitespace, a sign, digits; the rest is ignored
    bool attr_int(const element* el, const char* name, int& out)
    {
        const char* v = el->get_attr(name);
        if(!v) return false;
        char* end = nullptr;
        const long n = strtol(v, &end, 10);
        if(end == v) return false;
        out = (int) std::clamp(n, (long) INT_MIN, (long) INT_MAX);
        return true;
    }

    // The ordinal of a list item: the list-item counter of its list (ol/ul/menu), counted in tree order over the
    // whole list, so <ol><div><li>..</div><div><li>..</div></ol> numbers 1, 2 like Chrome. Honors ol start/reversed
    // and li value. Items numbered earlier in the same layout pass are reused, so a full pass is linear.
    void number_list_item(element* item)
    {
        const unsigned pass = item->get_document()->layout_pass();
        if(item->list_pass() == pass) return;
        element* owner = list_owner(item);
        const bool is_ol    = owner && owner->tag() == yurba::html::_ol_;
        const bool reversed = is_ol && owner->get_attr("reversed");
        const int step      = reversed ? -1 : 1;

        std::vector<element*> chain{item};
        while(chain.size() == 1 || chain.back()->list_pass() != pass)
        {
            element* prev = owner ? previous_item(chain.back(), owner) : nullptr;
            if(!prev) break;
            chain.push_back(prev);
        }
        int val = 0;
        size_t i = chain.size();
        if(i > 1 && chain.back()->list_pass() == pass)
        {
            val = chain.back()->list_index();
            i--;
        } else
        {
            if(!is_ol || !attr_int(owner, "start", val)) val = reversed ? count_items(owner, owner) : 1;
            val -= step;
        }
        while(i-- > 0)
        {
            element* e = chain[i];
            int own;
            val = e->tag() == yurba::html::_li_ && attr_int(e, "value", own) ? own : val + step * item_step(e);
            e->set_list_index(val, pass);
        }
    }
}

std::shared_ptr<yurba::html::render_item> yurba::html::render_item_block::init()
{
    if(m_reused)
    {
        m_reused = false;
        return shared_from_this();
    }
    std::shared_ptr<render_item> ret;

    if(src_el()->css().get_display() == display_list_item &&
       src_el()->css().get_list_style_type() >= list_style_type_armenian)
    {
        number_list_item(src_el().get());
    }
    auto iter = m_children.begin();
    while(iter != m_children.end())
    {
        const auto& el = *iter;
        if(el->src_el()->css().get_display() == display_inline && !el->children().empty())
        {
            auto split_el = el->split_inlines();
            if(std::get<0>(split_el))
            {
                iter = m_children.erase(iter);
                iter = m_children.insert(iter, std::get<2>(split_el));
                iter = m_children.insert(iter, std::get<1>(split_el));
                iter = m_children.insert(iter, std::get<0>(split_el));

                std::get<0>(split_el)->parent(shared_from_this());
                std::get<1>(split_el)->parent(shared_from_this());
                std::get<2>(split_el)->parent(shared_from_this());
                continue;
            }
        }
        ++iter;
    }

    bool has_block_level = false;
    bool has_inlines     = false;
    // an inline-level positioned box stays with the inline content for its static position
    auto out_of_flow = [](const std::shared_ptr<render_item>& el) {
        return is_one_of(el->src_el()->css().get_position(), element_position_absolute, element_position_fixed);
    };
    auto inline_level = [&](const std::shared_ptr<render_item>& el) {
        return el->src_el()->is_inline() || (out_of_flow(el) && el->src_el()->css().is_inline_origin());
    };
    for(const auto& el : m_children)
    {
        if(!el->src_el()->is_float() && !out_of_flow(el))
        {
            if(el->src_el()->is_block_box())
            {
                has_block_level = true;
            } else if(el->src_el()->is_inline())
            {
                has_inlines = true;
            }
        }
        if(has_block_level && has_inlines)
        {
            break;
        }
    }
    if(has_block_level)
    {
        ret = new_render<render_item_block_context>(src_el());
        ret->parent(parent());

        decltype(m_children) new_children;
        decltype(m_children) inlines;
        bool                 not_ws_added = false;
        for(const auto& el : m_children)
        {
            if(inline_level(el))
            {
                inlines.push_back(el);
                if(!el->is_white_space())
                {
                    not_ws_added = true;
                }
            } else
            {
                if(not_ws_added)
                {
                    auto anon_el = std::make_shared<html_tag>(src_el());
                    auto anon_ri = new_render<render_item_block>(anon_el);
                    for(const auto& inl : inlines)
                    {
                        anon_ri->add_child(inl);
                    }

                    not_ws_added = false;
                    new_children.push_back(anon_ri);
                    anon_ri->parent(ret);
                }
                new_children.push_back(el);
                el->parent(ret);
                inlines.clear();
            }
        }
        if(!inlines.empty() && not_ws_added)
        {
            auto anon_el = std::make_shared<html_tag>(src_el());
            auto anon_ri = new_render<render_item_block>(anon_el);
            for(const auto& inl : inlines)
            {
                anon_ri->add_child(inl);
            }

            new_children.push_back(anon_ri);
            anon_ri->parent(ret);
        }
        ret->children() = new_children;
    }

    if(!ret)
    {
        ret = new_render<render_item_inline_context>(src_el());
        ret->parent(parent());
        ret->children() = children();
        for(const auto& el : ret->children())
        {
            el->parent(ret);
        }
    }

    ret->src_el()->add_render(ret);

    for(auto& el : ret->children())
    {
        el = el->init();
    }

    return ret;
}

// content is centered vertically in these when they are taller than it
static bool is_button_like(const std::shared_ptr<yurba::html::element>& el)
{
    if(el->tag() == yurba::html::_button_) return true;
    if(auto ctl = dynamic_cast<const yurba::html::el_control*>(el.get()))
    {
        if(ctl->is_select() || (ctl->is_text_field() && !ctl->multi_line())) return true;
    }
    if(el->tag() != yurba::html::_input_) return false;
    const char* type = el->get_attr("type");
    return type && (yurba::html::t_strcasecmp(type, "submit") == 0 || yurba::html::t_strcasecmp(type, "button") == 0 ||
                    yurba::html::t_strcasecmp(type, "reset") == 0);
}

yurba::html::rendered_width yurba::html::render_item_block::_render(pixel_t x, pixel_t y,
                                                              const containing_block_context& containing_block_size,
                                                              formatting_context* fmt_ctx, bool second_pass)
{
    containing_block_context self_size = calculate_containing_block_context(containing_block_size);
    self_size.size_mode |= containing_block_size.size_mode & containing_block_context::size_mode_content;

    // children that aren't re-rendered would keep the last layout's shift
    if(m_content_shift != 0_px)
    {
        for(const auto& child : m_children) child->pos().y -= m_content_shift;
        m_content_shift = 0_px;
    }
    auto [ret_width, ret_min_width] = _render_content(x, y, second_pass, self_size, fmt_ctx);
    if(css().get_line_clamp() > 0 || !m_clamp_marked.empty()) apply_line_clamp(self_size);
    pixel_t content_height = m_pos.height;
    // m_pos.height may already be the specified height
    if(is_button_like(src_el()) && !m_children.empty() && !dynamic_cast<render_item_inline_context*>(this))
    {
        pixel_t bottom = 0_px;
        for(const auto& child : m_children)
        {
            auto pos = child->src_el()->css().get_position();
            if(pos == element_position_absolute || pos == element_position_fixed) continue;
            bottom = std::max(bottom, child->bottom());
        }
        content_height = bottom;
    }

    if(src_el()->css().get_display() == display_list_item)
    {
        if(m_pos.height == 0_px)
        {
            m_pos.height = css().line_height().computed_value;
        }
    }
    // An empty editing host keeps one line for the caret.
    if(m_pos.height == 0_px && src_el()->get_attr("contenteditable") &&
       src_el()->get_document()->editing_host(src_el()) == src_el())
    {
        m_pos.height = css().line_height().computed_value;
    }

    bool requires_rerender = false;

    const pixel_t content_width = ret_width;

    if((containing_block_size.size_mode & containing_block_context::size_mode_content) == 0)
    {
        if(self_size.width.type == containing_block_context::cbc_value_type_absolute)
        {
            ret_width = m_pos.width = self_size.render_width;
        } else
        {
            m_pos.width = self_size.render_width;
        }
    } else
    {
        m_pos.width = ret_width;
        if(self_size.width.type == containing_block_context::cbc_value_type_absolute && ret_width > self_size.width)
        {
            ret_width = self_size.width;
        }
    }

    if(self_size.max_width.type != containing_block_context::cbc_value_type_none)
    {
        if(m_pos.width > self_size.max_width)
        {
            m_pos.width       = self_size.max_width;
            requires_rerender = true;
        }
    }

    if(self_size.min_width.type != containing_block_context::cbc_value_type_none)
    {
        if(m_pos.width < self_size.min_width)
        {
            m_pos.width       = self_size.min_width;
            requires_rerender = true;
        }
    } else if(m_pos.width < 0_px)
    {
        m_pos.width = 0_px;
    }

    if(requires_rerender && !second_pass && !is_root())
    {
        if(src_el()->is_block_formatting_context())
        {
            fmt_ctx->clear_floats(-1);
        } else
        {
            fmt_ctx->clear_floats(self_size.context_idx);
        }

        // new_width() takes the box-sizing width
        _render_content(x, y, true,
                        self_size.new_width(m_pos.width + (static_cast<pixel_t>(self_size.width) - self_size.render_width)),
                        fmt_ctx);
    }

    // multicol: lay out as one column, then cut it into columns
    if(fx().m_multicol) fxw().m_multicol.reset();
    if(css().is_multicol() && (containing_block_size.size_mode & containing_block_context::size_mode_content) == 0 &&
       !is_root() && !src_el()->is_replaced() && m_pos.width > 0_px)
    {
        pixel_t avail = m_pos.width;
        pixel_t gap   = std::max(0_px, css().get_multicol_gap().calc_percent(avail));
        int     count = css().get_column_count();
        int     n     = count;
        if(!css().get_column_width().is_predefined())
        {
            pixel_t cw   = std::max(1_px, css().get_column_width().calc_percent(avail));
            int     fits = std::max(1, (int) std::floor((float) ((avail + gap) / (cw + gap))));
            n            = count > 0 ? std::min(count, fits) : fits;
        }
        n = std::max(1, std::min(n, 1000));
        if(n > 1)
        {
            pixel_t width = std::max(0_px, (avail - gap * pixel_t((float) (n - 1))) / pixel_t((float) n));
            if(src_el()->is_block_formatting_context())
            {
                fmt_ctx->clear_floats(-1);
            } else
            {
                fmt_ctx->clear_floats(self_size.context_idx);
            }
            fxw().m_span_width = avail;
            _render_content(x, y, true,
                            self_size.new_width(width + (static_cast<pixel_t>(self_size.width) - self_size.render_width)),
                            fmt_ctx);
            fxw().m_span_width = 0_px;
            m_pos.width = avail;
            pixel_t max_height = 0_px;
            if(self_size.height.type == containing_block_context::cbc_value_type_absolute)
            {
                max_height = self_size.height.value - box_sizing_height();
            }
            layout_columns(m_pos.height, n, width, gap, max_height, css().get_column_fill() != column_fill_auto);
            m_pos.height = fx().m_multicol->height;
        }
    }

    pixel_t auto_height = m_pos.height;
    if(src_el()->is_block_formatting_context()) auto_height = std::max(auto_height, fmt_ctx->get_floats_height());

    // an anonymous box's height is auto unless a flex or grid container sets it
    bool anonymous_auto = src_el()->is_anonymous() &&
                          (containing_block_size.size_mode & containing_block_context::size_mode_exact_height) == 0;
    if(self_size.height.type != containing_block_context::cbc_value_type_auto &&
       ((containing_block_size.size_mode & containing_block_context::size_mode_content) == 0) && !anonymous_auto)
    {
        // a percentage of an indefinite height comes out <= 0
        if(self_size.height.type == containing_block_context::cbc_value_type_percentage)
        {
            if(self_size.height.value > 0_px)
            {
                m_pos.height = self_size.height;
            }
        } else if(css().get_height().is_predefined() && css().get_aspect_ratio() > 0)
        {
            // the content can still make it taller, css-sizing-4 §5.1
            m_pos.height = std::max<pixel_t>(m_pos.height + box_sizing_height(), self_size.height);
        } else
        {
            m_pos.height = self_size.height;
        }
        m_pos.height -= box_sizing_height();
    } else
    {
        if(src_el()->is_block_formatting_context())
        {
            pixel_t floats_height = fmt_ctx->get_floats_height();
            m_pos.height          = std::max(floats_height, m_pos.height);
        }
        if(css().get_aspect_ratio() > 0 && (containing_block_size.size_mode & containing_block_context::size_mode_content) == 0)
        {
            pixel_t box_width  = m_pos.width + box_sizing_width();
            pixel_t box_height = box_width / pixel_t(css().get_aspect_ratio()) - box_sizing_height();
            m_pos.height       = std::max(m_pos.height, box_height);
        }
    }
    if((containing_block_size.size_mode & containing_block_context::size_mode_content) != 0)
    {
        if(self_size.height.type == containing_block_context::cbc_value_type_absolute)
        {
            m_pos.height = std::min<pixel_t>(m_pos.height, self_size.height);
        }
    }

    if(self_size.max_height.type != containing_block_context::cbc_value_type_none)
    {
        m_pos.height = std::min<pixel_t>(m_pos.height, self_size.max_height);
    }

    // after max-height, so min-height wins
    if(self_size.min_height.type != containing_block_context::cbc_value_type_none)
    {
        m_pos.height = std::max<pixel_t>(m_pos.height, self_size.min_height);
    } else if(m_pos.height < 0_px)
    {
        m_pos.height = 0;
    }
    if(is_content_keyword(css().get_max_height())) m_pos.height = std::min(m_pos.height, auto_height);
    if(is_content_keyword(css().get_min_height())) m_pos.height = std::max(m_pos.height, auto_height);

    // a text field is a block here whatever its display (element::create_render_item)
    auto ctl = dynamic_cast<const el_control*>(src_el().get());
    if(m_pos.height > content_height && is_button_like(src_el()) &&
       (is_one_of(css().get_display(), display_block, display_inline_block, display_list_item) || (ctl && ctl->is_text_field())))
    {
        m_content_shift = (m_pos.height - content_height) / 2;
        for(const auto& child : m_children) child->pos().y += m_content_shift;
    }

    // rtl flex: items are laid out from the left, then mirrored
    if(css().get_direction() == direction_rtl && is_one_of(css().get_display(), display_flex, display_inline_flex))
    {
        for(const auto& child : m_children)
        {
            auto pos = child->src_el()->css().get_position();
            if(pos == element_position_absolute || pos == element_position_fixed) continue;
            pixel_t new_left = m_pos.width - child->right();
            child->pos().x += new_left - child->left();
        }
    }

    m_pos.move_to(x, y);
    m_pos.x += content_offset_left();
    m_pos.y += content_offset_top();

    if(src_el()->css().get_display() == display_list_item)
    {
        std::string list_image = src_el()->css().get_list_style_image();
        if(!list_image.empty())
        {
            size        sz;
            std::string list_image_baseurl = src_el()->css().get_list_style_image_baseurl();
            src_el()->get_document()->container()->get_image_size(list_image.c_str(), list_image_baseurl.c_str(), sz);
            m_pos.height = std::max(m_pos.height, sz.height);
        }
    }

    rendered_width ret;
    pixel_t natural = ret_width;
    if(css().get_width().is_predefined() &&
       (containing_block_size.size_mode & containing_block_context::size_mode_content) != 0)
    {
        natural = std::max(natural, content_width);
        if(css().get_aspect_ratio() > 0 && !css().get_height().is_predefined() && self_size.height.type == containing_block_context::cbc_value_type_absolute &&
           !src_el()->is_replaced() && css().vertical_direction() == 0)
        {
            const pixel_t from_ratio = self_size.height.value * pixel_t(css().get_aspect_ratio()) - box_sizing_width();
            natural                  = css().get_min_width().is_predefined() ? std::max(from_ratio, ret_min_width) : from_ratio;
        }
    }
    if(self_size.max_width.type != containing_block_context::cbc_value_type_none)
    {
        natural = std::min<pixel_t>(natural, self_size.max_width);
    }
    if(self_size.min_width.type != containing_block_context::cbc_value_type_none)
    {
        natural = std::max<pixel_t>(natural, self_size.min_width);
    }
    ret.natural_width = natural + content_offset_width();
    if(css().get_width().is_predefined())
    {
        pixel_t min_content = ret_min_width;
        if(self_size.min_width.type != containing_block_context::cbc_value_type_none)
        {
            min_content = std::max<pixel_t>(min_content, self_size.min_width);
        }
        ret.min_width = min_content + content_offset_width();
    } else
    {
        ret.min_width = width();
    }

    return ret;
}

// css-overflow-4 line-clamp; runs after the content layout, before the height is set
void yurba::html::render_item_block::apply_line_clamp(const containing_block_context& self_size)
{
    for(auto& w : m_clamp_marked)
    {
        if(auto ri = w.lock())
        {
            ri->m_clamp_ellipsis = false;
            ri->m_clamp_hidden   = false;
        }
    }
    m_clamp_marked.clear();
    const int lines = css().get_line_clamp();
    if(lines <= 0 || src_el()->is_replaced() || css().is_multicol()) return;
    // only collapsible white space and inline box edges
    auto phantom = [](line_box& lb) {
        if(lb.is_empty()) return true;
        for(const auto& item : lb.items())
        {
            if(item->get_type() != line_box_item::type_text_part) continue;
            const auto& src = item->get_el()->src_el();
            if(item->get_el()->skip() && !item->get_el()->is_break()) continue;
            if(!item->get_el()->is_white_space() || item->get_el()->is_break()) return false;
            if(!is_one_of(src->css().get_white_space(), white_space_normal, white_space_nowrap, white_space_pre_line)) return false;
        }
        return true;
    };
    const bool discard = css().line_clamp_discards();

    int     remaining = lines;
    bool    found     = false;
    bool    more      = false;
    pixel_t bottom    = 0_px;
    std::vector<std::pair<std::shared_ptr<render_item>, pixel_t>> path, found_path;
    auto    mark = [&](const std::shared_ptr<render_item>& ri, bool ellipsis) {
        if(ellipsis) ri->m_clamp_ellipsis = true;
        else ri->m_clamp_hidden = true;
        m_clamp_marked.push_back(ri);
    };
    std::function<bool(const std::shared_ptr<render_item>&)> has_content = [&](const std::shared_ptr<render_item>& box) {
        if(auto* ic = dynamic_cast<render_item_inline_context*>(box.get()))
        {
            for(const auto& lb : ic->line_boxes())
            {
                if(!phantom(*lb)) return true;
            }
            return false;
        }
        if(box->src_el()->is_replaced() || box->src_el()->is_block_formatting_context()) return true;
        for(const auto& child : box->children())
        {
            const auto& c = child->src_el()->css();
            if(c.get_display() == display_none || c.get_position() == element_position_absolute ||
               c.get_position() == element_position_fixed)
            {
                continue;
            }
            if(has_content(child)) return true;
        }
        return false;
    };
    // offset: top of box's content box within this box's content
    std::function<void(const std::shared_ptr<render_item>&, pixel_t)> walk = [&](const std::shared_ptr<render_item>& box,
                                                                                pixel_t offset) {
        if(auto* ic = dynamic_cast<render_item_inline_context*>(box.get()))
        {
            const auto& lbs = ic->line_boxes();
            for(size_t i = 0; i < lbs.size(); i++)
            {
                if(phantom(*lbs[i])) continue;
                if(found)
                {
                    more = true;
                    if(!discard) return;
                    for(const auto& item : lbs[i]->items()) mark(item->get_el(), false);
                    continue;
                }
                if(--remaining > 0) continue;
                found      = true;
                bottom     = offset + lbs[i]->bottom();
                found_path = path;
                std::shared_ptr<render_item> last;
                for(const auto& item : lbs[i]->items())
                {
                    if(item->get_type() != line_box_item::type_text_part) continue;
                    const auto& src = item->get_el()->src_el();
                    if(src->is_text() && !item->get_el()->is_white_space()) last = item->get_el();
                }
                bool lines_after = false;
                for(size_t k = i + 1; k < lbs.size(); k++) lines_after = lines_after || !phantom(*lbs[k]);
                if(last && lines_after)
                {
                    mark(last, true);
                    more = true;
                } else if(last)
                {
                    m_clamp_last = last;
                }
            }
            return;
        }
        for(const auto& child : box->children())
        {
            const auto& c = child->src_el()->css();
            if(c.get_display() == display_none || c.get_float() != float_none ||
               c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
            {
                continue;
            }
            if(found)
            {
                if(!has_content(child)) continue;
                more = true;
                if(!discard) return;
                mark(child, false);
                continue;
            }
            // a formatting context counts as one block, not by its lines
            if(child->src_el()->is_block_formatting_context() || child->src_el()->is_replaced()) continue;
            path.emplace_back(child, offset + child->pos().y);
            walk(child, offset + child->pos().y);
            path.pop_back();
        }
    };
    m_clamp_last.reset();
    walk(shared_from_this(), 0_px);
    if(!found) return;
    if(more)
    {
        if(auto last = m_clamp_last.lock()) mark(last, true);
    }
    m_clamp_last.reset();
    if(self_size.height.type == containing_block_context::cbc_value_type_auto && more)
    {
        m_pos.height = bottom;
        for(auto& [box, top] : found_path)
        {
            if(box->css().get_height().is_predefined()) box->pos().height = std::max(0_px, bottom - top);
        }
    }
}
