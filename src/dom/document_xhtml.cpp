#include <set>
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
	} // namespace

	// XHTML goes through the HTML parser, so XML-only syntax is rewritten the HTML way
	std::string document_detail::xml_to_html(const std::string& s)
	{
		return xhtml_rewriter(s).rewrite();
	}
} // namespace yurba::html
