// SPDX-FileCopyrightText: 2021 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#include <podofo/private/PdfDeclarationsPrivate.h>
#include "PdfFontMetricsObject.h"

#include <podofo/private/PdfEncodingPrivate.h>
#include <podofo/private/FreetypePrivate.h>

#include "PdfFont.h"
#include "PdfIdentityEncoding.h"
#include "PdfEncodingMapFactory.h"
#include "PdfDifferenceEncoding.h"

using namespace std;
using namespace PoDoFo;

namespace PoDoFo
{
    /// A built-in encoding for a /Type1 font program
    class PdfFontBuiltinType1Encoding final : public PdfEncodingMapSimple
    {
    public:
        PdfFontBuiltinType1Encoding(PdfCharCodeMap&& map)
            : PdfEncodingMapSimple(map.GetLimits()), m_charMap(std::move(map)) { }

    protected:
        bool tryGetCharCodeSpan(const unicodeview& codePoints, PdfCharCode& codeUnit) const override
        {
            return m_charMap.TryGetCharCode(codePoints, codeUnit);
        }

        bool tryGetCharCode(char32_t codePoint, PdfCharCode& codeUnit) const override
        {
            return m_charMap.TryGetCharCode(codePoint, codeUnit);
        }

        bool tryGetCodePoints(const PdfCharCode& code, const unsigned* cidId, CodePointSpan& codePoints) const override
        {
            (void)cidId;
            return m_charMap.TryGetCodePoints(code, codePoints);
        }

        void AppendToUnicodeEntries(OutputStream& stream, const PdfFont& font, charbuff& temp) const override
        {
            PoDoFo::AppendToUnicodeEntriesTo(stream, m_charMap, font.GetCharCodeSubset().get(), temp);
        }

        void AppendCIDMappingEntries(OutputStream& stream, const PdfFont& font, charbuff& temp) const override
        {
            (void)font;
            PoDoFo::AppendCIDMappingEntriesTo(stream, m_charMap, temp);
        }

    protected:
        PdfCharCodeMap m_charMap;
    };
}

PdfEncodingMapConstPtr PdfFontMetrics::getFontType1BuiltInEncoding(FT_Face face) const
{
    // 9.6.5 Character encoding
    // "In PDF, a font is classified as either nonsymbolic or symbolic according to whether all of its characters
    // are members of the standard Latin character set; see D.2, "Latin character set and encodings". This
    // shall be indicated by flags in the font descriptor; see 9.8.2, "Font descriptor flags". Symbolic fonts
    // contain other character sets, to which the encodings mentioned previously ordinarily do not apply.
    // Such font programs have built - in encodings that are usually unique to each font"

    // "...the font program's built-in encoding, as described in 9.6.5, "Character
    // encoding" and further elaborated in the subclauses on specific font types.
    // Otherwise, for a nonsymbolic font, it shall be StandardEncoding, and for a
    // symbolic font, it shall be the font's built-in encoding"

    // Annex D Character sets and encodings
    // "Standard Latin-text encoding. This is the built-in encoding defined in Type 1
    // Latin - text font programs"

    if ((GetFlags() & PdfFontDescriptorFlags::NonSymbolic) != PdfFontDescriptorFlags::None)
        return PdfEncodingMapFactory::GetStandardEncodingInstancePtr();

    // NOTE: FreeType exposes the built-in encoding of Type1 and CFF
    // font programs as the only charmap of the Adobe platform
    FT_CharMap builtinCharmap = nullptr;
    for (FT_Int i = 0; i < face->num_charmaps; i++)
    {
        if (face->charmaps[i]->platform_id == TT_PLATFORM_ADOBE)
        {
            builtinCharmap = face->charmaps[i];
            break;
        }
    }

    if (builtinCharmap == nullptr)
        return nullptr;

    // Collect the GIDs first, then restore the previously selected
    // charmap, as other lookups on the face expect the Unicode one
    FT_CharMap prevCharmap = face->charmap;
    if (FT_Set_Charmap(face, builtinCharmap) != 0)
        return nullptr;

    array<FT_UInt, 256> gids;
    for (unsigned code = 0; code < gids.size(); code++)
        gids[code] = FT_Get_Char_Index(face, code);

    if (prevCharmap != nullptr)
        (void)FT_Set_Charmap(face, prevCharmap);

    PdfCharCodeMap codeMap;
    CodePointSpan codePoints;
    char glyphName[64];
    auto& standardEncoding = PdfEncodingMapFactory::GetStandardEncodingInstance();
    for (unsigned code = 0; code < gids.size(); code++)
    {
        if (gids[code] == 0)
        {
            // The code is not in the built-in encoding: this is
            // unspecified, but Adobe Acrobat searches the text using StandardEncoding
            if (standardEncoding.TryGetCodePoints(PdfCharCode(code, 1), codePoints))
                codeMap.PushMapping(PdfCharCode(code, 1), codePoints);

            continue;
        }

        // 9.6.5.2 Encodings for Type 1 fonts "A Type 1 font program's glyph descriptions
        // are keyed by glyph names, not by character codes".
        if (FT_Get_Glyph_Name(face, gids[code], glyphName, (FT_UInt)std::size(glyphName)) != 0)
            continue;

        // NOTE: The search is bounded, even if FT_Get_Glyph_Name() always zero-terminates the name
        string_view name(glyphName, std::find(std::begin(glyphName), std::end(glyphName), '\0') - std::begin(glyphName));

        // NOTE: Glyph names with no Unicode value, e.g. "g12", are left unmapped
        if (PdfDifferenceEncoding::TryGetCodePointsFromCharName(name, codePoints))
            codeMap.PushMapping(PdfCharCode(code, 1), codePoints);
    }

    return PdfEncodingMapConstPtr(new PdfFontBuiltinType1Encoding(std::move(codeMap)));
}
