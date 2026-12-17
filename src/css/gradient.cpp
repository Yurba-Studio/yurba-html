#include "html.h"
#include "gradient.h"
#include "css_parser.h"

namespace yurba::html
{

    bool parse_linear_gradient_direction(const css_token_vector& tokens, int& index, float& angle, int& side);
    bool parse_linear_gradient_direction_and_interpolation(const css_token_vector& tokens, gradient& gradient);
    bool parse_color_interpolation_method(const css_token_vector& tokens, int& index, color_space_t& color_space,
                                          hue_interpolation_t& hue_interpolation);
    bool parse_gradient_position(const css_token_vector& tokens, int& index, gradient& gradient);
    bool parse_radial_gradient_shape_size_position_interpolation(const css_token_vector& tokens, gradient& result);
    bool parse_conic_gradient_angle_position_interpolation(const css_token_vector& tokens, gradient& gradient);
    template <class T>
    bool parse_color_stop_list(const std::vector<css_token_vector>& list, gradient& grad,
                               document_container* container);

    using parse_fn = std::function<bool(const css_token_vector& tokens, int& index)>;

    parse_fn opt(const parse_fn& a)
    {
        return [=](auto&... x) {
            a(x...);
            return true;
        };
    }

    parse_fn seq(const parse_fn& a, const parse_fn& b)
    {
        return [=](auto& t, auto& i) {
            auto save   = i;
            bool result = a(t, i) && b(t, i);
            if(!result)
            {
                i = save;
            }
            return result;
        };
    }

    // not an operator||: a || b || c would group as (a || b) || c, a different grammar
    parse_fn oror(const parse_fn& a, const parse_fn& b)
    {
        return [=](auto&... x) {
            if(a(x...))
            {
                b(x...);
                return true;
            }
            if(b(x...))
            {
                a(x...);
                return true;
            }
            return false;
        };
    }

    parse_fn operator""_x(const char* str, size_t len)
    {
        return [=](const css_token_vector& tokens, int& index) {
            if(at(tokens, index).ident() == std::string(str, len))
            {
                index++;
                return true;
            }
            return false;
        };
    }

    bool end(const css_token_vector& tokens, int index)
    {
        return index == static_cast<int>(tokens.size());
    }

    // -webkit-linear-gradient() and -webkit-radial-gradient() (repeating- too) written as the gradient functions of
    // today. Sheets made before 2013 have only these, and a page with only these had no background. The old linear
    // gradient names the side it starts at, not the one it goes to, and its angles turn the other way from the right;
    // the old radial one puts the position first and calls the sizes cover and contain. False if kind is neither.
    // -webkit-gradient(linear, left top, left bottom, from(red), color-stop(0.5, green), to(blue)) and its radial
    // form (two circles), the first syntax there was: points instead of a direction, stops as functions in any
    // order. A point is a side or a percentage of the box, or a number of pixels.
    static bool oldest_gradient(const css_token_vector& value, std::string& out)
    {
        auto list = parse_comma_separated_list(value);
        if(list.size() < 4 || list[0].size() != 1 || list[0][0].type != IDENT) return false;
        const std::string kind   = lowcase(list[0][0].name());
        const bool        radial = kind == "radial";
        if(!radial && kind != "linear") return false;
        struct coord
        {
            float v      = 0;
            bool  pixels = false;
        };
        auto point = [](const css_token_vector& item, coord& x, coord& y) {
            if(item.size() != 2) return false;
            coord* to[2] = {&x, &y};
            for(int i = 0; i < 2; i++)
            {
                const css_token& t = item[i];
                if(t.type == PERCENTAGE) to[i]->v = t.n.number / 100;
                else if(t.type == NUMBER)
                {
                    to[i]->v      = t.n.number;
                    to[i]->pixels = t.n.number != 0;
                } else if(t.type == IDENT)
                {
                    const std::string name = lowcase(t.name());
                    if(name == "center") to[i]->v = 0.5f;
                    else if(name == (i ? "bottom" : "right")) to[i]->v = 1;
                    else if(name != (i ? "top" : "left")) return false;
                } else return false;
            }
            return true;
        };
        auto number = [](const css_token_vector& item, float& v) {
            if(item.size() != 1 || item[0].type != NUMBER) return false;
            v = item[0].n.number;
            return true;
        };
        coord x0, y0, x1, y1;
        float r0 = 0, r1 = 0;
        size_t first;
        if(radial)
        {
            if(list.size() < 6 || !point(list[1], x0, y0) || !number(list[2], r0) || !point(list[3], x1, y1) || !number(list[4], r1)) return false;
            first = 5;
        } else
        {
            if(!point(list[1], x0, y0) || !point(list[2], x1, y1)) return false;
            first = 3;
        }
        std::vector<std::pair<float, std::string>> stops;
        for(size_t i = first; i < list.size(); i++)
        {
            if(list[i].size() != 1 || list[i][0].type != CV_FUNCTION) return false;
            const std::string name = lowcase(list[i][0].name());
            auto              args = parse_comma_separated_list(list[i][0].value);
            if(name == "from" && args.size() == 1) stops.emplace_back(0.f, get_repr(args[0], 0, -1, true));
            else if(name == "to" && args.size() == 1) stops.emplace_back(1.f, get_repr(args[0], 0, -1, true));
            else if(name == "color-stop" && args.size() == 2 && args[0].size() == 1 &&
                    (args[0][0].type == NUMBER || args[0][0].type == PERCENTAGE))
            {
                float at = args[0][0].n.number / (args[0][0].type == PERCENTAGE ? 100 : 1);
                stops.emplace_back(std::clamp(at, 0.f, 1.f), get_repr(args[1], 0, -1, true));
            } else return false;
        }
        if(stops.empty()) return false;
        std::stable_sort(stops.begin(), stops.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        // where a stop is on the line of today's gradient: between the two points, in pixels or in parts of the box
        float from = 0, to = 1;
        bool  pixels = false;
        char  buf[96];
        if(radial)
        {
            auto side = [&](const coord& c) {
                snprintf(buf, sizeof(buf), c.pixels ? "%gpx" : "%g%%", c.pixels ? c.v : c.v * 100);
                return std::string(buf);
            };
            snprintf(buf, sizeof(buf), "%gpx", std::max(r1, 0.01f));
            // one buffer for all three: each is taken before the next is printed
            const std::string radius = buf, cx = side(x1), cy = side(y1);
            out    = "radial-gradient(circle " + radius + " at " + cx + " " + cy;
            from   = r0;
            to     = r1;
            pixels = true;
        } else
        {
            const bool across = x0.v != x1.v || x0.pixels != x1.pixels, down = y0.v != y1.v || y0.pixels != y1.pixels;
            if(!across && !down) return false;
            out = "linear-gradient(to";
            if(across) out += x1.v > x0.v ? " right" : " left";
            if(down) out += y1.v > y0.v ? " bottom" : " top";
            // along one axis the points say where the colours start and end; corner to corner they are the corners
            if(across != down)
            {
                const coord& a = across ? x0 : y0;
                const coord& b = across ? x1 : y1;
                if(a.pixels == b.pixels || a.v == 0 || b.v == 0)
                {
                    pixels = a.pixels || b.pixels;
                    from   = a.v;
                    to     = b.v;
                    // measured from the side the gradient starts at
                    if(!pixels && b.v < a.v)
                    {
                        from = 1 - a.v;
                        to   = 1 - b.v;
                    } else if(pixels && b.v < a.v) return false;
                }
            }
        }
        for(const auto& stop : stops)
        {
            const float at = from + stop.first * (to - from);
            snprintf(buf, sizeof(buf), pixels ? " %gpx" : " %g%%", pixels ? at : at * 100);
            out += ", " + stop.second + buf;
        }
        out += ")";
        return true;
    }

    static bool modern_gradient(const std::string& kind, const css_token_vector& value, std::string& out)
    {
        if(kind == "gradient") return oldest_gradient(value, out);
        const bool linear = kind == "linear-gradient" || kind == "repeating-linear-gradient";
        if(!linear && kind != "radial-gradient" && kind != "repeating-radial-gradient") return false;
        auto list = parse_comma_separated_list(value);
        if(list.empty()) return false;
        auto words = [](const css_token_vector& item, std::initializer_list<const char*> known) {
            if(item.empty()) return false;
            for(const auto& t : item)
            {
                if(t.type != IDENT) return false;
                const std::string name = lowcase(t.name());
                if(std::none_of(known.begin(), known.end(), [&](const char* k) { return name == k; })) return false;
            }
            return true;
        };
        std::string head;
        size_t      first = 0;
        if(linear)
        {
            const auto& item = list[0];
            if(words(item, {"left", "right", "top", "bottom"}))
            {
                head = "to";
                for(const auto& t : item)
                {
                    const std::string side = lowcase(t.name());
                    head += side == "left" ? " right" : side == "right" ? " left" : side == "top" ? " bottom" : " top";
                }
                first = 1;
            } else if(item.size() == 1 && (item[0].type == DIMENSION || (item[0].type == NUMBER && item[0].n.number == 0)))
            {
                const std::string unit = item[0].type == DIMENSION ? lowcase(item[0].unit()) : std::string("deg");
                const float per = unit == "deg" ? 1.f : unit == "grad" ? 0.9f : unit == "rad" ? 57.29578f : unit == "turn" ? 360.f : 0.f;
                if(per == 0) return false;
                char buf[32];
                snprintf(buf, sizeof(buf), "%gdeg", 90.f - item[0].n.number * per);
                head  = buf;
                first = 1;
            }
        } else
        {
            auto position = [&](const css_token_vector& item) {
                if(item.empty()) return false;
                for(const auto& t : item)
                {
                    if(t.type == DIMENSION || t.type == PERCENTAGE || t.type == NUMBER) continue;
                    if(!words({t}, {"left", "right", "top", "bottom", "center"})) return false;
                }
                return true;
            };
            auto shape = [&](const css_token_vector& item) {
                return words(item, {"circle", "ellipse", "cover", "contain", "closest-side", "closest-corner", "farthest-side", "farthest-corner"});
            };
            std::string at;
            if(position(list[0]))
            {
                at    = " at " + get_repr(list[0], 0, -1, true);
                first = 1;
            }
            if(first < list.size() && shape(list[first]))
            {
                for(const auto& t : list[first])
                {
                    const std::string name = lowcase(t.name());
                    head += (head.empty() ? "" : " ") + (name == "cover" ? std::string("farthest-corner") : name == "contain" ? std::string("closest-side") : name);
                }
                first++;
            }
            head += at;
            // "at ..." alone starts with a space
            if(!head.empty() && head[0] == ' ') head.erase(0, 1);
        }
        out = kind + "(" + head;
        for(size_t i = first; i < list.size(); i++)
        {
            out += (out.back() == '(' ? "" : ", ") + get_repr(list[i], 0, -1, true);
        }
        out += ")";
        return first < list.size();
    }

    bool parse_gradient(const css_token& token, gradient& result, document_container* container)
    {
        if(token.type != CV_FUNCTION)
        {
            return false;
        }

        const std::string function = lowcase(token.name());
        if(function.starts_with("-webkit-"))
        {
            std::string modern;
            if(!modern_gradient(function.substr(8), token.value, modern)) return false;
            css_token_vector tokens = normalize(modern, f_componentize | f_remove_whitespace);
            return tokens.size() == 1 && parse_gradient(tokens[0], result, container);
        }

        auto type = _id(function);

        if(!is_one_of(type, _linear_gradient_, _repeating_linear_gradient_, _radial_gradient_,
                      _repeating_radial_gradient_, _conic_gradient_, _repeating_conic_gradient_))
        {
            return false;
        }

        gradient grad(type);

        if(!grad.is_linear())
        {
            // radial and conic default to center
            grad.m_side = gradient_side_x_center | gradient_side_y_center;
        }

        auto list = parse_comma_separated_list(token.value);
        if(list.empty())
        {
            return false;
        }

        bool ok;

        if(grad.is_linear())
        {
            ok = parse_linear_gradient_direction_and_interpolation(list[0], grad);
        } else if(grad.is_radial())
        {
            ok = parse_radial_gradient_shape_size_position_interpolation(list[0], grad);
        } else
        {
            ok = parse_conic_gradient_angle_position_interpolation(list[0], grad);
        }

        if(ok)
        {
            remove(list, 0);
        }

        if(grad.is_conic())
        {
            ok = parse_color_stop_list<float>(list, grad, container);
        } else
        {
            ok = parse_color_stop_list<css_length>(list, grad, container);
        }

        if(!ok)
        {
            return false;
        }

        result = grad;
        return true;
    }

    bool parse_lenang(const css_token& tok, css_length& length)
    {
        return parse_length(tok, length, f_length_percentage);
    }
    bool parse_lenang(const css_token& tok, float& angle)
    {
        return parse_angle(tok, angle, true);
    }

    template <class T>
    bool parse_color_hint(const css_token_vector& tokens, std::vector<gradient::color_stop>& color_stops)
    {
        T lenang;
        if(tokens.size() == 1 && parse_lenang(tokens[0], lenang))
        {
            color_stops.push_back(lenang);
            return true;
        }
        return false;
    }

    template <class T>
    bool parse_color_stop(const css_token_vector& tokens, std::vector<gradient::color_stop>& color_stops,
                          document_container* container)
    {
        if(tokens.empty() || tokens.size() > 3)
        {
            return false;
        }

        web_color color;
        if(!parse_color(tokens[0], color, container))
        {
            return false;
        }

        if(tokens.size() == 1)
        {
            color_stops.emplace_back(color);
            return true;
        }
        if(tokens.size() == 2)
        {
            T lenang;
            if(parse_lenang(tokens[1], lenang))
            {
                color_stops.emplace_back(color, lenang);
                return true;
            }
        } else if(tokens.size() == 3)
        {
            T lenang1, lenang2;
            if(parse_lenang(tokens[1], lenang1) && parse_lenang(tokens[2], lenang2))
            {
                color_stops.emplace_back(color, lenang1);
                color_stops.emplace_back(color, lenang2);
                return true;
            }
        }
        return false;
    }

    template <class T>
    bool parse_color_stop_list(const std::vector<css_token_vector>& list, gradient& grad, document_container* container)
    {
        if(list.empty())
        {
            return false;
        }

        if(!parse_color_stop<T>(list[0], grad.m_colors, container))
        {
            return false;
        }
        // a single color stop makes a solid color
        if(list.size() == 1 && grad.m_colors.size() == 1)
        {
            grad.m_colors.push_back(grad.m_colors.front());
        }

        for(size_t i = 1; i < list.size(); i++)
        {
            if(parse_color_hint<T>(list[i], grad.m_colors))
            {
                i++;
                if(i == list.size())
                {
                    return false;
                }
            }
            if(!parse_color_stop<T>(list[i], grad.m_colors, container))
            {
                return false;
            }
        }
        return true;
    }

    bool parse_linear_gradient_direction_and_interpolation(const css_token_vector& tokens, gradient& gradient)
    {
        float angle             = 180;
        int   side              = gradient_side_none;
        auto  color_space       = color_space_oklab;
        auto  hue_interpolation = hue_interpolation_shorter;

        int index = 0;
        if(parse_linear_gradient_direction(tokens, index, angle, side))
        {
            parse_color_interpolation_method(tokens, index, color_space, hue_interpolation);
        } else if(parse_color_interpolation_method(tokens, index, color_space, hue_interpolation))
        {
            parse_linear_gradient_direction(tokens, index, angle, side);
        } else
        {
            return false;
        }

        if(index != static_cast<int>(tokens.size()))
        {
            return false;
        }

        gradient.angle             = angle;
        gradient.m_side            = side;
        gradient.color_space       = color_space;
        gradient.hue_interpolation = hue_interpolation;
        return true;
    }

    bool parse_linear_gradient_direction(const css_token_vector& tokens, int& index, float& angle, int& side)
    {
        if(parse_angle(at(tokens, index), angle))
        {
            index++;
            return true;
        }

        if(at(tokens, index).ident() != "to")
        {
            return false;
        }

        std::string a = at(tokens, index + 1).ident();
        std::string b = at(tokens, index + 2).ident();

        if(is_one_of(a, "left", "right", "top", "bottom"))
        {
            if(!is_one_of(b, "left", "right", "top", "bottom"))
            {
                switch(_id(a))
                {
                case _top_:
                    angle = 0;
                    break;
                case _bottom_:
                    angle = 180;
                    break;
                case _left_:
                    angle = 270;
                    break;
                case _right_:
                    angle = 90;
                    break;
                default:
                    return false;
                }
                index += 2;
                return true;
            }
            if(is_one_of(a, "top", "bottom"))
            {
                swap(a, b);
            }

            if(!is_one_of(a, "left", "right") || !is_one_of(b, "top", "bottom"))
            {
                return false;
            }

            side   = a == "left" ? gradient_side_left : gradient_side_right;
            side  |= b == "top" ? gradient_side_top : gradient_side_bottom;
            index += 3;
            return true;
        }
        return false;
    }

    bool parse_conic_angle_position(const css_token_vector& tokens, int& index, gradient& gradient)
    {
        if(at(tokens, index).ident() == "from" && parse_angle(at(tokens, index + 1), gradient.conic_from_angle))
        {
            index += 2;
        }

        int i = index;
        if(at(tokens, i).ident() == "at" && parse_gradient_position(tokens, ++i, gradient))
        {
            index = i;
        }

        return true;
    }
    bool parse_conic_gradient_angle_position_interpolation(const css_token_vector& tokens, gradient& gradient)
    {
        if(tokens.empty())
        {
            return false;
        }

        auto color_space       = color_space_oklab;
        auto hue_interpolation = hue_interpolation_shorter;

        int index = 0;
        // interpolation first: parse_conic_angle_position always succeeds
        if(parse_color_interpolation_method(tokens, index, color_space, hue_interpolation))
        {
            parse_conic_angle_position(tokens, index, gradient);
        } else if(parse_conic_angle_position(tokens, index, gradient))
        {
            parse_color_interpolation_method(tokens, index, color_space, hue_interpolation);
        } else
        {
            return false;
        }

        if(index != static_cast<int>(tokens.size()))
        {
            return false;
        }

        gradient.color_space       = color_space;
        gradient.hue_interpolation = hue_interpolation;
        return true;
    }

    const float pi = 3.14159265f;

    bool parse_angle(const css_token& tok, float& angle, bool percents_allowed)
    {
        // a zero angle may omit the unit
        if(tok.type == NUMBER && pixel_t(tok.n.number) == 0_px)
        {
            angle = 0;
            return true;
        }

        if(tok.type == PERCENTAGE && percents_allowed)
        {
            angle = tok.n.number * 360 / 100;
            return true;
        }

        if(tok.type == DIMENSION)
        {
            switch(_id(lowcase(tok.unit())))
            {
            case _deg_:
                angle = tok.n.number;
                break;
            case _grad_:
                angle = (tok.n.number / 400) * 360;
                break;
            case _rad_:
                angle = (tok.n.number / (2 * pi)) * 360;
                break;
            case _turn_:
                angle = tok.n.number * 360;
                break;
            default:
                return false;
            }
            return true;
        }

        return false;
    }

    bool parse_color_interpolation_method(const css_token_vector& tokens, int& index, color_space_t& color_space,
                                          hue_interpolation_t& hue_interpolation)
    {
        if(at(tokens, index).ident() == "in" &&
           parse_keyword(at(tokens, index + 1), color_space, color_space_strings, 1))
        {
            index += 2;
        } else
        {
            return false;
        }

        // check "hue" first, or hue_interpolation gets set without it
        if(color_space >= color_space_polar_start && at(tokens, index + 1).ident() == "hue" &&
           parse_keyword(at(tokens, index), hue_interpolation, hue_interpolation_strings, 1))
        {
            index += 2;
        }
        return true;
    }

    // permitted values also depend on <radial-shape>, checked by the caller
    // TODO: the extended <radial-size> of css-images-4
    bool parse_radial_size(const css_token_vector& tokens, int& index, gradient& gradient)
    {
        auto& tok0 = at(tokens, index);
        auto& tok1 = at(tokens, index + 1);

        if(parse_keyword(tok0, gradient.radial_extent, radial_extent_strings, 1))
        {
            index++;
            return true;
        }

        css_length length[2];
        if(length[0].from_token(tok0, f_length_percentage | f_positive) &&
           length[1].from_token(tok1, f_length_percentage | f_positive))
        {
            gradient.radial_extent    = radial_extent_none;
            gradient.radial_radius_x  = length[0];
            gradient.radial_radius_y  = length[1];
            index                    += 2;
            return true;
        }

        if(length[0].from_token(tok0, f_length | f_positive))
        {
            gradient.radial_extent   = radial_extent_none;
            gradient.radial_radius_x = length[0];
            index++;
            return true;
        }

        return false;
    }

    bool parse_gradient_position(const css_token_vector& tokens, int& index, gradient& gradient)
    {
        css_length x, y;
        if(!parse_bg_position(tokens, index, x, y, false))
        {
            return false;
        }

        gradient.m_side = 0;
        if(x.is_predefined())
        {
            if(x.predef() == background_position_center)
            {
                gradient.m_side |= gradient_side_x_center;
            } else
            {
                gradient.m_side |= 1 << x.predef();
            }
        } else
        {
            gradient.m_side     |= gradient_side_x_length;
            gradient.position_x  = x;
        }

        if(y.is_predefined())
        {
            if(y.predef() == background_position_center)
            {
                gradient.m_side |= gradient_side_y_center;
            } else
            {
                gradient.m_side |= 1 << y.predef();
            }
        } else
        {
            gradient.m_side     |= gradient_side_y_length;
            gradient.position_y  = y;
        }
        return true;
    }

    bool parse_radial_gradient_shape_size_position_interpolation(const css_token_vector& tokens, gradient& result)
    {
        // parse may succeed without consuming input
        if(tokens.empty())
        {
            return false;
        }

        auto shape        = radial_shape_none;
        auto radial_shape = [&](const css_token_vector& tokens, int& index) {
            constexpr auto vals = split_css_values<2>("circle;ellipse");
            if(!parse_keyword(at(tokens, index), shape, vals, 1))
            {
                return false;
            }
            index++;
            return true;
        };

        using namespace std::placeholders;
        gradient grad;
        parse_fn radial_size = std::bind(parse_radial_size, _1, _2, std::ref(grad));
        parse_fn radial_position = std::bind(parse_gradient_position, _1, _2, std::ref(grad));

        auto color_space                = color_space_oklab;
        auto hue_interpolation          = hue_interpolation_shorter;
        auto color_interpolation_method = [&](const css_token_vector& tokens, int& index) {
            return parse_color_interpolation_method(tokens, index, color_space, hue_interpolation);
        };

        auto parse = oror(color_interpolation_method, // try this first since seq(opt, opt) always succeeds
                          seq(opt(oror(radial_shape, radial_size)), opt(seq("at"_x, radial_position))));

        int  index = 0;
        bool ok    = parse(tokens, index) && end(tokens, index);
        if(!ok)
        {
            return false;
        }

        // one explicit length needs circle or no shape
        if(shape == radial_shape_ellipse && !grad.radial_radius_x.is_predefined() && grad.radial_radius_y.is_predefined())
        {
            return false;
        }

        // two explicit lengths need ellipse or no shape
        if(shape == radial_shape_circle && !grad.radial_radius_y.is_predefined())
        {
            return false;
        }

        // without a shape, a single length means circle
        if(shape == radial_shape_none)
        {
            if(!grad.radial_radius_x.is_predefined() && grad.radial_radius_y.is_predefined())
            {
                shape = radial_shape_circle;
            } else
            {
                shape = radial_shape_ellipse;
            }
        }

        result.radial_shape = shape;

        result.radial_extent   = grad.radial_extent;
        result.radial_radius_x = grad.radial_radius_x;
        result.radial_radius_y = grad.radial_radius_y;

        result.m_side     = grad.m_side;
        result.position_x = grad.position_x;
        result.position_y = grad.position_y;

        result.color_space       = color_space;
        result.hue_interpolation = hue_interpolation;

        return true;
    }

} // namespace yurba::html
