// SPDX-FileCopyrightText: 2006 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2020 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#include <podofo/private/PdfDeclarationsPrivate.h>
#include <podofo/private/XMPUtils.h>
#include "PdfDocument.h"

#include "PdfExtGState.h"
#include "PdfDestination.h"
#include "PdfFileSpec.h"
#include "PdfSignature.h"
#include "PdfStringStream.h"

using namespace std;
using namespace PoDoFo;

namespace
{
    struct SignatureBounds final
    {
        PdfSignature* Signature;
        size_t FirstUpperBound;
        size_t UpperBound;
    };
}

static PdfObject& copyPageObject(PdfIndirectObjectList& dest, const PdfObject& srcPageObj,
    unordered_map<PdfReference, PdfReference>& mappedObjects);
static void copyReferencedObjects(PdfObject& obj, const PdfIndirectObjectList& src,
    PdfIndirectObjectList& dest, unordered_map<PdfReference, PdfReference>& mappedObjects);
static void copyReferencedChild(PdfObject& child, const PdfIndirectObjectList& src,
    PdfIndirectObjectList& dest, unordered_map<PdfReference, PdfReference>& mappedObjects,
    vector<PdfObject*>& pending);
static PdfObject& copyIndirectObject(PdfIndirectObjectList& dest,
    const PdfObject& srcObj, unordered_map<PdfReference, PdfReference>& mappedObjects,
    bool& newlyCreated);

PdfDocument::PdfDocument(bool empty) :
    m_Objects(*this),
    m_Metadata(*this),
    m_FontManager(*this),
    m_IsStrictParsing(false),
    m_InfoLazyLoaded(false),
    m_OutlinesLazyLoaded(false)
{
    if (!empty)
        resetPrivate();
}

PdfDocument::PdfDocument(const PdfDocument& doc) :
    m_Objects(*this, doc.m_Objects),
    m_Metadata(*this),
    m_FontManager(*this),
    m_IsStrictParsing(false),
    m_InfoLazyLoaded(false),
    m_OutlinesLazyLoaded(false)
{
    m_TrailerObj = std::make_unique<PdfObject>(doc.GetTrailer().GetObject());
    m_TrailerObj->SetDocument(this);
    m_Trailer.reset(new PdfTrailer(*m_TrailerObj));

    auto catalog = m_TrailerObj->GetDictionary().FindKey("Root");
    if (catalog == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::ObjectNotFound, "Catalog object not found!");

    m_Catalog.reset(new PdfCatalog(*catalog));
    Init();
}

PdfDocument::~PdfDocument()
{
    // NOTE: Members will autoclear
}

void PdfDocument::Reset()
{
    Clear();
    reset();
    resetPrivate();
}

void PdfDocument::reset()
{
    // Do nothing, to be overridden
}

void PdfDocument::Clear()
{
    clear();
    m_FontManager.Clear();
    m_Metadata.Invalidate();
    m_TrailerObj = nullptr;
    m_Trailer = nullptr;
    m_Catalog = nullptr;
    m_Info = nullptr;
    m_Pages = nullptr;
    m_AcroForm = nullptr;
    m_Outlines = nullptr;
    m_NameTrees = nullptr;
    m_IsStrictParsing = false;
    m_InfoLazyLoaded = false;
    m_OutlinesLazyLoaded = false;
    m_Objects.Clear();
}

void PdfDocument::clear()
{
    // Do nothing, to be overridden
}

void PdfDocument::Init()
{
    auto pagesRootObj = m_Catalog->GetDictionary().FindKey("Pages");
    if (pagesRootObj == nullptr)
    {
        m_Pages.reset(new PdfPageCollection(*this));
        m_Catalog->GetDictionary().AddKey("Pages"_n, m_Pages->GetObject().GetIndirectReference());
    }
    else
    {
        const PdfDictionary* pagesRootDict;
        const PdfName* type;
        if (pagesRootObj->TryGetDictionary(pagesRootDict)
            && pagesRootDict->TryFindKeyAs("Type", type) && *type == "Page")
        {
            // The root of the page tree is a page: wrap it in a new
            // page tree node, or the page would be its own parent
            auto pageObj = pagesRootObj;
            if (!pageObj->IsIndirect())
                pageObj = &m_Objects.CreateObject(*pagesRootObj);

            auto& rootObj = m_Objects.CreateDictionaryObject("Pages"_n);
            rootObj.GetDictionary().AddKey("Kids"_n, PdfArray()).GetArray().AddIndirect(*pageObj);
            rootObj.GetDictionary().AddKey("Count"_n, static_cast<int64_t>(1));
            pageObj->GetDictionary().AddKey("Parent"_n, rootObj.GetIndirectReference());
            m_Catalog->GetDictionary().AddKeyIndirect("Pages"_n, rootObj);
            pagesRootObj = &rootObj;
        }

        m_Pages.reset(new PdfPageCollection(*pagesRootObj));
    }

    auto& catalogDict = m_Catalog->GetDictionary();
    auto namesObj = catalogDict.FindKey("Names");
    if (namesObj != nullptr)
        m_NameTrees.reset(new PdfNameTrees(*namesObj));

    auto acroformObj = catalogDict.FindKey("AcroForm");
    if (acroformObj != nullptr)
        m_AcroForm.reset(new PdfAcroForm(*acroformObj));
}

void PdfDocument::AppendDocumentPages(const PdfDocument& doc)
{
    unordered_map<PdfReference, PdfReference> mappedObjects;

    // Copy all pages
    for (unsigned i = 0; i < doc.GetPages().GetCount(); i++)
    {
        auto& newObj = copyPageObject(m_Objects, doc.GetPages().GetPageAt(i).GetObject(), mappedObjects);
        m_Pages->InsertPageAt(m_Pages->GetCount(), unique_ptr<PdfPage>(new PdfPage(newObj)));
    }

    // Copy outlines
    const PdfOutlineItem* srcOutlines = doc.GetOutlines();
    if (srcOutlines != nullptr && srcOutlines->First() != nullptr)
    {
        PdfOutlineItem& destRoot = this->GetOrCreateOutlines();
        appendOutlineItems(destRoot, srcOutlines->First(),
            doc.GetObjects(), mappedObjects);
    }

    // TODO: merge name trees
}

void PdfDocument::InsertDocumentPageAt(unsigned atIndex, const PdfDocument& doc, unsigned pageIndex,
    unordered_map<PdfReference, PdfReference>& mappedObjects)
{
    auto& newObj = copyPageObject(m_Objects, doc.GetPages().GetPageAt(pageIndex).GetObject(), mappedObjects);
    m_Pages->InsertPageAt(atIndex, unique_ptr<PdfPage>(new PdfPage(newObj)));

    // TODO: merge name trees
}

void PdfDocument::AppendDocumentPages(const PdfDocument& doc, unsigned pageIndex, unsigned pageCount,
    unordered_map<PdfReference, PdfReference>& mappedObjects)
{
    for (unsigned i = 0; i < pageCount; i++)
    {
        auto& newObj = copyPageObject(m_Objects, doc.GetPages().GetPageAt(pageIndex + i).GetObject(), mappedObjects);
        m_Pages->InsertPageAt(m_Pages->GetCount(), unique_ptr<PdfPage>(new PdfPage(newObj)));
    }

    // TODO: merge name trees
}

void PdfDocument::appendOutlineItems(PdfOutlineItem& destParent, const PdfOutlineItem* srcItem,
    const PdfIndirectObjectList& srcObjects, unordered_map<PdfReference, PdfReference>& mappedObjects)
{
    while (srcItem != nullptr)
    {
        // Copy the outline item object (its dictionary with Title, Dest, A, C, F, SE, Count keys)
        bool newlyCreated;
        auto& newObj = copyIndirectObject(m_Objects, srcItem->GetObject(), mappedObjects, newlyCreated);

        // Remove navigation keys - they will be rebuilt by the tree structure
        newObj.GetDictionary().RemoveKey("First");
        newObj.GetDictionary().RemoveKey("Last");
        newObj.GetDictionary().RemoveKey("Next");
        newObj.GetDictionary().RemoveKey("Prev");
        newObj.GetDictionary().RemoveKey("Parent");
        newObj.GetDictionary().RemoveKey("Count");

        // Remap references within the item (e.g. Dest array entries, action objects)
        if (newlyCreated)
            copyReferencedObjects(newObj, srcObjects, m_Objects, mappedObjects);

        // Construct without parent so InsertChild's same-tree check passes
        unique_ptr<PdfOutlineItem> destItem(new PdfOutlineItem(newObj, nullptr, nullptr));
        auto* destItemPtr = destItem.get();
        destParent.InsertChild(std::move(destItem));

        // Recurse into children
        if (srcItem->First() != nullptr)
            appendOutlineItems(*destItemPtr, srcItem->First(), srcObjects, mappedObjects);

        srcItem = srcItem->Next();
    }
}

void PdfDocument::deletePages(unsigned atIndex, unsigned pageCount)
{
    for (unsigned i = 0; i < pageCount; i++)
        this->GetPages().RemovePageAt(atIndex);
}

void PdfDocument::resetPrivate()
{
    m_TrailerObj.reset(new PdfObject()); // The trailer is NO part of the vector of objects
    m_TrailerObj->SetDocument(this);
    auto& catalog = m_Objects.CreateDictionaryObject("Catalog"_n);
    m_Trailer.reset(new PdfTrailer(*m_TrailerObj));

    m_Catalog.reset(new PdfCatalog(catalog));
    m_TrailerObj->GetDictionary().AddKeyIndirect("Root"_n, catalog);

    auto& info = m_Objects.CreateDictionaryObject();
    m_Info.reset(new PdfInfo(info,
        PdfInfoInitial::WriteProducer | PdfInfoInitial::WriteCreationTime));
    m_TrailerObj->GetDictionary().AddKeyIndirect("Info"_n, info);
    m_InfoLazyLoaded = true;

    Init();
}

void PdfDocument::lazyLoadOutlines()
{
    if (m_OutlinesLazyLoaded)
        return;

    PODOFO_INVARIANT(m_Catalog != nullptr);
    auto outlinesObj = m_Catalog->GetDictionary().FindKey("Outlines");
    if (outlinesObj != nullptr)
        m_Outlines = unique_ptr<PdfOutlines>(new PdfOutlines(*outlinesObj));

    m_OutlinesLazyLoaded = true;
}

void PdfDocument::lazyLoadInfo()
{
    if (m_InfoLazyLoaded)
        return;

    PODOFO_INVARIANT(m_Catalog != nullptr);
    auto infoObj = m_TrailerObj->GetDictionary().FindKey("Info");
    if (infoObj != nullptr)
    {
        if (!PdfInfo::TryCreateFromObject(*infoObj, m_Info))
        {
            if (m_IsStrictParsing)
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidDataType, "Failed to load /Info dictionary: invalid object type");

            PoDoFo::LogMessage(PdfLogSeverity::Warning,
                "Failed to load /Info dictionary: invalid object type");
        }
    }

    m_InfoLazyLoaded = true;
}

const PdfInfo* PdfDocument::GetInfo() const
{
    const_cast<PdfDocument&>(*this).lazyLoadInfo();
    return m_Info.get();
}

PdfInfo& PdfDocument::GetOrCreateInfo()
{
    lazyLoadInfo();
    if (m_Info == nullptr)
    {
        auto info = &m_Objects.CreateDictionaryObject();
        m_Info.reset(new PdfInfo(*info));
        m_TrailerObj->GetDictionary().AddKeyIndirect("Info"_n, *info);
    }

    return *m_Info;
}

void PdfDocument::createAction(PdfActionType type, unique_ptr<PdfAction>& action)
{
    action = PdfAction::Create(*this, type);
}

Rect PdfDocument::FillXObjectFromPage(PdfXObjectForm& xobj, const PdfPage& page, PdfFillFormFlags flags,
    unordered_map<PdfReference, PdfReference>* mappedObjects)
{
    Rect box = page.GetMediaBox();

    // Intersect with crop-box
    box.Intersect(page.GetCropBox());

    // Intersect with trim-box according to parameter
    if ((flags & PdfFillFormFlags::UseTrimBox) != PdfFillFormFlags::None)
        box.Intersect(page.GetTrimBox());

    auto& sourceDoc = page.GetDocument();
    bool isSameDoc = (this == &sourceDoc);

    auto* resourcesObj = page.GetDictionary().FindKeyParent("Resources");
    if (resourcesObj != nullptr)
    {
        if (resourcesObj->IsDictionary())
        {
            // /Resources is going to be replaced: remove the cached inline fonts
            // that would get stale. An indirect /Resources outlives the replacement
            auto formResources = xobj.GetResources();
            if (formResources != nullptr && !formResources->GetObject().IsIndirect())
                m_FontManager.RemoveInlineFonts(*formResources);
        }
        else
        {
            // The form keeps a wrapper on its /Resources, which a non dictionary would retype
            PoDoFo::LogMessage(PdfLogSeverity::Warning, "Skipping the page /Resources that is not a dictionary");
            resourcesObj = nullptr;
        }
    }

    unique_ptr<unordered_map<PdfReference, PdfReference>> tempMap;
    if (isSameDoc)
    {
        // Same document: just reference existing objects directly
        if (resourcesObj != nullptr)
            xobj.GetDictionary().AddKey("Resources"_n, *resourcesObj);

        // Without /Group the viewer resets to default compositing, dropping the
        // page's isolated/knockout flags and color space (ISO 32000-2:2020 11.6.6 "Transparency group XObjects")
        auto* groupObj = page.GetDictionary().FindKey("Group");
        if (groupObj != nullptr)
            xobj.GetDictionary().AddKey("Group"_n, *groupObj);
    }
    else
    {
        if (mappedObjects == nullptr)
        {
            // If a map is not supplied create one now
            tempMap.reset(new unordered_map<PdfReference, PdfReference>());
            mappedObjects = tempMap.get();
        }

        // Cross-document: selectively copy referenced objects
        if (resourcesObj != nullptr)
        {
            PdfObject resourcesCopy(*resourcesObj);
            copyReferencedObjects(resourcesCopy, sourceDoc.GetObjects(), m_Objects, *mappedObjects);
            xobj.GetDictionary().AddKey("Resources"_n, std::move(resourcesCopy));
        }

        // Without /Group the viewer resets to default compositing, dropping the
        // page's isolated/knockout flags and color space (ISO 32000-2:2020 11.6.6 "Transparency group XObjects")
        auto* groupObj = page.GetDictionary().FindKey("Group");
        if (groupObj != nullptr)
        {
            PdfObject groupCopy(*groupObj);
            copyReferencedObjects(groupCopy, sourceDoc.GetObjects(), m_Objects, *mappedObjects);
            xobj.GetDictionary().AddKey("Group"_n, std::move(groupCopy));
        }
    }

    // NOTE: The resources wrapper of the form may point to a replaced indirect
    // /Resources, and the flattening of the annotations below adds resources
    if (resourcesObj != nullptr)
        xobj.RebindResources();

    // Copy the page content stream(s) into the xobject stream
    auto& xobjStream = xobj.GetObject().GetOrCreateStream();
    auto output = xobjStream.GetOutputStream({ PdfFilterType::FlateDecode });
    output.Write("q\n");
    page.CopyContentsTo(output);
    output.Write("\nQ\n");

    auto& annots = page.GetAnnotations();
    if (annots.GetCount() != 0)
    {
        for (auto annot : annots)
        {
            // Try to flatten annotation appearance streams into the xobject
            auto annotRect = annot->GetRectRaw().GetNormalized();
            unique_ptr<const PdfXObjectForm> annotAp;
            const PdfObject* annotApObj = nullptr;
            if (annotRect.Width < EPSILON || annotRect.Height < EPSILON
                || (annotApObj = annot->GetAppearanceStream()) == nullptr
                || !PdfXObject::TryCreateFromObject<PdfXObjectForm>(*annotApObj, annotAp))
            {
                // We don't flatten invisible/invalid annotations
                continue;
            }

            auto& apObjCopy = m_Objects.CreateObject(*annotApObj);
            if (!isSameDoc)
                copyReferencedObjects(apObjCopy, sourceDoc.GetObjects(), m_Objects, *mappedObjects);

            // Ensure it has a /Subtype /Form
            apObjCopy.GetDictionary().AddKey("Subtype"_n, "Form"_n);

            auto apRect = annotAp->GetRectRaw().GetNormalized();
            auto objTransform = annotAp->GetMatrix();

            Vector2 leftBottom(apRect.GetLeft(), apRect.GetBottom());
            Vector2 rightTop(apRect.GetRight(), apRect.GetTop());

            // Transform the appearance rect with the object trasform
            // to compute a scale trasform
            auto corner1 = leftBottom * objTransform;
            auto corner2 = rightTop * objTransform;
            apRect = Rect::FromCorners(corner1.X, corner1.Y, corner2.X, corner2.Y);

            if (apRect.Width < EPSILON || apRect.Height < EPSILON)
            {
                // We don't scale/render if the appearance bounding box is too small
                continue;
            }

            double scaleX = annotRect.Width / apRect.Width;
            double scaleY = annotRect.Height / apRect.Height;
            double tx = annotRect.GetLeft() - apRect.GetLeft() * scaleX;
            double ty = annotRect.GetBottom() - apRect.GetBottom() * scaleY;

            PdfStringStream stream;
            stream << std::endl << "q" << std::endl
                << scaleX << " 0 0 "
                << scaleY << " "
                << tx << " "
                << ty << " cm" << std::endl
                << "/" << static_cast<PdfResourceOperations&>(xobj.GetOrCreateResources()).AddResource(PdfResourceType::XObject, apObjCopy).GetString() << " Do" << std::endl << "Q" << std::endl;

            output.Write(stream.GetString());
        }
    }

    return box;
}

void PdfDocument::CollectGarbage(PdfGarbageCollectionFlags flags)
{
    m_Objects.CollectGarbage(flags);
}

void PdfDocument::onObjectsCollected(const unordered_set<PdfReference>& collected)
{
    m_FontManager.RemoveCollected(collected);
}

PdfOutlines& PdfDocument::GetOrCreateOutlines()
{
    lazyLoadOutlines();
    if (m_Outlines != nullptr)
        return *m_Outlines;

    m_Outlines = unique_ptr<PdfOutlines>(new PdfOutlines(*this));
    m_Catalog->GetDictionary().AddKey("Outlines"_n, m_Outlines->GetObject().GetIndirectReference());
    return *m_Outlines;
}

PdfNameTrees& PdfDocument::GetOrCreateNames()
{
    if (m_NameTrees != nullptr)
        return *m_NameTrees;

    PdfNameTrees tmpTree(*this);
    auto obj = &tmpTree.GetObject();
    m_Catalog->GetDictionary().AddKey("Names"_n, obj->GetIndirectReference());
    m_NameTrees.reset(new PdfNameTrees(*obj));
    return *m_NameTrees;
}

PdfAcroForm& PdfDocument::GetOrCreateAcroForm(PdfAcroFormDefaulAppearance defaultAppearance)
{
    if (m_AcroForm != nullptr)
        return *m_AcroForm.get();

    m_AcroForm.reset(new PdfAcroForm(*this, defaultAppearance));
    m_Catalog->GetDictionary().AddKey("AcroForm"_n, m_AcroForm->GetObject().GetIndirectReference());
    return *m_AcroForm.get();
}

void PdfDocument::SetEntryPoints(std::unique_ptr<PdfObject>&& trailer, PdfObject& catalog)
{
    PODOFO_ASSERT(!(m_InfoLazyLoaded || m_OutlinesLazyLoaded) && trailer != nullptr);

    m_TrailerObj = std::move(trailer);
    m_TrailerObj->SetDocument(this);
    m_Trailer.reset(new PdfTrailer(*m_TrailerObj));
    m_Catalog.reset(new PdfCatalog(catalog));
}

void PdfDocument::SetStrictParsing(bool value)
{
    m_IsStrictParsing = value;
}

bool PdfDocument::IsEncrypted() const
{
    return GetEncrypt() != nullptr;
}

bool PdfDocument::IsPrintAllowed() const
{
    return GetEncrypt() == nullptr || GetEncrypt()->IsPrintAllowed() || HasOwnerPermissions();
}

bool PdfDocument::IsEditAllowed() const
{
    return GetEncrypt() == nullptr || GetEncrypt()->IsEditAllowed() || HasOwnerPermissions();
}

bool PdfDocument::IsCopyAllowed() const
{
    return GetEncrypt() == nullptr || GetEncrypt()->IsCopyAllowed() || HasOwnerPermissions();
}

bool PdfDocument::IsEditNotesAllowed() const
{
    return GetEncrypt() == nullptr || GetEncrypt()->IsEditNotesAllowed() || HasOwnerPermissions();
}

bool PdfDocument::IsFillAndSignAllowed() const
{
    return GetEncrypt() == nullptr || GetEncrypt()->IsFillAndSignAllowed() || HasOwnerPermissions();
}

bool PdfDocument::IsAccessibilityAllowed() const
{
    return GetEncrypt() == nullptr || GetEncrypt()->IsAccessibilityAllowed() || HasOwnerPermissions();
}

bool PdfDocument::IsDocAssemblyAllowed() const
{
    return GetEncrypt() == nullptr || GetEncrypt()->IsDocAssemblyAllowed() || HasOwnerPermissions();
}

bool PdfDocument::IsHighPrintAllowed() const
{
    return GetEncrypt() == nullptr || GetEncrypt()->IsHighPrintAllowed() || HasOwnerPermissions();
}

void PdfDocument::PushPdfExtension(const PdfExtension& extension)
{
    PdfDictionary* extensionDict;
    if (!this->GetCatalog().GetDictionary().TryFindKeyAs("Extensions", extensionDict))
    {
        auto& obj = GetObjects().CreateDictionaryObject();
        this->GetCatalog().GetDictionary().AddKeyIndirect("Extensions"_n, obj);
        extensionDict = &obj.GetDictionary();
    }

    auto& newExtension = GetObjects().CreateDictionaryObject();
    auto& newExtensionDict = newExtension.GetDictionary();
    auto version = extension.GetBaseVersion();
    if (version == PdfVersion::Unknown)
        version = GetPdfVersion();

    newExtensionDict.AddKey("BaseVersion"_n, PoDoFo::GetPdfVersionName(version));
    newExtensionDict.AddKey("ExtensionLevel"_n, extension.GetLevel());
    if (extension.GetUrl() != nullptr)
        newExtensionDict.AddKey("URL"_n, *extension.GetUrl());
    if (extension.GetExtensionRevision() != nullptr)
        newExtensionDict.AddKey("ExtensionRevision"_n, *extension.GetExtensionRevision());

    extensionDict->AddKeyIndirect(extension.GetNamespace(), newExtension);
}

bool PdfDocument::HasPdfExtension(const string_view& ns, int64_t level) const
{
    const PdfDictionary* dict;
    int64_t num;
    if (this->GetCatalog().GetDictionary().TryFindKeyAs("Extensions", dict)
        && dict->TryFindKeyAs(ns, dict)
        && dict->TryFindKeyAs("ExtensionLevel", num)
        && num == level)
    {
        return true;
    }

    return false;
}

vector<PdfExtension> PdfDocument::GetPdfExtensions() const
{
    vector<PdfExtension> ret;
    const PdfDictionary* dict;
    if (!this->GetCatalog().GetDictionary().TryFindKeyAs("Extensions", dict))
        return ret;

    // Loop through all declared extensions
    const PdfName* name;
    int64_t num;
    PdfVersion version;
    const PdfString* url;
    const PdfString* extensionRevision;
    for (auto& pair : dict->GetIndirectIterator())
    {
        if (!pair.second->TryGetDictionary(dict)
            || !dict->TryFindKeyAs("ExtensionLevel", num)
            || !dict->TryFindKeyAs("BaseVersion", name)
            || (version = PoDoFo::GetPdfVersion(name->GetString())) == PdfVersion::Unknown)
        {
            continue;
        }

        (void)dict->TryFindKeyAs("URL", url);
        (void)dict->TryFindKeyAs("ExtensionRevision", extensionRevision);

        ret.push_back(PdfExtension(pair.first, num, version,
            url == nullptr ? nullable<const PdfString&>{ } : *url,
            extensionRevision == nullptr ? nullable<const PdfString&>{ } : *extensionRevision));
    }

    return ret;
}

void PdfDocument::GetSortedSignatures(vector<const PdfSignature*>& signatures) const
{
    const_cast<PdfDocument&>(*this).GetSortedSignatures(reinterpret_cast<vector<PdfSignature*>&>(signatures));
}

void PdfDocument::GetSortedSignatures(vector<PdfSignature*>& signatures)
{
    signatures.clear();
    vector<SignatureBounds> bounds;
    for (auto field : GetFieldsIterator())
    {
        if (field->GetType() != PdfFieldType::Signature)
            continue;

        auto signature = static_cast<PdfSignature*>(field);
        // Skip unsigned signature fields, they take no part in the revision chain
        auto byteRange = signature->GetByteRangeBounds();
        if (!byteRange.has_value())
            continue;

        bounds.push_back({ signature, (*byteRange)[1], (*byteRange)[3] });
    }

    std::sort(bounds.begin(), bounds.end(), [](const SignatureBounds& lhs, const SignatureBounds& rhs)
    {
        return lhs.UpperBound < rhs.UpperBound;
    });

    signatures.reserve(bounds.size());
    size_t prevUpperBound = 0;
    for (size_t i = 0; i < bounds.size(); i++)
    {
        auto& bound = bounds[i];
        // A signature signs the whole document as it was after the previous
        // signature, hence its first range must extend past the boundary of it
        if (i != 0 && bound.FirstUpperBound <= prevUpperBound)
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidObject, "The /ByteRange of the signature at index {} doesn't cover the previous revision", i);

        prevUpperBound = bound.UpperBound;
        signatures.push_back(bound.Signature);
    }
}

void PdfDocument::RemovePdfExtension(const string_view& ns, int64_t level)
{
    PdfDictionary* dict;
    int64_t num;
    if (!this->GetCatalog().GetDictionary().TryFindKeyAs("Extensions", dict)
        || !dict->TryFindKeyAs(ns, dict)
        || !dict->TryFindKeyAs("ExtensionLevel", num)
        || num != level)
    {
        return;
    }

    dict->RemoveKey(ns);
}

PdfAcroForm& PdfDocument::MustGetAcroForm()
{
    if (m_AcroForm == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "AcroForm is not present");

    return *m_AcroForm;
}

const PdfAcroForm& PdfDocument::MustGetAcroForm() const
{
    if (m_AcroForm == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "AcroForm is not present");

    return *m_AcroForm;
}

PdfNameTrees& PdfDocument::MustGetNames()
{
    if (m_NameTrees == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "Names are not present");

    return *m_NameTrees;
}

const PdfNameTrees& PdfDocument::MustGetNames() const
{
    if (m_NameTrees == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "Names are not present");

    return *m_NameTrees;
}

PdfOutlines* PdfDocument::GetOutlines()
{
    lazyLoadOutlines();
    return m_Outlines.get();
}

const PdfOutlines* PdfDocument::GetOutlines() const
{
    const_cast<PdfDocument&>(*this).lazyLoadOutlines();
    return m_Outlines.get();
}

PdfOutlines& PdfDocument::MustGetOutlines()
{
    lazyLoadOutlines();
    if (m_Outlines == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "Outlines are not present");

    return *m_Outlines;
}

const PdfOutlines& PdfDocument::MustGetOutlines() const
{
    const_cast<PdfDocument&>(*this).lazyLoadOutlines();
    if (m_Outlines == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "Outlines are not present");

    return *m_Outlines;
}

PdfDocumentFieldIterable PdfDocument::GetFieldsIterator()
{
    return PdfDocumentFieldIterable(*this);
}

PdfDocumentConstFieldIterable PdfDocument::GetFieldsIterator() const
{
    return PdfDocumentConstFieldIterable(const_cast<PdfDocument&>(*this));
}

unique_ptr<PdfImage> PdfDocument::CreateImage()
{
    return unique_ptr<PdfImage>(new PdfImage(*this));
}

unique_ptr<PdfXObjectForm> PdfDocument::CreateXObjectForm(const Rect& rect)
{
    return unique_ptr<PdfXObjectForm>(new PdfXObjectForm(*this, rect));
}

unique_ptr<PdfDestination> PdfDocument::CreateDestination()
{
    return unique_ptr<PdfDestination>(new PdfDestination(*this));
}

unique_ptr<PdfColorSpace> PdfDocument::CreateColorSpace(PdfColorSpaceFilterPtr filter)
{
    if (filter->IsTrivial())
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidDataType, "Only non trivial color spaces can be constructed through document");

    return unique_ptr<PdfColorSpace>(new PdfColorSpace(*this, std::move(filter)));
}

unique_ptr<PdfFunction> PdfDocument::CreateFunction(PdfFunctionDefinitionPtr definition)
{
    return unique_ptr<PdfFunction>(new PdfFunction(*this, std::move(definition)));
}

unique_ptr<PdfUncolouredTilingPattern> PdfDocument::CreateTilingPattern(shared_ptr<PdfUncolouredTilingPatternDefinition> definition)
{
    return unique_ptr<PdfUncolouredTilingPattern>(new PdfUncolouredTilingPattern(*this, std::move(definition)));
}

unique_ptr<PdfColouredTilingPattern> PdfDocument::CreateTilingPattern(shared_ptr<PdfColouredTilingPatternDefinition> definition)
{
    return unique_ptr<PdfColouredTilingPattern>(new PdfColouredTilingPattern(*this, std::move(definition)));
}

unique_ptr<PdfShadingPattern> PdfDocument::CreateShadingPattern(PdfShadingPatternDefinitionPtr definition)
{
    return unique_ptr<PdfShadingPattern>(new PdfShadingPattern(*this, std::move(definition)));
}

unique_ptr<PdfShadingDictionary> PdfDocument::CreateShadingDictionary(PdfShadingDefinitionPtr definition)
{
    return unique_ptr<PdfShadingDictionary>(new PdfShadingDictionary(*this, std::move(definition)));
}

unique_ptr<PdfExtGState> PdfDocument::CreateExtGState(PdfExtGStateDefinitionPtr definition)
{
    return unique_ptr<PdfExtGState>(new PdfExtGState(*this, std::move(definition)));
}

unique_ptr<PdfAction> PdfDocument::CreateAction(PdfActionType type)
{
    return PdfAction::Create(*this, type);
}

unique_ptr<PdfFileSpec> PdfDocument::CreateFileSpec()
{
    return unique_ptr<PdfFileSpec>(new PdfFileSpec(*this));
}

PdfObject& copyPageObject(PdfIndirectObjectList& dest, const PdfObject& srcPageObj,
    unordered_map<PdfReference, PdfReference>& mappedObjects)
{
    auto& srcObjects = srcPageObj.MustGetDocument().GetObjects();

    // A page can be placed only once in the page tree: if the mapped
    // copy is already there, forget it so the source is copied again
    PdfPage* placedPage;
    auto found = mappedObjects.find(srcPageObj.GetIndirectReference());
    if (found != mappedObjects.end() && dest.GetDocument().GetPages().TryGetPage(found->second, placedPage))
        mappedObjects.erase(found);

    // NOTE: The page may have already been copied, and its subtree walked,
    // when reached by a reference in another page, e.g. a link destination
    bool newlyCreated;
    auto& newPageObj = copyIndirectObject(dest, srcPageObj, mappedObjects, newlyCreated);

    // Remove the Parent key - it will be set by the destination page tree
    newPageObj.GetDictionary().RemoveKey("Parent");

    // Resolve inheritable attributes from the source page tree and
    // copy them directly into the new page object
    const PdfName inheritableAttributes[] = {
        "Resources"_n,
        "MediaBox"_n,
        "CropBox"_n,
        "Rotate"_n,
    };

    vector<PdfObject*> addedAttributes;
    for (auto& attribName : inheritableAttributes)
    {
        // Skip if the page already has this attribute directly
        if (newPageObj.GetDictionary().HasKey(attribName))
            continue;

        // Look up the attribute in the source page's parent chain
        auto attrib = srcPageObj.GetDictionary().FindKeyParent(attribName);
        if (attrib != nullptr)
            addedAttributes.push_back(&newPageObj.GetDictionary().AddKey(attribName, *attrib));
    }

    if (newlyCreated)
    {
        // Recursively copy all indirect objects referenced by the page,
        // including the inherited attributes added above
        copyReferencedObjects(newPageObj, srcObjects, dest, mappedObjects);
    }
    else
    {
        // The existing copy already references the destination objects: only
        // the inherited attributes added above still hold source references
        for (auto* addedAttribute : addedAttributes)
            copyReferencedObjects(*addedAttribute, srcObjects, dest, mappedObjects);
    }

    return newPageObj;
}

// Walk an object tree with an explicit stack, copying any referenced
// indirect object into dest and remapping the references in-place.
// The depth of the tree is unbounded in a hostile document
static void copyReferencedObjects(PdfObject& obj, const PdfIndirectObjectList& src,
    PdfIndirectObjectList& dest, unordered_map<PdfReference, PdfReference>& mappedObjects)
{
    PdfDictionary* dict;
    PdfArray* arr;
    vector<PdfObject*> pending{ &obj };
    while (pending.size() != 0)
    {
        auto curr = pending.back();
        pending.pop_back();
        if (curr->TryGetDictionary(dict))
        {
            for (auto& pair : *dict)
                copyReferencedChild(pair.second, src, dest, mappedObjects, pending);
        }
        else if (curr->TryGetArray(arr))
        {
            for (auto& child : *arr)
                copyReferencedChild(child, src, dest, mappedObjects, pending);
        }
    }
}

// Remap a reference child, copying the referenced object when not done
// yet, and queue the containers that still have to be walked
static void copyReferencedChild(PdfObject& child, const PdfIndirectObjectList& src,
    PdfIndirectObjectList& dest, unordered_map<PdfReference, PdfReference>& mappedObjects,
    vector<PdfObject*>& pending)
{
    PdfReference srcRef;
    if (child.TryGetReference(srcRef))
    {
        // NOTE: The mapped object may have been removed meanwhile,
        // e.g. by a garbage collection, so it's resolved every time
        auto it = mappedObjects.find(srcRef);
        PdfObject* mapped = it == mappedObjects.end() ? nullptr : dest.GetObject(it->second);
        if (mapped == nullptr)
        {
            auto* srcChild = src.GetObject(srcRef);
            if (srcChild == nullptr)
            {
                // Unconditionally reset the reference to
                // a null "0 0 R" reference. This is helpful
                // to prevent silent corruptions of the document
                // in case a reference is pointing to a unexisting
                // object and a new object with the same reference
                // is added later by other means
                child.SetReference(PdfReference());
            }
            else
            {
                auto& copied = dest.CreateObject(*srcChild);
                mappedObjects[srcRef] = copied.GetIndirectReference();
                child = PdfObject(copied.GetIndirectReference());
                pending.push_back(&copied);
            }
        }
        else
        {
            child = PdfObject(mapped->GetIndirectReference());
        }
    }
    else if (child.IsDictionary() || child.IsArray())
    {
        pending.push_back(&child);
    }
}

// Copy an indirect object from a source document into dest, registering it in mappedObjects.
// If the object was already copied, returns the existing mapped object.
static PdfObject& copyIndirectObject(PdfIndirectObjectList& dest,
    const PdfObject& srcObj, unordered_map<PdfReference, PdfReference>& mappedObjects,
    bool& newlyCreated)
{
    auto srcRef = srcObj.GetIndirectReference();
    auto found = mappedObjects.find(srcRef);
    if (found != mappedObjects.end())
    {
        // NOTE: The mapped object may have been removed meanwhile, e.g. by
        // a garbage collection: in that case the source is copied again
        auto mapped = dest.GetObject(found->second);
        if (mapped != nullptr)
        {
            newlyCreated = false;
            return *mapped;
        }
    }

    // Create the new indirect object as a copy of the source
    auto& newObj = dest.CreateObject(srcObj);
    mappedObjects[srcRef] = newObj.GetIndirectReference();
    newlyCreated = true;
    return newObj;
}
