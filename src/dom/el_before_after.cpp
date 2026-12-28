#include "html.h"
#include "el_before_after.h"
#include "document.h"
#include "el_text.h"
#include "el_space.h"
#include "el_image.h"
#include "utf8_strings.h"
#include <algorithm>

yurba::html::el_before_after_base::el_before_after_base(const std::shared_ptr<document>& doc, bool before) : html_tag(doc)
{
	m_tag = before ? __tag_before_ : __tag_after_;
}

// quotes is "auto" or \x1f-separated strings; deeper levels reuse the last pair
static std::string quote_text(const yurba::html::element* el, bool open, int depth)
{
	const std::string& quotes = el->css().extra().quotes;
	if(quotes == "none") return "";

	std::vector<std::string> list;
	if(quotes == "auto")
	{
		std::string lang;
		for(auto e = el->parent(); e && lang.empty(); e = e->parent())
		{
			if(const char* l = e->get_attr("lang")) lang = l;
		}

		yurba::html::lcase(lang);
		lang = lang.substr(0, lang.find('-'));

		if(lang == "ru" || lang == "uk" || lang == "be")
			list = {"\u00AB", "\u00BB", "\u201E", "\u201C"};
		else if(lang == "de" || lang == "cs" || lang == "sk")
			list = {"\u201E", "\u201C", "\u201A", "\u2018"};
		else if(lang == "fr")
			list = {"\u00AB\u00A0", "\u00A0\u00BB", "\u201C", "\u201D"};
		else if(lang == "pl" || lang == "nl")
			list = {"\u201E", "\u201D", "\u00AB", "\u00BB"};
		else if(lang == "ja" || lang == "zh")
			list = {"\u300C", "\u300D", "\u300E", "\u300F"};
		else
			list = {"\u201C", "\u201D", "\u2018", "\u2019"};
	}
	else
	{
		for(size_t pos = 0; pos < quotes.size();)
		{
			size_t end = quotes.find('\x1f', pos);
			if(end == std::string::npos) end = quotes.size();

			list.push_back(quotes.substr(pos, end - pos));
			pos = end + 1;
		}
	}

	if(list.size() < 2) return "";

	size_t pair = std::min((size_t) std::max(depth, 0), list.size() / 2 - 1);
	return list[pair * 2 + (open ? 0 : 1)];
}

void yurba::html::el_before_after_base::fill_quotes()
{
	if(m_quotes.empty()) return;

	// depth counts enclosing <q> elements only, not earlier quotes
	int depth = 0;
	if(auto p = parent())
	{
		for(auto a = p->parent(); a; a = a->parent())
		{
			if(a->tag() == _q_) depth++;
		}
	}

	for(auto& [weak, open] : m_quotes)
	{
		if(auto t = std::dynamic_pointer_cast<el_text>(weak.lock())) t->set_text(quote_text(this, open, depth));
	}
}

void yurba::html::el_before_after_base::compute_styles(bool recursive)
{
	html_tag::compute_styles(recursive);
	fill_quotes();

	if(!has_content()) css_w().set_display(display_none);
}

bool yurba::html::el_before_after_base::has_content() const
{
	const auto& content = m_style.get_property(_content_);
	if(!content.is<std::string>()) return false;

	const auto& str = content.get<std::string>();
	return !str.empty() && str != "normal" && str != "none";
}

void yurba::html::el_before_after_base::add_style(const style& style)
{
	m_rules_known = false;
	html_tag::add_style(style);
	add_content(style);
}

void yurba::html::el_before_after_base::add_rule(const std::shared_ptr<style>& rule, bool own_tree)
{
	if(own_tree)
		m_rules.push_back(rule);
	else
		m_rules_known = false;

	queue_style(rule);
	add_content(*rule);
}

void yurba::html::el_before_after_base::refresh_styles(bool recursive)
{
	forget_rules();
	html_tag::refresh_styles(recursive);
}

void yurba::html::el_before_after_base::forget_rules()
{
	m_rules.clear();
	m_rules_known = true;
}

void yurba::html::el_before_after_base::take_rules(const el_before_after_base& src)
{
	m_rules = src.m_rules;
	m_rules_known = src.m_rules_known;
}

void yurba::html::el_before_after_base::add_content(const style& style)
{
	elements_list children(m_children.begin(), m_children.end());
	auto quotes = std::move(m_quotes);
	auto counters = std::move(m_counters);

	m_children.clear();
	m_quotes.clear();
	m_counters.clear();

	const auto& content_property = style.get_property(_content_);
	if(content_property.is<std::string>() && !content_property.get<std::string>().empty())
	{
		const auto& str = content_property.get<std::string>();
		auto idx = css_values(content_property_strings).value_index(str);
		if(idx.has_value())
		{
			add_keywords(str);
		}
		else
		{
			std::string fnc;
			std::string::size_type i = 0;
			while(i < str.length() && i != std::string::npos)
			{
				if(str.at(i) == '"' || str.at(i) == '\'')
				{
					auto chr = str.at(i);

					add_keywords(fnc);
					fnc.clear();
					i++;

					// the quote that ends the string is not one behind a backslash
					std::string::size_type pos = i;
					while(pos < str.length() && str[pos] != chr)
						pos += str[pos] == '\\' ? 2 : 1;

					if(pos >= str.length()) pos = std::string::npos;

					std::string txt;
					if(pos == std::string::npos)
					{
						txt = str.substr(i);
						i = std::string::npos;
					}
					else
					{
						txt = str.substr(i, pos - i);
						i = pos + 1;
					}

					add_text(txt);
				}
				else if(str.at(i) == '(')
				{
					i++;
					yurba::html::trim(fnc);
					yurba::html::lcase(fnc);

					std::string::size_type pos = str.find(')', i);
					std::string params;
					if(pos == std::string::npos)
					{
						params = str.substr(i);
						i = std::string::npos;
					}
					else
					{
						params = str.substr(i, pos - i);
						i = pos + 1;
					}

					add_function(fnc, params);
					fnc.clear();
				}
				else
				{
					if(isspace((unsigned char) str.at(i)))
					{
						add_keywords(fnc);
						fnc.clear();
					}

					fnc += str.at(i);
					i++;
				}
			}

			add_keywords(fnc);
		}
	}

	if(m_children.empty())
	{
		for(const auto& child : children)
			m_children.push_back(child);

		m_quotes = std::move(quotes);
		m_counters = std::move(counters);
	}
}

// adds what the escape at txt[i], a backslash, stands for; i moves to its last character
void yurba::html::el_before_after_base::add_escape(const std::string& txt, size_t& i, std::string& out)
{
	// an escape is up to six hex digits ("\002022" as well as "\2022"), or any other character for itself
	size_t digits = 0;
	while(digits < 6 && i + 1 + digits < txt.size() && isxdigit(static_cast<unsigned char>(txt[i + 1 + digits])))
		digits++;

	if(digits)
	{
		out += convert_escape(txt.substr(i + 1, digits).c_str());
		i += digits;

		// one whitespace after a hex escape ends it and isn't content
		if(i + 1 < txt.size() && isspace(static_cast<unsigned char>(txt[i + 1]))) i++;
	}
	else if(i + 1 < txt.size())
	{
		// a line break after the backslash continues the string
		if(txt[++i] != '\n') out += txt[i];
	}
}

void yurba::html::el_before_after_base::add_text(const std::string& txt)
{
	std::string word;
	auto flush_word = [&]
	{
		if(word.empty()) return;

		element::ptr el = std::make_shared<el_text>(word.c_str(), get_document());
		appendChild(el);
		word.clear();
	};

	for(size_t i = 0; i < txt.size(); i++)
	{
		const char chr = txt[i];
		if(chr == '\\')
		{
			add_escape(txt, i, word);
			continue;
		}

		if(isspace(static_cast<unsigned char>(chr)))
		{
			flush_word();
			word += chr;
			element::ptr el = std::make_shared<el_space>(word.c_str(), get_document());
			appendChild(el);
			word.clear();
		}
		else
		{
			word += chr;
		}
	}

	flush_word();
}

void yurba::html::el_before_after_base::add_keywords(const std::string& words)
{
	string_vector list;
	split_string(words, list, " \t\n");

	for(auto& w : list)
	{
		lcase(w);
		if(w == "open-quote" || w == "close-quote")
		{
			auto el = std::make_shared<el_text>("", get_document());
			appendChild(el);
			m_quotes.emplace_back(el, w == "open-quote");
		}
	}
}

static int counter_style_of(std::string style)
{
	yurba::html::trim(style);
	yurba::html::lcase(style);
	if(style.empty()) return yurba::html::list_style_type_decimal;

	auto index = yurba::html::css_values(yurba::html::list_style_type_strings).value_index(style);
	return index ? *index : yurba::html::list_style_type_decimal;
}

// The text stays empty here: the value comes from the whole tree (document::update_counters).
void yurba::html::el_before_after_base::add_counter(const std::string& params, bool all)
{
	string_vector parts;
	split_string(params, parts, ",", "", "\"'");

	for(auto& part : parts)
		trim(part);

	const size_t style_at = all ? 2 : 1;
	if(parts.size() < style_at || parts[0].empty()) return;

	counter_text counter;
	counter.name = _id(parts[0]);
	counter.all = all;
	counter.style = counter_style_of(parts.size() > style_at ? parts[style_at] : std::string());

	if(all)
	{
		std::string quoted = parts[1];
		if(quoted.size() >= 2 && (quoted[0] == '"' || quoted[0] == '\'') && quoted.back() == quoted[0])
			quoted = quoted.substr(1, quoted.size() - 2);

		for(size_t i = 0; i < quoted.size(); i++)
		{
			if(quoted[i] == '\\')
				add_escape(quoted, i, counter.separator);
			else
				counter.separator += quoted[i];
		}
	}

	auto el = std::make_shared<el_text>("", get_document());
	appendChild(el);
	counter.text = el;
	m_counters.push_back(std::move(counter));

	if(auto doc = get_document()) doc->note_counter_text();
}

bool yurba::html::el_before_after_base::fill_counters(const std::vector<counter_scope>& scopes)
{
	bool changed = false;
	for(const auto& counter : m_counters)
	{
		auto text = std::dynamic_pointer_cast<el_text>(counter.text.lock());
		if(!text) continue;

		std::string value;
		bool found = false;
		for(const auto& scope : scopes)
		{
			if(scope.name != counter.name) continue;

			if(!counter.all)
				value.clear();
			else if(found)
				value += counter.separator;

			value += format_counter(scope.value, counter.style);
			found = true;
		}

		if(!found) value = format_counter(0, counter.style);
		if(text->text() == value) continue;

		text->set_text(value);
		text->compute_styles(false);
		changed = true;
	}

	return changed;
}

void yurba::html::el_before_after_base::add_function(const std::string& fnc, const std::string& params)
{
	constexpr auto content_function_strings = split_css_values<4>("attr;counter;counters;url");

	auto idx = css_values(content_function_strings).value_index(fnc);
	if(!idx.has_value())
	{
		return;
	}

	switch(idx.value())
	{
	// attr
	case 0:
	{
		std::string p_name = params;
		trim(p_name);
		lcase(p_name);

		// also one that is not there yet
		if(auto doc = get_document()) doc->note_content_attr(_id(p_name));

		element::ptr el_parent = parent();
		if(el_parent)
		{
			const char* attr_value = el_parent->get_attr(p_name.c_str());
			if(attr_value)
			{
				add_text(attr_value);
			}
		}
	}
	break;

	// counter
	case 1:
		add_counter(params, false);
		break;

	// counters
	case 2:
		add_counter(params, true);
		break;

	// url
	case 3:
	{
		std::string p_url = params;
		trim(p_url);
		if(!p_url.empty())
		{
			if(p_url.at(0) == '\'' || p_url.at(0) == '\"')
			{
				p_url.erase(0, 1);
			}
		}

		if(!p_url.empty())
		{
			if(p_url.at(p_url.length() - 1) == '\'' || p_url.at(p_url.length() - 1) == '\"')
			{
				p_url.erase(p_url.length() - 1, 1);
			}
		}

		if(!p_url.empty())
		{
			element::ptr el = std::make_shared<el_image>(get_document());
			el->set_attr("src", p_url.c_str());
			el->set_attr("style", "display:inline-block");
			el->set_tagName("img");
			appendChild(el);
			el->parse_attributes();
		}
	}
	break;
	}
}

std::string yurba::html::el_before_after_base::convert_escape(const char* txt)
{
	char* str_end;
	char32_t u_str[2];
	u_str[0] = static_cast<char32_t>(strtol(txt, &str_end, 16));

	// not a character: zero, a surrogate, past the end of Unicode
	if(u_str[0] == 0 || (u_str[0] >= 0xD800 && u_str[0] <= 0xDFFF) || u_str[0] > 0x10FFFF) u_str[0] = 0xFFFD;

	u_str[1] = 0;
	return yurbahtml_from_utf32(u_str).c_str();
}
