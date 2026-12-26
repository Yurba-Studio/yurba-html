#include "fragment_scan.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace yurba::html
{
	namespace
	{
		enum tag_flag : uint8_t
		{
			tag_known = 0x01,
			tag_special = 0x02,  // "special" in the HTML standard
			tag_closes_p = 0x04, // its start tag closes an open <p>
			tag_void = 0x08,
			tag_heading = 0x10,
			tag_once = 0x20,    // not inside another one
			tag_item = 0x40,    // <li>, <dd> and <dt>, which close the item before
			tag_context = 0x80, // only as the context
		};

		struct tag_entry
		{
				std::string_view name;
				uint8_t flags;
		};

		constexpr uint8_t f_block = tag_known | tag_special | tag_closes_p;
		constexpr uint8_t f_void = tag_known | tag_special | tag_void;

		constexpr tag_entry tag_list[] = {
			{"a", tag_known | tag_once},
			{"abbr", tag_known},
			{"address", f_block},
			{"article", f_block},
			{"aside", f_block},
			{"b", tag_known},
			{"bdi", tag_known},
			{"bdo", tag_known},
			{"big", tag_known},
			{"blockquote", f_block},
			{"body", tag_context},
			{"br", f_void},
			{"button", tag_known | tag_special | tag_once},
			{"center", f_block},
			{"cite", tag_known},
			{"code", tag_known},
			{"data", tag_known},
			{"dd", f_block | tag_item},
			{"del", tag_known},
			{"details", f_block},
			{"dfn", tag_known},
			{"dialog", f_block},
			{"div", f_block},
			{"dl", f_block},
			{"dt", f_block | tag_item},
			{"em", tag_known},
			{"fieldset", f_block},
			{"figcaption", f_block},
			{"figure", f_block},
			{"font", tag_known},
			{"footer", f_block},
			{"form", f_block | tag_once},
			{"h1", f_block | tag_heading},
			{"h2", f_block | tag_heading},
			{"h3", f_block | tag_heading},
			{"h4", f_block | tag_heading},
			{"h5", f_block | tag_heading},
			{"h6", f_block | tag_heading},
			{"header", f_block},
			{"hgroup", f_block},
			{"hr", f_void | tag_closes_p},
			{"i", tag_known},
			{"img", f_void},
			{"input", f_void},
			{"ins", tag_known},
			{"kbd", tag_known},
			{"label", tag_known},
			{"legend", tag_known},
			{"li", f_block | tag_item},
			{"main", f_block},
			{"mark", tag_known},
			{"menu", f_block},
			{"nav", f_block},
			{"ol", f_block},
			{"output", tag_known},
			{"p", f_block},
			{"picture", tag_known},
			{"pre", tag_context},
			{"q", tag_known},
			{"s", tag_known},
			{"samp", tag_known},
			{"section", f_block},
			{"slot", tag_known},
			{"small", tag_known},
			{"source", f_void},
			{"span", tag_known},
			{"strike", tag_known},
			{"strong", tag_known},
			{"sub", tag_known},
			{"summary", f_block},
			{"sup", tag_known},
			{"td", tag_context},
			{"template", tag_context},
			{"th", tag_context},
			{"time", tag_known},
			{"tt", tag_known},
			{"u", tag_known},
			{"ul", f_block},
			{"var", tag_known},
			{"wbr", f_void},
		};

		constexpr size_t tag_slots = 256;

		constexpr size_t tag_hash(std::string_view name)
		{
			size_t h = name.size();
			for(char c : name)
				h = h * 31 + static_cast<unsigned char>(c);

			return (h ^ (h >> 8)) % tag_slots;
		}

		// index + 1 into tag_list, 0: free
		constexpr std::array<uint8_t, tag_slots> make_tag_table()
		{
			std::array<uint8_t, tag_slots> table{};
			for(size_t i = 0; i < std::size(tag_list); i++)
			{
				size_t at = tag_hash(tag_list[i].name);
				while(table[at])
					at = (at + 1) % tag_slots;

				table[at] = static_cast<uint8_t>(i + 1);
			}

			return table;
		}

		constexpr auto tag_table = make_tag_table();

		uint8_t tag_flags(std::string_view name)
		{
			for(size_t at = tag_hash(name); tag_table[at]; at = (at + 1) % tag_slots)
			{
				const tag_entry& tag = tag_list[tag_table[at] - 1];
				if(tag.name == name) return tag.flags;
			}

			// custom elements
			return name.find('-') != std::string_view::npos ? tag_known : 0;
		}

		enum char_class : uint8_t
		{
			c_space = 0x01,
			c_tag = 0x02,  // in a tag's name
			c_attr = 0x04, // in an attribute's name
			c_upper = 0x08,
			c_text_stop = 0x10, // ends a run of plain text
			c_bare_stop = 0x20, // ends or spoils a value without quotes
			c_alnum = 0x40,
			c_value_stop = 0x80, // a quote, or what a value needs a closer look for
		};

		constexpr std::array<uint8_t, 256> make_char_table()
		{
			std::array<uint8_t, 256> table{};
			for(int c = '0'; c <= '9'; c++)
				table[c] = c_tag | c_attr | c_alnum;
			for(int c = 'a'; c <= 'z'; c++)
				table[c] = c_tag | c_attr | c_alnum;
			for(int c = 'A'; c <= 'Z'; c++)
				table[c] = c_tag | c_attr | c_alnum | c_upper;

			table['-'] = c_tag | c_attr;
			for(char c : {'_', ':', '.', '@'})
				table[c] = c_attr;

			for(char c : {' ', '\t', '\n', '\f'})
				table[c] = c_space | c_bare_stop;
			for(char c : {'<', '&', '\0', '\r'})
				table[c] |= c_text_stop | c_bare_stop;
			for(char c : {'"', '\'', '&', '\0', '\r'})
				table[c] |= c_value_stop;
			for(char c : {'>', '"', '\'', '=', '`'})
				table[c] |= c_bare_stop;

			return table;
		}

		constexpr auto char_table = make_char_table();

		bool is(char c, uint8_t what)
		{
			return (char_table[static_cast<unsigned char>(c)] & what) != 0;
		}

		void append_utf8(std::string& out, uint32_t c)
		{
			if(c < 0x80)
			{
				out += static_cast<char>(c);
				return;
			}

			if(c < 0x800)
			{
				out += static_cast<char>(0xC0 | (c >> 6));
			}
			else
			{
				if(c < 0x10000)
				{
					out += static_cast<char>(0xE0 | (c >> 12));
				}
				else
				{
					out += static_cast<char>(0xF0 | (c >> 18));
					out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
				}

				out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
			}

			out += static_cast<char>(0x80 | (c & 0x3F));
		}

		struct open_tag
		{
				std::string_view name;
				uint8_t flags;
		};

		struct scanner
		{
				std::string_view html;
				fragment_items& out;
				size_t at = 0;
				std::vector<open_tag> stack;
				int open_p = 0;

				// the rows of a list repeat their tags, which are not read again
				struct known_tag
				{
						std::string_view written;
						fragment_item item;
						uint8_t flags;
				};

				std::array<known_tag, 32> known{};

				bool run(std::string_view context);
				bool text();
				bool comment();
				bool start_tag();
				bool read_start_tag(known_tag& tag);
				known_tag* known_slot();
				bool end_tag();
				bool attribute();
				bool quoted_value(std::string_view& value);
				bool bare_value(std::string_view& value);
				bool reference(bool in_attribute);
				bool allowed_here(std::string_view name, uint8_t flags) const;

				std::string_view name(uint8_t chars);

				char peek(size_t ahead = 0) const { return at + ahead < html.size() ? html[at + ahead] : '\0'; }

				void skip_spaces()
				{
					while(at < html.size() && is(html[at], c_space))
						at++;
				}

				// once for all of it, so that it never moves: nothing is longer decoded than written
				std::string& decoded()
				{
					if(out.decoded.capacity() < html.size()) out.decoded.reserve(html.size());
					return out.decoded;
				}
		};

		std::string_view scanner::name(uint8_t chars)
		{
			const size_t from = at;
			bool upper = false;
			for(; at < html.size() && is(html[at], chars); at++)
				upper = upper || is(html[at], c_upper);

			const std::string_view written = html.substr(from, at - from);
			if(!upper) return written;

			std::string& buf = decoded();
			const size_t start = buf.size();
			for(char c : written)
				buf += is(c, c_upper) ? static_cast<char>(c + 32) : c;

			return std::string_view(buf).substr(start);
		}

		// at a '&'; false: not a simple one
		bool scanner::reference(bool in_attribute)
		{
			std::string& buf = decoded();
			size_t end = at + 1;

			if(end < html.size() && html[end] == '#')
			{
				end++;
				const bool hex = end < html.size() && (html[end] == 'x' || html[end] == 'X');
				if(hex) end++;

				uint32_t code = 0;
				const size_t digits = end;
				for(; end < html.size() && is(html[end], c_alnum); end++)
				{
					const char c = html[end];
					const uint32_t digit = c <= '9' ? c - '0' : (c | 32) - 'a' + 10;
					if(digit >= (hex ? 16u : 10u) || end - digits >= 7) return false;

					code = code * (hex ? 16 : 10) + digit;
				}

				if(end == digits || end >= html.size() || html[end] != ';') return false;
				if(code < 0x20 || (code >= 0x7F && code < 0xA0) || (code >= 0xD800 && code < 0xE000) || code > 0x10FFFF) return false;

				append_utf8(buf, code);
				at = end + 1;
				return true;
			}

			while(end < html.size() && is(html[end], c_alnum))
				end++;

			const std::string_view word = html.substr(at + 1, end - at - 1);
			const char next = end < html.size() ? html[end] : '\0';

			// "a & b"; "?a=1&b=2" is no reference either, but only in an attribute
			if(word.empty() || (in_attribute && next == '='))
			{
				buf.append(html.substr(at, end - at));
				at = end;
				return true;
			}

			if(next != ';') return false;

			if(word == "amp")
				buf += '&';
			else if(word == "lt")
				buf += '<';
			else if(word == "gt")
				buf += '>';
			else if(word == "quot")
				buf += '"';
			else if(word == "apos")
				buf += '\'';
			else if(word == "nbsp")
				buf += "\xC2\xA0";
			else
				return false;

			at = end + 1;
			return true;
		}

		bool scanner::text()
		{
			const size_t from = at;
			while(at < html.size() && !is(html[at], c_text_stop))
				at++;

			std::string_view text = html.substr(from, at - from);
			if(peek() == '&')
			{
				std::string& buf = decoded();
				const size_t start = buf.size();
				buf += text;

				while(peek() == '&')
				{
					if(!reference(false)) return false;

					const size_t plain = at;
					while(at < html.size() && !is(html[at], c_text_stop))
						at++;

					buf += html.substr(plain, at - plain);
				}

				text = std::string_view(buf).substr(start);
			}

			// a null or a CR
			if(at < html.size() && html[at] != '<') return false;

			out.items.push_back({fragment_item::text, text});
			return true;
		}

		// at "<!"
		bool scanner::comment()
		{
			if(!html.substr(at).starts_with("<!--")) return false;

			const size_t from = at + 4;
			const size_t end = html.find("--", from);
			if(end == std::string_view::npos || end + 2 >= html.size() || html[end + 2] != '>') return false;

			const std::string_view text = html.substr(from, end - from);
			if(text.starts_with('>') || text.starts_with("->")) return false;
			if(text.find_first_of(std::string_view("\0\r", 2)) != std::string_view::npos) return false;

			out.items.push_back({fragment_item::comment, text});
			at = end + 3;
			return true;
		}

		// at the opening quote
		bool scanner::quoted_value(std::string_view& value)
		{
			const char quote = html[at++];
			size_t plain = at;
			size_t start = 0;
			bool copied = false;

			while(true)
			{
				while(at < html.size() && !is(html[at], c_value_stop))
					at++;

				if(at >= html.size() || html[at] == '\0' || html[at] == '\r') return false;
				if(html[at] == quote) break;

				if(html[at] != '&')
				{
					at++; // the other quote
					continue;
				}

				std::string& buf = decoded();
				if(!copied) start = buf.size();
				copied = true;

				buf += html.substr(plain, at - plain);
				if(!reference(true)) return false;
				plain = at;
			}

			value = html.substr(plain, at - plain);
			if(copied)
			{
				out.decoded += value;
				value = std::string_view(out.decoded).substr(start);
			}

			at++;
			return true;
		}

		bool scanner::bare_value(std::string_view& value)
		{
			const size_t from = at;
			while(at < html.size() && !is(html[at], c_bare_stop))
				at++;

			value = html.substr(from, at - from);
			return !value.empty() && (is(peek(), c_space) || peek() == '>');
		}

		bool scanner::attribute()
		{
			fragment_attr attr;
			attr.name = name(c_attr);

			// xmlns, xml:lang, xlink:href
			if(attr.name.empty() || attr.name.starts_with("xml") || attr.name.starts_with("xlink")) return false;

			for(size_t i = out.items.back().first_attr; i < out.attrs.size(); i++)
			{
				if(out.attrs[i].name == attr.name) return false;
			}

			skip_spaces();
			if(peek() == '=')
			{
				at++;
				skip_spaces();

				const bool quoted = peek() == '"' || peek() == '\'';
				if(!(quoted ? quoted_value(attr.value) : bare_value(attr.value))) return false;
				if(!is(peek(), c_space) && peek() != '>' && peek() != '/') return false;
			}

			// Cloudflare's hidden e-mail addresses are decoded by the full path
			if(attr.name == "data-cfemail" || attr.value.find("/cdn-cgi/") != std::string_view::npos) return false;

			out.attrs.push_back(attr);
			return true;
		}

		// false: its start tag would close something, or be dropped
		bool scanner::allowed_here(std::string_view name, uint8_t flags) const
		{
			if((flags & tag_closes_p) && open_p) return false;
			if((flags & tag_heading) && !stack.empty() && (stack.back().flags & tag_heading)) return false;

			if((flags & tag_once) && std::any_of(stack.begin(), stack.end(), [&](const open_tag& tag) { return tag.name == name; }))
				return false;

			if(flags & tag_item)
			{
				for(auto tag = stack.rbegin(); tag != stack.rend(); ++tag)
				{
					if(tag->flags & tag_item) return false;
					if((tag->flags & tag_special) && tag->name != "address" && tag->name != "div" && tag->name != "p") break;
				}
			}

			return true;
		}

		// by the first characters after "<"; null near the end
		scanner::known_tag* scanner::known_slot()
		{
			uint64_t text[2];
			if(html.size() - at <= sizeof(text)) return nullptr;

			memcpy(text, html.data() + at + 1, sizeof(text));
			const uint64_t mixed = (text[0] ^ (text[1] * 0x9E3779B97F4A7C15ull)) * 0xFF51AFD7ED558CCDull;
			return &known[mixed >> 59];
		}

		// all of it, at "<" and a letter; its item is the last one then
		bool scanner::read_start_tag(known_tag& tag)
		{
			const size_t from = at++;
			const std::string_view tag_name = name(c_tag);
			tag.flags = tag_flags(tag_name);
			if(!(tag.flags & tag_known)) return false;
			if(!is(peek(), c_space) && peek() != '>' && peek() != '/') return false;

			out.items.push_back({fragment_item::open, tag_name, static_cast<uint32_t>(out.attrs.size())});
			while(true)
			{
				skip_spaces();
				if(at >= html.size()) return false;
				if(html[at] == '>') break;

				if(html[at] == '/')
				{
					if(peek(1) != '>') return false;
					at++;
					break;
				}

				if(!attribute()) return false;
			}

			fragment_item& item = out.items.back();
			item.attr_count = static_cast<uint32_t>(out.attrs.size()) - item.first_attr;
			at++;

			tag.item = item;
			tag.written = html.substr(from, at - from);
			return true;
		}

		bool scanner::start_tag()
		{
			known_tag* slot = known_slot();
			known_tag read;
			if(slot && !slot->written.empty() && html.substr(at).starts_with(slot->written))
			{
				at += slot->written.size();
				out.items.push_back(slot->item);
			}
			else
			{
				if(!read_start_tag(read)) return false;

				if(slot)
					*slot = read;
				else
					slot = &read;
			}

			const std::string_view tag = slot->item.text_or_tag;
			const uint8_t flags = slot->flags;
			if(!allowed_here(tag, flags)) return false;

			if(flags & tag_void)
			{
				out.items.push_back({fragment_item::close, tag});
				return true;
			}

			// far below the depth at which either parser flattens the tree
			if(stack.size() >= 256) return false;

			stack.push_back({tag, flags});
			if(tag == "p") open_p++;
			return true;
		}

		// at "</"
		bool scanner::end_tag()
		{
			if(stack.empty()) return false;

			at += 2;
			const std::string_view tag = stack.back().name;
			if(html.substr(at).starts_with(tag))
				at += tag.size();
			else if(name(c_tag) != tag) // in capitals
				return false;

			if(peek() != '>') return false;

			at++;
			stack.pop_back();
			if(tag == "p") open_p--;

			out.items.push_back({fragment_item::close, tag});
			return true;
		}

		bool scanner::run(std::string_view context)
		{
			const uint8_t flags = tag_flags(context);
			if(!(flags & (tag_known | tag_context)) || (flags & tag_void)) return false;

			// a <form> in a <form> is dropped
			const bool in_form = context == "form";

			out.items.reserve(html.size() / 16 + 4);
			out.attrs.reserve(html.size() / 32 + 4);

			while(at < html.size())
			{
				bool ok;
				if(html[at] != '<')
				{
					ok = text();
				}
				else if(peek(1) == '/')
				{
					ok = end_tag();
				}
				else if(peek(1) == '!')
				{
					ok = comment();
				}
				else
				{
					ok = is(peek(1), c_alnum) && peek(1) > '9' && start_tag();
					if(ok && in_form && out.items.back().text_or_tag == "form") return false;
				}

				if(!ok) return false;
			}

			return stack.empty();
		}
	} // namespace

	bool scan_fragment(std::string_view context, std::string_view html, fragment_items& out)
	{
		return scanner{html, out}.run(context);
	}
} // namespace yurba::html
