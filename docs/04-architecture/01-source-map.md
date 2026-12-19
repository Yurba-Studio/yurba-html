# The pieces and the source layout

## The pieces

```mermaid
flowchart TD
    A["HTML text"] -->|"document::parse"| B["element tree (no styles)"]
    B -->|"finalize(): style sheets, cascade, computed styles"| C["render tree (render_item per box)"]
    C -->|"render(max_width): layout"| D["positioned boxes"]
    D -->|"draw(hdc, x, y, clip)"| E["document_container calls"]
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

`codec.h` and `json.h` are header-only ([API](../03-api.md#codech-and-jsonh)); `tests/codec_test.cpp` and
`json_test.cpp` test them.

`src/internal.h` is shared by all of them; the headers shared by a few files (`*_internal.h`, `render_item_util.h`,
`render_item_abspos.h`) are next to them.

| Area | Files |
| --- | --- |
| Document | `document.cpp` (creation, fonts, units), `document_types.h` (the types `document.h` uses); the groups of `document_*.cpp` are [below](#the-document-files) |
| Platform interface | `document_container.h`; `media.h`: the player, capture, recorder, speech and audio interfaces the script engine implements |
| Element tree | `element.*` (base), `html_tag*` (any HTML element: `_rules` and `_select` selector matching, `_pseudo_classes`, `_compute` computed styles, `_paint`, `_pseudo` pseudo-elements, `_events` default actions), `el_*.*` (special elements: `el_text`, `el_image`, `el_table`, `el_control`, `el_meter`, `el_media`, `el_iframe`, `el_embed`, `el_canvas`, `el_svg`, `el_style`, `el_link`, `el_script`...), `form_validity.cpp` |
| CSS syntax | `css_tokenizer.*`, `css_parser.*`, `css_selector.*` with `css_selector_parser.cpp`, `media_query.*`, `css_property_registry.*`; `stylesheet*`: rules (`stylesheet.cpp`), at-rules, the selector list (`_selectors`) and its index by id, class and tag (`_index`) |
| Values | `css_length.*`, `css_calc.*`, `web_color.*` with `color_functions.cpp`, `gradient.*`, `background.*`, `borders.h`, `css_transform.*`, `css_filter.*`, `css_clip_path.*`, `css_border_image.*` |
| Cascade and computed style | `style*` (declared values, a file per group of properties: see [Declared values](03-cascade.md#declared-values)), `css_properties*` (computed values of one element, in the copy-on-write groups of `style_groups.h`) |
| Animations | `css_animation.*` (keyframes, timing), `element_animations*` (running animations and transitions; `_values` the animatable properties of `css_properties`, `_written` the ones animated as text, `_scroll` scroll timelines) |
| Render tree and layout | `render_item*` (base box; `_context` containing blocks, `_intrinsic` min- and max-content sizes, `_positioned` with `_abspos` and `_anchor` positioned boxes, `_scroll`, `_damage`, `_ink` the area a box paints, `_draw`, `_hit`, `_multicol`), `render_block*`, `render_inline*` with `inline_intrinsic.cpp`, `render_flex.*` + `flex_item`/`flex_line`, `render_grid.*` + `grid_setup` (items and their places), `grid_template` and `grid_tracks` (track sizes), `render_table.*` + `table.*`, `render_image.*`, `formatting_context.*`, `line_box*` (`_breaks` line ends, `_bidi`, `_finish` vertical alignment), `scroll_view.h` |
| Text | `line_break.*` (UAX #14), `el_text*` (`_breaks` cutting into pieces, `_draw`), `text_selection*` (selection and find; `_runs` the text as drawn, `_paint`), `codepoint.*`, `utf8_strings.*`, `encodings.*`, `strtod.cpp` (CSS and HTML numbers, through `std::from_chars`) |
| Drawing record | `display_list.*`: drawing calls recorded for replay on another thread or container |
| Fonts | `font_description.h`, `font_face.h`, `font_decoder.*`, `sfnt.*`, `sfnt_instance.cpp` (a static font from a variable one) |
| Unicode | `unicode.*`, generated `line_break_tables.h`, `unicode_tables.h`, `unicode_data.h` ([Unicode data](10-unicode-data.md)) |
| Strings | `string_id.*`: interned names (`_div_`, `_width_`...) used everywhere instead of strings |
| Default styles | `master_css.h`: the user-agent style sheet |
| Third-party | `third_party/`: lexbor, ada, zlib, WOFF2, Brotli; versions and local changes in [Third-party libraries](../07-third-party.md) |

### The document files

| Files (`document_*.cpp`) | What they do |
| --- | --- |
| `parse`, `fields`, `xhtml` | HTML to elements, the inner elements of form controls, XHTML rewritten as HTML |
| `sheets`, `sheet_groups`, `sheet_preparse`, `sheet_repair` | style sheets: adding and removing, rules shared between shadow trees, parsing ahead of use, broken text |
| `finalize` | the first styling of the tree |
| `restyle`, `states`, `new_rules`, `style_sharing` | restyles: what a change reaches, `:hover` and other states, rules added later, styles copied between like elements |
| `changes`, `animations` | queued changes, animation frames |
| `render_tree`, `render_blocks`, `tables` | boxes: the whole tree, one block rebuilt, missing table parts |
| `layout`, `overlay` | render passes, damage and the viewport; the boxes drawn as layers over the content |
| `focus`, `input` | focus, editing and forms; mouse, scrolling and scrollbars |

Next: [Parsing and style sheets](02-parsing-and-style-sheets.md).
