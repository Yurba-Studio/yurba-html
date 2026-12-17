# The render tree

`element::create_render_item` builds the boxes: block containers, inline boxes, one `render_text` per word and per
space, flex and grid containers, table parts, images, anonymous boxes, and pseudo elements (`el_before_after`).

## Rebuilds

The tree is rebuilt only where the structure changed (`rebuild_render_block`), and unchanged block children off the
changed paths are reused, also when a slot or another `display: contents` element passes them on. Changes between two
layouts are grouped by target box and rebuilt the deepest first, each with only its own changes, so an outer rebuild
keeps the inner ones as they are.

Items are made with `new_render`, never `make_shared`: elements keep weak references to their items (`m_renders`), and
a `make_shared` block would stay allocated until the last of them goes.

White space that `init` would drop gets no items at all (`element::add_children_render_items`): a white-space-only
text between block-level boxes in a block container, or at the start of a run of text in a flex or grid container,
decided by its neighbours in the same child list. Made and dropped on every rebuild, those items were freed among the
boxes that stay and left heap pages half empty.

## Box parts

A long article has tens of thousands of text items, so `render_item` keeps only what every item needs. What boxes
alone use (margins, padding and borders, scrolling, positioned children, margin collapsing, columns, inline boxes, the
cached ink and damage rectangles) lives in `render_item::box_part`, allocated at the first write.

- Read it through `bx()` (a missing part reads as the defaults), write through `bxw()`, or through `bx_set()` where
  the value is usually the default, so text items never get a part.
- Block layout, scrolling and stacking state is one level deeper (`flow_part`: `fx()`, `fxw()`, `fx_set()`), so an
  inline box keeps a small part.
- `html_tag` and `el_text` keep their rarely used state (`::first-letter`, `::first-line`, `:has()` results) in a
  `rare_part` the same way (`rare()` / `rare_w()`).

## Joined text lines

Once a paragraph's layout has stayed put for a second, each line's run of words and spaces of one text node becomes
one `render_text` that records its pieces (`text_line_piece`: bytes, x, width), about 28 bytes a piece instead of
~400 (`render_item_inline_context::join_text`, `text_join.cpp`).

- Layout never sees a joined line: the next layout or min/max-content measure of the paragraph restores the pieces,
  their places and line boxes first (`split_text`).
- Painting, ranges, carets and field text go through the pieces (`render_text::line_pieces`), so a joined line draws
  and measures exactly as its pieces did.
- `document::join_settled_text` joins what has settled: a little after each layout, the rest from the host's idle
  timer. A paragraph split again soon after a join waits twice as long next time.
- `YURBA_HTML_JOIN_TEXT=0` turns joining off, `=now` joins at every layout (tests).
- The pieces of a text with more than one are allocated inside `scratch_scope` (`render_text::new_piece`), so the
  pages a join frees are empty and go back to the system: mixed with the items that stay, they stayed taken.
- A line keeps its pieces' collapsed spaces too, before and after them, with the line box entries they had.

Next: [Layout and drawing](05-layout-and-drawing.md).
