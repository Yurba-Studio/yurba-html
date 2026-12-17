# Architecture

- [The pieces and the source layout](01-source-map.md): the passes a document goes through, and which files hold what
- [Parsing and style sheets](02-parsing-and-style-sheets.md): lexbor, sheet parsing on pool threads, shared sheets
- [The cascade](03-cascade.md): cascade order, the style cache, style groups, state changes
- [The render tree](04-render-tree.md): boxes, rebuilds, box parts, joined text lines
- [Layout and drawing](05-layout-and-drawing.md): `render()`, kept passes and placements, damage, `draw()`, the
  display list
- [Elements](06-elements.md): `html_tag`, `string_id`, element size, shadow trees, inline SVG, dialogs and focus
- [Forms and scrollbars](07-forms-and-scrollbars.md): controls, progress and meter, undo, validation, scrollbars,
  the resize grip
- [Sheets and selectors](08-sheets-and-selectors.md): old CSS syntax, selector size, scope groups, tree-scoped names,
  sheet repair
- [Threads and memory](09-threads-and-memory.md): who may call a document, allocation hooks, per-document heaps
- [Unicode data](10-unicode-data.md): the generated tables and how to regenerate them
