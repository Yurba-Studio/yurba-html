// html_tag computed styles: compute_styles and animations.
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
#include "painted_renders.h"

namespace yurba::html
{
    void html::html_tag::compute_styles(bool recursive)
    {
        // recompute without rebuild (inherited values changed) after the style attribute changed
        if(m_inline_changed && m_styles_computed) refresh_styles(false);
        const char*   style = get_attr("style");
        document::ptr doc   = get_document();
        document::style_cache_scope cache_scope(doc.get());
        m_text_css.reset();
        static const bool stats_on = getenv("YURBA_HTML_RESTYLE_STATS") != nullptr;
        if(stats_on)
        {
            std::string what = _s(m_tag);
            if(const char* c = get_attr("class")) what += "." + std::string(c).substr(0, 30);
            if(auto p = parent()) what += " in " + std::string(_s(p->tag()));
            document::note_computed(this, what);
        }

        std::shared_ptr<const inline_style_entry> inline_entry;
        if(style)
        {
            int rank = m_style.cascade_rank();
            m_style.set_cascade_rank(cascade_order(cascade_origin_author, cascade_unlayered));
            m_style.set_element_attached(true);
            {
                // parsed once per text (document::inline_style); the stored cascade ranks are the ones add() gives
                inline_entry = doc->inline_style(style);
                m_style.queue(inline_entry->parsed, context_own);
            }
            m_style.set_element_attached(false);
            m_style.set_cascade_rank(rank);
        }

        add_animated_props();
        if(m_style.queued() && m_style.vars_queued())
        {
            cascade_scratch scratch; // as the cascade in add_style
            m_style.build();
        }
        m_style.save_vars(m_var_decls.get_w());
        m_var_decls.shrink();

        // Matched properties cache: same rules, style attribute and parent style give the same style.
        // skipped wherever the style depends on more than that
        uint64_t cache_key = 0;
        bool     cacheable = false;
        auto     par       = parent();
        if(doc->style_cache_on() && par && !is_root() && !m_anonymous && m_tag != empty_id && m_tag != _body_ && animated_vars().empty() && animated_props().empty() &&
           !m_hints && par->css().get_display() != display_contents &&
           _s(m_tag)[0] != '-' && !get_attr("lang") && !get_attr("xml:lang"))
        {
            static const bool off = getenv("YURBA_HTML_NO_STYLE_CACHE") != nullptr;
            cacheable = !off;
        }
        static const std::shared_ptr<css_properties> no_parent;
        const std::shared_ptr<css_properties>& parent_css = par ? par->m_css.shared() : no_parent;
        // The parent by its values (css_properties::parent_value_key), not by address: elements whose parents were
        // restyled apart (cousins, a subtree shown again) share a style. Not for SVG elements or below a preserve-3d
        // parent, which read more of the parent; an entry stored by an element that declares inherit is matched by
        // address only (style_cache_entry::by_value).
        static const bool by_address = getenv("YURBA_HTML_STYLE_CACHE_BY_ADDRESS") != nullptr;
        const bool parent_by_value = cacheable && !by_address && parent_css && parent_css->extra().transform_style != 1 &&
                                     !dynamic_cast<const el_svg*>(this);
        const uint64_t parent_key = !cacheable ? 0 : parent_by_value ? parent_css->parent_value_key() : (uint64_t) (uintptr_t) parent_css.get();
        auto same_parent = [&](const style_cache_entry& e) {
            return e.parent == parent_css || (parent_by_value && e.by_value && e.parent_key == parent_key);
        };
        const int scope = tree_scope() * 4 + (m_shadow_scope != 0 ? 2 : 0) + (m_slotted ? 1 : 0);
        bool      hit   = false;
        const style_cache_entry* hit_entry = nullptr;
        // the same but for transform and z-index (inline_style_entry::near_text)
        const style_cache_entry* near_entry = nullptr;
        uint64_t                 near_key   = 0;
        const bool               near_ok    = inline_entry && inline_entry->has_near;
        uint64_t  hit_layout_sig = 0; // valid when sig_known
        bool      sig_known      = false;
        if(cacheable)
        {
            uint64_t h = 1469598103934665603ull;
            auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
            mix(parent_key);
            mix((uint64_t) m_tag);
            mix((uint64_t) scope);
            for(const auto& us : m_used_styles) mix(((uint64_t) (uintptr_t) us.m_selector.get()) * 2 + (us.m_used ? 1 : 0));
            if(near_ok)
            {
                uint64_t base = h;
                mix(std::hash<std::string_view>()(std::string_view(inline_entry->near_text)));
                mix(0x6e656172ull); // "near"
                near_key = h;
                h        = base;
            }
            if(style) mix(std::hash<std::string_view>()(std::string_view(style)));
            cache_key = h;
            auto& cache = doc->style_cache();
            auto  it    = cache.find(cache_key);
            if(it == cache.end() && near_ok)
            {
                auto nt = cache.find(near_key);
                if(nt != cache.end())
                {
                    const auto& e = nt->second;
                    if(e.is_near && !e.subst && same_parent(e) && e.tag == m_tag && e.scope == scope &&
                       e.replaced == is_replaced() && e.style_attr == inline_entry->near_text && e.selectors.same(m_used_styles))
                    {
                        near_entry = &e;
                        // transform and z-index aren't in the layout signature (css_properties::box_signature)
                        hit_layout_sig = e.layout_sig;
                        sig_known      = true;
                    }
                }
            }
            if(it != cache.end())
            {
                const auto& e  = it->second;
                bool        eq = same_parent(e) && e.tag == m_tag && e.scope == scope && e.replaced == is_replaced() &&
                          e.style_attr == (style ? style : "") && e.selectors.same(m_used_styles);
                // ancestors' custom properties aren't in the key
                bool stale = false;
                if(eq && e.subst) stale = !(eq = style::subst_vars_still(this, *e.subst));
                if(eq)
                {
                    hit_entry      = &e;
                    hit_layout_sig = e.layout_sig;
                    hit = sig_known = true;
                }
                // hash collision: compute without caching; an entry of a cousin that declares inherit is replaced
                cacheable = stale || (!eq && !e.by_value && e.parent != parent_css);
            }
            document::note_style_cache(hit || near_entry);
        }
        // a cache hit replays the var() substitution of the entry's element
        static const bool own_props = getenv("YURBA_HTML_NO_STYLE_SHARE") != nullptr;
        std::shared_ptr<style::subst_delta> delta;
        if(hit_entry && hit_entry->subst)
        {
            // what the shared declarations already have
            if(own_props) m_style.apply_delta(*hit_entry->subst);
        } else if(cacheable && !hit)
        {
            delta = std::make_shared<style::subst_delta>();
            if(!m_style.subst_vars(this, *delta)) delta.reset();
        } else
        {
            m_style.subst_vars(this);
        }
        // no transitions before the first frame: loading styles were never shown
        std::shared_ptr<pseudo_carry> carried;
        if(m_tag == __tag_before_ || m_tag == __tag_after_)
        {
            if(auto p = std::dynamic_pointer_cast<html_tag>(parent()))
            {
                if(p->m_rare_part) carried = std::move(p->m_rare_part->m_pseudo_carry[m_tag == __tag_before_ ? 0 : 1]);
            }
        }
        bool       had_style = (m_styles_computed || carried) && (doc->drawn() || m_style_read) && !doc->quiet_restyle();
        // The values before, for transitions: the style itself is kept (a reference), and only the properties with a
        // transition are read from it. Taking all of them first cost every restyled element (a map's markers) more
        // than the rest of its restyle.
        const anim_value*               old_values = nullptr;
        std::shared_ptr<css_properties> old_css;
        if(carried)
        {
            old_values = carried->values;
            if(!m_animations) m_animations = std::move(carried->animations);
        } else if(had_style)
        {
            old_css = m_css.shared();
        }

        // a transform changes the scroll container's overflow without a layout
        css_transform old_transform;
        const bool    check_transform = m_styles_computed && !m_animations && !m_renders.empty();
        if(check_transform) old_transform = css().get_transform();
        const int old_display = m_styles_computed ? (int) css().get_display() : -1;
        const uint64_t old_positioned = m_styles_computed ? css().positioned_key() : ~0ull;
        // the style before, whose transform near entries take over when it is the same
        std::shared_ptr<css_properties> prev_css;
        if(near_entry)
        {
            if(m_styles_computed) prev_css = old_css ? old_css : m_css.shared();
            // the rest of the style is the entry's; transform and z-index are this element's (a copy on the write)
            m_css.share(near_entry->result);
            // the entry's declarations with this element's transform and z-index, not a cascade of its own
            std::shared_ptr<props_map> spare;
            if(m_rare_part && m_rare_part->m_except_from == near_entry->props)
            {
                for(auto& m : m_rare_part->m_except_maps)
                {
                    if(m && m.use_count() == 1)
                    {
                        spare = std::move(m);
                        break;
                    }
                }
            }
            if(m_style.share_props_except(near_entry->props, near_entry->ua_values, near_entry->state, {_transform_, _z_index_},
                                          std::move(spare)))
            {
                auto& r = rare_w();
                if(r.m_except_from != near_entry->props)
                {
                    r.m_except_from = near_entry->props;
                    r.m_except_maps[0].reset();
                    r.m_except_maps[1].reset();
                }
                auto& slot = !r.m_except_maps[0] ? r.m_except_maps[0]
                           : !r.m_except_maps[1] ? r.m_except_maps[1]
                           : r.m_except_maps[0].use_count() == 1 ? r.m_except_maps[0] : r.m_except_maps[1];
                slot = m_style.shared_props();
            } else
            {
                {
                    cascade_scratch scratch; // as the cascade in add_style
                    m_style.build();
                }
                m_style.rehome();
            }
            m_used_styles = near_entry->selectors;
        } else if(hit_entry)
        {
            m_css.share(hit_entry->result);
            // the same rules gave the same declarations: one copy of both for all such elements
            m_used_styles = hit_entry->selectors;
            if(!own_props) m_style.share_props(hit_entry->props, hit_entry->ua_values, hit_entry->state);
            else
            {
                {
                    cascade_scratch scratch; // as the cascade in add_style
                    m_style.build();
                }
                m_style.rehome();
            }
        } else
        {
            // this element keeps what it built: off the scratch heap
            {
                cascade_scratch scratch; // as the cascade in add_style
                m_style.build();
            }
            m_style.rehome();
            m_used_styles.rehome();
        }
        // off the near path: its maps go
        if(!near_entry && m_rare_part && m_rare_part->m_except_from)
        {
            m_rare_part->m_except_from.reset();
            m_rare_part->m_except_maps[0].reset();
            m_rare_part->m_except_maps[1].reset();
        }
        if(near_entry) m_css->compute_transform_and_z(this, doc, prev_css.get());
        else if(!hit) m_css->compute(this, doc);
        if(css().get_container_type() != container_type_normal) doc->note_container_element(this);
        // An element that declares or substitutes a property registered with @property isn't stored (its typed
        // value may need more than the key has). The others are: YouTube has one @property rule, and with it no
        // element of the page shared a style; new content took three times as long to style as in Chrome.
        if(cacheable && !doc->registered_properties().empty())
        {
            for(const auto& p : m_style.properties())
            {
                if(doc->get_registered_property(p.first)) cacheable = false;
            }
            if(delta)
            {
                for(const auto& v : delta->vars)
                {
                    if(doc->get_registered_property(v.first)) cacheable = false;
                }
            }
        }
        if(cacheable && !near_entry && doc->style_cache_on())
        {
            style_cache_entry e;
            e.parent = parent_css;
            e.parent_key = parent_key;
            e.by_value   = parent_by_value;
            // inherit reads any of the parent's values, not only those in the key
            if(e.by_value)
            {
                for(const auto& p : m_style.properties())
                {
                    if(p.second.is<inherit>()) e.by_value = false;
                }
                if(const auto& ua = m_style.shared_ua_values())
                {
                    for(const auto& p : *ua)
                    {
                        if(p.second.is<inherit>()) e.by_value = false;
                    }
                }
            }
            e.selectors  = m_used_styles;
            e.props      = m_style.shared_props();
            e.ua_values  = m_style.shared_ua_values();
            e.state      = m_style.state();
            e.style_attr = style ? style : "";
            e.tag        = m_tag;
            e.replaced   = is_replaced();
            e.scope      = scope;
            e.result     = m_css.shared();
            e.layout_sig = css().layout_signature();
            e.subst      = std::move(delta);
            hit_layout_sig = e.layout_sig;
            sig_known      = true;
            const bool near_too = near_ok && !e.subst;
            if(near_too)
            {
                style_cache_entry n;
                n.parent     = e.parent;
                n.parent_key = e.parent_key;
                n.by_value   = e.by_value;
                n.selectors  = e.selectors;
                n.props      = e.props;
                n.ua_values  = e.ua_values;
                n.state      = e.state;
                n.style_attr = inline_entry->near_text;
                n.tag        = e.tag;
                n.replaced   = e.replaced;
                n.scope      = e.scope;
                n.result     = e.result;
                n.layout_sig = e.layout_sig;
                n.is_near    = true;
                doc->style_cache().insert_or_assign(near_key, std::move(n));
            }
            doc->style_cache().insert_or_assign(cache_key, std::move(e));
        }
        if(is_root()) doc->clear_style_cache();
        if(old_display != -1 && old_display != (int) css().get_display()) m_display_changed = true;
        m_styles_computed = true;
        m_style_epoch++;
        doc->note_style_change();
        if(css().positioned_key() != old_positioned) doc->note_positioned_change();
        if(check_transform)
        {
            const auto& tf   = css().get_transform();
            bool        same = tf.size() == old_transform.size();
            for(size_t i = 0; same && i < tf.size(); i++)
            {
                const auto &a = tf[i], &b = old_transform[i];
                same = a.kind == b.kind && a.tx.val() == b.tx.val() && a.tx.units() == b.tx.units() &&
                       a.ty.val() == b.ty.val() && a.ty.units() == b.ty.units() && !memcmp(a.v, b.v, sizeof(a.v));
            }
            if(!same)
            {
                run_on_renderers([&doc](const std::shared_ptr<render_item>& ri) {
                    for(auto p = ri->parent(); p; p = p->parent())
                    {
                        if(p->has_auto_scrollbars() || p->get_scroll_view())
                        {
                            if(p->is_root()) break;
                            // Without auto scrollbars only the scroll extent changes, so nothing is laid out. YouTube's
                            // progress bar scales its parts inside an overflow: hidden list on every tick, and each
                            // tick laid the player out again.
                            if(!p->has_auto_scrollbars()) doc->note_scroll_extent(p);
                            else p->mark_layout_dirty();
                            break;
                        }
                    }
                    return true;
                });
            }
        }
        for_painted_renders(this, [](const std::shared_ptr<render_item>& ri) {
            ri->note_restyled();
            return true;
        });
        {
            uint64_t sig = sig_known ? hit_layout_sig : css().layout_signature();
            if(m_layout_sig_valid && sig != m_layout_sig) m_layout_style_changed = true;
            m_layout_sig       = sig;
            m_layout_sig_valid = true;
        }

        // the style already has the new values, so the old ones come from the first style
        bool custom_transitions = false;
        if(!doc->registered_properties().empty())
        {
            for(const auto& tr : css().get_transitions())
            {
                if(tr.property == "all" || tr.property.starts_with("--")) custom_transitions = true;
            }
        }
        const bool has_transitions = !css().get_transitions().empty();
        if(m_animations || !css().get_animations().empty() || (had_style && has_transitions) ||
           custom_transitions)
        {
            double now = doc->animation_time();
            if(!m_animations) m_animations.reset(new element_animations());
            m_animations->style_changed(this, had_style ? old_values : nullptr, now, had_style ? old_css.get() : nullptr);
            if(had_style && css().get_display() != display_none && (has_transitions || rare().m_written_props))
                m_animations->written_transitions_changed(this, rare().m_written_props.get(), now);
            if(m_animations->empty() && animated_props().empty())
            {
                m_animations.reset();
                if(m_rare_part) m_rare_part->m_animated_vars.clear();
            } else
            {
                m_animations->apply(this, now);
                // added right away so a script reads them; one no longer written goes now too (transition: none)
                if(m_animations->m_props_changed)
                {
                    m_animations->m_props_changed = false;
                    if(m_animations->m_props_removed)
                    {
                        m_animations->m_props_removed = false;
                        drop_animated_props();
                    }
                    add_animated_props();
                    m_style.subst_vars(this);
                    m_css->compute(this, doc);
                    m_animations->apply(this, now);
                }
                doc->add_animated(std::static_pointer_cast<html_tag>(shared_from_this()));
                if(m_animations->has_scroll_timelines()) doc->add_scroll_animated(std::static_pointer_cast<html_tag>(shared_from_this()));
                // so a size read right after starting the animation sees it
                uint64_t sig = css().layout_signature();
                if(m_layout_sig_valid && sig != m_layout_sig) m_layout_style_changed = true;
                m_layout_sig = sig;
            }
        }
        if(has_transitions) rare_w().m_written_props = m_style.shared_props();
        else if(m_rare_part) m_rare_part->m_written_props.reset();
        if(m_hidden_stale && css().get_display() != display_none) doc->note_unhidden(shared_from_this());
        // shown again: the restyle that shows it recomputes the children (their parent's display changed)
        if(m_children_skipped && css().get_display() != display_none) m_children_skipped = false;

        if(recursive)
        {
            for(const auto& el : m_children)
            {
                if(!keeps_style(el.get())) el->compute_styles();
            }
            if(m_rare_part)
            {
                m_rare_part->m_pseudo_carry[0].reset();
                m_rare_part->m_pseudo_carry[1].reset();
            }
        }
    }

    element_animations* html_tag::scripted_animations()
    {
        if(!m_animations)
        {
            m_animations.reset(new element_animations());
            m_animations->style_changed(this, nullptr, get_document()->animation_time());
        }
        return m_animations.get();
    }

    bool html_tag::is_animated() const
    {
        return element::is_animated() || (m_animations && !m_animations->empty());
    }

    bool html_tag::update_animations(double now, const std::function<void(const position&)>& redraw_box,
                                     bool& layers_changed)
    {
        if(!m_animations) return false;
        auto is_layer = [this]() { return css().get_opacity() < 1.0f || !css().get_transform().empty(); };
        bool       was_layer      = is_layer();
        web_color  old_color      = css().get_color();
        visibility old_visibility = css().get_visibility();
        std::vector<position> boxes;
        auto add_box = [&](const position& pos) { boxes.push_back(pos); };
        for_painted_renders(this, [&](const std::shared_ptr<render_item>& ri) {
            ri->get_rendering_boxes(add_box);
            return true;
        });

        m_animations->start_pending(now);
        std::map<string_id, std::string> vars_before;
        for(const auto& [name, tokens] : animated_vars()) vars_before.emplace(name, get_repr(tokens));
        uint64_t changed = 0;
        bool     applied = m_animations->apply(this, now, &changed);
        if(m_animations->m_custom_changed || m_animations->m_props_changed)
        {
            const bool vars_only = !m_animations->m_props_changed;
            m_animations->m_custom_changed = false;
            m_animations->m_props_changed  = false;
            m_animations->m_props_removed  = false;
            auto self = shared_from_this();
            if(auto doc = get_document())
            {
                std::set<std::string> names;
                if(vars_only)
                {
                    for(const auto& [name, text] : vars_before)
                    {
                        auto it = animated_vars().find(name);
                        if(it == animated_vars().end() || get_repr(it->second) != text) names.insert(_s(name));
                    }
                    for(const auto& [name, tokens] : animated_vars())
                    {
                        if(!vars_before.contains(name)) names.insert(_s(name));
                    }
                }
                if(!vars_only || !doc->restyle_animated_vars(self, names)) doc->refresh_style(self, true);
            }
            if(!m_animations) return false;
        }
        const bool effects_only = (changed & ~((uint64_t(1) << ap_opacity) | (uint64_t(1) << ap_transform))) == 0;
        if(applied && effects_only && css().get_color() == old_color && css().get_visibility() == old_visibility)
        {
            // the host composites this layer; nothing repaints
            auto doc = get_document();
            if(doc && doc->composited_effects(this))
            {
                for(const auto& weak_ri : m_renders)
                {
                    if(auto ri = weak_ri.lock()) ri->invalidate_ink();
                }
                doc->note_effect_change(shared_from_this());
                if(is_layer() != was_layer) layers_changed = true;
                return m_animations->is_running(now);
            }
        }
        if(applied && (changed & ap_layout_mask))
        {
            if(auto doc = get_document()) doc->mark_layout_dirty(shared_from_this());
        }
        if(applied)
        {
            invalidate_paint(effects_only);
            for_painted_renders(this, [&](const std::shared_ptr<render_item>& ri) {
                ri->invalidate_ink();
                ri->get_rendering_boxes(add_box);
                return true;
            });
            for(size_t i = 0; i < boxes.size(); i++)
            {
                for(size_t j = i + 1; j < boxes.size(); j++)
                {
                    if(boxes[i].does_intersect(&boxes[j]))
                    {
                        pixel_t left   = std::min(boxes[i].left(), boxes[j].left());
                        pixel_t top    = std::min(boxes[i].top(), boxes[j].top());
                        pixel_t right  = std::max(boxes[i].right(), boxes[j].right());
                        pixel_t bottom = std::max(boxes[i].bottom(), boxes[j].bottom());
                        boxes[i]       = position(left, top, right - left, bottom - top);
                        boxes.erase(boxes.begin() + j);
                        j = i;
                    }
                }
            }
            bool shown = true;
            for(auto p = parent(); p && shown; p = p->parent())
            {
                if(p->css().get_opacity() <= 0) shown = false;
            }
            if(shown)
            {
                for(const auto& box : boxes) redraw_box(box);
            }
            if(css().get_color() != old_color || css().get_visibility() != old_visibility)
            {
                if(auto doc = get_document()) doc->invalidate_content();
                propagate_animated_values(old_color, old_visibility);
            }
            if(is_layer() != was_layer) layers_changed = true;
        }
        return m_animations->is_running(now);
    }

    void html_tag::propagate_animated_values(web_color old_color, visibility old_visibility)
    {
        for(const auto& child : m_children)
        {
            auto tag = dynamic_cast<html_tag*>(child.get());
            if(!tag) continue;
            web_color  child_color      = tag->css().get_color();
            visibility child_visibility = tag->css().get_visibility();
            bool       changed          = false;
            if(child_color == old_color && !tag->m_style.get_property(_color_).is<web_color>())
            {
                tag->m_css->set_color(css().get_color());
                changed = true;
            }
            if(child_visibility == old_visibility && !tag->m_style.get_property(_visibility_).is<int>())
            {
                tag->m_css->set_visibility(css().get_visibility());
                changed = true;
            }
            if(changed) tag->propagate_animated_values(child_color, child_visibility);
        }
    }
} // namespace yurba::html
