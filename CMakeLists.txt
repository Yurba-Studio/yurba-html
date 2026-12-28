# Builds by itself (cmake --preset x64-release); other projects use it through yurba_require().
cmake_minimum_required(VERSION 3.28)
project(YurbaHTML LANGUAGES C CXX)
if(NOT COMMAND yurba_require)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/YurbaCommon.cmake)
endif()
yurba_require(YurbaSVG TAG b32d76500e4394d12287302afe6d05fcd6dac5e1)

add_library(yurba-html STATIC
    src/paint/background.cpp
    src/paint/display_list.cpp
    src/paint/display_list_wire.cpp
    src/paint/text_decoration.cpp
    src/text/codepoint.cpp
    src/css/css_borders.cpp
    src/css/css_calc.cpp
    src/css/css_transform.cpp
    src/css/css_filter.cpp
    src/css/css_clip_path.cpp
    src/css/css_border_image.cpp
    src/css/css_property_registry.cpp
    src/css/css_animation.cpp
    src/dom/element_animations.cpp
    src/dom/element_animations_written.cpp
    src/dom/element_animations_values.cpp
    src/dom/element_animations_scroll.cpp
    src/css/css_length.cpp
    src/css/css_parser.cpp
    src/css/css_properties.cpp
    src/css/css_properties_signature.cpp
    src/css/css_properties_paint.cpp
    src/css/css_properties_layout.cpp
    src/css/css_properties_groups.cpp
    src/css/css_properties_font.cpp
    src/css/css_properties_animation.cpp
    src/css/css_selector.cpp
    src/css/css_selector_parser.cpp
    src/css/css_tokenizer.cpp
    src/css/color_functions.cpp
    src/dom/document.cpp
    src/dom/document_render_tree.cpp
    src/dom/document_render_blocks.cpp
    src/dom/document_box_update.cpp
    src/dom/document_restyle.cpp
    src/dom/document_layout.cpp
    src/dom/document_parse.cpp
    src/dom/fragment_scan.cpp
    src/dom/document_changes.cpp
    src/dom/document_counters.cpp
    src/dom/document_focus.cpp
    src/dom/document_finalize.cpp
    src/dom/document_fields.cpp
    src/dom/document_input.cpp
    src/dom/document_sheets.cpp
    src/dom/document_sheet_repair.cpp
    src/dom/document_sheet_preparse.cpp
    src/dom/document_sheet_groups.cpp
    src/dom/document_style_sharing.cpp
    src/dom/document_states.cpp
    src/dom/document_xhtml.cpp
    src/dom/document_tables.cpp
    src/dom/document_overlay.cpp
    src/dom/document_new_rules.cpp
    src/dom/document_animations.cpp
    src/paint/document_container.cpp
    src/dom/element.cpp
    src/dom/el_anchor.cpp
    src/dom/el_base.cpp
    src/dom/el_before_after.cpp
    src/dom/el_body.cpp
    src/dom/el_break.cpp
    src/dom/el_cdata.cpp
    src/dom/el_comment.cpp
    src/dom/el_control.cpp
    src/dom/el_control_edit.cpp
    src/dom/el_control_caret.cpp
    src/dom/el_meter.cpp
    src/dom/el_option.cpp
    src/dom/form_validity.cpp
    src/dom/text_selection.cpp
    src/dom/text_selection_runs.cpp
    src/dom/text_selection_paint.cpp
    src/dom/el_div.cpp
    src/dom/el_font.cpp
    src/dom/el_image.cpp
    src/dom/el_svg.cpp
    src/dom/el_svg_pictures.cpp
    src/dom/el_svg_markup.cpp
    src/dom/el_svg_foreign.cpp
    src/dom/el_canvas.cpp
    src/dom/el_media.cpp
    src/dom/el_iframe.cpp
    src/dom/el_embed.cpp
    src/dom/el_link.cpp
    src/dom/el_para.cpp
    src/dom/el_script.cpp
    src/dom/el_space.cpp
    src/dom/el_style.cpp
    src/dom/el_table.cpp
    src/dom/el_td.cpp
    src/dom/el_text.cpp
    src/dom/el_text_draw.cpp
    src/dom/el_text_breaks.cpp
    src/dom/el_title.cpp
    src/dom/el_tr.cpp
    src/text/encodings.cpp
    src/layout/flex_item.cpp
    src/layout/flex_line.cpp
    src/layout/formatting_context.cpp
    src/css/gradient.cpp
    src/html/html.cpp
    src/html/html_microsyntaxes.cpp
    src/dom/html_tag.cpp
    src/dom/html_tag_compute.cpp
    src/dom/html_tag_select.cpp
    src/dom/html_tag_paint.cpp
    src/dom/html_tag_pseudo.cpp
    src/dom/html_tag_pseudo_classes.cpp
    src/dom/html_tag_rules.cpp
    src/dom/html_tag_events.cpp
    src/dom/iterators.cpp
    src/layout/line_box.cpp
    src/layout/line_box_finish.cpp
    src/layout/line_box_breaks.cpp
    src/layout/line_box_bidi.cpp
    src/text/line_break.cpp
    src/text/unicode.cpp
    src/css/media_query.cpp
    src/text/num_cvt.cpp
    src/layout/render_block.cpp
    src/layout/render_block_context.cpp
    src/layout/render_fieldset.cpp
    src/layout/render_flex.cpp
    src/layout/render_grid.cpp
    src/layout/render_image.cpp
    src/layout/render_inline_context.cpp
    src/layout/text_join.cpp
    src/layout/text_flow.cpp
    src/layout/text_flow_layout.cpp
    src/layout/text_check.cpp
    src/layout/layout_check.cpp
    src/layout/render_item.cpp
    src/layout/render_item_scroll.cpp
    src/layout/render_item_positioned.cpp
    src/layout/render_item_abspos.cpp
    src/layout/render_item_anchor.cpp
    src/layout/render_item_damage.cpp
    src/layout/damage_check.cpp
    src/layout/render_item_draw.cpp
    src/layout/render_item_hit.cpp
    src/layout/render_item_multicol.cpp
    src/layout/render_item_intrinsic.cpp
    src/layout/render_item_ink.cpp
    src/layout/render_item_context.cpp
    src/layout/render_table.cpp
    src/dom/string_id.cpp
    src/text/strtod.cpp
    src/css/style.cpp
    src/css/style_declarations.cpp
    src/css/style_logical.cpp
    src/css/style_box.cpp
    src/css/style_flex.cpp
    src/css/style_border.cpp
    src/css/style_background.cpp
    src/css/style_text.cpp
    src/css/style_font.cpp
    src/css/style_effects.cpp
    src/css/style_cascade.cpp
    src/css/style_pool.cpp
    src/css/style_grid.cpp
    src/css/stylesheet.cpp
    src/css/stylesheet_selectors.cpp
    src/css/stylesheet_index.cpp
    src/css/stylesheet_at_rules.cpp
    src/layout/table.cpp
    src/layout/inline_intrinsic.cpp
    src/layout/grid_tracks.cpp
    src/layout/grid_template.cpp
    src/layout/grid_setup.cpp
    src/html/url.cpp
    src/text/utf8_strings.cpp
    src/css/web_color.cpp
    src/text/font_decoder.cpp
    src/text/sfnt.cpp
    src/text/sfnt_instance.cpp
)
target_include_directories(yurba-html PUBLIC include PRIVATE include/yurba/html src src/html src/dom src/css src/layout src/paint src/text)
target_compile_definitions(yurba-html PRIVATE WIN32 _LIB)
target_compile_options(yurba-html PRIVATE /permissive- /utf-8)
# yurba-svg: inline <svg> is built and hit-tested with it; the container draws with it as well
target_link_libraries(yurba-html PUBLIC yurba-svg PRIVATE lexbor woff2 zlib ada)
yurba_standard(yurba-html 23 NO_C11)

# unit test of include/yurba/html/codec.h
add_executable(codec_test tests/codec_test.cpp)
target_include_directories(codec_test PRIVATE include)
target_compile_options(codec_test PRIVATE /utf-8)
yurba_standard(codec_test 23 NO_C11)

# unit test of include/yurba/html/json.h
add_executable(json_test tests/json_test.cpp)
target_include_directories(json_test PRIVATE include)
target_compile_options(json_test PRIVATE /utf-8)
yurba_standard(json_test 23 NO_C11)

# unit test of display_list::read; it links the whole library, so it is built only when asked for
add_executable(display_list_test EXCLUDE_FROM_ALL tests/display_list_test.cpp)
target_compile_options(display_list_test PRIVATE /permissive- /utf-8)
target_link_libraries(display_list_test PRIVATE yurba-html)
yurba_standard(display_list_test 23 NO_C11)

# unit test of the number, encoding and font code; it links the whole library, so it is built only when asked for
add_executable(text_test EXCLUDE_FROM_ALL tests/text_test.cpp)
target_compile_options(text_test PRIVATE /permissive- /utf-8)
target_link_libraries(text_test PRIVATE yurba-html)
yurba_standard(text_test 23 NO_C11)

add_library(lexbor STATIC
    third_party/lexbor/source/lexbor/core/array.c
    third_party/lexbor/source/lexbor/core/array_obj.c
    third_party/lexbor/source/lexbor/core/avl.c
    third_party/lexbor/source/lexbor/core/bst.c
    third_party/lexbor/source/lexbor/core/bst_map.c
    third_party/lexbor/source/lexbor/core/conv.c
    third_party/lexbor/source/lexbor/core/diyfp.c
    third_party/lexbor/source/lexbor/core/dobject.c
    third_party/lexbor/source/lexbor/core/dtoa.c
    third_party/lexbor/source/lexbor/core/hash.c
    third_party/lexbor/source/lexbor/core/in.c
    third_party/lexbor/source/lexbor/core/mem.c
    third_party/lexbor/source/lexbor/core/mraw.c
    third_party/lexbor/source/lexbor/core/plog.c
    third_party/lexbor/source/lexbor/core/print.c
    third_party/lexbor/source/lexbor/core/serialize.c
    third_party/lexbor/source/lexbor/core/shs.c
    third_party/lexbor/source/lexbor/core/str.c
    third_party/lexbor/source/lexbor/core/strtod.c
    third_party/lexbor/source/lexbor/core/utils.c
    third_party/lexbor/source/lexbor/encoding/decode.c
    third_party/lexbor/source/lexbor/encoding/encode.c
    third_party/lexbor/source/lexbor/encoding/encoding.c
    third_party/lexbor/source/lexbor/encoding/multi_res.c
    third_party/lexbor/source/lexbor/encoding/range_res.c
    third_party/lexbor/source/lexbor/encoding/res.c
    third_party/lexbor/source/lexbor/encoding/single_res.c
    third_party/lexbor/source/lexbor/dom/collection.c
    third_party/lexbor/source/lexbor/dom/exception.c
    third_party/lexbor/source/lexbor/dom/interface.c
    third_party/lexbor/source/lexbor/dom/interfaces/attr.c
    third_party/lexbor/source/lexbor/dom/interfaces/cdata_section.c
    third_party/lexbor/source/lexbor/dom/interfaces/character_data.c
    third_party/lexbor/source/lexbor/dom/interfaces/comment.c
    third_party/lexbor/source/lexbor/dom/interfaces/document.c
    third_party/lexbor/source/lexbor/dom/interfaces/document_fragment.c
    third_party/lexbor/source/lexbor/dom/interfaces/document_type.c
    third_party/lexbor/source/lexbor/dom/interfaces/element.c
    third_party/lexbor/source/lexbor/dom/interfaces/event_target.c
    third_party/lexbor/source/lexbor/dom/interfaces/node.c
    third_party/lexbor/source/lexbor/dom/interfaces/processing_instruction.c
    third_party/lexbor/source/lexbor/dom/interfaces/shadow_root.c
    third_party/lexbor/source/lexbor/dom/interfaces/text.c
    third_party/lexbor/source/lexbor/html/attribute_steps.c
    third_party/lexbor/source/lexbor/html/common.c
    third_party/lexbor/source/lexbor/html/element_steps.c
    third_party/lexbor/source/lexbor/html/encoding.c
    third_party/lexbor/source/lexbor/html/interface.c
    third_party/lexbor/source/lexbor/html/interfaces/anchor_element.c
    third_party/lexbor/source/lexbor/html/interfaces/area_element.c
    third_party/lexbor/source/lexbor/html/interfaces/audio_element.c
    third_party/lexbor/source/lexbor/html/interfaces/base_element.c
    third_party/lexbor/source/lexbor/html/interfaces/body_element.c
    third_party/lexbor/source/lexbor/html/interfaces/br_element.c
    third_party/lexbor/source/lexbor/html/interfaces/button_element.c
    third_party/lexbor/source/lexbor/html/interfaces/canvas_element.c
    third_party/lexbor/source/lexbor/html/interfaces/d_list_element.c
    third_party/lexbor/source/lexbor/html/interfaces/data_element.c
    third_party/lexbor/source/lexbor/html/interfaces/data_list_element.c
    third_party/lexbor/source/lexbor/html/interfaces/details_element.c
    third_party/lexbor/source/lexbor/html/interfaces/dialog_element.c
    third_party/lexbor/source/lexbor/html/interfaces/directory_element.c
    third_party/lexbor/source/lexbor/html/interfaces/div_element.c
    third_party/lexbor/source/lexbor/html/interfaces/document.c
    third_party/lexbor/source/lexbor/html/interfaces/element.c
    third_party/lexbor/source/lexbor/html/interfaces/embed_element.c
    third_party/lexbor/source/lexbor/html/interfaces/field_set_element.c
    third_party/lexbor/source/lexbor/html/interfaces/font_element.c
    third_party/lexbor/source/lexbor/html/interfaces/form_element.c
    third_party/lexbor/source/lexbor/html/interfaces/frame_element.c
    third_party/lexbor/source/lexbor/html/interfaces/frame_set_element.c
    third_party/lexbor/source/lexbor/html/interfaces/head_element.c
    third_party/lexbor/source/lexbor/html/interfaces/heading_element.c
    third_party/lexbor/source/lexbor/html/interfaces/hr_element.c
    third_party/lexbor/source/lexbor/html/interfaces/html_element.c
    third_party/lexbor/source/lexbor/html/interfaces/iframe_element.c
    third_party/lexbor/source/lexbor/html/interfaces/image_element.c
    third_party/lexbor/source/lexbor/html/interfaces/input_element.c
    third_party/lexbor/source/lexbor/html/interfaces/label_element.c
    third_party/lexbor/source/lexbor/html/interfaces/legend_element.c
    third_party/lexbor/source/lexbor/html/interfaces/li_element.c
    third_party/lexbor/source/lexbor/html/interfaces/link_element.c
    third_party/lexbor/source/lexbor/html/interfaces/map_element.c
    third_party/lexbor/source/lexbor/html/interfaces/marquee_element.c
    third_party/lexbor/source/lexbor/html/interfaces/media_element.c
    third_party/lexbor/source/lexbor/html/interfaces/menu_element.c
    third_party/lexbor/source/lexbor/html/interfaces/meta_element.c
    third_party/lexbor/source/lexbor/html/interfaces/meter_element.c
    third_party/lexbor/source/lexbor/html/interfaces/mod_element.c
    third_party/lexbor/source/lexbor/html/interfaces/o_list_element.c
    third_party/lexbor/source/lexbor/html/interfaces/object_element.c
    third_party/lexbor/source/lexbor/html/interfaces/opt_group_element.c
    third_party/lexbor/source/lexbor/html/interfaces/option_element.c
    third_party/lexbor/source/lexbor/html/interfaces/output_element.c
    third_party/lexbor/source/lexbor/html/interfaces/paragraph_element.c
    third_party/lexbor/source/lexbor/html/interfaces/param_element.c
    third_party/lexbor/source/lexbor/html/interfaces/picture_element.c
    third_party/lexbor/source/lexbor/html/interfaces/pre_element.c
    third_party/lexbor/source/lexbor/html/interfaces/progress_element.c
    third_party/lexbor/source/lexbor/html/interfaces/quote_element.c
    third_party/lexbor/source/lexbor/html/interfaces/script_element.c
    third_party/lexbor/source/lexbor/html/interfaces/search_element.c
    third_party/lexbor/source/lexbor/html/interfaces/select_element.c
    third_party/lexbor/source/lexbor/html/interfaces/selectedcontent_element.c
    third_party/lexbor/source/lexbor/html/interfaces/slot_element.c
    third_party/lexbor/source/lexbor/html/interfaces/source_element.c
    third_party/lexbor/source/lexbor/html/interfaces/span_element.c
    third_party/lexbor/source/lexbor/html/interfaces/style_element.c
    third_party/lexbor/source/lexbor/html/interfaces/table_caption_element.c
    third_party/lexbor/source/lexbor/html/interfaces/table_cell_element.c
    third_party/lexbor/source/lexbor/html/interfaces/table_col_element.c
    third_party/lexbor/source/lexbor/html/interfaces/table_element.c
    third_party/lexbor/source/lexbor/html/interfaces/table_row_element.c
    third_party/lexbor/source/lexbor/html/interfaces/table_section_element.c
    third_party/lexbor/source/lexbor/html/interfaces/template_element.c
    third_party/lexbor/source/lexbor/html/interfaces/text_area_element.c
    third_party/lexbor/source/lexbor/html/interfaces/time_element.c
    third_party/lexbor/source/lexbor/html/interfaces/title_element.c
    third_party/lexbor/source/lexbor/html/interfaces/track_element.c
    third_party/lexbor/source/lexbor/html/interfaces/u_list_element.c
    third_party/lexbor/source/lexbor/html/interfaces/unknown_element.c
    third_party/lexbor/source/lexbor/html/interfaces/video_element.c
    third_party/lexbor/source/lexbor/html/interfaces/window.c
    third_party/lexbor/source/lexbor/html/node.c
    third_party/lexbor/source/lexbor/html/parser.c
    third_party/lexbor/source/lexbor/html/serialize.c
    third_party/lexbor/source/lexbor/html/serialize_ext.c
    third_party/lexbor/source/lexbor/html/tag.c
    third_party/lexbor/source/lexbor/html/token.c
    third_party/lexbor/source/lexbor/html/token_attr.c
    third_party/lexbor/source/lexbor/html/tokenizer.c
    third_party/lexbor/source/lexbor/html/tokenizer/error.c
    third_party/lexbor/source/lexbor/html/tokenizer/state.c
    third_party/lexbor/source/lexbor/html/tokenizer/state_comment.c
    third_party/lexbor/source/lexbor/html/tokenizer/state_doctype.c
    third_party/lexbor/source/lexbor/html/tokenizer/state_rawtext.c
    third_party/lexbor/source/lexbor/html/tokenizer/state_rcdata.c
    third_party/lexbor/source/lexbor/html/tokenizer/state_script.c
    third_party/lexbor/source/lexbor/html/tree.c
    third_party/lexbor/source/lexbor/html/tree/active_formatting.c
    third_party/lexbor/source/lexbor/html/tree/error.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/after_after_body.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/after_after_frameset.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/after_body.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/after_frameset.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/after_head.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/before_head.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/before_html.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/foreign_content.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_body.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_caption.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_cell.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_column_group.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_frameset.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_head.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_head_noscript.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_row.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_table.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_table_body.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_table_text.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/in_template.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/initial.c
    third_party/lexbor/source/lexbor/html/tree/insertion_mode/text.c
    third_party/lexbor/source/lexbor/html/tree/open_elements.c
    third_party/lexbor/source/lexbor/html/tree/template_insertion.c
    third_party/lexbor/source/lexbor/ns/ns.c
    third_party/lexbor/source/lexbor/ports/windows_nt/lexbor/core/fs.c
    third_party/lexbor/source/lexbor/ports/windows_nt/lexbor/core/memory.c
    third_party/lexbor/source/lexbor/ports/windows_nt/lexbor/core/perf.c
    third_party/lexbor/source/lexbor/tag/tag.c
)
target_include_directories(lexbor PUBLIC third_party/lexbor/source)
target_compile_definitions(lexbor PUBLIC LEXBOR_STATIC PRIVATE _CRT_SECURE_NO_WARNINGS)
# its Windows port calls the ANSI file functions by their plain names
target_compile_options(lexbor PRIVATE /UUNICODE /U_UNICODE /wd4100 /wd4244 /wd4267 /wd4018 /wd4146 /wd4334 /wd4996)
yurba_standard(lexbor 23)

# also used by YurbaHTML-Net for Content-Encoding: br
add_library(ada STATIC third_party/ada/ada.cpp)
target_include_directories(ada PUBLIC third_party/ada)
target_compile_options(ada PRIVATE /utf-8)
yurba_standard(ada 23)

add_library(zlib STATIC
    third_party/zlib/adler32.c
    third_party/zlib/compress.c
    third_party/zlib/crc32.c
    third_party/zlib/deflate.c
    third_party/zlib/gzclose.c
    third_party/zlib/gzlib.c
    third_party/zlib/gzread.c
    third_party/zlib/gzwrite.c
    third_party/zlib/infback.c
    third_party/zlib/inffast.c
    third_party/zlib/inflate.c
    third_party/zlib/inftrees.c
    third_party/zlib/trees.c
    third_party/zlib/uncompr.c
    third_party/zlib/zutil.c
)
target_include_directories(zlib PUBLIC third_party/zlib)
target_compile_definitions(zlib PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
target_compile_options(zlib PRIVATE /wd4996 /wd4267 /wd4244)
yurba_standard(zlib 23)

add_library(brotli STATIC
    third_party/brotli/c/common/constants.c
    third_party/brotli/c/common/context.c
    third_party/brotli/c/common/dictionary.c
    third_party/brotli/c/common/platform.c
    third_party/brotli/c/common/shared_dictionary.c
    third_party/brotli/c/common/transform.c
    third_party/brotli/c/dec/bit_reader.c
    third_party/brotli/c/dec/decode.c
    third_party/brotli/c/dec/huffman.c
    third_party/brotli/c/dec/prefix.c
    third_party/brotli/c/dec/state.c
    third_party/brotli/c/dec/static_init.c
)
target_include_directories(brotli PUBLIC third_party/brotli/c/include)
target_compile_definitions(brotli PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_compile_options(brotli PRIVATE /wd4244 /wd4267 /wd4305 /wd4018 /wd4146 /wd4334)
yurba_standard(brotli 23)

add_library(woff2 STATIC
    third_party/woff2/src/table_tags.cc
    third_party/woff2/src/variable_length.cc
    third_party/woff2/src/woff2_common.cc
    third_party/woff2/src/woff2_dec.cc
    third_party/woff2/src/woff2_out.cc
)
target_include_directories(woff2 PUBLIC third_party/woff2/include)
target_compile_definitions(woff2 PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_compile_options(woff2 PRIVATE /wd4244 /wd4267 /wd4305 /wd4018 /wd4146 /wd4334)
target_link_libraries(woff2 PRIVATE brotli)
yurba_standard(woff2 23)

yurba_export(yurba-html lexbor woff2 brotli zlib ada)
