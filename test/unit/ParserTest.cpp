// SPDX-FileCopyrightText: 2007 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2021 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: MIT-0

/*
    Notes:

    1) out of memory tests don't run if Address Sanitizer (ASAN) is enabled because
       ASAN terminates the unit test process the first time it attempts to allocate
       too much memory (so running the tests with and without ASAN is recommended)

    2) PoDoFo log warnings about inconsistencies or values out of range are expected
       because the tests are supplying invalid values to check PoDoFo behaves correctly
       in those situations
*/

#include <limits>
#include <sstream>

#include <PdfTest.h>
#include <podofo/private/PdfParser.h>

using namespace std;
using namespace PoDoFo;

static string generateXRefEntries(size_t count);
static bool canOutOfMemoryKillUnitTests();
static size_t getStackOverflowDepth();
static string generateNestedOutlinesPdf(bool includePages);

// this value is from Table C.1 in Appendix C.2 Architectural Limits in PDF 32000-1:2008
// on 32-bit systems sizeof(PdfParser::TXRefEntry)=16 => max size of m_offsets=16*8,388,607 = 134 MB
// on 64-bit systems sizeof(PdfParser::TXRefEntry)=24 => max size of m_offsets=16*8,388,607 = 201 MB
constexpr unsigned maxNumberOfIndirectObjects = 8388607;

namespace PoDoFo
{
    class PdfParserTest : public PdfParser
    {
    public:
        PdfParserTest(PdfIndirectObjectList& objectList, string buff)
            : PdfParser(objectList), m_buffer(std::move(buff)), m_device(new SpanStreamDevice(m_buffer))
        {
        }

        static void TestReadXRefContents();
        static void TestMaxObjectCount();
        static void TestReadXRefStreamContents();
        static void TestReadObjects();
        static void TestIsPdfFile();
        static void TestNestedArrays();
        static void TestNestedDictionaries();
        static void TestInvalidXRefEntries();
        static void TestCollectGarbageMissingObjectStream();

        void ReadXRefContents(size_t offset, bool skipFollowPrevious)
        {
            PdfParser::ReadXRefContents(*m_device, offset, skipFollowPrevious);
        }

        void ReadXRefSubsection(int64_t firstObject, int64_t objectCount)
        {
            PdfParser::ReadXRefSubsection(*m_device, firstObject, objectCount);
        }

        void ReadXRefStreamContents(size_t offset, bool skipFollowPrevious)
        {
            nullable<size_t> prevOffset;
            PdfParser::ReadXRefStreamContents(*m_device, offset, prevOffset);
            if (!skipFollowPrevious && prevOffset != nullptr)
                PdfParser::ReadXRefContents(*m_device, *prevOffset, false);
        }

        void ReadDocumentStructure()
        {
            PdfParser::ReadDocumentStructure(*m_device);
        }

        void ReadObjects()
        {
            PdfParser::ReadObjectEntries(*m_device);
        }

        void ReadHeader()
        {
            PdfParser::ReadHeader(*m_device);
        }

        void ReadObjectsInternal()
        {
            PdfParser::ReadObjectsInternal(*m_device);
        }

        const shared_ptr<InputStreamDevice>& GetDevice() { return m_device; }

    private:
        static void testReadXRefSubsection();

    private:
        string m_buffer;
        shared_ptr<InputStreamDevice> m_device;
    };
}

METHOD_AS_TEST_CASE(PdfParserTest::TestReadXRefContents, "TestReadXRefContents");
METHOD_AS_TEST_CASE(PdfParserTest::TestMaxObjectCount, "TestMaxObjectCount");
METHOD_AS_TEST_CASE(PdfParserTest::TestReadXRefStreamContents, "TestReadXRefStreamContents");
METHOD_AS_TEST_CASE(PdfParserTest::TestIsPdfFile, "TestIsPdfFile");
METHOD_AS_TEST_CASE(PdfParserTest::TestNestedArrays, "TestNestedArrays");
METHOD_AS_TEST_CASE(PdfParserTest::TestNestedDictionaries, "TestNestedDictionaries");
METHOD_AS_TEST_CASE(PdfParserTest::TestInvalidXRefEntries, "TestInvalidXRefEntries");
METHOD_AS_TEST_CASE(PdfParserTest::TestCollectGarbageMissingObjectStream, "TestCollectGarbageMissingObjectStream");

TEST_CASE("TestRemoveStream")
{
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TestImage1.pdf"));
    auto& page = doc.GetPages().GetPageAt(0);
    auto& resources = page.GetResources();
    auto& imageObj = *resources.GetResource(PdfResourceType::XObject, "XOb5");
    REQUIRE(imageObj.HasStream());
    (void)imageObj.MustGetStream();
    REQUIRE(!imageObj.IsDirty());
    imageObj.RemoveStream();
    REQUIRE(imageObj.IsDirty());
    REQUIRE(!imageObj.HasStream());
}

TEST_CASE("TestXRefRecovery1")
{
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TestXRefRecovery1.pdf"));

    auto testDoc = [](PdfDocument& doc) {
        auto& page = doc.GetPages().GetPageAt(0);
        vector<PdfTextEntry> entries;
        page.ExtractTextTo(entries);

        REQUIRE(entries[0].Text == "Hello world");
        ASSERT_EQUAL(entries[0].X, 148.90299999999999);
        ASSERT_EQUAL(entries[0].Y, 722.75699999999995);
        ASSERT_EQUAL(entries[0].Length, 57.372);
    };

    testDoc(doc);
    doc.Save(TestUtils::GetTestOutputFilePath("TestXRefRecovery1.pdf"));
    doc.Load(TestUtils::GetTestOutputFilePath("TestXRefRecovery1.pdf"));
    testDoc(doc);
}

TEST_CASE("TestXRefRecovery2")
{
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TestXRefRecovery2.pdf"));

    auto testDoc = [](PdfDocument& doc) {
        auto& page = doc.GetPages().GetPageAt(0);
        vector<PdfTextEntry> entries;
        page.ExtractTextTo(entries);

        REQUIRE(entries[0].Text == "PDF:B");
        ASSERT_EQUAL(entries[0].X, 56.799999999999997);
        ASSERT_EQUAL(entries[0].Y, 724.60000000000002);
        ASSERT_EQUAL(entries[0].Length, 33.324000000000005);

        auto& obj = doc.GetObjects().MustGetObject(PdfReference(9, 0));
        unique_ptr<PdfImage> image;
        REQUIRE(PdfImage::TryCreateFromObject(obj, image));
        REQUIRE(image->GetWidth() == 156);
        REQUIRE(image->GetHeight() == 140);
    };

    testDoc(doc);
    doc.Save(TestUtils::GetTestOutputFilePath("TestXRefRecovery2.pdf"));
    doc.Load(TestUtils::GetTestOutputFilePath("TestXRefRecovery2.pdf"));
    testDoc(doc);
}

void PdfParserTest::TestMaxObjectCount()
{
    PdfCommon::SetMaxObjectCount(numeric_limits<unsigned short>::max());
    testReadXRefSubsection();

    PdfCommon::SetMaxObjectCount(maxNumberOfIndirectObjects);
    testReadXRefSubsection();
}

void PdfParserTest::TestReadXRefContents()
{
    try
    {
        // generate an xref section
        // xref
        // 0 3
        // 0000000000 65535 f 
        // 0000000018 00000 n 
        // 0000000077 00000 n
        // trailer << /Root 1 0 R /Size 3 >>
        // startxref
        // 0
        // %%EOF
        ostringstream oss;
        oss << "xref\r\n0 3\r\n";
        oss << generateXRefEntries(3);
        oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
        oss << "startxref 0\r\n";
        oss << "%EOF";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, oss.str());
        parser.ReadXRefContents(0, false);
        // expected to succeed
    }
    catch (PdfError&)
    {
        FAIL("Should not throw PdfError");
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    try
    {
        // generate an xref section with missing xref entries
        // xref
        // 0 3
        // 0000000000 65535 f 
        // 0000000018 00000 n 
        // 
        // trailer << /Root 1 0 R /Size 3 >>
        // startxref
        // 0
        // %%EOF        
        ostringstream oss;
        oss << "xref\r\n0 3\r\n";
        oss << generateXRefEntries(2); // 2 entries supplied, but expecting 3 entries
        oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
        oss << "startxref 0\r\n";
        oss << "%EOF";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, oss.str());
        parser.ReadXRefContents(0, false);
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidTrailer);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    try
    {
        // TODO malformed entries are not detected
        // generate an xref section with badly formed xref entries
        // xref
        // 0 3        
        // 000000000 65535
        // 00000000065535 x
        // 0000000
        // 0000000018 00000 n
        // 0000000077 00000 n        
        // trailer << /Root 1 0 R /Size 3 >>
        // startxref
        // 0
        // %%EOF
        ostringstream oss;
        oss << "xref\r\n0 5\r\n";
        oss << "000000000 65535\r\n";
        oss << "00000000065535 x\r\n";
        oss << "0000000\r\n";
        oss << generateXRefEntries(2);
        oss << "trailer << /Root 1 0 R /Size 5 >>\r\n";
        oss << "startxref 0\r\n";
        oss << "%EOF";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, oss.str());
        parser.ReadXRefContents(0, false);
        // succeeds reading badly formed xref entries  - should it?
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidTrailer);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // CVE-2017-8053 ReadXRefContents and ReadXRefStreamContents are mutually recursive   
    // and can cause stack overflow

    try
    {
        // generate an xref section and one XRef stream that references itself
        // via the /Prev entry (but use a slightly lower offset by linking to
        // whitespace discarded by the tokenizer just before the xref section)
        // xref
        // 0 1
        // 000000000 65535
        // 2 0 obj << /Type XRef /Prev offsetXrefStmObj2 >> stream ... endstream
        // trailer << /Root 1 0 R /Size 3 >>
        // startxref
        // offsetXrefStmObj2
        // %%EOF
        ostringstream oss;

        // object stream contents - length excludes trailing whitespace
        string streamContents =
            "01 0E8A 0\r\n"
            "02 0002 00\r\n";
        size_t streamContentsLength = streamContents.size() - strlen("\r\n");

        // xref section at offset 0
        //size_t offsetXref = 0;
        oss << "xref\r\n0 1\r\n";
        oss << generateXRefEntries(1);

        // XRef stream at offsetXrefStm1, but any /Prev entries pointing to any offset between
        // offsetXrefStm1Whitespace and offsetXrefStm1 point to the same /Prev section
        // because the PDF processing model says tokenizer must discard whitespace and comments
        size_t offsetXrefStm1Whitespace = oss.str().length();
        oss << "    \r\n";
        oss << "% comments and leading white space are ignored - see PdfTokenizer::GetNextToken\r\n";
        size_t offsetXrefStm1 = oss.str().length();
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << streamContentsLength << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 3 ";
        oss << "/Prev " << offsetXrefStm1Whitespace << " ";     // xref /Prev offset points back to start of this stream object
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        oss << streamContents;
        oss << "endstream\r\n";
        oss << "endobj\r\n";

        oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
        oss << "startxref " << offsetXrefStm1 << "\r\n";
        oss << "%EOF";

        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, oss.str());
        parser.ReadXRefContents(offsetXrefStm1, false);
        // succeeds in current code - should it?
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    try
    {
        // generate an xref section and two XRef streams that reference each other
        // via the /Prev entry
        // xref
        // 0 1
        // 000000000 65535
        // 2 0 obj << /Type XRef /Prev offsetXrefStmObj3 >> stream ...  endstream
        // 3 0 obj << /Type XRef /Prev offsetXrefStmObj2 >> stream ...  endstream
        // trailer << /Root 1 0 R /Size 3 >>
        // startxref
        // offsetXrefStmObj2
        // %%EOF
        ostringstream oss;

        // object stream contents - length excludes trailing whitespace
        string streamContents =
            "01 0E8A 0\r\n"
            "02 0002 00\r\n";
        size_t streamContentsLength = streamContents.size() - strlen("\r\n");

        // xref section at offset 0
        //size_t offsetXref = 0;
        oss << "xref\r\n0 1\r\n";
        oss << generateXRefEntries(1);

        // xrefstm at offsetXrefStm1
        size_t offsetXrefStm1 = oss.str().length();
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << streamContentsLength << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 3 ";
        oss << "/Prev 185 ";     // xref stream 1 sets xref stream 2 as previous in chain
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        oss << streamContents;
        oss << "endstream\r\n";
        oss << "endobj\r\n";

        // xrefstm at offsetXrefStm2
        size_t offsetXrefStm2 = oss.str().length();
        REQUIRE(offsetXrefStm2 == 185); // hard-coded in /Prev entry in XrefStm1 above
        oss << "3 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << streamContentsLength << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 3 ";
        oss << "/Prev " << offsetXrefStm1 << " ";     // xref stream 2 sets xref stream 1 as previous in chain
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        oss << streamContents;
        oss << "endstream\r\n";
        oss << "endobj\r\n";

        oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
        oss << "startxref " << offsetXrefStm2 << "\r\n";
        oss << "%EOF";

        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, oss.str());
        parser.ReadXRefContents(offsetXrefStm2, false);
        // succeeds in current code - should it?
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    try
    {
        // generate an xref section and lots of XRef streams without loops but reference 
        // the previous stream via the /Prev entry
        // xref
        // 0 1
        // 000000000 65535
        // 2 0 obj << /Type XRef >> stream ...  endstream
        // 3 0 obj << /Type XRef /Prev offsetStreamObj(2) >> stream ...  endstream
        // 4 0 obj << /Type XRef /Prev offsetStreamObj(3) >> stream ...  endstream
        // ...
        // N 0 obj << /Type XRef /Prev offsetStreamObj(N-1) >> stream ...  endstream
        // trailer << /Root 1 0 R /Size 3 >>
        // startxref
        // offsetStreamObj(N)
        // %%EOF
        ostringstream oss;
        size_t prevOffset = 0;
        size_t currentOffset = 0;

        // object stream contents - length excludes trailing whitespace
        string streamContents =
            "01 0E8A 0\r\n"
            "02 0002 00\r\n";
        size_t streamContentsLength = streamContents.size() - strlen("\r\n");

        // xref section at offset 0
        //size_t offsetXref = 0;
        oss << "xref\r\n0 1\r\n";
        oss << generateXRefEntries(1);

        // this caused stack overflow on macOS 64-bit with around 3000 streams
        // and on Windows 32-bit with around 1000 streams

        constexpr size_t maxXrefStreams = 10000;
        for (size_t i = 0; i < maxXrefStreams; i++)
        {
            size_t objNo = i + 2;

            // xrefstm at currentOffset linked back to stream at prevOffset
            prevOffset = currentOffset;
            currentOffset = oss.str().length();
            oss << objNo << " 0 obj ";
            oss << "<< /Type /XRef ";
            oss << "/Length " << streamContentsLength << " ";
            oss << "/Index [2 2] ";
            oss << "/Size 3 ";
            if (prevOffset > 0)
                oss << "/Prev " << prevOffset << " ";
            oss << "/W [1 2 1] ";
            oss << "/Filter /ASCIIHexDecode ";
            oss << ">>\r\n";
            oss << "stream\r\n";
            oss << streamContents;
            oss << "endstream\r\n";
            oss << "endobj\r\n";
        }

        oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
        oss << "startxref " << currentOffset << "\r\n";
        oss << "%EOF";

        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, oss.str());
        parser.ReadXRefContents(currentOffset, false);
        // succeeds in current code - should it?
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }
}

void PdfParserTest::testReadXRefSubsection()
{
    int64_t firstObject = 0;
    int64_t objectCount = 0;

    // TODO does ReadXRefSubsection with objectCount = 0 make sense ???

    // CVE-2017-5855 m_offsets.resize() NULL ptr read
    // CVE-2017-6844 m_offsets.resize() buffer overwrite 
    // false positives due to AFL setting allocator_may_return_null=1 which causes
    // ASAN to return NULL instead of throwing bad_alloc for out-of-memory conditions
    // https://github.com/mirrorer/afl/blob/master/docs/env_variables.txt#L248
    // https://github.com/google/sanitizers/issues/295#issuecomment-234273218 
    // the test for CVE-2018-5296 below checks that PoDoFo restricts allocations

    // CVE-2018-5296 m_offsets.resize() malloc failure when large size specified
    // check PoDoFo throws PdfError and not anything derived from exception
    // check PoDoFo can't allocate unrestricted amounts of memory

    if (PdfCommon::GetMaxObjectCount() <= maxNumberOfIndirectObjects)
    {
        try
        {
            string strInput = generateXRefEntries(PdfCommon::GetMaxObjectCount());
            PdfIndirectObjectList objects;
            PdfParserTest parser(objects, strInput);
            firstObject = 0;
            objectCount = PdfCommon::GetMaxObjectCount();
            parser.ReadXRefSubsection(firstObject, objectCount);
            // expected to succeed
        }
        catch (PdfError&)
        {
            FAIL("should not throw PdfError");
        }
        catch (exception&)
        {
            FAIL("Unexpected exception type");
        }
    }
    else
    {
        // test has been called from testMaxObjectCount with PdfCommon::SetMaxObjectCount()
        // set to a large value (large allocs are tested in address space tests below)
    }

    // don't run the following test if PdfCommon::GetMaxObjectCount()+1 will overflow
    // in the numXRefEntries calculation below (otherwise we get an ASAN error)
    if (PdfCommon::GetMaxObjectCount() < numeric_limits<unsigned>::max())
    {
        // don't generate xrefs for high values of GetMaxObjectCount() e.g. don't try to generate 2**63 xrefs
        unsigned numXRefEntries = std::min(maxNumberOfIndirectObjects + 1, PdfCommon::GetMaxObjectCount() + 1);

        try
        {
            string strInput = generateXRefEntries(numXRefEntries);
            PdfIndirectObjectList objects;
            PdfParserTest parser(objects, strInput);
            firstObject = 0;
            objectCount = (int64_t)PdfCommon::GetMaxObjectCount() + 1;
            parser.ReadXRefSubsection(firstObject, objectCount);
            FAIL("PdfError not thrown");
        }
        catch (PdfError& error)
        {
            REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
        }
        catch (exception&)
        {
            FAIL("Wrong exception type");
        }
    }

    // CVE-2018-5296 try to allocate more than address space size 
    // should throw a bad_length exception in STL which is rethrown as a PdfError
    try
    {
        // this attempts to allocate numeric_limits<size_t>::max()/2 * sizeof(TXRefEntry)
        // on 32-bit systems this allocates 2**31 * sizeof(TXRefEntry) = 2**31 * 16 (larger than 32-bit address space)
        // on LP64 (macOS,*nix) systems this allocates 2**63 * sizeof(TXRefEntry) = 2**63 * 24 (larger than 64-bit address space)
        // on LLP64 (Win64) systems this allocates 2**31 * sizeof(TXRefEntry) = 2**31 * 16 (smaller than 64-bit address space)
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = 1;
        objectCount = numeric_limits<size_t>::max() / 2 - 1;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        // if objectCount > PdfCommon::GetMaxObjectCount() then we'll see PdfErrorCode::InvalidXRef
        // otherwise we'll see PdfErrorCode::ValueOutOfRange or PdfErrorCode::OutOfMemory (see testMaxObjectCount)
        REQUIRE((error.GetCode() == PdfErrorCode::InvalidXRef
            || error.GetCode() == PdfErrorCode::ValueOutOfRange
            || error.GetCode() == PdfErrorCode::OutOfMemory));
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2018-5296 try to allocate 95% of VM address space size (which should always fail)
    if (!canOutOfMemoryKillUnitTests())
    {
        constexpr size_t maxObjects = numeric_limits<size_t>::max() / sizeof(PdfXRefEntry) / 100 * 95;

        try
        {
            string strInput = " ";
            PdfIndirectObjectList objects;
            PdfParserTest parser(objects, strInput);
            firstObject = 1;
            objectCount = maxObjects;
            parser.ReadXRefSubsection(firstObject, objectCount);
            FAIL("PdfError not thrown");
        }
        catch (PdfError& error)
        {
            if (maxObjects >= (size_t)PdfCommon::GetMaxObjectCount())
                REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
            else
                REQUIRE(error.GetCode() == PdfErrorCode::OutOfMemory);
        }
        catch (exception&)
        {
            FAIL("Wrong exception type");
        }
    }

    // CVE-2015-8981 happens because this->GetNextNumber() can return negative numbers 
    // in range (LONG_MIN to LONG_MAX) so the xref section below causes a buffer underflow
    // because m_offsets[-5].bParsed is set to true when first entry is read
    // NOTE: vector operator[] is not bounds checked

    // xref
    // -5 5
    // 0000000000 65535 f 
    // 0000000018 00000 n 
    // 0000000077 00000 n 
    // 0000000178 00000 n 
    // 0000000457 00000 n 
    // trailer
    // <<  /Root 1 0 R
    //    /Size 5
    //>>
    // startxref
    // 565
    // %%EOF

    try
    {
        string strInput = "0000000000 65535 f\r\n";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = -5LL;
        objectCount = 5;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE((error.GetCode() == PdfErrorCode::InvalidXRef || error.GetCode() == PdfErrorCode::InvalidXRef));
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2015-8981 can also happen due to integer overflow in firstObject+objectCount
    // in the example below 2147483647=0x7FFF, so 0x7FFF + 0x7FFF = 0XFFFE = -2 on a 32-bit system
    // which means m_offsets.size()=5 because m_offsets.resize() is never called and 
    // m_offsets[2147483647].bParsed is set to true when first entry is read
    // NOTE: vector operator[] is not bounds checked

    // 2147483647 2147483647 
    // 0000000000 65535 f 
    // 0000000018 00000 n 
    // 0000000077 00000 n 
    // 0000000178 00000 n 
    // 0000000457 00000 n 
    // trailer
    // <<  /Root 1 0 R
    //    /Size 5
    //>>
    // startxref
    // 565
    // %%EOF

    try
    {
        string strInput = "0000000000 65535 f\r\n";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = numeric_limits<unsigned>::max();
        objectCount = numeric_limits<unsigned>::max();
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    try
    {
        string strInput = "0000000000 65535 f\r\n";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = numeric_limits<int64_t>::max();
        objectCount = numeric_limits<int64_t>::max();
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // test for integer overflows in ReadXRefSubsection (CVE-2017-5853) which caused
    // wrong buffer size to be calculated and then triggered buffer overflow (CVE-2017-6844)   
    // the overflow checks in ReadXRefSubsection depend on the value returned by GetMaxObjectCount
    // if the value changes these checks need looked at again
    REQUIRE(PdfCommon::GetMaxObjectCount() <= numeric_limits<unsigned>::max());

    // test CVE-2017-5853 signed integer overflow in firstObject + objectCount
    // CVE-2017-5853 1.1 - firstObject < 0
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = -1LL;
        objectCount = 1;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRef);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 1.2 - firstObject = min value of unsigned
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = numeric_limits<unsigned>::min();
        objectCount = 1;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::UnexpectedEOF);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 1.3 - firstObject = min value of int64_t
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = numeric_limits<int64_t>::min();
        objectCount = 1;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRef);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 1.4 - firstObject = min value of size_t is zero (size_t is unsigned)
    // and zero is a valid value for firstObject

    // CVE-2017-5853 1.5 - firstObject = max value of unsigned
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = numeric_limits<unsigned>::max();
        objectCount = 1;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 1.6 - firstObject = max value of int64_t
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = numeric_limits<int64_t>::max();
        objectCount = 1;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 1.7 - firstObject = max value of size_t
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = numeric_limits<size_t>::max();
        objectCount = 1;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRef);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 1.8 - firstObject = PdfCommon::GetMaxObjectCount()
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        REQUIRE(PdfCommon::GetMaxObjectCount() > 0);
        firstObject = PdfCommon::GetMaxObjectCount();
        objectCount = 1;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 2.1 - objectCount < 0
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = 1;
        objectCount = -1LL;
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRef);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 2.2 - objectCount = min value of int
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = 1;
        objectCount = numeric_limits<int>::min();
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRef);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 2.3 - objectCount = min value of int64_t
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = 1;
        objectCount = numeric_limits<int64_t>::min();
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRef);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 2.4 - objectCount = min value of size_t is zero (size_t is unsigned)
    // and zero is a valid value for firstObject
    // TODO

    // CVE-2017-5853 2.5 - objectCount = max value of unsigned
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = 1;
        objectCount = numeric_limits<unsigned>::max();
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 2.6 - objectCount = max value of int64_t
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = 1;
        objectCount = numeric_limits<int64_t>::max();
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 2.7 - objectCount = max value of size_t
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = 1;
        objectCount = numeric_limits<size_t>::max();
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRef);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 2.8 - objectCount = PdfCommon::GetMaxObjectCount()
    try
    {
        string strInput = " ";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        firstObject = 1;
        objectCount = PdfCommon::GetMaxObjectCount();
        parser.ReadXRefSubsection(firstObject, objectCount);
        FAIL("PdfError not thrown");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::ValueOutOfRange);
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    // CVE-2017-5853 2.9 - finally - loop through a set of interesting bit patterns
    static uint64_t s_values[] =
    {
        //(1ull << 64) - 1,
        //(1ull << 64),
        //(1ull << 64) + 1,
        (1ull << 63) - 1,
        (1ull << 63),
        (1ull << 63) + 1,
        (1ull << 62) - 1,
        (1ull << 62),
        (1ull << 62) + 1,

        (1ull << 49) - 1,
        (1ull << 49),
        (1ull << 49) + 1,
        (1ull << 48) - 1,
        (1ull << 48),
        (1ull << 48) + 1,
        (1ull << 47) - 1,
        (1ull << 47),
        (1ull << 47) + 1,

        (1ull << 33) - 1,
        (1ull << 33),
        (1ull << 33) + 1,
        (1ull << 32) - 1,
        (1ull << 32),
        (1ull << 32) + 1,
        (1ull << 31) - 1,
        (1ull << 31),
        (1ull << 31) + 1,

        (1ull << 25) - 1,
        (1ull << 33),
        (1ull << 33) + 1,
        (1ull << 24) - 1,
        (1ull << 24),
        (1ull << 24) + 1,
        (1ull << 31) - 1,
        (1ull << 31),
        (1ull << 31) + 1,

        (1ull << 17) - 1,
        (1ull << 17),
        (1ull << 17) + 1,
        (1ull << 16) - 1,
        (1ull << 16),
        (1ull << 16) + 1,
        (1ull << 15) - 1,
        (1ull << 15),
        (1ull << 15) + 1,

        (uint64_t)-1,
        0,
        1
    };
    constexpr size_t numValues = sizeof(s_values) / sizeof(s_values[0]);

    for (size_t i = 0; i < numValues; i++)
    {
        for (size_t j = 0; j < numValues; j++)
        {
            try
            {
                string strInput = " ";
                PdfIndirectObjectList objects;
                PdfParserTest parser(objects, strInput);
                firstObject = s_values[i];
                objectCount = s_values[j];

                if (canOutOfMemoryKillUnitTests() && (firstObject > maxNumberOfIndirectObjects || objectCount > maxNumberOfIndirectObjects))
                {
                    // can't call this in test environments where an out-of-memory condition terminates
                    // unit test process before all tests have run (e.g. AddressSanitizer)
                }
                else
                {
                    parser.ReadXRefSubsection(firstObject, objectCount);
                    // some combinations of firstObject/objectCount from s_values are legal - so we expect to reach here sometimes
                }
            }
            catch (PdfError& error)
            {
                // other combinations of firstObject/objectCount from s_values are illegal 
                // if we reach here it should be an invalid xref value of some type
                REQUIRE((error.GetCode() == PdfErrorCode::InvalidXRef || error.GetCode() == PdfErrorCode::ValueOutOfRange
                    || error.GetCode() == PdfErrorCode::UnexpectedEOF
                    || error.GetCode() == PdfErrorCode::OutOfMemory));
            }
            catch (exception&)
            {
                // and should never reach here
                FAIL("Wrong exception type");
            }
        }
    }
}

void PdfParserTest::TestReadXRefStreamContents()
{
    // test valid stream
    try
    {
        // generate an XRef stream with valid /W values
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        // XRef stream with 5 entries
        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = oss.str().length();
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 5 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, oss.str());
        parser.ReadXRefStreamContents(offsetXRefObject, false);
        // should succeed
    }
    catch (PdfError&)
    {
        FAIL("Unexpected PdfError");
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // CVE-2018-5295: integer overflow caused by checking sum of /W entry values /W [ 1 2 9223372036854775807 ]
    // see https://bugzilla.redhat.com/show_bug.cgi?id=1531897 (/W values used were extracted from PoC file)
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        // XRef stream
        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 5 ";
        oss << "/W [ 1 2 9223372036854775807 ] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // check /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        // Parse a doc using XRef stream with invalid /W entries
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // CVE-2017-8787: heap based overflow caused by unchecked /W entry values /W [ 1 -4 2 ]
    // see https://bugs.debian.org/cgi-bin/bugreport.cgi?bug=861738 for value of /W array
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        // XRef stream
        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 5 ";
        oss << "/W [ 1 -4 2 ] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // check /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        // Parse a doc using XRef stream with invalid /W entries
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // /W entry values /W [ 4095 1 1 ] for data in form 02 0002 00 (doesn't match size of entry)
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        // XRef stream
        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 5 ";
        oss << "/W [ 4095 1 1 ] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE((offsetEndstream - offsetStream - strlen("\r\n")) == lengthXRefObject); // check /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        // Parse a doc using XRef stream with invalid /W entries
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // /W entry values /W [ 4 4 4 ] for data in form 02 0002 00 (doesn't match size of entry)
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        // XRef stream
        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 5 ";
        oss << "/W [ 4 4 4 ] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // check /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        // Parse a doc using XRef stream with invalid /W entries
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // /W entry values /W [ 1 4 4 ] (size=9) for data 01 0E8A 0\r\n02 0002 00\r\n (size=8 bytes)
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        // XRef stream
        size_t lengthXRefObject = 22;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 2 ";
        oss << "/W [ 1 4 4 ] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // check /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        // Parse a doc using XRef stream with invalid /W entries
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        size_t lengthXRefObject = 22;
        oss << "%PDF-1.4\r\n";
        oss << "1 0 obj\r\n";
        // The catalog needs a /Pages key to pass PdfParser catalog validation
        oss << "<< /Pages 1 0 R >>\r\n";
        oss << "endobj\r\n";
        size_t offsetXRefObject = oss.str().length();
        oss << "2 0 obj\r\n";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [1 2] ";
        oss << "/Root 1 0 R ";
        oss << "/Size 3 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 000A 00\r\n";
        oss << "01 001A 00\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        doc.Load(device);
    }
    catch (PdfError&)
    {
        FAIL("Unexpected PdfError");
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // XRef stream with 5 entries but /Size 2 specified
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 10 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "01 0002 00\r\n";
        oss << "01 0002 01\r\n";
        oss << "01 0002 02\r\n";
        oss << "01 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        (void)error;
        // FIXME We should throw on exact error
        //REQUIRE(error.GetError() == PdfErrorCode::NoXRef);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // XRef stream with 5 entries but /Size 10 specified
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 10 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "01 0002 00\r\n";
        oss << "01 0002 01\r\n";
        oss << "01 0002 02\r\n";
        oss << "01 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        (void)error;
        // FIXME We should throw on exact error
        //REQUIRE(error.GetError() == PdfErrorCode::NoXRef);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // XRef stream with /Index [0 0] array
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [0 0] ";
        oss << "/Size 5 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        (void)error;
        // FIXME We should throw on exact error
        //REQUIRE(error.GetError() == PdfErrorCode::NoXRef);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // XRef stream with /Index [-1 -1] array
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [-1 -1] ";
        oss << "/Size 5 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        (void)error;
        // FIXME We should throw on exact error
        //REQUIRE(error.GetError() == PdfErrorCode::NoXRef);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // XRef stream with /Index array with no entries
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [ ] ";
        oss << "/Size 5 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        (void)error;
        // FIXME We should throw on exact error
        //REQUIRE(error.GetError() == PdfErrorCode::NoXRef);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // XRef stream with /Index array with 3 entries
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2 2] ";
        oss << "/Size 5 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }

    // XRef stream with /Index array with 22 entries
    try
    {
        ostringstream oss;
        size_t offsetStream;
        size_t offsetEndstream;

        size_t lengthXRefObject = 58;
        size_t offsetXRefObject = 10;
        oss << "%PDF-1.4\r\n";
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22] ";
        oss << "/Size 5 ";
        oss << "/W [1 2 1] ";
        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "00 0000 00\r\n";
        oss << "00 0000 00\r\n";
        oss << "00 0000 00\r\n";
        oss << "00 0000 00\r\n";
        oss << "00 0000 00\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%%EOF";

        auto inputStr = oss.str();
        PdfXRefEntries offsets;
        auto device = std::make_shared<SpanStreamDevice>(inputStr);
        PdfMemDocument doc;
        doc.Load(device, PdfLoadOptions::SkipXRefRecovery);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidXRefStream);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }
}

void PdfParserTest::TestReadObjects()
{
    // CVE-2017-8378 - m_offsets out-of-bounds access when referenced encryption dictionary object doesn't exist
    try
    {
        ostringstream oss;
        oss << "%PDF-1.0\r\n";
        oss << "xref\r\n0 3\r\n";
        oss << generateXRefEntries(3);
        oss << "trailer << /Root 1 0 R /Size 3 /Encrypt 3 0 R >>\r\n";
        oss << "startxref 0\r\n";
        oss << "%%EOF";
        PdfIndirectObjectList objects;
        auto docbuff = oss.str();
        PdfParserTest parser(objects, docbuff);
        parser.ReadDocumentStructure();
        parser.ReadObjects();
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidEncryptionDict);
    }
    catch (exception&)
    {
        FAIL("Unexpected exception type");
    }
}

void PdfParserTest::TestIsPdfFile()
{
    bool expectedFail;

    try
    {
        string strInput = "%PDF-1.0";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        parser.ReadHeader();
    }
    catch (PdfError&)
    {
        FAIL("Unexpected PdfError");
    }
    catch (...)
    {
        FAIL("Wrong exception type");
    }

    try
    {
        string strInput = "%PDF-1.1";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        parser.ReadHeader();
    }
    catch (PdfError&)
    {
        FAIL("Unexpected PdfError");
    }
    catch (...)
    {
        FAIL("Wrong exception type");
    }

    try
    {
        string strInput = "%PDF-1.7";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        parser.ReadHeader();
    }
    catch (PdfError&)
    {
        FAIL("Unexpected PdfError");
    }
    catch (...)
    {
        FAIL("Wrong exception type");
    }

    try
    {
        string strInput = "%PDF-2.0";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        parser.ReadHeader();
    }
    catch (PdfError&)
    {
        FAIL("Unexpected PdfError");
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }

    expectedFail = true;
    try
    {
        string strInput = "%PDF-1.9";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        parser.ReadHeader();
        expectedFail = false;
    }
    catch (PdfError&)
    {
        // OK
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }
    REQUIRE(expectedFail);

    expectedFail = true;
    try
    {
        string strInput = "%!PS-Adobe-2.0";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        parser.ReadHeader();
        expectedFail = false;
    }
    catch (PdfError&)
    {
        // OK
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }
    REQUIRE(expectedFail);

    expectedFail = true;
    try
    {
        string strInput = "GIF89a";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        parser.ReadHeader();
        expectedFail = false;
    }
    catch (PdfError&)
    {
        // OK
    }
    catch (exception&)
    {
        FAIL("Wrong exception type");
    }
    REQUIRE(expectedFail);
}

// CVE-2018-8002, CVE-2021-30470
void PdfParserTest::TestNestedArrays()
{
    // test valid stream
    // generate an XRef stream with no deeply nested arrays
    ostringstream oss;
    size_t offsetStream;
    size_t offsetEndstream;
    size_t offsetXRefObject;
    string buffer;

    // XRef stream with 5 entries
    constexpr size_t lengthXRefObject = 58;

    offsetXRefObject = oss.str().length();
    oss << "2 0 obj ";
    oss << "<< /Type /XRef ";
    oss << "/Length " << lengthXRefObject << " ";
    oss << "/Index [2 2] ";
    oss << "/Size 5 ";
    oss << "/W [1 2 1] ";
    oss << "/Filter /ASCIIHexDecode ";
    oss << ">>\r\n";
    oss << "stream\r\n";
    offsetStream = oss.str().length();
    oss << "01 0E8A 00\r\n";
    oss << "02 0002 00\r\n";
    oss << "02 0002 01\r\n";
    oss << "02 0002 02\r\n";
    oss << "02 0002 03\r\n";
    offsetEndstream = oss.str().length();
    oss << "endstream\r\n";
    oss << "endobj\r\n";
    REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

    // trailer
    oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
    oss << "startxref " << offsetXRefObject << "\r\n";
    oss << "%EOF";

    buffer = oss.str();

    {
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, buffer);
        parser.ReadXRefStreamContents(offsetXRefObject, false);
        REQUIRE(true);
    }

    // CVE-2021-30470 - lots of [[[[[]]]]] brackets represent nested arrays which caused stack overflow
    try
    {
        // generate an XRef stream with deeply nested arrays
        oss.str("");
        const size_t maxNesting = getStackOverflowDepth(); // big enough to cause stack overflow
        // XRef stream with 5 entries
        offsetXRefObject = oss.str().length();
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 5 ";
        oss << "/W [1 2 1] ";
        
        // output [[[[[[[[[[[0]]]]]]]]]]]
        for (size_t i = 0; i < maxNesting; i++)
        {
            oss << "[";
        }
        oss << "0";
        for (size_t i = 0; i < maxNesting; i++)
        {
            oss << "]";
        }
        oss << " ";

        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%EOF";

        buffer = oss.str();

        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, buffer);
        parser.ReadXRefStreamContents(offsetXRefObject, false);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        // this must match the error value thrown by PdfRecursionGuard
        REQUIRE(error.GetCode() == PdfErrorCode::MaxRecursionReached);
    }
}

// CVE-2018-8002, CVE-2021-30470
void PdfParserTest::TestNestedDictionaries()
{
    // test valid stream
    // generate an XRef stream with no deeply nested dictionaries
    ostringstream oss;
    size_t offsetStream;
    size_t offsetEndstream;
    size_t offsetXRefObject;
    string buffer;

    // XRef stream with 5 entries
    constexpr size_t lengthXRefObject = 58;

    offsetXRefObject = oss.str().length();
    oss << "2 0 obj ";
    oss << "<< /Type /XRef ";
    oss << "/Length " << lengthXRefObject << " ";
    oss << "/Index [2 2] ";
    oss << "/Size 5 ";
    oss << "/W [1 2 1] ";
    oss << "/Filter /ASCIIHexDecode ";
    oss << ">>\r\n";
    oss << "stream\r\n";
    offsetStream = oss.str().length();
    oss << "01 0E8A 00\r\n";
    oss << "02 0002 00\r\n";
    oss << "02 0002 01\r\n";
    oss << "02 0002 02\r\n";
    oss << "02 0002 03\r\n";
    offsetEndstream = oss.str().length();
    oss << "endstream\r\n";
    oss << "endobj\r\n";
    REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

    // trailer
    oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
    oss << "startxref " << offsetXRefObject << "\r\n";
    oss << "%EOF";

    buffer = oss.str();

    {
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, buffer);
        parser.ReadXRefStreamContents(offsetXRefObject, false);
        REQUIRE(true);
    }

    // CVE-2021-30470 - lots of <<<>>> brackets represent nested dictionaries which caused stack overflow
    try
    {
        // generate an XRef stream with deeply nested dictionaries
        oss.str("");

        const size_t maxNesting = getStackOverflowDepth(); // big enough to cause stack overflow 
        // XRef stream with 5 entries
        offsetXRefObject = oss.str().length();
        oss << "2 0 obj ";
        oss << "<< /Type /XRef ";
        oss << "/Length " << lengthXRefObject << " ";
        oss << "/Index [2 2] ";
        oss << "/Size 5 ";
        oss << "/W [1 2 1] ";

        // output << << << /Test 0 >> >> >>
        for (size_t i = 0; i < maxNesting; i++)
        {
            oss << "<< ";
        }
        oss << " /Test 0";
        for (size_t i = 0; i < maxNesting; i++)
        {
            oss << " >>";
        }
        oss << " ";

        oss << "/Filter /ASCIIHexDecode ";
        oss << ">>\r\n";
        oss << "stream\r\n";
        offsetStream = oss.str().length();
        oss << "01 0E8A 00\r\n";
        oss << "02 0002 00\r\n";
        oss << "02 0002 01\r\n";
        oss << "02 0002 02\r\n";
        oss << "02 0002 03\r\n";
        offsetEndstream = oss.str().length();
        oss << "endstream\r\n";
        oss << "endobj\r\n";
        REQUIRE(offsetEndstream - offsetStream - strlen("\r\n") == lengthXRefObject); // hard-coded in /Length entry in XRef stream above

        // trailer
        oss << "trailer << /Root 1 0 R /Size 3 >>\r\n";
        oss << "startxref " << offsetXRefObject << "\r\n";
        oss << "%EOF";

        buffer = oss.str();

        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, buffer);
        parser.ReadXRefStreamContents(offsetXRefObject, false);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        // this must match the error value thrown by PdfRecursionGuard
        REQUIRE(error.GetCode() == PdfErrorCode::MaxRecursionReached);
    }
}

// Dictionaries nested in value position must count towards the nesting depth
TEST_CASE("TestNestedDictionaryValues")
{
    constexpr size_t maxNesting = 20000;
    string buffer;
    for (size_t i = 0; i < maxNesting; i++)
        buffer.append("<</A ");
    buffer.append("0");
    for (size_t i = 0; i < maxNesting; i++)
        buffer.append(">>");

    SpanStreamDevice device(buffer);
    PdfTokenizer tokenizer;
    PdfVariant variant;
    ASSERT_THROW_WITH_ERROR_CODE(tokenizer.ReadNextVariant(device, variant), PdfErrorCode::MaxRecursionReached);
}

// A chain of object streams where the /N of each stream is an indirect
// reference to the single compressed object stored in the next stream:
// decoding the first stream recurses through all the others
TEST_CASE("TestChainedObjectStreams")
{
    constexpr unsigned streamCount = 32; // Above the object stream decoding cap
    ostringstream oss;
    vector<size_t> offsets(streamCount + 1);
    oss << "%PDF-1.5\n";
    for (unsigned i = 1; i <= streamCount; i++)
    {
        // The stream i stores the compressed object streamCount + i with value 1
        string content = std::to_string(streamCount + i) + " 0 1";
        offsets[i] = (size_t)oss.tellp();
        oss << i << " 0 obj\n<< /Type /ObjStm /N ";
        if (i == streamCount)
            oss << "1";
        else
            oss << (streamCount + i + 1) << " 0 R";
        oss << " /First " << content.size() - 1 << " /Length " << content.size() << " >>\nstream\n"
            << content << "\nendstream\nendobj\n";
    }

    size_t xrefOffset = (size_t)oss.tellp();
    ostringstream hex;
    auto writeEntry = [&hex](unsigned type, size_t field2, unsigned field3)
    {
        hex << utls::Format("{:02X}{:06X}{:04X}", type, field2, field3);
    };
    writeEntry(0, 0, 0xFFFF);
    for (unsigned i = 1; i <= streamCount; i++)
        writeEntry(1, offsets[i], 0);
    for (unsigned i = 1; i <= streamCount; i++)
        writeEntry(2, i, 0);
    writeEntry(1, xrefOffset, 0);
    string entries = hex.str();
    oss << (2 * streamCount + 1) << " 0 obj\n<< /Type /XRef /Size " << (2 * streamCount + 2)
        << " /Root " << (streamCount + 1) << " 0 R /W [1 3 2] /Filter /ASCIIHexDecode /Length "
        << entries.size() + 1 << " >>\nstream\n" << entries << ">\nendstream\nendobj\n"
        << "startxref\n" << xrefOffset << "\n%%EOF";

    string buffer = oss.str();
    PdfMemDocument doc;
    ASSERT_THROW_WITH_ERROR_CODE(doc.LoadFromBuffer(buffer, PdfLoadOptions::StrictParsing), PdfErrorCode::MaxRecursionReached);
}

// An all-zero /W consumes no stream bytes, so each /Index pair would
// otherwise iterate up to the max object count regardless of the stream size
TEST_CASE("TestXRefStreamZeroWidthEntries")
{
    static string_view zeroWidthPdf = R"(%PDF-1.5
1 0 obj
<< /Type /XRef /Size 1 /W [0 0 0] /Index [0 8388607 0 8388607] /Length 1 >>
stream
x
endstream
endobj
startxref
9
%%EOF)";

    PdfMemDocument doc;
    ASSERT_THROW_WITH_ERROR_CODE(doc.LoadFromBuffer(zeroWidthPdf, PdfLoadOptions::SkipXRefRecovery), PdfErrorCode::InvalidXRefStream);
}

TEST_CASE("TestXRefEmptySubsection")
{
    static string_view emptySubsectionPdf =
        "%PDF-1.7\n"
        "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"
        "2 0 obj\n<< /Type /Pages /Kids [] /Count 0 >>\nendobj\n"
        "xref\n"
        "0 3\n"
        "0000000000 65535 f\r\n"
        "0000000009 00000 n\r\n"
        "0000000058 00000 n\r\n"
        "998000 0\n"
        "trailer\n<< /Size 3 /Root 1 0 R >>\n"
        "startxref\n110\n%%EOF";

    PdfMemDocument doc;
    doc.LoadFromBuffer(emptySubsectionPdf, PdfLoadOptions::SkipXRefRecovery);
    REQUIRE(doc.GetObjects().GetLastObjectNumber() == 2);
}

TEST_CASE("TestXRefStreamEmptySubsection")
{
    static string_view emptySubsectionPdf =
        "%PDF-1.5\n"
        "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"
        "2 0 obj\n<< /Type /Pages /Kids [] /Count 0 >>\nendobj\n"
        "3 0 obj\n<< /Type /XRef /Size 4 /W [1 1 0] /Index [0 4 998000 0] /Root 1 0 R /Length 8 >>\n"
        "stream\n\x00\x00\x01\x09\x01\x3a\x01\x6e\nendstream\nendobj\n"
        "startxref\n110\n%%EOF"sv;

    PdfMemDocument doc;
    doc.LoadFromBuffer(emptySubsectionPdf, PdfLoadOptions::SkipXRefRecovery);
    REQUIRE(doc.GetObjects().GetLastObjectNumber() == 3);
}

void PdfParserTest::TestInvalidXRefEntries()
{
    auto currentLogSeverity = PdfCommon::GetMaxLoggingSeverity();
    try
    {
        // Test invalid entries
        PdfCommon::SetMaxLoggingSeverity(PdfLogSeverity::None);
        string strInput =
            "0000000000 65535 n\r\n"
            "0000000001 65536 n\r\n"
            "0000000003 00000 f\r\n"
            "0000000000 65536 f\r\n";
        PdfIndirectObjectList objects;
        PdfParserTest parser(objects, strInput);
        parser.ReadXRefSubsection(0, 4);
        parser.ReadObjectsInternal();
        PdfCommon::SetMaxLoggingSeverity(currentLogSeverity);
        REQUIRE(objects.GetSize() == 0);
        REQUIRE(objects.GetFreeObjects().size() == 0);
    }
    catch (...)
    {
        PdfCommon::SetMaxLoggingSeverity(currentLogSeverity);
        FAIL("should not throw");
    }
}

// CVE-2021-30471
TEST_CASE("TestNestedNameTree")
{
    // test for valid but deeply nested name tree
    // maxDepth must be less than GetMaxObjectCount otherwise PdfParser::ResizeOffsets
    // throws an error when reading the xref offsets table, and no outlines are read
    ostringstream oss;
    const size_t maxDepth = getStackOverflowDepth() - 6 - 1;
    const size_t numObjects = maxDepth + 6;
    vector<size_t> offsets(numObjects);
    size_t xrefOffset = 0;

    offsets[0] = 0;
    oss << "%PDF-1.0\r\n";

    offsets[1] = (size_t)oss.tellp();
    oss << "1 0 obj<</Type/Catalog /Pages 2 0 R /Names 4 0 R>>endobj ";

    offsets[2] = (size_t)oss.tellp();
    oss << "2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj ";

    offsets[3] = (size_t)oss.tellp();
    oss << "3 0 obj<</Type/Page/MediaBox[0 0 3 3]>>endobj ";

    // the name dictionary
    offsets[4] = (size_t)oss.tellp();
    oss << "4 0 obj<</Dests 5 0 R>>endobj ";

    // root of /Dests name tree
    offsets[5] = (size_t)oss.tellp();
    oss << "5 0 obj<</Kids [6 0 R]>>endobj ";

    // create name tree nested to maxDepth where each intermediate node has one child
    // except single leaf node at maxDepth
    for (size_t objNo = 6; objNo < numObjects; objNo++)
    {
        offsets[objNo] = (size_t)oss.tellp();

        if (objNo < numObjects - 1)
            oss << objNo << " 0 obj<</Kids [" << objNo + 1 << " 0 R] /Limits [(A) (Z)]>>endobj ";
        else
            oss << objNo << " 0 obj<</Limits [(A) (Z)] /Names [ (A) (Avalue) (Z) (Zvalue) ] >>endobj ";
    }

    // output xref table
    oss << "\r\n";
    xrefOffset = (size_t)oss.tellp();
    oss << "xref\r\n";
    oss << "0 " << numObjects << "\r\n";

    oss << "0000000000 65535 f\r\n";

    for (size_t objNo = 1; objNo < offsets.size(); objNo++)
    {
        // write xref entries like
        // "0000000010 00000 n\r\n"
        char refEntry[21];
        snprintf(refEntry, 21, "%010zu 00000 n\r\n", offsets[objNo]);

        oss << refEntry;
    }

    oss << "trailer<</Size " << numObjects << "/Root 1 0 R>>\r\n";
    oss << "startxref\r\n";
    oss << xrefOffset << "\r\n";
    oss << "%%EOF";

    auto buffer = oss.str();

    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(buffer, PdfLoadOptions::StrictParsing);

        auto names = doc.GetNames();
        if (names != nullptr)
        {
            PdfStringMap<PdfObject> dict;
            names->ToDictionary(PdfKnownNameTree::Dests, dict);
        }

        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        // this must match the error value thrown by PdfRecursionGuard
        REQUIRE(error.GetCode() == PdfErrorCode::MaxRecursionReached);
    }
}

// CVE-2021-30471
TEST_CASE("TestLoopingNameTree")
{
    string strNoLoop =
        "%PDF-1.0\r\n"
        "1 0 obj<</Type/Catalog/Pages 2 0 R /Names 4 0 R>>endobj 2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj 3 0 obj<</Type/Page/MediaBox[0 0 3 3]>>endobj 4 0 obj<</Dests 2 0 R>>endobj\r\n"
        "xref\r\n"
        "0 5\r\n"
        "0000000000 65535 f\r\n"
        "0000000010 00000 n\r\n"
        "0000000066 00000 n\r\n"
        "0000000115 00000 n\r\n"
        "0000000161 00000 n\r\n"
        "trailer<</Size 4/Root 1 0 R>>\r\n"
        "startxref\r\n"
        "192\r\n"
        "%%EOF";

    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(strNoLoop);

        auto names = doc.GetNames();
        if (names != nullptr)
        {
            PdfStringMap<PdfObject> dict;
            names->ToDictionary(PdfKnownNameTree::Dests, dict);
        }
    }

    // CVE-2021-30471 /Dests points at pages tree root which has a /Kids entry loooping back to pages tree root
    string strSelfLoop =
        "%PDF-1.0\r\n"
        "1 0 obj<</Type/Catalog/Pages 2 0 R /Names 4 0 R>>endobj 2 0 obj<</Type/Pages/Kids[2 0 R]/Count 1>>endobj 3 0 obj<</Type/Page/MediaBox[0 0 3 3]>>endobj 4 0 obj<</Dests 2 0 R>>endobj\r\n"
        "xref\r\n"
        "0 5\r\n"
        "0000000000 65535 f\r\n"
        "0000000010 00000 n\r\n"
        "0000000066 00000 n\r\n"
        "0000000115 00000 n\r\n"
        "0000000161 00000 n\r\n"
        "trailer<</Size 4/Root 1 0 R>>\r\n"
        "startxref\r\n"
        "192\r\n"
        "%%EOF";

    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(strSelfLoop);

        auto names = doc.GetNames();
        if (names != nullptr)
        {
            PdfStringMap<PdfObject> dict;
            names->ToDictionary(PdfKnownNameTree::Dests, dict);
        }

        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        // this must match the error value thrown by PdfRecursionGuard
        REQUIRE(error.GetCode() == PdfErrorCode::MaxRecursionReached);
    }

    // CVE-2021-30471 /Dests points at pages tree which has a /Kids entry loooping back to ancestor (document root)
    string strAncestorLoop =
        "%PDF-1.0\r\n"
        "1 0 obj<</Type/Catalog/Pages 2 0 R /Names 4 0 R>>endobj 2 0 obj<</Type/Pages/Kids[1 0 R]/Count 1>>endobj 3 0 obj<</Type/Page/MediaBox[0 0 3 3]>>endobj 4 0 obj<</Dests 2 0 R>>endobj\r\n"
        "xref\r\n"
        "0 5\r\n"
        "0000000000 65535 f\r\n"
        "0000000010 00000 n\r\n"
        "0000000066 00000 n\r\n"
        "0000000115 00000 n\r\n"
        "0000000161 00000 n\r\n"
        "trailer<</Size 4/Root 1 0 R>>\r\n"
        "startxref\r\n"
        "192\r\n"
        "%%EOF";

    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(strAncestorLoop);

        auto names = doc.GetNames();
        if (names != nullptr)
        {
            PdfStringMap<PdfObject> dict;
            names->ToDictionary(PdfKnownNameTree::Dests, dict);
        }

        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidDataType);
    }
}

// CVE-2021-30471
TEST_CASE("TestNestedPageTree")
{
    // test for valid but deeply nested page tree
    // maxDepth must be less than GetMaxObjectCount otherwise PdfParser::ResizeOffsets
    // throws an error when reading the xref offsets table, and no outlines are read
    ostringstream oss;
    const size_t maxDepth = getStackOverflowDepth() - 4 - 1;
    const size_t numObjects = maxDepth + 4;
    vector<size_t> offsets(numObjects);
    size_t xrefOffset = 0;

    offsets[0] = 0;
    oss << "%PDF-1.0\r\n";

    offsets[1] = (size_t)oss.tellp();
    oss << "1 0 obj<</Type/Catalog /AcroForm 2 0 R /Pages 3 0 R>>endobj ";

    offsets[2] = (size_t)oss.tellp();
    oss << "2 0 obj<</Type/AcroForm >>endobj ";

    offsets[3] = (size_t)oss.tellp();
    oss << "3 0 obj<</Type/Pages /Kids [4 0 R] /Count 1 >>endobj ";

    // create pages tree nested to maxDepth where each node has one child
    // except single leaf node at maxDepth
    for (size_t objNo = 4; objNo < numObjects; objNo++)
    {
        offsets[objNo] = (size_t)oss.tellp();

        if (objNo < numObjects - 1)
            oss << objNo << " 0 obj<</Type/Pages /Kids [" << objNo + 1 << " 0 R] /Parent " << objNo - 1 << " 0 R /Count 1 >>endobj ";
        else
            oss << objNo << " 0 obj<</Type/Page  /Parent " << objNo - 1 << " 0 R >>endobj ";
    }

    // output xref table
    oss << "\r\n";
    xrefOffset = (size_t)oss.tellp();
    oss << "xref\r\n";
    oss << "0 " << numObjects << "\r\n";

    oss << "0000000000 65535 f\r\n";

    for (size_t objNo = 1; objNo < offsets.size(); objNo++)
    {
        // write xref entries like
        // "0000000010 00000 n\r\n"
        char refEntry[21];
        snprintf(refEntry, 21, "%010zu 00000 n\r\n", offsets[objNo]);

        oss << refEntry;
    }

    oss << "trailer<</Size " << numObjects << "/Root 1 0 R>>\r\n";
    oss << "startxref\r\n";
    oss << xrefOffset << "\r\n";
    oss << "%%EOF";

    auto buffer = oss.str();
    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(buffer, PdfLoadOptions::StrictParsing);

        auto& pages = doc.GetPages();
        for (unsigned pageNo = 0; pageNo < pages.GetCount(); pageNo++)
            (void)pages.GetPageAt(pageNo);

        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::MaxRecursionReached);
    }
}

// CVE-2021-30471
TEST_CASE("TestLoopingPageTree")
{
    // test PDF without nested kids
    string strNoLoop =
        "%PDF-1.0\r\n"
        "1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj 2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj 3 0 obj<</Type/Page/MediaBox[0 0 3 3]>>endobj\r\n"
        "xref\r\n"
        "0 4\r\n"
        "0000000000 65535 f\r\n"
        "0000000010 00000 n\r\n"
        "0000000053 00000 n\r\n"
        "0000000102 00000 n\r\n"
        "trailer<</Size 4/Root 1 0 R>>\r\n"
        "startxref\r\n"
        "149\r\n"
        "%%EOF";

    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(strNoLoop);
        auto& pages = doc.GetPages();
        for (unsigned pageNo = 0; pageNo < doc.GetPages().GetCount(); pageNo++)
            (void)pages.GetPageAt(pageNo);
        REQUIRE(true);
    }

    // CVE-2021-30471 test for pages tree /Kids array that refer back to pages tree root
    string strSelfLoop =
        "%PDF-1.0\r\n"
        "1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj 2 0 obj<</Type/Pages/Kids[2 0 R]/Count 1>>endobj 3 0 obj<</Type/Page/MediaBox[0 0 3 3]>>endobj\r\n"
        "xref\r\n"
        "0 4\r\n"
        "0000000000 65535 f\r\n"
        "0000000010 00000 n\r\n"
        "0000000053 00000 n\r\n"
        "0000000102 00000 n\r\n"
        "trailer<</Size 4/Root 1 0 R>>\r\n"
        "startxref\r\n"
        "149\r\n"
        "%%EOF";

    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(strSelfLoop);
        auto& pages = doc.GetPages();
        for (unsigned pageNo = 0; pageNo < pages.GetCount(); pageNo++)
            (void)pages.GetPageAt(pageNo);

        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::BrokenFile);
    }

    // CVE-2021-30471 test for pages tree /Kids array that refer back to an ancestor (document root object)
    string strAncestorLoop =
        "%PDF-1.0\r\n"
        "1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj 2 0 obj<</Type/Pages/Kids[1 0 R]/Count 1>>endobj 3 0 obj<</Type/Page/MediaBox[0 0 3 3]>>endobj\r\n"
        "xref\r\n"
        "0 4\r\n"
        "0000000000 65535 f\r\n"
        "0000000010 00000 n\r\n"
        "0000000053 00000 n\r\n"
        "0000000102 00000 n\r\n"
        "trailer<</Size 4/Root 1 0 R>>\r\n"
        "startxref\r\n"
        "149\r\n"
        "%%EOF";

    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(strAncestorLoop);
        auto& pages = doc.GetPages();
        pages.GetPageAt(0);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::BrokenFile);
    }
}

// CVE-2020-18971
TEST_CASE("TestNestedOutlines")
{
    // test for valid but deeply nested outlines
    // maxDepth must be less than GetMaxObjectCount otherwise PdfParser::ResizeOffsets
    // throws an error when reading the xref offsets table, and no outlines are read
    auto buffer = generateNestedOutlinesPdf(true);
    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(buffer, PdfLoadOptions::StrictParsing);

        // load should succeed, then GetOutlines goes recursive due to /Outlines deep nesting
        (void)doc.GetOutlines();
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::MaxRecursionReached);
    }
}

// Same fixture as TestNestedOutlines, but the catalog is missing /Pages. The
// chain itself is not a cycle, it's a plain acyclic linked list sized to sit
// just below the real stack limit. Failing the /Pages check in
// PdfParser::resolveCatalog() forces PdfParser::tryRebuildCrossReference(),
// which walks the whole object graph via PdfIndirectObjectList::CollectGarbage().
TEST_CASE("TestNestedOutlinesRebuild")
{
    auto buffer = generateNestedOutlinesPdf(false);
    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(buffer, PdfLoadOptions::StrictParsing);
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        // The rebuild succeeds, but the recovered catalog still has no /Pages,
        // so resolveEntryPoint() rejects it again on the second attempt
        REQUIRE(error.GetCode() == PdfErrorCode::InvalidTrailer);
    }
}

// CVE-2020-18971
TEST_CASE("TestLoopingOutlines")
{
    // CVE-2020-18971 - PdfOutlineItem /Next refers a preceding sibling
    // The catalog needs a /Pages key to pass PdfParser catalog validation
    string_view strNextLoop = R"(%PDF-1.0
1 0 obj<</Type/Catalog /AcroForm 2 0 R /Outlines 3 0 R /Pages 2 0 R>>endobj
2 0 obj<</Type/AcroForm >>endobj
3 0 obj<</Type/Outlines /First 4 0 R /Count 2 /Last 5 0 R >>endobj
4 0 obj<</Title (Outline Item 1) /Next 5 0 R>>endobj
5 0 obj<</Title (Outline Item 2) /Next 4 0 R>>endobj
xref
0 6
0000000000 65535 f 
0000000009 00000 n 
0000000085 00000 n 
0000000118 00000 n 
0000000185 00000 n 
0000000238 00000 n 
trailer<</Size 6/Root 1 0 R>>
startxref
291
%%EOF
)"sv;

    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(strNextLoop);

        // load should succeed, then GetOutlines detects the /Outlines loop
        (void)doc.GetOutlines();
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::BrokenFile);
    }

    // https://sourceforge.net/p/podofo/tickets/25/
    // The catalog needs a /Pages key to pass PdfParser catalog validation
    string_view strSelfLoop = R"(%PDF-1.0
1 0 obj<</Type/Catalog/Outlines 2 0 R/Pages 2 0 R>>endobj
2 0 obj<</Type/Outlines /First 2 0 R /Last 2 0 R /Count 1>>endobj
xref
0 3
0000000000 65535 f 
0000000009 00000 n 
0000000067 00000 n 
trailer<</Size 3/Root 1 0 R>>
startxref
133
%%EOF
)"sv;

    try
    {
        PdfMemDocument doc;
        doc.LoadFromBuffer(strSelfLoop);

        // load should succeed, then GetOutlines detects the /Outlines loop
        (void)doc.GetOutlines();
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::BrokenFile);
    }
}

TEST_CASE("TestOutlinesItemLinkedTwice")
{
    // /First and /Next of each item point to the next one: creating an item
    // per path would unfold 2^32 items from 32 objects, without ever
    // exceeding the recursion depth limit
    string_view pdf = R"(%PDF-1.7
1 0 obj<</Type/Catalog/Outlines 3 0 R/Pages 2 0 R>>endobj
2 0 obj<</Type/Pages/Kids[]/Count 0>>endobj
3 0 obj<</Type/Outlines/First 4 0 R/Last 4 0 R>>endobj
4 0 obj<</Title(0)/First 5 0 R/Next 5 0 R>>endobj
5 0 obj<</Title(1)/First 6 0 R/Next 6 0 R>>endobj
6 0 obj<</Title(2)/First 7 0 R/Next 7 0 R>>endobj
7 0 obj<</Title(3)/First 8 0 R/Next 8 0 R>>endobj
8 0 obj<</Title(4)/First 9 0 R/Next 9 0 R>>endobj
9 0 obj<</Title(5)/First 10 0 R/Next 10 0 R>>endobj
10 0 obj<</Title(6)/First 11 0 R/Next 11 0 R>>endobj
11 0 obj<</Title(7)/First 12 0 R/Next 12 0 R>>endobj
12 0 obj<</Title(8)/First 13 0 R/Next 13 0 R>>endobj
13 0 obj<</Title(9)/First 14 0 R/Next 14 0 R>>endobj
14 0 obj<</Title(10)/First 15 0 R/Next 15 0 R>>endobj
15 0 obj<</Title(11)/First 16 0 R/Next 16 0 R>>endobj
16 0 obj<</Title(12)/First 17 0 R/Next 17 0 R>>endobj
17 0 obj<</Title(13)/First 18 0 R/Next 18 0 R>>endobj
18 0 obj<</Title(14)/First 19 0 R/Next 19 0 R>>endobj
19 0 obj<</Title(15)/First 20 0 R/Next 20 0 R>>endobj
20 0 obj<</Title(16)/First 21 0 R/Next 21 0 R>>endobj
21 0 obj<</Title(17)/First 22 0 R/Next 22 0 R>>endobj
22 0 obj<</Title(18)/First 23 0 R/Next 23 0 R>>endobj
23 0 obj<</Title(19)/First 24 0 R/Next 24 0 R>>endobj
24 0 obj<</Title(20)/First 25 0 R/Next 25 0 R>>endobj
25 0 obj<</Title(21)/First 26 0 R/Next 26 0 R>>endobj
26 0 obj<</Title(22)/First 27 0 R/Next 27 0 R>>endobj
27 0 obj<</Title(23)/First 28 0 R/Next 28 0 R>>endobj
28 0 obj<</Title(24)/First 29 0 R/Next 29 0 R>>endobj
29 0 obj<</Title(25)/First 30 0 R/Next 30 0 R>>endobj
30 0 obj<</Title(26)/First 31 0 R/Next 31 0 R>>endobj
31 0 obj<</Title(27)/First 32 0 R/Next 32 0 R>>endobj
32 0 obj<</Title(28)/First 33 0 R/Next 33 0 R>>endobj
33 0 obj<</Title(29)/First 34 0 R/Next 34 0 R>>endobj
34 0 obj<</Title(30)/First 35 0 R/Next 35 0 R>>endobj
35 0 obj<</Title(31)>>endobj
trailer<</Root 1 0 R/Size 36>>
startxref
999999
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    try
    {
        (void)doc.GetOutlines();
        FAIL("Should throw exception");
    }
    catch (PdfError& error)
    {
        REQUIRE(error.GetCode() == PdfErrorCode::BrokenFile);
    }
}

TEST_CASE("TestReset")
{
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("Hierarchies1.pdf"));

    {
        REQUIRE(doc.GetMetadata().GetCreator().value().GetString() == "Adobe Acrobat 18.0");
        auto& page = doc.GetPages().GetPageAt(0);
        auto& widget = dynamic_cast<PdfAnnotationWidget&>(page.GetAnnotations().GetAnnotAt(19));
        auto& textbox = dynamic_cast<PdfTextBox&>(widget.GetField());
        REQUIRE(textbox.GetName().value().GetString() == "barcodePagina1");
    }

    doc.Reset();

    REQUIRE(doc.GetPages().GetCount() == 0);
    REQUIRE(doc.GetMetadata().GetCreator() == nullptr);
}

TEST_CASE("TestManyTrailer")
{
    // A document with a long chain of incremental updates must be parsed
    // iteratively without overflowing the stack
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("Empty160trailer.pdf"));
    REQUIRE(doc.GetPages().GetCount() == 1);
}

TEST_CASE("TestManyTrailerXRefStream")
{
    // A document with a long chain of XRef streams must be parsed
    // iteratively without overflowing the stack
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("EmptyXRefStream225Trailer.pdf"));
    REQUIRE(doc.GetPages().GetCount() == 1);
}

TEST_CASE("TestXRefPDF10")
{
    // Test ability to read an XRef stream with an older version PDF
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TestXRefCheckboxUnicode.pdf"));

    auto& page = doc.GetPages().GetPageAt(0);
    vector<PdfCheckBox*> checkboxes;
    for (auto field : page.GetFieldsIterator())
        checkboxes.push_back(dynamic_cast<PdfCheckBox*>(field));

    REQUIRE(checkboxes[0]->IsChecked());
    REQUIRE(!checkboxes[1]->IsChecked());
}

TEST_CASE("TestReclaimObjectMemory")
{
    PdfObject obj;
    REQUIRE(!obj.TryUnload());

    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TestImage2.pdf"));

    auto& page = doc.GetPages().GetPageAt(0);
    auto& resources = page.GetResources();
    auto imageObj = resources.GetResource(PdfResourceType::XObject, "X0");
    REQUIRE(!imageObj->IsDelayedLoadStreamDone());

    unique_ptr<PdfImage> image;
    REQUIRE(PdfXObject::TryCreateFromObject<PdfImage>(*imageObj, image));

    charbuff buffer;
    image->DecodeTo(buffer, PdfPixelFormat::BGRA);

    REQUIRE(imageObj->IsDelayedLoadStreamDone());
    REQUIRE(imageObj->TryUnload());
    REQUIRE(!imageObj->IsDelayedLoadDone());
    REQUIRE(!imageObj->IsDelayedLoadStreamDone());

    imageObj->MustGetStream().Clear();
    REQUIRE(!imageObj->TryUnload());
}

// This tests saving the update on a document with
// compressed object stream with an indirect length
// still produces a readable file
TEST_CASE("TestCompressedObjectStreamIndirectLength")
{
    string outpath = TestUtils::GetTestOutputFilePath("TestCompressedObjectStreamIndirectLength.pdf");

    PdfMemDocument doc;
    {
        FileStreamDevice device(TestUtils::GetTestInputFilePath("PDFUA-Reference", "PDFUA-Ref-2-02_Invoice.pdf"));
        FileStreamDevice out(outpath, FileMode::Create);
        device.CopyTo(out);
    }

    doc.Load(outpath);
    doc.SaveUpdate(outpath);
    doc.Load(outpath);
}

TEST_CASE("TestEdgeCases")
{
    PdfMemDocument doc;
    vector<string_view> test = { "512.pdf"sv, "513.pdf"sv, "514.pdf"sv, "big1.pdf"sv, "big2.pdf"sv, "false.pdf"sv };
    for (unsigned i = 0; i < test.size(); i++)
        doc.Load(TestUtils::GetTestInputFilePath("ParserTests", test[i]), PdfLoadOptions::SkipXRefRecovery);

    // This just really requires recovery as it has the trailer preceding the xref sections
    doc.Load(TestUtils::GetTestInputFilePath("ParserTests", "rev.pdf"));
}

// Bug: PdfParser::TakeEntryPoint move-constructed the trailer PdfObject via
// the noexcept move constructor, which called DelayedLoadStream().  For a
// malformed XRef stream (e.g. /Length referencing a non-existent object)
// this threw PdfErrorCode::InvalidStream inside a noexcept context,
// triggering std::terminate.
TEST_CASE("TestXRefStreamMoveNoTerminate")
{
    string_view pdf = R"(
%PDF-1.5
1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj
2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj
3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 1 1]>>endobj
4 0 obj
<</Type/XRef/Size 5/W[1 2 1]/Root 1 0 R/Filter/ASCIIHexDecode/Length 99 0 R>>
stream
000000FF0100090001003400010065000100A000
endstream
endobj
startxref
160
%%EOF
)";

    PdfMemDocument doc;
    REQUIRE_NOTHROW(doc.LoadFromBuffer(pdf));
}

// A document storing the catalog (2 0 R), the page tree (3 0 R), the document
// information (4 0 R) and a dictionary that is never accessed while saving
// (7 0 R) in the object stream 1 0 R
static string_view s_objStmPdf = R"(%PDF-1.5
1 0 obj
<< /Type /ObjStm /N 4 /First 20 /Length 206 >>
stream
2 0 3 52 4 94 7 143
<< /Type /Catalog /Pages 3 0 R /PoDoFoTest 7 0 R >>
<< /Type /Pages /Kids [5 0 R] /Count 1 >>
<< /Title (Compressed title) /Author (PoDoFo) >>
<< /Type /PoDoFoTest /Value (Untouched) >>
endstream
endobj
5 0 obj
<< /Type /Page /Parent 3 0 R /MediaBox [0 0 595 842] >>
endobj
6 0 obj
<< /Type /XRef /Size 8 /W [1 2 2] /Root 2 0 R /Info 4 0 R /Filter /ASCIIHexDecode /Length 80 >>
stream
000000FFFF0100090000020001000002000100010200010002010126000001016D00000200010003
endstream
endobj
startxref
365
%%EOF)";

// Same as above, but the entry of 7 0 R points to the missing object stream 9 0 R
static string_view s_objStmMissingStreamPdf = R"(%PDF-1.5
1 0 obj
<< /Type /ObjStm /N 4 /First 20 /Length 206 >>
stream
2 0 3 52 4 94 7 143
<< /Type /Catalog /Pages 3 0 R /PoDoFoTest 7 0 R >>
<< /Type /Pages /Kids [5 0 R] /Count 1 >>
<< /Title (Compressed title) /Author (PoDoFo) >>
<< /Type /PoDoFoTest /Value (Untouched) >>
endstream
endobj
5 0 obj
<< /Type /Page /Parent 3 0 R /MediaBox [0 0 595 842] >>
endobj
6 0 obj
<< /Type /XRef /Size 8 /W [1 2 2] /Root 2 0 R /Info 4 0 R /Filter /ASCIIHexDecode /Length 80 >>
stream
000000FFFF0100090000020001000002000100010200010002010126000001016D00000200090003
endstream
endobj
startxref
365
%%EOF)";

void PdfParserTest::TestCollectGarbageMissingObjectStream()
{
    // The missing object stream must not be registered, otherwise the
    // garbage collection dereferences its missing object
    PdfMemDocument doc;
    doc.LoadFromBuffer(s_objStmMissingStreamPdf);
    doc.CollectGarbage();
    REQUIRE(!doc.GetObjects().IsCompressedObjectStream(9));
    REQUIRE(doc.GetObjects().GetObject(PdfReference(7, 0)) == nullptr);
    REQUIRE(doc.GetObjects().GetObject(PdfReference(2, 0)) != nullptr);
}

TEST_CASE("TestCompressedObjectsLazyLoading")
{
    PdfMemDocument doc;
    doc.LoadFromBuffer(s_objStmPdf, PdfLoadOptions::SkipXRefRecovery | PdfLoadOptions::StrictParsing);

    auto info = doc.GetObjects().GetObject(PdfReference(4, 0));
    REQUIRE(info != nullptr);

    // The catalog and the page tree were resolved while loading the document,
    // but the information dictionary was not accessed yet
    REQUIRE(!info->IsDelayedLoadDone());
    REQUIRE(info->GetDictionary().MustFindKey("Title").GetString().GetString() == "Compressed title");
    REQUIRE(info->IsDelayedLoadDone());

    REQUIRE(info->TryUnload());
    REQUIRE(!info->IsDelayedLoadDone());
    REQUIRE(info->GetDictionary().MustFindKey("Author").GetString().GetString() == "PoDoFo");

    // Moving an object that was never accessed must not lose its contents
    auto& untouched = doc.GetObjects().MustGetObject(PdfReference(7, 0));
    REQUIRE(!untouched.IsDelayedLoadDone());
    PdfObject moved(std::move(untouched));
    REQUIRE(moved.GetDictionary().MustFindKey("Value").GetString().GetString() == "Untouched");
}

// Compressed objects that were never accessed must be loaded
// before being serialized in a full save
TEST_CASE("TestNeverAccessedCompressedObjectFullSave")
{
    PdfMemDocument doc;
    doc.LoadFromBuffer(s_objStmPdf);
    REQUIRE(!doc.GetObjects().MustGetObject(PdfReference(7, 0)).IsDelayedLoadDone());

    string outBuff;
    StringStreamDevice outDev(outBuff);
    doc.Save(outDev, PdfSaveOptions::NoMetadataUpdate | PdfSaveOptions::NoCollectGarbage);

    PdfMemDocument saved;
    saved.LoadFromBuffer(outBuff);
    REQUIRE(saved.GetCatalog().GetDictionary().MustFindKey("PoDoFoTest")
        .GetDictionary().MustFindKey("Value").GetString().GetString() == "Untouched");
}

TEST_CASE("TestModifiedCompressedObjectPreservesObjectStream")
{
    PdfMemDocument doc;
    doc.LoadFromBuffer(s_objStmPdf, PdfLoadOptions::SkipXRefRecovery | PdfLoadOptions::StrictParsing);

    auto objStm = doc.GetObjects().GetObject(PdfReference(1, 0));
    auto info = doc.GetObjects().GetObject(PdfReference(4, 0));
    REQUIRE(objStm != nullptr);
    REQUIRE(info != nullptr);

    info->GetDictionary().AddKey("Title"_n, PdfString("Updated title"));
    REQUIRE(info->IsDirty());

    // The object stream still stores the contents of the other
    // compressed objects, so it must not be invalidated
    REQUIRE(!objStm->IsDirty());

    string outBuff(s_objStmPdf);
    StringStreamDevice outDev(outBuff);
    doc.SaveUpdate(outDev, PdfSaveOptions::NoMetadataUpdate);

    // The previous revision is untouched and the object stream is not rewritten
    REQUIRE(string_view(outBuff).substr(0, s_objStmPdf.size()) == s_objStmPdf);
    REQUIRE(outBuff.find("/ObjStm", s_objStmPdf.size()) == string::npos);

    doc.LoadFromBuffer(outBuff);
    REQUIRE(doc.GetTrailer().GetDictionary().MustFindKey("Info")
        .GetDictionary().MustFindKey("Title").GetString().GetString() == "Updated title");
    // The objects that were left in the object stream are still readable
    ASSERT_EQUAL(doc.GetPages().GetCount(), 1u);
}

TEST_CASE("TestLoadMissingHeader")
{
    // The document could be recovered, but there's no "%PDF-" header
    constexpr string_view noHeaderPdf = R"(Not a PDF
1 0 obj
<</Type/Catalog/Pages 2 0 R>>
endobj
2 0 obj
<</Type/Pages/Kids[3 0 R]/Count 1>>
endobj
3 0 obj
<</Type/Page/Parent 2 0 R/MediaBox[0 0 200 200]>>
endobj
trailer
<</Root 1 0 R/Size 4>>
%%EOF
)";
    PdfMemDocument doc;
    ASSERT_THROW_WITH_ERROR_CODE(doc.LoadFromBuffer(noHeaderPdf), PdfErrorCode::InvalidPDF);
}

TEST_CASE("TestRebuildXRefJunkBeforeHeader")
{
    // The unclosed string before the header must not be read when recovering the objects
    constexpr string_view junkPdf = R"(Some long junk (before the header
%PDF-1.7
1 0 obj
<</Type/Catalog/Pages 2 0 R>>
endobj
2 0 obj
<</Type/Pages/Kids[3 0 R]/Count 1>>
endobj
3 0 obj
<</Type/Page/Parent 2 0 R/MediaBox[0 0 200 200]>>
endobj
trailer
<</Root 1 0 R/Size 4>>
startxref
999999
%%EOF
)";
    PdfMemDocument doc;
    doc.LoadFromBuffer(junkPdf);
    REQUIRE(doc.GetPages().GetCount() == 1);
}

TEST_CASE("TestStreamWithoutLengthAtEOF")
{
    // The "endstream" keyword is ended by EOF, with no delimiter following it
    constexpr string_view pdf = R"(%PDF-1.7
1 0 obj
<</Type/Catalog/Pages 2 0 R>>
endobj
2 0 obj
<</Type/Pages/Kids[3 0 R]/Count 1>>
endobj
3 0 obj
<</Type/Page/Parent 2 0 R/MediaBox[0 0 595 842]/Resources<</Font<</F1 4 0 R>>>>/Contents[5 0 R 6 0 R]>>
endobj
4 0 obj
<</Type/Font/Subtype/Type1/BaseFont/Helvetica/Encoding/WinAnsiEncoding>>
endobj
5 0 obj
<</Length 212>>
stream
BT /F1 14 Tf 90 740 Td 20 TL
(A blue rectangle must be visible below.) '
(It's drawn by a stream with no /Length, where "endstream" is ended by EOF:) '
(if the last byte is lost, the rectangle is not filled) '
ET
endstream
endobj
xref
0 7
0000000000 65535 f 
0000000009 00000 n 
0000000054 00000 n 
0000000105 00000 n 
0000000224 00000 n 
0000000312 00000 n 
0000000772 00000 n 
trailer<</Root 1 0 R/Size 7>>
startxref
573
%%EOF
6 0 obj
<<>>
stream
0 0 1 rg
90 450 300 150 re fendstream)";
    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    REQUIRE(doc.GetObjects().MustGetObject(PdfReference(6, 0)).MustGetStream().GetCopy() == "0 0 1 rg\n90 450 300 150 re f");

    constexpr string_view emptyStreamPdf = R"(%PDF-1.7
1 0 obj
<</Type/Catalog/Pages 2 0 R>>
endobj
2 0 obj
<</Type/Pages/Kids[3 0 R]/Count 1>>
endobj
3 0 obj
<</Type/Page/Parent 2 0 R/MediaBox[0 0 595 842]/Contents 4 0 R>>
endobj
xref
0 5
0000000000 65535 f 
0000000009 00000 n 
0000000054 00000 n 
0000000105 00000 n 
0000000344 00000 n 
trailer<</Root 1 0 R/Size 5>>
startxref
185
%%EOF
4 0 obj
<<>>
stream
endstream)";
    doc.LoadFromBuffer(emptyStreamPdf);
    REQUIRE(doc.GetObjects().MustGetObject(PdfReference(4, 0)).MustGetStream().GetCopy().empty());
}

TEST_CASE("TestStreamWithoutLengthEndingWithE")
{
    // The last byte of the stream is the same the "endstream" keyword begins with
    constexpr string_view pdf = R"(%PDF-1.7
1 0 obj
<</Type/Catalog/Pages 2 0 R>>
endobj
2 0 obj
<</Type/Pages/Kids[3 0 R]/Count 1>>
endobj
3 0 obj
<</Type/Page/Parent 2 0 R/MediaBox[0 0 595 842]/Resources<</Font<</F1 4 0 R>>>>/Contents[5 0 R 6 0 R 7 0 R]>>
endobj
4 0 obj
<</Type/Font/Subtype/Type1/BaseFont/Helvetica/Encoding/WinAnsiEncoding>>
endobj
5 0 obj
<</Length 231>>
stream
BT /F1 14 Tf 90 740 Td 20 TL
(A blue rectangle must be visible below.) '
(It's drawn by a stream with no /Length, whose last byte is an "e" with no) '
(newline before "endstream": if it's not found, the rectangle is not drawn) '
ET
endstream
endobj
6 0 obj
<<>>
stream
0 0 1 rg
90 450 300 150 reendstream
endobj
7 0 obj
<</Length 1>>
stream
f
endstream
endobj
xref
0 8
0000000000 65535 f 
0000000009 00000 n 
0000000054 00000 n 
0000000105 00000 n 
0000000230 00000 n 
0000000318 00000 n 
0000000598 00000 n 
0000000661 00000 n 
trailer<</Root 1 0 R/Size 8>>
startxref
709
%%EOF
)";
    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    REQUIRE(doc.GetObjects().MustGetObject(PdfReference(6, 0)).MustGetStream().GetCopy() == "0 0 1 rg\n90 450 300 150 re");
}

TEST_CASE("TestElementAccessorsAfterUnload")
{
    // The wrapper accessors reload an unloaded object instead of using the freed container
    PdfMemDocument doc;
    doc.Load(TestUtils::GetTestInputFilePath("TestImage2.pdf"));
    auto& page = doc.GetPages().GetPageAt(0);
    auto mediaBox = page.GetMediaBox();
    REQUIRE(page.GetObject().TryUnload());
    REQUIRE(!page.GetObject().IsDelayedLoadDone());
    REQUIRE(page.GetMediaBox() == mediaBox);
    REQUIRE(page.GetDictionary().HasKey("Type"));
}

TEST_CASE("TestCatalogVersionNotLowering")
{
    // ISO 32000-2:2020 7.7.2: The catalog /Version applies only if later than the header
    string_view pdf = R"(%PDF-1.7
1 0 obj
<< /Type /Catalog /Pages 2 0 R /Version /1.4 >>
endobj
2 0 obj
<< /Type /Pages /Kids [] /Count 0 >>
endobj
3 0 obj
<< /Type /XRef /Size 4 /W [1 2 2] /Root 1 0 R /Filter /ASCIIHexDecode /Length 40 >>
stream
000000FFFF0100090000010048000001007C0000
endstream
endobj
startxref
124
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    REQUIRE(doc.GetMetadata().GetPdfVersion() == PdfVersion::V1_7);
}

string generateXRefEntries(size_t count)
{
    string strXRefEntries;

    // generates a block of 20-byte xref entries
    // 0000000000 65535 f\r\n
    // 0000000120 00000 n\r\n    
    // 0000000120 00000 n\r\n
    // 0000000120 00000 n\r\n
    try
    {
        strXRefEntries.reserve(count * 20);
        for (size_t i = 0; i < count; i++)
        {
            if (i == 0)
                strXRefEntries.append("0000000000 65535 f\r\n");
            else
                strXRefEntries.append("0000000120 00000 n\r\n");
        }
    }
    catch (exception&)
    {
        // if this fails it's a bug in the unit tests and not PoDoFo
        FAIL("generateXRefEntries memory allocation failure");
    }

    return strXRefEntries;
}

bool canOutOfMemoryKillUnitTests()
{
    // test if out of memory conditions will kill the unit test process
    // which prevents tests completing

#if defined(_WIN32)
    // on Windows 32/64 allocations close to size of VM address space always fail gracefully
    bool canTerminateProcess = false;
#elif defined( __APPLE__ )
    // on macOS/iOS allocations close to size of VM address space fail gracefully
    // unless Address Sanitizer (ASAN) is enabled
#if __has_feature(address_sanitizer)
    // ASAN terminates the process if alloc fails - and using allocator_may_return_null=1
    // to continue after an allocation doesn't work in C++ because new returns null which is
    // forbidden by the C++ spec and terminates process when 'this' is dereferenced in constructor
    // see https://github.com/google/sanitizers/issues/295
    bool canTerminateProcess = true;
#else
    // if alloc fails following message is logged
    // *** mach_vm_map failed (error code=3)
    // *** error: can't allocate region
    // *** set a breakpoint in malloc_error_break to debug
    bool canTerminateProcess = false;
#endif
#elif defined( __linux__ )
    // TODO do big allocs succeed then trigger OOM-killer fiasco??
    bool canTerminateProcess = false;
#else
    // other systems - assume big allocs faily gracefully and throw bad_alloc
    bool canTerminateProcess = false;
#endif
    return canTerminateProcess;
}

size_t getStackOverflowDepth()
{
    // calculate stack overflow depth - need to do this because a value that consistently overflows a 64-bit stack
    // doesn't work on 32-bit systems because they run out of heap in ReadObjects before they get a chance to overflow stack
    // this is because sizeof(PdfParserObject) = 472 bytes (and there's one of these for every object read)
    constexpr size_t parserObjectSize = sizeof(PdfParserObject);

#if defined(_WIN64)
    // 1 MB default stack size, 64-bit address space, Windows x64 ABI
    // each stack frame has at least 4 64-bit stack params, 4 64-bit register params, plus 64-bit return address
    // stack frame size increases if function contains local variables or more than 4 parameters
    // see https://docs.microsoft.com/en-us/cpp/build/stack-usage?view=msvc-170
    constexpr size_t stackSize = 1 * 1024 * 1024;
    constexpr size_t frameSize = sizeof(void*) * (4 + 4 + 1); // 4 stack params + 4 register params + return address
    constexpr size_t maxFrames = stackSize / frameSize; // overflows at 14,563 recursive calls (or sooner if functions contain local variables)
#elif defined(_WIN32)
    // 1 MB default stack size, 32-bit address space (can't allocate more than 2GB), Windows x86 thiscall calling convention
    // each stack frame has at least 32-bit EBP and return address
    // stack frame size increases if function contains local variables or any parameters
    constexpr size_t stackSize = 1 * 1024 * 1024;
    constexpr size_t frameSize = sizeof(void*) * (1 + 1); // EBP and return address
    constexpr size_t maxFrames = stackSize / frameSize; // overflows at 131,072 recursive calls (or sooner if functions contain local variables or has parameters)
#else
    // assume 8MB macOS / Linux default stack size, 64-bit address space, System V AMD64 ABI
    // each stack frame has at least 64-bit EBP and return address
    // stack frame size increases if function contains local variables or any parameters
    constexpr size_t stackSize = 8 * 1024 * 1024;
    constexpr size_t frameSize = sizeof(void*) * (1 + 1); // EBP and return address
    constexpr size_t maxFrames = stackSize / frameSize; // overflows at 524,288 recursive calls (or sooner if functions contain local variables or has parameters)
#endif

    // add a few frames to sure we go beyond end of stack
    constexpr size_t overflowDepth = maxFrames + 1000;

    // overflowDepth must be less than GetMaxObjectCount otherwise PdfParser::ResizeOffsets
    // throws an error when reading the xref offsets table, and no recursive calls are made
    // must also be allocate less than half of address space to prevent out-of-memory exceptions
    REQUIRE(overflowDepth < PdfCommon::GetMaxObjectCount());
    REQUIRE(overflowDepth * parserObjectSize < numeric_limits<size_t>::max() / 2);

    return overflowDepth;
}

// Generates a PDF with outlines nested to just below the real stack overflow
// depth, as a linked list where each node has one child except the leaf node
string generateNestedOutlinesPdf(bool includePages)
{
    ostringstream oss;
    const size_t maxDepth = getStackOverflowDepth() - 4 - 1;
    const size_t numObjects = maxDepth + 4;
    vector<size_t> offsets(numObjects);
    size_t xrefOffset = 0;

    offsets[0] = 0;
    oss << "%PDF-1.0\r\n";

    offsets[1] = (size_t)oss.tellp();
    oss << "1 0 obj<</Type/Catalog /AcroForm 2 0 R /Outlines 3 0 R";
    if (includePages)
        oss << " /Pages 2 0 R";
    oss << ">>endobj ";

    offsets[2] = (size_t)oss.tellp();
    oss << "2 0 obj<</Type/AcroForm >>endobj ";

    offsets[3] = (size_t)oss.tellp();
    oss << "3 0 obj<</Type/Outlines /First 4 0 R /Count " << maxDepth << " /Last 5 0 R >>endobj ";

    // create outlines tree nested to maxDepth where each node has one child
    // except single leaf node at maxDepth
    for (size_t objNo = 4; objNo < numObjects; objNo++)
    {
        offsets[objNo] = (size_t)oss.tellp();

        if (objNo < numObjects - 1)
            oss << objNo << " 0 obj<</Title (Outline Item) /First " << objNo + 1 << " 0 R /Last " << objNo + 1 << " 0 R>>endobj ";
        else
            oss << objNo << " 0 obj<</Title (Outline Item)>>endobj ";
    }

    // output xref table
    oss << "\r\n";
    xrefOffset = (size_t)oss.tellp();
    oss << "xref\r\n";
    oss << "0 " << numObjects << "\r\n";

    oss << "0000000000 65535 f\r\n";

    for (size_t objNo = 1; objNo < offsets.size(); objNo++)
    {
        // write xref entries like
        // "0000000010 00000 n\r\n"
        char szXrefEntry[21];
        snprintf(szXrefEntry, 21, "%010zu 00000 n\r\n", offsets[objNo]);

        oss << szXrefEntry;
    }

    oss << "trailer<</Size " << numObjects << "/Root 1 0 R>>\r\n";
    oss << "startxref\r\n";
    oss << xrefOffset << "\r\n";
    oss << "%%EOF";

    return oss.str();
}
