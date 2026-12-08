// SPDX-FileCopyrightText: 2005 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2020 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#include <podofo/private/PdfDeclarationsPrivate.h>
#include "PdfIndirectObjectList.h"

#include <algorithm>

#include "PdfArray.h"
#include "PdfDictionary.h"
#include "PdfMemoryObjectStream.h"
#include "PdfObject.h"
#include "PdfReference.h"
#include "PdfObjectStream.h"
#include "PdfDocument.h"
#include "PdfCommon.h"

using namespace std;
using namespace PoDoFo;

namespace
{
    struct ObjectComparatorPredicate
    {
    public:
        inline bool operator()(const PdfObject* obj1, const PdfObject* obj2) const
        {
            return obj1->GetIndirectReference() < obj2->GetIndirectReference();
        }
    };

    struct ReferenceComparatorPredicate
    {
    public:
        inline bool operator()(const PdfReference& obj1, const PdfReference& obj2) const
        {
            return obj1 < obj2;
        }
    };

    //RG: 1) Should this class not be moved to the header file
    class ObjectsComparator
    {
    public:
        ObjectsComparator(const PdfReference& ref)
            : m_ref(ref) { }

        bool operator()(const PdfObject* p1) const
        {
            return p1 ? (p1->GetIndirectReference() == m_ref) : false;
        }

    private:
        ObjectsComparator() = delete;
        ObjectsComparator(const ObjectsComparator& rhs) = delete;
        ObjectsComparator& operator=(const ObjectsComparator& rhs) = delete;

    private:
        const PdfReference m_ref;
    };
}

PdfIndirectObjectList::PdfIndirectObjectList() :
    m_Document(nullptr),
    m_LastObjectNumber(0),
    m_observer(nullptr),
    m_StreamFactory(nullptr)
{
}

PdfIndirectObjectList::PdfIndirectObjectList(PdfDocument& document) :
    m_Document(&document),
    m_LastObjectNumber(0),
    m_observer(nullptr),
    m_StreamFactory(nullptr)
{
}

PdfIndirectObjectList::PdfIndirectObjectList(PdfDocument& document, const PdfIndirectObjectList& rhs)  :
    m_Document(&document),
    m_LastObjectNumber(rhs.m_LastObjectNumber),
    m_FreeObjects(rhs.m_FreeObjects),
    m_unavailableObjects(rhs.m_unavailableObjects),
    m_observer(nullptr),
    m_StreamFactory(nullptr)
{
    // Copy all objects from source, resetting parent and indirect reference
    for (auto obj : rhs.m_Objects)
    {
        auto newObj = new PdfObject(*obj);
        newObj->SetIndirectReference(obj->GetIndirectReference());
        newObj->SetDocument(&document);
        m_Objects.insert(newObj);
    }
}

PdfIndirectObjectList::~PdfIndirectObjectList()
{
    Clear();
}

void PdfIndirectObjectList::Clear()
{
    for (auto obj : m_Objects)
        delete obj;

    m_Objects.clear();
    m_LastObjectNumber = 0;
    m_FreeObjects.clear();
    m_unavailableObjects.clear();
    // Keep the set alive, as its reference may have been handed out
    if (m_unavailableObjectsSet != nullptr)
        m_unavailableObjectsSet->clear();
    m_freeObjectsDelta.clear();
    m_compressedObjectStreams.clear();
}

PdfObject& PdfIndirectObjectList::MustGetObject(const PdfReference& ref) const
{
    auto obj = GetObject(ref);
    if (obj == nullptr)
        PODOFO_RAISE_ERROR(PdfErrorCode::ObjectNotFound);

    return *obj;
}

PdfObject* PdfIndirectObjectList::GetObject(const PdfReference& ref) const
{
    auto it = m_Objects.lower_bound(ref);
    if (it == m_Objects.end() || (*it)->GetIndirectReference() != ref)
        return nullptr;

    return *it;
}

unique_ptr<PdfObject> PdfIndirectObjectList::RemoveObject(const PdfReference& ref)
{
    return RemoveObject(ref, true);
}

unique_ptr<PdfObject> PdfIndirectObjectList::RemoveObject(const PdfReference& ref, bool markAsFree)
{
    auto it = m_Objects.lower_bound(ref);
    if (it == m_Objects.end() || (*it)->GetIndirectReference() != ref)
        return nullptr;

    return removeObject(it, markAsFree);
}

unique_ptr<PdfObject> PdfIndirectObjectList::RemoveObject(const iterator& it)
{
    return removeObject(it, true);
}

unique_ptr<PdfObject> PdfIndirectObjectList::removeObject(const iterator& it, bool markAsFree)
{
    auto obj = *it;
    if (m_compressedObjectStreams.find(obj->GetIndirectReference().ObjectNumber()) != m_compressedObjectStreams.end())
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InternalLogic, "Can't remove a compressed object stream");

    if (markAsFree)
        markObjectFree(obj->GetIndirectReference(), false);

    m_Objects.erase(it);
    return unique_ptr<PdfObject>(obj);
}

PdfReference PdfIndirectObjectList::getNextFreeObject()
{
    // Try to first use list of free objects
    if (!m_FreeObjects.empty())
    {
        PdfReference freeObjectRef = m_FreeObjects.front();
        m_FreeObjects.pop_front();
        // The object is written in use in this revision, it needs no free entry
        m_freeObjectsDelta.erase(freeObjectRef.ObjectNumber());
        return freeObjectRef;
    }

    // If no free objects are available, create a new object number with generation 0
    uint32_t nextObjectNum = static_cast<uint32_t>(m_LastObjectNumber + 1);
    while (true)
    {
        if (nextObjectNum > PdfCommon::GetMaxObjectCount())
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::ValueOutOfRange, "Reached the maximum number of indirect objects");

        // Check also if the object number it not available,
        // e.g. it reached maximum generation number (65535)
        if (!IsUnavailableObject(nextObjectNum))
            break;

        nextObjectNum++;
    }

    return PdfReference(nextObjectNum, 0);
}

PdfObject& PdfIndirectObjectList::CreateDictionaryObject(const PdfName& type,
    const PdfName& subtype)
{
    unique_ptr<PdfObject> obj(new PdfObject());
    auto& dict = obj->GetDictionaryUnsafe();
    if (!type.IsNull())
        dict.AddKey("Type"_n, type);

    if (!subtype.IsNull())
        dict.AddKey("Subtype"_n, subtype);

    obj->setDirty();
    auto& ret = *obj;
    addNewObject(std::move(obj));
    return ret;
}

PdfObject& PdfIndirectObjectList::CreateArrayObject()
{
    unique_ptr<PdfObject> obj(new PdfObject(new PdfArray()));
    obj->setDirty();
    auto& ret = *obj;
    addNewObject(std::move(obj));
    return ret;
}

PdfObject& PdfIndirectObjectList::CreateNullObject()
{
    unique_ptr<PdfObject> obj(new PdfObject(nullptr));
    obj->setDirty();
    auto& ret = *obj;
    addNewObject(std::move(obj));
    return ret;
}

PdfObject& PdfIndirectObjectList::CreateObject(const PdfObject& obj)
{
    unique_ptr<PdfObject> newObj(new PdfObject(obj));
    newObj->setDirty();
    auto& ret = *newObj;
    addNewObject(std::move(newObj));
    return ret;
}

PdfObject& PdfIndirectObjectList::CreateObject(PdfObject&& obj)
{
    unique_ptr<PdfObject> newObj(new PdfObject(std::move(obj)));
    newObj->setDirty();
    auto& ret = *newObj;
    addNewObject(std::move(newObj));
    return ret;
}

void PdfIndirectObjectList::AddFreeObjectSafe(const PdfReference& reference)
{
    // Documentation 3.4.3 Cross-Reference Table states: "The maximum
    // generation number is 65535; when a cross reference entry reaches
    // this value, it is never reused."
    if (reference.GenerationNumber() == MAX_XREF_GENERATION_NUM)
    {
        AddUnavailableObject(reference.ObjectNumber());
        return;
    }

    AddFreeObjectUnchecked(reference);
}

void PdfIndirectObjectList::AddFreeObjectUnchecked(const PdfReference& reference)
{
    auto it = std::equal_range(m_FreeObjects.begin(), m_FreeObjects.end(), reference, ReferenceComparatorPredicate());
    if (it.first != it.second && !m_FreeObjects.empty())
    {
        // Be sure that no reference is added twice to free list
        PoDoFo::LogMessage(PdfLogSeverity::Debug, "Adding {} to free list, is already contained in it!", reference.ObjectNumber());
        return;
    }

    // Insert so that list stays sorted
    m_FreeObjects.insert(it.first, reference);
    m_freeObjectsDelta.insert(reference.ObjectNumber());

    // When manually appending free objects we also
    // need to update the object count
    tryIncrementLastObjectNumber(reference.ObjectNumber());
}

void PdfIndirectObjectList::AddUnavailableObject(uint32_t objNum)
{
    AddUnavailableObjectNoDelta(objNum);
    m_freeObjectsDelta.insert(objNum);
}

void PdfIndirectObjectList::AddUnavailableObjectNoDelta(uint32_t objNum)
{
    if (objNum >= m_unavailableObjects.size())
    {
        // NOTE: vector<bool>::resize may allocate just the new size, while
        // the parser adds objects in increasing order
        if (objNum >= m_unavailableObjects.capacity())
            m_unavailableObjects.reserve(std::max((size_t)objNum + 1, m_unavailableObjects.capacity() * 2));

        m_unavailableObjects.resize((size_t)objNum + 1);
    }

    m_unavailableObjects[objNum] = true;
    if (m_unavailableObjectsSet != nullptr)
        m_unavailableObjectsSet->insert(objNum);

    tryIncrementLastObjectNumber(objNum);
}

bool PdfIndirectObjectList::IsUnavailableObject(uint32_t objNum) const
{
    return objNum < m_unavailableObjects.size() && m_unavailableObjects[objNum];
}

const PdfObjectNumSet& PdfIndirectObjectList::GetUnavailableObjects() const
{
    if (m_unavailableObjectsSet == nullptr)
    {
        m_unavailableObjectsSet.reset(new PdfObjectNumSet());
        for (uint32_t i = 0; i < m_unavailableObjects.size(); i++)
        {
            if (m_unavailableObjects[i])
                m_unavailableObjectsSet->insert(m_unavailableObjectsSet->end(), i);
        }
    }

    return *m_unavailableObjectsSet;
}

void PdfIndirectObjectList::AddCompressedObjectStream(uint32_t objectNum)
{
    m_compressedObjectStreams.insert(objectNum);
}

void PdfIndirectObjectList::ClearCompressedObjectStreams()
{
    m_compressedObjectStreams.clear();
}

void PdfIndirectObjectList::RemoveCompressedObjectStream(uint32_t objectNum)
{
    m_compressedObjectStreams.erase(objectNum);
}

bool PdfIndirectObjectList::IsCompressedObjectStream(uint32_t objectNum) const
{
    return m_compressedObjectStreams.find(objectNum) != m_compressedObjectStreams.end();
}

void PdfIndirectObjectList::addNewObject(unique_ptr<PdfObject>&& obj)
{
    PdfReference ref = getNextFreeObject();
    obj->SetIndirectReference(ref);
    PushObject(std::move(obj));
}

void PdfIndirectObjectList::PushObject(unique_ptr<PdfObject> obj)
{
    obj->SetDocument(m_Document);

    ObjectList::node_type node;
    // Look up by number only: an existing object with a lower
    // generation must be found as well
    auto it = m_Objects.lower_bound(PdfReference(obj->GetIndirectReference().ObjectNumber(), 0));
    auto hintpos = it;
    if (it != m_Objects.end()
        && (*it)->GetIndirectReference().ObjectNumber() == obj->GetIndirectReference().ObjectNumber())
    {
        // We found and existing object with same number. Let's
        // replace the pointer on its node
        hintpos++;
        node = m_Objects.extract(it);
        delete node.value();
        node.value() = obj.get();
    }

    pushObject(hintpos, node, obj.get());
    (void)obj.release();
}

void PdfIndirectObjectList::markObjectFree(const PdfReference& reference, bool doConsistencyCheck)
{
    // From 3.4.3 Cross-Reference Table:
    // "When an indirect object is deleted, its cross-reference
    // entry is marked free and it is added to the linked list
    // of free entries.The entry’s generation number is incremented by
    // 1 to indicate the generation number to be used the next time an
    // object with that object number is created. Thus, each time
    // the entry is reused, it is given a new generation number."
    if (reference.GenerationNumber() == MAX_XREF_GENERATION_NUM)
    {
        // The generation can't be incremented anymore, retire the object number
        AddUnavailableObject(reference.ObjectNumber());
        return;
    }

    PdfReference freeObjRef(reference.ObjectNumber(), reference.GenerationNumber() + 1);
    if (doConsistencyCheck)
    {
        // Refuse to free the number if any other live object uses it,
        // whatever its generation, otherwise the next created object
        // would take the number and replace the live one
        for (auto it = m_Objects.lower_bound(PdfReference(reference.ObjectNumber(), 0));
            it != m_Objects.end() && (*it)->GetIndirectReference().ObjectNumber() == reference.ObjectNumber(); it++)
        {
            auto& liveRef = (*it)->GetIndirectReference();
            if (liveRef == reference)
                continue;

            PoDoFo::LogMessage(PdfLogSeverity::Warning, "Object {} {} R marked free but same object with generation {} exists",
                reference.ObjectNumber(), reference.GenerationNumber(), liveRef.GenerationNumber());
            return;
        }
    }
    AddFreeObjectSafe(freeObjRef);
}

void PdfIndirectObjectList::pushObject(const ObjectList::const_iterator& hintpos, ObjectList::node_type& node, PdfObject* obj)
{
    if (node.empty())
        m_Objects.insert(hintpos, obj);
    else
        m_Objects.insert(hintpos, std::move(node));
    tryIncrementLastObjectNumber(obj->GetIndirectReference().ObjectNumber());
}

void PdfIndirectObjectList::CollectGarbage(PdfGarbageCollectionFlags flags)
{
    if (m_Document == nullptr)
        return;

    // The observer is the streamed document writer, which keeps the objects it already wrote
    if (m_observer != nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::NotImplemented, "Collecting garbage in a streamed document is not supported");

    CollectGarbage(m_Document->GetTrailer().GetObject(),
        (flags & PdfGarbageCollectionFlags::SkipFixInvalidRefs) == PdfGarbageCollectionFlags::None);
}

void PdfIndirectObjectList::CollectGarbage(PdfObject& trailer, bool fixInvalidReference)
{
    unordered_set<PdfReference> referencedOjects;
    visitObject(trailer, referencedOjects, fixInvalidReference);
    for (auto objId : m_compressedObjectStreams)
    {
        PdfReference ref(objId, 0);
        if (referencedOjects.find(ref) != referencedOjects.end())
            continue;

        // If the compressed object streams are not referenced,
        // visit them as well as they won't be deleted
        visitObject(*GetObject(ref), referencedOjects, fixInvalidReference);
    }

    vector<PdfObject*> objectsToDelete;
    unordered_set<PdfReference> collected;
    ObjectList newlist;
    for (PdfObject* obj : m_Objects)
    {
        // Delete the object if not referenced and not a compressed object stream
        auto& ref = obj->GetIndirectReference();
        if (referencedOjects.find(ref) == referencedOjects.end()
            && m_compressedObjectStreams.find(ref.ObjectNumber()) == m_compressedObjectStreams.end())
        {
            markObjectFree(ref, true);
            objectsToDelete.push_back(obj);
            collected.insert(ref);
            continue;
        }

        newlist.insert(obj);
    }

    // The document drops its caches over the collected objects before they are deleted
    if (m_Document != nullptr && collected.size() != 0)
        m_Document->onObjectsCollected(collected);

    for (auto obj : objectsToDelete)
        delete obj;

    m_Objects.swap(newlist);
}

void PdfIndirectObjectList::visitObject(PdfObject& obj, unordered_set<PdfReference>& referencedObjects, bool fixInvalidReference)
{
    // Traverse the object tree with an explicit stack instead
    // of recursively visiting it
    vector<PdfObject*> pending{ &obj };
    while (pending.size() != 0)
    {
        auto curr = pending.back();
        pending.pop_back();

        switch (curr->GetDataType())
        {
            case PdfDataType::Reference:
            {
                // Try to check if the object has been already visited
                auto& reference = curr->GetReferenceUnsafe();
                auto childObj = GetObject(reference);
                if (childObj == nullptr)
                {
                    if (fixInvalidReference)
                    {
                        // Unconditionally reset the reference to
                        // a null "0 0 R" reference. This is helpful
                        // to prevent silent corruptions of the document
                        // in case a reference is pointing to a unexisting
                        // object and a new object with the same reference
                        // is added later by other means
                        curr->SetReference(PdfReference());
                    }

                    break;
                }

                auto inserted = referencedObjects.insert(reference);
                if (!inserted.second)
                {
                    // The object has been visited, just continue
                    break;
                }

                pending.push_back(childObj);
                break;
            }
            case PdfDataType::Array:
            {
                auto& arr = curr->GetArrayUnsafe();
                for (auto& child : arr)
                    pending.push_back(&child);
                break;
            }
            case PdfDataType::Dictionary:
            {
                auto& dict = curr->GetDictionaryUnsafe();
                for (auto& pair : dict)
                    pending.push_back(&pair.second);
                break;
            }
            default:
            {
                // Nothing to do
                break;
            }
        }
    }
}

void PdfIndirectObjectList::DetachObserver()
{
    m_observer = nullptr;
}

unique_ptr<PdfObjectStreamProvider> PdfIndirectObjectList::CreateStream()
{
    if (m_StreamFactory == nullptr)
    {
        return unique_ptr<PdfObjectStreamProvider>(
            new PdfMemoryObjectStream());
    }
    else
    {
        return m_StreamFactory->CreateStream();
    }
}

void PdfIndirectObjectList::BeginAppendStream(PdfObjectStream& stream)
{
    if (m_observer != nullptr)
        m_observer->BeginAppendStream(stream);
}

void PdfIndirectObjectList::EndAppendStream(PdfObjectStream& stream)
{
    if (m_observer != nullptr)
        m_observer->EndAppendStream(stream);
}

unsigned PdfIndirectObjectList::GetSize() const
{
    return (unsigned)m_Objects.size();
}

unsigned PdfIndirectObjectList::GetObjectCount() const
{
    return m_LastObjectNumber + 1;
}

void PdfIndirectObjectList::AttachObserver(Observer& observer)
{
    m_observer = &observer;
}

void PdfIndirectObjectList::SetStreamFactory(StreamFactory* factory)
{
    m_StreamFactory = factory;
}

void PdfIndirectObjectList::ClearFreeObjectsDelta()
{
    m_freeObjectsDelta.clear();
}

bool PdfIndirectObjectList::TryFindFreeObject(uint32_t objNum, PdfReference& ref) const
{
    auto it = std::lower_bound(m_FreeObjects.begin(), m_FreeObjects.end(),
        PdfReference(objNum, 0), ReferenceComparatorPredicate());
    if (it == m_FreeObjects.end() || it->ObjectNumber() != objNum)
    {
        ref = PdfReference();
        return false;
    }

    ref = *it;
    return true;
}

void PdfIndirectObjectList::tryIncrementLastObjectNumber(uint32_t objNum)
{
    if (objNum > m_LastObjectNumber)
    {
        // "m_ObjectCount" is used to determine the next available object number.
        // It shall be the highest object number otherwise overlaps may occur
        m_LastObjectNumber = objNum;
    }
}

PdfIndirectObjectList::iterator PdfIndirectObjectList::begin() const
{
    return m_Objects.begin();
}

PdfIndirectObjectList::iterator PdfIndirectObjectList::end() const
{
    return m_Objects.end();
}

PdfIndirectObjectList::reverse_iterator PdfIndirectObjectList::rbegin() const
{
    return m_Objects.rbegin();
}

PdfIndirectObjectList::reverse_iterator PdfIndirectObjectList::rend() const
{
    return m_Objects.rend();
}

size_t PdfIndirectObjectList::size() const
{
    return m_Objects.size();
}
