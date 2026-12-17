#include <yurba/html/unicode.h>
#include "unicode_data.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace yurba::html::unicode
{
    namespace
    {
        using namespace unicode_data;

        bool has_name(const char* names, const char* name)
        {
            size_t len = strlen(name);
            for(const char* p = names;;)
            {
                const char* comma = strchr(p, ',');
                size_t      n     = comma ? size_t(comma - p) : strlen(p);
                if(n == len && !memcmp(p, name, n)) return true;
                if(!comma) return false;
                p = comma + 1;
            }
        }

        template<size_t N> const named* find_named(const named (&table)[N], const char* name)
        {
            for(const named& e : table)
            {
                if(has_name(e.names, name)) return &e;
            }
            return nullptr;
        }

        struct merger
        {
            void (*add)(void*, uint32_t, uint32_t);
            void*    opaque;
            bool     open  = false;
            uint32_t first = 0;
            uint32_t last  = 0;

            void put(uint32_t a, uint32_t b)
            {
                if(open && a == last + 1)
                {
                    last = b;
                    return;
                }
                flush();
                open  = true;
                first = a;
                last  = b;
            }
            void flush()
            {
                if(open) add(opaque, first, last);
                open = false;
            }
        };

        bool general_category(const char* value, merger& out)
        {
            const named* gc = find_named(gc_values, value);
            if(!gc) return false;
            // a group is a mask with the high bit set, a value is its index
            uint32_t mask = gc->value & 0x80000000u ? gc->value : 1u << gc->value;
            for(const value_range& r : gc_ranges)
            {
                if(mask & (1u << r.value)) out.put(r.first, r.last);
            }
            return true;
        }

        bool script(const char* value, bool extensions, merger& out)
        {
            const named* sc = find_named(scripts, value);
            if(!sc) return false;
            if(!extensions)
            {
                for(const value_range& r : sc_ranges)
                {
                    if(r.value == sc->value) out.put(r.first, r.last);
                }
                return true;
            }
            for(const value_range& r : scx_ranges)
            {
                const range& set = scx_sets[r.value];
                const uint16_t* begin = scx_pool + set.first;
                if(std::find(begin, begin + set.last, sc->value) != begin + set.last) out.put(r.first, r.last);
            }
            return true;
        }

        bool binary(const char* name, merger& out)
        {
            for(const unicode_data::property& p : props)
            {
                if(!has_name(p.names, name)) continue;
                for(uint32_t i = 0; i < p.count; i++) out.put(prop_ranges[p.offset + i].first, prop_ranges[p.offset + i].last);
                return true;
            }
            return false;
        }

        // Hangul syllables, Unicode §3.12
        constexpr uint32_t s_base = 0xAC00, l_base = 0x1100, v_base = 0x1161, t_base = 0x11A7;
        constexpr uint32_t l_count = 19, v_count = 21, t_count = 28, n_count = v_count * t_count, s_count = l_count * n_count;

        uint8_t combining_class(uint32_t cp)
        {
            auto it = std::upper_bound(std::begin(ccc_ranges), std::end(ccc_ranges), cp,
                                       [](uint32_t c, const value_range& r) { return c < r.first; });
            if(it == std::begin(ccc_ranges)) return 0;
            --it;
            return cp <= it->last ? (uint8_t) it->value : 0;
        }

        void decompose(uint32_t cp, bool compat, std::u32string& out)
        {
            if(cp >= s_base && cp < s_base + s_count)
            {
                uint32_t s = cp - s_base;
                out += char32_t(l_base + s / n_count);
                out += char32_t(v_base + (s % n_count) / t_count);
                if(s % t_count) out += char32_t(t_base + s % t_count);
                return;
            }
            auto it = std::lower_bound(std::begin(decompositions), std::end(decompositions), cp,
                                       [](const decomposition& d, uint32_t c) { return d.cp < c; });
            if(it != std::end(decompositions) && it->cp == cp)
            {
                uint16_t offset = compat ? it->nfkd : it->nfd;
                uint8_t  count  = compat ? it->nfkd_count : it->nfd_count;
                if(count)
                {
                    for(uint8_t i = 0; i < count; i++) out += char32_t(decomposition_pool[offset + i]);
                    return;
                }
            }
            out += char32_t(cp);
        }

        uint32_t compose(uint32_t a, uint32_t b)
        {
            if(a >= l_base && a < l_base + l_count && b >= v_base && b < v_base + v_count)
            {
                return s_base + ((a - l_base) * v_count + (b - v_base)) * t_count;
            }
            if(a >= s_base && a < s_base + s_count && (a - s_base) % t_count == 0 && b > t_base && b < t_base + t_count)
            {
                return a + (b - t_base);
            }
            auto it = std::lower_bound(std::begin(compositions), std::end(compositions), std::make_pair(a, b),
                                       [](const composition& c, const std::pair<uint32_t, uint32_t>& k) {
                                           return c.first < k.first || (c.first == k.first && c.second < k.second);
                                       });
            if(it != std::end(compositions) && it->first == a && it->second == b) return it->composite;
            return 0;
        }
    } // namespace

    bool property(const char* name, const char* value, void (*add)(void* opaque, uint32_t first, uint32_t last),
                  void* opaque)
    {
        merger out{add, opaque};
        bool   ok;
        auto   is = [name](const char* a, const char* b) { return !strcmp(name, a) || !strcmp(name, b); };
        if(value)
        {
            if(is("General_Category", "gc")) ok = general_category(value, out);
            else if(is("Script", "sc")) ok = script(value, false, out);
            else if(is("Script_Extensions", "scx")) ok = script(value, true, out);
            else ok = false;
        } else
        {
            ok = general_category(name, out) || binary(name, out);
        }
        out.flush();
        return ok;
    }

    std::u32string normalize(std::u32string_view text, normal_form form)
    {
        bool compat = form == normal_form::nfkc || form == normal_form::nfkd;
        std::u32string d;
        d.reserve(text.size());
        for(char32_t c : text) decompose(c, compat, d);
        // canonical ordering
        for(size_t i = 0; i < d.size();)
        {
            if(!combining_class(d[i]))
            {
                i++;
                continue;
            }
            size_t end = i;
            while(end < d.size() && combining_class(d[end])) end++;
            if(end - i > 1)
            {
                std::stable_sort(d.begin() + i, d.begin() + end,
                                 [](char32_t a, char32_t b) { return combining_class(a) < combining_class(b); });
            }
            i = end;
        }
        if(form == normal_form::nfd || form == normal_form::nfkd || d.empty()) return d;
        // canonical composition, after UAX #15's sample code
        size_t   starter     = 0;
        uint32_t starter_ch  = d[0];
        int      last_class  = combining_class(starter_ch) ? 256 : 0;
        size_t   out         = 1;
        for(size_t i = 1; i < d.size(); i++)
        {
            uint32_t ch       = d[i];
            int      ch_class = combining_class(ch);
            uint32_t c        = compose(starter_ch, ch);
            if(c && (last_class < ch_class || last_class == 0))
            {
                d[starter] = char32_t(c);
                starter_ch = c;
                continue;
            }
            if(!ch_class)
            {
                starter    = out;
                starter_ch = ch;
            }
            last_class = ch_class;
            d[out++]   = char32_t(ch);
        }
        d.resize(out);
        return d;
    }

    int normalization_test(const char* path)
    {
        FILE* f = fopen(path, "rb");
        if(!f)
        {
            printf("can't read %s\n", path);
            return -1;
        }
        auto parse = [](const char* s, const char* end) {
            std::u32string out;
            while(s < end)
            {
                char* next;
                unsigned long cp = strtoul(s, &next, 16);
                if(next == s) break;
                out += char32_t(cp);
                s = next;
            }
            return out;
        };
        auto hex = [](const std::u32string& s) {
            std::string out;
            char        buf[12];
            for(char32_t c : s)
            {
                snprintf(buf, sizeof(buf), "%s%04X", out.empty() ? "" : " ", (unsigned) c);
                out += buf;
            }
            return out;
        };
        int                failed = 0, checked = 0;
        bool               part1  = false;
        std::vector<char>  in_part1(0x110000);
        char               line[1024];
        const normal_form  forms[] = {normal_form::nfc, normal_form::nfd, normal_form::nfkc, normal_form::nfkd};
        const char*        names[] = {"NFC", "NFD", "NFKC", "NFKD"};
        auto expect = [&](const std::u32string& want, const std::u32string& from, int form, const char* src) {
            checked++;
            std::u32string got = normalize(from, forms[form]);
            if(got == want) return;
            if(++failed <= 20)
                printf("%s(%s) = %s, expected %s  [%s]\n", names[form], hex(from).c_str(), hex(got).c_str(),
                       hex(want).c_str(), src);
        };
        while(fgets(line, sizeof(line), f))
        {
            if(line[0] == '@')
            {
                part1 = !strncmp(line, "@Part1", 6);
                continue;
            }
            if(line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
            // c1;c2;c3;c4;c5; # comment
            std::u32string c[5];
            const char*    p = line;
            int            i = 0;
            for(; i < 5; i++)
            {
                const char* semi = strchr(p, ';');
                if(!semi) break;
                c[i] = parse(p, semi);
                p    = semi + 1;
            }
            if(i < 5) continue;
            if(part1 && c[0].size() == 1) in_part1[c[0][0]] = 1;
            // UAX #15's invariants: c2 = NFC(c1..c3), c4 = NFC(c4, c5); c3 = NFD(c1..c3), c5 = NFD(c4, c5);
            // c4 = NFKC(c1..c5); c5 = NFKD(c1..c5)
            for(int k = 0; k < 3; k++) expect(c[1], c[k], 0, line);
            for(int k = 3; k < 5; k++) expect(c[3], c[k], 0, line);
            for(int k = 0; k < 3; k++) expect(c[2], c[k], 1, line);
            for(int k = 3; k < 5; k++) expect(c[4], c[k], 1, line);
            for(int k = 0; k < 5; k++) expect(c[3], c[k], 2, line);
            for(int k = 0; k < 5; k++) expect(c[4], c[k], 3, line);
        }
        fclose(f);
        // every other code point is its own normal form
        for(uint32_t cp = 0; cp < 0x110000; cp++)
        {
            if(in_part1[cp] || (cp >= 0xD800 && cp < 0xE000)) continue;
            std::u32string s(1, char32_t(cp));
            for(int form = 0; form < 4; form++) expect(s, s, form, "not in part 1");
        }
        printf("normalization: %d of %d checks passed\n", checked - failed, checked);
        return failed;
    }
} // namespace yurba::html::unicode
