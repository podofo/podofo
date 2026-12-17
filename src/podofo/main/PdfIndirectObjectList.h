// SPDX-FileCopyrightText: 2005 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2020 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#ifndef PDF_INDIRECT_OBJECT_LIST_H
#define PDF_INDIRECT_OBJECT_LIST_H

#include "PdfObject.h"

namespace PoDoFo {

class PdfObjectStreamProvider;
using PdfFreeObjectList = std::deque<PdfReference>;
using PdfObjectNumSet = std::set<uint32_t>;

enum class PdfGarbageCollectionFlags : uint32_t
{
    None = 0,
    SkipFixInvalidRefs = 1,      ///< Do not fix references pointing to missing objects by forcing them to 0 0 R
};

/// A list of PdfObjects that constitutes the indirect object list
/// of the document
/// The PdfParser will read the PdfFile into memory and create
/// a PdfIndirectObjectList of all dictionaries found in the PDF file.
///
/// The PdfWriter class contrary creates a PdfIndirectObjectList internally
/// and writes it to a PDF file later with an appropriate table of
/// contents.
///
/// This class contains also advanced functions for searching of PdfObject's
/// in a PdfIndirectObjectList.
class PODOFO_API PdfIndirectObjectList final
{
    friend class PdfDocument;
    friend class PdfMemDocument;
    friend class PdfObject;
    friend class PdfObjectOutputStream;
    PODOFO_PRIVATE_FRIEND(class PdfObjectStreamParser);
    PODOFO_PRIVATE_FRIEND(class PdfImmediateWriter);
    PODOFO_PRIVATE_FRIEND(class PdfParser);
    PODOFO_PRIVATE_FRIEND(class PdfWriter);
    PODOFO_PRIVATE_FRIEND(class PdfParserTest);
    PODOFO_PRIVATE_FRIEND(class PdfEncodingTest);
    PODOFO_PRIVATE_FRIEND(class PdfEncryptTest);

private:
    // NOTE: For testing only
    PdfIndirectObjectList();

public:
    ~PdfIndirectObjectList();

public:
    /// Finds the object with the given reference
    /// and returns a pointer to it if it is found. Throws a PdfError
    /// exception with error code PdfErrorCode::NoObject if no object was found
    /// @param ref the object to be found
    /// @returns the found object
    /// @throws PdfError(PdfErrorCode::NoObject)
    PdfObject& MustGetObject(const PdfReference& ref) const;

    /// Finds the object with the given reference
    /// and returns a pointer to it if it is found.
    /// @param ref the object to be found
    /// @returns the found object or nullptr if no object was found.
    PdfObject* GetObject(const PdfReference& ref) const;

    /// Creates a new object and inserts it into the vector.
    /// This function assigns the next free object number to the PdfObject.
    ///
    /// @param type optional value of the /Type key of the object
    /// @param subtype optional value of the /SubType key of the object
    /// @returns PdfObject pointer to the new PdfObject
    PdfObject& CreateDictionaryObject(const PdfName& type = PdfName::Null,
        const PdfName& subtype = PdfName::Null);

    PdfObject& CreateArrayObject();

    /// Creates a new null object and inserts it into the vector.
    /// This function assigns the next free object number to the PdfObject.
    /// @remarks Useful to allocate an object before moving content into it
    PdfObject& CreateNullObject();

    /// Creates a new object and inserts it into the vector.
    /// This function assigns the next free object number to the PdfObject.
    ///
    /// @param obj value of the PdfObject
    /// @returns PdfObject pointer to the new PdfObject
    PdfObject& CreateObject(const PdfObject& obj);
    PdfObject& CreateObject(PdfObject&& obj);

    /// Deletes all objects that are not references by other objects
    /// besides the trailer (which references the root dictionary, which in
    /// turn should reference all other objects).
    /// @remarks Not supported on a PdfStreamedDocument
    void CollectGarbage(PdfGarbageCollectionFlags flags = PdfGarbageCollectionFlags::None);

public:
    /// @returns the size of the internal object list
    /// @remarks It may differ from GetObjectCount()
    unsigned GetSize() const;

    /// @returns the logical object count in the document.
    /// @remarks It corresponds to the highest object number
    ///   ever used + 1 and it never decreases. This value is used
    ///   to determine the next available object number, when
    ///   the free object list is empty
    unsigned GetObjectCount() const;

    /// The highest object number ever used
    /// @remarks This value is used to determine the next
    /// available object number, when the free object list
    /// is empty. We assume object 0 to be always present
    inline uint32_t GetLastObjectNumber() const { return m_LastObjectNumber; }

    /// @returns a list of free references in this vector
    inline const PdfFreeObjectList& GetFreeObjects() const { return m_FreeObjects; }

    /// @returns the object numbers that can't be used for new objects
    const PdfObjectNumSet& GetUnavailableObjects() const;

    /// @returns a reference to the owner document
    inline PdfDocument& GetDocument() const { return *m_Document; }

private:
    /// Every observer of PdfIndirectObjectList has to implement this interface.
    class PODOFO_API Observer
    {
        friend class PdfIndirectObjectList;
    public:
        virtual ~Observer() { }

        /// Called whenever appending to a stream is started.
        /// @param stream the stream object the user currently writes to.
        virtual void BeginAppendStream(PdfObjectStream& stream) = 0;

        /// Called whenever appending to a stream has ended.
        /// @param stream the stream object the user currently writes to.
        virtual void EndAppendStream(PdfObjectStream& stream) = 0;
    };

    /// This class is used to implement stream factories in PoDoFo.
    class PODOFO_API StreamFactory
    {
    public:
        virtual ~StreamFactory() { }

        /// Creates a stream object
        ///
        /// @param parent parent object
        ///
        /// @returns a new stream object
        virtual std::unique_ptr<PdfObjectStreamProvider> CreateStream() = 0;
    };

    using ReferenceSet = std::set<PdfReference>;
    using ObjectList = std::set<PdfObject*, PdfObjectInequality>;

public:

    // An incomplete set of container typedefs, just enough to handle
    // the begin() and end() methods we wrap from the internal vector.
    // TODO: proper wrapper iterator class.
    using iterator = ObjectList::const_iterator;
    using reverse_iterator = ObjectList::const_reverse_iterator;

    /// Iterator pointing at the beginning of the vector
    /// @returns beginning iterator
    iterator begin() const;

    /// Iterator pointing at the end of the vector
    /// @returns ending iterator
    iterator end() const;

    reverse_iterator rbegin() const;

    reverse_iterator rend() const;

    size_t size() const;

private:
    PdfIndirectObjectList(PdfDocument& document);
    PdfIndirectObjectList(PdfDocument& document, const PdfIndirectObjectList& rhs);

    PdfIndirectObjectList(const PdfIndirectObjectList&) = delete;
    PdfIndirectObjectList& operator=(const PdfIndirectObjectList&) = delete;

private:
    void CollectGarbage(PdfObject& trailer, bool fixInvalidReference);

    /// Creates a stream object
    /// This method is a factory for PdfObjectStream objects.
    ///
    /// @param parent parent object
    ///
    /// @returns a new stream object
    std::unique_ptr<PdfObjectStreamProvider> CreateStream();

    /// Remove the object with the given object and generation number from the list
    /// of objects.
    /// The object is returned if it was found. Otherwise nullptr is returned.
    /// The caller has to delete the object by himself.
    ///
    /// @param ref the object to be found
    /// @returns The removed object.
    std::unique_ptr<PdfObject> RemoveObject(const PdfReference& ref);

    /// Remove the object with the iterator it from the vector and return it
    /// @param it the reference of the object to remove
    /// @returns the removed object
    std::unique_ptr<PdfObject> RemoveObject(const iterator& it);

    /// Removes and deletes all the objects, resetting
    /// the list to the default state
    /// @remarks The attached observer and stream factory are left untouched
    void Clear();

    /// Attach the observer, replacing the one currently attached, if any
    /// @param observer the observer to attach
    void AttachObserver(Observer& observer);

    /// Detach the currently attached observer
    /// @remarks It shall be called by the observer before it's destroyed,
    /// as the list outlives it
    void DetachObserver();

    /// Every stream implementation has to call this in BeginAppend
    /// @param stream the stream object that is calling
    void BeginAppendStream(PdfObjectStream& stream);

    /// Every stream implementation has to call this in EndAppend
    /// @param stream the stream object that is calling
    void EndAppendStream(PdfObjectStream& stream);

    /// Insert an object into this vector so that
    /// the vector remains sorted w.r.t.
    /// the ordering based on object and generation numbers
    /// m_ObjectCount will be increased for the object.
    /// An existing object with the same object number is
    /// replaced, whatever its generation number
    ///
    /// @param obj pointer to the object you want to insert
    void PushObject(std::unique_ptr<PdfObject> obj);

    /// Add the given reference as a free object
    /// It adds the object only if the generation is the allowed range
    /// @param reference the reference to reuse
    void AddFreeObjectSafe(const PdfReference& reference);

    /// Add the given reference as a free object
    /// @param reference the reference to reuse
    void AddFreeObjectUnchecked(const PdfReference& reference);

    void AddUnavailableObject(uint32_t objNum);

    /// Like AddUnavailableObject, but not tracked in the free objects delta
    /// @remarks To be used while loading, as the loaded entries are not an incremental update
    void AddUnavailableObjectNoDelta(uint32_t objNum);

    bool IsUnavailableObject(uint32_t objNum) const;

    /// Add the reference object number as an object stream
    /// @remarks These objects are usually compressed and can't be removed,
    /// that's why the generation number is irrelevant. The object must exist,
    /// as the garbage collection visits it
    void AddCompressedObjectStream(uint32_t objectNum);

    /// Forget the registered object streams, so their containers are
    /// removable and are collected as garbage when unreferenced
    /// @remarks To be called only when the whole document is rewritten: on an
    /// incremental update previous revisions still reference the containers
    /// for their compressed objects
    void ClearCompressedObjectStreams();

    /// Forget a single registered object stream
    /// @see ClearCompressedObjectStreams
    void RemoveCompressedObjectStream(uint32_t objectNum);

    /// @returns true if the object number is a registered object stream
    bool IsCompressedObjectStream(uint32_t objectNum) const;

    inline const PdfObjectNumSet& GetCompressedObjectStreams() const { return m_compressedObjectStreams; }

    std::unique_ptr<PdfObject> RemoveObject(const PdfReference& ref, bool markAsFree);

    /// Sets a StreamFactory which is used whenever CreateStream is called.
    ///
    /// @param factory a stream factory or nullptr to reset to the default factory
    void SetStreamFactory(StreamFactory* factory);

    /// Forget the tracked free object changes, after they have been
    /// written or after the document has been loaded
    void ClearFreeObjectsDelta();

    /// @returns the object numbers whose free state changed since the last save
    /// @remarks Used to write only the modified entries in incremental updates
    inline const PdfObjectNumSet& GetFreeObjectsDelta() const { return m_freeObjectsDelta; }

    /// Try to find the reference of the free object with the given object number
    bool TryFindFreeObject(uint32_t objNum, PdfReference& ref) const;

private:
    /// Mark a reference as unused so that it can be reused for new objects.
    ///
    /// Add the object and increment the generation number. Add the object
    /// only if the generation is the allowed range
    /// @param doConsistencyCheck check if the free object reference is not already part of this list
    void markObjectFree(const PdfReference& reference, bool doConsistencyCheck);

    void pushObject(const ObjectList::const_iterator& hintpos, ObjectList::node_type& node, PdfObject* obj);

    std::unique_ptr<PdfObject> removeObject(const iterator& it, bool markAsFree);

    void addNewObject(std::unique_ptr<PdfObject>&& obj);

    /// @returns the next free object reference
    PdfReference getNextFreeObject();

    void visitObject(PdfObject& obj, std::unordered_set<PdfReference>& referencedObj, bool fixInvalidReference);

    /// Set the object count so that the object described this reference
    /// is contained in the object count.
    ///
    /// @param objNum number of the added object
    void tryIncrementLastObjectNumber(uint32_t objNum);

private:
    PdfDocument* m_Document;
    ObjectList m_Objects;
    unsigned m_LastObjectNumber;
    PdfFreeObjectList m_FreeObjects;
    // NOTE: Sparse cross-reference tables can make most object numbers unavailable,
    // the set is built only on request from the bits
    std::vector<bool> m_unavailableObjects;
    mutable std::unique_ptr<PdfObjectNumSet> m_unavailableObjectsSet;
    PdfObjectNumSet m_freeObjectsDelta;
    PdfObjectNumSet m_compressedObjectStreams;

    Observer* m_observer;
    StreamFactory* m_StreamFactory;
};

};

ENABLE_BITMASK_OPERATORS(PoDoFo::PdfGarbageCollectionFlags);

#endif // PDF_INDIRECT_OBJECT_LIST_H
