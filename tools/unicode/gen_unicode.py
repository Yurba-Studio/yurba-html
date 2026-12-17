#!/usr/bin/env python3
"""Writes src/text/line_break_tables.h, unicode_data.h and unicode_tables.h from ICU's ppucd.txt.

  python tools/unicode/gen_unicode.py [ppucd.txt]    (default: deps/icu/ppucd.txt next to the projects)
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))
DEFAULT_PPUCD = os.path.normpath(os.path.join(ROOT, '..', 'deps', 'icu', 'ppucd.txt'))
N = 0x110000

# (long name, alias, ppucd field when not the alias); a None field is computed here
BINARY = [
    ('ASCII_Hex_Digit', 'AHex'), ('Bidi_Control', 'Bidi_C'), ('Dash',), ('Deprecated', 'Dep'),
    ('Diacritic', 'Dia'), ('Extender', 'Ext'), ('Hex_Digit', 'Hex'), ('IDS_Unary_Operator', 'IDSU'),
    ('IDS_Binary_Operator', 'IDSB'), ('IDS_Trinary_Operator', 'IDST'), ('Ideographic', 'Ideo'),
    ('Join_Control', 'Join_C'), ('Logical_Order_Exception', 'LOE'), ('Modifier_Combining_Mark', 'MCM'),
    ('Noncharacter_Code_Point', 'NChar'), ('Pattern_Syntax', 'Pat_Syn'), ('Pattern_White_Space', 'Pat_WS'),
    ('Quotation_Mark', 'QMark'), ('Radical',), ('Regional_Indicator', 'RI'), ('Sentence_Terminal', 'STerm'),
    ('Soft_Dotted', 'SD'), ('Terminal_Punctuation', 'Term'), ('Unified_Ideograph', 'UIdeo'),
    ('Variation_Selector', 'VS'), ('White_Space', 'space', 'WSpace'), ('Bidi_Mirrored', 'Bidi_M'), ('Emoji',),
    ('Emoji_Component', 'EComp'), ('Emoji_Modifier', 'EMod'), ('Emoji_Modifier_Base', 'EBase'),
    ('Emoji_Presentation', 'EPres'), ('Extended_Pictographic', 'ExtPict'),
    ('Default_Ignorable_Code_Point', 'DI'), ('ID_Start', 'IDS'), ('Case_Ignorable', 'CI'), ('ASCII', None, None),
    ('Alphabetic', 'Alpha'), ('Any', None, None), ('Assigned', None, None), ('Cased',),
    ('Changes_When_Casefolded', 'CWCF'), ('Changes_When_Casemapped', 'CWCM'), ('Changes_When_Lowercased', 'CWL'),
    ('Changes_When_NFKC_Casefolded', 'CWKCF'), ('Changes_When_Titlecased', 'CWT'),
    ('Changes_When_Uppercased', 'CWU'), ('Grapheme_Base', 'Gr_Base'), ('Grapheme_Extend', 'Gr_Ext'),
    ('ID_Continue', 'IDC'), ('Lowercase', 'Lower'),
    ('Math',), ('Uppercase', 'Upper'), ('XID_Continue', 'XIDC'), ('XID_Start', 'XIDS'),
]

GC = ['Cn', 'Lu', 'Ll', 'Lt', 'Lm', 'Lo', 'Mn', 'Mc', 'Me', 'Nd', 'Nl', 'No', 'Sm', 'Sc', 'Sk', 'So', 'Pc', 'Pd', 'Ps',
      'Pe', 'Pi', 'Pf', 'Po', 'Zs', 'Zl', 'Zp', 'Cc', 'Cf', 'Cs', 'Co']
GC_GROUPS = {'LC': ['Lu', 'Ll', 'Lt']}
for g in 'LMNSPZC':
    GC_GROUPS[g] = [v for v in GC if v[0] == g]

# UAX #14 classes in the order of lb_class (line_break.cpp relies on it)
LB = ['XX', 'BK', 'CR', 'LF', 'CM', 'NL', 'SG', 'WJ', 'ZW', 'GL', 'SP', 'ZWJ', 'B2', 'BA', 'BB', 'HY', 'CB', 'CL', 'CP',
      'EX', 'IN', 'NS', 'OP', 'QU', 'IS', 'NU', 'PO', 'PR', 'SY', 'AI', 'AK', 'AL', 'AP', 'AS', 'CJ', 'EB', 'EM', 'H2',
      'H3', 'HL', 'ID', 'JL', 'JV', 'JT', 'RI', 'SA', 'VF', 'VI', 'HH']

ENUMS = ['gc', 'sc', 'scx', 'lb', 'ea', 'ccc', 'dm', 'dt']

# Hangul is algorithmic, Unicode §3.12
S_BASE, L_BASE, V_BASE, T_BASE = 0xAC00, 0x1100, 0x1161, 0x11A7
L_COUNT, V_COUNT, T_COUNT = 19, 21, 28
N_COUNT = V_COUNT * T_COUNT
S_COUNT = L_COUNT * N_COUNT


def parse_range(text):
    if '..' in text:
        a, b = text.split('..')
        return int(a, 16), int(b, 16)
    return int(text, 16), int(text, 16)


class Ucd:
    """Reads ppucd.txt as ICU does: a cp line inside a block inherits the block's values, other lines the defaults."""

    def __init__(self, path, binaries):
        self.version = '?'
        self.enum = {k: [None] * N for k in ENUMS}
        self.binary = {b: bytearray(N) for b in binaries}
        self.binaries = binaries
        self.value_aliases = {}       # (property, short) -> [short, long, more...]
        defaults = None
        block = None                  # (start, end, values, true binaries)
        with open(path, encoding='utf-8') as f:
            for line in f:
                line = line.rstrip('\n')
                if not line or line[0] == '#':
                    continue
                fields = line.split(';')
                kind = fields[0]
                if kind == 'ucd':
                    self.version = fields[1]
                elif kind == 'value':
                    names = [x for x in fields[2:] if x]
                    self.value_aliases[(fields[1], names[0])] = names
                elif kind in ('defaults', 'block', 'cp', 'unassigned'):
                    start, end = parse_range(fields[1])
                    if kind == 'defaults':
                        values, true = self.apply_fields({}, set(), fields[2:])
                        defaults = (values, true)
                        self.assign(start, end, values, true)
                        continue
                    if kind == 'block':
                        values, true = self.apply_fields(dict(defaults[0]), set(defaults[1]), fields[2:])
                        block = (start, end, values, true)
                        self.assign(start, end, values, true)
                        continue
                    inside = block is not None and block[0] <= start and end <= block[1]
                    if kind == 'cp' and inside:
                        base = block[2], block[3]
                    else:
                        base = defaults
                    values, true = self.apply_fields(dict(base[0]), set(base[1]), fields[2:])
                    self.assign(start, end, values, true)

    @staticmethod
    def apply_fields(values, true, fields):
        for field in fields:
            if not field:
                continue
            if '=' in field:
                k, v = field.split('=', 1)
                values[k] = v
            elif field[0] == '-':
                true.discard(field[1:])
            else:
                true.add(field)
        return values, true

    def assign(self, start, end, values, true):
        n = end - start + 1
        for k in ENUMS:
            if k in values:
                self.enum[k][start:end + 1] = [values[k]] * n
        for b in self.binaries:
            self.binary[b][start:end + 1] = (b'\x01' if b in true else b'\x00') * n


def runs(values, keep=lambda v: True):
    out = []
    first = 0
    for cp in range(1, N + 1):
        if cp == N or values[cp] != values[first]:
            if keep(values[first]):
                out.append((first, cp - 1, values[first]))
            first = cp
    return out


def flag_ranges(flags):
    return [(a, b) for a, b, v in runs(flags, lambda v: v)]


def hx(v):
    return '0x%X' % v


def write_line_break(ucd, path):
    gc, lb, ea = ucd.enum['gc'], ucd.enum['lb'], ucd.enum['ea']
    ext = ucd.binary['ExtPict']
    index = {c: i for i, c in enumerate(LB)}
    values = [0] * N
    for cp in range(N):
        v = index[lb[cp]]
        e = ea[cp]
        if e in ('F', 'W', 'H'):
            v |= 0x40
        elif e == 'A':
            v |= 0x800
        if ext[cp]:
            v |= 0x80
        g = gc[cp]
        if g == 'Cn':
            v |= 0x100
        elif g == 'Pi':
            v |= 0x200
        elif g == 'Pf':
            v |= 0x400
        values[cp] = v
    out = []
    out.append('// Generated by tools/unicode/gen_unicode.py from ICU ppucd.txt (Unicode %s). Do not edit.' % ucd.version)
    out.append('// UAX #14 line break classes: low 6 bits the class (lb_class), 0x40 East Asian Width F/W/H,')
    out.append('// 0x80 Extended_Pictographic, 0x100 unassigned, 0x200 initial punctuation (Pi), 0x400 final (Pf), 0x800 East Asian Width A.')
    out.append('#ifndef YURBA_HTML_LINE_BREAK_TABLES_H')
    out.append('#define YURBA_HTML_LINE_BREAK_TABLES_H')
    out.append('#include <cstdint>')
    out.append('')
    out.append('namespace yurba-html')
    out.append('{')
    out.append('    enum lb_class : uint8_t')
    out.append('    {')
    for c in LB:
        out.append('        lb_%s,' % c)
    out.append('    };')
    out.append('')
    out.append('    struct lb_range')
    out.append('    {')
    out.append('        uint32_t first;')
    out.append('        uint32_t last;')
    out.append('        uint16_t value;')
    out.append('    };')
    out.append('')
    out.append('    inline constexpr lb_range lb_ranges[] = {')
    for a, b, v in runs(values):
        out.append('        {%s, %s, %s},' % (hx(a), hx(b), hx(v)))
    out.append('    };')
    out.append('} // namespace yurba-html')
    out.append('#endif')
    write(path, out)


def write(path, lines):
    text = '\n'.join(lines) + '\n'
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print('%s: %d KB' % (os.path.relpath(path, ROOT), len(text) // 1024))


def full_decomposition(ucd, cp, compat, memo):
    key = (cp, compat)
    if key in memo:
        return memo[key]
    if S_BASE <= cp < S_BASE + S_COUNT:
        s = cp - S_BASE
        out = [L_BASE + s // N_COUNT, V_BASE + (s % N_COUNT) // T_COUNT]
        if s % T_COUNT:
            out.append(T_BASE + s % T_COUNT)
    else:
        dm, dt = ucd.enum['dm'][cp], ucd.enum['dt'][cp]
        if dm is None or dm == '<code point>' or dt in (None, 'None') or (not compat and dt != 'Can'):
            out = [cp]
        else:
            out = []
            for x in dm.split():
                out += full_decomposition(ucd, int(x, 16), compat, memo)
    memo[key] = out
    return out


def write_unicode_tables(ucd, path):
    gc = ucd.enum['gc']
    out = []
    out.append('// Generated by tools/unicode/gen_unicode.py from ICU ppucd.txt (Unicode %s). Do not edit.' % ucd.version)
    out.append('// The data of unicode.cpp: the sets of ECMAScript\'s \\p{...} (General_Category, Script, Script_Extensions,')
    out.append('// binary properties) as code point ranges, and the normalization data.')
    out.append('#ifndef YURBA_HTML_UNICODE_DATA_H')
    out.append('#define YURBA_HTML_UNICODE_DATA_H')
    out.append('#include <cstdint>')
    out.append('')
    out.append('namespace yurba::html::unicode_data')
    out.append('{')
    out.append('    struct range')
    out.append('    {')
    out.append('        uint32_t first;')
    out.append('        uint32_t last;')
    out.append('    };')
    out.append('    struct value_range')
    out.append('    {')
    out.append('        uint32_t first;')
    out.append('        uint32_t last;')
    out.append('        uint16_t value;')
    out.append('    };')
    out.append('    // the names a pattern may use, comma-separated')
    out.append('    struct named')
    out.append('    {')
    out.append('        const char* names;')
    out.append('        uint32_t    value;')
    out.append('    };')
    out.append('    struct property')
    out.append('    {')
    out.append('        const char* names;')
    out.append('        uint32_t    offset;')
    out.append('        uint32_t    count;')
    out.append('    };')
    out.append('')

    def names_of(prop, short):
        return ','.join(ucd.value_aliases.get((prop, short), [short]))

    out.append('    // General_Category values (the value is the index of gc_ranges) and groups (a mask of values)')
    out.append('    inline constexpr named gc_values[] = {')
    for i, v in enumerate(GC):
        out.append('        {"%s", %d},' % (names_of('gc', v), i))
    for g, members in GC_GROUPS.items():
        mask = 0
        for m in members:
            mask |= 1 << GC.index(m)
        out.append('        {"%s", 0x%X},' % (names_of('gc', g), mask | 0x80000000))
    out.append('    };')
    gc_index = {v: i for i, v in enumerate(GC)}
    out.append('    inline constexpr value_range gc_ranges[] = {')
    for a, b, v in runs(gc):
        out.append('        {%s, %s, %d},' % (hx(a), hx(b), gc_index[v]))
    out.append('    };')
    out.append('')

    sc = ucd.enum['sc']
    scx_raw = ucd.enum['scx']
    # Katakana_Or_Hiragana has no code points, but a pattern may name it
    used = set(sc) | {'Hrkt'}
    scx = [None] * N
    for cp in range(N):
        x = scx_raw[cp]
        if x is None or x == '<script>':
            scx[cp] = (sc[cp],)
        else:
            scx[cp] = tuple(sorted(x.split()))
            used.update(scx[cp])
    # sorted by long name, as UCD lists them
    scripts = sorted(used, key=lambda s: (ucd.value_aliases.get(('sc', s), [s, s]) + [s])[1])
    script_index = {s: i for i, s in enumerate(scripts)}
    out.append('    // Script values (the value is the index of sc_ranges and of the sets of scx)')
    out.append('    inline constexpr named scripts[] = {')
    for i, s in enumerate(scripts):
        out.append('        {"%s", %d},' % (names_of('sc', s), i))
    out.append('    };')
    out.append('    inline constexpr value_range sc_ranges[] = {')
    for a, b, v in runs(sc):
        out.append('        {%s, %s, %d},' % (hx(a), hx(b), script_index[v]))
    out.append('    };')
    sets = []
    set_index = {}
    pool = []
    for s in sorted(set(scx)):
        set_index[s] = len(sets)
        sets.append((len(pool), len(s)))
        pool += [script_index[x] for x in s]
    out.append('    // Script_Extensions: the set of each range (scx_ranges value) is scx_sets[value] = {offset, count} of scx_pool')
    out.append('    inline constexpr uint16_t scx_pool[] = {')
    for i in range(0, len(pool), 24):
        out.append('        ' + ' '.join('%d,' % x for x in pool[i:i + 24]))
    out.append('    };')
    out.append('    inline constexpr range scx_sets[] = {')
    for off, cnt in sets:
        out.append('        {%d, %d},' % (off, cnt))
    out.append('    };')
    out.append('    inline constexpr value_range scx_ranges[] = {')
    for a, b, v in runs(scx):
        out.append('        {%s, %s, %d},' % (hx(a), hx(b), set_index[v]))
    out.append('    };')
    out.append('')

    all_ranges = []
    props = []
    for entry in BINARY:
        long = entry[0]
        alias = entry[1] if len(entry) > 1 else None
        field = entry[2] if len(entry) > 2 else (alias or long)
        if long == 'Any':
            rs = [(0, N - 1)]
        elif long == 'ASCII':
            rs = [(0, 0x7F)]
        elif long == 'Assigned':
            rs = [(a, b) for a, b, v in runs(gc) if v != 'Cn']
        else:
            rs = flag_ranges(ucd.binary[field])
        names = long + (',' + alias if alias else '')
        props.append((names, len(all_ranges), len(rs)))
        all_ranges += rs
    out.append('    // binary properties: their ranges are prop_ranges[offset .. offset + count)')
    out.append('    inline constexpr property props[] = {')
    for names, off, cnt in props:
        out.append('        {"%s", %d, %d},' % (names, off, cnt))
    out.append('    };')
    out.append('    inline constexpr range prop_ranges[] = {')
    for a, b in all_ranges:
        out.append('        {%s, %s},' % (hx(a), hx(b)))
    out.append('    };')
    out.append('')

    ccc = ucd.enum['ccc']
    out.append('    // canonical combining classes other than 0')
    out.append('    inline constexpr value_range ccc_ranges[] = {')
    for a, b, v in runs(ccc, lambda v: v not in (None, '0', 'NR')):
        out.append('        {%s, %s, %d},' % (hx(a), hx(b), ccc_value(v)))
    out.append('    };')
    memo = {}
    decomp = []
    dpool = []
    dpool_index = {}

    def pooled(seq):
        key = tuple(seq)
        if key not in dpool_index:
            dpool_index[key] = len(dpool)
            dpool.extend(seq)
        return dpool_index[key]

    for cp in range(N):
        if S_BASE <= cp < S_BASE + S_COUNT:
            continue
        nfd = full_decomposition(ucd, cp, False, memo)
        nfkd = full_decomposition(ucd, cp, True, memo)
        if nfd == [cp] and nfkd == [cp]:
            continue
        d = (pooled(nfd), len(nfd)) if nfd != [cp] else (0, 0)
        k = (pooled(nfkd), len(nfkd)) if nfkd != [cp] else (0, 0)
        decomp.append((cp, d, k))
    assert len(dpool) < 0x10000
    out.append('    // full decompositions (Hangul syllables are algorithmic): nfd and nfkd are {offset, count} of decomposition_pool,')
    out.append('    // count 0 when the code point has no such decomposition')
    out.append('    struct decomposition')
    out.append('    {')
    out.append('        uint32_t cp;')
    out.append('        uint16_t nfd;')
    out.append('        uint16_t nfkd;')
    out.append('        uint8_t  nfd_count;')
    out.append('        uint8_t  nfkd_count;')
    out.append('    };')
    out.append('    inline constexpr uint32_t decomposition_pool[] = {')
    for i in range(0, len(dpool), 12):
        out.append('        ' + ' '.join('%s,' % hx(x) for x in dpool[i:i + 12]))
    out.append('    };')
    out.append('    inline constexpr decomposition decompositions[] = {')
    for cp, d, k in decomp:
        out.append('        {%s, %d, %d, %d, %d},' % (hx(cp), d[0], k[0], d[1], k[1]))
    out.append('    };')
    dm, dt = ucd.enum['dm'], ucd.enum['dt']
    comp_ex = ucd.binary['Comp_Ex']
    pairs = []
    for cp in range(N):
        if dt[cp] == 'Can' and dm[cp] not in (None, '<code point>') and not comp_ex[cp]:
            parts = [int(x, 16) for x in dm[cp].split()]
            if len(parts) == 2:
                pairs.append((parts[0], parts[1], cp))
    pairs.sort()
    out.append('    // primary composites (Hangul is algorithmic), by first then second')
    out.append('    struct composition')
    out.append('    {')
    out.append('        uint32_t first;')
    out.append('        uint32_t second;')
    out.append('        uint32_t composite;')
    out.append('    };')
    out.append('    inline constexpr composition compositions[] = {')
    for a, b, c in pairs:
        out.append('        {%s, %s, %s},' % (hx(a), hx(b), hx(c)))
    out.append('    };')
    out.append('} // namespace yurba::html::unicode_data')
    out.append('#endif')
    write(path, out)


def write_first_letter_tables(ucd, path):
    gc = ucd.enum['gc']

    out = ['// Generated by tools/unicode/gen_unicode.py from ICU ppucd.txt (Unicode %s). Do not edit.' % ucd.version,
           '// The ::first-letter pattern (https://www.w3.org/TR/css-pseudo-4/#first-letter-pattern) of html_tag.cpp,',
           '// as sorted, disjoint [first, last] code point ranges.',
           '#ifndef YURBA_HTML_UNICODE_TABLES_H',
           '#define YURBA_HTML_UNICODE_TABLES_H',
           '']
    # runs() splits at every category change, so join adjacent ranges
    def joined(cats):
        rs = []
        for a, b, v in runs(gc):
            if v in cats:
                if rs and rs[-1][1] + 1 == a:
                    rs[-1] = (rs[-1][0], b)
                else:
                    rs.append((a, b))
        return rs

    for name, cats, about in (
            ('unicode_first_letter_punctuation', ('Ps', 'Pe', 'Pi', 'Pf', 'Po'),
             'punctuation before and after the letter: Ps, Pe, Pi, Pf and Po (not Pc and Pd), as CSS 2.1 and Blink'),
            ('unicode_combining_marks', ('Mn', 'Mc', 'Me'), 'combining marks after the letter: Mn, Mc and Me')):
        out.append('// %s' % about)
        out.append('static const char32_t %s[][2] = {' % name)
        for a, b in joined(cats):
            out.append('    {%s, %s},' % (hx(a), hx(b)))
        out.append('};')
        out.append('')
    out.append('#endif')
    write(path, out)


def ccc_value(v):
    return int(v) if v.isdigit() else CCC_NAMES[v]


# ppucd writes some combining classes by name
CCC_NAMES = {'NR': 0, 'OV': 1, 'HANR': 6, 'NK': 7, 'KV': 8, 'VR': 9, 'ATBL': 200, 'ATB': 202, 'ATA': 214, 'ATAR': 216,
             'BL': 218, 'B': 220, 'BR': 222, 'L': 224, 'R': 226, 'AL': 228, 'A': 230, 'AR': 232, 'DB': 233, 'DA': 234,
             'IS': 240}


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_PPUCD
    binaries = set()
    for entry in BINARY:
        field = entry[2] if len(entry) > 2 else (entry[1] if len(entry) > 1 else entry[0])
        if field:
            binaries.add(field)
    binaries.update(['ExtPict', 'Comp_Ex'])
    ucd = Ucd(path, sorted(binaries))
    write_line_break(ucd, os.path.join(ROOT, 'src', 'text', 'line_break_tables.h'))
    write_unicode_tables(ucd, os.path.join(ROOT, 'src', 'text', 'unicode_data.h'))
    write_first_letter_tables(ucd, os.path.join(ROOT, 'src', 'text', 'unicode_tables.h'))


if __name__ == '__main__':
    main()
