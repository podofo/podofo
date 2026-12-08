// SPDX-FileCopyrightText: 2026 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#ifndef PDF_ARRAY_INDEXING_H
#define PDF_ARRAY_INDEXING_H

#include <podofo/main/PdfArray.h>
#include "IndexHashTable.h"

namespace PoDoFo
{
    /// The positions of the entries of an array, keyed by the references stored
    /// there. A repeated reference keeps its first position
    class PdfArrayIndexing final
    {
    public:
        PdfArrayIndexing()
            : m_HasDirectEntries(false) { }

        /// Index again all the entries of the array
        void Reset(const PdfArray& arr)
        {
            m_table.Reset(arr.GetSize());
            m_HasDirectEntries = false;
            for (unsigned i = 0; i < arr.GetSize(); i++)
                (void)TryAdd(arr, i);
        }

        bool TryFind(const PdfArray& arr, const PdfReference& ref, unsigned& index) const
        {
            auto isMatch = [&](unsigned i)
            {
                return getReferenceAt(arr, i) == ref;
            };
            return m_table.TryFind(hash(ref), isMatch, index);
        }

        /// Index the entry at the given position, if it's a reference
        /// @returns false if the reference is a repeated one
        bool TryAdd(const PdfArray& arr, unsigned index)
        {
            auto ref = getReferenceAt(arr, index);
            if (!ref.IsIndirect())
            {
                if (arr[index].IsDictionary())
                    m_HasDirectEntries = true;

                return true;
            }

            unsigned found;
            if (TryFind(arr, ref, found))
                return false;

            auto hashAt = [&arr](unsigned i)
            {
                return hash(getReferenceAt(arr, i));
            };
            m_table.Add(hash(ref), index, hashAt);
            return true;
        }

        /// True if dictionaries are stored directly in the array
        bool HasDirectEntries() const { return m_HasDirectEntries; }

    private:
        static PdfReference getReferenceAt(const PdfArray& arr, unsigned index)
        {
            PdfReference ref;
            (void)arr[index].TryGetReference(ref);
            return ref;
        }

        static uint64_t hash(const PdfReference& ref)
        {
            return ((uint64_t)ref.ObjectNumber() << 16) | ref.GenerationNumber();
        }

    private:
        IndexHashTable m_table;
        bool m_HasDirectEntries;
    };
}

#endif // PDF_ARRAY_INDEXING_H
