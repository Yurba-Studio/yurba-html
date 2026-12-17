#include "html.h"
#include "stylesheet.h"
#include "css_parser.h"
#include "document.h"
#include "document_container.h"
#include "css_animation.h"
#include <set>
#include <unordered_set>

namespace yurba::html
{

    static bool eval_supports_declaration(const css_token_vector& tokens, document_container* container)
    {
        // exactly one declaration
        for(const auto& token : tokens)
        {
            if(token.ch == ';')
            {
                return false;
            }
        }
        style st;
        st.add(tokens, "", container);
        return !st.empty();
    }

    // false means invalid syntax, which is not the same as a false condition
    static bool parse_supports_condition(const css_token_vector& tokens, int& index, bool& result,
                                         document_container* container);

    static bool parse_supports_in_parens(const css_token& token, bool& result, document_container* container)
    {
        if(token.type == CV_FUNCTION)
        {
            // selector() takes one complex selector, not a list; other functions are false
            bool list = std::any_of(token.value.begin(), token.value.end(), [](const css_token& t) { return t.type == COMMA; });
            result    = lowcase(token.name()) == "selector" && !list && !parse_selector_list_unforgiving(token.value, no_quirks_mode).empty();
            return true;
        }
        if(token.type != ROUND_BLOCK)
        {
            return false;
        }

        int  index = 0;
        bool value = false;
        if(parse_supports_condition(token.value, index, value, container))
        {
            skip_whitespace(token.value, index);
            if(index == static_cast<int>(token.value.size()))
            {
                result = value;
                return true;
            }
        }
        // a declaration, or <general-enclosed>, which is false
        result = eval_supports_declaration(token.value, container);
        return true;
    }

    static bool parse_supports_condition(const css_token_vector& tokens, int& index, bool& result,
                                         document_container* container)
    {
        auto parse_operand = [&](bool& value) {
            skip_whitespace(tokens, index);
            if(!parse_supports_in_parens(at(tokens, index), value, container))
            {
                return false;
            }
            index++;
            return true;
        };
        auto next_ident = [&]() {
            skip_whitespace(tokens, index);
            return lowcase(at(tokens, index).ident());
        };

        if(next_ident() == "not")
        {
            index++;
            if(!parse_operand(result))
            {
                return false;
            }
            result = !result;
            return true;
        }

        if(!parse_operand(result))
        {
            return false;
        }

        std::string op = next_ident();
        if(op != "and" && op != "or")
        {
            return true;
        }
        // mixing and/or without parentheses is invalid
        while(next_ident() == op)
        {
            index++;
            bool operand = false;
            if(!parse_operand(operand))
            {
                return false;
            }
            result = op == "and" ? result && operand : result || operand;
        }
        return true;
    }

    static bool eval_supports_condition(const css_token_vector& tokens, document_container* container)
    {
        int  index  = 0;
        bool result = false;
        if(!parse_supports_condition(tokens, index, result, container))
        {
            return false;
        }
        skip_whitespace(tokens, index);
        return index == static_cast<int>(tokens.size()) && result;
    }

    bool supports_condition(const std::string& condition, document_container* container)
    {
        return eval_supports_condition(normalize(condition, f_componentize), container);
    }

    // inline/block-size become width/height; only horizontal writing mode is supported
    static void rename_size_features(css_token_vector& tokens)
    {
        for(auto& token : tokens)
        {
            if(token.type == IDENT)
            {
                std::string name   = lowcase(token.str());
                std::string prefix;
                if(name.starts_with("min-") || name.starts_with("max-"))
                {
                    prefix = name.substr(0, 4);
                    name   = name.substr(4);
                }
                if(name == "inline-size")
                {
                    token = css_token(IDENT, prefix + "width");
                } else if(name == "block-size")
                {
                    token = css_token(IDENT, prefix + "height");
                }
            }
            if(!token.value.empty()) rename_size_features(token.value.vec());
        }
    }

    static bool has_style_query(const css_token_vector& tokens)
    {
        for(const auto& token : tokens)
        {
            if((token.type == FUNCTION || token.type == CV_FUNCTION) && lowcase(token.str()) == "style")
            {
                return true;
            }
            if(has_style_query(token.value))
            {
                return true;
            }
        }
        return false;
    }

    // false when there's no condition, which makes the rule invalid
    static bool parse_container_query(const css_token_vector& prelude, const std::shared_ptr<document>& doc,
                                      container_query& query)
    {
        css_token_vector tokens = prelude;
        auto             skip_whitespace_front = [&tokens]() {
            while(!tokens.empty() && tokens.front().type == WHITESPACE)
            {
                tokens.erase(tokens.begin());
            }
        };
        skip_whitespace_front();
        if(!tokens.empty() && tokens.front().type == IDENT)
        {
            std::string keyword = lowcase(tokens.front().str());
            if(keyword != "not" && keyword != "and" && keyword != "or")
            {
                query.names.push_back(tokens.front().str());
                tokens.erase(tokens.begin());
                skip_whitespace_front();
            }
        }
        while(!tokens.empty() && tokens.back().type == WHITESPACE)
        {
            tokens.pop_back();
        }
        if(tokens.empty())
        {
            return false;
        }
        if(has_style_query(tokens))
        {
            query.condition = parse_media_query_list(std::string("not all"), doc);
            return true;
        }
        rename_size_features(tokens);
        query.condition = parse_media_query_list(tokens, doc);
        return true;
    }

    template <class Input>
    void css::parse_css_stylesheet(const Input& input, const std::string& baseurl, const std::shared_ptr<document>& doc,
                                   const media_query_list_list::ptr& media, bool top_level)
    {
        // raw rules are freed at the end: scratch heap, away from the rules and selectors made from them
        raw_rule::vector rules;
        {
            scratch_scope scratch;
            rules = css_parser::parse_stylesheet(input, top_level);
        }
        parse_css_rules(rules, baseurl, doc, media, top_level);
    }

    // @import chain being parsed and sheets already imported by the current top-level sheet
    namespace
    {
        struct import_state
        {
            std::vector<std::string>        chain;
            std::unordered_set<std::string> done;
        };
    } // namespace
    static thread_local import_state t_imports;
    static const size_t               max_import_depth = 16;

    // the tokens of the rule's block, which is used up
    static css_token_vector take_block_tokens(raw_rule& rule)
    {
        css_token_vector tokens = std::move(rule.block.value);
        return tokens;
    }

    void css::preparse_rules(raw_rule::vector& rules, const std::string& baseurl, document_mode mode, int depth)
    {
        for(auto& rule : rules)
        {
            if(rule->type == raw_rule::qualified)
            {
                auto pre       = std::make_shared<raw_rule::preparsed_style>();
                pre->selectors = parse_selector_list(rule->prelude, strict_mode, mode);
                pre->mode      = mode;
                if(!pre->selectors.empty())
                {
                    raw_rule::vector nested;
                    pre->source = style::split_packed(std::move(rule->block.value), &nested);
                    pre->split  = true;
                    if(!nested.empty()) rule->nested = std::make_shared<raw_rule::vector>(std::move(nested));
                }
                rule->pre_style = std::move(pre);
                continue;
            }
            if(depth >= 32 || rule->block.type != CURLY_BLOCK) continue;
            std::string name = lowcase(rule->name);
            if(name == "media" || name == "supports" || name == "container" || name == "layer")
            {
                // raw rules are freed once the sheet is added: scratch heap, as at the top level (start_preparse)
                std::shared_ptr<raw_rule::vector> block;
                {
                    scratch_scope scratch;
                    block = std::make_shared<raw_rule::vector>(
                        css_parser::parse_stylesheet(take_block_tokens(*rule), false));
                }
                preparse_rules(*block, baseurl, mode, depth + 1);
                rule->pre_block = std::move(block);
            }
        }
    }

    // pre_block was parsed on the style sheet's thread
    void css::parse_block_rules(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
                                const media_query_list_list::ptr& media)
    {
        if(rule->pre_block)
        {
            parse_css_rules(*rule->pre_block, baseurl, doc, media, false);
            return;
        }
        // as parse_style_rule takes a style rule's block, this takes the block of the rules
        raw_rule::vector rules;
        {
            scratch_scope scratch;
            rules = css_parser::parse_stylesheet(take_block_tokens(*rule), false);
        }
        parse_css_rules(rules, baseurl, doc, media, false);
    }

    void css::parse_css_rules(const raw_rule::vector& rules, const std::string& baseurl, const std::shared_ptr<document>& doc,
                              const media_query_list_list::ptr& media, bool top_level)
    {
        // a new top-level sheet, not an import
        if(top_level && t_imports.chain.empty() && !t_imports.done.empty())
        {
            t_imports.done.clear();
        }
        if(doc && media)
        {
            doc->add_media_list(media);
        }
        bool import_allowed = top_level;

        for(const auto& rule : rules)
        {
            if(rule->type == raw_rule::qualified)
            {
                if(!m_scope_root.empty() && !rule->pre_style)
                {
                    std::string sel    = scoped_selectors(rule->prelude);
                    auto        parsed = css_parser::parse_stylesheet(sel + " {}", false);
                    if(sel.empty() || parsed.empty() || parsed[0]->type != raw_rule::qualified) continue;
                    auto scoped     = std::make_shared<raw_rule>(raw_rule::qualified);
                    scoped->prelude = std::move(parsed[0]->prelude);
                    scoped->block   = rule->block;
                    parse_style_rule(scoped, baseurl, doc, media);
                    import_allowed = false;
                    continue;
                }
                if(parse_style_rule(rule, baseurl, doc, media))
                {
                    import_allowed = false;
                }
                continue;
            }

            std::string at_name = lowcase(rule->name);
            if(at_name == "scope")
            {
                import_allowed = false;
                if(rule->block.type != CURLY_BLOCK) continue;
                std::string start, end;
                bool        to = false, bad = false;
                for(const auto& tok : rule->prelude)
                {
                    if(tok.type == WHITESPACE) continue;
                    if(tok.type == IDENT && lowcase(tok.name()) == "to" && !to) to = true;
                    else if(tok.type == ROUND_BLOCK) (to ? end : start) = trim(get_repr(tok.value));
                    else bad = true;
                }
                // without a start the root is the <style>'s parent, unknown here, so drop the rules
                if(bad || start.empty() || (to && end.empty())) continue;
                std::string outer_root = m_scope_root, outer_limit = m_scope_limit;
                // in a nested @scope, :scope in the start is the outer root
                std::string start_sel = start;
                if(!outer_root.empty())
                {
                    std::string replaced;
                    for(size_t i = 0; i < start.size();)
                    {
                        if(start.compare(i, 6, ":scope") == 0) { replaced += outer_root; i += 6; }
                        else if(start[i] == '&') { replaced += outer_root; i++; }
                        else replaced += start[i++];
                    }
                    start_sel = replaced == start ? outer_root + " " + start : replaced;
                }
                m_scope_root  = ":where(" + start_sel + ")";
                std::string end_sel;
                for(size_t i = 0; i < end.size();)
                {
                    if(end.compare(i, 6, ":scope") == 0) { end_sel += m_scope_root; i += 6; }
                    else if(end[i] == '&') { end_sel += m_scope_root; i++; }
                    else end_sel += end[i++];
                }
                m_scope_limit = end.empty() ? std::string() : end_sel != end ? ":where(" + end_sel + ")" : m_scope_root + " :where(" + end + ")";
                parse_css_stylesheet(rule->block.value, baseurl, doc, media, false);
                m_scope_root  = outer_root;
                m_scope_limit = outer_limit;
                continue;
            }
            if(at_name == "-webkit-keyframes" || at_name == "-moz-keyframes" || at_name == "-o-keyframes")
            {
                at_name = "keyframes";
            }
            if(at_name == "property")
            {
                if(rule->block.type == CURLY_BLOCK && doc)
                {
                    css_token_vector prelude = rule->prelude;
                    remove_whitespace(prelude);
                    registered_property prop;
                    if(prelude.size() == 1 && prelude[0].type == IDENT && prelude[0].name().starts_with("--") &&
                       parse_property_rule(rule->block.value, prop, doc->container()))
                    {
                        doc->register_property(_id(prelude[0].name()), prop, true);
                    }
                }
                import_allowed = false;
                continue;
            }
            switch(_id(at_name))
            {
            case _charset_:
                break;

            case _import_:
                if(import_allowed)
                {
                    parse_import_rule(rule, baseurl, doc, media);
                } else
                {
                    css_parse_error("incorrect placement of @import rule");
                }
                break;

            case _media_:
                {
                    if(rule->block.type != CURLY_BLOCK)
                    {
                        break;
                    }
                    auto new_media = media;
                    auto mq_list   = parse_media_query_list(rule->prelude, doc);
                    if(!mq_list.empty())
                    {
                        new_media = std::make_shared<media_query_list_list>(media ? *media : media_query_list_list());
                        new_media->add(mq_list);
                    }
                    std::string outer_media = m_media_text;
                    std::string media_text  = trim(get_repr(rule->prelude));
                    if(!media_text.empty())
                    {
                        m_media_text = outer_media.empty() ? media_text : outer_media + " and " + media_text;
                    }
                    parse_block_rules(rule, baseurl, doc, new_media);
                    m_media_text   = outer_media;
                    import_allowed = false;
                    break;
                }

            case _supports_:
                {
                    if(rule->block.type != CURLY_BLOCK)
                    {
                        break;
                    }
                    auto condition = normalize(rule->prelude, f_componentize);
                    if(eval_supports_condition(condition, doc->container()))
                    {
                        parse_block_rules(rule, baseurl, doc, media);
                    }
                    import_allowed = false;
                    break;
                }

            case _container_:
                {
                    container_query query;
                    if(rule->block.type != CURLY_BLOCK || !parse_container_query(rule->prelude, doc, query))
                    {
                        break;
                    }
                    if(doc)
                    {
                        doc->use_container_queries();
                    }
                    auto outer = m_containers_ctx;
                    auto ctx   = std::make_shared<std::vector<container_query>>(
                        outer ? *outer : std::vector<container_query>());
                    ctx->push_back(query);
                    m_containers_ctx = ctx;
                    parse_block_rules(rule, baseurl, doc, media);
                    m_containers_ctx = outer;
                    import_allowed   = false;
                    break;
                }

            case _layer_:
                {
                    std::vector<std::string> names;
                    std::string              name;
                    for(const auto& token : rule->prelude)
                    {
                        if(token.type == IDENT)
                        {
                            name += token.str();
                        } else if(token.ch == '.')
                        {
                            name += '.';
                        } else if(token.ch == ',')
                        {
                            names.push_back(name);
                            name.clear();
                        }
                    }
                    if(!name.empty())
                    {
                        names.push_back(name);
                    }

                    if(rule->block.type == CURLY_BLOCK)
                    {
                        std::string full = qualify_layer(names.empty() ? "#" + std::to_string(++m_anonymous_layers) : names[0]);
                        declare_layer(full);
                        std::string outer = m_layer;
                        m_layer           = full;
                        parse_block_rules(rule, baseurl, doc, media);
                        m_layer = outer;
                        import_allowed = false;
                    } else
                    {
                        for(const auto& layer_name : names)
                        {
                            declare_layer(qualify_layer(layer_name));
                        }
                    }
                    // a layer statement doesn't block a later @import
                    break;
                }

            // enclosing @media is ignored; the font loads only when used
            case _font_face_:
                if(rule->block.type == CURLY_BLOCK && doc)
                {
                    parse_font_face_rule(rule, baseurl, doc);
                }
                import_allowed = false;
                break;

            // enclosing @media is ignored
            case _keyframes_:
                if(rule->block.type == CURLY_BLOCK && doc)
                {
                    css_token_vector prelude = rule->prelude;
                    remove_whitespace(prelude);
                    if(prelude.size() == 1 && (prelude[0].type == IDENT || prelude[0].type == STRING))
                    {
                        std::string name = prelude[0].type == STRING ? prelude[0].str() : prelude[0].name();
                        auto        kf   = parse_keyframes(rule->block.value, baseurl, doc->container());
                        if(kf) doc->add_keyframes(name, kf);
                    }
                }
                import_allowed = false;
                break;

            default:
                css_parse_error("unrecognized rule @" + rule->name);
            }
        }
    }

    template void css::parse_css_stylesheet<std::string>(const std::string&, const std::string&, const std::shared_ptr<document>&,
                                                        const media_query_list_list::ptr&, bool);
    template void css::parse_css_stylesheet<css_token_vector>(const css_token_vector&, const std::string&,
                                                             const std::shared_ptr<document>&,
                                                             const media_query_list_list::ptr&, bool);

    // TODO: layer and supports() in @import
    void css::parse_import_rule(const raw_rule::ptr& rule, const std::string& baseurl,
                                const std::shared_ptr<document>& doc, const media_query_list_list::ptr& media)
    {
        auto tokens = rule->prelude;
        int  index  = 0;
        skip_whitespace(tokens, index);
        auto        tok = at(tokens, index);
        std::string url;
        auto        parse_string = [](const css_token& tok, std::string& str) {
            if(tok.type != STRING)
            {
                return false;
            }
            str = tok.str();
            return true;
        };
        bool ok = parse_url(tok, url) || parse_string(tok, url);
        if(!ok)
        {
            css_parse_error("invalid @import rule");
            return;
        }
        if(t_imports.chain.size() >= max_import_depth)
        {
            css_parse_error("@import nested too deep");
            return;
        }
        document_container* container = doc->container();
        std::string         css_text;
        std::string         css_baseurl = baseurl;
        container->import_css(css_text, url, css_baseurl);
        decode_stylesheet(css_text);
        if(css_text.empty())
        {
            return;
        }
        // keyed by final URL; a self-import gets the importer's URL
        const std::string& key = css_baseurl.empty() ? url : css_baseurl;
        if(key == baseurl || std::ranges::contains(t_imports.chain, key))
        {
            css_parse_error("@import cycle: " + key);
            return;
        }
        if(!t_imports.done.insert(key).second)
        {
            return;
        }

        auto new_media = media;
        tokens         = slice(tokens, index + 1);
        auto mq_list   = parse_media_query_list(tokens, doc);
        if(!mq_list.empty())
        {
            new_media = std::make_shared<media_query_list_list>(media ? *media : media_query_list_list());
            new_media->add(mq_list);
        }

        struct chain_guard
        {
            chain_guard(const std::string& url) { t_imports.chain.push_back(url); }
            ~chain_guard() { t_imports.chain.pop_back(); }
        } guard(key);
        parse_css_stylesheet(css_text, css_baseurl, doc, new_media, true);
    }

    static std::string parse_font_name(const css_token_vector& tokens)
    {
        std::string name;
        for(const auto& tok : tokens)
        {
            if(tok.type == WHITESPACE) continue;
            if(tok.type == STRING) return tok.str();
            if(tok.type != IDENT) return "";
            if(!name.empty()) name += ' ';
            name += tok.name();
        }
        return name;
    }

    // the tokenizer splits U+0400-045F into several tokens, so parse the text
    static void parse_unicode_range(const css_token_vector& tokens, std::vector<std::pair<uint32_t, uint32_t>>& ranges)
    {
        string_vector items;
        split_string(get_repr(tokens), items, ",");
        for(auto item : items)
        {
            trim(item);
            if(item.size() < 3 || (item[0] != 'u' && item[0] != 'U') || item[1] != '+') continue;
            item = item.substr(2);
            std::string first = item, last;
            auto        dash  = item.find('-');
            if(dash != std::string::npos)
            {
                first = item.substr(0, dash);
                last  = item.substr(dash + 1);
            } else if(item.contains('?'))
            {
                // U+4?? means U+400-4FF.
                first = item;
                last  = item;
                std::replace(first.begin(), first.end(), '?', '0');
                std::replace(last.begin(), last.end(), '?', 'F');
            } else
            {
                last = first;
            }
            char*         end = nullptr;
            unsigned long lo  = strtoul(first.c_str(), &end, 16);
            if(first.empty() || *end) continue;
            unsigned long hi = strtoul(last.c_str(), &end, 16);
            if(last.empty() || *end || hi < lo) continue;
            ranges.emplace_back(static_cast<uint32_t>(lo), static_cast<uint32_t>(std::min(hi, 0x10FFFFul)));
        }
    }

    void css::parse_font_face_rule(const raw_rule::ptr& rule, const std::string& baseurl,
                                   const std::shared_ptr<document>& doc)
    {
        raw_declaration::vector decls;
        raw_rule::vector        rules;
        css_parser(rule->block.value).consume_style_block_contents(decls, rules);

        font_face face;
        face.baseurl = baseurl;
        face.sheet   = m_parsing_sheet;
        for(const auto& decl : decls)
        {
            std::string      name = lowcase(decl.name);
            css_token_vector value = decl.value;
            remove_whitespace(value);
            if(value.empty()) continue;

            if(name == "font-family")
            {
                face.family = parse_font_name(value);
            } else if(name == "src")
            {
                font_face_source source;
                bool             valid = false;
                auto             flush = [&]() {
                    if(valid) face.src.push_back(source);
                    source = font_face_source();
                    valid  = false;
                };
                for(const auto& tok : value)
                {
                    if(tok.type == COMMA)
                    {
                        flush();
                        continue;
                    }
                    std::string url;
                    if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "local")
                    {
                        source.url   = parse_font_name(tok.value);
                        source.local = true;
                        valid        = !source.url.empty();
                    } else if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "format")
                    {
                        for(const auto& arg : tok.value)
                        {
                            if(arg.type == STRING || arg.type == IDENT)
                            {
                                source.format = lowcase(arg.type == STRING ? arg.str() : arg.name());
                                break;
                            }
                        }
                    } else if(parse_url(tok, url))
                    {
                        source.url = url;
                        valid      = !url.empty();
                    }
                }
                flush();
            } else if(name == "font-weight")
            {
                std::vector<int> weights;
                for(const auto& tok : value)
                {
                    if(tok.type == NUMBER) weights.push_back(static_cast<int>(std::max(1.f, std::min(tok.n.number, 1000.f))));
                    else if(tok.ident() == "normal") weights.push_back(400);
                    else if(tok.ident() == "bold") weights.push_back(700);
                    else if(tok.ident() == "auto")
                    {
                        weights = {1, 1000};
                        break;
                    }
                }
                if(!weights.empty())
                {
                    face.weight_min = std::min(weights.front(), weights.back());
                    face.weight_max = std::max(weights.front(), weights.back());
                }
            } else if(name == "font-style")
            {
                std::string style = value[0].ident();
                face.style        = (style == "italic" || style == "oblique") ? font_style_italic : font_style_normal;
            } else if(name == "unicode-range")
            {
                parse_unicode_range(value, face.unicode_range);
            }
        }
        if(!face.family.empty() && !face.src.empty())
        {
            doc->add_font_face(std::move(face));
        }
    }

    int css::declare_layer(const std::string& name)
    {
        // outer layers first: a, then a.b
        for(size_t dot = name.find('.'); dot != std::string::npos; dot = name.find('.', dot + 1))
        {
            declare_layer(name.substr(0, dot));
        }
        auto& info = m_layers[name];
        if(!info.id) info.id = ++m_layer_keys;
        info.decl.try_emplace(m_parsing_sheet, ++m_layer_seq);
        return info.id;
    }

    int css::layer_order(const std::string& name) const
    {
        auto it = m_layers.find(name);
        return it == m_layers.end() ? 0 : it->second.order();
    }

    int css::layer_id(const std::string& name) const
    {
        auto it = m_layers.find(name);
        return it == m_layers.end() ? 0 : it->second.id;
    }

    // a layer ranks after its sublayers; rank 0 is reserved for presentational hints
    void css::rank_layers()
    {
        std::vector<std::pair<std::vector<std::string>, int>> list;
        for(const auto& [name, info] : m_layers)
        {
            std::vector<std::string> parts;
            size_t                   start = 0;
            for(size_t dot = name.find('.'); dot != std::string::npos; dot = name.find('.', start))
            {
                parts.push_back(name.substr(start, dot - start));
                start = dot + 1;
            }
            parts.push_back(name.substr(start));
            list.emplace_back(std::move(parts), info.id);
        }
        auto prefix_order = [this](const std::vector<std::string>& parts, size_t count) {
            std::string name;
            for(size_t i = 0; i < count; i++)
            {
                if(i) name += '.';
                name += parts[i];
            }
            return layer_order(name);
        };
        std::sort(list.begin(), list.end(), [&](const auto& a, const auto& b) {
            const auto& x = a.first;
            const auto& y = b.first;
            for(size_t i = 0;; i++)
            {
                if(i == x.size() || i == y.size()) return x.size() > y.size();
                if(x[i] != y[i]) return prefix_order(x, i + 1) < prefix_order(y, i + 1);
            }
        });
        std::map<int, int> rank;
        for(size_t i = 0; i < list.size(); i++) rank[list[i].second] = static_cast<int>(i) + 1;
        for(const auto& [id, r] : m_layer_rank)
        {
            auto it = rank.find(id);
            if(it != rank.end() && it->second != r) m_layers_changed = true;
        }
        m_layer_rank = std::move(rank);
        for(const auto& sel : m_selectors)
        {
            if(!sel->decls()) continue;
            int layer = cascade_unlayered;
            if(sel->m_layer)
            {
                auto it = m_layer_rank.find(sel->m_layer);
                if(it != m_layer_rank.end()) layer = it->second;
            }
            int order = cascade_order(m_origin, layer);
            if(sel->decls()->rank() != order) sel->decls()->restamp(order);
        }
    }

    std::string css::qualify_layer(const std::string& name) const
    {
        return m_layer.empty() ? name : m_layer + "." + name;
    }

    int css::current_layer_index() const
    {
        if(m_layer.empty()) return cascade_unlayered;
        // the id until rank_layers runs after parsing
        int  id = layer_id(m_layer);
        auto it = m_layer_rank.find(id);
        return it != m_layer_rank.end() ? it->second : id;
    }

    bool css::parse_style_rule(const raw_rule::ptr& rule, const std::string& baseurl,
                               const std::shared_ptr<document>& doc, const media_query_list_list::ptr& media)
    {
        const auto& pre  = rule->pre_style;
        auto        list = pre && pre->mode == doc->mode() ? std::move(pre->selectors)
                                                           : parse_selector_list(rule->prelude, strict_mode, doc->mode());
        if(list.empty())
        {
            // outside nesting, & means :root
            std::string text = get_repr(rule->prelude);
            if(text.contains('&'))
            {
                std::string scoped;
                for(char c : text)
                {
                    if(c == '&') scoped += ":root";
                    else scoped += c;
                }
                auto parsed = css_parser::parse_stylesheet(scoped + " {}", false);
                if(!parsed.empty() && parsed[0]->type == raw_rule::qualified)
                {
                    list = parse_selector_list(parsed[0]->prelude, strict_mode, doc->mode());
                    if(!list.empty()) rule->prelude = std::move(parsed[0]->prelude);
                }
            }
        }
        if(list.empty())
        {
            css_parse_error("invalid selector");
            return false;
        }

        int  rank          = cascade_order(m_origin, current_layer_index());
        auto info          = std::make_shared<css_rule_info>();
        rule_source* source = &info->source;
        source->url_text   = shared_text(m_url_shared, baseurl);
        if(!m_media_text.empty()) source->media_text = shared_text(m_media_shared, m_media_text);
        source->origin     = m_origin;
        std::string decls;
        if(pre && pre->split)
        {
            decls = std::move(pre->source);
        } else
        {
            raw_rule::vector nested;
            decls = style::split_packed(std::move(rule->block.value), &nested);
            if(!nested.empty()) rule->nested = std::make_shared<raw_rule::vector>(std::move(nested));
        }
        {
            std::string selector = get_repr(rule->prelude);
            trim(selector);
            source->packed.reserve(selector.size() + 1 + decls.size());
            source->packed += selector;
            source->packed += '\0';
            source->packed += decls;
        }

        // parsed when the rule first matches
        info->media      = media;
        info->containers = m_containers_ctx;
        info->decls.init(source, doc->container(), rank);
        for(const auto& sel : list)
        {
            sel->m_rule        = info;
            sel->m_layer       = m_layer.empty() ? 0 : layer_id(m_layer);
            sel->calc_specificity();
            add_selector(sel);
        }
        if(rule->nested) parse_nested_rules(rule->prelude, *rule->nested, baseurl, doc, media);
        return true;
    }

    // & is :is(<parent>); a nested at-rule wraps the parent rule around its block
    void css::parse_nested_rules(const css_token_vector& parent, const raw_rule::vector& nested, const std::string& baseurl,
                                 const std::shared_ptr<document>& doc, const media_query_list_list::ptr& media)
    {
        const std::string p  = trim(get_repr(parent));
        const std::string is = ":is(" + p + ")";
        for(const auto& r : nested)
        {
            if(r->type == raw_rule::qualified)
            {
                std::string sel;
                for(const auto& item : parse_comma_separated_list(r->prelude))
                {
                    std::string s = trim(get_repr(item));
                    if(s.empty()) continue;
                    std::string out;
                    if(s.contains('&'))
                    {
                        for(char c : s)
                        {
                            if(c == '&') out += is;
                            else out += c;
                        }
                    } else
                    {
                        out = is + " " + s;
                    }
                    if(!sel.empty()) sel += ", ";
                    sel += out;
                }
                if(sel.empty()) continue;
                auto parsed = css_parser::parse_stylesheet(sel + " {}", false);
                if(parsed.empty() || parsed[0]->type != raw_rule::qualified) continue;
                auto rule     = std::make_shared<raw_rule>(raw_rule::qualified);
                rule->prelude = std::move(parsed[0]->prelude);
                rule->block   = r->block;
                parse_style_rule(rule, baseurl, doc, media);
            } else
            {
                std::string name = lowcase(r->name);
                if(name != "media" && name != "supports" && name != "container" && name != "layer") continue;
                if(r->block.type != CURLY_BLOCK) continue;
                auto inner     = std::make_shared<raw_rule>(raw_rule::qualified);
                inner->prelude = parent;
                inner->block   = r->block;
                auto at        = std::make_shared<raw_rule>(raw_rule::at, r->name);
                at->prelude    = r->prelude;
                at->block      = r->block;
                at->pre_block  = std::make_shared<raw_rule::vector>(raw_rule::vector{inner});
                parse_css_rules({at}, baseurl, doc, media, false);
            }
        }
    }

    // elements matching the limits, and their descendants, are out of scope
    std::string css::scoped_selectors(const css_token_vector& prelude) const
    {
        std::string out;
        for(const auto& item : parse_comma_separated_list(prelude))
        {
            std::string s = trim(get_repr(item));
            if(s.empty()) continue;
            std::string sel;
            bool        rooted = false;
            for(size_t i = 0; i < s.size();)
            {
                if(s.compare(i, 6, ":scope") == 0 && (i + 6 >= s.size() || !(isalnum((unsigned char) s[i + 6]) || s[i + 6] == '-')))
                {
                    sel += m_scope_root;
                    i += 6;
                    rooted = true;
                } else if(s[i] == '&')
                {
                    sel += m_scope_root;
                    i++;
                    rooted = true;
                } else
                {
                    sel += s[i++];
                }
            }
            if(!rooted) sel = m_scope_root + " " + sel;
            // the subject must be the root or inside it; :scope + .a is not
            std::string conditions = rooted ? ":where(" + m_scope_root + ", " + m_scope_root + " *)" : std::string();
            if(!m_scope_limit.empty()) conditions += ":not(" + m_scope_limit + ", " + m_scope_limit + " *)";
            if(!conditions.empty())
            {
                // before a pseudo-element, so it applies to the element
                std::string not_limit = conditions;
                size_t      pseudo    = sel.rfind("::");
                if(pseudo != std::string::npos && sel.find_first_of(" >+~)", pseudo) == std::string::npos)
                    sel.insert(pseudo, not_limit);
                else sel += not_limit;
            }
            if(!out.empty()) out += ", ";
            out += sel;
        }
        return out;
    }

    void css::remove_sheet(int sheet, css_selector::vector& removed)
    {
        bool layers = false;
        for(auto it = m_layers.begin(); it != m_layers.end();)
        {
            if(it->second.decl.erase(sheet))
            {
                layers = true;
                if(it->second.decl.empty())
                {
                    it = m_layers.erase(it);
                    continue;
                }
            }
            ++it;
        }
        if(layers) rank_layers();
        size_t kept_sorted = m_sorted;
        for(size_t i = 0; i < m_sorted && i < m_selectors.size(); i++)
        {
            if(m_selectors[i]->m_sheet == sheet) kept_sorted--;
        }
        auto end = std::stable_partition(m_selectors.begin(), m_selectors.end(), [sheet](const css_selector::ptr& s) { return s->m_sheet != sheet; });
        if(end == m_selectors.end()) return;
        size_t first_removed = removed.size();
        removed.insert(removed.end(), end, m_selectors.end());
        m_selectors.erase(end, m_selectors.end());
        // the others keep their order, so the index only drops the sheet's entries instead of a full rebuild; the name
        // sets keep them, which only over-invalidates
        if(layers) m_index.valid = false;
        if(m_index.valid)
        {
            std::unordered_set<const css_selector*> gone;
            std::set<int>                           scopes;
            bool                                    cross = false;
            for(size_t i = first_removed; i < removed.size(); i++)
            {
                if(!removed[i]->m_indexed) continue;
                gone.insert(removed[i].get());
                if(removed[i]->m_cross_scope) cross = true;
                else scopes.insert(removed[i]->m_scope);
                removed[i]->m_indexed = false;
            }
            auto drop = [&](selector_list& list) {
                std::erase_if(list, [&](const css_selector* s) { return gone.contains(s); });
            };
            auto drop_map = [&](id_map<selector_list>& map) {
                map.erase_if([&](id_map<selector_list>::value_type& entry) {
                    drop(entry.second);
                    return entry.second.empty();
                });
            };
            if(cross)
            {
                drop(m_index.slotted);
                drop(m_index.part);
            }
            for(int scope : scopes)
            {
                auto it = m_index.scopes.find(scope);
                if(it == m_index.scopes.end()) continue;
                auto& b = it->second;
                drop_map(b.by_id);
                drop_map(b.by_class);
                drop_map(b.by_tag);
                drop_map(b.by_attr);
                drop(b.root);
                drop(b.host);
                drop(b.other);
                if(b.by_id.empty() && b.by_class.empty() && b.by_tag.empty() && b.by_attr.empty() && b.root.empty() &&
                   b.host.empty() && b.other.empty())
                {
                    m_index.scopes.erase(it);
                }
            }
        }
        for(size_t i = 0; i < m_selectors.size(); i++) m_selectors[i]->m_pos = static_cast<int>(i);
        m_sorted  = kept_sorted;
        m_version = m_removal_version = next_version();
    }

    void css::add_copies(const css_selector::vector& originals, int scope, int sheet, css_selector::vector& added)
    {
        for(const auto& original : originals)
        {
            auto copy             = std::make_shared<css_selector>(*original);
            copy->m_scope         = scope;
            copy->m_sheet         = sheet;
            copy->m_cross_scope   = false;
            copy->m_share_scanned = false;
            add_selector(copy);
            added.push_back(copy);
        }
    }

    bool css::clone_selectors(const css_selector::vector& from, document_container* container, css_selector::vector& out)
    {
        std::unordered_map<const css_rule_info*, std::shared_ptr<const css_rule_info>> infos;
        std::unordered_map<const media_query_list_list*, media_query_list_list::ptr>   medias;
        out.reserve(out.size() + from.size());
        for(const auto& sel : from)
        {
            auto copy = std::make_shared<css_selector>(*sel);
            if(sel->m_rule)
            {
                auto& info = infos[sel->m_rule.get()];
                if(!info)
                {
                    const css_rule_info& from_rule = *sel->m_rule;
                    auto                 fresh     = std::make_shared<css_rule_info>();
                    fresh->containers              = from_rule.containers;
                    if(from_rule.media)
                    {
                        // which queries match is the document's own (m_is_used)
                        auto& media = medias[from_rule.media.get()];
                        if(!media) media = std::make_shared<media_query_list_list>(*from_rule.media);
                        fresh->media = media;
                    }
                    fresh->source = from_rule.source;
                    fresh->decls.init(&fresh->source, container, from_rule.decls.rank());
                    info = std::move(fresh);
                }
                copy->m_rule = info;
            }
            copy->m_share_scanned = false;
            // once for a cached sheet, whose copies share them (a ::slotted() or ::part() selector has none; indexing
            // drops them)
            note_ancestor_names(copy.get());
            out.push_back(std::move(copy));
        }
        return true;
    }

    void css::replace_rule_selectors(const rule_source* src, int sheet, const css_selector::vector& fresh, css_selector::vector& removed)
    {
        auto of_rule = [src, sheet](const css_selector::ptr& s) { return s->source_ptr() == src && s->m_sheet == sheet; };
        int order = -1;
        for(const auto& sel : m_selectors)
        {
            if(of_rule(sel) && (order < 0 || sel->m_order < order)) order = sel->m_order;
        }
        auto end = std::stable_partition(m_selectors.begin(), m_selectors.end(), [&](const css_selector::ptr& s) { return !of_rule(s); });
        removed.insert(removed.end(), end, m_selectors.end());
        m_selectors.erase(end, m_selectors.end());
        m_version = m_removal_version = next_version();
        for(const auto& sel : fresh)
        {
            add_selector(sel);
            if(order >= 0) sel->m_order = order;
        }
        // the rule keeps its old place: full sort and index
        m_sorted      = 0;
        m_index.valid = false;
        sort_selectors();
    }

    void css::renumber(const std::vector<std::vector<css_selector*>>& blocks)
    {
        for(const auto& block : blocks)
        {
            for(css_selector* sel : block) sel->m_order = m_next_order++;
        }
        m_sorted      = 0;
        m_index.valid = false;
        m_version     = next_version();
    }

    void css::place_after(int after, const css_selector::vector& fresh)
    {
        if(fresh.empty()) return;
        std::unordered_set<const css_selector*> mine;
        for(const auto& sel : fresh) mine.insert(sel.get());
        const bool later = std::ranges::any_of(m_selectors, [&](const css_selector::ptr& s) { return !mine.contains(s.get()) && s->m_order > after; });
        if(!later) return;
        std::vector<css_selector*> moved;
        for(const auto& sel : fresh) moved.push_back(sel.get());
        std::stable_sort(moved.begin(), moved.end(), [](const css_selector* a, const css_selector* b) { return a->m_order < b->m_order; });
        const int k = static_cast<int>(moved.size());
        int top = after + k;
        // the others keep their relative order, so the sorted part of m_selectors stays sorted
        for(const auto& sel : m_selectors)
        {
            if(mine.contains(sel.get()) || sel->m_order <= after) continue;
            sel->m_order += k;
            top = std::max(top, sel->m_order);
        }
        bool in_sorted = false;
        for(int i = 0; i < k; i++)
        {
            moved[i]->m_order = after + 1 + i;
            if(static_cast<size_t>(moved[i]->m_pos) < m_sorted) in_sorted = true;
        }
        if(in_sorted) m_sorted = 0;
        m_next_order = std::max(m_next_order, top + 1);
        m_version    = next_version();
    }

    void css::sort_selectors()
    {
        auto less = [](const css_selector::ptr& v1, const css_selector::ptr& v2) { return (*v1) < (*v2); };
        if(!m_layers.empty() || !m_layer_rank.empty())
        {
            // layer ranks can move selectors already in place
            rank_layers();
            m_sorted      = 0;
            m_index.valid = false;
        }
        if(m_sorted < m_selectors.size())
        {
            auto mid = m_selectors.begin() + static_cast<std::ptrdiff_t>(m_sorted);
            std::sort(mid, m_selectors.end(), less);
            std::inplace_merge(m_selectors.begin(), mid, m_selectors.end(), less);
            m_sorted = m_selectors.size();
        }
        // the merge keeps the indexed selectors' relative order, so their lists stay ascending
        for(size_t i = 0; i < m_selectors.size(); i++) m_selectors[i]->m_pos = static_cast<int>(i);
        m_version = next_version();
    }

    namespace
    {
        struct index_key
        {
            selector_key_kind kind = key_other;
            string_id         name = empty_id;
        };

        index_key compound_key(const css_element_selector& compound, int depth = 0)
        {
            for(const auto& attr : compound.m_attrs)
            {
                if(attr.type == select_id) return {key_id, attr.name};
            }
            for(const auto& attr : compound.m_attrs)
            {
                if(attr.type == select_class) return {key_class, attr.name};
            }
            if(compound.m_tag != star_id) return {key_tag, compound.m_tag};
            index_key best;
            for(const auto& attr : compound.m_attrs)
            {
                index_key key;
                if(attr.type == select_attr)
                {
                    key = {key_attr, attr.name};
                } else if(attr.type == select_pseudo_class)
                {
                    if(attr.name == _root_) key.kind = key_root;
                    else if(attr.name == _host_ || attr.name == _host_context_) key.kind = key_host;
                    else if(attr.name == _is_ || attr.name == _where_)
                    {
                        if(attr.selector_list().empty()) key.kind = key_never;
                        else if(attr.selector_list().size() == 1 && !attr.selector_list()[0]->has_left() && depth < 4)
                        {
                            key = compound_key(attr.selector_list()[0]->right(), depth + 1);
                        }
                    }
                }
                if(key.kind < best.kind) best = key;
            }
            return best;
        }
    } // namespace

    size_t css::unindexed() const
    {
        ensure_index();
        size_t n = 0;
        for(const auto& sel : m_selectors)
        {
            if(!sel->m_indexed) n++;
        }
        return n;
    }

    size_t css::index_bytes() const
    {
        auto   list  = [](const selector_list& l) { return l.capacity() * sizeof(const css_selector*); };
        auto   lists = [&](const id_map<selector_list>& m) {
            size_t n = m.bytes();
            for(const auto& [name, l] : m) n += list(l);
            return n;
        };
        size_t n = list(m_index.slotted) + list(m_index.part);
        for(const auto& [scope, s] : m_index.scopes)
        {
            n += sizeof(s) + lists(s.by_id) + lists(s.by_class) + lists(s.by_tag) + lists(s.by_attr) + list(s.root) + list(s.host) +
                 list(s.other);
        }
        for(int i = 0; i < 3; i++)
        {
            n += m_index.self_names[i].bytes() + m_index.other_names[i].bytes() + m_index.has_names[i].bytes() +
                 m_index.has_sibling_names[i].bytes() + m_index.invalidations[i].bytes();
            for(const auto& [name, set] : m_index.invalidations[i]) n += set.keys.bytes();
        }
        return n;
    }

    void css::build_index() const
    {
        m_index = selector_index();
        m_unindexed.clear();
        for(const auto& sel : m_selectors)
        {
            sel->m_indexed = false;
            index_selector(sel.get());
        }
        m_index.valid   = true;
        m_index.pending = false;
    }

    // adds new selectors to their lists; lists merged per element must stay in m_selectors order
    void css::ensure_index() const
    {
        if(!m_index.valid)
        {
            build_index();
            return;
        }
        if(!m_index.pending) return;
        m_index.pending = false;
        auto added = std::move(m_unindexed);
        m_unindexed.clear();
        for(const auto& sel : added)
        {
            // still in m_selectors, i.e. not removed before indexing
            const size_t pos = static_cast<size_t>(sel->m_pos);
            if(!sel->m_indexed && pos < m_selectors.size() && m_selectors[pos] == sel) index_selector(sel.get());
        }
        auto by_pos = [](const css_selector* a, const css_selector* b) { return a->m_pos < b->m_pos; };
        for(auto& [scope, b] : m_index.scopes)
        {
            if(b.sorted) continue;
            std::sort(b.root.begin(), b.root.end(), by_pos);
            std::sort(b.host.begin(), b.host.end(), by_pos);
            std::sort(b.other.begin(), b.other.end(), by_pos);
            b.sorted = true;
        }
        if(!m_index.cross_sorted)
        {
            std::sort(m_index.slotted.begin(), m_index.slotted.end(), by_pos);
            std::sort(m_index.part.begin(), m_index.part.end(), by_pos);
            m_index.cross_sorted = true;
        }
    }

    void css::index_selector(css_selector* sel) const
    {
        sel->m_indexed     = true;
        const bool append  = m_index.valid; // incremental: lists may lose their order
        const css_element_selector right = sel->right();
        // the first one decides, as in html_tag::select_scoped
        string_id   cross  = empty_id;
        for(const auto& attr : right.m_attrs)
        {
            if(attr.type == select_pseudo_element && (attr.name == _slotted_ || attr.name == _part_))
            {
                cross = attr.name;
                break;
            }
        }
        sel->m_cross_scope = cross != empty_id;
        if(cross != empty_id)
        {
            // the compound's names are the slot's or the host's
            (cross == _slotted_ ? m_index.slotted : m_index.part).push_back(sel);
            if(append) m_index.cross_sorted = false;
            invalidation_target whole;
            whole.record = whole.whole = true;
            // ::slotted(): the argument is the element's own compound; the slot's and ancestors' names only affect the
            // slotted elements below them
            invalidation_target slots;
            slots.record = slots.slotted = true;
            const bool slotted_rule = cross == _slotted_;
            index_compound(right, false, slotted_rule ? slots : whole);
            for(const auto& attr : right.m_attrs)
            {
                if(attr.selector_list().empty()) continue;
                if(slotted_rule && attr.name == _slotted_) index_compound(attr.selector_list()[0]->right(), true, invalidation_target());
                else index_compound(attr.selector_list()[0]->right(), true, whole);
            }
            for(css_compound_ref left = sel->chain().left(); left; left = left.left())
            {
                index_compound(left.right(), false, slotted_rule ? slots : whole);
            }
            sel->m_ancestor_names.reset();
            return;
        }
        {
            index_key key = compound_key(right);
            auto&     b   = m_index.scopes[sel->m_scope];
            switch(key.kind)
            {
            case key_never: break;
            case key_id: b.by_id[key.name].push_back(sel); break;
            case key_class: b.by_class[key.name].push_back(sel); break;
            case key_tag: b.by_tag[key.name].push_back(sel); break;
            case key_attr: b.by_attr[key.name].push_back(sel); break;
            case key_root: b.root.push_back(sel); if(append) b.sorted = false; break;
            case key_host: b.host.push_back(sel); if(append) b.sorted = false; break;
            default: b.other.push_back(sel); if(append) b.sorted = false; break;
            }

            index_compound(right, true, invalidation_target());
            // with only child combinators, a generic subject is at most a few levels down
            int  child_depth = 0;
            bool unbounded   = false;
            for(css_compound_ref cur = sel->chain(); cur.has_left(); cur = cur.left())
            {
                const css_combinator combinator = cur.combinator();
                if(combinator == combinator_child) child_depth++;
                else unbounded = true;
                invalidation_target target;
                target.record   = key.kind != key_never;
                target.whole    = key.kind == key_other;
                target.siblings = combinator == combinator_adjacent_sibling || combinator == combinator_general_sibling;
                target.key      = selector_key(key.kind, key.name);
                target.depth    = unbounded ? 0 : child_depth;
                index_compound(cur.left().right(), false, target);
            }

            note_ancestor_names(sel);
        }
    }

    void css::note_ancestor_names(css_selector* sel)
    {
        if(sel->m_names_known) return;
        sel->m_names_known = true;
        css_bloom              names;
        std::vector<string_id> ids;
        auto add_name = [&](string_id id) {
            names.add(id);
            if(ids.size() < 16 && !std::ranges::contains(ids, id)) ids.push_back(id);
        };
        // the left side of every descendant or child combinator is an ancestor of the subject, even past sibling
        // combinators (in ".prose h2 + *", .prose is an ancestor too)
        for(css_compound_ref cur = sel->chain(); cur.has_left(); cur = cur.left())
        {
            if(cur.combinator() != combinator_descendant && cur.combinator() != combinator_child) continue;
            const css_element_selector compound = cur.left().right();
            if(compound.m_tag != star_id) add_name(compound.m_tag);
            for(const auto& attr : compound.m_attrs)
            {
                if(attr.type == select_id || attr.type == select_class) add_name(attr.name);
            }
        }
        if(names.empty()) sel->m_ancestor_names.reset();
        else sel->m_ancestor_names = css_names_ptr(new css_ancestor_names{names, std::move(ids)});
    }

    void css::record_invalidation(int kind, string_id name, const invalidation_target& target) const
    {
        if(!target.record) return;
        auto& set = m_index.invalidations[kind][name];
        if(target.siblings) set.siblings = true;
        else if(target.slotted) set.slotted = true;
        else if(target.whole)
        {
            set.whole       = true;
            set.whole_depth = set.whole_depth == -1 ? target.depth
                              : (set.whole_depth == 0 || target.depth == 0) ? 0
                                                                            : std::max(set.whole_depth, target.depth);
        } else if(!set.whole || set.whole_depth > 0) set.keys.insert(target.key);
    }

    void css::index_compound(const css_element_selector& compound, bool self, const invalidation_target& target) const
    {
        auto& names = self ? m_index.self_names : m_index.other_names;
        auto  add   = [&](int kind, string_id name) {
            // inside :has() a name affects its subjects, ancestors or earlier siblings, restyled through the :has() names
            // (document::names_changed -> m_pending_structure), not the changed element's whole subtree
            if(m_index.indexing_has)
            {
                m_index.has_names[kind].insert(name);
                if(m_index.indexing_has_sibling) m_index.has_sibling_names[kind].insert(name);
                return;
            }
            names[kind].insert(name);
            record_invalidation(kind, name, target);
        };
        // nested selectors don't follow the outer combinators, so restyle the whole subtree
        invalidation_target nested_target = target;
        nested_target.record              = true;
        nested_target.whole               = true;
        nested_target.depth               = 0;
        for(const auto& attr : compound.m_attrs)
        {
            switch(attr.type)
            {
            case select_class:
                add(0, attr.name);
                break;
            case select_id:
                add(1, attr.name);
                break;
            case select_attr:
                add(2, attr.name);
                break;
            case select_pseudo_element:
                // the fill of a <meter> matches the pseudo-element of its zone (el_meter::zone)
                if(attr.name == __webkit_meter_optimum_value_ || attr.name == __webkit_meter_suboptimum_value_ ||
                   attr.name == __webkit_meter_even_less_good_value_)
                {
                    for(const char* name : {"value", "min", "max", "low", "high", "optimum"}) add(2, _id(name));
                }
                break;
            case select_pseudo_class:
                {
                    // as ":name" for document::pseudo_class_changed
                    if(attr.selector_list().empty()) add(2, _id(":" + _s(attr.name)));
                    static const std::pair<string_id, const char*> states[] = {
                        {_checked_, "checked"}, {_checked_, "selected"}, {_disabled_, "disabled"}, {_enabled_, "disabled"},
                        {_link_, "href"},       {_any_link_, "href"},     {_required_, "required"},
                        {_optional_, "required"}, {_read_only_, "readonly"}, {_read_write_, "readonly"},
                        {_indeterminate_, "value"}};
                    for(const auto& state : states)
                    {
                        if(attr.name == state.first) add(2, _id(state.second));
                    }
                    // a lone compound in :is(), :where() or :not() is the element itself
                    bool same = attr.name == _is_ || attr.name == _where_ || attr.name == _not_;
                    bool saved_has = m_index.indexing_has;
                    if(attr.name == _has_) m_index.indexing_has = true;
                    struct restore_has
                    {
                        bool& flag;
                        bool  value;
                        ~restore_has() { flag = value; }
                    } restore{m_index.indexing_has, saved_has};
                    for(const auto& nested : attr.selector_list())
                    {
                        if(same && !nested->has_left())
                        {
                            index_compound(nested->right(), self, target);
                            continue;
                        }
                        bool via_sibling = false;
                        for(css_compound_ref sel = nested->chain(); sel; sel = sel.left())
                        {
                            bool saved_sibling          = m_index.indexing_has_sibling;
                            m_index.indexing_has_sibling = saved_sibling || via_sibling;
                            index_compound(sel.right(), false, nested_target);
                            m_index.indexing_has_sibling = saved_sibling;
                            via_sibling = sel.combinator() == combinator_adjacent_sibling ||
                                          sel.combinator() == combinator_general_sibling;
                        }
                    }
                }
                break;
            default:
                break;
            }
        }
    }

    int css::used_in_has(attr_select_type type, string_id name) const
    {
        ensure_index();
        int kind = type == select_class ? 0 : type == select_id ? 1 : 2;
        if(m_index.has_sibling_names[kind].contains(name)) return 2;
        return m_index.has_names[kind].contains(name) ? 1 : 0;
    }

    int css::dependency(attr_select_type type, string_id name) const
    {
        ensure_index();
        int kind = type == select_class ? 0 : type == select_id ? 1 : 2;
        if(m_index.other_names[kind].contains(name)) return 2;
        if(m_index.self_names[kind].contains(name)) return 1;
        return 0;
    }

    void css::invalidation_of(attr_select_type type, string_id name, invalidation_set& out) const
    {
        ensure_index();
        int  kind = type == select_class ? 0 : type == select_id ? 1 : 2;
        if(m_index.self_names[kind].contains(name)) out.self = true;
        auto it   = m_index.invalidations[kind].find(name);
        auto merge_whole = [&](int depth) {
            out.whole       = true;
            out.whole_depth = out.whole_depth == -1 ? depth : (out.whole_depth == 0 || depth == 0) ? 0 : std::max(out.whole_depth, depth);
        };
        if(it == m_index.invalidations[kind].end())
        {
            if(m_index.other_names[kind].contains(name)) merge_whole(0);
            return;
        }
        const auto& set = it->second;
        if(set.whole) merge_whole(set.whole_depth == -1 ? 0 : set.whole_depth);
        if(set.siblings) out.siblings = true;
        if(set.slotted) out.slotted = true;
        if(!out.whole || out.whole_depth > 0) out.keys.insert(set.keys.begin(), set.keys.end());
    }

    void css::candidates(string_id id, std::span<const string_id> classes, string_id tag, const string_map& attrs,
                         bool is_root, const std::vector<int>& scopes, const std::vector<int>& host_scopes, bool slotted,
                         std::vector<int>& out) const
    {
        ensure_index();
        out.clear();
        // the long "other" lists are the same for every element of a scope: merge, don't sort
        thread_local std::vector<int> named, merged;
        named.clear();
        auto add_list = [&](const selector_list& list) {
            for(const css_selector* s : list) named.push_back(s->m_pos);
        };
        auto add = [&](const id_map<selector_list>& map, string_id key) {
            auto it = map.find(key);
            if(it != map.end()) add_list(it->second);
        };
        auto merge_in = [&](const selector_list& list) {
            if(list.empty()) return;
            merged.resize(out.size() + list.size());
            auto o = merged.begin();
            auto a = out.begin();
            auto b = list.begin();
            while(a != out.end() && b != list.end())
            {
                if((*b)->m_pos < *a) *o++ = (*b++)->m_pos;
                else *o++ = *a++;
            }
            o = std::copy(a, out.end(), o);
            for(; b != list.end(); ++b) *o++ = (*b)->m_pos;
            out.swap(merged);
        };
        // its tree's rules, the all-tree ones (-1) and, for a host, its shadow tree's :host rules
        auto from_scope = [&](const scope_index& b) {
            if(id != empty_id) add(b.by_id, id);
            for(size_t i = 0; i < classes.size(); i++)
            {
                // a class can repeat in the attribute
                if(std::find(classes.begin(), classes.begin() + i, classes[i]) == classes.begin() + i)
                {
                    add(b.by_class, classes[i]);
                }
            }
            add(b.by_tag, tag);
            if(!b.by_attr.empty())
            {
                for(const auto& attr : attrs)
                {
                    add(b.by_attr, _id(attr.first));
                }
            }
            if(is_root) add_list(b.root);
        };
        thread_local std::vector<const selector_list*> others;
        others.clear();
        if(scopes.size() == 1 && scopes[0] == -2)
        {
            // no shadow trees: scopes aren't checked (an unscoped page has only scope 0)
            for(auto& [s, b] : m_index.scopes)
            {
                from_scope(b);
                if(!host_scopes.empty()) add_list(b.host);
                others.push_back(&b.other);
            }
        } else
        {
            // look up, don't scan: there's a scope per component
            auto from = [&](int s) {
                auto it = m_index.scopes.find(s);
                if(it == m_index.scopes.end()) return;
                from_scope(it->second);
                others.push_back(&it->second.other);
            };
            for(int s : scopes) from(s);
            if(!std::ranges::contains(scopes, -1)) from(-1);
            for(int s : host_scopes)
            {
                auto it = m_index.scopes.find(s);
                if(it != m_index.scopes.end()) add_list(it->second.host);
            }
        }
        // each selector is in one list, so sorting restores stylesheet order
        std::sort(named.begin(), named.end());
        out.assign(named.begin(), named.end());
        for(const selector_list* list : others) merge_in(*list);
        if(slotted) merge_in(m_index.slotted);
        if(!m_index.part.empty() && attrs.contains("part")) merge_in(m_index.part);
    }

} // namespace yurba::html
