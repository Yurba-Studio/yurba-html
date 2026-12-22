#include "html.h"
#include "stylesheet.h"
#include "css_parser.h"
#include "document.h"
#include "document_container.h"

namespace yurba::html
{
	static bool eval_supports_declaration(const css_token_vector& tokens, document_container* container)
	{
		// exactly one declaration
		for(const auto& token : tokens)
		{
			if(token.ch == ';')
			{
				return false;
			}
		}

		style st;
		st.add(tokens, "", container);
		return !st.empty();
	}

	// false means invalid syntax, which is not the same as a false condition
	static bool parse_supports_condition(const css_token_vector& tokens, int& index, bool& result, document_container* container);

	static bool parse_supports_in_parens(const css_token& token, bool& result, document_container* container)
	{
		if(token.type == CV_FUNCTION)
		{
			// selector() takes one complex selector, not a list; other functions are false
			bool list = std::any_of(token.value.begin(), token.value.end(), [](const css_token& t) { return t.type == COMMA; });
			result = lowcase(token.name()) == "selector" && !list && !parse_selector_list_unforgiving(token.value, no_quirks_mode).empty();
			return true;
		}

		if(token.type != ROUND_BLOCK)
		{
			return false;
		}

		int index = 0;
		bool value = false;
		if(parse_supports_condition(token.value, index, value, container))
		{
			skip_whitespace(token.value, index);
			if(index == static_cast<int>(token.value.size()))
			{
				result = value;
				return true;
			}
		}

		// a declaration, or <general-enclosed>, which is false
		result = eval_supports_declaration(token.value, container);
		return true;
	}

	static bool parse_supports_condition(const css_token_vector& tokens, int& index, bool& result, document_container* container)
	{
		auto parse_operand = [&](bool& value)
		{
			skip_whitespace(tokens, index);
			if(!parse_supports_in_parens(at(tokens, index), value, container))
			{
				return false;
			}

			index++;
			return true;
		};

		auto next_ident = [&]()
		{
			skip_whitespace(tokens, index);
			return lowcase(at(tokens, index).ident());
		};

		if(next_ident() == "not")
		{
			index++;
			if(!parse_operand(result))
			{
				return false;
			}

			result = !result;
			return true;
		}

		if(!parse_operand(result))
		{
			return false;
		}

		std::string op = next_ident();
		if(op != "and" && op != "or")
		{
			return true;
		}

		// mixing and/or without parentheses is invalid
		while(next_ident() == op)
		{
			index++;
			bool operand = false;
			if(!parse_operand(operand))
			{
				return false;
			}

			result = op == "and" ? result && operand : result || operand;
		}

		return true;
	}

	static bool eval_supports_condition(const css_token_vector& tokens, document_container* container)
	{
		int index = 0;
		bool result = false;
		if(!parse_supports_condition(tokens, index, result, container))
		{
			return false;
		}

		skip_whitespace(tokens, index);
		return index == static_cast<int>(tokens.size()) && result;
	}

	bool supports_condition(const std::string& condition, document_container* container)
	{
		return eval_supports_condition(normalize(condition, f_componentize), container);
	}

	// inline/block-size become width/height; only horizontal writing mode is supported
	static void rename_size_features(css_token_vector& tokens)
	{
		for(auto& token : tokens)
		{
			if(token.type == IDENT)
			{
				std::string name = lowcase(token.str());
				std::string prefix;
				if(name.starts_with("min-") || name.starts_with("max-"))
				{
					prefix = name.substr(0, 4);
					name = name.substr(4);
				}

				if(name == "inline-size")
				{
					token = css_token(IDENT, prefix + "width");
				}
				else if(name == "block-size")
				{
					token = css_token(IDENT, prefix + "height");
				}
			}

			if(!token.value.empty()) rename_size_features(token.value.vec());
		}
	}

	static bool has_style_query(const css_token_vector& tokens)
	{
		for(const auto& token : tokens)
		{
			if((token.type == FUNCTION || token.type == CV_FUNCTION) && lowcase(token.str()) == "style")
			{
				return true;
			}
			if(has_style_query(token.value))
			{
				return true;
			}
		}

		return false;
	}

	// false when there's no condition, which makes the rule invalid
	static bool parse_container_query(const css_token_vector& prelude, const std::shared_ptr<document>& doc, container_query& query)
	{
		css_token_vector tokens = prelude;

		auto skip_whitespace_front = [&tokens]()
		{
			while(!tokens.empty() && tokens.front().type == WHITESPACE)
			{
				tokens.erase(tokens.begin());
			}
		};

		skip_whitespace_front();
		if(!tokens.empty() && tokens.front().type == IDENT)
		{
			std::string keyword = lowcase(tokens.front().str());
			if(keyword != "not" && keyword != "and" && keyword != "or")
			{
				query.names.push_back(tokens.front().str());
				tokens.erase(tokens.begin());
				skip_whitespace_front();
			}
		}

		while(!tokens.empty() && tokens.back().type == WHITESPACE)
		{
			tokens.pop_back();
		}

		if(tokens.empty())
		{
			return false;
		}

		if(has_style_query(tokens))
		{
			query.condition = parse_media_query_list(std::string("not all"), doc);
			return true;
		}

		rename_size_features(tokens);
		query.condition = parse_media_query_list(tokens, doc);
		return true;
	}

	static std::string replace_scope(const std::string& selector, const std::string& root)
	{
		std::string replaced;
		for(size_t i = 0; i < selector.size();)
		{
			if(selector.compare(i, 6, ":scope") == 0)
			{
				replaced += root;
				i += 6;
			}
			else if(selector[i] == '&')
			{
				replaced += root;
				i++;
			}
			else
				replaced += selector[i++];

			if(replaced.size() > css_max_expanded_selector) break;
		}

		return replaced;
	}

	void css::parse_scope_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                           const media_query_list_list::ptr& media)
	{
		std::string start;
		std::string end;
		bool to = false;
		bool bad = false;

		for(const auto& tok : rule->prelude)
		{
			if(tok.type == WHITESPACE) continue;

			if(tok.type == IDENT && lowcase(tok.name()) == "to" && !to)
				to = true;
			else if(tok.type == ROUND_BLOCK)
				(to ? end : start) = trim(get_repr(tok.value));
			else
				bad = true;
		}

		// without a start the root is the <style>'s parent, unknown here, so drop the rules
		if(bad || start.empty() || (to && end.empty())) return;

		std::string outer_root = m_scope_root;
		std::string outer_limit = m_scope_limit;

		// in a nested @scope, :scope in the start is the outer root
		std::string start_sel = start;
		if(!outer_root.empty())
		{
			const std::string replaced = replace_scope(start, outer_root);
			start_sel = replaced == start ? outer_root + " " + start : replaced;
		}

		const std::string root = ":where(" + start_sel + ")";
		const std::string end_sel = replace_scope(end, root);
		if(start_sel.size() > css_max_expanded_selector || end_sel.size() > css_max_expanded_selector)
		{
			css_parse_error("@scope selector too long");
			return;
		}

		m_scope_root = root;
		m_scope_limit = end.empty() ? std::string() : end_sel != end ? ":where(" + end_sel + ")" : m_scope_root + " :where(" + end + ")";

		parse_css_stylesheet(rule->block.value, baseurl, doc, media, false);

		m_scope_root = outer_root;
		m_scope_limit = outer_limit;
	}

	void css::parse_media_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                           const media_query_list_list::ptr& media)
	{
		auto new_media = media;
		auto mq_list = parse_media_query_list(rule->prelude, doc);
		if(!mq_list.empty())
		{
			new_media = std::make_shared<media_query_list_list>(media ? *media : media_query_list_list());
			new_media->add(mq_list);
		}

		std::string outer_media = m_media_text;
		std::string media_text = trim(get_repr(rule->prelude));
		if(!media_text.empty())
		{
			m_media_text = outer_media.empty() ? media_text : outer_media + " and " + media_text;
		}

		parse_block_rules(rule, baseurl, doc, new_media);
		m_media_text = outer_media;
	}

	void css::parse_supports_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                              const media_query_list_list::ptr& media)
	{
		auto condition = normalize(rule->prelude, f_componentize);
		if(eval_supports_condition(condition, doc->container()))
		{
			parse_block_rules(rule, baseurl, doc, media);
		}
	}

	// false if the query is invalid: the rule is dropped
	bool css::parse_container_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                               const media_query_list_list::ptr& media)
	{
		container_query query;
		if(!parse_container_query(rule->prelude, doc, query)) return false;

		if(doc)
		{
			doc->use_container_queries();
		}

		auto outer = m_containers_ctx;
		auto ctx = std::make_shared<std::vector<container_query>>(outer ? *outer : std::vector<container_query>());
		ctx->push_back(query);

		m_containers_ctx = ctx;
		parse_block_rules(rule, baseurl, doc, media);
		m_containers_ctx = outer;
		return true;
	}

	// every outer layer is kept under its full name, so the memory grows with the square of the depth
	static bool layer_depth_ok(const std::string& name)
	{
		return std::count(name.begin(), name.end(), '.') < css_max_nesting;
	}

	void css::parse_layer_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc,
	                           const media_query_list_list::ptr& media)
	{
		std::vector<std::string> names;
		std::string name;

		for(const auto& token : rule->prelude)
		{
			if(token.type == IDENT)
			{
				name += token.str();
			}
			else if(token.ch == '.')
			{
				name += '.';
			}
			else if(token.ch == ',')
			{
				names.push_back(name);
				name.clear();
			}
		}

		if(!name.empty())
		{
			names.push_back(name);
		}

		if(rule->block.type == CURLY_BLOCK)
		{
			std::string full = qualify_layer(names.empty() ? "#" + std::to_string(++m_anonymous_layers) : names[0]);
			if(!layer_depth_ok(full)) return;

			declare_layer(full);

			std::string outer = m_layer;
			m_layer = full;
			parse_block_rules(rule, baseurl, doc, media);
			m_layer = outer;
		}
		else
		{
			for(const auto& layer_name : names)
			{
				const std::string full = qualify_layer(layer_name);
				if(layer_depth_ok(full)) declare_layer(full);
			}
		}
	}

	static std::string parse_font_name(const css_token_vector& tokens)
	{
		std::string name;
		for(const auto& tok : tokens)
		{
			if(tok.type == WHITESPACE) continue;
			if(tok.type == STRING) return tok.str();
			if(tok.type != IDENT) return "";

			if(!name.empty()) name += ' ';
			name += tok.name();
		}

		return name;
	}

	// the tokenizer splits U+0400-045F into several tokens, so parse the text
	static void parse_unicode_range(const css_token_vector& tokens, std::vector<std::pair<uint32_t, uint32_t>>& ranges)
	{
		string_vector items;
		split_string(get_repr(tokens), items, ",");

		for(auto item : items)
		{
			trim(item);
			if(item.size() < 3 || (item[0] != 'u' && item[0] != 'U') || item[1] != '+') continue;

			item = item.substr(2);
			std::string first = item;
			std::string last;

			auto dash = item.find('-');
			if(dash != std::string::npos)
			{
				first = item.substr(0, dash);
				last = item.substr(dash + 1);
			}
			else if(item.contains('?'))
			{
				// U+4?? means U+400-4FF.
				first = item;
				last = item;
				std::replace(first.begin(), first.end(), '?', '0');
				std::replace(last.begin(), last.end(), '?', 'F');
			}
			else
			{
				last = first;
			}

			char* end = nullptr;
			unsigned long lo = strtoul(first.c_str(), &end, 16);
			if(first.empty() || *end) continue;

			unsigned long hi = strtoul(last.c_str(), &end, 16);
			if(last.empty() || *end || hi < lo) continue;

			ranges.emplace_back(static_cast<uint32_t>(lo), static_cast<uint32_t>(std::min(hi, 0x10FFFFul)));
		}
	}

	static void parse_font_sources(const css_token_vector& value, std::vector<font_face_source>& src)
	{
		font_face_source source;
		bool valid = false;

		auto flush = [&]()
		{
			if(valid) src.push_back(source);
			source = font_face_source();
			valid = false;
		};

		for(const auto& tok : value)
		{
			if(tok.type == COMMA)
			{
				flush();
				continue;
			}

			std::string url;
			if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "local")
			{
				source.url = parse_font_name(tok.value);
				source.local = true;
				valid = !source.url.empty();
			}
			else if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "format")
			{
				for(const auto& arg : tok.value)
				{
					if(arg.type == STRING || arg.type == IDENT)
					{
						source.format = lowcase(arg.type == STRING ? arg.str() : arg.name());
						break;
					}
				}
			}
			else if(parse_url(tok, url))
			{
				source.url = url;
				valid = !url.empty();
			}
		}

		flush();
	}

	static void parse_font_weights(const css_token_vector& value, font_face& face)
	{
		std::vector<int> weights;
		for(const auto& tok : value)
		{
			if(tok.type == NUMBER)
				weights.push_back(static_cast<int>(std::max(1.f, std::min(tok.n.number, 1000.f))));
			else if(tok.ident() == "normal")
				weights.push_back(400);
			else if(tok.ident() == "bold")
				weights.push_back(700);
			else if(tok.ident() == "auto")
			{
				weights = {1, 1000};
				break;
			}
		}

		if(!weights.empty())
		{
			face.weight_min = std::min(weights.front(), weights.back());
			face.weight_max = std::max(weights.front(), weights.back());
		}
	}

	void css::parse_font_face_rule(const raw_rule::ptr& rule, const std::string& baseurl, const std::shared_ptr<document>& doc)
	{
		raw_declaration::vector decls;
		raw_rule::vector rules;
		css_parser(rule->block.value).consume_style_block_contents(decls, rules);

		font_face face;
		face.baseurl = baseurl;
		face.sheet = m_parsing_sheet;

		for(const auto& decl : decls)
		{
			std::string name = lowcase(decl.name);
			css_token_vector value = decl.value;
			remove_whitespace(value);
			if(value.empty()) continue;

			if(name == "font-family")
			{
				face.family = parse_font_name(value);
			}
			else if(name == "src")
			{
				parse_font_sources(value, face.src);
			}
			else if(name == "font-weight")
			{
				parse_font_weights(value, face);
			}
			else if(name == "font-style")
			{
				std::string style = value[0].ident();
				face.style = (style == "italic" || style == "oblique") ? font_style_italic : font_style_normal;
			}
			else if(name == "unicode-range")
			{
				parse_unicode_range(value, face.unicode_range);
			}
		}

		if(!face.family.empty() && !face.src.empty())
		{
			doc->add_font_face(std::move(face));
		}
	}
} // namespace yurba::html
