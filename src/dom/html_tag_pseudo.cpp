// html_tag pseudo-elements: ::selection, scrollbars, range sliders, ::first-letter and ::first-line.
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
    bool html::html_tag::selection_style(web_color& background, web_color& text)
    {
        auto doc = get_document();
        if(!doc) return false;
        const auto& rules = doc->selection_selectors();
        if(rules.empty()) return false;
        style st;
        bool  any = false;
        for(const auto& sel : rules)
        {
            if(!sel->is_media_valid()) continue;
            const bool saved     = t_matching_selection;
            t_matching_selection = true;
            int r                = select(*sel, true);
            t_matching_selection = saved;
            if(r == select_no_match) continue;
            st.combine(*sel->rule_style());
            any = true;
        }
        if(!any) return false;
        // a box of the rules' style under this element: color inherits, background-color doesn't
        auto el = std::make_shared<html_tag>(doc);
        el->parent(shared_from_this());
        el->add_style(st);
        el->compute_styles(false);
        background = el->css().get_bg().m_color;
        text       = el->css().get_color();
        return true;
    }

    const html::html_tag::scrollbar_style& html::html_tag::scrollbars()
    {
        auto   doc    = get_document();
        size_t nrules = doc ? doc->author_selectors_version() : 0;
        if(rare().m_scrollbars && rare().m_scrollbars_epoch == m_style_epoch && rare().m_scrollbars_rules == nrules) return *rare().m_scrollbars;
        auto& r             = rare_w();
        r.m_scrollbars      = std::make_unique<scrollbar_style>();
        r.m_scrollbar_thumb = nullptr;
        r.m_scrollbars_epoch = m_style_epoch;
        r.m_scrollbars_rules = nrules;
        scrollbar_style& s = *r.m_scrollbars;
        const auto&      c = css();
        bool dark        = c.dark_scheme();
        // Chrome's colors on Windows 11
        s.bar            = dark ? web_color(0x2c, 0x2c, 0x2c) : web_color(0xfc, 0xfc, 0xfc);
        s.track          = web_color::transparent;
        s.thumb          = dark ? web_color(0x9f, 0x9f, 0x9f) : web_color(0x8b, 0x8b, 0x8b);
        s.thumb_hover    = dark ? web_color(0xd1, 0xd1, 0xd1) : web_color(0x63, 0x63, 0x63);
        s.thumb_active   = s.thumb_hover;
        s.arrow          = s.thumb;
        s.arrow_hover    = s.thumb_hover;
        s.corner         = s.bar;
        // reference renders were recorded with overlay scrollbars
        static const bool overlay = getenv("YURBA_HTML_OVERLAY_SCROLLBARS") != nullptr;
        if(c.get_scrollbar_width() == scrollbar_width_none || overlay)
        {
            s.vertical = s.horizontal = 0;
            return s;
        }
        if(c.get_scrollbar_width() == scrollbar_width_thin) s.vertical = s.horizontal = 10;
        if(c.get_scrollbar_thumb() != scrollbar_color_auto)
        {
            s.thumb = s.thumb_hover = s.thumb_active = s.arrow = s.arrow_hover = c.get_scrollbar_thumb();
            s.bar = s.corner = c.get_scrollbar_track();
        }
        // scrollbar-width and scrollbar-color win over ::-webkit-scrollbar rules
        if(c.get_scrollbar_width() != scrollbar_width_auto || c.get_scrollbar_thumb() != scrollbar_color_auto || !doc) return s;
        // state: bits as in t_scrollbar_state
        auto part_style = [&](string_id part, int state = 0) -> std::shared_ptr<html_tag> {
            style st;
            bool  any = false;
            for(const auto& sel : doc->scrollbar_selectors())
            {
                const css_attr_span attrs = sel->right().m_attrs;
                bool has = std::any_of(attrs.begin(), attrs.end(), [part](const css_attribute_selector& a) {
                    return a.type == select_pseudo_element && a.name == part;
                });
                if(!has || !sel->is_media_valid()) continue;
                int saved            = t_matching_scrollbar, saved_state = t_scrollbar_state;
                t_matching_scrollbar = (int) part;
                t_scrollbar_state    = state;
                int r                = select(*sel, true);
                t_matching_scrollbar = saved;
                t_scrollbar_state    = saved_state;
                if(r == select_no_match) continue;
                st.combine(*sel->rule_style());
                any = true;
            }
            if(!any) return nullptr;
            auto el = std::make_shared<html_tag>(doc);
            el->parent(shared_from_this());
            el->add_style(st);
            el->compute_styles(false);
            return el;
        };
        if(doc->scrollbar_selectors().empty()) return s;
        auto bar = part_style(__webkit_scrollbar_);
        if(!bar) return s;
        s.custom  = true;
        s.buttons = false;
        const auto& bc = bar->css();
        if(bc.get_display() == display_none)
        {
            s.vertical = s.horizontal = 0;
            return s;
        }
        auto px = [&](const css_length& l, pixel_t def) {
            if(l.is_predefined()) return def;
            return std::max(0_px, doc->to_pixels(l, bc.get_font_metrics(), 0_px));
        };
        s.vertical   = px(bc.get_width(), s.vertical);
        s.horizontal = px(bc.get_height(), s.horizontal);
        s.bar        = bc.get_bg().m_color;
        s.track      = web_color::transparent;
        // the corner shows the box's background unless a rule paints it
        s.corner     = web_color::transparent;
        s.thumb = s.thumb_hover = s.thumb_active = web_color::transparent;
        for(string_id part : {__webkit_scrollbar_track_piece_, __webkit_scrollbar_track_})
        {
            auto track = part_style(part);
            if(!track) continue;
            const auto& tc = track->css();
            if(tc.get_bg().m_color != web_color::transparent) s.track = tc.get_bg().m_color;
            s.track_radius = px(tc.get_borders().radius.top_left_x, s.track_radius);
            if(part != __webkit_scrollbar_track_) continue;
            const auto& m = tc.get_margins();
            s.track_margin.left   = px(m.left, 0_px);
            s.track_margin.right  = px(m.right, 0_px);
            s.track_margin.top    = px(m.top, 0_px);
            s.track_margin.bottom = px(m.bottom, 0_px);
        }
        if(auto thumb = part_style(__webkit_scrollbar_thumb_))
        {
            const auto& tc = thumb->css();
            s.thumb = s.thumb_hover = s.thumb_active = tc.get_bg().m_color;
            s.thumb_radius = px(tc.get_borders().radius.top_left_x, 0_px);
            s.thumb_min_v  = px(tc.get_min_height(), 0_px);
            s.thumb_min_h  = px(tc.get_min_width(), 0_px);
            const auto& b = tc.get_borders();
            s.thumb_inset.left   = px(b.left.width, 0_px);
            s.thumb_inset.right  = px(b.right.width, 0_px);
            s.thumb_inset.top    = px(b.top.width, 0_px);
            s.thumb_inset.bottom = px(b.bottom.width, 0_px);
            if(b.left.style <= border_style_hidden) s.thumb_inset.left = 0;
            if(b.right.style <= border_style_hidden) s.thumb_inset.right = 0;
            if(b.top.style <= border_style_hidden) s.thumb_inset.top = 0;
            if(b.bottom.style <= border_style_hidden) s.thumb_inset.bottom = 0;
            if(!tc.get_bg().m_image.empty()) rare_w().m_scrollbar_thumb = thumb;
            // state rules change only the color
            if(auto hover = part_style(__webkit_scrollbar_thumb_, 1)) s.thumb_hover = s.thumb_active = hover->css().get_bg().m_color;
            if(auto active = part_style(__webkit_scrollbar_thumb_, 3)) s.thumb_active = active->css().get_bg().m_color;
        }
        if(auto corner = part_style(__webkit_scrollbar_corner_)) s.corner = corner->css().get_bg().m_color;
        if(auto button = part_style(__webkit_scrollbar_button_))
        {
            const auto& tc = button->css();
            s.button   = tc.get_bg().m_color;
            s.button_v = px(tc.get_height(), s.vertical);
            s.button_h = px(tc.get_width(), s.horizontal);
            s.buttons  = tc.get_display() != display_none && (s.button_v > 0_px || s.button_h > 0_px);
        }
        return s;
    }

    bool html::html_tag::is_range_input() const
    {
        const char* type = m_tag == _input_ ? get_attr("type") : nullptr;
        return type && t_strcasecmp(type, "range") == 0;
    }

    html::element::ptr html::html_tag::find_slider_part(string_id tag) const
    {
        for(const auto& box : m_children)
        {
            for(const auto& track : box->children())
            {
                if(track->tag() != __tag_slider_track_) continue;
                if(tag == __tag_slider_track_) return track;
                for(const auto& part : track->children())
                {
                    if(part->tag() == tag) return part;
                }
            }
        }
        return nullptr;
    }

    void html::html_tag::release_first_letter()
    {
        if(auto box = rare().m_first_letter.lock())
        {
            bool drawn = false;
            for(const auto& ri : box->render_items()) drawn = drawn || !ri.expired();
            if(drawn)
            {
                if(auto doc = get_document()) doc->pseudo_removed(shared_from_this());
            }
            if(auto owner = std::dynamic_pointer_cast<html_tag>(box->parent()))
            {
                owner->m_children.remove(box);
            }
            box->parent(nullptr);
        }
        if(m_rare_part) m_rare_part->m_first_letter.reset();
        if(auto text = std::dynamic_pointer_cast<el_text>(rare().m_first_letter_text.lock()))
        {
            text->set_first_letter(0);
            text->compute_styles(false);
        }
        if(m_rare_part) m_rare_part->m_first_letter_text.reset();
    }

    namespace
    {
        template <size_t N> bool in_ranges(const char32_t (&table)[N][2], char32_t c)
        {
            size_t low = 0, high = N;
            while(low < high)
            {
                size_t mid = (low + high) / 2;
                if(c < table[mid][0]) high = mid;
                else if(c > table[mid][1]) low = mid + 1;
                else return true;
            }
            return false;
        }

        char32_t next_char(const std::string& s, size_t& i)
        {
            unsigned char b = s[i];
            int           n = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : b >= 0xC0 ? 1 : 0;
            char32_t      c = n ? b & (0x3F >> n) : b;
            i++;
            for(; n > 0 && i < s.size(); n--) c = (c << 6) | (s[i++] & 0x3F);
            return c;
        }

        // byte length incl. surrounding punctuation and leading space; 0 without a letter
        size_t first_letter_bytes(const std::string& s)
        {
            size_t i = 0;
            while(i < s.size() && isspace((unsigned char) s[i])) i++;
            auto punctuation = [](char32_t c) { return in_ranges(unicode_first_letter_punctuation, c); };
            auto space = [](char32_t c) {
                return c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000;
            };
            {
                size_t next = i;
                if(i < s.size() && space(next_char(s, next))) return 0;
            }
            while(i < s.size())
            {
                size_t next = i;
                if(!punctuation(next_char(s, next))) break;
                i = next;
            }
            if(i >= s.size() || isspace((unsigned char) s[i])) return 0;
            next_char(s, i);
            while(i < s.size())
            {
                size_t   next = i;
                char32_t c    = next_char(s, next);
                if(!punctuation(c) && !in_ranges(unicode_combining_marks, c)) break;
                i = next;
            }
            return i;
        }

        // stop: something else, like an image, comes first
        std::shared_ptr<el_text> first_line_text(const element::ptr& parent, bool& stop)
        {
            for(const auto& child : parent->children())
            {
                const auto& c = child->css();
                if(c.get_display() == display_none || c.get_float() != float_none ||
                   is_one_of(c.get_position(), element_position_absolute, element_position_fixed))
                {
                    continue;
                }
                if(auto text = std::dynamic_pointer_cast<el_text>(child))
                {
                    if(text->is_white_space()) continue;
                    return text;
                }
                if(child->is_replaced() || child->tag() == _br_ ||
                   !is_one_of(c.get_display(), display_inline, display_block, display_list_item))
                {
                    stop = true;
                    return nullptr;
                }
                auto found = first_line_text(child, stop);
                if(found || stop) return found;
            }
            return nullptr;
        }
    }

    void html::html_tag::prepare_box()
    {
        if(rare().m_first_letter_rules.empty() && rare().m_first_line_rules.empty() && rare().m_first_line_parts.empty()) return;
        release_first_letter();
        release_first_line();
        // ::first-letter goes inside the ::first-line box and inherits from it
        apply_first_line();
        if(rare().m_first_letter_rules.empty()) return;
        if(!is_one_of(css().get_display(), display_block, display_inline_block, display_list_item, display_table_cell,
                      display_table_caption))
        {
            return;
        }
        bool stop = false;
        auto text = first_line_text(shared_from_this(), stop);
        if(!text) return;
        const size_t bytes = first_letter_bytes(text->text());
        if(!bytes) return;
        auto owner = std::dynamic_pointer_cast<html_tag>(text->parent());
        auto doc   = get_document();
        if(!owner || !doc) return;

        auto box    = std::make_shared<html_tag>(doc);
        box->m_tag  = __tag_before_;
        box->rare_w().m_is_first_letter_box = true;
        std::string first = text->text().substr(0, bytes);
        bool        joined = false;
        if(bytes < text->text().size())
        {
            size_t   at   = bytes;
            char32_t next = next_char(text->text(), at);
            size_t   back = bytes - 1;
            while(back > 0 && ((unsigned char) first[back] & 0xC0) == 0x80) back--;
            char32_t last = next_char(first, back);
            auto arabic = [](char32_t c) { return (c >= 0x0620 && c <= 0x06FF) || (c >= 0x0750 && c <= 0x077F); };
            joined = arabic(next) && arabic(last);
        }
        if(joined) first += "\xE2\x80\x8D";
        auto letter = std::make_shared<el_text>(first, doc);
        box->parent(owner);
        owner->m_children.insert(owner->m_children.find(text.get()), box);
        letter->parent(box);
        box->m_children.push_back(letter);
        for(const auto& rule : rare().m_first_letter_rules) box->add_style(*rule);
        box->set_initialized(true);
        box->compute_styles(true);
        text->set_first_letter(bytes, joined);
        text->compute_styles(false);
        rare_w().m_first_letter      = box;
        rare_w().m_first_letter_text = text;
    }


    // ::first-line: first-line text moves into __tag_first_line_ boxes before each text.
    // The line end is only known after layout, so it's laid out again if the end moved.
    namespace
    {
        bool first_line_property(string_id id)
        {
            const std::string& n      = _s(id);
            auto               starts = [&](const char* p) { return n.compare(0, strlen(p), p) == 0; };
            return starts("font") || starts("color") || starts("background") || starts("text-decoration") ||
                   starts("text-shadow") || starts("text-transform") || starts("text-emphasis") ||
                   starts("letter-spacing") || starts("word-spacing") || starts("line-height") ||
                   starts("-webkit-text-") || starts("--") || starts("text-autospace") || starts("text-spacing");
        }

        bool block_container(const css_properties& c)
        {
            return is_one_of(c.get_display(), display_block, display_inline_block, display_list_item,
                             display_table_cell, display_table_caption, display_flow_root);
        }
    }

    void html::html_tag::first_line_texts(std::vector<first_line_item>& out, std::vector<html_tag*>& blocks)
    {
        std::vector<html_tag*>         chain;
        bool                           stop = false, inline_seen = false;
        std::function<void(html_tag*)> walk = [&](html_tag* el) {
            for(const auto& child : el->children())
            {
                if(stop) return;
                if(child->is_comment()) continue;
                if(auto text = std::dynamic_pointer_cast<el_text>(child))
                {
                    out.push_back({child, chain});
                    if(!text->is_white_space()) inline_seen = true;
                    continue;
                }
                auto tag = dynamic_cast<html_tag*>(child.get());
                if(!tag || tag->rare().m_is_first_letter_box) continue;
                const auto& c = child->css();
                if(c.get_display() == display_none || c.get_float() != float_none ||
                   is_one_of(c.get_position(), element_position_absolute, element_position_fixed))
                {
                    continue;
                }
                if(c.get_display() == display_contents || (c.get_display() == display_inline && !child->is_replaced()))
                {
                    chain.push_back(tag);
                    walk(tag);
                    chain.pop_back();
                    continue;
                }
                if(is_one_of(c.get_display(), display_inline, display_inline_block, display_inline_table,
                             display_inline_flex, display_inline_grid) ||
                   child->is_replaced())
                {
                    inline_seen = true;
                    continue;
                }
                if(out.empty() && !inline_seen && block_container(c))
                {
                    blocks.push_back(tag);
                    chain.push_back(tag);
                    walk(tag);
                    chain.pop_back();
                    if(!out.empty() || inline_seen) stop = true;
                    continue;
                }
                stop = true;
            }
        };
        walk(this);
    }

    void html::html_tag::first_line_style(const std::vector<html_tag*>& chain, style& out) const
    {
        for(const auto& rule : rare().m_first_line_rules) out.combine(*rule);
        out.erase_properties([](string_id id) { return !first_line_property(id); });
        for(const html_tag* el : chain)
        {
            // own declarations beat ::first-line; inherit takes it only for inherited properties
            out.erase_properties([&](string_id id) {
                const property_value& v = el->cascaded_property(id);
                if(v.is<invalid>()) return false;
                const std::string& n         = _s(id);
                const bool         inherited = !n.starts_with("background") && !n.starts_with("text-decoration");
                return !inherited || (!v.is<inherit>() && !v.is<unset>());
            });
            if(el != this && !el->rare().m_first_line_rules.empty())
            {
                style inner;
                for(const auto& rule : el->rare().m_first_line_rules) inner.combine(*rule);
                inner.erase_properties([](string_id id) { return !first_line_property(id); });
                out.combine(inner);
            }
        }
    }

    namespace
    {
        bool break_follows(const std::shared_ptr<el_text>& text, size_t offset)
        {
            const std::string& whole = text->text();
            for(size_t i = offset; i < whole.size(); i++)
            {
                if(!isspace((unsigned char) whole[i])) return false;
            }
            element::ptr el = text;
            while(el)
            {
                auto parent = el->parent();
                if(!parent) return false;
                const auto& siblings = parent->children();
                auto        it       = std::find(siblings.begin(), siblings.end(), el);
                for(++it; it != siblings.end(); ++it)
                {
                    if((*it)->is_break()) return true;
                    if((*it)->is_comment() || (*it)->is_white_space()) continue;
                    return false;
                }
                if(parent->css().get_display() != display_inline) return false;
                el = parent;
            }
            return false;
        }
    }

    void html::html_tag::apply_first_line()
    {
        if(rare().m_first_line_rules.empty() || !block_container(css())) return;
        if(auto cover = rare().m_first_line_cover.lock())
        {
            auto c = dynamic_cast<html_tag*>(cover.get());
            if(c && !c->rare().m_first_line_rules.empty()) return;
        }
        if(m_rare_part) m_rare_part->m_first_line_cover.reset();
        auto doc = get_document();
        if(!doc) return;
        std::vector<first_line_item> texts;
        std::vector<html_tag*>       blocks;
        first_line_texts(texts, blocks);
        if(texts.empty()) return;
        if(rare().m_first_line_measured && rare().m_first_line_no_text) return;
        size_t last     = texts.size() - 1;
        size_t last_end = std::string::npos;
        if(rare().m_first_line_measured)
        {
            auto end = rare().m_first_line_end.lock();
            last     = texts.size();
            for(size_t i = 0; i < texts.size(); i++)
            {
                if(texts[i].text == end) last = i;
            }
            if(last == texts.size())
            {
                rare_w().m_first_line_measured = false;
                last                  = texts.size() - 1;
            } else
            {
                last_end = rare().m_first_line_end_offset;
            }
        }
        for(html_tag* b : blocks)
        {
            if(b->rare().m_first_line_rules.empty()) continue;
            b->rare_w().m_first_line_cover = shared_from_this();
            rare_w().m_first_line_covered.push_back(b->shared_from_this());
        }
        for(size_t i = 0; i <= last; i++)
        {
            auto text  = std::static_pointer_cast<el_text>(texts[i].text);
            auto owner = std::dynamic_pointer_cast<html_tag>(text->parent());
            if(!owner) continue;
            const std::string& whole = text->text();
            const size_t       bytes = i < last ? whole.size() : std::min(last_end, whole.size());
            // force a break so the unstyled rest doesn't join the line
            const bool line_break = i == last && rare().m_first_line_measured && (bytes < whole.size() || last + 1 < texts.size()) &&
                                    !break_follows(text, bytes);
            if(!bytes) continue;
            auto box                 = std::make_shared<html_tag>(doc);
            box->m_tag               = __tag_first_line_;
            box->rare_w().m_first_line_source = text;
            style decl;
            first_line_style(texts[i].chain, decl);
            auto piece = std::make_shared<el_text>(whole.substr(0, bytes), doc);
            if(text->uses_pieces()) piece->use_pieces();
            box->parent(owner);
            owner->m_children.insert(owner->m_children.find(texts[i].text.get()), box);
            piece->parent(box);
            box->m_children.push_back(piece);
            if(line_break)
            {
                auto br = std::make_shared<el_break>(doc);
                br->parent(box);
                box->m_children.push_back(br);
                static const style br_style = [] {
                    style s;
                    s.add("display: inline-block");
                    return s;
                }();
                br->add_style(br_style);
                br->set_initialized(true);
            }
            if(!decl.empty()) box->add_style(decl);
            box->set_initialized(true);
            box->compute_styles(true);
            text->set_first_line(bytes);
            text->compute_styles(false);
            rare_w().m_first_line_parts.push_back({box, text, bytes});
        }
    }

    void html::html_tag::release_first_line()
    {
        for(const auto& part : rare().m_first_line_parts)
        {
            if(auto box = part.box.lock())
            {
                bool drawn = false;
                for(const auto& ri : box->render_items()) drawn = drawn || !ri.expired();
                if(drawn)
                {
                    if(auto doc = get_document()) doc->pseudo_removed(shared_from_this());
                }
                if(auto owner = std::dynamic_pointer_cast<html_tag>(box->parent())) owner->m_children.remove(box);
                box->parent(nullptr);
            }
            if(auto text = std::dynamic_pointer_cast<el_text>(part.text.lock()))
            {
                if(text->first_line_bytes() == part.bytes)
                {
                    text->set_first_line(0);
                    text->compute_styles(false);
                }
            }
        }
        if(m_rare_part) m_rare_part->m_first_line_parts.clear();
        for(const auto& w : rare().m_first_line_covered)
        {
            if(auto b = std::dynamic_pointer_cast<html_tag>(w.lock())) { if(b->m_rare_part) b->m_rare_part->m_first_line_cover.reset(); }
        }
        if(m_rare_part) m_rare_part->m_first_line_covered.clear();
    }

    namespace
    {
        line_box* first_line_box(const std::shared_ptr<render_item>& ri)
        {
            if(auto ic = std::dynamic_pointer_cast<render_item_inline_context>(ri))
            {
                // a line with only a <br> has no items but counts
                if(!ic->line_boxes().empty()) return ic->line_boxes().front().get();
            }
            for(const auto& child : ri->children())
            {
                const auto& c = child->src_el()->css();
                if(c.get_display() == display_none || c.get_float() != float_none ||
                   is_one_of(c.get_position(), element_position_absolute, element_position_fixed))
                {
                    continue;
                }
                // includes anonymous blocks whose element is an inline
                const bool anonymous = std::dynamic_pointer_cast<render_item_inline_context>(child) && !block_container(c);
                if(!std::dynamic_pointer_cast<render_item_block>(child) || (!block_container(c) && !anonymous)) return nullptr;
                if(auto lb = first_line_box(child)) return lb;
                if(child->height() > 0_px) return nullptr;
            }
            return nullptr;
        }
    }

    void html::html_tag::first_line_blocks(std::vector<std::shared_ptr<element>>& out)
    {
        std::vector<first_line_item> texts;
        std::vector<html_tag*>       blocks;
        first_line_texts(texts, blocks);
        for(html_tag* b : blocks) out.push_back(b->shared_from_this());
    }

    bool html::html_tag::first_line_outdated()
    {
        if(rare().m_first_line_rules.empty() || !block_container(css())) return false;
        if(auto cover = rare().m_first_line_cover.lock())
        {
            auto c = dynamic_cast<html_tag*>(cover.get());
            if(c && !c->rare().m_first_line_rules.empty()) return false;
        }
        bool broken = false;
        for(const auto& part : rare().m_first_line_parts)
        {
            auto box  = part.box.lock();
            auto text = std::dynamic_pointer_cast<el_text>(part.text.lock());
            if(!box || !box->parent() || !text || text->first_line_bytes() != part.bytes) broken = true;
        }
        std::shared_ptr<render_item> ri;
        for(const auto& w : render_items())
        {
            if((ri = w.lock())) break;
        }
        if(!ri) return false;
        if(broken)
        {
            rare_w().m_first_line_measured = false;
            return true;
        }
        line_box* line = first_line_box(ri);
        if(!line) return false;
        const pixel_t width = line->line_right() - line->left();
        if(rare().m_first_line_measured && width != rare().m_first_line_width)
        {
            rare_w().m_first_line_measured = false;
            return true;
        }
        std::vector<first_line_item> texts;
        std::vector<html_tag*>       blocks;
        first_line_texts(texts, blocks);
        std::unordered_map<const element*, size_t> index;
        for(size_t i = 0; i < texts.size(); i++) index[texts[i].text.get()] = i;
        long   best     = -1;
        size_t best_end = 0;
        for(const auto& item : line->items())
        {
            auto iri = item->get_el();
            if(!iri) continue;
            render_text* rt = iri->as_text();
            if(!rt) continue;
            auto it = index.find(iri->src_el().get());
            if(it == index.end()) continue;
            auto   t = std::static_pointer_cast<el_text>(texts[it->second].text);
            size_t e = rt->is_fragment() ? rt->m_frag_end : rt->has_piece() ? rt->m_piece_end : t->display_text().size();
            if((long) it->second > best || ((long) it->second == best && e > best_end))
            {
                best     = (long) it->second;
                best_end = e;
            }
        }
        if(best < 0)
        {
            if(rare().m_first_line_measured) return false;
            rare_w().m_first_line_measured = true;
            rare_w().m_first_line_no_text  = true;
            rare_w().m_first_line_width    = width;
            return true;
        }
        if(rare().m_first_line_measured && rare().m_first_line_no_text)
        {
            rare_w().m_first_line_measured = false;
            rare_w().m_first_line_no_text  = false;
            return true;
        }
        auto                     t      = std::static_pointer_cast<el_text>(texts[best].text);
        std::shared_ptr<element> source = t;
        size_t                   offset = t->source_offset(best_end);
        if(auto box = std::dynamic_pointer_cast<html_tag>(t->parent()); box && box->m_tag == __tag_first_line_)
        {
            source = box->rare().m_first_line_source.lock();
            if(!source) return false;
        }
        if(!rare().m_first_line_measured)
        {
            rare_w().m_first_line_end        = source;
            rare_w().m_first_line_end_offset = offset;
            rare_w().m_first_line_width      = width;
            rare_w().m_first_line_measured   = true;
            return true;
        }
        if(source == rare().m_first_line_end.lock() && offset == rare().m_first_line_end_offset)
        {
            rare_w().m_first_line_tries = 0;
            return false;
        }
        // remeasure a few times at most
        if(++rare_w().m_first_line_tries > 3) return false;
        rare_w().m_first_line_measured = false;
        return true;
    }
} // namespace yurba::html
