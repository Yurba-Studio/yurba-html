// document parsing: fragments, encodings, lexbor trees to elements, serializing SVG, creating elements, text children.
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
    elements_list document::parse_fragment(const element::ptr& parent, const std::string& html)
    {
        const char* context = "body";
        if(parent && parent->get_tagName()[0] && strcmp(parent->get_tagName(), "html") != 0)
        {
            context = parent->get_tagName();
        }
        // no namespaces kept: below <svg> is SVG unless a <foreignObject> is in between
        int ns = LXB_NS_HTML;
        for(element::ptr n = parent; n; n = n->parent())
        {
            const char* tag = n->get_tagName();
            if(!tag) break;
            if(!strcmp(tag, "svg")) { ns = LXB_NS_SVG; break; }
            if(!strcmp(tag, "math")) { ns = LXB_NS_MATH; break; }
            if(!_stricmp(tag, "foreignObject")) { ns = n == parent ? LXB_NS_SVG : LXB_NS_HTML; break; }
            if(!strcmp(tag, "body") || !strcmp(tag, "html")) break;
        }
        return parse_html_fragment(context, html.data(), html.size(), ns);
    }

    // one lexbor document per thread, reset after each fragment
    static lxb_html_document_t* fragment_document()
    {
        struct holder
        {
            lxb_html_document_t* doc = nullptr;
            ~holder()
            {
                if(doc) lxb_html_document_destroy(doc);
            }
        };
        thread_local holder h;
        if(!h.doc)
        {
            h.doc = lxb_html_document_create();
        }
        return h.doc;
    }

    elements_list document::parse_html_fragment(const char* context, const char* html, size_t size, int ns)
    {
        elements_list elements;
        lxb_html_document_t* fragment = fragment_document();
        if(!fragment) return elements;
        lxb_html_document_scripting_set(fragment, true);
        fragment->dom_document.compat_mode = m_mode == quirks_mode           ? LXB_DOM_DOCUMENT_CMODE_QUIRKS
                                             : m_mode == limited_quirks_mode ? LXB_DOM_DOCUMENT_CMODE_LIMITED_QUIRKS
                                                                             : LXB_DOM_DOCUMENT_CMODE_NO_QUIRKS;
        lxb_dom_element_t* ctx = lxb_dom_document_create_element(&fragment->dom_document,
            reinterpret_cast<const lxb_char_t*>(context), strlen(context), nullptr);
        if(ctx && ns && ns != LXB_NS_HTML)
        {
            lxb_dom_interface_node(ctx)->ns = (lxb_ns_id_t) ns;
        }
        if(ctx)
        {
            lxb_dom_node_t* root = lxb_html_document_parse_fragment(fragment, ctx,
                reinterpret_cast<const lxb_char_t*>(html), size);
            if(root) create_node(root, elements, true, false);
        }
        lxb_html_document_clean(fragment);
        return elements;
    }

    encoding adjust_meta_encoding(encoding meta_encoding, encoding current_encoding)
    {
        if(current_encoding == encoding::utf_16le || current_encoding == encoding::utf_16be)
        {
            return current_encoding;
        }

        if(meta_encoding == encoding::utf_16le || meta_encoding == encoding::utf_16be)
        {
            return encoding::utf_8;
        }

        if(meta_encoding == encoding::x_user_defined)
        {
            return encoding::windows_1252;
        }

        return meta_encoding;
    }

    // a <template>'s children are those of its content
    namespace lxb
    {
        static bool is_element(const lxb_dom_node_t* node)
        {
            return node->type == LXB_DOM_NODE_TYPE_ELEMENT;
        }

        static bool is_html(const lxb_dom_node_t* node, lxb_tag_id_t tag)
        {
            return node->type == LXB_DOM_NODE_TYPE_ELEMENT && node->local_name == tag && node->ns == LXB_NS_HTML;
        }

        static lxb_dom_node_t* first_child(lxb_dom_node_t* node)
        {
            if(is_html(node, LXB_TAG_TEMPLATE))
            {
                lxb_dom_document_fragment_t* content = lxb_html_interface_template(node)->content;
                return content ? content->node.first_child : nullptr;
            }
            return node->first_child;
        }

        static bool has_element_children(lxb_dom_node_t* node)
        {
            for(lxb_dom_node_t* child = first_child(node); child; child = child->next)
            {
                if(is_element(child)) return true;
            }
            return false;
        }

        // lower case, SVG elements in camel case
        static std::string tag_name(lxb_dom_node_t* node)
        {
            if(node->ns == LXB_NS_SVG)
            {
                const lxb_html_tag_fixname_t* fixed = lxb_html_tag_fixname_svg(node->local_name);
                if(fixed && fixed->name) return std::string(reinterpret_cast<const char*>(fixed->name), fixed->len);
            }
            size_t            len  = 0;
            const lxb_char_t* name = lxb_dom_element_qualified_name(lxb_dom_interface_element(node), &len);
            return name ? std::string(reinterpret_cast<const char*>(name), len) : std::string();
        }

        // with its prefix: xlink:href
        static std::string attr_name(lxb_dom_attr_t* attr)
        {
            size_t            len  = 0;
            const lxb_char_t* name = lxb_dom_attr_qualified_name(attr, &len);
            return name ? std::string(reinterpret_cast<const char*>(name), len) : std::string();
        }

        static std::string attr_value(lxb_dom_attr_t* attr)
        {
            size_t            len   = 0;
            const lxb_char_t* value = lxb_dom_attr_value(attr, &len);
            return value ? std::string(reinterpret_cast<const char*>(value), len) : std::string();
        }

        static lxb_dom_attr_t* find_attr(lxb_dom_node_t* node, const char* name)
        {
            return lxb_dom_element_attr_by_name(lxb_dom_interface_element(node),
                                                reinterpret_cast<const lxb_char_t*>(name), strlen(name));
        }

        static std::string text(lxb_dom_node_t* node)
        {
            const lexbor_str_t& str = lxb_dom_interface_character_data(node)->data;
            return std::string(reinterpret_cast<const char*>(str.data), str.length);
        }
    }

    encoding get_meta_encoding(lxb_dom_node_t* root)
    {
        lxb_dom_node_t* head = nullptr;
        for(lxb_dom_node_t* node = root->first_child; node; node = node->next)
        {
            if(lxb::is_html(node, LXB_TAG_HEAD))
            {
                head = node;
                break;
            }
        }
        if(!head)
        {
            return encoding::null;
        }

        for(lxb_dom_node_t* node = head->first_child; node; node = node->next)
        {
            if(!lxb::is_html(node, LXB_TAG_META))
            {
                continue;
            }

            lxb_dom_attr_t* charset_attr    = lxb::find_attr(node, "charset");
            lxb_dom_attr_t* http_equiv_attr = lxb::find_attr(node, "http-equiv");
            lxb_dom_attr_t* content_attr    = lxb::find_attr(node, "content");
            std::string     charset         = charset_attr ? lxb::attr_value(charset_attr) : std::string();
            std::string     http_equiv      = http_equiv_attr ? lxb::attr_value(http_equiv_attr) : std::string();
            std::string     content         = content_attr ? lxb::attr_value(content_attr) : std::string();
            if(charset_attr)
            {
                auto encoding = get_encoding(charset);
                if(encoding != encoding::null)
                {
                    return encoding;
                }
            }
            else if(http_equiv_attr && t_strcasecmp(http_equiv.c_str(), "content-type") == 0 && content_attr)
            {
                auto encoding = extract_encoding_from_meta_element(content);
                if(encoding != encoding::null)
                {
                    return encoding;
                }
            }
        }

        return encoding::null;
    }

    // XHTML goes through the HTML parser, so XML-only syntax is rewritten the HTML way
    static std::string xml_to_html(const std::string& s)
    {
        static const std::set<std::string> no_end = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "param", "source", "track", "wbr"};
        auto unescape = [](std::string t) {
            static const std::pair<const char*, const char*> names[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
            for(const auto& [from, to] : names)
            {
                size_t len = strlen(from);
                for(size_t at = t.find(from); at != std::string::npos; at = t.find(from, at + 1)) t.replace(at, len, to);
            }
            return t;
        };
        // <svg:rect> is <rect>
        std::set<std::string> prefixes;
        for(const char* ns : {"http://www.w3.org/2000/svg", "http://www.w3.org/1999/xhtml", "http://www.w3.org/1998/Math/MathML"})
        {
            const std::string uri = ns;
            for(size_t at = s.find(uri); at != std::string::npos; at = s.find(uri, at + 1))
            {
                if(at < 2) continue;
                size_t eq = s.rfind('=', at);
                if(eq == std::string::npos || at - eq > 3) continue;
                size_t colon = s.rfind(':', eq);
                size_t name  = s.rfind("xmlns", eq);
                if(colon != std::string::npos && name != std::string::npos && colon == name + 5 && colon + 1 < eq)
                {
                    std::string prefix = s.substr(colon + 1, eq - colon - 1);
                    while(!prefix.empty() && isspace((unsigned char) prefix.back())) prefix.pop_back();
                    prefixes.insert(prefix);
                }
            }
        }
        auto unprefixed = [&](const std::string& tag) {
            size_t colon = tag.find(':');
            return colon != std::string::npos && prefixes.contains(tag.substr(0, colon)) ? tag.substr(colon + 1) : tag;
        };
        std::string out;
        out.reserve(s.size() + s.size() / 8);
        const size_t n = s.size();
        size_t       i = 0;
        while(i < n)
        {
            size_t lt = s.find('<', i);
            if(lt == std::string::npos)
            {
                out.append(s, i, std::string::npos);
                break;
            }
            out.append(s, i, lt - i);
            i = lt;
            if(s.compare(i, 4, "<!--") == 0)
            {
                size_t end = s.find("-->", i + 4);
                end        = end == std::string::npos ? n : end + 3;
                out.append(s, i, end - i);
                i = end;
            } else if(s.compare(i, 9, "<![CDATA[") == 0)
            {
                size_t end = s.find("]]>", i + 9);
                for(size_t c = i + 9; c < std::min(end, n); c++)
                {
                    if(s[c] == '&') out += "&amp;";
                    else if(s[c] == '<') out += "&lt;";
                    else out += s[c];
                }
                i = end == std::string::npos ? n : end + 3;
            } else if(s.compare(i, 2, "<?") == 0)
            {
                size_t end = s.find("?>", i + 2);
                i          = end == std::string::npos ? n : end + 2;
            } else if(i + 2 < n && s[i + 1] == '/' && isalpha((unsigned char) s[i + 2]))
            {
                size_t end = s.find('>', i);
                if(end == std::string::npos) end = n - 1;
                std::string name = s.substr(i + 2, end - i - 2);
                while(!name.empty() && isspace((unsigned char) name.back())) name.pop_back();
                out += "</" + unprefixed(name) + ">";
                i = end + 1;
            } else if(i + 1 >= n || !isalpha((unsigned char) s[i + 1]))
            {
                // a doctype or a stray <
                out += s[i++];
            } else
            {
                size_t end   = i + 1;
                char   quote = 0;
                for(; end < n; end++)
                {
                    if(quote)
                    {
                        if(s[end] == quote) quote = 0;
                    } else if(s[end] == '"' || s[end] == '\'') quote = s[end];
                    else if(s[end] == '>') break;
                }
                if(end >= n)
                {
                    out.append(s, i, std::string::npos);
                    break;
                }
                size_t name_end = i + 1;
                while(name_end < end && !isspace((unsigned char) s[name_end]) && s[name_end] != '/') name_end++;
                std::string written = s.substr(i + 1, name_end - i - 1);
                std::string name    = unprefixed(written);
                bool        empty   = s[end - 1] == '/';
                out += "<" + name;
                if(empty && !no_end.contains(name))
                {
                    out.append(s, name_end, end - 1 - name_end);
                    out += "></" + name + ">";
                } else
                {
                    out.append(s, name_end, end + 1 - name_end);
                }
                i = end + 1;
                if(!empty && (name == "style" || name == "script"))
                {
                    size_t close = s.find("</" + name, i);
                    if(close == std::string::npos) close = n;
                    while(i < close)
                    {
                        size_t cdata = s.find("<![CDATA[", i);
                        if(cdata == std::string::npos || cdata >= close)
                        {
                            out += unescape(s.substr(i, close - i));
                            i = close;
                        } else
                        {
                            out += unescape(s.substr(i, cdata - i));
                            size_t cend = s.find("]]>", cdata);
                            if(cend == std::string::npos || cend > close) cend = close;
                            out.append(s, cdata + 9, cend - cdata - 9);
                            i = std::min(close, cend + 3);
                        }
                    }
                }
            }
        }
        return out;
    }

    static lxb_html_document_t* parse_utf8(const std::string& text)
    {
        lxb_html_document_t* parsed = lxb_html_document_create();
        lxb_html_document_scripting_set(parsed, true);
        // text may hold NULs
        lxb_html_document_parse(parsed, reinterpret_cast<const lxb_char_t*>(text.data()), text.size());
        return parsed;
    }

    lxb_html_document_t* document::parse_html(estring str)
    {
        encoding_sniffing_algorithm(str);
        if(str.encoding == encoding::utf_8)
        {
            m_text = str;
            if(m_text.starts_with("\xEF\xBB\xBF")) m_text.erase(0, 3);
        } else
        {
            decode(str, str.encoding, m_text);
        }

        if(str.xml) m_text = xml_to_html(m_text);

        // freed after create_node, so it goes to the scratch heap
        lxb_html_document_t* parsed;
        {
            scratch_scope scratch;
            parsed = parse_utf8(m_text);
        }

        if(str.confidence == confidence::certain)
        {
            return parsed;
        }

        lxb_dom_element_t* html = lxb_dom_document_element(&parsed->dom_document);
        encoding meta_encoding = html ? get_meta_encoding(lxb_dom_interface_node(html)) : encoding::null;
        if(meta_encoding != encoding::null)
        {
            encoding new_encoding = adjust_meta_encoding(meta_encoding, str.encoding);
            if(new_encoding != str.encoding)
            {
                lxb_html_document_destroy(parsed);
                m_text.clear();

                if(new_encoding == encoding::utf_8)
                {
                    m_text = str;
                } else
                {
                    decode(str, new_encoding, m_text);
                }
                if(str.xml) m_text = xml_to_html(m_text);
                scratch_scope scratch;
                parsed = parse_utf8(m_text);
            }
        }

        return parsed;
    }

    // data-cfemail: hex bytes, the first XORs the rest
    static std::string decode_cf_email(const std::string& hex)
    {
        std::string ret;
        if(hex.size() < 4 || hex.size() % 2) return ret;
        auto byte = [&](size_t i) { return static_cast<int>(std::strtol(hex.substr(i, 2).c_str(), nullptr, 16)); };
        int key = byte(0);
        for(size_t i = 2; i + 1 < hex.size(); i += 2)
        {
            ret += static_cast<char>(byte(i) ^ key);
        }
        return ret.contains('@') ? ret : std::string();
    }

    static void escape_xml(const char* str, std::string& out, bool attribute)
    {
        for(; *str; str++)
        {
            switch(*str)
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
            case '"':
                if(attribute)
                {
                    out += "&quot;";
                    break;
                }
                [[fallthrough]];
            default:
                out += *str;
            }
        }
    }

    static void serialize_svg_attributes(lxb_dom_node_t* node, std::string& out, bool root)
    {
        static const char* root_skip[] = {"width",          "height",          "style",           "color",
                                          "fill",           "fill-opacity",    "fill-rule",       "stroke",
                                          "stroke-width",   "stroke-opacity",  "stroke-linecap",  "stroke-linejoin",
                                          "stroke-miterlimit", "stroke-dasharray", "stroke-dashoffset"};
        for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(lxb_dom_interface_element(node)); attr;
            attr = lxb_dom_element_next_attribute(attr))
        {
            std::string name = lxb::attr_name(attr);
            if(root && std::any_of(std::begin(root_skip), std::end(root_skip),
                                   [&](const char* skip) { return t_strcasecmp(skip, name.c_str()) == 0; }))
            {
                continue;
            }
            out += ' ';
            out += name;
            out += "=\"";
            escape_xml(lxb::attr_value(attr).c_str(), out, true);
            out += '"';
        }
    }

    // ids are registered so other inline SVGs can reference them
    static void serialize_svg(void* gnode, std::string& out, std::set<std::string>& ids, document* doc, int depth = 0)
    {
        if(depth > 512) return;
        auto* node = static_cast<lxb_dom_node_t*>(gnode);
        switch(node->type)
        {
        case LXB_DOM_NODE_TYPE_ELEMENT:
            {
                std::string name = lxb::tag_name(node);
                if(name.empty())
                {
                    break;
                }
                size_t start = out.size();
                out += '<';
                out += name;
                serialize_svg_attributes(node, out, false);
                if(!lxb::first_child(node))
                {
                    out += "/>";
                } else
                {
                    out += '>';
                    for(lxb_dom_node_t* child = lxb::first_child(node); child; child = child->next)
                    {
                        serialize_svg(child, out, ids, doc, depth + 1);
                    }
                    out += "</" + name + ">";
                }
                if(lxb_dom_attr_t* id = lxb::find_attr(node, "id"))
                {
                    std::string value = lxb::attr_value(id);
                    ids.insert(value);
                    doc->add_svg_definition(value, start, out.size() - start);
                }
            }
            break;
        case LXB_DOM_NODE_TYPE_TEXT:
        case LXB_DOM_NODE_TYPE_CDATA_SECTION:
            escape_xml(lxb::text(node).c_str(), out, false);
            break;
        default:
            break;
        }
    }

    // deeper elements are flattened
    static constexpr int max_parse_depth = 512;

    void document::create_node(void* gnode, elements_list& elements, bool parseTextNode, bool process_root)
    {
        auto* node = static_cast<lxb_dom_node_t*>(gnode);
        switch(node->type)
        {
        case LXB_DOM_NODE_TYPE_ELEMENT:
            {
                if(process_root)
                {
                    string_map attrs;
                    for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(lxb_dom_interface_element(node)); attr;
                        attr = lxb_dom_element_next_attribute(attr))
                    {
                        attrs.emplace(lxb::attr_name(attr), lxb::attr_value(attr));
                    }

                    std::string cf_email;
                    {
                        auto it = attrs.find("data-cfemail");
                        if(it != attrs.end()) cf_email = decode_cf_email(it->second);
                        auto href = attrs.find("href");
                        if(href != attrs.end() && href->second.contains("/cdn-cgi/l/email-protection#"))
                        {
                            std::string email = decode_cf_email(href->second.substr(href->second.find('#') + 1));
                            if(!email.empty()) href->second = "mailto:" + email;
                        }
                    }
                    element::ptr      ret;
                    const std::string tag_name = lxb::tag_name(node);
                    const char*       tag      = tag_name.c_str();
                    if(tag[0])
                    {
                        ret = create_element(tag, attrs);
                    }
                    if(lxb::is_html(node, LXB_TAG_SCRIPT))
                    {
                        parseTextNode = false;
                    }
                    bool has_element_children = lxb::has_element_children(node);
                    if(ret && has_element_children && m_parse_depth >= max_parse_depth)
                    {
                        // too deep: flatten iteratively so the stack can't overflow
                        elements.push_back(ret);
                        if(!m_parse_flat)
                        {
                            m_parse_flat = true;
                            std::vector<lxb_dom_node_t*> stack = {lxb::first_child(node)};
                            while(!stack.empty())
                            {
                                lxb_dom_node_t* child = stack.back();
                                if(!child)
                                {
                                    stack.pop_back();
                                    continue;
                                }
                                stack.back() = child->next;
                                // create_node adds text-only children itself
                                create_node(child, elements, parseTextNode, true);
                                if(lxb::is_element(child) && lxb::has_element_children(child))
                                {
                                    stack.push_back(lxb::first_child(child));
                                }
                            }
                            m_parse_flat = false;
                        }
                    } else if(auto svg = std::dynamic_pointer_cast<el_svg>(ret))
                    {
                        std::string           root_attrs, content;
                        std::set<std::string> ids;
                        serialize_svg_attributes(node, root_attrs, true);
                        for(lxb_dom_node_t* child = lxb::first_child(node); child; child = child->next)
                        {
                            serialize_svg(child, content, ids, this);
                        }
                        commit_svg_definitions(content);
                        svg->set_source(std::move(root_attrs), std::move(content), std::move(ids));
                        // kept for scripts but not laid out
                        elements_list child;
                        m_parse_depth++;
                        for(lxb_dom_node_t* c = lxb::first_child(node); c; c = c->next)
                        {
                            child.clear();
                            create_node(c, child, true, true);
                            std::for_each(child.begin(), child.end(),
                                          [&ret](element::ptr& el) { ret->appendChild(el); });
                        }
                        m_parse_depth--;
                        elements.push_back(ret);
                    } else if(ret && !cf_email.empty())
                    {
                        add_text_children(ret, cf_email);
                        elements.push_back(ret);
                    } else if(ret)
                    {
                        elements_list child;
                        m_parse_depth++;
                        for(lxb_dom_node_t* c = lxb::first_child(node); c; c = c->next)
                        {
                            child.clear();
                            create_node(c, child, parseTextNode, true);
                            std::for_each(child.begin(), child.end(),
                                          [&ret](element::ptr& el) { ret->appendChild(el); });
                        }
                        m_parse_depth--;
                        if(!strcmp(tag, "input") || !strcmp(tag, "textarea") || !strcmp(tag, "select"))
                        {
                            add_field_text(ret);
                        } else if(auto meter = !strcmp(tag, "progress") || !strcmp(tag, "meter") ? dynamic_cast<el_meter*>(ret.get()) : nullptr)
                        {
                            meter->ensure_parts();
                        }
                        elements.push_back(ret);
                    }
                } else
                {
                    for(lxb_dom_node_t* c = lxb::first_child(node); c; c = c->next)
                    {
                        create_node(c, elements, parseTextNode, true);
                    }
                }
            }
            break;
        case LXB_DOM_NODE_TYPE_TEXT:
            {
                const std::string text = lxb::text(node);
                if(!parseTextNode && text.find_first_not_of(" \t\n\f\r") != std::string::npos)
                {
                    elements.push_back(make_element<el_text>(text, shared_from_this()));
                } else
                {
                    auto el = make_element<el_text>(text, shared_from_this());
                    el->use_pieces();
                    elements.push_back(el);
                }
            }
            break;
        case LXB_DOM_NODE_TYPE_CDATA_SECTION:
            {
                element::ptr ret = std::make_shared<el_cdata>(shared_from_this());
                ret->set_data(lxb::text(node).c_str());
                elements.push_back(ret);
            }
            break;
        case LXB_DOM_NODE_TYPE_COMMENT:
            {
                element::ptr ret = make_element<el_comment>(shared_from_this());
                ret->set_data(lxb::text(node).c_str());
                elements.push_back(ret);
            }
            break;
        case LXB_DOM_NODE_TYPE_PROCESSING_INSTRUCTION:
            {
                // processing instructions become comments, as in the HTML parser
                auto*        pi  = lxb_dom_interface_processing_instruction(node);
                element::ptr ret = make_element<el_comment>(shared_from_this());
                std::string  data = "?" + std::string(reinterpret_cast<const char*>(pi->target.data), pi->target.length);
                std::string  text = lxb::text(node);
                if(!text.empty()) data += " " + text;
                ret->set_data((data + "?").c_str());
                elements.push_back(ret);
            }
            break;
        default:
            break;
        }
    }

    element::ptr document::create_element(const char* tag_name, const string_map& attributes)
    {
        element::ptr  newTag;
        document::ptr this_doc = shared_from_this();
        // the name's id, looked up once: the kind below and the element's tag (set_tagName lowercases a copy first)
        const string_id tag_id = _id(tag_name);
        bool            lower  = true;
        for(const char* p = tag_name; *p; p++)
        {
            if(*p >= 'A' && *p <= 'Z')
            {
                lower = false;
                break;
            }
        }
        if(m_container)
        {
            newTag = m_container->create_element(tag_name, attributes, this_doc);
        }
        if(!newTag)
        {
            // one lookup instead of a strcmp per kind; tag_name as given (an upper-case name stays a plain html_tag,
            // as the comparisons had it)
            switch(tag_id)
            {
                case _br_: newTag = make_element<el_break>(this_doc); break;
                case _p_: newTag = make_element<el_para>(this_doc); break;
                case _img_: newTag = make_element<el_image>(this_doc); break;
                case _canvas_: newTag = make_element<el_canvas>(this_doc); break;
                case _video_:
                case _audio_: newTag = make_element<el_media>(this_doc); break;
                case _iframe_:
                    newTag = make_element<el_iframe>(this_doc);
                    m_frame_elements.push_back(newTag);
                    break;
                case _embed_:
                case _object_:
                    newTag = make_element<el_embed>(this_doc);
                    m_frame_elements.push_back(newTag);
                    break;
                case _input_:
                case _textarea_:
                case _select_: newTag = make_element<el_control>(this_doc); break;
                case _progress_:
                case _meter_: newTag = make_element<el_meter>(this_doc); break;
                case _svg_: newTag = make_element<el_svg>(this_doc); break;
                case _table_: newTag = make_element<el_table>(this_doc); break;
                case _td_:
                case _th_:
                case _col_:
                case _colgroup_: newTag = make_element<el_td>(this_doc); break; // el_td also maps a column's width attribute
                case _link_: newTag = make_element<el_link>(this_doc); break;
                case _title_: newTag = make_element<el_title>(this_doc); break;
                case _a_: newTag = make_element<el_anchor>(this_doc); break;
                case _tr_: newTag = make_element<el_tr>(this_doc); break;
                case _style_: newTag = make_element<el_style>(this_doc); break;
                case _base_: newTag = make_element<el_base>(this_doc); break;
                case _body_: newTag = make_element<el_body>(this_doc); break;
                case _div_: newTag = make_element<el_div>(this_doc); break;
                case _script_: newTag = make_element<el_script>(this_doc); break;
                case _font_: newTag = make_element<el_font>(this_doc); break;
                default: newTag = make_element<html_tag>(this_doc); break;
            }
        }

        if(newTag)
        {
            if(lower) newTag->set_tag_id(tag_id);
            else newTag->set_tagName(tag_name);
            for(const auto& attribute : attributes)
            {
                newTag->set_attr(attribute.first.c_str(), attribute.second.c_str());
            }
        }

        return newTag;
    }

    void document::append_children_from_string(element& parent, const char* str, bool replace_existing)
    {
        // parent must belong to this document.
        if(parent.get_document().get() != this)
        {
            return;
        }

        // parsed as <body> content
        elements_list child_elements = parse_html_fragment("body", str, strlen(str));

        auto parent_render = parent.get_render_item();

        if(replace_existing)
        {
            parent.clearRecursive();
            if(parent_render) parent_render->children().clear();
        }

        for(const auto& child : child_elements)
        {
            parent.appendChild(child);

            child->parse_attributes();
            if(auto tag = dynamic_cast<html_tag*>(child.get())) tag->save_presentational_hints();

            child->apply_stylesheet(m_master_css);
            if(auto tag = dynamic_cast<html_tag*>(child.get())) tag->apply_presentational_hints();

            child->apply_stylesheet(m_styles);

            child->apply_stylesheet(m_user_css);

            child->compute_styles();

            if(parent_render && !child->unslotted())
            {
                auto child_render = child->create_render_item(parent_render);
                if(child_render)
                {
                    child_render = child_render->init();
                    parent_render->add_child(child_render);
                }
            }
        }
        fix_tables_layout();
    }

    void document::dump(dumper& cout)
    {
        if(m_root_render)
        {
            m_root_render->dump(cout);
        }
    }

    void document::add_text_children(const element::ptr& parent, const std::string& text)
    {
        if(text.empty()) return;
        auto el = make_element<el_text>(text, shared_from_this());
        el->use_pieces();
        parent->appendChild(el);
    }

    // internal elements let ::placeholder style the placeholder
    void document::add_field_text(const element::ptr& el)
    {
        auto ctl = dynamic_cast<el_control*>(el.get());
        if(!ctl) return;

        auto internal = [this](string_id tag, const std::vector<std::pair<string_id, std::string>>& hints) {
            auto ret = std::make_shared<html_tag>(shared_from_this());
            ret->set_tag_id(tag);
            for(const auto& hint : hints)
            {
                ret->add_presentational_hint(hint.first, hint.second);
            }
            // saved now: innerHTML resets styles before hints would be saved
            ret->save_presentational_hints();
            return ret;
        };

        const char* placeholder     = el->get_attr("placeholder");
        bool        has_placeholder = placeholder && *placeholder;

        if(ctl->is_select())
        {
            std::string label;
            int         index   = ctl->selected_index();
            auto        options = ctl->options();
            if(index >= 0 && index < (int) options.size())
            {
                auto it = options.begin();
                std::advance(it, index);
                label = el_control::option_label(*it);
            }
            auto box = internal(__tag_field_text_, {{_white_space_, "pre"}});
            add_text_children(box, label.empty() ? "\xC2\xA0" : label);
            el->appendChild(box);
            // rebuilt when a script changes the options: a styled select with appearance: none has no arrow, and
            // compute_styles, which hides it, does not run again for the select
            const bool no_arrow = el->css().get_appearance() == appearance_none;
            auto arrow = internal(__tag_select_arrow_, {{_display_, no_arrow ? "none" : "inline-block"},
                                                        {_width_, "0"},
                                                        {_height_, "0"},
                                                        {_border_left_, "4px solid transparent"},
                                                        {_border_right_, "4px solid transparent"},
                                                        {_border_top_, "5px solid #444"},
                                                        {_margin_left_, "6px"},
                                                        {_vertical_align_, "middle"}});
            el->appendChild(arrow);
            return;
        }

        if(ctl->multi_line())
        {
            // text content is the default value; text children become the internal box
            elements_list children(el->children().begin(), el->children().end());
            std::string   content;
            for(const auto& child : children)
            {
                std::string t;
                child->get_text(t);
                content += t;
                el->removeChild(child);
            }
            if(!ctl->value_dirty()) ctl->set_default_value(content);
            int rows = 2;
            if(const char* r = el->get_attr("rows"))
            {
                rows = std::max(1, atoi(r));
            }
            auto box = internal(__tag_field_text_, {{_display_, "block"},
                                                    {_white_space_, "pre-wrap"},
                                                    {_min_height_, std::to_string(rows) + "lh"}});
            if(!ctl->value().empty())
            {
                add_text_children(box, ctl->value());
            } else if(has_placeholder)
            {
                auto ph = internal(__tag_placeholder_, {});
                add_text_children(ph, placeholder);
                box->appendChild(ph);
            }
            el->appendChild(box);
            return;
        }

        std::string type      = ctl->type();
        if(ctl->is_range())
        {
            // two gaps split the free track length by the value
            double f     = ctl->range_fraction();
            auto   box   = internal(__tag_field_text_, {{_display_, "flex"}, {_align_items_, "center"}, {_width_, "100%"}, {_height_, "100%"}});
            auto   track = internal(__tag_slider_track_, {{_display_, "flex"},
                                                          {_flex_, "1 1 0"},
                                                          {_min_width_, "0"},
                                                          {_align_self_, "center"},
                                                          {_align_items_, "flex-start"},
                                                          {_box_sizing_, "border-box"}});
            auto   gap   = [&](double grow) {
                return internal(__tag_slider_gap_, {{_display_, "block"},
                                                    {_flex_grow_, std::to_string(grow)},
                                                    {_flex_shrink_, "1"},
                                                    {_flex_basis_, "0"},
                                                    {_min_width_, "0"}});
            };
            auto   thumb = internal(__tag_slider_thumb_, {{_display_, "block"}, {_box_sizing_, "border-box"}, {_flex_shrink_, "0"}});
            track->appendChild(gap(f));
            track->appendChild(thumb);
            track->appendChild(gap(1 - f));
            box->appendChild(track);
            el->appendChild(box);
            return;
        }
        if(type == "file")
        {
            bool multiple = el->get_attr("multiple") != nullptr;
            auto box      = internal(__tag_field_text_, {{_white_space_, "pre"}});
            auto button   = internal(__tag_field_text_, {{_display_, "inline-block"},
                                                         {_border_, "1px solid #767676"},
                                                         {_border_radius_, "2px"},
                                                         {_padding_, "1px 6px"},
                                                         {_background_color_, "#efefef"},
                                                         {_margin_right_, "4px"}});
            add_text_children(button, multiple ? "Выберите файлы"
                                               : "Выберите файл");
            box->appendChild(button);
            std::string label = ctl->value();
            if(label.empty())
            {
                label = multiple ? "Файлы не выбраны"
                                 : "Файл не выбран";
            }
            add_text_children(box, label);
            el->appendChild(box);
            return;
        }
        bool        is_button = is_one_of(type, "submit", "button", "reset");
        if(!ctl->is_text_field() && !is_button) return;
        std::string text;
        if(is_button)
        {
            text = el->get_attr("value", "");
            if(text.empty() && !el->get_attr("value")) text = type == "reset" ? "Reset" : (type == "submit" ? "Submit" : "");
        } else if(ctl->is_password())
        {
            for(unsigned char ch : ctl->value())
            {
                if((ch & 0xC0) != 0x80) text += "\xE2\x80\xA2";
            }
        } else
        {
            text = ctl->value();
        }

        auto box = internal(__tag_field_text_, {{_white_space_, "pre"}});
        if(!text.empty())
        {
            add_text_children(box, text);
        } else
        {
            // a no-break space keeps the line height
            auto ph = internal(__tag_placeholder_, {{_white_space_, "pre"}});
            add_text_children(ph, has_placeholder ? placeholder : "\xC2\xA0");
            box->appendChild(ph);
        }
        el->appendChild(box);
    }
} // namespace yurba::html
