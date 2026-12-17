#include "html.h"
#include "string_id.h"
#include <atomic>
#include <cassert>
#include <cstring>
#include <deque>
#include <unordered_map>

#ifndef YURBA_HTML_NO_THREADS
#include <mutex>
static std::mutex mutex;
#define lock_guard std::lock_guard<std::mutex> lock(mutex)
#else
#define lock_guard
#endif

namespace yurba::html
{

    static std::unordered_map<std::string, string_id> map(4096);
    // a deque keeps references from _s() valid while other threads add names
    static std::deque<std::string>          array;

    // _s() reads without the lock (every tagName and attribute name goes through it): each name's address is
    // published here, in chunks that never move, after it is in the deque. Ids past the last chunk take the lock.
    constexpr size_t                                     id_chunk_bits  = 12;
    constexpr size_t                                     id_chunk_size  = size_t(1) << id_chunk_bits;
    constexpr size_t                                     id_chunk_count = 4096;
    static std::atomic<std::atomic<const std::string*>*> id_chunks[id_chunk_count];

    static void publish_id(size_t index, const std::string* text)
    {
        if((index >> id_chunk_bits) >= id_chunk_count) return;
        auto& chunk = id_chunks[index >> id_chunk_bits];
        auto* slots = chunk.load(std::memory_order_relaxed);
        if(!slots)
        {
            slots = new std::atomic<const std::string*>[id_chunk_size]();
            chunk.store(slots, std::memory_order_release);
        }
        slots[index & (id_chunk_size - 1)].store(text, std::memory_order_release);
    }

    static int init()
    {
        string_vector names;
        split_string(initial_string_ids, names, ",");
        for(auto& name : names)
        {
            trim(name);
            assert(name[0] == '_' && name.back() == '_');
            name = name.substr(1, name.size() - 2);           // _border_color_ -> border-color
            std::replace(name.begin(), name.end(), '_', '-');
            _id(name);
        }
        return 0;
    }
    static int dummy = init();

    static void* (*g_long_lived_begin)()         = nullptr;
    static void (*g_long_lived_end)(void* prev) = nullptr;

    void set_long_lived_hooks(void* (*begin)(), void (*end)(void* prev))
    {
        g_long_lived_begin = begin;
        g_long_lived_end   = end;
    }

    long_lived_scope::long_lived_scope() :
        prev(g_long_lived_begin ? g_long_lived_begin() : nullptr)
    {
    }

    long_lived_scope::~long_lived_scope()
    {
        if(g_long_lived_end) g_long_lived_end(prev);
    }

    static void* (*g_scratch_begin)()         = nullptr;
    static void (*g_scratch_end)(void* prev) = nullptr;

    void set_scratch_hooks(void* (*begin)(), void (*end)(void* prev))
    {
        g_scratch_begin = begin;
        g_scratch_end   = end;
    }

    scratch_scope::scratch_scope() :
        prev(g_scratch_begin ? g_scratch_begin() : nullptr)
    {
    }

    scratch_scope::~scratch_scope()
    {
        if(g_scratch_end) g_scratch_end(prev);
    }

    static unsigned (*g_tag_get)()          = nullptr;
    static void (*g_tag_set)(unsigned tag) = nullptr;

    void set_thread_tag_hooks(unsigned (*get)(), void (*set)(unsigned tag))
    {
        g_tag_get = get;
        g_tag_set = set;
    }

    unsigned thread_tag()
    {
        return g_tag_get ? g_tag_get() : 0;
    }

    void set_thread_tag(unsigned tag)
    {
        if(g_tag_set) g_tag_set(tag);
    }

    const string_id empty_id = _id("");
    const string_id star_id  = _id("*");

    static string_id lookup_id(const std::string& str, const std::string** stored = nullptr);

    namespace
    {
        // A per-thread cache of short names: style sheets ask for the same class names over and over, and the map
        // needs the lock. No allocation: a slot may be written under any heap scope.
        struct id_slot
        {
            uint32_t  hash;
            uint8_t   len; // length + 1, so an empty slot matches nothing
            char      text[23];
            string_id id;
        };
        thread_local id_slot t_id_slots[512];

        // Longer names (custom properties such as --yt-spec-text-primary, read by every var()) point at the interned
        // string, which the deque keeps in place and nobody changes, so comparing needs no lock either.
        struct long_id_slot
        {
            uint32_t           hash = 0;
            const std::string* text = nullptr;
            string_id          id   = {};
        };
        thread_local long_id_slot t_long_id_slots[256];
    } // namespace

    string_id _id(const std::string& str)
    {
        const size_t n = str.size();
        uint32_t     h = 2166136261u;
        for(char c : str) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
        if(n >= sizeof(id_slot::text))
        {
            long_id_slot& slot = t_long_id_slots[(h ^ (h >> 16)) & 255];
            if(slot.text && slot.hash == h && *slot.text == str) return slot.id;
            const std::string* stored = nullptr;
            string_id          id     = lookup_id(str, &stored);
            slot.hash = h;
            slot.text = stored;
            slot.id   = id;
            return id;
        }
        id_slot& slot = t_id_slots[(h ^ (h >> 16)) & 511];
        if(slot.hash == h && slot.len == n + 1 && memcmp(slot.text, str.data(), n) == 0) return slot.id;
        string_id id = lookup_id(str);
        slot.hash    = h;
        slot.len     = static_cast<uint8_t>(n + 1);
        memcpy(slot.text, str.data(), n);
        slot.id = id;
        return id;
    }

    static string_id lookup_id(const std::string& str, const std::string** stored)
    {
        lock_guard;
        auto it = map.find(str);
        if(it != map.end())
        {
            if(stored) *stored = &array[it->second];
            return it->second;
        }
        long_lived_scope long_lived;
        array.push_back(str);
        if(stored) *stored = &array.back();
        publish_id(array.size() - 1, &array.back());
        return map[str] = static_cast<string_id>(array.size() - 1);
    }

    const std::string& _s(string_id id)
    {
        const size_t index = static_cast<size_t>(id);
        if((index >> id_chunk_bits) < id_chunk_count)
        {
            if(auto* slots = id_chunks[index >> id_chunk_bits].load(std::memory_order_acquire))
            {
                if(const std::string* text = slots[index & (id_chunk_size - 1)].load(std::memory_order_acquire)) return *text;
            }
        }
        lock_guard;
        return array[id];
    }

} // namespace yurba::html
