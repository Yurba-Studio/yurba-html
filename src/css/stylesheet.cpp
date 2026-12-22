#include "html.h"
#include "stylesheet.h"
#include "css_parser.h"
#include "document.h"
#include "document_container.h"
#include "css_animation.h"
#include <unordered_set>
#include <utility>

namespace yurba::html
{
	template<class Input>
	void css::parse_css_stylesheet(const Input& input, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                               const media_query_list_list::ptr& media, bool top_level)
	{
		// raw rules are freed at the end: scratch heap, away from the rules and selectors made from them
		raw_rule::vector rules;
		{
			scratch_scope scratch;
			rules = css_parser::parse_stylesheet(input, top_level);
		}

		parse_css_rules(rules, baseurl, doc, media, top_level);
	}

	// @import chain being parsed and sheets already imported by the current top-level sheet
	namespace
	{
		struct import_state
		{
				std::vector<std::string> chain;
				std::unordered_set<std::string> done;
		};
	} // namespace

	static thread_local import_state t_imports;
	static const size_t max_import_depth = 16;

	// the tokens of the rule's block, which is used up
	static css_token_vector take_block_tokens(raw_rule& rule)
	{
		css_token_vector tokens = std::move(rule.block.value);
		return tokens;
	}

	void css::preparse_rules(raw_rule::vector& rules, const std::string& baseurl, document_mode mode, int depth)
	{
		for(auto& rule : rules)
		{
			if(rule->type == raw_rule::qualified)
			{
				auto pre = std::make_shared<raw_rule::preparsed_style>();
				pre->selectors = parse_selector_list(rule->prelude, strict_mode, mode);
				pre->mode = mode;
				if(!pre->selectors.empty())
				{
					raw_rule::vector nested;
					pre->source = style::split_packed(std::move(rule->block.value), &nested);
					pre->split = true;
					if(!nested.empty()) rule->nested = std::make_shared<raw_rule::vector>(std::move(nested));
				}

				rule->pre_style = std::move(pre);
				continue;
			}

			if(depth >= 32 || rule->block.type != CURLY_BLOCK) continue;

			std::string name = lowcase(rule->name);
			if(name == "media" || name == "supports" || name == "container" || name == "layer")
			{
				// raw rules are freed once the sheet is added: scratch heap, as at the top level (start_preparse)
				std::shared_ptr<raw_rule::vector> block;
				{
					scratch_scope scratch;
					block = std::make_shared<raw_rule::vector>(css_parser::parse_stylesheet(take_block_tokens(*rule), false));
				}

				preparse_rules(*block, baseurl, mode, depth + 1);
				rule->pre_block = std::move(block);
			}
		}
	}

	// pre_block was parsed on the style sheet's thread
	void css::parse_block_rules(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                            const media_query_list_list::ptr& media)
	{
		if(rule->pre_block)
		{
			parse_css_rules(*rule->pre_block, baseurl, doc, media, false);
			return;
		}

		// as parse_style_rule takes a style rule's block, this takes the block of the rules
		raw_rule::vector rules;
		{
			scratch_scope scratch;
			rules = css_parser::parse_stylesheet(take_block_tokens(*rule), false);
		}

		parse_css_rules(rules, baseurl, doc, media, false);
	}

	// enclosing @media is ignored
	static void add_keyframes_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc)
	{
		if(rule->block.type != CURLY_BLOCK || !doc) return;

		css_token_vector prelude = rule->prelude;
		remove_whitespace(prelude);
		if(prelude.size() == 1 && (prelude[0].type == IDENT || prelude[0].type == STRING))
		{
			std::string name = prelude[0].type == STRING ? prelude[0].str() : prelude[0].name();
			auto kf = parse_keyframes(rule->block.value, baseurl, doc->container());
			if(kf) doc->add_keyframes(name, kf);
		}
	}

	static void add_property_rule(const raw_rule::ptr& rule, const std::shared_ptr<document>& doc)
	{
		if(rule->block.type != CURLY_BLOCK || !doc) return;

		css_token_vector prelude = rule->prelude;
		remove_whitespace(prelude);
		registered_property prop;

		if(prelude.size() == 1 && prelude[0].type == IDENT && prelude[0].name().starts_with("--") &&
		   parse_property_rule(rule->block.value, prop, doc->container()))
		{
			doc->register_property(_id(prelude[0].name()), prop, true);
		}
	}

	void css::parse_css_rules(const raw_rule::vector& rules, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                          const media_query_list_list::ptr& media, bool top_level)
	{
		// a new top-level sheet, not an import
		if(top_level && t_imports.chain.empty() && !t_imports.done.empty())
		{
			t_imports.done.clear();
		}

		if(doc && media)
		{
			doc->add_media_list(media);
		}

		bool import_allowed = top_level;

		for(const auto& rule : rules)
		{
			if(rule->type == raw_rule::qualified)
			{
				if(!m_scope_root.empty() && !rule->pre_style)
				{
					std::string sel = scoped_selectors(rule->prelude);
					auto parsed = css_parser::parse_stylesheet(sel + " {}", false);
					if(sel.empty() || parsed.empty() || parsed[0]->type != raw_rule::qualified) continue;

					auto scoped = std::make_shared<raw_rule>(raw_rule::qualified);
					scoped->prelude = std::move(parsed[0]->prelude);
					scoped->block = rule->block;

					parse_style_rule(scoped, baseurl, doc, media);
					import_allowed = false;
					continue;
				}

				if(parse_style_rule(rule, baseurl, doc, media))
				{
					import_allowed = false;
				}

				continue;
			}

			std::string at_name = lowcase(rule->name);
			if(at_name == "scope")
			{
				import_allowed = false;
				if(rule->block.type == CURLY_BLOCK) parse_scope_rule(rule, baseurl, doc, media);
				continue;
			}

			if(at_name == "-webkit-keyframes" || at_name == "-moz-keyframes" || at_name == "-o-keyframes")
			{
				at_name = "keyframes";
			}

			if(at_name == "property")
			{
				add_property_rule(rule, doc);
				import_allowed = false;
				continue;
			}

			switch(_id(at_name))
			{
			case _charset_:
				break;

			case _import_:
				if(import_allowed)
				{
					parse_import_rule(rule, baseurl, doc, media);
				}
				else
				{
					css_parse_error("incorrect placement of @import rule");
				}

				break;

			case _media_:
				if(rule->block.type == CURLY_BLOCK)
				{
					parse_media_rule(rule, baseurl, doc, media);
					import_allowed = false;
				}

				break;

			case _supports_:
				if(rule->block.type == CURLY_BLOCK)
				{
					parse_supports_rule(rule, baseurl, doc, media);
					import_allowed = false;
				}

				break;

			case _container_:
				if(rule->block.type == CURLY_BLOCK && parse_container_rule(rule, baseurl, doc, media)) import_allowed = false;
				break;

			case _layer_:
				parse_layer_rule(rule, baseurl, doc, media);
				// a layer statement doesn't block a later @import
				if(rule->block.type == CURLY_BLOCK) import_allowed = false;
				break;

			// enclosing @media is ignored; the font loads only when used
			case _font_face_:
				if(rule->block.type == CURLY_BLOCK && doc)
				{
					parse_font_face_rule(rule, baseurl, doc);
				}

				import_allowed = false;
				break;

			// enclosing @media is ignored
			case _keyframes_:
				add_keyframes_rule(rule, baseurl, doc);
				import_allowed = false;
				break;

			default:
				css_parse_error("unrecognized rule @" + rule->name);
			}
		}
	}

	template void css::parse_css_stylesheet<std::string>(const std::string&, const std::string&, const std::shared_ptr<document>&,
	                                                     const media_query_list_list::ptr&, bool);
	template void css::parse_css_stylesheet<css_token_vector>(const css_token_vector&, const std::string&, const std::shared_ptr<document>&,
	                                                          const media_query_list_list::ptr&, bool);
	template void css::parse_css_stylesheet<css_token_children>(const css_token_children&, const std::string&,
	                                                            const std::shared_ptr<document>&, const media_query_list_list::ptr&, bool);

	// TODO: layer and supports() in @import
	void css::parse_import_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                            const media_query_list_list::ptr& media)
	{
		auto tokens = rule->prelude;
		int index = 0;
		skip_whitespace(tokens, index);
		auto tok = at(tokens, index);
		std::string url;

		auto parse_string = [](const css_token& tok, std::string& str)
		{
			if(tok.type != STRING)
			{
				return false;
			}

			str = tok.str();
			return true;
		};

		bool ok = parse_url(tok, url) || parse_string(tok, url);
		if(!ok)
		{
			css_parse_error("invalid @import rule");
			return;
		}

		if(t_imports.chain.size() >= max_import_depth)
		{
			css_parse_error("@import nested too deep");
			return;
		}

		document_container* container = doc->container();

		std::string css_text;
		std::string css_baseurl = baseurl;
		container->import_css(css_text, url, css_baseurl);
		decode_stylesheet(css_text);

		if(css_text.empty())
		{
			return;
		}

		// keyed by final URL; a self-import gets the importer's URL
		const std::string& key = css_baseurl.empty() ? url : css_baseurl;
		if(key == baseurl || std::ranges::contains(t_imports.chain, key))
		{
			css_parse_error("@import cycle: " + key);
			return;
		}

		if(!t_imports.done.insert(key).second)
		{
			return;
		}

		auto new_media = media;

		tokens = slice(tokens, index + 1);
		auto mq_list = parse_media_query_list(tokens, doc);
		if(!mq_list.empty())
		{
			new_media = std::make_shared<media_query_list_list>(media ? *media : media_query_list_list());
			new_media->add(mq_list);
		}

		struct chain_guard
		{
				chain_guard(const std::string& url) { t_imports.chain.push_back(url); }

				~chain_guard() { t_imports.chain.pop_back(); }
		} guard(key);

		parse_css_stylesheet(css_text, css_baseurl, doc, new_media, true);
	}

	int css::declare_layer(const std::string& name)
	{
		// outer layers first: a, then a.b
		for(size_t dot = name.find('.');; dot = name.find('.', dot + 1))
		{
			auto& info = m_layers[name.substr(0, dot)];
			if(!info.id) info.id = ++m_layer_keys;
			info.decl.try_emplace(m_parsing_sheet, ++m_layer_seq);

			if(dot == std::string::npos) return info.id;
		}
	}

	int css::layer_order(const std::string& name) const
	{
		auto it = m_layers.find(name);
		return it == m_layers.end() ? 0 : it->second.order();
	}

	int css::layer_id(const std::string& name) const
	{
		auto it = m_layers.find(name);
		return it == m_layers.end() ? 0 : it->second.id;
	}

	// a layer ranks after its sublayers; rank 0 is reserved for presentational hints
	void css::rank_layers()
	{
		std::vector<std::pair<std::vector<std::string>, int>> list;
		for(const auto& [name, info] : m_layers)
		{
			std::vector<std::string> parts;
			size_t start = 0;
			for(size_t dot = name.find('.'); dot != std::string::npos; dot = name.find('.', start))
			{
				parts.push_back(name.substr(start, dot - start));
				start = dot + 1;
			}

			parts.push_back(name.substr(start));
			list.emplace_back(std::move(parts), info.id);
		}

		auto prefix_order = [this](const std::vector<std::string>& parts, size_t count)
		{
			std::string name;
			for(size_t i = 0; i < count; i++)
			{
				if(i) name += '.';
				name += parts[i];
			}

			return layer_order(name);
		};

		std::sort(list.begin(), list.end(),
		          [&](const auto& a, const auto& b)
		          {
					  const auto& x = a.first;
					  const auto& y = b.first;
					  for(size_t i = 0;; i++)
					  {
						  if(i == x.size() || i == y.size()) return x.size() > y.size();
						  if(x[i] != y[i]) return prefix_order(x, i + 1) < prefix_order(y, i + 1);
					  }
				  });

		std::map<int, int> rank;
		for(size_t i = 0; i < list.size(); i++)
			rank[list[i].second] = static_cast<int>(i) + 1;

		for(const auto& [id, r] : m_layer_rank)
		{
			auto it = rank.find(id);
			if(it != rank.end() && it->second != r) m_layers_changed = true;
		}

		m_layer_rank = std::move(rank);

		for(const auto& sel : m_selectors)
		{
			if(!sel->decls()) continue;

			int layer = cascade_unlayered;
			if(sel->m_layer)
			{
				auto it = m_layer_rank.find(sel->m_layer);
				if(it != m_layer_rank.end()) layer = it->second;
			}

			int order = cascade_order(m_origin, layer);
			if(sel->decls()->rank() != order) sel->decls()->restamp(order);
		}
	}

	std::string css::qualify_layer(const std::string& name) const
	{
		return m_layer.empty() ? name : m_layer + "." + name;
	}

	int css::current_layer_index() const
	{
		if(m_layer.empty()) return cascade_unlayered;

		// the id until rank_layers runs after parsing
		int id = layer_id(m_layer);

		auto it = m_layer_rank.find(id);
		return it != m_layer_rank.end() ? it->second : id;
	}

	bool css::parse_style_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                           const media_query_list_list::ptr& media)
	{
		const auto& pre = rule->pre_style;
		auto list =
			pre && pre->mode == doc->mode() ? std::move(pre->selectors) : parse_selector_list(rule->prelude, strict_mode, doc->mode());
		if(list.empty())
		{
			// outside nesting, & means :root
			std::string text = get_repr(rule->prelude);
			if(text.contains('&'))
			{
				std::string scoped;
				for(char c : text)
				{
					if(c == '&')
						scoped += ":root";
					else
						scoped += c;
				}

				auto parsed = css_parser::parse_stylesheet(scoped + " {}", false);
				if(!parsed.empty() && parsed[0]->type == raw_rule::qualified)
				{
					list = parse_selector_list(parsed[0]->prelude, strict_mode, doc->mode());
					if(!list.empty()) rule->prelude = std::move(parsed[0]->prelude);
				}
			}
		}

		if(list.empty())
		{
			css_parse_error("invalid selector");
			return false;
		}

		int rank = cascade_order(m_origin, current_layer_index());

		auto info = std::make_shared<css_rule_info>();
		rule_source* source = &info->source;
		source->url_text = shared_text(m_url_shared, baseurl);
		if(!m_media_text.empty()) source->media_text = shared_text(m_media_shared, m_media_text);
		source->origin = m_origin;

		std::string decls;
		if(pre && pre->split)
		{
			decls = std::move(pre->source);
		}
		else
		{
			raw_rule::vector nested;
			decls = style::split_packed(std::move(rule->block.value), &nested);
			if(!nested.empty()) rule->nested = std::make_shared<raw_rule::vector>(std::move(nested));
		}

		{
			std::string selector = get_repr(rule->prelude);
			trim(selector);

			source->packed.reserve(selector.size() + 1 + decls.size());
			source->packed += selector;
			source->packed += '\0';
			source->packed += decls;
		}

		// parsed when the rule first matches
		info->media = media;
		info->containers = m_containers_ctx;
		info->decls.init(source, doc->container(), rank);

		for(const auto& sel : list)
		{
			sel->m_rule = info;
			sel->m_layer = m_layer.empty() ? 0 : layer_id(m_layer);
			sel->calc_specificity();
			add_selector(sel);
		}

		if(rule->nested) parse_nested_rules(rule->prelude, *rule->nested, baseurl, doc, media);

		return true;
	}

	// & is :is(<parent>); a nested at-rule wraps the parent rule around its block
	void css::parse_nested_rules(const css_token_vector& parent, const raw_rule::vector& nested, const std::string& baseurl,
	                             const std::shared_ptr<document>& doc, const media_query_list_list::ptr& media)
	{
		const std::string p = trim(get_repr(parent));
		const std::string is = ":is(" + p + ")";

		for(const auto& r : nested)
		{
			if(r->type == raw_rule::qualified)
			{
				std::string sel;
				for(const auto& item : parse_comma_separated_list(r->prelude))
				{
					std::string s = trim(get_repr(item));
					if(s.empty()) continue;

					std::string out;
					if(s.contains('&'))
					{
						for(char c : s)
						{
							if(c == '&')
								out += is;
							else
								out += c;

							if(out.size() > css_max_expanded_selector) break;
						}
					}
					else
					{
						out = is + " " + s;
					}

					if(!sel.empty()) sel += ", ";
					sel += out;

					if(sel.size() > css_max_expanded_selector) break;
				}

				if(sel.empty()) continue;
				if(sel.size() > css_max_expanded_selector)
				{
					css_parse_error("nested selector too long");
					continue;
				}

				auto parsed = css_parser::parse_stylesheet(sel + " {}", false);
				if(parsed.empty() || parsed[0]->type != raw_rule::qualified) continue;

				auto rule = std::make_shared<raw_rule>(raw_rule::qualified);
				rule->prelude = std::move(parsed[0]->prelude);
				rule->block = r->block;

				parse_style_rule(rule, baseurl, doc, media);
			}
			else
			{
				std::string name = lowcase(r->name);
				if(name != "media" && name != "supports" && name != "container" && name != "layer") continue;
				if(r->block.type != CURLY_BLOCK) continue;

				auto inner = std::make_shared<raw_rule>(raw_rule::qualified);
				inner->prelude = parent;
				inner->block = r->block;

				auto at = std::make_shared<raw_rule>(raw_rule::at, r->name);
				at->prelude = r->prelude;
				at->block = r->block;
				at->pre_block = std::make_shared<raw_rule::vector>(raw_rule::vector{inner});

				// the parent already carries the scope
				std::string scope_root = std::exchange(m_scope_root, {});
				std::string scope_limit = std::exchange(m_scope_limit, {});

				parse_css_rules({at}, baseurl, doc, media, false);

				m_scope_root = std::move(scope_root);
				m_scope_limit = std::move(scope_limit);
			}
		}
	}

	// elements matching the limits, and their descendants, are out of scope
	std::string css::scoped_selectors(const css_token_vector& prelude) const
	{
		std::string out;
		for(const auto& item : parse_comma_separated_list(prelude))
		{
			std::string s = trim(get_repr(item));
			if(s.empty()) continue;

			std::string sel;
			bool rooted = false;

			for(size_t i = 0; i < s.size();)
			{
				if(s.compare(i, 6, ":scope") == 0 && (i + 6 >= s.size() || !(isalnum((unsigned char) s[i + 6]) || s[i + 6] == '-')))
				{
					sel += m_scope_root;
					i += 6;
					rooted = true;
				}
				else if(s[i] == '&')
				{
					sel += m_scope_root;
					i++;
					rooted = true;
				}
				else
				{
					sel += s[i++];
				}

				if(sel.size() > css_max_expanded_selector) return {};
			}

			if(!rooted) sel = m_scope_root + " " + sel;

			// the subject must be the root or inside it; :scope + .a is not
			std::string conditions = rooted ? ":where(" + m_scope_root + ", " + m_scope_root + " *)" : std::string();
			if(!m_scope_limit.empty()) conditions += ":not(" + m_scope_limit + ", " + m_scope_limit + " *)";

			if(!conditions.empty())
			{
				// before a pseudo-element, so it applies to the element
				std::string not_limit = conditions;
				size_t pseudo = sel.rfind("::");

				if(pseudo != std::string::npos && sel.find_first_of(" >+~)", pseudo) == std::string::npos)
					sel.insert(pseudo, not_limit);
				else
					sel += not_limit;
			}

			if(!out.empty()) out += ", ";
			out += sel;

			if(out.size() > css_max_expanded_selector) return {};
		}

		return out;
	}
} // namespace yurba::html
