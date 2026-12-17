// SPDX-FileCopyrightText: 2006 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2020 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#include <podofo/private/PdfDeclarationsPrivate.h>
#include "PdfString.h"

#include <utf8cpp/utf8.h>

#include <podofo/private/PdfEncodingPrivate.h>

#include "PdfPredefinedEncoding.h"
#include "PdfEncodingFactory.h"
#include "PdfTokenizer.h"
#include <podofo/auxiliary/OutputDevice.h>

using namespace std;
using namespace PoDoFo;

namespace
{
    enum class StringEncoding : uint8_t
    {
        utf8,
        utf16be,
        utf16le,
        PdfDocEncoding
    };
}

static StringEncoding getEncoding(const string_view& view);
static PdfStringCharset getCharSet(const string_view& view);
static void decodeRawTo(const string_view& raw, StringEncoding encoding, string& utf8);
static bool tryDecodeRawInPlace(charbuff& raw, StringEncoding encoding);
static bool areRawEqual(const string_view& lhs, const string_view& rhs);
static bool isRawEqualToDecoded(const string_view& raw, const string_view& decoded);

PdfString::PdfString()
    : PdfDataMember(PdfDataType::String), m_dataAllocated(false), m_isHex(false), m_Utf8View("")
{
}

PdfString::PdfString(charbuff&& buff, bool isHex)
    : PdfDataMember(PdfDataType::String), m_dataAllocated(true), m_isHex(isHex), m_data(new StringData(std::move(buff), false))
{
}

PdfString::~PdfString()
{
    // Manually call destructor for union
    if (m_dataAllocated)
        m_data.~shared_ptr();
}

PdfString::PdfString(const string& str)
    : PdfDataMember(PdfDataType::String), m_isHex(false)
{
    // Avoid copying an empty string
    if (str.empty())
    {
        new(&m_Utf8View)string_view("");
        m_dataAllocated = false;
    }
    else
    {
        new(&m_data)shared_ptr<StringData>(new StringData((charbuff)str, true));
        m_dataAllocated = true;
    }
}

PdfString::PdfString(const string_view& view)
    : PdfDataMember(PdfDataType::String), m_isHex(false)
{
    if (view.data() == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "String is null");

    // Avoid copying an empty string
    if (view.empty())
    {
        new(&m_Utf8View)string_view("");
        m_dataAllocated = false;
    }
    else
    {
        new(&m_data)shared_ptr<StringData>(new StringData((charbuff)view, true));
        m_dataAllocated = true;
    }
}

PdfString::PdfString(string&& str)
    : PdfDataMember(PdfDataType::String), m_dataAllocated(true), m_isHex(false), m_data(new StringData(charbuff(std::move(str)), true))
{
}

PdfString::PdfString(const PdfString& rhs)
    : PdfDataMember(PdfDataType::String), m_isHex(rhs.m_isHex)
{
    if (rhs.m_dataAllocated)
    {
        new(&m_data)shared_ptr<StringData>(rhs.m_data);
        m_dataAllocated = true;
    }
    else
    {
        new(&m_Utf8View)string_view(rhs.m_Utf8View);
        m_dataAllocated = false;
    }
}

PdfString::PdfString(PdfString&& rhs) noexcept
    : PdfDataMember(PdfDataType::String)
{
    moveFrom(std::move(rhs));
}

PdfString& PdfString::operator=(const PdfString& rhs)
{
    if (&rhs == this)
        return *this;

    this->~PdfString();
    if (rhs.m_dataAllocated)
    {
        new(&m_data)shared_ptr<StringData>(rhs.m_data);
        m_dataAllocated = true;
    }
    else
    {
        new(&m_Utf8View)string_view(rhs.m_Utf8View);
        m_dataAllocated = false;
    }

    m_isHex = rhs.m_isHex;
    return *this;
}

PdfString& PdfString::operator=(PdfString&& rhs) noexcept
{
    if (&rhs == this)
        return *this;

    this->~PdfString();
    moveFrom(std::move(rhs));
    return *this;
}

PdfString PdfString::FromRaw(const bufferview& view, bool isHex)
{
    return PdfString((charbuff)view, isHex);
}

PdfString PdfString::FromHexData(const string_view& hexView, const PdfStatefulEncrypt* encrypt)
{
    size_t len = hexView.size();
    charbuff buffer;
    buffer.reserve(len % 2 ? (len + 1) >> 1 : len >> 1);

    unsigned char val;
    char decodedChar = 0;
    bool readingLow = false;
    for (size_t i = 0; i < len; i++)
    {
        char ch = hexView[i];
        if (PoDoFo::IsCharWhitespace(ch))
            continue;

        (void)utls::TryGetHexValue(ch, val);
        if (readingLow)
        {
            decodedChar = (char)((decodedChar << 4) | val);
            readingLow = false;
            buffer.push_back(decodedChar);
        }
        else
        {
            decodedChar = (char)(val & 0x0F);
            readingLow = true;
        }
    }

    if (readingLow)
    {
        // ISO 32000-2:2020 7.3.4.3 Hexadecimal strings "if there is an
        // odd number of digits - the final digit shall be assumed to be 0"
        buffer.push_back((char)(decodedChar << 4));
    }

    if (encrypt != nullptr)
    {
        charbuff decrypted;
        encrypt->DecryptTo(decrypted, buffer);
        return PdfString(std::move(decrypted), true);
    }
    else
    {
        buffer.shrink_to_fit();
        return PdfString(std::move(buffer), true);
    }
}

void PdfString::Write(OutputStream& device, PdfWriteFlags writeFlags,
    const PdfStatefulEncrypt* encrypt, charbuff& buffer) const
{
    (void)buffer; // TODO: Just use the supplied buffer instead of the many ones below

    // Strings in PDF documents may contain \0 especially if they are encrypted
    // this case has to be handled!

    string_view view;
    bool stringEvalued;
    if (m_dataAllocated)
    {
        view = m_data->Chars;
        stringEvalued = m_data->StringEvaluated;
    }
    else
    {
        view = m_Utf8View;
        stringEvalued = true;
    }

    u16string string16;
    string pdfDocEncoded;
    if (stringEvalued)
    {
        auto charset = getCharSet(view);
        switch (charset)
        {
            case PdfStringCharset::Ascii:
            {
                // Ascii charset can be serialized without further processing
                break;
            }
            case PdfStringCharset::PdfDocEncoding:
            {
                (void)PoDoFo::TryConvertUTF8ToPdfDocEncoding(view, pdfDocEncoded);
                // NOTE: Text starting like a BOM, eg. "þÿ", would be read back as UTF-16 or UTF-8
                if (getEncoding(pdfDocEncoded) == StringEncoding::PdfDocEncoding)
                {
                    view = string_view(pdfDocEncoded);
                    break;
                }
                [[fallthrough]];
            }
            case PdfStringCharset::Unicode:
            {
                // Prepend utf-16 BE BOM
                string16.push_back((char16_t)(0xFEFF));
                utf8::utf8to16(view.data(), view.data() + view.size(), std::back_inserter(string16));
#ifdef PODOFO_IS_LITTLE_ENDIAN
                // Ensure the output will be BE
                utls::ByteSwap(string16);
#endif
                view = string_view((const char*)string16.data(), string16.size() * sizeof(char16_t));
                break;
            }
            default:
                PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEnumValue);
        }
    }

    // NOTE: We do not encrypt empty strings (it's access violation)
    charbuff tempBuffer;
    if (encrypt != nullptr && view.size() > 0)
    {
        charbuff encrypted;
        encrypt->EncryptTo(encrypted, view);
        encrypted.swap(tempBuffer);
        view = string_view(tempBuffer.data(), tempBuffer.size());
    }

    utls::SerializeEncodedString(device, view, m_isHex,
        (writeFlags & PdfWriteFlags::SkipDelimiters) != PdfWriteFlags::None);
}

PdfStringCharset PdfString::GetCharset() const
{
    if (m_dataAllocated)
    {
        ensureCharsEvaluated();
        return getCharSet(m_data->Chars);
    }
    else
    {
        return getCharSet(m_Utf8View);
    }
}

string_view PdfString::GetString() const
{
    if (m_dataAllocated)
    {
        ensureCharsEvaluated();
        return m_data->Chars;
    }
    else
    {
        return m_Utf8View;
    }
}

bool PdfString::IsEmpty() const
{
    if (m_dataAllocated)
        return m_data->Chars.empty();
    else
        return m_Utf8View.empty();
}

bool PdfString::IsStringEvaluated() const
{
    if (m_dataAllocated)
        return m_data->StringEvaluated;
    else
        return true;
}

bool PdfString::operator==(const PdfString& rhs) const
{
    if (m_dataAllocated && rhs.m_dataAllocated && m_data == rhs.m_data)
        return true;

    // NOTE: Raw strings are not evaluated, as it would prevent
    // accessing their raw data and change their serialization
    if (IsStringEvaluated())
    {
        if (rhs.IsStringEvaluated())
            return GetString() == rhs.GetString();
        else
            return isRawEqualToDecoded(rhs.m_data->Chars, GetString());
    }
    else
    {
        if (rhs.IsStringEvaluated())
            return isRawEqualToDecoded(m_data->Chars, rhs.GetString());
        else
            return areRawEqual(m_data->Chars, rhs.m_data->Chars);
    }
}

bool PdfString::operator==(const char* str) const
{
    return operator==(string_view(str, std::strlen(str)));
}

bool PdfString::operator==(const string& str) const
{
    return operator==((string_view)str);
}

bool PdfString::operator==(const string_view& view) const
{
    if (m_dataAllocated)
    {
        ensureCharsEvaluated();
        return m_data->Chars == view;
    }
    else
    {
        return m_Utf8View == view;
    }
}

bool PdfString::operator!=(const PdfString& rhs) const
{
    return !operator==(rhs);
}

bool PdfString::operator!=(const char* str) const
{
    return operator!=(string_view(str, std::strlen(str)));
}

bool PdfString::operator!=(const string& str) const
{
    return operator!=((string_view)str);
}

bool PdfString::operator!=(const string_view& view) const
{
    if (m_dataAllocated)
    {
        ensureCharsEvaluated();
        return m_data->Chars != view;
    }
    else
    {
        return m_Utf8View != view;
    }
}

PdfString::operator string_view() const
{
    if (m_dataAllocated)
    {
        ensureCharsEvaluated();
        return m_data->Chars;
    }
    else
    {
        return m_Utf8View;
    }
}

void PdfString::initFromUtf8String(const char* str, size_t length, bool literal)
{
    if (str == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "String is null");

    if (literal)
    {
        new(&m_Utf8View)string_view(str, length);
        m_dataAllocated = false;
    }
    else
    {
        if (length == 0)
        {
            // Avoid copying an empty string
            new(&m_Utf8View)string_view("");
            m_dataAllocated = false;
        }
        else
        {
            new(&m_data)shared_ptr<StringData>(new StringData(charbuff(str, length), true));
            m_dataAllocated = true;
        }
    }
}

void PdfString::ensureCharsEvaluated() const
{
    PODOFO_INVARIANT(m_dataAllocated);
    if (m_data->StringEvaluated)
        return;

    auto encoding = getEncoding(m_data->Chars);
    if (!tryDecodeRawInPlace(m_data->Chars, encoding))
    {
        string utf8;
        decodeRawTo(m_data->Chars, encoding, utf8);
        utf8.swap(m_data->Chars);
    }

    m_data->StringEvaluated = true;
}

void decodeRawTo(const string_view& raw, StringEncoding encoding, string& utf8)
{
    switch (encoding)
    {
        case StringEncoding::utf16be:
        {
            // Skip the BOM
            utls::ReadUtf16BEString(raw.substr(2), utf8);
            break;
        }
        case StringEncoding::utf16le:
        {
            // Skip the BOM
            utls::ReadUtf16LEString(raw.substr(2), utf8);
            break;
        }
        case StringEncoding::utf8:
        {
            // Skip the BOM and replace the invalid sequences, if any,
            // as the decoded string must be valid UTF-8
            auto view = raw.substr(3);
            if (utf8::is_valid(view.begin(), view.end()))
                utf8.assign(view);
            else
                utf8::replace_invalid(view.begin(), view.end(), std::back_inserter(utf8));
            break;
        }
        case StringEncoding::PdfDocEncoding:
        {
            bool isAsciiEqual;
            PoDoFo::ConvertPdfDocEncodingToUTF8(raw, utf8, isAsciiEqual);
            break;
        }
        default:
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InternalLogic, "Unsupported");
    }
}

void PdfString::moveFrom(PdfString&& rhs)
{
    if (rhs.m_dataAllocated)
        new(&m_data)shared_ptr<StringData>(std::move(rhs.m_data));
    else
        new(&m_Utf8View)string_view(rhs.m_Utf8View);

    m_dataAllocated = rhs.m_dataAllocated;
    m_isHex = rhs.m_isHex;

    new(&rhs.m_Utf8View)string_view("");
    rhs.m_dataAllocated = false;
    rhs.m_isHex = false;
}

string_view PdfString::GetRawData() const
{
    if (!m_dataAllocated || m_data->StringEvaluated)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "The raw data buffer has been evaluated to a string");

    return m_data->Chars;
}

StringEncoding getEncoding(const string_view& view)
{
    constexpr char utf16beMarker[2] = { static_cast<char>(0xFE), static_cast<char>(0xFF) };
    if (view.size() >= sizeof(utf16beMarker) && memcmp(view.data(), utf16beMarker, sizeof(utf16beMarker)) == 0)
        return StringEncoding::utf16be;

    // NOTE: Little endian should not be officially supported
    constexpr char utf16leMarker[2] = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
    if (view.size() >= sizeof(utf16leMarker) && memcmp(view.data(), utf16leMarker, sizeof(utf16leMarker)) == 0)
        return StringEncoding::utf16le;

    constexpr char utf8Marker[3] = { static_cast<char>(0xEF), static_cast<char>(0xBB), static_cast<char>(0xBF) };
    if (view.size() >= sizeof(utf8Marker) && memcmp(view.data(), utf8Marker, sizeof(utf8Marker)) == 0)
        return StringEncoding::utf8;

    return StringEncoding::PdfDocEncoding;
}

PdfStringCharset getCharSet(const string_view& view)
{
    bool isAsciiEqual;
    if (PoDoFo::CheckValidUTF8ToPdfDocEcondingChars(view, isAsciiEqual))
        return isAsciiEqual ? PdfStringCharset::Ascii : PdfStringCharset::PdfDocEncoding;
    else
        return PdfStringCharset::Unicode;
}

// Decode without allocating when the raw chars, apart from
// a UTF-8 BOM, are already the decoded text
bool tryDecodeRawInPlace(charbuff& raw, StringEncoding encoding)
{
    switch (encoding)
    {
        case StringEncoding::utf8:
        {
            auto view = string_view(raw).substr(3);
            if (!utf8::is_valid(view.begin(), view.end()))
                return false;

            raw.erase(0, 3);
            return true;
        }
        case StringEncoding::PdfDocEncoding:
            return PoDoFo::IsPdfDocEncodingCoincidentToUTF8(raw);
        default:
            return false;
    }
}

// Raw strings with the same encoding are compared byte by byte, which
// also keeps binary data exact, otherwise the decoded text is compared
bool areRawEqual(const string_view& lhs, const string_view& rhs)
{
    auto lhsEncoding = getEncoding(lhs);
    auto rhsEncoding = getEncoding(rhs);
    if (lhsEncoding == rhsEncoding)
        return lhs == rhs;

    string lhsUtf8;
    string rhsUtf8;
    decodeRawTo(lhs, lhsEncoding, lhsUtf8);
    decodeRawTo(rhs, rhsEncoding, rhsUtf8);
    return lhsUtf8 == rhsUtf8;
}

bool isRawEqualToDecoded(const string_view& raw, const string_view& decoded)
{
    auto encoding = getEncoding(raw);
    if (encoding == StringEncoding::PdfDocEncoding)
        return PoDoFo::IsPdfDocEncodingEqualToString(raw, decoded);

    string utf8;
    decodeRawTo(raw, encoding, utf8);
    return utf8 == decoded;
}

// Empty string constructor
PdfString::StringData::StringData(charbuff&& buff, bool stringEvaluated)
    : Chars(std::move(buff)), StringEvaluated(stringEvaluated) { }
