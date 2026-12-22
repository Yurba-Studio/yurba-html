#include <chrono>
#include <mutex>
#include <thread>
#include "document.h"
#include "css_parser.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "html_tag.h"
#include "document_internal.h"

namespace yurba::html
{
	namespace
	{
		// sheets parsed ahead (preload scanner), or once for several identical <link>s; kept briefly
		struct preparsed_entry
		{
				std::shared_ptr<const std::string> text;
				std::string baseurl;
				document_mode mode;
				std::shared_future<raw_rule::vector> rules;
				std::chrono::steady_clock::time_point made;
		};

		std::mutex g_preparsed_mutex;
		std::vector<preparsed_entry> g_preparsed;

		// unclaimed parses expire after 5 s, oldest first past 32 MB of text; under g_preparsed_mutex
		void prune_preparsed()
		{
			const auto now = std::chrono::steady_clock::now();
			size_t bytes = 0;

			for(size_t i = g_preparsed.size(); i-- > 0;)
			{
				bytes += g_preparsed[i].text->size();
				if(now - g_preparsed[i].made > std::chrono::seconds(5) || bytes > (32u << 20))
					g_preparsed.erase(g_preparsed.begin() + (std::ptrdiff_t) i);
			}
		}

		// Where a sheet can be cut into about `parts` pieces that parse to the same rules as the whole: right after a
		// '}' that closes a top-level rule's block. Comments, strings, escapes and unquoted url() are skipped; a closer
		// that doesn't match the innermost open block is an ordinary token, as in the parser (":is(a{b}) {}" has a
		// block inside the parentheses), and so is a '}' at the top level.
		std::vector<size_t> sheet_cuts(const std::string& text, size_t parts)
		{
			std::vector<size_t> cuts;
			if(parts < 2) return cuts;

			const size_t step = text.size() / parts;
			size_t next = step;
			std::string open; // the blocks open at the scan position

			for(size_t i = 0; i < text.size(); i++)
			{
				const char c = text[i];
				switch(c)
				{
				case '\\':
					i++;
					break;

				case '/':
					if(i + 1 < text.size() && text[i + 1] == '*')
					{
						size_t end = text.find("*/", i + 2);
						if(end == std::string::npos) return cuts;

						i = end + 1;
					}

					break;

				case '"':
				case '\'':
					// to the quote, or to a newline (a bad string)
					for(i++; i < text.size() && text[i] != c && text[i] != '\n'; i++)
					{
						if(text[i] == '\\') i++;
					}

					break;

				case '(':
					// an unquoted url() may hold braces
					if(i >= 3 && (text[i - 3] | 0x20) == 'u' && (text[i - 2] | 0x20) == 'r' && (text[i - 1] | 0x20) == 'l')
					{
						size_t j = i + 1;
						while(j < text.size() &&
						      (text[j] == ' ' || text[j] == '\t' || text[j] == '\n' || text[j] == '\r' || text[j] == '\f'))
							j++;

						if(j < text.size() && text[j] != '"' && text[j] != '\'')
						{
							for(; j < text.size() && text[j] != ')'; j++)
							{
								if(text[j] == '\\') j++;
							}

							i = j;
							break;
						}
					}

					open.push_back('(');
					break;

				case '[':
				case '{':
					open.push_back(c);
					break;

				case ')':
				case ']':
				case '}':
					if(!open.empty() && open.back() == (c == ')' ? '(' : c == ']' ? '[' : '{'))
					{
						open.pop_back();
						if(c == '}' && open.empty() && i + 1 >= next && i + 1 < text.size())
						{
							cuts.push_back(i + 1);
							if(cuts.size() + 1 >= parts) return cuts;

							next = i + 1 + step;
						}
					}

					break;
				}
			}

			return cuts;
		}

		// A sheet's raw rules with their selectors parsed; a big sheet in pieces on several threads (YouTube's 3.2 MB
		// one took 75 ms on one, the first layout after the browser's start waited ~40 ms of it).
		raw_rule::vector parse_raw_rules(const std::string& text, const std::string& baseurl, document_mode mode, unsigned tag)
		{
			constexpr size_t piece = 512u << 10;
			const size_t cores = std::max(1u, std::thread::hardware_concurrency());
			const size_t parts = std::min<size_t>({text.size() / piece + 1, 4, cores > 2 ? cores - 1 : 1});
			const auto cuts = sheet_cuts(text, parts);

			auto parse = [&baseurl, mode](const std::string& part)
			{
				raw_rule::vector rules;
				{
					scratch_scope scratch;
					rules = css_parser::parse_stylesheet(part, true);
				}

				css::preparse_rules(rules, baseurl, mode);
				return rules;
			};

			if(cuts.empty()) return parse(text);

			std::vector<std::future<raw_rule::vector>> rest;
			for(size_t i = 0; i < cuts.size(); i++)
			{
				const size_t end = i + 1 < cuts.size() ? cuts[i + 1] : text.size();
				rest.push_back(std::async(std::launch::async,
				                          [&parse, &text, from = cuts[i], end, tag]()
				                          {
											  struct untag
											  {
													  ~untag() { set_thread_tag(0); }
											  } after_done; // destroyed after worker_done

											  set_thread_tag(tag);
											  worker_done done;

											  return parse(text.substr(from, end - from));
										  }));
			}

			raw_rule::vector rules = parse(text.substr(0, cuts[0]));
			for(auto& f : rest)
			{
				raw_rule::vector more = f.get();
				rules.insert(rules.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
			}

			return rules;
		}

		std::shared_future<raw_rule::vector> start_preparse(std::shared_ptr<const std::string> text, std::string baseurl,
		                                                    document_mode mode, unsigned tag)
		{
			return std::async(std::launch::async,
			                  [text = std::move(text), baseurl = std::move(baseurl), mode, tag]()
			                  {
								  struct untag
								  {
										  ~untag() { set_thread_tag(0); }
								  } after_done; // destroyed after worker_done

								  // allocate under the starting thread's tag, so the memory is charged to the tab
								  set_thread_tag(tag);
								  worker_done done;

								  return parse_raw_rules(*text, baseurl, mode, tag);
							  })
			    .share();
		}
	} // namespace

	// Takes the preparse for this text, or with start begins a new one. Each parse serves one sheet only:
	// parse_style_rule moves the selectors and declarations out of the rules.
	std::shared_future<raw_rule::vector> document::preparsed_sheet(std::string text, const std::string& baseurl, document_mode mode,
	                                                               bool start)
	{
		{
			std::lock_guard<std::mutex> guard(g_preparsed_mutex);
			prune_preparsed();

			for(auto it = g_preparsed.begin(); it != g_preparsed.end(); ++it)
			{
				if(it->mode == mode && it->text->size() == text.size() && it->baseurl == baseurl && *it->text == text)
				{
					auto rules = it->rules;
					g_preparsed.erase(it);
					return rules;
				}
			}
		}

		if(!start) return {};

		return start_preparse(std::make_shared<const std::string>(std::move(text)), baseurl, mode, thread_tag());
	}

	void document::trim_preparsed()
	{
		{
			std::lock_guard<std::mutex> g(g_preparsed_mutex);
			prune_preparsed();
		}

		std::vector<preclone_entry> gone;
		std::lock_guard<std::mutex> g(g_preclone_mutex);
		prune_preclones(gone);
	}

	void document::preparse_stylesheet(std::string text, const std::string& baseurl, document_mode mode, unsigned tag)
	{
		if(text.size() <= 4096) return;

		// parsed by an earlier document: copies of its rules instead of a parse
		if(only_rule_sheet(text) && !has_layer_rule(text))
		{
			if(auto cached = find_cached_sheet(std::hash<std::string>()(text), text, baseurl, "", mode))
			{
				auto clone = start_clone(std::move(cached), tag);
				clone->preload = true;

				std::vector<preclone_entry> gone;
				std::lock_guard<std::mutex> guard(g_preclone_mutex);
				prune_preclones(gone);
				g_preclones.push_back({std::move(clone), std::chrono::steady_clock::now()});
				return;
			}
		}

		auto shared = std::make_shared<const std::string>(std::move(text));
		auto rules = start_preparse(shared, baseurl, mode, tag);

		std::lock_guard<std::mutex> guard(g_preparsed_mutex);
		prune_preparsed();
		g_preparsed.push_back({std::move(shared), baseurl, mode, std::move(rules), std::chrono::steady_clock::now()});
	}
} // namespace yurba::html
