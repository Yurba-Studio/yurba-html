#include "html.h"
#include "style.h"
#include "css_parser.h"
#include "document_container.h"
#include "style_internal.h"

// All functions here assume whitespace has been removed.

namespace yurba::html
{
	void style::add(const std::string& txt, const std::string& baseurl, document_container* container)
	{
		auto tokens = normalize(txt, f_componentize);
		add(tokens, baseurl, container);
	}

	// plain aliases; the caller renames -webkit-mask-*, -transition-* and -animation-*
	static std::string property_alias(const std::string& name)
	{
		static const std::unordered_map<std::string, const char*> aliases = {
			{"-webkit-align-content", "align-content"},
			{"-webkit-align-items", "align-items"},
			{"-webkit-align-self", "align-self"},
			{"-webkit-app-region", "app-region"},
			{"-webkit-appearance", "appearance"},
			{"-webkit-backface-visibility", "backface-visibility"},
			{"-webkit-background-origin", "background-origin"},
			{"-webkit-background-size", "background-size"},
			{"-webkit-border-after", "border-block-end"},
			{"-webkit-border-after-color", "border-block-end-color"},
			{"-webkit-border-after-style", "border-block-end-style"},
			{"-webkit-border-after-width", "border-block-end-width"},
			{"-webkit-border-before", "border-block-start"},
			{"-webkit-border-before-color", "border-block-start-color"},
			{"-webkit-border-before-style", "border-block-start-style"},
			{"-webkit-border-before-width", "border-block-start-width"},
			{"-webkit-border-end", "border-inline-end"},
			{"-webkit-border-end-color", "border-inline-end-color"},
			{"-webkit-border-end-style", "border-inline-end-style"},
			{"-webkit-border-end-width", "border-inline-end-width"},
			{"-webkit-border-start", "border-inline-start"},
			{"-webkit-border-start-color", "border-inline-start-color"},
			{"-webkit-border-start-style", "border-inline-start-style"},
			{"-webkit-border-start-width", "border-inline-start-width"},
			{"-webkit-border-radius", "border-radius"},
			{"-webkit-border-top-left-radius", "border-top-left-radius"},
			{"-webkit-border-top-right-radius", "border-top-right-radius"},
			{"-webkit-border-bottom-left-radius", "border-bottom-left-radius"},
			{"-webkit-border-bottom-right-radius", "border-bottom-right-radius"},
			{"-webkit-border-horizontal-spacing", "-yurbahtml-border-spacing-x"},
			{"-webkit-border-vertical-spacing", "-yurbahtml-border-spacing-y"},
			{"-webkit-box-shadow", "box-shadow"},
			{"-webkit-box-sizing", "box-sizing"},
			{"-webkit-clip-path", "clip-path"},
			{"-webkit-column-count", "column-count"},
			{"-webkit-column-gap", "column-gap"},
			{"-webkit-column-rule", "column-rule"},
			{"-webkit-column-rule-color", "column-rule-color"},
			{"-webkit-column-rule-style", "column-rule-style"},
			{"-webkit-column-rule-width", "column-rule-width"},
			{"-webkit-column-span", "column-span"},
			{"-webkit-column-width", "column-width"},
			{"-webkit-columns", "columns"},
			{"-webkit-flex", "flex"},
			{"-webkit-flex-basis", "flex-basis"},
			{"-webkit-flex-direction", "flex-direction"},
			{"-webkit-flex-flow", "flex-flow"},
			{"-webkit-flex-grow", "flex-grow"},
			{"-webkit-flex-shrink", "flex-shrink"},
			{"-webkit-flex-wrap", "flex-wrap"},
			{"-webkit-font-feature-settings", "font-feature-settings"},
			{"-webkit-hyphenate-character", "hyphenate-character"},
			{"-webkit-justify-content", "justify-content"},
			{"-webkit-logical-height", "block-size"},
			{"-webkit-logical-width", "inline-size"},
			{"-webkit-margin-after", "margin-block-end"},
			{"-webkit-margin-before", "margin-block-start"},
			{"-webkit-margin-end", "margin-inline-end"},
			{"-webkit-margin-start", "margin-inline-start"},
			{"-webkit-max-logical-height", "max-block-size"},
			{"-webkit-max-logical-width", "max-inline-size"},
			{"-webkit-min-logical-height", "min-block-size"},
			{"-webkit-min-logical-width", "min-inline-size"},
			{"-webkit-opacity", "opacity"},
			{"-webkit-order", "order"},
			{"-webkit-padding-after", "padding-block-end"},
			{"-webkit-padding-before", "padding-block-start"},
			{"-webkit-padding-end", "padding-inline-end"},
			{"-webkit-padding-start", "padding-inline-start"},
			{"-webkit-perspective", "perspective"},
			{"-webkit-perspective-origin", "perspective-origin"},
			{"-webkit-text-emphasis", "text-emphasis"},
			{"-webkit-text-emphasis-color", "text-emphasis-color"},
			{"-webkit-text-emphasis-position", "text-emphasis-position"},
			{"-webkit-text-emphasis-style", "text-emphasis-style"},
			{"-webkit-text-size-adjust", "text-size-adjust"},
			{"-webkit-transform", "transform"},
			{"-webkit-transform-origin", "transform-origin"},
			{"-webkit-transform-style", "transform-style"},
			{"-webkit-user-select", "user-select"},
			{"-webkit-box-decoration-break", "box-decoration-break"},
			{"-webkit-column-break-after", "break-after"},
			{"-webkit-column-break-before", "break-before"},
			{"-webkit-column-break-inside", "break-inside"},
		};

		auto it = aliases.find(name);
		return it == aliases.end() ? name : std::string(it->second);
	}

	declaration_source_list parse_declarations_source(const std::string& text)
	{
		declaration_source_list ret;
		raw_declaration::vector decls;
		raw_rule::vector rules;
		css_parser(normalize(text, f_componentize)).consume_style_block_contents(decls, rules);

		for(auto& decl : decls)
		{
			ret.push_back({decl.name, trim(get_repr(decl.value)), decl.important});
		}

		return ret;
	}

	void style::add(const css_token_vector& tokens, const std::string& baseurl, document_container* container,
	                declaration_source_list* source)
	{
		add(css_token_vector(tokens), baseurl, container, source);
	}

	void style::split(css_token_vector&& tokens, declaration_source_list& source, std::vector<std::shared_ptr<raw_rule>>* nested)
	{
		// freed once the caller packs the source: kept on the scratch heap so it doesn't fragment the pages of the
		// stored selectors and texts
		scratch_scope scratch;
		raw_declaration::vector decls;
		raw_rule::vector rules;
		css_parser(std::move(tokens)).consume_style_block_contents(decls, rules);

		if(!rules.empty())
		{
			if(nested)
				nested->insert(nested->end(), rules.begin(), rules.end());
			else
				css_parse_error("rule inside a style block");
		}

		source.reserve(source.size() + decls.size());

		// reparse_repr: rule_declarations parses the declarations from this text later
		for(auto& decl : decls)
			source.push_back({decl.name, trim(reparse_repr(decl.value)), decl.important});
	}

	std::string style::split_packed(css_token_vector&& tokens, std::vector<std::shared_ptr<raw_rule>>* nested)
	{
		// built on the scratch heap as split() does; the result is a copy on the caller's
		std::string out;
		{
			scratch_scope scratch;
			raw_declaration::vector decls;
			raw_rule::vector rules;
			css_parser(std::move(tokens)).consume_style_block_contents(decls, rules, &out);

			if(!rules.empty())
			{
				if(nested)
					nested->insert(nested->end(), rules.begin(), rules.end());
				else
					css_parse_error("rule inside a style block");
			}

			if(out.empty()) return {};
		}

		return std::string(out);
	}

	void style::add(css_token_vector&& tokens, const std::string& baseurl, document_container* container, declaration_source_list* source,
	                std::vector<std::shared_ptr<raw_rule>>* nested)
	{
		raw_declaration::vector decls;
		raw_rule::vector rules;
		css_parser(std::move(tokens)).consume_style_block_contents(decls, rules);

		if(!rules.empty())
		{
			if(nested)
				nested->insert(nested->end(), rules.begin(), rules.end());
			else
				css_parse_error("rule inside a style block");
		}

		if(decls.empty())
		{
			return;
		}

		for(auto& decl : decls)
		{
			// before remove_whitespace drops the spaces
			if(source) source->push_back({decl.name, trim(get_repr(decl.value)), decl.important});

			if(decl.name.size() > 2 && decl.name[0] == '-' && decl.name[1] == '-')
			{
				// kept as written, minus surrounding spaces, for getComputedStyle
				auto& v = decl.value;
				while(!v.empty() && v.back().type == WHITESPACE)
					v.pop_back();

				size_t lead = 0;
				while(lead < v.size() && v[lead].type == WHITESPACE)
					lead++;

				if(lead) v.erase(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(lead));
			}
			else
			{
				remove_whitespace(decl.value);
			}

			std::string name = decl.name.starts_with("--") ? decl.name : lowcase(decl.name);
			if(name == "-webkit-text-fill-color" || name == "-webkit-text-stroke" || name == "-webkit-text-stroke-width" ||
			   name == "-webkit-text-stroke-color" || name == "-webkit-background-clip" || name == "-webkit-filter" ||
			   name == "-webkit-print-color-adjust" || name == "-webkit-appearance")
			{
				name = name.substr(8);
			}

			// always breaks a column there
			if(is_one_of(name, "-webkit-column-break-before", "-webkit-column-break-after"))
			{
				for(auto& tok : decl.value)
				{
					if(tok.ident() == "always") tok = css_token(IDENT, std::string("column"));
				}
			}

			if(!name.empty() && name[0] == '-') name = property_alias(name);
			if(name.starts_with("-webkit-mask"))
			{
				name = name.substr(8);
				if(is_one_of(name, "mask-clip", "mask-origin", "mask"))
				{
					for(auto& tok : decl.value)
					{
						const std::string word = tok.ident();
						if(is_one_of(word, "border", "padding", "content")) tok = css_token(IDENT, word + "-box");
					}
				}

				s_webkit_mask = true;
				add_property(_id(name), decl.value, baseurl, decl.important, container);
				s_webkit_mask = false;
				continue;
			}

			for(const char* prefix : {"-webkit-", "-moz-", "-o-"})
			{
				size_t len = strlen(prefix);
				if(name.compare(0, len, prefix) == 0 &&
				   (name.compare(len, 10, "transition") == 0 || name.compare(len, 9, "animation") == 0))
				{
					name = name.substr(len);
				}
			}

			add_property(_id(name), decl.value, baseurl, decl.important, container);
		}
	}

	// Each declaration: '!' if important or ' ', the name, NUL, the value, NUL. The tokenizer replaced NULs.
	std::string pack_declarations(const declaration_source_list& decls)
	{
		size_t size = 0;
		for(const auto& d : decls)
			size += d.name.size() + d.value.size() + 3;

		std::string out;
		out.reserve(size);
		for(const auto& d : decls)
		{
			out += d.important ? '!' : ' ';
			out += d.name;
			out += '\0';
			out += d.value;
			out += '\0';
		}

		return out;
	}

	std::string rule_source::selector() const
	{
		return packed.substr(0, packed.find('\0'));
	}

	declaration_source_list rule_source::declarations() const
	{
		declaration_source_list out;
		size_t pos = packed.find('\0');
		if(pos == std::string::npos) return out;

		pos++;
		while(pos < packed.size())
		{
			declaration_source d;
			d.important = packed[pos++] == '!';

			size_t name_end = packed.find('\0', pos);
			if(name_end == std::string::npos) break;

			d.name = packed.substr(pos, name_end - pos);
			size_t value_end = packed.find('\0', name_end + 1);
			if(value_end == std::string::npos) break;

			d.value = packed.substr(name_end + 1, value_end - name_end - 1);
			out.push_back(std::move(d));
			pos = value_end + 1;
		}

		return out;
	}

	const std::string& rule_source::url() const
	{
		static const std::string none;
		return url_text ? *url_text : none;
	}

	const std::string& rule_source::media() const
	{
		static const std::string none;
		return media_text ? *media_text : none;
	}

	void rule_source::set_selector(const std::string& text)
	{
		size_t pos = packed.find('\0');
		packed = text + '\0' + (pos == std::string::npos ? std::string() : packed.substr(pos + 1));
	}

	void rule_source::set_declarations(const declaration_source_list& decls)
	{
		packed = selector() + '\0' + pack_declarations(decls);
	}
} // namespace yurba::html
