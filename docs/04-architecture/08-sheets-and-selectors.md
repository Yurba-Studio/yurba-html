# Sheets and selectors

## Old CSS syntax

CSS as older sheets wrote it is read as what it means today:

- `-webkit-linear-gradient()` and `-webkit-radial-gradient()` are rewritten into the unprefixed functions
  (`modern_gradient` in `gradient.cpp`), and so is `-webkit-gradient()`, the first syntax, with its two points and
  `from()`, `to()`, `color-stop()` (`oldest_gradient`).
- `:-webkit-any()` is `:is()` that drops the rule for a selector it does not know.
- `image-set()` gives the candidate for the screen's density (`parse_bg_image`).
- `-webkit-device-pixel-ratio` in a media query is `resolution` in dppx.
- A `::-webkit-` pseudo-element that is not known is valid and matches nothing, so the rule that names it still
  applies to its other selectors.

## Selector size

Selectors are kept small, since a large site has tens of thousands:

- a complex selector's compounds, their combinators and their parts are one block (`css_selector_body`), rightmost
  compound first, shared by the selector's copies (shadow roots' copies of a sheet, cached sheets) and never changed
  once made. Matching and indexing walk it through `css_compound_ref` (`chain()`, `left()`, `combinator()`, `right()`
  for the compound's tag and parts); `html_tag::select_chain` matches a compound and the ones on its left;
- a part (`css_attribute_selector`, 24 bytes) keeps its value, its selector list and its an+b behind one pointer
  (`rare`), null in the parts that have none (a class or an id alone, most of them);
- `css_selector` keeps only what a rule's selector needs (72 bytes): specificity in 16-bit parts, the body, the rule,
  the ancestor names in a pointer without a control block (`css_names_ptr`);
- a rule's media, text (`rule_source`) and declarations (`rule_declarations`) are one block (`css_rule_info`);
  `css_selector::source()` hands out the text as a pointer that keeps the rule alive;
- a rule's declarations lock one of a few shared mutexes instead of carrying one each;
- the index that gives an element its candidate rules (`css::build_index`) and the names that decide what a change
  restyles are flat hash tables keyed by `string_id` (`id_map`, `id_set` and `key_set` in `id_hash.h`): an array of
  slots each, not an allocation per entry.

`document::sheet_stats()` counts what the author sheets are made of (compounds and parts once per body, selectors in
scope groups, groups that borrow); `css::index_bytes()` adds the heap bytes of the selector index and the invalidation
maps.

## Shadow trees that share sheets

Shadow trees whose sheets are the same entries in the same order share one set of selectors (a scope group). A group
holds selectors of its key's last sheet only; the earlier sheets' are its base group's, and `document::group_chain`
lists the selector scopes a tree of the group matches, its own first, then its bases'.

A sheet that is already the last sheet of another group is not copied again: the new group borrows that group's
selectors (`scope_group::borrowed`, the sheet's home in `m_sheet_home`). A chain must have its bases' selectors before
its own in the cascade, and a borrowed sheet was often parsed first: components that link a small sheet before a big
shared one (`[small, big]` next to `[big]`). `document::borrow_order` then gives the groups' selectors new orders, a
topological order of all chains that keeps the old order where the chains leave it open; if two keys need two sheets
in both orders, the group copies the sheet instead. A borrowed group stays while a group borrows it. On a large social
site this took the selectors from 66k to 10k (index 4.1 MB to 0.7 MB, about 9 MB of the tab's heap).
`YURBA_HTML_NO_GROUP_BORROW=1` turns borrowing off.

## Tree-scoped names

`@keyframes` names belong to the tree whose sheet defines them, as css-scoping says. `document::m_keyframes` holds
one map per tree scope (0 is the document). Every place that registers keyframes writes into the scope of the sheet
(`css_text::scope`): a parse sets that scope with `document::keyframes_scope`, and copies of a shared or cached sheet
and grouped shadow-tree sheets register their keyframes again for each tree. A grouped tree's selectors carry the
group's scope, but its keyframes still go to the tree's own scope. When a host goes away, `sweep_sheet_hosts` drops
its tree's keyframes.

A name is looked up in the tree of the rule that declared `animation-name`, not in the element's tree. The cascade
stamps each declaration with the context of its rule (`property_value::m_context`, stored in padding, so the struct
does not grow):

| Context | Rule | Tree used for the lookup |
|---|---|---|
| `context_own` | the element's own tree, the style attribute | the element's tree |
| `context_host` | `:host` in the element's shadow tree | the element's shadow tree |
| `context_slot` | `::slotted()` in the slot's tree | the slot's tree |
| `context_part` | `::part()` from outside | the tree that holds the part's host |

`document::get_keyframes(name, scope)` looks in that tree first, then in the tree of each enclosing host, ending at
the document. A tree never sees the keyframes of the shadow trees inside it.

## Sheet repair

The document keeps what each of its own sheets gave when it was applied (`note_sheet`: how many selectors, the size of
the text, whether it had fonts or keyframes) and the last forty things done with sheets.

After a render that followed a change of sheets, `document::repair_sheets` looks at every style sheet link whose text
has come: one with no sheet, with none of the selectors it gave, or with a large text that gave nothing is applied
again from the text the link keeps (once per text), selectors missing from the index make the index anew, and the
container hears of it (`on_sheets_repaired`) with the journal. A sheet a script emptied or turned off has no record of
rules and is left alone. A sheet with fonts, keyframes or other at-rules that gave no style rules is applied again too
when its text holds style rules (eight or more, counted by a small scanner that skips the blocks of such at-rules and
looks inside `@media`, `@supports`, `@layer` and the like): only its start was parsed.

A link also keeps the state of its last load (`el_link::load_state`: none, started, text, failed). A connected style
sheet link that has no text, no load in flight and no failure the container was told of (its result was dropped, or
its load never started) is loaded again, once per href, and reported the same way. A finished background load marks
the document (`sheet_load_ended`), so the next render looks. Links inside `<noscript>` and `<template>` load nothing on
purpose and are skipped. `YURBA_HTML_TEST_DROP_SHEET=1` drops the first background result, for the test;
`YURBA_HTML_NO_SHEET_REPAIR=1` turns the repair off.

When the sheets need no repair, `document::check_styles` looks for the other way a page loses its styles: the rules are
there and elements styled before they came never got them. Up to 64 laid-out elements, in tree order (the page's outer
boxes), are matched against the index again; a rule that matches one and is not among those it was styled with restyles
the whole document, and the report (how many elements, an example element and selector) goes to `on_sheets_repaired`.
The test `regress/stale-styles.html` runs with `YURBA_HTML_TEST_STALE_STYLES=1`, which drops one restyle on purpose.

A sheet replaced twice before a render keeps its id: the selectors the first replacement removed stay queued for the
restyle (`remove_stylesheet` drops from the queue only what it removes itself).

Next: [Threads and memory](09-threads-and-memory.md).
