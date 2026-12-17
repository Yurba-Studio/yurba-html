// html_tag: attributes, style sheets applied to an element, custom properties, style sharing, events,
// ::before/::after, adding and refreshing styles, presentational hints.
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>

#include "html.h"
#include "document.h"
#include "painted_renders.h"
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
    // [0] is bumped whenever any element's style attribute is set or removed, [1] whenever any attribute is. YurbaHTML-JS
    // reads them straight from memory (a typed array over them) to skip re-reading an element's style or class attribute
    // on every element.style or classList call; declared there.
    std::atomic<uint32_t> attr_generations[2] = {0, 0};

    const html_tag::rare_part& html_tag::empty_rare_part()
    {
        static const rare_part defaults;
        return defaults;
    }


    std::string html::html_tag::legacy_align(const char* value)
    {
        std::string v = lowcase(trim(std::string(value ? value : "")));
        if(v == "center" || v == "middle") return "-webkit-center";
        if(v == "left") return "-webkit-left";
        if(v == "right") return "-webkit-right";
        return v;
    }

    html::html_tag::html_tag(const std::shared_ptr<document>& doc) :
        element(doc)
    {
    }

    html::html_tag::html_tag(const element::ptr& parent, const std::string& style) :
        element(parent->get_document())
    {
        m_anonymous = true;
        html::style st;
        st.add(style);
        add_style(st);
        this->parent(parent);
        compute_styles();
    }

    bool html::html_tag::appendChild(const element::ptr& el)
    {
        if(el)
        {
            el->parent(shared_from_this());
            m_children.push_back(el);
            return true;
        }
        return false;
    }

    bool html::html_tag::insertBefore(const element::ptr& el, const element::ptr& before)
    {
        if(!el) return false;
        if(!before) return appendChild(el);
        auto it = m_children.find(before.get());
        if(it == m_children.end()) return false;
        el->parent(shared_from_this());
        m_children.insert(it, el);
        return true;
    }

    bool html::html_tag::removeChild(const element::ptr& el)
    {
        if(el && el->parent() == shared_from_this())
        {
            el->parent(nullptr);
            m_children.remove(el);
            return true;
        }
        return false;
    }

    void html::html_tag::remove_attr(const char* name)
    {
        if(!name) return;
        std::string lname = lowcase(name);
        if(m_attrs.erase(lname) == 0) return;
        attr_generations[1].fetch_add(1, std::memory_order_relaxed);
        if(lname == "style")
        {
            m_inline_changed = true;
            attr_generations[0].fetch_add(1, std::memory_order_relaxed);
        }
        if(lname == "class")
        {
            m_classes.clear();
        } else if(lname == "id")
        {
            m_id = empty_id;
        }
    }

    // selectors recreate pseudo-elements; form fields keep their internal elements
    void html::html_tag::reset_styles()
    {
        reset_styles_self();
        for(auto& el : m_children)
        {
            if(!keeps_style(el.get())) el->reset_styles();
        }
    }

    void html::html_tag::reset_styles_self()
    {
        m_used_styles.clear();
        m_master_styles = 0;
        m_style.clear();
        m_var_decls.clear();
        if(m_rare_part) m_rare_part->m_first_letter_rules.clear();
        release_first_letter();
        if(m_rare_part) m_rare_part->m_first_line_rules.clear();
        release_first_line();
        // the ancestor recreates its ::first-line boxes
        for(auto it = m_children.begin(); it != m_children.end();)
        {
            if((*it)->tag() != __tag_first_line_)
            {
                ++it;
                continue;
            }
            auto box = std::dynamic_pointer_cast<html_tag>(*it);
            if(auto text = box ? std::dynamic_pointer_cast<el_text>(box->rare().m_first_line_source.lock()) : nullptr)
            {
                text->set_first_line(0);
            }
            (*it)->parent(nullptr);
            it = m_children.erase(it);
        }
        if(!m_pseudo_children) return;
        m_pseudo_children = false;
        for(auto it = m_children.begin(); it != m_children.end();)
        {
            if((*it)->tag() == __tag_before_ || (*it)->tag() == __tag_after_)
            {
                // running animations move to the recreated pseudo-element
                auto old = std::dynamic_pointer_cast<html_tag>(*it);
                if(old && old->m_animations && !old->m_animations->empty())
                {
                    auto carry = std::make_shared<pseudo_carry>();
                    element_animations::snapshot(old->css(), carry->values);
                    carry->animations = std::move(old->m_animations);
                    carry->animations->m_registered = false;
                    rare_w().m_pseudo_carry[(*it)->tag() == __tag_before_ ? 0 : 1] = std::move(carry);
                }
                bool drawn = false;
                for(const auto& ri : (*it)->render_items()) drawn = drawn || !ri.expired();
                if(drawn)
                {
                    if(auto doc = get_document()) doc->pseudo_removed(shared_from_this());
                }
                (*it)->parent(nullptr);
                it = m_children.erase(it);
            } else
            {
                ++it;
            }
        }
    }

    void html::html_tag::clearRecursive()
    {
        for(auto& el : m_children)
        {
            el->clearRecursive();
            el->parent(nullptr);
        }
        m_children.clear();
    }

    string_id html_tag::id() const
    {
        return m_id;
    }

    string_id html_tag::tag() const
    {
        return m_tag;
    }

    const char* html_tag::get_tagName() const
    {
        return _s(m_tag).c_str();
    }

    void html_tag::set_tagName(const char* tag)
    {
        m_tag = _id(lowcase(tag));
    }

    void html_tag::set_attr(const char* _name, const char* _val)
    {
        if(_name && _val)
        {
            // a name already in lower case (nearly all) is used as it is, not copied
            std::string_view name(_name);
            std::string      lowered;
            if(std::any_of(name.begin(), name.end(), [](char c) { return c >= 'A' && c <= 'Z'; }))
            {
                lowered = lowcase(_name);
                name    = lowered;
            }
            // values keep their case: attribute selectors are case-sensitive even in quirks mode
            if(auto it = m_attrs.find(name); it != m_attrs.end()) it->second.assign(_val);
            else m_attrs[std::string(name)] = _val;
            attr_generations[1].fetch_add(1, std::memory_order_relaxed);
            if(name == "style")
            {
                m_inline_changed = true;
                attr_generations[0].fetch_add(1, std::memory_order_relaxed);
            }

            if(name == "class")
            {
                std::string val = _val;
                if(get_document()->mode() == quirks_mode)
                {
                    lcase(val);
                }
                m_classes.clear();
                for(const auto& cls : split_string(val, whitespace, "", ""))
                {
                    m_classes.push_back(_id(cls));
                }
            } else if(name == "id")
            {
                std::string val = _val;
                if(get_document()->mode() == quirks_mode)
                {
                    lcase(val);
                }
                m_id = _id(val);
            }
        }
    }

    const char* html_tag::get_attr(const char* name, const char* def) const
    {
        auto attr = m_attrs.find(name);
        if(attr != m_attrs.end())
        {
            return attr->second.c_str();
        }
        return def;
    }

    html::elements_list html::html_tag::select_all(const std::string& selector)
    {
        css_selector sel;
        sel.parse(selector, get_document()->mode());

        return select_all(sel);
    }

    html::elements_list html::html_tag::select_all(const css_selector& selector)
    {
        html::elements_list res;
        select_all(selector, res);
        return res;
    }

    void html::html_tag::select_all(const css_selector& selector, elements_list& res)
    {
        if(select(selector))
        {
            res.push_back(shared_from_this());
        }

        for(auto& el : m_children)
        {
            el->select_all(selector, res);
        }
    }

    html::element::ptr html::html_tag::select_one(const std::string& selector)
    {
        css_selector sel;
        sel.parse(selector, get_document()->mode());

        return select_one(sel);
    }

    html::element::ptr html::html_tag::select_one(const css_selector& selector)
    {
        if(select(selector))
        {
            return shared_from_this();
        }

        for(auto& el : m_children)
        {
            element::ptr res = el->select_one(selector);
            if(res)
            {
                return res;
            }
        }
        return nullptr;
    }

    // the filter holds the names of top and its ancestors; valid only for children of top
    struct ancestor_walk
    {
        css_ancestor_filter filter;
        const element*      top    = nullptr;
        bool                active = false;
    };
    static thread_local ancestor_walk t_walk;

    static void walk_names(const element* el, bool add)
    {
        const html_tag* tag = el ? el->as_html_tag() : nullptr;
        if(!tag) return;
        auto apply = [add](string_id id) {
            if(add) t_walk.filter.add(id);
            else t_walk.filter.remove(id);
        };
        apply(tag->tag());
        if(tag->id() != empty_id) apply(tag->id());
        for(string_id cls : tag->classes()) apply(cls);
    }

    void html::html_tag::apply_stylesheet(const html::css& stylesheet)
    {
        // a nested walk elsewhere gets its own filter; the outer one is restored after
        struct walk_guard
        {
            bool                           fresh;
            std::unique_ptr<ancestor_walk> saved;
            explicit walk_guard(const element::ptr& par) :
                fresh(!t_walk.active || t_walk.top != par.get())
            {
                if(!fresh) return;
                if(t_walk.active) saved = std::make_unique<ancestor_walk>(t_walk);
                t_walk.filter.clear();
                t_walk.active = true;
                t_walk.top    = par.get();
                for(auto p = par; p; p = p->parent()) walk_names(p.get(), true);
            }
            ~walk_guard()
            {
                if(!fresh) return;
                if(saved) t_walk = *saved;
                else t_walk.active = false;
            }
        };
        element::ptr par = parent();
        walk_guard   guard(par);
        apply_stylesheet_self(stylesheet);
        const element* saved_top = t_walk.top;
        walk_names(this, true);
        t_walk.top = this;
        for(auto& el : m_children)
        {
            if(el->css().get_display() != display_inline_text && !keeps_style(el.get()))
            {
                el->apply_stylesheet(stylesheet);
            }
        }
        walk_names(this, false);
        t_walk.top = saved_top;
    }

    // container sizes come from the last layout; no container means no match
    bool html::html_tag::container_queries_match(const css_selector& sel) const
    {
        if(!sel.containers())
        {
            return true;
        }
        for(const auto& query : *sel.containers())
        {
            const html_tag* container = nullptr;
            for(auto p = parent(); p && !container; p = p->parent())
            {
                auto tag = dynamic_cast<const html_tag*>(p.get());
                if(!tag)
                {
                    continue;
                }
                const auto& type = tag->m_style.get_property(_container_type_);
                if(!type.is<int>() || type.get<int>() == container_type_normal)
                {
                    continue;
                }
                if(!query.names.empty())
                {
                    const auto& names = tag->m_style.get_property(_container_name_);
                    if(!names.is<std::vector<std::string>>())
                    {
                        continue;
                    }
                    const auto& own = names.get<std::vector<std::string>>();
                    bool        named = std::any_of(query.names.begin(), query.names.end(), [&own](const std::string& n) {
                        return std::ranges::contains(own, n);
                    });
                    if(!named)
                    {
                        continue;
                    }
                }
                container = tag;
            }
            if(!container || !container->container_sized())
            {
                return false;
            }
            media_features features;
            features.type   = media_type_screen;
            features.width  = container->container_size().width;
            features.height = container->container_size().height;
            if(!query.condition.check(features))
            {
                return false;
            }
        }
        return true;
    }

    void html::html_tag::rule_candidates(const html::css& stylesheet, std::vector<int>& out) const
    {
        const html_tag* origin = this;
        // with shadow trees only this tree's rules can match (plus the shadow tree's :host rules for a host)
        const bool scoped = t_doc_shadow == 1;
        // the scopes of its tree's rules (a group's and its bases') and of its shadow tree's :host rules
        std::vector<int> scopes, host_scopes;
        if(scoped) add_rule_scopes(origin, scope_class_of(origin, origin->tree_scope()), scopes);
        else scopes.push_back(-2);
        if(const int host = scope_class_of(origin, origin->m_shadow_scope); host != 0) add_rule_scopes(origin, host, host_scopes);
        stylesheet.candidates(origin->m_id, {origin->m_classes.begin(), origin->m_classes.size()}, origin->m_tag, origin->m_attrs, _root_ in origin->m_pseudo_classes,
                              scopes, host_scopes, origin->m_slotted, out);
    }

    size_t html::html_tag::missing_rules(const html::css& stylesheet, const css_selector** first)
    {
        // ::before and ::after get their parent's rules, never their own (adobe.com: an ::after "missed" a :has() rule
        // on every load, and each time the whole page was restyled)
        if(m_tag == __tag_backdrop_ || m_tag == __tag_before_ || m_tag == __tag_after_) return 0;
        shadow_doc_guard shadow_doc(this);
        std::vector<int> candidates;
        rule_candidates(stylesheet, candidates);
        std::unordered_set<const css_selector*> used;
        for(const auto& us : m_used_styles) used.insert(us.m_selector.get());
        size_t missing = 0;
        for(int index : candidates)
        {
            const auto& sel = stylesheet.selectors()[static_cast<size_t>(index)];
            if(used.contains(sel.get()) || select(*sel, false) == select_no_match) continue;
            if(missing++ == 0 && first) *first = sel.get();
        }
        return missing;
    }

    void html::html_tag::apply_stylesheet_self(const html::css& stylesheet)
    {
        const html_tag* origin = this;
        if(m_tag == __tag_backdrop_)
        {
            origin = backdrop_origin(this);
            if(!origin) return;
        }
        shadow_doc_guard shadow_doc(this);
        std::vector<int> candidates;
        origin->rule_candidates(stylesheet, candidates);
        // ancestor name filter: during a walk it's ready, otherwise built here
        element::ptr par         = parent();
        const bool   walk_filter = t_walk.active && t_walk.top == par.get();
        css_bloom    ancestors;
        if(!walk_filter)
        {
            for(auto p = par; p; p = p->parent())
            {
                p->add_names(ancestors);
            }
        }
        for(int index : candidates)
        {
            const auto& sel = stylesheet.selectors()[static_cast<size_t>(index)];
            if(sel->m_ancestor_names && !(walk_filter ? t_walk.filter.may_have_all(sel->m_ancestor_names->ids)
                                                      : ancestors.may_have_all(sel->m_ancestor_names->bloom)))
            {
                continue;
            }
            // not for ::slotted() and ::part(): their compound is another element's
            if(!sel->m_cross_scope)
            {
                const css_element_selector r = sel->right();
                if(r.m_tag != star_id && r.m_tag != origin->m_tag)
                {
                    continue;
                }

                if(!r.m_attrs.empty())
                {
                    const auto& attr = r.m_attrs[0];
                    if(attr.type == select_class && !(attr.name in origin->m_classes))
                    {
                        continue;
                    }
                }
            }

            uint32_t apply = select(*sel, false);
            // the tree of the rule against the element's own: the shadow tree (:host), the slot's tree (::slotted())
            // or the tree around the shadow tree the element is in (::part())
            auto context_of = [this](const css_selector& rule_sel) {
                if(rule_sel.m_scope < 0) return context_own;
                const int rule = rule_tree(rule_sel);
                if(rule < 0 || rule == tree_scope()) return context_own;
                if(m_shadow_scope != 0 && rule == m_shadow_scope) return context_host;
                return m_slotted ? context_slot : context_part;
            };

            if(apply != select_no_match)
            {
                used_selector        used_item(sel, false);
                used_selector* const us = &used_item;
                // :host and ::slotted() rules lose to rules from the element's own tree
                struct context_guard
                {
                    rule_context saved = t_rule_context;
                    explicit context_guard(rule_context c) { t_rule_context = c; }
                    ~context_guard() { t_rule_context = saved; }
                } context(context_of(*sel));

                if(sel->is_media_valid() && container_queries_match(*sel) && (apply & select_match_first_line))
                {
                    if(!(apply & select_match_pseudo_class) || select(*sel, true))
                    {
                        rare_w().m_first_line_rules.push_back(sel->rule_style());
                        us->m_used = true;
                        if(!rare().m_first_line_registered)
                        {
                            rare_w().m_first_line_registered = true;
                            if(auto doc = get_document()) doc->add_first_line_owner(shared_from_this());
                        }
                    }
                } else if(sel->is_media_valid() && container_queries_match(*sel) && (apply & select_match_first_letter))
                {
                    if(!(apply & select_match_pseudo_class) || select(*sel, true))
                    {
                        rare_w().m_first_letter_rules.push_back(sel->rule_style());
                        us->m_used = true;
                    }
                } else if(sel->is_media_valid() && container_queries_match(*sel))
                {
                    auto apply_before_after = [&]() {
                        const auto& content_property = sel->rule_style()->get_property(_content_);
                        bool        content_none =
                            content_property.is<std::string>() && content_property.get<std::string>() == "none";
                        bool create =
                            !content_none && (sel->right().m_attrs.size() > 1 || sel->right().m_tag != star_id);

                        element::ptr el;
                        if(apply & select_match_with_after)
                        {
                            el = get_element_after(*sel->rule_style(), create);
                        } else if(apply & select_match_with_before)
                        {
                            el = get_element_before(*sel->rule_style(), create);
                        } else
                        {
                            return;
                        }
                        if(el)
                        {
                            if(!content_none)
                            {
                                el->add_style(*sel->rule_style());
                            } else
                            {
                                el->parent()->removeChild(el);
                            }
                        } else
                        {
                            if(!content_none)
                            {
                                queue_style(sel->rule_style());
                            }
                        }
                        us->m_used = true;
                    };

                    if(apply & select_match_pseudo_class)
                    {
                        if(select(*sel, true))
                        {
                            if((apply & (select_match_with_after | select_match_with_before)))
                            {
                                apply_before_after();
                            } else
                            {
                                queue_style(sel->rule_style());
                                us->m_used = true;
                            }
                        }
                    } else if((apply & (select_match_with_after | select_match_with_before)))
                    {
                        apply_before_after();
                    } else
                    {
                        queue_style(sel->rule_style());
                        us->m_used = true;
                    }
                }
                {
                    cascade_scratch scratch; // as the cascade in add_style
                    m_used_styles.edit().push_back(std::move(used_item));
                }
            }
        }
    }

    void html::html_tag::get_content_size(size& sz, pixel_t max_width)
    {
        sz.height = 0;
        if(css().get_display() == display_block)
        {
            sz.width = max_width;
        } else
        {
            sz.width = 0;
        }
    }

    void html::html_tag::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                                  const std::shared_ptr<render_item>& ri)
    {
        if(get_document()->text_mask_mode()) return;
        position pos  = ri->pos();
        pos.x        += x;
        pos.y        += y;

        draw_background(hdc, x, y, clip, ri);

        if(css().get_display() == display_list_item &&
           (css().get_list_style_type() != list_style_type_none || css().get_list_style_image() != ""))
        {
            if(css().get_overflow() > overflow_visible)
            {
                position border_box  = pos;
                border_box          += ri->get_paddings();
                border_box          += ri->get_borders();

                border_radiuses bdr_radius =
                    css().get_borders().radius.calc_percents(border_box.width, border_box.height);

                bdr_radius -= ri->get_borders();
                bdr_radius -= ri->get_paddings();

                get_document()->container()->set_clip(pos, bdr_radius);
            }

            draw_list_marker(hdc, pos, ri);

            if(css().get_overflow() > overflow_visible)
            {
                get_document()->container()->del_clip();
            }
        }

        if(css().get_outline_style() != border_style_none && css().get_outline_width().val() > 0)
        {
            position border_box = pos;
            border_box += ri->get_paddings();
            border_box += ri->get_borders();
            web_color color = css().get_outline_color();
            if(color.is_current_color) color = css().get_color();
            const pixel_t offset = static_cast<pixel_t>(css().get_outline_offset().val());
            // a ring of the given width whose outer edge is grow outside the border box
            auto ring = [&](pixel_t grow, pixel_t width, border_style style, web_color c) {
                position box = border_box;
                // rounded corners grow by the offset and width; square ones stay square
                border_radiuses radius = css().get_borders().radius.calc_percents(box.width, box.height);
                auto grow_corner = [grow](pixel_t& r) {
                    if(r > 0_px) r = std::max(0_px, r + grow);
                };
                grow_corner(radius.top_left_x);
                grow_corner(radius.top_left_y);
                grow_corner(radius.top_right_x);
                grow_corner(radius.top_right_y);
                grow_corner(radius.bottom_right_x);
                grow_corner(radius.bottom_right_y);
                grow_corner(radius.bottom_left_x);
                grow_corner(radius.bottom_left_y);
                box.x      -= grow;
                box.y      -= grow;
                box.width  += grow * 2;
                box.height += grow * 2;
                box.round(device_pixel_ratio());
                border side;
                side.width = width;
                side.style = style;
                side.color = c;
                borders outline;
                outline.left = outline.top = outline.right = outline.bottom = side;
                outline.radius = radius;
                get_document()->container()->draw_borders(hdc, outline, box, false);
            };
            if(css().get_outline_style() == outline_style_auto)
            {
                // Chrome's focus ring: 2px of the colour outside 1px of white, whatever the width
                ring(offset + 1_px, 1_px, border_style_solid, web_color(255, 255, 255));
                ring(offset + 3_px, 2_px, border_style_solid, color);
            } else
            {
                const pixel_t width = static_cast<pixel_t>(css().get_outline_width().val());
                ring(offset + width, width, static_cast<border_style>(css().get_outline_style()), color);
            }
        }
    }

    bool html_tag::get_custom_property(string_id name, css_token_vector& result) const
    {
        // @property: a value not of the registered type uses the initial value
        auto                       doc = get_document();
        const registered_property* reg = doc ? doc->get_registered_property(name) : nullptr;
        for(const html_tag* el = this; el;)
        {
            if(!el->animated_vars().empty())
            {
                auto it = el->animated_vars().find(name);
                if(it != el->animated_vars().end())
                {
                    result = it->second;
                    return true;
                }
            }
            const property_value& value = el->m_style.get_property(name);
            if(value.is<css_token_vector>())
            {
                // initial is guaranteed-invalid, so var() takes its fallback
                const auto& toks = value.get<css_token_vector>();
                const css_token* kw = nullptr;
                for(const auto& t : toks)
                {
                    if(t.type == WHITESPACE) continue;
                    if(kw || t.type != IDENT)
                    {
                        kw = nullptr;
                        break;
                    }
                    kw = &t;
                }
                if(kw)
                {
                    std::string k = lowcase(kw->ident());
                    bool inherit = k == "inherit" || ((k == "unset" || k == "revert" || k == "revert-layer") && !(reg && !reg->inherits));
                    if(k == "initial" || ((k == "unset" || k == "revert" || k == "revert-layer") && !inherit)) break;
                    if(inherit)
                    {
                        auto parent = el->m_parent.lock();
                        el          = dynamic_cast<const html_tag*>(parent.get());
                        continue;
                    }
                }
                result     = toks;
                bool valid = true;
                if(reg && reg->kind != registered_property::k_any &&
                   std::none_of(result.begin(), result.end(), [](const css_token& t) { return t.type == CV_FUNCTION; }))
                {
                    typed_value v;
                    valid = parse_typed_value(result, reg->kind, v, doc.get(), el->css().get_font_metrics());
                }
                if(valid) return true;
                break;
            }
            if(reg && !reg->inherits && !value.is<inherit>()) break;
            auto parent = el->m_parent.lock();
            el          = dynamic_cast<const html_tag*>(parent.get());
        }
        if(reg && !reg->initial.empty())
        {
            result = reg->initial;
            return true;
        }
        return false;
    }

    void html_tag::custom_property_names(std::vector<string_id>& out) const
    {
        for(const html_tag* el = this; el;)
        {
            for(const auto& v : el->animated_vars())
            {
                if(!std::ranges::contains(out, v.first)) out.push_back(v.first);
            }
            for(const auto& p : el->m_style.properties())
            {
                const std::string& n = _s(p.first);
                if(n.size() > 2 && n[0] == '-' && n[1] == '-' && !std::ranges::contains(out, p.first)) out.push_back(p.first);
            }
            auto parent = el->m_parent.lock();
            el          = dynamic_cast<const html_tag*>(parent.get());
        }
    }

    const property_value& html_tag::declared_logical(string_id name) const
    {
        const property_value& physical = m_style.get_property(name);
        auto own = [&](string_id id, int def, int (css_properties::*get)() const) {
            const property_value& v = m_style.get_property(id);
            if(v.is<int>()) return v.get<int>();
            if(v.is<initial>()) return def;
            auto p = parent();
            return p ? (p->css().*get)() : def;
        };
        // in a turned vertical flow the physical sides are turned later
        int    wm      = own(_writing_mode_, writing_mode_horizontal_tb, &css_properties::get_writing_mode);
        const bool rtl = own(_direction_, direction_ltr, &css_properties::get_direction) == direction_rtl;
        string_id other = style::logical_counterpart(name, wm, rtl);
        if(other == empty_id) return physical;
        const property_value& logical = m_style.get_property(other);
        if(logical.is<invalid>()) return physical;
        if(physical.is<invalid>() || style::beats(logical, physical)) return logical;
        return physical;
    }

    int html_tag::turned_flow_dir() const
    {
        auto dir = [](const css_properties& c) { return c.vertical_direction(); };
        const int d = dir(css());
        if(!d || is_one_of(css().get_position(), element_position_absolute, element_position_fixed)) return 0;
        element::ptr root;
        for(auto e = parent(); e; e = e->parent())
        {
            if(dir(e->css()) != d) break;
            auto pp = e->parent();
            if(!pp || dir(pp->css()) != d)
            {
                root = e;
                break;
            }
        }
        if(!root || root->is_root() || root->is_replaced()) return 0;
        if(!is_one_of(root->css().get_display(), display_block, display_inline_block, display_flex, display_inline_flex,
                      display_grid, display_inline_grid, display_list_item, display_table_cell, display_flow_root))
        {
            return 0;
        }
        return d;
    }

    bool html_tag::can_share_styles() const
    {
        if(m_animations || !m_counter_values.empty() || !m_styles_computed) return false;
        if(!css().get_animations().empty()) return false;
        if(css().get_field_sizing() == field_sizing_content) return false;
        return true;
    }

    void html_tag::share_pseudo_elements_from(const html_tag& src, const std::function<void(const element::ptr&)>& apply)
    {
        for(const auto& child : src.m_children)
        {
            bool before = child->tag() == __tag_before_;
            if(!before && child->tag() != __tag_after_) continue;
            auto pseudo = std::dynamic_pointer_cast<html_tag>(child);
            if(!pseudo) continue;
            element::ptr el = before ? add_pseudo_before(pseudo->m_style) : add_pseudo_after(pseudo->m_style);
            auto         tag = std::dynamic_pointer_cast<html_tag>(el);
            if(!tag) continue;
            tag->add_style(pseudo->m_style);
            tag->share_styles_from(*pseudo);
            tag->set_initialized(true);
            for(const auto& content : tag->children()) apply(content);
        }
    }

    void html_tag::share_styles_from(const html_tag& src)
    {
        if(m_rare_part) m_rare_part->m_has_results.clear();
        if(auto doc = get_document())
        {
            doc->note_style_change();
            doc->note_positioned_change();
        }
        m_style = src.m_style;
        m_var_decls = src.m_var_decls;
        m_used_styles     = src.m_used_styles;
        m_master_styles   = src.m_master_styles;
        m_css.share(src.m_css.shared());
        m_text_css        = src.m_text_css;
        m_styles_computed = true;
        if(auto doc = get_document(); doc && css().get_container_type() != container_type_normal) doc->note_container_element(this);
        m_layout_sig       = src.m_layout_sig;
        m_layout_sig_valid = src.m_layout_sig_valid;
        for_painted_renders(this, [](const std::shared_ptr<render_item>& ri) {
            ri->note_restyled();
            return true;
        });
    }

    void html_tag::add_animated_props()
    {
        if(animated_props().empty()) return;
        auto doc  = get_document();
        int  rank = m_style.cascade_rank();
        // animations override normal declarations
        m_style.set_cascade_rank(cascade_animation);
        for(const auto& [name, value] : animated_props())
        {
            const property_value& under = m_style.get_property(name);
            if(under.m_cascade != cascade_animation) rare_w().m_props_underlying[name] = under;
            m_style.add_property(name, value, "", false, doc ? doc->container() : nullptr);
        }
        m_style.set_cascade_rank(rank);
    }

    void html_tag::drop_animated_props()
    {
        std::vector<string_id> gone;
        for(const auto& [name, value] : m_style.properties())
        {
            if(value.m_cascade == cascade_animation && animated_props().find(name) == animated_props().end()) gone.push_back(name);
        }
        for(string_id name : gone)
        {
            const auto& under = rare().m_props_underlying;
            auto        it    = under.find(name);
            if(it != under.end())
            {
                m_style.set_parsed(name, it->second);
            } else
            {
                m_style.erase_properties([name](string_id n) { return n == name; });
            }
        }
    }

    bool html::html_tag::is_white_space() const
    {
        return false;
    }

    bool html::html_tag::presentational_attribute(const std::string& name) const
    {
        auto one_of = [&](std::initializer_list<const char*> names) {
            for(const char* n : names)
            {
                if(name == n) return true;
            }
            return false;
        };
        switch(m_tag)
        {
        case _img_:    return one_of({"width", "height", "border"});
        case _object_: return one_of({"width", "height", "border"});
        case _embed_:  return one_of({"width", "height"});
        case _iframe_: return one_of({"width", "height", "frameborder"});
        case _td_:
        case _th_:     return one_of({"width", "height", "background", "bgcolor", "align", "valign"});
        case _tr_:     return one_of({"height", "align", "valign", "bgcolor"});
        case _table_:  return one_of({"width", "height", "cellspacing", "border", "bgcolor"});
        case _font_:   return one_of({"color", "face", "size"});
        case _p_:
        case _div_:    return one_of({"align"});
        default:       return false;
        }
    }

    void html::html_tag::remake_presentational_hints()
    {
        // parse_attributes() writes the hints into the style of an element that has none yet: this one's is put
        // aside for the call
        style kept(m_style);
        m_style.clear();
        t_own_hints_only = true;
        parse_attributes();
        t_own_hints_only = false;
        if(m_style.empty()) m_hints.reset();
        else m_hints = std::make_unique<style>(m_style);
        m_style = kept;
    }

    void html::html_tag::parse_attributes()
    {
        if(m_tag == _img_ || m_tag == _object_)
        {
            const char* border = get_attr("border");
            char*       end    = nullptr;
            long        width  = border ? std::strtol(border, &end, 10) : -1;
            if(width >= 0 && end != border)
            {
                add_presentational_hint(_border_width_, std::to_string(width) + "px");
                add_presentational_hint(_border_style_, "solid");
            }
        }
        if(t_own_hints_only) return;
        for(auto& el : m_children)
        {
            if(!keeps_style(el.get())) el->parse_attributes();
        }
    }

    void html::html_tag::get_text(std::string& text) const
    {
        for(auto& el : m_children)
        {
            el->get_text(text);
        }
    }

    bool html::html_tag::is_body() const
    {
        return false;
    }

    void html::html_tag::set_data(const char* /*data*/) {}

    bool html::html_tag::on_mouse_over()
    {
        bool ret = false;

        element::ptr el = shared_from_this();
        while(el)
        {
            if(el->set_pseudo_class(_hover_, true))
            {
                ret = true;
            }
            if(el->top_layer_box()) break;
            el = el->parent();
        }

        return ret;
    }

    bool html::html_tag::on_mouse_leave()
    {
        bool ret = false;

        element::ptr el = shared_from_this();
        while(el)
        {
            if(el->set_pseudo_class(_hover_, false))
            {
                ret = true;
            }
            if(el->set_pseudo_class(_active_, false))
            {
                ret = true;
            }
            el = el->parent();
        }

        return ret;
    }

    bool html::html_tag::on_lbutton_down()
    {
        bool ret = false;

        element::ptr el = shared_from_this();
        while(el)
        {
            if(el->set_pseudo_class(_active_, true))
            {
                ret = true;
            }
            el = el->parent();
        }

        return ret;
    }

    bool html::html_tag::on_lbutton_up(bool is_click)
    {
        bool ret = false;

        element::ptr el = shared_from_this();
        while(el)
        {
            if(el->set_pseudo_class(_active_, false))
            {
                ret = true;
            }
            el = el->parent();
        }

        if(is_click)
        {
            // the container returns true to cancel the default action
            get_document()->click_element(shared_from_this());
        }

        return ret;
    }

    void html::html_tag::on_click()
    {
        auto doc = get_document();
        if(m_tag == _button_)
        {
            if(get_attr("disabled") || !doc) return;
            std::string type = lowcase(get_attr("type", "submit"));
            element::ptr form;
            for(auto el = parent(); el; el = el->parent())
            {
                if(el->tag() == _form_)
                {
                    form = el;
                    break;
                }
            }
            if(!form && get_attr("form") && doc->root())
            {
                for(const auto& f : doc->root()->select_all("form"))
                {
                    if(f->get_attr("id") && !strcmp(f->get_attr("id"), get_attr("form")))
                    {
                        form = f;
                        break;
                    }
                }
            }
            if(type == "reset") doc->reset_form(form);
            else if(type != "button") doc->request_submit(form, shared_from_this());
            return;
        }
        if(m_tag == _label_ && doc)
        {
            auto labelable = [](const element::ptr& el) {
                string_id tag = el->tag();
                if(tag == _input_) return !el->get_attr("type") || t_strcasecmp(el->get_attr("type"), "hidden") != 0;
                return tag == _select_ || tag == _textarea_ || tag == _button_ || tag == _meter_ ||
                       tag == _output_ || tag == _progress_;
            };
            element::ptr control;
            std::function<void(const element::ptr&, const char*)> find = [&](const element::ptr& el, const char* id) {
                if(control || el->is_text() || el->is_comment()) return;
                if(labelable(el) && (!id || (el->get_attr("id") && !strcmp(el->get_attr("id"), id))))
                {
                    control = el;
                    return;
                }
                for(const auto& child : el->children()) find(child, id);
            };
            if(const char* for_id = get_attr("for"))
            {
                if(doc->root()) find(doc->root(), for_id);
            } else
            {
                for(const auto& child : m_children) find(child, nullptr);
            }
            if(control)
            {
                if(auto ctl = dynamic_cast<el_control*>(control.get()))
                {
                    if(ctl->focusable())
                    {
                        doc->set_focus(control, false);
                        if(ctl->is_text_field())
                        {
                            ctl->set_selection(ctl->value().size(), ctl->value().size());
                            return;
                        }
                    }
                }
                doc->click_element(control);
                return;
            }
        }
        if(m_tag == _summary_ && doc)
        {
            element::ptr details = parent();
            if(details && details->tag() == _details_)
            {
                element::ptr first;
                for(const auto& child : details->children())
                {
                    if(child->tag() == _summary_)
                    {
                        first = child;
                        break;
                    }
                }
                if(first.get() == this)
                {
                    if(details->get_attr("open"))
                    {
                        details->remove_attr("open");
                    } else
                    {
                        details->set_attr("open", "");
                    }
                    doc->attribute_changed(details, "open", "", "");
                    if(doc->container()) doc->container()->on_control_event(details, "toggle");
                    return;
                }
            }
        }
        if(!is_root())
        {
            element::ptr el_parent = parent();
            if(el_parent)
            {
                el_parent->on_click();
            }
        }
    }

    bool html::html_tag::set_pseudo_class(string_id cls, bool add)
    {
        bool ret = false;
        if(add)
        {
            if(!std::ranges::contains(m_pseudo_classes, cls))
            {
                m_pseudo_classes.push_back(cls);
                ret = true;
            }
        } else
        {
            auto pi = std::find(m_pseudo_classes.begin(), m_pseudo_classes.end(), cls);
            if(pi != m_pseudo_classes.end())
            {
                m_pseudo_classes.erase(pi);
                ret = true;
            }
        }
        if(ret)
        {
            if(auto doc = get_document()) doc->note_state(shared_from_this(), cls, !add);
        }
        return ret;
    }

    bool html::html_tag::set_class(const char* pclass, bool add)
    {
        string_vector classes;
        bool          changed = false;

        split_string(pclass, classes, " ");
        // the classes as written (the attribute), not m_classes: quirks mode lowers those
        string_vector written;
        if(const char* cur = get_attr("class")) split_string(cur, written, whitespace);

        if(add)
        {
            for(auto& _class : classes)
            {
                if(!std::ranges::contains(written, _class))
                {
                    written.push_back(std::move(_class));
                    changed = true;
                }
            }
        } else
        {
            for(const auto& _class : classes)
            {
                auto end = std::remove(written.begin(), written.end(), _class);

                if(end != written.end())
                {
                    written.erase(end, written.end());
                    changed = true;
                }
            }
        }

        if(changed)
        {
            std::string class_string;
            join_string(class_string, written, " ");
            set_attr("class", class_string.c_str());

            return true;
        }
        return false;
    }

    bool html::html_tag::is_replaced() const
    {
        return false;
    }

    html::element::ptr html::html_tag::get_element_before(const style& style, bool create)
    {
        if(is_range_input()) return find_slider_part(__tag_slider_thumb_);
        if(m_tag == _progress_ || m_tag == _meter_)
        {
            auto meter = dynamic_cast<el_meter*>(this);
            return meter ? meter->part(__tag_meter_value_) : nullptr;
        }
        if(m_tag == _input_ || m_tag == _textarea_)
        {
            // a text field's "before" element is its ::placeholder
            const char* type      = get_attr("type");
            bool        checkable = m_tag == _input_ && type &&
                             (t_strcasecmp(type, "checkbox") == 0 || t_strcasecmp(type, "radio") == 0);
            if(!checkable) return find_placeholder();
        }
        // also stops recursion from img::after { content: url() } creating an img
        if(is_replaced())
        {
            return nullptr;
        }
        if(!m_children.empty())
        {
            if(m_children.front()->tag() == __tag_before_)
            {
                return m_children.front();
            }
        }
        if(create)
        {
            return add_pseudo_before(style);
        }
        return nullptr;
    }

    html::element::ptr html::html_tag::get_element_after(const style& style, bool create)
    {
        if(is_range_input()) return find_slider_part(__tag_slider_track_);
        if(m_tag == _progress_ || m_tag == _meter_)
        {
            auto meter = dynamic_cast<el_meter*>(this);
            return meter ? meter->part(__tag_meter_bar_) : nullptr;
        }
        if(is_replaced())
        {
            return nullptr;
        }
        if(!m_children.empty())
        {
            if(m_children.back()->tag() == __tag_after_)
            {
                return m_children.back();
            }
        }
        if(create)
        {
            return add_pseudo_after(style);
        }
        return nullptr;
    }

    // Called after each matched rule is combined: only a rule that declares a counter property applies the
    // counters again, or every later rule on the element would count once more.
    void html::html_tag::handle_counter_properties(const style& added)
    {
        if(!added.get_property(_counter_reset_).is<string_vector>() &&
           !added.get_property(_counter_increment_).is<string_vector>())
        {
            return;
        }
        const auto& reset_property = m_style.get_property(_counter_reset_);
        if(reset_property.is<string_vector>())
        {
            auto reset_function = [&](const string_id& name_id, const int value) { reset_counter(name_id, value); };
            parse_counter_tokens(reset_property.get<string_vector>(), 0, reset_function);
            return;
        }

        const auto& inc_property = m_style.get_property(_counter_increment_);
        if(inc_property.is<string_vector>())
        {
            auto inc_function = [&](const string_id& name_id, const int value) { increment_counter(name_id, value); };
            parse_counter_tokens(inc_property.get<string_vector>(), 1, inc_function);
            return;
        }
    }

    void html::html_tag::add_style(const style& style)
    {
        {
            // Most elements drop this cascade again for a shared copy (compute_styles), so it's built on the
            // scratch heap: the tab's heap gets only the ones that stay (style::rehome), without the holes.
            cascade_scratch scratch;
            if(style::inner_context(t_rule_context)) m_style.combine_inner_context(style, t_rule_context);
            else m_style.combine(style, t_rule_context);
        }
        handle_counter_properties(style);
    }

    void html::html_tag::queue_style(const style::ptr& rule)
    {
        m_style.queue(rule, t_rule_context);
        handle_counter_properties(*rule);
    }

    void html::html_tag::refresh_styles(bool recursive)
    {
        for(auto& el : m_children)
        {
            if(el->css().get_display() != display_inline_text &&
               (recursive || el->tag() == __tag_before_ || el->tag() == __tag_after_ ||
                (el->tag() == __tag_field_text_ && is_range_input())))
            {
                el->refresh_styles();
            }
        }

        m_style.clear();
        m_var_decls.clear();
        m_inline_changed = false;

        size_t index = 0;
        for(size_t used_index = 0; used_index < m_used_styles.size(); used_index++)
        {
            // held: the list may be shared, and the write below then gives this element its own
            const css_selector::ptr usel_selector = m_used_styles[used_index].m_selector;
            bool                    usel_used     = false;
            if(index++ == m_master_styles && m_hints)
            {
                m_style.combine(*m_hints);
            }
            if(usel_selector->is_media_valid() && container_queries_match(*usel_selector))
            {
                int apply = select(*usel_selector, false);

                if(apply != select_no_match && !(apply & (select_match_first_letter | select_match_first_line)))
                {
                    if(apply & select_match_pseudo_class)
                    {
                        if(select(*usel_selector, true))
                        {
                            if(apply & select_match_with_after)
                            {
                                element::ptr el = get_element_after(*usel_selector->rule_style(), false);
                                if(el)
                                {
                                    el->add_style(*usel_selector->rule_style());
                                }
                                usel_used = true;
                            } else if(apply & select_match_with_before)
                            {
                                element::ptr el = get_element_before(*usel_selector->rule_style(), false);
                                if(el)
                                {
                                    el->add_style(*usel_selector->rule_style());
                                }
                                usel_used = true;
                            } else
                            {
                                queue_style(usel_selector->rule_style());
                                usel_used = true;
                            }
                        }
                    } else if(apply & select_match_with_after)
                    {
                        element::ptr el = get_element_after(*usel_selector->rule_style(), false);
                        if(el)
                        {
                            el->add_style(*usel_selector->rule_style());
                        }
                        usel_used = true;
                    } else if(apply & select_match_with_before)
                    {
                        element::ptr el = get_element_before(*usel_selector->rule_style(), false);
                        if(el)
                        {
                            el->add_style(*usel_selector->rule_style());
                        }
                        usel_used = true;
                    } else
                    {
                        queue_style(usel_selector->rule_style());
                        usel_used = true;
                    }
                }
            }
            if(m_used_styles[used_index].m_used != usel_used) m_used_styles.edit()[used_index].m_used = usel_used;
        }
        if(m_hints && m_master_styles >= m_used_styles.size())
        {
            m_style.combine(*m_hints);
        }
    }

    const html::background* html::html_tag::get_background(bool own_only)
    {
        if(own_only)
        {
            if(css().get_bg().is_empty())
            {
                return nullptr;
            }
            return &css().get_bg();
        }

        if(css().get_bg().is_empty())
        {
            if(is_root())
            {
                for(const auto& el : m_children)
                {
                    if(el->is_body())
                    {
                        return el->get_background(true);
                    }
                }
            }
            return nullptr;
        }

        if(is_body())
        {
            element::ptr el_parent = parent();
            if(el_parent)
            {
                if(!el_parent->get_background(true))
                {
                    return nullptr;
                }
            }
        }

        return &css().get_bg();
    }

    std::string html_tag::dump_get_name()
    {
        if(m_tag == empty_id)
        {
            return "anon [html_tag]";
        }
        return _s(m_tag) + " [html_tag]";
    }

    void html_tag::map_to_pixel_length_property(string_id prop_name, const std::string& attr_value)
    {
        int n;
        if(html_parse_non_negative_integer(attr_value, n))
        {
            css_token tok(DIMENSION, static_cast<float>(n), css_number_integer, "px");
            m_style.add_property(prop_name, {tok});
        }
    }

    void html_tag::map_to_pixel_length_property_with_default_value(string_id prop_name, const std::string& attr_value,
                                                                   int default_value)
    {
        int n = default_value;
        html_parse_non_negative_integer(attr_value, n);
        css_token tok(DIMENSION, static_cast<float>(n), css_number_integer, "px");
        m_style.add_property(prop_name, {tok});
    }

    void html_tag::map_to_dimension_property(string_id prop_name, const std::string& attr_value)
    {
        float               x    = 0;
        html_dimension_type type = html_length;
        if(!html_parse_dimension_value(attr_value, x, type))
        {
            return;
        }

        css_token tok;
        if(type == html_length)
        {
            tok = {DIMENSION, x, css_number_number, "px"};
        } else
        {
            tok = {PERCENTAGE, x, css_number_number};
        }

        m_style.add_property(prop_name, {tok});
    }

    void html_tag::map_to_dimension_property_ignoring_zero(string_id prop_name, const std::string& attr_value)
    {
        float               x    = 0;
        html_dimension_type type = html_length;
        if(!html_parse_nonzero_dimension_value(attr_value, x, type))
        {
            return;
        }

        css_token tok;
        if(type == html_length)
        {
            tok = {DIMENSION, x, css_number_number, "px"};
        } else
        {
            tok = {PERCENTAGE, x, css_number_number};
        }

        m_style.add_property(prop_name, {tok});
    }

} // namespace yurba::html

bool yurba::html::html_tag::from_presentational_hint(string_id name) const
{
    if(!m_hints) return false;
    const property_value& hint = m_hints->get_property(name);
    if(hint.is<invalid>()) return false;
    // combine keeps a hint's cascade rank, which no rule of the cascade has
    return m_style.get_property(name).m_cascade == hint.m_cascade;
}

void yurba::html::html_tag::save_presentational_hints()
{
    if(!m_style.empty())
    {
        m_hints = std::make_unique<style>(m_style);
        m_style.clear();
    }
    for(auto& el : m_children)
    {
        if(auto tag = dynamic_cast<html_tag*>(el.get()); tag && !keeps_style(tag))
        {
            tag->save_presentational_hints();
        }
    }
}

void yurba::html::html_tag::apply_presentational_hints_self()
{
    m_master_styles = m_used_styles.size();
    if(m_hints)
    {
        m_style.combine(*m_hints);
    }
}

void yurba::html::html_tag::apply_presentational_hints()
{
    apply_presentational_hints_self();
    for(auto& el : m_children)
    {
        auto tag = dynamic_cast<html_tag*>(el.get());
        if(tag && !keeps_style(tag)) tag->apply_presentational_hints();
    }
}

void yurba::html::html_tag::draw_text_clipped_background(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                                                      const std::shared_ptr<render_item>& ri, const background* bg,
                                                      const std::vector<std::pair<int, background_layer>>& layers)
{
    document::ptr       doc       = get_document();
    document_container* container = doc->container();
    if(doc->text_mask_mode()) return;

    position bounds = layers.front().second.clip_box;
    for(const auto& layer : layers)
    {
        const position& b      = layer.second.clip_box;
        pixel_t         right  = std::max(bounds.right(), b.right());
        pixel_t         bottom = std::max(bounds.bottom(), b.bottom());
        bounds.x               = std::min(bounds.x, b.x);
        bounds.y               = std::min(bounds.y, b.y);
        bounds.width           = right - bounds.x;
        bounds.height          = bottom - bounds.y;
    }

    container->push_layer(hdc, 1.0f, nullptr, true, &bounds);
    for(const auto& layer : layers)
    {
        bg->draw_layer(hdc, layer.first, layer.second, container);
    }
    container->begin_mask(hdc);
    bool old_mode = doc->set_text_mask_mode(true);
    ri->draw_stacking_context(hdc, x, y, clip, ri->creates_stacking_context());
    doc->set_text_mask_mode(old_mode);
    container->pop_layer(hdc);
}

yurba::html::element::ptr yurba::html::html_tag::find_placeholder() const
{
    for(const auto& child : m_children)
    {
        if(child->tag() == __tag_placeholder_) return child;
        if(child->tag() == __tag_field_text_)
        {
            for(const auto& sub : child->children())
            {
                if(sub->tag() == __tag_placeholder_) return sub;
            }
        }
    }
    return nullptr;
}
