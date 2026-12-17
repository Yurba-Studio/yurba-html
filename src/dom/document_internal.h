// Helpers the document*.cpp files share: the parsed sheet cache, render tree rebuild logs, restyle statistics.
// Included after document.cpp's own includes.
#pragma once

namespace yurba::html
{
    namespace document_detail
    {
        inline std::atomic<void (*)()> g_worker_done{nullptr};

        struct worker_done
        {
            ~worker_done()
            {
                if(auto hook = g_worker_done.load()) hook();
            }
        };

        inline void mark_initialized(const element::ptr& el)
        {
            el->set_initialized(true);
            for(const auto& child : el->children())
            {
                mark_initialized(child);
            }
        }

        inline void add_field_texts(document* doc, const element::ptr& el)
        {
            if(keeps_style(el.get())) return;
            // its children are fallback content, never shown
            if(el->tag() == _progress_ || el->tag() == _meter_)
            {
                if(auto meter = dynamic_cast<el_meter*>(el.get())) meter->ensure_parts();
                return;
            }
            if(dynamic_cast<el_control*>(el.get()))
            {
                bool has_internal = false;
                for(const auto& child : el->children())
                {
                    if(child->tag() == __tag_field_text_) has_internal = true;
                }
                if(!has_internal) doc->add_field_text(el);
                return;
            }
            for(const auto& child : el->children())
            {
                add_field_texts(doc, child);
            }
        }

        // only these at-rules: the parse adds nothing but selectors (keyframes, layers, registered properties, which are
        // the document's), so an identical sheet can get copies (css::add_copies)
        inline bool only_rule_sheet(const std::string& text)
        {
            for(size_t at = text.find_first_of("@\"'/"); at != std::string::npos; at = text.find_first_of("@\"'/", at + 1))
            {
                // an @ in a string or a comment is text ([data-email$="@example.com"])
                if(text[at] == '"' || text[at] == '\'')
                {
                    const char quote = text[at];
                    size_t     end   = at + 1;
                    while(end < text.size() && text[end] != quote && text[end] != '\n')
                    {
                        if(text[end] == '\\') end++;
                        end++;
                    }
                    at = end;
                    continue;
                }
                if(text[at] == '/')
                {
                    if(at + 1 < text.size() && text[at + 1] == '*')
                    {
                        size_t end = text.find("*/", at + 2);
                        if(end == std::string::npos) break;
                        at = end + 1;
                    }
                    continue;
                }
                // an escaped @ is part of a selector (Tailwind's .\@lg\:flex); an at-keyword starts with a letter
                if(at > 0 && text[at - 1] == '\\') continue;
                if(at + 1 >= text.size() || !(isalpha((unsigned char) text[at + 1]) || text[at + 1] == '-')) continue;
                // repeated layers are the same layer (numbered by name in order of first declaration); @starting-style
                // only holds rules, and it and @namespace are dropped here for now (Google's sheets have a stray
                // @namespace in the middle, which is invalid anyway)
                static const char* const allowed[] = {"media", "supports", "container", "keyframes", "-webkit-keyframes", "layer",
                                                      "starting-style", "namespace", "charset", "property"};
                bool ok = false;
                for(const char* a : allowed)
                {
                    if(text.compare(at + 1, strlen(a), a) == 0) ok = true;
                }
                if(!ok) return false;
            }
            return true;
        }

        // layers are declared per sheet (css::m_layers): a grouped copy would lose them with the first tree's sheet
        inline bool has_layer_rule(const std::string& text)
        {
            for(size_t at = text.find('@'); at != std::string::npos; at = text.find('@', at + 1))
            {
                if(text.size() - at > 6 && (text[at + 1] | 0x20) == 'l' && (text[at + 2] | 0x20) == 'a' && (text[at + 3] | 0x20) == 'y' &&
                   (text[at + 4] | 0x20) == 'e' && (text[at + 5] | 0x20) == 'r')
                    return true;
            }
            return false;
        }

        // Sheets of earlier documents (a reload, the next page of a site): the same text gets copies of the parsed rules
        // instead of a parse (Chrome keeps parsed sheets by text too). Google's sign-in adds a 500 KB sheet from a script on
        // every load; YouTube links a 3.2 MB one, whose parse took 40 ms of its first layout. Each page load runs on a thread of its own, so the cache is the process's: what a
        // document can change is copied for it (css::clone_selectors: top selectors, rule infos, media lists, rule texts,
        // declarations bound to its container); the compounds and keyframes are shared and only read.
        struct cached_sheet
        {
            uint64_t             hash = 0;
            std::string          text;
            std::string          baseurl;
            std::string          media;
            document_mode        mode = no_quirks_mode;
            css_selector::vector selectors;
            std::vector<std::pair<std::string, keyframes_rule::ptr>> keyframes;
            std::vector<std::pair<string_id, registered_property>>   properties; // its @property rules
        };
        struct sheet_cache
        {
            std::mutex lock;
            // most recently used last
            std::vector<std::shared_ptr<const cached_sheet>> entries;
            size_t                                           bytes = 0;
        };
        inline sheet_cache&     the_sheet_cache()
        {
            static sheet_cache* cache = new sheet_cache; // outlives the threads that still finish at exit
            return *cache;
        }
        constexpr size_t sheet_cache_limit = 8u << 20; // of text

        inline std::shared_ptr<const cached_sheet> find_cached_sheet(uint64_t hash, const std::string& text, const std::string& baseurl,
                                                              const std::string& media, document_mode mode)
        {
            auto&                       c = the_sheet_cache();
            std::lock_guard<std::mutex> guard(c.lock);
            for(size_t i = 0; i < c.entries.size(); i++)
            {
                const auto& e = *c.entries[i];
                if(e.hash == hash && e.mode == mode && e.text == text && e.baseurl == baseurl && e.media == media)
                {
                    auto found = c.entries[i];
                    c.entries.erase(c.entries.begin() + (std::ptrdiff_t) i);
                    c.entries.push_back(found);
                    return found;
                }
            }
            return nullptr;
        }

        inline void store_cached_sheet(std::shared_ptr<const cached_sheet> entry)
        {
            if(entry->text.size() > sheet_cache_limit / 2) return;
            auto&                       c = the_sheet_cache();
            std::lock_guard<std::mutex> guard(c.lock);
            for(const auto& e : c.entries)
            {
                if(e->hash == entry->hash && e->mode == entry->mode && e->text == entry->text && e->baseurl == entry->baseurl &&
                   e->media == entry->media)
                    return;
            }
            c.bytes += entry->text.size();
            c.entries.push_back(std::move(entry));
            while(c.bytes > sheet_cache_limit && c.entries.size() > 1)
            {
                c.bytes -= c.entries.front()->text.size();
                c.entries.erase(c.entries.begin());
            }
        }
    } // namespace document_detail
    using namespace document_detail;

    // A cached sheet copied for a document on a pool thread: the copies take as long as the first styling's matching
    // (YouTube's 3.2 MB sheet: 23 thousand selectors, 28 ms), and the parser scripts run meanwhile.
    struct sheet_clone
    {
        std::shared_ptr<const cached_sheet> cached;
        css_selector::vector                selectors;
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now(), finished;
        bool                                preload = false; // started by preparse_stylesheet
        // true when the copies are in selectors; declared last, so its wait comes before the rest is destroyed
        std::future<bool>                   done;
    };

    namespace document_detail
    {
        // the declarations are bound to the document's container when it takes the copies
        inline std::shared_ptr<sheet_clone> start_clone(std::shared_ptr<const cached_sheet> cached, unsigned tag)
        {
            auto clone    = std::make_shared<sheet_clone>();
            clone->cached = std::move(cached);
            clone->done   = std::async(std::launch::async, [c = clone.get(), tag]() {
                struct untag
                {
                    ~untag() { set_thread_tag(0); }
                } after_done; // destroyed after worker_done
                // allocate under the starting thread's tag, so the memory is charged to the tab
                set_thread_tag(tag);
                worker_done done;
                bool ok     = css::clone_selectors(c->cached->selectors, nullptr, c->selectors);
                c->finished = std::chrono::steady_clock::now();
                return ok;
            });
            return clone;
        }

        // copies the preload scanner started, for the first add_stylesheet with the same text; kept briefly
        struct preclone_entry
        {
            std::shared_ptr<sheet_clone>          clone;
            std::chrono::steady_clock::time_point made;
        };
        inline std::mutex                  g_preclone_mutex;
        inline std::vector<preclone_entry> g_preclones;

        // unclaimed copies expire after 5 s; moved to gone, whose destruction waits for unfinished ones (outside the lock)
        inline void prune_preclones(std::vector<preclone_entry>& gone)
        {
            const auto now = std::chrono::steady_clock::now();
            for(size_t i = g_preclones.size(); i-- > 0;)
            {
                if(now - g_preclones[i].made <= std::chrono::seconds(5)) continue;
                gone.push_back(std::move(g_preclones[i]));
                g_preclones.erase(g_preclones.begin() + (std::ptrdiff_t) i);
            }
        }

        inline std::shared_ptr<sheet_clone> claim_preclone(const std::string& text, const std::string& baseurl, const std::string& media,
                                                    document_mode mode)
        {
            std::vector<preclone_entry> gone;
            std::lock_guard<std::mutex> guard(g_preclone_mutex);
            prune_preclones(gone);
            for(auto it = g_preclones.begin(); it != g_preclones.end(); ++it)
            {
                const cached_sheet& c = *it->clone->cached;
                if(c.mode == mode && c.text.size() == text.size() && c.baseurl == baseurl && c.media == media && c.text == text)
                {
                    auto clone = std::move(it->clone);
                    g_preclones.erase(it);
                    return clone;
                }
            }
            return nullptr;
        }

        // YURBA_HTML_LAYOUTLOG logs render tree rebuilds
        inline const char* g_last_restyle = nullptr;
        inline void log_rebuild(const char* why, const element::ptr& el)
        {
            if(!render_item::layout_log_on()) return;
            static FILE* f = [] { return fopen(getenv("YURBA_HTML_LAYOUTLOG"), "a"); }();
            if(!f) return;
            std::string what = el ? std::string(_s(el->tag())) : std::string("-");
            if(el)
            {
                if(const char* id = el->get_attr("id")) what += std::string("#") + id;
                if(const char* cls = el->get_attr("class")) what += std::string(".") + cls;
            }
            fprintf(f, "REBUILD %s %s\n", why, what.c_str());
            fflush(f);
        }

        // depth -1: whole subtree; 1: el and its pseudo-elements
        inline void collect_display(const element::ptr& el, std::vector<intptr_t>& out,
                                    std::vector<element*>* els = nullptr, int depth = -1)
        {
            out.push_back(el->css().get_display());
            if(els) els->push_back(el.get());
            if(el->is_replaced() || depth == 0) return;
            if(depth == 1 && !el->may_have_pseudo_children()) return;
            for(const auto& child : el->children())
            {
                bool pseudo = child->tag() == __tag_before_ || child->tag() == __tag_after_;
                if(depth == 1 && !pseudo) continue;
                out.push_back(pseudo ? -1 : 0);
                if(els) els->push_back(nullptr);
                collect_display(child, out, els, depth == 1 ? 0 : -1);
            }
        }

        // a stale pseudo-element left in the render tree has no parent and paints like the root
        inline void collect_pseudo(const element::ptr& el, std::vector<std::shared_ptr<const element>>& out, bool deep)
        {
            if(!deep && !el->may_have_pseudo_children()) return;
            for(const auto& child : el->children())
            {
                if(child->tag() == __tag_before_ || child->tag() == __tag_after_)
                {
                    // held: the restyle would free it while still in use
                    out.push_back(child);
                    for(const auto& content : child->children()) out.push_back(content);
                } else if(deep)
                {
                    collect_pseudo(child, out, true);
                }
            }
        }

        // YURBA_HTML_RESTYLE_STATS=<file>: elements styled per source, to find double work
        inline thread_local const char* t_style_source = "direct";
        struct style_source_scope
        {
            const char* saved;
            explicit style_source_scope(const char* s) : saved(t_style_source) { t_style_source = s; }
            ~style_source_scope() { t_style_source = saved; }
        };
        inline size_t subtree_size(const element::ptr& e)
        {
            size_t n = 1;
            for(const auto& c : e->children()) n += subtree_size(c);
            return n;
        }
        struct stats_table
        {
            const char*                                          path = getenv("YURBA_HTML_RESTYLE_STATS");
            std::map<std::string, std::pair<uint64_t, uint64_t>> rows;
            std::unordered_set<const void*>                      computed; // distinct elements passed to compute_styles
            std::unordered_map<const void*, std::map<std::string, int>> per; // compute_styles per element and source
            std::unordered_map<const void*, std::string>                names;
            uint64_t                                             total = 0, written = 0;
            uint64_t                                             computes = 0; // compute_styles calls
            void write()
            {
                if(FILE* f = fopen(path, "w"))
                {
                    for(const auto& [k, v] : rows) fprintf(f, "%-32s calls %8llu elements %10llu\n", k.c_str(), (unsigned long long) v.first, (unsigned long long) v.second);
                    fprintf(f, "%-32s %8llu\n", "distinct computed", (unsigned long long) computed.size());
                    // compute counts per source
                    std::map<std::string, std::map<int, int>> hist;
                    for(const auto& [el, srcs] : per)
                        for(const auto& [src, n] : srcs) hist[src][std::min(n, 10)]++;
                    // elements computed most often on insert
                    std::vector<std::pair<int, const void*>> top;
                    for(const auto& [el, srcs] : per)
                    {
                        auto it = srcs.find("insert");
                        if(it != srcs.end() && it->second >= 5) top.emplace_back(it->second, el);
                    }
                    std::sort(top.rbegin(), top.rend());
                    for(size_t i = 0; i < top.size() && i < 12; i++) fprintf(f, "insert x%d %s\n", top[i].first, names[top[i].second].c_str());
                    for(const auto& [src, h] : hist)
                    {
                        fprintf(f, "times %-26s", src.c_str());
                        for(const auto& [n, count] : h) fprintf(f, " %dx:%d", n, count);
                        fprintf(f, "\n");
                    }
                    fclose(f);
                }
            }
            void add(const std::string& key, size_t n)
            {
                auto& row = rows[key];
                row.first++;
                row.second += n;
                total += n;
                if(total - written >= 2000)
                {
                    written = total;
                    write();
                }
            }
            ~stats_table()
            {
                if(path) write();
            }
        };
        inline stats_table* stats()
        {
            static const bool on = getenv("YURBA_HTML_RESTYLE_STATS") != nullptr;
            if(!on) return nullptr;
            static stats_table t;
            return &t;
        }
        inline void note_styled(const char* kind, const element::ptr& el, bool whole)
        {
            auto* t = stats();
            if(!t) return;
            t->add(std::string(kind) + ":" + t_style_source, whole ? subtree_size(el) : 1);
        }

        inline el_control* as_control(const element::ptr& el)
        {
            return dynamic_cast<el_control*>(el.get());
        }

        // the redraw box triggers the layout that moves the thumb
        inline void redraw_slider(const element::ptr& el, const std::function<void(const position&)>& redraw_box)
        {
            el->run_on_renderers([&](const std::shared_ptr<render_item>& ri) {
                ri->get_rendering_boxes(redraw_box);
                return true;
            });
        }

        // pushed to m_new_selectors when trees change groups, so the usual checks see a pending restyle
        inline const css_selector::ptr& regroup_marker()
        {
            static const css_selector::ptr marker = std::make_shared<css_selector>();
            return marker;
        }
    } // namespace document_detail
} // namespace yurba::html
