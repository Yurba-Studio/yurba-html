#include "html.h"
#include "el_text.h"
#include "el_text_internal.h"
#include "render_item.h"
#include "document_container.h"
#include "render_inline.h"
#include "line_box_internal.h"
#include "utf8_strings.h"
#include "line_break.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <string_view>

namespace yurba::html
{
	namespace el_text_detail
	{
		std::vector<code_point> decode_utf8(const std::string& s)
		{
			std::vector<code_point> out;
			each_code_point(s, [&](const code_point& cp) { out.push_back(cp); });
			return out;
		}
	} // namespace el_text_detail

	namespace
	{
		char32_t lower(char32_t c)
		{
			if(c >= 'A' && c <= 'Z') return c + 32;
			if(c >= 0x410 && c <= 0x42F) return c + 0x20;
			if(c == 0x401) return 0x451; // Ё
			if(c == 0x406) return 0x456; // І
			if(c == 0x407) return 0x457; // Ї
			if(c == 0x404) return 0x454; // Є
			return c;
		}

		enum letter_class
		{
			lc_none,
			lc_vowel,
			lc_consonant,
			lc_sign, // й ь ъ
		};

		letter_class classify(char32_t c)
		{
			c = lower(c);

			if(c >= 'a' && c <= 'z')
			{
				return std::u32string_view(U"aeiouy").find(c) != std::u32string_view::npos ? lc_vowel : lc_consonant;
			}

			if((c >= 0x430 && c <= 0x44F) || c == 0x451 || c == 0x456 || c == 0x457 || c == 0x454)
			{
				if(c == 0x439 || c == 0x44C || c == 0x44A) return lc_sign;

				static const std::u32string_view vowels = U"аеёиоуыэюяіїє";
				return vowels.find(c) != std::u32string_view::npos ? lc_vowel : lc_consonant;
			}

			return lc_none;
		}

		// P. Khmelev's rules for Russian, also used for Latin; outputs letter indexes a break goes before
		void hyphenation_points(const std::vector<code_point>& cps, std::vector<size_t>& out)
		{
			size_t n = cps.size();
			if(n < 5) return;

			std::vector<letter_class> k(n);
			for(size_t i = 0; i < n; i++)
			{
				k[i] = classify(cps[i].c);
				if(k[i] == lc_none) return;
			}

			auto is = [&](size_t i, letter_class c)
			{
				return i < n && k[i] == c;
			};

			auto digraph = [&](size_t i)
			{
				char32_t a = lower(cps[i - 1].c);
				char32_t b = lower(cps[i].c);
				static const char* const pairs[] = {"ch", "sh", "th", "ph", "wh", "gh", "ck", "qu"};

				for(const char* p : pairs)
				{
					if(a == (char32_t) p[0] && b == (char32_t) p[1]) return true;
				}

				return false;
			};

			for(size_t i = 2; i + 2 <= n; i++)
			{
				bool b = false;

				// (й|ь|ъ)(any any)
				b = b || (is(i - 1, lc_sign) && i + 1 < n);

				// (vowel)(vowel any), Cyrillic only
				b = b || (is(i - 1, lc_vowel) && is(i, lc_vowel) && i + 1 < n && cps[i].c >= 0x400);

				// (vowel consonant)(consonant vowel)
				b = b || (is(i - 2, lc_vowel) && is(i - 1, lc_consonant) && is(i, lc_consonant) && is(i + 1, lc_vowel));

				// (consonant vowel)(consonant vowel)
				b = b || (is(i - 2, lc_consonant) && is(i - 1, lc_vowel) && is(i, lc_consonant) && is(i + 1, lc_vowel));

				// (vowel consonant)(consonant consonant vowel)
				b = b || (is(i - 2, lc_vowel) && is(i - 1, lc_consonant) && is(i, lc_consonant) && is(i + 1, lc_consonant) &&
				          is(i + 2, lc_vowel));

				// (vowel consonant consonant)(consonant consonant vowel)
				b = b || (i >= 3 && is(i - 3, lc_vowel) && is(i - 2, lc_consonant) && is(i - 1, lc_consonant) && is(i, lc_consonant) &&
				          is(i + 1, lc_consonant) && is(i + 2, lc_vowel));

				// A sign letter can't start a line, and digraphs aren't split.
				if(b && (k[i] == lc_sign || digraph(i))) b = false;
				if(b) out.push_back(i);
			}
		}

		std::string element_lang(element::ptr el)
		{
			for(; el; el = el->parent())
			{
				if(const char* lang = el->get_attr("lang")) return lowcase(lang);
			}

			return {};
		}

		bool hyphenation_language(const std::string& lang)
		{
			for(const char* l : {"ru", "uk", "be", "en"})
			{
				size_t len = strlen(l);
				if(lang.compare(0, len, l) == 0 && (lang.size() == len || lang[len] == '-')) return true;
			}

			return false;
		}
	} // namespace

	static bool cjk_language(const element* el)
	{
		for(; el; el = el->parent().get())
		{
			if(const char* l = el->get_attr("lang"))
			{
				const std::string lang = lowcase(l);
				return lang.starts_with("ja") || lang.starts_with("zh");
			}
		}

		return false;
	}

	line_break_options el_text::break_options(const element* par)
	{
		line_break_options opt;
		if(!par) return opt;

		opt.line_break = par->css().get_line_break();
		opt.word_break = par->css().get_word_break();
		opt.cjk = cjk_language(par);
		return opt;
	}

	const std::vector<uint8_t>& el_text::line_breaks() const
	{
		const std::string& text = display_text();
		const auto par = parent();

		line_break_options opt;
		if(par)
		{
			opt.line_break = par->css().get_line_break();
			opt.word_break = par->css().get_word_break();
		}

		// asked for every word; the language matters to no ASCII text
		rare_part& r = rare_w();
		const bool known = r.m_breaks.size() == text.size() + 1;
		if(!known) r.m_breaks_ascii = std::ranges::all_of(text, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
		if(!r.m_breaks_ascii) opt.cjk = cjk_language(par.get());

		const line_break_options& was = r.m_breaks_for;
		if(known && was.line_break == opt.line_break && was.word_break == opt.word_break && was.cjk == opt.cjk) return r.m_breaks;

		r.m_breaks_for = opt;

		yurba::html::line_breaks(text, r.m_breaks, opt);
		return r.m_breaks;
	}

	void el_text::add_render_items(const std::shared_ptr<render_item>& parent_ri)
	{
		// empty text nodes get no box, so they don't add a line
		if(m_text.empty()) return;

		auto ri = create_render_item(parent_ri);
		if(!ri) return;

		const std::string& text = display_text();
		if(!m_pieces || !dynamic_cast<render_text*>(ri.get()))
		{
			if(!dynamic_cast<render_text*>(ri.get()) || is_white_space() || is_break())
			{
				parent_ri->add_child(ri);
				return;
			}

			add_word_items(parent_ri, ri, 0, text.size());
			return;
		}

		// layout makes the words' boxes if it needs them; white space alone is often on no line
		if(!is_white_space())
		{
			parent_ri->add_child(ri);
			return;
		}

		add_piece_items(parent_ri, ri);
	}

	void el_text::add_piece_items(const std::shared_ptr<render_item>& parent_ri, const std::shared_ptr<render_item>& whole_box)
	{
		auto ri = whole_box;
		const std::string& text = display_text();

		struct span
		{
				size_t b;
				size_t e;
				bool space;
		};

		std::vector<span> spans;
		document_container::text_pieces(text, [&](size_t b, size_t e, bool space) { spans.push_back({b, e, space}); });

		// one piece stays as long as the text; more are joined into line items. White space alone is often on no line.
		const bool scratch = spans.size() > 1 && !is_white_space();
		if(scratch)
		{
			ri = render_text::new_piece(shared_from_this());
			ri->parent(parent_ri);
		}

		const bool directions = goes_right_to_left();
		const std::vector<uint8_t>* table = !directions && breaks_only_by_table() ? &line_breaks() : nullptr;

		// most words have no break inside; one that starts the text with a hyphen may
		auto whole = [&](size_t b, size_t e)
		{
			if(!table || (b == 0 && (text[0] == '-' || static_cast<unsigned char>(text[0]) == 0xE2))) return false;

			return std::all_of(table->begin() + b + 1, table->begin() + e, [](uint8_t v) { return v == lb_no_break; });
		};

		bool first = true;
		for(const auto& [b, e, space] : spans)
		{
			std::shared_ptr<render_item> item = ri;
			if(!first)
			{
				item = scratch ? render_text::new_piece(shared_from_this()) : new_render<render_text>(shared_from_this());
				item->parent(parent_ri);
			}

			first = false;

			auto* t = item->as_text();
			t->m_piece_begin = b;
			t->m_piece_end = e;

			char c = text[b];
			t->m_piece = !space      ? render_text::piece_word
			             : c == '\t' ? render_text::piece_tab
			             : c == '\n' ? render_text::piece_newline
			                         : render_text::piece_space;

			if(space || whole(b, e))
				parent_ri->add_child(item);
			else
				add_word_items(parent_ri, item, b, e, scratch);
		}
	}

	namespace
	{
		// the last character an item puts on the line; 0: a space, a line break or a box; none: nothing of the line's
		std::optional<char32_t> last_character(const std::shared_ptr<render_item>& ri)
		{
			using namespace yurba::html;
			const auto& css = ri->src_el()->css();

			if(css.get_display() == display_none || css.get_float() != float_none ||
			   is_one_of(css.get_position(), element_position_absolute, element_position_fixed))
			{
				return std::nullopt;
			}

			if(ri->is_break() || ri->is_space()) return 0;

			if(auto* text = dynamic_cast<el_text*>(ri->src_el().get()))
			{
				auto* piece = ri->as_text();
				const std::string s = piece && piece->has_piece() ? text->piece_text(ri.get()) : text->display_text();
				if(s.empty()) return std::nullopt;

				int at = (int) s.size();
				prev_utf8_char(s, at);
				return read_utf8_char(s, at);
			}

			if(css.get_display() != display_inline || ri->src_el()->is_replaced()) return 0;

			for(auto it = ri->children().rbegin(); it != ri->children().rend(); ++it)
			{
				if(auto c = last_character(*it)) return c;
			}

			return std::nullopt;
		}

		// the character right before the next item of box, through the starts of inline boxes; 0: none
		char32_t character_before(const std::shared_ptr<render_item>& box)
		{
			std::shared_ptr<render_item> child;
			for(auto up = box; up; child = up, up = up->parent())
			{
				const auto& kids = std::as_const(*up).children();

				// what follows the box isn't before it; a box being made isn't among the children yet
				auto it = std::find(kids.rbegin(), kids.rend(), child);
				it = it == kids.rend() ? kids.rbegin() : std::next(it);

				for(; it != kids.rend(); ++it)
				{
					if(auto c = last_character(*it)) return *c;
				}

				if(up->src_el()->css().get_display() != display_inline) break;
			}

			return 0;
		}
	} // namespace

	namespace
	{
		enum break_point
		{
			k_break = 0,     // a break opportunity
			k_hyphen = 1,    // hyphenation point, hyphen at the end of the line
			k_glue = 2,      // only if the word doesn't fit in a line
			k_direction = 3, // none: the direction changes
		};
	} // namespace

	// the paired ones of UAX #9
	bool is_bracket(char32_t c)
	{
		return is_one_of(c, U'(', U')', U'[', U']', U'{', U'}');
	}

	namespace
	{
		// Where the punctuation at a word's edges and between its directions begins and ends: it may go the other way
		// than the letters (UAX #9 N1, N2).
		template<class F>
		void direction_changes(const std::vector<code_point>& cps, const std::map<size_t, int>& points, F found)
		{
			std::vector<bidi_class> cls(cps.size());
			for(size_t i = 0; i < cps.size(); i++)
				cls[i] = i > 0 && extends(cps[i].c) ? cls[i - 1] : bidi_class_of(cps[i].c);

			// W4 to W7, roughly: signs beside digits go with them, digits after a left-to-right letter with it
			bidi_class strong = bc_n;
			for(size_t i = 0; i < cps.size(); i++)
			{
				const bool after = i > 0 && bidi_class_of(cps[i - 1].c) == bc_en;
				const bool before = i + 1 < cps.size() && cls[i + 1] == bc_en;
				if(is_one_of(cps[i].c, U'.', U',', U':', U'/', U'-', U'+') && after && before) cls[i] = cls[i - 1];
				if(is_one_of(cps[i].c, U'%', U'#', U'$', U'\u20AC', U'\u00A3', U'\u20AA') && (after || before))
					cls[i] = after ? cls[i - 1] : bc_en;

				if(cls[i] == bc_en && strong == bc_l) cls[i] = bc_l;
				if(is_one_of(cls[i], bc_l, bc_r)) strong = cls[i];
			}

			// punctuation between letters of one direction stays with them, if the line can't break there
			for(size_t i = 0; i < cps.size();)
			{
				size_t j = i;
				while(j < cps.size() && cls[j] == cls[i])
					j++;

				const bool between = cls[i] == bc_n && i > 0 && j < cps.size() && cls[i - 1] == cls[j] && cls[j] != bc_en;
				if(between && points.lower_bound(cps[i].pos) == points.upper_bound(cps[j].pos))
					std::fill(cls.begin() + i, cls.begin() + j, cls[j]);

				i = j;
			}

			for(size_t i = 1; i < cps.size(); i++)
			{
				const bool bracket = cls[i] == bc_n && (is_bracket(cps[i].c) || is_bracket(cps[i - 1].c));
				if(cls[i] != cls[i - 1] || bracket) found(cps[i].pos);
			}
		}
	} // namespace

	// points: byte offset of the break -> break_point, the strongest wins. Returns whether the word ends in a soft hyphen that shows.
	bool el_text::word_breaks(const element::ptr& par, const std::shared_ptr<render_item>& parent_ri, size_t begin, size_t end,
	                          std::map<size_t, int>& points) const
	{
		const std::string& text = display_text();
		const auto& pcss = par->css();

		auto add = [&](size_t at, int kind)
		{
			if(at <= begin || at >= end) return;

			auto it = points.find(at);
			if(it == points.end() || kind < it->second) points[at] = kind;
		};

		std::vector<code_point> cps = decode_utf8(text.substr(begin, end - begin));
		for(auto& cp : cps)
			cp.pos += begin;

		if(is_one_of(pcss.get_white_space(), white_space_nowrap, white_space_pre))
		{
			if(goes_right_to_left()) direction_changes(cps, points, [&](size_t at) { add(at, k_direction); });
			return false;
		}

		int hyphens = pcss.get_hyphens();
		bool has_shy = false;
		for(const auto& cp : cps)
		{
			if(cp.c == 0xAD)
			{
				has_shy = true;
				if(hyphens != hyphens_none) add(cp.pos + cp.len, k_hyphen);
			}
		}

		if(hyphens == hyphens_auto && !has_shy && cps.size() >= 5 && hyphenation_language(element_lang(par)))
		{
			std::vector<size_t> at;
			hyphenation_points(cps, at);
			for(size_t i : at)
				add(cps[i].pos, k_hyphen);
		}

		// UAX #14 break opportunities inside a word
		{
			const std::vector<uint8_t>& breaks = line_breaks();
			for(size_t i = 1; i < cps.size(); i++)
			{
				if(cps[i - 1].c == 0xAD) continue;

				size_t at = cps[i].pos;
				if(at < breaks.size() && breaks[at] != lb_no_break) add(at, k_break);
			}

			// A hyphen that starts the text ends the word before it ("<a>ten</a>-year"): the break after it is there only
			// with that word in view (LB20a, and a number after a minus sign).
			if(begin == 0 && cps.size() > 1 && is_one_of((int) cps[0].c, '-', 0x2010) && !points.contains(cps[1].pos))
			{
				if(const char32_t before = character_before(parent_ri))
				{
					std::u32string around(1, before);
					for(size_t i = 0; i < cps.size() && i < 4; i++)
						around.push_back(cps[i].c);

					std::vector<uint8_t> out;
					yurba::html::line_breaks(around, out, break_options(par.get()));

					if(out[2] != lb_no_break) add(cps[1].pos, k_break);
				}
			}
		}

		if(goes_right_to_left()) direction_changes(cps, points, [&](size_t at) { add(at, k_direction); });

		// a soft hyphen that ends the text shows its hyphen when it ends the block's last line, as in Chrome
		return hyphens != hyphens_none && !cps.empty() && cps.back().c == 0xAD;
	}

	bool el_text::goes_right_to_left() const
	{
		const element* par = parent_ptr();
		return has_rtl() || (par && par->css().get_direction() == direction_rtl);
	}

	// no hyphenation: line_breaks() has every opportunity inside the words
	bool el_text::breaks_only_by_table() const
	{
		const auto par = parent();
		if(!par) return false;

		return !m_has_shy && (par->css().get_hyphens() != hyphens_auto || !hyphenation_language(element_lang(par)));
	}

	void el_text::add_word_items(const std::shared_ptr<render_item>& parent_ri, std::shared_ptr<render_item> ri, size_t begin, size_t end,
	                             bool scratch)
	{
		auto par = parent();
		auto* first = dynamic_cast<render_text*>(ri.get());
		if(!first || !par || end - begin < 2)
		{
			parent_ri->add_child(ri);
			return;
		}

		const auto& pcss = par->css();
		white_space ws = pcss.get_white_space();
		if((ws == white_space_nowrap || ws == white_space_pre) && !goes_right_to_left())
		{
			parent_ri->add_child(ri);
			return;
		}

		std::map<size_t, int> points;
		const bool trailing_shy = word_breaks(par, parent_ri, begin, end, points);
		if(points.empty() && !trailing_shy)
		{
			parent_ri->add_child(ri);
			return;
		}

		size_t from = begin;
		int next_glue = render_text::frag_none;
		render_text* run_start = nullptr; // first fragment of the glued ones
		std::shared_ptr<render_text> frag = std::static_pointer_cast<render_text>(ri);

		auto emit = [&](size_t to, int flags)
		{
			if(!frag)
			{
				frag = scratch ? render_text::new_piece(shared_from_this()) : new_render<render_text>(shared_from_this());
				frag->parent(parent_ri);
				frag->m_piece_begin = first->m_piece_begin;
				frag->m_piece_end = first->m_piece_end;
				frag->m_piece = first->m_piece;
			}

			frag->m_frag_begin = from;
			frag->m_frag_end = to;
			frag->m_frag_flags = static_cast<uint8_t>(flags | next_glue);

			if(next_glue && run_start)
			{
				run_start->add_glue(frag);
			}
			else
			{
				run_start = frag.get();
			}

			parent_ri->add_child(frag);
			frag.reset();
			from = to;
		};

		for(const auto& p : points)
		{
			emit(p.first, p.second == k_hyphen ? render_text::frag_hyphen : render_text::frag_none);
			next_glue = p.second == k_glue        ? render_text::frag_glue
			            : p.second == k_direction ? render_text::frag_glue | render_text::frag_direction
			                                      : render_text::frag_none;
		}

		emit(end, trailing_shy ? render_text::frag_hyphen : render_text::frag_none);
	}
} // namespace yurba::html
