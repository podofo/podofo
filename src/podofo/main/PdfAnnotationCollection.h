// SPDX-FileCopyrightText: 2022 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#ifndef PDF_ANNOTATION_COLLECTION_H
#define PDF_ANNOTATION_COLLECTION_H

#include "PdfAnnotation.h"
#include "PdfArray.h"

namespace PoDoFo
{
    class PdfPage;
    class PdfArrayIndexing;

    class PODOFO_API PdfAnnotationCollection final
    {
        friend class PdfPage;
        friend class PdfAnnotation;

    private:
        PdfAnnotationCollection(PdfPage& page);

    public:
        ~PdfAnnotationCollection();

        template <typename TAnnotation>
        TAnnotation& CreateAnnot(const Rect& rect);

        PdfAnnotation& CreateAnnot(PdfAnnotationType annotType, const Rect& rect);

        PdfAnnotation& GetAnnotAt(unsigned index);

        const PdfAnnotation& GetAnnotAt(unsigned index) const;

        PdfAnnotation& GetAnnot(const PdfReference& ref);

        const PdfAnnotation& GetAnnot(const PdfReference& ref) const;

        void RemoveAnnotAt(unsigned index);

        void RemoveAnnot(const PdfReference& ref);

        unsigned GetCount() const;

    public:
        using AnnotationList = std::vector<std::unique_ptr<PdfAnnotation>>;

        template <typename TObject, typename TListIterator>
        class Iterator final
        {
            friend class PdfAnnotationCollection;
        public:
            using difference_type = void;
            using value_type = TObject*;
            using pointer = void;
            using reference = void;
            using iterator_category = std::forward_iterator_tag;
        public:
            Iterator() { }
        private:
            Iterator(const TListIterator& iterator, const TListIterator& end)
                : m_iterator(iterator), m_end(end)
            {
                skipPlaceholders();
            }
        public:
            Iterator(const Iterator&) = default;
            Iterator& operator=(const Iterator&) = default;
            bool operator==(const Iterator& rhs) const
            {
                return m_iterator == rhs.m_iterator;
            }
            bool operator!=(const Iterator& rhs) const
            {
                return m_iterator != rhs.m_iterator;
            }
            Iterator& operator++()
            {
                m_iterator++;
                skipPlaceholders();
                return *this;
            }
            Iterator operator++(int)
            {
                auto copy = *this;
                m_iterator++;
                skipPlaceholders();
                return copy;
            }
            value_type operator*()
            {
                return m_iterator->get();
            }
            value_type operator->()
            {
                return m_iterator->get();
            }
        private:
            // Invalid annotations are stored as null placeholders: the iteration skips them
            void skipPlaceholders()
            {
                while (m_iterator != m_end && *m_iterator == nullptr)
                    m_iterator++;
            }
        private:
            TListIterator m_iterator;
            TListIterator m_end;
        };

        using iterator = Iterator<PdfAnnotation, AnnotationList::iterator>;
        using const_iterator = Iterator<const PdfAnnotation, AnnotationList::const_iterator>;

    public:
        iterator begin();
        iterator end();
        const_iterator begin() const;
        const_iterator end() const;

    private:
        PdfAnnotation& addAnnotation(std::unique_ptr<PdfAnnotation>&& annot);
        PdfArray* getAnnotationsArray() const;
        void inlineAnnotationArray();
        void promoteDirectEntries();
        void initAnnotations();
        PdfAnnotation& getAnnotAt(unsigned index) const;
        PdfAnnotation& getAnnot(const PdfReference& ref) const;
        bool tryFindIndex(const PdfReference& ref, unsigned& index) const;

    private:
        AnnotationList m_Annots;
        std::unique_ptr<PdfArrayIndexing> m_annotIndexing;
        PdfPage* m_Page;
        PdfArray* m_annotArray;
    };

    template<typename TAnnotation>
    TAnnotation& PdfAnnotationCollection::CreateAnnot(const Rect& rect)
    {
        return static_cast<TAnnotation&>(CreateAnnot(PdfAnnotation::GetAnnotationType<TAnnotation>(), rect));
    }
}

#endif // PDF_ANNOTATION_COLLECTION_H
