#ifndef YURBA_HTML_EL_OPTION_H
#define YURBA_HTML_EL_OPTION_H

#include "html_tag.h"

namespace yurba::html
{
	class el_control;

	// <option>. Whether it is selected is a state of its own. The selected attribute is the default: it sets the state
	// until a user or a script does.
	class el_option : public html_tag
	{
			friend class el_control;

			bool m_selected = false;
			bool m_dirty = false; // the attribute no longer applies

		public:
			explicit el_option(const std::shared_ptr<document>& doc);

			bool checked() const override { return m_selected; }

			// by itself or by its <optgroup>
			bool disabled() const;
			// the <select> it is in, or nullptr
			el_control* select() const;
			// in a list box its label attribute, if it has one, stands for its text (as ::before, see master_css.h)
			bool shows_label() const;
			// a script's option.selected
			void change_selected(bool on);

			void set_attr(const char* name, const char* val) override;
			void remove_attr(const char* name) override;
			void copy_attributes(const html_tag& from) override;

		private:
			void label_changed(const char* name);
			// the state alone; the document learns of it (document::take_changed_options)
			void set_state(bool on);
			// with what it does to the others of the <select>
			void change(bool on);
	};
} // namespace yurba::html

#endif // YURBA_HTML_EL_OPTION_H
