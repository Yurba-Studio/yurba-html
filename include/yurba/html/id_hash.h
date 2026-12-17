#ifndef YURBA_HTML_ID_HASH_H
#define YURBA_HTML_ID_HASH_H

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "string_id.h"

namespace yurba::html
{
    // Hash tables keyed by string_id for the selector index, which a large site's sheets fill with tens of thousands of
    // names. std::unordered_map allocates a node per entry; these keep the slots in one array (open addressing, linear
    // probing) and an id_map's entries in a second, dense one. Ids are small consecutive integers, spread by Fibonacci
    // hashing. Inserting can move every entry: iterators and references don't survive it.
    namespace id_hash_detail
    {
        inline constexpr uint32_t empty = 0xFFFFFFFFu;

        inline uint32_t key_bits(string_id key) { return static_cast<uint32_t>(key); }

        // the home slot of a key in a table of 1 << (32 - shift) slots
        inline uint32_t home(uint32_t key, int shift) { return (key * 0x9E3779B1u) >> shift; }

        // slots for n entries at a load of at most 3/4
        inline size_t capacity_for(size_t n)
        {
            size_t cap = 8;
            while(cap - cap / 4 < n) cap *= 2;
            return cap;
        }

        inline int shift_of(size_t cap)
        {
            int bits = 0;
            while((size_t{1} << bits) < cap) bits++;
            return 32 - bits;
        }
    } // namespace id_hash_detail

    // A set of ids.
    class id_set
    {
      public:
        size_t size() const { return m_size; }
        bool   empty() const { return m_size == 0; }
        void   clear()
        {
            m_slots.clear();
            m_size = 0;
        }
        // heap bytes held
        size_t bytes() const { return m_slots.capacity() * sizeof(uint32_t); }

        bool contains(string_id key) const
        {
            if(m_slots.empty()) return false;
            const uint32_t k    = id_hash_detail::key_bits(key);
            const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
            for(uint32_t i = id_hash_detail::home(k, m_shift);; i = (i + 1) & mask)
            {
                if(m_slots[i] == k) return true;
                if(m_slots[i] == id_hash_detail::empty) return false;
            }
        }

        // false if it was there
        bool insert(string_id key)
        {
            if(m_size + 1 > m_slots.size() - m_slots.size() / 4) rehash(id_hash_detail::capacity_for(m_size + 1));
            const uint32_t k = id_hash_detail::key_bits(key);
            if(place(k)) return false;
            m_size++;
            return true;
        }

      private:
        // true if k was already in its slot
        bool place(uint32_t k)
        {
            const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
            for(uint32_t i = id_hash_detail::home(k, m_shift);; i = (i + 1) & mask)
            {
                if(m_slots[i] == k) return true;
                if(m_slots[i] == id_hash_detail::empty)
                {
                    m_slots[i] = k;
                    return false;
                }
            }
        }
        void rehash(size_t cap)
        {
            std::vector<uint32_t> old(cap, id_hash_detail::empty);
            old.swap(m_slots);
            m_shift = id_hash_detail::shift_of(cap);
            for(uint32_t k : old)
            {
                if(k != id_hash_detail::empty) place(k);
            }
        }

        std::vector<uint32_t> m_slots; // keys, empty for a free slot
        size_t                m_size  = 0;
        int                   m_shift = 32;
    };

    // A set of 64-bit keys (selector_key), iterated in insertion order.
    class key_set
    {
      public:
        using const_iterator = std::vector<uint64_t>::const_iterator;

        const_iterator begin() const { return m_keys.begin(); }
        const_iterator end() const { return m_keys.end(); }
        size_t         size() const { return m_keys.size(); }
        bool           empty() const { return m_keys.empty(); }
        void           clear()
        {
            m_slots.clear();
            m_keys.clear();
            m_kinds = 0;
        }
        // a key of that kind (selector_key's high half) is in the set
        bool has_kind(uint32_t kind) const { return (m_kinds >> (kind & 31)) & 1; }
        size_t bytes() const { return m_slots.capacity() * sizeof(uint32_t) + m_keys.capacity() * sizeof(uint64_t); }

        bool contains(uint64_t key) const
        {
            if(m_slots.empty()) return false;
            const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
            for(uint32_t i = home(key);; i = (i + 1) & mask)
            {
                if(m_slots[i] == id_hash_detail::empty) return false;
                if(m_keys[m_slots[i]] == key) return true;
            }
        }

        // false if it was there
        bool insert(uint64_t key)
        {
            m_kinds |= 1u << ((key >> 32) & 31);
            if(m_keys.size() + 1 > m_slots.size() - m_slots.size() / 4) rehash(id_hash_detail::capacity_for(m_keys.size() + 1));
            const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
            for(uint32_t i = home(key);; i = (i + 1) & mask)
            {
                if(m_slots[i] == id_hash_detail::empty)
                {
                    m_slots[i] = static_cast<uint32_t>(m_keys.size());
                    m_keys.push_back(key);
                    return true;
                }
                if(m_keys[m_slots[i]] == key) return false;
            }
        }
        template <class It> void insert(It first, It last)
        {
            for(; first != last; ++first) insert(*first);
        }

      private:
        uint32_t home(uint64_t key) const { return static_cast<uint32_t>((key * 0x9E3779B97F4A7C15ull) >> m_shift); }
        void     rehash(size_t cap)
        {
            m_slots.assign(cap, id_hash_detail::empty);
            m_shift             = id_hash_detail::shift_of(cap) + 32;
            const uint32_t mask = static_cast<uint32_t>(cap - 1);
            for(uint32_t n = 0; n < m_keys.size(); n++)
            {
                uint32_t i = home(m_keys[n]);
                while(m_slots[i] != id_hash_detail::empty) i = (i + 1) & mask;
                m_slots[i] = n;
            }
        }

        std::vector<uint32_t> m_slots; // into m_keys, empty for a free slot
        std::vector<uint64_t> m_keys;
        uint32_t              m_kinds = 0;
        int                   m_shift = 64;
    };

    // A map from ids, iterated in insertion order.
    template <class V> class id_map
    {
      public:
        using value_type     = std::pair<string_id, V>;
        using iterator       = typename std::vector<value_type>::iterator;
        using const_iterator = typename std::vector<value_type>::const_iterator;

        iterator       begin() { return m_items.begin(); }
        iterator       end() { return m_items.end(); }
        const_iterator begin() const { return m_items.begin(); }
        const_iterator end() const { return m_items.end(); }
        size_t         size() const { return m_items.size(); }
        bool           empty() const { return m_items.empty(); }
        void           clear()
        {
            m_slots.clear();
            m_items.clear();
        }
        // heap bytes of the table itself, not what the values hold
        size_t bytes() const { return m_slots.capacity() * sizeof(slot) + m_items.capacity() * sizeof(value_type); }

        const_iterator find(string_id key) const
        {
            const uint32_t i = lookup(key);
            return i == id_hash_detail::empty ? m_items.end() : m_items.begin() + i;
        }
        iterator find(string_id key)
        {
            const uint32_t i = lookup(key);
            return i == id_hash_detail::empty ? m_items.end() : m_items.begin() + i;
        }
        bool contains(string_id key) const { return lookup(key) != id_hash_detail::empty; }

        std::pair<iterator, bool> try_emplace(string_id key)
        {
            if(m_items.size() + 1 > m_slots.size() - m_slots.size() / 4) rehash(id_hash_detail::capacity_for(m_items.size() + 1));
            const uint32_t k    = id_hash_detail::key_bits(key);
            const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
            for(uint32_t i = id_hash_detail::home(k, m_shift);; i = (i + 1) & mask)
            {
                slot& s = m_slots[i];
                if(s.index == id_hash_detail::empty)
                {
                    s.key   = k;
                    s.index = static_cast<uint32_t>(m_items.size());
                    m_items.emplace_back(key, V());
                    return {m_items.end() - 1, true};
                }
                if(s.key == k) return {m_items.begin() + s.index, false};
            }
        }
        V& operator[](string_id key) { return try_emplace(key).first->second; }

        // removes the entries pred(entry) is true for, which it may change
        template <class F> void erase_if(F pred)
        {
            if(std::erase_if(m_items, pred) == 0) return;
            if(m_items.empty()) m_slots.clear();
            else rehash(id_hash_detail::capacity_for(m_items.size()));
        }

      private:
        struct slot
        {
            uint32_t key   = 0;
            uint32_t index = id_hash_detail::empty; // into m_items, empty for a free slot
        };

        uint32_t lookup(string_id key) const
        {
            if(m_slots.empty()) return id_hash_detail::empty;
            const uint32_t k    = id_hash_detail::key_bits(key);
            const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
            for(uint32_t i = id_hash_detail::home(k, m_shift);; i = (i + 1) & mask)
            {
                const slot& s = m_slots[i];
                if(s.index == id_hash_detail::empty) return id_hash_detail::empty;
                if(s.key == k) return s.index;
            }
        }
        void rehash(size_t cap)
        {
            m_slots.assign(cap, slot());
            m_shift             = id_hash_detail::shift_of(cap);
            const uint32_t mask = static_cast<uint32_t>(cap - 1);
            for(uint32_t n = 0; n < m_items.size(); n++)
            {
                const uint32_t k = id_hash_detail::key_bits(m_items[n].first);
                uint32_t       i = id_hash_detail::home(k, m_shift);
                while(m_slots[i].index != id_hash_detail::empty) i = (i + 1) & mask;
                m_slots[i] = {k, n};
            }
        }

        std::vector<slot>       m_slots;
        std::vector<value_type> m_items;
        int                     m_shift = 32;
    };
} // namespace yurba::html

#endif // YURBA_HTML_ID_HASH_H
