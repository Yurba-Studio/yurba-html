# Build system

YurbaHTML owns the build module every Yurba project shares: `cmake/YurbaCommon.cmake`, the build script
`cmake/cmake-build.ps1`, and the `deps` scripts in `tools/deps/`. A project includes `YurbaCommon.cmake` from its
YurbaHTML, so all of them have the same presets, compiler settings, output folders and way of finding each other.

## The workspace

Yurba projects sit side by side in one folder, next to `deps`:

```
<workspace>\
  YurbaHTML\
  <other Yurba projects>\
  deps\
    v8\include\                               V8 headers
    v8\out\<variant>\obj\v8_monolith.lib      V8 as one static library (+ gen\include\v8-gn.h, args.gn)
    angle\                                    libEGL.dll, libGLESv2.dll, LICENSE, vulkan-headers\
    webrtc\x64\yurba-html-webrtc.dll          WebRTC, licenses\
    nasm\                                     nasm.exe for BoringSSL's assembly
    icu\                                      ppucd.txt, LineBreakTest.txt, NormalizationTest.txt, LICENSE
```

Every project has the same shape:

| Path | What |
| --- | --- |
| `CMakeLists.txt`, `CMakePresets.json` | the build; the presets are the same in every project |
| `include/` | public headers, the only ones other projects see |
| `src/` | sources |
| `third_party/` | vendored libraries (sources only, with licences); versions on the project's third-party docs page |
| `tools/` | generators and scripts |
| `docs/` | the documentation |
| `build\<preset>\` | objects, `.lib`, `.pdb`, `compile_commands.json` and `<Project>Config.cmake` |
| `dist\<preset>\` | `.exe` and `.dll` files with what they need next to them, the CRT DLLs included |

## Getting deps

`deps` is outside git (V8 alone is 2 GB). Its packages are built once and published as zips in a release of
YurbaHTML; `tools/deps/deps.json` names the release, and each package's version, zip and SHA-256.

| Package | In `deps` | Needed by |
| --- | --- | --- |
| `v8-headers` | `v8\include` | every preset |
| `v8-x64.release`, `v8-x64.lite`, `v8-x86.lite` | `v8\out\<variant>` | the presets that link that variant |
| `angle` | `angle` | WebGL at run time (x64); the Vulkan sample's headers |
| `webrtc-x64` | `webrtc\x64`, `webrtc\licenses` | WebRTC at run time (x64) |
| `nasm` | `nasm` | BoringSSL's assembly (without it, slower C) |
| `icu` | `icu` | the Unicode data generator and tests |

The configure step of a project that needs a missing package downloads it (`yurba_fetch_deps`). The zips come from
`<YURBA_GIT_BASE>/yurba-html/releases/download/<tag>`, or from `YURBA_DEPS_URL` (a URL or a folder
with the zips); both also work as environment variables. `-DYURBA_FETCH_DEPS=OFF` turns the download off.

`tools/deps/fetch-deps.ps1` does the same by hand:

| Parameter | Meaning |
| --- | --- |
| `-Preset` | get what a preset needs (default `x64-release`) |
| `-Only` | comma-separated packages |
| `-All` | every package, the `icu` test data included |
| `-GitBase`, `-From` | where from, as `YURBA_GIT_BASE` and `YURBA_DEPS_URL` |
| `-Deps` | the `deps` folder, default: next to the projects |
| `-Force` | download again a package whose SHA-256 is already there |

After rebuilding V8, ANGLE or WebRTC, `tools/deps/pack-deps.ps1 -Tag deps-<date>` packs `deps` into
`deps\.release` (`-Out`) and writes the new zips into `deps.json` (`-Only` packs some packages). Upload the zips to a
YurbaHTML release of that tag and commit `deps.json`.

## Presets

The projects that run JavaScript take V8 from the matching folder in `deps\v8\out\`.

| Preset | What it is | V8 from `deps\v8\out\` |
| --- | --- | --- |
| `x64-release` | the default: V8 with JIT and WebAssembly | `x64.release` |
| `x64-lite` | V8 without JIT and WebAssembly (`YURBA_JS_ENGINE=v8lite`) | `x64.lite` |
| `x86-lite` | Win32, V8 without JIT | `x86.lite` |
| `x64-debug` | `/Od /RTC1` with asserts; the CRT stays release `/MD` because V8 is release-only, so code checks `NDEBUG`, not `_DEBUG` | `x64.release` |
| `x64-memcheck` | AddressSanitizer (`YURBA_MEMCHECK`), with `_DISABLE_STL_ANNOTATION` | `x64.release` |
| `x64-fuzzer` | libFuzzer and AddressSanitizer (`YURBA_FUZZER`) | `x64.release` |
| `x64-ltcg` | link-time code generation (`YURBA_LTCG`, optionally `YURBA_PGO=instrument` or `optimize`) | `x64.release` |

Every preset builds with Ninja into `build\<preset>` and uses the DLL release CRT; release code is `/O2 /Oi /Gy` with
`/DEBUG /OPT:REF /OPT:ICF` links.

`yurba_standard(<target> <17|20|23> [NO_C11])` sets a target's C++ standard (and C11 for its C files unless
`NO_C11`). MSVC only warns (D9002) about a `/std:c++` value it does not know and compiles as C++14, so
`yurba_standard` checks once that the compiler reaches the standard and stops the configure if not. C++23 needs MSVC
Build Tools 14.52 or newer (Visual Studio 2026 18.11 LTSC or 18.12+). It also makes programs and DLLs depend on
`yurba_crt_runtime` (the CRT DLLs copied next to them), stops the build when one of them needs a CRT DLL that is not
copied, and, under `YURBA_MEMCHECK`, programs on
`yurba_memcheck_runtime` (the AddressSanitizer DLL).

## Building a project

From a "Developer PowerShell for VS 2026" (x64) in the project folder:

```
cmake --preset x64-release
cmake --build --preset x64-release
```

From any console, `cmake/cmake-build.ps1` loads the Visual Studio environment itself (x86 for `x86-*`) and builds any
project, several presets in a row:

```
powershell -File cmake\cmake-build.ps1 -Preset x64-release
powershell -File cmake\cmake-build.ps1 -Project ..\<OtherProject> -Preset x64-release,x86-lite -Target yurba_libs
```

| Parameter | Meaning |
| --- | --- |
| `-Preset` | required, comma-separated |
| `-Project` | the project folder, default: the current folder |
| `-Target` | comma-separated targets |
| `-Jobs` | parallel jobs, default 6, also for the nested builds of the projects used |
| `-Fresh` | configure from scratch |
| `-Define` | CMake variables, comma-separated, such as `YURBA_PGO=optimize`; configures the build folder again |

Each `cl.exe` can take 1-2 GB: keep the job count low on a machine with 16 GB of RAM.

## How projects find each other

A project names what it needs with `yurba_require(<Project> [TAG <tag, branch or commit>] [REPO <repository>])`:

1. If `YURBA_WORKSPACE/<Project>/CMakeLists.txt` exists, the sibling's own `build\<same preset>` is used. If it is not
   configured yet, CMake runs `cmake --preset` there. Its generated `<Project>Config.cmake` is included: imported
   targets with their headers, defines and dependencies.
2. Otherwise the project is downloaded with
   [`FetchContent`](https://cmake.org/cmake/help/latest/module/FetchContent.html) from
   `<YURBA_GIT_BASE>/<repository>.git` at `TAG` (`YURBA_GIT_TAG` when there is none) and built from source inside this
   build. The repository name is the project's in lower case with a hyphen after `yurba` (`YurbaHTML-Net` ->
   `yurba-html-net`) unless `REPO` gives another. Its libraries go into this project's export.

`TAG` pins the version a project was written against: a sibling folder is used as it is, a download is that version.
Moving a dependency forward means changing its `TAG` in the projects that use it.

Each library is compiled once per preset, in its own folder. Before anything else is built, the generated target
`yurba_required` runs `cmake --build <sibling> --target yurba_libs` for each required sibling, so a change in a lower
project is picked up by the next build of a higher one. `yurba_libs` builds only a project's libraries, without
samples or tests.

At the end of its `CMakeLists.txt` each library calls `yurba_export(<targets>)`, which writes
`build\<preset>\<Project>Config.cmake` and `<Project>Targets.cmake` and defines `yurba_libs`. Programs outside the
workspace load the same file with
[`find_package`](https://cmake.org/cmake/help/latest/command/find_package.html):

```cmake
find_package(YurbaHTML CONFIG REQUIRED PATHS path/to/YurbaHTML/build/x64-release NO_DEFAULT_PATH)
target_link_libraries(my_app PRIVATE yurba-html)
```

Headers and defines travel only through `PUBLIC` target properties: no project includes another through `../` paths.

### Libraries of different ages

A program outside the workspace links the libraries as they are, so one of them can be older than the headers the others
were compiled with. Classes then have different layouts in different libraries, and the program crashes at run time.
`yurba_export` makes the linker find this: every static `yurba-*` library gets an object with a hash of the public
headers (`include/`) of its project and of each project under it
([`detect_mismatch`](https://learn.microsoft.com/en-us/cpp/preprocessor/detect-mismatch)), and hashes that differ stop
the link:

```
yurba-html.lib(yurba-html-headers.cpp.obj) : error LNK2038: mismatch detected for 'YurbaHTML headers': value
'834da9a60ea2' doesn't match value 'a5bb5b0b43f0' in yurba-embed.lib(yurba-embed-headers.cpp.obj)
```

Build the projects the program finds with `find_package`, each with `-Target yurba_libs`, and link again. YurbaSVG and
YurbaDisplay have no hash of their own: their headers are in the hashes of the projects that use them.

## Cache variables

| Variable | Meaning |
| --- | --- |
| `YURBA_WORKSPACE` | the folder with the sibling projects (default: the parent folder) |
| `YURBA_GIT_BASE` | where missing projects and `deps` zips are downloaded from (default: `https://github.com/Yurba-Studio`) |
| `YURBA_GIT_TAG` | the version of a downloaded project whose `yurba_require` gives no `TAG` (default: `main`) |
| `YURBA_FETCH_DEPS`, `YURBA_DEPS_URL` | download missing `deps` packages (default on), and from where ([Getting deps](#getting-deps)) |
| `YURBA_PRESET` | the preset of this build (from the preset, else the build folder name) |
| `YURBA_JS_ENGINE` | `v8` (JIT) or `v8lite` (jitless, no WebAssembly) |
| `YURBA_MEMCHECK`, `YURBA_FUZZER`, `YURBA_LTCG`, `YURBA_PGO` | build kinds, normally set by the presets; `YURBA_FUZZER` turns on `YURBA_MEMCHECK`, which does not go with `YURBA_LTCG`; `YURBA_PGO` needs `YURBA_LTCG`. `YURBA_MEMCHECK` and `YURBA_FUZZER` are also compile definitions |
| `YURBA_CRT_DIR` | Visual Studio's `Microsoft.VC*.CRT` folder for the CPU, found from `VCToolsRedistDir` or the compiler when empty |

Set by the module, not cached:

| Variable | Meaning |
| --- | --- |
| `YURBA_OUT_DIR` | `dist\<preset>` of the top project (`YURBA_ROOT`, which defaults to the top source folder) |
| `YURBA_CRT_DLLS` | the CRT DLLs (`vcruntime140.dll`, `vcruntime140_1.dll` on x64, `msvcp140.dll` and those in `YURBA_CRT_EXTRA`, which a project sets before it includes the module) copied from `YURBA_CRT_DIR` into `YURBA_OUT_DIR`; `<Project>Config.cmake` passes the list on |
| `YURBA_CPU`, `YURBA_PLATFORM` | `x64` and `x64`, or `x86` and `Win32` |
| `YURBA_DIR_<Project>` | the source folder of a project used, from its `<Project>Config.cmake` or its download |
