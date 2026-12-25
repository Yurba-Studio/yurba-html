# The cascade

Each element collects matching declarations into its `style`. The order key combines origin, layer and specificity
(`cascade_order` in `style.h`); running animations sit above author styles (`cascade_animation`). Custom properties
are resolved, then `compute_styles` fills `css_properties`: the computed values the layout reads.

A `style` keeps its declarations in a `props_map`: names and values in two vectors sorted by name. Computing an
element looks up about 150 names, most of them absent, and a binary search over the name vector is cheaper than a tree
walk. Unlike `std::map`, an insertion or an erasure invalidates iterators and references into it.

## Shared computed styles

Computed styles are shared between elements with the same inputs (the style cache and the sharing pass in
`document`), and text runs share their style by the inherited fields text uses.
The cache key has the class of the element's tree: shadow trees with the same sheets are one class (scope groups), so
the rows of a list of components share styles.

`@property` rules don't turn the cache off. Only an element that declares a registered property, or substitutes one
with `var()`, isn't stored: its typed value can need more than the key has. YouTube has a single `@property` rule, and
when it turned the cache off for the whole page, new content took about three times as long to style as in Chrome.

The cache key includes the `style` attribute's text. A map gives each marker its own `transform` and `z-index` there,
so an attribute that has them also keys a second entry by its text without them (`inline_style_entry::near_text`):
an element that finds only that one takes the entry's computed style and computes those two again
(`css_properties::compute_transform_and_z`, which also does the 3D part and `transform-origin`). A class change over
Leaflet's ~440 markers costs half as much that way. `regress/style-cache-near.html` checks that each element keeps its
own values and transitions. When the element's `transform`, `translate`, `rotate` and `scale` tokens are the same as in
its style before (shared token blocks, `css_token::identical`) and use no font or viewport unit, the parsed functions
are taken from that style; translations alone have no 3D part to parse. Group fields are read through a const
`css_properties` there (and the 3D part written only when it changed), since a non-const `g_text()` or `g_ext()`
copies a group the style shares with others.

`html_tag::children_style_signature` is 0 for an element without children: nothing inherits from it, so a restyle of
a map's leaves no longer hashes their styles before and after.

For transitions, `compute_styles` keeps a reference to the element's style before, and
`element_animations::style_changed` reads from it only the properties that have a transition
(`get_value`), instead of a snapshot of all animatable values taken before every restyle. Which properties a
`transition-property` name covers is a bit mask per name (`transition_mask`, cached per thread), not a string
comparison per property and transition.

The animatable properties are an enum in `element_animations.h`: those from `ap_width` on affect layout
(`ap_layout_mask`), those before it only painting. A new CSS property gets its name in `string_id.h`, its declared
value in the `style_*.cpp` of its group (see [Declared values](#declared-values)) and its computed value in the
`css_properties_*.cpp` of its group (`_layout`, `_paint`, `_font`, `_animation`).

An element that hits the style cache also takes the entry's matched-rule list (`used_list`) and declaration maps
(`style::share_props`) instead of keeping its own. They are copy-on-write, so change them only through
`used_list::edit()` and the non-const `style` members.

Since most elements drop the cascade they built, it is built inside a `scratch_scope` (`html_tag::add_style`), and an
element that keeps it copies it out (`style::rehome`, `used_list::rehome`) through the document's `style_pool`: an equal
map or list that another element has is shared, and only a new one is copied. On github.com four of five maps built are
equal to an earlier one. The pool holds weak pointers.

Matching an element's rules doesn't combine their declarations at once: `html_tag::queue_style` and the style attribute
queue the source styles in the element's `style` (`style::queue`), each with the cascade rank it was queued at, and the
first read combines them (`style::flush`, through `props()` and the other accessors). An element that hits the style
cache takes the entry's declarations and drops its queue unbuilt (`style::share_props`, with the entry's
`style::build_state`). One that hits a near entry takes the entry's declarations too, and only its `transform` and
`z-index` come from its own queue (`style::share_props_except`): a class change over a map's markers used to build each
marker's whole cascade and copy it out. Reads that only need to know whether there is var() or a custom property
(`save_vars`, `subst_vars`, `custom_properties_text`) look at the queued sources without building
(`style::has_custom`, `has_var_declarations`). `YURBA_HTML_NO_STYLE_QUEUE=1` combines at once, as before.

## Declared values

`style::add_property_impl` (`style.cpp`) turns logical names into physical ones, keeps a value with var() unparsed and
handles the CSS-wide keywords. Then it offers the declaration to one function per group of properties until one takes
it:

| File | Properties |
| --- | --- |
| `style.cpp` | properties whose value is one keyword of a list (`m_valid_values`) |
| `style_box.cpp` | sizes, margins, padding, insets, overflow, columns, containment, scroll margins and snapping |
| `style_flex.cpp`, `style_grid.cpp` | flex, alignment, gaps; grid |
| `style_border.cpp`, `style_background.cpp` | borders, radii, outlines, `border-image`; backgrounds and masks |
| `style_text.cpp`, `style_font.cpp` | text, lists, counters; fonts |
| `style_effects.cpp` | colors, transforms, filters, shadows, animations, SVG properties |
| `style_logical.cpp` | logical properties and their physical counterparts |

A shorthand is next to its longhands. `style_declarations.cpp` splits a block into declarations, and
`style_cascade.cpp` combines styles and substitutes var().

## Style groups

The computed values themselves are split into copy-on-write groups (`style_group` in `style_groups.h`). After
`compute_styles`, `share_groups` switches each group back to the parent's or a recently computed one whenever the
values are the same (`style_same.h`), so most elements own few. A false "different" only loses sharing, a false "same"
is a bug. Token lists compare token by token (`same_repr`): tokens that share their children block or are equal
compare without text, and only the rest compare `get_repr()`.

`transform`, `translate`, `rotate`, `scale` and `transform-origin` have a group of their own (`style_xform`): a map
writes a transform for each marker and tile, and with those values in `style_rare` each restyle copied that whole
group per element. Fields are written only when the value changes, so a shared group stays shared. A near style cache
hit also takes the entry's layout signature, which has neither `transform` nor `z-index` in it.

An element's `style` attribute is parsed once per text (`document::inline_style`, at most 1024 texts, dropped when the
media change restyles): Leaflet writes `transform` and `z-index` to ~440 markers per zoom frame, and most texts repeat.
`document::get_font` keeps the last key it found, since siblings ask for the same font one after another.

When only new faces of families already in use arrive (a web font loaded, an `@font-face` added), the matched rules and
computed values stay: each user takes its font again in place (`css_properties::refresh_font`) and its text is laid out
again, as Chrome does without a style recalc. YouTube adds Roboto faces while it runs, and each one re-matched 5000
elements.

## State changes

`:hover`, `:focus`, `:active` and the like are noted per element as they change and applied together
(`document::apply_state_notes`): each rule that can match the element or, through a combinator, its descendants
restyles what it reaches. Walks over a subtree are gathered first, and a walk inside another walk over the same subtree
is dropped: focusing a button inside a `:focus-within` chain walked each ancestor's subtree again. The keys a selector
needs are kinds in a `key_set` (`has_kind`), so an element is asked for its attribute names only when some key is an
attribute one.

The root's `overflow` that reaches the viewport is part of the root's layout signature, not of the flow signature of
each box (`viewport_overflow_signature`): a page that sets `overflow: hidden` on `<body>` when a drawer opens (YouTube's
guide) restyled only the root and laid out one box, not every child of the body.

When an element's restyle changes only its own box (position, offsets, size, padding, borders, overflow) and not what
it hands down (`css_properties::child_signature`), its children are not restyled, except those that read the box
through `inherit` or animate (`html_tag::reads_parent_box`), and those are restyled the same way, one level at a time.
Its descendants keep their layouts too: only the element is marked dirty, and they are laid out again against the new
box when it is (`document::layout_changed` with `box_only`). YouTube's menus set `body { position: fixed }`, and
every element below `<body>` was restyled and laid out anew on each open and close.

Next: [The render tree](04-render-tree.md).
