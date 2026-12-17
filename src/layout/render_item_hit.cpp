// render_item hit testing and queries: layout logging, element at a point, rendering boxes, dump, placement.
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

bool yurba::html::render_item::layout_log_on()
{
    static const bool on = getenv("YURBA_HTML_LAYOUTLOG") != nullptr;
    return on;
}

void yurba::html::render_item::log_layout_time(double ms, const char* why)
{
    static FILE* f = [] { return fopen(getenv("YURBA_HTML_LAYOUTLOG"), "a"); }();
    if(!f) return;
    std::string what = "<" + std::string(_s(src_el()->tag()));
    if(const char* id = src_el()->get_attr("id")) what += std::string(" id=") + id;
    if(const char* cls = src_el()->get_attr("class")) what += std::string(" class=") + cls;
    what += ">";
    fprintf(f, "render %.1f ms (%s) %s children %zu %p\n", ms, why, what.c_str(), m_children.size(), (void*) this);
    fflush(f);
}

void yurba::html::render_item::log_layout_dirty()
{
    static FILE* f = [] { return fopen(getenv("YURBA_HTML_LAYOUTLOG"), "a"); }();
    if(!f) return;
    std::string what = "<" + std::string(_s(src_el()->tag()));
    if(const char* id = src_el()->get_attr("id")) what += std::string(" id=") + id;
    if(const char* cls = src_el()->get_attr("class")) what += std::string(" class=") + cls;
    what += ">";
    if(src_el()->is_text()) what += " (text)";
    for(auto p = parent(); p; p = p->parent()) what += std::string(" < ") + _s(p->src_el()->tag()) + (p->m_layout_dirty ? "*" : "");
    fprintf(f, "%s\n", what.c_str());
    fflush(f);
}

void yurba::html::render_item::visit_area(const position& area,
                                       const std::function<void(const std::shared_ptr<render_item>&)>& cb)
{
    if(src_el()->css().skips_contents()) return;
    const position everything(-1000000_px, -1000000_px, 2000000_px, 2000000_px);
    // in the children's coordinates
    position local = area;
    bool     all   = area.width >= 1000000_px || fx().m_multicol || fx().m_vertical != 0 || !css().get_transform().empty();
    if(all) local = everything;
    else
    {
        local.x -= m_pos.x - get_scroll_left();
        local.y -= m_pos.y - get_scroll_top();
    }
    for(const auto& el : m_children)
    {
        if(el->m_skip || el->src_el()->is_text()) continue;
        const position& ink   = el->ink_bounds();
        auto            pos   = el->src_el()->css().get_position();
        bool            moved = pos == element_position_fixed || pos == element_position_sticky;
        if(!moved && !all && ink.width < 1000000_px && !ink.does_intersect(&local)) continue;
        cb(el);
        el->visit_area(moved ? everything : local, cb);
    }
}

int yurba::html::render_item::escaped_clips() const
{
    int clips = 0;
    for(auto a = parent(); a && !a->contains_absolute(); a = a->parent())
    {
        if(a->clips_overflow() && a->src_el()->css().get_display() != display_inline) clips++;
    }
    return clips;
}

std::shared_ptr<yurba::html::element> yurba::html::render_item::get_child_by_point(
    pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y, draw_flag flag, int zindex,
    const std::function<bool(const std::shared_ptr<render_item>&)>& check)
{
    if(src_el()->css().skips_contents()) return nullptr;
    document& doc = *src_el()->get_document();
    if(doc.hit_fixed_only() && flag != draw_positioned) return nullptr;
    bool escaping = false;
    if(src_el()->css().get_overflow() > overflow_visible || src_el()->css().paint_clip())
    {
        position clip_box  = m_pos;
        clip_box          += bx().m_padding;
        clip_box.x        += fx().m_sb_vl;
        clip_box.width    -= fx().m_sb_v;
        clip_box.height   -= fx().m_sb_h;
        if(!clip_box.is_point_inside(x, y))
        {
            // boxes whose containing block is outside aren't clipped
            ink_bounds();
            bool fixed    = m_ink_fixed && !contains_fixed();
            bool absolute = m_ink_abs && !contains_absolute();
            if(flag != draw_positioned || (!fixed && !absolute)) return nullptr;
            escaping = true;
        }
    }
    document::hit_fixed_scope fixed_only(doc, escaping || doc.hit_fixed_only(),
                                         (escaping || doc.hit_absolute()) && !contains_absolute());

    element::ptr ret = nullptr;

    if(fx().m_multicol && !fx().m_multicol->parts.empty())
    {
        // a column owns the gap after it
        pixel_t lx = x - m_pos.x, ly = y - m_pos.y;
        for(const auto& p : fx().m_multicol->parts)
        {
            pixel_t w = p.spanner ? m_pos.width : fx().m_multicol->width + fx().m_multicol->gap;
            if(ly >= p.top && ly < p.top + (p.end - p.start) && (p.spanner || (lx >= p.x && lx < p.x + w) || (p.x == 0_px && lx < 0_px)))
            {
                x -= p.x;
                y += p.start - p.top;
                break;
            }
        }
    }

    position el_pos = m_pos;
    el_pos.x        = x - el_pos.x + get_scroll_left();
    el_pos.y        = y - el_pos.y + get_scroll_top();

    std::list<std::shared_ptr<render_item>> ordered;
    const auto&                             painted = paint_order(ordered);
    const z_pass_list*                      pass    = nullptr;
    const auto keep_pass = flag == draw_positioned ? z_pass(zindex, &painted == &m_children, pass) : nullptr;
    size_t     left      = pass ? pass->size() : 0;
    auto       it        = painted.crbegin();
    while(!ret)
    {
        const std::shared_ptr<render_item>* elp;
        if(pass)
        {
            if(!left) break;
            elp = (*pass)[--left];
        } else
        {
            if(it == painted.crend()) break;
            elp = &*it++;
        }
        const auto& el = *elp;
        // as in draw_children: skipped before the ink bounds, a pass per z-index walked every marker of a Leaflet map
        if(el->is_painted_positioned() && (flag != draw_positioned || (el->paint_z_index() != zindex && el->creates_stacking_context())))
            continue;
        struct unshift_guard
        {
            position& p;
            pixel_t   dx = 0_px, dy = 0_px;
            unshift_guard(position& p, const std::shared_ptr<render_item>& el) : p(p)
            {
                if(el->src_el()->css().get_position() != element_position_sticky) return;
                el->sticky_offset(dx, dy);
                p.x -= dx;
                p.y -= dy;
            }
            ~unshift_guard() { p.x += dx; p.y += dy; }
        } unshifted(el_pos, el);

        {
            const position& ink = el->ink_bounds();
            if(ink.width < 1000000_px && ink.height < 1000000_px && el->src_el()->css().get_position() != element_position_fixed &&
               !ink.is_point_inside(el_pos.x, el_pos.y)) continue;
        }
        struct untransform_guard
        {
            position& p;
            pixel_t   x, y;
            bool      active = false;
            // a fixed box is hit in client coordinates: those are untransformed instead
            untransform_guard(position& p, const std::shared_ptr<render_item>& el, bool fixed) : p(p), x(p.x), y(p.y)
            {
                const auto& t = el->src_el()->css().get_transform();
                if(t.empty() || el->src_el()->css().get_display() == display_inline ||
                   (el->src_el()->css().get_position() == element_position_fixed) != fixed)
                    return;
                position bb = el->pos();
                bb         += el->get_paddings();
                bb         += el->get_borders();
                double ox = (double) (float) (bb.x + el->src_el()->css().get_transform_origin_x().calc_percent(bb.width));
                double oy = (double) (float) (bb.y + el->src_el()->css().get_transform_origin_y().calc_percent(bb.height));
                transform_matrix m = transform_matrix::translate(ox, oy) * transform_to_matrix(t, bb.width, bb.height) *
                                     transform_matrix::translate(-ox, -oy);
                double det = m.a * m.d - m.b * m.c;
                active     = true;
                if(std::abs(det) < 1e-9)
                {
                    p.x = p.y = pixel_t(-1e9f);
                    return;
                }
                double px = (double) (float) p.x - m.e, py = (double) (float) p.y - m.f;
                p.x = pixel_t((float) ((m.d * px - m.c * py) / det));
                p.y = pixel_t((float) ((-m.b * px + m.a * py) / det));
            }
            ~untransform_guard()
            {
                if(active)
                {
                    p.x = x;
                    p.y = y;
                }
            }
        } untransformed(el_pos, el, false);
        // A fixed box moved by its transform is hit where it is drawn: eneyida.tv hides its menu by
        // translateX(-100%), and its links took the clicks meant for the player under it.
        position client{client_x, client_y, 0_px, 0_px};
        untransform_guard untransformed_client(client, el, true);
        if(el->is_visible() && el->src_el()->css().get_display() != display_inline_text)
        {
            bool process = true;
            switch(flag)
            {
            case draw_positioned:
                if(el->is_painted_positioned() && el->paint_z_index() == zindex)
                {
                    if(el->src_el()->css().get_position() == element_position_fixed)
                    {
                        document::hit_fixed_scope all(doc, false);
                        ret = el->get_element_by_point(client.x, client.y, client.x, client.y, check);
                        if(!ret && el->is_point_inside(client.x, client.y))
                        {
                            if(el->can_hit() && (!check || check(el)))
                            {
                                ret = el->hit_target(client.x, client.y);
                            }
                        }
                    } else
                    {
                        const bool whole = doc.hit_absolute() && el->src_el()->css().get_position() == element_position_absolute;
                        document::hit_fixed_scope all(doc, doc.hit_fixed_only() && !whole, doc.hit_absolute() && !whole);
                        ret = el->get_element_by_point(el_pos.x, el_pos.y, client_x, client_y, check);
                        if(!ret && !doc.hit_fixed_only() && el->is_point_inside(el_pos.x, el_pos.y))
                        {
                            if(el->can_hit() && (!check || check(el)))
                            {
                                ret = el->hit_target(el_pos.x, el_pos.y);
                            }
                        }
                    }
                    process = false;
                } else if(el->is_painted_positioned() && el->creates_stacking_context())
                {
                    process = false;
                }
                break;
            case draw_block:
                if(!el->src_el()->is_inline() && el->src_el()->css().get_float() == float_none &&
                   !el->is_painted_positioned())
                {
                    ret = el->get_child_by_point(el_pos.x, el_pos.y, client_x, client_y, flag, zindex, check);

                    if(!ret && el->is_point_inside(el_pos.x, el_pos.y))
                    {
                        if(el->can_hit() && (!check || check(el)))
                        {
                            ret = el->hit_target(el_pos.x, el_pos.y);
                        }
                    }
                    process = false;
                }
                break;
            case draw_floats:
                if(el->src_el()->css().get_float() != float_none && !el->is_painted_positioned())
                {
                    ret = el->get_element_by_point(el_pos.x, el_pos.y, client_x, client_y, check);

                    if(!ret && el->is_point_inside(el_pos.x, el_pos.y))
                    {
                        if(el->can_hit() && (!check || check(el)))
                        {
                            ret = el->hit_target(el_pos.x, el_pos.y);
                        }
                    }
                    process = false;
                }
                break;
            case draw_inlines:
                if(el->src_el()->is_inline() && el->src_el()->css().get_float() == float_none &&
                   !el->is_painted_positioned())
                {
                    if(el->src_el()->css().get_display() == display_inline_block ||
                       el->src_el()->css().get_display() == display_inline_table ||
                       el->src_el()->css().get_display() == display_inline_flex ||
                       el->src_el()->css().get_display() == display_inline_grid)
                    {
                        ret     = el->get_element_by_point(el_pos.x, el_pos.y, client_x, client_y, check);
                        process = false;
                    }
                    if(!ret && el->is_point_inside(el_pos.x, el_pos.y))
                    {
                        if(el->can_hit() && (!check || check(el)))
                        {
                            ret = el->hit_target(el_pos.x, el_pos.y);
                        }
                    }
                }
                break;
            default:
                break;
            }

            if(process && (flag == draw_positioned || !el->is_painted_positioned()))
            {
                if(flag == draw_positioned)
                {
                    element::ptr child =
                        el->get_child_by_point(el_pos.x, el_pos.y, client_x, client_y, flag, zindex, check);
                    if(child)
                    {
                        if(!check)
                        {
                            ret = child;
                        } else
                        {
                            child->run_on_renderers(
                                [&check, &ret, &child](const std::shared_ptr<render_item>& ri) -> bool {
                                    if(ri->can_hit() && check(ri))
                                    {
                                        ret = child;
                                        return false;
                                    }
                                    return true;
                                });
                        }
                    }
                } else
                {
                    if(el->src_el()->css().get_float() == float_none &&
                       el->src_el()->css().get_display() != display_inline_block &&
                       el->src_el()->css().get_display() != display_inline_flex &&
                       el->src_el()->css().get_display() != display_inline_grid)
                    {
                        element::ptr child =
                            el->get_child_by_point(el_pos.x, el_pos.y, client_x, client_y, flag, zindex, check);
                        if(child)
                        {
                            if(!check)
                            {
                                ret = child;
                            } else
                            {
                                child->run_on_renderers(
                                    [&check, &ret, &child](const std::shared_ptr<render_item>& ri) -> bool {
                                        if(ri->can_hit() && check(ri))
                                        {
                                            ret = child;
                                            return false;
                                        }
                                        return true;
                                    });
                            }
                        }
                    }
                }
            }
        }
    }

    return ret;
}

bool yurba::html::render_item::can_hit() const
{
    return src_el()->css().get_pointer_events() != pointer_events_none && !src_el()->get_document()->blocked_by_modal(src_el().get());
}

std::shared_ptr<yurba::html::element> yurba::html::render_item::get_element_by_point(
    pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
    const std::function<bool(const std::shared_ptr<render_item>&)>& check)
{
    if(!is_visible())
    {
        return nullptr;
    }

    element::ptr ret;

    // the hit test follows paint order
    const std::vector<int> z_indexes = painted_z_indexes();

    for(auto iter = z_indexes.rbegin(); iter != z_indexes.rend(); ++iter)
    {
        if(*iter > 0)
        {
            ret = get_child_by_point(x, y, client_x, client_y, draw_positioned, *iter, check);
            if(ret)
            {
                return ret;
            }
        }
    }

    for(int z_index : z_indexes)
    {
        if(z_index == 0)
        {
            ret = get_child_by_point(x, y, client_x, client_y, draw_positioned, z_index, check);
            if(ret)
            {
                return ret;
            }
        }
    }

    ret = get_child_by_point(x, y, client_x, client_y, draw_inlines, 0, check);
    if(ret)
    {
        return ret;
    }

    ret = get_child_by_point(x, y, client_x, client_y, draw_floats, 0, check);
    if(ret)
    {
        return ret;
    }

    ret = get_child_by_point(x, y, client_x, client_y, draw_block, 0, check);
    if(ret)
    {
        return ret;
    }

    for(auto iter = z_indexes.rbegin(); iter != z_indexes.rend(); ++iter)
    {
        if(*iter < 0)
        {
            ret = get_child_by_point(x, y, client_x, client_y, draw_positioned, *iter, check);
            if(ret)
            {
                return ret;
            }
        }
    }

    if(src_el()->get_document()->hit_fixed_only()) return ret;
    if(src_el()->css().get_position() == element_position_fixed)
    {
        if(is_point_inside(client_x, client_y))
        {
            if(can_hit() && (!check || check(this->shared_from_this())))
            {
                ret = hit_target(client_x, client_y);
            }
        }
    } else
    {
        if(is_point_inside(x, y))
        {
            if(can_hit() && (!check || check(this->shared_from_this())))
            {
                ret = hit_target(x, y);
            }
        }
    }

    return ret;
}

std::shared_ptr<yurba::html::element> yurba::html::render_item::hit_target(pixel_t x, pixel_t y)
{
    return src_el()->content_at(x - m_pos.x, y - m_pos.y, m_pos.width, m_pos.height);
}

bool yurba::html::render_item::is_point_inside(pixel_t x, pixel_t y) const
{
    position pos = m_pos;

    pos += bx().m_padding;
    pos += bx().m_borders;
    return pos.is_point_inside(x, y);
}

void yurba::html::render_item::get_rendering_boxes(const std::function<void(const position&)>& redraw_box_) const
{
    transform_matrix ancestors;
    bool             transformed = false;
    for(auto p = parent(); p; p = p->parent())
    {
        const auto& t = p->css().get_transform();
        if(t.empty() || p->src_el()->css().get_display() == display_inline) continue;
        position box = p->get_placement();
        box         += p->get_paddings();
        box         += p->get_borders();
        double ox = (double) (box.x + p->css().get_transform_origin_x().calc_percent(box.width));
        double oy = (double) (box.y + p->css().get_transform_origin_y().calc_percent(box.height));
        transform_matrix m = transform_matrix::translate(ox, oy) * transform_to_matrix(t, box.width, box.height) *
                             transform_matrix::translate(-ox, -oy);
        ancestors   = transformed ? m * ancestors : m;
        transformed = true;
    }
    std::function<void(const position&)> mapped;
    if(transformed)
    {
        mapped = [&](const position& b) {
            double xs[4] = {(double) (float) b.left(), (double) (float) b.right(), (double) (float) b.right(), (double) (float) b.left()};
            double ys[4] = {(double) (float) b.top(), (double) (float) b.top(), (double) (float) b.bottom(), (double) (float) b.bottom()};
            double min_x = 0, min_y = 0, max_x = 0, max_y = 0;
            for(int i = 0; i < 4; i++)
            {
                double tx = ancestors.a * xs[i] + ancestors.c * ys[i] + ancestors.e;
                double ty = ancestors.b * xs[i] + ancestors.d * ys[i] + ancestors.f;
                if(i == 0 || tx < min_x) min_x = tx;
                if(i == 0 || ty < min_y) min_y = ty;
                if(i == 0 || tx > max_x) max_x = tx;
                if(i == 0 || ty > max_y) max_y = ty;
            }
            redraw_box_(position(pixel_t((float) min_x - 1), pixel_t((float) min_y - 1), pixel_t((float) (max_x - min_x) + 2),
                                 pixel_t((float) (max_y - min_y) + 2)));
        };
    }
    const std::function<void(const position&)>& redraw_box = transformed ? mapped : redraw_box_;

    pixel_t add_x = 0_px;
    pixel_t add_y = 0_px;

    if(src_el()->css().get_position() != element_position_fixed)
    {
        auto cur_el = parent();

        while(cur_el)
        {
            if(cur_el->css().get_position() == element_position_fixed)
            {
                position view_port;
                src_el()->get_document()->container()->get_viewport(view_port);
                add_x += cur_el->m_pos.x + view_port.left() - cur_el->get_scroll_left();
                add_y += cur_el->m_pos.y + view_port.top() - cur_el->get_scroll_top();
                break;
            }
            add_x  += cur_el->m_pos.x - cur_el->get_scroll_left();
            add_y  += cur_el->m_pos.y - cur_el->get_scroll_top();
            cur_el  = cur_el->parent();
        }
    } else
    {
        position view_port;
        src_el()->get_document()->container()->get_viewport(view_port);
        add_x = view_port.left();
        add_y = view_port.top();
    }

    auto inline_processed = for_inline_boxes([&](const position& box, bool, bool) {
        position box_ = box;
        scroll_box(box_);
        // glyphs extend past the line box
        pixel_t gy = css().get_font_size() * 0.35f;
        pixel_t gx = css().get_font_size() * 0.2f;
        box_.x += add_x - gx;
        box_.y += add_y - gy;
        box_.width += gx * 2;
        box_.height += gy * 2;
        redraw_box(box_);
        return true;
    });

    if(!inline_processed && src_el()->css().get_position() != element_position_fixed &&
       src_el()->css().get_position() != element_position_sticky)
    {
        // recomputed: the cache holds the previous styles
        auto* self             = const_cast<render_item*>(this);
        self->m_ink_generation = -1;
        position ink           = self->ink_bounds();
        if(ink.width < 1000000_px && ink.height < 1000000_px)
        {
            ink.x += add_x;
            ink.y += add_y;
            redraw_box(ink);
            return;
        }
    }

    if(!inline_processed)
    {
        position pos  = m_pos;
        pos          += bx().m_padding;
        pos          += bx().m_borders;
        pos.x        += add_x;
        pos.y        += add_y;

        position ink = pos;
        for(const auto& sh : css().get_box_shadows())
        {
            if(sh.inset) continue;
            pixel_t extent = sh.blur.calc_percent(0_px) + sh.spread.calc_percent(0_px);
            position b     = pos;
            b.x           += sh.x.calc_percent(0_px) - extent;
            b.y           += sh.y.calc_percent(0_px) - extent;
            b.width       += extent * 2_px;
            b.height      += extent * 2_px;
            unite(ink, b);
        }
        const auto& transform = css().get_transform();
        if(!transform.empty())
        {
            float ox = (float) (pos.x + css().get_transform_origin_x().calc_percent(pos.width));
            float oy = (float) (pos.y + css().get_transform_origin_y().calc_percent(pos.height));
            transform_matrix m = transform_matrix::translate(ox, oy) * transform_to_matrix(transform, pos.width, pos.height) *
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
            // antialiased edges can cover one more pixel
            ink = position(pixel_t(min_x - 1), pixel_t(min_y - 1), pixel_t(max_x - min_x + 2), pixel_t(max_y - min_y + 2));
        }
        redraw_box(ink);
    }
}

void yurba::html::render_item::dump(yurba::html::dumper& cout)
{
    cout.begin_node(src_el()->dump_get_name() + "{" + std::string(typeid(*this).name()) + "}");

    auto attrs = src_el()->dump_get_attrs();
    if(!attrs.empty())
    {
        cout.begin_attrs_group("attributes");
        for(const auto& attr : attrs)
        {
            cout.add_attr(std::get<0>(attr), std::get<1>(attr));
        }
        cout.end_attrs_group();
    }

    if(!m_children.empty())
    {
        cout.begin_attrs_group("children");
        for(const auto& el : m_children)
        {
            el->dump(cout);
        }
        cout.end_attrs_group();
    }

    cout.end_node();
}

yurba::html::position yurba::html::render_item::get_placement(bool sticky) const
{
    return placement_of(m_pos, sticky);
}

yurba::html::position yurba::html::render_item::border_box_placement(bool sticky) const
{
    position box = m_pos;
    box.x -= bx().m_padding.left + bx().m_borders.left;
    box.y -= bx().m_padding.top + bx().m_borders.top;
    box.width += bx().m_padding.width() + bx().m_borders.width();
    box.height += bx().m_padding.height() + bx().m_borders.height();
    return placement_of(box, sticky);
}

yurba::html::position yurba::html::render_item::placement_of(position pos, bool sticky) const
{
    if(css().get_position() == element_position_fixed)
    {
        position view_port;
        src_el()->get_document()->container()->get_viewport(view_port);
        pos.x += view_port.left();
        pos.y += view_port.top();
        return pos;
    }
    if(sticky && css().get_position() == element_position_sticky)
    {
        pixel_t dx, dy;
        sticky_offset(dx, dy);
        pos.x += dx;
        pos.y += dy;
    }
    auto cur_el = parent();
    while(cur_el)
    {
        if(cur_el->fx().m_vertical > 0)
        {
            pos = position(cur_el->fx().m_vlog_height - pos.y - pos.height, pos.x, pos.height, pos.width);
        } else if(cur_el->fx().m_vertical < 0)
        {
            pos = position(pos.y, cur_el->fx().m_vlog_width - pos.x - pos.width, pos.height, pos.width);
        }
        if(cur_el->fx().m_multicol) cur_el->multicol_map(pos.x, pos.y, pos.height);
        auto p  = cur_el->calc_placement();
        pos.x  += p.x;
        pos.y  += p.y;
        if(sticky && cur_el->css().get_position() == element_position_sticky)
        {
            pixel_t dx, dy;
            cur_el->sticky_offset(dx, dy);
            pos.x += dx;
            pos.y += dy;
        }

        if(cur_el->css().get_position() == element_position_fixed)
        {
            position view_port;
            src_el()->get_document()->container()->get_viewport(view_port);
            pos.x += view_port.left();
            pos.y += view_port.top();
            return pos;
        }

        cur_el = cur_el->parent();
    }
    return pos;
}
