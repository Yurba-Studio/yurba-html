#include "html.h"
#include "el_link.h"
#include "document.h"
#include "document_container.h"
#include <cstring>
#include <atomic>
#include <cstdlib>

// rel is a set of case-insensitive keywords; an alternate style sheet isn't applied
static bool is_stylesheet_rel(const char* rel)
{
    static const char* const space = " \t\n\f\r";
    bool stylesheet = false, alternate = false;
    for(const char* p = rel; p && *p;)
    {
        while(*p && strchr(space, *p)) p++;
        const char* start = p;
        while(*p && !strchr(space, *p)) p++;
        std::string word(start, p);
        if(!yurba::html::t_strcasecmp(word.c_str(), "stylesheet")) stylesheet = true;
        else if(!yurba::html::t_strcasecmp(word.c_str(), "alternate")) alternate = true;
    }
    return stylesheet && !alternate;
}

// YURBA_HTML_TEST_DROP_SHEET=1: the first script-added sheet that loads is dropped as if its link had left the tree,
// for the test of document::repair_sheets (a result dropped by mistake left a page unstyled and said nothing)
static bool drop_for_test()
{
    static const bool       on = getenv("YURBA_HTML_TEST_DROP_SHEET") != nullptr;
    static std::atomic<int> dropped{0};
    return on && dropped++ == 0;
}

// <link rel=preload as=style>: fetched ahead, applied by nothing, but its load event comes (loadCSS pages, as
// samsung.com, switch rel to stylesheet in onload: without the event they stayed unstyled)
static bool is_style_preload(const char* rel, const char* as)
{
    static const char* const space = " \t\n\f\r";
    if(!as || yurba::html::t_strcasecmp(as, "style")) return false;
    for(const char* p = rel; p && *p;)
    {
        while(*p && strchr(space, *p)) p++;
        const char* start = p;
        while(*p && !strchr(space, *p)) p++;
        if(std::string word(start, p); !yurba::html::t_strcasecmp(word.c_str(), "preload")) return true;
    }
    return false;
}

yurba::html::el_link::el_link(const std::shared_ptr<document>& doc) :
    yurba::html::html_tag(doc)
{
}

void yurba::html::el_link::parse_attributes()
{
    // with scripts on, <noscript> content is ignored
    for(auto p = parent(); p; p = p->parent())
    {
        if(!strcmp(p->get_tagName(), "noscript"))
        {
            return;
        }
    }

    bool processed = false;

    document::ptr doc = get_document();
    int           gen = ++m_load_gen;
    m_pending         = 0;
    m_load            = load_state::none;

    if(is_stylesheet_rel(get_attr("rel")))
    {
        const char* media = get_attr("media");
        const char* href  = get_attr("href");
        if(href && href[0])
        {
            if(m_loaded_href != href) m_reloaded = false;
            m_loaded_href = href;
            m_load        = load_state::started;
            // the old sheet stays until the new one arrives, as in browsers
            std::weak_ptr<el_link> weak = std::static_pointer_cast<el_link>(shared_from_this());
            auto done = [weak, gen](std::string text, std::string baseurl) {
                auto self = weak.lock();
                if(!self || self->m_load_gen != gen) return;
                self->m_pending = 0;
                auto d          = self->get_document();
                element::ptr top = self;
                while(top->parent()) top = top->parent();
                if(!d) return;
                // the next render's repair_sheets looks at the link: a result dropped below by mistake is seen there
                d->sheet_load_ended();
                if(top != d->root() || drop_for_test()) return; // removed meanwhile
                decode_stylesheet(text);
                if(!text.empty()) self->apply_sheet(std::move(text), baseurl, self->get_attr("media"));
                else
                {
                    self->m_load = load_state::failed;
                    d->container()->link(d, self);
                }
            };
            if(doc->container()->import_css_async(shared_from_this(), href, done))
            {
                m_pending = gen;
                return;
            }
            std::string css_text;
            std::string css_baseurl;
            doc->container()->import_css(css_text, href, css_baseurl);
            decode_stylesheet(css_text);
            if(!css_text.empty())
            {
                apply_sheet(std::move(css_text), css_baseurl, media);
                processed = true;
            } else
            {
                m_load = load_state::failed;
            }
        }
    } else if(const char* href = get_attr("href"); href && href[0] && is_style_preload(get_attr("rel"), get_attr("as")))
    {
        // the host's sheet load fires load or error when it ends; where it can't load in the background, the
        // script side fires load
        m_loaded_href.clear();
        std::weak_ptr<el_link> weak = std::static_pointer_cast<el_link>(shared_from_this());
        auto done = [weak, gen](std::string, std::string) {
            auto self = weak.lock();
            if(self && self->m_load_gen == gen) self->m_pending = 0;
        };
        if(doc->container()->import_css_async(shared_from_this(), href, done))
        {
            m_pending = gen;
            return;
        }
    }

    if(!processed)
    {
        doc->container()->link(doc, shared_from_this());
    }
}

void yurba::html::el_link::apply_sheet(std::string css_text, const std::string& css_baseurl, const char* media)
{
    document::ptr doc = get_document();
    if(!doc) return;
    if(m_sheet) doc->remove_stylesheet(m_sheet);
    m_sheet = doc->new_sheet_id(shared_from_this());
    doc->add_stylesheet(css_text.c_str(), css_baseurl.c_str(), media, 0, m_sheet);
    m_restored    = false;
    m_load        = load_state::text;
    m_css_text    = std::move(css_text);
    m_css_baseurl = css_baseurl;
    m_media       = media ? media : "";
}

bool yurba::html::el_link::wants_sheet() const
{
    const char* href = get_attr("href");
    return !m_css_text.empty() && !m_pending && href && href[0] && is_stylesheet_rel(get_attr("rel")) && tree_scope() == 0;
}

bool yurba::html::el_link::lost_load(const char** why) const
{
    const char* href = get_attr("href");
    if(m_pending || !m_css_text.empty() || m_reloaded || !href || !href[0] || !is_stylesheet_rel(get_attr("rel")) || tree_scope() != 0)
        return false;
    if(m_load == load_state::started)
    {
        *why = "its load ended without a result";
        return true;
    }
    // styled, so its attributes were parsed: a sheet link must have asked for its sheet then
    if(m_load == load_state::none && initialized())
    {
        *why = "its load never started";
        return true;
    }
    return false;
}

bool yurba::html::el_link::reload_sheet()
{
    if(m_reloaded) return false;
    m_reloaded = true;
    parse_attributes();
    return true;
}

bool yurba::html::el_link::restore_sheet()
{
    if(m_css_text.empty() || m_restored) return false;
    std::string text = m_css_text;
    apply_sheet(std::move(text), m_css_baseurl, m_media.empty() ? nullptr : m_media.c_str());
    m_restored = true;
    return true;
}

void yurba::html::el_link::media_changed()
{
    const char* media = get_attr("media");
    std::string now   = media ? media : "";
    if(m_css_text.empty() || now == m_media) return;
    m_media = now;
    auto doc = get_document();
    if(m_sheet) doc->remove_stylesheet(m_sheet);
    m_sheet = doc->new_sheet_id(shared_from_this());
    doc->add_stylesheet(m_css_text.c_str(), m_css_baseurl.c_str(), media, 0, m_sheet);
}

void yurba::html::el_link::source_changed()
{
    const char* href = get_attr("href");
    if(is_stylesheet_rel(get_attr("rel")) && href && href[0])
    {
        // the same sheet again (rel set to what it was) is not another download
        if((m_sheet || m_pending) && m_loaded_href == href) return;
        parse_attributes();
        return;
    }
    // no longer a style sheet: a load in flight is stale, and what it had goes
    ++m_load_gen;
    m_pending = 0;
    m_load    = load_state::none;
    m_css_text.clear();
    sheet_removed();
    if(href && href[0] && is_style_preload(get_attr("rel"), get_attr("as"))) parse_attributes();
}

void yurba::html::el_link::replace_rules(const std::string& text)
{
    if(!m_sheet) return;
    get_document()->replace_stylesheet(m_sheet, text.c_str(), m_css_baseurl.c_str(), m_media.empty() ? nullptr : m_media.c_str(), 0);
}

void yurba::html::el_link::sheet_removed()
{
    if(!m_sheet) return;
    get_document()->remove_stylesheet(m_sheet);
    m_sheet = 0;
}
