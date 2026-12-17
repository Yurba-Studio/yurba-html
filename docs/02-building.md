# Building

YurbaHTML is four static libraries and two tests, built with CMake and Ninja:

| Target | Header | What it has |
| --- | --- | --- |
| `yurba-html` | `yurba/html.h`, `yurba/html/*.h` | The engine; links the three below and `yurba-svg` from [YurbaSVG](https://github.com/Yurba-Studio/yurba-svg) |
| `lexbor` | `lexbor/html/html.h` | [lexbor](https://github.com/lexbor/lexbor): the HTML parser |
| `woff2` | `woff2/decode.h` | The [WOFF2](https://github.com/google/woff2) decoder |
| `brotli` | `brotli/decode.h` | The [Brotli](https://github.com/google/brotli) decoder, for WOFF2 |
| `codec_test`, `json_test` | | Tests of `yurba/html/codec.h` and `yurba/html/json.h` |

The third-party libraries are sources in `third_party/`, with their licences; versions and local changes:
[Third-party libraries](07-third-party.md).

## Requirements

| Name | Version | Where |
| --- | --- | --- |
| Visual Studio | 2026 18.11 LTSC or 18.12+ with "Desktop development with C++" (MSVC Build Tools 14.52+, v145; CMake and Ninja come with it) | https://visualstudio.microsoft.com/ |
| CMake | 3.28+ | with Visual Studio |
| Python 3 | any recent, only to regenerate the [Unicode data](04-architecture/10-unicode-data.md) | https://www.python.org/ |

The code and the public headers are C++23 (`/std:c++23`): a program that includes them builds with `/std:c++23` too.
The engine itself needs nothing from `deps`; `deps\icu` holds the Unicode files the generator and the conformance
tests read (see [Build system](06-build-system.md)).

## Building from source

From a "Developer PowerShell for VS 2026" (x64) in the `YurbaHTML` folder:

```
cmake --preset x64-release
cmake --build --preset x64-release
```

From any console, `cmake\cmake-build.ps1` loads the Visual Studio environment itself:

```
powershell -File cmake\cmake-build.ps1 -Preset x64-release
```

The output is `build\<preset>\yurba-html.lib`, `lexbor.lib`, `woff2.lib`, `brotli.lib`, their `.pdb`
files and `YurbaHTMLConfig.cmake`; the tests go to `dist\<preset>\codec_test.exe` and `json_test.exe`, with the CRT
DLLs next to them.

Every preset uses the DLL release CRT ([`/MD`](https://learn.microsoft.com/en-us/cpp/build/reference/md-mt-ld-use-run-time-library),
in Debug too); a program that links the libraries must use the same CRT.

| Preset | What it is |
| --- | --- |
| `x64-release`, `x64-lite`, `x86-lite` | Release (the lite presets differ only for the projects that link V8) |
| `x64-debug` | Debug code (`/Od`, `/RTC1`, no `NDEBUG`) with the release CRT |
| `x64-memcheck` | [AddressSanitizer](https://learn.microsoft.com/en-us/cpp/sanitizers/asan) |
| `x64-fuzzer` | AddressSanitizer with libFuzzer coverage |
| `x64-ltcg` | Release with link-time code generation (`/GL`, `/LTCG`) |

The presets are the same in every Yurba project: see [Build system](06-build-system.md#presets).

## Using it from another CMake project

A project of the Yurba workspace names it with `yurba_require(YurbaHTML)` (see
[Build system](06-build-system.md#how-projects-find-each-other)). Any other project links a build made with a preset:

```cmake
find_package(YurbaHTML CONFIG REQUIRED PATHS path/to/YurbaHTML/build/x64-release NO_DEFAULT_PATH)
target_link_libraries(my_app PRIVATE yurba-html)
```

The `yurba-html` target brings its include folder, its defines and the third-party libraries with it. `YURBA_CRT_DLLS`
lists the CRT DLLs the build used, to copy next to the program.

Next: [API](03-api.md).
