# Testing

Build the `x64-release` preset (see [Building](02-building.md)), then run the tests of the header-only helpers:

```
dist\x64-release\codec_test.exe
dist\x64-release\json_test.exe
```

They check `codec.h` and `json.h`, print `FAIL <check>` for each failed check, and exit with the number of failed
checks.

The engine itself is tested through the programs built on it, by the workspace check in YurbaBrowser (from Git Bash;
the exit code is 0 when everything passed):

```
bash ../YurbaBrowser/tools/scripts/check.sh --build
```

`--build` first builds the programs it runs; `--full` adds WPT and the render regression. The script sets
`YURBA_HTML_JOIN_TEXT=now`, so every layout joins text lines.

It checks:

- `parsetest`: lexbor parses 10000 nested `<div>`s on a 256 KB stack;
- `lbtest`: line breaking over the official `deps\icu\LineBreakTest.txt` (19338 cases);
- `normtest`: normalization over the official `deps\icu\NormalizationTest.txt`;
- `regress/<page>`: the pages in YurbaBrowser's `tools/tests/regress/` (DOM, CSS, layout, fonts, compositor layers...),
  each checking itself and printing its passed count; `regress/style-cache-near.html` checks that elements sharing a
  near style cache entry keep their own values and transitions, and `regress/stale-styles.html` runs with
  `YURBA_HTML_TEST_STALE_STYLES=1`, which drops one restyle on purpose;
- `codec_test` and `json_test`.

`YURBA_HTML_FRAGMENT_CHECK=<file>` makes every `innerHTML` go through both parsers, the one for simple markup
(`fragment_scan.cpp`) and lexbor, and adds a line to the file: `fast` (the trees are the same), `full` (the markup is
lexbor's) or `DIFF`, then the markup.

After a lexbor update also run the html5lib tree-construction tests (WPT
[`html/syntax/parsing`](https://github.com/web-platform-tests/wpt/tree/master/html/syntax/parsing)).

## Diagnostics

Environment variables read by the engine:

| Variable | Effect |
| --- | --- |
| `YURBA_HTML_LAYOUTLOG=<file>` | logs why render trees are rebuilt (`_ALL` for everything, `_CB` for containing blocks), and passes of 2 ms or more by step, with the positioned boxes visited, solved and kept with their subtrees |
| `YURBA_HTML_TREECHECK=<file>` | logs render items of elements no longer in the document |
| `YURBA_HTML_DAMAGE_CHECK=<file>` | after each layout the areas to repaint are found twice, by the walk of the marked boxes and by a walk of all boxes, and the differences are added to the file, with the boxes; `compared` lines count the walks. A sandboxed content process can't write the file: use yhrender or `YURBA_BROWSER_PROCESSES=0`. Slow |
| `YURBA_HTML_EXTENT_CHECK=<file>` | checks what layout keeps between passes: walks each subtree whose document size `calc_document_size` kept and each set of positioned lists `fetch_positioned_cached` kept, and logs where a walk finds something else (for positioned lists, each list kept and walked that differ, with the paths of their boxes); also logs walks of 500 boxes or more and why the kept size didn't hold. Slow |
| `YURBA_HTML_DAMAGE_FULL_LOG=<file>` | logs why a layout's damage became "repaint everything", and the box that asked. Each line starts with the process time in ms. "still full" lines are layouts that ran again before the full damage was painted; "new width"/"new render tree" lines name the document; "unknown damage" is a change that came without its boxes |
| `YURBA_HTML_DRAWLOG=<file>` | logs each layer whose drawing took 2 ms or more (with what it holds), its filter, mask and clip |
| `YURBA_HTML_NO_STYLE_CACHE`, `YURBA_HTML_NO_STRUCTURE` | turn off the style cache / incremental structure rebuild (to bisect bugs) |
| `YURBA_HTML_NO_HIDDEN_DEFER` | restyles inside `display: none` subtrees run at once instead of when the subtree is shown |
| `YURBA_HTML_NO_STYLE_SHARE` | elements that hit the style cache keep their own declaration map |
| `YURBA_HTML_NO_STYLE_QUEUE=1` | an element's matched declarations are combined at once, not at the first read |
| `YURBA_HTML_NO_SCRATCH_CASCADE` | build element cascades on the normal heap, not through the scratch hooks |
| `YURBA_HTML_STYLE_CACHE_STATS`, `YURBA_HTML_STYLE_READ_STATS` | print style cache statistics |
| `YURBA_HTML_OVERLAY_SCROLLBARS` | overlay scrollbars that take no layout space |
| `YURBA_HTML_INTRINSIC_*`, `YURBA_HTML_INFLOW_CACHE`, `YURBA_HTML_CQ_FULL`, `YURBA_HTML_STICKY_LAYER` | switches and traces for the intrinsic-size, in-flow cache, container-query and sticky-layer code |
| `YURBA_HTML_STYLE_BENCH=<n>`, `YURBA_HTML_LAYOUT_BENCH=<n>` | restyle the whole document / repeat the first full layout n more times and print the best time |
| `YURBA_HTML_RESTYLE_STATS=<file>` | how many times elements were styled, by what queued it (to find double work) |
| `YURBA_HTML_EAGER_DECLARATIONS=1` | parse rule declarations when the sheet is parsed, not on first use |
| `YURBA_HTML_EAGER_INSERT` | style inserted subtrees at once instead of at the next style read or render |
| `YURBA_HTML_NO_STYLE_GROUP_SHARING` | elements keep their own computed style groups |
| `YURBA_HTML_NO_SHEET_SHARING`, `YURBA_HTML_NO_SCOPE_GROUPS` | parse every copy of a repeated sheet / give every shadow tree its own selectors |
| `YURBA_HTML_NO_GROUP_BORROW` | a scope group copies its last sheet even when another group holds its selectors |
| `YURBA_HTML_NO_SHEET_REPAIR`, `YURBA_HTML_TEST_DROP_SHEET=1` | turn [sheet repair](04-architecture/08-sheets-and-selectors.md#sheet-repair) off / drop the first background sheet load, for its test |
| `YURBA_HTML_INHERIT_REMATCH`, `YURBA_HTML_FONT_REMATCH`, `YURBA_HTML_LAYERS_RESTYLE_ALL` | match rules again where only inherited values or fonts changed / restyle the document for a late `@layer` (for comparisons) |
| `YURBA_HTML_JOIN_TEXT` | `0` turns [joined text lines](04-architecture/04-render-tree.md#joined-text-lines) off, `now` joins at every layout |
| `YURBA_HTML_SHARE_DEBUG` | prints why an element can't share a style (to stderr) |

`document::dump(dumper&)` prints the element tree, `live_total()` counts live documents, elements and render items,
and `document::sheet_stats()` and `css::index_bytes()` measure the author sheets and the selector index (see
[Counters](03-api.md#counters)).
