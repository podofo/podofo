// SPDX-FileCopyrightText: 2026 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#ifndef INDEX_HASH_TABLE_H
#define INDEX_HASH_TABLE_H

#include <cstdint>
#include <limits>
#include <vector>

namespace PoDoFo
{
    /// Open addressing hash table of indices, with linear probing. It stores no keys:
    /// the caller computes the hashes and recognizes the keys of the indices, which
    /// it keeps elsewhere, e.g. in the container the indices point into. There's no
    /// removal: the table is reset and filled again instead
    class IndexHashTable final
    {
    public:
        IndexHashTable()
            : m_count(0) { }

        /// Empty the table, sizing it for the given count of indices
        void Reset(unsigned count)
        {
            m_slots.assign(getCapacityFor(count), EmptySlot);
            m_count = 0;
        }

        /// Find the first index with the given hash accepted by isMatch
        /// @param isMatch callable as bool(unsigned index)
        template <typename TIsMatch>
        bool TryFind(uint64_t hash, const TIsMatch& isMatch, unsigned& index) const
        {
            if (m_slots.size() == 0)
                return false;

            size_t mask = m_slots.size() - 1;
            for (size_t i = (size_t)(mix(hash) & mask); m_slots[i] != EmptySlot; i = (i + 1) & mask)
            {
                if (isMatch(m_slots[i]))
                {
                    index = m_slots[i];
                    return true;
                }
            }

            return false;
        }

        /// Add an index, also when its key is already present. The hashes of the
        /// stored indices are computed again by hashAt when the table grows
        /// @param hashAt callable as uint64_t(unsigned index)
        template <typename THashAt>
        void Add(uint64_t hash, unsigned index, const THashAt& hashAt)
        {
            if (((size_t)m_count + 1) * 2 > m_slots.size())
            {
                std::vector<unsigned> slots(getCapacityFor(m_count + 1), EmptySlot);
                for (unsigned stored : m_slots)
                {
                    if (stored != EmptySlot)
                        insert(slots, hashAt(stored), stored);
                }

                m_slots.swap(slots);
            }

            insert(m_slots, hash, index);
            m_count++;
        }

    private:
        static void insert(std::vector<unsigned>& slots, uint64_t hash, unsigned index)
        {
            size_t mask = slots.size() - 1;
            size_t i = (size_t)(mix(hash) & mask);
            while (slots[i] != EmptySlot)
                i = (i + 1) & mask;

            slots[i] = index;
        }

        // At most half of the slots are used, so the probe sequences stay short
        static size_t getCapacityFor(unsigned count)
        {
            if (count == 0)
                return 0;

            size_t capacity = 8;
            while (capacity < (size_t)count * 2)
                capacity *= 2;

            return capacity;
        }

        // The SplitMix64 output function, as in https://prng.di.unimi.it/splitmix64.c
        // and java.util.SplittableRandom::mix64: the slot bits depend on all the key bits
        static uint64_t mix(uint64_t hash)
        {
            hash ^= hash >> 30;
            hash *= 0xBF58476D1CE4E5B9;
            hash ^= hash >> 27;
            hash *= 0x94D049BB133111EB;
            hash ^= hash >> 31;
            return hash;
        }

    private:
        static constexpr unsigned EmptySlot = std::numeric_limits<unsigned>::max();

    private:
        std::vector<unsigned> m_slots;
        unsigned m_count;
    };
}

#endif // INDEX_HASH_TABLE_H
