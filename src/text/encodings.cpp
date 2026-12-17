#include "html.h"
#include "os_types.h"
#include "utf8_strings.h"
#include "encodings.h"
#include <lexbor/encoding/encoding.h>
#include <cstring>
#include <exception>
#include <iterator>

#define out
#define inout

// The sniffing follows HTML's parsing section.
namespace yurba::html
{
	namespace
	{
		// ours from lexbor's, by the order of lxb_encoding_t
		const encoding from_lexbor[] = {encoding::null,         encoding::null,           encoding::null,          encoding::big5,
		                                encoding::euc_jp,       encoding::euc_kr,         encoding::gbk,           encoding::ibm866,
		                                encoding::iso_2022_jp,  encoding::iso_8859_10,    encoding::iso_8859_13,   encoding::iso_8859_14,
		                                encoding::iso_8859_15,  encoding::iso_8859_16,    encoding::iso_8859_2,    encoding::iso_8859_3,
		                                encoding::iso_8859_4,   encoding::iso_8859_5,     encoding::iso_8859_6,    encoding::iso_8859_7,
		                                encoding::iso_8859_8,   encoding::iso_8859_8_i,   encoding::koi8_r,        encoding::koi8_u,
		                                encoding::shift_jis,    encoding::utf_16be,       encoding::utf_16le,      encoding::utf_8,
		                                encoding::gb18030,      encoding::macintosh,      encoding::replacement,   encoding::windows_1250,
		                                encoding::windows_1251, encoding::windows_1252,   encoding::windows_1253,  encoding::windows_1254,
		                                encoding::windows_1255, encoding::windows_1256,   encoding::windows_1257,  encoding::windows_1258,
		                                encoding::windows_874,  encoding::x_mac_cyrillic, encoding::x_user_defined};
		static_assert(std::size(from_lexbor) == LXB_ENCODING_LAST_ENTRY);

		lxb_encoding_t to_lexbor(encoding coding)
		{
			for(size_t i = 0; i < std::size(from_lexbor); i++)
				if(from_lexbor[i] == coding) return lxb_encoding_t(i);
			return LXB_ENCODING_UTF_8;
		}
	} // namespace

	encoding bom_sniff(const std::string& str)
	{
		if(str.starts_with("\xEF\xBB\xBF")) return encoding::utf_8;
		if(str.starts_with("\xFE\xFF")) return encoding::utf_16be;
		if(str.starts_with("\xFF\xFE")) return encoding::utf_16le;
		return encoding::null;
	}

	void decode_stylesheet(std::string& text)
	{
		encoding bom = bom_sniff(text);
		if(bom != encoding::null)
		{
			text = decode(std::move(text), bom);
			if(text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
			return;
		}

		const char prefix[] = "@charset \"";
		const size_t len = sizeof(prefix) - 1;
		if(text.compare(0, len, prefix) != 0) return;

		size_t end = text.find('"', len);
		if(end == std::string::npos || end + 1 >= text.size() || text[end + 1] != ';') return;

		encoding coding = get_encoding(text.substr(len, end - len));
		// a style sheet that matched the ASCII prefix isn't UTF-16
		if(coding == encoding::null || coding == encoding::utf_8 || coding == encoding::utf_16le || coding == encoding::utf_16be) return;

		text = decode(std::move(text), coding);
	}

	// a BOM wins over coding and is dropped; bad input becomes U+FFFD
	void decode(std::string input, encoding coding, std::string& output)
	{
		encoding bom = bom_sniff(input);
		size_t start = 0;
		if(bom != encoding::null)
		{
			coding = bom;
			start = bom == encoding::utf_8 ? 3 : 2;
		}
		if(coding == encoding::null) coding = encoding::utf_8;

		lxb_codepoint_t buf[4096];
		lxb_encoding_decode_t ctx;
		lxb_encoding_decode_init(&ctx, lxb_encoding_data(to_lexbor(coding)), buf, std::size(buf));
		static const lxb_codepoint_t replacement = 0xFFFD;
		lxb_encoding_decode_replace_set(&ctx, &replacement, 1);

		output.reserve(output.size() + input.size() - start);

		const auto flush = [&]
		{
			for(size_t i = 0; i < lxb_encoding_decode_buf_used(&ctx); i++)
				append_char(output, int(buf[i]));
			lxb_encoding_decode_buf_used_set(&ctx, 0);
		};

		const lxb_char_t* p = (const lxb_char_t*) input.data() + start;
		const lxb_char_t* end = (const lxb_char_t*) input.data() + input.size();
		while(ctx.encoding_data->decode(&ctx, &p, end) == LXB_STATUS_SMALL_BUFFER)
			flush();
		flush();

		if(lxb_encoding_decode_finish(&ctx) == LXB_STATUS_SMALL_BUFFER)
		{
			flush();
			lxb_encoding_decode_finish(&ctx);
		}
		flush();
	}

	std::string decode(std::string input, encoding coding)
	{
		std::string output;
		decode(std::move(input), coding, output);
		return output;
	}

	const char* encoding_name(encoding coding)
	{
		switch(coding)
		{
		case encoding::utf_8:
			return "utf-8";
		case encoding::ibm866:
			return "ibm866";
		case encoding::iso_8859_2:
			return "iso-8859-2";
		case encoding::iso_8859_3:
			return "iso-8859-3";
		case encoding::iso_8859_4:
			return "iso-8859-4";
		case encoding::iso_8859_5:
			return "iso-8859-5";
		case encoding::iso_8859_6:
			return "iso-8859-6";
		case encoding::iso_8859_7:
			return "iso-8859-7";
		case encoding::iso_8859_8:
			return "iso-8859-8";
		case encoding::iso_8859_8_i:
			return "iso-8859-8-i";
		case encoding::iso_8859_10:
			return "iso-8859-10";
		case encoding::iso_8859_13:
			return "iso-8859-13";
		case encoding::iso_8859_14:
			return "iso-8859-14";
		case encoding::iso_8859_15:
			return "iso-8859-15";
		case encoding::iso_8859_16:
			return "iso-8859-16";
		case encoding::koi8_r:
			return "koi8-r";
		case encoding::koi8_u:
			return "koi8-u";
		case encoding::macintosh:
			return "macintosh";
		case encoding::windows_874:
			return "windows-874";
		case encoding::windows_1250:
			return "windows-1250";
		case encoding::windows_1251:
			return "windows-1251";
		case encoding::windows_1252:
			return "windows-1252";
		case encoding::windows_1253:
			return "windows-1253";
		case encoding::windows_1254:
			return "windows-1254";
		case encoding::windows_1255:
			return "windows-1255";
		case encoding::windows_1256:
			return "windows-1256";
		case encoding::windows_1257:
			return "windows-1257";
		case encoding::windows_1258:
			return "windows-1258";
		case encoding::x_mac_cyrillic:
			return "x-mac-cyrillic";
		case encoding::gbk:
			return "gbk";
		case encoding::gb18030:
			return "gb18030";
		case encoding::big5:
			return "big5";
		case encoding::euc_jp:
			return "euc-jp";
		case encoding::iso_2022_jp:
			return "iso-2022-jp";
		case encoding::shift_jis:
			return "shift_jis";
		case encoding::euc_kr:
			return "euc-kr";
		case encoding::replacement:
			return "replacement";
		case encoding::utf_16be:
			return "utf-16be";
		case encoding::utf_16le:
			return "utf-16le";
		case encoding::x_user_defined:
			return "x-user-defined";
		default:
			return "";
		}
	}

	const char* encoding_title(encoding coding)
	{
		if(coding == encoding::null) return "UTF-8";
		return (const char*) lxb_encoding_data(to_lexbor(coding))->name;
	}

	encoding get_encoding(std::string label)
	{
		const lxb_encoding_data_t* data = lxb_encoding_data_by_pre_name((const lxb_char_t*) label.data(), label.size());
		return data ? from_lexbor[data->encoding] : encoding::null;
	}

	const size_t EOL = std::string::npos;

	encoding extract_encoding_from_meta_element(std::string s)
	{
		lcase(s);
		size_t pos = 0;

	loop:
		pos = s.find("charset", pos);
		if(pos == EOL)
		{
			return encoding::null;
		}

		pos += strlen("charset");
		while(is_whitespace(s[pos]))
		{
			pos++;
		}

		if(s[pos] != '=')
		{
			goto loop;
		}

		pos++;
		while(is_whitespace(s[pos]))
		{
			pos++;
		}

		size_t end;
		if((s[pos] == '"' && (end = s.find('"', pos + 1)) != EOL) || (s[pos] == '\'' && (end = s.find('\'', pos + 1)) != EOL))
		{
			return get_encoding(s.substr(pos + 1, end - pos - 1));
		}

		if(s[pos] == '"' || s[pos] == '\'' || s[pos] == 0)
		{
			return encoding::null;
		}

		end = s.find_first_of(" \n\r\f\t;", pos + 1);
		return get_encoding(s.substr(pos, end - pos));
	}

	// the prescan looks at the first 1024 bytes only
	bool end_condition(int index)
	{
		return index >= 1024;
	}

	struct abort_prescan_exception : public std::exception
	{
			const char* what() const noexcept override { return "abort prescan"; }
	};

	void increment(int& index, const std::string& str)
	{
		index++;
		if(index >= static_cast<int>(str.size()) || end_condition(index))
		{
			throw abort_prescan_exception();
		}
	}

	bool prescan_get_attribute(const std::string& str, inout int& index, out std::string& name, out std::string& value)
	{
		while(is_whitespace(str[index]) || str[index] == '/')
		{
			increment(index, str);
		}

		if(str[index] == '>')
		{
			return false;
		}

		name = value = "";

	step_4:
		if(str[index] == '=' && name != "")
		{
			increment(index, str);
			goto process_value;
		}
		else if(is_whitespace(str[index]))
		{
			goto spaces;
		}
		else if(str[index] == '/' || str[index] == '>')
		{
			return true;
		}
		else
		{
			name += static_cast<char>(lowcase(str[index]));
		}

		increment(index, str);
		goto step_4;

	spaces:
		while(is_whitespace(str[index]))
		{
			increment(index, str);
		}

		if(str[index] != '=')
		{
			return true;
		}

		increment(index, str);

	process_value:
		while(is_whitespace(str[index]))
		{
			increment(index, str);
		}

		if(str[index] == '"' || str[index] == '\'')
		{
			char b = str[index];

		quote_loop:
			increment(index, str);
			if(str[index] == b)
			{
				increment(index, str);
				return true;
			}

			value += static_cast<char>(lowcase(str[index]));
			goto quote_loop;
		}
		else if(str[index] == '>')
		{
			return true;
		}
		else
		{
			value += static_cast<char>(lowcase(str[index]));
		}

	step_11:
		if(is_whitespace(str[index]) || str[index] == '>')
		{
			return true;
		}
		else
		{
			value += static_cast<char>(lowcase(str[index]));
		}

		increment(index, str);
		goto step_11;
	}

	encoding prescan_a_byte_stream_to_determine_its_encoding(const std::string& str)
	{
		int index = 0;

		// UTF-16 XML declarations
		if(match(str, index, {"<\0?\0x\0", 6}))
		{
			return encoding::utf_16le;
		}
		if(match(str, index, {"\0<\0?\0x", 6}))
		{
			return encoding::utf_16be;
		}

	loop:
		if(match(str, index, "<!--"))
		{
			index = static_cast<int>(str.find("-->", index));
			if(index == -1 || end_condition(index))
			{
				throw abort_prescan_exception();
			}
			index += 2; // next_byte adds the third
		}
		else if(match_i(str, index, "<meta") && (is_whitespace(str[index + 5]) || str[index + 5] == '/'))
		{
			index += 5;

			string_vector attribute_list;
			bool got_pragma = false;
			int need_pragma = -1; // -1 for the spec's null, else true or false
			encoding charset = encoding::null;

		attributes:
			std::string attr_name;
			std::string attr_value;
			if(!prescan_get_attribute(str, index, attr_name, attr_value))
			{
				goto processing;
			}

			if(contains(attribute_list, attr_name))
			{
				goto attributes;
			}

			attribute_list.push_back(attr_name);

			if(attr_name == "http-equiv" && attr_value == "content-type")
			{
				got_pragma = true;
			}
			else if(attr_name == "content")
			{
				auto encoding = extract_encoding_from_meta_element(attr_value);
				if(encoding != encoding::null && charset == encoding::null)
				{
					charset = encoding;
					need_pragma = true;
				}
			}
			else if(attr_name == "charset")
			{
				charset = get_encoding(attr_value);
				need_pragma = false;
			}

			goto attributes;

		processing:
			if(need_pragma == -1)
			{
				goto next_byte;
			}

			if(need_pragma == static_cast<int>(true) && !got_pragma)
			{
				goto next_byte;
			}

			if(charset == encoding::null)
			{
				goto next_byte;
			}

			if(charset == encoding::utf_16be || charset == encoding::utf_16le)
			{
				charset = encoding::utf_8;
			}

			if(charset == encoding::x_user_defined)
			{
				charset = encoding::windows_1252;
			}

			return charset;
		}
		else if((str[index] == '<' && str[index + 1] == '/' && is_letter(str[index + 2])) ||
		        (str[index] == '<' && is_letter(str[index + 1])))
		{
			index = static_cast<int>(str.find_first_of(" \t\r\n\f>", index));
			if(index == -1 || end_condition(index))
			{
				throw abort_prescan_exception();
			}

			std::string tmp;
			while(prescan_get_attribute(str, index, tmp, tmp))
			{
			}

			goto next_byte;
		}
		else if(str[index] == '<' && is_one_of(str[index + 1], '!', '/', '?'))
		{
			index = static_cast<int>(str.find('>', index));
			if(index == -1 || end_condition(index))
			{
				throw abort_prescan_exception();
			}
		}

	next_byte:
		increment(index, str);
		goto loop;
	}

	encoding get_xml_encoding(const std::string& str)
	{
		int index = 0;
		if(!match(str, index, "<?xml"))
		{
			return encoding::null;
		}

		// the spec never uses xmlDeclarationEnd after this check
		if(str.find('>', index) == std::string::npos)
		{
			return encoding::null;
		}

		index = static_cast<int>(str.find("encoding", index));
		if(index == -1)
		{
			return encoding::null;
		}

		index += static_cast<int>(strlen("encoding"));
		while(index < static_cast<int>(str.size()) && static_cast<byte>(str[index]) <= 0x20)
		{
			index++;
		}

		if(str[index] != '=')
		{
			return encoding::null;
		}

		index++;
		while(index < static_cast<int>(str.size()) && static_cast<byte>(str[index]) <= 0x20)
		{
			index++;
		}

		char q = str[index];
		if(q != '"' && q != '\'')
		{
			return encoding::null;
		}

		index++;
		size_t end = str.find(q, index);
		if(end == std::string::npos)
		{
			return encoding::null;
		}

		std::string potentialEncoding = str.substr(index, end - index);
		for(byte ch : potentialEncoding)
		{
			if(ch <= 0x20)
			{
				return encoding::null;
			}
		}

		encoding encoding = get_encoding(potentialEncoding);
		if(encoding == encoding::utf_16be || encoding == encoding::utf_16le)
		{
			encoding = encoding::utf_8;
		}

		return encoding;
	}

	encoding prescan_for_encoding(const std::string& str)
	{
		try
		{
			return prescan_a_byte_stream_to_determine_its_encoding(str);
		}
		catch(abort_prescan_exception&)
		{
			return get_xml_encoding(str);
		}
	}

	void encoding_sniffing_algorithm(estring& str)
	{
		encoding encoding = bom_sniff(str);
		if(encoding != encoding::null)
		{
			str.encoding = encoding;
			str.confidence = confidence::certain;
			return;
		}

		// an encoding from HTTP comes in with confidence certain
		if(str.encoding != encoding::null && str.confidence == confidence::certain)
		{
			return;
		}

		encoding = prescan_for_encoding(str);
		if(encoding != encoding::null)
		{
			str.encoding = encoding;
			str.confidence = confidence::tentative;
			return;
		}

		// tentative: a later <meta> charset replaces it
		if(str.encoding == encoding::null)
		{
			str.encoding = encoding::utf_8;
			str.confidence = confidence::tentative;
		}
	}

} // namespace yurba::html
