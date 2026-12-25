#include "html.h"
#include "el_control.h"
#include "document.h"
#include "document_container.h"
#include "utf8_strings.h"
#include <algorithm>
#include <cstring>

namespace yurba::html
{
	static void normalize_newlines(std::string& text)
	{
		std::string out;
		out.reserve(text.size());
		for(size_t i = 0; i < text.size(); i++)
		{
			if(text[i] == '\r')
			{
				out += '\n';
				if(i + 1 < text.size() && text[i + 1] == '\n') i++;
			}
			else
			{
				out += text[i];
			}
		}

		text.swap(out);
	}

	void el_control::set_value(const std::string& value, bool user)
	{
		if(is_range())
		{
			std::string old = m_value;
			m_value = value;
			m_value_dirty = true;
			sanitize_range();
			if(m_value != old)
			{
				update_thumb();
				if(user) notify("input");
			}

			return;
		}

		std::string v = value;
		if(multi_line())
			normalize_newlines(v);
		else
			std::erase_if(v, [](char c) { return c == '\n' || c == '\r'; });

		bool changed = v != m_value;

		// As in Chrome, a script's value takes the field's undo steps with it; a value the user gave in one go (an
		// autofill, an accessibility client) is a step of its own.
		if(changed && !user)
			clear_history();
		else if(changed && is_text_field())
		{
			if(!m_history) m_history = std::make_unique<edit_history>();
			m_history->record(0, m_value, v, {m_caret, m_anchor}, {v.size(), v.size()}, edit_history::kind::other);
		}

		// a script's value is no change of the user's: without an edit before it, blur fires no change event for it
		const bool unedited = !user && m_value == m_change_base;
		m_value = std::move(v);
		m_value_dirty = true;
		if(unedited) m_change_base = m_value;

		const bool scrolled = m_scroll != 0_px;

		// HTML: only a new value moves the caret to its end; the same one keeps the selection
		if(changed)
		{
			m_caret = m_anchor = m_value.size();
			m_scroll = 0;
		}

		if(changed || !user)
		{
			auto doc = get_document();
			if(!user && !initialized() && is_text_field() && !m_value.empty())
			{
				// boxes it has none of yet are made as it is inserted
				refresh_text();
			}
			else if(user || scrolled || !initialized() || !is_text_field() || !doc || !doc->is_finalized())
			{
				rebuild_text();
			}
			else if(!m_text_stale)
			{
				m_text_stale = true;
				doc->add_stale_field(std::static_pointer_cast<el_control>(shared_from_this()));
			}
		}

		if(changed)
		{
			if(auto doc = get_document()) doc->validity_changed(shared_from_this());
		}

		if(changed && user) notify("input");
	}

	void el_control::selection(size_t& start, size_t& end) const
	{
		start = std::min(m_caret, m_anchor);
		end = std::max(m_caret, m_anchor);
	}

	void el_control::set_selection(size_t start, size_t end)
	{
		start = std::min(start, m_value.size());
		end = std::min(end, m_value.size());
		m_anchor = start;
		m_caret = end;
	}

	std::string el_control::selected_text() const
	{
		size_t start;
		size_t end;
		selection(start, end);
		return m_value.substr(start, end - start);
	}

	size_t el_control::prev_char(size_t pos) const
	{
		if(pos == 0) return 0;

		pos--;
		while(pos > 0 && (static_cast<unsigned char>(m_value[pos]) & 0xC0) == 0x80)
			pos--;
		return pos;
	}

	size_t el_control::next_char(size_t pos) const
	{
		if(pos >= m_value.size()) return m_value.size();

		pos++;
		while(pos < m_value.size() && (static_cast<unsigned char>(m_value[pos]) & 0xC0) == 0x80)
			pos++;
		return pos;
	}

	static bool is_word_char(unsigned char c)
	{
		return c > ' ' && !strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^`{|}~", c);
	}

	size_t el_control::word_start(size_t pos) const
	{
		while(pos > 0 && !is_word_char(m_value[pos - 1]))
			pos--;
		while(pos > 0 && is_word_char(m_value[pos - 1]))
			pos--;
		return pos;
	}

	size_t el_control::word_end(size_t pos) const
	{
		while(pos < m_value.size() && is_word_char(m_value[pos]))
			pos++;
		while(pos < m_value.size() && !is_word_char(m_value[pos]))
			pos++;
		return pos;
	}

	size_t el_control::line_start(size_t pos) const
	{
		while(pos > 0 && m_value[pos - 1] != '\n')
			pos--;
		return pos;
	}

	size_t el_control::line_end(size_t pos) const
	{
		while(pos < m_value.size() && m_value[pos] != '\n')
			pos++;
		return pos;
	}

	void el_control::move_caret(size_t pos, bool extend)
	{
		const size_t caret = m_caret;
		const size_t anchor = m_anchor;

		m_caret = std::min(pos, m_value.size());
		if(!extend) m_anchor = m_caret;
		if(m_caret != caret || m_anchor != anchor) notify("selectionchange");
	}

	void el_control::replace_selection(const std::string& text, const char* input_type, const edit_history::selection* before)
	{
		// beforeinput first: a page may cancel the edit, or change the value and selection
		const bool has_data =
			!strncmp(input_type, "insert", 6) && strcmp(input_type, "insertLineBreak") != 0 && strcmp(input_type, "insertParagraph") != 0;

		if(auto doc = get_document(); doc && doc->container())
		{
			auto keep = shared_from_this();
			const edit_history::selection wanted{m_caret, m_anchor};

			// the page sees the selection as it was, not the character a delete selected
			if(before)
			{
				m_caret = before->caret;
				m_anchor = before->anchor;
			}

			const std::string value = before ? m_value : std::string();
			if(doc->container()->on_control_before_input(keep, input_type, has_data ? &text : nullptr)) return;

			if(before && m_caret == before->caret && m_anchor == before->anchor && m_value == value)
			{
				m_caret = wanted.caret;
				m_anchor = wanted.anchor;
			}
		}

		size_t start;
		size_t end;
		selection(start, end);

		std::string t = text;
		if(multi_line())
			normalize_newlines(t);
		else
			std::erase_if(t, [](char c) { return c == '\n' || c == '\r'; });

		// maxlength counts code points; an invalid value means no limit
		const char* maxlength = get_attr("maxlength");
		char* maxlength_end = nullptr;
		long limit = maxlength ? std::strtol(maxlength, &maxlength_end, 10) : -1;

		if(maxlength && maxlength_end != maxlength && limit >= 0)
		{
			size_t count = 0;
			for(size_t i = 0; i < m_value.size(); i++)
			{
				if(i >= start && i < end) continue;

				if((static_cast<unsigned char>(m_value[i]) & 0xC0) != 0x80) count++;
			}

			size_t keep = 0;
			for(size_t i = 0; i < t.size(); i++)
			{
				if((static_cast<unsigned char>(t[i]) & 0xC0) != 0x80)
				{
					if(count >= static_cast<size_t>(limit)) break;

					count++;
				}

				keep = i + 1;
			}

			t.resize(keep);
		}

		if(t.empty() && start == end) return;

		if(!m_history) m_history = std::make_unique<edit_history>();
		m_history->record(start, m_value.substr(start, end - start), t, before ? *before : edit_history::selection{m_caret, m_anchor},
		                  {start + t.size(), start + t.size()}, edit_history::kind_of(input_type));

		m_value.replace(start, end - start, t);
		m_caret = m_anchor = start + t.size();
		m_input_type = input_type;
		m_input_has_data = has_data;
		m_input_data = has_data ? t : std::string();

		value_changed(true);
		notify("selectionchange");
	}

	void el_control::value_changed(bool user)
	{
		m_value_dirty = true;
		rebuild_text();
		if(auto doc = get_document()) doc->validity_changed(shared_from_this());

		if(css().get_field_sizing() == field_sizing_content)
		{
			if(auto doc = get_document())
			{
				doc->restyle_element(shared_from_this());
			}
		}

		if(user) notify("input");
	}

	void el_control::read_default_value()
	{
		std::string text;
		for(const auto& child : m_children)
		{
			if(child->is_text()) child->get_text(text);
		}

		set_default_value(text);
	}

	void el_control::text_children_changed()
	{
		if(!multi_line() || m_rebuilding) return;

		const std::string before = m_value;
		read_default_value();

		const bool has_box =
			std::any_of(m_children.begin(), m_children.end(), [](const element::ptr& child) { return child->tag() == __tag_field_text_; });
		if(m_value == before && (has_box || !initialized())) return;

		refresh_text();
		if(auto doc = get_document(); doc && m_value != before) doc->validity_changed(shared_from_this());
	}

	void el_control::set_default_value(const std::string& value)
	{
		std::string text = value;
		normalize_newlines(text);

		// A leading newline in the content isn't part of the value.
		if(!text.empty() && text[0] == '\n') text.erase(0, 1);

		// the same one leaves the caret where it is
		if(text == m_default && (m_value_dirty || m_value == text)) return;

		m_default = std::move(text);
		if(!m_value_dirty)
		{
			m_value = m_default;
			m_caret = m_anchor = m_value.size();
		}
	}

	bool el_control::on_key(control_key key, bool ctrl, bool shift)
	{
		if(is_checkable())
		{
			return false; // space toggles it in on_char
		}

		if(is_range()) return on_range_key(key);

		if(!is_text_field()) return false;

		bool editable = !read_only() && !disabled();
		switch(key)
		{
		case key_left:
			if(has_selection() && !shift)
			{
				size_t start;
				size_t end;
				selection(start, end);
				move_caret(start, false);
			}
			else
			{
				move_caret(ctrl ? word_start(m_caret) : prev_char(m_caret), shift);
			}
			break;

		case key_right:
			if(has_selection() && !shift)
			{
				size_t start;
				size_t end;
				selection(start, end);
				move_caret(end, false);
			}
			else
			{
				move_caret(ctrl ? word_end(m_caret) : next_char(m_caret), shift);
			}
			break;

		case key_home:
			move_caret(ctrl || !multi_line() ? 0 : line_start(m_caret), shift);
			break;

		case key_end:
			move_caret(ctrl || !multi_line() ? m_value.size() : line_end(m_caret), shift);
			break;

		case key_up:
		case key_down:
		{
			if(!multi_line()) return false;

			position rc;
			if(!offset_rect(m_caret, rc)) return false;

			pixel_t y = key == key_up ? rc.y - rc.height / 2 : rc.y + rc.height + rc.height / 2;
			move_caret(offset_from_point(rc.x, y), shift);
		}
		break;

		case key_backspace:
		{
			if(!editable) return false;

			const edit_history::selection seen{m_caret, m_anchor};
			if(!has_selection())
			{
				if(m_caret == 0) return true;

				m_anchor = ctrl ? word_start(m_caret) : prev_char(m_caret);
			}

			replace_selection("", ctrl ? "deleteWordBackward" : "deleteContentBackward", &seen);
		}
		break;

		case key_delete:
		{
			if(!editable) return false;

			const edit_history::selection seen{m_caret, m_anchor};
			if(!has_selection())
			{
				if(m_caret >= m_value.size()) return true;

				m_anchor = ctrl ? word_end(m_caret) : next_char(m_caret);
			}

			replace_selection("", ctrl ? "deleteWordForward" : "deleteContentForward", &seen);
		}
		break;

		case key_enter:
			if(multi_line())
			{
				if(editable) replace_selection("\n", "insertLineBreak");
			}
			else
			{
				auto doc = get_document();
				if(doc) doc->request_submit(form(), nullptr);
			}
			break;

		case key_a:
			if(!ctrl) return false;

			m_anchor = 0;
			m_caret = m_value.size();
			break;

		case key_c:
		case key_x:
		{
			if(!ctrl) return false;
			if(!has_selection() || is_password()) return true;

			auto doc = get_document();
			if(doc && doc->container()) doc->container()->set_clipboard_text(selected_text());
			if(key == key_x && editable) replace_selection("", "deleteByCut");
		}
		break;

		case key_v:
		{
			if(!ctrl) return false;
			if(!editable) return true;

			auto doc = get_document();
			if(doc && doc->container())
			{
				std::string text = doc->container()->get_clipboard_text();
				if(!text.empty()) replace_selection(text, "insertFromPaste");
			}
		}
		break;

		// Ctrl+Z undoes, Ctrl+Y and Ctrl+Shift+Z redo. The key is taken even with nothing to undo, as in Chrome.
		case key_z:
		case key_y:
			if(!ctrl) return false;

			if(editable) undo(key == key_y || shift);
			break;

		default:
			return false;
		}

		return true;
	}

	bool el_control::undo(bool redo)
	{
		if(!is_text_field() || read_only() || disabled()) return false;
		if(!(redo ? can_redo() : can_undo())) return false;

		const char* input_type = redo ? "historyRedo" : "historyUndo";
		if(auto doc = get_document())
		{
			auto keep = shared_from_this();
			if(doc->container() && doc->container()->on_control_before_input(keep, input_type, nullptr)) return true;
		}

		// a beforeinput listener may have set the value, which drops the history
		if(!m_history) return true;

		edit_history::selection sel;
		if(!(redo ? m_history->redo(m_value, sel) : m_history->undo(m_value, sel))) return true;

		m_caret = sel.caret;
		m_anchor = sel.anchor;

		m_input_type = input_type;
		m_input_has_data = false;
		m_input_data.clear();

		value_changed(true);
		notify("selectionchange");
		return true;
	}

	bool el_control::on_char(char32_t ch)
	{
		if(is_checkable())
		{
			if(ch == ' ' && !disabled())
			{
				set_checked(type() == "radio" ? true : !checked(), true);
				return true;
			}

			return false;
		}

		if(!is_text_field() || read_only() || disabled()) return false;
		if(ch < ' ' || ch == 0x7F) return false;

		std::string text;
		append_char(text, ch);
		replace_selection(text);
		return true;
	}

	bool el_control::insert_text(const std::string& text, const char* input_type)
	{
		if(!is_text_field() || read_only() || disabled() || text.empty()) return false;
		replace_selection(text, input_type);
		return true;
	}
} // namespace yurba::html
