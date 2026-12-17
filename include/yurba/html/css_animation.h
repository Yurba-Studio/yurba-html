#ifndef YURBA_HTML_CSS_ANIMATION_H
#define YURBA_HTML_CSS_ANIMATION_H

#include <memory>
#include <string>
#include <vector>
#include "css_tokenizer.h"
#include "css_length.h"
#include "string_id.h"

namespace yurba::html
{
    class style;
    class document_container;

    struct easing_function
    {
        enum kind_t
        {
            k_linear,
            k_cubic_bezier,
            k_steps,
        };
        enum step_position_t
        {
            jump_start,
            jump_end,
            jump_none,
            jump_both,
        };
        kind_t          kind = k_cubic_bezier;
        double          x1 = 0.25, y1 = 0.1, x2 = 0.25, y2 = 1; // ease
        int             steps    = 1;
        step_position_t position = jump_end;

        // t in [0, 1]
        double apply(double t) const;
    };
    bool parse_easing_function(const css_token& tok, easing_function& out);

    struct css_transition
    {
        std::string     property = "all"; // lowercase property name or "all"
        double          duration = 0;     // ms
        double          delay    = 0;     // ms
        easing_function easing;
        bool            allow_discrete = false; // transition-behavior
    };

    struct anim_timeline
    {
        enum kind_t
        {
            t_auto, // document timeline
            t_none,
            t_scroll,
            t_view,
            t_named,
        };
        enum axis_t
        {
            a_block,
            a_inline,
            a_y,
            a_x,
        };
        enum scroller_t
        {
            s_nearest,
            s_root,
            s_self,
        };
        kind_t      kind     = t_auto;
        int         axis     = a_block;
        int         scroller = s_nearest;
        std::string name;                 // t_named: dashed ident
        css_length  inset_start, inset_end; // view() only; default auto
        // horizontal writing mode only, so block is y
        bool vertical() const { return axis == a_block || axis == a_y; }
    };
    // normal: the whole timeline
    struct anim_range_edge
    {
        enum name_t
        {
            r_normal,
            r_cover,
            r_contain,
            r_entry,
            r_exit,
            r_entry_crossing,
            r_exit_crossing,
        };
        int        name = r_normal;
        css_length offset; // percentage of the named range, or a length
        bool       has_offset = false;
    };
    // 0 replace, 1 add or accumulate
    int animation_composite(const std::string& keyword);
    bool parse_animation_timelines(const css_token_vector& tokens, std::vector<anim_timeline>& out);
    bool parse_animation_range_edges(const css_token_vector& tokens, bool end, std::vector<anim_range_edge>& out);
    bool parse_animation_range(const css_token_vector& tokens, css_token_vector& starts, css_token_vector& ends);
    // -1 if invalid
    int parse_timeline_axis(const css_token& tok);

    struct css_animation
    {
        enum direction_t
        {
            normal,
            reverse,
            alternate,
            alternate_reverse,
        };
        enum fill_mode_t
        {
            fill_none,
            fill_forwards,
            fill_backwards,
            fill_both,
        };
        std::string     name; // empty for none
        double          duration = 0; // ms
        double          delay    = 0; // ms
        easing_function easing;
        double          iterations = 1; // infinity for `infinite`
        direction_t     direction  = normal;
        fill_mode_t     fill_mode  = fill_none;
        bool            paused     = false;
        int             composite  = 0; // see animation_composite
        anim_timeline   timeline;
        anim_range_edge range_start;
        anim_range_edge range_end;
        bool scroll_driven() const { return timeline.kind != anim_timeline::t_auto; }
    };

    struct keyframe
    {
        float                  offset = 0; // 0..1
        std::shared_ptr<style> declarations;
        // as written, for properties element_animations doesn't animate itself
        std::shared_ptr<const std::vector<std::pair<std::string, std::string>>> written;
    };
    struct keyframes_rule
    {
        using ptr = std::shared_ptr<keyframes_rule>;
        std::vector<keyframe> frames; // sorted by offset
    };
    // nullptr if it has no valid keyframes
    keyframes_rule::ptr parse_keyframes(const css_token_vector& block, const std::string& baseurl,
                                        document_container* container);

    // longhands in declaration order: property, duration, timing-function, delay, behavior; missing values "initial"
    bool parse_transition_shorthand(const css_token_vector& tokens, css_token_vector longhands[5]);
    // name, duration, timing-function, delay, iteration-count, direction, fill-mode, play-state
    bool parse_animation_shorthand(const css_token_vector& tokens, css_token_vector longhands[8]);
    bool is_valid_animation_longhand(string_id name, const css_token_vector& tokens);

    // longhands in the order the shorthand parsers produce
    std::vector<css_transition> compute_transitions(const css_token_vector* longhands);
    std::vector<css_animation>  compute_animations(const css_token_vector* longhands);
} // namespace yurba::html

#endif // YURBA_HTML_CSS_ANIMATION_H
