// SPDX-FileCopyrightText: 2011 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2021 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: MIT-0

#include <PdfTest.h>

using namespace std;
using namespace PoDoFo;

namespace
{
    class FakeCanvas : public PdfCanvas
    {
    public:
        FakeCanvas()
            : m_Resources(m_doc.GetPages().CreatePage().GetResources())
        {
        }

    public:
        PdfObjectStream& GetOrCreateContentsStream(PdfStreamAppendFlags flags) override
        {
            (void)flags;
            return m_resourceObj.GetOrCreateStream();
        }

        PdfObjectStream& ResetContentsStream() override
        {
            PODOFO_RAISE_ERROR(PdfErrorCode::InternalLogic);
        }

        PdfResources& GetOrCreateResources() override
        {
            // NOTE: Return a dummy resource
            return m_Resources;
        }

        Corners GetRectRaw() const override
        {
            PODOFO_RAISE_ERROR(PdfErrorCode::InternalLogic);
        }

        void CopyContentsTo(OutputStream& stream) const override
        {
            auto objStream = m_resourceObj.GetStream();
            if (objStream == nullptr)
                return;

            objStream->CopyTo(stream);
        }

        bool TryGetRotationRadians(double& teta) const override
        {
            teta = 0;
            return false;
        }

    protected:
        PdfObject* getContentsObject() override
        {
            PODOFO_RAISE_ERROR(PdfErrorCode::InternalLogic);
        }
        PdfResources* getResources() override
        {
            PODOFO_RAISE_ERROR(PdfErrorCode::InternalLogic);
        }
        PdfDictionaryElement& getElement() override
        {
            PODOFO_RAISE_ERROR(PdfErrorCode::InternalLogic);
        }

    private:
        PdfObject m_resourceObj;
        PdfMemDocument m_doc;
        PdfResources& m_Resources;
    };
}

static string getContents(const PdfPage& page);
static void compareStreamContent(PdfObjectStream& stream, const string_view& expected);
static void drawSample(PdfPainter& painter);
static void drawSquareWithCross(PdfPainter& painter, double x, double y);

auto s_expected = R"(q
120 500 m
120 511.045695 111.045695 520 100 520 c
88.954305 520 80 511.045695 80 500 c
80 488.954305 88.954305 480 100 480 c
111.045695 480 120 488.954305 120 500 c
h
f
Q
)"sv;

TEST_CASE("TestPainter1")
{
    FakeCanvas canvas;
    PdfPainter painter;
    painter.SetCanvas(canvas);
    drawSample(painter);
    painter.FinishDrawing();
    auto copy = canvas.GetContentsCopy();
    REQUIRE(copy == s_expected);
}

TEST_CASE("TestPainter2")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);
    PdfPainter painter;
    painter.SetCanvas(page);
    drawSample(painter);
    painter.FinishDrawing();
    doc.Save(TestUtils::GetTestOutputFilePath("TestPainter2.pdf"));

    auto out = getContents(page);
    REQUIRE(out == s_expected);
}

TEST_CASE("TestPainter3")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);
    PdfPainter painter;
    painter.SetCanvas(page);
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::TimesRoman);
    painter.TextState.SetFont(font, 15);
    painter.DrawText("Hello world", 100, 500, PdfDrawTextStyle::StrikeThrough | PdfDrawTextStyle::Underline);
    painter.FinishDrawing();
    doc.Save(TestUtils::GetTestOutputFilePath("TestPainter3.pdf"));

#ifdef PODOFO_ENABLE_AFDKO
    auto expectedContent = R"(q
q
BT
/Ft0 15 Tf
0.75 w
100 500 Td
<0203040405010605070408> Tj
ET
100 498.74 m
172.075 498.74 l
S
100 503.075 m
172.075 503.075 l
S
Q
Q
)"sv;
    auto out = getContents(page);
    REQUIRE(out == expectedContent);

    auto expectedW = R"([ 0[ 1000 250 722 444 278 500 722 333 500]]
)"sv;
    auto& wObj = font.GetDescendantFontObject().GetDictionary().MustFindKey("W");
    REQUIRE(wObj.ToString() == expectedW);

    auto expectedToUnicode = R"(/CIDInit /ProcSet findresource begin
12 dict begin
begincmap
/CIDSystemInfo <<
   /Registry (Adobe)
   /Ordering (UCS)
   /Supplement 0
>> def
/CMapName /Adobe-Identity-UCS def
/CMapType 2 def
1 begincodespacerange
<00><7F>
endcodespacerange
8 beginbfchar
<01> <0020>
<02> <0048>
<03> <0065>
<04> <006C>
<05> <006F>
<06> <0077>
<07> <0072>
<08> <0064>
endbfchar
endcmap
CMapName currentdict /CMap defineresource pop
end
end)";
    auto& toUnicodeObj = font.GetDictionary().MustFindKey("ToUnicode");
    REQUIRE(toUnicodeObj.MustGetStream().GetCopy() == expectedToUnicode);

    auto expectedEncoding = R"(/CIDInit /ProcSet findresource begin
12 dict begin
begincmap
/CIDSystemInfo <<
   /Registry (PoDoFo)
   /Ordering (BAAAAA+Times-Roman-subset)
   /Supplement 0
>> def
/CMapName /CMap-BAAAAA+Times-Roman-subset def
/CMapType 1 def
1 begincodespacerange
<00><7F>
endcodespacerange
8 begincidchar
<01> 1
<02> 2
<03> 3
<04> 4
<05> 5
<06> 6
<07> 7
<08> 8
endcidchar
endcmap
CMapName currentdict /CMap defineresource pop
end
end)";
    auto& encodingObj = font.GetDictionary().MustFindKey("Encoding");
    REQUIRE(encodingObj.MustGetStream().GetCopy() == expectedEncoding);

#else // !PODOFO_ENABLE_AFDKO
    auto expectedContent = R"(q
q
BT
/Ft0 15 Tf
0.75 w
100 500 Td
<0001020203040503060207> Tj
ET
100 498.74 m
172.075 498.74 l
S
100 503.075 m
172.075 503.075 l
S
Q
Q
)"sv;
    auto out = getContents(page);
    REQUIRE(out == expectedContent);

    auto expectedW = R"([ 0[ 1000] 41[ 722] 70[ 444] 77[ 278] 80[ 500] 1[ 250] 88[ 722] 83[ 333] 69[ 500]]
)"sv;
    auto& wObj = font.GetDescendantFontObject().GetDictionary().MustFindKey("W");
    REQUIRE(wObj.ToString() == expectedW);

    auto expectedToUnicode = R"(/CIDInit /ProcSet findresource begin
12 dict begin
begincmap
/CIDSystemInfo <<
   /Registry (Adobe)
   /Ordering (UCS)
   /Supplement 0
>> def
/CMapName /Adobe-Identity-UCS def
/CMapType 2 def
1 begincodespacerange
<00><7F>
endcodespacerange
8 beginbfchar
<00> <0048>
<01> <0065>
<02> <006C>
<03> <006F>
<04> <0020>
<05> <0077>
<06> <0072>
<07> <0064>
endbfchar
endcmap
CMapName currentdict /CMap defineresource pop
end
end)";

    auto& toUnicodeObj = font.GetDictionary().MustFindKey("ToUnicode");
    REQUIRE(toUnicodeObj.MustGetStream().GetCopy() == expectedToUnicode);

    auto expectedEncoding = R"(/CIDInit /ProcSet findresource begin
12 dict begin
begincmap
/CIDSystemInfo <<
   /Registry (PoDoFo)
   /Ordering (Times-Roman)
   /Supplement 0
>> def
/CMapName /CMap-Times-Roman def
/CMapType 1 def
1 begincodespacerange
<00><7F>
endcodespacerange
8 begincidchar
<00> 41
<01> 70
<02> 77
<03> 80
<04> 1
<05> 88
<06> 83
<07> 69
endcidchar
endcmap
CMapName currentdict /CMap defineresource pop
end
end)";

    auto& encodingObj = font.GetDictionary().MustFindKey("Encoding");
    REQUIRE(encodingObj.MustGetStream().GetCopy() == expectedEncoding);
#endif // PODOFO_ENABLE_AFDKO
}

TEST_CASE("TestPainter4")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr());
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica, params);

    PdfPainter painter;
    auto& operators = static_cast<PdfContentStreamOperators&>(painter);
    painter.SetCanvas(page);
    painter.TextState.SetFont(font, 15);
    painter.TextObject.Begin();
    painter.TextObject.MoveTo(100, 500);
    painter.TextObject.AddText("Test1");
    // Some low level operations
    operators.TJ_Operator_Begin();
    operators.TJ_Operator_Glyphs("_W", false);
    operators.TJ_Operator_Delta(-500);
    operators.TJ_Operator_Glyphs("orld", false);
    operators.TJ_Operator_End();
    painter.TextObject.End();
    painter.DrawText("Test2", 100, 600, PdfDrawTextStyle::StrikeThrough);

    PdfPainterPath path;
    path.MoveTo(20, 20);
    path.AddArcTo(150, 20, 150, 70, 50);
    path.AddLineTo(150, 120);
    path.AddArc(200, 120, 50, numbers::pi, numbers::pi/8, true);

    auto currPoint1 = path.GetCurrentPoint();

    PdfPainterPath path2;
    path2.MoveTo(250, 120);
    path2.AddLineTo(250, 80);
    path.AddPath(path2, true);

    auto currPoint2 = path.GetCurrentPoint();
    painter.DrawPath(path, PdfPathDrawMode::Stroke);
    path.Reset();
    path.MoveTo(40, 40);
    path.AddLineTo(100, 40);
    path.AddLineTo(70, 80);
    path.AddLineTo(40, 40);
    path.AddCircle(200, 300, 60);
    painter.DrawPath(path, PdfPathDrawMode::Fill);
    
    drawSquareWithCross(painter, 100, 20);
    drawSquareWithCross(painter, 100, 70);
    drawSquareWithCross(painter, 150, 70);
    drawSquareWithCross(painter, currPoint1.X, currPoint1.Y);
    drawSquareWithCross(painter, currPoint2.X, currPoint2.Y);

    painter.FinishDrawing();
    doc.Save(TestUtils::GetTestOutputFilePath("TestPainter4.pdf"));

    auto expected = R"(q
BT
/Ft0 15 Tf
100 500 Td
(Test1) Tj
[ (_W) -500 (orld) ] TJ

ET
q
BT
0.75 w
100 600 Td
(Test2) Tj
ET
100 603.885 m
137.515 603.885 l
S
Q
20 20 m
100 20 l
127.614237 20 150 42.385763 150 70 c
150 120 l
150 120 l
150 143.853715 166.850112 164.385635 190.245484 169.039264 c
213.640856 173.692893 237.065555 161.17213 246.193977 139.134172 c
250 120 l
250 120 m
250 80 l
S
40 40 m
100 40 l
70 80 l
40 40 l
260 300 m
260 333.137085 233.137085 360 200 360 c
166.862915 360 140 333.137085 140 300 c
140 266.862915 166.862915 240 200 240 c
233.137085 240 260 266.862915 260 300 c
h
f
q
0.6 w
97 17 6 6 re
S
0 w
100 17 m
100 23 l
S
97 20 m
103 20 l
S
Q
q
0.6 w
97 67 6 6 re
S
0 w
100 67 m
100 73 l
S
97 70 m
103 70 l
S
Q
q
0.6 w
147 67 6 6 re
S
0 w
150 67 m
150 73 l
S
147 70 m
153 70 l
S
Q
q
0.6 w
243.193977 136.134172 6 6 re
S
0 w
246.193977 136.134172 m
246.193977 142.134172 l
S
243.193977 139.134172 m
249.193977 139.134172 l
S
Q
q
0.6 w
247 77 6 6 re
S
0 w
250 77 m
250 83 l
S
247 80 m
253 80 l
S
Q
Q
)";
    auto out = getContents(page);
    REQUIRE(out == expected);
}

TEST_CASE("TestPainter5")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr());
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica, params);

    PdfPainter painter;
    painter.SetCanvas(page);
    painter.TextState.SetFont(font, 15);
    painter.DrawTextMultiLine("Hello\nWorld", 100, 600, 100, 40);
    painter.DrawRectangle(Rect(100, 600, 100, 40));

    painter.FinishDrawing();
    doc.Save(TestUtils::GetTestOutputFilePath("TestPainter5.pdf"));

    auto expected = R"(q
q
100 600 100 40 re
W
n
BT
/Ft0 15 Tf
100 629.08 Td
(Hello) Tj
0 -14.07 Td
(World) Tj
ET
Q
100 600 100 40 re
S
Q
)";

    auto out = getContents(page);
    REQUIRE(out == expected);
}

TEST_CASE("TestPainter6")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr());

    PdfPainter painter;
    painter.SetCanvas(page);
    REQUIRE(painter.GetStateStack().Current->CurrentPoint == nullptr);
    PdfPainterPath path;
    path.AddRectangle(Rect(10,10, 100, 50));
    painter.Save();
    painter.DrawPath(path);
    REQUIRE(path.GetCurrentPoint() == Vector2(10, 10));
    REQUIRE(painter.GetStateStack().Current->CurrentPoint == nullptr);
    painter.Save();
    auto& operators = static_cast<PdfContentStreamOperators&>(painter);
    operators.n_Operator();
    REQUIRE(painter.GetStateStack().Current->CurrentPoint == nullptr);
    painter.FinishDrawing();
    doc.Save(TestUtils::GetTestOutputFilePath("TestPainter6.pdf"));

    auto expected = R"(q
q
10 10 100 50 re
S
q
n
Q
)";

    auto out = getContents(page);
    REQUIRE(out == expected);
}

TEST_CASE("TestAppend")
{
    string_view example = "BT (Hello) Tj ET";

    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    auto& contents = page.GetOrCreateContents();
    auto& stream = contents.CreateStreamForAppending();
    stream.SetData(example);

    compareStreamContent(stream, example);

    PdfPainter painter;
    painter.SetCanvas(page);
    painter.GraphicsState.SetNonStrokingColor(PdfColor(1.0, 1.0, 1.0));
    painter.FinishDrawing();

    auto out = getContents(page);
    REQUIRE(out == "q\nBT (Hello) Tj ET\nQ\nq\n1 1 1 rg\nQ\n");
}

TEST_CASE("TestRotate")
{
    unordered_map<int, Matrix> matrices = {
        { 90, Matrix(6.1232339957367660e-17, 1, -1, 6.1232339957367660e-17, 9.9999999999999982, 0) },
        { 270, Matrix(-1.8369701987210297e-16, -1, 1, -1.8369701987210297e-16, 0, 20.000000000000004) },
    };

    auto test = [&](int angle)
    {
        PdfMemDocument doc;
        doc.Load(TestUtils::GetTestInputFilePath(utls::Format("blank-rotated-{}.pdf", angle)));
        auto& page = doc.GetPages().GetPageAt(0);
        page.SetRect(Rect(0, 0, 5, 7));

        auto& signature = page.CreateField<PdfSignature>("Test", Rect(2, 1, 2, 1));
        auto xobj = doc.CreateXObjectForm(Rect(0, 0, 20, 10));
        PdfPainter painter;
        painter.SetCanvas(*xobj);
        PdfPainterPath path;
        path.MoveTo(1, 1);
        path.AddLineTo(19, 1);
        path.AddLineTo(10, 9);
        path.Close();
        painter.DrawPath(path, PdfPathDrawMode::Fill);
        painter.FinishDrawing();
        signature.MustGetWidget().SetAppearanceStream(*xobj);
        auto apObj = signature.MustGetWidget().GetAppearanceStream();
        unique_ptr<PdfXObjectForm> form;
        (void)PdfXObject::TryCreateFromObject(*apObj, form);
        REQUIRE(form->GetMatrix() == matrices[angle]);
        doc.Save(TestUtils::GetTestOutputFilePath(utls::Format("Rotated-{}.pdf", angle)));
    };

    test(90);
    test(270);
}

// Test coming from https://github.com/podofo/podofo/issues/137
TEST_CASE("BigDynamicCMAPTest")
{
    string_view textOver255 = "12345糟姨集鞋南槍痕痰林托入笑為潮立碰慘紡命窯舒喬檔脊吸渣誘餓躁強瓣倚扣拼襯裙凈錄釀薯憂擇十肅亭宰都愉冬乃考摟償老居題釣盯侵臣騾購標搬輛映納銷蜂宋頭號鄭藝駛斥鏟遵饑絨挨草保示她房礙宜扶涼困供探濫裁鴨膏橫坦傍愧蜓山儀辜略機評疑寸浩韻挪墻含帆由化里肌目淹誤匹枕浸有協斯名哥其香響逼裂油館慰七狹置露河樓弊增熱懂劇難盞拘罵撇芽胡慧關準補必舌遼晴奏愛江掏疲番走芬秩撤搭饅槐伸填灣蝦載簾哄寫急病攤田惕次泡捏糧附刷李鉆解阿違嫁天塌句善訊夠衰唇險學欠堆弟貪爆徐太孤鎮膛婆褲傷謹憶鵝踢贈擔仗膀挽兄扔基窩幕裹血暴米政覆柴力豎悼劫肥書翁屑";

    auto outputFile = TestUtils::GetTestOutputFilePath("BigDynamicCMAPTest.pdf");
    {
        PdfMemDocument document;

        auto& fontManager = document.GetFonts();
        auto metrics = PdfFontMetrics::Create(TestUtils::GetTestInputFilePath("Fonts", "NotoSansTC-Regular.ttf"));
        auto& font = fontManager.GetOrCreateFont(std::move(metrics));

        // Draw a XObjectForm
        unique_ptr<PdfXObjectForm> xObjectPtr = document.CreateXObjectForm(Rect(0, 0, 720, 1280));
        PdfXObjectForm* xObject = xObjectPtr.get();

        {
            PdfPainter painter;
            painter.SetCanvas(*xObject);

            painter.GraphicsState.SetNonStrokingColor(PdfColor(0, 0, 0));
            painter.GraphicsState.SetStrokingColor(PdfColor(0, 0, 0));

            painter.TextState.SetFont(font, 12);

            painter.DrawTextMultiLine(textOver255, 0, 0, 720, 1280);

            painter.FinishDrawing();
        }

        // Draw XObjectForm to Page
        auto& pages = document.GetPages();
        auto& page = pages.CreatePage(Rect(0, 0, 720, 1280));

        {
            PdfPainter painter;
            painter.SetCanvas(page);
            painter.DrawXObject(*xObject, 0, 0, 1.0, 1.0);

            painter.FinishDrawing();
        }

        document.Save(outputFile);
    }

    {
        PdfMemDocument document;
        document.Load(outputFile);
        auto& page = document.GetPages().GetPageAt(0);
        vector<PdfTextEntry> entries;
        page.ExtractTextTo(entries);
        REQUIRE(entries.size() == 5);
        REQUIRE(entries[0].Text == "12345糟姨集鞋南槍痕痰林托入笑為潮立碰慘紡命窯舒喬檔脊吸渣誘餓躁強瓣倚扣拼襯裙凈錄釀薯憂擇十肅亭宰都愉冬乃考摟償老居題釣");
        REQUIRE(entries[1].Text == "盯侵臣騾購標搬輛映納銷蜂宋頭號鄭藝駛斥鏟遵饑絨挨草保示她房礙宜扶涼困供探濫裁鴨膏橫坦傍愧蜓山儀辜略機評疑寸浩韻挪墻含帆由");
        REQUIRE(entries[2].Text == "化里肌目淹誤匹枕浸有協斯名哥其香響逼裂油館慰七狹置露河樓弊增熱懂劇難盞拘罵撇芽胡慧關準補必舌遼晴奏愛江掏疲番走芬秩撤搭饅");
        REQUIRE(entries[3].Text == "槐伸填灣蝦載簾哄寫急病攤田惕次泡捏糧附刷李鉆解阿違嫁天塌句善訊夠衰唇險學欠堆弟貪爆徐太孤鎮膛婆褲傷謹憶鵝踢贈擔仗膀挽兄扔");
        REQUIRE(entries[4].Text == "基窩幕裹血暴米政覆柴力豎悼劫肥書翁屑");
    }
}

TEST_CASE("TestDrawTextMultipleTimes")
{
    PdfMemDocument document;
    auto font = document.GetFonts().SearchFont("Arial");
    auto& page = document.GetPages().CreatePage(PoDoFo::PdfPageSize::A4);
    for (int i = 0; i < 3; i++)
    {
        PdfPainter painter;
        painter.SetCanvas(page);
        painter.TextState.SetFont(*font, 10);
        painter.DrawText("M", 0, 0);
        painter.FinishDrawing();
    }

    PdfContent data;
    PdfContentStreamReader reader(page);
    while (reader.TryReadNext(data))
        REQUIRE((!data.HasErrors() && !data.HasWarnings()));
}

// Helper: count non-overlapping occurrences of a substring
static size_t countOccurrences(const string& haystack, const string& needle)
{
    size_t count = 0;
    size_t pos = 0;
    while ((pos = haystack.find(needle, pos)) != string::npos)
    {
        count++;
        pos += needle.length();
    }
    return count;
}

// DrawText with unencodable characters must throw without orphaning BT/q
// in the stream. Before the fix, ConvertToEncoded() was called after BT was
// already written, leaving the content stream permanently corrupted.
TEST_CASE("DrawTextExceptionSafety_StreamClean")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr());
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica, params);

    PdfPainter painter;
    painter.SetCanvas(page);
    painter.TextState.SetFont(font, 12);

    // CJK characters are outside WinAnsi — triggers PdfErrorCode::InvalidFontData
    ASSERT_THROW_WITH_ERROR_CODE(
        painter.DrawText("Hello \xe4\xb8\x96\xe7\x95\x8c", 100, 500),
        PdfErrorCode::InvalidFontData);

    painter.FinishDrawing();
    auto out = getContents(page);

    // Stream must be clean: only the FinishDrawing q/Q wrapper, no orphan BT or inner q
    REQUIRE(out == "q\nQ\n"sv);
}

// After a failed DrawText, a subsequent valid DrawText must produce a well-formed
// content stream. Before the fix, the orphaned BT from the first call would nest
// inside the second call's BT/ET block, producing invalid PDF.
TEST_CASE("DrawTextExceptionSafety_SubsequentDrawSucceeds")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr());
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica, params);

    PdfPainter painter;
    painter.SetCanvas(page);
    painter.TextState.SetFont(font, 12);

    try
    {
        painter.DrawText("Hello \xe4\xb8\x96\xe7\x95\x8c", 100, 500);
    }
    catch (const PdfError&) { }

    REQUIRE_NOTHROW(painter.DrawText("Hello", 100, 500));
    painter.FinishDrawing();
    auto out = getContents(page);

    // Every BT must have a matching ET — no orphans
    REQUIRE(countOccurrences(out, "BT") == countOccurrences(out, "ET"));
    REQUIRE(countOccurrences(out, "BT") == 1);
}

// DrawTextAligned with unencodable characters must not corrupt the stream
TEST_CASE("DrawTextAlignedExceptionSafety_StreamClean")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr());
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica, params);

    PdfPainter painter;
    painter.SetCanvas(page);
    painter.TextState.SetFont(font, 12);

    ASSERT_THROW_WITH_ERROR_CODE(
        painter.DrawTextAligned("Hello \xe4\xb8\x96\xe7\x95\x8c", 100, 500, 200,
            PdfHorizontalAlignment::Left),
        PdfErrorCode::InvalidFontData);

    painter.FinishDrawing();
    auto out = getContents(page);
    REQUIRE(out == "q\nQ\n"sv);
}

// DrawTextMultiLine with unencodable characters must not corrupt the stream
TEST_CASE("DrawTextMultiLineExceptionSafety_StreamClean")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr());
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica, params);

    PdfPainter painter;
    painter.SetCanvas(page);
    painter.TextState.SetFont(font, 12);

    ASSERT_THROW_WITH_ERROR_CODE(
        painter.DrawTextMultiLine("Hello \xe4\xb8\x96\xe7\x95\x8c", 100, 500, 200, 100),
        PdfErrorCode::InvalidFontData);

    painter.FinishDrawing();
    auto out = getContents(page);
    REQUIRE(out == "q\nQ\n"sv);
}

// TextObject.AddText with unencodable characters must not write partial operators
// to the stream. The BT block remains open (user-managed), and a subsequent valid
// AddText must succeed.
TEST_CASE("TextObjectAddTextExceptionSafety_Usable")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);

    PdfFontCreateParams params;
    params.Encoding = PdfEncoding(PdfEncodingMapFactory::GetWinAnsiEncodingInstancePtr());
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica, params);

    PdfPainter painter;
    painter.SetCanvas(page);
    painter.TextState.SetFont(font, 12);
    painter.TextObject.Begin();
    painter.TextObject.MoveTo(100, 500);

    ASSERT_THROW_WITH_ERROR_CODE(
        painter.TextObject.AddText("Hello \xe4\xb8\x96\xe7\x95\x8c"),
        PdfErrorCode::InvalidFontData);

    // After the throw, the BT is still open — user must call End() to close it.
    // A subsequent valid AddText should succeed without corrupting the stream.
    REQUIRE_NOTHROW(painter.TextObject.AddText("Hello"));
    painter.TextObject.End();
    painter.FinishDrawing();
    auto out = getContents(page);

    REQUIRE(countOccurrences(out, "BT") == countOccurrences(out, "ET"));
    REQUIRE(out.find("Hello") != string::npos);
}

TEST_CASE("TestDrawTextInvalidUtf8")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);
    auto& font = doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica);

    PdfPainter painter;
    painter.SetCanvas(page);
    painter.TextState.SetFont(font, 12);

    // A truncated sequence and a lone continuation byte
    constexpr string_view text = "Hello \xe4\xb8 \x80"sv;
    ASSERT_THROW_WITH_ERROR_CODE(painter.DrawText(text, 100, 500), PdfErrorCode::InvalidInput);
    ASSERT_THROW_WITH_ERROR_CODE(painter.DrawTextAligned(text, 100, 500, 200,
        PdfHorizontalAlignment::Left), PdfErrorCode::InvalidInput);
    ASSERT_THROW_WITH_ERROR_CODE(painter.DrawTextMultiLine(text, 100, 500, 200, 100),
        PdfErrorCode::InvalidInput);
    ASSERT_THROW_WITH_ERROR_CODE(font.GetStringLength(text, painter.TextState),
        PdfErrorCode::InvalidInput);

    painter.TextObject.Begin();
    ASSERT_THROW_WITH_ERROR_CODE(painter.TextObject.AddText(text), PdfErrorCode::InvalidInput);
    painter.TextObject.End();
    painter.FinishDrawing();
    REQUIRE(getContents(page) == "q\nBT\n/Ft0 12 Tf\nET\nQ\n"sv);
}

static void drawSample(PdfPainter& painter)
{
    painter.DrawCircle(100, 500, 20, PdfPathDrawMode::Fill);
}

void compareStreamContent(PdfObjectStream& stream, const string_view& expected)
{
    charbuff buffer;
    stream.CopyTo(buffer);
    REQUIRE(buffer == expected);
}

string getContents(const PdfPage& page)
{
    PdfCanvasInputDevice input(page);
    string ret;
    StringStreamDevice output(ret);
    input.CopyTo(output);
    return ret;
}

void drawSquareWithCross(PdfPainter& painter, double x, double y)
{
    painter.Save();
    const double SquareSize = 6;
    painter.GraphicsState.SetLineWidth(0.6);
    painter.DrawRectangle(x - SquareSize / 2, y - SquareSize / 2, SquareSize, SquareSize);

    painter.GraphicsState.SetLineWidth(0);
    painter.DrawLine(x, y - SquareSize / 2, x, y + SquareSize / 2);
    painter.DrawLine(x - SquareSize / 2, y, x + SquareSize / 2, y);
    painter.Restore();
}

TEST_CASE("TestPainterPathAddSelf")
{
    PdfPainterPath path;
    path.MoveTo(1, 2);
    for (int i = 0; i < 20; i++)
        path.AddLineTo(i * 3.5, i * 7.25);

    string content(path.GetContent());
    path.AddPath(path, false);
    REQUIRE(path.GetContent() == content + content);
}

TEST_CASE("TestPainterResetWithOpenStates")
{
    // Finishing with saved states left must clear them all and re-point the state wrappers
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);
    PdfPainter painter;
    painter.SetCanvas(page);
    painter.Save();
    painter.Save();
    painter.GraphicsState.SetLineWidth(5);
    painter.FinishDrawing();
    REQUIRE(painter.GetStateStack().GetSize() == 1);

    painter.SetCanvas(page);
    painter.GraphicsState.SetLineWidth(3);
    REQUIRE(painter.GetStateStack().Current->GraphicsState.LineWidth == 3);
    painter.FinishDrawing();
}

TEST_CASE("TestMarkedContentTagIsEscaped")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);
    PdfPainter painter;
    painter.SetCanvas(page);
    painter.DrawLine(0, 0, 10, 10);
    painter.BeginMarkedContent("a%b (c)/d");
    painter.EndMarkedContent();
    // UTF-8 tags are preserved, also with characters not in PdfDocEncoding
    painter.BeginMarkedContent("中");
    painter.EndMarkedContent();
    painter.BeginMarkedContent(PdfName("Café"));
    painter.EndMarkedContent();
    painter.FinishDrawing();

    PdfContentStreamReader reader(page);
    PdfContent content;
    vector<PdfOperator> operators;
    vector<PdfName> tags;
    while (reader.TryReadNext(content))
    {
        REQUIRE(!content.HasWarnings());
        operators.push_back(content.GetOperator());
        if (content.GetOperator() == PdfOperator::BMC)
            tags.push_back(content.GetStack()[0].GetName());
    }
    REQUIRE(tags == vector<PdfName>{ "a%b (c)/d", PdfName::FromRaw("中"sv), "Café" });
    REQUIRE(operators == vector<PdfOperator>{ PdfOperator::q, PdfOperator::m, PdfOperator::l,
        PdfOperator::S, PdfOperator::BMC, PdfOperator::EMC, PdfOperator::BMC, PdfOperator::EMC,
        PdfOperator::BMC, PdfOperator::EMC, PdfOperator::Q });
}

TEST_CASE("TestArcStartsSubpath")
{
    // Without a current point the arc must begin with m, not l
    PdfPainterPath path;
    path.AddArc(10, 20, 10, 0, numbers::pi / 2, false);
    REQUIRE(path.GetContent().substr(0, 8) == "20 20 m\n");
    REQUIRE(path.GetFirstPoint() == Vector2(20, 20));

    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(PdfPageSize::A4);
    PdfPainter painter;
    painter.SetCanvas(page);
    painter.DrawArc(10, 20, 10, 0, numbers::pi / 2, false);
    REQUIRE(painter.GetContent().substr(0, 8) == "20 20 m\n");
    painter.FinishDrawing();
}

TEST_CASE("TestClosedShapesFirstPoint")
{
    PdfPainterPath path;
    path.AddCircle(100, 100, 50);
    REQUIRE(path.GetFirstPoint() == Vector2(150, 100));

    path.Reset();
    path.AddEllipse(100, 100, 80, 40);
    REQUIRE(path.GetFirstPoint() == Vector2(100, 120));

    path.Reset();
    path.AddRectangle(100, 100, 80, 40, 10, 10);
    REQUIRE(path.GetFirstPoint() == Vector2(110, 100));

    path.Reset();
    path.AddRectangle(Rect(100, 100, 80, 40));
    REQUIRE(path.GetFirstPoint() == Vector2(100, 100));
}

TEST_CASE("TestCloseMultipleSubpaths")
{
    PdfPainterPath path;
    path.MoveTo(0, 0);
    path.AddLineTo(50, 0);
    path.MoveTo(100, 100);
    path.AddLineTo(150, 100);

    PdfPainterPath path2;
    path2.MoveTo(10, 10);
    path2.AddPath(path, false);

    path.Close();
    REQUIRE(path.GetCurrentPoint() == Vector2(100, 100));
    REQUIRE(path.GetFirstPoint() == Vector2(0, 0));

    path2.Close();
    REQUIRE(path2.GetCurrentPoint() == Vector2(100, 100));
    REQUIRE(path2.GetFirstPoint() == Vector2(10, 10));
}

TEST_CASE("TestArcDirection")
{
    PdfMemDocument doc;
    auto& page = doc.GetPages().CreatePage(Rect(0, 0, 500, 200));
    PdfPainter painter;
    painter.SetCanvas(page);
    painter.TextState.SetFont(doc.GetFonts().GetStandard14Font(PdfStandard14FontType::Helvetica), 10);
    auto nextColumn = Matrix::CreateTranslation(Vector2(150, 0));

    // Both arcs end at pi/2, going around in opposite directions
    PdfPainterPath path;
    path.AddArc(100, 100, 50, 0, numbers::pi / 2, false);
    REQUIRE(path.GetContent() == R"(150 100 m
150 127.614237 127.614237 150 100 150 c
)");
    painter.DrawPath(path);
    painter.DrawText("0 to 90, counterclockwise", 45, 25);

    path.Reset();
    path.AddArc(100, 100, 50, 0, numbers::pi / 2, true);
    REQUIRE(path.GetContent() == R"(150 100 m
150 72.385763 127.614237 50 100 50 c
72.385763 50 50 72.385763 50 100 c
50 127.614237 72.385763 150 100 150 c
)");
    painter.GraphicsState.ConcatenateTransformationMatrix(nextColumn);
    painter.DrawPath(path);
    painter.DrawText("0 to 90, clockwise", 60, 25);

    // A full circle
    path.Reset();
    path.AddArc(100, 100, 50, 0, 2 * numbers::pi, false);
    REQUIRE(path.GetContent() == R"(150 100 m
150 127.614237 127.614237 150 100 150 c
72.385763 150 50 127.614237 50 100 c
50 72.385763 72.385763 50 100 50 c
127.614237 50 150 72.385763 150 100 c
)");
    painter.GraphicsState.ConcatenateTransformationMatrix(nextColumn);
    painter.DrawPath(path);
    painter.DrawText("0 to 360, counterclockwise", 40, 25);

    painter.FinishDrawing();
    doc.Save(TestUtils::GetTestOutputFilePath("TestArcDirection.pdf"));
}

TEST_CASE("TestArcNegligibleAngle")
{
    // The angles differ only by rounding
    PdfPainterPath path;
    path.AddArc(100, 100, 50, 0.1 + 0.2, 0.3, true);
    REQUIRE(path.GetContent() == "147.766824 114.77601 m\n");
}

TEST_CASE("TestPainterPathArcZeroRadius")
{
    PdfPainterPath path;
    path.MoveTo(10, 20);
    path.AddArc(10, 20, 0, 0, 1, false);
    REQUIRE(path.GetContent() == "10 20 m\n10 20 l\n10 20 10 20 10 20 c\n");
}

TEST_CASE("TestPainterPathArcToDegenerate")
{
    // Like HTML5 canvas arcTo(), draw a line to (x1, y1) when no arc is defined
    PdfPainterPath path;
    path.MoveTo(0, 0);
    path.AddArcTo(0, 0, 10, 10, 5);
    path.AddArcTo(10, 10, 10, 10, 5);
    path.AddArcTo(20, 20, 30, 30, 5);
    path.AddArcTo(40, 20, 50, 10, 0);
    REQUIRE(path.GetContent() == "0 0 m\n0 0 l\n10 10 l\n20 20 l\n40 20 l\n");
    REQUIRE(path.GetCurrentPoint() == Vector2(40, 20));
}

TEST_CASE("TestPainterPathArcToCollinearRounded")
{
    // The points are collinear, but not exactly because of rounding
    PdfPainterPath path;
    path.MoveTo(0, 0);
    path.AddArcTo(10.1, 20.3, 30.3, 60.9, 5);
    REQUIRE(path.GetContent() == "0 0 m\n10.1 20.3 l\n");
}

TEST_CASE("TestPainterPathArcToRadius")
{
    // Sharp corner: the arc has center (60, 120) and radius 20
    PdfPainterPath path;
    path.MoveTo(0, 100);
    path.AddArcTo(100, 100, 70, 140, 20);
    REQUIRE(path.GetContent() == "0 100 m\n60 100 l\n76.480906 100 85.888544 118.815275 76 132 c\n");

    // Wide corner: the arc has center (90, 120) and radius 20
    path.Reset();
    path.MoveTo(0, 100);
    path.AddArcTo(100, 100, 130, 140, 20);
    REQUIRE(path.GetContent() == "0 100 m\n90 100 l\n96.295146 100 102.222912 102.963883 106 108 c\n");
}
