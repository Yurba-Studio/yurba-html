# YurbaHTML Documentation

- [Getting started](01-start.md): a whole program that lays out a page and prints its text runs
- [Building](02-building.md): the targets, requirements, presets, and using the library from another CMake project
- [API](03-api.md): `document`, `document_container`, input, changes after the first layout, selection, `codec.h`
  and `json.h`
- [Architecture](04-architecture/index.md): the passes, the source layout, the cascade, the render tree, layout and
  drawing, elements, forms, sheets, threads, Unicode data
- [Testing](05-testing.md): the checks that cover the engine and the diagnostics environment variables
- [Build system](06-build-system.md): the workspace, `deps`, presets, `cmake-build.ps1`, `yurba_require`,
  `yurba_export` and the cache variables shared by every Yurba project
- [Third-party libraries](07-third-party.md): versions, updating
