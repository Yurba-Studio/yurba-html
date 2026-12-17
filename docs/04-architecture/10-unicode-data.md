# Unicode data

`tools/unicode/gen_unicode.py` reads `deps\icu\ppucd.txt` (the Unicode database in ICU's
[preparsed format](https://unicode-org.github.io/icu/design/props/ppucd.html)) and writes:

- `src/text/line_break_tables.h`: [UAX #14](https://www.unicode.org/reports/tr14/) classes for `line_break.cpp`;
- `src/text/unicode_tables.h`: punctuation and combining-mark ranges for `::first-letter`;
- `src/text/unicode_data.h`: general category, script and script-extension ranges, ECMAScript binary properties,
  canonical combining classes, full decompositions and primary compositions for `unicode::property` and
  `unicode::normalize`.

The tables also serve `\p{...}` in regular expressions and `String.prototype.normalize` in a script layer whose
JavaScript engine is built without ICU.

## A new Unicode version

1. Put the new `ppucd.txt` into `deps\icu` (the `icu` package of `deps`, see
   [Build system](../06-build-system.md#getting-deps)).
2. Regenerate the tables:

   ```
   python tools\unicode\gen_unicode.py
   ```

3. Run the official tests over `deps\icu\LineBreakTest.txt` and `NormalizationTest.txt` (`lbtest` and `normtest`
   in [Testing](../05-testing.md)).

Next: [Testing](../05-testing.md).
