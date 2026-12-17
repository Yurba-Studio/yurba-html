# The pieces and the source layout

## The pieces

```
HTML text ──document::parse──► element tree (no styles)
                                   │ finalize(): style sheets, cascade, computed styles
                                   ▼
                              render tree (render_item per box)
                                   │ render(max_width): layout
                                   ▼
                              positioned boxes ──draw(hdc, x, y, clip)──► document_container calls
```

After the first layout every pass is incremental: a change restyles, rebuilds and lays out only what it touches (see
[Changes after the first layout](../03-api.md#changes-after-the-first-layout)).

## Source layout

The public headers are in `include/yurba/html/`. The sources are in folders of `src/` by area:

| Folder | What it holds |
| --- | --- |
| `src/html/` | string helpers (`html.cpp`), HTML microsyntaxes, URLs |
| `src/dom/` | the document, elements (`element`, `html_tag*`, `el_*`), selection, element animations, string ids |
| `src/css/` | CSS syntax, values, selectors, media queries, declared and computed styles |
| `src/layout/` | render items, formatting contexts, flex, grid, tables, line boxes, text joining |
| `src/paint/` | the display list and its wire format, backgrounds, the container's default methods |
| `src/text/` | Unicode data and line breaking, encodings, UTF-8, fonts, number parsing |

`codec.h` and `json.h` are header-only ([API](../03-api.md#codech-and-jsonh)); `tools/tests/codec_test.cpp` and
`json_test.cpp` test them.

`src/internal.h` is shared by all of them; a folder's own shared header (`document_internal.h`, `html_tag_internal.h`,
`style_internal.h`, `render_item_util.h`) is next to the files that use it.

| Area | Files |
| --- | --- |
| Document | `document*`: `document.cpp` (creation, finalize, fonts, units), `document_parse` (parsing), `document_sheets` (style sheets), `document_restyle` and `document_changes` (invalidation, queued changes, animations), `document_render_tree` (rebuilds, style sharing), `document_layout` (render passes, damage, viewport), `document_focus` (editing, focus, forms), `document_input` (mouse, scroll, scrollbars); selection and find in `text_selection.cpp` |
| Platform interface | `document_container.h` (+ `media.h` for players, capture, recorder, speech, audio) |
| Element tree | `element.*` (base), `html_tag*` (any HTML element; computed styles, selector matching, painting and pseudo-elements in their own files), `el_*.*` (special elements: `el_text`, `el_image`, `el_table`, `el_control`, `el_meter`, `el_media`, `el_iframe`, `el_embed`, `el_canvas`, `el_svg`, `el_style`, `el_link`, `el_script`...) |
| CSS syntax | `css_tokenizer.*`, `css_parser.*`, `stylesheet.*`, `css_selector.*`, `media_query.*`, `css_property_registry.*` |
| Values | `css_length.*`, `css_calc.*`, `web_color.*`, `gradient.*`, `background.*`, `borders.h`, `css_transform.*`, `css_filter.*`, `css_clip_path.*`, `css_border_image.*` |
| Cascade and computed style | `style*` (declared values: `style.cpp` longhands, `style_shorthands.cpp`, `style_grid.cpp`; `style_cascade.cpp` var() and cascade order), `css_properties.*` (computed values of one element) |
| Animations | `css_animation.*` (keyframes, timing), `element_animations.*` (running animations and transitions) |
| Render tree and layout | `render_item*` (base box; scrolling, positioned boxes, damage, drawing, hit tests and multi-column in their own files), `render_block*`, `render_inline*`, `render_flex.*` + `flex_item`/`flex_line`, `render_grid.*`, `render_table.*` + `table.*`, `render_image.*`, `formatting_context.*`, `line_box.*`, `scroll_view.h` |
| Text | `line_break.*` (UAX #14), `el_text.*`, `text_selection.cpp`, `codepoint.*`, `utf8_strings.*`, `encodings.*`, `strtod.cpp` (CSS and HTML numbers, through `std::from_chars`) |
| Drawing record | `display_list.*`: drawing calls recorded for replay on another thread or container |
| Fonts | `font_description.h`, `font_face.h`, `font_decoder.*`, `sfnt.*` |
| Unicode | `unicode.*`, generated `line_break_tables.h`, `unicode_tables.h`, `unicode_data.h` ([Unicode data](10-unicode-data.md)) |
| Strings | `string_id.*`: interned names (`_div_`, `_width_`...) used everywhere instead of strings |
| Default styles | `master_css.h`: the user-agent style sheet |
| Third-party | `third_party/`: lexbor, WOFF2, Brotli, stb_image; versions and local changes in [Third-party libraries](../07-third-party.md) |

Next: [Parsing and style sheets](02-parsing-and-style-sheets.md).
