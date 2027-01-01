#include "html.h"
#include "el_text.h"
#include "el_text_internal.h"
#include "render_item.h"
#include "document_container.h"
#include "render_inline.h"
#include "utf8_strings.h"
#include "line_break.h"
#include <algorithm>
#include <cmath>
#include <cstring>

// a page has tens of thousands of text items: one fits a 256-byte heap block (its shared_ptr count block is apart, see
// new_render), the next block size is 320
static_assert(sizeof(void*) != 8 || sizeof(yurba::html::render_text) <= 256, "render_text outgrew its heap block");

// right-to-left scripts and the RTL marks
bool yurba::html::bidi_strong_rtl(char32_t c)
{
	// digits, their signs and the comma
	if((c >= 0x0600 && c <= 0x0605) || c == 0x060C || (c >= 0x0660 && c <= 0x066C) || (c >= 0x06F0 && c <= 0x06F9)) return false;

	return (c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF) || (c >= 0x10800 && c <= 0x10FFF) ||
	       (c >= 0x1E800 && c <= 0x1EFFF) || c == 0x200F || c == 0x202B || c == 0x202E || c == 0x2067;
}

void yurba::html::el_text::text_changed()
{
	m_rtl = -1;
	drop_breaks();
	m_piece_table.reset();

	if(has_rtl())
	{
		if(auto doc = get_document()) doc->note_rtl_text();
	}
}

bool yurba::html::el_text::has_rtl() const
{
	if(m_rtl < 0)
	{
		m_rtl = 0;
		const auto* s = reinterpret_cast<const unsigned char*>(m_text.data());
		const size_t n = m_text.size();
		size_t ascii = 0;
		for(uint64_t eight; ascii + sizeof(eight) <= n; ascii += sizeof(eight))
		{
			memcpy(&eight, s + ascii, sizeof(eight));
			if(eight & 0x8080808080808080u) break;
		}

		for(size_t i = ascii; i < n; i++)
		{
			unsigned char b = s[i];
			if(b < 0xD6) continue;

			if((b >= 0xD6 && b <= 0xDF) || b == 0xE0 || b == 0xEF || b == 0xE2 || b == 0xF0)
			{
				int k = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : 1;
				char32_t c = b & (0x3F >> k);
				if(i + k >= n) break;

				for(int j = 1; j <= k; j++)
					c = (c << 6) | (s[i + j] & 0x3F);

				if(bidi_strong_rtl(c))
				{
					m_rtl = 1;
					break;
				}
			}
		}
	}

	return m_rtl == 1;
}

const yurba::html::el_text::rare_part& yurba::html::el_text::empty_rare_part()
{
	static const rare_part defaults;
	return defaults;
}

void yurba::html::el_text::set_first_letter(size_t bytes, bool joined)
{
	if(m_rare_part || bytes || joined)
	{
		rare_w().m_letter_bytes = bytes;
		rare_w().m_letter_joined = joined;
	}

	apply_hidden();
}

void yurba::html::el_text::set_first_line(size_t bytes)
{
	if(m_rare_part || bytes) rare_w().m_line_bytes = bytes;

	apply_hidden();
}

void yurba::html::el_text::apply_hidden()
{
	if(!rare().m_first_letter.empty()) m_text = rare().m_whole_text;

	const size_t bytes = std::min(std::max(rare().m_letter_bytes, rare().m_line_bytes), m_text.size());

	// nonzero bytes: the part exists
	if(m_rare_part) m_rare_part->m_first_letter = m_text.substr(0, bytes);

	if(bytes)
	{
		rare_w().m_whole_text = m_text;
		m_text.erase(0, bytes);
		if(rare().m_letter_joined && bytes == rare().m_letter_bytes) m_text.insert(0, "\xE2\x80\x8D");
	}

	m_width_valid = m_width_font == 0;
	text_changed();
}

yurba::html::el_text::el_text(const char* text, const document::ptr& doc) : el_text(std::string(text ? text : ""), doc)
{
}

yurba::html::el_text::el_text(const std::string& text, const document::ptr& doc) : element(doc)
{
	m_kind = node_kind::text;
	m_text = text;
	if(doc && has_rtl()) doc->note_rtl_text();

	m_use_transformed = false;
	m_draw_spaces = true;

	// Shared placeholder until the text's own style is computed. It is never freed and has no count of references, which
	// the page threads would all write to.
	static const std::shared_ptr<css_properties> initial = []
	{
		auto* css = new css_properties();
		css->set_display(display_inline_text);
		return std::shared_ptr<css_properties>(std::shared_ptr<css_properties>(), css);
	}();
	m_css.share(initial);
}

void yurba::html::el_text::get_content_size(size& sz, pixel_t /*max_width*/)
{
	if(!m_width_valid)
	{
		m_size.width =
			get_document()->container()->text_width(m_has_shy ? rare().m_shy_free_text.c_str() : display_text().c_str(), m_width_font);
		m_width_valid = true;
	}

	sz = m_size;
}

void yurba::html::el_text::get_text(std::string& text) const
{
	text += this->text();
}

bool yurba::html::el_text::is_space() const
{
	// "\f" from content: "\000C" is visible, so it isn't white space here
	if(!m_pieces || m_text.empty()) return false;

	for(char c : m_text)
	{
		if(c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f') return false;
	}

	return true;
}

bool yurba::html::el_text::is_white_space() const
{
	if(!is_space()) return false;

	white_space ws = css().get_white_space();
	return ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line;
}

yurba::html::pixel_t yurba::html::el_text::tab_width(pixel_t at) const
{
	const element* par = parent_ptr();
	const element* block = par;
	while(block && is_one_of(block->css().get_display(), display_inline, display_contents))
		block = block->parent_ptr();

	if(!block || !block->css().get_font()) return 0_px;

	// a space is the block's with its spacing, however the tab itself is styled, as in Chrome
	const auto& css = block->css();
	const float letter = css.get_letter_spacing().val();
	const float space = static_cast<float>(get_document()->container()->text_width(" ", css.get_font()));
	const css_length& stops = par->css().get_tab_stops();

	float stop = stops.units() == css_units_none ? stops.val() * space : stops.val();
	if(!(stop > 0)) stop = letter;
	if(!(stop > 0) || !std::isfinite(stop)) return 0_px;

	const float from = static_cast<float>(at);
	float width = stop - (from - std::floor(from / stop) * stop);

	// less than half a space is no gap: on to the stop after it
	if(width < (space - letter - css.get_word_spacing().val()) / 2) width += stop;

	return pixel_t(width);
}

static std::string without_soft_hyphens(const std::string& text, size_t begin, size_t end)
{
	std::string ret;
	ret.reserve(end - begin);
	for(size_t i = begin; i < end; i++)
	{
		if(text[i] == '\xC2' && i + 1 < end && text[i + 1] == '\xAD')
		{
			i++;
			continue;
		}

		ret += text[i];
	}

	return ret;
}

namespace
{
	uint64_t text_fields_key(const yurba::html::css_properties& c)
	{
		uint64_t h = 1469598103934665603ull;
		auto mix = [&h](uint64_t v)
		{
			h = (h ^ v) * 1099511628211ull;
		};

		float lh = (float) c.line_height().computed_value;
		uint32_t bits;
		memcpy(&bits, &lh, sizeof bits);

		mix((uint64_t) c.get_font());
		mix(bits);
		mix((uint64_t) c.get_white_space());
		mix((uint64_t) c.get_word_break() * 31 + (uint64_t) c.get_overflow_wrap());
		mix((uint64_t) c.get_text_transform());

		return h;
	}

	bool same_text_fields(const yurba::html::css_properties& a, const yurba::html::css_properties& b)
	{
		const auto& la = a.line_height();
		const auto& lb = b.line_height();
		bool same_lh =
			la.computed_value == lb.computed_value && la.css_value.is_predefined() == lb.css_value.is_predefined() &&
			(la.css_value.is_predefined() ? la.css_value.predef() == lb.css_value.predef()
		                                  : la.css_value.val() == lb.css_value.val() && la.css_value.units() == lb.css_value.units()) &&
			la.css_value.calc() == lb.css_value.calc();

		return same_lh && a.get_font() == b.get_font() && a.get_white_space() == b.get_white_space() &&
		       a.get_word_break() == b.get_word_break() && a.get_overflow_wrap() == b.get_overflow_wrap() &&
		       a.get_text_transform() == b.get_text_transform();
	}
} // namespace

void yurba::html::el_text::share_parent_style(const element::ptr& el_parent)
{
	// shared per parent style unless a relative inline ancestor puts offsets into it
	std::shared_ptr<document> doc = el_parent && !el_parent->m_text_css ? get_document() : nullptr;
	bool relative_inline = false;

	if(doc)
	{
		for(auto p = el_parent; p && p->css().get_display() == display_inline; p = p->parent())
		{
			if(p->css().get_position() == element_position_relative)
			{
				relative_inline = true;
				break;
			}
		}
	}

	const bool text_cache = doc && doc->style_cache_on() && !relative_inline;
	if(text_cache)
	{
		auto& cache = doc->text_style_cache();
		auto it = cache.find(&el_parent->css());
		if(it != cache.end() && it->second.first == el_parent->css_shared()) el_parent->m_text_css = it->second.second;

		if(!el_parent->m_text_css)
		{
			auto& by_fields = doc->text_style_by_fields();
			auto f = by_fields.find(text_fields_key(el_parent->css()));
			if(f != by_fields.end() && same_text_fields(*f->second, el_parent->css()))
			{
				el_parent->m_text_css = f->second;
				cache[&el_parent->css()] = {el_parent->css_shared(), f->second};
			}
		}
	}

	// one element's pieces share a style; the parent drops it when restyled
#ifndef YURBA_HTML_NO_CSS_SHARE
	if(el_parent && el_parent->m_text_css)
#else
	if(false)
#endif
	{
		m_css.share(el_parent->m_text_css);
	}
	else
	{
		css_properties& css = m_css.reset();
		if(el_parent)
		{
			css.line_height_w() = el_parent->css().line_height();
			css.set_font(el_parent->css().get_font());
			css.set_font_metrics(el_parent->css().get_font_metrics());
			css.set_white_space(el_parent->css().get_white_space());
			css.set_text_breaks(el_parent->css().get_word_break(), el_parent->css().get_overflow_wrap());
			css.set_text_transform(el_parent->css().get_text_transform());
		}

		css.set_display(display_inline_text);
		css.set_float(float_none);

		element::ptr p = el_parent;
		while(p && p->css().get_display() == display_inline)
		{
			if(p->css().get_position() == element_position_relative)
			{
				css.set_offsets(p->css().get_offsets());
				css.set_position(element_position_relative);
				break;
			}

			p = p->parent();
		}

		if(p)
		{
			css.set_position(element_position_static);
		}

		if(el_parent) el_parent->m_text_css = m_css.shared();

		if(text_cache)
		{
			doc->text_style_cache()[&el_parent->css()] = {el_parent->css_shared(), m_css.shared()};
			doc->text_style_by_fields()[text_fields_key(el_parent->css())] = m_css.shared();
		}
	}
}

// text-transform: full-width, full-size-kana
static std::string full_width_text(const std::string& text, int tt)
{
	using namespace yurba::html;

	std::u32string u = static_cast<const char32_t*>(utf8_to_utf32(text));

	for(auto& c : u)
	{
		if(tt == text_transform_full_width)
		{
			if(c == ' ')
				c = 0x3000;
			else if(c >= 0x21 && c <= 0x7E)
				c = c - 0x21 + 0xFF01;
		}
		else
		{
			static const std::pair<char32_t, char32_t> kana[] = {
				{0x3041, 0x3042},  {0x3043, 0x3044},  {0x3045, 0x3046},  {0x3047, 0x3048},  {0x3049, 0x304A},  {0x3063, 0x3064},
				{0x3083, 0x3084},  {0x3085, 0x3086},  {0x3087, 0x3088},  {0x308E, 0x308F},  {0x3095, 0x304B},  {0x3096, 0x3051},
				{0x30A1, 0x30A2},  {0x30A3, 0x30A4},  {0x30A5, 0x30A6},  {0x30A7, 0x30A8},  {0x30A9, 0x30AA},  {0x30C3, 0x30C4},
				{0x30E3, 0x30E4},  {0x30E5, 0x30E6},  {0x30E7, 0x30E8},  {0x30EE, 0x30EF},  {0x30F5, 0x30AB},  {0x30F6, 0x30B1},
				{0x31F0, 0x30AF},  {0x31F1, 0x30B7},  {0x31F2, 0x30B9},  {0x31F3, 0x30C8},  {0x31F4, 0x30CC},  {0x31F5, 0x30CF},
				{0x31F6, 0x30D2},  {0x31F7, 0x30D5},  {0x31F8, 0x30D8},  {0x31F9, 0x30DB},  {0x31FA, 0x30E0},  {0x31FB, 0x30E9},
				{0x31FC, 0x30EA},  {0x31FD, 0x30EB},  {0x31FE, 0x30EC},  {0x31FF, 0x30ED},  {0xFF67, 0xFF71},  {0xFF68, 0xFF72},
				{0xFF69, 0xFF73},  {0xFF6A, 0xFF74},  {0xFF6B, 0xFF75},  {0xFF6C, 0xFF94},  {0xFF6D, 0xFF95},  {0xFF6E, 0xFF96},
				{0xFF6F, 0xFF82},  {0x1B132, 0x3053}, {0x1B150, 0x3090}, {0x1B151, 0x3091}, {0x1B152, 0x3092}, {0x1B155, 0x30B3},
				{0x1B164, 0x30F0}, {0x1B165, 0x30F1}, {0x1B166, 0x30F2}, {0x1B167, 0x30F3}};

			for(const auto& k : kana)
			{
				if(c == k.first)
				{
					c = k.second;
					break;
				}
			}
		}
	}

	return utf32_to_utf8(u).c_str();
}

void yurba::html::el_text::apply_text_transform()
{
	drop_breaks();
	m_piece_table.reset();

	if(css().get_text_transform() != text_transform_none)
	{
		std::string& shown = rare_w().m_transformed_text;
		shown = m_text;
		m_use_transformed = true;

		auto tt = css().get_text_transform();
		if(tt == text_transform_full_width || tt == text_transform_full_size_kana)
		{
			shown = full_width_text(shown, tt);
		}
		else if(tt == text_transform_capitalize && m_pieces)
		{
			// the container capitalizes only one word
			std::string out;
			size_t done = 0;
			document_container::text_pieces(m_text,
			                                [&](size_t b, size_t e, bool space)
			                                {
												if(space) return;

												out.append(m_text, done, b - done);
												std::string word = m_text.substr(b, e - b);
												get_document()->container()->transform_text(word, tt);
												out += word;
												done = e;
											});

			out.append(m_text, done, std::string::npos);
			shown = std::move(out);
		}
		else
		{
			get_document()->container()->transform_text(shown, tt);
		}
	}
	else
	{
		m_use_transformed = false;
	}
}

void yurba::html::el_text::compute_styles(bool /*recursive*/)
{
	run_on_renderers(
		[](const std::shared_ptr<render_item>& ri)
		{
			ri->note_restyled();
			return true;
		});

	element::ptr el_parent = parent();
	share_parent_style(el_parent);
	apply_text_transform();

	if(m_pieces)
	{
		// spaces, tabs and newlines are their own pieces
	}
	else if(is_white_space())
	{
		rare_w().m_transformed_text = " ";
		m_use_transformed = true;
	}
	else
	{
		if(m_text == "\t")
		{
			rare_w().m_transformed_text = std::string(8, ' ');
			m_use_transformed = true;
		}

		if(m_text == "\n" || m_text == "\r")
		{
			rare_w().m_transformed_text = "";
			m_use_transformed = true;
		}
	}

	// DirectWrite draws soft hyphens
	m_has_shy = display_text().contains("\xC2\xAD");
	if(m_has_shy) rare_w().m_shy_free_text = without_soft_hyphens(display_text(), 0, display_text().size());

	font_metrics fm;
	uint_ptr font = 0;
	if(el_parent)
	{
		font = el_parent->css().get_font();
		fm = el_parent->css().get_font_metrics();
	}

	if(is_break() || !font)
	{
		m_size.height = 0;
		m_size.width = 0;
		m_width_font = 0;
		m_width_valid = true;
	}
	else
	{
		m_size.height = fm.height;
		m_size.width = 0;
		m_width_font = font;
		m_width_valid = false;
	}

	m_draw_spaces = fm.draw_spaces;
}

std::string yurba::html::el_text::dump_get_name()
{
	return "text: \"" + get_escaped_string(m_text) + "\"";
}

std::vector<std::tuple<std::string, std::string>> yurba::html::el_text::dump_get_attrs()
{
	return {};
}

std::string yurba::html::el_text::fragment_text(const render_text& frag, bool with_hyphen) const
{
	const std::string& text = display_text();
	size_t begin = std::min(frag.m_frag_begin, text.size());
	size_t end = std::min(frag.m_frag_end, text.size());
	std::string ret = without_soft_hyphens(text, begin, end);

	if(with_hyphen)
	{
		auto par = parent();
		if(par && !par->css().get_hyphenate_character().empty())
		{
			ret += par->css().get_hyphenate_character();
		}
		else
		{
			ret += "-";
		}
	}

	return ret;
}

void yurba::html::el_text::measure_fragment(render_text& frag) const
{
	auto par = parent();
	uint_ptr font = par ? par->css().get_font() : 0;
	if(!font)
	{
		frag.m_frag_size = size(0_px, 0_px);
		frag.m_hyphen_width = 0_px;
		return;
	}

	auto* container = get_document()->container();
	frag.m_frag_size.height = par->css().get_font_metrics().height;
	frag.m_frag_size.width = container->text_width(fragment_text(frag, false).c_str(), font);
	used_extent(&frag, fragment_text(frag, false), font, frag.m_frag_size);

	frag.m_hyphen_width = 0_px;
	if(frag.m_frag_flags & render_text::frag_hyphen)
	{
		const std::string& hc = par->css().get_hyphenate_character();
		frag.m_hyphen_width = container->text_width(hc.empty() ? "-" : hc.c_str(), font);
	}
}

bool yurba::html::el_text::wraps_anywhere() const
{
	auto par = parent();
	if(!par || is_white_space() || is_break()) return false;

	const auto& css = par->css();
	if(css.get_white_space() == white_space_nowrap || css.get_white_space() == white_space_pre) return false;

	return css.get_overflow_wrap() == overflow_wrap_anywhere || css.get_overflow_wrap() == overflow_wrap_break_word ||
	       css.get_word_break() == word_break_break_word;
}

yurba::html::pixel_t yurba::html::el_text::widest_character_width() const
{
	auto par = parent();
	uint_ptr font = par ? par->css().get_font() : 0;
	if(!font) return 0_px;

	auto* container = get_document()->container();
	const std::string& text = display_text();
	std::vector<code_point> cps = decode_utf8(text);

	pixel_t widest = 0_px;
	size_t start = 0;
	for(size_t i = 1; i <= cps.size(); i++)
	{
		if(i < cps.size() && (extends(cps[i].c) || cps[i - 1].c == 0x200D)) continue;

		size_t end = i < cps.size() ? cps[i].pos : text.size();
		widest = std::max(widest, container->text_width(text.substr(start, end - start).c_str(), font));
		start = end;
	}

	return widest;
}

// overflow-wrap: break-word doesn't shrink the min-content width; anywhere does
bool yurba::html::el_text::wraps_in_min_content() const
{
	auto par = parent();
	if(!par || !wraps_anywhere()) return false;

	const auto& css = par->css();
	return css.get_overflow_wrap() == overflow_wrap_anywhere || css.get_word_break() == word_break_break_word;
}

std::string yurba::html::el_text::piece_text(const render_item* ri) const
{
	auto* t = ri ? const_cast<render_item*>(ri)->as_text() : nullptr;
	if(!t || !t->has_piece()) return m_has_shy ? rare().m_shy_free_text : display_text();

	return piece_text(t->m_piece, t->m_piece_begin, t->m_piece_end, ri->is_white_space());
}

std::string yurba::html::el_text::piece_text(int kind, size_t begin, size_t end, bool white) const
{
	switch(kind)
	{
	case render_text::piece_newline:
		return white ? " " : std::string();

	case render_text::piece_tab:
		return " ";

	case render_text::piece_space:
	{
		if(white) return " ";

		const std::string& text = display_text();
		size_t b = std::min(begin, text.size());
		if(b < text.size() && text[b] == '\r') return std::string();

		return text.substr(b, std::min(end, text.size()) - b);
	}

	default:
		break;
	}

	const std::string& text = display_text();
	size_t b = std::min(begin, text.size());
	size_t e = std::min(end, text.size());
	return without_soft_hyphens(text, b, e);
}

std::string yurba::html::el_text::line_piece_text(const text_line_piece& p) const
{
	// a word part has no hyphen: parts that may show one aren't joined
	if(p.part)
		return without_soft_hyphens(display_text(), std::min<size_t>(p.begin, display_text().size()),
		                            std::min<size_t>(p.end, display_text().size()));

	return piece_text(p.kind, p.begin, p.end, p.kind != render_text::piece_word && collapses_spaces());
}

// render_item::is_white_space of a space piece
bool yurba::html::el_text::collapses_spaces() const
{
	white_space ws = css().get_white_space();
	return ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line;
}

bool yurba::html::el_text::table_fits(uint_ptr font) const
{
	if(!m_piece_table) return false;

	const auto& table = *m_piece_table;
	const auto par = parent();
	return par && table.font == font && table.spaces == css().get_white_space() &&
	       table.normal_line == par->css().line_height().css_value.is_predefined();
}

yurba::html::el_text::piece_table& yurba::html::el_text::pieces_for(uint_ptr font)
{
	const auto par = parent();
	const white_space spaces = css().get_white_space();
	const bool parts = spaces != white_space_nowrap && spaces != white_space_pre && breaks_only_by_table();
	if(parts) line_breaks(); // brings m_breaks_for up to date

	const line_break_options& breaks = rare().m_breaks_for;

	if(table_fits(font) && m_piece_table->parts == parts)
	{
		const auto& was = m_piece_table->breaks;
		if(!parts || (was.line_break == breaks.line_break && was.word_break == breaks.word_break && was.cjk == breaks.cjk))
		{
			return *m_piece_table;
		}
	}

	scratch_scope scratch;

	m_piece_table = std::make_unique<piece_table>();
	auto& table = *m_piece_table;
	table.font = font;
	table.spaces = spaces;
	table.normal_line = par && par->css().line_height().css_value.is_predefined();
	table.parts = parts;
	table.breaks = breaks;
	fill_piece_table(table);
	return table;
}

void yurba::html::el_text::fill_piece_table(piece_table& table) const
{
	const std::string& text = display_text();
	if(text.size() > UINT32_MAX)
	{
		table.too_long = true;
		return;
	}

	table.pieces.reserve(static_cast<size_t>(std::ranges::count(text, ' ')) * 2 + 1);

	const std::vector<uint8_t>& breaks = rare().m_breaks;
	auto add = [&](size_t b, size_t e, size_t from, size_t to, uint8_t kind)
	{
		if(from - b > 0xFFFF || e - to > 0xFFFF) table.too_long = true;

		text_piece p;
		p.begin = static_cast<uint32_t>(from);
		p.end = static_cast<uint32_t>(to);
		p.word_back = static_cast<uint16_t>(from - b);
		p.word_ahead = static_cast<uint16_t>(e - to);
		p.kind = kind;
		table.pieces.push_back(p);
	};

	document_container::text_pieces(text,
	                                [&](size_t b, size_t e, bool space)
	                                {
										const char c = text[b];
										const uint8_t kind = !space      ? render_text::piece_word
		                                                     : c == '\t' ? render_text::piece_tab
		                                                     : c == '\n' ? render_text::piece_newline
		                                                                 : render_text::piece_space;

										size_t from = b;
										for(size_t at = b + 1; !space && table.parts && at < e; at++)
										{
											if(breaks[at] == lb_no_break) continue;

											add(b, e, from, at, kind);
											from = at;
										}

										add(b, e, from, e, kind);
									});
}

void yurba::html::el_text::measure_piece(text_piece& p, const piece_table& table) const
{
	p.width = 0;

	const bool space = p.kind != render_text::piece_word;
	if(p.kind == render_text::piece_newline && is_one_of(table.spaces, white_space_pre, white_space_pre_line, white_space_pre_wrap)) return;

	const std::string text =
		p.part() ? without_soft_hyphens(display_text(), p.begin, p.end) : piece_text(p.kind, p.begin, p.end, space && collapses_spaces());
	p.width = get_document()->container()->text_width(text.c_str(), table.font);
	add_used_extent(p, table, text);
}

// as used_extent
void yurba::html::el_text::add_used_extent(text_piece& p, const piece_table& table, const std::string& text) const
{
	auto* container = get_document()->container();
	pixel_t a = 0_px;
	pixel_t d = 0_px;
	if(!table.normal_line || text.empty() || !container->text_used_extent(text.c_str(), table.font, a, d)) return;

	const font_metrics& fm = parent()->css().get_font_metrics();
	p.above = std::max(0_px, a - fm.ascent);
	p.below = std::max(0_px, d - fm.descent);
}

// the words not measured yet; not for a text with soft hyphens
void yurba::html::el_text::measure_words(piece_table& table) const
{
	const auto wanted = [](const text_piece& p)
	{
		return p.width < 0 && p.kind == render_text::piece_word;
	};

	const auto count = std::ranges::count_if(table.pieces, wanted);
	if(count == 0) return;

	std::vector<document_container::text_word> words;
	words.reserve(static_cast<size_t>(count));
	for(const auto& p : table.pieces)
	{
		if(wanted(p)) words.push_back({p.begin, p.end});
	}

	const std::string& text = display_text();
	get_document()->container()->text_widths(text, words, table.font);

	size_t next = 0;
	for(auto& p : table.pieces)
	{
		if(!wanted(p)) continue;

		p.width = words[next++].width;
		if(table.normal_line) add_used_extent(p, table, text.substr(p.begin, p.end - p.begin));
	}
}

const std::vector<yurba::html::text_piece>* yurba::html::el_text::flow_pieces()
{
	const auto& own = css();
	const uint_ptr font = own.get_font();
	const std::string& text = display_text();
	if(!m_pieces || !font || text.empty() || m_has_shy || hidden_bytes() != 0 || first_line_bytes() != 0 || has_rtl()) return nullptr;

	if(own.get_white_space() != white_space_nowrap && own.get_white_space() != white_space_pre)
	{
		if(own.get_word_break() == word_break_break_word || own.get_overflow_wrap() == overflow_wrap_anywhere || !breaks_only_by_table())
		{
			return nullptr;
		}

		// whether it breaks after such a hyphen depends on the character before the text (word_breaks)
		if(text.size() > 1 && (text[0] == '-' || text.starts_with("\xE2\x80\x90"))) return nullptr;
	}

	auto& table = pieces_for(font);
	if(table.too_long) return nullptr;

	measure_words(table);

	// every space of one kind is as wide
	const text_piece* space = nullptr;
	for(auto& p : table.pieces)
	{
		if(p.width >= 0) continue;

		const bool single = p.kind == render_text::piece_space && p.end - p.begin == 1;
		if(single && space && text[space->begin] == text[p.begin])
		{
			p.width = space->width;
			p.above = space->above;
			p.below = space->below;
			continue;
		}

		measure_piece(p, table);
		if(single) space = &p;
	}

	return &table.pieces;
}

const yurba::html::text_piece* yurba::html::el_text::measured_piece(const render_text& t, uint_ptr font)
{
	// others are one piece, or white space that is often on no line: nothing to keep
	if(!t.m_scratch) return nullptr;

	auto& table = table_fits(font) ? *m_piece_table : pieces_for(font);
	auto& all = table.pieces;
	size_t i = table.at;
	if(i >= all.size() || all[i].begin != t.m_piece_begin) i++;

	if(i >= all.size() || all[i].begin != t.m_piece_begin)
	{
		i = std::ranges::lower_bound(all, t.m_piece_begin, {}, [](const text_piece& p) { return size_t(p.begin); }) - all.begin();
	}

	if(i >= all.size() || all[i].begin != t.m_piece_begin || all[i].end != t.m_piece_end || all[i].part()) return nullptr;

	table.at = i;
	if(all[i].width < 0) measure_piece(all[i], table);

	return &all[i];
}

void yurba::html::el_text::piece_size(const std::shared_ptr<render_item>& ri, size& sz)
{
	auto* t = ri ? ri->as_text() : nullptr;
	if(!t || !t->has_piece())
	{
		get_content_size(sz, 0_px);
		if(t && m_width_font) used_extent(t, m_has_shy ? rare().m_shy_free_text : display_text(), m_width_font, sz);
		return;
	}

	const auto& own = css();
	uint_ptr font = own.get_font();
	if(!font || ri->is_break())
	{
		sz = size(0_px, 0_px);
		return;
	}

	if(const auto* known = measured_piece(*t, font))
	{
		t->m_piece_width = pixel_t(known->width);
		t->m_piece_font = font;
		t->m_extra_above = pixel_t(known->above);
		sz.width = t->m_piece_width;
		sz.height = own.get_font_metrics().height + (pixel_t(known->above) + pixel_t(known->below));
		return;
	}

	if(t->m_piece_font != font)
	{
		t->m_piece_width = get_document()->container()->text_width(piece_text(ri.get()).c_str(), font);
		t->m_piece_font = font;
	}

	sz.width = t->m_piece_width;
	sz.height = own.get_font_metrics().height;
	used_extent(t, piece_text(ri.get()), font, sz);
}

// line-height: normal makes room for the fallback fonts the text uses (Blink's "used fonts")
void yurba::html::el_text::used_extent(render_text* t, const std::string& text, uint_ptr font, size& sz) const
{
	t->m_extra_above = 0_px;
	auto par = parent();
	if(!par || !par->css().line_height().css_value.is_predefined() || text.empty()) return;

	// the container answers ASCII its primary font has at once
	pixel_t a = 0_px;
	pixel_t d = 0_px;
	if(!get_document()->container()->text_used_extent(text.c_str(), font, a, d)) return;

	const font_metrics& fm = par->css().get_font_metrics();
	const pixel_t above = std::max(0_px, a - fm.ascent);
	const pixel_t below = std::max(0_px, d - fm.descent);

	t->m_extra_above = above;
	sz.height += above + below;
}

bool yurba::html::el_text::wraps_anywhere(const render_item* ri) const
{
	auto* t = ri ? const_cast<render_item*>(ri)->as_text() : nullptr;
	if(!t || !t->has_piece()) return wraps_anywhere();

	if(t->m_piece != render_text::piece_word) return false;

	const auto& css = this->css();
	if(css.get_white_space() == white_space_nowrap || css.get_white_space() == white_space_pre) return false;

	return css.get_overflow_wrap() == overflow_wrap_anywhere || css.get_overflow_wrap() == overflow_wrap_break_word ||
	       css.get_word_break() == word_break_break_word;
}

bool yurba::html::el_text::wraps_in_min_content(const render_item* ri) const
{
	if(!wraps_anywhere(ri)) return false;

	const auto& css = this->css();
	return css.get_overflow_wrap() == overflow_wrap_anywhere || css.get_word_break() == word_break_break_word;
}

yurba::html::pixel_t yurba::html::el_text::widest_character_width(const render_item* ri) const
{
	auto* t = ri ? const_cast<render_item*>(ri)->as_text() : nullptr;
	if(!t || !t->has_piece()) return widest_character_width();

	auto par = parent();
	uint_ptr font = par ? par->css().get_font() : 0;
	if(!font) return 0_px;

	auto* container = get_document()->container();
	const std::string text = piece_text(ri);
	std::vector<code_point> cps = decode_utf8(text);

	pixel_t widest = 0_px;
	size_t start = 0;
	for(size_t i = 1; i <= cps.size(); i++)
	{
		if(i < cps.size() && (extends(cps[i].c) || cps[i - 1].c == 0x200D)) continue;

		size_t end = i < cps.size() ? cps[i].pos : text.size();
		widest = std::max(widest, container->text_width(text.substr(start, end - start).c_str(), font));
		start = end;
	}

	return widest;
}

void yurba::html::el_text::split_for_overflow(const std::shared_ptr<render_item>& ri, pixel_t width)
{
	auto* first = dynamic_cast<render_text*>(ri.get());
	auto parent_ri = ri->parent();
	if(!first || first->is_fragment() || !parent_ri) return;

	const std::string& all = display_text();
	size_t base = first->has_piece() ? std::min(first->m_piece_begin, all.size()) : 0;
	size_t limit = first->has_piece() ? std::min(first->m_piece_end, all.size()) : all.size();
	const std::string text = all.substr(base, limit - base);
	std::vector<code_point> cps = decode_utf8(text);
	std::vector<size_t> at;

	// line-wide fragments, not one render item per character; summed widths are approximate
	auto par = parent();
	uint_ptr font = par ? par->css().get_font() : 0;
	auto* container = get_document()->container();

	const size_t stride = cps.size() > 16384 ? 8 : 1;
	size_t since = 0;
	size_t start = 0;
	pixel_t line = 0_px;
	for(size_t i = 1; i <= cps.size(); i++)
	{
		if(i < cps.size() && (extends(cps[i].c) || cps[i - 1].c == 0x200D)) continue;
		if(++since < stride && i < cps.size()) continue;

		since = 0;
		const size_t end = i < cps.size() ? cps[i].pos : text.size();
		const pixel_t w = font ? container->text_width(text.substr(start, end - start).c_str(), font) : 0_px;
		if(start > 0 && line + w > width)
		{
			at.push_back(base + start);
			line = 0_px;
		}

		line += w;
		start = end;
	}

	first->m_split_width = width;

	if(at.empty()) return;

	auto& siblings = parent_ri->children();
	auto it = std::find(siblings.begin(), siblings.end(), ri);
	if(it == siblings.end()) return;

	++it;

	first->m_frag_begin = base;
	first->m_frag_end = at.front();
	first->m_frag_flags = render_text::frag_none;
	first->m_overflow_split = true;

	for(size_t k = 0; k < at.size(); k++)
	{
		auto frag = new_render<render_text>(shared_from_this());
		frag->parent(parent_ri);
		frag->m_frag_begin = at[k];
		frag->m_frag_end = k + 1 < at.size() ? at[k + 1] : limit;
		frag->m_piece_begin = first->m_piece_begin;
		frag->m_piece_end = first->m_piece_end;
		frag->m_piece = first->m_piece;
		frag->m_frag_flags = render_text::frag_glue;

		first->add_glue(frag);
		frag->init();
		siblings.insert(it, frag);
	}
}

void yurba::html::el_text::join_overflow_split(const std::shared_ptr<render_item>& ri)
{
	auto* first = dynamic_cast<render_text*>(ri.get());
	auto parent_ri = ri->parent();
	if(!first || !first->m_overflow_split || !parent_ri) return;

	auto& siblings = parent_ri->children();
	for(const auto& weak : first->glue_next())
	{
		if(auto frag = weak.lock())
		{
			auto it = std::find(siblings.begin(), siblings.end(), std::static_pointer_cast<render_item>(frag));
			if(it != siblings.end()) siblings.erase(it);
		}
	}

	first->clear_glue();
	prune_renders();

	first->m_frag_begin = 0;
	first->m_frag_end = std::string::npos;
	first->m_frag_flags = render_text::frag_none;
	first->m_overflow_split = false;
}
