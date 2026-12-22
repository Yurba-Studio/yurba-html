#ifndef YURBA_HTML_ATTR_KEY_H
#define YURBA_HTML_ATTR_KEY_H

#include <memory>
#include <string>
#include <string_view>
#include "types.h"

// The keys of html_tag's attribute list. An attribute without a namespace is stored under its lower-case name. Any other
// one has its namespace in the key, so the rest pay nothing for it: a space, which no attribute name holds, a kind, then
// the qualified name.
//   " 1xlink:href"               XLink
//   " 2xml:lang"                 XML
//   " 3xmlns:xlink"              XMLNS
//   " 0p:name http://uri"        any other namespace
//   " 4Name"                     no namespace, in a case that must be kept
// 01-core.js reads and makes these keys too.
namespace yurba::html
{
	namespace attr_key
	{
		inline constexpr char k_other = '0';
		inline constexpr char k_xlink = '1';
		inline constexpr char k_xml = '2';
		inline constexpr char k_xmlns = '3';
		inline constexpr char k_cased = '4';

		inline constexpr std::string_view k_xlink_uri = "http://www.w3.org/1999/xlink";
		inline constexpr std::string_view k_xml_uri = "http://www.w3.org/XML/1998/namespace";
		inline constexpr std::string_view k_xmlns_uri = "http://www.w3.org/2000/xmlns/";

		inline bool encoded(std::string_view key)
		{
			return key.size() > 2 && key[0] == ' ';
		}

		// as written: xlink:href
		inline std::string_view qualified(std::string_view key)
		{
			if(!encoded(key)) return key;

			const std::string_view name = key.substr(2);
			return key[1] == k_other ? name.substr(0, name.find(' ')) : name;
		}

		inline std::string_view local(std::string_view key)
		{
			const std::string_view name = qualified(key);
			if(!encoded(key) || key[1] == k_cased) return name;

			const size_t colon = name.find(':');
			return colon == std::string_view::npos ? name : name.substr(colon + 1);
		}

		inline std::string_view uri(std::string_view key)
		{
			if(!encoded(key)) return {};

			switch(key[1])
			{
			case k_xlink:
				return k_xlink_uri;

			case k_xml:
				return k_xml_uri;

			case k_xmlns:
				return k_xmlns_uri;

			case k_other:
			{
				const size_t space = key.find(' ', 2);
				return space == std::string_view::npos ? std::string_view() : key.substr(space + 1);
			}

			default:
				return {};
			}
		}

		// ns must not be empty
		inline std::string make(std::string_view ns, std::string_view qualified_name)
		{
			const char kind = ns == k_xlink_uri ? k_xlink : ns == k_xml_uri ? k_xml : ns == k_xmlns_uri ? k_xmlns : k_other;

			std::string key;
			key.reserve(qualified_name.size() + 2 + (kind == k_other ? ns.size() + 1 : 0));
			key += ' ';
			key += kind;
			key += qualified_name;

			if(kind == k_other)
			{
				key += ' ';
				key += ns;
			}

			return key;
		}

		// The name in HTML markup, which is what the engine calls the attribute: xlink:href whatever its prefix is. buf holds
		// it when it is not a part of the key.
		inline std::string_view markup_name(std::string_view key, std::string& buf)
		{
			if(!encoded(key)) return key;

			const std::string_view name = qualified(key);

			std::string_view prefix;
			if(key[1] == k_xlink)
				prefix = "xlink:";
			else if(key[1] == k_xml)
				prefix = "xml:";
			else if(key[1] == k_xmlns && name != "xmlns")
				prefix = "xmlns:";

			if(name.starts_with(prefix)) return name;

			buf = prefix;
			buf += local(key);
			return buf;
		}

		// The name selectors know it by, in lower case; empty for a namespace the engine doesn't know, whose attributes mean
		// nothing to it.
		inline std::string_view style_name(std::string_view key, std::string& buf)
		{
			if(!encoded(key)) return key;
			if(key[1] == k_other) return {};
			if(key[1] != k_cased) return markup_name(key, buf);

			buf = local(key);
			for(char& c : buf)
			{
				if(c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
			}

			return buf;
		}

		// xlink:href and the like, whatever the prefix in the document is
		inline const string_map::value_type* find_known(const string_map& attrs, std::string_view name)
		{
			std::string buf;
			for(const auto& attr : attrs)
			{
				if(!encoded(attr.first) || attr.first[1] == k_other || attr.first[1] == k_cased) continue;
				if(markup_name(attr.first, buf) == name) return &attr;
			}

			return nullptr;
		}

		// the first attribute with this qualified name, in any namespace
		inline const string_map::value_type* find_qualified(const string_map& attrs, std::string_view name)
		{
			if(encoded(name)) return nullptr;

			for(const auto& attr : attrs)
			{
				if(attr.first == name) return &attr;
				if(encoded(attr.first) && qualified(attr.first) == name) return &attr;
			}

			return nullptr;
		}

		// ns must not be empty
		inline const string_map::value_type* find_local(const string_map& attrs, std::string_view ns, std::string_view name)
		{
			for(const auto& attr : attrs)
			{
				if(encoded(attr.first) && local(attr.first) == name && uri(attr.first) == ns) return &attr;
			}

			return nullptr;
		}

		// what the DOM accepts for a new attribute
		inline bool valid_name(std::string_view name)
		{
			return !name.empty() && name.find_first_of(std::string_view(" \t\n\f\r/=>\0", 9)) == std::string_view::npos;
		}
	} // namespace attr_key

	// The HTML parser gives namespaces only to the known names in SVG and MathML. In an XML document every prefix counts:
	// names all prefixed attributes under root by its xmlns declarations. text is the source, for the case of the names.
	void name_xml_attributes(const std::shared_ptr<element>& root, const std::string& text);
} // namespace yurba::html

#endif // YURBA_HTML_ATTR_KEY_H
