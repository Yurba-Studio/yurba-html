# Third-party libraries

Sources in `third_party/`, with their licences; tests, docs and examples are removed. The CMake targets are in
`CMakeLists.txt`.

| Folder | Library | Version | Target | Used for |
| --- | --- | --- | --- | --- |
| `lexbor` | [lexbor](https://github.com/lexbor/lexbor) (core, dom, encoding, html, ns, tag) | 3.1.0-dev (775b995) | `lexbor` | HTML parsing; decoding of legacy encodings in `encodings.cpp` |
| `ada` | [ada](https://github.com/ada-url/ada) (single-file release) | 4.1.1 | `ada` | WHATWG URL parsing: `url.h`, the JavaScript `URL` class |
| `zlib` | [zlib](https://zlib.net) | 1.3.2 | `zlib` | WOFF 1.0 tables; YurbaHTML-JS and YurbaHTML-Net link it from here |
| `woff2` | [WOFF2](https://github.com/google/woff2) (decoder) | 1.0.2+ (fb9c337) | `woff2` | WOFF2 fonts |
| `brotli` | [Brotli](https://github.com/google/brotli) (decoder) | 1.2.0+ (392b261) | `brotli` | WOFF2 |

lexbor comes from `master`: 3.0.1 parses deep nesting in quadratic time. lexbor has no local changes.

## Updating

Replace the folder with the new release, delete what is not built, build and run the
[tests](05-testing.md). For lexbor, also run the html5lib tree-construction tests (`html/syntax/parsing` in WPT).
