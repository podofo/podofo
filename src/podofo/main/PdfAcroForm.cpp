// SPDX-FileCopyrightText: 2007 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2020 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#include <podofo/private/PdfDeclarationsPrivate.h>

#include "PdfAcroForm.h"
#include "PdfArray.h"
#include "PdfDictionary.h"
#include "PdfDocument.h"
#include "PdfFont.h"
#include "PdfStringStream.h"
#include <podofo/private/PdfArrayIndexing.h>

using namespace std;
using namespace PoDoFo;

static uint64_t hashName(const string_view& name);
static bool hasName(const PdfField& field, const string_view& name);

// The indices of the fields in /Fields, by reference and by name
struct PdfAcroForm::FieldIndex final
{
    PdfArrayIndexing References;
    IndexHashTable Names;           // Built on demand
    bool NamesIndexed = false;
};

// The AcroForm dict does NOT have a /Type key!
PdfAcroForm::PdfAcroForm(PdfDocument& doc, PdfAcroFormDefaulAppearance defaultAppearance)
    : PdfDictionaryElement(doc), m_fieldArray(nullptr)
{
    // Initialize with an empty fields array
    this->GetDictionary().AddKey("Fields"_n, PdfArray());
    init(defaultAppearance);
}

PdfAcroForm::PdfAcroForm(PdfObject& obj)
    : PdfDictionaryElement(obj), m_fieldArray(nullptr)
{
}

PdfAcroForm::~PdfAcroForm() { }

void PdfAcroForm::init(PdfAcroFormDefaulAppearance defaultAppearance)
{
    // Add default appearance: black text, 12pt times 
    // -> only if we do not have a DA key yet

    if (defaultAppearance == PdfAcroFormDefaulAppearance::ArialBlack)
    {
        PdfFontCreateParams createParams;
        PdfFontSearchParams searchParams;
        searchParams.AutoSelect = PdfFontAutoSelectBehavior::Standard14;
        auto font = GetDocument().GetFonts().SearchFont("Helvetica", searchParams, createParams);

        // Create DR key
        auto drObj = GetDictionary().FindKey("DR");
        unique_ptr<PdfResources> resx;
        if (drObj == nullptr || !PdfResources::TryCreateFromObject(*drObj, resx))
            resx.reset(new PdfResources(GetDocument()));

        // Create DA key
        PdfStringStream ss;
        ss << "0 0 0 rg 0 g /" << resx->AddResource(PdfResourceType::Font, font->GetObject()).GetString() << " 0 Tf";
        this->GetDictionary().AddKey("DA"_n, PdfString(ss.GetString()));
    }
}

PdfField& PdfAcroForm::CreateField(const string_view& name, PdfFieldType fieldType)
{
    return AddField(PdfField::Create(name, *this, fieldType));
}

PdfField& PdfAcroForm::GetFieldAt(unsigned index)
{
    return getField(index);
}

const PdfField& PdfAcroForm::GetFieldAt(unsigned index) const
{
    return getField(index);
}

PdfField& PdfAcroForm::GetField(const PdfReference& ref)
{
    return getField(ref);
}

const PdfField& PdfAcroForm::GetField(const PdfReference& ref) const
{
    return getField(ref);
}

PdfField& PdfAcroForm::getField(unsigned index) const
{
    const_cast<PdfAcroForm&>(*this).initFields();
    if (index >= m_Fields.size())
        PODOFO_RAISE_ERROR(PdfErrorCode::ValueOutOfRange);

    auto ret = m_Fields[index].get();
    if (ret == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "The field at index {} is invalid", index);

    return *ret;
}

PdfField& PdfAcroForm::getField(const PdfReference& ref) const
{
    const_cast<PdfAcroForm&>(*this).initFields();
    unsigned index;
    if (!tryFindIndex(ref, index))
        PODOFO_RAISE_ERROR(PdfErrorCode::ValueOutOfRange);

    PODOFO_ASSERT(index < m_Fields.size());
    auto ret = m_Fields[index].get();
    if (ret == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "The field at index {} is invalid", index);

    return *ret;
}

void PdfAcroForm::RemoveFieldAt(unsigned index)
{
    initFields();
    if (index >= m_Fields.size())
        PODOFO_RAISE_ERROR(PdfErrorCode::ValueOutOfRange);

    inlineFieldsArray();
    promoteDirectEntries();
    m_fieldArray->RemoveAt(index);
    m_Fields.erase(m_Fields.begin() + index);
    reindexFields();

    // NOTE: No need to remove the object from the document
    // indirect object list: it will be garbage collected
}

void PdfAcroForm::RemoveField(const PdfReference& ref)
{
    initFields();
    unsigned index;
    if (!tryFindIndex(ref, index))
        return;

    PODOFO_ASSERT(index < m_Fields.size());
    inlineFieldsArray();
    promoteDirectEntries();
    m_fieldArray->RemoveAt(index);
    m_Fields.erase(m_Fields.begin() + index);
    reindexFields();

    // NOTE: No need to remove the object from the document
    // indirect object list: it will be garbage collected
}

unsigned PdfAcroForm::GetFieldCount() const
{
    const_cast<PdfAcroForm&>(*this).initFields();
    return (unsigned)m_Fields.size();
}

PdfAcroForm::iterator PdfAcroForm::begin()
{
    initFields();
    return iterator(m_Fields.begin(), m_Fields.end());
}

PdfAcroForm::iterator PdfAcroForm::end()
{
    initFields();
    return iterator(m_Fields.end(), m_Fields.end());
}

PdfAcroForm::const_iterator PdfAcroForm::begin() const
{
    const_cast<PdfAcroForm&>(*this).initFields();
    return const_iterator(m_Fields.begin(), m_Fields.end());
}

PdfAcroForm::const_iterator PdfAcroForm::end() const
{
    const_cast<PdfAcroForm&>(*this).initFields();
    return const_iterator(m_Fields.end(), m_Fields.end());
}

PdfField& PdfAcroForm::CreateField(PdfObject& obj, PdfFieldType type)
{
    return AddField(PdfField::Create(obj, *this, type));
}

PdfField& PdfAcroForm::AddField(unique_ptr<PdfField>&& field)
{
    initFields();
    if (m_fieldArray == nullptr)
    {
        m_fieldArray = &GetDictionary().AddKey("Fields"_n, PdfArray()).GetArray();
    }
    else
    {
        inlineFieldsArray();
        promoteDirectEntries();
    }

    unsigned index = (unsigned)m_Fields.size();
    m_fieldArray->AddIndirectSafe(field->GetObject());
    m_Fields.push_back(std::move(field));
    (void)m_fieldIndex->References.TryAdd(*m_fieldArray, index);
    if (m_fieldIndex->NamesIndexed)
        addName(index);

    return *m_Fields.back();
}

shared_ptr<PdfField> PdfAcroForm::GetFieldPtr(const PdfObject& obj)
{
    PODOFO_INVARIANT(m_fieldIndex != nullptr);
    unsigned index;
    if (obj.IsIndirect())
    {
        if (!tryFindIndex(obj.GetIndirectReference(), index))
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "The field is not listed in the AcroForm");
    }
    else
    {
        // Direct fields all share the null reference:
        // they are found by their position in the array
        if (m_fieldArray == nullptr || obj.GetParent() != m_fieldArray)
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "The field is not listed in the AcroForm");

        index = (unsigned)(&obj - &(*m_fieldArray)[0]);
    }

    PODOFO_ASSERT(index < m_Fields.size());
    return m_Fields[index];
}

void PdfAcroForm::PromoteDirectFields()
{
    initFields();
    if (m_fieldArray == nullptr)
        return;

    inlineFieldsArray();
    promoteDirectEntries();
}

PdfField* PdfAcroForm::FindField(const string_view& name)
{
    initFields();
    if (!m_fieldIndex->NamesIndexed)
        indexNames();

    auto isMatch = [&](unsigned i)
    {
        return hasName(*m_Fields[i], name);
    };
    unsigned index;
    if (!m_fieldIndex->Names.TryFind(hashName(name), isMatch, index))
        return nullptr;

    return m_Fields[index].get();
}

void PdfAcroForm::InvalidateFieldNames()
{
    if (m_fieldIndex == nullptr)
        return;

    m_fieldIndex->NamesIndexed = false;
}

void PdfAcroForm::SetNeedAppearances(bool needAppearances)
{
    this->GetDictionary().AddKey("NeedAppearances"_n, PdfVariant(needAppearances));
}

bool PdfAcroForm::GetNeedAppearances() const
{
    return this->GetDictionary().FindKeyAsSafe<bool>("NeedAppearances", false);
}

PdfAcroFormSigFlags PdfAcroForm::GetSigFlags() const
{
    int64_t num;
    if (!GetDictionary().TryFindKeyAs("SigFlags", num))
        return PdfAcroFormSigFlags::None;

    return (PdfAcroFormSigFlags)num;
}

void PdfAcroForm::SetSigFlags(PdfAcroFormSigFlags flags)
{
    GetDictionary().AddKey("SigFlags"_n, (int64_t)flags);
}

PdfArray* PdfAcroForm::getFieldArray() const
{
    auto obj = const_cast<PdfAcroForm&>(*this).GetDictionary().FindKey("Fields");
    if (obj == nullptr)
        return nullptr;

    return &obj->GetArray();
}

// A /Fields array stored in its own object may be shared with the /Kids of
// a field: it's copied inline in the form before a modification
void PdfAcroForm::inlineFieldsArray()
{
    if (!m_fieldArray->GetOwner()->IsIndirect())
        return;

    m_fieldArray = &GetDictionary().AddKey("Fields"_n, PdfArray(*m_fieldArray)).GetArray();
}

void PdfAcroForm::initFields()
{
    if (m_fieldIndex != nullptr)
        return;

    // The state is built in locals and committed at the end, so a throwing
    // entry doesn't leave the form half initialized
    unique_ptr<FieldIndex> fieldIndex(new FieldIndex());
    FieldList fields;
    auto fieldArray = getFieldArray();
    if (fieldArray != nullptr)
    {
        fields.reserve(fieldArray->size());
        unique_ptr<PdfField> field;
        unsigned i = 0;
        for (auto obj : fieldArray->GetIndirectIterator())
        {
            if (!fieldIndex->References.TryAdd(*fieldArray, i))
            {
                // A repeated reference is wrapped only once: the duplicate is a placeholder
                fields.push_back(nullptr);
            }
            else if (PdfField::TryCreateFromObject(*obj, field))
            {
                field->SetAcroForm(*this);
                fields.push_back(std::move(field));
            }
            else
            {
                // The field may be invalid. In that case we push a placeholder
                fields.push_back(nullptr);
            }

            i++;
        }
    }

    m_fieldIndex = std::move(fieldIndex);
    m_Fields = std::move(fields);
    m_fieldArray = fieldArray;
}

// Fields from direct dictionaries point into the array storage, which a
// modification can relocate or free: such entries are first moved to indirect
// objects, as the specification requires, and the elements are rebound to them
void PdfAcroForm::promoteDirectEntries()
{
    // Direct entries can come only from the loaded file, as additions are always
    // indirect, so this runs once
    if (!m_fieldIndex->References.HasDirectEntries())
        return;

    PODOFO_ASSERT(m_fieldArray->GetSize() == m_Fields.size());
    for (unsigned i = 0; i < m_fieldArray->GetSize(); i++)
    {
        auto& elem = (*m_fieldArray)[i];
        if (elem.IsDictionary())
        {
            // It's a field stored directly in the array
            auto& obj = PoDoFo::MoveToIndirect(elem);
            if (m_Fields[i] != nullptr)
                m_Fields[i]->SetObject(obj);
        }
    }

    // The promoted entries have their own references now
    m_fieldIndex->References.Reset(*m_fieldArray);
}

bool PdfAcroForm::tryFindIndex(const PdfReference& ref, unsigned& index) const
{
    if (m_fieldArray == nullptr)
        return false;

    return m_fieldIndex->References.TryFind(*m_fieldArray, ref, index);
}

// A removal shifts the indices of the following fields: the references
// are indexed again, and the names on demand
void PdfAcroForm::reindexFields()
{
    m_fieldIndex->References.Reset(*m_fieldArray);
    m_fieldIndex->NamesIndexed = false;
}

void PdfAcroForm::indexNames()
{
    m_fieldIndex->Names.Reset((unsigned)m_Fields.size());
    for (unsigned i = 0; i < m_Fields.size(); i++)
        addName(i);

    m_fieldIndex->NamesIndexed = true;
}

// Only the first field with a name is indexed, as it's the one a lookup finds
void PdfAcroForm::addName(unsigned index)
{
    if (m_Fields[index] == nullptr)
        return;

    auto name = m_Fields[index]->GetNameRaw();
    if (!name.has_value())
        return;

    auto str = name->GetString();
    auto isMatch = [&](unsigned i)
    {
        return hasName(*m_Fields[i], str);
    };
    unsigned found;
    if (m_fieldIndex->Names.TryFind(hashName(str), isMatch, found))
        return;

    auto hashAt = [this](unsigned i)
    {
        auto fieldName = m_Fields[i]->GetNameRaw();
        return hashName(fieldName.has_value() ? fieldName->GetString() : string_view());
    };
    m_fieldIndex->Names.Add(hashName(str), index, hashAt);
}

uint64_t hashName(const string_view& name)
{
    return std::hash<string_view>()(name);
}

bool hasName(const PdfField& field, const string_view& name)
{
    auto fieldName = field.GetNameRaw();
    return fieldName.has_value() && *fieldName == name;
}
