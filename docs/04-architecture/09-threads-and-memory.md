# Threads and memory

A document belongs to one thread at a time: all calls (parse, render, draw, input) come from it. The engine's own
background work is limited to style-sheet parsing, and copying sheets an earlier document parsed, on pool threads
(`trim_preparsed`, from any thread, drops preparsed sheets and copies nobody took).

Containers and hosts commonly parse a page on a loading thread and then hand the document to another thread for
display; the document must not be used from two threads at once.

Allocation hooks (`set_long_lived_hooks`, `set_scratch_hooks`) let a host place long-lived strings and short-lived
scratch data (font instancing, WOFF2 decoding, parsing) in separate allocator heaps. `set_worker_done_hook` lets it
clean up allocator state on the sheet-parsing threads.

A host may give every document a heap of its own (`set_thread_tag_hooks`) and run each one on a thread of its own, so
whatever outlives a document must not be allocated in its heap or kept by its thread: a single small block left behind
keeps a whole allocator page of the dead document's heap. Caches shared by all documents (string ids, the fonts' shaping
and width caches) allocate inside a `long_lived_scope`, and per-thread holders (the style groups' scratch copies) are
freed when their thread ends.

Next: [Unicode data](10-unicode-data.md).
