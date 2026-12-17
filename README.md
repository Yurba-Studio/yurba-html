# YurbaHTML

A lightweight, independent HTML/CSS rendering engine in C++, not based on Chromium, WebKit or Gecko

[Documentation](docs/index.md) ⋅ [Getting started](docs/01-start.md) ⋅ [Building](docs/02-building.md) ⋅ [API](docs/03-api.md)

```cpp
#include <yurba/html.h>

my_container container;   // your yurba::html::document_container
auto doc = yurba::html::document::createFromString("<p>Hello <b>world</b></p>", &container);
doc->render(800);         // lay out at 800 CSS px
yurba::html::position clip(0, 0, 800, 600);
doc->draw(my_hdc, 0, 0, &clip);   // my_hdc: whatever your container understands
```

## What it has

- **HTML parsing** with [lexbor](https://github.com/lexbor/lexbor): HTML5 tree construction, `innerHTML` fragments,
  encodings, XHTML served as `application/xhtml+xml`.
- **CSS**: tokenizer and parser, selectors up to `:has()`, `:is()`, `:where()`, `@scope`; the cascade with `@layer`,
  `@container`, `@supports`, `@media`, `@property`, custom properties, `calc()` and the newer math and colour
  functions; CSS animations, transitions and the Web Animations timing values.
- **Layout**: block, inline (line breaking, bidi text, `::first-line`, `::first-letter`), flex, grid with subgrid,
  tables, multi-column, positioned and sticky boxes, anchor positioning, vertical writing modes, scroll containers,
  the top layer (`<dialog>`, popover).
- **Interaction**: hit testing, hover, active and focus states, text selection and caret, find in page, form controls
  with validation and undo, `contenteditable` and design mode, scrollbars and the resize grip.
- **Incremental updates**: restyles, render tree rebuilds and layouts limited to what a change touches, with the
  areas to repaint.
- **Web fonts**: WOFF and WOFF2 to TrueType/OpenType, with table checks (`font_decoder.h`, `sfnt.h`).
- **Unicode**: line-break classes, general categories, scripts, ECMAScript binary properties and normalization
  (`unicode.h`), generated from the Unicode database.
- **Helpers**: `codec.h` (base64, hex, percent and HTML escapes, UTF-8/UTF-16, MIME types) and `json.h` (a JSON
  reader and writer), header-only.

The engine draws, loads and decodes nothing itself: fonts, drawing, images, media, clipboard and navigation go
through `yurba::html::document_container`, and scripts run in a separate layer that drives the document tree. A program
links the `yurba-html` target, which brings `lexbor`, `woff2`, `brotli` and `yurba-svg` ([YurbaSVG](https://github.com/Yurba-Studio/yurba-svg)) with it.

The project also holds the CMake module and scripts that every Yurba project builds with: see
[Build system](docs/06-build-system.md).

## Build and test

```
cmake --preset x64-release
cmake --build --preset x64-release
dist\x64-release\codec_test.exe
dist\x64-release\json_test.exe
bash ../YurbaBrowser/tools/scripts/check.sh --build
```
