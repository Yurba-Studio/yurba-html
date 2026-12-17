#include "el_svg.h"
#include "render_image.h"
#include "document_container.h"
#include "css_parser.h"
#include "web_color.h"
#include "render_item.h"
#include <yurba/svg/svg.h>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <map>
#include <algorithm>

namespace yurba::html
{
    static bool parse_absolute_length(const char* str, float& value)
    {
        value = 0;
        if(!str) return false;
        char* end = nullptr;
        float v   = std::strtof(str, &end);
        if(end == str || v <= 0) return false;
        while(*end == ' ') end++;
        if(end[0] == 'p' && end[1] == 'x') end += 2;
        while(*end == ' ') end++;
        if(*end != 0) return false;
        value = v;
        return true;
    }

    static std::string format_number(float value)
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%g", value);
        return buf;
    }

    static void escape_attribute(const std::string& str, std::string& out)
    {
        for(char ch : str)
        {
            switch(ch)
            {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '"':
                out += "&quot;";
                break;
            default:
                out += ch;
            }
        }
    }

    // one picture of the content, see el_svg
    struct el_svg::slice
    {
        size_t                       lo = 0, hi = 0; // preorder indexes of the elements it draws
        std::string                  key;            // pictures of the same key and range are the same
        std::shared_ptr<svg_picture> picture;
        bool                         draws = false;
        // the elements built into it by preorder index, sorted; handles into picture->doc, used under its lock
        std::vector<std::pair<size_t, yurba::svg::Element>> elements;
    };

    struct el_svg::pictures
    {
        pixel_t                             width  = 0;
        pixel_t                             height = 0;
        web_color                           color;
        std::string                         paint;
        uint64_t                            definitions = 0;
        std::vector<slice>                  slices; // bottom first
        std::vector<std::weak_ptr<element>> order;  // the elements by preorder index
    };

    static bool is_foreign_object(const element::ptr& el)
    {
        const char* tag = el->get_tagName();
        return tag && lowcase(tag) == "foreignobject";
    }

    // The SVG's elements in preorder, which indexes them for the pictures. A foreignObject's HTML is not in it.
    static void number_svg(const element::ptr& el, size_t& next, std::vector<std::pair<size_t, std::weak_ptr<element>>>* foreign,
                           std::vector<std::weak_ptr<element>>* order)
    {
        if(el->is_text() || el->is_comment()) return;
        const size_t index = next++;
        if(order) order->push_back(el);
        if(is_foreign_object(el))
        {
            if(foreign) foreign->emplace_back(index, el);
            return;
        }
        for(const auto& child : el->children()) number_svg(child, next, foreign, order);
    }

    el_svg::el_svg(const document::ptr& doc) :
        html_tag(doc)
    {
        m_css->set_display(display_inline_block);
    }

    el_svg::~el_svg()
    {
        if(m_urls.empty()) return;
        if(auto doc = get_document())
        {
            for(const auto& url : m_urls) doc->container()->release_image(url);
        }
    }

    void el_svg::set_source(std::string root_attrs, std::string content, std::set<std::string> ids)
    {
        m_root_attrs = std::move(root_attrs);
        m_content    = std::move(content);
        m_ids        = std::move(ids);
        m_url_stale  = true;
        m_parts.clear();
        m_pictures_stale = true;
        m_source_version++;
    }

    bool el_svg::is_replaced() const
    {
        return true;
    }

    const char* el_svg::svg_name(const std::string& name)
    {
        static const std::map<std::string, const char*> names = [] {
            static const char* cased[] = {
                // elements
                "altGlyph", "altGlyphDef", "altGlyphItem", "animateColor", "animateMotion", "animateTransform",
                "clipPath", "feBlend", "feColorMatrix", "feComponentTransfer", "feComposite", "feConvolveMatrix",
                "feDiffuseLighting", "feDisplacementMap", "feDistantLight", "feDropShadow", "feFlood", "feFuncA",
                "feFuncB", "feFuncG", "feFuncR", "feGaussianBlur", "feImage", "feMerge", "feMergeNode",
                "feMorphology", "feOffset", "fePointLight", "feSpecularLighting", "feSpotLight", "feTile",
                "feTurbulence", "foreignObject", "glyphRef", "linearGradient", "radialGradient", "textPath",
                // attributes
                "attributeName", "attributeType", "baseFrequency", "baseProfile", "calcMode", "clipPathUnits",
                "diffuseConstant", "edgeMode", "filterUnits", "gradientTransform", "gradientUnits", "kernelMatrix",
                "kernelUnitLength", "keyPoints", "keySplines", "keyTimes", "lengthAdjust", "limitingConeAngle",
                "markerHeight", "markerUnits", "markerWidth", "maskContentUnits", "maskUnits", "numOctaves",
                "pathLength", "patternContentUnits", "patternTransform", "patternUnits", "pointsAtX", "pointsAtY",
                "pointsAtZ", "preserveAlpha", "preserveAspectRatio", "primitiveUnits", "refX", "refY",
                "repeatCount", "repeatDur", "requiredExtensions", "requiredFeatures", "specularConstant",
                "specularExponent", "spreadMethod", "startOffset", "stdDeviation", "stitchTiles", "surfaceScale",
                "systemLanguage", "tableValues", "targetX", "targetY", "textLength", "viewBox", "viewTarget",
                "xChannelSelector", "yChannelSelector", "zoomAndPan"};
            std::map<std::string, const char*> ret;
            for(const char* name : cased)
            {
                ret[lowcase(name)] = name;
            }
            return ret;
        }();
        auto it = names.find(name);
        return it == names.end() ? name.c_str() : it->second;
    }

    static void escape_text(const std::string& str, std::string& out)
    {
        for(char ch : str)
        {
            switch(ch)
            {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            default:
                out += ch;
            }
        }
    }

    // a paint property's value as the SVG renderer reads it; false if there is none to write
    template<class Tag> static bool svg_value_text(const element::ptr& el, const Tag& tag, const property_value& v, std::string& text)
    {
        if(v.is<std::string>()) text = v.get<std::string>();
        else if(v.is<css_token_vector>()) text = get_repr(v.get<css_token_vector>());
        else return false;
        std::string lower = lowcase(text);
        if(text.empty() || lower == "inherit" || lower == "initial" || lower == "unset" || lower == "revert") return false;
        // functions and currentcolor are resolved; the SVG renderer doesn't know them
        if(lower.contains('(') || lower == "currentcolor")
        {
            css_token_vector tokens = normalize(text, f_componentize | f_remove_whitespace);
            web_color        color;
            if(tokens.size() == 1 && parse_color(tokens[0], color, el->get_document() ? el->get_document()->container() : nullptr))
            {
                color = color.is_current_color ? tag->css().get_color() : color.for_scheme(tag->css().is_dark_scheme());
                char buf[64];
                snprintf(buf, sizeof(buf), "rgba(%d,%d,%d,%s)", color.red, color.green, color.blue,
                         format_number(color.alpha / 255.0f).c_str());
                text = buf;
            }
        }
        return true;
    }

    static const char* const svg_paint_names[] = {"fill", "fill-opacity", "fill-rule", "stroke", "stroke-width", "stroke-opacity",
                                                  "stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "stroke-dasharray",
                                                  "stroke-dashoffset", "stop-color", "stop-opacity"};

    // A presentation attribute is a declaration, so var() in it is substituted as in a style rule (fill="var(--bg)").
    // False if the value is invalid then: the attribute is left out, as if it wasn't set.
    static bool svg_attribute_value(const element::ptr& el, const std::string& name, const std::string& value, std::string& out)
    {
        auto tag = el->as_html_tag();
        if(!tag) return false;
        const string_id id = _id(name);
        style           decl;
        decl.add_property(id, value, "", false, el->get_document() ? el->get_document()->container() : nullptr);
        decl.subst_vars(&*tag);
        return svg_value_text(el, tag, decl.get_property(id), out) && !out.contains("var(");
    }

    // The other presentation attributes take var() too (LinkedIn's logo has a light and a dark path with
    // display="var(--svgDisplayLight)" and "var(--svgDisplayDark)"); the SVG renderer doesn't know var(), so it drew
    // both. Substituted as a custom property's value, which keeps the tokens for the renderer to parse.
    static const char* const svg_other_presentation_names[] = {
        "alignment-baseline", "baseline-shift", "clip-path", "clip-rule", "color", "color-interpolation",
        "color-interpolation-filters", "cursor", "direction", "display", "dominant-baseline", "filter", "flood-color",
        "flood-opacity", "font-family", "font-size", "font-size-adjust", "font-stretch", "font-style", "font-variant",
        "font-weight", "image-rendering", "letter-spacing", "lighting-color", "marker-end", "marker-mid",
        "marker-start", "mask", "mask-type", "opacity", "overflow", "paint-order", "pointer-events", "shape-rendering",
        "text-anchor", "text-decoration", "text-rendering", "unicode-bidi", "vector-effect", "visibility",
        "white-space", "word-spacing", "writing-mode"};

    // false: leave the attribute as it is; true with an empty out: invalid at computed-value time, so left out
    static bool svg_var_attribute(const element::ptr& el, const std::string& name, const std::string& value, std::string& out)
    {
        out.clear();
        if(!value.contains("var(")) return false;
        if(std::any_of(std::begin(svg_paint_names), std::end(svg_paint_names), [&](const char* n) { return name == n; }))
        {
            if(!svg_attribute_value(el, name, value, out)) out.clear();
            return true;
        }
        if(std::none_of(std::begin(svg_other_presentation_names), std::end(svg_other_presentation_names),
                        [&](const char* n) { return name == n; }))
        {
            return false;
        }
        auto tag = el->as_html_tag();
        if(!tag) return false;
        const string_id id = _id("--yh-svg-attribute");
        style           decl;
        decl.add_property(id, value, "", false, el->get_document() ? el->get_document()->container() : nullptr);
        decl.subst_vars(&*tag);
        const property_value& v = decl.get_property(id);
        if(v.is<css_token_vector>()) out = trim(get_repr(v.get<css_token_vector>()));
        if(out.contains("var(")) out.clear();
        return true;
    }

    // the SVG is drawn from markup, so CSS rules are written into style attributes
    static std::string svg_css_declarations(const element::ptr& el)
    {
        auto tag = el->as_html_tag();
        if(!tag) return {};
        std::string decls;
        for(const char* name : svg_paint_names)
        {
            std::string text;
            if(!svg_value_text(el, tag, tag->get_declared_property(_id(name)), text)) continue;
            decls += std::string(name) + ":" + text + ";";
        }
        if(!tag->get_declared_property(_font_size_).is<invalid>())
        {
            decls += "font-size:" + format_number((float) tag->css().get_font_size()) + "px;";
        }
        if(!tag->get_declared_property(_font_weight_).is<invalid>())
        {
            decls += "font-weight:" + std::to_string((int) tag->css().get_font_weight().val()) + ";";
        }
        const property_value& opacity = tag->get_declared_property(_opacity_);
        if(opacity.is<float>()) decls += "opacity:" + format_number(opacity.get<float>()) + ";";
        // never-drawn elements are hidden by the UA sheet; don't write that out
        const property_value& display = tag->get_declared_property(_display_);
        string_id             tag_id  = el->tag();
        if(display.is<int>() && display.get<int>() == display_none && tag_id != _title_ && tag_id != _style_ && tag_id != _script_ &&
           strcmp(el->get_tagName(), "desc") != 0 && strcmp(el->get_tagName(), "metadata") != 0)
        {
            decls += "display:none;";
        }
        const property_value& visibility = tag->get_declared_property(_visibility_);
        if(visibility.is<int>() && visibility.get<int>() != visibility_visible) decls += "visibility:hidden;";
        // for the shape under the pointer (content_at); the order is that of pointer_events_strings
        const property_value& events = tag->get_declared_property(_pointer_events_);
        if(events.is<int>())
        {
            static const char* const names[] = {"auto", "none", "visiblePainted", "visibleFill", "visibleStroke", "visible",
                                                "painted", "fill", "stroke", "all", "bounding-box"};
            const int value = events.get<int>();
            if(value >= 0 && value < (int) std::size(names)) decls += std::string("pointer-events:") + names[value] + ";";
        }
        return decls;
    }

    std::string el_svg::paint_value(const element::ptr& el, const char* name)
    {
        const bool inherited = strcmp(name, "stop-color") != 0 && strcmp(name, "stop-opacity") != 0;
        for(element::ptr e = el; e; e = e->parent())
        {
            auto tag = e->as_html_tag();
            if(!tag) break;
            std::string text;
            if(svg_value_text(e, tag, tag->get_declared_property(_id(name)), text)) return text;
            const char* attr = e->get_attr(name);
            if(attr && svg_attribute_value(e, name, attr, text)) return text;
            if(!inherited) break;
        }
        return {};
    }

    // what the root's markup leaves to the box and to the CSS
    static const char* const svg_root_skip[] = {"width",          "height",          "style",           "color",
                                                "fill",           "fill-opacity",    "fill-rule",       "stroke",
                                                "stroke-width",   "stroke-opacity",  "stroke-linecap",  "stroke-linejoin",
                                                "stroke-miterlimit", "stroke-dasharray", "stroke-dashoffset"};

    // starts: where each element's tag begins in out
    static void serialize_svg_element(const element::ptr& el, std::string& out, std::set<std::string>& ids,
                                      document* doc, bool root,
                                      std::vector<std::pair<size_t, element*>>* starts = nullptr)
    {
        if(el->is_comment()) return;
        if(el->is_text())
        {
            std::string text;
            el->get_text(text);
            escape_text(text, out);
            return;
        }
        size_t start = out.size();
        if(!root)
        {
            if(starts) starts->emplace_back(start, el.get());
            out += '<';
            out += el_svg::svg_name(el->get_tagName());
        }
        std::string css = root ? std::string() : svg_css_declarations(el);
        for(const auto& attr : el->attributes())
        {
            if(root && std::any_of(std::begin(svg_root_skip), std::end(svg_root_skip),
                                   [&](const char* skip) { return attr.first == skip; }))
            {
                continue;
            }
            if(!css.empty() && attr.first == "style")
            {
                css += attr.second;
                continue;
            }
            std::string        resolved;
            const std::string* value = &attr.second;
            if(!root && svg_var_attribute(el, attr.first, attr.second, resolved))
            {
                if(resolved.empty()) continue;
                value = &resolved;
            }
            out += ' ';
            out += el_svg::svg_name(attr.first);
            out += "=\"";
            escape_attribute(*value, out);
            out += '"';
        }
        if(root) return;
        if(!css.empty())
        {
            out += " style=\"";
            escape_attribute(css, out);
            out += '"';
        }
        // the HTML of a foreignObject is laid out and drawn by render_item_svg
        if(el->children().empty() || is_foreign_object(el))
        {
            out += "/>";
        } else
        {
            out += '>';
            for(const auto& child : el->children())
            {
                serialize_svg_element(child, out, ids, doc, false, starts);
            }
            out += "</";
            out += el_svg::svg_name(el->get_tagName());
            out += '>';
        }
        if(const char* id = el->get_attr("id"))
        {
            ids.insert(id);
            if(doc) doc->add_svg_definition(id, start, out.size() - start, el);
        }
    }

    void el_svg::compute_styles(bool recursive)
    {
        html_tag::compute_styles(recursive);
        if(recursive) refresh_source();
    }

    bool el_svg::refresh_source()
    {
        bool has_elements = std::any_of(m_children.begin(), m_children.end(), [](const element::ptr& c) { return c->as_html_tag() != nullptr; });
        if(!has_elements) return false;
        std::string           content;
        std::set<std::string> ids;
        for(const auto& child : m_children)
        {
            serialize_svg_element(child, content, ids, nullptr, false);
        }
        // the parser's markup has no parts and its definitions no elements
        if(content == m_content && !m_parts.empty()) return false;
        update_source();
        return true;
    }

    // a shape under the pointer got its :hover style: the picture is made again
    void el_svg::descendant_styles_changed(const std::function<void(const position&)>& redraw_box)
    {
        // the HTML of a foreignObject is drawn with the SVG, not as boxes of the page
        if(!refresh_source() && m_foreign.empty()) return;
        for(const auto& weak_ri : render_items())
        {
            if(auto ri = weak_ri.lock()) ri->get_rendering_boxes(redraw_box);
        }
    }

    // children that only define what others use
    static bool svg_definitions(const element::ptr& el)
    {
        static const char* names[] = {"defs", "style", "lineargradient", "radialgradient", "clippath", "mask", "pattern",
                                      "filter", "symbol", "marker", "title", "desc", "metadata"};
        if(el->is_text() || el->is_comment()) return true;
        const std::string name = lowcase(el->get_tagName());
        return std::any_of(std::begin(names), std::end(names), [&](const char* n) { return name == n; });
    }

    void el_svg::update_source()
    {
        std::string           root_attrs, content;
        std::set<std::string> ids;
        serialize_svg_element(shared_from_this(), root_attrs, ids, nullptr, true);
        std::vector<part> parts;
        parts.reserve(m_children.size());
        std::vector<std::pair<size_t, std::weak_ptr<element>>> foreign;
        size_t next = 0;
        for(const auto& child : m_children)
        {
            part p;
            p.el          = child.get();
            p.begin       = content.size();
            p.definitions = svg_definitions(child);
            serialize_svg_element(child, content, p.ids, get_document().get(), false);
            p.end   = content.size();
            p.first = next;
            number_svg(child, next, &foreign, nullptr);
            p.last = next;
            ids.insert(p.ids.begin(), p.ids.end());
            // A child that changed in most of the recent serializations is one a script animates. One that changed
            // once or twice (a style sheet arrived, the window was resized) goes back to the still ones.
            auto was = std::find_if(m_parts.begin(), m_parts.end(), [&](const part& o) { return o.el == p.el; });
            if(was != m_parts.end())
            {
                const bool changed = was->end - was->begin != p.end - p.begin ||
                                     m_content.compare(was->begin, was->end - was->begin, content, p.begin, p.end - p.begin) != 0;
                p.score    = changed ? std::min(was->score + 2, 8) : std::max(was->score - 1, 0);
                p.changing = was->changing ? p.score > 1 : p.score >= 4;
            }
            parts.push_back(std::move(p));
        }
        if(auto doc = get_document()) doc->commit_svg_definitions(content);
        set_source(std::move(root_attrs), std::move(content), std::move(ids));
        m_parts         = std::move(parts);
        m_foreign       = std::move(foreign);
        m_element_count = next;
    }

    void el_svg::parse_attributes()
    {
        // A script changed an attribute of a styled element (a background that follows the window's size): the
        // declarations go to the hints, which the caller's style refresh applies. Written into m_style they were
        // dropped by that refresh, and the SVG kept its old size.
        const bool styled = m_attributes_changed && styles_computed();
        if(styled) clear_presentational_hints();
        auto hint = [&](string_id prop, const std::string& value) {
            if(styled) update_presentational_hint(prop, value);
            else m_style.add_property(prop, value);
        };
        for(auto [name, prop] : {std::pair{"width", _width_}, std::pair{"height", _height_}})
        {
            const char* str = get_attr(name);
            if(!str || !*str) continue;
            float value;
            if(parse_absolute_length(str, value))
            {
                hint(prop, format_number(value) + "px");
            } else
            {
                hint(prop, str);
            }
        }

        // root paint attributes go through the cascade so CSS can override them
        static const std::pair<const char*, string_id> paint_attrs[] = {
            {"fill", _fill_},
            {"fill-opacity", _fill_opacity_},
            {"fill-rule", _fill_rule_},
            {"stroke", _stroke_},
            {"stroke-width", _stroke_width_},
            {"stroke-opacity", _stroke_opacity_},
            {"stroke-linecap", _stroke_linecap_},
            {"stroke-linejoin", _stroke_linejoin_},
            {"stroke-miterlimit", _stroke_miterlimit_},
            {"stroke-dasharray", _stroke_dasharray_},
            {"stroke-dashoffset", _stroke_dashoffset_},
        };
        for(const auto& attr : paint_attrs)
        {
            if(const char* str = get_attr(attr.first))
            {
                hint(attr.second, str);
            }
        }
        if(const char* str = get_attr("color"))
        {
            if(styled) update_presentational_hint(_color_, str);
            else m_style.add_property(_color_, str, "", false, get_document()->container());
        }

        if(const char* str = get_attr("viewbox"))
        {
            float values[4] = {};
            int   count     = 0;
            for(const char* p = str; *p && count < 4;)
            {
                char* end   = nullptr;
                float value = std::strtof(p, &end);
                if(end == p)
                {
                    p++;
                    continue;
                }
                values[count++] = value;
                p               = end;
            }
            if(count == 4 && values[2] > 0 && values[3] > 0)
            {
                m_viewbox_width  = values[2];
                m_viewbox_height = values[3];
            }
        }

        html_tag::parse_attributes();
    }

    void el_svg::get_content_size(size& sz, pixel_t max_width)
    {
        float width = 0, height = 0;
        bool  has_width  = parse_absolute_length(get_attr("width"), width);
        bool  has_height = parse_absolute_length(get_attr("height"), height);

        float ratio = 0;
        if(m_viewbox_width > 0)
        {
            ratio = m_viewbox_width / m_viewbox_height;
        } else if(has_width && has_height)
        {
            ratio = width / height;
        }

        if(!has_width && !has_height && ratio > 0)
        {
            // no natural size: fill the available width
            float available = (float) max_width;
            width           = available > 0 && available < 100000 ? available : 300;
        }
        if(!has_width && ratio > 0 && has_height) width = height * ratio;
        if(!has_height && ratio > 0 && width > 0) height = width / ratio;
        if(width <= 0) width = 300;
        if(height <= 0) height = 150;

        sz.width  = width;
        sz.height = height;
    }

    bool el_svg::has_natural_ratio()
    {
        float width = 0, height = 0;
        return m_viewbox_width > 0 ||
               (parse_absolute_length(get_attr("width"), width) && parse_absolute_length(get_attr("height"), height));
    }

    // One body: the whole content. Several: the content as layers, bottom first, each with the definitions.
    void el_svg::layer_bodies(pixel_t width, pixel_t height, std::vector<std::string>& bodies) const
    {
        bodies.clear();
        auto whole = [&] { bodies.assign(1, m_content); };
        // small images are cheap to make again
        if(m_parts.size() < 2 || (float) width * (float) height < 250000 ||
           std::none_of(m_parts.begin(), m_parts.end(), [](const part& p) { return p.changing; }))
        {
            return whole();
        }
        // Layers put one over another are the same picture only if nothing applies to the children as a group.
        for(const char* effect : {" opacity=", " filter=", " mask=", " clip-path="})
        {
            if(m_root_attrs.contains(effect)) return whole();
        }
        if(m_content.contains("mix-blend-mode")) return whole();
        struct group
        {
            bool                  changing = false;
            std::string           xml;
            std::set<std::string> ids;
        };
        std::string        shared;
        std::vector<group> groups;
        for(const auto& p : m_parts)
        {
            if(p.definitions)
            {
                shared.append(m_content, p.begin, p.end - p.begin);
                continue;
            }
            const bool changing = p.changing;
            if(groups.empty() || groups.back().changing != changing)
            {
                groups.emplace_back();
                groups.back().changing = changing;
            }
            groups.back().xml.append(m_content, p.begin, p.end - p.begin);
            groups.back().ids.insert(p.ids.begin(), p.ids.end());
        }
        // each layer is an image as large as the SVG
        if(groups.size() < 2 || groups.size() > 3) return whole();
        // a layer can't use what another one draws
        std::vector<std::string> refs;
        collect_references(shared, refs);
        for(const auto& g : groups)
        {
            for(const auto& id : refs)
            {
                if(g.ids.contains(id)) return whole();
            }
        }
        for(size_t i = 0; i < groups.size(); i++)
        {
            refs.clear();
            collect_references(groups[i].xml, refs);
            for(size_t k = 0; k < groups.size(); k++)
            {
                if(k == i) continue;
                for(const auto& id : refs)
                {
                    if(groups[k].ids.contains(id)) return whole();
                }
            }
        }
        for(const auto& g : groups)
        {
            // an empty group draws nothing: no image for it
            if(g.changing && g.xml.starts_with("<g") && g.xml.rfind('<') == 0) continue;
            bodies.push_back(shared + g.xml);
        }
        if(bodies.empty()) whole();
    }

    // layer_bodies() as ranges of preorder indexes
    void el_svg::layer_ranges(pixel_t width, pixel_t height, std::vector<std::pair<size_t, size_t>>& ranges,
                              std::vector<std::string>& keys) const
    {
        ranges.clear();
        keys.clear();
        auto whole = [&] {
            ranges.assign(1, {0, m_element_count});
            keys.assign(1, m_content);
        };
        if(m_parts.size() < 2 || (float) width * (float) height < 250000 ||
           std::none_of(m_parts.begin(), m_parts.end(), [](const part& p) { return p.changing; }))
        {
            return whole();
        }
        for(const char* effect : {" opacity=", " filter=", " mask=", " clip-path="})
        {
            if(m_root_attrs.contains(effect)) return whole();
        }
        if(m_content.contains("mix-blend-mode")) return whole();
        struct group
        {
            bool                  changing = false;
            size_t                first = 0, last = 0;
            std::string           xml;
            std::set<std::string> ids;
        };
        std::string        shared;
        std::vector<group> groups;
        for(const auto& p : m_parts)
        {
            if(p.definitions)
            {
                shared.append(m_content, p.begin, p.end - p.begin);
                continue;
            }
            if(groups.empty() || groups.back().changing != p.changing)
            {
                groups.emplace_back();
                groups.back().changing = p.changing;
                groups.back().first    = p.first;
            }
            groups.back().last = p.last;
            groups.back().xml.append(m_content, p.begin, p.end - p.begin);
            groups.back().ids.insert(p.ids.begin(), p.ids.end());
        }
        if(groups.size() < 2 || groups.size() > 3) return whole();
        std::vector<std::string> refs;
        collect_references(shared, refs);
        for(const auto& g : groups)
        {
            for(const auto& id : refs)
            {
                if(g.ids.contains(id)) return whole();
            }
        }
        for(size_t i = 0; i < groups.size(); i++)
        {
            refs.clear();
            collect_references(groups[i].xml, refs);
            for(size_t k = 0; k < groups.size(); k++)
            {
                if(k == i) continue;
                for(const auto& id : refs)
                {
                    if(groups[k].ids.contains(id)) return whole();
                }
            }
        }
        for(const auto& g : groups)
        {
            ranges.emplace_back(g.first, g.last);
            keys.push_back(shared + g.xml);
        }
    }

    // The renderer's document built from the elements. A picture draws the elements of a range of preorder
    // indexes: of the others, what draws is left out, or built and skipped if it has an id (a <use> may show it).
    // Groups, definitions and foreignObjects are built into every picture.
    struct svg_builder
    {
        size_t                                           lo = 0;
        size_t                                           hi = 0;
        size_t                                           next  = 0;
        size_t                                           drawn = 0;
        bool                                             borrowed = false; // building definitions of another SVG
        std::vector<std::string>                         refs;             // href="#id" and url(#id) of what was built
        std::vector<std::pair<size_t, yurba::svg::Element>> built;

        void skip(const element::ptr& el) { number_svg(el, next, nullptr, nullptr); }

        void note_references(const std::string& name, const std::string& value)
        {
            if(name.size() >= 4 && name.compare(name.size() - 4, 4, "href") == 0 && value.size() > 1 && value[0] == '#')
            {
                refs.push_back(value.substr(1));
            }
            for(size_t pos = value.find("url("); pos != std::string::npos; pos = value.find("url(", pos + 4))
            {
                size_t start = pos + 4;
                while(start < value.size() && (value[start] == '\'' || value[start] == '"' || value[start] == ' ')) start++;
                if(start >= value.size() || value[start] != '#') continue;
                size_t end = value.find_first_of("'\") ", start + 1);
                if(end == std::string::npos) end = value.size();
                if(end > start + 1) refs.push_back(value.substr(start + 1, end - start - 1));
            }
        }

        void set_attributes(const element::ptr& el, yurba::svg::Element& made)
        {
            std::string css     = svg_css_declarations(el);
            const bool  has_css = !css.empty();
            for(const auto& attr : el->attributes())
            {
                if(has_css && attr.first == "style")
                {
                    css += attr.second;
                    continue;
                }
                std::string        resolved;
                const std::string* value = &attr.second;
                if(svg_var_attribute(el, attr.first, attr.second, resolved))
                {
                    if(resolved.empty()) continue;
                    value = &resolved;
                }
                made.setMarkupAttribute(el_svg::svg_name(attr.first), *value);
                note_references(attr.first, *value);
            }
            if(has_css)
            {
                made.setMarkupAttribute("style", css);
                note_references("style", css);
            }
        }

        // whole: inside definitions or inside an element that draws, built as it is
        void add(const element::ptr& el, yurba::svg::Element& parent, bool whole)
        {
            if(el->is_comment()) return;
            if(el->is_text())
            {
                std::string text;
                el->get_text(text);
                parent.appendText(text);
                return;
            }
            const size_t      index      = next;
            const std::string tag        = lowcase(el->get_tagName());
            const bool        foreign    = tag == "foreignobject";
            const bool        container  = !whole && (tag == "g" || tag == "a" || tag == "svg" || tag == "switch");
            const bool        definition = whole || svg_definitions(el);
            const bool        drawing    = !container && !definition && !foreign;
            const bool        in_range   = index >= lo && index < hi;
            if(drawing && !in_range && !el->get_attr("id"))
            {
                skip(el);
                return;
            }
            yurba::svg::Element made = parent.appendChild(el_svg::svg_name(el->get_tagName()));
            if(made.isNull())
            {
                // the renderer would not draw it either
                skip(el);
                return;
            }
            next++;
            set_attributes(el, made);
            if(!borrowed)
            {
                made.setSourceOffset(static_cast<int>(index));
                built.emplace_back(index, made);
            }
            if(drawing)
            {
                if(in_range) drawn++;
                else made.setSkipped(true);
            }
            // a foreignObject's HTML is drawn by render_item_svg
            if(foreign) return;
            for(const auto& child : el->children()) add(child, made, whole || drawing || definition);
        }
    };

    std::shared_ptr<svg_picture> el_svg::build_picture(size_t lo, size_t hi, pixel_t width, pixel_t height,
                                                       const web_color& color, const std::string& paint, slice& out)
    {
        auto doc = yurba::svg::Document::create();
        yurba::svg::Element root = doc->documentElement();
        for(const auto& attr : attributes())
        {
            if(std::any_of(std::begin(svg_root_skip), std::end(svg_root_skip), [&](const char* skip) { return attr.first == skip; }))
            {
                continue;
            }
            root.setMarkupAttribute(svg_name(attr.first), attr.second);
        }
        root.setMarkupAttribute("width", format_number((float) width));
        root.setMarkupAttribute("height", format_number((float) height));
        const std::string color_str = "rgba(" + std::to_string(color.red) + "," + std::to_string(color.green) + "," +
                                      std::to_string(color.blue) + "," + format_number(color.alpha / 255.0f) + ")";
        root.setMarkupAttribute("color", color_str);
        if(!paint.empty())
        {
            // YurbaSVG may resolve the root's currentColor before its color attribute
            std::string declarations = paint.substr(1);
            for(size_t pos = declarations.find("currentColor"); pos != std::string::npos;
                pos        = declarations.find("currentColor", pos + color_str.size()))
            {
                declarations.replace(pos, 12, color_str);
            }
            root.setMarkupAttribute("style", declarations);
        }

        svg_builder b;
        b.lo = lo;
        b.hi = hi;
        for(const auto& child : m_children) b.add(child, root, false);

        // elements of other inline SVGs this one refers to
        yurba::svg::Element      defs;
        std::set<std::string> looked;
        b.borrowed = true;
        for(size_t i = 0; i < b.refs.size(); i++)
        {
            const std::string id = b.refs[i];
            if(!looked.insert(id).second || !doc->getElementById(id).isNull()) continue;
            element::ptr def = get_document()->get_svg_definition_element(id);
            if(!def) continue;
            if(defs.isNull()) defs = root.appendChild("defs");
            b.add(def, defs, true);
        }
        doc->finishBuild();

        auto picture    = std::make_shared<svg_picture>();
        picture->doc    = std::shared_ptr<yurba::svg::Document>(std::move(doc));
        picture->width  = (float) width;
        picture->height = (float) height;
        out.draws       = b.drawn > 0;
        out.elements    = std::move(b.built);
        return picture;
    }

    el_svg::pictures* el_svg::get_pictures(pixel_t width, pixel_t height)
    {
        auto doc = get_document();
        if(!doc || m_content.empty() || width <= 0_px || height <= 0_px) return nullptr;
        const web_color    color       = css().get_color();
        const std::string& paint       = css().get_svg_paint();
        const uint64_t     definitions = doc->svg_definitions_version();
        const bool         same_frame  = m_pictures && m_pictures->width == width && m_pictures->height == height &&
                                         m_pictures->color == color && m_pictures->paint == paint &&
                                         m_pictures->definitions == definitions;
        if(same_frame && !m_pictures_stale) return m_pictures.get();
        auto made         = std::make_unique<pictures>();
        made->width       = width;
        made->height      = height;
        made->color       = color;
        made->paint       = paint;
        made->definitions = definitions;
        size_t next       = 0;
        for(const auto& child : m_children) number_svg(child, next, nullptr, &made->order);

        // the layers, each split where a foreignObject is drawn
        std::vector<std::pair<size_t, size_t>> ranges;
        std::vector<std::string>               keys;
        layer_ranges(width, height, ranges, keys);
        for(size_t r = 0; r < ranges.size(); r++)
        {
            size_t lo   = ranges[r].first;
            auto   plan = [&](size_t to) {
                slice s;
                s.lo  = lo;
                s.hi  = to;
                s.key = keys[r];
                made->slices.push_back(std::move(s));
            };
            for(const auto& f : m_foreign)
            {
                if(f.first < lo || f.first >= ranges[r].second) continue;
                plan(f.first);
                lo = f.first + 1;
            }
            plan(ranges[r].second);
        }
        for(auto& s : made->slices)
        {
            if(same_frame)
            {
                auto kept = std::find_if(m_pictures->slices.begin(), m_pictures->slices.end(), [&](const slice& o) {
                    return o.picture && o.lo == s.lo && o.hi == s.hi && o.key == s.key;
                });
                if(kept != m_pictures->slices.end())
                {
                    s.picture  = std::move(kept->picture);
                    s.draws    = kept->draws;
                    s.elements = std::move(kept->elements);
                    continue;
                }
            }
            s.picture = build_picture(s.lo, s.hi, width, height, color, paint, s);
        }
        m_pictures_stale = false;
        m_pictures       = std::move(made);
        return m_pictures.get();
    }

    static transform_matrix svg_matrix(const yurba::svg::Matrix& m)
    {
        return transform_matrix(m.a, m.b, m.c, m.d, m.e, m.f);
    }

    static bool invert_matrix(const transform_matrix& m, transform_matrix& out)
    {
        const double det = m.a * m.d - m.b * m.c;
        if(std::abs(det) < 1e-12) return false;
        out = transform_matrix(m.d / det, -m.b / det, -m.c / det, m.a / det, (m.c * m.f - m.d * m.e) / det,
                               (m.b * m.e - m.a * m.f) / det);
        return true;
    }

    svg_foreign_geometry el_svg::foreign_geometry(size_t index, pixel_t width, pixel_t height)
    {
        svg_foreign_geometry out;
        pictures*            pics = get_pictures(width, height);
        if(!pics || pics->slices.empty()) return out;
        // every picture has the foreignObjects
        const slice& s  = pics->slices.front();
        auto         it = std::lower_bound(s.elements.begin(), s.elements.end(), index,
                                           [](const auto& e, size_t at) { return e.first < at; });
        if(it == s.elements.end() || it->first != index) return out;
        std::lock_guard<std::mutex> guard(*s.picture->lock);
        const yurba::svg::Element& fo = it->second;
        yurba::svg::Box            box;
        if(!fo.foreignObjectBox(box) || !(box.w > 0) || !(box.h > 0) || !fo.rendered()) return out;
        const transform_matrix m = svg_matrix(fo.getGlobalMatrix()) * transform_matrix::translate(box.x, box.y);
        transform_matrix       to_box;
        if(!invert_matrix(m, to_box)) return out;
        out.width   = box.w;
        out.height  = box.h;
        out.matrix  = m;
        // An element is filtered, then clipped. The blurs are taken as one on the innermost element with a blur: the
        // clips there and around it come after it.
        double blur = 0; // squared
        for(yurba::svg::Element e = fo; !e.isNull(); e = e.parentElement())
        {
            if(e != fo) out.opacity *= e.opacity();
            const transform_matrix g = svg_matrix(e.getGlobalMatrix());
            float bx = 0, by = 0;
            if(e.filter(bx, by) == yurba::svg::Element::Filter::Blur)
            {
                const double deviation = std::max(bx, by) * std::sqrt(std::abs(g.a * g.d - g.b * g.c));
                blur += deviation * deviation;
            }
            const bool             outer = blur > 0;
            const transform_matrix to    = outer ? g : to_box * g;
            std::string            data;
            bool                   evenodd = false;
            if(e.clipPathData(yurba::svg::Matrix((float) to.a, (float) to.b, (float) to.c, (float) to.d, (float) to.e, (float) to.f),
                              data, evenodd))
            {
                // clipped away
                if(data.empty()) return out;
                (outer ? out.outer_clips : out.clips).emplace_back(std::move(data), evenodd);
            }
        }
        out.blur  = (float) std::sqrt(blur);
        out.shown = out.opacity > 0;
        return out;
    }

    const std::vector<std::string>& el_svg::get_urls(pixel_t width, pixel_t height)
    {
        web_color          color = css().get_color();
        const std::string& paint = css().get_svg_paint();
        uint64_t definitions = get_document()->svg_definitions_version();
        if(!m_url_stale && width == m_url_width && height == m_url_height && color == m_url_color &&
           paint == m_url_paint && definitions == m_url_definitions)
        {
            return m_urls;
        }
        m_url_stale       = false;
        m_url_definitions = definitions;
        m_url_width  = width;
        m_url_height = height;
        m_url_color  = color;
        m_url_paint  = paint;

        std::vector<std::string> bodies, urls;
        layer_bodies(width, height, bodies);
        urls.reserve(bodies.size());
        for(const auto& body : bodies) urls.push_back(build_url(body, width, height, color, paint));
        // a scripted animation makes a new image every frame: release the old one or they pile up
        auto container = get_document()->container();
        for(const auto& url : urls)
        {
            if(!std::ranges::contains(m_urls, url)) container->load_image(url.c_str(), nullptr, true);
        }
        for(const auto& url : m_urls)
        {
            if(!std::ranges::contains(urls, url)) container->release_image(url);
        }
        m_urls = std::move(urls);
        return m_urls;
    }

    std::string el_svg::build_xml(const std::string& body, pixel_t width, pixel_t height, const web_color& color,
                                  const std::string& paint, size_t* body_offset)
    {
        std::string xml = "<svg" + m_root_attrs;
        xml += " width=\"" + format_number((float) width) + "\" height=\"" + format_number((float) height) + "\"";
        std::string color_str = "rgba(" + std::to_string(color.red) + "," + std::to_string(color.green) + "," +
                                std::to_string(color.blue) + "," + format_number(color.alpha / 255.0f) + ")";
        xml += " color=\"" + color_str + "\"";
        if(!paint.empty())
        {
            // YurbaSVG may resolve the root's currentColor before its color attribute
            std::string declarations = paint.substr(1);
            for(size_t pos = declarations.find("currentColor"); pos != std::string::npos;
                pos        = declarations.find("currentColor", pos + color_str.size()))
            {
                declarations.replace(pos, 12, color_str);
            }
            xml += " style=\"";
            escape_attribute(declarations, xml);
            xml += "\"";
        }
        xml += ">";
        if(body_offset) *body_offset = xml.size();
        xml += body;

        // elements referenced from other inline SVGs
        std::vector<std::string> refs;
        collect_references(body, refs);
        std::set<std::string> added;
        std::string           defs;
        for(size_t i = 0; i < refs.size(); i++)
        {
            std::string id = refs[i];
            if(m_ids.contains(id) || !added.insert(id).second) continue;
            std::string def = get_document()->get_svg_definition(id);
            if(!def.empty())
            {
                defs += def;
                collect_references(def, refs);
            }
        }
        if(!defs.empty())
        {
            xml += "<defs>" + defs + "</defs>";
        }
        xml += "</svg>";
        return xml;
    }

    std::string el_svg::build_url(const std::string& body, pixel_t width, pixel_t height, const web_color& color,
                                  const std::string& paint)
    {
        const std::string xml = build_xml(body, width, height, color, paint);
        std::string url = "data:image/svg+xml,";
        url.reserve(url.size() + xml.size() + 16);
        for(char ch : xml)
        {
            switch(ch)
            {
            case '%':
                url += "%25";
                break;
            case '#':
                url += "%23";
                break;
            default:
                url += ch;
            }
        }
        return url;
    }

    void el_svg::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                      const std::shared_ptr<render_item>& ri)
    {
        if(get_document()->text_mask_mode()) return;
        html_tag::draw(hdc, x, y, clip, ri);
        position pos  = ri->pos();
        // The image is made for the box's own size. The size between the rounded edges depends on where this draw
        // puts the box: with a fractional offset a 1016.5 px box is 1016 px wide in one tile and 1017 px in the next,
        // and each was a new image, parsed and rasterized again (100 ms a frame for a grid behind a playing video).
        const pixel_t image_width  = std::max(1_px, pixel_t(std::round(static_cast<float>(pos.width))));
        const pixel_t image_height = std::max(1_px, pixel_t(std::round(static_cast<float>(pos.height))));
        pos.x        += x;
        pos.y        += y;
        pos.round(device_pixel_ratio());

        if(!pos.does_intersect(clip) || pos.width <= 0_px || pos.height <= 0_px || m_content.empty())
        {
            return;
        }

        background_layer layer;
        layer.clip_box   = pos;
        layer.origin_box = pos;
        position border_box  = pos;
        border_box          += ri->get_paddings();
        border_box          += ri->get_borders();
        layer.border_radius  = css().get_borders().radius.calc_percents(border_box.width, border_box.height);
        layer.border_radius -= ri->get_borders();
        layer.border_box     = pos;
        layer.border_box    += ri->get_paddings();
        layer.repeat         = background_repeat_no_repeat;
        document_container* container = get_document()->container();
        if(!container->can_draw_svg())
        {
            for(const auto& url : get_urls(image_width, image_height)) container->draw_image(hdc, layer, url, {});
            return;
        }
        pictures* pics = get_pictures(image_width, image_height);
        if(!pics) return;
        // the foreignObjects between the pictures
        auto         svg_ri  = std::dynamic_pointer_cast<render_item_svg>(ri);
        const size_t foreign = svg_ri ? svg_ri->foreigns().size() : 0;
        size_t       next    = 0;
        const pixel_t ox     = ri->pos().x + x;
        const pixel_t oy     = ri->pos().y + y;
        for(const auto& s : pics->slices)
        {
            for(; next < foreign && svg_ri->foreigns()[next].index < s.lo; next++) svg_ri->draw_foreign(hdc, next, ox, oy);
            if(s.draws) container->draw_svg(hdc, s.picture, layer);
        }
        for(; next < foreign; next++) svg_ri->draw_foreign(hdc, next, ox, oy);
    }

    // the box the image is made for, see draw()
    static pixel_t image_side(pixel_t side)
    {
        return std::max(1_px, pixel_t(std::round(static_cast<float>(side))));
    }

    element::ptr el_svg::content_at(pixel_t x, pixel_t y, pixel_t width, pixel_t height)
    {
        element::ptr self = shared_from_this();
        pictures*    pics = get_pictures(image_side(width), image_side(height));
        if(!pics) return self;
        auto   svg_ri = std::dynamic_pointer_cast<render_item_svg>(get_render_item());
        size_t f      = svg_ri ? svg_ri->foreigns().size() : 0;
        // top first: what draw() drew last
        for(size_t k = pics->slices.size(); k-- > 0;)
        {
            const slice& s = pics->slices[k];
            for(; f > 0 && svg_ri->foreigns()[f - 1].index >= s.lo; f--)
            {
                if(element::ptr hit = svg_ri->foreign_at(f - 1, x, y)) return hit;
            }
            if(!s.draws) continue;
            std::lock_guard<std::mutex> guard(*s.picture->lock);
            yurba::svg::Element shape = s.picture->doc->elementFromPoint(static_cast<float>(x), static_cast<float>(y));
            // inside a <use> the pointer is over the <use>
            while(!shape.isNull() && shape.sourceOffset() < 0) shape = shape.parentElement();
            if(shape.isNull() || (size_t) shape.sourceOffset() >= pics->order.size()) continue;
            if(element::ptr el = pics->order[(size_t) shape.sourceOffset()].lock()) return el;
        }
        for(; f > 0; f--)
        {
            if(element::ptr hit = svg_ri->foreign_at(f - 1, x, y)) return hit;
        }
        return self;
    }

    bool el_svg::shape_geometry(const element::ptr& el, float paint_box[4], float fill_box[4], float matrix[6])
    {
        auto ri = get_render_item();
        if(!ri || !el) return false;
        pictures* pics = get_pictures(image_side(ri->pos().width), image_side(ri->pos().height));
        if(!pics) return false;
        auto mine = std::find_if(pics->order.begin(), pics->order.end(), [&](const auto& e) { return e.lock() == el; });
        if(mine == pics->order.end()) return false;
        const size_t index = (size_t) (mine - pics->order.begin());
        // the picture that draws it, else one that has it (a group, a definition)
        const slice*     found = nullptr;
        yurba::svg::Element shape;
        for(const auto& s : pics->slices)
        {
            auto it = std::lower_bound(s.elements.begin(), s.elements.end(), index,
                                       [](const auto& e, size_t at) { return e.first < at; });
            if(it == s.elements.end() || it->first != index) continue;
            const bool draws = index >= s.lo && index < s.hi;
            if(!found || draws)
            {
                found = &s;
                shape = it->second;
            }
            if(draws) break;
        }
        if(!found) return false;
        std::lock_guard<std::mutex> guard(*found->picture->lock);
        const yurba::svg::Box    paint = shape.getBoundingBox();
        const yurba::svg::Box    fill  = shape.getFillBoundingBox();
        const yurba::svg::Matrix m     = shape.getGlobalMatrix();
        paint_box[0] = paint.x; paint_box[1] = paint.y; paint_box[2] = paint.w; paint_box[3] = paint.h;
        fill_box[0] = fill.x; fill_box[1] = fill.y; fill_box[2] = fill.w; fill_box[3] = fill.h;
        matrix[0] = m.a; matrix[1] = m.b; matrix[2] = m.c; matrix[3] = m.d; matrix[4] = m.e; matrix[5] = m.f;
        return true;
    }

    std::string el_svg::dump_get_name()
    {
        return "svg";
    }

    std::shared_ptr<render_item> el_svg::create_render_item(const std::shared_ptr<render_item>& parent_ri)
    {
        auto ret = new_render<render_item_svg>(shared_from_this());
        ret->parent(parent_ri);
        return ret;
    }

    void el_svg::collect_references(const std::string& xml, std::vector<std::string>& refs)
    {
        auto add = [&](size_t start, const char* terminators) {
            size_t end = xml.find_first_of(terminators, start);
            if(end != std::string::npos && end > start)
            {
                refs.push_back(xml.substr(start, end - start));
            }
        };
        for(size_t pos = xml.find("href=\"#"); pos != std::string::npos; pos = xml.find("href=\"#", pos + 7))
        {
            add(pos + 7, "\"");
        }
        for(size_t pos = xml.find("url("); pos != std::string::npos; pos = xml.find("url(", pos + 4))
        {
            size_t start = pos + 4;
            while(start < xml.size() && (xml[start] == '\'' || xml[start] == ' ')) start++;
            if(xml.compare(start, 6, "&quot;") == 0) start += 6;
            if(start < xml.size() && xml[start] == '#')
            {
                add(start + 1, "'\")& ");
            }
        }
    }

    rendered_width render_item_svg::_render(pixel_t x, pixel_t y, const containing_block_context& containing_block_size,
                                            formatting_context* fmt_ctx, bool second_pass)
    {
        rendered_width ret = render_item_image::_render(x, y, containing_block_size, fmt_ctx, second_pass);
        layout_foreign();
        return ret;
    }

    void render_item_svg::layout_foreign()
    {
        auto svg = std::dynamic_pointer_cast<el_svg>(src_el());
        if(!svg) return;
        const auto& list = svg->foreign_objects();
        if(list.empty() && m_foreign.empty()) return;
        // The blocks are made again in each layout pass, as the render tree is: the elements in them may have been
        // changed since.
        const unsigned pass = svg->get_document()->layout_pass();
        bool           same = m_foreign_pass == pass && m_foreign.size() == list.size();
        for(size_t i = 0; same && i < list.size(); i++)
        {
            same = m_foreign[i].index == list[i].first && m_foreign[i].el.lock() == list[i].second.lock();
        }
        if(!same)
        {
            m_foreign_pass = pass;
            m_foreign.clear();
            for(const auto& [index, weak] : list)
            {
                foreign f;
                f.index = index;
                f.el    = weak;
                auto el = weak.lock();
                // a block of its own, whatever its display
                if(el && el->css().get_display() != display_none)
                {
                    el->css_w().set_display(display_block);
                    f.ri = el->create_render_item(shared_from_this());
                    if(f.ri) f.ri = f.ri->init();
                }
                m_foreign.push_back(std::move(f));
            }
        }
        const pixel_t width  = image_side(m_pos.width);
        const pixel_t height = image_side(m_pos.height);
        for(auto& f : m_foreign)
        {
            if(!f.ri) continue;
            f.geometry = svg->foreign_geometry(f.index, width, height);
            if(!f.geometry.shown) continue;
            const auto& el = f.ri->src_el();
            el->css_w().set_display(display_block);
            el->css_w().set_width(css_length(static_cast<float>(f.geometry.width), css_units_px));
            el->css_w().set_height(css_length(static_cast<float>(f.geometry.height), css_units_px));
            containing_block_context cb;
            cb.width       = f.geometry.width;
            cb.width.type  = containing_block_context::cbc_value_type_absolute;
            cb.height      = f.geometry.height;
            cb.height.type = containing_block_context::cbc_value_type_absolute;
            f.ri->render(0_px, 0_px, cb, nullptr);
            if(f.ri->fetch_positioned()) f.ri->render_positioned();
        }
    }

    void render_item_svg::draw_foreign(uint_ptr hdc, size_t i, pixel_t x, pixel_t y)
    {
        if(i >= m_foreign.size()) return;
        const foreign& f = m_foreign[i];
        if(!f.ri || !f.geometry.shown) return;
        auto                doc       = src_el()->get_document();
        document_container* container = doc->container();
        // The SVG's viewport and the clips outside the blur clip what it made: they are set after what is blurred
        // is drawn, as clips set before push_filter() clip that too.
        auto outer_clips = [&] {
            clip_shape viewport;
            viewport.rect = position(x, y, m_pos.width, m_pos.height);
            container->set_clip_shape(viewport);
            for(const auto& c : f.geometry.outer_clips)
            {
                clip_shape shape;
                shape.kind    = clip_shape::k_path;
                shape.path    = c.first;
                shape.evenodd = c.second;
                shape.x       = static_cast<float>(x);
                shape.y       = static_cast<float>(y);
                container->set_clip_shape(shape);
            }
        };
        auto end_outer_clips = [&] {
            for(size_t k = 0; k <= f.geometry.outer_clips.size(); k++) container->del_clip();
        };
        uint_ptr   content_hdc = hdc;
        css_filter filter;
        if(f.geometry.blur > 0)
        {
            css_filter_function blur;
            blur.kind = css_filter_function::k_blur;
            blur.blur = css_length(f.geometry.blur, css_units_px);
            filter.push_back(blur);
            const uint64_t version = (static_cast<uint64_t>(static_cast<unsigned>(doc->content_generation())) << 32) |
                                     static_cast<unsigned>(doc->paint_generation());
            // what is blurred is all of the box, not just what the viewport shows of it
            const transform_matrix& m  = f.geometry.matrix;
            const float             w  = static_cast<float>(f.geometry.width), h = static_cast<float>(f.geometry.height);
            float                   xs[4], ys[4];
            const float             corners[4][2] = {{0, 0}, {w, 0}, {0, h}, {w, h}};
            for(int k = 0; k < 4; k++)
            {
                xs[k] = static_cast<float>(m.a * corners[k][0] + m.c * corners[k][1] + m.e);
                ys[k] = static_cast<float>(m.b * corners[k][0] + m.d * corners[k][1] + m.f);
            }
            const float left = *std::min_element(xs, xs + 4), top = *std::min_element(ys, ys + 4);
            position    bounds(x + left, y + top, *std::max_element(xs, xs + 4) - left, *std::max_element(ys, ys + 4) - top);
            filter_draw draw = filter_draw_all;
            content_hdc      = container->push_filter(hdc, filter, bounds, f.ri.get(), version, draw);
            if(draw == filter_draw_none)
            {
                outer_clips();
                container->pop_filter(hdc, content_hdc);
                end_outer_clips();
                return;
            }
        } else
        {
            outer_clips();
        }
        const transform_matrix m = transform_matrix::translate(static_cast<float>(x), static_cast<float>(y)) * f.geometry.matrix;
        container->push_layer(content_hdc, f.geometry.opacity, &m, false);
        for(const auto& c : f.geometry.clips)
        {
            clip_shape shape;
            shape.kind    = clip_shape::k_path;
            shape.path    = c.first;
            shape.evenodd = c.second;
            container->set_clip_shape(shape);
        }
        clip_shape box;
        box.rect = position(0_px, 0_px, f.geometry.width, f.geometry.height);
        container->set_clip_shape(box);
        f.ri->draw_layer(content_hdc, 0_px, 0_px, nullptr);
        for(size_t k = 0; k <= f.geometry.clips.size(); k++) container->del_clip();
        container->pop_layer(content_hdc);
        if(!filter.empty())
        {
            outer_clips();
            container->pop_filter(hdc, content_hdc);
        }
        end_outer_clips();
    }

    element::ptr render_item_svg::foreign_at(size_t i, pixel_t x, pixel_t y)
    {
        if(i >= m_foreign.size()) return nullptr;
        const foreign& f = m_foreign[i];
        transform_matrix to_box;
        if(!f.ri || !f.geometry.shown || !invert_matrix(f.geometry.matrix, to_box)) return nullptr;
        const double  fx = static_cast<float>(x), fy = static_cast<float>(y);
        const pixel_t lx = pixel_t(static_cast<float>(to_box.a * fx + to_box.c * fy + to_box.e));
        const pixel_t ly = pixel_t(static_cast<float>(to_box.b * fx + to_box.d * fy + to_box.f));
        if(lx < 0_px || ly < 0_px || lx >= f.geometry.width || ly >= f.geometry.height) return nullptr;
        if(element::ptr hit = f.ri->get_element_by_point(lx, ly, lx, ly, nullptr)) return hit;
        return f.ri->is_point_inside(lx, ly) ? f.ri->src_el() : nullptr;
    }

    bool render_item_svg::foreign_matrix(const element* fo, transform_matrix& out) const
    {
        for(const foreign& f : m_foreign)
        {
            if(f.el.lock().get() != fo) continue;
            if(!f.ri || !f.geometry.shown) return false;
            // the blocks in it are placed from the content box's corner: their parent is this
            const position box = get_placement();
            const double   bx = static_cast<float>(box.x), by = static_cast<float>(box.y);
            out = transform_matrix::translate(bx, by) * f.geometry.matrix * transform_matrix::translate(-bx, -by);
            return true;
        }
        return false;
    }
} // namespace yurba::html
