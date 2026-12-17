#include "html.h"
#include "line_break.h"
#include "line_break_tables.h"
#include "css_values.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace yurba::html
{
    namespace
    {
        uint16_t lb_value(char32_t c)
        {
            size_t lo = 0, hi = sizeof(lb_ranges) / sizeof(lb_ranges[0]);
            while(lo < hi)
            {
                size_t mid = (lo + hi) / 2;
                if(lb_ranges[mid].last < c) lo = mid + 1;
                else hi = mid;
            }
            return lo < sizeof(lb_ranges) / sizeof(lb_ranges[0]) ? lb_ranges[lo].value : 0;
        }

        constexpr uint16_t f_east_asian = 0x40, f_ext_pict = 0x80, f_unassigned = 0x100, f_pi = 0x200, f_pf = 0x400, f_ambiguous = 0x800;

        bool any_of(int c, std::initializer_list<int> list) { return std::ranges::contains(list, c); }

        // css-text-3 line-break tailorings
        bool cjk_hyphen(char32_t c) { return c == 0x2010 || c == 0x2013 || c == 0x301C || c == 0x30A0; }
        bool iteration_mark(char32_t c) { return c == 0x3005 || c == 0x303B || c == 0x309D || c == 0x309E || c == 0x30FD || c == 0x30FE; }
        bool centered_punct(char32_t c)
        {
            return c == 0x30FB || c == 0xFF1A || c == 0xFF1B || c == 0xFF65 || c == 0x203C || c == 0x2047 || c == 0x2048 ||
                   c == 0x2049 || c == 0xFF01 || c == 0xFF1F;
        }

        bool ascii_visible(char32_t c) { return c > 0x20 && c < 0x7F; }

        // Chrome does not apply UAX #14 between two visible ASCII characters: it has a table of its own, read off it here
        // for every pair. "and/or" and "a!b" don't break, "-x" does after its hyphen, "ab-12" does but "-12" doesn't.
        bool ascii_break(char32_t before, char32_t a, char32_t b)
        {
            auto one_of = [](char32_t c, const char* list) { return strchr(list, (int) c) != nullptr; };
            auto alnum  = [](char32_t c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
            if(a == '-')
            {
                // a minus sign stays with its number
                if(b >= '0' && b <= '9') return alnum(before);
                return !one_of(b, "!$),./:;?]}");
            }
            if(a == '?') return !one_of(b, "!\"'),./:;?]}");
            return one_of(b, "(<[{") && !alnum(a) && !one_of(a, "$'(/<@^_`[{");
        }
    } // namespace

    void line_breaks(const std::u32string& text, std::vector<uint8_t>& out, const line_break_options& opt)
    {
        const size_t n = text.size();
        out.assign(n + 1, lb_no_break);
        if(!n) return;
        out[n] = lb_mandatory;
        std::vector<uint8_t>  cls(n);
        std::vector<uint16_t> flags(n);
        const bool            strict = opt.css && opt.line_break == line_break_strict;
        for(size_t i = 0; i < n; i++)
        {
            uint16_t v = lb_value(text[i]);
            int      c = v & 0x3F;
            flags[i]   = v;
            // LB1
            switch(c)
            {
            case lb_AI:
            case lb_SG:
            case lb_XX:
                c = lb_AL;
                break;
            case lb_SA:
                {
                    // Mn and Mc become CM; the table has no general category, so they go by range
                    char32_t ch   = text[i];
                    bool     mark = (ch >= 0x0E31 && ch <= 0x0E3A && ch != 0x0E32 && ch != 0x0E33) ||
                                (ch >= 0x0E47 && ch <= 0x0E4E) || (ch >= 0x0EB1 && ch <= 0x0EBC && ch != 0x0EB2 && ch != 0x0EB3) ||
                                (ch >= 0x0EC8 && ch <= 0x0ECE) || (ch >= 0x102B && ch <= 0x103E) || (ch >= 0x1056 && ch <= 0x1059) ||
                                (ch >= 0x105E && ch <= 0x1060) || (ch >= 0x1062 && ch <= 0x1064) || (ch >= 0x1067 && ch <= 0x106D) ||
                                (ch >= 0x1071 && ch <= 0x1074) || (ch >= 0x1082 && ch <= 0x108D) || ch == 0x108F ||
                                (ch >= 0x109A && ch <= 0x109D) || (ch >= 0x17B4 && ch <= 0x17D3) || ch == 0x17DD ||
                                (ch >= 0x1A55 && ch <= 0x1A7F) || (ch >= 0xAA7B && ch <= 0xAA7D) || (ch >= 0xAAB0 && ch <= 0xAAC2 && ch != 0xAAB5 && ch != 0xAAB6 && ch != 0xAAB9 && ch != 0xAABA && ch != 0xAABB && ch != 0xAABC && ch != 0xAABD && ch != 0xAAC0 && ch != 0xAAC2) ||
                                (ch >= 0xAAEB && ch <= 0xAAEF) || ch == 0xAAF5 || ch == 0xAAF6;
                    c = mark ? lb_CM : lb_AL;
                }
                break;
            case lb_CJ:
                c = strict || !opt.css ? lb_NS : lb_ID;
                break;
            default:
                break;
            }
            if(opt.css)
            {
                if(opt.word_break == word_break_break_all && any_of(c, {lb_AL, lb_HL, lb_NU})) c = lb_ID;
                else if(opt.word_break == word_break_keep_all && any_of(c, {lb_ID, lb_H2, lb_H3, lb_JL, lb_JV, lb_JT})) c = lb_AL;
            }
            cls[i] = (uint8_t) c;
        }

        // LB9, LB10: base[i] is the unit whose class (eff) and flags count for i
        std::vector<uint8_t> eff(n);
        std::vector<size_t>  base(n);
        std::vector<bool>    attached(n, false);
        for(size_t i = 0; i < n; i++)
        {
            int c = cls[i];
            if((c == lb_CM || c == lb_ZWJ) && i > 0 && !any_of(cls[i - 1], {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW}))
            {
                attached[i] = true;
                base[i]     = base[i - 1];
                eff[i]      = eff[i - 1];
            } else
            {
                base[i] = i;
                eff[i]  = (uint8_t) ((c == lb_CM || c == lb_ZWJ) ? lb_AL : c);
            }
        }
        auto prev_unit = [&](size_t j) -> long {
            if(j == 0) return -1;
            return (long) base[j - 1];
        };
        auto next_unit = [&](size_t j) -> long {
            size_t k = j + 1;
            while(k < n && attached[k]) k++;
            return k < n ? (long) k : -1;
        };
        auto ea = [&](long j) { return j >= 0 && (flags[base[j]] & f_east_asian); };
        auto before_spaces = [&](long j) {
            while(j >= 0 && eff[j] == lb_SP) j = prev_unit(j);
            return j;
        };

        for(size_t i = 1; i < n; i++)
        {
            const long a  = (long) base[i - 1];
            const int  A0 = cls[i - 1];
            const int  B0 = cls[i];
            auto       set = [&](uint8_t v) { out[i] = v; };
            // LB4, LB5
            if(A0 == lb_BK) { set(lb_mandatory); continue; }
            if(A0 == lb_CR && B0 == lb_LF) continue;
            if(A0 == lb_CR || A0 == lb_LF || A0 == lb_NL) { set(lb_mandatory); continue; }
            // LB6, LB7
            if(any_of(B0, {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW})) continue;
            // LB8
            {
                long j = before_spaces(a);
                if(j >= 0 && cls[j] == lb_ZW) { set(lb_allowed); continue; }
            }
            // LB8a
            if(A0 == lb_ZWJ) continue;
            // LB9
            if(attached[i]) continue;
            if(opt.css && opt.line_break == line_break_anywhere) { set(lb_allowed); continue; }

            const int      A  = eff[a];
            const int      B  = eff[i];
            const char32_t ca = text[a], cb = text[i];
            const long     nx = next_unit(i);
            const int      N  = nx >= 0 ? eff[nx] : -1;
            const long     pa = prev_unit((size_t) a);
            const int      PA = pa >= 0 ? eff[pa] : -1;

            if(opt.css && ascii_visible(text[i - 1]) && ascii_visible(cb))
            {
                if(ascii_break(i > 1 ? text[i - 2] : 0, text[i - 1], cb)) { set(lb_allowed); continue; }
                if(opt.word_break != word_break_break_all) continue;
            }

            // css-text-3 line-break
            if(opt.css && A != lb_SP)
            {
                const bool loose = opt.line_break == line_break_loose;
                const bool wide  = flags[i] & (f_east_asian | f_ambiguous);
                if(loose && (iteration_mark(cb) || B == lb_IN)) { set(lb_allowed); continue; }
                if(opt.cjk)
                {
                    if(opt.line_break != line_break_strict && cjk_hyphen(cb)) { set(lb_allowed); continue; }
                    if(loose && (centered_punct(cb) || centered_punct(ca))) { set(lb_allowed); continue; }
                    if(loose && (B == lb_PO || B == lb_PR) && wide) { set(lb_allowed); continue; }
                    if(!loose && B == lb_PR && wide) continue;
                }
            }

            // LB11
            if(A == lb_WJ || B == lb_WJ) continue;
            // LB12, LB12a
            if(A == lb_GL) continue;
            if(B == lb_GL && !any_of(A, {lb_SP, lb_BA, lb_HY, lb_HH})) continue;
            // LB13
            if(any_of(B, {lb_CL, lb_CP, lb_EX, lb_SY})) continue;
            const long sp = before_spaces(a);
            // LB14
            if(sp >= 0 && eff[sp] == lb_OP) continue;
            // LB15a
            if(sp >= 0 && eff[sp] == lb_QU && (flags[sp] & f_pi))
            {
                long p = prev_unit((size_t) sp);
                if(p < 0 || any_of(eff[p], {lb_BK, lb_CR, lb_LF, lb_NL, lb_OP, lb_QU, lb_GL, lb_SP, lb_ZW})) continue;
            }
            // LB15b
            if(B == lb_QU && (flags[i] & f_pf) &&
               (N < 0 || any_of(N, {lb_SP, lb_GL, lb_WJ, lb_CL, lb_QU, lb_CP, lb_EX, lb_IS, lb_SY, lb_BK, lb_CR, lb_LF, lb_NL, lb_ZW})))
                continue;
            // LB15c
            if(A == lb_SP && B == lb_IS && N == lb_NU) { set(lb_allowed); continue; }
            // LB15d
            if(B == lb_IS) continue;
            // LB16
            if(B == lb_NS && sp >= 0 && any_of(eff[sp], {lb_CL, lb_CP})) continue;
            // LB17
            if(B == lb_B2 && sp >= 0 && eff[sp] == lb_B2) continue;
            // LB18
            if(A == lb_SP) { set(lb_allowed); continue; }
            // LB19
            if(B == lb_QU && !(flags[i] & f_pi)) continue;
            if(A == lb_QU && !(flags[a] & f_pf)) continue;
            // LB19a
            if(B == lb_QU)
            {
                if(!ea(a)) continue;
                if(nx < 0 || !ea(nx)) continue;
            }
            if(A == lb_QU)
            {
                if(!ea((long) i)) continue;
                if(pa < 0 || !ea(pa)) continue;
            }
            // LB20
            if(A == lb_CB || B == lb_CB) { set(lb_allowed); continue; }
            // LB20a
            if(any_of(A, {lb_HY, lb_HH}) && any_of(B, {lb_AL, lb_HL}) &&
               (pa < 0 || any_of(PA, {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW, lb_CB, lb_GL})))
                continue;
            // LB21
            if(any_of(B, {lb_BA, lb_HH, lb_HY, lb_NS}) || A == lb_BB) continue;
            // LB21a
            if(PA == lb_HL && any_of(A, {lb_HY, lb_HH}) && B != lb_HL) continue;
            // LB21b
            if(A == lb_SY && B == lb_HL) continue;
            // LB22
            if(B == lb_IN) continue;
            // LB23
            if((any_of(A, {lb_AL, lb_HL}) && B == lb_NU) || (A == lb_NU && any_of(B, {lb_AL, lb_HL}))) continue;
            // LB23a
            if((A == lb_PR && any_of(B, {lb_ID, lb_EB, lb_EM})) || (any_of(A, {lb_ID, lb_EB, lb_EM}) && B == lb_PO)) continue;
            // LB24
            if((any_of(A, {lb_PR, lb_PO}) && any_of(B, {lb_AL, lb_HL})) || (any_of(A, {lb_AL, lb_HL}) && any_of(B, {lb_PR, lb_PO})))
                continue;
            // LB25
            {
                const long nn  = nx >= 0 ? next_unit((size_t) nx) : -1;
                const int  NN  = nn >= 0 ? eff[nn] : -1;
                const bool isn = B == lb_NU || (B == lb_IS && N == lb_NU);
                if(any_of(A, {lb_PR, lb_PO}) && (isn || (any_of(B, {lb_OP, lb_HY}) && (N == lb_NU || (N == lb_IS && NN == lb_NU)))))
                    continue;
                if(any_of(A, {lb_OP, lb_HY}) && isn) continue;
                if(A == lb_IS && B == lb_NU) continue;
                if(A == lb_NU && any_of(B, {lb_NU, lb_SY, lb_IS})) continue;
                auto number_before = [&](long j) {
                    bool nu = false;
                    while(j >= 0 && any_of(eff[j], {lb_NU, lb_SY, lb_IS}))
                    {
                        if(eff[j] == lb_NU) nu = true;
                        j = prev_unit((size_t) j);
                    }
                    return nu;
                };
                if(any_of(B, {lb_NU, lb_SY, lb_IS, lb_CL, lb_CP}) && number_before(a)) continue;
                if(any_of(B, {lb_PO, lb_PR}))
                {
                    long j = a;
                    if(any_of(eff[j], {lb_CL, lb_CP})) j = prev_unit((size_t) j);
                    if(number_before(j)) continue;
                }
            }
            // LB26
            if(A == lb_JL && any_of(B, {lb_JL, lb_JV, lb_H2, lb_H3})) continue;
            if(any_of(A, {lb_JV, lb_H2}) && any_of(B, {lb_JV, lb_JT})) continue;
            if(any_of(A, {lb_JT, lb_H3}) && B == lb_JT) continue;
            // LB27
            if(any_of(A, {lb_JL, lb_JV, lb_JT, lb_H2, lb_H3}) && B == lb_PO) continue;
            if(A == lb_PR && any_of(B, {lb_JL, lb_JV, lb_JT, lb_H2, lb_H3})) continue;
            // LB28
            if(any_of(A, {lb_AL, lb_HL}) && any_of(B, {lb_AL, lb_HL})) continue;
            // LB28a
            {
                auto aksara = [&](long j) { return j >= 0 && (any_of(eff[j], {lb_AK, lb_AS}) || text[j] == 0x25CC); };
                if(A == lb_AP && aksara((long) i)) continue;
                if(aksara(a) && any_of(B, {lb_VF, lb_VI})) continue;
                if(aksara(pa) && A == lb_VI && (B == lb_AK || cb == 0x25CC)) continue;
                if(aksara(a) && aksara((long) i) && N == lb_VF) continue;
            }
            // LB29
            if(A == lb_IS && any_of(B, {lb_AL, lb_HL})) continue;
            // LB30
            if(any_of(A, {lb_AL, lb_HL, lb_NU}) && B == lb_OP && !(flags[i] & f_east_asian)) continue;
            if(A == lb_CP && !(flags[a] & f_east_asian) && any_of(B, {lb_AL, lb_HL, lb_NU})) continue;
            // LB30a
            if(A == lb_RI && B == lb_RI)
            {
                int  count = 0;
                long j     = a;
                while(j >= 0 && eff[j] == lb_RI)
                {
                    count++;
                    j = prev_unit((size_t) j);
                }
                if(count % 2 == 1) continue;
            }
            // LB30b
            if(B == lb_EM && (A == lb_EB || ((flags[a] & f_ext_pict) && (flags[a] & f_unassigned)))) continue;
            // LB31
            set(lb_allowed);
        }
    }

    int line_break_test(const char* path)
    {
        std::ifstream f(path);
        if(!f) return -1;
        std::string line;
        int         failed = 0, total = 0;
        line_break_options opt;
        opt.css = false;
        while(std::getline(f, line))
        {
            size_t hash = line.find('#');
            std::string test = trim(line.substr(0, hash));
            if(test.empty()) continue;
            std::u32string        text;
            std::vector<uint8_t> expected;
            std::istringstream    in(test);
            std::string           tok;
            while(in >> tok)
            {
                if(tok == "\xC3\xB7") expected.push_back(1);      // ÷
                else if(tok == "\xC3\x97") expected.push_back(0); // ×
                else text += (char32_t) strtoul(tok.c_str(), nullptr, 16);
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
