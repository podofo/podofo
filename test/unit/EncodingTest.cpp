// SPDX-FileCopyrightText: 2008 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2021 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: MIT-0

#include <PdfTest.h>

#include <ostream>
#include <iostream>
#include <thread>
#include <atomic>

using namespace std;
using namespace PoDoFo;

static void outofRangeHelper(PdfEncoding& encoding);
static u32string getCodePointsFromCharName(const string_view& name);

namespace PoDoFo
{
    class PdfEncodingTest
    {
    public:
        static void TestToUnicodeParse();
        static void TestDifferencesObject();
        static void TestIdentityEncodingFourByteLimits();
    };
}

METHOD_AS_TEST_CASE(PdfEncodingTest::TestToUnicodeParse, "TestToUnicodeParse")
METHOD_AS_TEST_CASE(PdfEncodingTest::TestDifferencesObject, "TestDifferencesObject")
METHOD_AS_TEST_CASE(PdfEncodingTest::TestIdentityEncodingFourByteLimits, "TestIdentityEncodingFourByteLimits")

TEST_CASE("TestDifferences")
{
    PdfDifferenceMap difference;

    // Newly created encoding should be empty
    REQUIRE(difference.GetCount() == 0);

    // Adding 0 should work
    difference.AddDifference(0, u'A');
    REQUIRE(difference.GetCount() == 1);

    // Adding 255 should work
    difference.AddDifference(255, u'B');
    REQUIRE(difference.GetCount() == 2);

    // Convert to array
    PdfArray data;
    PdfArray expected;
    expected.Add(static_cast<int64_t>(0));
    expected.Add(PdfName("A"));
    expected.Add(static_cast<int64_t>(255));
    expected.Add(PdfName("B"));

    difference.ToArray(data);

    REQUIRE(expected.GetSize() == data.GetSize());
    for (unsigned int i = 0; i < data.GetSize(); i++)
        REQUIRE(expected[i] == data[i]);


    // Test replace
    expected.Clear();
    expected.Add(static_cast<int64_t>(0));
    expected.Add(PdfName("A"));
    expected.Add(static_cast<int64_t>(255));
    expected.Add(PdfName("X"));

    difference.AddDifference(255, u'X');

    difference.ToArray(data);

    REQUIRE(expected.GetSize() == data.GetSize());
    for (unsigned int i = 0; i < data.GetSize(); i++)
        REQUIRE(expected[i] == data[i]);


    // Test more complicated array
    expected.Clear();
    expected.Add(static_cast<int64_t>(0));
    expected.Add(PdfName("A"));
    expected.Add(PdfName("B"));
    expected.Add(PdfName("C"));
    expected.Add(static_cast<int64_t>(4));
    expected.Add(PdfName("D"));
    expected.Add(PdfName("E"));
    expected.Add(static_cast<int64_t>(9));
    expected.Add(PdfName("F"));
    expected.Add(static_cast<int64_t>(255));
    expected.Add(PdfName("X"));

    difference.AddDifference(1, u'B');
    difference.AddDifference(2, u'C');
    difference.AddDifference(4, u'D');
    difference.AddDifference(5, u'E');
    difference.AddDifference(9, u'F');

    difference.ToArray(data);

    REQUIRE(expected.GetSize() == data.GetSize());
    for (unsigned int i = 0; i < data.GetSize(); i++)
        REQUIRE(expected[i] == data[i]);

    // Test if contains works correctly
    const PdfName* name;
    CodePointSpan codepoints;
    REQUIRE(difference.TryGetMappedName(0, name, codepoints));
    REQUIRE(*name == "A");
    REQUIRE(static_cast<int>(*codepoints) == 0x41);

    REQUIRE(difference.TryGetMappedName(9, name, codepoints));
    REQUIRE(*name == "F");
    REQUIRE(static_cast<int>(*codepoints) == 0x46);

    REQUIRE(difference.TryGetMappedName(255, name, codepoints));
    REQUIRE(*name  == "X");
    REQUIRE(static_cast<int>(*codepoints) == 0x58);

    REQUIRE(!difference.TryGetMappedName(100, name, codepoints));
}

void PdfEncodingTest::TestDifferencesObject()
{
    PdfDifferenceMap differences;
    differences.AddDifference(1, 'B');
    differences.AddDifference(2, 'C');
    differences.AddDifference(4, 'D');
    differences.AddDifference(5, 'E');
    differences.AddDifference(9, 'F');

    PdfDifferenceEncoding encoding(PdfEncodingMapFactory::GetMacRomanEncodingInstancePtr(), std::move(differences));

    // Check for encoding key
    PdfMemDocument doc;
    PdfName name;
    PdfObject* encodingObj;
    REQUIRE(encoding.TryGetExportObject(doc.GetObjects(), name, encodingObj));
    REQUIRE(encodingObj != nullptr);

    // Test BaseEncoding
    PdfObject* baseObj = encodingObj->GetDictionary().GetKey("BaseEncoding");
    REQUIRE(baseObj->GetName() == "MacRomanEncoding");

    // Test differences
    PdfObject* diff = encodingObj->GetDictionary().GetKey("Differences");
    PdfArray expected;

    expected.Add(static_cast<int64_t>(1));
    expected.Add(PdfName("B"));
    expected.Add(PdfName("C"));
    expected.Add(static_cast<int64_t>(4));
    expected.Add(PdfName("D"));
    expected.Add(PdfName("E"));
    expected.Add(static_cast<int64_t>(9));
    expected.Add(PdfName("F"));

    const PdfArray& data = diff->GetArray();
    REQUIRE(expected.GetSize() == data.GetSize());
    for (unsigned int i = 0; i < data.GetSize(); i++)
        REQUIRE(expected[i] == data[i]);
}

TEST_CASE("TestDifferencesEncoding")
{
    // Create a differences encoding where A and B are exchanged
    PdfDifferenceMap differences;
    differences.AddDifference((unsigned char)'A', 'B');
    differences.AddDifference((unsigned char)'B', 'A');
    differences.AddDifference((unsigned char)'C', 'D');

    PdfMemDocument doc;

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(std::make_shared<PdfDifferenceEncoding>(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr(), std::move(differences)));
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica, params);

    charbuff encoded;
    INFO("'C' in \"BAABC\" is already reserved for mapping in 'D'");
    REQUIRE(!font.GetEncoding().TryConvertToEncoded("BAABC", encoded));
    encoded = font.GetEncoding().ConvertToEncoded("BAABI");
    REQUIRE(encoded == "ABBAI");
    auto unicode = params.Encoding.ConvertToUtf8(PdfString::FromRaw(encoded));
    REQUIRE(unicode == "BAABI");
}

TEST_CASE("TestCharNameSuffix")
{
    REQUIRE(getCodePointsFromCharName("a.sc") == U"a");
    REQUIRE(getCodePointsFromCharName("one.oldstyle") == U"1");
    REQUIRE(getCodePointsFromCharName("f_i.liga") == U"fi");
    REQUIRE(getCodePointsFromCharName(".A").empty());
    REQUIRE(getCodePointsFromCharName(".notdef").empty());

    // The mapped name must stay the one of the font, as it selects the glyph
    PdfArray diffArr;
    diffArr.Add(static_cast<int64_t>(97));
    diffArr.Add(PdfName("a.sc"));
    PdfDictionary dict;
    dict.AddKey("Differences"_n, diffArr);
    auto encoding = PdfDifferenceEncoding::CreateFromObject(PdfObject(dict),
        *PdfFontMetricsStandard14::Create(PdfStandard14FontType::Helvetica));
    const PdfName* name = nullptr;
    CodePointSpan codePoints;
    REQUIRE(encoding->GetDifferences().TryGetMappedName(97, name, codePoints));
    REQUIRE(*name == "a.sc");
    REQUIRE(u32string(codePoints.data(), codePoints.size()) == U"a");
}

TEST_CASE("TestCharNameSuffixReverseMap")
{
    PdfArray diffArr;
    diffArr.Add(static_cast<int64_t>(97));
    diffArr.Add(PdfName("a"));
    diffArr.Add(static_cast<int64_t>(200));
    diffArr.Add(PdfName("a.sc"));
    diffArr.Add(PdfName("Amacron.sc"));
    PdfDictionary dict;
    dict.AddKey("Differences"_n, diffArr);
    auto encoding = PdfDifferenceEncoding::CreateFromObject(PdfObject(dict),
        *PdfFontMetricsStandard14::Create(PdfStandard14FontType::Helvetica));

    // The plain glyph is preferred over the variant with a higher code
    PdfCharCode code;
    REQUIRE(encoding->TryGetCharCode(U'a', code));
    REQUIRE(code.Code == 97);

    // The variant is used when there's no plain glyph
    REQUIRE(encoding->TryGetCharCode(U'\u0100', code));
    REQUIRE(code.Code == 201);
}

TEST_CASE("TestCharNameUnicodeValues")
{
    REQUIRE(getCodePointsFromCharName("uni0041") == U"A");
    REQUIRE(getCodePointsFromCharName("uni00410042") == U"AB");
    REQUIRE(getCodePointsFromCharName("u1F600") == U"\U0001F600");
    REQUIRE(getCodePointsFromCharName("u10FFFF") == U"\U0010FFFF");

    // Digit count not a multiple of 4
    REQUIRE(getCodePointsFromCharName("uni123").empty());
    // Not uppercase hexadecimal digits
    REQUIRE(getCodePointsFromCharName("uniform").empty());
    REQUIRE(getCodePointsFromCharName("uni12G4").empty());
    REQUIRE(getCodePointsFromCharName("uni004a").empty());
    REQUIRE(getCodePointsFromCharName("u004a").empty());
    // Surrogates and values above U+10FFFF
    REQUIRE(getCodePointsFromCharName("uniD800").empty());
    REQUIRE(getCodePointsFromCharName("uD800").empty());
    REQUIRE(getCodePointsFromCharName("u110000").empty());
    // 'u' takes 4 to 6 digits
    REQUIRE(getCodePointsFromCharName("u41").empty());
    REQUIRE(getCodePointsFromCharName("u0000041").empty());
}

TEST_CASE("TestCharNameLigatures")
{
    REQUIRE(getCodePointsFromCharName("f_f_i") == U"ffi");
    // An AGL entry mapping to two code points keeps both
    REQUIRE(getCodePointsFromCharName("dalethatafpatah_A") == U"\u05D3\u05B2A");
    // An unknown component maps to nothing, the others are kept
    REQUIRE(getCodePointsFromCharName("f_unknown_i") == U"fi");
    REQUIRE(getCodePointsFromCharName("unknown_other").empty());
}

TEST_CASE("TestGetCharCode")
{
    auto winAnsiEncoding = PdfEncodingFactory::CreateWinAnsiEncoding();
    INFO("WinAnsiEncoding");
    outofRangeHelper(winAnsiEncoding);

    auto macRomanEncoding = PdfEncodingFactory::CreateMacRomanEncoding();
    INFO("MacRomanEncoding");
    outofRangeHelper(macRomanEncoding);

    PdfDifferenceMap differences;
    differences.AddDifference((unsigned char)'A', 'B');
    differences.AddDifference((unsigned char)'B', 'A');
    PdfEncoding differenceEncoding(std::make_shared<PdfDifferenceEncoding>(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr(), std::move(differences)));
    outofRangeHelper(differenceEncoding);
}

TEST_CASE("TestCharCodeMapLimitsCodeZero")
{
    PdfCharCodeMap map;
    map.PushMapping(PdfCharCode(0, 2), U'A');
    auto& limits = map.GetLimits();
    REQUIRE(limits.FirstChar.CodeSpaceSize == 2);
    REQUIRE(limits.LastChar.CodeSpaceSize == 2);
}

TEST_CASE("CMapIdentityTest")
{
    constexpr string_view OneByteIdentity = R"(
/CIDInit /ProcSet findresource begin
12 dict begin
begincmap
/CIDSystemInfo 3 dict dup begin
/Registry (Adobe) def
/Ordering (Identity) def
/Supplement 0 def
end def
/CMapName /OneByteIdentityH def
/CMapVersion 1.000 def
/CMapType 1 def
/UIDOffset 0 def
/XUID [1 10 25404 9999] def
/WMode 0 def
1 begincodespacerange
<00> <FF>
endcodespacerange
1 begincidrange
<00> <FF> 0
endcidrange
endcmap
CMapName currentdict /CMap defineresource pop
end
end
)";

    SpanStreamDevice device(OneByteIdentity);
    auto map = PdfCMapEncoding::Parse(device);
    REQUIRE(map.GetCharMap().IsTrivialIdentity());
}

TEST_CASE("TestMappingsTrivialIdentity")
{
    // The insertion order of the mappings is not relevant
    PdfCharCodeMap map;
    for (unsigned code : { 3u, 0u, 1u, 2u, 4u })
        map.PushMapping(PdfCharCode(code, 2), (codepoint)code);
    REQUIRE(map.IsTrivialIdentity());

    // <00> and <0000> are different codes, and <0001> is missing
    PdfCharCodeMap mixedMap;
    mixedMap.PushMapping(PdfCharCode(0, 2), U'\0');
    mixedMap.PushMapping(PdfCharCode(0, 1), U'\0');
    mixedMap.PushMapping(PdfCharCode(2, 2), U'\2');
    REQUIRE(!mixedMap.IsTrivialIdentity());
}

TEST_CASE("TestCharCodeMapRangeLimits")
{
    // A range pushed below the last code must not lower it
    PdfCharCodeMap map;
    map.PushMapping(PdfCharCode(1000, 2), U'A');
    map.PushRange(PdfCharCode(0, 2), 10, U'a');
    REQUIRE(map.GetLimits().FirstChar.Code == 0);
    REQUIRE(map.GetLimits().LastChar.Code == 1000);
}

void PdfEncodingTest::TestIdentityEncodingFourByteLimits()
{
    PdfIdentityEncoding encoding(PdfEncodingMapType::Indeterminate, 4);
    REQUIRE(encoding.GetLimits().LastChar.Code == 0xFFFFFFFF);
}

TEST_CASE("TestCMapShiftedRangeNotIdentity")
{
    // A single contiguous range that maps its codes to
    // shifted code points must not be taken as an identity
    string_view cmap =
        "1 begincodespacerange\n"
        "<0000> <FFFF>\n"
        "endcodespacerange\n"
        "1 beginbfrange\n"
        "<0001> <00FF> <0041>\n"
        "endbfrange\n"sv;

    SpanStreamDevice device(cmap);
    REQUIRE(!PdfCMapEncoding::Parse(device).GetCharMap().IsTrivialIdentity());

    PdfMemDocument doc;
    auto& cmapObj = doc.GetObjects().CreateDictionaryObject();
    cmapObj.GetOrCreateStream().SetData(cmap);
    PdfEncoding encoding(PdfEncodingMapFactory::GetHorizontalIdentityEncodingInstancePtr(),
        PdfEncodingMapFactory::ParseCMapEncoding(cmapObj));
    REQUIRE(encoding.ConvertToUtf8(PdfString::FromRaw("\x00\x01\x00\x02"sv)) == "AB");
}

TEST_CASE("TestCMapMultiCodePointAtStringEnd")
{
    // The last code of the string maps to two code points: the lookup must
    // leave the iterator before the code so that the fallback consumes it
    string_view cmap =
        "1 begincodespacerange\n"
        "<00> <FF>\n"
        "endcodespacerange\n"
        "1 beginbfchar\n"
        "<41> <00410042>\n"
        "endbfchar\n"sv;

    PdfMemDocument doc;
    auto& cmapObj = doc.GetObjects().CreateDictionaryObject();
    cmapObj.GetOrCreateStream().SetData(cmap);
    PdfEncoding encoding(PdfEncodingMapFactory::ParseCMapEncoding(cmapObj));

    vector<PdfCID> cids;
    REQUIRE(!encoding.TryConvertToCIDs(PdfString::FromRaw("BA"sv), cids));
    REQUIRE(cids.size() == 2);
    REQUIRE(cids[0].Unit.Code == 0x42);
    REQUIRE(cids[1].Unit.Code == 0x41);

    auto str = PdfString::FromRaw("A"sv);
    auto context = encoding.StartStringScan(str);
    PdfCID cid;
    string utf8str;
    CodePointSpan codePoints;
    REQUIRE(!context.TryScan(cid, utf8str, codePoints));
    REQUIRE(cid.Unit.Code == 0x41);
    REQUIRE(context.IsEndOfString());
}

void PdfEncodingTest::TestToUnicodeParse()
{
    string_view toUnicode =
        "3 beginbfrange\n"
        "<0001> <0004> <1001>\n"
        "<0005> <000A> [<000A> <0009> <0008> <0007> <0006> <0005>]\n"
        "<000B> <000F> <100B>\n"
        "endbfrange\n";
    charbuff encodedStr("\x00\x01\x00\x02\x00\x03\x00\x04\x00\x05\x00\x06\x00\x07\x00\x08\x00\x09\x00\x0A\x00\x0B\x00\x0C\x00\x0D\x00\x0E\x00\x0F"sv);
    string expected("\xE1\x80\x81\xE1\x80\x82\xE1\x80\x83\xE1\x80\x84\x0A\x09\x08\x07\x06\x05\xE1\x80\x8B\xE1\x80\x8C\xE1\x80\x8D\xE1\x80\x8E\xE1\x80\x8F"sv);

    PdfMemDocument doc;
    auto& toUnicodeObj = doc.GetObjects().CreateDictionaryObject();
    toUnicodeObj.GetOrCreateStream().SetData(toUnicode);

    PdfEncoding encoding(PdfEncodingMapConstPtr(new PdfIdentityEncoding(PdfEncodingMapType::Indeterminate, 2)), PdfEncodingMapFactory::ParseCMapEncoding(toUnicodeObj));

    auto utf8str = encoding.ConvertToUtf8(PdfString::FromRaw(encodedStr));
    REQUIRE(utf8str == expected);

    const char* toUnicodeInvalidTests[] =
    {
        // missing object numbers
        "beginbfrange\n",
        "beginbfchar\n",

        // invalid hex digits
        "2 beginbfrange <WXYZ> endbfrange\n",
        "2 beginbfrange <-123> endbfrange\n",
        "2 beginbfrange <<00>> endbfrange\n",

        // missing hex digits
        "2 beginbfrange <> endbfrange\n",

        // empty array
        "2 beginbfrange [] endbfrange\n",

        nullptr
    };

    for (size_t i = 0; toUnicodeInvalidTests[i] != nullptr; i++)
    {
        try
        {
            PdfIndirectObjectList invalidList;
            auto& invalidObject = invalidList.CreateDictionaryObject();
            invalidObject.GetOrCreateStream().SetData(bufferview(toUnicodeInvalidTests[i], char_traits<char>::length(toUnicodeInvalidTests[i])));

            PdfEncoding encodingTestInvalid(PdfEncodingMapConstPtr(new PdfIdentityEncoding(PdfEncodingMapType::Indeterminate, 2)), PdfEncodingMapFactory::ParseCMapEncoding(invalidObject));

            auto unicodeStringTestInvalid = encodingTestInvalid.ConvertToUtf8(PdfString::FromRaw(encodedStr));

            // exception not thrown - should never get here
            // TODO not all invalid input throws an exception (e.g. no hex digits in <WXYZ>)
            FAIL();
        }
        catch (PdfError&)
        {
            // parsing every invalid test string should throw an exception
        }
        catch (exception&)
        {
            FAIL("Unexpected exception type");
        }
    }
}

void outofRangeHelper(PdfEncoding& encoding)
{
    (void)encoding.GetCodePoint(encoding.GetFirstChar());
    REQUIRE(encoding.GetCodePoint(encoding.GetFirstChar().Code - 1) == U'\0');
    (void)encoding.GetCodePoint(encoding.GetLastChar());
    REQUIRE(encoding.GetCodePoint(encoding.GetLastChar().Code + 1) == U'\0');
}

// Returns an empty string when the name maps to nothing
u32string getCodePointsFromCharName(const string_view& name)
{
    CodePointSpan codePoints;
    if (!PdfDifferenceEncoding::TryGetCodePointsFromCharName(name, codePoints))
        return { };

    REQUIRE(codePoints.size() != 0);
    return u32string(codePoints.data(), codePoints.size());
}

TEST_CASE("TestBuiltInEncodingConcurrentLookup")
{
    // The reverse table of a shared built-in encoding is filled by the first lookup
    auto& encoding = PdfEncodingMapFactory::GetMacRomanEncodingInstance();
    atomic<unsigned> failures(0);
    vector<thread> threads;
    for (unsigned i = 0; i < 4; i++)
    {
        threads.emplace_back([&]
        {
            for (char32_t cp = U'A'; cp <= U'Z'; cp++)
            {
                PdfCharCode code;
                if (!encoding.TryGetCharCode(cp, code) || code.Code != cp)
                    failures++;
            }
        });
    }

    for (auto& thread : threads)
        thread.join();

    REQUIRE(failures.load() == 0);
}

TEST_CASE("TestBuiltInEncodingUndefinedCodes")
{
    // 0x81 is undefined in WinAnsiEncoding, 0x92 in StandardEncoding
    CodePointSpan codePoints;
    REQUIRE(!PdfEncodingMapFactory::GetWinAnsiEncodingInstance().TryGetCodePoints(PdfCharCode(0x81, 1), codePoints));
    auto& standardEncoding = PdfEncodingMapFactory::GetStandardEncodingInstance();
    REQUIRE(!standardEncoding.TryGetCodePoints(PdfCharCode(0x92, 1), codePoints));
    PdfCharCode code;
    REQUIRE(!standardEncoding.TryGetCharCode(U'\0', code));
}
