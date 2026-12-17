#ifndef YURBA_HTML_EL_LINK_H
#define YURBA_HTML_EL_LINK_H

#include "html_tag.h"

namespace yurba::html
{
    class el_link : public html_tag
    {
      public:
        explicit el_link(const std::shared_ptr<html::document>& doc);
        void media_changed();
        // rel or href was set on a link in the document: its sheet is loaded, replaced or taken away
        void source_changed();
        int  m_sheet = 0;
        void sheet_removed();
        // empty until loaded
        const std::string& css_text() const { return m_css_text; }
        const std::string& css_baseurl() const { return m_css_baseurl; }
        void replace_rules(const std::string& text);
        // the host is loading the sheet (import_css_async); no load event yet
        bool sheet_pending() const { return m_pending != 0; }
        // a style sheet link whose text has come: it should have a sheet with that text's rules
        bool wants_sheet() const;
        // Applies the text it has once more, for document::repair_sheets(); false the second time for the same
        // text, so a sheet that really gives nothing is not applied for ever.
        bool restore_sheet();
        // A style sheet link in the tree whose load ended without its text and without a failure the host saw (the
        // result was dropped), or whose load never started: repair_sheets() loads it again (reload_sheet, once).
        // "started" or "never started" in why.
        bool lost_load(const char** why) const;
        bool reload_sheet();

      protected:
        void parse_attributes() override;

      private:
        void apply_sheet(std::string css_text, const std::string& css_baseurl, const char* media);

        std::string m_css_text;
        std::string m_css_baseurl;
        std::string m_media;
        std::string m_loaded_href;   // the href the sheet was last asked for
        int         m_pending = 0;  // generation of the load in flight, 0 = none
        int         m_load_gen = 0;  // a newer href makes older loads stale
        bool        m_restored = false;
        bool        m_reloaded = false;
        // of the last style sheet load: none (not a sheet, or never asked), started, given text, failed (no text, the
        // host knows why: a failed download, a blocked URL, an empty sheet)
        enum class load_state : unsigned char
        {
            none,
            started,
            text,
            failed
        };
        load_state  m_load = load_state::none;
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_LINK_H
