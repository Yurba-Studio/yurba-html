# Parsing and style sheets

## Creating a document

`document::createFromString(html, container)` parses and finalizes in one call. `document::parse` builds the element
tree only, and `finalize()` (or the first `render()`) applies the styles. The split lets a script layer run before
the first style pass.

## Parsing

lexbor builds its tree, and `document.cpp` converts it node by node (`create_node`) into YurbaHTML elements. The
container's `create_element` may return its own element class for a tag (for example a custom control); otherwise
`html_tag` or an `el_*` class is used. Processing instructions become comments, since the engine has no PI node.
`parse_fragment` parses `innerHTML` in a reusable thread-local lexbor document.

## Style sheets

The user-agent sheet (`master_css`), user sheets and the document's `<style>`/`<link>` sheets are tokenized and parsed
into rules (`stylesheet`, `css_selector`).

- Large sheets (over 4 KB) are parsed on a pool thread. A host can start that before the sheet is added
  (`document::preparse_stylesheet`, for its preload scanner), and the first `add_stylesheet` of the same text takes
  the result. A sheet over 512 KB is cut right after the ends of top-level rules and its pieces are parsed on up to
  four threads at once. `set_worker_done_hook` lets the host clean up allocator state on those threads.
- Parsed sheets are kept for the whole process by their text (a reload, the next page of a site). A later document
  with the same text gets copies of the parsed selectors instead of a parse; the copies are made on a pool thread too,
  started by `preparse_stylesheet` or by `add_stylesheet`, so the first styling only takes them.
- A rule's declarations are kept as packed text and parsed when the rule first matches (`rule_declarations`), as
  Chrome does: most rules of a big sheet never match.
- Sheets that repeat are not parsed again: a script-added sheet with the text of an earlier one gets copies of its
  selectors that share the declarations (`css::add_copies`), and shadow trees whose sheets are the same entries in the
  same order share one set of selectors (scope groups, `document::scope_class`).

More on how sheets are kept and repaired: [Sheets and selectors](08-sheets-and-selectors.md).

Next: [The cascade](03-cascade.md).
