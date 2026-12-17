// style: valid values, adding declarations, rule sources, logical properties, the longhand parsers.
#include "gradient.h"
#include "html.h"
#include "css_transform.h"
#include "css_filter.h"
#include "css_clip_path.h"
#include "css_border_image.h"
#include "css_animation.h"
#include <cstring>
#include <chrono>
#include "style.h"
#include "css_parser.h"
#include <set>
#include "html_tag.h"
#include "document.h"
#include "document_container.h"
#include "url.h"
#include "internal.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{

    std::map<string_id, css_values> style::m_valid_values = {
        {_display_,                style_display_strings               },
        {__webkit_box_orient_,     box_orient_strings                  },
        {_visibility_,             visibility_strings                  },
        {_position_,               element_position_strings            },
        {_float_,                  element_float_strings               },
        {_clear_,                  element_clear_strings               },
        {_overflow_,               overflow_strings                    },
        {_object_fit_,             object_fit_strings                  },
        {_text_overflow_,          text_overflow_strings               },
        {_appearance_,             appearance_strings                  },
        {_box_sizing_,             box_sizing_strings                  },
        {_mix_blend_mode_,         mix_blend_mode_strings              },
        {_field_sizing_,           field_sizing_strings                },
        {_text_wrap_,              text_wrap_strings                   },
        {_container_type_,         container_type_strings              },
        {_content_visibility_,     content_visibility_strings          },
        {_overflow_anchor_,        overflow_anchor_strings             },

        {_text_align_,             text_align_strings                  },
        {_vertical_align_,         vertical_align_strings              },
        {_word_break_,             word_break_strings                  },
        {_line_break_,             line_break_strings                  },
        {_overflow_wrap_,          overflow_wrap_strings               },
        {_hyphens_,                hyphens_strings                     },
        {_text_orientation_,       text_orientation_strings            },
        {_pointer_events_,         pointer_events_strings              },
        {_user_select_,            user_select_strings                 },
        {_app_region_,             app_region_strings                  },
        {_image_rendering_,        image_rendering_strings             },
        {_table_layout_,           table_layout_strings                },
        {_print_color_adjust_,     print_color_adjust_strings          },
        {_writing_mode_,           writing_mode_strings                },
        {_direction_,              direction_strings                   },
        {_column_fill_,            column_fill_strings                 },
        {_scrollbar_width_,        scrollbar_width_strings             },
        {_column_span_,            column_span_strings                 },
        {_break_inside_,           break_inside_strings                },
        {_break_before_,           break_between_strings               },
        {_break_after_,            break_between_strings               },
        {_column_rule_style_,      border_style_strings                },
        {_outline_style_,          border_style_strings                },
        {_text_transform_,         text_transform_strings              },
        {_white_space_,            white_space_strings                 },

        {_font_style_,             font_style_strings                  },
        {_font_variant_,           font_variant_strings                },
        {_font_weight_,            font_weight_strings                 },

        {_list_style_type_,        list_style_type_strings             },
        {_list_style_position_,    list_style_position_strings         },

        {_border_left_style_,      border_style_strings                },
        {_border_right_style_,     border_style_strings                },
        {_border_top_style_,       border_style_strings                },
        {_border_bottom_style_,    border_style_strings                },
        {_border_collapse_,        border_collapse_strings             },

        {_background_attachment_,  background_attachment_strings       },
        {_background_repeat_,      background_repeat_strings           },
        {_background_clip_,        background_box_strings              },
        {_background_origin_,      background_box_strings              },
        {_background_blend_mode_,  mix_blend_mode_strings              },
        {_mask_repeat_,            background_repeat_strings           },
        {_mask_clip_,              mask_box_strings                    },
        {_mask_origin_,            mask_box_strings                    },
        {_mask_mode_,              mask_mode_strings                   },

        {_flex_direction_,         flex_direction_strings              },
        {_flex_wrap_,              flex_wrap_strings                   },
        {_justify_content_,        flex_justify_content_strings        },
        {_align_content_,          flex_align_content_strings          },
        {_align_items_,            flex_align_items_strings            },
        {_align_self_,             flex_align_items_strings            },

        {_caption_side_,           caption_side_strings                },

        {_text_decoration_style_,  style_text_decoration_style_strings },
        {_text_emphasis_position_, style_text_emphasis_position_strings},

        {_resize_,                 resize_strings                      },
        {_scroll_behavior_,        scroll_behavior_strings             },
        {_isolation_,              isolation_strings                   },
        {_text_rendering_,         text_rendering_strings              },
        {__webkit_font_smoothing_, font_smoothing_strings              },
        {__webkit_user_drag_,      user_drag_strings                   },
        {_backface_visibility_,    backface_visibility_strings         },
        {_transform_style_,        transform_style_strings             },
        {_font_kerning_,           font_kerning_strings                },
        {_font_optical_sizing_,    font_optical_sizing_strings         },
        {_font_variant_caps_,      font_variant_caps_strings           },
        {_font_variant_position_,  font_variant_position_strings       },
        {_font_variant_emoji_,     font_variant_emoji_strings          },
        {_font_synthesis_weight_,  auto_none_strings                   },
        {_font_synthesis_style_,   auto_none_strings                   },
        {_font_synthesis_small_caps_, auto_none_strings                },
        {_overscroll_behavior_x_,  overscroll_behavior_strings         },
        {_overscroll_behavior_y_,  overscroll_behavior_strings         },
        {_overscroll_behavior_inline_, overscroll_behavior_strings     },
        {_overscroll_behavior_block_, overscroll_behavior_strings      },
        {_unicode_bidi_,           unicode_bidi_strings                },
        {_text_decoration_skip_ink_, skip_ink_strings                  },
        {_forced_color_adjust_,    forced_color_adjust_strings         },
        {_speak_,                  speak_strings                       },
        {_scroll_snap_stop_,       scroll_snap_stop_strings            },
        {_white_space_collapse_,   white_space_collapse_strings        },
        {_text_wrap_mode_,         text_wrap_mode_strings              },
        {_text_wrap_style_,        text_wrap_style_strings             },
        {_text_align_last_,        text_align_last_strings             },
        {_box_decoration_break_,   box_decoration_break_strings        },
        {_interpolate_size_,       interpolate_size_strings            },
        {_transform_box_,          transform_box_strings               },
        {__webkit_box_pack_,       box_pack_strings                    },
        {__webkit_box_align_,      box_align_strings                   },
        {__webkit_box_direction_,  box_direction_strings               },
    };

    const css_values* style::keywords(string_id name)
    {
        if(name == _overflow_x_ || name == _overflow_y_) name = _overflow_;
        auto it = m_valid_values.find(name);
        return it == m_valid_values.end() ? nullptr : &it->second;
    }

    std::map<string_id, std::vector<string_id>> shorthands = {
        {_font_,
         {_font_style_, _font_variant_, _font_weight_, _font_size_, _line_height_, _font_family_, _font_variant_caps_,
          _font_variant_ligatures_, _font_variant_numeric_, _font_variant_east_asian_, _font_variant_position_,
          _font_variant_emoji_, _font_variant_alternates_, _font_kerning_, _font_optical_sizing_, _font_feature_settings_,
          _font_stretch_}                                                                                              },

        {_background_,
         {_background_color_, _background_position_x_, _background_position_y_, _background_repeat_,
          _background_attachment_, _background_image_, _background_image_baseurl_, _background_size_,
          _background_origin_, _background_clip_}                                                                     },

        {_mask_,
         {_mask_position_x_, _mask_position_y_, _mask_repeat_, _mask_image_, _mask_image_baseurl_, _mask_size_,
          _mask_origin_, _mask_clip_, _mask_composite_, _mask_mode_}                                                  },

        {_list_style_,      {_list_style_image_, _list_style_image_baseurl_, _list_style_position_, _list_style_type_}},

        {_transition_,
         {_transition_property_, _transition_duration_, _transition_timing_function_, _transition_delay_, _transition_behavior_}},
        {_animation_,
         {_animation_name_, _animation_duration_, _animation_timing_function_, _animation_delay_,
          _animation_iteration_count_, _animation_direction_, _animation_fill_mode_, _animation_play_state_}         },

        {_margin_,          {_margin_top_, _margin_right_, _margin_bottom_, _margin_left_}                            },
        {_padding_,         {_padding_top_, _padding_right_, _padding_bottom_, _padding_left_}                        },
        // listed so a later declaration replaces one with an unsubstituted var()
        {_padding_block_,   {_padding_block_start_, _padding_block_end_}                                              },
        {_padding_inline_,  {_padding_inline_start_, _padding_inline_end_}                                            },
        {_margin_block_,    {_margin_block_start_, _margin_block_end_}                                                },
        {_margin_inline_,   {_margin_inline_start_, _margin_inline_end_}                                              },
        {_inset_,           {_top_, _right_, _bottom_, _left_}                                                        },
        {_inset_block_,     {_inset_block_start_, _inset_block_end_}                                                  },
        {_inset_inline_,    {_inset_inline_start_, _inset_inline_end_}                                                },
        {_border_block_width_,  {_border_block_start_width_, _border_block_end_width_}                                },
        {_border_block_style_,  {_border_block_start_style_, _border_block_end_style_}                                },
        {_border_block_color_,  {_border_block_start_color_, _border_block_end_color_}                                },
        {_border_inline_width_, {_border_inline_start_width_, _border_inline_end_width_}                              },
        {_border_inline_style_, {_border_inline_start_style_, _border_inline_end_style_}                              },
        {_border_inline_color_, {_border_inline_start_color_, _border_inline_end_color_}                              },
        {_border_block_,
         {_border_block_start_width_, _border_block_end_width_, _border_block_start_style_, _border_block_end_style_,
          _border_block_start_color_, _border_block_end_color_}                                                       },
        {_border_inline_,
         {_border_inline_start_width_, _border_inline_end_width_, _border_inline_start_style_,
          _border_inline_end_style_, _border_inline_start_color_, _border_inline_end_color_}                          },

        {_border_width_,    {_border_top_width_, _border_right_width_, _border_bottom_width_, _border_left_width_}    },
        // listed so background-position: inherit (and initial, unset, revert) reach the axes
        {_background_position_, {_background_position_x_, _background_position_y_}},
        {_mask_position_,       {_mask_position_x_, _mask_position_y_}},
        // listed so border-radius: inherit works
        {_border_radius_,
         {_border_top_left_radius_x_, _border_top_left_radius_y_, _border_top_right_radius_x_, _border_top_right_radius_y_,
          _border_bottom_right_radius_x_, _border_bottom_right_radius_y_, _border_bottom_left_radius_x_,
          _border_bottom_left_radius_y_}},
        {_border_top_left_radius_,     {_border_top_left_radius_x_, _border_top_left_radius_y_}},
        {_border_top_right_radius_,    {_border_top_right_radius_x_, _border_top_right_radius_y_}},
        {_border_bottom_right_radius_, {_border_bottom_right_radius_x_, _border_bottom_right_radius_y_}},
        {_border_bottom_left_radius_,  {_border_bottom_left_radius_x_, _border_bottom_left_radius_y_}},
        {_border_style_,    {_border_top_style_, _border_right_style_, _border_bottom_style_, _border_left_style_}    },
        {_border_color_,    {_border_top_color_, _border_right_color_, _border_bottom_color_, _border_left_color_}    },
        {_border_top_,      {_border_top_width_, _border_top_style_, _border_top_color_}                              },
        {_border_right_,    {_border_right_width_, _border_right_style_, _border_right_color_}                        },
        {_border_bottom_,   {_border_bottom_width_, _border_bottom_style_, _border_bottom_color_}                     },
        {_border_left_,     {_border_left_width_, _border_left_style_, _border_left_color_}                           },
        {_border_,
         {_border_top_width_, _border_right_width_, _border_bottom_width_, _border_left_width_, _border_top_style_,
          _border_right_style_, _border_bottom_style_, _border_left_style_, _border_top_color_, _border_right_color_,
          _border_bottom_color_, _border_left_color_}                                                                 },

        {_flex_,            {_flex_grow_, _flex_shrink_, _flex_basis_}                                                },
        {_flex_flow_,       {_flex_direction_, _flex_wrap_}                                                           },

        {_text_decoration_,
         {_text_decoration_color_, _text_decoration_line_, _text_decoration_style_, _text_decoration_thickness_}      },
        {_text_emphasis_,   {_text_emphasis_style_, _text_emphasis_color_}                                            },

        {_white_space_,     {_white_space_collapse_, _text_wrap_mode_}                                                },
        {_text_wrap_,       {_text_wrap_mode_, _text_wrap_style_}                                                     },
        {_overscroll_behavior_, {_overscroll_behavior_x_, _overscroll_behavior_y_}                                    },
        {_font_synthesis_,  {_font_synthesis_weight_, _font_synthesis_style_, _font_synthesis_small_caps_}             },
        {_border_start_start_radius_, {_border_start_start_radius_x_, _border_start_start_radius_y_}                  },
        {_border_start_end_radius_,   {_border_start_end_radius_x_, _border_start_end_radius_y_}                      },
        {_border_end_start_radius_,   {_border_end_start_radius_x_, _border_end_start_radius_y_}                      },
        {_border_end_end_radius_,     {_border_end_end_radius_x_, _border_end_end_radius_y_}                          },
        {_scroll_margin_,   {_scroll_margin_top_, _scroll_margin_right_, _scroll_margin_bottom_, _scroll_margin_left_} },
        {_scroll_margin_block_, {_scroll_margin_top_, _scroll_margin_bottom_}                                         },
        {_scroll_margin_inline_, {_scroll_margin_left_, _scroll_margin_right_}                                        },
        {_scroll_padding_,  {_scroll_padding_top_, _scroll_padding_right_, _scroll_padding_bottom_, _scroll_padding_left_}},
        {_scroll_padding_block_, {_scroll_padding_top_, _scroll_padding_bottom_}                                      },
        {_scroll_padding_inline_, {_scroll_padding_left_, _scroll_padding_right_}                                     },

        {_outline_,         {_outline_style_, _outline_width_, _outline_color_}                                       },
        {_columns_,         {_column_width_, _column_count_}                                                          },
        {_column_rule_,     {_column_rule_width_, _column_rule_style_, _column_rule_color_}                           },
        {_border_spacing_,  {__yurbahtml_border_spacing_x_, __yurbahtml_border_spacing_y_}                            },
        {_border_image_,
         {_border_image_source_, _border_image_slice_, _border_image_width_, _border_image_outset_, _border_image_repeat_,
          _border_image_baseurl_}                                                                                     },
        {_overflow_,        {_overflow_x_, _overflow_y_}                                                              },
        {_gap_,             {_row_gap_, _column_gap_}                                                                 },
        {_grid_gap_,        {_row_gap_, _column_gap_}                                                                 },
        {_place_content_,   {_align_content_, _justify_content_}                                                      },
        {_place_items_,     {_align_items_, _justify_items_}                                                          },
        {_place_self_,      {_align_self_, _justify_self_}                                                            },
        {_page_break_before_, {_break_before_}                                                                        },
        {_page_break_after_,  {_break_after_}                                                                         },
        {_page_break_inside_, {_break_inside_}                                                                        },
        {_grid_row_,        {_grid_row_start_, _grid_row_end_}                                                        },
        {_grid_column_,     {_grid_column_start_, _grid_column_end_}                                                  },
        {_grid_area_,       {_grid_row_start_, _grid_column_start_, _grid_row_end_, _grid_column_end_}                },
        {_grid_template_,   {_grid_template_rows_, _grid_template_columns_, _grid_template_areas_}                    },
        {_grid_,
         {_grid_template_rows_, _grid_template_columns_, _grid_template_areas_, _grid_auto_flow_, _grid_auto_rows_,
          _grid_auto_columns_}                                                                                        },
        {_container_,       {_container_name_, _container_type_}                                                      },
        {_offset_,          {_offset_position_, _offset_path_, _offset_distance_, _offset_rotate_, _offset_anchor_}   },
    };

    void style::add(const std::string& txt, const std::string& baseurl, document_container* container)
    {
        auto tokens = normalize(txt, f_componentize);
        add(tokens, baseurl, container);
    }

    // plain aliases; the caller renames -webkit-mask-*, -transition-* and -animation-*
    static std::string property_alias(const std::string& name)
    {
        static const std::unordered_map<std::string, const char*> aliases = {
            {"-webkit-align-content", "align-content"},
            {"-webkit-align-items", "align-items"},
            {"-webkit-align-self", "align-self"},
            {"-webkit-app-region", "app-region"},
            {"-webkit-appearance", "appearance"},
            {"-webkit-backface-visibility", "backface-visibility"},
            {"-webkit-background-origin", "background-origin"},
            {"-webkit-background-size", "background-size"},
            {"-webkit-border-after", "border-block-end"},
            {"-webkit-border-after-color", "border-block-end-color"},
            {"-webkit-border-after-style", "border-block-end-style"},
            {"-webkit-border-after-width", "border-block-end-width"},
            {"-webkit-border-before", "border-block-start"},
            {"-webkit-border-before-color", "border-block-start-color"},
            {"-webkit-border-before-style", "border-block-start-style"},
            {"-webkit-border-before-width", "border-block-start-width"},
            {"-webkit-border-end", "border-inline-end"},
            {"-webkit-border-end-color", "border-inline-end-color"},
            {"-webkit-border-end-style", "border-inline-end-style"},
            {"-webkit-border-end-width", "border-inline-end-width"},
            {"-webkit-border-start", "border-inline-start"},
            {"-webkit-border-start-color", "border-inline-start-color"},
            {"-webkit-border-start-style", "border-inline-start-style"},
            {"-webkit-border-start-width", "border-inline-start-width"},
            {"-webkit-border-radius", "border-radius"},
            {"-webkit-border-top-left-radius", "border-top-left-radius"},
            {"-webkit-border-top-right-radius", "border-top-right-radius"},
            {"-webkit-border-bottom-left-radius", "border-bottom-left-radius"},
            {"-webkit-border-bottom-right-radius", "border-bottom-right-radius"},
            {"-webkit-border-horizontal-spacing", "-yurbahtml-border-spacing-x"},
            {"-webkit-border-vertical-spacing", "-yurbahtml-border-spacing-y"},
            {"-webkit-box-shadow", "box-shadow"},
            {"-webkit-box-sizing", "box-sizing"},
            {"-webkit-clip-path", "clip-path"},
            {"-webkit-column-count", "column-count"},
            {"-webkit-column-gap", "column-gap"},
            {"-webkit-column-rule", "column-rule"},
            {"-webkit-column-rule-color", "column-rule-color"},
            {"-webkit-column-rule-style", "column-rule-style"},
            {"-webkit-column-rule-width", "column-rule-width"},
            {"-webkit-column-span", "column-span"},
            {"-webkit-column-width", "column-width"},
            {"-webkit-columns", "columns"},
            {"-webkit-flex", "flex"},
            {"-webkit-flex-basis", "flex-basis"},
            {"-webkit-flex-direction", "flex-direction"},
            {"-webkit-flex-flow", "flex-flow"},
            {"-webkit-flex-grow", "flex-grow"},
            {"-webkit-flex-shrink", "flex-shrink"},
            {"-webkit-flex-wrap", "flex-wrap"},
            {"-webkit-font-feature-settings", "font-feature-settings"},
            {"-webkit-hyphenate-character", "hyphenate-character"},
            {"-webkit-justify-content", "justify-content"},
            {"-webkit-logical-height", "block-size"},
            {"-webkit-logical-width", "inline-size"},
            {"-webkit-margin-after", "margin-block-end"},
            {"-webkit-margin-before", "margin-block-start"},
            {"-webkit-margin-end", "margin-inline-end"},
            {"-webkit-margin-start", "margin-inline-start"},
            {"-webkit-max-logical-height", "max-block-size"},
            {"-webkit-max-logical-width", "max-inline-size"},
            {"-webkit-min-logical-height", "min-block-size"},
            {"-webkit-min-logical-width", "min-inline-size"},
            {"-webkit-opacity", "opacity"},
            {"-webkit-order", "order"},
            {"-webkit-padding-after", "padding-block-end"},
            {"-webkit-padding-before", "padding-block-start"},
            {"-webkit-padding-end", "padding-inline-end"},
            {"-webkit-padding-start", "padding-inline-start"},
            {"-webkit-perspective", "perspective"},
            {"-webkit-perspective-origin", "perspective-origin"},
            {"-webkit-text-emphasis", "text-emphasis"},
            {"-webkit-text-emphasis-color", "text-emphasis-color"},
            {"-webkit-text-emphasis-position", "text-emphasis-position"},
            {"-webkit-text-emphasis-style", "text-emphasis-style"},
            {"-webkit-text-size-adjust", "text-size-adjust"},
            {"-webkit-transform", "transform"},
            {"-webkit-transform-origin", "transform-origin"},
            {"-webkit-transform-style", "transform-style"},
            {"-webkit-user-select", "user-select"},
            {"-webkit-box-decoration-break", "box-decoration-break"},
            {"-webkit-column-break-after", "break-after"},
            {"-webkit-column-break-before", "break-before"},
            {"-webkit-column-break-inside", "break-inside"},
        };
        auto it = aliases.find(name);
        return it == aliases.end() ? name : std::string(it->second);
    }

    // CSS-wide keywords and var() are accepted only for known properties
    static bool is_known_property(string_id name)
    {
        switch(name)
        {
        case _background_image_baseurl_:
        case _background_gradient_:
        case _list_style_image_baseurl_:
        case _mask_image_baseurl_:
        case _border_image_baseurl_:
        case _host_:
        case _host_context_:
        case _slotted_:
        case _part_:
        case _slot_:
        case _border_radius_x_:
        case _border_radius_y_:
            return false;
        case _inline_size_:
        case _block_size_:
        case _container_type_:
        case _container_name_:
        case _container_:
        case _aspect_ratio_:
        case _color_scheme_:
        case _all_:
        case _overflow_inline_:
        case _overflow_block_:
            return true;
        default:
            if((name >= _border_top_left_radius_x_ && name <= _border_bottom_left_radius_y_) ||
               (name >= _border_start_start_radius_x_ && name <= _border_end_end_radius_y_))
            {
                return false;
            }
            return name >= _background_ && name < _deg_;
        }
    }

    declaration_source_list parse_declarations_source(const std::string& text)
    {
        declaration_source_list ret;
        raw_declaration::vector decls;
        raw_rule::vector        rules;
        css_parser(normalize(text, f_componentize)).consume_style_block_contents(decls, rules);
        for(auto& decl : decls)
        {
            ret.push_back({decl.name, trim(get_repr(decl.value)), decl.important});
        }
        return ret;
    }

    void style::add(const css_token_vector& tokens, const std::string& baseurl, document_container* container,
                    declaration_source_list* source)
    {
        add(css_token_vector(tokens), baseurl, container, source);
    }

    void style::split(css_token_vector&& tokens, declaration_source_list& source,
                      std::vector<std::shared_ptr<raw_rule>>* nested)
    {
        // freed once the caller packs the source: kept on the scratch heap so it doesn't fragment the pages of the
        // stored selectors and texts
        scratch_scope           scratch;
        raw_declaration::vector decls;
        raw_rule::vector        rules;
        css_parser(std::move(tokens)).consume_style_block_contents(decls, rules);
        if(!rules.empty())
        {
            if(nested) nested->insert(nested->end(), rules.begin(), rules.end());
            else css_parse_error("rule inside a style block");
        }
        source.reserve(source.size() + decls.size());
        // reparse_repr: rule_declarations parses the declarations from this text later
        for(auto& decl : decls) source.push_back({decl.name, trim(reparse_repr(decl.value)), decl.important});
    }

    std::string style::split_packed(css_token_vector&& tokens, std::vector<std::shared_ptr<raw_rule>>* nested)
    {
        // built on the scratch heap as split() does; the result is a copy on the caller's
        std::string out;
        {
            scratch_scope           scratch;
            raw_declaration::vector decls;
            raw_rule::vector        rules;
            css_parser(std::move(tokens)).consume_style_block_contents(decls, rules, &out);
            if(!rules.empty())
            {
                if(nested) nested->insert(nested->end(), rules.begin(), rules.end());
                else css_parse_error("rule inside a style block");
            }
            if(out.empty()) return {};
        }
        return std::string(out);
    }

    void style::add(css_token_vector&& tokens, const std::string& baseurl, document_container* container,
                    declaration_source_list* source, std::vector<std::shared_ptr<raw_rule>>* nested)
    {
        raw_declaration::vector decls;
        raw_rule::vector        rules;
        css_parser(std::move(tokens)).consume_style_block_contents(decls, rules);
        if(!rules.empty())
        {
            if(nested) nested->insert(nested->end(), rules.begin(), rules.end());
            else css_parse_error("rule inside a style block");
        }
        if(decls.empty())
        {
            return;
        }

        for(auto& decl : decls)
        {
            // before remove_whitespace drops the spaces
            if(source) source->push_back({decl.name, trim(get_repr(decl.value)), decl.important});
            if(decl.name.size() > 2 && decl.name[0] == '-' && decl.name[1] == '-')
            {
                // kept as written, minus surrounding spaces, for getComputedStyle
                auto& v = decl.value;
                while(!v.empty() && v.back().type == WHITESPACE) v.pop_back();
                size_t lead = 0;
                while(lead < v.size() && v[lead].type == WHITESPACE) lead++;
                if(lead) v.erase(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(lead));
            } else
            {
                remove_whitespace(decl.value);
            }
            std::string name = decl.name.starts_with("--") ? decl.name : lowcase(decl.name);
            if(name == "-webkit-text-fill-color" || name == "-webkit-text-stroke" || name == "-webkit-text-stroke-width" ||
               name == "-webkit-text-stroke-color" || name == "-webkit-background-clip" || name == "-webkit-filter" ||
               name == "-webkit-print-color-adjust" || name == "-webkit-appearance")
            {
                name = name.substr(8);
            }
            // always breaks a column there
            if(is_one_of(name, "-webkit-column-break-before", "-webkit-column-break-after"))
            {
                for(auto& tok : decl.value)
                {
                    if(tok.ident() == "always") tok = css_token(IDENT, std::string("column"));
                }
            }
            if(!name.empty() && name[0] == '-') name = property_alias(name);
            if(name.starts_with("-webkit-mask"))
            {
                name = name.substr(8);
                if(is_one_of(name, "mask-clip", "mask-origin", "mask"))
                {
                    for(auto& tok : decl.value)
                    {
                        const std::string word = tok.ident();
                        if(is_one_of(word, "border", "padding", "content")) tok = css_token(IDENT, word + "-box");
                    }
                }
                s_webkit_mask = true;
                add_property(_id(name), decl.value, baseurl, decl.important, container);
                s_webkit_mask = false;
                continue;
            }
            for(const char* prefix : {"-webkit-", "-moz-", "-o-"})
            {
                size_t len = strlen(prefix);
                if(name.compare(0, len, prefix) == 0 &&
                   (name.compare(len, 10, "transition") == 0 || name.compare(len, 9, "animation") == 0))
                {
                    name = name.substr(len);
                }
            }
            add_property(_id(name), decl.value, baseurl, decl.important, container);
        }
    }

    // Each declaration: '!' if important or ' ', the name, NUL, the value, NUL. The tokenizer replaced NULs.
    std::string pack_declarations(const declaration_source_list& decls)
    {
        size_t size = 0;
        for(const auto& d : decls) size += d.name.size() + d.value.size() + 3;
        std::string out;
        out.reserve(size);
        for(const auto& d : decls)
        {
            out += d.important ? '!' : ' ';
            out += d.name;
            out += '\0';
            out += d.value;
            out += '\0';
        }
        return out;
    }

    std::string rule_source::selector() const
    {
        return packed.substr(0, packed.find('\0'));
    }

    declaration_source_list rule_source::declarations() const
    {
        declaration_source_list out;
        size_t                  pos = packed.find('\0');
        if(pos == std::string::npos) return out;
        pos++;
        while(pos < packed.size())
        {
            declaration_source d;
            d.important      = packed[pos++] == '!';
            size_t name_end  = packed.find('\0', pos);
            if(name_end == std::string::npos) break;
            d.name           = packed.substr(pos, name_end - pos);
            size_t value_end = packed.find('\0', name_end + 1);
            if(value_end == std::string::npos) break;
            d.value = packed.substr(name_end + 1, value_end - name_end - 1);
            out.push_back(std::move(d));
            pos = value_end + 1;
        }
        return out;
    }

    const std::string& rule_source::url() const
    {
        static const std::string none;
        return url_text ? *url_text : none;
    }

    const std::string& rule_source::media() const
    {
        static const std::string none;
        return media_text ? *media_text : none;
    }

    void rule_source::set_selector(const std::string& text)
    {
        size_t pos = packed.find('\0');
        packed     = text + '\0' + (pos == std::string::npos ? std::string() : packed.substr(pos + 1));
    }

    void rule_source::set_declarations(const declaration_source_list& decls)
    {
        packed = selector() + '\0' + pack_declarations(decls);
    }

    bool is_var_function(const css_token& tok)
    {
        if(tok.type != CV_FUNCTION) return false;
        const std::string& n = tok.name();
        return n.size() == 3 && (n[0] | 0x20) == 'v' && (n[1] | 0x20) == 'a' && (n[2] | 0x20) == 'r';
    }

    // re-parsed after var() substitution without the sheet, so url()s are resolved now
    template <class Tokens> static void resolve_urls(Tokens& tokens, const url& base)
    {
        auto absolute = [&base](std::string& ref) {
            if(ref.empty() || ref[0] == '#') return;
            ref = resolve(base, url(ref)).str();
        };
        for(auto& tok : tokens)
        {
            if(tok.type == URL)
            {
                absolute(tok.str());
            } else if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "url")
            {
                for(auto& arg : tok.value)
                {
                    if(arg.type == STRING)
                    {
                        absolute(arg.str());
                        break;
                    }
                }
            } else if(tok.is_component_value())
            {
                resolve_urls(tok.value, base);
            }
        }
    }

    bool has_var(const css_token_vector& tokens)
    {
        for(auto& tok : tokens)
        {
            if(is_var_function(tok))
            {
                return true;
            }
            if(tok.is_component_value() && has_var(tok.value))
            {
                return true;
            }
        }
        return false;
    }

    static bool is_env_function(const css_token& tok)
    {
        return tok.type == CV_FUNCTION && lowcase(tok.name()) == "env";
    }

    static bool has_env(const css_token_vector& tokens)
    {
        for(auto& tok : tokens)
        {
            if(is_env_function(tok) || (tok.is_component_value() && has_env(tok.value))) return true;
        }
        return false;
    }

    // safe areas and the keyboard are 0px; other names need the fallback
    static bool substitute_env(const css_token_vector& tokens, css_token_vector& out)
    {
        for(const auto& tok : tokens)
        {
            if(is_env_function(tok))
            {
                const auto& args = tok.value;
                size_t      i    = 0;
                while(i < args.size() && args[i].type == WHITESPACE) i++;
                if(i >= args.size() || args[i].type != IDENT) return false;
                std::string var = args[i].name();
                size_t      comma = i + 1;
                while(comma < args.size() && args[comma].type != COMMA) comma++;
                static const char* zero[] = {"safe-area-inset-top", "safe-area-inset-right", "safe-area-inset-bottom",
                                             "safe-area-inset-left", "safe-area-max-inset-top", "safe-area-max-inset-right",
                                             "safe-area-max-inset-bottom", "safe-area-max-inset-left", "keyboard-inset-top",
                                             "keyboard-inset-right", "keyboard-inset-bottom", "keyboard-inset-left",
                                             "keyboard-inset-width", "keyboard-inset-height"};
                if(std::any_of(std::begin(zero), std::end(zero), [&](const char* z) { return var == z; }))
                {
                    static const css_token_vector zero_px = normalize("0px", f_componentize | f_remove_whitespace);
                    out.insert(out.end(), zero_px.begin(), zero_px.end());
                } else if(comma < args.size())
                {
                    css_token_vector fallback(args.begin() + static_cast<std::ptrdiff_t>(comma) + 1, args.end());
                    if(!substitute_env(fallback, out)) return false;
                } else
                {
                    return false;
                }
                continue;
            }
            if(tok.is_component_value() && has_env(tok.value))
            {
                css_token copy = tok;
                copy.value.clear();
                if(!substitute_env(tok.value, copy.value.vec())) return false;
                out.push_back(copy);
                continue;
            }
            out.push_back(tok);
        }
        return true;
    }

    void style::revert_property(string_id name, bool important)
    {
        auto atomic_properties = at(shorthands, name);
        if(!atomic_properties.empty())
        {
            for(auto atomic : atomic_properties) revert_property(atomic, important);
            return;
        }
        property_value value(unset(), important);
        value.m_revert = true;
        add_parsed_property(name, value);
    }

    void style::inherit_property(string_id name, bool important)
    {
        auto atomic_properties = at(shorthands, name);
        if(!atomic_properties.empty())
        {
            for(auto atomic : atomic_properties)
            {
                add_parsed_property(atomic, property_value(inherit(), important));
            }
        } else
        {
            add_parsed_property(name, property_value(inherit(), important));
        }
    }

    void style::add_length_property(string_id name, const css_token& val, const css_values& keywords, int options,
                                    bool important)
    {
        css_length length;
        if(length.from_token(val, options, keywords))
        {
            add_parsed_property(name, property_value(length, important));
        }
    }

    // logical properties are parsed as horizontal-tb physical ones, then stored as logical
    string_id physical_property(string_id name)
    {
        switch(name)
        {
        case _word_wrap_:                  return _overflow_wrap_;
        case __webkit_hyphens_:            return _hyphens_;
        case __webkit_text_orientation_:   return _text_orientation_;
        case _margin_inline_start_:        return _margin_left_;
        case _margin_inline_end_:          return _margin_right_;
        case _margin_block_start_:         return _margin_top_;
        case _margin_block_end_:           return _margin_bottom_;
        case _padding_inline_start_:       return _padding_left_;
        case _padding_inline_end_:         return _padding_right_;
        case _padding_block_start_:        return _padding_top_;
        case _padding_block_end_:          return _padding_bottom_;
        case _inset_inline_start_:         return _left_;
        case _inset_inline_end_:           return _right_;
        case _inset_block_start_:          return _top_;
        case _inset_block_end_:            return _bottom_;
        case _contain_intrinsic_inline_size_: return _contain_intrinsic_width_;
        case _contain_intrinsic_block_size_:  return _contain_intrinsic_height_;
        case _border_inline_start_:        return _border_left_;
        case _border_inline_end_:          return _border_right_;
        case _border_block_start_:         return _border_top_;
        case _border_block_end_:           return _border_bottom_;
        case _border_inline_start_width_:  return _border_left_width_;
        case _border_inline_start_style_:  return _border_left_style_;
        case _border_inline_start_color_:  return _border_left_color_;
        case _border_inline_end_width_:    return _border_right_width_;
        case _border_inline_end_style_:    return _border_right_style_;
        case _border_inline_end_color_:    return _border_right_color_;
        case _border_block_start_width_:   return _border_top_width_;
        case _border_block_start_style_:   return _border_top_style_;
        case _border_block_start_color_:   return _border_top_color_;
        case _border_block_end_width_:     return _border_bottom_width_;
        case _border_block_end_style_:     return _border_bottom_style_;
        case _border_block_end_color_:     return _border_bottom_color_;
        case _inline_size_:                return _width_;
        case _block_size_:                 return _height_;
        case _min_inline_size_:            return _min_width_;
        case _min_block_size_:             return _min_height_;
        case _overflow_inline_:            return _overflow_x_;
        case _overflow_block_:             return _overflow_y_;
        case _max_inline_size_:            return _max_width_;
        case _max_block_size_:             return _max_height_;
        default:                           return name;
        }
    }

    bool is_logical_declaration(string_id name)
    {
        switch(name)
        {
        case _margin_inline_: case _margin_block_: case _padding_inline_: case _padding_block_:
        case _inset_inline_: case _inset_block_: case _border_inline_: case _border_block_:
        case _border_inline_width_: case _border_inline_style_: case _border_inline_color_:
        case _border_block_width_: case _border_block_style_: case _border_block_color_:
        case _border_inline_start_: case _border_inline_end_: case _border_block_start_: case _border_block_end_:
            return true;
        default:
            break;
        }
        string_id p = physical_property(name);
        return p != name && name != _word_wrap_ && name != __webkit_hyphens_ && name != __webkit_text_orientation_;
    }

    string_id logical_rename(string_id name)
    {
        switch(name)
        {
        case _margin_left_:         return _margin_inline_start_;
        case _margin_right_:        return _margin_inline_end_;
        case _margin_top_:          return _margin_block_start_;
        case _margin_bottom_:       return _margin_block_end_;
        case _padding_left_:        return _padding_inline_start_;
        case _padding_right_:       return _padding_inline_end_;
        case _padding_top_:         return _padding_block_start_;
        case _padding_bottom_:      return _padding_block_end_;
        case _left_:                return _inset_inline_start_;
        case _right_:               return _inset_inline_end_;
        case _top_:                 return _inset_block_start_;
        case _bottom_:              return _inset_block_end_;
        case _border_left_width_:   return _border_inline_start_width_;
        case _border_left_style_:   return _border_inline_start_style_;
        case _border_left_color_:   return _border_inline_start_color_;
        case _border_right_width_:  return _border_inline_end_width_;
        case _border_right_style_:  return _border_inline_end_style_;
        case _border_right_color_:  return _border_inline_end_color_;
        case _border_top_width_:    return _border_block_start_width_;
        case _border_top_style_:    return _border_block_start_style_;
        case _border_top_color_:    return _border_block_start_color_;
        case _border_bottom_width_: return _border_block_end_width_;
        case _border_bottom_style_: return _border_block_end_style_;
        case _border_bottom_color_: return _border_block_end_color_;
        case _width_:               return _inline_size_;
        case _height_:              return _block_size_;
        case _min_width_:           return _min_inline_size_;
        case _min_height_:          return _min_block_size_;
        case _overflow_x_:          return _overflow_inline_;
        case _overflow_y_:          return _overflow_block_;
        case _max_width_:           return _max_inline_size_;
        case _max_height_:          return _max_block_size_;
        default:                    return name;
        }
    }

    string_id style::logical_counterpart(string_id name, int wm, bool rtl)
    {
        int side = -1; // 0 top, 1 right, 2 bottom, 3 left
        const string_id* group = nullptr;
        static const string_id margins[] = {_margin_inline_start_, _margin_inline_end_, _margin_block_start_, _margin_block_end_};
        static const string_id paddings[] = {_padding_inline_start_, _padding_inline_end_, _padding_block_start_, _padding_block_end_};
        static const string_id insets[] = {_inset_inline_start_, _inset_inline_end_, _inset_block_start_, _inset_block_end_};
        static const string_id widths[] = {_border_inline_start_width_, _border_inline_end_width_, _border_block_start_width_, _border_block_end_width_};
        static const string_id styles[] = {_border_inline_start_style_, _border_inline_end_style_, _border_block_start_style_, _border_block_end_style_};
        static const string_id colors[] = {_border_inline_start_color_, _border_inline_end_color_, _border_block_start_color_, _border_block_end_color_};
        switch(name)
        {
        case _margin_top_: side = 0; group = margins; break;
        case _margin_right_: side = 1; group = margins; break;
        case _margin_bottom_: side = 2; group = margins; break;
        case _margin_left_: side = 3; group = margins; break;
        case _padding_top_: side = 0; group = paddings; break;
        case _padding_right_: side = 1; group = paddings; break;
        case _padding_bottom_: side = 2; group = paddings; break;
        case _padding_left_: side = 3; group = paddings; break;
        case _top_: side = 0; group = insets; break;
        case _right_: side = 1; group = insets; break;
        case _bottom_: side = 2; group = insets; break;
        case _left_: side = 3; group = insets; break;
        case _border_top_width_: side = 0; group = widths; break;
        case _border_right_width_: side = 1; group = widths; break;
        case _border_bottom_width_: side = 2; group = widths; break;
        case _border_left_width_: side = 3; group = widths; break;
        case _border_top_style_: side = 0; group = styles; break;
        case _border_right_style_: side = 1; group = styles; break;
        case _border_bottom_style_: side = 2; group = styles; break;
        case _border_left_style_: side = 3; group = styles; break;
        case _border_top_color_: side = 0; group = colors; break;
        case _border_right_color_: side = 1; group = colors; break;
        case _border_bottom_color_: side = 2; group = colors; break;
        case _border_left_color_: side = 3; group = colors; break;
        case _border_top_left_radius_x_: case _border_top_right_radius_x_: case _border_bottom_right_radius_x_:
        case _border_bottom_left_radius_x_: case _border_top_left_radius_y_: case _border_top_right_radius_y_:
        case _border_bottom_right_radius_y_: case _border_bottom_left_radius_y_:
            break;
        case _width_: case _height_: case _min_width_: case _min_height_: case _max_width_: case _max_height_:
            {
                bool vertical = wm != writing_mode_horizontal_tb;
                bool width    = name == _width_ || name == _min_width_ || name == _max_width_;
                bool inl      = width != vertical;
                if(name == _width_ || name == _height_) return inl ? _inline_size_ : _block_size_;
                if(name == _min_width_ || name == _min_height_) return inl ? _min_inline_size_ : _min_block_size_;
                return inl ? _max_inline_size_ : _max_block_size_;
            }
        case _overflow_x_: case _overflow_y_:
            return (name == _overflow_x_) == (wm == writing_mode_horizontal_tb) ? _overflow_inline_ : _overflow_block_;
        default:
            return empty_id;
        }
        // Physical sides of inline-start, inline-end, block-start, block-end.
        int map[4];
        switch(wm)
        {
        case writing_mode_vertical_rl:
        case writing_mode_sideways_rl: map[0] = 0; map[1] = 2; map[2] = 1; map[3] = 3; break;
        case writing_mode_vertical_lr: map[0] = 0; map[1] = 2; map[2] = 3; map[3] = 1; break;
        case writing_mode_sideways_lr: map[0] = 2; map[1] = 0; map[2] = 3; map[3] = 1; break;
        default:                       map[0] = 3; map[1] = 1; map[2] = 0; map[3] = 2; break;
        }
        if(rtl) std::swap(map[0], map[1]);
        if(name >= _border_top_left_radius_x_ && name <= _border_bottom_left_radius_y_)
        {
            // a physical corner maps to the logical one of its block and inline sides
            const bool y      = name >= _border_top_left_radius_y_;
            const int  corner = y ? name - _border_top_left_radius_y_ : name - _border_top_left_radius_x_; // tl tr br bl
            const int  v      = corner < 2 ? 0 : 2;
            const int  h      = corner == 0 || corner == 3 ? 3 : 1;
            for(int b = 2; b < 4; b++)
            {
                for(int i = 0; i < 2; i++)
                {
                    if((map[b] == v && map[i] == h) || (map[b] == h && map[i] == v))
                    {
                        int logical = (b - 2) * 2 + i; // start-start, start-end, end-start, end-end
                        return string_id((y ? _border_start_start_radius_y_ : _border_start_start_radius_x_) + logical);
                    }
                }
            }
            return empty_id;
        }
        for(int k = 0; k < 4; k++)
        {
            if(map[k] == side) return group[k];
        }
        return empty_id;
    }

    bool style::beats(const property_value& a, const property_value& b)
    {
        if(a.m_important != b.m_important) return a.m_important;
        if(a.m_cascade != b.m_cascade) return a.m_important ? a.m_cascade < b.m_cascade : a.m_cascade > b.m_cascade;
        return a.m_order > b.m_order;
    }

    bool parse_border_helper(const css_token_vector& tokens, document_container* container, css_length& width,
                             border_style& style, web_color& color);

    style::drop_hook style::s_drop_hook = nullptr;

    // value has all whitespace tokens removed, nested ones too
    // <font-width-css3>, font-stretch's keywords and the only widths the font shorthand takes
    std::optional<float> font_width_keyword(const std::string& ident)
    {
        static const std::pair<const char*, float> keywords[] = {
            {"normal", 100.0f},        {"ultra-condensed", 50.0f}, {"extra-condensed", 62.5f},
            {"condensed", 75.0f},      {"semi-condensed", 87.5f},  {"semi-expanded", 112.5f},
            {"expanded", 125.0f},      {"extra-expanded", 150.0f}, {"ultra-expanded", 200.0f}};
        for(const auto& k : keywords)
        {
            if(ident == k.first) return k.second;
        }
        return std::nullopt;
    }

    void style::add_property(string_id name, const css_token_vector& value, const std::string& baseurl, bool important,
                             document_container* container)
    {
        // the hook sees declarations, not a shorthand's longhands
        static thread_local int depth = 0;
        if(!s_drop_hook || depth > 0)
        {
            add_property_impl(name, value, baseurl, important, container);
            return;
        }
        unsigned before = m_add_calls;
        depth++;
        add_property_impl(name, value, baseurl, important, container);
        depth--;
        const std::string& prop = _s(name);
        if(m_add_calls == before && !prop.starts_with("--"))
        {
            s_drop_hook(prop, get_repr(value, 0, -1, true), name >= _deg_);
        }
    }

    // a list-style-type this engine has no list of its own for: a counter style's name or symbols()
    bool is_counter_style(const css_token& tok)
    {
        if(tok.type == CV_FUNCTION) return lowcase(tok.name()) == "symbols" && !tok.value.empty();
        return tok.type == IDENT && tok.ident() != "default" && !css_values(list_style_type_strings).has(tok.ident());
    }

    static bool is_angle(const css_token& tok)
    {
        if(tok.type == DIMENSION) return is_one_of(lowcase(tok.unit()), "deg", "grad", "rad", "turn");
        if(tok.type != CV_FUNCTION || !is_one_of(lowcase(tok.name()), "calc", "min", "max", "clamp")) return false;
        std::function<bool(const css_token_vector&)> any = [&](const css_token_vector& list) {
            return std::ranges::any_of(list, [&](const css_token& t) {
                return t.type == DIMENSION ? is_angle(t) : t.is_component_value() && any(t.value);
            });
        };
        return any(tok.value);
    }

    // [ <ray()> | <url> | <basic-shape> ] || <coord-box>, or none
    bool is_offset_path(const css_token_vector& tokens)
    {
        if(tokens.size() == 1 && tokens[0].ident() == "none") return true;
        bool shape = false, box = false;
        for(const auto& tok : tokens)
        {
            if(tok.type == IDENT)
            {
                if(box || !is_one_of(tok.ident(), "content-box", "padding-box", "border-box", "fill-box", "stroke-box", "view-box"))
                    return false;
                box = true;
                continue;
            }
            if(shape || (tok.type != URL && tok.type != CV_FUNCTION)) return false;
            shape = true;
            if(tok.type == URL || is_one_of(lowcase(tok.name()), "url", "src")) continue;
            const std::string name = lowcase(tok.name());
            if(name == "path")
            {
                if(tok.value.size() != 1 || tok.value[0].type != STRING || trim(tok.value[0].str()).empty()) return false;
            } else if(name == "ray")
            {
                if(std::ranges::count_if(tok.value.get(), is_angle) != 1) return false;
            } else if(name != "shape")
            {
                css_clip_path path;
                if(!parse_clip_path({tok}, path)) return false;
            }
        }
        return shape || box;
    }

    // [ auto | reverse ] || <angle>
    bool is_offset_rotate(const css_token_vector& tokens)
    {
        if(tokens.empty() || tokens.size() > 2) return false;
        int words = 0, angles = 0;
        for(const auto& tok : tokens)
        {
            if(is_one_of(tok.ident(), "auto", "reverse")) words++;
            else if(is_angle(tok)) angles++;
            else return false;
        }
        return words < 2 && angles < 2;
    }

    // a grid line is auto, a name, or an integer and a name with span before or after them; calc() is folded
    bool parse_grid_line(css_token_vector& tokens)
    {
        if(tokens.empty() || tokens.size() > 3) return false;
        if(tokens.size() == 1 && tokens[0].ident() == "auto") return true;
        int  numbers = 0, names = 0;
        bool span = false;
        for(size_t i = 0; i < tokens.size(); i++)
        {
            css_token& tok = tokens[i];
            if(tok.type == CV_FUNCTION)
            {
                css_length l;
                if(!l.from_token(tok, f_integer)) return false;
                const float value  = l.calc() ? l.calc()->eval([](float v, css_units) { return v; }) : l.val();
                const int   number = static_cast<int>(std::lround(value));
                tok = css_token(NUMBER, static_cast<float>(number), css_number_integer, std::to_string(number));
            }
            if(tok.type == IDENT)
            {
                if(tok.ident() == "span")
                {
                    if(span || (i != 0 && i + 1 != tokens.size())) return false;
                    span = true;
                } else if(tok.ident() == "auto") return false;
                else names++;
            } else
            {
                if(tok.type != NUMBER || tok.n.number_type != css_number_integer || tok.n.number == 0) return false;
                numbers++;
            }
        }
        if(span && std::ranges::any_of(tokens, [](const css_token& t) { return t.type == NUMBER && t.n.number < 0; })) return false;
        return numbers < 2 && names < 2 && numbers + names > 0;
    }

    // repeat-x | repeat-y | [ repeat | space | round | no-repeat ]{1,2} from tokens[index] on; index goes past it
    bool parse_repeat_style(const css_token_vector& tokens, int& index, int& out)
    {
        if(parse_keyword(at(tokens, index), out, background_repeat_strings) &&
           is_one_of(out, background_repeat_repeat_x, background_repeat_repeat_y))
        {
            index++;
            return true;
        }
        const css_values pair(background_repeat_pair_strings);
        auto             x = pair.value_index(at(tokens, index).ident());
        if(!x) return false;
        auto y = pair.value_index(at(tokens, index + 1).ident());
        index += y ? 2 : 1;
        if(!y) y = x;
        const bool none_x = *x == 3, none_y = *y == 3;
        out = none_x ? (none_y ? background_repeat_no_repeat : background_repeat_repeat_y)
                     : (none_y ? background_repeat_repeat_x : background_repeat_repeat);
        // space and round are drawn as repeat
        if(is_one_of(*x, 1, 2) || is_one_of(*y, 1, 2)) out |= (*x + 1) << 4 | (*y + 1) << 8;
        return true;
    }

    void style::add_property_impl(string_id name, const css_token_vector& value, const std::string& baseurl, bool important,
                                  document_container* container)
    {
        if(value.empty() && !_s(name).starts_with("--"))
        {
            return;
        }
        // a custom property keeps env(); the property using its value substitutes it
        if(has_env(value) && !_s(name).starts_with("--"))
        {
            css_token_vector substituted;
            if(substitute_env(value, substituted))
            {
                add_property_impl(name, substituted, baseurl, important, container);
            }
            return;
        }

        // Chrome 158 takes flow-start and flow-end in the alignment properties: flex-start and flex-end here
        if(is_one_of(name, _justify_content_, _align_content_, _align_items_, _align_self_, _justify_items_, _justify_self_,
                     _place_content_, _place_items_, _place_self_) &&
           std::ranges::any_of(value, [](const css_token& t) { return t.type == IDENT && (t.ident() == "flow-start" || t.ident() == "flow-end"); }))
        {
            css_token_vector aliased = value;
            for(auto& t : aliased)
            {
                if(t.type != IDENT) continue;
                if(t.ident() == "flow-start") t = css_token(IDENT, std::string("flex-start"));
                else if(t.ident() == "flow-end") t = css_token(IDENT, std::string("flex-end"));
            }
            add_property_impl(name, aliased, baseurl, important, container);
            return;
        }
        struct logical_scope
        {
            bool saved = s_logical_declaration;
            explicit logical_scope(bool on) { s_logical_declaration = on; }
            ~logical_scope() { s_logical_declaration = saved; }
        } logical(is_logical_declaration(name));
        name = physical_property(name);
        if(!is_known_property(name) && !_s(name).starts_with("--"))
        {
            return;
        }
        if(has_var(value))
        {
            if(!baseurl.empty() && !_s(name).starts_with("--"))
            {
                css_token_vector resolved = value;
                resolve_urls(resolved, url(baseurl));
                return add_parsed_property(name, property_value(resolved, important, true));
            }
            return add_parsed_property(name, property_value(value, important, true));
        }

        css_token val = value.size() == 1 ? value[0] : css_token();
        std::string ident = val.ident();
        if(name == _position_ && ident == "-webkit-sticky")
        {
            ident = "sticky";
        }
        // mirrored into a custom property the master style's checkboxes use
        if(name == _accent_color_ && ident != "auto")
        {
            add_property(_id("--yh-accent-color"), value, baseurl, important, container);
        }

        if(name == _all_)
        {
            for(int id = _background_; id < _deg_; id++)
            {
                // all doesn't reset direction and unicode-bidi
                if(id == _direction_ || id == _unicode_bidi_) continue;
                if(ident == "inherit") add_parsed_property(string_id(id), property_value(inherit(), important));
                else if(ident == "initial") add_parsed_property(string_id(id), property_value(initial(), important));
                else if(ident == "revert") revert_property(string_id(id), important);
                else if(is_one_of(ident, "unset", "revert-layer"))
                    add_parsed_property(string_id(id), property_value(unset(), important));
            }
            return;
        }
        if(ident == "inherit")
        {
            return inherit_property(name, important);
        }
        if(!_s(name).starts_with("--"))
        {
            if(ident == "initial")
            {
                return keyword_property(name, initial(), important);
            }
            if(ident == "revert")
            {
                return revert_property(name, important);
            }
            if(ident == "unset" || ident == "revert-layer")
            {
                return keyword_property(name, unset(), important);
            }
        }

        if(name == _vertical_align_ && value.size() == 1 && !css_values(vertical_align_strings).has(ident))
        {
            return add_length_property(name, val, css_values(), f_length_percentage, important);
        }
        if(name == _list_style_type_ && val.type == STRING)
        {
            return add_parsed_property(name, property_value(val.str(), important));
        }
        if(name == _unicode_bidi_ && ident.starts_with("-webkit-"))
        {
            ident = ident.substr(8);
        }
        // @counter-style isn't supported: an unknown style is drawn as decimal and kept by its name
        if(name == _list_style_type_ && is_counter_style(val))
        {
            return add_parsed_property(name, property_value(value, important));
        }
        if(name == _display_ && (ident == "-webkit-flex" || ident == "-webkit-inline-flex"))
        {
            ident = ident.substr(8);
        }
        // display: <outside> <inside> (and list-item with them) is the long form of the one-word values
        if(name == _display_ && (value.size() == 2 || value.size() == 3))
        {
            std::string outside, inside;
            bool        list_item = false, valid = true;
            for(const auto& tok : value)
            {
                std::string word = tok.ident();
                if(is_one_of(word, "block", "inline") && outside.empty()) outside = word;
                else if(is_one_of(word, "flow", "flow-root", "table", "flex", "grid") && inside.empty()) inside = word;
                else if(word == "list-item" && !list_item) list_item = true;
                else valid = false;
            }
            if(!valid || (value.size() == 3 && !list_item)) return;
            if(list_item)
            {
                // an inline list item is not laid out here: it stays a block-level one
                if(!is_one_of(inside, "", "flow", "flow-root")) return;
                ident = "list-item";
            } else if(outside.empty() || inside.empty())
            {
                return;
            } else if(inside == "flow") ident = outside;
            else if(inside == "flow-root") ident = outside == "inline" ? "inline-block" : "flow-root";
            else ident = outside == "inline" ? "inline-" + inside : inside;
        }
        if((name == _outline_style_ && ident == "hidden") ||
           (is_one_of(name, _break_before_, _break_after_) && is_one_of(ident, "always", "all", "region", "avoid-region")) ||
           (name == _break_inside_ && ident == "avoid-region"))
        {
            return;
        }
        if(name == _outline_style_ && ident == "auto")
        {
            return add_parsed_property(name, property_value(outline_style_auto, important));
        }
        int content_safe = 0;
        if((name == _justify_content_ || name == _align_content_) && value.size() == 2 &&
           is_one_of(value[0].ident(), "safe", "unsafe"))
        {
            ident = value[1].ident();
            if(value[0].ident() == "safe") content_safe = content_position_safe;
        }
        if(name == _align_content_ && ident == "normal")
        {
            ident = "stretch";
        }
        // oblique is italic: DirectWrite matches oblique faces as italic
        if(name == _font_style_ && !value.empty() && value.size() <= 2 && value[0].ident() == "oblique")
        {
            if(value.size() == 1) ident = "italic";
            else if(value[1].type == DIMENSION && lowcase(value[1].unit()) == "deg" && std::abs(value[1].n.number) <= 90)
            {
                ident = value[1].n.number == 0 ? "normal" : "italic";
            }
        }

        int         idx[4];
        web_color   clr[4];
        css_length  len[4];
        std::string str;

        switch(name)
        {
        case _display_:
        case _visibility_:
        case _position_:
        case _float_:
        case _clear_:
        case _appearance_:
        case _box_sizing_:
        case _mix_blend_mode_:
        case _field_sizing_:
        case __webkit_box_orient_:
        case _content_visibility_:
        case _overflow_anchor_:
        case _object_fit_:
        case _text_overflow_:
        case _word_break_:
        case _line_break_:
        case _overflow_wrap_:
        case _pointer_events_:
        case _user_select_:
        case _app_region_:
        case _image_rendering_:
        case _table_layout_:
        case _print_color_adjust_:
        case _writing_mode_:
        case _direction_:
        case _column_fill_:
        case _scrollbar_width_:
        case _column_span_:
        case _break_inside_:
        case _break_before_:
        case _break_after_:
        case _column_rule_style_:
        case _hyphens_:
        case _text_orientation_:
        case _resize_:
        case _scroll_behavior_:
        case _isolation_:
        case _text_rendering_:
        case __webkit_font_smoothing_:
        case __webkit_user_drag_:
        case _backface_visibility_:
        case _transform_style_:
        case _font_kerning_:
        case _font_optical_sizing_:
        case _font_variant_caps_:
        case _font_variant_position_:
        case _font_variant_emoji_:
        case _font_synthesis_weight_:
        case _font_synthesis_style_:
        case _font_synthesis_small_caps_:
        case _overscroll_behavior_x_:
        case _overscroll_behavior_y_:
        case _overscroll_behavior_inline_:
        case _overscroll_behavior_block_:
        case _unicode_bidi_:
        case _text_decoration_skip_ink_:
        case _forced_color_adjust_:
        case _speak_:
        case _scroll_snap_stop_:
        case _white_space_collapse_:
        case _text_wrap_mode_:
        case _text_align_last_:
        case _box_decoration_break_:
        case _interpolate_size_:
        case _transform_box_:
        case __webkit_box_pack_:
        case __webkit_box_align_:
        case __webkit_box_direction_:

        case _text_align_:
        case _vertical_align_:
        case _text_transform_:

        case _font_style_:
        case _text_decoration_style_:

        case _list_style_type_:
        case _list_style_position_:

        case _outline_style_:
        case _border_top_style_:
        case _border_bottom_style_:
        case _border_left_style_:
        case _border_right_style_:
        case _border_collapse_:

        case _flex_direction_:
        case _flex_wrap_:
        case _justify_content_:
        case _align_content_:

        case _caption_side_:

            if(auto index = m_valid_values.at(name).value_index(ident); index.has_value())
            {
                add_parsed_property(name, property_value(*index | content_safe, important));
            }
            break;

        case _overflow_:
        case _overflow_x_:
        case _overflow_y_:
            if(value.size() == 1 || (name == _overflow_ && value.size() == 2))
            {
                int  values[2];
                bool ok = true;
                for(size_t i = 0; i < value.size(); i++)
                {
                    std::string kw = value[i].ident();
                    if(kw == "overlay") kw = "auto";
                    auto index = css_values(overflow_strings).value_index(kw);
                    ok         = ok && index.has_value();
                    if(index.has_value()) values[i] = *index;
                }
                if(!ok) break;
                if(value.size() == 1) values[1] = values[0];
                if(name != _overflow_y_) add_parsed_property(_overflow_x_, property_value(values[0], important));
                if(name != _overflow_x_)
                    add_parsed_property(_overflow_y_, property_value(values[name == _overflow_ ? 1 : 0], important));
            }
            break;

        case _z_index_:
            {
                constexpr auto auto_val = split_css_values<1>("auto");
                return add_length_property(name, val, auto_val, f_integer, important);
            }

        case _tab_size_:
            return add_length_property(name, val, css_values(), f_number | f_length | f_positive, important);

        case _orphans_:
        case _widows_:
            return add_length_property(name, val, css_values(), f_integer | f_positive, important);

        case _text_indent_:
            return add_length_property(name, val, css_values(), f_length_percentage, important);

        case _word_spacing_:
        case _letter_spacing_:
            {
                constexpr auto normal_val = split_css_values<1>("normal");
                return add_length_property(name, val, normal_val, f_length_percentage, important);
            }

        case _outline_offset_:
            return add_length_property(name, val, css_values(), f_length, important);

        case _padding_left_:
        case _padding_right_:
        case _padding_top_:
        case _padding_bottom_:
            return add_length_property(name, val, css_values(), f_length_percentage | f_positive, important);

        case _left_:
        case _right_:
        case _top_:
        case _bottom_:
        case _margin_left_:
        case _margin_right_:
        case _margin_top_:
        case _margin_bottom_:
            {
                constexpr auto auto_val = split_css_values<1>("auto");
                return add_length_property(name, val, auto_val, f_length_percentage, important);
            }

        case _width_:
        case _height_:
        case _min_width_:
        case _min_height_:
            {
                // predefined 0..4; the -webkit-/-moz- fill keywords mean stretch
                constexpr auto auto_val =
                    split_css_values<10>("auto;min-content;max-content;fit-content;stretch;-webkit-fill-available;"
                                         "-moz-available;-webkit-min-content;-webkit-max-content;-webkit-fit-content");
                css_length length;
                if(val.type == CV_FUNCTION && lowcase(val.name()) == "calc-size")
                {
                    if(length.from_calc_size(val)) add_parsed_property(name, property_value(length, important));
                    return;
                }
                if(length.from_token(val, f_length_percentage | f_positive, auto_val))
                {
                    if(length.is_predefined() && length.predef() > 6) length.predef(length.predef() - 6);
                    else if(length.is_predefined() && length.predef() > width_stretch) length.predef(width_stretch);
                    add_parsed_property(name, property_value(length, important));
                }
                return;
            }

        case _max_width_:
        case _max_height_:
            {
                // predefined 1..4 as for min-width, 0 is none
                constexpr auto none_val =
                    split_css_values<10>("none;min-content;max-content;fit-content;stretch;-webkit-fill-available;"
                                         "-moz-available;-webkit-min-content;-webkit-max-content;-webkit-fit-content");
                css_length length;
                if(val.type == CV_FUNCTION && lowcase(val.name()) == "calc-size")
                {
                    if(length.from_calc_size(val, true)) add_parsed_property(name, property_value(length, important));
                    return;
                }
                if(length.from_token(val, f_length_percentage | f_positive, none_val))
                {
                    if(length.is_predefined() && length.predef() > 6) length.predef(length.predef() - 6);
                    else if(length.is_predefined() && length.predef() > width_stretch) length.predef(width_stretch);
                    add_parsed_property(name, property_value(length, important));
                }
                return;
            }

        case _line_height_:
            {
                constexpr auto normal_val = split_css_values<1>("normal");
                return add_length_property(name, val, normal_val, f_number | f_length_percentage | f_positive,
                                           important);
            }

        case _font_size_:
            return add_length_property(name, val, font_size_strings, f_length_percentage | f_positive, important);

        case _margin_inline_:
        case _margin_block_:
            {
                constexpr auto auto_val = split_css_values<1>("auto");
                int n = parse_1234_lengths(value, len, f_length_percentage, auto_val);
                if(n == 1 || n == 2)
                {
                    bool inl = name == _margin_inline_;
                    add_parsed_property(inl ? _margin_left_ : _margin_top_, property_value(len[0], important));
                    add_parsed_property(inl ? _margin_right_ : _margin_bottom_, property_value(len[n - 1], important));
                }
            }
            break;

        case _margin_:
            {
                constexpr auto auto_val = split_css_values<1>("auto");
                if(int n = parse_1234_lengths(value, len, f_length_percentage, auto_val))
                {
                    add_four_properties(_margin_top_, len, n, important);
                }
            }
            break;

        case _box_shadow_:
            {
                std::vector<css_box_shadow> shadows;
                if(parse_box_shadows(value, container, shadows))
                {
                    add_parsed_property(name, property_value(value, important));
                }
            }
            break;

        case _text_shadow_:
            {
                std::vector<css_text_shadow> shadows;
                if(parse_text_shadows(value, container, shadows))
                {
                    add_parsed_property(name, property_value(value, important));
                }
            }
            break;

        case _scroll_snap_type_:
            {
                int snap = 0;
                if(parse_scroll_snap_type(value, snap))
                {
                    add_parsed_property(name, property_value(snap, important));
                }
            }
            break;

        case _scroll_snap_align_:
            {
                int snap = 0;
                if(parse_scroll_snap_align(value, snap))
                {
                    add_parsed_property(name, property_value(snap, important));
                }
            }
            break;

        case _transition_:
            {
                css_token_vector longhands[5];
                if(parse_transition_shorthand(value, longhands))
                {
                    static const string_id ids[] = {_transition_property_, _transition_duration_,
                                                    _transition_timing_function_, _transition_delay_, _transition_behavior_};
                    for(int i = 0; i < 5; i++)
                        add_parsed_property(ids[i], property_value(longhands[i], important));
                }
            }
            break;

        case _animation_:
            {
                css_token_vector longhands[8];
                if(parse_animation_shorthand(value, longhands))
                {
                    static const string_id ids[] = {_animation_name_,           _animation_duration_,
                                                    _animation_timing_function_, _animation_delay_,
                                                    _animation_iteration_count_, _animation_direction_,
                                                    _animation_fill_mode_,       _animation_play_state_};
                    for(int i = 0; i < 8; i++)
                        add_parsed_property(ids[i], property_value(longhands[i], important));
                }
            }
            break;

        case _transition_property_:
        case _transition_duration_:
        case _transition_timing_function_:
        case _transition_delay_:
        case _animation_name_:
        case _animation_duration_:
        case _animation_timing_function_:
        case _animation_delay_:
        case _animation_iteration_count_:
        case _animation_direction_:
        case _animation_fill_mode_:
        case _animation_play_state_:
        case _animation_composition_:
            if(is_valid_animation_longhand(name, value))
            {
                add_parsed_property(name, property_value(value, important));
            }
            break;

        // 0 is 100%
        case _zoom_:
            if(val.type == NUMBER || val.type == PERCENTAGE)
            {
                float v = val.type == PERCENTAGE ? val.n.number / 100.0f : val.n.number;
                if(v >= 0) add_parsed_property(name, property_value(v == 0 ? 1.0f : std::min(v, 100.0f), important));
            } else if(val.type == IDENT && (val.ident() == "normal" || val.ident() == "reset"))
            {
                add_parsed_property(name, property_value(1.0f, important));
            }
            break;

        case _opacity_:
            if(val.type == NUMBER || val.type == PERCENTAGE)
            {
                float v = val.type == PERCENTAGE ? val.n.number / 100.0f : val.n.number;
                add_parsed_property(name, property_value(std::max(0.0f, std::min(1.0f, v)), important));
            }
            break;

        case _filter_:
        case _backdrop_filter_:
            {
                if(filter_syntax_ok(value, container))
                {
                    add_parsed_property(name, property_value(value, important));
                }
            }
            break;

        case _animation_timeline_:
            {
                std::vector<anim_timeline> list;
                if(parse_animation_timelines(value, list)) add_parsed_property(name, property_value(value, important));
            }
            break;
        case _animation_range_start_:
        case _animation_range_end_:
            {
                std::vector<anim_range_edge> list;
                if(parse_animation_range_edges(value, name == _animation_range_end_, list))
                {
                    add_parsed_property(name, property_value(value, important));
                }
            }
            break;
        case _animation_range_:
            {
                css_token_vector starts, ends;
                if(parse_animation_range(value, starts, ends))
                {
                    add_parsed_property(_animation_range_start_, property_value(starts, important));
                    add_parsed_property(_animation_range_end_, property_value(ends, important));
                }
            }
            break;
        case _scroll_timeline_:
        case _view_timeline_:
            {
                css_token_vector item;
                for(const auto& t : value)
                {
                    if(t.type == COMMA) break;
                    if(t.type != WHITESPACE) item.push_back(t);
                }
                bool scroll = name == _scroll_timeline_;
                if(!item.empty() && item[0].type == IDENT && (item[0].name().starts_with("--") || item[0].ident() == "none") &&
                   (item.size() == 1 || (item.size() == 2 && parse_timeline_axis(item[1]) >= 0)))
                {
                    add_parsed_property(scroll ? _scroll_timeline_name_ : _view_timeline_name_,
                                        property_value(css_token_vector{item[0]}, important));
                    css_token_vector axis{item.size() == 2 ? item[1] : css_token(IDENT, "block")};
                    add_parsed_property(scroll ? _scroll_timeline_axis_ : _view_timeline_axis_, property_value(axis, important));
                }
            }
            break;
        case _anchor_name_:
        case _position_area_:
            {
                bool ok = !value.empty();
                for(const auto& t : value)
                {
                    if(t.type != IDENT && t.type != WHITESPACE && t.type != COMMA) ok = false;
                }
                if(ok) add_parsed_property(name, property_value(value, important));
            }
            break;
        case _position_visibility_:
            {
                // anchors-valid and anchors-visible are older spellings
                bool ok = false;
                std::set<std::string> seen;
                for(const auto& t : value)
                {
                    if(t.type == WHITESPACE) continue;
                    std::string word = t.type == IDENT ? t.ident() : "";
                    if(word == "anchors-valid") word = "anchor-valid";
                    else if(word == "anchors-visible") word = "anchor-visible";
                    ok = (word == "always" || word == "anchor-valid" || word == "anchor-visible" || word == "no-overflow") &&
                         seen.insert(word).second;
                    if(!ok) break;
                }
                if(ok && (seen.size() == 1 || !seen.contains("always"))) add_parsed_property(name, property_value(value, important));
            }
            break;
        case _position_anchor_:
            if(value.size() == 1 && value[0].type == IDENT) add_parsed_property(name, property_value(value, important));
            break;
        case _scroll_timeline_name_:
        case _view_timeline_name_:
        case _view_transition_name_:
            if(value.size() == 1 && value[0].type == IDENT) add_parsed_property(name, property_value(value, important));
            break;
        case _scroll_timeline_axis_:
        case _view_timeline_axis_:
            if(value.size() == 1 && parse_timeline_axis(value[0]) >= 0) add_parsed_property(name, property_value(value, important));
            break;
        case _view_timeline_inset_:
            {
                css_token_vector item;
                for(const auto& t : value)
                {
                    if(t.type != WHITESPACE) item.push_back(t);
                }
                static constexpr auto auto_kw = split_css_values<1>("auto");
                bool ok = !item.empty() && item.size() <= 2;
                for(const auto& t : item)
                {
                    css_length l;
                    ok = ok && l.from_token(t, f_length_percentage, auto_kw);
                }
                if(ok) add_parsed_property(name, property_value(item, important));
            }
            break;

        // auto is stored as the empty string
        case _hyphenate_character_:
            if(value.size() == 1 && value[0].type == STRING)
            {
                add_parsed_property(name, property_value(value[0].str(), important));
            } else if(value.size() == 1 && value[0].ident() == "auto")
            {
                add_parsed_property(name, property_value(std::string(), important));
            }
            break;

        case _border_image_:
            {
                css_token_vector parts[5];
                if(split_border_image(value, parts, container))
                {
                    const string_id ids[5] = {_border_image_source_, _border_image_slice_, _border_image_width_,
                                              _border_image_outset_, _border_image_repeat_};
                    for(int i = 0; i < 5; i++)
                    {
                        if(parts[i].empty()) add_parsed_property(ids[i], property_value(initial(), important));
                        else add_parsed_property(ids[i], property_value(parts[i], important));
                    }
                    add_parsed_property(_border_image_baseurl_, property_value(baseurl, important));
                }
            }
            break;
        case _border_image_source_:
            {
                image img;
                if(parse_border_image_source(value, img, container))
                {
                    add_parsed_property(name, property_value(value, important));
                    add_parsed_property(_border_image_baseurl_, property_value(baseurl, important));
                }
            }
            break;
        case _border_image_slice_:
            {
                css_length l[4];
                bool       fill;
                if(parse_border_image_slice(value, l, fill)) add_parsed_property(name, property_value(value, important));
            }
            break;
        case _border_image_width_:
            {
                css_length l[4];
                if(parse_border_image_width(value, l)) add_parsed_property(name, property_value(value, important));
            }
            break;
        case _border_image_outset_:
            {
                css_length l[4];
                if(parse_border_image_outset(value, l)) add_parsed_property(name, property_value(value, important));
            }
            break;
        case _border_image_repeat_:
            {
                int r[2];
                if(parse_border_image_repeat(value, r)) add_parsed_property(name, property_value(value, important));
            }
            break;

        case _clip_path_:
            {
                css_clip_path cp;
                if(parse_clip_path(value, cp))
                {
                    add_parsed_property(name, property_value(value, important));
                }
            }
            break;

        case _transform_:
            {
                css_transform transform;
                if(parse_transform(value, transform))
                {
                    add_parsed_property(name, property_value(value, important));
                }
            }
            break;

        // stored as the equivalent transform function
        case _translate_:
        case _rotate_:
        case _scale_:
            {
                css_token_vector fn_tokens;
                if(value.size() == 1 && value[0].ident() == "none")
                {
                    add_parsed_property(name, property_value(fn_tokens, important));
                    break;
                }
                css_token_vector args;
                for(const auto& tok : value)
                {
                    if(tok.type != WHITESPACE) args.push_back(tok);
                }
                std::string fn = name == _translate_ ? "translate" : (name == _scale_ ? "scale" : "rotate");
                if(args.size() == 3 && name != _rotate_)
                {
                    fn += "3d";
                } else if(name == _rotate_ && args.size() == 2)
                {
                    if(args[0].type != IDENT) std::swap(args[0], args[1]);
                    std::string axis = args[0].ident();
                    if(axis != "x" && axis != "y" && axis != "z") break;
                    fn += axis;
                    args.erase(args.begin());
                } else if(name == _rotate_ && args.size() == 4)
                {
                    fn = "rotate3d";
                }
                css_token function(CV_FUNCTION, fn);
                function.value = args;
                fn_tokens.push_back(function);
                css_transform check;
                if(parse_transform(fn_tokens, check))
                {
                    add_parsed_property(name, property_value(fn_tokens, important));
                }
            }
            break;

        // x y [z]: z, a length, is kept for the computed value; boxes are drawn in 2D, where it changes nothing
        case _transform_origin_:
            {
                css_length x, y, z;
                int        index = 0;
                if(!parse_bg_position(value, index, x, y, true)) break;
                if(index == static_cast<int>(value.size()))
                {
                    add_parsed_property(name, property_value(length_vector{x, y}, important));
                } else if(index + 1 == static_cast<int>(value.size()) && z.from_token(value[index], f_length))
                {
                    add_parsed_property(name, property_value(length_vector{x, y, z}, important));
                }
            }
            break;

        case _object_position_:
            {
                css_length x, y;
                int        index = 0;
                if(parse_bg_position(value, index, x, y, true) && index == static_cast<int>(value.size()))
                {
                    add_parsed_property(name, property_value(length_vector{x, y}, important));
                }
            }
            break;

        case _inset_inline_:
        case _inset_block_:
            {
                constexpr auto auto_val = split_css_values<1>("auto");
                int n = parse_1234_lengths(value, len, f_length_percentage, auto_val);
                if(n == 1 || n == 2)
                {
                    bool inl = name == _inset_inline_;
                    add_parsed_property(inl ? _left_ : _top_, property_value(len[0], important));
                    add_parsed_property(inl ? _right_ : _bottom_, property_value(len[n - 1], important));
                }
            }
            break;

        case _inset_:
            {
                constexpr auto auto_val = split_css_values<1>("auto");
                if(int n = parse_1234_lengths(value, len, f_length_percentage, auto_val))
                {
                    add_four_properties(_top_, len, n, important);
                }
            }
            break;

        case _padding_inline_:
        case _padding_block_:
            {
                int n = parse_1234_lengths(value, len, f_length_percentage | f_positive);
                if(n == 1 || n == 2)
                {
                    bool inl = name == _padding_inline_;
                    add_parsed_property(inl ? _padding_left_ : _padding_top_, property_value(len[0], important));
                    add_parsed_property(inl ? _padding_right_ : _padding_bottom_, property_value(len[n - 1], important));
                }
            }
            break;

        case _padding_:
            if(int n = parse_1234_lengths(value, len, f_length_percentage | f_positive))
            {
                add_four_properties(_padding_top_, len, n, important);
            }
            break;

        // bit 1 light, bit 2 dark
        case _color_scheme_:
            {
                int  scheme = 0;
                bool ok     = true;
                for(const auto& t : value)
                {
                    if(t.type == WHITESPACE) continue;
                    if(t.type != IDENT) { ok = false; break; }
                    std::string kw = lowcase(t.ident());
                    if(kw == "light") scheme |= 1;
                    else if(kw == "dark") scheme |= 2;
                    else if(kw == "normal" || kw == "only") {}
                    else if(kw == "inherit" || kw == "initial" || kw == "unset" || kw == "revert") { ok = false; break; }
                }
                if(ok) add_parsed_property(name, property_value(scheme, important));
            }
            break;

        case _scrollbar_color_:
        {
            if(ident == "auto")
            {
                add_parsed_property(_scrollbar_thumb_color_, property_value(scrollbar_color_auto, important));
                add_parsed_property(_scrollbar_track_color_, property_value(scrollbar_color_auto, important));
                break;
            }
            css_token_vector parts;
            for(const auto& t : value)
            {
                if(t.type != WHITESPACE) parts.push_back(t);
            }
            web_color thumb, track;
            if(parts.size() == 2 && parse_color(parts[0], thumb, container) && parse_color(parts[1], track, container))
            {
                add_parsed_property(_scrollbar_thumb_color_, property_value(thumb, important));
                add_parsed_property(_scrollbar_track_color_, property_value(track, important));
            }
            break;
        }
        case _scrollbar_gutter_:
        {
            std::string all;
            for(const auto& t : value)
            {
                if(t.type == IDENT) all += (all.empty() ? "" : " ") + lowcase(t.ident());
                else if(t.type != WHITESPACE) all = "?";
            }
            if(all == "auto") add_parsed_property(name, property_value(scrollbar_gutter_auto, important));
            else if(all == "stable") add_parsed_property(name, property_value(scrollbar_gutter_stable, important));
            else if(all == "stable both-edges" || all == "both-edges stable")
                add_parsed_property(name, property_value(scrollbar_gutter_stable_both, important));
            break;
        }

        case _color_:
            if(ident == "currentcolor")
            {
                return inherit_property(name, important);
            }
            // fallthrough
        case _background_color_:
        case _outline_color_:
        case _column_rule_color_:
        case _accent_color_:
        case _border_top_color_:
        case _border_bottom_color_:
        case _border_left_color_:
        case _border_right_color_:
        case _text_fill_color_:
        case _text_stroke_color_:
            if(name == _outline_color_ && ident == "-webkit-focus-ring-color")
            {
                add_parsed_property(name, property_value(web_color(16, 16, 16), important));
            } else if(parse_color(val, *clr, container))
            {
                add_parsed_property(name, property_value(*clr, important));
            }
            break;

        case _background_:
            parse_background(value, baseurl, important, container);
            break;

        case _background_image_:
            parse_background_image(value, baseurl, important, container);
            break;

        case _background_position_:
            parse_background_position(value, important);
            break;

        case _background_size_:
            parse_background_size(value, important);
            break;

        case _background_repeat_:
        case _mask_repeat_:
            {
                int_vector repeats;
                for(const auto& layer : parse_comma_separated_list(value))
                {
                    int index = 0, repeat = 0;
                    if(!parse_repeat_style(layer, index, repeat) || index != static_cast<int>(layer.size())) return;
                    repeats.push_back(repeat);
                }
                if(!repeats.empty()) add_parsed_property(name, property_value(repeats, important));
            }
            break;

        case _background_attachment_:
        case _background_origin_:
        case _background_clip_:
        case _background_blend_mode_:
        case _mask_origin_:
        case _mask_clip_:
        case _mask_mode_:
            parse_keyword_comma_list(name, value, important);
            break;

        case _offset_:
            parse_offset(value, important);
            break;
        case _container_type_:
            parse_container_type(value, important);
            break;
        case _offset_path_:
            if(is_offset_path(value)) add_parsed_property(name, property_value(value, important));
            break;
        case _offset_rotate_:
            if(is_offset_rotate(value)) add_parsed_property(name, property_value(value, important));
            break;
        case _offset_distance_:
            add_length_property(name, val, css_values(), f_length_percentage, important);
            break;
        case _offset_position_:
        case _offset_anchor_:
            {
                css_length x, y;
                int        index = 0;
                if(ident == "auto" || (ident == "normal" && name == _offset_position_))
                {
                    add_parsed_property(name, property_value(value, important));
                } else if(parse_bg_position(value, index, x, y, true) && index == static_cast<int>(value.size()))
                {
                    add_parsed_property(name, property_value(length_vector{x, y}, important));
                }
            }
            break;

        case _mask_:
            parse_background(value, baseurl, important, container, true);
            break;

        case _mask_image_:
            parse_background_image(value, baseurl, important, container, true);
            break;

        case _mask_composite_:
            {
                int_vector composites;
                for(const auto& layer : parse_comma_separated_list(value))
                {
                    int op = layer.size() == 1 ? parse_mask_composite(layer[0].ident()) : -1;
                    if(op < 0) return;
                    composites.push_back(op);
                }
                if(!composites.empty()) add_parsed_property(name, property_value(composites, important));
            }
            break;

        case _mask_position_:
            parse_background_position(value, important, true);
            break;

        case _mask_size_:
            parse_background_size(value, important, true);
            break;

        case _outline_:
            parse_outline(value, important, container);
            break;

        // 4 lengths from the border box's top left, auto as predefined; commas are optional
        case _clip_:
            if(value.size() == 1 && value[0].ident() == "auto")
            {
                add_parsed_property(name, property_value(length_vector(), important));
            } else if(value.size() == 1 && value[0].type == CV_FUNCTION && lowcase(value[0].name()) == "rect")
            {
                std::vector<css_length> edges;
                bool                    ok = true;
                for(const auto& t : value[0].value)
                {
                    if(t.type == WHITESPACE || t.ch == ',') continue;
                    css_length l;
                    if(t.ident() == "auto") l = css_length::predef_value(0);
                    else if(!l.from_token(t, f_length)) ok = false;
                    edges.push_back(l);
                }
                if(ok && edges.size() == 4) add_parsed_property(name, property_value(length_vector(edges), important));
            }
            break;

        case __webkit_line_clamp_:
        case _line_clamp_:
            if(!value.empty())
            {
                const auto& t = value[0];
                // one property for both: lines * 2, +1 for line-clamp (no -webkit-box needed); 0 is none
                if(t.type == IDENT && lowcase(t.ident()) == "none" && value.size() == 1)
                {
                    add_parsed_property(_line_clamp_, property_value(0, important));
                } else if(t.type == NUMBER && t.n.number_type == css_number_integer && t.n.number >= 1 &&
                          (value.size() == 1 || (name == _line_clamp_ && value.size() == 2)))
                {
                    int n = (int) std::min(t.n.number, 100000.0f);
                    add_parsed_property(_line_clamp_, property_value(n * 2 + (name == _line_clamp_ ? 1 : 0), important));
                }
            }
            break;

        case _contain_:
            {
                int  bits = 0;
                bool ok   = !value.empty();
                for(const auto& tok : value)
                {
                    if(tok.type != IDENT)
                    {
                        ok = false;
                        break;
                    }
                    std::string kw = lowcase(tok.ident());
                    int         bit = 0;
                    if(kw == "none" || kw == "strict" || kw == "content")
                    {
                        if(value.size() != 1)
                        {
                            ok = false;
                            break;
                        }
                        bits = kw == "none" ? 0
                             : kw == "strict" ? contain_size | contain_layout | contain_style | contain_paint
                                              : contain_layout | contain_style | contain_paint;
                        continue;
                    }
                    if(kw == "size") bit = contain_size;
                    else if(kw == "inline-size") bit = contain_inline_size;
                    else if(kw == "layout") bit = contain_layout;
                    else if(kw == "style") bit = contain_style;
                    else if(kw == "paint") bit = contain_paint;
                    if(!bit || (bits & bit) ||
                       ((bit & (contain_size | contain_inline_size)) && (bits & (contain_size | contain_inline_size))))
                    {
                        ok = false;
                        break;
                    }
                    bits |= bit;
                }
                if(ok) add_parsed_property(name, property_value(bits, important));
            }
            break;

        // remembered sizes aren't kept, so auto <length> uses the length
        case _contain_intrinsic_width_:
        case _contain_intrinsic_height_:
        case _contain_intrinsic_size_:
            {
                std::vector<css_length> sizes;
                std::vector<int>        autos;
                bool                    ok   = true;
                bool                    have_auto = false;
                for(const auto& tok : value)
                {
                    if(tok.ident() == "auto" && !have_auto)
                    {
                        have_auto = true;
                        continue;
                    }
                    autos.push_back(have_auto ? 1 : 0);
                    css_length len;
                    if(tok.ident() == "none")
                    {
                        len = css_length::predef_value(0);
                    } else if(!len.from_token(tok, f_length | f_positive))
                    {
                        ok = false;
                        break;
                    }
                    sizes.push_back(len);
                    have_auto = false;
                }
                if(have_auto || sizes.empty()) ok = false;
                if(name != _contain_intrinsic_size_ && sizes.size() != 1) ok = false;
                if(sizes.size() > 2) ok = false;
                if(!ok) break;
                if(name == _contain_intrinsic_size_)
                {
                    add_parsed_property(_contain_intrinsic_width_, property_value(sizes[0], important));
                    add_parsed_property(_contain_intrinsic_height_, property_value(sizes.back(), important));
                    add_parsed_property(_contain_intrinsic_inline_size_, property_value(autos[0], important));
                    add_parsed_property(_contain_intrinsic_block_size_, property_value(autos.back(), important));
                } else
                {
                    add_parsed_property(name, property_value(sizes[0], important));
                    add_parsed_property(name == _contain_intrinsic_width_ ? _contain_intrinsic_inline_size_
                                                                         : _contain_intrinsic_block_size_,
                                        property_value(autos[0], important));
                }
            }
            break;

        case _column_count_:
            if(ident == "auto" || (val.type == NUMBER && val.n.number_type == css_number_integer && val.n.number >= 1))
            {
                add_length_property(name, val, split_css_values<1>("auto"), f_integer | f_positive, important);
            }
            break;

        case _column_width_:
            add_length_property(name, val, split_css_values<1>("auto"), f_length | f_positive, important);
            break;

        case _columns_:
            {
                if(value.size() > 2) break;
                css_token width(IDENT, std::string("auto")), count(IDENT, std::string("auto"));
                bool      has_width = false, has_count = false, ok = true;
                for(const auto& tok : value)
                {
                    if(tok.type == NUMBER && tok.n.number_type == css_number_integer && tok.n.number >= 1 && !has_count)
                    {
                        count     = tok;
                        has_count = true;
                    } else if(tok.ident() == "auto")
                    {
                        // auto fills the first free one.
                    } else if(!has_width && css_length().from_token(tok, f_length | f_positive))
                    {
                        width     = tok;
                        has_width = true;
                    } else
                    {
                        ok = false;
                    }
                }
                if(!ok) break;
                add_length_property(_column_width_, width, split_css_values<1>("auto"), f_length | f_positive, important);
                add_length_property(_column_count_, count, split_css_values<1>("auto"), f_integer | f_positive, important);
            }
            break;

        case _column_rule_:
            {
                css_length   width;
                border_style style;
                web_color    color;
                if(parse_border_helper(value, container, width, style, color))
                {
                    add_parsed_property(_column_rule_width_, property_value(width, important));
                    add_parsed_property(_column_rule_style_, property_value(style, important));
                    add_parsed_property(_column_rule_color_, property_value(color, important));
                }
            }
            break;

        // aliases of break-*, always meaning page
        case _page_break_inside_:
            if(ident == "auto" || ident == "avoid") add_property(_break_inside_, value, baseurl, important, container);
            break;
        case _page_break_before_:
        case _page_break_after_:
            if(is_one_of(ident, "auto", "avoid", "left", "right", "always"))
            {
                css_token_vector v{css_token(IDENT, ident == "always" ? std::string("page") : ident)};
                add_property(name == _page_break_before_ ? _break_before_ : _break_after_, v, baseurl, important, container);
            }
            break;

        case _border_inline_:
            parse_border_side(_border_left_, value, important, container);
            parse_border_side(_border_right_, value, important, container);
            break;

        case _border_block_:
            parse_border_side(_border_top_, value, important, container);
            parse_border_side(_border_bottom_, value, important, container);
            break;

        case _border_:
            parse_border(value, important, container);
            break;

        case _border_left_:
        case _border_right_:
        case _border_top_:
        case _border_bottom_:
            parse_border_side(name, value, important, container);
            break;

        case _border_width_:
            if(int n = parse_1234_values(value, len, parse_border_width))
            {
                add_four_properties(_border_top_width_, len, n, important);
            }
            break;
        case _border_style_:
            if(int n = parse_1234_values(value, idx, parse_keyword, css_values(border_style_strings), 0))
            {
                add_four_properties(_border_top_style_, idx, n, important);
            }
            break;
        case _border_color_:
            if(int n = parse_1234_values(value, clr, parse_color, container))
            {
                add_four_properties(_border_top_color_, clr, n, important);
            }
            break;

        // -webkit-text-stroke: a width and a colour in either order
        case _text_stroke_:
            {
                css_length width(0, css_units_px);
                web_color  color     = web_color::current_color;
                bool       has_width = false, has_color = false, ok = !value.empty() && value.size() <= 2;
                for(const auto& t : value)
                {
                    if(!has_width && parse_border_width(t, width)) has_width = true;
                    else if(!has_color && parse_color(t, color, container)) has_color = true;
                    else ok = false;
                }
                if(ok)
                {
                    add_parsed_property(_text_stroke_width_, property_value(width, important));
                    add_parsed_property(_text_stroke_color_, property_value(color, important));
                }
            }
            break;

        case _text_stroke_width_:
        case _outline_width_:
        case _column_rule_width_:
        case _border_top_width_:
        case _border_bottom_width_:
        case _border_left_width_:
        case _border_right_width_:
            if(parse_border_width(val, *len))
            {
                add_parsed_property(name, property_value(*len, important));
            }
            break;

        case _border_bottom_left_radius_:
        case _border_bottom_right_radius_:
        case _border_top_right_radius_:
        case _border_top_left_radius_:
            if(parse_two_lengths(value, len, f_length_percentage | f_positive))
            {
                add_parsed_property(_id(_s(name) + "-x"), property_value(len[0], important));
                add_parsed_property(_id(_s(name) + "-y"), property_value(len[1], important));
            }
            break;

        case _border_radius_x_:
        case _border_radius_y_:
            {
                string_id top_left =
                    name == _border_radius_x_ ? _border_top_left_radius_x_ : _border_top_left_radius_y_;

                if(int n = parse_1234_lengths(value, len, f_length_percentage | f_positive))
                {
                    add_four_properties(top_left, len, n, important);
                }
                break;
            }

        case _border_radius_:
            parse_border_radius(value, important);
            break;

        case _border_spacing_:
            if(parse_two_lengths(value, len, f_length | f_positive))
            {
                add_parsed_property(__yurbahtml_border_spacing_x_, property_value(len[0], important));
                add_parsed_property(__yurbahtml_border_spacing_y_, property_value(len[1], important));
            }
            break;

        case _list_style_image_:
            if(std::string url; parse_list_style_image(val, url))
            {
                add_parsed_property(_list_style_image_, property_value(url, important));
                add_parsed_property(_list_style_image_baseurl_, property_value(baseurl, important));
            }
            break;

        case _list_style_:
            parse_list_style(value, baseurl, important);
            break;

        case _font_:
            parse_font(value, important);
            break;

        case _font_family_:
            if(parse_font_family(value, str))
            {
                add_parsed_property(name, property_value(str, important));
            }
            break;

        case _font_weight_:
            if(parse_font_weight(val, *len))
            {
                add_parsed_property(name, property_value(*len, important));
            }
            break;

        case _text_decoration_:
            parse_text_decoration(value, important, container);
            break;

        case _text_decoration_thickness_:
            add_length_property(name, val, style_text_decoration_thickness_strings, f_length_percentage | f_positive,
                                important);
            break;

        case _text_decoration_color_:
            parse_text_decoration_color(val, important, container);
            break;

        case _text_decoration_line_:
            parse_text_decoration_line(value, important);
            break;

        case _text_emphasis_:
            parse_text_emphasis(value, important, container);
            break;

        // stored as "TAG=value,..."
        case _font_variation_settings_:
            {
                std::string out;
                bool        valid = true;
                if(!(value.size() == 1 && value[0].ident() == "normal"))
                {
                    std::string tag;
                    for(const auto& tok : value)
                    {
                        if(tok.type == WHITESPACE) continue;
                        if(tok.type == STRING && tag.empty() && tok.str().size() == 4)
                        {
                            tag = tok.str();
                        } else if(tok.type == NUMBER && !tag.empty())
                        {
                            if(!out.empty()) out += ",";
                            out += tag + "=" + std::to_string(tok.n.number);
                            tag.clear();
                        } else if(tok.type == COMMA && tag.empty())
                        {
                        } else
                        {
                            valid = false;
                            break;
                        }
                    }
                    if(!tag.empty() || out.empty()) valid = false;
                }
                if(valid) add_parsed_property(name, property_value(out, important));
            }
            break;

        case _text_emphasis_style_:
            str = get_repr(value, 0, -1, true);
            add_parsed_property(name, property_value(str, important));
            break;

        case _text_emphasis_color_:
            parse_text_emphasis_color(val, important, container);
            break;

        case _text_emphasis_position_:
            parse_text_emphasis_position(value, important);
            break;

        case _flex_:
            parse_flex(value, important);
            break;

        // stored as width/height, 0 meaning auto
        case _aspect_ratio_:
            {
                float ratio = 0;
                bool  ok    = false;
                bool  with_auto = false;
                size_t i    = 0;
                if(i < value.size() && value[i].ident() == "auto")
                {
                    i++;
                    with_auto = true;
                }
                // a number, or a math function that gives one: calc(var(--cell) * var(--columns)) / calc(...)
                auto number = [](const css_token& t, float& out) {
                    if(t.type == NUMBER)
                    {
                        out = t.n.number;
                        return true;
                    }
                    if(t.type != CV_FUNCTION || !calc_expr::is_math_function(t.name())) return false;
                    auto expr = calc_expr::parse(t.name(), t.value);
                    if(!expr || expr->type() != calc_expr::t_number) return false;
                    out = expr->eval([](float v, css_units) { return v; });
                    return out == out;
                };
                float w = 0, h = 1;
                if(i < value.size() && number(value[i], w))
                {
                    i++;
                    if(i + 1 < value.size() && value[i].ch == '/' && number(value[i + 1], h))
                    {
                        i += 2;
                    } else
                    {
                        h = 1;
                    }
                    if(w > 0 && h > 0) ratio = w / h;
                    ok = true;
                } else if(i == 1)
                {
                    ok = true;
                }
                if(i < value.size() && value[i].ident() == "auto")
                {
                    i++;
                    with_auto = true;
                }
                if(ok && i == value.size())
                {
                    // negative means auto <ratio>
                    add_parsed_property(name, property_value(with_auto ? -ratio : ratio, important));
                }
            }
            break;

        case _flex_grow_:
        case _flex_shrink_:
            if(val.type == NUMBER && val.n.number >= 0)
            {
                add_parsed_property(name, property_value(val.n.number, important));
            }
            break;

        case _flex_basis_:
            if(val.type == CV_FUNCTION && lowcase(val.name()) == "calc-size")
            {
                css_length length;
                if(length.from_calc_size(val, false, true)) add_parsed_property(name, property_value(length, important));
                break;
            }
            add_length_property(name, val, flex_basis_strings, f_length_percentage | f_positive, important);
            break;

        case _flex_flow_:
            parse_flex_flow(value, important);
            break;

        case _row_gap_:
        case _column_gap_:
        case _grid_row_gap_:
        case _grid_column_gap_:
            {
                css_length gap;
                if(gap.from_token(val, f_length_percentage | f_positive, split_css_values<1>("normal")))
                {
                    add_parsed_property(name == _grid_row_gap_ ? _row_gap_ : (name == _grid_column_gap_ ? _column_gap_ : name),
                                        property_value(gap, important));
                }
            }
            break;

        case _gap_:
        case _grid_gap_:
            if(value.size() == 1 || value.size() == 2)
            {
                css_length gaps[2];
                bool       ok = true;
                for(size_t i = 0; i < value.size(); i++)
                {
                    ok = ok && gaps[i].from_token(value[i], f_length_percentage | f_positive, split_css_values<1>("normal"));
                }
                if(ok)
                {
                    if(value.size() == 1) gaps[1] = gaps[0];
                    add_parsed_property(_row_gap_, property_value(gaps[0], important));
                    add_parsed_property(_column_gap_, property_value(gaps[1], important));
                }
            }
            break;

        case _align_items_:
        case _align_self_:
        case _justify_items_:
        case _justify_self_:
            parse_align_self(name, value, important);
            break;

        case _place_items_:
        case _place_self_:
        case _place_content_:
            parse_place(name, value, important);
            break;

        case _grid_template_columns_:
        case _grid_template_rows_:
        case _grid_auto_columns_:
        case _grid_auto_rows_:
            if(grid_tracks_valid(value, name == _grid_auto_columns_ || name == _grid_auto_rows_)) add_parsed_property(name, property_value(value, important));
            break;

        case _grid_template_areas_:
            {
                bool ok = true;
                for(const auto& tok : value)
                {
                    ok = ok && (tok.type == STRING || (value.size() == 1 && tok.ident() == "none"));
                }
                if(ok) add_parsed_property(name, property_value(value, important));
            }
            break;

        case _grid_auto_flow_:
            {
                int  flow = grid_auto_flow_row;
                bool ok   = value.size() <= 2;
                for(const auto& tok : value)
                {
                    std::string id = tok.ident();
                    if(id == "column") flow |= grid_auto_flow_column;
                    else if(id == "dense") flow |= grid_auto_flow_dense;
                    else if(id != "row") ok = false;
                }
                if(ok) add_parsed_property(name, property_value(flow, important));
            }
            break;

        case _grid_row_start_:
        case _grid_row_end_:
        case _grid_column_start_:
        case _grid_column_end_:
        case _grid_area_:
        case _grid_row_:
        case _grid_column_:
            parse_grid_placement(name, value, important);
            break;

        case _grid_template_:
            parse_grid_template(value, important);
            break;

        case _grid_:
            parse_grid(value, important);
            break;

        case _order_:
            if(val.type == NUMBER && val.n.number_type == css_number_integer)
            {
                // 2147483520 is the largest float below 2^31
                float n = std::max(-2147483520.f, std::min(val.n.number, 2147483520.f));
                add_parsed_property(name, property_value(static_cast<int>(n), important));
            }
            break;

        case _counter_increment_:
        case _counter_reset_:
            {
                // TODO: parse it properly here
                string_vector strings;
                for(const auto& tok : value)
                {
                    strings.push_back(tok.get_repr(true));
                }
                add_parsed_property(name, property_value(strings, important));
                break;
            }

        case _content_:
            // TODO: parse it properly here
            str = get_repr(value, 0, -1, true);
            add_parsed_property(name, property_value(str, important));
            break;

        case _container_name_:
            parse_container_name(value, important);
            break;

        case _container_:
            parse_container(value, important);
            break;

        case _cursor_:
        case _fill_:
        case _fill_opacity_:
        case _fill_rule_:
        case _stroke_:
        case _stroke_width_:
        case _stroke_opacity_:
        case _stroke_linecap_:
        case _stroke_linejoin_:
        case _stroke_miterlimit_:
        case _stroke_dasharray_:
        case _stroke_dashoffset_:
            str = get_repr(value, 0, -1, true);
            add_parsed_property(name, property_value(str, important));
            break;

        case _white_space_:
            {
                int collapse = -1, mode = -1;
                if(value.size() == 1)
                {
                    static const struct
                    {
                        const char* name;
                        int         collapse, mode;
                    } legacy[] = {{"normal", 0, 0}, {"pre", 2, 1}, {"pre-wrap", 2, 0}, {"pre-line", 3, 0}, {"nowrap", 0, 1}};
                    for(const auto& l : legacy)
                    {
                        if(ident == l.name)
                        {
                            collapse = l.collapse;
                            mode     = l.mode;
                        }
                    }
                }
                if(collapse < 0)
                {
                    if(value.size() > 2) break;
                    for(const auto& tok : value)
                    {
                        auto c = css_values(white_space_collapse_strings).value_index(tok.ident());
                        auto m = css_values(text_wrap_mode_strings).value_index(tok.ident());
                        if(c && collapse < 0) collapse = *c;
                        else if(m && mode < 0) mode = *m;
                        else
                        {
                            collapse = mode = -2;
                            break;
                        }
                    }
                    if(collapse == -2) break;
                    if(collapse < 0) collapse = 0;
                    if(mode < 0) mode = 0;
                }
                add_parsed_property(_white_space_collapse_, property_value(collapse, important));
                add_parsed_property(_text_wrap_mode_, property_value(mode, important));
            }
            break;

        // the style is kept as a text_wrap keyword, wrap meaning auto
        case _text_wrap_:
        case _text_wrap_style_:
            {
                int mode = -1, wrap_style = -1;
                if(value.empty() || value.size() > (name == _text_wrap_ ? 2u : 1u)) break;
                for(const auto& tok : value)
                {
                    std::string id = tok.ident();
                    auto        m  = name == _text_wrap_ ? css_values(text_wrap_mode_strings).value_index(id) : std::nullopt;
                    if(m && mode < 0)
                    {
                        mode = *m;
                        continue;
                    }
                    int st = id == "auto" ? text_wrap_wrap : id == "balance" ? text_wrap_balance : id == "pretty" ? text_wrap_pretty
                           : id == "stable" ? text_wrap_stable : -1;
                    if(st < 0 || wrap_style >= 0)
                    {
                        mode = wrap_style = -2;
                        break;
                    }
                    wrap_style = st;
                }
                if(mode == -2) break;
                if(name == _text_wrap_) add_parsed_property(_text_wrap_mode_, property_value(mode < 0 ? 0 : mode, important));
                if(name == _text_wrap_style_ || wrap_style >= 0 || mode >= 0)
                {
                    add_parsed_property(_text_wrap_style_, property_value(wrap_style < 0 ? (int) text_wrap_wrap : wrap_style, important));
                }
            }
            break;

        case __webkit_box_flex_:
            if(val.type == NUMBER) add_parsed_property(name, property_value(val.n.number, important));
            break;
        case __webkit_box_ordinal_group_:
            if(val.type == NUMBER && val.n.number_type == css_number_integer && val.n.number >= 1)
            {
                add_parsed_property(name, property_value((int) std::min(val.n.number, 2147483520.f), important));
            }
            break;

        case _border_start_start_radius_:
        case _border_start_end_radius_:
        case _border_end_start_radius_:
        case _border_end_end_radius_:
            if(parse_two_lengths(value, len, f_length_percentage | f_positive))
            {
                string_id x = name == _border_start_start_radius_ ? _border_start_start_radius_x_
                            : name == _border_start_end_radius_   ? _border_start_end_radius_x_
                            : name == _border_end_start_radius_   ? _border_end_start_radius_x_
                                                                  : _border_end_end_radius_x_;
                add_parsed_property(x, property_value(len[0], important));
                add_parsed_property(string_id(x + 4), property_value(len[1], important)); // -y ids follow the four -x ones
            }
            break;

        case _border_inline_width_:
        case _border_block_width_:
            {
                int n = parse_1234_values(value, len, parse_border_width);
                if(n == 1 || n == 2)
                {
                    bool inl = name == _border_inline_width_;
                    add_parsed_property(inl ? _border_left_width_ : _border_top_width_, property_value(len[0], important));
                    add_parsed_property(inl ? _border_right_width_ : _border_bottom_width_, property_value(len[n - 1], important));
                }
            }
            break;
        case _border_inline_style_:
        case _border_block_style_:
            {
                int n = parse_1234_values(value, idx, parse_keyword, css_values(border_style_strings), 0);
                if(n == 1 || n == 2)
                {
                    bool inl = name == _border_inline_style_;
                    add_parsed_property(inl ? _border_left_style_ : _border_top_style_, property_value(idx[0], important));
                    add_parsed_property(inl ? _border_right_style_ : _border_bottom_style_, property_value(idx[n - 1], important));
                }
            }
            break;
        case _border_inline_color_:
        case _border_block_color_:
            {
                int n = parse_1234_values(value, clr, parse_color, container);
                if(n == 1 || n == 2)
                {
                    bool inl = name == _border_inline_color_;
                    add_parsed_property(inl ? _border_left_color_ : _border_top_color_, property_value(clr[0], important));
                    add_parsed_property(inl ? _border_right_color_ : _border_bottom_color_, property_value(clr[n - 1], important));
                }
            }
            break;

        case __yurbahtml_border_spacing_x_:
        case __yurbahtml_border_spacing_y_:
            return add_length_property(name, val, css_values(), f_length | f_positive, important);

        case _background_position_x_:
        case _background_position_y_:
            {
                const bool x      = name == _background_position_x_;
                auto       layers = parse_comma_separated_list(value);
                if(layers.empty()) break;
                length_vector out;
                for(const auto& layer : layers)
                {
                    css_length l;
                    if(!parse_position_axis(layer, x, l))
                    {
                        out.clear();
                        break;
                    }
                    out.push_back(l);
                }
                if(!out.empty()) add_parsed_property(name, property_value(out, important));
            }
            break;

        // stored as "flags:list", the list for getComputedStyle
        case _will_change_:
            {
                int  flags = 0;
                bool ok    = true;
                if(ident == "auto")
                {
                    add_parsed_property(name, property_value(std::string("auto"), important));
                    break;
                }
                for(const auto& layer : parse_comma_separated_list(value))
                {
                    if(layer.size() != 1 || layer[0].type != IDENT)
                    {
                        ok = false;
                        break;
                    }
                    std::string f = layer[0].ident();
                    if(is_one_of(f, "auto", "will-change", "none", "inherit", "initial", "unset", "default", "revert", "revert-layer"))
                    {
                        ok = false;
                        break;
                    }
                    if(is_one_of(f, "transform", "translate", "rotate", "scale", "perspective", "filter", "backdrop-filter",
                                 "offset-path", "contain"))
                    {
                        flags |= will_change_stacking | will_change_containing;
                    } else if(is_one_of(f, "opacity", "mask", "mask-image", "-webkit-mask", "-webkit-mask-image", "clip-path",
                                        "-webkit-clip-path", "mix-blend-mode", "isolation", "z-index", "view-transition-name",
                                        "-webkit-box-reflect"))
                    {
                        flags |= will_change_stacking;
                    }
                }
                if(!ok) break;
                add_parsed_property(name, property_value(std::to_string(flags) + ":" + get_repr(value, 0, -1, true), important));
            }
            break;

        // only kept for getComputedStyle
        case _touch_action_:
            {
                bool ok = !value.empty() && value.size() <= 3;
                if(ok && value.size() == 1 && is_one_of(ident, "auto", "none", "manipulation"))
                {
                } else
                {
                    int x = 0, y = 0, pinch = 0;
                    for(const auto& tok : value)
                    {
                        std::string t = tok.ident();
                        if(is_one_of(t, "pan-x", "pan-left", "pan-right") && !x) x = 1;
                        else if(is_one_of(t, "pan-y", "pan-up", "pan-down") && !y) y = 1;
                        else if(t == "pinch-zoom" && !pinch) pinch = 1;
                        else ok = false;
                    }
                }
                if(ok) add_parsed_property(name, property_value(lowcase(get_repr(value, 0, -1, true)), important));
            }
            break;

        // only kept for getComputedStyle
        case _text_size_adjust_:
            if(is_one_of(ident, "none", "auto") || (val.type == PERCENTAGE && val.n.number >= 0))
            {
                add_parsed_property(name, property_value(lowcase(get_repr(value, 0, -1, true)), important));
            }
            break;

        case __webkit_tap_highlight_color_:
        case _caret_color_:
            if(name == _caret_color_ && ident == "auto")
            {
                add_parsed_property(name, property_value(web_color::current_color, important));
            } else if(value.size() == 1 && parse_color(val, *clr, container))
            {
                add_parsed_property(name, property_value(*clr, important));
            }
            break;

        // percentages are of 1em
        case _text_underline_offset_:
            {
                constexpr auto auto_val = split_css_values<1>("auto");
                return add_length_property(name, val, auto_val, f_length_percentage, important);
            }

        // bits: 1 under, 2 left, 4 right, 8 from-font
        case _text_underline_position_:
            {
                int  bits = 0;
                bool ok   = !value.empty() && value.size() <= 2;
                if(ok && value.size() == 1 && (ident == "auto" || ident == "from-font"))
                {
                    bits = ident == "auto" ? 0 : 8;
                } else
                {
                    for(const auto& tok : value)
                    {
                        std::string t = tok.ident();
                        if(t == "under" && !(bits & 1)) bits |= 1;
                        else if((t == "left" || t == "right") && !(bits & 6)) bits |= t == "left" ? 2 : 4;
                        else ok = false;
                    }
                }
                if(ok) add_parsed_property(name, property_value(bits, important));
            }
            break;

        case _perspective_:
            {
                constexpr auto none_val = split_css_values<1>("none");
                return add_length_property(name, val, none_val, f_length | f_positive, important);
            }

        case _perspective_origin_:
            {
                css_length x, y;
                int        index = 0;
                if(parse_bg_position(value, index, x, y, true) && index == static_cast<int>(value.size()))
                {
                    add_parsed_property(name, property_value(length_vector{x, y}, important));
                }
            }
            break;

        // stored as \x1f-separated strings, or "auto" or "none"
        case _quotes_:
            if(value.size() == 1 && (ident == "none" || ident == "auto"))
            {
                add_parsed_property(name, property_value(ident, important));
            } else if(!value.empty() && value.size() % 2 == 0 &&
                      std::all_of(value.begin(), value.end(), [](const css_token& t) { return t.type == STRING; }))
            {
                std::string list;
                for(const auto& tok : value) list += tok.str() + '\x1f';
                add_parsed_property(name, property_value(list, important));
            }
            break;

        // stored as "tag=value,..."
        case _font_feature_settings_:
            {
                if(ident == "normal")
                {
                    add_parsed_property(name, property_value(std::string(), important));
                    break;
                }
                std::string                out;
                std::map<std::string, int> tags;
                bool                       ok = true;
                for(const auto& layer : parse_comma_separated_list(value))
                {
                    if(layer.empty() || layer.size() > 2 || layer[0].type != STRING || layer[0].str().size() != 4 ||
                       !std::all_of(layer[0].str().begin(), layer[0].str().end(), [](char c) { return c >= 0x20 && c <= 0x7e; }))
                    {
                        ok = false;
                        break;
                    }
                    int v = 1;
                    if(layer.size() == 2)
                    {
                        const css_token& t = layer[1];
                        if(t.type == NUMBER && t.n.number_type == css_number_integer && t.n.number >= 0)
                            v = (int) std::min(t.n.number, 2147483520.f);
                        else if(t.ident() == "on") v = 1;
                        else if(t.ident() == "off") v = 0;
                        else
                        {
                            ok = false;
                            break;
                        }
                    }
                    tags[layer[0].str()] = v;
                }
                // Serialized sorted by tag, the last of each tag winning.
                for(const auto& [tag, v] : tags) out += (out.empty() ? "" : ",") + tag + "=" + std::to_string(v);
                if(ok) add_parsed_property(name, property_value(out, important));
            }
            break;

        case _font_variant_ligatures_:
        case _font_variant_numeric_:
        case _font_variant_east_asian_:
            {
                int bits = parse_font_variant_bits(name, value);
                if(bits >= 0) add_parsed_property(name, property_value(bits, important));
            }
            break;

        // kept as written; @font-feature-values isn't supported, so the functions do nothing
        case _font_variant_alternates_:
            if(ident == "normal" || ident == "historical-forms" ||
               std::all_of(value.begin(), value.end(), [](const css_token& t) {
                   return t.type == CV_FUNCTION || t.ident() == "historical-forms";
               }))
            {
                add_parsed_property(name, property_value(lowcase(get_repr(value, 0, -1, true)), important));
            }
            break;

        case _font_variant_:
            parse_font_variant(value, important);
            break;

        case _font_synthesis_:
            {
                int  on = 0;
                bool ok = !value.empty();
                if(!(value.size() == 1 && ident == "none"))
                {
                    for(const auto& tok : value)
                    {
                        std::string t = tok.ident();
                        int         b = t == "weight" ? 1 : t == "style" ? 2 : t == "small-caps" ? 4 : t == "position" ? 8 : 0;
                        if(!b || (on & b)) ok = false;
                        on |= b;
                    }
                }
                if(!ok) break;
                // longhands: 0 auto, 1 none
                add_parsed_property(_font_synthesis_weight_, property_value((on & 1) ? 0 : 1, important));
                add_parsed_property(_font_synthesis_style_, property_value((on & 2) ? 0 : 1, important));
                add_parsed_property(_font_synthesis_small_caps_, property_value((on & 4) ? 0 : 1, important));
            }
            break;

        // stored as the percentage
        case _font_stretch_:
            {
                if(auto width = font_width_keyword(ident)) add_parsed_property(name, property_value(*width, important));
                if(val.type == PERCENTAGE && val.n.number >= 0) add_parsed_property(name, property_value(val.n.number, important));
            }
            break;

        case _overscroll_behavior_:
            if(value.size() == 1 || value.size() == 2)
            {
                auto a = css_values(overscroll_behavior_strings).value_index(value[0].ident());
                auto b = css_values(overscroll_behavior_strings).value_index(value.back().ident());
                if(a && b)
                {
                    add_parsed_property(_overscroll_behavior_x_, property_value(*a, important));
                    add_parsed_property(_overscroll_behavior_y_, property_value(*b, important));
                }
            }
            break;

        // the logical ones map to horizontal-tb sides
        case _scroll_margin_:
        case _scroll_padding_:
        case _scroll_margin_block_:
        case _scroll_margin_inline_:
        case _scroll_padding_block_:
        case _scroll_padding_inline_:
        case _scroll_margin_top_:
        case _scroll_margin_right_:
        case _scroll_margin_bottom_:
        case _scroll_margin_left_:
        case _scroll_margin_block_start_:
        case _scroll_margin_block_end_:
        case _scroll_margin_inline_start_:
        case _scroll_margin_inline_end_:
        case _scroll_padding_top_:
        case _scroll_padding_right_:
        case _scroll_padding_bottom_:
        case _scroll_padding_left_:
        case _scroll_padding_block_start_:
        case _scroll_padding_block_end_:
        case _scroll_padding_inline_start_:
        case _scroll_padding_inline_end_:
            {
                const bool     margin   = name >= _scroll_margin_ && name <= _scroll_margin_inline_end_;
                const string_id top     = margin ? _scroll_margin_top_ : _scroll_padding_top_;
                const int      options  = margin ? f_length : f_length_percentage | f_positive;
                constexpr auto auto_val = split_css_values<1>("auto");
                const css_values keywords = margin ? css_values() : css_values(auto_val);
                const int      base     = margin ? _scroll_margin_ : _scroll_padding_;
                switch(name - base)
                {
                case 0: // shorthand
                    if(int n = parse_1234_lengths(value, len, options, keywords)) add_four_properties(top, len, n, important);
                    break;
                case 5: // block
                case 6: // inline
                    {
                        int n = parse_1234_lengths(value, len, options, keywords);
                        if(n == 1 || n == 2)
                        {
                            bool inl = name - base == 6;
                            add_parsed_property(string_id(top + (inl ? 3 : 0)), property_value(len[0], important));
                            add_parsed_property(string_id(top + (inl ? 1 : 2)), property_value(len[n - 1], important));
                        }
                    }
                    break;
                default:
                    {
                        // top, right, bottom, left, block-start, block-end, inline-start, inline-end
                        static const int sides[] = {0, 0, 1, 2, 3, 0, 0, 0, 2, 3, 1};
                        css_length       l;
                        if(value.size() == 1 && l.from_token(val, options, keywords))
                        {
                            add_parsed_property(string_id(top + sides[name - base]), property_value(l, important));
                        }
                    }
                    break;
                }
            }
            break;

        case _transition_behavior_:
            {
                bool ok = true;
                for(const auto& layer : parse_comma_separated_list(value))
                {
                    if(layer.size() != 1 || !is_one_of(layer[0].ident(), "normal", "allow-discrete")) ok = false;
                }
                if(ok) add_parsed_property(name, property_value(value, important));
            }
            break;

        case _stop_color_:
            if(value.size() == 1 && parse_color(val, *clr, container))
            {
                add_parsed_property(name, property_value(get_repr(value, 0, -1, true), important));
            }
            break;
        case _stop_opacity_:
            if(val.type == NUMBER || val.type == PERCENTAGE)
            {
                add_parsed_property(name, property_value(get_repr(value, 0, -1, true), important));
            }
            break;
        case _clip_rule_:
        case _text_anchor_:
        case _dominant_baseline_:
        case _alignment_baseline_:
        case _mask_type_:
            {
                static const std::map<string_id, std::vector<std::string>> keywords = {
                    {_clip_rule_, {"nonzero", "evenodd"}},
                    {_text_anchor_, {"start", "middle", "end"}},
                    {_dominant_baseline_, {"auto", "text-bottom", "alphabetic", "ideographic", "middle", "central",
                                           "mathematical", "hanging", "text-top"}},
                    {_alignment_baseline_, {"auto", "baseline", "before-edge", "text-bottom", "alphabetic", "ideographic",
                                            "middle", "central", "mathematical", "text-top", "after-edge", "hanging",
                                            "text-before-edge", "text-after-edge", "bottom", "center", "top"}},
                    {_mask_type_, {"luminance", "alpha"}},
                };
                const auto& list = keywords.at(name);
                if(value.size() == 1 && std::ranges::contains(list, ident))
                {
                    add_parsed_property(name, property_value(ident, important));
                }
            }
            break;
        case _baseline_shift_:
            {
                css_length l;
                if(value.size() == 1 && (is_one_of(ident, "sub", "super", "baseline", "top", "center", "bottom") ||
                                         l.from_token(val, f_length_percentage)))
                {
                    add_parsed_property(name, property_value(get_repr(value, 0, -1, true), important));
                }
            }
            break;
        case _marker_start_:
        case _marker_mid_:
        case _marker_end_:
            {
                std::string url;
                if(value.size() == 1 && (ident == "none" || parse_url(val, url)))
                {
                    add_parsed_property(name, property_value(get_repr(value, 0, -1, true), important));
                }
            }
            break;

        default:
            if(_s(name).starts_with("--") && _s(name).size() >= 3 && (value.empty() || is_declaration_value(value)))
            {
                add_parsed_property(name, property_value(value, important));
            }
        }
    }

    void style::add_property(string_id name, const std::string& value, const std::string& baseurl, bool important,
                             document_container* container)
    {
        auto tokens = normalize(value, f_componentize | f_remove_whitespace);
        add_property(name, tokens, baseurl, important, container);
    }
} // namespace yurba::html
