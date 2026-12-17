// render_item repaint areas: layout damage, ink bounds, damage marks, painted bounds.
#include <chrono>
#include "render_item.h"
#include "render_inline.h"
#include "render_inline_context.h"
#include "line_box.h"
#include "html_tag.h"
#include "el_control.h"
#include "el_svg.h"
#include "document.h"
#include "document_container.h"
#include "types.h"
#include <algorithm>
#include <cmath>
#include <typeinfo>

#include "render_item_util.h"

void yurba::html::layout_damage::add(const position& r, bool in_fixed)
{
    if(full || quiet || r.width <= 0_px || r.height <= 0_px) return;
    adds++;
    if(touched_layers)
    {
        // consecutive areas are mostly in the same boxes
        for(const render_item* ri : roots)
        {
            const element* el   = ri->src_el().get();
            auto           from = touched_layers->size() > 8 ? touched_layers->end() - 8 : touched_layers->begin();
            if(std::find(from, touched_layers->end(), el) == touched_layers->end()) touched_layers->push_back(el);
        }
    }
    if(r.width >= 1000000_px || r.height >= 1000000_px)
    {
        set_full("unbounded area", adding);
        return;
    }
    position d = r;
    if(in_fixed)
    {
        d.x += viewport.left();
        d.y += viewport.top();
    }
    // too many areas: merge them into one bounding area
    if(out->size() >= 256)
    {
        position all = (*out)[0];
        for(const auto& b : *out) unite(all, b);
        unite(all, d);
        out->assign(1, all);
        return;
    }
    out->push_back(d);
}

static bool paints_nothing_itself(const yurba::html::render_item& ri)
{
    using namespace yurba::html;
    const auto& el = ri.src_el();
    const auto& c  = ri.css();
    if(!ri.is_visible()) return true;
    if(!is_one_of(c.get_display(), display_block, display_flex, display_grid, display_inline_block, display_inline_flex,
                  display_inline_grid))
    {
        return false;
    }
    if(el->is_replaced() || el->is_text() || is_one_of(el->tag(), _input_, _select_, _textarea_, _button_, _html_, _body_))
    {
        return false;
    }
    if(!c.get_bg().is_empty() || !c.get_box_shadows().empty() || c.get_border_image().is_set() ||
       !c.get_backdrop_filter().empty())
    {
        return false;
    }
    const auto& bd = c.get_borders();
    if((bd.left.width.val() > 0 && bd.left.style > border_style_hidden) ||
       (bd.right.width.val() > 0 && bd.right.style > border_style_hidden) ||
       (bd.top.width.val() > 0 && bd.top.style > border_style_hidden) ||
       (bd.bottom.width.val() > 0 && bd.bottom.style > border_style_hidden))
    {
        return false;
    }
    if(c.get_outline_style() > border_style_hidden && c.get_outline_width().val() > 0) return false;
    if(c.overflow_x() != overflow_visible || c.overflow_y() != overflow_visible) return false;
    if(c.is_multicol() && c.get_column_rule_style() > border_style_hidden) return false;
    return true;
}

namespace
{
    struct box_span
    {
        const yurba::html::position* first;
        size_t                     count;
        const yurba::html::position* begin() const { return first; }
        const yurba::html::position* end() const { return first + count; }
    };
} // namespace

yurba::html::position yurba::html::render_item::self_ink_bounds(bool& unbounded)
{
    // so an empty full-screen layer isn't repainted when a child changes
    unbounded     = false;
    if(paints_nothing_itself(*this)) return position();
    bool is_inline = src_el()->css().get_display() == display_inline;
    position box  = m_pos;
    box          += bx().m_padding;
    box          += bx().m_borders;
    position ink  = box;
    bool     empty = false;
    auto add = [&](const position& b) {
        if(empty)
        {
            ink   = b;
            empty = false;
            return;
        }
        unite(ink, b);
    };
    // one box without a heap block unless the item is an inline box
    std::vector<position> inline_boxes;
    if(is_inline)
    {
        empty = true;
        for_inline_boxes([&](const position& b, bool, bool) {
            inline_boxes.push_back(b);
            add(b);
            return true;
        });
        if(empty) return position();
    }
    const box_span boxes = is_inline ? box_span{inline_boxes.data(), inline_boxes.size()} : box_span{&box, 1};
    if(src_el()->is_text() || is_inline)
    {
        pixel_t gy = css().get_font_size() * 0.35f;
        pixel_t gx = css().get_font_size() * 0.2f;
        for(const auto& bx : boxes)
        {
            add(position(bx.x - gx, bx.y - gy, bx.width + gx * 2, bx.height + gy * 2));
        }
    }
    for(const auto& sh : css().get_box_shadows())
    {
        if(sh.inset) continue;
        pixel_t extent = sh.blur.calc_percent(0_px) + sh.spread.calc_percent(0_px);
        for(const auto& bx : boxes)
        {
            position b  = bx;
            b.x        += sh.x.calc_percent(0_px) - extent;
            b.y        += sh.y.calc_percent(0_px) - extent;
            b.width    += extent * 2_px;
            b.height   += extent * 2_px;
            add(b);
        }
    }
    if(css().get_outline_style() != border_style_none && css().get_outline_width().val() > 0)
    {
        pixel_t grow = static_cast<pixel_t>(std::max(0.0f, css().get_outline_offset().val()) + css().get_outline_width().val()) + 1_px;
        for(const auto& bx : boxes)
        {
            add(position(bx.x - grow, bx.y - grow, bx.width + grow * 2_px, bx.height + grow * 2_px));
        }
    }
    if(src_el()->is_text() || is_inline)
    {
        for(const auto& sh : css().get_text_shadows())
        {
            pixel_t blur = sh.blur.calc_percent(0_px) * 3_px;
            pixel_t dx = sh.x.calc_percent(0_px), dy = sh.y.calc_percent(0_px);
            pixel_t gy = css().get_font_size() * 0.35f, gx = css().get_font_size() * 0.2f;
            for(const auto& bx : boxes)
            {
                add(position(bx.x + dx - blur - gx, bx.y + dy - blur - gy, bx.width + (blur + gx) * 2_px,
                             bx.height + (blur + gy) * 2_px));
            }
        }
    }
    if(css().get_display() == display_list_item)
    {
        pixel_t  marker = css().get_font_size() * 8_px;
        position b      = box;
        b.x            -= marker;
        b.width        += marker;
        add(b);
    }
    // Antialiasing
    ink.x      -= 1_px;
    ink.y      -= 1_px;
    ink.width  += 2_px;
    ink.height += 2_px;
    return ink;
}

bool yurba::html::render_item::subtree_invisible() const
{
    if(css().get_visibility() == visibility_visible) return false;
    for(const auto& child : m_children)
    {
        if(!child->m_skip && child->src_el()->css().get_display() != display_none && !child->subtree_invisible()) return false;
    }
    return true;
}

uint64_t yurba::html::render_item::filter_content_version() const
{
    uint64_t h     = 1469598103934665603ull;
    auto     mix   = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    auto     mixf  = [&mix](pixel_t v) {
        float    f = static_cast<float>(v);
        uint32_t b = 0;
        memcpy(&b, &f, sizeof(b));
        mix(b);
    };
    int  boxes = 0;
    // A restyle bumps the element's style epoch, a repaint of it or of something under it its paint version, a new
    // SVG source the SVG's source version; geometry is each box's own. Whatever else can change pixels (text and
    // its selection, images, canvases, scrolling, animations) gives up.
    std::function<bool(const render_item*)> walk = [&](const render_item* ri) {
        if(++boxes > 32) return false;
        const auto& el = ri->src_el();
        if(!el || el->is_text() || el->is_animated() || ri->has_scrollbars()) return false;
        auto tag = el->as_html_tag();
        if(!tag) return false;
        if(el->is_replaced())
        {
            auto svg = dynamic_cast<const el_svg*>(el.get());
            if(!svg || !svg->foreign_objects().empty()) return false;
            mix(svg->source_version());
        }
        const auto& bg = el->css().get_bg();
        for(const auto& img : bg.m_image)
        {
            if(img.type == image::type_url) return false;
        }
        mix(ri->m_serial);
        mix(tag->style_epoch());
        mix(el->paint_version());
        mixf(ri->m_pos.x);
        mixf(ri->m_pos.y);
        mixf(ri->m_pos.width);
        mixf(ri->m_pos.height);
        mixf(ri->bx().m_padding.left);
        mixf(ri->bx().m_padding.top);
        mixf(ri->bx().m_padding.right);
        mixf(ri->bx().m_padding.bottom);
        mixf(ri->bx().m_borders.left);
        mixf(ri->bx().m_borders.top);
        mixf(ri->bx().m_borders.right);
        mixf(ri->bx().m_borders.bottom);
        for(const auto& child : ri->m_children)
        {
            if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;
            if(!walk(child.get())) return false;
        }
        mix(0x2f); // end of the children
        return true;
    };
    if(!walk(this)) return 0;
    return h ? h : 1;
}

size_t yurba::html::render_item::subtree_paint_signature() const
{
    const auto& c   = src_el()->css();
    size_t      sig = 0;
    auto        mix = [&](size_t v) { sig = sig * 1000003u ^ v; };
    float       opacity = c.get_opacity();
    uint32_t    bits    = 0;
    memcpy(&bits, &opacity, sizeof(bits));
    mix(bits);
    mix(c.get_transform().size());
    mix(c.get_filter().size());
    mix((size_t) c.get_mix_blend_mode());
    mix((size_t) c.get_position());
    mix((size_t) (int64_t) c.get_z_index());
    mix((size_t) c.overflow_x());
    mix((size_t) c.overflow_y());
    mix(c.overflow_clip_x() ? 1 : 0);
    mix(c.overflow_clip_y() ? 1 : 0);
    mix(c.get_clip_rect().size());
    mix((size_t) c.get_visibility());
    mix((size_t) c.get_clip_path().kind);
    mix(c.has_mask() ? 1 : 0);
    mix(c.get_backdrop_filter().size());
    if(is_one_of(src_el()->tag(), _html_, _body_))
    {
        const auto& bg = c.get_bg();
        mix(((size_t) bg.m_color.red << 24) | ((size_t) bg.m_color.green << 16) | ((size_t) bg.m_color.blue << 8) | bg.m_color.alpha);
        mix(bg.m_image.size());
        for(const auto& img : bg.m_image) mix(std::hash<std::string>()(img.url) ^ (size_t) img.type);
    }
    return sig;
}

yurba::html::position yurba::html::render_item::update_damage(layout_damage& d, pixel_t ox, pixel_t oy, bool in_fixed, bool fresh)
{
    element_position pos_type = src_el()->css().get_position();
    if(pos_type == element_position_fixed)
    {
        ox       = 0_px;
        oy       = 0_px;
        in_fixed = true;
    }
    bool valid = !fresh && m_dmg_epoch == d.epoch;
    d.adding   = this;
    // a damage unit's descendants paint outside their boxes, so it's repainted whole
    bool unit = !css().get_transform().empty() || !css().get_filter().empty() || fx().m_vertical != 0 ||
                (src_el()->css().get_display() == display_inline && pos_type != element_position_static);
    size_t   sig = dmg_children_sig(nullptr);
    position self;
    if(unit)
    {
        self = pos_type == element_position_fixed ? position(0_px, 0_px, d.viewport.width, d.viewport.height) : ink_bounds();
    } else
    {
        bool unbounded = false;
        self           = self_ink_bounds(unbounded);
        if(unbounded) d.set_full("unbounded", this);
    }
    // repaints everything only once something in it changed: YouTube's closed side drawer did so on every layout
    bool huge_ink = false;
    if(self.width >= 1000000_px || self.height >= 1000000_px)
    {
        if(m_ink_fixed)
        {
            self  = m_pos;
            self += bx().m_padding;
            self += bx().m_borders;
        } else
        {
            huge_ink = true;
        }
    }
    bool self_empty = self.width <= 0_px || self.height <= 0_px;
    if(!self_empty)
    {
        self.x += ox;
        self.y += oy;
    } else
    {
        self = position();
    }
    pixel_t sx   = get_scroll_left(), sy = get_scroll_top();
    bool moved    = !valid || !(self == m_dmg_self) || in_fixed != m_dmg_in_fixed;
    bool kids     = valid && sig != bx().m_dmg_children;
    bool scrolled = valid && (sx != fx().m_dmg_scroll_x || sy != fx().m_dmg_scroll_y);
    if(valid && !m_dmg_dirty && !moved && !kids && !scrolled)
    {
        return dmg_tree();
    }

    // restyles that paint the whole subtree damage it before and after; a text item's subtree is itself
    size_t paint_sig    = bx().m_dmg_paint_sig;
    bool   restyle_tree = false;
    if(!m_text_leaf && (!valid || m_dmg_restyled))
    {
        paint_sig    = subtree_paint_signature();
        restyle_tree = valid && m_dmg_restyled &&
                       (paint_sig != bx().m_dmg_paint_sig || css().get_clip_path().kind != css_clip_path::k_none ||
                        css().has_mask() || !css().get_backdrop_filter().empty());
    }

    // Opacity: 0, or visibility: hidden with nothing visible under it, before and now paints nothing, so changes
    // inside aren't damage. YouTube fills its closed side drawer (a fixed box) while the page scrolls, and each change
    // repainted the whole view.
    bool hidden = css().get_opacity() <= 0 || (css().get_visibility() != visibility_visible && subtree_invisible());
    bool quiet  = hidden && valid && m_dmg_hidden && !restyle_tree;
    // its own area too (an inner damage record copies the count)
    if(quiet) d.quiet++;

    // fixed and sticky boxes are compositor layers: changing one repaints the view
    bool overlay = pos_type == element_position_fixed || pos_type == element_position_sticky;
    const bool layer_root = overlay || is_promoted();
    if(layer_root) d.roots.push_back(this);
    if(overlay && moved && !quiet) d.set_full("layer box moved", this);
    else if(overlay && kids && !quiet) d.set_full("layer box children", this);
    // a sticky box's areas are where it would be unstuck, so damage in it repaints the view; only real damage: after
    // a rebuild of its parent block it's visited with nothing changed
    const bool     sticky_view = pos_type == element_position_sticky && !d.full;
    const unsigned adds_before = d.adds;
    if(huge_ink && !quiet && (moved || kids || scrolled || restyle_tree)) d.set_full(moved ? "huge ink, moved" : kids ? "huge ink, children" : "huge ink, restyled", this);
    if(moved)
    {
        if(valid) d.add(m_dmg_self, m_dmg_in_fixed);
        d.add(self, in_fixed);
    }
    if(scrolled) d.add(self, in_fixed);
    if(!moved && m_dmg_restyled) d.add(self, in_fixed);
    if(restyle_tree) d.add(dmg_tree(), m_dmg_in_fixed);
    if(restyle_tree && is_one_of(src_el()->tag(), _html_, _body_)) d.set_full("root restyled", this);

    position tree         = self;
    bool     overlay_tree = overlay;
    layout_damage  inner;
    std::vector<position> inner_out;
    layout_damage& cd = unit ? inner : d;
    if(unit)
    {
        inner.out      = &inner_out;
        inner.viewport = d.viewport;
        inner.epoch    = d.epoch;
        inner.quiet    = d.quiet;
        inner.roots          = d.roots;
        inner.touched_layers = d.touched_layers;
    }
    bool    child_fresh = !valid;
    pixel_t cx          = ox + m_pos.x - sx;
    pixel_t cy          = oy + m_pos.y - sy;
    const size_t         max_kids = 64;
    std::vector<dmg_kid> kids_now;
    bool                 kids_known         = true;
    bool                 overlay_kids_known = true;
    size_t               overlay_kids       = 0;
    if(quiet)
    {
        for(const auto& child : m_children)
        {
            if(child->m_dmg_dirty) child->clear_damage_marks();
        }
        kids_known         = m_dmg_kids_known;
        overlay_kids_known = m_dmg_overlay_kids_known;
        kids_now           = bx().m_dmg_kids;
        kids               = false;
    }
    for(const auto& child : m_children)
    {
        if(quiet) break;
        if(child->m_skip || child->src_el()->css().get_display() == display_none)
        {
            child->m_dmg_epoch = 0;
            if(child->m_dmg_dirty) child->clear_damage_marks();
            continue;
        }
        bool     was = valid && child->m_dmg_epoch == d.epoch;
        position t   = child->update_damage(cd, cx, cy, in_fixed, child_fresh);
        if(!was && kids && m_dmg_kids_known)
        {
            for(const auto& k : bx().m_dmg_kids)
            {
                if(k.el == child->src_el().get())
                {
                    cd.add(k.tree, k.in_fixed);
                    break;
                }
            }
        }
        const dmg_kid kid{child->src_el().get(), t, child->m_dmg_in_fixed, child->m_dmg_overlay};
        if(kids_known && kids_now.size() < max_kids)
        {
            kids_now.push_back(kid);
            if(kid.overlay) overlay_kids++;
        } else
        {
            kids_known = false;
            if(kid.overlay && overlay_kids_known)
            {
                if(overlay_kids++ < max_kids) kids_now.push_back(kid);
                else overlay_kids_known = false;
            }
        }
        if(!unit && child->m_dmg_in_fixed == in_fixed && t.width > 0_px && t.height > 0_px)
        {
            if(tree.width <= 0_px || tree.height <= 0_px)
            {
                tree = t;
            } else
            {
                unite(tree, t);
            }
        }
        overlay_tree = overlay_tree || child->m_dmg_overlay;
    }
    if(kids)
    {
        // a removed box that held fixed or sticky boxes may have painted them outside its tree's area; a new one
        // that holds some has new layer boxes, which repaint the view themselves
        if(!m_dmg_kids_known)
        {
            // many children (Google's AI mode appends its answer to <body>): only those that held layer boxes count
            bool removed = m_dmg_overlay && !m_dmg_overlay_kids_known;
            for(const auto& k : bx().m_dmg_kids)
            {
                if(removed) break;
                if(!k.overlay) continue;
                removed = std::none_of(kids_now.begin(), kids_now.end(), [&](const dmg_kid& n) { return n.el == k.el; });
            }
            if(removed) d.set_full("removed layer box", this);
            cd.add(dmg_tree(), m_dmg_in_fixed);
        } else
        {
            for(const auto& k : bx().m_dmg_kids)
            {
                bool still = false;
                for(const auto& n : kids_now)
                {
                    if(n.el == k.el)
                    {
                        still = true;
                        break;
                    }
                }
                if(still) continue;
                if(k.overlay) d.set_full("removed layer child", this);
                cd.add(k.tree, k.in_fixed);
            }
        }
    }
    if(hidden) tree = position();
    m_dmg_kids_known         = kids_known;
    m_dmg_overlay_kids_known = kids_known || overlay_kids_known;
    if(!kids_known)
    {
        std::erase_if(kids_now, [](const dmg_kid& k) { return !k.overlay; });
    }
    // a box without children (every text item) keeps none
    if(m_dmg_overlay_kids_known && (!kids_now.empty() || !bx().m_dmg_kids.empty())) bxw().m_dmg_kids.swap(kids_now);
    else if(!m_dmg_overlay_kids_known && !bx().m_dmg_kids.empty()) bxw().m_dmg_kids.clear();
    if(unit && !moved && (kids || inner.full || !inner_out.empty())) d.add(self, in_fixed);
    // damage inside: a layout of something in it that came out the same adds none
    if(huge_ink && (d.adds != adds_before || (unit && (inner.full || inner.adds)))) d.set_full("huge ink, inside", this);
    m_dmg_hidden = hidden;
    if(restyle_tree) d.add(tree, in_fixed);
    if(sticky_view && (d.adds != adds_before || (unit && inner.adds)))
    {
        d.add(position(0_px, 0_px, d.viewport.width, d.viewport.height), true);
    }
    if(quiet) d.quiet--;
    m_dmg_self     = self;
    if(!m_text_leaf)
    {
        bx_set(&box_part::m_dmg_paint_sig, paint_sig);
        bx_set(&box_part::m_dmg_tree, tree);
    }
    bx_set(&box_part::m_dmg_children, sig);
    fx_set(&flow_part::m_dmg_scroll_x, sx);
    fx_set(&flow_part::m_dmg_scroll_y, sy);
    m_dmg_epoch    = d.epoch;
    m_dmg_in_fixed = in_fixed;
    m_dmg_overlay  = overlay_tree;
    m_dmg_dirty    = false;
    m_dmg_restyled = false;
    if(layer_root) d.roots.pop_back();
    return tree;
}

size_t yurba::html::render_item::dmg_children_sig(const std::unordered_map<const render_item*, uint32_t>* was) const
{
    size_t   sig  = 0;
    uint32_t prev = 0;
    for(const auto& child : m_children)
    {
        if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;
        uint32_t id = child->m_serial;
        if(was)
        {
            auto it = was->find(child.get());
            if(it != was->end())
            {
                id = it->second;
                // the pieces of one old line item stand for it once
                if(id == prev) continue;
            }
        }
        prev = id;
        sig  = sig * 1000003u ^ (size_t(id) * 0x9e3779b97f4a7c15ull);
    }
    return sig;
}

yurba::html::render_item::damage_state yurba::html::render_item::damage_snapshot() const
{
    damage_state s;
    s.self               = m_dmg_self;
    s.tree               = bx().m_dmg_tree;
    s.epoch              = m_dmg_epoch;
    s.in_fixed           = m_dmg_in_fixed;
    s.overlay            = m_dmg_overlay;
    s.hidden             = m_dmg_hidden;
    s.kids_known         = m_dmg_kids_known;
    s.overlay_kids_known = m_dmg_overlay_kids_known;
    s.restyled           = m_dmg_restyled;
    s.children           = bx().m_dmg_children;
    s.paint_sig          = bx().m_dmg_paint_sig;
    s.kids               = bx().m_dmg_kids;
    s.scroll_x           = fx().m_dmg_scroll_x;
    s.scroll_y           = fx().m_dmg_scroll_y;
    return s;
}

yurba::html::render_item::damage_state yurba::html::render_item::line_piece_damage(size_t i) const
{
    damage_state s      = damage_snapshot();
    auto*        t      = const_cast<render_item*>(this)->as_text();
    const auto*  pieces = t ? t->line_pieces() : nullptr;
    if(!pieces || i >= pieces->size()) return s;
    const auto& p = (*pieces)[i];
    if(p.skip)
    {
        s.epoch = 0;
        return s;
    }
    if(s.self.width > 0_px && s.self.height > 0_px)
    {
        s.self.x     += pixel_t(p.x) - t->line_base_x();
        s.self.width -= m_pos.width - pixel_t(p.width);
    }
    return s;
}

void yurba::html::render_item::adopt_damage(const damage_state& old)
{
    m_dmg_self       = old.self;
    m_dmg_epoch      = old.epoch;
    m_dmg_in_fixed   = old.in_fixed;
    m_dmg_overlay    = old.overlay;
    m_dmg_hidden     = old.hidden;
    m_dmg_kids_known = old.kids_known;
    m_dmg_overlay_kids_known = old.overlay_kids_known;
    m_dmg_restyled   = m_dmg_restyled || old.restyled;
    m_dmg_dirty      = true;
    bx_set(&box_part::m_dmg_children, old.children);
    bx_set(&box_part::m_dmg_tree, old.tree);
    bx_set(&box_part::m_dmg_paint_sig, old.paint_sig);
    if(!old.kids.empty() || !bx().m_dmg_kids.empty()) bxw().m_dmg_kids = old.kids;
    fx_set(&flow_part::m_dmg_scroll_x, old.scroll_x);
    fx_set(&flow_part::m_dmg_scroll_y, old.scroll_y);
}

void yurba::html::render_item::dmg_children_replaced(const std::unordered_map<const render_item*, uint32_t>& was)
{
    if(dmg_children_sig(&was) == bx().m_dmg_children) bx_set(&box_part::m_dmg_children, dmg_children_sig(nullptr));
}

void yurba::html::render_item::clear_damage_marks()
{
    m_dmg_dirty    = false;
    m_dmg_restyled = false;
    for(const auto& child : m_children)
    {
        if(child->m_dmg_dirty) child->clear_damage_marks();
    }
}

yurba::html::position yurba::html::render_item::ink_bounds(bool local)
{
    int generation = src_el()->get_document()->paint_generation();
    if(m_text_leaf)
    {
        // cheap to compute, and there's one such item per word: nothing is kept
        m_ink_generation = generation;
        m_ink_dirty      = false;
        position ink, ink_local;
        compute_ink(ink, ink_local);
        return local ? ink_local : ink;
    }
    // cached until paint_generation changes or the element is laid out again
    if(m_box && m_ink_generation == generation && !m_ink_dirty)
    {
        box_part& b = *m_box;
        if(b.m_ink.width >= 1000000_px) return local ? b.m_ink_local : b.m_ink;
        if(m_pos.width == b.m_ink_pos.width && m_pos.height == b.m_ink_pos.height)
        {
            if(m_pos.x == b.m_ink_pos.x && m_pos.y == b.m_ink_pos.y) return local ? b.m_ink_local : b.m_ink;
            if(src_el()->css().get_display() != display_inline)
            {
                pixel_t dx       = m_pos.x - b.m_ink_pos.x, dy = m_pos.y - b.m_ink_pos.y;
                b.m_ink.x       += dx;
                b.m_ink.y       += dy;
                b.m_ink_local.x += dx;
                b.m_ink_local.y += dy;
                b.m_ink_pos      = m_pos;
                return local ? b.m_ink_local : b.m_ink;
            }
        }
    }
    m_ink_generation = generation;
    m_ink_dirty      = false;
    box_part& b      = bxw();
    b.m_ink_pos      = m_pos;
    compute_ink(b.m_ink, b.m_ink_local);
    return local ? b.m_ink_local : b.m_ink;
}

// out_local: without the element's own transform
void yurba::html::render_item::compute_ink(position& out, position& out_local)
{
    bool is_inline = src_el()->css().get_display() == display_inline;

    // fixed, sticky and relative inline boxes move by their own rules: not culled
    const position everything(-1000000_px, -1000000_px, 2000000_px, 2000000_px);
    bool holds_fixed = false;
    if(!contains_fixed())
    {
        for(const auto& child : m_children)
        {
            if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;
            child->ink_bounds();
            if(child->m_ink_fixed)
            {
                holds_fixed = true;
                break;
            }
        }
    }
    m_ink_fixed = holds_fixed || src_el()->css().get_position() == element_position_fixed;
    m_ink_abs   = false;
    for(const auto& child : m_children)
    {
        if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;
        child->ink_bounds();
        if(child->escapes_as_absolute())
        {
            m_ink_abs = true;
            break;
        }
    }
    if(holds_fixed && clips_overflow())
    {
        out       = everything;
        out_local = everything;
        return;
    }
    // a sticky box's ink is in layout coordinates; drawing adds its shift
    pixel_t rel_dx = 0_px, rel_dy = 0_px;
    bool    unbounded = src_el()->css().get_position() == element_position_fixed;
    if(is_inline && src_el()->css().get_position() != element_position_static)
    {
        if(src_el()->css().get_position() != element_position_relative) unbounded = true;
        else
        {
            const css_offsets& off = src_el()->css().get_offsets();
            auto grow = [&](const css_length& l, pixel_t& d) {
                if(l.is_predefined()) return;
                if(l.units() == css_units_percentage) unbounded = true;
                else d = std::max(d, (pixel_t) std::abs((float) l.calc_percent(0_px)));
            };
            grow(off.left, rel_dx);
            grow(off.right, rel_dx);
            grow(off.top, rel_dy);
            grow(off.bottom, rel_dy);
        }
    }
    if(unbounded)
    {
        out       = everything;
        out_local = everything;
        return;
    }
    position box  = m_pos;
    box          += bx().m_padding;
    box          += bx().m_borders;
    position ink  = box;
    bool     empty = false;
    auto add = [&](const position& b) {
        if(empty)
        {
            ink   = b;
            empty = false;
            return;
        }
        unite(ink, b);
    };
    // one box without a heap block unless the item is an inline box
    std::vector<position> inline_boxes;
    if(is_inline)
    {
        empty = true;
        for_inline_boxes([&](const position& b, bool, bool) {
            inline_boxes.push_back(b);
            add(b);
            return true;
        });
    }
    const box_span boxes = is_inline ? box_span{inline_boxes.data(), inline_boxes.size()} : box_span{&box, 1};
    // glyphs extend past the line box
    if(src_el()->is_text() || is_inline)
    {
        pixel_t gy = css().get_font_size() * 0.35f;
        pixel_t gx = css().get_font_size() * 0.2f;
        for(const auto& bx : boxes)
        {
            add(position(bx.x - gx, bx.y - gy, bx.width + gx * 2, bx.height + gy * 2));
        }
    }
    for(const auto& sh : css().get_box_shadows())
    {
        if(sh.inset) continue;
        pixel_t  extent = sh.blur.calc_percent(0_px) + sh.spread.calc_percent(0_px);
        for(const auto& bx : boxes)
        {
            position b  = bx;
            b.x        += sh.x.calc_percent(0_px) - extent;
            b.y        += sh.y.calc_percent(0_px) - extent;
            b.width    += extent * 2_px;
            b.height   += extent * 2_px;
            add(b);
        }
    }
    if(css().get_display() == display_list_item)
    {
        pixel_t  marker = css().get_font_size() * 8_px;
        position b      = box;
        b.x            -= marker;
        b.width        += marker;
        add(b);
    }
    bool clip_x = css().overflow_clip_x(), clip_y = css().overflow_clip_y();
    if(!clips_overflow() || is_inline || clip_x || clip_y)
    {
        bool clip_one = clips_overflow() && !is_inline;
        for(const auto& child : m_children)
        {
            if(child->m_skip || child->src_el()->css().get_display() == display_none) continue;
            position c = child->ink_bounds();
            if(c.width >= 1000000_px && !clip_one)
            {
                out       = everything;
                out_local = everything;
                return;
            }
            if(fx().m_vertical > 0) c = position(fx().m_vlog_height - c.y - c.height, c.x, c.height, c.width);
            else if(fx().m_vertical < 0) c = position(c.y, fx().m_vlog_width - c.x - c.width, c.height, c.width);
            c.x += m_pos.x;
            c.y += m_pos.y;
            if(clip_one)
            {
                pixel_t l = c.left(), t = c.top(), r = c.right(), b = c.bottom();
                if(clip_x)
                {
                    l = std::max(l, box.left());
                    r = std::min(r, box.right());
                } else
                {
                    t = std::max(t, box.top());
                    b = std::min(b, box.bottom());
                }
                if(r <= l || b <= t) continue;
                c = position(l, t, r - l, b - t);
            }
            add(c);
        }
    }
    if(m_ink_abs && !contains_absolute() && clips_overflow() && !is_inline)
    {
        std::function<bool(render_item*, pixel_t, pixel_t)> escaping = [&](render_item* box, pixel_t dx, pixel_t dy) {
            for(const auto& child : box->m_children)
            {
                if(child->m_skip || child->src_el()->css().get_display() == display_none || !child->escapes_as_absolute()) continue;
                if(child->src_el()->css().get_position() == element_position_absolute)
                {
                    position c = child->ink_bounds();
                    if(c.width >= 1000000_px) return false;
                    c.x += dx;
                    c.y += dy;
                    add(c);
                } else if(!escaping(child.get(), dx + child->m_pos.x, dy + child->m_pos.y))
                {
                    return false;
                }
            }
            return true;
        };
        if(!escaping(this, m_pos.x, m_pos.y))
        {
            out       = everything;
            out_local = everything;
            return;
        }
    }
    if(!css().get_filter().empty())
    {
        pixel_t l, t, r, b;
        filter_extent(css().get_filter(), l, t, r, b);
        ink.x      -= l;
        ink.y      -= t;
        ink.width  += l + r;
        ink.height += t + b;
    }
    ink.x              -= rel_dx;
    ink.y              -= rel_dy;
    ink.width          += rel_dx * 2;
    ink.height         += rel_dy * 2;
    out_local         = ink;
    out_local.x      -= 1_px;
    out_local.y      -= 1_px;
    out_local.width  += 2_px;
    out_local.height += 2_px;
    const auto& transform = css().get_transform();
    if(!transform.empty())
    {
        float ox = (float) (box.x + css().get_transform_origin_x().calc_percent(box.width));
        float oy = (float) (box.y + css().get_transform_origin_y().calc_percent(box.height));
        transform_matrix m = transform_matrix::translate(ox, oy) * transform_to_matrix(transform, box.width, box.height) *
                             transform_matrix::translate(-ox, -oy);
        float xs[4] = {(float) ink.left(), (float) ink.right(), (float) ink.right(), (float) ink.left()};
        float ys[4] = {(float) ink.top(), (float) ink.top(), (float) ink.bottom(), (float) ink.bottom()};
        float min_x = 0, min_y = 0, max_x = 0, max_y = 0;
        for(int i = 0; i < 4; i++)
        {
            float tx = (float) (m.a * xs[i] + m.c * ys[i] + m.e);
            float ty = (float) (m.b * xs[i] + m.d * ys[i] + m.f);
            if(i == 0 || tx < min_x) min_x = tx;
            if(i == 0 || ty < min_y) min_y = ty;
            if(i == 0 || tx > max_x) max_x = tx;
            if(i == 0 || ty > max_y) max_y = ty;
        }
        ink = position(pixel_t(min_x), pixel_t(min_y), pixel_t(max_x - min_x), pixel_t(max_y - min_y));
    }
    // Antialiasing
    ink.x      -= 1_px;
    ink.y      -= 1_px;
    ink.width  += 2_px;
    ink.height += 2_px;
    out       = ink;
    return;
}

void yurba::html::render_item::painted_bounds(position& acc, bool& any, pixel_t x, pixel_t y, bool in_fixed)
{
    const auto& c = css();
    // host-applied effects: measured untransformed, even while transparent
    const bool host_effects = src_el()->get_document()->host_effects() == this;
    if(m_skip || c.get_display() == display_none || (c.get_opacity() <= 0.0f && !host_effects)) return;
    position box  = m_pos;
    box.x        += x;
    box.y        += y;
    box          += bx().m_padding;
    box          += bx().m_borders;
    auto add = [&](position b) {
        if(b.width <= 0_px && b.height <= 0_px) return;
        if(!any)
        {
            acc = b;
            any = true;
            return;
        }
        unite(acc, b);
    };
    if((!c.get_transform().empty() && !host_effects) || !c.get_filter().empty())
    {
        position all = m_pos;
        all.x       += x;
        all.y       += y;
        get_redraw_box(all, x, y);
        // A filter draws past the box: the glow of dev.yurba.one's header is a strip blurred by 140 px inside a
        // fixed header, and the header's layer ended where the strip did.
        if(!c.get_filter().empty())
        {
            pixel_t l, t, r, b;
            filter_extent(c.get_filter(), l, t, r, b);
            all.x      -= l;
            all.y      -= t;
            all.width  += l + r;
            all.height += t + b;
        }
        if(!c.get_transform().empty() && !host_effects)
        {
            position bb  = box;
            double   ox  = (double) (float) (bb.x + c.get_transform_origin_x().calc_percent(bb.width));
            double   oy  = (double) (float) (bb.y + c.get_transform_origin_y().calc_percent(bb.height));
            transform_matrix m = transform_matrix::translate(ox, oy) * transform_to_matrix(c.get_transform(), bb.width, bb.height) *
                                 transform_matrix::translate(-ox, -oy);
            double xs[4] = {(double) (float) all.left(), (double) (float) all.right(), (double) (float) all.right(), (double) (float) all.left()};
            double ys[4] = {(double) (float) all.top(), (double) (float) all.top(), (double) (float) all.bottom(), (double) (float) all.bottom()};
            double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            for(int i = 0; i < 4; i++)
            {
                double tx = m.a * xs[i] + m.c * ys[i] + m.e, ty = m.b * xs[i] + m.d * ys[i] + m.f;
                if(i == 0 || tx < x0) x0 = tx;
                if(i == 0 || ty < y0) y0 = ty;
                if(i == 0 || tx > x1) x1 = tx;
                if(i == 0 || ty > y1) y1 = ty;
            }
            all = position(pixel_t((float) x0), pixel_t((float) y0), pixel_t((float) (x1 - x0)), pixel_t((float) (y1 - y0)));
        }
        add(all);
        return;
    }
    if(is_visible())
    {
        const auto& bd   = c.get_borders();
        bool        bord = (bd.left.width.val() > 0 && bd.left.style > border_style_hidden) ||
                    (bd.right.width.val() > 0 && bd.right.style > border_style_hidden) ||
                    (bd.top.width.val() > 0 && bd.top.style > border_style_hidden) ||
                    (bd.bottom.width.val() > 0 && bd.bottom.style > border_style_hidden);
        bool paints = src_el()->is_replaced() || (src_el()->is_text() && !is_white_space()) || bord ||
                      !c.get_bg().is_empty() || !c.get_box_shadows().empty() ||
                      (c.get_outline_style() > border_style_hidden && c.get_outline_width().val() > 0) ||
                      is_one_of(src_el()->tag(), _input_, _select_, _textarea_, _button_);
        if(paints)
        {
            position b = box;
            pixel_t  e = (!c.get_box_shadows().empty() || c.get_outline_style() > border_style_hidden) ? 32_px : 0_px;
            b.x       -= e;
            b.y       -= e;
            b.width   += e * 2_px;
            b.height  += e * 2_px;
            add(b);
        }
    }
    in_fixed = in_fixed || c.get_position() == element_position_fixed;
    for(const auto& el : m_children)
    {
        if(el->css().get_position() == element_position_fixed)
        {
            // drawn at the fixed origin, as draw_children does
            if(in_fixed) el->painted_bounds(acc, any, 0_px, 0_px, true);
            continue;
        }
        el->painted_bounds(acc, any, x + m_pos.x - get_scroll_left(), y + m_pos.y - get_scroll_top(), in_fixed);
    }
}

void yurba::html::render_item::get_redraw_box(yurba::html::position& pos, pixel_t x /*= 0*/, pixel_t y /*= 0*/)
{
    if(is_visible())
    {
        pixel_t p_left   = std::min(pos.left(), x + m_pos.left() - bx().m_padding.left - bx().m_borders.left);
        pixel_t p_right  = std::max(pos.right(), x + m_pos.right() + bx().m_padding.right + bx().m_borders.right);
        pixel_t p_top    = std::min(pos.top(), y + m_pos.top() - bx().m_padding.top - bx().m_borders.top);
        pixel_t p_bottom = std::max(pos.bottom(), y + m_pos.bottom() + bx().m_padding.bottom + bx().m_borders.bottom);

        pos.x      = p_left;
        pos.y      = p_top;
        pos.width  = p_right - p_left;
        pos.height = p_bottom - p_top;

        if(src_el()->css().get_overflow() == overflow_visible)
        {
            for(auto& el : m_children)
            {
                if(el->src_el()->css().get_position() != element_position_fixed)
                {
                    el->get_redraw_box(pos, x + m_pos.x, y + m_pos.y);
                }
            }
        }
    }
}
