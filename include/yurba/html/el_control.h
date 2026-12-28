#ifndef YURBA_HTML_EL_CONTROL_H
#define YURBA_HTML_EL_CONTROL_H

#include "html_tag.h"
#include "edit_history.h"
#include "el_option.h"
#include <chrono>
#include <climits>
#include <memory>
#include <vector>

namespace yurba::html
{
	// <input>, <textarea> and <select>
	class el_control : public html_tag
	{
			std::string m_value;
			std::string m_default;      // <textarea> text content
			bool m_value_dirty = false; // the value attribute no longer applies
			int m_validity_seen = INT_MIN;
			bool m_user_changed = false;
			bool m_rebuilding = false;
			bool m_text_stale = false; // a script set the value since the text was built
			std::string m_built_value;
			size_t m_caret = 0;  // byte offset into m_value
			size_t m_anchor = 0; // == m_caret if nothing is selected
			// the last user edit, for its input event: InputEvent.inputType and data (none for deletions)
			const char* m_input_type = "insertText";
			std::string m_input_data;
			bool m_input_has_data = true;
			pixel_t m_scroll = 0;
			bool m_selecting = false;
			std::string m_range_start; // the value when the thumb was taken
			std::string m_change_base; // a text field's value when it got the focus or last fired change
			// Ctrl+Z and Ctrl+Y; made at the first edit, so a field nobody typed into costs nothing
			std::unique_ptr<edit_history> m_history;
			bool m_checked = false;
			bool m_checked_dirty = false; // the checked attribute no longer applies
			// the selected option of a <select> that takes one
			std::weak_ptr<el_option> m_chosen;

			// what the user does in a list box; the numbers are those of the options
			struct list_state
			{
					int anchor = -1; // a range starts here
					int active = -1; // the keys move from here
					bool pressing = false;
					bool selects = true;      // the press selects; one with Ctrl can take back
					std::vector<bool> before; // what was selected at the press
					std::vector<bool> kept;   // what stays outside the range while the pointer moves
					std::string typed;
					std::chrono::steady_clock::time_point typed_at;
			};

			std::unique_ptr<list_state> m_list; // made at the first press or key

		public:
			explicit el_control(const std::shared_ptr<document>& doc);

			std::string type() const;
			bool is_text_field() const;
			bool is_checkable() const;
			static bool is_date_type(const std::string& type);
			// a checkbox whose script set indeterminate
			bool is_mixed() const;
			bool is_select() const;
			bool is_submit() const;
			bool is_password() const;

			bool is_range() const { return is_range_input(); }

			bool disabled() const;
			bool read_only() const;

			bool multi_line() const { return m_tag == _textarea_; }

			// a <select> that shows its options as rows, with none selected at first
			bool is_list_box() const;

			bool focusable() const;

			const std::string& value() const { return m_value; }

			// moves the caret to the end; user = true fires the input event
			void set_value(const std::string& value, bool user = false);

			bool value_dirty() const { return m_value_dirty; }

			// HTML's change event for a text field: the value since it got the focus (or since the last change event)
			void remember_change_base() { m_change_base = m_value; }

			// true once per change: the value differs from the base, which it then becomes
			bool take_change()
			{
				if(m_value == m_change_base) return false;

				m_change_base = m_value;
				return true;
			}

			// The user committed a change of the control, or tried to send its form: from then on :user-valid and
			// :user-invalid say what :valid and :invalid do. A form reset takes it back.
			bool user_changed() const { return m_user_changed; }

			void mark_user_changed(bool on = true);

			// keeps the state document::validity_changed() saw and gives the one before; INT_MIN the first time
			int validity_seen(int state)
			{
				int before = m_validity_seen;
				m_validity_seen = state;
				return before;
			}

			void set_default_value(const std::string& value);
			// a <textarea>'s default value is the text of its children
			void read_default_value();
			// the children may have changed: a new default value is shown, and a removed box made again
			void text_children_changed();
			// byte offsets, start <= end
			void selection(size_t& start, size_t& end) const;
			void set_selection(size_t start, size_t end);

			size_t caret() const { return m_caret; }

			const char* input_type() const { return m_input_type; }

			const std::string* input_data() const { return m_input_has_data ? &m_input_data : nullptr; }

			bool has_selection() const { return m_caret != m_anchor; }

			std::string selected_text() const;

			// true if handled and the document needs repainting
			bool on_key(control_key key, bool ctrl, bool shift);
			// Undo (Ctrl+Z) or redo (Ctrl+Y, Ctrl+Shift+Z) the user's last edit, with beforeinput (cancelable) and input
			// of inputType historyUndo or historyRedo. False if there was nothing to undo or redo.
			bool undo(bool redo = false);

			bool can_undo() const { return m_history && m_history->can_undo(); }

			bool can_redo() const { return m_history && m_history->can_redo(); }

			// a script set the value: Chrome forgets the field's undo steps then
			void clear_history() { m_history.reset(); }

			bool on_char(char32_t ch);
			// text inserted at once (an IME commit, DevTools Input.insertText): one beforeinput and input for all of it
			// input_type: insertFromDrop for a drop (a string literal: the field keeps the pointer)
			bool insert_text(const std::string& text, const char* input_type = "insertText");
			// Positions and boxes below are in document coordinates.
			void set_caret_from_point(pixel_t x, pixel_t y, bool extend);

			void begin_selecting() { m_selecting = true; }

			void end_selecting() { m_selecting = false; }

			bool selecting() const { return m_selecting; }

			// false if the field isn't laid out
			bool caret_rect(position& rc) const;

			bool offset_box(size_t offset, position& rc) const { return offset_rect(offset, rc); }

			void selection_rects(position::vector& rects) const;
			// the selection as bytes of the field's text node, which shows the value (a password's dots); false: none
			bool selected_text_bytes(size_t& start, size_t& end) const;
			// the caret is clipped to it
			bool padding_box(position& rc) const;
			// true if it scrolled, which needs a relayout
			bool scroll_to_caret();

			bool checked() const override { return m_checked; }

			// A user or a script turns it on or off: the attribute has no say any more. The controls whose state changed,
			// itself or others of its radio group; the caller tells the document.
			elements_list change_checked(bool on);
			// turns off the others of its radio group, the ones that were on
			elements_list uncheck_group();
			// a clone's state
			void copy_checked(const el_control& from);

			// appearance: auto of a checkbox or a radio, over the author's background, border and padding
			void style_checkable();
			// what style_checkable reads besides the style: 1 on, 2 disabled, 4 a radio
			int look_state() const;

			// notify = true fires the input and change events
			void set_checked(bool checked, bool notify);

			// the state flips before the click event and reverts if it's cancelled
			struct activation
			{
					bool was_checked = false;
					element::ptr was_radio;
			};

			activation begin_activation();
			void end_activation(const activation& state, bool cancelled);

			// 0 to 1
			double range_fraction() const;
			bool range_from_point(pixel_t x);

			// range_end fires change if the value changed
			void range_begin() { m_range_start = m_value; }

			void range_end();

			// A press on a list box, the pointer moved with the button down (true if that changed the selection), the release.
			// over: the element under the pointer; false if it is in no option that can be selected
			bool list_press(const element* over, bool ctrl, bool shift);
			bool list_drag(pixel_t y);
			void list_release();
			// above or below the list's rows
			bool beside_list(pixel_t y);
			// to its first selected option, or to this one without any; false if it is in view
			bool scroll_to_selected(const std::shared_ptr<element>& option);
			// a script or the markup chose the option (document::scroll_list_later)
			void scroll_later(el_option* option);

			elements_list options() const;
			// the first selected option, -1 without one
			int selected_index() const;
			// Selects this option alone, or none with an index outside the list, as a script or the user does. The options
			// whose state changed wait in document::take_changed_options().
			void select_at(int index);
			void select_option(int index, bool notify);
			static std::string option_label(const std::shared_ptr<element>& option);

			// el_option's part: this option is selected now, and with alone (or in a <select> that takes one) no other is
			void choose(el_option* option, bool alone);
			// el_option's part: one of the options is not selected any more
			void option_off();
			// el came into a <select> or into an <optgroup>, or something left it
			static void options_added(element& parent, element& el);
			static void options_removed(element& parent);

			void rebuild_text();
			// after a script's values: once before the next layout, not at all when the last one is shown already
			void build_stale_text();

			// its text boxes were made just now (document::add_field_text)
			void note_built_text()
			{
				m_text_stale = false;
				m_built_value = m_value;
			}

			// the same, once the control has its shown text
			void refresh_text();

			bool rebuilding() const { return m_rebuilding; }

			// after parsing; true if the shown text was rebuilt, which changes layout
			bool attribute_changed(const std::string& name);
			void reset();
			std::shared_ptr<element> form() const;

			void parse_attributes() override;

			bool width_is_intrinsic() const override { return css().fitted_width() || from_presentational_hint(_width_); }

			bool height_is_intrinsic() const override { return from_presentational_hint(_height_); }

			void set_attr(const char* name, const char* val) override;
			void remove_attr(const char* name) override;
			void copy_attributes(const html_tag& from) override;
			void attributes_taken() override;
			void on_click() override;
			void compute_styles(bool recursive = true) override;
			void fit_rows_height();
			void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri) override;

		private:
			std::shared_ptr<element> text_box() const;
			// the box itself stands on the line's baseline, not its margin
			void stand_on_baseline();
			// input_type: the InputEvent.inputType of the edit (insertText, deleteContentBackward, insertFromPaste...)
			// before: the selection the user saw, when on_key widened it to the character a Backspace takes
			void replace_selection(const std::string& text, const char* input_type = "insertText",
			                       const edit_history::selection* before = nullptr);
			void move_caret(size_t pos, bool extend);
			size_t prev_char(size_t pos) const;
			size_t next_char(size_t pos) const;
			size_t word_start(size_t pos) const;
			size_t word_end(size_t pos) const;
			size_t line_start(size_t pos) const;
			size_t line_end(size_t pos) const;
			bool offset_rect(size_t offset, position& rc) const;
			size_t offset_from_point(pixel_t x, pixel_t y) const;
			void notify(const char* type);
			void check_by_attribute();

			bool takes_many() const { return m_tag == _select_ && get_attr("multiple"); }

			using option_rows = std::vector<std::shared_ptr<el_option>>;
			option_rows rows() const;
			// how many of them a list box shows
			int shown_rows() const;
			void fit_list_height();
			static std::vector<bool> selected_rows(const option_rows& all);
			// the options from a to b in either order, without the disabled ones
			static void mark_rows(const option_rows& all, std::vector<bool>& states, int a, int b, bool on);
			void select_rows(const option_rows& all, const std::vector<bool>& states);
			void list_changed(const std::vector<bool>& before);
			// the ring around it is drawn if a key moved there without selecting
			void move_active(const option_rows& all, int index, bool ring);
			bool scroll_to_row(const el_option& option);
			bool on_list_key(control_key key, bool ctrl, bool shift);
			bool on_list_char(char32_t ch);
			void draw_color(uint_ptr hdc, position box) const;

			el_option* chosen() const;
			// a drop-down without a selected option gets the first one that is not disabled
			void choose_default();
			// multiple or size was set or removed
			void select_kind_changed(const char* name);
			void sanitize_range();
			double range_attr(const char* name, double fallback) const;
			void range_limits(double& min, double& max, double& step) const;
			bool set_range(double value, bool user);
			void update_thumb();
			bool on_range_key(control_key key);
			void value_changed(bool user);
			// field-sizing: content
			void fit_field_width();
			// the characters of size or cols
			int columns() const;
			void fit_columns_width();
			void fit_select_width();
			void fit_select_text();
			void draw_select_arrow(uint_ptr hdc, position box, const std::shared_ptr<render_item>& ri) const;
	};
} // namespace yurba::html

#endif // YURBA_HTML_EL_CONTROL_H
