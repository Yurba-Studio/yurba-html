#include <cmath>
#include <limits>

#include "background.h"
#include "document.h"
#include "document_container.h"
#include "render_item.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace yurba::html
{

    bool html::background::get_layer(int idx, position pos, const element* el,
                                         const std::shared_ptr<render_item>& ri, background_layer& layer) const
    {
        if(idx < 0 || idx >= get_layers_number())
        {
            return false;
        }

        position content_box  = pos;
        position padding_box  = pos;
        padding_box          += ri->get_paddings();
        position border_box   = padding_box;
        border_box           += ri->get_borders();

        layer.border_radius = el->css().get_borders().radius.calc_percents(border_box.width, border_box.height);
        layer.border_box    = border_box;
        layer.is_root       = el->is_root();

        int        clip = 0;
        css_size   size;
        css_length position_x;
        css_length position_y;

        if(idx == static_cast<int>(m_image.size()))
        {
            if(m_image.empty())
            {
                clip = !m_clip.empty() ? m_clip.front() : background_box_border;
            } else
            {
                clip = m_clip.empty() ? background_box_border : m_clip[(idx - 1) % m_clip.size()];
            }
        } else
        {
            layer.attachment      = m_attachment.empty()
                                        ? background_attachment_scroll
                                        : static_cast<background_attachment>(m_attachment[idx % m_attachment.size()]);
            layer.repeat          = m_repeat.empty() ? background_repeat_repeat
                                                     : static_cast<background_repeat>(m_repeat[idx % m_repeat.size()]);
            clip                  = m_clip.empty() ? background_box_border : m_clip[idx % m_clip.size()];
            int            origin = m_origin.empty() ? background_box_padding : m_origin[idx % m_origin.size()];
            const css_size auto_auto(css_length::predef_value(background_size_auto),
                                     css_length::predef_value(background_size_auto));
            size = m_size.empty() ? auto_auto : m_size[idx % m_size.size()];
            position_x =
                m_position_x.empty() ? css_length(0, css_units_percentage) : m_position_x[idx % m_position_x.size()];
            position_y =
                m_position_y.empty() ? css_length(0, css_units_percentage) : m_position_y[idx % m_position_y.size()];

            switch(origin)
            {
            case background_box_border:
                layer.origin_box = border_box;
                break;
            case background_box_content:
                layer.origin_box = content_box;
                break;
            default:
                layer.origin_box = padding_box;
                break;
            }
        }

        switch(clip)
        {
        // inner box corners get radii reduced by the widths around them
        case background_box_padding:
            layer.clip_box       = padding_box;
            layer.border_box     = padding_box;
            layer.border_radius -= ri->get_borders();
            break;
        case background_box_content:
            layer.clip_box       = content_box;
            layer.border_box     = content_box;
            layer.border_radius -= ri->get_borders();
            layer.border_radius -= ri->get_paddings();
            break;
        case background_box_text:
            layer.clip_box  = border_box;
            layer.clip_text = true;
            break;
        default:
            layer.clip_box = border_box;
            break;
        }
        // a local background scrolls with the content, inside the scrollport
        if(layer.attachment == background_attachment_local && idx < static_cast<int>(m_image.size()))
        {
            if(const auto& sv = ri->get_scroll_view())
            {
                layer.origin_box.x -= sv->get_left();
                layer.origin_box.y -= sv->get_top();
                if(clip == background_box_border) layer.clip_box = padding_box;
            }
        }

        html::size bg_size(layer.origin_box.width, layer.origin_box.height);

        if(get_layer_type(idx) == type_image)
        {
            auto image_layer = get_image_layer(idx);
            if(image_layer)
            {
                html::size img_size;
                el->get_document()->container()->get_image_size(image_layer->url.c_str(), image_layer->base_url.c_str(),
                                                                img_size);
                if(img_size.width != 0_px && img_size.height != 0_px)
                {
                    html::size img_new_sz    = img_size;
                    pixel_t        img_ar_width  = img_size.width / img_size.height;
                    pixel_t        img_ar_height = img_size.height / img_size.width;

                    // css-backgrounds §3.9: an image with a ratio and no size is drawn as large as fits, as with
                    // contain (bing.com's menu icon is an SVG with only a viewBox)
                    int keyword = size.width.is_predefined() ? size.width.predef() : -1;
                    if(keyword == background_size_auto && size.height.is_predefined() &&
                       el->get_document()->container()->image_has_ratio_only(image_layer->url.c_str(), image_layer->base_url.c_str()))
                    {
                        keyword = background_size_contain;
                    }
                    if(size.width.is_predefined())
                    {
                        switch(keyword)
                        {
                        case background_size_contain:
                            if((layer.origin_box.width * img_ar_height) <= layer.origin_box.height)
                            {
                                img_new_sz.width  = layer.origin_box.width;
                                img_new_sz.height = layer.origin_box.width * img_ar_height;
                            } else
                            {
                                img_new_sz.height = layer.origin_box.height;
                                img_new_sz.width  = layer.origin_box.height * img_ar_width;
                            }
                            break;
                        case background_size_cover:
                            if((layer.origin_box.width * img_ar_height) >= layer.origin_box.height)
                            {
                                img_new_sz.width  = layer.origin_box.width;
                                img_new_sz.height = layer.origin_box.width * img_ar_height;
                            } else
                            {
                                img_new_sz.height = layer.origin_box.height;
                                img_new_sz.width  = layer.origin_box.height * img_ar_width;
                            }
                            break;
                        case background_size_auto:
                            if(!size.height.is_predefined())
                            {
                                img_new_sz.height = size.height.calc_percent(layer.origin_box.height);
                                img_new_sz.width  = img_new_sz.height * img_ar_width;
                            }
                            break;
                        }
                    } else
                    {
                        img_new_sz.width = size.width.calc_percent(layer.origin_box.width);
                        if(size.height.is_predefined())
                        {
                            img_new_sz.height = img_new_sz.width * img_ar_height;
                        } else
                        {
                            img_new_sz.height = size.height.calc_percent(layer.origin_box.height);
                        }
                    }
                    bg_size = img_new_sz;
                }
            }
        } else
        {
            if(!size.width.is_predefined())
            {
                bg_size.width = size.width.calc_percent(layer.origin_box.width);
            }
            if(!size.height.is_predefined())
            {
                bg_size.height = size.height.calc_percent(layer.origin_box.height);
            }
        }

        position new_origin_box;
        new_origin_box.width  = bg_size.width;
        new_origin_box.height = bg_size.height;
        new_origin_box.x      = layer.origin_box.x + position_x.calc_percent(layer.origin_box.width - bg_size.width);
        new_origin_box.y      = layer.origin_box.y + position_y.calc_percent(layer.origin_box.height - bg_size.height);
        layer.origin_box      = new_origin_box;

        return true;
    }

    std::unique_ptr<html::background_layer::image> html::background::get_image_layer(int idx) const
    {
        if(idx >= 0 && idx < static_cast<int>(m_image.size()))
        {
            if(m_image[idx].type == image::type_url)
            {
                auto ret      = std::make_unique<background_layer::image>();
                ret->url      = m_image[idx].url;
                ret->base_url = m_baseurl;
                return ret;
            }
        }
        return {};
    }

    std::unique_ptr<html::background_layer::color> html::background::get_color_layer(int idx) const
    {
        if(idx == static_cast<int>(m_image.size()))
        {
            auto ret   = std::make_unique<background_layer::color>();
            ret->color = m_color;
            return ret;
        }
        return {};
    }

    static void end_points_from_angle(float angle_deg, const html::size& size, html::pointF& first_point,
                                   html::pointF& second_point)
    {
        angle_deg = fmodf(angle_deg, 360);
        if(angle_deg < 0)
        {
            angle_deg += 360;
        }

        if(pixel_t(angle_deg) == 0_px)
        {
            first_point.set(0, static_cast<float>(size.height));
            second_point.set(0, 0);
            return;
        }

        if(pixel_t(angle_deg) == 90_px)
        {
            first_point.set(0, 0);
            second_point.set(static_cast<float>(size.width), 0);
            return;
        }

        if(pixel_t(angle_deg) == 180_px)
        {
            first_point.set(0, 0);
            second_point.set(0, static_cast<float>(size.height));
            return;
        }

        if(pixel_t(angle_deg) == 270_px)
        {
            first_point.set(static_cast<float>(size.width), 0);
            second_point.set(0, 0);
            return;
        }

        // angle_deg is a bearing (0deg = N), but tan expects 0deg = E
        auto slope = static_cast<float>(tan((90.0 - angle_deg) * M_PI / 180.0));

        float perpendicular_slope = -1 / slope;

        // relative to the center, +y = up
        float            half_height = static_cast<float>(size.height) / 2.0f;
        float            half_width  = static_cast<float>(size.width) / 2.0f;
        html::pointF end_corner;
        if(angle_deg < 90)
        {
            end_corner.set(half_width, half_height);
        } else if(angle_deg < 180)
        {
            end_corner.set(half_width, -half_height);
        } else if(angle_deg < 270)
        {
            end_corner.set(-half_width, -half_height);
        } else
        {
            end_corner.set(-half_width, half_height);
        }

        // the end point is where the gradient line meets the perpendicular through the corner
        float c     = end_corner.y - perpendicular_slope * end_corner.x;
        float end_x = c / (slope - perpendicular_slope);
        float end_y = perpendicular_slope * end_x + c;

        // back to drawing space, +y = down
        second_point.set(half_width + end_x, half_height - end_y);
        first_point.set(half_width - end_x, half_height + end_y);
    }

    static float distance(const html::pointF& p1, const html::pointF& p2)
    {
        double dx = p2.x - p1.x;
        double dy = p2.y - p1.y;
        return static_cast<float>(sqrt(dx * dx + dy * dy));
    }

    std::unique_ptr<html::background_layer::linear_gradient> html::background::get_linear_gradient_layer(
        int idx, const background_layer& layer) const
    {
        if(idx < 0 || idx >= static_cast<int>(m_image.size()))
        {
            return {};
        }
        if(m_image[idx].type != image::type_gradient)
        {
            return {};
        }
        if(m_image[idx].m_gradient.m_type != _linear_gradient_ &&
           m_image[idx].m_gradient.m_type != _repeating_linear_gradient_)
        {
            return {};
        }

        auto  ret = std::make_unique<background_layer::linear_gradient>();
        float angle;
        if(m_image[idx].m_gradient.m_side == 0)
        {
            angle = m_image[idx].m_gradient.angle;
        } else
        {
            auto rise = static_cast<float>(layer.origin_box.width);
            auto run  = static_cast<float>(layer.origin_box.height);
            if(m_image[idx].m_gradient.m_side & gradient_side_left)
            {
                run *= -1;
            }
            if(m_image[idx].m_gradient.m_side & gradient_side_bottom)
            {
                rise *= -1;
            }
            angle = static_cast<float>(90 - atan2(rise, run) * 180 / M_PI);
        }
        end_points_from_angle(angle,
                              {static_cast<float>(layer.origin_box.width), static_cast<float>(layer.origin_box.height)},
                              ret->start, ret->end);
        ret->start.x += static_cast<float>(layer.origin_box.x);
        ret->start.y += static_cast<float>(layer.origin_box.y);
        ret->end.x   += static_cast<float>(layer.origin_box.x);
        ret->end.y   += static_cast<float>(layer.origin_box.y);

        auto line_len = distance(ret->start, ret->end);

        if(!ret->prepare_color_points(line_len, m_image[idx].m_gradient.m_type, m_image[idx].m_gradient.m_colors))
        {
            return {};
        }

        return ret;
    }

    static inline html::pointF calc_ellipse_radius(const html::pointF& offset, float aspect_ratio)
    {
        if(!std::isfinite(aspect_ratio) || pixel_t(aspect_ratio) == 0_px)
        {
            return {0, 0};
        }

        // x^2/a^2 + y^2/b^2 = 1 with b = a / aspect_ratio
        float a = sqrtf(offset.x * offset.x + offset.y * offset.y * aspect_ratio * aspect_ratio);
        return {a, a / aspect_ratio};
    }

    static inline html::pointF find_corner(const html::pointF& center, const html::position& box,
                                               bool farthest)
    {
        struct descr
        {
            float distance;
            float x;
            float y;

            descr(float _distance, float _x, float _y) :
                distance(_distance),
                x(_x),
                y(_y)
            {
            }
        };

        html::pointF ret;

        ret.x     = static_cast<float>(box.left());
        ret.y     = static_cast<float>(box.top());
        auto dist = distance(center, {static_cast<float>(box.left()), static_cast<float>(box.top())});

        auto next_dist = distance(center, {static_cast<float>(box.right()), static_cast<float>(box.top())});
        if((farthest && next_dist > dist) || (!farthest && next_dist < dist))
        {
            ret.x = static_cast<float>(box.right());
            ret.y = static_cast<float>(box.top());
            dist  = next_dist;
        }

        next_dist = distance(center, {static_cast<float>(box.right()), static_cast<float>(box.bottom())});
        if((farthest && next_dist > dist) || (!farthest && next_dist < dist))
        {
            ret.x = static_cast<float>(box.right());
            ret.y = static_cast<float>(box.bottom());
            dist  = next_dist;
        }

        next_dist = distance(center, {static_cast<float>(box.left()), static_cast<float>(box.bottom())});
        if((farthest && next_dist > dist) || (!farthest && next_dist < dist))
        {
            ret.x = static_cast<float>(box.left());
            ret.y = static_cast<float>(box.bottom());
        }

        ret.x -= center.x;
        ret.y -= center.y;

        return ret;
    }

    std::unique_ptr<html::background_layer::radial_gradient> html::background::get_radial_gradient_layer(
        int idx, const background_layer& layer) const
    {
        if(idx < 0 || idx >= static_cast<int>(m_image.size()))
        {
            return {};
        }
        if(m_image[idx].type != image::type_gradient)
        {
            return {};
        }
        if(m_image[idx].m_gradient.m_type != _radial_gradient_ &&
           m_image[idx].m_gradient.m_type != _repeating_radial_gradient_)
        {
            return {};
        }

        auto ret = std::make_unique<background_layer::radial_gradient>();

        ret->position.x = static_cast<float>(layer.origin_box.x) + static_cast<float>(layer.origin_box.width) / 2.0f;
        ret->position.y = static_cast<float>(layer.origin_box.y) + static_cast<float>(layer.origin_box.height) / 2.0f;

        if(m_image[idx].m_gradient.m_side & gradient_side_left)
        {
            ret->position.x = static_cast<float>(layer.origin_box.left());
        } else if(m_image[idx].m_gradient.m_side & gradient_side_right)
        {
            ret->position.x = static_cast<float>(layer.origin_box.right());
        } else if(m_image[idx].m_gradient.m_side & gradient_side_x_center)
        {
            ret->position.x =
                static_cast<float>(layer.origin_box.left()) + static_cast<float>(layer.origin_box.width) / 2.0f;
        } else if(m_image[idx].m_gradient.m_side & gradient_side_x_length)
        {
            ret->position.x =
                static_cast<float>(layer.origin_box.left()) +
                static_cast<float>(m_image[idx].m_gradient.position_x.calc_percent(layer.origin_box.width));
        }

        if(m_image[idx].m_gradient.m_side & gradient_side_top)
        {
            ret->position.y = static_cast<float>(layer.origin_box.top());
        } else if(m_image[idx].m_gradient.m_side & gradient_side_bottom)
        {
            ret->position.y = static_cast<float>(layer.origin_box.bottom());
        } else if(m_image[idx].m_gradient.m_side & gradient_side_y_center)
        {
            ret->position.y =
                static_cast<float>(layer.origin_box.top()) + static_cast<float>(layer.origin_box.height) / 2.0f;
        } else if(m_image[idx].m_gradient.m_side & gradient_side_y_length)
        {
            ret->position.y =
                static_cast<float>(layer.origin_box.top()) +
                static_cast<float>(m_image[idx].m_gradient.position_y.calc_percent(layer.origin_box.height));
        }

        if(m_image[idx].m_gradient.radial_extent)
        {
            switch(m_image[idx].m_gradient.radial_extent)
            {

            case radial_extent_closest_corner:
                {
                    if(m_image[idx].m_gradient.radial_shape == radial_shape_circle)
                    {
                        float corner1 = distance(ret->position, {static_cast<float>(layer.origin_box.left()),
                                                                 static_cast<float>(layer.origin_box.top())});
                        float corner2 = distance(ret->position, {static_cast<float>(layer.origin_box.right()),
                                                                 static_cast<float>(layer.origin_box.top())});
                        float corner3 = distance(ret->position, {static_cast<float>(layer.origin_box.left()),
                                                                 static_cast<float>(layer.origin_box.bottom())});
                        float corner4 = distance(ret->position, {static_cast<float>(layer.origin_box.right()),
                                                                 static_cast<float>(layer.origin_box.bottom())});
                        ret->radius.x = ret->radius.y = std::min({corner1, corner2, corner3, corner4});
                    } else
                    {
                        // same aspect ratio as closest-side
                        float aspect_ratio =
                            std::min(std::abs(ret->position.x - static_cast<float>(layer.origin_box.left())),
                                     std::abs(ret->position.x - static_cast<float>(layer.origin_box.right()))) /
                            std::min(std::abs(ret->position.y - static_cast<float>(layer.origin_box.top())),
                                     std::abs(ret->position.y - static_cast<float>(layer.origin_box.bottom())));

                        auto corner   = find_corner(ret->position, layer.origin_box, false);
                        auto radius   = calc_ellipse_radius(corner, aspect_ratio);
                        ret->radius.x = radius.x;
                        ret->radius.y = radius.y;
                    }
                }
                break;
            case radial_extent_closest_side:
                if(m_image[idx].m_gradient.radial_shape == radial_shape_circle)
                {
                    ret->radius.x = ret->radius.y = std::min({
                        std::abs(ret->position.x - static_cast<float>(layer.origin_box.left())),
                        std::abs(ret->position.x - static_cast<float>(layer.origin_box.right())),
                        std::abs(ret->position.y - static_cast<float>(layer.origin_box.top())),
                        std::abs(ret->position.y - static_cast<float>(layer.origin_box.bottom())),
                    });
                } else
                {
                    ret->radius.x = std::min(std::abs(ret->position.x - static_cast<float>(layer.origin_box.left())),
                                             std::abs(ret->position.x - static_cast<float>(layer.origin_box.right())));
                    ret->radius.y = std::min(std::abs(ret->position.y - static_cast<float>(layer.origin_box.top())),
                                             std::abs(ret->position.y - static_cast<float>(layer.origin_box.bottom())));
                }
                break;
            case radial_extent_farthest_corner:
                {
                    if(m_image[idx].m_gradient.radial_shape == radial_shape_circle)
                    {
                        float corner1 = distance(ret->position, {static_cast<float>(layer.origin_box.left()),
                                                                 static_cast<float>(layer.origin_box.top())});
                        float corner2 = distance(ret->position, {static_cast<float>(layer.origin_box.right()),
                                                                 static_cast<float>(layer.origin_box.top())});
                        float corner3 = distance(ret->position, {static_cast<float>(layer.origin_box.left()),
                                                                 static_cast<float>(layer.origin_box.bottom())});
                        float corner4 = distance(ret->position, {static_cast<float>(layer.origin_box.right()),
                                                                 static_cast<float>(layer.origin_box.bottom())});
                        ret->radius.x = ret->radius.y = std::max({corner1, corner2, corner3, corner4});
                    } else
                    {
                        // same aspect ratio as farthest-side
                        float aspect_ratio =
                            std::max(std::abs(ret->position.x - static_cast<float>(layer.origin_box.left())),
                                     std::abs(ret->position.x - static_cast<float>(layer.origin_box.right()))) /
                            std::max(std::abs(ret->position.y - static_cast<float>(layer.origin_box.top())),
                                     std::abs(ret->position.y - static_cast<float>(layer.origin_box.bottom())));

                        auto corner   = find_corner(ret->position, layer.origin_box, true);
                        auto radius   = calc_ellipse_radius(corner, aspect_ratio);
                        ret->radius.x = radius.x;
                        ret->radius.y = radius.y;
                    }
                }
                break;
            case radial_extent_farthest_side:
                if(m_image[idx].m_gradient.radial_shape == radial_shape_circle)
                {
                    ret->radius.x = ret->radius.y = std::max({
                        std::abs(ret->position.x - static_cast<float>(layer.origin_box.left())),
                        std::abs(ret->position.x - static_cast<float>(layer.origin_box.right())),
                        std::abs(ret->position.y - static_cast<float>(layer.origin_box.top())),
                        std::abs(ret->position.y - static_cast<float>(layer.origin_box.bottom())),
                    });
                } else
                {
                    ret->radius.x = std::max(std::abs(ret->position.x - static_cast<float>(layer.origin_box.left())),
                                             std::abs(ret->position.x - static_cast<float>(layer.origin_box.right())));
                    ret->radius.y = std::max(std::abs(ret->position.y - static_cast<float>(layer.origin_box.top())),
                                             std::abs(ret->position.y - static_cast<float>(layer.origin_box.bottom())));
                }
                break;
            default:
                break;
            }
        }
        if(!m_image[idx].m_gradient.radial_radius_x.is_predefined())
        {
            ret->radius.x =
                static_cast<float>(m_image[idx].m_gradient.radial_radius_x.calc_percent(layer.origin_box.width));
        }
        if(!m_image[idx].m_gradient.radial_radius_y.is_predefined())
        {
            ret->radius.y =
                static_cast<float>(m_image[idx].m_gradient.radial_radius_y.calc_percent(layer.origin_box.height));
        } else if(!m_image[idx].m_gradient.radial_radius_x.is_predefined())
        {
            // one length is the radius of a circle (it was a circle of no height: the last colour everywhere)
            ret->radius.y = ret->radius.x;
        }

        if(ret->prepare_color_points(ret->radius.x, m_image[idx].m_gradient.m_type, m_image[idx].m_gradient.m_colors))
        {
            return ret;
        }

        return {};
    }

    std::unique_ptr<html::background_layer::conic_gradient> html::background::get_conic_gradient_layer(
        int idx, const background_layer& layer) const
    {
        if(idx < 0 || idx >= static_cast<int>(m_image.size()))
        {
            return {};
        }
        if(m_image[idx].type != image::type_gradient)
        {
            return {};
        }
        if(m_image[idx].m_gradient.m_type != _conic_gradient_ &&
           m_image[idx].m_gradient.m_type != _repeating_conic_gradient_)
        {
            return {};
        }

        auto ret = std::make_unique<background_layer::conic_gradient>();

        ret->position.x = static_cast<float>(layer.origin_box.x) + static_cast<float>(layer.origin_box.width) / 2.0f;
        ret->position.y = static_cast<float>(layer.origin_box.y) + static_cast<float>(layer.origin_box.height) / 2.0f;

        if(m_image[idx].m_gradient.m_side & gradient_side_left)
        {
            ret->position.x = static_cast<float>(layer.origin_box.left());
        } else if(m_image[idx].m_gradient.m_side & gradient_side_right)
        {
            ret->position.x = static_cast<float>(layer.origin_box.right());
        } else if(m_image[idx].m_gradient.m_side & gradient_side_x_center)
        {
            ret->position.x =
                static_cast<float>(layer.origin_box.left()) + static_cast<float>(layer.origin_box.width) / 2.0f;
        } else if(m_image[idx].m_gradient.m_side & gradient_side_x_length)
        {
            ret->position.x =
                static_cast<float>(layer.origin_box.left()) +
                static_cast<float>(m_image[idx].m_gradient.position_x.calc_percent(layer.origin_box.width));
        }

        if(m_image[idx].m_gradient.m_side & gradient_side_top)
        {
            ret->position.y = static_cast<float>(layer.origin_box.top());
        } else if(m_image[idx].m_gradient.m_side & gradient_side_bottom)
        {
            ret->position.y = static_cast<float>(layer.origin_box.bottom());
        } else if(m_image[idx].m_gradient.m_side & gradient_side_y_center)
        {
            ret->position.y =
                static_cast<float>(layer.origin_box.top()) + static_cast<float>(layer.origin_box.height) / 2.0f;
        } else if(m_image[idx].m_gradient.m_side & gradient_side_y_length)
        {
            ret->position.y =
                static_cast<float>(layer.origin_box.top()) +
                static_cast<float>(m_image[idx].m_gradient.position_y.calc_percent(layer.origin_box.height));
        }

        ret->angle             = m_image[idx].m_gradient.conic_from_angle;
        ret->color_space       = m_image[idx].m_gradient.color_space;
        ret->hue_interpolation = m_image[idx].m_gradient.hue_interpolation;

        float corner1 = distance(
            ret->position, {static_cast<float>(layer.origin_box.left()), static_cast<float>(layer.origin_box.top())});
        float corner2 = distance(
            ret->position, {static_cast<float>(layer.origin_box.right()), static_cast<float>(layer.origin_box.top())});
        float corner3 = distance(ret->position, {static_cast<float>(layer.origin_box.left()),
                                                 static_cast<float>(layer.origin_box.bottom())});
        float corner4 = distance(ret->position, {static_cast<float>(layer.origin_box.right()),
                                                 static_cast<float>(layer.origin_box.bottom())});
        ret->radius   = std::max({corner1, corner2, corner3, corner4});

        if(ret->prepare_color_points(0, m_image[idx].m_gradient.m_type, m_image[idx].m_gradient.m_colors))
        {
            return ret;
        }

        return {};
    }

    html::background::layer_type html::background::get_layer_type(int idx) const
    {
        if(idx >= 0 && idx < static_cast<int>(m_image.size()))
        {
            switch(m_image[idx].type)
            {

            case image::type_url:
                return type_image;
            case image::type_gradient:
                switch(m_image[idx].m_gradient.m_type)
                {
                case _linear_gradient_:
                case _repeating_linear_gradient_:
                    return type_linear_gradient;
                case _radial_gradient_:
                case _repeating_radial_gradient_:
                    return type_radial_gradient;
                case _conic_gradient_:
                case _repeating_conic_gradient_:
                    return type_conic_gradient;
                default:
                    break;
                }
                break;
            default:
                break;
            }
        } else if(idx == static_cast<int>(m_image.size()))
        {
            return type_color;
        }
        return type_none;
    }

    void html::background::draw_layer(uint_ptr hdc, int idx, const background_layer& layer,
                                          document_container* container) const
    {
        switch(get_layer_type(idx))
        {
        case background::type_color:
            {
                auto color_layer = get_color_layer(idx);
                if(color_layer)
                {
                    container->draw_solid_fill(hdc, layer, color_layer->color);
                }
            }
            break;
        case background::type_image:
            if(layer.origin_box.width != 0_px && layer.origin_box.height != 0_px)
            {
                auto image_layer = get_image_layer(idx);
                if(image_layer)
                {
                    container->draw_image(hdc, layer, image_layer->url, image_layer->base_url);
                }
            }
            break;
        case background::type_linear_gradient:
            if(layer.origin_box.width != 0_px && layer.origin_box.height != 0_px)
            {
                auto gradient_layer = get_linear_gradient_layer(idx, layer);
                if(gradient_layer)
                {
                    container->draw_linear_gradient(hdc, layer, *gradient_layer);
                }
            }
            break;
        case background::type_radial_gradient:
            if(layer.origin_box.width != 0_px && layer.origin_box.height != 0_px)
            {
                auto gradient_layer = get_radial_gradient_layer(idx, layer);
                if(gradient_layer)
                {
                    container->draw_radial_gradient(hdc, layer, *gradient_layer);
                }
            }
            break;
        case background::type_conic_gradient:
            if(layer.origin_box.width != 0_px && layer.origin_box.height != 0_px)
            {
                auto gradient_layer = get_conic_gradient_layer(idx, layer);
                if(gradient_layer)
                {
                    container->draw_conic_gradient(hdc, layer, *gradient_layer);
                }
            }
            break;
        default:
            break;
        }
    }

    // repeats the stops to cover [0, 1]; if that needs too many, uses the average color
    static void repeat_color_points(std::vector<html::background_layer::color_point>& color_points)
    {
        using point         = html::background_layer::color_point;
        const size_t n      = color_points.size();
        double       first  = color_points.front().offset;
        double       last   = color_points.back().offset;
        const double period = last - first;
        if(first <= 0 && last >= 1) return;
        // shift into [0, period) so huge offsets don't need millions of periods
        if(period > 0 && std::isfinite(period) && std::isfinite(first))
        {
            const double shift = std::floor(first / period) * period;
            if(shift != 0)
            {
                for(auto& pt : color_points) pt.offset = static_cast<float>(pt.offset - shift);
                first = color_points.front().offset;
                last  = color_points.back().offset;
            }
        }
        const double before     = first > 0 ? std::ceil(first / period) : 0;
        const double after      = last < 1 ? std::ceil((1 - last) / period) : 0;
        const double max_points = 16384;
        if(!((before + after + 1) * static_cast<double>(n) <= max_points))
        {
            web_color avg = color_points.back().color;
            if(period > 0 && std::isfinite(period))
            {
                double sum[4] = {0, 0, 0, 0};
                for(size_t i = 0; i + 1 < n; i++)
                {
                    double      w = (color_points[i + 1].offset - color_points[i].offset) / period / 2;
                    const auto& a = color_points[i].color;
                    const auto& b = color_points[i + 1].color;
                    sum[0] += w * (a.red + b.red);
                    sum[1] += w * (a.green + b.green);
                    sum[2] += w * (a.blue + b.blue);
                    sum[3] += w * (a.alpha + b.alpha);
                }
                auto to_byte = [](double v) { return static_cast<byte>(!(v >= 0) ? 0 : v > 255 ? 255 : std::round(v)); };
                avg = web_color(to_byte(sum[0]), to_byte(sum[1]), to_byte(sum[2]), to_byte(sum[3]));
            }
            color_points.clear();
            color_points.emplace_back(0.0f, avg);
            color_points.emplace_back(1.0f, avg);
            return;
        }
        const int          kb = static_cast<int>(before);
        const int          ka = static_cast<int>(after);
        std::vector<point> result;
        result.reserve(static_cast<size_t>(kb + ka + 1) * n);
        auto add = [&](size_t i, int k) {
            result.push_back(color_points[i]);
            result.back().offset = static_cast<float>(color_points[i].offset + k * period);
        };
        if(kb > 0)
        {
            // the first period starts with the last stop at or before 0
            size_t start = 0;
            for(size_t i = n; i-- > 0;)
            {
                if(color_points[i].offset - kb * period <= 0)
                {
                    start = i;
                    break;
                }
            }
            for(int k = -kb; k < 0; k++)
            {
                for(size_t i = k == -kb ? start : 0; i < n; i++) add(i, k);
            }
        }
        result.insert(result.end(), color_points.begin(), color_points.end());
        if(ka > 0)
        {
            size_t end = n - 1;
            for(size_t i = 0; i < n; i++)
            {
                if(color_points[i].offset + ka * period >= 1)
                {
                    end = i;
                    break;
                }
            }
            for(int k = 1; k <= ka; k++)
            {
                for(size_t i = 0; i < (k == ka ? end + 1 : n); i++) add(i, k);
            }
        }
        color_points.swap(result);
    }

    void html::background_layer::gradient_base::color_points_transparent_fix()
    {
        for(int i = 0; i < static_cast<int>(color_points.size()); i++)
        {
            if(color_points[i].color.alpha == 0)
            {
                if(i == 0)
                {
                    if(i + 1 < static_cast<int>(color_points.size()))
                    {
                        color_points[i].color       = color_points[i + 1].color;
                        color_points[i].color.alpha = 0;
                    }
                } else if(i + 1 == static_cast<int>(color_points.size()))
                {
                    if(i - 1 >= 0)
                    {
                        color_points[i].color       = color_points[i - 1].color;
                        color_points[i].color.alpha = 0;
                    }
                } else
                {
                    color_points[i].color       = color_points[i + 1].color;
                    color_points[i].color.alpha = 0;
                    background_layer::color_point cpt;
                    cpt.color       = color_points[i - 1].color;
                    cpt.color.alpha = 0;
                    cpt.offset      = color_points[i].offset;
                    color_points.emplace(std::next(color_points.begin(), i), cpt);
                    i++;
                }
            }
        }
    }

    float normalize_length(css_length length, float line_len)
    {
        if(length.units() == css_units_percentage)
        {
            return length.val() / 100.0f;
        }
        // in calc() the percentage is of the gradient line
        if(length.calc())
        {
            if(pixel_t(line_len) == 0_px) return 0;
            return static_cast<float>(length.calc_percent(pixel_t(line_len))) / line_len;
        }
        if(pixel_t(line_len) != 0_px)
        {
            return length.val() / line_len;
        }
        return length.val();
    }

    bool html::background_layer::gradient_base::prepare_color_points(
        float line_len, string_id g_type, const std::vector<gradient::color_stop>& colors)
    {
        bool repeating = g_type == _repeating_linear_gradient_ || g_type == _repeating_radial_gradient_ ||
                         g_type == _repeating_conic_gradient_;
        // color stop fixup; unpositioned stops start as NaN
        const float unset           = std::numeric_limits<float>::quiet_NaN();
        bool        has_transparent = false;
        for(const auto& item : colors)
        {
            if(item.is_color_hint)
            {
                if(!color_points.empty())
                {
                    color_points.back().hint =
                        item.length ? normalize_length(*item.length, line_len) : *item.angle / 360;
                }
                continue;
            }
            if(item.color.alpha == 0)
            {
                has_transparent = true;
            }
            if(item.length)
            {
                color_points.emplace_back(normalize_length(*item.length, line_len), item.color);
            } else if(item.angle)
            {
                color_points.emplace_back(*item.angle / 360, item.color);
            } else
            {
                color_points.emplace_back(unset, item.color);
            }
        }
        if(color_points.empty())
        {
            return false;
        }

        // 1. first and last default to 0% and 100%
        if(std::isnan(color_points.front().offset)) color_points.front().offset = 0;
        if(std::isnan(color_points.back().offset)) color_points.back().offset = 1;
        // 2. positions never decrease
        float max_offset = color_points.front().offset;
        for(auto& pt : color_points)
        {
            if(std::isnan(pt.offset)) continue;
            if(pt.offset < max_offset) pt.offset = max_offset;
            max_offset = pt.offset;
        }
        // 3. unpositioned stops are spaced evenly
        for(size_t i = 1; i < color_points.size(); i++)
        {
            if(!std::isnan(color_points[i].offset)) continue;
            size_t j = i + 1;
            while(std::isnan(color_points[j].offset)) j++;
            float start = color_points[i - 1].offset;
            float step  = (color_points[j].offset - start) / static_cast<float>(j - i + 1);
            for(size_t k = i; k < j; k++)
            {
                color_points[k].offset = start + step * static_cast<float>(k - i + 1);
            }
            i = j;
        }

        if(!repeating)
        {
            if(color_points.front().offset > 0)
            {
                color_points.emplace(color_points.begin(), 0.0f, color_points.front().color);
            }
            if(color_points.back().offset < 1)
            {
                color_points.emplace_back(1.0f, color_points.back().color);
            }
        }

        if(has_transparent)
        {
            color_points_transparent_fix();
        }

        if(repeating)
        {
            if(color_points.back().offset - color_points.front().offset < 1e-6f)
            {
                web_color color = color_points.back().color;
                color_points.clear();
                color_points.emplace_back(0.0f, color);
                color_points.emplace_back(1.0f, color);
                return true;
            }
            repeat_color_points(color_points);
        }

        return true;
    }

} // namespace yurba::html
