#include "html.h"
#include "css_animation.h"
#include "css_parser.h"
#include "style.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace yurba::html
{
    namespace
    {
        std::vector<css_token_vector> split_list(const css_token_vector& tokens)
        {
            std::vector<css_token_vector> ret(1);
            for(const auto& tok : tokens)
            {
                if(tok.type == WHITESPACE) continue;
                if(tok.type == COMMA)
                {
                    ret.emplace_back();
                    continue;
                }
                ret.back().push_back(tok);
            }
            return ret;
        }

        bool parse_time(const css_token& tok, double& ms)
        {
            if(tok.type == NUMBER && tok.n.number == 0)
            {
                ms = 0;
                return true;
            }
            // calc() of times added and taken away
            if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "calc")
            {
                ms        = 0;
                int  sign = 1;
                bool term = false;
                for(const auto& t : tok.value)
                {
                    if(t.type == WHITESPACE) continue;
                    double part;
                    if(!term && t.type == DIMENSION && parse_time(t, part))
                    {
                        ms += sign * part;
                        term = true;
                    } else if(term && (t.ch == '+' || t.ch == '-'))
                    {
                        sign = t.ch == '-' ? -1 : 1;
                        term = false;
                    } else return false;
                }
                return term;
            }
            if(tok.type != DIMENSION) return false;
            std::string unit = lowcase(tok.unit());
            if(unit == "s") ms = tok.n.number * 1000.0;
            else if(unit == "ms") ms = tok.n.number;
            else return false;
            return true;
        }

        bool is_easing(const css_token& tok)
        {
            easing_function ef;
            return parse_easing_function(tok, ef);
        }

        css_token initial_token()
        {
            return css_token(IDENT, std::string("initial"));
        }

        void append_item(css_token_vector& list, const css_token& item)
        {
            if(!list.empty()) list.push_back(css_token(COMMA));
            list.push_back(item);
        }

        bool is_one_of(const std::string& ident, std::initializer_list<const char*> values)
        {
            for(auto v : values)
            {
                if(ident == v) return true;
            }
            return false;
        }

        // shorter lists repeat
        const css_token* list_item(const std::vector<css_token_vector>& list, size_t i)
        {
            if(list.empty()) return nullptr;
            const auto& item = list[i % list.size()];
            if(item.size() != 1 || item[0].ident() == "initial") return nullptr;
            return &item[0];
        }

        double cubic_bezier_value(double t, double p1, double p2)
        {
            double u = 1 - t;
            return 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t;
        }
    } // namespace

    double easing_function::apply(double t) const
    {
        switch(kind)
        {
        case k_linear:
            return t;
        case k_steps:
            {
                double step = std::floor(t * steps);
                if(position == jump_start || position == jump_both) step += 1;
                int jumps = steps;
                if(position == jump_none) jumps = steps - 1;
                else if(position == jump_both) jumps = steps + 1;
                if(jumps <= 0) return t >= 1 ? 1 : 0;
                if(t >= 0 && step < 0) step = 0;
                if(step > jumps) step = jumps;
                return step / jumps;
            }
        case k_cubic_bezier:
            {
                if(t <= 0) return x1 > 0 ? y1 / x1 * t : 0;
                if(t >= 1) return 1;
                // Newton for x(s) = t, bisection if it doesn't converge
                double s = t;
                for(int i = 0; i < 8; i++)
                {
                    double x = cubic_bezier_value(s, x1, x2) - t;
                    if(std::fabs(x) < 1e-6) return cubic_bezier_value(s, y1, y2);
                    double u  = 1 - s;
                    double dx = 3 * u * u * x1 + 6 * u * s * (x2 - x1) + 3 * s * s * (1 - x2);
                    if(std::fabs(dx) < 1e-6) break;
                    s -= x / dx;
                }
                double lo = 0, hi = 1;
                s         = t;
                for(int i = 0; i < 30; i++)
                {
                    double x = cubic_bezier_value(s, x1, x2);
                    if(std::fabs(x - t) < 1e-6) break;
                    if(x < t) lo = s;
                    else hi = s;
                    s = (lo + hi) / 2;
                }
                return cubic_bezier_value(s, y1, y2);
            }
        }
        return t;
    }

    bool parse_easing_function(const css_token& tok, easing_function& out)
    {
        easing_function ef;
        if(tok.type == IDENT)
        {
            std::string name = tok.ident();
            auto        bezier = [&](double x1, double y1, double x2, double y2) {
                ef.kind = easing_function::k_cubic_bezier;
                ef.x1   = x1;
                ef.y1   = y1;
                ef.x2   = x2;
                ef.y2   = y2;
            };
            if(name == "linear") ef.kind = easing_function::k_linear;
            else if(name == "ease") bezier(0.25, 0.1, 0.25, 1);
            else if(name == "ease-in") bezier(0.42, 0, 1, 1);
            else if(name == "ease-out") bezier(0, 0, 0.58, 1);
            else if(name == "ease-in-out") bezier(0.42, 0, 0.58, 1);
            else if(name == "step-start" || name == "step-end")
            {
                ef.kind     = easing_function::k_steps;
                ef.steps    = 1;
                ef.position = name == "step-start" ? easing_function::jump_start : easing_function::jump_end;
            } else
                return false;
            out = ef;
            return true;
        }
        if(tok.type != CV_FUNCTION) return false;
        std::string            name = lowcase(tok.name());
        std::vector<css_token> args;
        for(const auto& arg : tok.value)
        {
            if(arg.type != WHITESPACE && arg.type != COMMA) args.push_back(arg);
        }
        if(name == "cubic-bezier")
        {
            if(args.size() != 4) return false;
            double v[4];
            for(int i = 0; i < 4; i++)
            {
                if(args[i].type != NUMBER) return false;
                v[i] = args[i].n.number;
            }
            if(v[0] < 0 || v[0] > 1 || v[2] < 0 || v[2] > 1) return false;
            ef.kind = easing_function::k_cubic_bezier;
            ef.x1   = v[0];
            ef.y1   = v[1];
            ef.x2   = v[2];
            ef.y2   = v[3];
        } else if(name == "steps")
        {
            // !(n >= 1) also rejects NaN
            if(args.empty() || args.size() > 2 || args[0].type != NUMBER || !(args[0].n.number >= 1)) return false;
            ef.kind  = easing_function::k_steps;
            ef.steps = static_cast<int>(std::min(args[0].n.number, 1e9f));
            if(args.size() == 2)
            {
                std::string pos = args[1].ident();
                if(pos == "jump-start" || pos == "start") ef.position = easing_function::jump_start;
                else if(pos == "jump-end" || pos == "end") ef.position = easing_function::jump_end;
                else if(pos == "jump-none") ef.position = easing_function::jump_none;
                else if(pos == "jump-both") ef.position = easing_function::jump_both;
                else return false;
            }
            if(ef.position == easing_function::jump_none && ef.steps < 2) return false;
        } else if(name == "linear")
        {
            // TODO: linear() control points are ignored
            ef.kind = easing_function::k_linear;
        } else
        {
            return false;
        }
        out = ef;
        return true;
    }

    bool parse_transition_shorthand(const css_token_vector& tokens, css_token_vector longhands[5])
    {
        auto items = split_list(tokens);
        for(int i = 0; i < 5; i++)
            longhands[i].clear();
        for(const auto& item : items)
        {
            const css_token* property = nullptr;
            const css_token* times[2] = {nullptr, nullptr};
            const css_token* easing   = nullptr;
            const css_token* behavior = nullptr;
            if(item.empty()) return false;
            for(const auto& tok : item)
            {
                double ms;
                if(parse_time(tok, ms) && tok.type == DIMENSION)
                {
                    // a duration is not negative: such a time is the delay
                    if(!times[0] && ms >= 0) times[0] = &tok;
                    else if(!times[1]) times[1] = &tok;
                    else return false;
                } else if(is_easing(tok))
                {
                    if(easing) return false;
                    easing = &tok;
                } else if(tok.type == IDENT)
                {
                    std::string ident = tok.ident();
                    if(ident == "normal" || ident == "allow-discrete")
                    {
                        if(behavior) return false;
                        behavior = &tok;
                        continue;
                    }
                    if(property || ident == "initial" || ident == "inherit" || ident == "unset") return false;
                    property = &tok;
                } else
                {
                    return false;
                }
            }
            append_item(longhands[0], property ? *property : css_token(IDENT, std::string("all")));
            append_item(longhands[1], times[0] ? *times[0] : initial_token());
            append_item(longhands[2], easing ? *easing : initial_token());
            append_item(longhands[3], times[1] ? *times[1] : initial_token());
            append_item(longhands[4], behavior ? *behavior : initial_token());
        }
        return true;
    }

    bool parse_animation_shorthand(const css_token_vector& tokens, css_token_vector longhands[8])
    {
        auto items = split_list(tokens);
        for(int i = 0; i < 8; i++)
            longhands[i].clear();
        for(const auto& item : items)
        {
            const css_token* name      = nullptr;
            const css_token* times[2]  = {nullptr, nullptr};
            const css_token* easing    = nullptr;
            const css_token* count     = nullptr;
            const css_token* direction = nullptr;
            const css_token* fill      = nullptr;
            const css_token* state     = nullptr;
            bool             auto_duration = false;
            if(item.empty()) return false;
            for(const auto& tok : item)
            {
                double      ms;
                std::string ident = tok.ident();
                if(parse_time(tok, ms) && tok.type == DIMENSION)
                {
                    if(!times[0] && !auto_duration && ms >= 0) times[0] = &tok;
                    else if(!times[1]) times[1] = &tok;
                    else return false;
                } else if(ident == "auto" && !times[0] && !auto_duration)
                {
                    // the duration of a time-based animation (CSSOM writes the shorthand with it): 0s
                    auto_duration = true;
                } else if(is_easing(tok))
                {
                    if(easing) return false;
                    easing = &tok;
                } else if(!count && ((tok.type == NUMBER && tok.n.number >= 0) || ident == "infinite"))
                {
                    count = &tok;
                } else if(!direction && is_one_of(ident, {"normal", "reverse", "alternate", "alternate-reverse"}))
                {
                    direction = &tok;
                } else if(!fill && is_one_of(ident, {"none", "forwards", "backwards", "both"}))
                {
                    fill = &tok;
                } else if(!state && is_one_of(ident, {"running", "paused"}))
                {
                    state = &tok;
                } else if(!name && (tok.type == IDENT || tok.type == STRING))
                {
                    if(is_one_of(ident, {"initial", "inherit", "unset", "default"})) return false;
                    name = &tok;
                } else
                {
                    return false;
                }
            }
            append_item(longhands[0], name ? *name : css_token(IDENT, std::string("none")));
            append_item(longhands[1], times[0] ? *times[0] : initial_token());
            append_item(longhands[2], easing ? *easing : initial_token());
            append_item(longhands[3], times[1] ? *times[1] : initial_token());
            append_item(longhands[4], count ? *count : initial_token());
            append_item(longhands[5], direction ? *direction : initial_token());
            append_item(longhands[6], fill ? *fill : initial_token());
            append_item(longhands[7], state ? *state : initial_token());
        }
        return true;
    }

    int parse_timeline_axis(const css_token& tok)
    {
        std::string v = tok.ident();
        if(v == "block") return anim_timeline::a_block;
        if(v == "inline") return anim_timeline::a_inline;
        if(v == "y" || v == "vertical") return anim_timeline::a_y;
        if(v == "x" || v == "horizontal") return anim_timeline::a_x;
        return -1;
    }

    bool parse_animation_timelines(const css_token_vector& tokens, std::vector<anim_timeline>& out)
    {
        out.clear();
        for(const auto& item : split_list(tokens))
        {
            if(item.size() != 1) return false;
            const css_token& tok = item[0];
            anim_timeline    tl;
            if(tok.type == IDENT)
            {
                std::string v = tok.ident();
                if(v == "auto") tl.kind = anim_timeline::t_auto;
                else if(v == "none") tl.kind = anim_timeline::t_none;
                else if(tok.name().starts_with("--"))
                {
                    tl.kind = anim_timeline::t_named;
                    tl.name = tok.name();
                } else return false;
            } else if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "scroll")
            {
                tl.kind = anim_timeline::t_scroll;
                for(const auto& a : tok.value)
                {
                    if(a.type == WHITESPACE) continue;
                    std::string v = a.ident();
                    if(v == "nearest") tl.scroller = anim_timeline::s_nearest;
                    else if(v == "root") tl.scroller = anim_timeline::s_root;
                    else if(v == "self") tl.scroller = anim_timeline::s_self;
                    else if(parse_timeline_axis(a) >= 0) tl.axis = parse_timeline_axis(a);
                    else return false;
                }
            } else if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "view")
            {
                tl.kind = anim_timeline::t_view;
                tl.inset_start.predef(0);
                tl.inset_end.predef(0);
                int insets = 0;
                for(const auto& a : tok.value)
                {
                    if(a.type == WHITESPACE) continue;
                    if(parse_timeline_axis(a) >= 0)
                    {
                        tl.axis = parse_timeline_axis(a);
                        continue;
                    }
                    css_length l;
                    static constexpr auto auto_kw = split_css_values<1>("auto");
                    if(insets < 2 && l.from_token(a, f_length_percentage, auto_kw))
                    {
                        // a single inset applies to both edges
                        if(insets == 0) tl.inset_start = l;
                        tl.inset_end = l;
                        insets++;
                        continue;
                    }
                    return false;
                }
            } else
            {
                return false;
            }
            out.push_back(tl);
        }
        return !out.empty();
    }

    namespace
    {
        int range_name(const css_token& tok)
        {
            static const char* names[] = {"normal", "cover", "contain", "entry", "exit", "entry-crossing", "exit-crossing"};
            std::string v = tok.ident();
            for(int i = 0; i < 7; i++)
            {
                if(v == names[i]) return i;
            }
            return -1;
        }
    } // namespace

    bool parse_animation_range_edges(const css_token_vector& tokens, bool end, std::vector<anim_range_edge>& out)
    {
        out.clear();
        for(const auto& item : split_list(tokens))
        {
            anim_range_edge e;
            size_t          i = 0;
            if(i < item.size() && item[i].type == IDENT)
            {
                e.name = range_name(item[i]);
                if(e.name < 0) return false;
                i++;
            }
            if(i < item.size())
            {
                if(e.name == anim_range_edge::r_normal && i > 0) return false;
                if(!e.offset.from_token(item[i], f_length_percentage)) return false;
                e.has_offset = true;
                i++;
            }
            if(i != item.size() || item.empty()) return false;
            if(!e.has_offset) e.offset = css_length(end ? 100.0f : 0.0f, css_units_percentage);
            out.push_back(e);
        }
        return !out.empty();
    }

    bool parse_animation_range(const css_token_vector& tokens, css_token_vector& starts, css_token_vector& ends)
    {
        starts.clear();
        ends.clear();
        bool first = true;
        for(const auto& item : split_list(tokens))
        {
            if(item.empty()) return false;
            // start is a name with an optional offset; the rest is the end
            size_t n = 1;
            if(item[0].type == IDENT && range_name(item[0]) > 0 && item.size() > 1 && item[1].type != IDENT) n = 2;
            css_token_vector s(item.begin(), item.begin() + (std::ptrdiff_t) n), e(item.begin() + (std::ptrdiff_t) n, item.end());
            if(e.empty() && item[0].type == IDENT && range_name(item[0]) > 0 && n == 1) e.push_back(item[0]);
            if(e.empty()) e.push_back(css_token(IDENT, "normal"));
            std::vector<anim_range_edge> check;
            if(!parse_animation_range_edges(s, false, check) || !parse_animation_range_edges(e, true, check)) return false;
            if(!first)
            {
                starts.push_back(css_token(COMMA));
                ends.push_back(css_token(COMMA));
            }
            first = false;
            starts.insert(starts.end(), s.begin(), s.end());
            ends.insert(ends.end(), e.begin(), e.end());
        }
        return !first;
    }

    int animation_composite(const std::string& keyword)
    {
        return keyword == "add" || keyword == "accumulate" ? 1 : 0;
    }

    bool is_valid_animation_longhand(string_id name, const css_token_vector& tokens)
    {
        for(const auto& item : split_list(tokens))
        {
            if(item.size() != 1) return false;
            const css_token& tok   = item[0];
            std::string      ident = tok.ident();
            if(ident == "initial") continue;
            double ms;
            switch(name)
            {
            case _transition_property_:
                if(tok.type != IDENT) return false;
                break;
            case _transition_duration_:
            case _transition_delay_:
            case _animation_duration_:
                if(ident == "auto") break;
                [[fallthrough]];
            case _animation_delay_:
                if(!parse_time(tok, ms)) return false;
                // durations are not negative
                if(ms < 0 && name != _transition_delay_ && name != _animation_delay_) return false;
                break;
            case _transition_timing_function_:
            case _animation_timing_function_:
                if(!is_easing(tok)) return false;
                break;
            case _animation_name_:
                if(tok.type != IDENT && tok.type != STRING) return false;
                break;
            case _animation_iteration_count_:
                if(!(tok.type == NUMBER && tok.n.number >= 0) && ident != "infinite") return false;
                break;
            case _animation_direction_:
                if(!is_one_of(ident, {"normal", "reverse", "alternate", "alternate-reverse"})) return false;
                break;
            case _animation_fill_mode_:
                if(!is_one_of(ident, {"none", "forwards", "backwards", "both"})) return false;
                break;
            case _animation_play_state_:
                if(!is_one_of(ident, {"running", "paused"})) return false;
                break;
            case _animation_composition_:
                if(!is_one_of(ident, {"replace", "add", "accumulate"})) return false;
                break;
            default:
                return false;
            }
        }
        return true;
    }

    std::vector<css_transition> compute_transitions(const css_token_vector* longhands)
    {
        std::vector<css_transition> ret;
        if(longhands[0].empty()) return ret;
        std::vector<css_token_vector> lists[5];
        for(int i = 0; i < 5; i++)
            lists[i] = split_list(longhands[i]);
        for(size_t i = 0; i < lists[0].size(); i++)
        {
            css_transition tr;
            const css_token* tok = list_item(lists[0], i);
            if(!tok) continue;
            tr.property = tok->ident();
            if(tr.property == "none") return {};
            if((tok = list_item(lists[1], i))) parse_time(*tok, tr.duration);
            if((tok = list_item(lists[2], i))) parse_easing_function(*tok, tr.easing);
            if((tok = list_item(lists[3], i))) parse_time(*tok, tr.delay);
            if((tok = list_item(lists[4], i))) tr.allow_discrete = tok->ident() == "allow-discrete";
            tr.duration = std::max(0.0, tr.duration);
            if(tr.duration + tr.delay > 0) ret.push_back(tr);
        }
        return ret;
    }

    std::vector<css_animation> compute_animations(const css_token_vector* longhands)
    {
        std::vector<css_animation> ret;
        if(longhands[0].empty()) return ret;
        std::vector<css_token_vector> lists[8];
        for(int i = 0; i < 8; i++)
            lists[i] = split_list(longhands[i]);
        for(size_t i = 0; i < lists[0].size(); i++)
        {
            css_animation    anim;
            const css_token* tok = list_item(lists[0], i);
            if(tok && tok->ident() != "none") anim.name = tok->type == STRING ? tok->str() : tok->name();
            if((tok = list_item(lists[1], i))) parse_time(*tok, anim.duration);
            if((tok = list_item(lists[2], i))) parse_easing_function(*tok, anim.easing);
            if((tok = list_item(lists[3], i))) parse_time(*tok, anim.delay);
            if((tok = list_item(lists[4], i)))
            {
                anim.iterations = tok->type == NUMBER ? tok->n.number : std::numeric_limits<double>::infinity();
            }
            if((tok = list_item(lists[5], i)))
            {
                std::string v  = tok->ident();
                anim.direction = v == "reverse"             ? css_animation::reverse
                                 : v == "alternate"         ? css_animation::alternate
                                 : v == "alternate-reverse" ? css_animation::alternate_reverse
                                                            : css_animation::normal;
            }
            if((tok = list_item(lists[6], i)))
            {
                std::string v  = tok->ident();
                anim.fill_mode = v == "forwards"    ? css_animation::fill_forwards
                                 : v == "backwards" ? css_animation::fill_backwards
                                 : v == "both"      ? css_animation::fill_both
                                                    : css_animation::fill_none;
            }
            if((tok = list_item(lists[7], i))) anim.paused = tok->ident() == "paused";
            anim.duration = std::max(0.0, anim.duration);
            ret.push_back(anim);
        }
        return ret;
    }

    keyframes_rule::ptr parse_keyframes(const css_token_vector& block, const std::string& baseurl,
                                        document_container* container)
    {
        auto rule  = std::make_shared<keyframes_rule>();
        auto rules = css_parser::parse_stylesheet(block, false);
        for(const auto& r : rules)
        {
            if(r->type != raw_rule::qualified) continue;
            std::vector<float> offsets;
            bool               valid = true;
            for(const auto& item : split_list(r->prelude))
            {
                if(item.size() != 1)
                {
                    valid = false;
                    break;
                }
                const css_token& tok = item[0];
                std::string      id  = tok.ident();
                if(id == "from") offsets.push_back(0);
                else if(id == "to") offsets.push_back(1);
                else if(tok.type == PERCENTAGE && tok.n.number >= 0 && tok.n.number <= 100)
                    offsets.push_back(tok.n.number / 100);
                else
                {
                    valid = false;
                    break;
                }
            }
            if(!valid || offsets.empty()) continue;
            auto                    st = std::make_shared<style>();
            declaration_source_list source;
            st->add(r->block.value, baseurl, container, &source);
            auto written = std::make_shared<std::vector<std::pair<std::string, std::string>>>();
            for(const auto& d : source)
            {
                if(d.important) continue;
                std::string name = d.name;
                for(auto& c : name) c = (char) tolower((unsigned char) c);
                written->emplace_back(std::move(name), d.value);
            }
            for(float offset : offsets)
            {
                rule->frames.push_back({offset, st, written});
            }
        }
        if(rule->frames.empty()) return nullptr;
        // stable: a later keyframe with the same offset wins
        std::stable_sort(rule->frames.begin(), rule->frames.end(),
                         [](const keyframe& a, const keyframe& b) { return a.offset < b.offset; });
        return rule;
    }
} // namespace yurba::html
