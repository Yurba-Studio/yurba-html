#pragma once
#include <atomic>

namespace yurba::html
{
    // live objects, for memory logs
    enum class live_kind
    {
        document,
        element,
        render_item,
        css_properties,
        count_
    };
    // live objects of a kind: the sum of every thread's count
    long live_total(live_kind kind);

    // Each thread counts in a block of its own (one writer, so no locked step: a shared atomic counter was a call and
    // a locked add for every element, render item and style made, and again when freed). Blocks are never freed: an
    // object made on one thread and freed on another leaves +1 in one block and -1 in the other.
    struct live_counts
    {
        std::atomic<long> n[(int) live_kind::count_];
    };
    live_counts* register_live_counts();
    inline thread_local live_counts* t_live_counts = nullptr;

    // a member that counts its owner and takes no space
    template <live_kind K> struct live_count
    {
        static void add(long d)
        {
            live_counts* c = t_live_counts;
            if(!c) c = register_live_counts();
            std::atomic<long>& n = c->n[(int) K];
            n.store(n.load(std::memory_order_relaxed) + d, std::memory_order_relaxed);
        }
        live_count() { add(1); }
        live_count(const live_count&) { add(1); }
        live_count& operator=(const live_count&) { return *this; }
        ~live_count() { add(-1); }
    };
} // namespace yurba::html

#if defined(_MSC_VER)
#define YH_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#define YH_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif
