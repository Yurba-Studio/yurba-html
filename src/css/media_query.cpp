#include "html.h"
#include "media_query.h"
#include "css_parser.h"
#include <cassert>
#include "document.h"
#include "document_container.h"

namespace yurba::html
{

    bool eval_op(float x, short op, float value)
    {
        const float epsilon = 0.00001f;
        if(std::abs(x - value) < epsilon)
        {
            if(is_one_of(op, '=', u'⩾', u'⩽'))
            {
                return true;
            }
            if(op == u'≠')
            {
                return false;
            }
        }

        switch(op)
        {
        case '<':
            return pixel_t(x) < pixel_t(value);
        case u'⩽':
            return pixel_t(x) <= pixel_t(value);
        case '>':
            return pixel_t(x) > pixel_t(value);
        case u'⩾':
            return pixel_t(x) >= pixel_t(value);
        case '=':
            return pixel_t(x) == pixel_t(value);
        case u'≠':
            return pixel_t(x) != pixel_t(value);
        default:
            return false;
        }
    }

    bool media_feature::compare(float x) const
    {
        if(!op2)
        {
            return eval_op(x, op, value);
        }
        return eval_op(value, op, x) && eval_op(x, op2, value2);
    }

    bool media_feature::check(const media_features& feat) const
    {
        switch(_id(name))
        {
        case _width_:
            return compare(feat.width.value());
        case _height_:
            return compare(feat.height.value());
        case _device_width_:
            return compare(feat.device_width.value());
        case _device_height_:
            return compare(feat.device_height.value());
        case _orientation_:
            return compare(feat.height >= feat.width ? _portrait_ : _landscape_);
        case _aspect_ratio_:
            // a degenerate query ratio like 1/0 compares as infinity
            return feat.height != 0_px ? compare(static_cast<float>(feat.width) / feat.height.value()) : false;
        case _device_aspect_ratio_:
            return feat.device_height != 0_px
                       ? compare(static_cast<float>(feat.device_width) / feat.device_height.value())
                       : false;
        case _color_:
            return compare(feat.color);
        case _color_index_:
            return compare(feat.color_index);
        case _monochrome_:
            return compare(feat.monochrome);
        case _resolution_:
            return compare(feat.resolution.value());
        case _prefers_color_scheme_:
            return compare(feat.dark_color_scheme ? _dark_ : _light_);
        case _prefers_reduced_motion_:
            return compare(feat.reduced_motion ? _reduce_ : _no_preference_);
        case _prefers_reduced_transparency_:
            return compare(feat.reduced_transparency ? _reduce_ : _no_preference_);
        case _prefers_contrast_:
            return compare(feat.high_contrast ? _more_ : _no_preference_);
        case _forced_colors_:
            return compare(feat.forced_colors ? _active_ : _none_);
        case _pointer_:
        case _any_pointer_:
            return compare(feat.pointer == 2 ? _fine_ : (feat.pointer == 1 ? _coarse_ : _none_));
        case _hover_:
        case _any_hover_:
            return compare(feat.hover ? _hover_ : _none_);
        case _scripting_:
            return compare(_enabled_);
        case _update_:
            return compare(_fast_);
        // a page in a browser tab, on a screen that scrolls both ways
        case _display_mode_:
            return compare(_browser_);
        case _overflow_block_:
        case _overflow_inline_:
            return compare(_scroll_);
        case _color_gamut_:
            return compare(_srgb_);
        case _dynamic_range_:
            return compare(_standard_);
        default:
            assert(0); // unknown features are rejected by the parser
            return false;
        }
    }

    trilean media_condition::check(const media_features& features) const
    {
        if(op == _not_)
        {
            return not m_conditions[0].check(features);
        }

        if(op == _and_)
        {
            trilean result = True;
            for(const auto& condition : m_conditions)
            {
                result = result && condition.check(features);
                if(result == False)
                {
                    return result;
                }
            }
            return result;
        }
        if(op == _or_)
        {
            trilean result = False;
            for(const auto& condition : m_conditions)
            {
                result = result || condition.check(features);
                if(result == True)
                {
                    return result;
                }
            }
            return result;
        }
        return False;
    }

    trilean media_in_parens::check(const media_features& features) const
    {
        if(is<media_condition>())
        {
            return get<media_condition>().check(features);
        }
        if(is<media_feature>())
        {
            return static_cast<trilean>(get<media_feature>().check(features));
        }
        return Unknown;
    }

    trilean media_query::check(const media_features& features) const
    {
        trilean result;
        // deprecated types are valid but match nothing
        if(m_media_type >= media_type_first_deprecated)
        {
            result = False;
        } else if(m_media_type == media_type_unknown)
        {
            result = False;
        } else if(m_media_type == media_type_all)
        {
            result = True;
        } else
        {
            result = static_cast<trilean>(m_media_type == features.type);
        }

        if(result == True)
        {
            for(const auto& condition : m_conditions)
            {
                result = result && condition.check(features);
                if(result == False)
                {
                    break;
                }
            }
        }

        if(m_not)
        {
            result = not result;
        }

        return result;
    }

    bool media_query_list::check(const media_features& features) const
    {
        if(empty())
        {
            return true;
        }

        trilean result = False;
        for(const auto& query : m_queries)
        {
            result = result || query.check(features);
            if(result == True)
            {
                break;
            }
        }

        // unknown counts as false
        return result == True;
    }

    bool media_query_list_list::apply_media_features(const media_features& features)
    {
        bool apply = true;

        for(const auto& mq_list : m_media_query_lists)
        {
            if(!mq_list.check(features))
            {
                apply = false;
                break;
            }
        }

        bool ret  = (apply != m_is_used);
        m_is_used = apply;
        return ret;
    }

    bool parse_media_query(const css_token_vector& tokens, media_query& mquery, const std::shared_ptr<document>& doc);

    media_query_list parse_media_query_list(const css_token_vector& _tokens, const std::shared_ptr<document>& doc)
    {
        auto keep_whitespace = [](const auto& left_token, const auto& right_token) {
            return is_one_of(left_token.ch, '<', '>') && right_token.ch == '=';
        };
        css_token_vector tokens = normalize(_tokens, f_componentize | f_remove_whitespace, keep_whitespace);
        if(tokens.empty())
        {
            return {};
        }

        media_query_list result;
        auto             list_of_lists = parse_comma_separated_list(tokens);
        for(const auto& list : list_of_lists)
        {
            media_query query;
            parse_media_query(list, query, doc);
            // kept even if it failed to parse
            result.m_queries.push_back(query);
        }
        return result;
    }

    media_query_list parse_media_query_list(const std::string& str, const std::shared_ptr<document>& doc)
    {
        auto tokens = normalize(str);
        return parse_media_query_list(tokens, doc);
    }

    bool parse_media_condition(const css_token_vector& tokens, int& index, bool or_allowed, media_condition& condition,
                               const std::shared_ptr<document>& doc);

    bool parse_media_query(const css_token_vector& tokens, media_query& mquery, const std::shared_ptr<document>& doc)
    {
        if(tokens.empty())
        {
            return false;
        }
        int  index = 0;
        auto end   = [&]() { return index == static_cast<int>(tokens.size()); };

        media_condition condition;
        if(parse_media_condition(tokens, index, true, condition, doc) && end())
        {
            mquery.m_not        = false;
            mquery.m_media_type = media_type_all;
            mquery.m_conditions = {condition};
            return true;
        }

        std::string ident = tokens[0].ident();
        bool        _not  = false;
        if(ident == "not")
        {
            index++, _not = true;
        } else if(ident == "only")
        {
            index++;
        }

        ident = at(tokens, index).ident();
        if(is_one_of(ident, "", "only", "not", "and", "or", "layer"))
        {
            return false;
        }
        auto idx        = css_values(media_type_strings).value_index(ident);
        int  media_type = idx.has_value() ? static_cast<int>(*idx) + 1 : media_type_unknown;
        index++;

        if(at(tokens, index).ident() == "and")
        {
            index++;
            if(!parse_media_condition(tokens, index, false, condition, doc) || !end())
            {
                return false;
            }
            mquery.m_conditions = {condition};
        }
        if(!end())
        {
            return false;
        }
        mquery.m_not        = _not;
        mquery.m_media_type = static_cast<html::media_type>(media_type);
        return true;
    }

    bool parse_media_in_parens(const css_token& token, media_in_parens& media_in_parens,
                               const std::shared_ptr<document>& doc);

    bool parse_media_condition(const css_token_vector& tokens, int& index, bool _or_allowed, media_condition& condition,
                               const std::shared_ptr<document>& doc)
    {
        media_in_parens media_in_parens;
        if(at(tokens, index).ident() == "not")
        {
            if(!parse_media_in_parens(at(tokens, index + 1), media_in_parens, doc))
            {
                return false;
            }
            condition.op            = _not_;
            condition.m_conditions  = {media_in_parens};
            index                  += 2;
            return true;
        }

        if(!parse_media_in_parens(at(tokens, index), media_in_parens, doc))
        {
            return false;
        }
        condition.m_conditions = {media_in_parens};
        index++;

        bool or_allowed  = _or_allowed;
        bool and_allowed = true;
        while(true)
        {
            std::string ident = at(tokens, index).ident();
            if(ident == "and" && and_allowed)
            {
                condition.op = _and_, or_allowed = false;
            } else if(ident == "or" && or_allowed)
            {
                condition.op = _or_, and_allowed = false;
            } else
            {
                return true;
            }
            index++;

            if(!parse_media_in_parens(at(tokens, index), media_in_parens, doc))
            {
                return false;
            }
            condition.m_conditions.push_back(media_in_parens);
            index++;
        }
    }

    bool parse_media_feature(const css_token& token, media_feature& media_feature,
                             const std::shared_ptr<document>& doc);

    bool parse_media_in_parens(const css_token& token, media_in_parens& media_in_parens,
                               const std::shared_ptr<document>& doc)
    {
        if(token.type == CV_FUNCTION)
        {
            if(!token.value.empty() && !is_any_value(token.value))
            {
                return false;
            }
            media_in_parens = unknown();
            return true;
        }

        if(token.type != ROUND_BLOCK)
        {
            return false;
        }
        const css_token_vector& tokens = token.value;

        int             index = 0;
        media_condition condition;
        media_feature   media_feature;
        if(parse_media_condition(tokens, index, true, condition, doc) && index == static_cast<int>(tokens.size()))
        {
            media_in_parens = condition;
        } else if(parse_media_feature(token, media_feature, doc))
        {
            media_in_parens = media_feature;
        } else if(!tokens.empty() && !is_any_value(tokens))
        {
            return false;
        } else
        {
            media_in_parens = unknown();
        }
        return true;
    }

    bool parse_mf_value(const css_token_vector& tokens, int& index, css_token val[2]);
    bool parse_mf_range(const css_token_vector& tokens, media_feature& media_feature,
                        const std::shared_ptr<document>& doc);

    // only range features take min-/max- prefixes and range syntax
    struct mf_info
    {
        string_id              type       = empty_id; // range, discrete
        string_id              value_type = empty_id; // length, ratio, resolution, integer, keyword
        std::vector<string_id> keywords =
            {}; // avoids gcc's "missing initializer for member" warning

        operator bool() const
        {
            return type != empty_id;
        }
    };

    std::map<std::string, mf_info> supported_media_features = {
        {"width",               {_range_, _length_}                               },
        {"height",              {_range_, _length_}                               },
        {"aspect-ratio",        {_range_, _ratio_}                                },
        {"orientation",         {_discrete_, _keyword_, {_portrait_, _landscape_}}},
        {"resolution",          {_range_, _resolution_}                           },
        {"color",               {_range_, _integer_}                              },
        {"color-index",         {_range_, _integer_}                              },
        {"monochrome",          {_range_, _integer_}                              },
        {"color-gamut",         {_discrete_, _keyword_, {_srgb_, _p3_, _rec2020_}}},
        {"dynamic-range",       {_discrete_, _keyword_, {_standard_, _high_}}     },

        {"prefers-color-scheme",         {_discrete_, _keyword_, {_light_, _dark_}}                      },
        {"prefers-reduced-motion",       {_discrete_, _keyword_, {_no_preference_, _reduce_}}            },
        {"prefers-reduced-transparency", {_discrete_, _keyword_, {_no_preference_, _reduce_}}            },
        {"prefers-contrast",             {_discrete_, _keyword_, {_no_preference_, _more_, _less_, _custom_}}},
        {"forced-colors",                {_discrete_, _keyword_, {_none_, _active_}}                     },

        {"pointer",                      {_discrete_, _keyword_, {_none_, _coarse_, _fine_}}             },
        {"any-pointer",                  {_discrete_, _keyword_, {_none_, _coarse_, _fine_}}             },
        {"hover",                        {_discrete_, _keyword_, {_none_, _hover_}}                      },
        {"any-hover",                    {_discrete_, _keyword_, {_none_, _hover_}}                      },
        {"update",                       {_discrete_, _keyword_, {_none_, _slow_, _fast_}}               },
        {"scripting",                    {_discrete_, _keyword_, {_none_, _initial_only_, _enabled_}}    },
        {"display-mode",                 {_discrete_, _keyword_, {_browser_, _standalone_, _minimal_ui_, _fullscreen_, _picture_in_picture_, _window_controls_overlay_}}},
        {"overflow-block",               {_discrete_, _keyword_, {_none_, _scroll_, _paged_}}            },
        {"overflow-inline",              {_discrete_, _keyword_, {_none_, _scroll_}}                     },

        {"device-width",        {_range_, _length_}                               },
        {"device-height",       {_range_, _length_}                               },
        {"device-aspect-ratio", {_range_, _ratio_}                                },
    };

    bool convert_units(const mf_info& mfi, css_token val[2], const std::shared_ptr<document>& doc)
    {
        switch(mfi.value_type)
        {
        case _integer_:
            return val[0].type == NUMBER && val[0].n.number_type == css_number_integer && val[1].type == 0;

        case _length_:
            {
                if(val[1].type != 0)
                {
                    return false;
                }
                css_length length;
                if(!length.from_token(val[0], f_length))
                {
                    return false;
                }
                font_metrics fm;
                fm.x_height = fm.font_size = doc->container()->get_default_font_size();
                doc->cvt_units(length, fm, 0_px);
                val[0].n.number = length.val();
                return true;
            }

        case _resolution_:
            if(val[1].type != 0)
            {
                return false;
            }
            if(val[0].type == DIMENSION)
            {
                std::string    unit          = lowcase(val[0].unit());
                constexpr auto allowed_units = split_css_values<4>("dpi;dpcm;dppx;x"); // x == dppx
                if(!css_values(allowed_units).has(unit) || val[0].n.number < 0)
                {
                    return false;
                }
                // stored in dpi, like the container's media features
                if(unit == "dppx" || unit == "x")
                {
                    val[0].n.number *= 96;
                } else if(unit == "dpcm")
                {
                    val[0].n.number *= 2.54f; // 1in = 2.54cm
                }
                return true;
            }
            if(val[0].ident() == "infinite")
            {
                val[0] = css_token(NUMBER, INFINITY, css_number_number);
                return true;
            }
            // no unitless zero for <resolution>
            return false;

        case _ratio_:
            if(val[0].type == NUMBER && val[0].n.number >= 0 &&
               ((val[1].type == NUMBER && val[1].n.number >= 0) || val[1].type == 0))
            {
                if(val[1].type == NUMBER)
                {
                    val[0].n.number /= val[1].n.number; // may be inf
                }
                return true;
            }
            return false;

        case _keyword_:
            {
                if(val[1].type != 0)
                {
                    return false;
                }
                string_id ident = _id(val[0].ident());
                if(!contains(mfi.keywords, ident))
                {
                    return false;
                }
                val[0] = css_token(NUMBER, static_cast<float>(ident));
                return true;
            }

        default:
            return false;
        }
    }

    bool media_feature::verify_and_convert_units(string_id syntax, css_token val[2], css_token val2[2],
                                                 const std::shared_ptr<document>& doc)
    {
        if(syntax == _boolean_) // (name)
        {
            // a min-/max- name isn't in the table, so it's rejected here
            auto mf_info = at(supported_media_features, name);
            if(!mf_info)
            {
                return false;
            }
            value = mf_info.value_type == _keyword_ ? static_cast<float>(_none_) : 0;
            op    = u'≠';
            return true;
        }
        if(syntax == _plain_) // ({min-,max-,}name: value)
        {
            // -webkit-device-pixel-ratio with its min- and max- forms is the resolution in dppx written as a plain
            // number: how pages asked for a dense screen before min-resolution, and many still ask only so
            if(is_one_of(name, "-webkit-device-pixel-ratio", "-webkit-min-device-pixel-ratio", "-webkit-max-device-pixel-ratio"))
            {
                if(val[1].type != 0 || val[0].type != NUMBER || val[0].n.number < 0)
                {
                    return false;
                }
                value = val[0].n.number * 96; // dpi, as resolution is kept
                op    = name == "-webkit-min-device-pixel-ratio" ? u'⩾' : name == "-webkit-max-device-pixel-ratio" ? u'⩽' : '=';
                name  = "resolution";
                return true;
            }
            if(is_one_of(name.substr(0, 4), "min-", "max-"))
            {
                std::string real_name = name.substr(4);
                auto        mf_info   = at(supported_media_features, real_name);
                if(!mf_info || mf_info.type == _discrete_)
                {
                    return false;
                }
                if(!convert_units(mf_info, val, doc))
                {
                    return false;
                }
                value = val[0].n.number;
                op    = name.starts_with("min-") ? u'⩾' : u'⩽';
                name  = real_name;
                return true;
            }
            auto mf_info = at(supported_media_features, name);
            if(!mf_info)
            {
                return false;
            }
            if(!convert_units(mf_info, val, doc))
            {
                return false;
            }
            value = val[0].n.number;
            op    = '=';
            return true;

        } // Range syntax.
        auto mf_info = at(supported_media_features, name);
        if(!mf_info || mf_info.type == _discrete_)
        {
            return false;
        }
        {
            if(!convert_units(mf_info, val, doc))
            {
                return false;
            }
            value = val[0].n.number;
        }
        if(val2)
        {
            if(!convert_units(mf_info, val2, doc))
            {
                return false;
            }
            value2 = val2[0].n.number;
        }
        return true;
    }

    bool parse_media_feature(const css_token& token, media_feature& result, const std::shared_ptr<document>& doc)
    {
        if(token.type != ROUND_BLOCK || token.value.empty())
        {
            return false;
        }
        const css_token_vector& tokens = token.value;

        if(tokens.size() == 1)
        {
            media_feature mf = {tokens[0].ident()};
            if(!mf.verify_and_convert_units(_boolean_))
            {
                return false;
            }
            result = mf;
            return true;
        }

        if(tokens[0].type == IDENT && tokens[1].ch == ':')
        {
            css_token val[2];
            int       index = 2;
            if(!parse_mf_value(tokens, index, val) || index != static_cast<int>(tokens.size()))
            {
                return false;
            }

            media_feature mf = {tokens[0].ident()};
            if(!mf.verify_and_convert_units(_plain_, val, nullptr, doc))
            {
                return false;
            }
            result = mf;
            return true;
        }

        return parse_mf_range(tokens, result, doc);
    }

    bool parse_mf_value(const css_token_vector& tokens, int& index, css_token val[2])
    {
        const css_token& a = at(tokens, index);
        const css_token& b = at(tokens, index + 1);
        const css_token& c = at(tokens, index + 2);

        if(!is_one_of(a.type, NUMBER, DIMENSION, IDENT))
        {
            return false;
        }

        if(a.type == NUMBER && a.n.number >= 0 && b.ch == '/' && c.type == NUMBER && c.n.number >= 0)
        {
            val[0]  = a;
            val[1]  = c;
            index  += 3;
        } else
        {
            val[0] = a;
            index++;
        }
        return true;
    }

    short mirror(short op)
    {
        if(op == '<')
        {
            return '>';
        }
        if(op == '>')
        {
            return '<';
        }
        if(op == u'⩽')
        {
            return u'⩾';
        }
        if(op == u'⩾')
        {
            return u'⩽';
        }
        return op;
    }

    bool parse_mf_range(const css_token_vector& tokens, media_feature& result, const std::shared_ptr<document>& doc)
    {
        if(tokens.size() < 3)
        {
            return false;
        }

        int         index;
        std::string name;
        auto        mf_name = [&]() {
            if(at(tokens, index).type != IDENT)
            {
                return false;
            }
            name = at(tokens, index).ident();
            // in (infinite = resolution) the keyword is a value
            if(name == "infinite")
            {
                return false;
            }
            index++;
            return true;
        };
        auto mf_value = [&](css_token _val[2]) { return parse_mf_value(tokens, index, _val); };
        auto mf_lt_gt = [&](char lg, short& _op) {
            const css_token& tok  = at(tokens, index);
            const css_token& tok1 = at(tokens, index + 1);

            if(tok.ch != lg)
            {
                return false;
            }

            if(tok1.ch == '=')
            {
                index += 2, _op = lg == '<' ? u'⩽' : u'⩾';
            } else
            {
                index++, _op = lg;
            }
            return true;
        };
        auto mf_lt         = [&](short& _op) { return mf_lt_gt('<', _op); };
        auto mf_gt         = [&](short& _op) { return mf_lt_gt('>', _op); };
        auto mf_comparison = [&](short& _op) {
            const css_token& tok = at(tokens, index);

            if(tok.ch == '=')
            {
                index++;
                _op = '=';
                return true;
            }

            return mf_lt(_op) || mf_gt(_op);
        };
        auto start = [&]() {
            index = 0;
            return true;
        };
        auto end = [&]() { return index == static_cast<int>(tokens.size()); };

        short     op;
        css_token val[2];
        // A lambda avoids the "assignment within conditional expression" warning.
        auto reverse = [](short& _op) {
            _op = mirror(_op);
            return true;
        };
        if((start() && mf_name() && mf_comparison(op) && mf_value(val) && end()) ||
           (start() && mf_value(val) && mf_comparison(op) && mf_name() && end() && reverse(op)))
        {
            media_feature mf = {name};
            mf.op            = op;
            if(!mf.verify_and_convert_units(_range_, val, nullptr, doc))
            {
                return false;
            }
            result = mf;
            return true;
        }
        short     op2;
        css_token val2[2];
        if((start() && mf_value(val) && mf_lt(op) && mf_name() && mf_lt(op2) && mf_value(val2) && end()) ||
           (start() && mf_value(val) && mf_gt(op) && mf_name() && mf_gt(op2) && mf_value(val2) && end()))
        {
            media_feature mf = {name};
            mf.op            = op;
            mf.op2           = op2;
            if(!mf.verify_and_convert_units(_range_, val, val2, doc))
            {
                return false;
            }
            result = mf;
            return true;
        }
        return false;
    }

} // namespace yurba::html
