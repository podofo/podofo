// SPDX-FileCopyrightText: 2008 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2021 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: MIT-0

#include <PdfTest.h>

#include <clocale>

using namespace std;
using namespace PoDoFo;

TEST_CASE("TextExtraction1")
{
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TextExtraction1.pdf"));
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    page.ExtractTextTo(entries);

    REQUIRE(entries[0].Text == "MATLAB (an abbreviation of \"matrix laboratory\") is a proprietary multi-paradigm programming");
    ASSERT_EQUAL(entries[0].X, 29.000000232);
    ASSERT_EQUAL(entries[0].Y, 694.943905559551);
    REQUIRE(entries[1].Text == "language and numerical computing environment developed by MathWorks. MATLAB allows matrix");
    ASSERT_EQUAL(entries[1].X, 29.000000232);
    ASSERT_EQUAL(entries[1].Y, 684.920205479362);
    REQUIRE(entries[2].Text == "manipulations, plotting of functions and data, implementation of algorithms, creation of user");
    ASSERT_EQUAL(entries[2].X, 28.977805831822455);
    ASSERT_EQUAL(entries[2].Y, 674.89580539916642);
    REQUIRE(entries[3].Text == "interfaces, and interfacing with programs written in other languages.");
    ASSERT_EQUAL(entries[3].X, 29.000000232);
    ASSERT_EQUAL(entries[3].Y, 664.872605318981);
}

TEST_CASE("TextExtraction2")
{
    // Extraction with inline fonts
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TextExtraction2.pdf"));
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    page.ExtractTextTo(entries);
    REQUIRE(entries[0].Text == "Test text");
    ASSERT_EQUAL(entries[0].X, 31.199999999999999);
    ASSERT_EQUAL(entries[0].Y, 801.60000000000002);
}

TEST_CASE("TextExtraction3")
{
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TextExtractionPredefinedCmap.pdf"));
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    page.ExtractTextTo(entries);

    REQUIRE(entries[0].Text == "全省环岛天然气管网尚未成型，东部部分建设滞后，管网缺乏统一规划，管道管径、设计压力参差不齐，省内支干");
    ASSERT_EQUAL(entries[0].X, 44.59);
    ASSERT_EQUAL(entries[0].Y, 406.7);
    REQUIRE(entries[1].Text == "线及支线长度不足、密度过小，难以实现省内资源的调度配置。城市天然气管网密度太小，应急储备设施的储备能力");
    ASSERT_EQUAL(entries[1].X, 42.52);
    ASSERT_EQUAL(entries[1].Y, 394.2);
    REQUIRE(entries[2].Text == "不足，供气的安全可靠性较差。天然气管网公平接入机制尚未建立和用气序列不合理，使得天然气供应安全难以得到");
    ASSERT_EQUAL(entries[2].X, 42.52);
    ASSERT_EQUAL(entries[2].Y, 381.7);
    REQUIRE(entries[3].Text == "有效保障。");
    ASSERT_EQUAL(entries[3].X, 42.52);
    ASSERT_EQUAL(entries[3].Y, 369.2);
    REQUIRE(entries[4].Text == "3.重点耗能行业能耗占比较大，产值占比较低");
    ASSERT_EQUAL(entries[4].X, 44.59);
    ASSERT_EQUAL(entries[4].Y, 344.2);

    auto font = doc.GetFonts().GetCachedFont(PdfReference(7, 0));
    REQUIRE(font != nullptr);
    auto str = PdfString::FromHexData("00205168770173af5c9b592971366c147ba17f515c1a672a6210578bff0c4e1c90e890e852065efa8bbe6ede540eff0c7ba17f517f3a4e4f7edf4e0089c45212ff0c7ba190537ba15f8430018bbe8ba1538b529b53c25dee4e0d9f50ff0c77015185652f5e72");
    REQUIRE(font->GetEncoding().ConvertToUtf8(str) == " 全省环岛天然气管网尚未成型，东部部分建设滞后，管网缺乏统一规划，管道管径、设计压力参差不齐，省内支干");
}

TEST_CASE("TextExtraction4")
{
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TextExtraction1.pdf"));

    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    bool abort = false;
    PdfTextExtractParams params = {};
    params.AbortCheck = [&](const AbortCheckInfo& info) {
        abort = info.ReadCount > 2;
        return abort;
    };
    page.ExtractTextTo(entries, params);

    REQUIRE(abort);
}

TEST_CASE("TextExtraction5")
{
    // Extraction with quote operators
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TextExtraction5.pdf"));
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    page.ExtractTextTo(entries);
    REQUIRE(entries.size() == 4);
    REQUIRE(entries[0].Text == "Line 1");
    ASSERT_EQUAL(entries[0].X, 10.0);
    ASSERT_EQUAL(entries[0].Y, 112.0);
    REQUIRE(entries[1].Text == "Line 2");
    ASSERT_EQUAL(entries[1].X, 10.0);
    ASSERT_EQUAL(entries[1].Y, 94.0);

    REQUIRE(entries[2].Text == "Paragraph 2");
    ASSERT_EQUAL(entries[2].X, 10.0);
    ASSERT_EQUAL(entries[2].Y, 64.0);
    REQUIRE(entries[3].Text == "Para 2, Line 2");
    ASSERT_EQUAL(entries[3].X, 10.0);
    ASSERT_EQUAL(entries[3].Y, 46.0);
}

TEST_CASE("TextExtractionAllRotations")
{
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TextExtractionAllRotations.pdf"));

    struct ExpectedEntry
    {
        double X;
        double Y;
        Rect BoundingBox;
    };

    // One "HelloWorld" entry per page, each page using a different page rotation
    const ExpectedEntry expected[] = {
        { 71.832,  772.534,  Rect(71.832,  768.214,  58.08, 16.188) },
        { 81.8325, 515.2705, Rect(81.8325, 510.9505, 58.08, 16.188) },
        { 91.8325, 751.8565, Rect(91.8325, 747.5365, 58.08, 16.188) },
        { 101.8325, 495.2705, Rect(101.8325, 490.9505, 58.08, 16.188) },
    };

    REQUIRE(doc.GetPages().GetCount() == std::size(expected));

    for (unsigned i = 0; i < doc.GetPages().GetCount(); i++)
    {
        auto& page = doc.GetPages().GetPageAt(i);
        vector<PdfTextEntry> entries;
        PdfTextExtractParams params = {};
        params.Flags = PdfTextExtractFlags::ComputeBoundingBox;
        page.ExtractTextTo(entries, params);

        REQUIRE(entries.size() == 1);
        auto& entry = entries[0];
        REQUIRE(entry.Text == "HelloWorld");
        ASSERT_EQUAL(entry.X, expected[i].X);
        ASSERT_EQUAL(entry.Y, expected[i].Y);
        REQUIRE(entry.BoundingBox.has_value());
        auto& bbox = *entry.BoundingBox;
        ASSERT_EQUAL(bbox.X, expected[i].BoundingBox.X);
        ASSERT_EQUAL(bbox.Y, expected[i].BoundingBox.Y);
        ASSERT_EQUAL(bbox.Width, expected[i].BoundingBox.Width);
        ASSERT_EQUAL(bbox.Height, expected[i].BoundingBox.Height);

        // The painter aligns supplied coordinates to the canonical frame by default,
        // so the extracted bounding box can be drawn directly on rotated pages
        PdfPainter painter;
        painter.SetCanvas(page);
        painter.GraphicsState.SetStrokingColor(PdfColor(1.0, 0.0, 0.0));
        painter.DrawRectangle(bbox, PdfPathDrawMode::Stroke);
        painter.FinishDrawing();
    }

    doc.Save(TestUtils::GetTestOutputFilePath("TextExtractionAllRotations.pdf"));

    // Verify full content streams after painting the bounding boxes
    auto getContents = [](const PdfPage& pg)
    {
        PdfCanvasInputDevice input(pg);
        string ret;
        StringStreamDevice output(ret);
        input.CopyTo(output);
        return ret;
    };

    REQUIRE(getContents(doc.GetPages().GetPageAt(0)) ==
R"(q
BT
/C0_0 12 Tf
71.832 772.534 Td
<00290046004d004d0050>Tj
1 0 0 rg
<003800500053004d0045>Tj
ET

Q
q
1 0 0 RG
71.832 768.214 58.08 16.188 re
S
Q
)");

    REQUIRE(getContents(doc.GetPages().GetPageAt(1)) ==
R"(q
BT
/C0_0 12 Tf
0 1 -1 0 80.0335 81.8325 Tm
<00290046004d004d0050>Tj
1 0 0 rg
<003800500053004d0045>Tj
ET

Q
q
0 1 -1 0 595.304 -0 cm
1 0 0 RG
81.8325 510.9505 58.08 16.188 re
S
Q
)");

    REQUIRE(getContents(doc.GetPages().GetPageAt(2)) ==
R"(q
BT
/C0_0 12 Tf
-1 0 0 -1 503.4715 90.0335 Tm
<00290046004d004d0050>Tj
1 0 0 rg
<003800500053004d0045>Tj
ET

Q
q
-1 0 -0 -1 595.304 841.89 cm
1 0 0 RG
91.8325 747.5365 58.08 16.188 re
S
Q
)");

    REQUIRE(getContents(doc.GetPages().GetPageAt(3)) ==
R"(q
BT
/C0_0 12 Tf
0 -1 1 0 495.2705 740.0575 Tm
<00290046004d004d0050>Tj
1 0 0 rg
<003800500053004d0045>Tj
ET

Q
q
-0 -1 1 -0 0 841.89 cm
1 0 0 RG
101.8325 490.9505 58.08 16.188 re
S
Q
)");
}

TEST_CASE("TestBfRange4CodePoints")
{
    // The /ToUnicode CMap has a beginbfrange whose DstCodeLo decodes to
    // exactly 4 codepoints
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TestBfRange4CodePoints.pdf"));
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    page.ExtractTextTo(entries);
    REQUIRE(entries.size() == 1);
    REQUIRE(entries[0].Text == "Aሴ噸C");
}

TEST_CASE("TestRecursiveFormXObjectExtraction")
{
    // The Form XObject invokes itself: the recursive "Do" must not leave a
    // dangling form in the extraction state, and the text is extracted once
    string_view pdf = R"(%PDF-1.7
1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj
2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj
3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 100 100]/Resources<</XObject<</Fm0 4 0 R>>>>/Contents 5 0 R>>endobj
4 0 obj<</Type/XObject/Subtype/Form/BBox[0 0 100 100]/Resources<</XObject<</Fm0 4 0 R>>/Font<</F1 6 0 R>>>>/Length 30>>stream
/Fm0 Do BT /F1 12 Tf (x) Tj ET
endstream
endobj
5 0 obj<</Length 7>>stream
/Fm0 Do
endstream
endobj
6 0 obj<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>endobj
trailer<</Root 1 0 R/Size 7>>
startxref
999999
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    vector<PdfTextEntry> entries;
    doc.GetPages().GetPageAt(0).ExtractTextTo(entries);
    REQUIRE(entries.size() == 1);
    REQUIRE(entries[0].Text == "x");
}

TEST_CASE("TestExtractionSkipsInvalidTextCodePoints")
{
    // The /ToUnicode maps B, C and D to U+FEFF, U+FFFE and U+0000: only the first
    // is valid as text, the same as per PDFium. The zero widths keep the glyphs adjacent
    string_view pdf = R"(%PDF-1.7
1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj
2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj
3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 100 100]/Contents 4 0 R/Resources<</Font<</F1 5 0 R>>>>>>endobj
4 0 obj<</Length 26>>stream
BT /F1 12 Tf (ABCDA) Tj ET
endstream
endobj
5 0 obj<</Type/Font/Subtype/Type1/BaseFont/Helvetica/FirstChar 65/LastChar 68/Widths[556 0 0 0]/ToUnicode 6 0 R>>endobj
6 0 obj<</Length 121>>stream
1 begincodespacerange
<00> <FF>
endcodespacerange
4 beginbfchar
<41> <0041>
<42> <FEFF>
<43> <FFFE>
<44> <0000>
endbfchar
endstream
endobj
trailer<</Root 1 0 R/Size 7>>
startxref
999999
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    page.ExtractTextTo(entries);
    REQUIRE(entries.size() == 1);
    REQUIRE(entries[0].Text == "A\xEF\xBB\xBF" "A");
    unique_ptr<PdfFont> font;
    REQUIRE(PdfFont::TryCreateFromObject(*page.GetResources().GetResource(PdfResourceType::Font, "F1"), font));
    REQUIRE(font->GetEncoding().ConvertToUtf8(PdfString::FromRaw(string_view("ABCDA"))) == "A\xEF\xBB\xBF" "A");
}

TEST_CASE("TestWholeWordSubstringInvalidUtf8")
{
    // Shown without a font, the literal string is taken as is: the invalid
    // UTF-8 after its BOM must not reach the whole word scan before the pattern
    string_view pdf = R"(%PDF-1.7
1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj
2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj
3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 100 100]/Contents 4 0 R>>endobj
4 0 obj<</Length 30>>stream
BT (\357\273\277A\340ZZ) Tj ET
endstream
endobj
trailer<</Root 1 0 R/Size 5>>
startxref
999999
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    PdfTextExtractParams params;
    params.Flags = PdfTextExtractFlags::KeepWhiteTokens;
    page.ExtractTextTo(entries, { }, params);
    REQUIRE(entries.size() == 1);
    REQUIRE(entries[0].Text == "A\xEF\xBF\xBD" "ZZ");
    entries.clear();
    params.Flags |= PdfTextExtractFlags::MatchWholeWord | PdfTextExtractFlags::ExtractSubstring;
    page.ExtractTextTo(entries, "ZZ", params);
    REQUIRE(entries.size() == 0);
}

TEST_CASE("TestIgnoreCaseMatchUnderSingleByteLocale")
{
    // The case insensitive match lowers the text: under a single byte host
    // locale std::tolower would also map the UTF-8 lead bytes, corrupting
    // the sequence that precedes the matched word
    string_view pdf = R"(%PDF-1.7
1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj
2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj
3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 100 100]/Contents 4 0 R>>endobj
4 0 obj<</Length 19>>stream
BT (\351 sum) Tj ET
endstream
endobj
trailer<</Root 1 0 R/Size 5>>
startxref
999999
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    PdfTextExtractParams params;
    params.Flags = PdfTextExtractFlags::IgnoreCase | PdfTextExtractFlags::MatchWholeWord
        | PdfTextExtractFlags::ExtractSubstring;

    string oldLocale = setlocale(LC_ALL, nullptr);
    setlocale(LC_ALL, "de_DE");
    try
    {
        page.ExtractTextTo(entries, "SUM", params);
    }
    catch (...)
    {
        setlocale(LC_ALL, oldLocale.c_str());
        throw;
    }

    setlocale(LC_ALL, oldLocale.c_str());
    REQUIRE(entries.size() == 1);
    REQUIRE(entries[0].Text == "sum");
}

TEST_CASE("TestRegexPatternLongEntry")
{
    // The regex matching recurses per character in some runtimes, so an
    // entry longer than the limit is skipped instead of being matched. The
    // content is run length encoded: "BT (", 5120 times "7", ") Tj ET"
    string_view pdf = R"(%PDF-1.7
1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj
2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj
3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 100 100]/Contents 4 0 R>>endobj
4 0 obj<</Length 192/Filter[/ASCIIHexDecode/RunLengthDecode]>>stream
034254202881378137813781378137813781378137813781378137813781
378137813781378137813781378137813781378137813781378137813781
37813781378137813781378137813781378137813781378137062920546A
20455480>
endstream
endobj
trailer<</Root 1 0 R/Size 5>>
startxref
999999
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfTextEntry> entries;
    page.ExtractTextTo(entries);
    REQUIRE(entries.size() == 1);
    REQUIRE(entries[0].Text.length() == 5120);
    entries.clear();
    PdfTextExtractParams params;
    params.Flags = PdfTextExtractFlags::RegexPattern;
    page.ExtractTextTo(entries, "\\d+", params);
    REQUIRE(entries.size() == 0);
}

TEST_CASE("TestTokenizeWordsSplitsString")
{
    string_view pdf = R"(%PDF-1.7
1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj
2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj
3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 100 100]/Contents 4 0 R/Resources<</Font<</F1 5 0 R>>>>>>endobj
4 0 obj<</Length 29>>stream
BT /F1 12 Tf (ab  cd e) Tj ET
endstream
endobj
5 0 obj<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>endobj
trailer<</Root 1 0 R/Size 6>>
startxref
999999
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    vector<PdfTextEntry> entries;
    PdfTextExtractParams params;
    params.Flags = PdfTextExtractFlags::TokenizeWords;
    doc.GetPages().GetPageAt(0).ExtractTextTo(entries, params);
    REQUIRE(entries.size() == 3);
    REQUIRE(entries[0].Text == "ab");
    ASSERT_EQUAL(entries[0].X, 0);
    REQUIRE(entries[1].Text == "cd");
    ASSERT_EQUAL(entries[1].X, 20.016);
    REQUIRE(entries[2].Text == "e");
    ASSERT_EQUAL(entries[2].X, 36.024);
}
