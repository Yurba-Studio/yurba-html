#include <chrono>
#include "document.h"
#include "document_container.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

namespace yurba::html
{
	void document::finalize()
	{
		finalize_from_external_root(m_root, m_master_styles_text, m_user_styles_text);
	}

	// Applies the sheets to the tree for the first time, computes its styles and builds its boxes.
	struct document::first_styling
	{
			using clock = std::chrono::steady_clock;

			// per m_css entry: the selectors and keyframes its parse produced, if that's all it produced (for copies)
			struct parsed_sheet
			{
					bool shareable = false;
					css_selector::vector selectors;
					std::vector<std::pair<std::string, keyframes_rule::ptr>> keyframes;
			};

			// an entry of m_css being applied
			struct sheet_job
			{
					size_t index;
					css_text& css;
					bool record;    // a script may add the same text later
					bool cacheable; // can be copied from and kept in the cache of parsed sheets
					uint64_t text_hash;
			};

			document& doc;

			// YURBA_HTML_LAYOUTLOG: where the first styling went (a page's first layout read waits for it)
			const bool log = render_item::layout_log_on();
			clock::time_point start = log ? clock::now() : clock::time_point();
			clock::time_point attrs;
			clock::time_point ua;
			clock::time_point sheets;
			clock::time_point sorted;
			clock::time_point matched;
			clock::time_point computed;

			std::vector<parsed_sheet> parsed_sheets;
			std::unordered_map<size_t, std::shared_ptr<const std::string>> early_texts;

			explicit first_styling(document& d) : doc(d) {}

			void stamp(clock::time_point& t) const
			{
				if(log) t = clock::now();
			}

			static double ms(clock::time_point a, clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

			void parse_base_sheets(const std::string& master_styles, const std::string& user_styles);
			void add_base_sheet(css& sheet, const std::string& text, const std::string& name);
			void style_tree();
			void apply_sheets();
			void apply_sheet(size_t index);
			bool copy_cached(const sheet_job& job);
			void parse(const sheet_job& job);
			void keep_parsed(const sheet_job& job, size_t first_selector, const keyframes_map& keyframes_before, std::string cache_text,
			                 std::vector<std::pair<string_id, registered_property>> registered);
			void report() const;
			void bench(int n);
	};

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

		first_styling styling(*this);
		styling.parse_base_sheets(master_styles, user_styles);
		if(m_root) styling.style_tree();

		m_restyle_all = false;
		m_tree_dirty = false;
		m_layout_dirty = true;
	}

	void document::first_styling::parse_base_sheets(const std::string& master_styles, const std::string& user_styles)
	{
		if(master_styles != "")
		{
			doc.m_master_css.set_origin(cascade_origin_ua);
			add_base_sheet(doc.m_master_css, master_styles, "browser");
			if(doc.m_mode == quirks_mode)
			{
				static const std::string quirks("table { white-space: normal; line-height: normal; font-weight: normal; font-size: medium; "
				                                "font-variant: normal; font-style: normal; text-align: start; color: initial; }\n"
				                                // the color of <body text> goes into tables, one from a style sheet doesn't
				                                "body[text] table { color: inherit; }\n"
				                                "img[align=\"left\"] { margin-right: 3px; }\n"
				                                "img[align=\"right\"] { margin-left: 3px; }\n"
				                                "li { list-style-position: inside; }\n"
				                                "li ul, li ol, li menu, li dir { list-style-position: outside; }\n"
				                                ":is(ul, ol, menu, dir, li) li { list-style-position: outside; }\n"
				                                "input:not([type=image]), textarea { box-sizing: border-box; }\n"
				                                "form { margin-bottom: 1em; }\n");
				add_base_sheet(doc.m_master_css, quirks, "browser quirks");
			}

			doc.m_master_css.sort_selectors();
		}

		if(user_styles != "")
		{
			doc.m_user_css.set_origin(cascade_origin_user);
			add_base_sheet(doc.m_user_css, user_styles, "user");
			doc.m_user_css.sort_selectors();
		}
	}

	// as copy_cached and keep_parsed; name stands for the address in the cache of parsed sheets
	void document::first_styling::add_base_sheet(css& sheet, const std::string& text, const std::string& name)
	{
		const bool cacheable = only_rule_sheet(text) && !has_layer_rule(text);
		const uint64_t hash = cacheable ? std::hash<std::string>()(text) : 0;
		keyframes_map& tree_keyframes = doc.m_keyframes[0];

		if(cacheable)
		{
			const auto cached = find_cached_sheet(hash, text, name, "", doc.m_mode);
			css_selector::vector added;
			if(cached && css::clone_selectors(cached->selectors, doc.m_container, added))
			{
				for(const auto& sel : added)
					sel->add_media_to_doc(&doc);

				sheet.add_cloned(added);
				for(const auto& [keyframes, rule] : cached->keyframes)
					tree_keyframes[keyframes] = rule;
				return;
			}
		}

		const size_t first = sheet.selectors().size();
		const size_t fonts = doc.m_font_faces.size();
		const size_t properties = doc.m_registered_properties.size();
		const keyframes_map before = tree_keyframes;
		sheet.parse_css_stylesheet(text, "", doc.shared_from_this());
		if(!cacheable || doc.m_font_faces.size() != fonts || doc.m_registered_properties.size() != properties) return;

		const css_selector::vector parsed(sheet.selectors().begin() + (std::ptrdiff_t) first, sheet.selectors().end());
		auto entry = std::make_shared<cached_sheet>();
		if(!css::clone_selectors(parsed, nullptr, entry->selectors)) return;

		entry->hash = hash;
		entry->text = text;
		entry->baseurl = name;
		entry->mode = doc.m_mode;
		for(const auto& [keyframes, rule] : tree_keyframes)
		{
			const auto old = before.find(keyframes);
			if(old == before.end() || old->second != rule) entry->keyframes.emplace_back(keyframes, rule);
		}

		store_cached_sheet(std::move(entry));
	}

	void document::first_styling::style_tree()
	{
		doc.container()->get_media_features(doc.m_media);

		doc.m_root->set_pseudo_class(_root_, true);

		add_field_texts(&doc, doc.m_root);

		doc.m_root->parse_attributes();
		if(auto tag = dynamic_cast<html_tag*>(doc.m_root.get())) tag->save_presentational_hints();
		stamp(attrs);

		doc.m_root->apply_stylesheet(doc.m_master_css);
		if(auto tag = dynamic_cast<html_tag*>(doc.m_root.get())) tag->apply_presentational_hints();
		stamp(ua);

		apply_sheets();
		stamp(sheets);
		doc.m_styles.sort_selectors();
		doc.m_styles_parsed = true;
		stamp(sorted);

		doc.update_media_lists(doc.m_media);

		doc.m_root->apply_stylesheet(doc.m_styles);

		doc.m_root->apply_stylesheet(doc.m_user_css);
		stamp(matched);

		doc.m_root->compute_styles();
		stamp(computed);

		mark_initialized(doc.m_root);

		doc.update_counters();
		doc.rebuild_render_tree();

		if(log) report();

		// YURBA_HTML_STYLE_BENCH=<n>: restyle the whole document n more times, print the best match and compute times
		if(const char* passes = getenv("YURBA_HTML_STYLE_BENCH")) bench(atoi(passes));
	}

	void document::first_styling::apply_sheets()
	{
		parsed_sheets.resize(doc.m_css.size());
		for(const auto& [h, e] : doc.m_early_sheets)
			early_texts[e.index] = e.text;

		for(size_t index = 0; index < doc.m_css.size(); index++)
			apply_sheet(index);

		// a tree uses its own selectors or a group's: later sheets of these trees don't go to groups
		for(const auto& css : doc.m_css)
		{
			if(css.scope > 0) doc.m_direct_scopes.insert(css.scope);
		}

		doc.m_early_sheets.clear();
	}

	void document::first_styling::apply_sheet(size_t index)
	{
		auto& css = doc.m_css[index];
		if(css.copy_of >= 0 && parsed_sheets[(size_t) css.copy_of].shareable)
		{
			const auto& original = parsed_sheets[(size_t) css.copy_of];
			css_selector::vector added;
			doc.m_styles.add_copies(original.selectors, css.scope, css.sheet, added);
			for(const auto& [name, rule] : original.keyframes)
				doc.m_keyframes[css.scope][name] = rule;

			std::string().swap(css.text);
			doc.note_sheet("copied at the load", css.sheet, css.scope, added.size(), css.size, !original.keyframes.empty());
			return;
		}

		const bool record = early_texts.contains(index);
		static const bool no_sharing = getenv("YURBA_HTML_NO_SHEET_SHARING") != nullptr;

		const bool cacheable =
			css.cache_hash != 0 || (!no_sharing && css.text.size() > 256 && only_rule_sheet(css.text) && !has_layer_rule(css.text));
		const uint64_t text_hash = css.cache_hash ? css.cache_hash : cacheable ? std::hash<std::string>()(css.text) : 0;

		const sheet_job job{index, css, record, cacheable, text_hash};
		if(!cacheable || !copy_cached(job)) parse(job);
	}

	// the same sheet in an earlier document: its rules are copied; false if there is none
	bool document::first_styling::copy_cached(const sheet_job& job)
	{
		css_text& css = job.css;
		std::shared_ptr<const cached_sheet> cached;
		css_selector::vector added;
		bool copied = false;
		bool ahead = false;

		if(css.clone)
		{
			// copied while the document loaded
			cached = css.clone->cached;
			ahead = css.clone->preload;

			const auto wait_start = clock::now();
			copied = css.clone->done.get();
			if(log)
			{
				char buf[160];
				snprintf(buf, sizeof buf, "sheet copies made in %.1f ms, started %.1f ms before, waited %.1f ms",
				         ms(css.clone->started, css.clone->finished), ms(css.clone->started, wait_start), ms(wait_start, clock::now()));
				log_rebuild(buf, nullptr);
			}

			if(copied) added = std::move(css.clone->selectors);
			css.clone.reset();
		}
		else
		{
			cached = find_cached_sheet(job.text_hash, css.text, css.baseurl, css.media, doc.m_mode);
			copied = cached && css::clone_selectors(cached->selectors, doc.m_container, added);
		}

		if(!copied) return false;

		for(const auto& sel : added)
		{
			sel->m_scope = css.scope;
			sel->m_sheet = css.sheet;
			sel->add_media_to_doc(&doc);

			// copies made on a pool thread had no container yet
			if(auto decls = sel->decls()) decls->set_container(doc.m_container);
		}

		doc.m_styles.add_cloned(added);
		for(const auto& [name, rule] : cached->keyframes)
			doc.m_keyframes[css.scope][name] = rule;
		for(const auto& [name, prop] : cached->properties)
			doc.register_property(name, prop, true);

		css.rules = {};
		std::string().swap(css.text);

		doc.note_sheet(ahead ? "copied ahead from an earlier page, applied at the load" : "copied from an earlier page at the load",
		               css.sheet, css.scope, added.size(), css.size, !cached->keyframes.empty() || !cached->properties.empty());

		if(job.record)
		{
			auto& entry = parsed_sheets[job.index];
			entry.selectors = added;
			entry.keyframes = cached->keyframes;
			entry.shareable = true;

			const auto& text = *early_texts[job.index];
			// the same text: its hash is known
			doc.m_shared_sheets.emplace(job.text_hash, shared_sheet{text, css.baseurl, css.media, entry.selectors, entry.keyframes});
		}

		return true;
	}

	void document::first_styling::parse(const sheet_job& job)
	{
		css_text& css = job.css;
		const bool cacheable = job.cacheable;
		const size_t fonts = doc.m_font_faces.size();
		const size_t properties = doc.m_registered_properties.size();
		keyframes_map& tree_keyframes = doc.m_keyframes[css.scope];
		const size_t animations = tree_keyframes.size();
		const bool ahead = css.rules.valid();
		keyframes_scope kf_scope(&doc, css.scope);

		keyframes_map keyframes_before;
		if(job.record || cacheable) keyframes_before = tree_keyframes;

		std::vector<std::pair<string_id, registered_property>> registered;
		doc.m_property_record = cacheable ? &registered : nullptr;
		std::string cache_text = cacheable ? css.text : std::string();
		size_t first_selector = doc.m_styles.selectors().size();

		media_query_list_list::ptr media;
		if(css.media != "")
		{
			auto mq_list = parse_media_query_list(css.media, doc.shared_from_this());
			media = std::make_shared<media_query_list_list>();
			media->add(mq_list);
		}

		doc.m_styles.set_parsing_sheet(css.sheet);
		if(css.rules.valid())
		{
			const auto wait_start = clock::now();
			const auto& rules = css.rules.get();
			const auto applying = clock::now();
			doc.m_styles.parse_css_rules(rules, css.baseurl, doc.shared_from_this(), media);
			if(log && css.size > 65536)
			{
				char buf[160];
				snprintf(buf, sizeof buf, "sheet of %zu KB parsed ahead: waited %.1f ms, applied in %.1f ms", css.size >> 10,
				         ms(wait_start, applying), ms(applying, clock::now()));
				log_rebuild(buf, nullptr);
			}

			css.rules = {};
		}
		else
		{
			doc.m_styles.parse_css_stylesheet(css.text, css.baseurl, doc.shared_from_this(), media);
		}

		std::string().swap(css.text);
		doc.m_styles.set_parsing_sheet(0);
		doc.m_property_record = nullptr;

		for(size_t i = first_selector; i < doc.m_styles.selectors().size(); i++)
		{
			doc.m_styles.selectors()[i]->m_scope = css.scope;
			doc.m_styles.selectors()[i]->m_sheet = css.sheet;
		}

		doc.note_sheet(ahead ? "parsed ahead, applied at the load" : "parsed at the load", css.sheet, css.scope,
		               doc.m_styles.selectors().size() - first_selector, css.size,
		               doc.m_font_faces.size() != fonts || doc.m_registered_properties.size() != properties ||
		                   tree_keyframes.size() != animations);

		if(doc.m_font_faces.size() == fonts)
			keep_parsed(job, first_selector, keyframes_before, std::move(cache_text), std::move(registered));
	}

	// the rules just parsed, for the same text in a later document and in this one
	void document::first_styling::keep_parsed(const sheet_job& job, size_t first_selector, const keyframes_map& keyframes_before,
	                                          std::string cache_text, std::vector<std::pair<string_id, registered_property>> registered)
	{
		const css_text& css = job.css;
		const keyframes_map& tree_keyframes = doc.m_keyframes[css.scope];

		if(job.cacheable)
		{
			css_selector::vector parsed(doc.m_styles.selectors().begin() + (std::ptrdiff_t) first_selector, doc.m_styles.selectors().end());
			auto cached = std::make_shared<cached_sheet>();
			if(css::clone_selectors(parsed, nullptr, cached->selectors))
			{
				cached->hash = job.text_hash;
				cached->text = std::move(cache_text);
				cached->baseurl = css.baseurl;
				cached->media = css.media;
				cached->mode = doc.m_mode;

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
		if(job.record)
		{
			auto& entry = parsed_sheets[job.index];
			entry.selectors.assign(doc.m_styles.selectors().begin() + (std::ptrdiff_t) first_selector, doc.m_styles.selectors().end());
			entry.shareable = true;
			for(const auto& kf : tree_keyframes)
			{
				auto old = keyframes_before.find(kf.first);
				if(old == keyframes_before.end() || old->second != kf.second) entry.keyframes.emplace_back(kf.first, kf.second);
			}

			// a script may add the same text later
			if(entry.shareable && css.text.empty())
			{
				const auto& text = *early_texts[job.index];
				doc.m_shared_sheets.emplace(job.text_hash ? job.text_hash : std::hash<std::string>()(text),
				                            shared_sheet{text, css.baseurl, css.media, entry.selectors, entry.keyframes});
			}
		}
	}

	void document::first_styling::report() const
	{
		const auto end = clock::now();
		char buf[240];
		snprintf(buf, sizeof buf,
		         "finalize %.1f ms: attributes %.1f, UA sheet %.1f, sheets %.1f, sort %.1f, match %.1f, compute %.1f, tree %.1f "
		         "(%zu selectors)",
		         ms(start, end), ms(start, attrs), ms(attrs, ua), ms(ua, sheets), ms(sheets, sorted), ms(sorted, matched),
		         ms(matched, computed), ms(computed, end), doc.m_styles.selectors().size());
		log_rebuild(buf, nullptr);
	}

	void document::first_styling::bench(int n)
	{
		using clk = std::chrono::steady_clock;

		double best_match = 1e9;
		double best_compute = 1e9;

		for(int i = 0; i < n; i++)
		{
			auto t0 = clk::now();
			doc.m_root->reset_styles();
			doc.m_root->apply_stylesheet(doc.m_master_css);
			if(auto tag = dynamic_cast<html_tag*>(doc.m_root.get())) tag->apply_presentational_hints();
			doc.m_root->apply_stylesheet(doc.m_styles);
			doc.m_root->apply_stylesheet(doc.m_user_css);
			auto t1 = clk::now();
			doc.m_root->compute_styles();
			auto t2 = clk::now();

			best_match = std::min(best_match, std::chrono::duration<double, std::milli>(t1 - t0).count());
			best_compute = std::min(best_compute, std::chrono::duration<double, std::milli>(t2 - t1).count());
		}

		if(n > 0) fprintf(stderr, "style bench: %d passes, best match %.1f ms, compute %.1f ms\n", n, best_match, best_compute);
	}
} // namespace yurba::html
