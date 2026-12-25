# API

Namespace `yurba::html`, header `<yurba/html.h>` (the rest is in `include/yurba/html/`). A document is used from one
thread at a time (see [Threads and memory](04-architecture/09-threads-and-memory.md)). Coordinates are CSS pixels;
`pixel_t` is a float.

## `document`

`yurba/html/document.h`. Held by `std::shared_ptr` (`document::ptr`).

| Member | What it does |
| --- | --- |
| `static createFromString(html, container, master_styles = master_css, user_styles = {})` | Parses the HTML and applies the styles. |
| `static parse(html, container, ...)`, `finalize()` | The same in two steps: `parse` builds the element tree only, `finalize()` (or the first `render()`) applies the styles, so a script layer can run before the first style pass. |
| `render(max_width)` | Lays the page out at a width in CSS px. |
| `draw(hdc, x, y, clip)` | Draws through the container's calls; `hdc` is an opaque handle owned by the container. |
| `on_mouse_over`, `on_lbutton_down`, `on_lbutton_up`, `on_key_down`, `on_char`, `on_scroll` | [Input](#input). |
| `refresh_style(el, ...)`, `restyle(el)` | Restyle after a change ([Changes after the first layout](#changes-after-the-first-layout)). |
| `take_layout_damage(boxes)`, `take_paint_boxes(boxes)` | The areas to repaint after a render. |
| `add_stylesheet(text, baseurl, media)`, `add_user_styles(text)` | An author sheet; rules for the user-origin sheet (a content blocker's hiding rules). |
| `dump(dumper&)` | Prints the element tree. |

## `document_container`

`yurba/html/document_container.h`: everything the engine asks of the platform. The pure virtual methods are the ones
in [Getting started](01-start.md): fonts and text measurement, drawing, images, clipping, viewport, media features,
language, cursor, element creation and a few callbacks. The rest have defaults.

### Fonts

`create_font` returns an opaque handle and fills `font_metrics`. The engine measures every word through `text_width`,
so cache measurements. `web_font_state` and `font_installed` let `@font-face` loading and `document.fonts` work;
`web_font_data(url, bytes)` gets the file a script fetched with `FontFace.load()`, for a host that defers its own
downloads. When deferred web fonts arrive, `document::web_fonts_loaded(families)` restyles the elements that used a
fallback for them at the next update.

### Images

`load_image` starts a load and `get_image_size` answers the size once it is known. When an image arrives, the host
restyles the elements that show it and calls `render()` again. `can_draw_svg` and `draw_svg` draw an inline `<svg>`
from a `svg_picture`; without them it is drawn as a `data:` URL image.

### Media features

`get_media_features` answers media queries: viewport and device size, resolution, `prefers-color-scheme`,
`prefers-reduced-motion`, `prefers-reduced-transparency`, `prefers-contrast`, `forced-colors`, pointer and hover.
Change them, then restyle.

### Layers and caching

`push_layer` and `pop_layer` (opacity, transform, blend, isolation) and `push_filter` give the full CSS effects;
without them the content is drawn flat. `begin_cached_layer` and `end_cached_layer` let a container keep a bitmap of a
subtree between frames, keyed by a version the engine bumps on change.

### Style sheets of a live page

`import_css` loads a `<link>` sheet synchronously. A host that returns true from `import_css_async` loads a sheet
added later (by a script, or a new `href`) itself and calls the given callback on the document's thread, so the page
keeps running meanwhile. `allow_inline_style(nonce, text)` is the CSP check for inline sheets. `on_sheets_repaired`
reports a sheet the document had to apply again ([Sheet repair](04-architecture/08-sheets-and-selectors.md#sheet-repair)).

### Media

`yurba/html/media.h` has the interfaces for players, capture, recording, speech and WebCodecs (`video_codecs`,
`video_encoder`, `video_decoder`); the script engine makes them (YurbaHTML-JS on Windows). A paused player may release
its decoder (`suspend`), and a silent one in a hidden view too while it plays (`suspend_playing`); the page never
notices. The container only draws a player's current frame (`draw_media`).

### Controls, forms and focus

Form controls are drawn by the engine; a `<select>` popup is requested with `show_select_popup`, which may show its
own or let the engine draw one, and reports the choice with `document::select_option()`. `-webkit-text-stroke` is
drawn by `draw_text_stroke`; a container without it leaves the text filled only. The lines of `text-decoration` come
through `draw_text_line`, one call for a bar, a row of dots or dashes, or a wave.

| Callback | When |
| --- | --- |
| `on_control_event(el, type)` | `input`, `change` or `selectionchange` of a field |
| `pattern_matches(pattern, value)` | A `pattern` attribute against a value by the script engine: 1, 0, or -1 for the built-in fallback |
| `on_control_before_input(el, input_type, data)` | before the user edits a field; true cancels |
| `on_form_submit(form, submitter)`, `navigate_form(...)` | a form is sent; true from the first cancels |
| `on_focus_leaving(old, next)`, `on_focus_changed(old, new)` | the focus moves, in two steps |
| `on_focus_frame(owner)` | the focus goes into an `<iframe>`'s frame, or back to this document's (null) |
| `on_focus_unfocusable()` | the focused element can no longer have the focus: schedule a task that calls `document::take_focus_check()` |
| `on_element_click(el)`, `on_anchor_click(url, el)`, `on_mouse_event(el, event)` | clicks and pointer events |
| `get_clipboard_text`, `set_clipboard_data`, `get_clipboard_html` | the clipboard |

## Input

```cpp
auto redraw = [&](const yurba::html::position& box) { invalidate(box); };
doc->on_mouse_over(x, y, client_x, client_y, redraw);
doc->on_lbutton_down(x, y, client_x, client_y, redraw);
doc->on_lbutton_up(x, y, client_x, client_y, redraw);
doc->on_key_down(yurba::html::key_left, ctrl, shift, redraw);   // control_key: key_left, key_enter...
doc->on_char(U'a', redraw);
```

`x`, `y` are in the document, `client_x`, `client_y` in the viewport. The input methods return whether something
changed and report the areas to repaint through the `redraw_box` callback. `scrollbar_down`, `scrollbar_move`,
`scrollbar_up` and `scrollbar_repeat` drive the engine's scrollbars and the resize grip.

A release clicks the nearest common ancestor of the pressed element and the one under the release point
(`on_element_click`), as in Chrome. A press on the canvas below the body hits no box and is a press on the root
element, so it clicks `<html>`; a release with no press before it clicks nothing.

`control_key` has `key_z` and `key_y` for undo and redo in text fields: map them from the virtual key, which on
Windows is the Latin letter of the key on any keyboard layout.

## Changes after the first layout

A host (usually the script layer) changes the tree or styles and then asks what to redo:

- `refresh_style(el, layout, layer_only, inline_only)` and `restyle(el)` run the cascade again for an element (and
  its subtree when needed). `layer_only` marks a change of only `transform` or `opacity`, which needs no layout and no
  repaint of the content.
- Structural changes (insert, remove, attribute changes that affect selectors) are collected
  (`collect_structure_changes`), and only the affected render blocks are rebuilt.
- Work a script would repeat is batched until the next style read or render: inserted subtrees are styled together
  (`queue_inserted`, `flush_inserted`), and so are inline style writes that change layout (`queue_inline_style`).
  Inline style writes that change no layout (`transform`, `opacity`, `z-index`, colours) are queued too
  (`queue_paint_style`) and applied once per element by `flush_paint_styles`: the script layer calls it at the end of
  each task, and every style or layout read (`ensure_style`, `ensure_layout`, `take_paint_boxes`) calls it first, so a
  read always sees the value just written. Writes of `transition*` and `animation*` restyle at once: a value written
  after them in the same task must transition from the value before.
- A pseudo-class set by a script (`:defined`, `:state()`) restyles only what depends on it (`pseudo_class_changed`).
  New sheets restyle only the elements they match, a shadow tree's sheet only its host's subtree.
- Inside a `display: none` subtree, restyles and inserted subtrees wait until it is shown (`defer_hidden`): the
  subtree's top is marked, and when it gets another display its whole subtree is restyled, with no transitions. A host
  that reads a style there calls `ensure_hidden_style(el)` after `ensure_style()` or `ensure_layout()`; it restyles the
  elements from that subtree's top down to `el`. Inline `<svg>` elements and new subtrees with SVG definitions in them
  are styled at once: other SVGs draw from them.
- After the next `render()`, `take_layout_damage(boxes)` and `take_paint_boxes(boxes)` return the document areas that
  must be repainted. `false` means the areas are unknown: repaint everything.

How the engine does this inside: [The render tree](04-architecture/04-render-tree.md) and
[Layout and drawing](04-architecture/05-layout-and-drawing.md).

## Selection and find

A press that would start a text selection first asks `on_select_start(node)`; true (a canceled `selectstart`) starts
none. A press on `user-select: none` (taken up the ancestors past `auto`) starts no selection and asks nothing.

The selection is painted as Chrome paints it on Windows: `#3367D1` under white text, the height of each line box, a
space's width more at each selected line end, and a tint over a selected image. `view_active()` (default true) says
whether the view is focused; while it is not, the selection is `#C8C8C8` under `#323232` text. A host with several
views answers it per view and repaints when it changes. Author `::selection` rules give the background and text
colour instead. A text field inside the selection shows its text selected too. A double click selects a word with the
spaces after it, a triple click its paragraph (`on_lbutton_tripleclick`); the host counts the clicks.

Find in page (`set_find_matches`) marks the matches as Chrome does: opaque `#FFFF00`, the current one `#FF9632`, both
under black text and in the height of the text, a match across several nodes included.

## `codec.h` and `json.h`

Two header-only libraries that need nothing else of the engine:

- `yurba/html/codec.h`: base64, hex, percent and HTML escapes, JSON string quoting, UTF-8/UTF-16 conversion, ASCII
  case, a MIME type table, random tokens, `FILETIME` conversion.
- `yurba/html/json.h`: a JSON reader and writer. Numbers go through
  [`std::from_chars`](https://en.cppreference.com/w/cpp/utility/from_chars) and
  [`std::to_chars`](https://en.cppreference.com/w/cpp/utility/to_chars), so the C locale can't change them.

## Counters

`yurba/html/live_count.h`: `live_total()` counts live documents, elements and render items for leak checks; each
thread counts in its own block without a lock, and `live_total()` adds the blocks up. `document::sheet_stats()`
counts what the author sheets are made of.

Next: [Architecture](04-architecture/index.md).
