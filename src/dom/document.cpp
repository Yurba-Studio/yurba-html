// document: creation and parsing entry points, finalize, the tree update, fonts and inline styles, scroll anchors, length units.
#include <atomic>
#include <climits>
#include <queue>
#include <set>
#include <chrono>
#include <mutex>
#include <thread>
#include "html.h"
#include "document.h"
#include "css_parser.h"
#include "document_container.h"
#include "element_animations.h"
#include "el_anchor.h"
#include "el_base.h"
#include "el_body.h"
#include "el_break.h"
#include "el_cdata.h"
#include "el_comment.h"
#include "el_control.h"
#include "el_meter.h"
#include "el_div.h"
#include "el_font.h"
#include "el_image.h"
#include "el_canvas.h"
#include "el_media.h"
#include "el_iframe.h"
#include "el_embed.h"
#include "el_svg.h"
#include "el_link.h"
#include "el_para.h"
#include "el_script.h"
#include "el_space.h"
#include "el_style.h"
#include "el_table.h"
#include "el_td.h"
#include "el_text.h"
#include "el_title.h"
#include "el_tr.h"
#include <lexbor/dom/interfaces/character_data.h>
#include <lexbor/dom/interfaces/processing_instruction.h>
#include <lexbor/html/html.h>
#include <lexbor/html/interfaces/template_element.h>
#include <lexbor/html/tag.h>
#include "html_tag.h"
#include "render_block.h"
#include "render_inline_context.h"
#include "render_inline.h"
#include "render_item.h"
#include "render_table.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

namespace yurba::html
{
    std::atomic<uint32_t> document::s_shadow_gen{1};


    void set_worker_done_hook(void (*hook)())
    {
        g_worker_done = hook;
    }

    namespace
    {
        std::mutex& live_counts_lock()
        {
            static std::mutex* m = new std::mutex;
            return *m;
        }
        // never destroyed: threads may count until the process ends
        std::vector<live_counts*>& live_counts_all()
        {
            static auto* all = new std::vector<live_counts*>;
            return *all;
        }
    } // namespace

    live_counts* register_live_counts()
    {
        auto* c = new live_counts{};
        {
            std::lock_guard<std::mutex> guard(live_counts_lock());
            live_counts_all().push_back(c);
        }
        t_live_counts = c;
        return c;
    }

    long live_total(live_kind kind)
    {
        long                        sum = 0;
        std::lock_guard<std::mutex> guard(live_counts_lock());
        for(const live_counts* c : live_counts_all()) sum += c->n[(int) kind].load(std::memory_order_relaxed);
        return sum;
    }

    document::document(document_container* container)
    {
        m_container = container;
    }

    document::~document()
    {
        m_over_element = m_active_element = nullptr;
        detach_container();
    }

    void document::detach_container(document_container* replacement)
    {
        if(m_container)
        {
            for(auto& font : m_fonts)
            {
                m_container->delete_font(font.second.font);
            }
            for(auto font : m_retired_fonts) m_container->delete_font(font);
        }
        m_fonts.clear();
        m_last_font = nullptr;
        m_retired_fonts.clear();
        m_container = replacement;
    }

    document::ptr document::createFromString(const estring& str, document_container* container,
                                             const std::string& master_styles, const std::string& user_styles)
    {
        document::ptr doc = parse(str, container, master_styles, user_styles);
        doc->finalize();
        return doc;
    }

    namespace
    {
        bool name_at(const std::string& s, size_t p, const char* name)
        {
            for(; *name; name++, p++)
            {
                if(p >= s.size() || tolower((unsigned char) s[p]) != *name) return false;
            }
            return p >= s.size() || s[p] == '>' || s[p] == '/' || isspace((unsigned char) s[p]);
        }

        size_t find_nocase(const std::string& s, const std::string& lower, size_t from)
        {
            for(size_t p = s.find('<', from); p != std::string::npos; p = s.find('<', p + 1))
            {
                size_t k = 0;
                while(k < lower.size() && p + k < s.size() && tolower((unsigned char) s[p + k]) == lower[k]) k++;
                if(k == lower.size()) return p;
            }
            return std::string::npos;
        }

        // Byte offsets where the text of each <script> starts in the page source, in source order. Comments and the
        // text of raw-text elements are skipped, so a "<script" inside them is not counted.
        std::vector<size_t> script_text_starts(const std::string& s)
        {
            static const char* raw[] = {"script", "style", "textarea", "title", "xmp", "iframe", "noembed", "noframes", "noscript"};
            std::vector<size_t> out;
            size_t              i = 0;
            while(i < s.size())
            {
                size_t lt = s.find('<', i);
                if(lt == std::string::npos) break;
                if(s.compare(lt, 4, "<!--") == 0)
                {
                    size_t end = s.find("-->", lt + 4);
                    i          = end == std::string::npos ? s.size() : end + 3;
                    continue;
                }
                i = lt + 1;
                for(const char* name : raw)
                {
                    if(!name_at(s, lt + 1, name)) continue;
                    size_t p     = lt + 1 + strlen(name);
                    char   quote = 0;
                    for(; p < s.size(); p++)
                    {
                        char c = s[p];
                        if(quote)
                        {
                            if(c == quote) quote = 0;
                        } else if(c == '"' || c == '\'')
                            quote = c;
                        else if(c == '>')
                            break;
                    }
                    if(p >= s.size())
                    {
                        i = s.size();
                        break;
                    }
                    if(name == raw[0]) out.push_back(p + 1);
                    size_t close = find_nocase(s, std::string("</") + name, p + 1);
                    i            = close == std::string::npos ? s.size() : close;
                    break;
                }
            }
            return out;
        }

        // the parser turns CR LF and lone CR into LF
        bool source_matches(const std::string& s, size_t at, const std::string& text)
        {
            size_t p = at;
            for(char c : text)
            {
                if(p >= s.size()) return false;
                char d = s[p++];
                if(d == '\r')
                {
                    d = '\n';
                    if(p < s.size() && s[p] == '\n') p++;
                }
                if(c != d) return false;
            }
            return true;
        }

        void collect_scripts(const element::ptr& el, std::vector<el_script*>& out)
        {
            if(auto script = dynamic_cast<el_script*>(el.get())) out.push_back(script);
            for(const auto& child : el->children()) collect_scripts(child, out);
        }

        // Chrome compiles a page's inline script with the page's line and column of its first character, so error.stack
        // and Function positions are page positions; pages check them.
        void assign_script_positions(const std::string& s, const element::ptr& root)
        {
            std::vector<el_script*> scripts;
            collect_scripts(root, scripts);
            if(scripts.empty()) return;
            std::vector<size_t> starts = script_text_starts(s);
            size_t              next   = 0;
            // line and UTF-16 column of byte offset `at`, counting on from the last offset asked for
            size_t pos = 0;
            int    line = 0, column = 0;
            auto   advance = [&](size_t at) {
                for(; pos < at; pos++)
                {
                    unsigned char b = (unsigned char) s[pos];
                    if(b == '\n' || (b == '\r' && (pos + 1 >= s.size() || s[pos + 1] != '\n')))
                    {
                        line++;
                        column = 0;
                    } else if(b != '\r' && (b & 0xC0) != 0x80)
                        column += b >= 0xF0 ? 2 : 1;
                }
            };
            for(el_script* script : scripts)
            {
                const std::string& text = script->text();
                if(text.empty()) continue;
                // a few starts ahead at most: one that does not match is a script the parser did not make (svg)
                for(size_t k = next; k < starts.size() && k < next + 4; k++)
                {
                    if(!source_matches(s, starts[k], text)) continue;
                    advance(starts[k]);
                    script->set_source_position(line, column);
                    next = k + 1;
                    break;
                }
            }
        }
    } // namespace

    document::ptr document::parse(const estring& str, document_container* container,
                                  const std::string& master_styles, const std::string& user_styles)
    {
        document::ptr doc = std::make_shared<document>(container);
        doc->m_master_styles_text = master_styles;
        doc->m_user_styles_text   = user_styles;

        lxb_html_document_t* parsed = doc->parse_html(str);

        // before create_node: html_tag::set_attr reads it
        switch(parsed->dom_document.compat_mode)
        {
        case LXB_DOM_DOCUMENT_CMODE_NO_QUIRKS:
            doc->m_mode = no_quirks_mode;
            break;
        case LXB_DOM_DOCUMENT_CMODE_QUIRKS:
            doc->m_mode = quirks_mode;
            break;
        case LXB_DOM_DOCUMENT_CMODE_LIMITED_QUIRKS:
            doc->m_mode = limited_quirks_mode;
            break;
        }

        elements_list root_elements;
        if(lxb_dom_element_t* html = lxb_dom_document_element(&parsed->dom_document))
        {
            doc->create_node(lxb_dom_interface_node(html), root_elements, true, true);
        }
        element::ptr root;
        if(!root_elements.empty())
        {
            root = root_elements.back();
        }

        lxb_html_document_destroy(parsed);

        // the XML path rewrote the source, so its offsets are not the page's
        if(root && !str.xml) assign_script_positions(doc->m_text, root);

        doc->m_root = root;
        return doc;
    }

    void document::finalize()
    {
        finalize_from_external_root(m_root, m_master_styles_text, m_user_styles_text);
    }

    void document::set_document_mode(document_mode mode)
    {
        m_mode = mode;
    }

    void document::finalize_from_external_root(const std::shared_ptr<element>& root, const std::string& master_styles,
                                               const std::string& user_styles)
    {
        // runs once: a second run would duplicate sheets, media lists and used selectors
        if(m_finalized)
        {
            return;
        }
        m_finalized = true;

        m_root = root;
        // YURBA_HTML_LAYOUTLOG: where the first styling went (a page's first layout read waits for it)
        using fclock = std::chrono::steady_clock;
        const bool flog = render_item::layout_log_on();
        fclock::time_point f_start = flog ? fclock::now() : fclock::time_point(), f_attrs, f_ua, f_sheets, f_sorted, f_matched, f_computed;
        auto stamp = [flog](fclock::time_point& t) {
            if(flog) t = fclock::now();
        };

        if(master_styles != "")
        {
            m_master_css.set_origin(cascade_origin_ua);
            m_master_css.parse_css_stylesheet(master_styles, "", shared_from_this());
            if(m_mode == quirks_mode)
            {
                m_master_css.parse_css_stylesheet(std::string(
                    "table { white-space: normal; line-height: normal; font-weight: normal; font-size: medium; "
                    "font-variant: normal; font-style: normal; text-align: start; }\n"
                    "input:not([type=image]), textarea { box-sizing: border-box; }\n"
                    "form { margin-bottom: 1em; }\n"),
                    "", shared_from_this());
            }
            m_master_css.sort_selectors();
        }
        if(user_styles != "")
        {
            m_user_css.set_origin(cascade_origin_user);
            m_user_css.parse_css_stylesheet(user_styles, "", shared_from_this());
            m_user_css.sort_selectors();
        }

        if(m_root)
        {
            container()->get_media_features(m_media);

            m_root->set_pseudo_class(_root_, true);

            add_field_texts(this, m_root);

            m_root->parse_attributes();
            if(auto tag = dynamic_cast<html_tag*>(m_root.get())) tag->save_presentational_hints();
            stamp(f_attrs);

            m_root->apply_stylesheet(m_master_css);
            if(auto tag = dynamic_cast<html_tag*>(m_root.get())) tag->apply_presentational_hints();
            stamp(f_ua);

            // per m_css entry: the selectors and keyframes its parse produced, if that's all it produced (for copies)
            struct parsed_sheet
            {
                bool                                                     shareable = false;
                css_selector::vector                                     selectors;
                std::vector<std::pair<std::string, keyframes_rule::ptr>> keyframes;
            };
            std::vector<parsed_sheet> parsed_sheets(m_css.size());
            std::unordered_map<size_t, std::shared_ptr<const std::string>> early_texts;
            for(const auto& [h, e] : m_early_sheets) early_texts[e.index] = e.text;
            for(size_t index = 0; index < m_css.size(); index++)
            {
                auto& css = m_css[index];
                if(css.copy_of >= 0 && parsed_sheets[(size_t) css.copy_of].shareable)
                {
                    const auto& original = parsed_sheets[(size_t) css.copy_of];
                    css_selector::vector added;
                    m_styles.add_copies(original.selectors, css.scope, css.sheet, added);
                    for(const auto& [name, rule] : original.keyframes) m_keyframes[css.scope][name] = rule;
                    std::string().swap(css.text);
                    note_sheet("copied at the load", css.sheet, css.scope, added.size(), css.size, !original.keyframes.empty());
                    continue;
                }
                const bool record = early_texts.contains(index);
                static const bool no_sharing = getenv("YURBA_HTML_NO_SHEET_SHARING") != nullptr;
                // the same sheet in an earlier document
                const bool cacheable = css.cache_hash != 0 ||
                    (!no_sharing && css.text.size() > 256 && only_rule_sheet(css.text) && !has_layer_rule(css.text));
                const uint64_t text_hash = css.cache_hash ? css.cache_hash : cacheable ? std::hash<std::string>()(css.text) : 0;
                if(cacheable)
                {
                    std::shared_ptr<const cached_sheet> cached;
                    css_selector::vector                added;
                    bool                                copied = false, ahead = false;
                    if(css.clone)
                    {
                        // copied while the document loaded
                        cached = css.clone->cached;
                        ahead  = css.clone->preload;
                        const auto wait_start = fclock::now();
                        copied = css.clone->done.get();
                        if(flog)
                        {
                            auto ms = [](fclock::time_point a, fclock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
                            char buf[160];
                            snprintf(buf, sizeof buf, "sheet copies made in %.1f ms, started %.1f ms before, waited %.1f ms", ms(css.clone->started, css.clone->finished),
                                     ms(css.clone->started, wait_start), ms(wait_start, fclock::now()));
                            log_rebuild(buf, nullptr);
                        }
                        if(copied) added = std::move(css.clone->selectors);
                        css.clone.reset();
                    } else
                    {
                        cached = find_cached_sheet(text_hash, css.text, css.baseurl, css.media, m_mode);
                        copied = cached && css::clone_selectors(cached->selectors, m_container, added);
                    }
                    if(copied)
                    {
                        for(const auto& sel : added)
                        {
                            sel->m_scope = css.scope;
                            sel->m_sheet = css.sheet;
                            sel->add_media_to_doc(this);
                            // copies made on a pool thread had no container yet
                            if(auto decls = sel->decls()) decls->set_container(m_container);
                        }
                        m_styles.add_cloned(added);
                        for(const auto& [name, rule] : cached->keyframes) m_keyframes[css.scope][name] = rule;
                        for(const auto& [name, prop] : cached->properties) register_property(name, prop, true);
                        css.rules = {};
                        std::string().swap(css.text);
                        note_sheet(ahead ? "copied ahead from an earlier page, applied at the load" : "copied from an earlier page at the load", css.sheet, css.scope, added.size(), css.size,
                                   !cached->keyframes.empty() || !cached->properties.empty());
                        if(record)
                        {
                            auto& entry     = parsed_sheets[index];
                            entry.selectors = added;
                            entry.keyframes = cached->keyframes;
                            entry.shareable = true;
                            const auto& text = *early_texts[index];
                            // the same text: its hash is known
                            m_shared_sheets.emplace(text_hash,
                                                    shared_sheet{text, css.baseurl, css.media, entry.selectors, entry.keyframes});
                        }
                        continue;
                    }
                }
                const size_t fonts      = m_font_faces.size();
                const size_t properties = m_registered_properties.size();
                keyframes_map&  tree_keyframes = m_keyframes[css.scope];
                const size_t    animations     = tree_keyframes.size();
                const bool      ahead          = css.rules.valid();
                keyframes_scope kf_scope(this, css.scope);
                keyframes_map   keyframes_before;
                if(record || cacheable) keyframes_before = tree_keyframes;
                std::vector<std::pair<string_id, registered_property>> registered;
                m_property_record = cacheable ? &registered : nullptr;
                std::string cache_text = cacheable ? css.text : std::string();
                size_t                     first_selector = m_styles.selectors().size();
                media_query_list_list::ptr media;
                if(css.media != "")
                {
                    auto mq_list = parse_media_query_list(css.media, shared_from_this());
                    media        = std::make_shared<media_query_list_list>();
                    media->add(mq_list);
                }
                m_styles.set_parsing_sheet(css.sheet);
                if(css.rules.valid())
                {
                    const auto wait_start = fclock::now();
                    const auto& rules     = css.rules.get();
                    const auto applying   = fclock::now();
                    m_styles.parse_css_rules(rules, css.baseurl, shared_from_this(), media);
                    if(flog && css.size > 65536)
                    {
                        auto ms = [](fclock::time_point a, fclock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
                        char buf[160];
                        snprintf(buf, sizeof buf, "sheet of %zu KB parsed ahead: waited %.1f ms, applied in %.1f ms", css.size >> 10,
                                 ms(wait_start, applying), ms(applying, fclock::now()));
                        log_rebuild(buf, nullptr);
                    }
                    css.rules = {};
                } else
                {
                    m_styles.parse_css_stylesheet(css.text, css.baseurl, shared_from_this(), media);
                }
                std::string().swap(css.text);
                m_styles.set_parsing_sheet(0);
                m_property_record = nullptr;
                for(size_t i = first_selector; i < m_styles.selectors().size(); i++)
                {
                    m_styles.selectors()[i]->m_scope = css.scope;
                    m_styles.selectors()[i]->m_sheet = css.sheet;
                }
                note_sheet(ahead ? "parsed ahead, applied at the load" : "parsed at the load", css.sheet, css.scope,
                           m_styles.selectors().size() - first_selector, css.size,
                           m_font_faces.size() != fonts || m_registered_properties.size() != properties || tree_keyframes.size() != animations);
                if(cacheable && m_font_faces.size() == fonts)
                {
                    css_selector::vector parsed(m_styles.selectors().begin() + (std::ptrdiff_t) first_selector, m_styles.selectors().end());
                    auto                 cached = std::make_shared<cached_sheet>();
                    if(css::clone_selectors(parsed, nullptr, cached->selectors))
                    {
                        cached->hash    = text_hash;
                        cached->text    = std::move(cache_text);
                        cached->baseurl = css.baseurl;
                        cached->media   = css.media;
                        cached->mode    = m_mode;
                        for(const auto& kf : tree_keyframes)
                        {
                            auto old = keyframes_before.find(kf.first);
                            if(old == keyframes_before.end() || old->second != kf.second) cached->keyframes.emplace_back(kf.first, kf.second);
                        }
                        cached->properties = std::move(registered);
                        store_cached_sheet(std::move(cached));
                    }
                }
                // the registered properties are the document's already: copies need only the selectors
                if(record && m_font_faces.size() == fonts)
                {
                    auto& entry = parsed_sheets[index];
                    entry.selectors.assign(m_styles.selectors().begin() + (std::ptrdiff_t) first_selector, m_styles.selectors().end());
                    entry.shareable = true;
                    for(const auto& kf : tree_keyframes)
                    {
                        auto old = keyframes_before.find(kf.first);
                        if(old == keyframes_before.end() || old->second != kf.second) entry.keyframes.emplace_back(kf.first, kf.second);
                    }
                    // a script may add the same text later
                    if(entry.shareable && css.text.empty())
                    {
                        const auto& text = *early_texts[index];
                        m_shared_sheets.emplace(text_hash ? text_hash : std::hash<std::string>()(text),
                                                shared_sheet{text, css.baseurl, css.media, entry.selectors, entry.keyframes});
                    }
                }
            }
            m_early_sheets.clear();
            stamp(f_sheets);
            m_styles.sort_selectors();
            m_styles_parsed = true;
            stamp(f_sorted);

            update_media_lists(m_media);

            m_root->apply_stylesheet(m_styles);

            m_root->apply_stylesheet(m_user_css);
            stamp(f_matched);

            m_root->compute_styles();
            stamp(f_computed);

            mark_initialized(m_root);

            rebuild_render_tree();
            if(flog)
            {
                auto ms = [](fclock::time_point a, fclock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
                const auto f_end = fclock::now();
                char buf[240];
                snprintf(buf, sizeof buf, "finalize %.1f ms: attributes %.1f, UA sheet %.1f, sheets %.1f, sort %.1f, match %.1f, compute %.1f, tree %.1f (%zu selectors)",
                         ms(f_start, f_end), ms(f_start, f_attrs), ms(f_attrs, f_ua), ms(f_ua, f_sheets), ms(f_sheets, f_sorted), ms(f_sorted, f_matched),
                         ms(f_matched, f_computed), ms(f_computed, f_end), m_styles.selectors().size());
                log_rebuild(buf, nullptr);
            }
            // YURBA_HTML_STYLE_BENCH=<n>: restyle the whole document n more times, print the best match and compute times
            if(const char* bench = getenv("YURBA_HTML_STYLE_BENCH"))
            {
                using clk           = std::chrono::steady_clock;
                double best_match   = 1e9;
                double best_compute = 1e9;
                const int n         = atoi(bench);
                for(int i = 0; i < n; i++)
                {
                    auto t0 = clk::now();
                    m_root->reset_styles();
                    m_root->apply_stylesheet(m_master_css);
                    if(auto tag = dynamic_cast<html_tag*>(m_root.get())) tag->apply_presentational_hints();
                    m_root->apply_stylesheet(m_styles);
                    m_root->apply_stylesheet(m_user_css);
                    auto t1 = clk::now();
                    m_root->compute_styles();
                    auto t2 = clk::now();
                    best_match   = std::min(best_match, std::chrono::duration<double, std::milli>(t1 - t0).count());
                    best_compute = std::min(best_compute, std::chrono::duration<double, std::milli>(t2 - t1).count());
                }
                if(n > 0) fprintf(stderr, "style bench: %d passes, best match %.1f ms, compute %.1f ms\n", n, best_match, best_compute);
            }
        }
        m_restyle_all  = false;
        m_tree_dirty   = false;
        m_layout_dirty = true;
    }

    void document::update_tree()
    {
        if(!m_finalized)
        {
            finalize();
            return;
        }
        check_sheets();
        // the render tree is built from styled elements
        flush_inserted();
        flush_inline_styles();
        if(m_restyle_all)
        {
            m_restyle_all = false;
            restyle_all();
        } else if(!m_new_selectors.empty() || !m_new_keyframes.empty() || !m_new_font_families.empty())
        {
            restyle_new_selectors();
        }
        flush_children_changes();
        if(m_tree_dirty)
        {
            m_tree_dirty = false;
            m_pending_children.clear();
            rebuild_render_tree();
        }
    }

    pixel_t document::layout_width() const
    {
        if(m_rendered) return m_last_width;
        position viewport;
        m_container->get_viewport(viewport);
        return viewport.width;
    }

    void document::ensure_layout()
    {
        flush_paint_styles();
        if(needs_layout())
        {
            render(layout_width());
        }
    }

    // the container rounds font metrics in device px, so a font made at another device scale is another font
    std::string document::font_key(const font_description& descr) const
    {
        std::string key = descr.hash();
        const double dpr = m_container->device_pixel_ratio();
        if(dpr != 1)
        {
            // raw bytes, as hash(): to_string ran printf for every styled element
            key += '\0';
            key.append(reinterpret_cast<const char*>(&dpr), sizeof(dpr));
        }
        return key;
    }

    namespace
    {
        // text without its transform and z-index declarations (inline_style_entry::near_text); false if it has none
        bool near_style_text(std::string_view text, std::string& out)
        {
            bool   cut   = false;
            size_t start = 0;
            int    depth = 0;
            char   quote = 0;
            auto   take  = [&](size_t end) {
                std::string_view decl  = text.substr(start, end - start);
                size_t           colon = decl.find(':');
                std::string_view name  = decl.substr(0, colon == std::string_view::npos ? decl.size() : colon);
                while(!name.empty() && isspace((unsigned char) name.front())) name.remove_prefix(1);
                while(!name.empty() && isspace((unsigned char) name.back())) name.remove_suffix(1);
                auto is = [&](std::string_view n) {
                    return name.size() == n.size() &&
                           std::equal(name.begin(), name.end(), n.begin(), [](char a, char b) { return (a | 0x20) == b; });
                };
                if(colon != std::string_view::npos && (is("transform") || is("z-index")))
                {
                    cut = true;
                    return;
                }
                out.append(decl);
                out += ';';
            };
            for(size_t i = 0; i < text.size(); i++)
            {
                char c = text[i];
                if(quote)
                {
                    if(c == '\\') i++;
                    else if(c == quote) quote = 0;
                } else if(c == '"' || c == '\'') quote = c;
                else if(c == '(') depth++;
                else if(c == ')') depth--;
                else if(c == ';' && depth <= 0)
                {
                    take(i);
                    start = i + 1;
                }
            }
            take(text.size());
            return cut;
        }
    }

    std::shared_ptr<const inline_style_entry> document::inline_style(const char* text)
    {
        const std::string_view key(text);
        if(auto it = m_inline_styles.find(key); it != m_inline_styles.end()) return it->second;
        if(m_inline_styles.size() >= 1024) m_inline_styles.clear();
        auto parsed = std::make_shared<style>();
        parsed->set_cascade_rank(cascade_order(cascade_origin_author, cascade_unlayered));
        parsed->set_element_attached(true);
        parsed->add(std::string(key), "", m_container);
        parsed->set_element_attached(false);
        auto entry    = std::make_shared<inline_style_entry>();
        entry->parsed = std::move(parsed);
        // var() is substituted per element: such a text keeps its own cache entries
        if(key.find("var(") == std::string_view::npos) entry->has_near = near_style_text(key, entry->near_text);
        m_inline_styles.emplace(key, entry);
        return entry;
    }

    uint_ptr document::add_font(const font_description& descr, font_metrics* fm)
    {
        uint_ptr ret = 0;

        std::string key = font_key(descr);

        if(m_fonts.find(key) == m_fonts.end())
        {
            font_item fi = {0, {}};

            fi.font      = m_container->create_font(descr, this, &fi.metrics);
            m_fonts[key] = fi;
            ret          = fi.font;
            if(fm)
            {
                *fm = fi.metrics;
            }
        }
        return ret;
    }

    uint_ptr document::get_font(const font_description& descr, font_metrics* fm)
    {
        if(descr.size == 0_px)
        {
            return 0;
        }

        auto key = font_key(descr);
        if(m_last_font && key == m_last_font_key)
        {
            if(fm) *fm = m_last_font->metrics;
            return m_last_font->font;
        }

        auto el = m_fonts.find(key);
        if(el == m_fonts.end())
        {
            uint_ptr ret = add_font(descr, fm);
            el           = m_fonts.find(key);
            if(el == m_fonts.end()) return ret;
        } else if(fm)
        {
            *fm = el->second.metrics;
        }
        m_last_font_key = std::move(key);
        m_last_font     = &el->second;
        return el->second.font;
    }

    // +infinity without a box
    pixel_t document::anchor_top(const std::shared_ptr<element>& el)
    {
        auto ri = el ? el->get_render_item() : nullptr;
        if(!ri) return pixel_t(1e9f);
        position p = ri->get_placement(false);
        return p.y - ri->get_paddings().top - ri->get_borders().top;
    }

    // first in-flow box starting in the viewport, or the deepest crossing its top
    std::shared_ptr<element> document::select_scroll_anchor(pixel_t& top)
    {
        if(!m_root_render || !m_container) return nullptr;
        position vp;
        m_container->get_viewport(vp);
        if(vp.y <= 0_px) return nullptr;
        if(m_root && m_root->css().overflow_anchor_none()) return nullptr;
        std::function<std::shared_ptr<element>(const std::shared_ptr<render_item>&)> pick =
            [&](const std::shared_ptr<render_item>& box) -> std::shared_ptr<element> {
            for(const auto& child : box->children())
            {
                const auto& c = child->src_el()->css();
                if(c.get_display() == display_none || c.overflow_anchor_none()) continue;
                if(c.get_position() == element_position_absolute || c.get_position() == element_position_fixed) continue;
                if(child->is_white_space()) continue;
                position p   = child->get_placement(false);
                pixel_t  t   = p.y - child->get_paddings().top - child->get_borders().top;
                pixel_t  b   = p.y + p.height + child->get_paddings().bottom + child->get_borders().bottom;
                if(b <= vp.y || b - t <= 0_px) continue;
                if(t >= vp.y + vp.height) return nullptr;
                if(child->src_el()->is_anonymous())
                {
                    if(auto inner = pick(child)) return inner;
                    continue;
                }
                if(t >= vp.y) return child->src_el();
                if(auto deeper = pick(child)) return deeper;
                return child->src_el();
            }
            return nullptr;
        };
        auto el = pick(m_root_render);
        if(el) top = anchor_top(el);
        return el;
    }

    static thread_local const element* t_unit_element = nullptr;
    void document::set_unit_element(const element* el) { t_unit_element = el; }
    static thread_local bool t_inherited_length = false;
    // set by get_property: the next length is the parent's, already zoomed
    void set_inherited_length(bool inherited) { t_inherited_length = inherited; }
    // 1 in layout, where values are already zoomed
    static float unit_zoom()
    {
        if(!t_unit_element) return 1;
        return t_inherited_length ? t_unit_element->css().get_own_zoom() : t_unit_element->css().get_zoom();
    }
    const element* document::unit_element() { return t_unit_element; }
    static thread_local bool t_container_units_used = false;
    bool document::swap_container_units_used(bool used)
    {
        bool old               = t_container_units_used;
        t_container_units_used = used;
        return old;
    }

    pixel_t document::to_pixels(const css_length& val, const font_metrics& metrics, pixel_t size) const
    {
        if(val.is_predefined())
        {
            return 0_px;
        }
        pixel_t ret;
        switch(val.units())
        {
        case css_units_percentage:
            ret = val.calc_percent(size);
            break;
        case css_units_em:
            ret = metrics.font_size * val.val();
            break;

        case css_units_px:
            ret = pixel_t(val.val() * unit_zoom());
            break;
        case css_units_pt:
            ret = m_container->pt_to_px(val.val()) * pixel_t(unit_zoom());
            break;
        case css_units_in:
            ret = m_container->pt_to_px(val.val() * 72) * pixel_t(unit_zoom());
            break;
        case css_units_pc:
            ret = m_container->pt_to_px(val.val() * 12) * pixel_t(unit_zoom());
            break;
        case css_units_cm:
            ret = m_container->pt_to_px(val.val() * 72 / 2.54f) * pixel_t(unit_zoom());
            break;
        case css_units_mm:
            ret = m_container->pt_to_px(val.val() * 72 / 2.54f / 10) * pixel_t(unit_zoom());
            break;

        case css_units_vw:
            m_viewport_units = true;
            ret = pixel_t(viewport_unit_width() * val.val() / 100.0f);
            break;
        case css_units_vh:
            m_viewport_units = true;
            ret = pixel_t(viewport_unit_height() * val.val() / 100.0f);
            break;
        case css_units_vmin:
            m_viewport_units = true;
            ret = pixel_t(std::min(m_media.height.value(), m_media.width.value()) * val.val() / 100.0f);
            break;
        case css_units_vmax:
            m_viewport_units = true;
            ret = pixel_t(std::max(m_media.height.value(), m_media.width.value()) * val.val() / 100.0f);
            break;
        case css_units_rem:
            // root font size unzoomed, then zoomed like the element
            ret = pixel_t(m_root->css().get_font_size().value() / m_root->css().get_zoom() * val.val() *
                          (t_unit_element ? t_unit_element->css().get_zoom() : m_root->css().get_zoom()));
            break;
        case css_units_q:
            ret = m_container->pt_to_px(val.val() * 72 / 2.54f / 40) * pixel_t(unit_zoom()); // 1Q = 1/40 cm
            break;
        case css_units_lh:
        case css_units_rlh:
            {
                const element* el = val.units() == css_units_rlh ? m_root.get() : t_unit_element;
                pixel_t        lh = el ? el->css().line_height().computed_value : 0_px;
                // line-height in lh uses the parent's line height
                if(lh <= 0_px && el && el->parent()) lh = el->parent()->css().line_height().computed_value;
                if(lh <= 0_px) lh = val.units() == css_units_rlh && m_root ? m_root->css().get_font_metrics().height : metrics.height;
                ret = pixel_t(lh.value() * val.val());
            }
            break;
        // approximated from the font size
        case css_units_cap:
            ret = pixel_t(metrics.font_size.value() * 0.7f * val.val());
            break;
        case css_units_ic:
            ret = pixel_t(metrics.font_size.value() * val.val());
            break;
        case css_units_rex:
            ret = pixel_t(m_root->css().get_font_metrics().x_height.value() * val.val());
            break;
        case css_units_rch:
            ret = pixel_t(m_root->css().get_font_metrics().ch_width.value() * val.val());
            break;
        case css_units_rcap:
            ret = pixel_t(m_root->css().get_font_size().value() * 0.7f * val.val());
            break;
        case css_units_ric:
            ret = pixel_t(m_root->css().get_font_size().value() * val.val());
            break;
        case css_units_vi: case css_units_svw: case css_units_svi: case css_units_lvw: case css_units_lvi:
        case css_units_dvw: case css_units_dvi:
            m_viewport_units = true;
            ret = pixel_t(m_media.width.value() * val.val() / 100.0f);
            break;
        case css_units_vb: case css_units_svh: case css_units_svb: case css_units_lvh: case css_units_lvb:
        case css_units_dvh: case css_units_dvb:
            m_viewport_units = true;
            ret = pixel_t(m_media.height.value() * val.val() / 100.0f);
            break;
        case css_units_svmin: case css_units_lvmin: case css_units_dvmin:
            m_viewport_units = true;
            ret = pixel_t(std::min(m_media.height.value(), m_media.width.value()) * val.val() / 100.0f);
            break;
        case css_units_svmax: case css_units_lvmax: case css_units_dvmax:
            m_viewport_units = true;
            ret = pixel_t(std::max(m_media.height.value(), m_media.width.value()) * val.val() / 100.0f);
            break;
        // nearest size container's content box from the last layout, else the small viewport
        case css_units_cqw: case css_units_cqh: case css_units_cqi: case css_units_cqb: case css_units_cqmin:
        case css_units_cqmax:
            {
                m_container_units      = true;
                m_viewport_units       = true;
                t_container_units_used = true;
                bool  horizontal  = val.units() == css_units_cqw || val.units() == css_units_cqi;
                bool  vertical    = val.units() == css_units_cqh || val.units() == css_units_cqb;
                float w = m_media.width.value(), h = m_media.height.value();
                bool  found_w = false, found_h = false;
                for(auto p = t_unit_element ? t_unit_element->parent() : nullptr; p && !(found_w && found_h); p = p->parent())
                {
                    auto type = p->css().get_container_type();
                    if(type == container_type_normal || !p->container_sized()) continue;
                    if(!found_w)
                    {
                        w       = (float) p->container_size().width;
                        found_w = true;
                    }
                    if(!found_h && type == container_type_size)
                    {
                        h       = (float) p->container_size().height;
                        found_h = true;
                    }
                }
                float base = horizontal ? w : vertical ? h : val.units() == css_units_cqmin ? std::min(w, h) : std::max(w, h);
                ret = pixel_t(base * val.val() / 100.0f);
            }
            break;
        case css_units_ex:
            ret = pixel_t(metrics.x_height.value() * val.val());
            break;
        case css_units_ch:
            ret = pixel_t(metrics.ch_width.value() * val.val());
            break;
        case css_units_calc:
            ret = val.calc() ? pixel_t(val.calc()->eval([&](float v, css_units units) {
                return static_cast<float>(to_pixels(css_length(v, units), metrics, size));
            }))
                             : 0_px;
            break;
        default:
            ret = pixel_t(val.val());
            break;
        }
        return ret;
    }

    void document::cvt_units(css_length& val, const font_metrics& metrics, pixel_t size) const
    {
        if(val.is_predefined())
        {
            return;
        }
        if(val.units() == css_units_calc)
        {
            // percentages stay until layout
            if(val.calc() && !val.calc()->is_resolved())
            {
                val.set_calc(val.calc()->map_leaves([&](float v, css_units units) -> std::pair<float, css_units> {
                    if(units == css_units_percentage)
                    {
                        return {v, units};
                    }
                    return {static_cast<float>(to_pixels(css_length(v, units), metrics, size)), css_units_px};
                }));
            }
            t_inherited_length = false;
            return;
        }
        if(val.units() != css_units_percentage)
        {
            val.set_value(static_cast<float>(to_pixels(val, metrics, size)), css_units_px);
        }
        t_inherited_length = false;
    }

    pixel_t document::width() const
    {
        return m_size.width;
    }

    pixel_t document::height() const
    {
        return m_size.height;
    }
} // namespace yurba::html
