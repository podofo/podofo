// SPDX-FileCopyrightText: 2005 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2020 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#include "PdfDeclarationsPrivate.h"
#include "PdfParser.h"

#include <algorithm>
#include <numerics/checked_math.h>

#include <podofo/auxiliary/OutputDevice.h>
#include <podofo/auxiliary/InputDevice.h>

#include <podofo/main/PdfArray.h>
#include <podofo/main/PdfCommon.h>
#include <podofo/main/PdfDictionary.h>
#include <podofo/main/PdfEncrypt.h>
#include <podofo/main/PdfMemoryObjectStream.h>
#include "PdfXRefStreamParserObject.h"


using namespace std;
using namespace PoDoFo;
using namespace chromium::base;

static bool CheckEOL(char e1, char e2);
static bool CheckXRefEntryType(char c);
static bool readMagicWord(char ch, unsigned& cursoridx);
static bool isObjectStream(const PdfObject& obj);
static bool tryGetCharBackward(InputStreamDevice& device, char& ch,
    size_t& pos, charbuff& buff, unsigned short& buffSize);

constexpr unsigned PDF_VERSION_LENGHT = 3;
constexpr unsigned PDF_MAGIC_LENGHT = 8;
constexpr unsigned PDF_XREF_ENTRY_SIZE = 20;
constexpr unsigned MAX_XREF_SUBSECTION_COUNT = MAX_OBJECT_COUNT;

PdfParser::PdfParser(PdfIndirectObjectList& objects) :
    m_buffer(std::make_shared<charbuff>(PdfTokenizer::BufferSize)),
    m_tokenizer(m_buffer),
    m_LoadStreamsEagerly(false),
    m_Objects(&objects),
    m_StrictParsing(false),
    m_SkipXRefRecovery(false)
{
    this->init();
}

void PdfParser::init()
{
    m_PdfVersion = PdfVersion::Unknown;
    m_HasXRefStream = false;
    m_HasCorruptedXRefSections = false;
    m_MagicOffset = 0;
    m_StartXRefTokenPos = 0;
    m_XRefOffset = 0; // 0 is a sentinel for invalid XRef offset
    m_FileSize = numeric_limits<size_t>::max();
    m_lastEOFOffsetHint = 0;
    m_Trailer = nullptr;
    m_Catalog = nullptr;
    m_Encrypt = nullptr;
    m_encryptRef = PdfReference();
    m_IncrementalUpdateCount = 0;
}

void PdfParser::Parse(InputStreamDevice& device)
{
    if (m_PdfVersion != PdfVersion::Unknown)
        clear();

    // Without a valid header it's not a PDF, don't attempt any recovery
    ReadHeader(device);

    try
    {
        ReadDocumentStructure(device);
        ReadObjectEntries(device);

        // Resolve and validate the entry point as the last step. A failure
        // here (eg. a catalog missing the /Pages key) is handled below by
        // attempting to rebuild the cross reference table
        resolveCatalog();
    }
    catch (PdfError& e)
    {
        // If this is being called from a constructor then the
        // destructor will not be called
        if (e.GetCode() == PdfErrorCode::MaxRecursionReached
            || e.GetCode() == PdfErrorCode::InvalidPassword
            || m_SkipXRefRecovery || !tryRebuildCrossReference(device))
        {
            throw;
        }

        m_HasCorruptedXRefSections = true;

        // The cross reference table was rebuilt, resolve the entry
        // point again against the recovered structure
        resolveCatalog();
    }

    if (m_LoadStreamsEagerly)
        eagerlyLoadStreams();

    // During parsing we may have created spurious free objects entries,
    // which doesn't belong to an incremental update. Clear them now
    m_Objects->ClearFreeObjectsDelta();
}

void PdfParser::ReadDocumentStructure(InputStreamDevice& device, ssize_t eofSearchOffset, bool skipFollowPrevious)
{
    // Position at the end of the file, or the given
    // offset, to search the xref table.
    if (eofSearchOffset < 0)
    {
        device.Seek(0, SeekDirection::End);
        m_FileSize = device.GetPosition();
        try
        {
            // Validate the eof marker and when not in strict
            // mode accept garbage after it
            checkEOFMarker(device);
        }
        catch (PdfError& e)
        {
            PODOFO_PUSH_FRAME_INFO(e, "EOF marker could not be found");
            throw;
        }
    }
    else
    {
        device.Seek(eofSearchOffset, SeekDirection::Begin);
        m_FileSize = eofSearchOffset;
        // NOTE: We don't search for %%EOF, as in the previous
        // revision it may not exist, or leading to find
        // an incorrect offset
        m_lastEOFOffsetHint = eofSearchOffset;
    }

    // ISO32000-1:2008, 7.5.5 File Trailer "Conforming readers should read a PDF file from its end"
    if (!tryFindTokenBackward(device, "startxref", m_lastEOFOffsetHint))
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef, "Unable to find startxref entry in file");

    m_StartXRefTokenPos = device.GetPosition() - char_traits<char>::length("startxref");

    auto xRefOffset = m_tokenizer.ReadNextNumber(device);
    if (xRefOffset < 0)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef, "Invalid negative startxref {}", m_XRefOffset);

    // Support also files with whitespace offset before magic start
    m_XRefOffset = (size_t)xRefOffset + m_MagicOffset;

    try
    {
        // We begin read the first XRef content, without
        // trying to read first the trailer alone as done
        // previously. This is caused by the fact that
        // the trailer of the last incremental update
        // can't be find along the way close to the "startxref"
        // line in case of linearized PDFs. See ISO 32000-1:2008
        // "F.3.11 Main Cross-Reference and Trailer"
        // https://stackoverflow.com/a/70564329/213871
        ReadXRefContents(device, m_XRefOffset, skipFollowPrevious);
    }
    catch (PdfError& e)
    {
        PODOFO_PUSH_FRAME_INFO(e, "Unable to load xref entries");
        throw;
    }

    int64_t entriesCount;
    if (m_Trailer != nullptr && m_Trailer->IsDictionary()
        && (entriesCount = m_Trailer->GetDictionary().FindKeyAsSafe<int64_t>("Size", -1)) >= 0
        && m_entries.GetSize() > (unsigned)entriesCount)
    {
        // Total number of xref entries to read is greater than the /Size
        // specified in the trailer if any. That's an error unless we're
        // trying to recover from a missing /Size entry.
        PoDoFo::LogMessage(PdfLogSeverity::Warning,
            "There are more objects {} in this XRef "
            "table than specified in the size key of the trailer directory ({})!",
            m_entries.GetSize(), entriesCount);
    }
}

void PdfParser::ReadHeader(InputStreamDevice& device)
{
    if (!tryReadHeader(device, m_MagicOffset, m_PdfVersion))
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidPDF, "Unable to read PDF header");
}

bool PdfParser::TryReadHeader(InputStreamDevice& device, PdfVersion& version)
{
    size_t magicOffset;
    return tryReadHeader(device, magicOffset, version);
}

bool PdfParser::tryReadHeader(InputStreamDevice& device, size_t& magicOffset, PdfVersion& version)
{
    unsigned i = 0;
    char versionStr[PDF_VERSION_LENGHT];
    bool eof;
    device.Seek(0, SeekDirection::Begin);
    while (true)
    {
        char ch;
        if (!device.Read(ch))
            return false;

        if (readMagicWord(ch, i))
            break;
    }

    if (device.Read(versionStr, PDF_VERSION_LENGHT, eof) != PDF_VERSION_LENGHT)
        return false;

    magicOffset = device.GetPosition() - PDF_MAGIC_LENGHT;
    // try to determine the exact PDF version of the file
    version = PoDoFo::GetPdfVersion(string_view(versionStr, std::size(versionStr)));
    if (version == PdfVersion::Unknown)
        return false;

    return true;
}

bool isNumber(string_view token, uint32_t& num)
{
    auto ret = std::from_chars(token.data(), token.data() + token.size(), num);
    return ret.ec == (errc)0;
}

// Inspired from PDFium https://pdfium.googlesource.com/pdfium/+/1953ba96515b3f9b21703afb3f201b3521012aa8/core/fpdfapi/parser/cpdf_parser.cpp#756
// Try to read all objects sequentially, irrespective of incremental
// updates or other situations
bool PdfParser::tryRebuildCrossReference(InputStreamDevice& device)
{
    // Stash the detected version
    PODOFO_ASSERT(m_PdfVersion != PdfVersion::Unknown);
    auto version = m_PdfVersion;
    auto magicOffset = m_MagicOffset;
    clear();

    try
    {
        device.Seek(magicOffset + PDF_MAGIC_LENGHT);
        string_view token;
        PdfTokenType tokenType;
        vector<pair<uint32_t, size_t>> numbers;
        uint32_t num;
        PdfVariant variant;
        unique_ptr<PdfParserObject> parserObject;
        const PdfName* name;
        while (m_tokenizer.TryReadNextToken(device, token, tokenType))
        {
            switch (tokenType)
            {
                case PdfTokenType::Literal:
                {
                    if (isNumber(token, num))
                    {
                        numbers.emplace_back(num, device.GetPosition() - token.length());
                        if (numbers.size() > 2)
                            numbers.erase(numbers.begin());

                        continue;
                    }

                    if (token == "trailer")
                    {
                        parserObject.reset(new PdfParserObject(m_Objects->m_Document, device, -1));
                        parserObject->ParseData();
                        m_Trailer = std::move(parserObject);
                    }
                    else if (token == "obj" && numbers.size() == 2)
                    {
                        size_t objPos = numbers[0].second;
                        uint32_t objNum = numbers[0].first;
                        uint32_t genNum = numbers[1].first;
                        if (objNum == 0)
                        {
                            // The object number 0 is always unavailable
                            PoDoFo::LogMessage(PdfLogSeverity::Warning,
                                "Skipped object with unavailable object number 0");
                            break;
                        }

                        if (objNum > PdfCommon::GetMaxObjectCount())
                        {
                            PoDoFo::LogMessage(PdfLogSeverity::Warning,
                                "Skipped object with number {} above the maximum object count", objNum);
                            break;
                        }

                        if (genNum >= MAX_XREF_GENERATION_NUM)
                        {
                            if (m_StrictParsing)
                            {
                                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::BrokenFile,
                                    "Found object {} with generation number >= 65535", objNum);
                            }

                            PoDoFo::LogMessage(PdfLogSeverity::Warning,
                                "Skipped object {} with generation number >= 65535", objNum);
                            break;
                        }

                        parserObject.reset(new PdfParserObject(m_Objects->m_Document,
                            PdfReference(objNum, static_cast<uint16_t>(genNum)), device, objPos));
                        parserObject->ParseData();
                        bool pushObject = true;
                        if (parserObject->HasStream())
                        {
                            if (parserObject->GetDictionary().TryFindKeyAs("Type", name)
                                && *name == "XRef")
                            {
                                // It's a cross reference stream
                                parserObject->ParseStreamDryRun();
                                m_Trailer = std::move(parserObject);
                                pushObject = false;
                            }
                            else if (isObjectStream(*parserObject))
                            {
                                // Object streams need the full stream parsed, but we
                                // must limit the access to /Width do direct numbers,
                                // otherwise we could access random objects
                                parserObject->ParseStream(true);
                                // NOTE: The stored objects are not known in advance here,
                                // so the stream contents are decoded to enumerate them
                                PdfObjectStreamParser::Parse(*parserObject, *m_Objects, m_buffer, nullptr);
                            }
                            else
                            {
                                // Pretend to parse the stream (if any), just
                                // setting the stream position past it
                                parserObject->ParseStreamDryRun();
                            }
                        }

                        // NOTE: An object with the same number is replaced, the last found wins
                        if (pushObject)
                            m_Objects->PushObject(std::move(parserObject));
                    }

                    break;
                }
                case PdfTokenType::ParenthesisLeft:
                {
                    // CHECK-ME: PDFium seems to handle spurious strings
                    // found at random places in the PDF. Does it make sense at all?
                    m_tokenizer.ReadString(device, variant, nullptr, { true, m_StrictParsing });
                    variant.Reset();
                    break;
                }
                case PdfTokenType::AngleBracketLeft:
                {
                    // CHECK-ME: PDFium seems to handle spurious strings
                    // found at random places in the PDF. Does it make sense at all?
                    m_tokenizer.ReadHexString(device, variant, nullptr, { true, m_StrictParsing });
                    variant.Reset();
                    break;
                }
                default:
                {
                    // Ignore other tokens
                    break;
                }
            }

            numbers.clear();
        }

        if (m_Trailer == nullptr)
            return false;

        // Finally, remove spurious objects, eg. objects with outdated generations
        m_Objects->CollectGarbage(*m_Trailer, true);

        // Restore the header
        m_PdfVersion = version;
        m_MagicOffset = magicOffset;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void PdfParser::mergeTrailer(const PdfObject& trailer)
{
    PODOFO_ASSERT(m_Trailer != nullptr);

    // Only update keys, if not already present
    auto obj = trailer.GetDictionary().GetKey("Size");
    if (obj != nullptr && !m_Trailer->GetDictionary().HasKey("Size"))
        m_Trailer->GetDictionary().AddKey("Size"_n, *obj);

    obj = trailer.GetDictionary().GetKey("Root");
    if (obj != nullptr && !m_Trailer->GetDictionary().HasKey("Root"))
        m_Trailer->GetDictionary().AddKey("Root"_n, *obj);

    obj = trailer.GetDictionary().GetKey("Encrypt");
    if (obj != nullptr && !m_Trailer->GetDictionary().HasKey("Encrypt"))
        m_Trailer->GetDictionary().AddKey("Encrypt"_n, *obj);

    obj = trailer.GetDictionary().GetKey("Info");
    if (obj != nullptr && !m_Trailer->GetDictionary().HasKey("Info"))
        m_Trailer->GetDictionary().AddKey("Info"_n, *obj);

    obj = trailer.GetDictionary().GetKey("ID");
    if (obj != nullptr && !m_Trailer->GetDictionary().HasKey("ID"))
        m_Trailer->GetDictionary().AddKey("ID"_n, *obj);
}

void PdfParser::readNextTrailer(InputStreamDevice& device, nullable<size_t>& prevOffset)
{
    prevOffset = nullptr;
    string_view token;
    if (!m_tokenizer.TryReadNextToken(device, token) || token != "trailer")
        PODOFO_RAISE_ERROR(PdfErrorCode::InvalidTrailer);

    // Ignore the encryption in the trailer as the trailer may not be encrypted
    unique_ptr<PdfParserObject> trailer(new PdfParserObject(m_Objects->m_Document, device, -1));

    // Keep a raw pointer before potentially moving ownership to m_Trailer
    auto* trailerPtr = trailer.get();
    if (m_Trailer == nullptr)
    {
        m_Trailer = std::move(trailer);
    }
    else
    {
        // now merge the information of this trailer with the main documents trailer
        mergeTrailer(*trailer);
    }

    int64_t xrefStmOffset;
    if (trailerPtr->GetDictionary().TryFindKeyAs<int64_t>("XRefStm", xrefStmOffset))
    {
        // The trailer is hybrid-reference file's trailer with a
        // separate XRef stream: just read it. Note that we shall
        // not follow a /Prev entry in the XRef stream. ISO 32000-2:2020 says in
        // 7.5.8.4 Compatibility with applications that do not support compressed
        // reference streams "...the search shall proceed to a cross-reference
        // stream specified by the XRefStm entry before looking in the previous
        // cross-reference section (the Prev entry in the trailer)", implying that
        // the legacy one cross-reference table drives the revision chain
        try
        {
            nullable<size_t> xrefStmPrevOffset;
            ReadXRefStreamContents(device, static_cast<size_t>(xrefStmOffset) + m_MagicOffset, xrefStmPrevOffset);
        }
        catch (PdfError& e)
        {
            PODOFO_PUSH_FRAME_INFO(e, "Unable to load /XRefStm xref stream");
            throw;
        }

        // NOTE: The compressed objects of the document are addressable only
        // through a cross reference stream. Since writing a hybrid-reference
        // file is not supported, the document is saved with a XRef stream
        m_HasXRefStream = true;
    }

    auto prevObj = trailerPtr->GetDictionary().FindKey("Prev");
    int64_t offset;
    if (prevObj != nullptr && prevObj->TryGetNumber(offset))
    {
        if (offset > 0)
        {
            // Fix the offset with the magic offset and return it to the caller,
            // which follows the /Prev chain iteratively
            prevOffset = static_cast<size_t>(offset + m_MagicOffset);
        }
        else
        {
            PoDoFo::LogMessage(PdfLogSeverity::Warning, "XRef offset {} is invalid, skipping the read", offset);
        }
    }
}

void PdfParser::ReadXRefContents(InputStreamDevice& device, size_t offset, bool skipFollowPrevious)
{
    int64_t firstObject = 0;
    int64_t objectCount = 0;

    while (true)
    {
        if (m_visitedXRefOffsets.find(offset) != m_visitedXRefOffsets.end())
        {
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef,
                "Cycle in xref structure. Offset {} already visited", offset);
        }
        else
        {
            m_visitedXRefOffsets.insert(offset);
        }

        size_t currPosition = device.GetPosition();
        device.Seek(0, SeekDirection::End);
        size_t fileSize = device.GetPosition();
        device.Seek(currPosition, SeekDirection::Begin);

        bool isXRefStream = false;
        if (offset > fileSize)
        {
            // Invalid "startxref". If we haven't read any XRef section yet,
            // try to find a legacy "xref" table
            if (m_IncrementalUpdateCount != 0 || !tryFindTokenBackward(device, "xref", m_StartXRefTokenPos))
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef, "Invalid \"startxref\" offset");

            offset = device.GetPosition() - char_traits<char>::length("xref");
            m_XRefOffset = offset;
        }
        else
        {
            device.Seek(offset);
            string_view token;
            if (!m_tokenizer.TryReadNextToken(device, token))
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef, "Invalid \"startxref\" offset");

            if (token != "xref")
                isXRefStream = true;
        }

        nullable<size_t> prevOffset;
        if (isXRefStream)
        {
            // Try to read a XRef stream instead
            ReadXRefStreamContents(device, offset, prevOffset);
            m_HasXRefStream = true;
        }
        else
        {
            // It's a "xref" table, read all subsections
            string_view token;
            for (unsigned xrefSubsectionCount = 0; ; xrefSubsectionCount++)
            {
                if (xrefSubsectionCount == MAX_XREF_SUBSECTION_COUNT)
                    PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef, "Too many subsections in the cross-reference table");

                try
                {
                    if (!m_tokenizer.TryPeekNextToken(device, token))
                        PODOFO_RAISE_ERROR(PdfErrorCode::InvalidXRef);

                    if (token == "trailer")
                        break;

                    firstObject = m_tokenizer.ReadNextNumber(device);
                    objectCount = m_tokenizer.ReadNextNumber(device);

#ifdef PODOFO_VERBOSE_DEBUG
                    PoDoFo::LogMessage(PdfLogSeverity::Debug, "Reading numbers: {} {}", firstObject, objectCount);
#endif // PODOFO_VERBOSE_DEBUG

                    ReadXRefSubsection(device, firstObject, objectCount);
                }
                catch (PdfError& e)
                {
                    if (e == PdfErrorCode::InvalidNumber || e == PdfErrorCode::InvalidXRef || e == PdfErrorCode::UnexpectedEOF)
                    {
                        break;
                    }
                    else
                    {
                        PODOFO_PUSH_FRAME(e);
                        throw;
                    }
                }
            }

            readNextTrailer(device, prevOffset);
        }

        if (prevOffset == nullptr)
            break;

        // Whenever we detect a /Prev key we know that the file was updated,
        // even if we are not going to follow it
        m_IncrementalUpdateCount++;

        if (skipFollowPrevious)
            break;

        if (m_visitedXRefOffsets.find(*prevOffset) != m_visitedXRefOffsets.end())
        {
            PoDoFo::LogMessage(PdfLogSeverity::Warning, "XRef contents at offset {} requested twice, skipping the second read",
                static_cast<int64_t>(*prevOffset));
            break;
        }

        offset = *prevOffset;
    }
}

bool CheckEOL(char e1, char e2)
{
    // From pdf reference, page 94:
    // If the file's end-of-line marker is a single character (either a carriage return or a line feed),
    // it is preceded by a single space; if the marker is 2 characters (both a carriage return and a line feed),
    // it is not preceded by a space.            
    return ((e1 == '\r' && e2 == '\n') || (e1 == '\n' && e2 == '\r') || (e1 == ' ' && (e2 == '\r' || e2 == '\n')));
}

bool CheckXRefEntryType(char c)
{
    return c == 'n' || c == 'f';
}

void PdfParser::ReadXRefSubsection(InputStreamDevice& device, int64_t& firstObject, int64_t& objectCount)
{
#ifdef PODOFO_VERBOSE_DEBUG
    PoDoFo::LogMessage(PdfLogSeverity::Debug, "Reading XRef Section: {} {} Objects", firstObject, objectCount);
#endif // PODOFO_VERBOSE_DEBUG 

    if (firstObject < 0)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef, "ReadXRefSubsection: First object is negative");
    if (objectCount < 0)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef, "ReadXRefSubsection: Object count is negative");

    CheckedNumeric first((uint64_t)firstObject);
    CheckedNumeric count((uint64_t)objectCount);
    unsigned newSize;
    if (!(first + count).AssignIfValid(&newSize))
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::ValueOutOfRange, "ReadXRefSubsection: Object count has reached maximum allowed size");

    // An empty subsection must not enlarge the table up to its first object number
    if (objectCount == 0)
        return;

    m_entries.Enlarge(newSize);

    // consume all whitespaces
    char ch;
    while (device.Peek(ch) && PoDoFo::IsCharWhitespace(ch))
        (void)device.ReadChar();

    unsigned index = 0;
    char* buffer = m_buffer->data();
    while (index < objectCount)
    {
        device.Read(buffer, PDF_XREF_ENTRY_SIZE);

        char empty1;
        char empty2;
        buffer[PDF_XREF_ENTRY_SIZE] = '\0';

        unsigned objIndex = static_cast<unsigned>(firstObject + index);

        auto& entry = m_entries[objIndex];
        if (objIndex < m_entries.GetSize() && !entry.Parsed)
        {
            uint64_t variant = 0;
            uint32_t generation = 0;
            char chType = 0;

            // XRefEntry is defined in PDF spec section 7.5.4 Cross-Reference Table as
            // nnnnnnnnnn ggggg n eol
            // nnnnnnnnnn is 10-digit offset number with max value 9999999999 (bigger than 2**32 = 4GB)
            // ggggg is a 5-digit generation number with max value 99999 (smaller than 2**17)
            // eol is a 2-character end-of-line sequence
            int read = sscanf(buffer, "%10" SCNu64 " %5" SCNu32 " %c%c%c",
                &variant, &generation, &chType, &empty1, &empty2);

            if (!CheckXRefEntryType(chType))
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef, "Invalid used keyword, must be either 'n' or 'f'");

            PdfXRefEntryType type = XRefEntryTypeFromChar(chType);

            if (read != 5 || !CheckEOL(empty1, empty2))
            {
                // part of XrefEntry is missing, or i/o error
                PODOFO_RAISE_ERROR(PdfErrorCode::InvalidXRef);
            }

            switch (type)
            {
                case PdfXRefEntryType::Free:
                {
                    // The variant is the number of the next free object
                    entry.ObjectNumber = variant;
                    break;
                }
                case PdfXRefEntryType::InUse:
                {
                    // Support also files with whitespace offset before magic start
                    variant += (uint64_t)m_MagicOffset;
                    if (variant > PTRDIFF_MAX)
                    {
                        // max size is PTRDIFF_MAX, so throw error if llOffset too big
                        PODOFO_RAISE_ERROR(PdfErrorCode::ValueOutOfRange);
                    }

                    entry.Offset = variant;
                    break;
                }
                default:
                {
                    // This flow should have been already been caught earlier
                    PODOFO_ASSERT(false);
                }
            }

            entry.Generation = generation;
            entry.Type = type;
            entry.Parsed = true;
        }

        index++;
    }

    if (index != (unsigned)objectCount)
    {
        PoDoFo::LogMessage(PdfLogSeverity::Warning, "Count of readobject is {}. Expected {}", index, objectCount);
        PODOFO_RAISE_ERROR(PdfErrorCode::InvalidXRef);
    }
}

void PdfParser::ReadXRefStreamContents(InputStreamDevice& device, size_t offset, nullable<size_t>& prevOffset)
{
    prevOffset = nullptr;

    device.Seek(offset);
    auto xrefObjTrailer = new PdfXRefStreamParserObject(m_Objects->m_Document, device, m_entries, m_MagicOffset);
    try
    {
        xrefObjTrailer->ParseFull();
    }
    catch (PdfError& ex)
    {
        PODOFO_PUSH_FRAME_INFO(ex, "The trailer was found in the file, but contains errors");
        delete xrefObjTrailer;
        throw ex;
    }

    unique_ptr<PdfXRefStreamParserObject> xrefObjectTemp;
    if (m_Trailer == nullptr)
    {
        m_Trailer.reset(xrefObjTrailer);
    }
    else
    {
        xrefObjectTemp.reset(xrefObjTrailer);
        mergeTrailer(*xrefObjTrailer);
    }

    xrefObjTrailer->ReadXRefTable();

    // Check for a previous XRefStm or xref table and return it to the caller,
    // which follows the /Prev chain iteratively. A self-reference is reported
    // as no previous offset to avoid an immediate loop
    // NOTE: Fix the offset with the magic offset, as done for legacy trailers
    size_t previousOffset;
    if (xrefObjTrailer->TryGetPreviousOffset(previousOffset)
        && (previousOffset += m_MagicOffset) != offset)
    {
        prevOffset = previousOffset;
    }
}

void PdfParser::ReadObjectEntries(InputStreamDevice& device)
{
    if (m_Trailer == nullptr)
        PODOFO_RAISE_ERROR(PdfErrorCode::InvalidTrailer);

    // Check for encryption and make sure that the encryption object
    // is loaded before all other objects
    auto encryptObj = m_Trailer->GetDictionary().GetKey("Encrypt");
    if (encryptObj != nullptr && !encryptObj->IsNull())
    {
#ifdef PODOFO_VERBOSE_DEBUG
        PoDoFo::LogMessage(PdfLogSeverity::Debug, "The PDF file is encrypted");
#endif // PODOFO_VERBOSE_DEBUG

        shared_ptr<PdfEncrypt> encrypt;
        PdfReference encryptRef;
        if (encryptObj->TryGetReference(encryptRef))
        {
            unsigned i = encryptRef.ObjectNumber();
            if (i <= 0 || i >= m_entries.GetSize())
            {
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidEncryptionDict,
                    "Encryption dictionary references a nonexistent object {} {} R",
                    encryptObj->GetReference().ObjectNumber(), encryptObj->GetReference().GenerationNumber());
            }

            // The encryption dictionary is not encrypted
            unique_ptr<PdfParserObject> obj(new PdfParserObject(device, encryptRef, (ssize_t)m_entries[i].Offset));
            try
            {
                obj->ParseData();
                // NOTE: The encryption dictionary is unencrypted and it's parsed
                // as a regular object, so it can be preserved on writing
                m_encryptRef = encryptRef;
                encrypt = PdfEncrypt::CreateFromObject(*obj);
            }
            catch (PdfError& e)
            {
                PODOFO_PUSH_FRAME_INFO(e, "Error while loading object {} {} R",
                    obj->GetIndirectReference().ObjectNumber(),
                    obj->GetIndirectReference().GenerationNumber());
                throw;

            }
        }
        else if (encryptObj->IsDictionary())
        {
            encrypt = PdfEncrypt::CreateFromObject(*encryptObj);
        }
        else
        {
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidEncryptionDict,
                "The encryption entry in the trailer is neither an object nor a reference");
        }

        m_Encrypt.reset(new PdfEncryptSession(std::move(encrypt)));

        // Generate encryption keys
        m_Encrypt->GetEncrypt().Authenticate(m_Password, this->getDocumentId(), m_Encrypt->GetContext());
        if (m_Encrypt->GetContext().GetAuthResult() == PdfAuthResult::Failed)
        {
            // authentication failed so we need a password from the user.
            // The user can set the password using PdfParser::SetPassword
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidPassword, "A password is required to read this PDF file");
        }
    }

    ReadObjectsInternal(device);
    updateDocumentVersion();
}

void PdfParser::ReadObjectsInternal(InputStreamDevice& device)
{
    // Read objects
    map<uint32_t, vector<PdfObjectStreamParser::Entry>> compressedObjects;
    unique_ptr<PdfParserObject> obj;
    PdfDictionary* dict;
    PdfObject* typeObj;
    const PdfName* name;
    if (m_entries.GetSize() != 0)
    {
        // Check first entry in advance, as it won't be added
        // neither as an in use or a free object
        auto& entry = m_entries[0];
        if (entry.Parsed)
        {
            switch (entry.Type)
            {
                case PdfXRefEntryType::InUse:
                {
                    if (m_StrictParsing)
                    {
                        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef,
                            "Found object number 0 that is marked as in use. Shall be free");
                    }

                    PoDoFo::LogMessage(PdfLogSeverity::Warning,
                        "Found object number 0 that is marked as in use. Shall be free");
                    break;
                }
                case PdfXRefEntryType::Free:
                {
                    if (entry.Generation != MAX_XREF_GENERATION_NUM)
                    {
                        if (m_StrictParsing)
                        {
                            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef,
                                "Found object 0 with generation number != 65535");
                        }

                        PoDoFo::LogMessage(PdfLogSeverity::Warning,
                            "Found free object 0 with generation number!= 65535");
                    }

                    break;
                }
                case PdfXRefEntryType::Compressed:
                {
                    if (m_StrictParsing)
                    {
                        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef,
                            "Found object number 0 that is marked as compressed. Shall be free");
                    }

                    PoDoFo::LogMessage(PdfLogSeverity::Warning,
                        "Found object number 0 that is marked as compressed. Shall be free");
                    break;
                }
                default:
                {
                    PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEnumValue);
                }
            }
        }
    }

    // Iterate all entries from second one, as the first one is
    // checked already
    for (unsigned i = 1; i < m_entries.GetSize(); i++)
    {
        auto& entry = m_entries[i];
#ifdef PODOFO_VERBOSE_DEBUG
        cerr << "ReadObjectsInternal\t" << i << " "
             << (entry.Parsed ? "parsed" : "unparsed") << " "
             << entry.Offset << " "
             << entry.Generation << endl;
#endif
        if (entry.Parsed)
        {
            switch (entry.Type)
            {
                case PdfXRefEntryType::InUse:
                {
                    if (entry.Generation >= MAX_XREF_GENERATION_NUM)
                    {
                        if (m_StrictParsing)
                        {
                            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef,
                                "Found in use object {} with generation number >= 65535", i);
                        }

                        PoDoFo::LogMessage(PdfLogSeverity::Warning,
                            "Found in use object {} with generation number >= 65535", i);
                        break;
                    }

                    if (entry.Offset > 0)
                    {
                        PdfReference reference(i, (uint16_t)entry.Generation);
                        obj.reset(new PdfParserObject(m_Objects->m_Document, reference, device, (ssize_t)entry.Offset));
                        try
                        {
                            if (m_Encrypt != nullptr && i != m_encryptRef.ObjectNumber())
                            {
                                obj->SetEncrypt(m_Encrypt);
                                if (obj->TryGetDictionary(dict))
                                {
                                    typeObj = dict->GetKey("Type");
                                    if (typeObj != nullptr && typeObj->TryGetName(name) && *name == "XRef")
                                    {
                                        // NOTE: XRef is never encrypted
                                        obj.reset(new PdfParserObject(m_Objects->m_Document, reference, device, (ssize_t)entry.Offset));
                                    }
                                }
                            }

                            m_Objects->PushObject(std::move(obj));
                        }
                        catch (PdfError& e)
                        {
                            if (m_StrictParsing)
                            {
                                PODOFO_PUSH_FRAME_INFO(e, "Error while loading object {} {} R, Offset={}, Index={}",
                                    obj->GetIndirectReference().ObjectNumber(),
                                    obj->GetIndirectReference().GenerationNumber(),
                                    entry.Offset, i);
                                throw;
                            }

                            PoDoFo::LogMessage(PdfLogSeverity::Warning, "Error while loading object {} {} R, Offset={}, Index={}",
                                obj->GetIndirectReference().ObjectNumber(),
                                obj->GetIndirectReference().GenerationNumber(),
                                entry.Offset, i);
                            m_Objects->AddUnavailableObject(i);
                        }
                    }
                    else if (entry.Generation == 0)
                    {
                        PODOFO_ASSERT(entry.Offset == 0);
                        // There are broken PDFs which add objects with 'n' 
                        // and 0 offset and 0 generation number
                        // to the xref table instead of using free objects
                        // treating them as free objects
                        if (m_StrictParsing)
                        {
                            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef,
                                "Found object with 0 offset which should be a free entry instead of in use");
                        }
                        else
                        {
                            PoDoFo::LogMessage(PdfLogSeverity::Warning,
                                "Treating object {} 0 R as a unavailable object", i);
                            m_Objects->AddUnavailableObject(i);
                        }
                    }
                    break;
                }
                case PdfXRefEntryType::Free:
                {
                    if (entry.Generation > MAX_XREF_GENERATION_NUM)
                    {
                        if (m_StrictParsing)
                        {
                            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef,
                                "Found free object {} with generation number > 65535", i);
                        }

                        PoDoFo::LogMessage(PdfLogSeverity::Warning,
                            "Found free object {} with generation number > 65535", i);
                        m_Objects->AddUnavailableObject(i);
                        break;
                    }

                    if (entry.Generation == 0)
                    {
                        if (m_StrictParsing)
                        {
                            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidXRef,
                                "Skipped free object entry {} with generation number 0", i);
                        }

                        PoDoFo::LogMessage(PdfLogSeverity::Warning,
                            "Skipped free object entry {} with generation number 0", i);
                        m_Objects->AddUnavailableObject(i);
                        break;
                    }

                    // NOTE: We don't need entry.ObjectNumber, which is supposed to be
                    // the object number of the next free object
                    m_Objects->AddFreeObjectSafe(PdfReference(i, (uint16_t)entry.Generation));
                    break;
                }
                case PdfXRefEntryType::Compressed:
                {
                    if (entry.ObjectNumber > 0 && entry.ObjectNumber <= PdfCommon::GetMaxObjectCount())
                        compressedObjects[(uint32_t)entry.ObjectNumber].push_back({ i, entry.Index });

                    break;
                }
                default:
                {
                    PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEnumValue);
                }
            }
        }
        else // Unparsed
        {
            // The linked free list in the xref section is not always correct in pdf's
            // (especially Illustrator) but Acrobat still accepts them. I've seen XRefs
            // where some object-numbers are altogether missing and multiple XRefs where
            // the link list is broken.
            m_Objects->AddUnavailableObject(i);
        }
    }

    // all normal objects including object streams are available now,
    // we can create the compressed objects safely now. They are lazily
    // loaded, decoding the object stream contents only when accessed
    for (auto& pair : compressedObjects)
    {
        if (readCompressedObjectsFromStream(pair.first, pair.second))
            m_Objects->AddCompressedObjectStream(pair.first);
    }
}

void PdfParser::eagerlyLoadStreams()
{
    // Force loading of streams. We can't do this during the initial
    // run that populates m_Objects because a stream might have a /Length
    // key that references an object we haven't yet read. So we must do it here
    // in a second pass, or (if demand loading is enabled) defer it for later.
    for (auto objToLoad : *m_Objects)
    {
        // Compressed objects have no stream to load
        auto parserObj = dynamic_cast<PdfParserObject*>(objToLoad);
        if (parserObj == nullptr)
            continue;

        try
        {
            parserObj->ParseStream();
        }
        catch (PdfError& e)
        {
            PODOFO_PUSH_FRAME_INFO(e, "Unable to parse the stream for object {} {} R",
                parserObj->GetIndirectReference().ObjectNumber(),
                parserObj->GetIndirectReference().GenerationNumber());
            throw;
        }
    }
}

bool PdfParser::readCompressedObjectsFromStream(uint32_t objNo, const vector<PdfObjectStreamParser::Entry>& entries)
{
    // generation number of object streams is always 0
    auto streamObj = dynamic_cast<PdfParserObject*>(m_Objects->GetObject(PdfReference(objNo, 0)));
    if (streamObj == nullptr)
    {
        if (m_StrictParsing)
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidObject, "Loading of object {} 0 R failed!", objNo);

        PoDoFo::LogMessage(PdfLogSeverity::Error, "Loading of object {} 0 R failed!", objNo);
        return false;
    }

    PdfObjectStreamParser::Parse(*streamObj, *m_Objects, m_buffer, &entries);
    return true;
}

bool PdfParser::tryFindTokenBackward(InputStreamDevice& device, string_view token, size_t searchEnd)
{
    PODOFO_ASSERT(token.length() != 0);
    if (searchEnd == 0)
        return false;

    char ch;
    size_t cursor = token.length() - 1;
    bool atLastChar = true;
    size_t currPos = searchEnd;
    unsigned short buffSize = 0;
    while (true)
    {
        if (!tryGetCharBackward(device, ch, currPos, *m_buffer, buffSize))
            return false;

    CheckCurrentChar:
        if (token[cursor] == ch)
        {
            atLastChar = false;
            if (cursor == 0)
            {
                // Set the current position just after the token
                device.Seek((ssize_t)(currPos + buffSize + token.length()),
                    SeekDirection::Begin);

                return true;
            }

            cursor--;
        }
        else
        {
            if (atLastChar)
                continue;

            // Reset the cursor and avoid fetching another character
            cursor = token.length() - 1;
            atLastChar = true;
            goto CheckCurrentChar;
        }
    }
}

bool tryGetCharBackward(InputStreamDevice& device, char& ch,
    size_t& pos, charbuff& buff, unsigned short& buffSize)
{
    PODOFO_INVARIANT(buff.size() <= numeric_limits<unsigned short>::max());

    // Refill buffer if empty
    if (buffSize == 0)
    {
        if (pos == 0)
            return false;

        // Load up to buff.size() characters, but not before 0
        size_t searchSize = std::min(pos, buff.size());
        pos -= searchSize;
        device.Seek((ssize_t)pos, SeekDirection::Begin);
        device.Read(buff.data(), searchSize);
        buffSize = static_cast<unsigned short>(searchSize);
    }

    // Emit the next character (backward in stream order)
    ch = buff[--buffSize];
    return true;
}

const PdfString& PdfParser::getDocumentId()
{
    const PdfArray* idArr;
    if (!m_Trailer->GetDictionary().TryFindKeyAs("ID", idArr))
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidEncryptionDict, "No document ID found in trailer");

    return (*idArr)[0].GetString();
}

void PdfParser::updateDocumentVersion()
{
    if (m_Trailer->IsDictionary() && m_Trailer->GetDictionary().HasKey("Root"))
    {
        auto catalog = m_Trailer->GetDictionary().FindKey("Root");
        if (catalog != nullptr
            && catalog->IsDictionary()
            && catalog->GetDictionary().HasKey("Version"))
        {
            auto& versionObj = catalog->GetDictionary().MustGetKey("Version");
            if (versionObj.IsName())
            {
                auto version = PoDoFo::GetPdfVersion(versionObj.GetName().GetString());
                // ISO 32000-2:2020 7.7.2: "The version of the PDF specification to which
                // the document conforms (for example, 1.4) if later than the version
                // specified in the file's header"
                if (version != PdfVersion::Unknown && version > m_PdfVersion)
                {
                    PoDoFo::LogMessage(PdfLogSeverity::Information,
                        "Updating version from {} to {}",
                        PoDoFo::GetPdfVersionName(m_PdfVersion).GetString(),
                        PoDoFo::GetPdfVersionName(version).GetString());
                    m_PdfVersion = version;
                }
            }
            else if (m_StrictParsing)
            {
                // Version must be of type name, according to PDF Specification
                PODOFO_RAISE_ERROR(PdfErrorCode::InvalidName);
            }
        }
    }
}

void PdfParser::checkEOFMarker(InputStreamDevice& device)
{
    // Check for the existence of the EOF marker
    m_lastEOFOffsetHint = 0;
    const char* EOFToken = "%%EOF";
    constexpr size_t EOFTokenLen = 5;
    char buff[EOFTokenLen + 1];

    device.Seek(-static_cast<ssize_t>(EOFTokenLen), SeekDirection::End);
    if (m_StrictParsing)
    {
        // For strict mode EOF marker must be at the very end of the file
        device.Read(buff, EOFTokenLen);
        if (std::strncmp(buff, EOFToken, EOFTokenLen) != 0)
            PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEOFToken);
    }
    else
    {
        // Search for the Marker from the end of the file
        ssize_t currentPos = (ssize_t)device.GetPosition();

        bool found = false;
        while (true)
        {
            device.Read(buff, EOFTokenLen);
            if (std::strncmp(buff, EOFToken, EOFTokenLen) == 0)
            {
                found = true;
                break;
            }

            currentPos--;
            if (currentPos < 0)
                break;

            device.Seek(currentPos, SeekDirection::Begin);
        }

        // Try and deal with garbage by offsetting the buffer reads in PdfParser from now on
        if (!found)
            PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEOFToken);
    }

    m_lastEOFOffsetHint = device.GetPosition() - EOFTokenLen;
}

void PdfParser::clear()
{
    m_entries.Clear();
    m_Objects->Clear();
    m_tokenizer.Reset();
    init();
}

void PdfParser::SetStrictParsing(bool value)
{
    m_StrictParsing = value;
    PdfTokenizerParams params;
    if (value)
        params.Flags |= PdfTokenizerFlags::StrictParsing;
    m_tokenizer.SetParameters(params);
}

const PdfObject& PdfParser::GetTrailer() const
{
    if (m_Trailer == nullptr)
        PODOFO_RAISE_ERROR(PdfErrorCode::InvalidHandle);

    return *m_Trailer;
}

PdfEntryPoints PdfParser::TakeEntryPoints()
{
    if (m_Trailer == nullptr || m_Catalog == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "The document was not sucessfully parsed");

    PdfEntryPoints ret{ unique_ptr<PdfObject>(new PdfObject(std::move(*m_Trailer))), *m_Catalog };
    m_Trailer = nullptr;
    m_Catalog = nullptr;
    return ret;
}

void PdfParser::resolveCatalog()
{
    auto catalog = m_Trailer->GetDictionary().FindKey("Root");
    if (catalog == nullptr || !catalog->IsDictionary())
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::ObjectNotFound, "Catalog object not found");

    if (!catalog->GetDictionary().HasKey("Pages"))
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidTrailer, "The catalog does not contain the /Pages key");

    m_Catalog = catalog;
}

bool PdfParser::TryGetPreviousRevisionOffset(InputStreamDevice& input, size_t currOffset, size_t& eofOffset)
{
    eofOffset = numeric_limits<size_t>::max();

    // NOTE: We partially parse the document, just reading
    // the xref entries of the current revision, and not
    // following previous incremental updates
    PdfIndirectObjectList objects;
    PdfParser parser(objects);
    parser.ReadDocumentStructure(input, (ssize_t)currOffset, true);
    if (parser.GetIncrementalUpdatesCount() == 0)
        return false;

    // We Iterate parsed entries and find the one with
    // the lower offset, which will be deemed the EOF
    // offset of the previous revision
    auto& entries = parser.m_entries;
    bool foundValidEntry = false;
    for (unsigned i = 0; i < entries.GetSize(); i++)
    {
        auto& entry = entries[i];
        if (entry.Parsed && entry.Type == PdfXRefEntryType::InUse
            && entry.Offset < eofOffset)
        {
            eofOffset = (size_t)entry.Offset;
            foundValidEntry = true;
        }
    }

    return foundValidEntry;
}

// Read magic word keeping cursor
bool readMagicWord(char ch, unsigned& cursoridx)
{
    switch (cursoridx)
    {
        case 0:
            if (ch == '%')
                goto Advance;
            break;
        case 1:
            if (ch == 'P')
                goto Advance;
            break;
        case 2:
            if (ch == 'D')
                goto Advance;
            break;
        case 3:
            if (ch == 'F')
                goto Advance;
            break;
        case 4:
            if (ch == '-')
                return true;
            break;
        default:
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InternalLogic, "Unexpected flow");
    }

    // Reset cursor
    cursoridx = 0;
    return false;

Advance:
    // Advance cursor
    cursoridx++;
    return false;
}

bool isObjectStream(const PdfObject& obj)
{
    auto& dict = obj.GetDictionary();
    const PdfName* name;
    if (!dict.TryFindKeyAs("Type", name) || *name != "ObjStm")
        return false;

    int64_t num;
    if (!dict.TryFindKeyAs("N", num) || num < 0)
        return false;

    if (!dict.TryFindKeyAs("First", num) || num < 0)
        return false;

    return true;
}
