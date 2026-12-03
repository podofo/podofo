// SPDX-FileCopyrightText: 2026 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: MIT-0

#include <PdfTest.h>

using namespace std;
using namespace PoDoFo;

TEST_CASE("TestArrayGrowthKeepsChildrenAttached")
{
    PdfMemDocument doc;
    auto& obj = doc.GetObjects().CreateDictionaryObject();
    obj.GetDictionary().AddKey("Test"_n, PdfArray());
    auto& arr = obj.GetDictionary().MustFindKey("Test").GetArray();

    // Grow well past the initial capacity, so the stored elements are reallocated
    for (unsigned i = 0; i < 1000; i++)
        arr.Add(PdfObject(static_cast<int64_t>(i)));

    ASSERT_EQUAL(arr.GetSize(), 1000u);
    for (unsigned i = 0; i < arr.GetSize(); i++)
        REQUIRE(arr[i].GetDocument() == &doc);
}

TEST_CASE("TestArrayGrowthKeepsNestedChildrenAttached")
{
    PdfMemDocument doc;
    auto& obj = doc.GetObjects().CreateDictionaryObject();
    obj.GetDictionary().AddKey("Test"_n, PdfArray());
    auto& arr = obj.GetDictionary().MustFindKey("Test").GetArray();

    // Nested arrays are relocated together with the outer ones
    for (unsigned i = 0; i < 200; i++)
    {
        PdfArray inner;
        inner.Add(PdfObject(static_cast<int64_t>(i)));
        inner.Add(PdfObject(PdfString("test")));
        arr.Add(PdfObject(inner));
    }

    for (unsigned i = 0; i < arr.GetSize(); i++)
    {
        auto& inner = arr[i].GetArray();
        REQUIRE(inner.GetOwner() == &arr[i]);
        ASSERT_EQUAL(inner.GetSize(), 2u);
        for (unsigned j = 0; j < inner.GetSize(); j++)
            REQUIRE(inner[j].GetDocument() == &doc);
    }
}

// Shifting relocates the stored objects, so the nested containers must keep
// pointing at the element that owns them
TEST_CASE("TestArrayShiftKeepsNestedChildrenAttached")
{
    PdfMemDocument doc;
    auto& obj = doc.GetObjects().CreateDictionaryObject();
    obj.GetDictionary().AddKey("Test"_n, PdfArray());
    auto& arr = obj.GetDictionary().MustFindKey("Test").GetArray();

    for (unsigned i = 0; i < 50; i++)
    {
        PdfArray inner;
        inner.Add(PdfObject(static_cast<int64_t>(i)));
        arr.Add(PdfObject(inner));
    }

    arr.RemoveAt(10);
    ASSERT_EQUAL(arr.GetSize(), 49u);
    arr.insert(arr.begin() + 20, PdfObject(PdfArray()));
    ASSERT_EQUAL(arr.GetSize(), 50u);
    arr.erase(arr.begin() + 5, arr.begin() + 8);
    ASSERT_EQUAL(arr.GetSize(), 47u);

    for (unsigned i = 0; i < arr.GetSize(); i++)
    {
        auto& inner = arr[i].GetArray();
        REQUIRE(inner.GetOwner() == &arr[i]);
        if (inner.GetSize() != 0)
            REQUIRE(inner[0].GetDocument() == &doc);
    }

    // The surviving values are the original ones minus what was removed
    REQUIRE(arr[0].GetArray()[0].GetNumber() == 0);
    REQUIRE(arr[5].GetArray()[0].GetNumber() == 8);
}

TEST_CASE("TestArrayReserveKeepsChildrenAttached")
{
    PdfMemDocument doc;
    auto& obj = doc.GetObjects().CreateDictionaryObject();
    obj.GetDictionary().AddKey("Test"_n, PdfArray());
    auto& arr = obj.GetDictionary().MustFindKey("Test").GetArray();

    arr.Add(PdfObject(static_cast<int64_t>(1)));
    arr.Add(PdfObject(static_cast<int64_t>(2)));
    arr.Reserve(1000);

    REQUIRE(arr[0].GetDocument() == &doc);
    REQUIRE(arr[1].GetDocument() == &doc);
}

TEST_CASE("TestArrayGrowthWithOwnElement")
{
    // Growing the array with one of its own elements, which gets relocated
    PdfArray arr;
    for (int i = 0; i < 4; i++)
        arr.Add(PdfObject(PdfString(utls::Format("str{}", i))));

    arr.Add(std::move(arr[0]));
    REQUIRE(arr.GetSize() == 5);
    REQUIRE(arr[0].IsNull());
    REQUIRE(arr[4].GetString().GetString() == "str0");

    arr.Resize(16, arr[1]);
    REQUIRE(arr.GetSize() == 16);
    REQUIRE(arr[15].GetString().GetString() == "str1");

    arr.insert(arr.begin(), std::move(arr[4]));
    REQUIRE(arr.GetSize() == 17);
    REQUIRE(arr[0].GetString().GetString() == "str0");
    REQUIRE(arr[5].IsNull());
}

TEST_CASE("TestContainedObjectNullReference")
{
    // Contained objects have the null reference also when taken from indirect
    // ones: the element collections key their direct entries under it
    string_view pdf = R"(%PDF-1.7
1 0 obj<</Type/Catalog/Pages 2 0 R/Test[<</A 1>>]>>endobj
2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj
3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 9 9]>>endobj
trailer<</Root 1 0 R/Size 4>>
startxref
999999
%%EOF)";

    PdfMemDocument doc;
    doc.LoadFromBuffer(pdf);
    auto& dict = doc.GetCatalog().GetDictionary();
    auto& arr = dict.MustGetKey("Test").GetArray();
    REQUIRE(arr[0].IsDictionary());
    REQUIRE(arr[0].GetIndirectReference() == PdfReference());

    auto& indirect = doc.GetObjects().CreateDictionaryObject();
    REQUIRE(arr.Add(indirect).GetIndirectReference() == PdfReference());
    REQUIRE(arr.Add(std::move(doc.GetObjects().CreateDictionaryObject())).GetIndirectReference() == PdfReference());
    arr[0] = indirect;
    REQUIRE(arr[0].GetIndirectReference() == PdfReference());
    REQUIRE(dict.AddKey("Copied"_n, indirect).GetIndirectReference() == PdfReference());
    REQUIRE(dict.AddKey("Moved"_n, std::move(doc.GetObjects().CreateDictionaryObject())).GetIndirectReference() == PdfReference());
}

TEST_CASE("TestArrayAliasedAssignment")
{
    // Assigning an array from one nested in its own elements
    PdfArray inner;
    inner.Add(PdfObject(PdfString("abc")));
    PdfArray arr;
    arr.Add(PdfObject(std::move(inner)));
    arr = arr[0].GetArray();
    REQUIRE(arr.GetSize() == 1);
    REQUIRE(arr[0].GetString().GetString() == "abc");

    inner.Add(PdfObject(static_cast<int64_t>(1)));
    arr.Add(PdfObject(std::move(inner)));
    arr = std::move(arr[1].GetArray());
    REQUIRE(arr.GetSize() == 1);
    REQUIRE(arr[0].GetNumber() == 1);

    PdfArray& arrRef = arr;
    arr = arrRef;
    arr = std::move(arrRef);
    REQUIRE(arr.GetSize() == 1);
    REQUIRE(arr[0].GetNumber() == 1);
}
