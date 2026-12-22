#include <cstring>
#include <map>
#include <set>
#include "attr_key.h"
#include "document.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

namespace yurba::html
{
	namespace
	{
		std::string unescape(std::string t)
		{
			static const std::pair<const char*, const char*> names[] = {
				{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};

			for(const auto& [from, to] : names)
			{
				size_t len = strlen(from);
				for(size_t at = t.find(from); at != std::string::npos; at = t.find(from, at + 1))
					t.replace(at, len, to);
			}

			return t;
		}

		struct xhtml_rewriter
		{
				const std::string& s;
				const size_t n;
				size_t i = 0;
				std::string out;
				std::set<std::string> prefixes; // <svg:rect> is <rect>

				explicit xhtml_rewriter(const std::string& text) : s(text), n(text.size()) {}

				void find_prefixes();
				std::string unprefixed(const std::string& tag) const;
				void cdata_section();
				bool start_tag();
				void raw_text(const std::string& name);
				std::string rewrite();
		};

		void xhtml_rewriter::find_prefixes()
		{
			for(const char* ns : {"http://www.w3.org/2000/svg", "http://www.w3.org/1999/xhtml", "http://www.w3.org/1998/Math/MathML"})
			{
				const std::string uri = ns;
				for(size_t at = s.find(uri); at != std::string::npos; at = s.find(uri, at + 1))
				{
					if(at < 2) continue;

					size_t eq = s.rfind('=', at);
					if(eq == std::string::npos || at - eq > 3) continue;

					size_t colon = s.rfind(':', eq);
					size_t name = s.rfind("xmlns", eq);
					if(colon != std::string::npos && name != std::string::npos && colon == name + 5 && colon + 1 < eq)
					{
						std::string prefix = s.substr(colon + 1, eq - colon - 1);
						while(!prefix.empty() && isspace((unsigned char) prefix.back()))
							prefix.pop_back();

						prefixes.insert(prefix);
					}
				}
			}
		}

		std::string xhtml_rewriter::unprefixed(const std::string& tag) const
		{
			size_t colon = tag.find(':');
			return colon != std::string::npos && prefixes.contains(tag.substr(0, colon)) ? tag.substr(colon + 1) : tag;
		}

		// as escaped text
		void xhtml_rewriter::cdata_section()
		{
			size_t end = s.find("]]>", i + 9);

			for(size_t c = i + 9; c < std::min(end, n); c++)
			{
				if(s[c] == '&')
					out += "&amp;";
				else if(s[c] == '<')
					out += "&lt;";
				else
					out += s[c];
			}

			i = end == std::string::npos ? n : end + 3;
		}

		// the text of a <style> or <script>, with its entities and CDATA marks gone
		void xhtml_rewriter::raw_text(const std::string& name)
		{
			size_t close = s.find("</" + name, i);
			if(close == std::string::npos) close = n;

			while(i < close)
			{
				size_t cdata = s.find("<![CDATA[", i);
				if(cdata == std::string::npos || cdata >= close)
				{
					out += unescape(s.substr(i, close - i));
					i = close;
				}
				else
				{
					out += unescape(s.substr(i, cdata - i));

					size_t cend = s.find("]]>", cdata);
					if(cend == std::string::npos || cend > close) cend = close;

					out.append(s, cdata + 9, cend - cdata - 9);
					i = std::min(close, cend + 3);
				}
			}
		}

		// false when the tag has no end: the rest goes out as it is
		bool xhtml_rewriter::start_tag()
		{
			static const std::set<std::string> no_end = {"area",  "base", "br",   "col",   "embed",  "hr",    "img",
			                                             "input", "link", "meta", "param", "source", "track", "wbr"};

			size_t end = i + 1;
			char quote = 0;
			for(; end < n; end++)
			{
				if(quote)
				{
					if(s[end] == quote) quote = 0;
				}
				else if(s[end] == '"' || s[end] == '\'')
					quote = s[end];
				else if(s[end] == '>')
					break;
			}

			if(end >= n)
			{
				out.append(s, i, std::string::npos);
				return false;
			}

			size_t name_end = i + 1;
			while(name_end < end && !isspace((unsigned char) s[name_end]) && s[name_end] != '/')
				name_end++;

			std::string written = s.substr(i + 1, name_end - i - 1);
			std::string name = unprefixed(written);
			bool empty = s[end - 1] == '/';

			out += "<" + name;
			if(empty && !no_end.contains(name))
			{
				out.append(s, name_end, end - 1 - name_end);
				out += "></" + name + ">";
			}
			else
			{
				out.append(s, name_end, end + 1 - name_end);
			}

			i = end + 1;
			if(!empty && (name == "style" || name == "script")) raw_text(name);
			return true;
		}

		std::string xhtml_rewriter::rewrite()
		{
			find_prefixes();
			out.reserve(s.size() + s.size() / 8);

			while(i < n)
			{
				size_t lt = s.find('<', i);
				if(lt == std::string::npos)
				{
					out.append(s, i, std::string::npos);
					break;
				}

				out.append(s, i, lt - i);
				i = lt;

				if(s.compare(i, 4, "<!--") == 0)
				{
					size_t end = s.find("-->", i + 4);
					end = end == std::string::npos ? n : end + 3;
					out.append(s, i, end - i);
					i = end;
				}
				else if(s.compare(i, 9, "<![CDATA[") == 0)
				{
					cdata_section();
				}
				else if(s.compare(i, 2, "<?") == 0)
				{
					size_t end = s.find("?>", i + 2);
					i = end == std::string::npos ? n : end + 2;
				}
				else if(i + 2 < n && s[i + 1] == '/' && isalpha((unsigned char) s[i + 2]))
				{
					size_t end = s.find('>', i);
					if(end == std::string::npos) end = n - 1;

					std::string name = s.substr(i + 2, end - i - 2);
					while(!name.empty() && isspace((unsigned char) name.back()))
						name.pop_back();

					out += "</" + unprefixed(name) + ">";
					i = end + 1;
				}
				else if(i + 1 >= n || !isalpha((unsigned char) s[i + 1]))
				{
					// a doctype or a stray <
					out += s[i++];
				}
				else if(!start_tag())
				{
					break;
				}
			}

			return std::move(out); // a member, so it would be copied
		}

		// The prefixed attribute names of the source that have capitals, by their lower case: the parser lost it.
		std::map<std::string, std::string> cased_names(const std::string& text)
		{
			std::map<std::string, std::string> names;
			for(size_t eq = text.find('='); eq != std::string::npos; eq = text.find('=', eq + 1))
			{
				size_t end = eq;
				while(end > 0 && isspace((unsigned char) text[end - 1]))
					end--;

				size_t start = end;
				while(start > 0 && !isspace((unsigned char) text[start - 1]) && !strchr("<>/\"'=", text[start - 1]))
					start--;

				std::string name = text.substr(start, end - start);
				if(!name.contains(':')) continue;

				std::string lower = lowcase(name);
				if(lower != name) names.emplace(std::move(lower), std::move(name));
			}

			return names;
		}

		struct xml_attribute_namer
		{
				std::map<std::string, std::string> cased;
				std::vector<std::pair<std::string, std::string>> scope; // prefix, namespace; the innermost last

				std::string_view namespace_of(std::string_view name) const;
				void name_attributes(html_tag& tag);
				void name_all(const element::ptr& el);
		};

		std::string_view xml_attribute_namer::namespace_of(std::string_view name) const
		{
			if(name == "xmlns" || name.starts_with("xmlns:")) return attr_key::k_xmlns_uri;
			if(name.starts_with("xml:")) return attr_key::k_xml_uri;

			const size_t colon = name.find(':');
			if(colon == std::string_view::npos) return {};

			const std::string_view prefix = name.substr(0, colon);
			for(auto it = scope.rbegin(); it != scope.rend(); ++it)
			{
				if(it->first == prefix) return it->second;
			}

			return {};
		}

		void xml_attribute_namer::name_attributes(html_tag& tag)
		{
			constexpr std::string_view declaration = "xmlns:";
			for(const auto& [key, value] : tag.attrs())
			{
				const std::string_view name = attr_key::qualified(key);
				if(name.starts_with(declaration)) scope.emplace_back(std::string(name.substr(declaration.size())), value);
			}

			std::vector<std::pair<std::string, std::string>> renamed;
			for(const auto& [key, value] : tag.attrs())
			{
				if(attr_key::encoded(key)) continue;

				const std::string_view ns = namespace_of(key);
				if(ns.empty()) continue;

				auto it = cased.find(key);
				renamed.emplace_back(key, attr_key::make(ns, it == cased.end() ? key : it->second));
			}

			for(auto& [from, to] : renamed)
				tag.rename_attr(from, std::move(to));
		}

		void xml_attribute_namer::name_all(const element::ptr& el)
		{
			const size_t outer = scope.size();
			if(auto tag = el->as_html_tag()) name_attributes(*tag);

			for(const auto& child : el->children())
				name_all(child);

			scope.erase(scope.begin() + (ptrdiff_t) outer, scope.end());
		}
	} // namespace

	void name_xml_attributes(const element::ptr& root, const std::string& text)
	{
		xml_attribute_namer namer;
		namer.cased = cased_names(text);
		namer.name_all(root);
	}

	// XHTML goes through the HTML parser, so XML-only syntax is rewritten the HTML way
	std::string document_detail::xml_to_html(const std::string& s)
	{
		return xhtml_rewriter(s).rewrite();
	}
} // namespace yurba::html
