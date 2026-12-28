#include "html.h"
#include "line_break.h"
#include "line_break_tables.h"
#include "css_values.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace yurba::html
{
	namespace
	{
		uint16_t lb_range_value(char32_t c)
		{
			size_t lo = 0;
			size_t hi = sizeof(lb_ranges) / sizeof(lb_ranges[0]);
			while(lo < hi)
			{
				size_t mid = (lo + hi) / 2;
				if(lb_ranges[mid].last < c)
					lo = mid + 1;
				else
					hi = mid;
			}

			return lo < sizeof(lb_ranges) / sizeof(lb_ranges[0]) ? lb_ranges[lo].value : 0;
		}

		// the alphabets and the punctuation most texts are in
		uint16_t lb_value(char32_t c)
		{
			static const auto common = []
			{
				std::array<uint16_t, 0x2100> values{};
				for(char32_t i = 0; i < values.size(); i++)
					values[i] = lb_range_value(i);
				return values;
			}();

			return c < common.size() ? common[c] : lb_range_value(c);
		}

		constexpr uint16_t f_east_asian = 0x40;
		constexpr uint16_t f_ext_pict = 0x80;
		constexpr uint16_t f_unassigned = 0x100;
		constexpr uint16_t f_pi = 0x200;
		constexpr uint16_t f_pf = 0x400;
		constexpr uint16_t f_ambiguous = 0x800;

		bool any_of(int c, std::initializer_list<int> list)
		{
			return std::ranges::contains(list, c);
		}

		// css-text-3 line-break tailorings
		bool cjk_hyphen(char32_t c)
		{
			return c == 0x2010 || c == 0x2013 || c == 0x301C || c == 0x30A0;
		}

		bool iteration_mark(char32_t c)
		{
			return c == 0x3005 || c == 0x303B || c == 0x309D || c == 0x309E || c == 0x30FD || c == 0x30FE;
		}

		bool centered_punct(char32_t c)
		{
			return c == 0x30FB || c == 0xFF1A || c == 0xFF1B || c == 0xFF65 || c == 0x203C || c == 0x2047 || c == 0x2048 || c == 0x2049 ||
			       c == 0xFF01 || c == 0xFF1F;
		}

		constexpr bool ascii_visible(char32_t c)
		{
			return c > 0x20 && c < 0x7F;
		}

		constexpr bool ascii_alnum(char32_t c)
		{
			return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
		}

		// Chrome does not apply UAX #14 between two visible ASCII characters: it has a table of its own, read off it here
		// for every pair. "and/or" and "a!b" don't break, "-x" does after its hyphen, "ab-12" does but "-12" doesn't.
		bool ascii_break(char32_t before, char32_t a, char32_t b)
		{
			auto one_of = [](char32_t c, const char* list)
			{
				return strchr(list, (int) c) != nullptr;
			};

			if(a == '-')
			{
				// a minus sign stays with its number
				if(b >= '0' && b <= '9') return ascii_alnum(before);
				return !one_of(b, "!$),./:;?]}");
			}

			if(a == '?') return !one_of(b, "!\"'),./:;?]}");
			return one_of(b, "(<[{") && !ascii_alnum(a) && !one_of(a, "$'(/<@^_`[{");
		}

		// The same for word-break: break-all, read off Chrome too: a letter and a digit break from all but closing punctuation.
		bool ascii_break_all(char32_t a, char32_t b)
		{
			auto one_of = [](char32_t c, const char* list)
			{
				return strchr(list, (int) c) != nullptr;
			};

			if(a == '-') return !one_of(b, "!$),./:;?]}");
			if(one_of(a, "'([{")) return false;
			if(a == '$') return b == '%';
			if(a == '"') return one_of(b, "(<[{");
			if(a == '\\') return one_of(b, "%(<[{");

			if(one_of(b, "!\"'),./:;?]}")) return false;
			if(b == '%') return one_of(a, "!%?");
			return !one_of(a, ",.:;") || !one_of(b, "$\\");
		}

		// Mn and Mc of class SA, which become CM; the table has no general category, so they go by range
		bool south_east_asian_mark(char32_t ch)
		{
			return (ch >= 0x0E31 && ch <= 0x0E3A && ch != 0x0E32 && ch != 0x0E33) || (ch >= 0x0E47 && ch <= 0x0E4E) ||
			       (ch >= 0x0EB1 && ch <= 0x0EBC && ch != 0x0EB2 && ch != 0x0EB3) || (ch >= 0x0EC8 && ch <= 0x0ECE) ||
			       (ch >= 0x102B && ch <= 0x103E) || (ch >= 0x1056 && ch <= 0x1059) || (ch >= 0x105E && ch <= 0x1060) ||
			       (ch >= 0x1062 && ch <= 0x1064) || (ch >= 0x1067 && ch <= 0x106D) || (ch >= 0x1071 && ch <= 0x1074) ||
			       (ch >= 0x1082 && ch <= 0x108D) || ch == 0x108F || (ch >= 0x109A && ch <= 0x109D) || (ch >= 0x17B4 && ch <= 0x17D3) ||
			       ch == 0x17DD || (ch >= 0x1A55 && ch <= 0x1A7F) || (ch >= 0xAA7B && ch <= 0xAA7D) ||
			       (ch >= 0xAAB0 && ch <= 0xAAC2 && ch != 0xAAB5 && ch != 0xAAB6 && ch != 0xAAB9 && ch != 0xAABA && ch != 0xAABB &&
			        ch != 0xAABC && ch != 0xAABD && ch != 0xAAC0 && ch != 0xAAC2) ||
			       (ch >= 0xAAEB && ch <= 0xAAEF) || ch == 0xAAF5 || ch == 0xAAF6;
		}

		class line_breaker
		{
			public:
				line_breaker(const std::u32string& t, const line_break_options& o)
					: text(t), opt(o), n(t.size()), cls(n), flags(n), letter(n), eff(n), base(n), attached(n, false)
				{
				}

				void classify();
				void attach_marks();
				uint8_t break_before(size_t i) const;
				// true when no rule but LB7, LB18, LB23, LB25 and LB28 can apply: result has the break before i
				bool plain_break(size_t i, uint8_t& result) const;

			private:
				// the characters around a possible break; a and the rest are units: a character with the marks on it
				struct place
				{
						size_t i;
						long a;
						int A;
						int B;
						char32_t ca;
						char32_t cb;
						long nx; // the unit after i, its class
						int N;
						long pa; // the unit before a, its class
						int PA;
				};

				const std::u32string& text;
				const line_break_options& opt;
				const size_t n;
				std::vector<uint8_t> cls;
				std::vector<uint16_t> flags;
				// letters and digits no tailoring breaks at
				std::vector<uint8_t> letter;

				// LB9, LB10: base[i] is the unit whose class (eff) and flags count for i
				std::vector<uint8_t> eff;
				std::vector<size_t> base;
				std::vector<bool> attached;

				static constexpr int undecided = -1;
				int tailored(const place& p) const;
				int spaces_and_closings(const place& p) const;
				int quotes_and_hyphens(const place& p) const;
				bool in_number(const place& p) const;
				uint8_t words_and_scripts(const place& p) const;

				long prev_unit(size_t j) const
				{
					if(j == 0) return -1;
					return (long) base[j - 1];
				}

				long next_unit(size_t j) const
				{
					size_t k = j + 1;
					while(k < n && attached[k])
						k++;
					return k < n ? (long) k : -1;
				}

				bool ea(long j) const { return j >= 0 && (flags[base[j]] & f_east_asian); }

				long before_spaces(long j) const
				{
					while(j >= 0 && eff[j] == lb_SP)
						j = prev_unit(j);
					return j;
				}
		};

		void line_breaker::classify()
		{
			const bool strict = opt.css && opt.line_break == line_break_strict;
			const bool plain = opt.css && opt.line_break != line_break_anywhere;

			for(size_t i = 0; i < n; i++)
			{
				uint16_t v = lb_value(text[i]);
				int c = v & 0x3F;
				flags[i] = v;

				// LB1
				switch(c)
				{
				case lb_AI:
				case lb_SG:
				case lb_XX:
					c = lb_AL;
					break;

				case lb_SA:
					c = south_east_asian_mark(text[i]) ? lb_CM : lb_AL;
					break;

				case lb_CJ:
					c = strict || !opt.css ? lb_NS : lb_ID;
					break;

				default:
					break;
				}

				if(opt.css)
				{
					if(opt.word_break == word_break_break_all && any_of(c, {lb_AL, lb_HL, lb_NU}))
						c = lb_ID;
					else if(opt.word_break == word_break_keep_all && any_of(c, {lb_ID, lb_H2, lb_H3, lb_JL, lb_JV, lb_JT}))
						c = lb_AL;
				}

				cls[i] = (uint8_t) c;
				letter[i] = plain && (c == lb_AL || c == lb_HL || c == lb_NU) && (text[i] >= 0x80 || ascii_alnum(text[i]));
			}
		}

		void line_breaker::attach_marks()
		{
			for(size_t i = 0; i < n; i++)
			{
				int c = cls[i];
				if((c == lb_CM || c == lb_ZWJ) && i > 0 && !any_of(cls[i - 1], {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW}))
				{
					attached[i] = true;
					base[i] = base[i - 1];
					eff[i] = eff[i - 1];
				}
				else
				{
					base[i] = i;
					eff[i] = (uint8_t) ((c == lb_CM || c == lb_ZWJ) ? lb_AL : c);
				}
			}
		}

		bool line_breaker::plain_break(size_t i, uint8_t& result) const
		{
			if(letter[i - 1])
			{
				if(!letter[i] && cls[i] != lb_SP) return false;

				result = lb_no_break;
				return true;
			}

			if(cls[i - 1] != lb_SP || !letter[i] || i < 2 || !letter[i - 2]) return false;

			result = lb_allowed;
			return true;
		}

		uint8_t line_breaker::break_before(size_t i) const
		{
			const long a = (long) base[i - 1];
			const int A0 = cls[i - 1];
			const int B0 = cls[i];

			// LB4, LB5
			if(A0 == lb_BK)
			{
				return lb_mandatory;
			}
			if(A0 == lb_CR && B0 == lb_LF) return lb_no_break;
			if(A0 == lb_CR || A0 == lb_LF || A0 == lb_NL)
			{
				return lb_mandatory;
			}

			// LB6, LB7
			if(any_of(B0, {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW})) return lb_no_break;

			// LB8
			{
				long j = before_spaces(a);
				if(j >= 0 && cls[j] == lb_ZW)
				{
					return lb_allowed;
				}
			}

			// LB8a
			if(A0 == lb_ZWJ) return lb_no_break;

			// LB9
			if(attached[i]) return lb_no_break;

			if(opt.css && opt.line_break == line_break_anywhere)
			{
				return lb_allowed;
			}

			const int A = eff[a];
			const int B = eff[i];
			const char32_t ca = text[a];
			const char32_t cb = text[i];
			const long nx = next_unit(i);
			const int N = nx >= 0 ? eff[nx] : -1;
			const long pa = prev_unit((size_t) a);
			const int PA = pa >= 0 ? eff[pa] : -1;

			const place p{i, a, A, B, ca, cb, nx, N, pa, PA};

			if(opt.css && ascii_visible(text[i - 1]) && ascii_visible(cb))
			{
				const bool breaks = opt.word_break == word_break_break_all ? ascii_break_all(text[i - 1], cb)
				                                                           : ascii_break(i > 1 ? text[i - 2] : 0, text[i - 1], cb);
				return breaks ? lb_allowed : lb_no_break;
			}

			if(opt.css && opt.word_break == word_break_break_all)
			{
				// class ID by now, but they break at a few signs as letters, not as ideographs
				auto letter = [&](long j)
				{
					return any_of(flags[j] & 0x3F, {lb_AL, lb_AI, lb_HL, lb_NU, lb_SA});
				};

				if(letter(a) && (cb == '-' || cb == '|')) return lb_allowed;
				if(letter((long) i) && ca == '+') return lb_allowed;
				if(letter((long) i) && ca == '-') return lb_no_break;
			}

			if(int r = tailored(p); r != undecided) return (uint8_t) r;
			if(int r = spaces_and_closings(p); r != undecided) return (uint8_t) r;
			if(int r = quotes_and_hyphens(p); r != undecided) return (uint8_t) r;
			return words_and_scripts(p);
		}

		// css-text-3 line-break
		int line_breaker::tailored(const place& p) const
		{
			const auto& [i, a, A, B, ca, cb, nx, N, pa, PA] = p;

			if(opt.css && A != lb_SP)
			{
				const bool loose = opt.line_break == line_break_loose;
				const bool wide = flags[i] & (f_east_asian | f_ambiguous);

				if(loose && (iteration_mark(cb) || B == lb_IN))
				{
					return lb_allowed;
				}

				if(opt.cjk)
				{
					if(opt.line_break != line_break_strict && cjk_hyphen(cb))
					{
						return lb_allowed;
					}
					if(loose && (centered_punct(cb) || centered_punct(ca)))
					{
						return lb_allowed;
					}
					if(loose && (B == lb_PO || B == lb_PR) && wide)
					{
						return lb_allowed;
					}
					if(!loose && B == lb_PR && wide) return lb_no_break;
				}
			}

			return undecided;
		}

		int line_breaker::spaces_and_closings(const place& p) const
		{
			const auto& [i, a, A, B, ca, cb, nx, N, pa, PA] = p;

			// LB11
			if(A == lb_WJ || B == lb_WJ) return lb_no_break;

			// LB12, LB12a
			if(A == lb_GL) return lb_no_break;
			if(B == lb_GL && !any_of(A, {lb_SP, lb_BA, lb_HY, lb_HH})) return lb_no_break;

			// LB13
			if(any_of(B, {lb_CL, lb_CP, lb_EX, lb_SY})) return lb_no_break;

			const long sp = before_spaces(a);

			// LB14
			if(sp >= 0 && eff[sp] == lb_OP) return lb_no_break;

			// LB15a
			if(sp >= 0 && eff[sp] == lb_QU && (flags[sp] & f_pi))
			{
				long q = prev_unit((size_t) sp);
				if(q < 0 || any_of(eff[q], {lb_BK, lb_CR, lb_LF, lb_NL, lb_OP, lb_QU, lb_GL, lb_SP, lb_ZW})) return lb_no_break;
			}

			// LB15b
			if(B == lb_QU && (flags[i] & f_pf) &&
			   (N < 0 || any_of(N, {lb_SP, lb_GL, lb_WJ, lb_CL, lb_QU, lb_CP, lb_EX, lb_IS, lb_SY, lb_BK, lb_CR, lb_LF, lb_NL, lb_ZW})))
				return lb_no_break;

			// LB15c
			if(A == lb_SP && B == lb_IS && N == lb_NU)
			{
				return lb_allowed;
			}

			// LB15d
			if(B == lb_IS) return lb_no_break;

			// LB16
			if(B == lb_NS && sp >= 0 && any_of(eff[sp], {lb_CL, lb_CP})) return lb_no_break;

			// LB17
			if(B == lb_B2 && sp >= 0 && eff[sp] == lb_B2) return lb_no_break;

			// LB18
			if(A == lb_SP)
			{
				return lb_allowed;
			}

			return undecided;
		}

		int line_breaker::quotes_and_hyphens(const place& p) const
		{
			const auto& [i, a, A, B, ca, cb, nx, N, pa, PA] = p;

			// LB19
			if(B == lb_QU && !(flags[i] & f_pi)) return lb_no_break;
			if(A == lb_QU && !(flags[a] & f_pf)) return lb_no_break;

			// LB19a
			if(B == lb_QU)
			{
				if(!ea(a)) return lb_no_break;
				if(nx < 0 || !ea(nx)) return lb_no_break;
			}
			if(A == lb_QU)
			{
				if(!ea((long) i)) return lb_no_break;
				if(pa < 0 || !ea(pa)) return lb_no_break;
			}

			// LB20
			if(A == lb_CB || B == lb_CB)
			{
				return lb_allowed;
			}

			// LB20a
			if(any_of(A, {lb_HY, lb_HH}) && any_of(B, {lb_AL, lb_HL}) &&
			   (pa < 0 || any_of(PA, {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW, lb_CB, lb_GL})))
				return lb_no_break;

			// LB21
			if(any_of(B, {lb_BA, lb_HH, lb_HY, lb_NS}) || A == lb_BB) return lb_no_break;

			// LB21a
			if(PA == lb_HL && any_of(A, {lb_HY, lb_HH}) && B != lb_HL) return lb_no_break;

			// LB21b
			if(A == lb_SY && B == lb_HL) return lb_no_break;

			return undecided;
		}

		// LB25
		bool line_breaker::in_number(const place& p) const
		{
			const auto& [i, a, A, B, ca, cb, nx, N, pa, PA] = p;

			const long nn = nx >= 0 ? next_unit((size_t) nx) : -1;
			const int NN = nn >= 0 ? eff[nn] : -1;
			const bool isn = B == lb_NU || (B == lb_IS && N == lb_NU);

			if(any_of(A, {lb_PR, lb_PO}) && (isn || (any_of(B, {lb_OP, lb_HY}) && (N == lb_NU || (N == lb_IS && NN == lb_NU)))))
				return true;
			if(any_of(A, {lb_OP, lb_HY}) && isn) return true;
			if(A == lb_IS && B == lb_NU) return true;
			if(A == lb_NU && any_of(B, {lb_NU, lb_SY, lb_IS})) return true;

			auto number_before = [&](long j)
			{
				bool nu = false;
				while(j >= 0 && any_of(eff[j], {lb_NU, lb_SY, lb_IS}))
				{
					if(eff[j] == lb_NU) nu = true;
					j = prev_unit((size_t) j);
				}
				return nu;
			};

			if(any_of(B, {lb_NU, lb_SY, lb_IS, lb_CL, lb_CP}) && number_before(a)) return true;

			if(any_of(B, {lb_PO, lb_PR}))
			{
				long j = a;
				if(any_of(eff[j], {lb_CL, lb_CP})) j = prev_unit((size_t) j);
				if(number_before(j)) return true;
			}

			return false;
		}

		uint8_t line_breaker::words_and_scripts(const place& p) const
		{
			const auto& [i, a, A, B, ca, cb, nx, N, pa, PA] = p;

			// LB22
			if(B == lb_IN) return lb_no_break;

			// LB23
			if((any_of(A, {lb_AL, lb_HL}) && B == lb_NU) || (A == lb_NU && any_of(B, {lb_AL, lb_HL}))) return lb_no_break;

			// LB23a
			if((A == lb_PR && any_of(B, {lb_ID, lb_EB, lb_EM})) || (any_of(A, {lb_ID, lb_EB, lb_EM}) && B == lb_PO)) return lb_no_break;

			// LB24
			if((any_of(A, {lb_PR, lb_PO}) && any_of(B, {lb_AL, lb_HL})) || (any_of(A, {lb_AL, lb_HL}) && any_of(B, {lb_PR, lb_PO})))
				return lb_no_break;

			if(in_number(p)) return lb_no_break;

			// LB26
			if(A == lb_JL && any_of(B, {lb_JL, lb_JV, lb_H2, lb_H3})) return lb_no_break;
			if(any_of(A, {lb_JV, lb_H2}) && any_of(B, {lb_JV, lb_JT})) return lb_no_break;
			if(any_of(A, {lb_JT, lb_H3}) && B == lb_JT) return lb_no_break;

			// LB27
			if(any_of(A, {lb_JL, lb_JV, lb_JT, lb_H2, lb_H3}) && B == lb_PO) return lb_no_break;
			if(A == lb_PR && any_of(B, {lb_JL, lb_JV, lb_JT, lb_H2, lb_H3})) return lb_no_break;

			// LB28
			if(any_of(A, {lb_AL, lb_HL}) && any_of(B, {lb_AL, lb_HL})) return lb_no_break;

			// LB28a
			{
				auto aksara = [&](long j)
				{
					return j >= 0 && (any_of(eff[j], {lb_AK, lb_AS}) || text[j] == 0x25CC);
				};

				if(A == lb_AP && aksara((long) i)) return lb_no_break;
				if(aksara(a) && any_of(B, {lb_VF, lb_VI})) return lb_no_break;
				if(aksara(pa) && A == lb_VI && (B == lb_AK || cb == 0x25CC)) return lb_no_break;
				if(aksara(a) && aksara((long) i) && N == lb_VF) return lb_no_break;
			}

			// LB29
			if(A == lb_IS && any_of(B, {lb_AL, lb_HL})) return lb_no_break;

			// LB30
			if(any_of(A, {lb_AL, lb_HL, lb_NU}) && B == lb_OP && !(flags[i] & f_east_asian)) return lb_no_break;
			if(A == lb_CP && !(flags[a] & f_east_asian) && any_of(B, {lb_AL, lb_HL, lb_NU})) return lb_no_break;

			// LB30a
			if(A == lb_RI && B == lb_RI)
			{
				int count = 0;
				long j = a;
				while(j >= 0 && eff[j] == lb_RI)
				{
					count++;
					j = prev_unit((size_t) j);
				}

				if(count % 2 == 1) return lb_no_break;
			}

			// LB30b
			if(B == lb_EM && (A == lb_EB || ((flags[a] & f_ext_pict) && (flags[a] & f_unassigned)))) return lb_no_break;

			// LB31
			return lb_allowed;
		}
	} // namespace

	void line_breaks(const std::u32string& text, std::vector<uint8_t>& out, const line_break_options& opt)
	{
		const size_t n = text.size();
		out.assign(n + 1, lb_no_break);
		if(!n) return;

		out[n] = lb_mandatory;

		line_breaker breaker(text, opt);
		breaker.classify();
		breaker.attach_marks();

		for(size_t i = 1; i < n; i++)
		{
			if(!breaker.plain_break(i, out[i])) out[i] = breaker.break_before(i);
		}
	}

	namespace
	{
		enum char_kind : uint8_t
		{
			kind_none, // before the text
			kind_letter,
			kind_digit,
			kind_visible, // other visible ASCII
			kind_space,
			kind_newline,
			kind_apostrophe, // U+2019
			kind_other,
		};

		struct seen_char
		{
				char32_t c = 0;
				char_kind kind = kind_none;
		};

		// letters of class AL that carry no marks
		char_kind kind_of(char32_t c)
		{
			static constexpr auto ascii = []
			{
				std::array<char_kind, 0x80> kinds{};
				for(char32_t i = 0; i < kinds.size(); i++)
				{
					kinds[i] = i >= '0' && i <= '9' ? kind_digit
					           : ascii_alnum(i)     ? kind_letter
					           : ascii_visible(i)   ? kind_visible
					           : i == ' '           ? kind_space
					           : i == '\n'          ? kind_newline
					                                : kind_other;
				}

				return kinds;
			}();

			if(c < 0x80) return ascii[c];
			if(c >= 0xC0 && c <= 0x24F) return c == 0xD7 || c == 0xF7 ? kind_other : kind_letter;
			if((c >= 0x400 && c <= 0x481) || (c >= 0x48A && c <= 0x52F)) return kind_letter;

			return c == 0x2019 ? kind_apostrophe : kind_other;
		}

		// as el_text_detail::each_code_point reads it
		seen_char char_at(const std::string& s, size_t i, size_t& len)
		{
			const auto b = static_cast<unsigned char>(s[i]);
			len = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
			if(i + len > s.size()) len = 1;

			char32_t c = len == 1 ? b : len == 2 ? (b & 0x1F) : len == 3 ? (b & 0x0F) : (b & 0x07);
			for(size_t k = 1; k < len; k++)
				c = (c << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);

			return {c, kind_of(c)};
		}

		constexpr int needs_rules = -1;

		// after a space; word: the last character before the spaces, next: the one after c
		int break_after_space(const seen_char& word, const seen_char& at, const seen_char& next)
		{
			auto one_of = [](char32_t c, const char* list)
			{
				return strchr(list, static_cast<int>(c)) != nullptr;
			};

			if(word.kind == kind_other || at.kind == kind_apostrophe) return needs_rules;
			if(word.kind == kind_visible && one_of(word.c, "([{")) return lb_no_break;
			if(at.kind != kind_visible) return lb_allowed;
			if(one_of(at.c, "!)/?]}")) return lb_no_break;

			// ".5" may start a line
			if(!one_of(at.c, ",.:;")) return lb_allowed;
			if(next.kind == kind_other) return needs_rules;

			return next.kind == kind_digit ? lb_allowed : lb_no_break;
		}

		// what line_breaker::break_before gives between two characters it has the simplest rules for
		int simple_break(const seen_char& before, const seen_char& last, const seen_char& at)
		{
			if(last.kind == kind_none) return lb_no_break;
			if(last.kind == kind_other || at.kind == kind_other) return needs_rules;
			if(last.kind == kind_newline) return lb_mandatory;
			if(at.kind == kind_space || at.kind == kind_newline) return lb_no_break;
			if(last.c < 0x80 && at.c < 0x80) return ascii_break(before.c, last.c, at.c) ? lb_allowed : lb_no_break;
			if(at.kind != kind_letter || last.kind != kind_visible) return lb_no_break;

			if(last.c == '-')
			{
				if(before.kind == kind_other) return needs_rules;
				return is_one_of(before.kind, kind_none, kind_space, kind_newline) ? lb_no_break : lb_allowed;
			}

			return strchr("!?/}|", static_cast<int>(last.c)) ? lb_allowed : lb_no_break;
		}

		// the breaks before the characters of [from, last] by all the rules, which look no further than [begin, end)
		void breaks_by_rules(const std::string& text, size_t begin, size_t end, size_t from, size_t last, const line_break_options& opt,
		                     std::vector<uint8_t>& out)
		{
			std::u32string part;
			std::vector<size_t> places;
			for(size_t i = begin; i < end;)
			{
				size_t len = 1;
				part.push_back(char_at(text, i, len).c);
				places.push_back(i);
				i += len;
			}

			std::vector<uint8_t> breaks;
			line_breaks(part, breaks, opt);
			for(size_t k = 0; k < part.size(); k++)
			{
				if(places[k] >= from && places[k] <= last) out[places[k]] = breaks[k];
			}
		}
	} // namespace

	void line_breaks(const std::string& text, std::vector<uint8_t>& out, const line_break_options& opt)
	{
		const size_t n = text.size();
		out.assign(n + 1, lb_no_break);
		if(!n) return;

		out[n] = lb_mandatory;
		if(!opt.css || opt.line_break == line_break_anywhere || opt.word_break == word_break_break_all)
		{
			breaks_by_rules(text, 0, n, 0, n, opt, out);
			return;
		}

		seen_char before;
		seen_char last;
		seen_char word; // the last one that is no space
		// The rules look at most two characters away from a break and over runs of spaces, marks, numbers and flags: two
		// letters in a row end all of it. The last such pair:
		size_t pair = 0;
		size_t last_at = 0;

		for(size_t i = 0; i < n;)
		{
			size_t len = 1;
			seen_char at = char_at(text, i, len);

			int rule = lb_no_break;
			if(last.kind == kind_letter && at.kind == kind_letter)
			{
				// the rest of the word
				while(i + len < n && static_cast<unsigned char>(text[i + len]) < 0x80 &&
				      kind_of(static_cast<unsigned char>(text[i + len])) == kind_letter)
				{
					last = at;
					last_at = i;
					i += len;
					len = 1;
					at = {static_cast<unsigned char>(text[i]), kind_letter};
				}

				pair = last_at;
			}
			else if(last.kind == kind_space && at.kind != kind_other && at.kind != kind_space && at.kind != kind_newline)
			{
				size_t next_len = 1;
				rule = break_after_space(word, at, i + len < n ? char_at(text, i + len, next_len) : seen_char());
			}
			else
				rule = simple_break(before, last, at);

			if(rule == needs_rules)
			{
				size_t to = n;
				size_t end = n;
				size_t was_at = i;
				bool letter = false;
				for(size_t k = i + len; k < n;)
				{
					size_t next_len = 1;
					const seen_char next = char_at(text, k, next_len);
					if(letter && next.kind == kind_letter)
					{
						to = was_at;
						end = k + next_len;
						break;
					}

					letter = next.kind == kind_letter;
					was_at = k;
					k += next_len;
				}

				breaks_by_rules(text, pair, end, i, to, opt, out);
				if(to == n) return;

				// goes on after the pair's first letter
				i = to;
				at = char_at(text, i, len);
			}
			else if(rule != lb_no_break)
				out[i] = static_cast<uint8_t>(rule);

			before = last;
			last = at;
			last_at = i;
			if(at.kind != kind_space) word = at;
			i += len;
		}
	}

	int line_break_test(const char* path)
	{
		std::ifstream f(path);
		if(!f) return -1;

		std::string line;
		int failed = 0;
		int total = 0;

		line_break_options opt;
		opt.css = false;

		while(std::getline(f, line))
		{
			size_t hash = line.find('#');
			std::string test = trim(line.substr(0, hash));
			if(test.empty()) continue;

			std::u32string text;
			std::vector<uint8_t> expected;

			std::istringstream in(test);
			std::string tok;
			while(in >> tok)
			{
				if(tok == "\xC3\xB7")
					expected.push_back(1); // ÷
				else if(tok == "\xC3\x97")
					expected.push_back(0); // ×
				else
					text += (char32_t) strtoul(tok.c_str(), nullptr, 16);
			}

			std::vector<uint8_t> got;
			line_breaks(text, got, opt);
			total++;

			bool ok = true;
			for(size_t i = 1; i < text.size(); i++)
			{
				if((got[i] != lb_no_break) != (expected[i] != 0)) ok = false;
			}

			if(!ok)
			{
				if(failed < 30)
				{
					std::string g;
					for(size_t i = 0; i < text.size(); i++)
					{
						char buf[16];
						snprintf(buf, sizeof(buf), "%s%04X ", i == 0 ? "" : (got[i] ? "÷ " : "× "), (unsigned) text[i]);
						g += buf;
					}

					printf("FAIL %s\n  got  %s\n", test.c_str(), g.c_str());
				}

				failed++;
			}
		}

		printf("line breaks: %d of %d passed\n", total - failed, total);
		return failed;
	}
} // namespace yurba::html
