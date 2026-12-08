// SPDX-FileCopyrightText: 2022 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#include <podofo/private/PdfDeclarationsPrivate.h>
#include "PdfFieldChildrenCollection.h"
#include "PdfField.h"
#include "PdfArray.h"
#include "PdfDictionary.h"
#include <podofo/private/PdfArrayIndexing.h>

using namespace std;
using namespace PoDoFo;

PdfFieldChildrenCollectionBase::PdfFieldChildrenCollectionBase(PdfField& field)
    : m_kidsIndexing(new PdfArrayIndexing()), m_field(&field), m_kidsArray(nullptr)
{
    initFields();
}

PdfFieldChildrenCollectionBase::~PdfFieldChildrenCollectionBase() { }

PdfField& PdfFieldChildrenCollectionBase::CreateChild()
{
    return AddChild(m_field->CreateChild());
}

PdfField& PdfFieldChildrenCollectionBase::CreateChild(PdfPage& page, const Rect& rect)
{
    return AddChild(m_field->CreateChild(page, rect));
}

PdfField& PdfFieldChildrenCollectionBase::GetFieldAt(unsigned index)
{
    return getFieldAt(index);
}

const PdfField& PdfFieldChildrenCollectionBase::GetFieldAt(unsigned index) const
{
    return getFieldAt(index);
}

PdfField& PdfFieldChildrenCollectionBase::GetField(const PdfReference& ref)
{
    return getField(ref);
}

const PdfField& PdfFieldChildrenCollectionBase::GetField(const PdfReference& ref) const
{
    return getField(ref);
}

void PdfFieldChildrenCollectionBase::RemoveFieldAt(unsigned index)
{
    if (index >= m_Fields.size())
        PODOFO_RAISE_ERROR(PdfErrorCode::ValueOutOfRange);

    inlineKidsArray();
    promoteDirectEntries();
    m_kidsArray->RemoveAt(index);
    m_Fields.erase(m_Fields.begin() + index);
    // The following indices are shifted
    m_kidsIndexing->Reset(*m_kidsArray);

    // NOTE: No need to remove the object from the document
    // indirect object list: it will be garbage collected
}

void PdfFieldChildrenCollectionBase::RemoveField(const PdfReference& ref)
{
    unsigned index;
    if (!tryFindIndex(ref, index))
        return;

    PODOFO_ASSERT(index < m_Fields.size());
    inlineKidsArray();
    promoteDirectEntries();
    m_kidsArray->RemoveAt(index);
    m_Fields.erase(m_Fields.begin() + index);
    // The following indices are shifted
    m_kidsIndexing->Reset(*m_kidsArray);

    // NOTE: No need to remove the object from the document
    // indirect object list: it will be garbage collected
}

unsigned PdfFieldChildrenCollectionBase::GetCount() const
{
    return (unsigned)m_Fields.size();
}

bool PdfFieldChildrenCollectionBase::HasKidsArray() const
{
    return m_kidsArray != nullptr;
}

PdfFieldChildrenCollectionBase::iterator PdfFieldChildrenCollectionBase::begin()
{
    return iterator(m_Fields.begin(), m_Fields.end());
}

PdfFieldChildrenCollectionBase::iterator PdfFieldChildrenCollectionBase::end()
{
    return iterator(m_Fields.end(), m_Fields.end());
}

PdfFieldChildrenCollectionBase::const_iterator PdfFieldChildrenCollectionBase::begin() const
{
    return const_iterator(m_Fields.begin(), m_Fields.end());
}

PdfFieldChildrenCollectionBase::const_iterator PdfFieldChildrenCollectionBase::end() const
{
    return const_iterator(m_Fields.end(), m_Fields.end());
}

PdfField& PdfFieldChildrenCollectionBase::AddChild(shared_ptr<PdfField> field)
{
    PODOFO_ASSERT(field != nullptr);
    if (m_kidsArray == nullptr)
    {
        m_kidsArray = &m_field->GetDictionary().AddKey("Kids"_n, PdfArray()).GetArray();
    }
    else
    {
        inlineKidsArray();
        promoteDirectEntries();
    }

    unsigned index = (unsigned)m_Fields.size();
    m_kidsArray->AddIndirectSafe(field->GetObject());

    // A widget bound field is co-owned by its widget, which
    // unlinks itself from the field when destroyed
    auto widget = field->GetWidget();
    if (widget != nullptr && widget->GetFieldPtr() == nullptr)
        widget->SetField(shared_ptr<PdfField>(field));

    auto ret = field.get();
    m_Fields.push_back(std::move(field));
    (void)m_kidsIndexing->TryAdd(*m_kidsArray, index);
    return *ret;
}

shared_ptr<PdfField> PdfFieldChildrenCollectionBase::GetFieldPtr(const PdfObject& obj) const
{
    unsigned index;
    if (obj.IsIndirect())
    {
        if (!tryFindIndex(obj.GetIndirectReference(), index))
            return nullptr;
    }
    else
    {
        // Direct fields all share the null reference:
        // they are found by their position in the array
        if (m_kidsArray == nullptr || obj.GetParent() != m_kidsArray)
            return nullptr;

        index = (unsigned)(&obj - &(*m_kidsArray)[0]);
    }

    PODOFO_ASSERT(index < m_Fields.size());
    return m_Fields[index];
}

PdfArray* PdfFieldChildrenCollectionBase::getKidsArray() const
{
    auto obj = const_cast<PdfFieldChildrenCollectionBase&>(*this).m_field->GetDictionary().FindKey("Kids");
    if (obj == nullptr)
        return nullptr;

    return &obj->GetArray();
}

// A /Kids array stored in its own object may be shared with other fields:
// it's copied inline in the field before a modification
void PdfFieldChildrenCollectionBase::inlineKidsArray()
{
    if (!m_kidsArray->GetOwner()->IsIndirect())
        return;

    m_kidsArray = &m_field->GetDictionary().AddKey("Kids"_n, PdfArray(*m_kidsArray)).GetArray();
}

PdfField& PdfFieldChildrenCollectionBase::getFieldAt(unsigned index) const
{
    if (index >= m_Fields.size())
        PODOFO_RAISE_ERROR(PdfErrorCode::ValueOutOfRange);

    auto ret = m_Fields[index].get();
    if (ret == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "The field at index {} is invalid", index);

    return *ret;
}

PdfField& PdfFieldChildrenCollectionBase::getField(const PdfReference& ref) const
{
    unsigned index;
    if (!tryFindIndex(ref, index))
        PODOFO_RAISE_ERROR(PdfErrorCode::ValueOutOfRange);

    PODOFO_ASSERT(index < m_Fields.size());
    auto ret = m_Fields[index].get();
    if (ret == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "The field at index {} is invalid", index);

    return *ret;
}

void PdfFieldChildrenCollectionBase::initFields()
{
    m_kidsArray = getKidsArray();
    if (m_kidsArray == nullptr)
        return;

    m_Fields.reserve(m_kidsArray->size());
    unique_ptr<PdfField> field;
    unsigned i = 0;
    for (auto obj : m_kidsArray->GetIndirectIterator())
    {
        if (!m_kidsIndexing->TryAdd(*m_kidsArray, i))
        {
            // A repeated reference is wrapped only once: the duplicate is a placeholder
            m_Fields.push_back(nullptr);
        }
        else if (PdfField::TryCreateFromObject(*obj, field))
        {
            field->SetParent(m_field->GetPtr());
            m_Fields.push_back(std::move(field));
        }
        else
        {
            // The field may be invalid. In that case we push a placeholder
            m_Fields.push_back(nullptr);
        }

        i++;
    }
}

// Fields from direct dictionaries point into the array storage, which a
// modification can relocate or free: such entries are first moved to indirect
// objects, as the specification requires, and the elements are rebound to them
void PdfFieldChildrenCollectionBase::promoteDirectEntries()
{
    // Direct entries can come only from the loaded file, as additions are always
    // indirect, so this runs once
    if (!m_kidsIndexing->HasDirectEntries())
        return;

    PODOFO_ASSERT(m_kidsArray->GetSize() == m_Fields.size());
    for (unsigned i = 0; i < m_kidsArray->GetSize(); i++)
    {
        auto& elem = (*m_kidsArray)[i];
        if (elem.IsDictionary())
        {
            // It's a field stored directly in the array
            auto& obj = PoDoFo::MoveToIndirect(elem);
            if (m_Fields[i] != nullptr)
                m_Fields[i]->SetObject(obj);
        }
    }

    // The promoted entries have their own references now
    m_kidsIndexing->Reset(*m_kidsArray);
}

bool PdfFieldChildrenCollectionBase::tryFindIndex(const PdfReference& ref, unsigned& index) const
{
    if (m_kidsArray == nullptr)
        return false;

    return m_kidsIndexing->TryFind(*m_kidsArray, ref, index);
}
