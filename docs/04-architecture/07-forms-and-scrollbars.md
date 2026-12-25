# Forms and scrollbars

## Form controls

- Form controls are drawn by the engine itself (`el_control`), so they look the same everywhere; a `<select>` popup
  is requested from the container (`show_select_popup`), which may show its own or let the engine draw one.
- The text of a field is one text node laid out in pieces (words, spaces, tabs; a line break has no box). The caret,
  the selection and a click are placed by those pieces (`text_runs` in `el_control_caret.cpp`), and a line without text by
  counting the breaks from the last piece that has a box.
- `rows` of a `<textarea>` is the height of its content: under `box-sizing: border-box` the padding and the border are
  added to the hint (`fit_rows_height`).
- Whether a checkbox or a radio button is on is a state of `el_control` (`checked()`). The `checked` attribute is the
  default: it sets the state until a user or a script does, and a form reset goes back to it. A radio button checked by
  its attribute turns off the others of its group when it comes into the document (`document::join_radio_groups`).
- Whether an option is selected is a state of `el_option`, with the `selected` attribute as its default in the same way.
  The `<select>` keeps the rest right as options come and go: one that takes a single option has at most one selected,
  the last one that came in selected, and a drop-down with none selects its first option that is not disabled. Options
  whose state changed wait in the document (`document::take_changed_options`) for their restyle.

## Progress and meter

`<progress>` and `<meter>` are `el_meter`. Their children are fallback content and never get boxes; the bar is made of
internal boxes, two sets of them:

- The native look (`appearance: auto`): a rounded bar half as tall as the box, measured against Chrome, with the fill
  in `accent-color` (a progress) or the colour of the meter's zone. Hints style it, so author rules for the
  pseudo-elements don't reach it, as in Chrome. A progress without a `value` shows a moving segment (a UA
  `@keyframes`).
- The styled look: `::-webkit-progress-bar` and `::-webkit-progress-value`, `::-webkit-meter-bar` and the zone
  pseudo-elements (`-optimum-`, `-suboptimum-`, `-even-less-good-value`). The bar sits in an inner box, as in Chrome: a
  meter's is the middle half of the element. The width of the fill is a hint.

The element shows the styled set with `appearance: none` or an author background or border. Attributes are read like
`parseFloat`. The zone (the HTML gauge regions from `min`, `max`, `low`, `high`, `optimum`) picks which meter
pseudo-element matches, and those attributes are dependencies of such selectors. `:indeterminate` matches a progress
without a `value`. A script that replaces the fallback content (`textContent`, `innerHTML`) also takes the bar's boxes;
`document::children_changed` makes them again.

## Undo in text fields

A text field keeps its own undo history (`edit_history.h`, `basic_edit_history<std::string>`), made at its first
edit, so a field nobody typed into costs nothing. A step is the text an edit replaced, the text it put there and the
selection before and after, not a copy of the value.

- Typing is grouped into runs as in Chrome: characters typed one after another, or Backspace (or Delete) pressed again
  and again, are one step while the caret stays where the last edit left it and less than a second passes between
  them. Moving the caret, switching between typing and deleting, a pause, and paste, cut or drop (steps of their own)
  end a run.
- `control_key` has `key_z` and `key_y`: Ctrl+Z undoes, Ctrl+Y and Ctrl+Shift+Z redo (`el_control::undo`). The host
  maps them from the layout's virtual key, which on Windows is the Latin letter of the key on any layout (Ctrl+Я on a
  Cyrillic one).
- An undo or redo asks the container first (`on_control_before_input` with `historyUndo` or `historyRedo`, which a page
  may cancel), then fires `input` with that `inputType`.
- A value a script sets (`set_value(..., false)`) and a form reset drop the history, as Chrome does for `input.value`; a
  value the user gives in one go (`set_value(..., true)`: autofill, an accessibility client) is a step of its own.
- At most 100 steps and 1 MiB of text per field; the oldest steps go first.

## Validation

`:valid`, `:invalid`, `:in-range` and `:out-of-range` come from constraint validation done here (`html_tag::validity`
in `form_validity.cpp`): a required control that is empty, an e-mail or URL that is none, a value its `pattern` does
not match, a number off its `min`, `max` or `step`, a date outside its limits, a message a script set.

- Disabled and read-only controls are not validated and match neither; a form and a fieldset are invalid while a
  control inside is.
- The state is computed when a selector asks; what restyles is a change of it, which `document::validity_changed`
  looks for after a value changed (typed or set) and `document::attribute_changed` after one of the attributes
  validity reads did.
- `pattern` is matched by the page's script engine with the `v` flag (`document_container::pattern_matches`, V8's
  RegExp in YurbaHTML-JS); a pattern that does not compile matches everything. Without a script engine it falls back
  to the standard library's ECMAScript regular expressions over UTF-16.
- `:user-valid` and `:user-invalid` are the same once the user has committed a change of the control (its change
  event, leaving a field they edited) or tried to send its form (`el_control::mark_user_changed`); a reset takes that
  back.

## Scrollbars

Scrollbars of a box are drawn by the engine. `html_tag::scrollbars()` gives their look (`scrollbar_style`):
`scrollbar-width` and `scrollbar-color`, else the `::-webkit-scrollbar` rules of the element (the bar, the track with
its margins, the thumb with its `min-height`, borders and radius, `:hover` and `:active` after the thumb as the
thumb's own states, the corner, plain buttons), else the default look. `scrollbar_layout` places the parts of one bar
and `scrollbar_fills` gives them as rounded boxes of one color, so a host can draw the view's own bars the same way
(`document::viewport_scrollbars`).

## The resize grip

`resize` gives a box that clips its content a grip in its corner (`render_item::resizer_box`, drawn with the
scrollbars). The scrollbar input methods of the document take the press: dragging the grip sets the inline `width` and
`height` of the element (`document::resize_by_grip`), and the host lays the page out again when `needs_layout()` says
so. A `<textarea>` has `resize: both` by default.

Next: [Sheets and selectors](08-sheets-and-selectors.md).
