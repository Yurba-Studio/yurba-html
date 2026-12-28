# Layout and drawing

## Layout

`document::render(max_width)` runs `render_item::render(x, y, containing_block, formatting_context)` from the root.
Each box type implements `_render`. Block layout places children and floats through a `formatting_context`; inline
layout fills `line_box`es; flex and grid run their own algorithms with intrinsic size measurement.

The containing block an element gives its positioned boxes is its padding box less its scrollbars, which layout keeps
inside the padding (`add_scrollbar_room`): `right: 0` in an `overflow-y: scroll` box ends at the scrollbar.

Results are cached per box (`layout_cache`, measure caches in a lazily allocated cold state), so a change re-lays out
only what it touches. Positioned boxes are placed after their containing block; fixed and sticky boxes are tracked for
scrolling. A fixed box is listed (`document::add_fixed_box`, by its painted bounds) after its own positioned boxes are
placed (`render_item::render_positioned`): one holding only an absolutely positioned picture painted nothing before
that and was never drawn.

A positioned box keeps its placement when nothing it was solved from changed (`placement_key` in its cold state): its
layout generation, the style epochs of the element and its parent, the containing block, the viewport, its offsets and
static position, and the scroll offsets between it and its containing block. Its own positioned boxes are placed again
only if a fixed one is among them. Boxes placed against an anchor, an inline or a vertical containing block, replaced
elements and popovers are always solved again. On YouTube's watch page this halved the placing in each layout.

A layout with nothing to do keeps the last pass (`document::m_pass_key`: the width, the viewport, the layout generation
and the positioned changes are the same, and no box is dirty): the boxes, their placements and the document size stay.
A change inside a box that clips without auto scrollbars only notes the box (`note_scroll_extent`), and the kept pass
measures its scroll extent again (`render_item::update_scroll_extent`): YouTube's progress bar scales its parts inside
an `overflow: hidden` list on every tick, and each tick laid the player out again.

After the boxes are placed, the document's size is the extent of the whole tree (`render_item::calc_document_size`,
which also sets the scroll views). A subtree of 24 boxes or more keeps what it found (`doc_extent`, for the same
coordinates and position) while nothing in it changed: a layout, restyle or move of a box marks it and its ancestors
(`m_ext_dirty`, set by `invalidate_ink`, `note_restyled` and `mark_layout_dirty`, climbing until an ancestor is already
marked). A walk while a box decides on its scrollbars keeps nothing. YouTube's page walked ~12000 boxes for its size
after each layout a script forced; ~500 now.

The positioned boxes in a relative or sticky box are placed again only if something in it changed since
(`m_place_mod` against `subtree_placed::at`, stamped from `s_place_clock`, which each placing pass moves on), no scroll
position moved anywhere (`scroll_view::s_moves`: a box placed against a containing block outside a scroller moves with
it) and it holds no fixed box. The lists of positioned boxes are walked again after a change that says so
(`children_changed`, a rebuilt block, new render items, a change of `position`) or a whole new render tree, not after
each tree update. A list is sorted by z-index only when it is out of order.

A flex item that a row will stretch is only measured at first (`flex_item::stretched_in_row`) and laid out once at its
stretched height, so both of its layouts stay cached.
An image in a one-line row of a known height gets its width from the stretched height first
(`flex_item_row_direction::stretched_ratio_width`).

A parent that needs only an item's size lays it out as a measurement (`render_item::size_only_scope`). The real
layout at the same constraints takes the measurement's result when no box inside moved since (`m_inside_moved`,
`note_moved`); tables are laid out whole every time (`lays_out_whole`).

A table cell with `vertical-align: middle` or `bottom` moves its content into place after its layout
(`apply_vertical_align`): lines in an inline formatting context, its in-flow blocks in a block one
(`render_item_block_context`), and the static position of its absolutely positioned boxes with them, as in Chrome. It
can run again on boxes kept from the last layout: the shift is measured from where the first block starts.

A table lays its cells out in its grid (`table_grid`) and then gives every row, row group and column a box
(`render_item_table::place_parts`); a cell's position is in its row, a row's in its group. They are drawn and hit like
other boxes, so opacity, transforms, filters, `z-index` and relative or sticky positions work on them. Their background
is painted in the cells only (`for_cell_boxes`), positioned by the whole box. A sticky row, row group or cell stays in
the table (`sticky_holder`). Collapsed borders belong to the table: it draws those of a cell that is moved, faded or
hidden in their place (`borders_left_to_table`). A column takes a background and nothing else
(`css_properties::drop_column_effects`). A row, row group or column isn't among the boxes of its element:
`element::painted_item` finds it.

Size container queries are answered after a layout: `update_container_sizes` reads the size of each element whose
`container-type` isn't `normal` and restyles the outermost ones whose size changed, then lays out again (at most three
times). The document lists those elements as their styles are computed (`note_container_element`, also for a style
taken from the cache or a sibling), so it doesn't walk the tree for them: on YouTube that walk was a third of the time
of every layout a script forced. An element that is no longer a container is restyled once, so that its descendants
answer to an outer one.

The document also lists the `<iframe>`, `<embed>` and `<object>` elements it makes (`frame_elements`, the ones in the
tree in tree order), which a browser reads after each layout to find its frames.

### Layout damage

After a layout, `collect_layout_damage` gathers what each changed box needs repainted (`render_item::update_damage`,
`layout_damage`). Damage that can't be bounded makes it repaint everything; `layout_damage::set_full` keeps the first
reason and box for `YURBA_HTML_DAMAGE_FULL_LOG`. A box whose ink is huge (a closed drawer moved far out of view, as in
YouTube's guide) asks for everything only when something in it really changed, not on every layout that passes by it.
A box that paints nothing itself keeps its place as an empty area: its layout can come from the cache with nothing under
it marked, and the place is what shows that its children moved too.
A subtree that paints nothing before and after a layout (`opacity: 0`, or `visibility: hidden` on the box and on every
box under it, `render_item::subtree_invisible`) is quiet: changes inside it add no damage, and a fixed or sticky box
like that doesn't repaint the view when it moves or its children change. YouTube fills its closed guide drawer while
the page scrolls, and each change repainted the whole view.

### Scroll snapping

`document::on_scroll` scrolls the box under the wheel, then `snap_scroll` moves it to a `scroll-snap-align` position. A
notch that ends nearest to where it began goes to the next position in its direction. For `mandatory` boxes
`snap_position` adds up steps smaller than a notch (touchpads) and takes one position per 300 ms.

## Drawing

`document::draw(hdc, x, y, clip)` walks stacking contexts in CSS painting order (`draw_stacking_context`,
`draw_children`) and calls the container: `draw_solid_fill`, gradients, `draw_borders`, `draw_text`, `draw_image`,
`set_clip`/`set_clip_shape`, `push_layer`/`pop_layer` for opacity, transforms, masks and blend modes, `push_filter`,
`draw_box_shadow`, `draw_canvas`, `draw_media`, `draw_frame`. The `hdc` is an opaque handle owned by the container.
A layer at opacity 0 is not drawn at all (unless the host applies the opacity itself): YouTube keeps a hover ring at
opacity 0 with `will-change: opacity` in each button, and each made a layer on every repaint of the masthead.

A stacking context draws its positioned children in one pass per z-index value (`painted_z_indexes`), and hit
testing (`get_element_by_point`, `get_child_by_point`) follows the same passes in reverse. A pass skips a child of
another z-index that is a stacking context before it looks at the child's ink bounds. A box with many children at
eight or more z-index values keeps, per paint generation, the list each pass visits (`z_pass`): that value's stacking
contexts and the children that are not stacking contexts. A map's marker pane gives each marker its own z-index, and
a pass per value over every marker made each hit test cost several milliseconds. `scrollbar_box_at` first checks
the boxes that have scrollbars or a resize grip (`note_scrollbars`, listed as they are laid out) and walks the tree
only when the point is on one of them.

`-webkit-text-stroke` is a line along the outlines of the glyphs, drawn over their fill by the container's
`draw_text_stroke` (a container without it leaves the text filled only).

A box with `text-decoration` makes a `text_decoration` with the colour, style, thickness and position its own font
gives, and boxes inside share it through `outer`. `el_text` draws the list with each text, underlines and overlines
under the glyphs and line-throughs over them, as `text_line`s on whole device pixels. Dots, dashes and waves start where
the text starts on its line, so they run on through its words.

The page selection is painted by each text as it is drawn (`el_text::draw`), not over the finished page: its
background under the text, in the line box's height (`el_text::line_extent`), and the selected part in the selection
colour, the rest clipped around it. So a fixed header drawn later covers it. `document::selected_bytes` gives a node's
selected bytes from a map built in document order when the selection changes; a focused text field gives its own
(`el_control::selected_text_bytes`), and a field wholly inside the page selection is selected whole. Find matches
come the same way (`document::find_marks`) and are drawn before the selection. A text cut into pieces paints all the
pieces' backgrounds first and then their text, so a space's background does not cover the edge of the glyph before
it. A selected image is tinted (`el_image::draw`). Vertical text still gets a translucent overlay
(`draw_text_highlights`). The selection version and `view_active()` are part of a cached layer's version.

## The display list

A `display_list` records the same calls for replay elsewhere (for example on a raster thread). It isn't replayable
when it contains canvas or frame content.

Next: [Elements](06-elements.md).
