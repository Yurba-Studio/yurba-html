#ifndef YURBA_HTML_EDIT_HISTORY_H
#define YURBA_HTML_EDIT_HISTORY_H

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <deque>
#include <string>

namespace yurba::html
{
    // The undo history of a text field, as Chrome keeps one for <input> and <textarea>. A step is the text an edit
    // replaced and the text it put there, with the selection before and after, so a step costs what it changed, not
    // a copy of the whole value.
    //
    // Typing is grouped into runs, one step each: characters typed one after another, or Backspace (or Delete)
    // pressed again and again, as long as nothing moved the caret in between and the user did not pause. Paste, cut,
    // drop and the like are steps of their own. Bounded: at most max_steps steps and max_bytes of text in both lists;
    // the oldest steps go first (the newest one stays, however large).
    //
    // String is std::string (UTF-8, el_control) or std::wstring (the address bar); offsets are in its code units.
    template<class String> class basic_edit_history
    {
      public:
        using clock = std::chrono::steady_clock;

        struct selection
        {
            size_t caret  = 0;
            size_t anchor = 0;
            bool   operator==(const selection&) const = default;
        };

        // the edits that make runs; other is a step of its own
        enum class kind
        {
            insert,          // typing, a line break in a <textarea>
            delete_backward, // Backspace, Ctrl+Backspace
            delete_forward,  // Delete, Ctrl+Delete
            other,           // paste, cut, drop, a replacement
        };

        static constexpr size_t max_steps = 100;
        static constexpr size_t max_bytes = 1u << 20;
        // a run ends after this long without an edit
        static constexpr std::chrono::milliseconds pause{1000};

        // the InputEvent.inputType of an edit as a kind
        static kind kind_of(const char* input_type)
        {
            std::string t = input_type ? input_type : "";
            if(t == "insertText" || t == "insertLineBreak" || t == "insertParagraph" || t == "insertCompositionText") return kind::insert;
            if(t == "deleteContentBackward" || t == "deleteWordBackward") return kind::delete_backward;
            if(t == "deleteContentForward" || t == "deleteWordForward") return kind::delete_forward;
            return kind::other;
        }

        // An edit replaced removed at start with inserted. before: the selection the user saw before it (for a
        // Backspace with nothing selected, the caret, not the character it took); after: the one it left.
        void record(size_t start, const String& removed, const String& inserted, selection before, selection after, kind k,
                    clock::time_point now = clock::now())
        {
            drop(m_redo);
            if(m_open && k == m_kind && k != kind::other && !m_undo.empty() && now - m_at < pause && before.caret == m_undo.back().after.caret &&
               before.caret == before.anchor && merge(m_undo.back(), start, removed, inserted, k))
            {
                m_undo.back().after = after;
                m_bytes += bytes_of(removed) + bytes_of(inserted);
            } else
            {
                m_undo.push_back(step{start, removed, inserted, before, after});
                m_bytes += bytes_of(removed) + bytes_of(inserted);
            }
            m_open = k != kind::other;
            m_kind = k;
            m_at   = now;
            trim();
        }

        bool can_undo() const { return !m_undo.empty(); }
        bool can_redo() const { return !m_redo.empty(); }

        // Takes the last step back in text and gives the selection to show. False if there is none, or if text is no
        // longer what the step left (then the history no longer applies and is cleared).
        bool undo(String& text, selection& sel)
        {
            m_open = false;
            if(m_undo.empty()) return false;
            step& s = m_undo.back();
            if(!matches(text, s.start, s.inserted))
            {
                clear();
                return false;
            }
            text.replace(s.start, s.inserted.size(), s.removed);
            sel = clamp(s.before, text.size());
            m_redo.push_back(std::move(s));
            m_undo.pop_back();
            return true;
        }

        bool redo(String& text, selection& sel)
        {
            m_open = false;
            if(m_redo.empty()) return false;
            step& s = m_redo.back();
            if(!matches(text, s.start, s.removed))
            {
                clear();
                return false;
            }
            text.replace(s.start, s.removed.size(), s.inserted);
            sel = clamp(s.after, text.size());
            m_undo.push_back(std::move(s));
            m_redo.pop_back();
            return true;
        }

        void clear()
        {
            m_undo.clear();
            m_redo.clear();
            m_bytes = 0;
            m_open  = false;
        }

        // the next edit starts a step of its own
        void break_run() { m_open = false; }
        size_t steps() const { return m_undo.size() + m_redo.size(); }
        size_t bytes() const { return m_bytes; }

      private:
        struct step
        {
            size_t    start = 0;
            String    removed;
            String    inserted;
            selection before;
            selection after;
        };

        std::deque<step> m_undo;
        std::deque<step> m_redo;
        size_t           m_bytes = 0;
        bool             m_open  = false; // the last step may take the next edit of its kind
        kind             m_kind  = kind::other;
        clock::time_point m_at;

        static size_t bytes_of(const String& s) { return s.size() * sizeof(typename String::value_type); }
        static size_t bytes_of(const step& s) { return bytes_of(s.removed) + bytes_of(s.inserted); }

        static bool matches(const String& text, size_t start, const String& part)
        {
            return start <= text.size() && text.size() - start >= part.size() && text.compare(start, part.size(), part) == 0;
        }

        static selection clamp(selection s, size_t size) { return {std::min(s.caret, size), std::min(s.anchor, size)}; }

        // the edit continues the run of the last step
        static bool merge(step& last, size_t start, const String& removed, const String& inserted, kind k)
        {
            switch(k)
            {
            case kind::insert:
                if(!removed.empty() || start != last.start + last.inserted.size()) return false;
                last.inserted += inserted;
                return true;
            case kind::delete_backward:
                if(!inserted.empty() || !last.inserted.empty() || start + removed.size() != last.start) return false;
                last.removed.insert(0, removed);
                last.start = start;
                return true;
            case kind::delete_forward:
                if(!inserted.empty() || !last.inserted.empty() || start != last.start) return false;
                last.removed += removed;
                return true;
            default:
                return false;
            }
        }

        void drop(std::deque<step>& list)
        {
            for(const step& s : list) m_bytes -= bytes_of(s);
            list.clear();
        }

        void trim()
        {
            while(m_undo.size() > 1 && (m_undo.size() + m_redo.size() > max_steps || m_bytes > max_bytes))
            {
                m_bytes -= bytes_of(m_undo.front());
                m_undo.pop_front();
            }
        }
    };

    using edit_history = basic_edit_history<std::string>;
} // namespace yurba::html

#endif // YURBA_HTML_EDIT_HISTORY_H
