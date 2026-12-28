// SPDX-FileCopyrightText: 2007 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2021 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: MIT-0

#include <PdfTest.h>

using namespace std;
using namespace PoDoFo;

static void Test(const string_view& buffer, PdfDataType dataType, string_view expected = { });
static void TestStream(const string_view& buffer, const char* tokens[]);
static void TestStreamIsNextToken(const string_view& buffer, const char* tokens[]);

TEST_CASE("TestArrays")
{
    Test("[]", PdfDataType::Array);
    Test("[ ]", PdfDataType::Array, "[]");
    Test("[ / ]", PdfDataType::Array, "[/]"); // empty names are legal, too!
    Test("[ / [ ] ]", PdfDataType::Array, "[/[]]"); // empty names are legal, too!
    Test("[/[]]", PdfDataType::Array, "[/[]]"); // empty names are legal, too!
    Test("[ 1 2 3 4 ]", PdfDataType::Array, "[ 1 2 3 4]");
    Test("[1 2 3 4]", PdfDataType::Array, "[ 1 2 3 4]");
    Test("[ 2 (Hallo Welt!) 3.500000 /FMC ]", PdfDataType::Array, "[ 2(Hallo Welt!) 3.5/FMC]");
    Test("[ [ 1 2 ] (Hallo Welt!) 3.500000 /FMC ]", PdfDataType::Array, "[[ 1 2](Hallo Welt!) 3.5/FMC]");
    Test("[/ImageA/ImageB/ImageC]", PdfDataType::Array, "[/ImageA/ImageB/ImageC]");
    Test("[<530464995927cef8aaf46eb953b93373><530464995927cef8aaf46eb953b93373>]", PdfDataType::Array, "[<530464995927CEF8AAF46EB953B93373><530464995927CEF8AAF46EB953B93373>]");
    Test("[ 2 0 R (Test Data) 4 << /Key /Data >> 5 0 R ]", PdfDataType::Array, "[ 2 0 R(Test Data) 4<</Key/Data>> 5 0 R]");
    Test("[<</key/name>>2 0 R]", PdfDataType::Array, "[<</key/name>> 2 0 R]");
    Test("[<<//name>>2 0 R]", PdfDataType::Array, "[<<//name>> 2 0 R]");
    Test("[ 27.673200 27.673200 566.256000 651.295000 ]", PdfDataType::Array, "[ 27.6732 27.6732 566.256 651.295]");
}

TEST_CASE("TestBool")
{
    Test("false", PdfDataType::Bool);
    Test("true", PdfDataType::Bool);
}

TEST_CASE("TestHexString")
{
    Test("<FFEB0400A0CC>", PdfDataType::String);
    Test("<FFEB0400A0C>", PdfDataType::String, "<FFEB0400A0C0>");
    Test("<>", PdfDataType::String);
}

TEST_CASE("TestName")
{
    Test("/Type", PdfDataType::Name);
    Test("/Length", PdfDataType::Name);
    Test("/Adobe#20Green", PdfDataType::Name);
    Test("/$$", PdfDataType::Name);
    Test("/1.2", PdfDataType::Name);
    Test("/.notdef", PdfDataType::Name);
    Test("/@pattern", PdfDataType::Name);
    Test("/A;Name_With-Various***Characters?", PdfDataType::Name);
    Test("/", PdfDataType::Name); // empty names are legal, too!
}

TEST_CASE("TestName2")
{
    // Some additional tests, which cause errors for Sebastian Loch
    string_view buffer = "/CheckBox#C3#9Cbersetzungshinweis";
    SpanStreamDevice device(buffer);

    PdfTokenizer tokenizer;
    PdfVariant variant;
    REQUIRE(tokenizer.TryReadNextVariant(device, variant));

    PdfName name(variant.GetName());
    auto nameStr = name.GetString();

    REQUIRE(variant.GetName() == name);
    REQUIRE(name == nameStr);

    INFO(utls::Format("!!! Name=[{}]\n", variant.GetName().GetString()));
    INFO(utls::Format("!!! Name2=[{}]\n", name.GetString()));
}

TEST_CASE("TestNull")
{
    Test("null", PdfDataType::Null);
}

TEST_CASE("TestNumbers")
{
    Test("145", PdfDataType::Number);
    Test("-12", PdfDataType::Number);
    Test("3.141230", PdfDataType::Real, "3.14123");
    Test("-2.970000", PdfDataType::Real, "-2.97");
    Test("0", PdfDataType::Number);
    Test("4.", PdfDataType::Real, "4");
}

TEST_CASE("TestPlusSign")
{
    Test("+17", PdfDataType::Number, "17");
    Test("+123.6", PdfDataType::Real, "123.6");
    Test("+9223372036854775808", PdfDataType::Real, "9223372036854775808");
    Test("[+1 +2 3]", PdfDataType::Array, "[ 1 2 3]");

    for (auto& invalid : { "+"sv, "++5"sv, "+-5"sv, "+-1.5"sv })
    {
        SpanStreamDevice device(invalid);
        PdfTokenizer tokenizer;
        PdfVariant variant;
        REQUIRE(!tokenizer.TryReadNextVariant(device, variant));
    }
}

TEST_CASE("TestIntegerOverflowIsReal")
{
    // Reals of 2^63 or more are written without a decimal point
    Test("9223372036854775808", PdfDataType::Real);
    Test("-18446744073709551616", PdfDataType::Real);
}

TEST_CASE("TestCutIntegerIsLargestReal")
{
    // Integers longer than the maximum token length are read as the largest real
    string largest = PdfVariant(numeric_limits<double>::max()).ToString();
    REQUIRE(largest.size() > MAX_TOKEN_LENGTH);
    Test(largest, PdfDataType::Real);
    Test("-" + string(400, '1'), PdfDataType::Real, "-" + largest);
}

TEST_CASE("TestReference")
{
    Test("2 0 R", PdfDataType::Reference);
    Test("3 0 R", PdfDataType::Reference);
    Test("4 1 R", PdfDataType::Reference);
}

TEST_CASE("TestTwoNumbersAtEnd")
{
    // The second number, read ahead to look for a reference, must not be lost
    SpanStreamDevice device("123 456"sv);
    PdfTokenizer tokenizer;
    PdfVariant variant;
    REQUIRE(tokenizer.TryReadNextVariant(device, variant));
    REQUIRE(variant.GetNumber() == 123);
    REQUIRE(tokenizer.TryReadNextVariant(device, variant));
    REQUIRE(variant.GetNumber() == 456);
    REQUIRE(!tokenizer.TryReadNextVariant(device, variant));
}

TEST_CASE("TestString")
{
    // testing strings
    Test("(Hallo Welt!)", PdfDataType::String);
    Test("(Hallo \\(schöne\\) Welt!)", PdfDataType::String);
    Test("(Balanced () brackets are (ok ()) in PDF Strings)", PdfDataType::String,
        "(Balanced \\(\\) brackets are \\(ok \\(\\)\\) in PDF Strings)");
    Test("()", PdfDataType::String);

    // Test octal strings
    Test("(Test: \\064)", PdfDataType::String, "(Test: \064)");
    Test("(Test: \\064\\064)", PdfDataType::String, "(Test: \064\064)");
    Test("(Test: \\0645)", PdfDataType::String, "(Test: 45)");
    Test("(Test: \\478)", PdfDataType::String, "(Test: '8)");

    // Test line breaks 
    Test("(Hallo\nWelt!)", PdfDataType::String, "(Hallo\\nWelt!)");
    Test("(These \\\ntwo strings \\\nare the same.)", PdfDataType::String,
        "(These two strings are the same.)");

    // Test escape sequences
    Test("(Hallo\\nWelt!)", PdfDataType::String, "(Hallo\\nWelt!)");
    Test("(Hallo\\rWelt!)", PdfDataType::String, "(Hallo\\rWelt!)");
    Test("(Hallo\\tWelt!)", PdfDataType::String, "(Hallo\\tWelt!)");
    Test("(Hallo\\bWelt!)", PdfDataType::String, "(Hallo\\bWelt!)");
    Test("(Hallo\\fWelt!)", PdfDataType::String, "(Hallo\\fWelt!)");
}

TEST_CASE("TestDictionary")
{
    string_view dictIn =
        "<< /CheckBox#C3#9Cbersetzungshinweis(False)/Checkbox#C3#9Cbersetzungstabelle(False) >>";
    string_view dictOut =
        "<</CheckBox#C3#9Cbersetzungshinweis(False)/Checkbox#C3#9Cbersetzungstabelle(False)>>";

    Test(dictIn, PdfDataType::Dictionary, dictOut);
}

TEST_CASE("TestTokens")
{
    const char* pszBuffer = "613 0 obj"
        "<< /Length 141 /Filter [ /ASCII85Decode /FlateDecode ] >>"
        "endobj";

    const char* pszTokens[] = {
        "613", "0", "obj", "<<", "/", "Length", "141", "/", "Filter", "[", "/",
        "ASCII85Decode", "/", "FlateDecode", "]", ">>", "endobj", NULL
    };

    TestStream(pszBuffer, pszTokens);
    TestStreamIsNextToken(pszBuffer, pszTokens);
}

TEST_CASE("TestComments")
{
    const char* pszBuffer = "613 0 obj\n"
        "% A comment that should be ignored\n"
        "<< /Length 141 /Filter\n% A comment in a dictionary\n[ /ASCII85Decode /FlateDecode ] >>"
        "endobj";

    const char* pszTokens[] = {
        "613", "0", "obj", "<<", "/", "Length", "141", "/", "Filter", "[", "/",
        "ASCII85Decode", "/", "FlateDecode", "]", ">>", "endobj", NULL
    };

    TestStream(pszBuffer, pszTokens);
    TestStreamIsNextToken(pszBuffer, pszTokens);
}

TEST_CASE("TestLocale")
{
    // Test with a locale that uses "," instead of "." for doubles 
    char* old = setlocale(LC_ALL, "de_DE");

    Test("3.140000", PdfDataType::Real, "3.14");

    setlocale(LC_ALL, old);
}

TEST_CASE("TestInvalidRealTokenNocrash")
{
    // CVE-2025-9394 regression: invalid real token after a PdfName must not
    // cause use-after-free. The bug: DetermineDataType() calls variant.~PdfVariant()
    // (destroying the PdfName's shared_ptr), then returns Unknown WITHOUT
    // reinitializing the union. The variant's destructor later reads stale PdfName
    // data and calls ~shared_ptr() on freed memory.
    //
    // To trigger the actual vulnerability, the variant must hold a PdfName
    // (which has a non-trivial destructor with shared_ptr) before the invalid
    // token is parsed. A default-constructed Null variant has a trivial destructor
    // and would not trigger the use-after-free.
    SpanStreamDevice device("/SomeName -.");
    PdfTokenizer tokenizer;
    PdfVariant variant;

    // Name arms the variant with a non-trivial destructor (shared_ptr in union)
    REQUIRE(tokenizer.TryReadNextVariant(device, variant));
    REQUIRE(variant.GetDataType() == PdfDataType::Name);

    // "-." triggers the Real recovery path; without the fix, the variant's
    // PdfName union member is destroyed but never reinitialized, so the
    // subsequent ~PdfVariant() double-frees the shared_ptr
    (void)tokenizer.TryReadNextVariant(device, variant);
}

TEST_CASE("TestInvalidNumberTokenNocrash")
{
    // CVE-2025-9394 regression: same mechanism as TestInvalidRealTokenNocrash
    // but exercises the Number recovery path (integer overflow fails from_chars).
    SpanStreamDevice device("/SomeName 99999999999999999999999999999999");
    PdfTokenizer tokenizer;
    PdfVariant variant;

    // Name arms the variant with a non-trivial destructor
    REQUIRE(tokenizer.TryReadNextVariant(device, variant));
    REQUIRE(variant.GetDataType() == PdfDataType::Name);

    // Overflow triggers the Number recovery path
    (void)tokenizer.TryReadNextVariant(device, variant);
}

TEST_CASE("TestInvalidRealInArrayNocrash")
{
    // CVE-2025-9394 regression: invalid numeric values inside arrays
    // must not cause use-after-free during array destruction.
    // "+." fails std::from_chars but passes the character scan as Real.
    // ReadArray internally calls ReadNextVariant (throwing), so we catch the
    // expected exception — the important thing is no crash or ASAN violation.
    SpanStreamDevice device("[+. ..]");
    PdfTokenizer tokenizer;
    PdfVariant variant;
    try
    {
        (void)tokenizer.TryReadNextVariant(device, variant);
    }
    catch (const PdfError&)
    {
        // Exception is acceptable error handling — not a crash
    }
}

TEST_CASE("TestInvalidNumberInDictionaryNocrash")
{
    // CVE-2025-9394 / issue #275 regression: invalid numeric values inside
    // dictionaries must not cause use-after-free during dictionary destruction.
    // ReadDictionary internally calls ReadNextVariant (throwing), so we catch
    // the expected exception.
    SpanStreamDevice device("<< /Key -. >>");
    PdfTokenizer tokenizer;
    PdfVariant variant;
    try
    {
        (void)tokenizer.TryReadNextVariant(device, variant);
    }
    catch (const PdfError&)
    {
        // Exception is acceptable error handling — not a crash
    }
}

TEST_CASE("TestVariantReuseAfterInvalidToken")
{
    // CVE-2025-9394 regression: the recovery path must leave the variant in a
    // fully usable state, not just a non-crashing one. Verifies the variant
    // can be reassigned and used after the fix reinitializes it as NullMember.
    {
        SpanStreamDevice device("/TestName -. 42");
        PdfTokenizer tokenizer;
        PdfVariant variant;

        // Arm with Name, then trigger Real recovery path
        REQUIRE(tokenizer.TryReadNextVariant(device, variant));
        REQUIRE(variant.GetDataType() == PdfDataType::Name);
        (void)tokenizer.TryReadNextVariant(device, variant);

        // Reassignment must work — proves variant is in a valid state, not just
        // that it avoided a crash during destruction
        variant = PdfVariant(static_cast<int64_t>(42));
        REQUIRE(variant.GetDataType() == PdfDataType::Number);
        REQUIRE(variant.GetNumber() == 42);
    }
    {
        SpanStreamDevice device("/TestName 99999999999999999999999999999999 99");
        PdfTokenizer tokenizer;
        PdfVariant variant;

        // Arm with Name, then trigger Number recovery path
        REQUIRE(tokenizer.TryReadNextVariant(device, variant));
        REQUIRE(variant.GetDataType() == PdfDataType::Name);
        (void)tokenizer.TryReadNextVariant(device, variant);

        variant = PdfVariant(static_cast<int64_t>(99));
        REQUIRE(variant.GetDataType() == PdfDataType::Number);
        REQUIRE(variant.GetNumber() == 99);
    }
}

TEST_CASE("TestMultipleInvalidTokenVariantsNocrash")
{
    // CVE-2025-9394 regression: exercises multiple distinct invalid-token patterns
    // that all reach the recovery path. Each variant is armed with a PdfName first
    // because the use-after-free only manifests with non-trivial union members.
    const string_view sequences[] = {
        "/Name1 -.",                                    // Real: sign-dot
        "/Name2 +.",                                    // Real: sign-dot
        "/Name3 ..",                                    // Real: double-dot
        "/Name4 99999999999999999999999999999999"        // Number: overflow
    };
    for (const string_view& input : sequences)
    {
        SpanStreamDevice device(input);
        PdfTokenizer tokenizer;
        PdfVariant variant;

        // Arm with Name so the destructor path is non-trivial
        REQUIRE(tokenizer.TryReadNextVariant(device, variant));
        REQUIRE(variant.GetDataType() == PdfDataType::Name);

        // Trigger recovery; variant destruction at end of scope is the real test
        (void)tokenizer.TryReadNextVariant(device, variant);
    }
}

TEST_CASE("TestMaxRecursionReachedKeepsDepth")
{
    // The destructor of a guard whose constructor throws never runs, so the
    // depth counter must stay untouched or each MaxRecursionReached leaks a level
    struct DepthRestorer
    {
        unsigned Depth = PdfCommon::GetMaxRecursionDepth();
        ~DepthRestorer() { PdfCommon::SetMaxRecursionDepth(Depth); }
    } restorer;

    constexpr unsigned maxDepth = 4;
    PdfCommon::SetMaxRecursionDepth(maxDepth);
    for (unsigned i = 0; i <= maxDepth; i++)
    {
        SpanStreamDevice device("[[[[[[]]]]]]"sv);
        PdfTokenizer tokenizer;
        PdfVariant variant;
        ASSERT_THROW_WITH_ERROR_CODE(tokenizer.ReadNextVariant(device, variant),
            PdfErrorCode::MaxRecursionReached);
    }

    SpanStreamDevice device("[1]"sv);
    PdfTokenizer tokenizer;
    PdfVariant variant;
    tokenizer.ReadNextVariant(device, variant);
    REQUIRE(variant.IsArray());
}

TEST_CASE("TestTokenizerSmallBuffer")
{
    // The buffer must hold the longest token plus the null termination
    auto buffer = std::make_shared<charbuff>(MAX_TOKEN_LENGTH);
    ASSERT_THROW_WITH_ERROR_CODE(PdfTokenizer tokenizer(buffer), PdfErrorCode::InvalidHandle);
    ASSERT_THROW_WITH_ERROR_CODE(PdfPostScriptTokenizer psTokenizer(buffer), PdfErrorCode::InvalidHandle);
}

TEST_CASE("TestTokenizerLongToken")
{
    // A token longer than the maximum is cut and its remaining characters skipped
    string input(MAX_TOKEN_LENGTH + 45, 'a');
    input.append(" endobj");
    SpanStreamDevice device(input);
    PdfTokenizer tokenizer;
    string_view token;
    REQUIRE(tokenizer.TryReadNextToken(device, token));
    REQUIRE(token == string(MAX_TOKEN_LENGTH, 'a'));
    REQUIRE(tokenizer.TryReadNextToken(device, token));
    REQUIRE(token == "endobj");
}

TEST_CASE("TestArrayEntryCountLimit")
{
    // The elements past the limit are dropped, also when the first one is an
    // array, and reading resumes after the outer array
    string input("[");
    for (unsigned i = 0; i < MAX_CONTAINER_ENTRY_COUNT; i++)
        input.append("0 ");
    input.append("[1] 2] /Next");

    SpanStreamDevice device(input);
    PdfTokenizer tokenizer;
    PdfVariant variant;
    REQUIRE(tokenizer.TryReadNextVariant(device, variant));
    REQUIRE(variant.GetArray().GetSize() == MAX_CONTAINER_ENTRY_COUNT);
    PdfVariant next;
    REQUIRE(tokenizer.TryReadNextVariant(device, next));
    REQUIRE(next.GetName() == "Next");
}

void Test(const string_view& buffer, PdfDataType dataType, string_view expected)
{
    expected = expected.empty() ? buffer : expected;

    INFO(utls::Format("Testing with value: {}", buffer));

    SpanStreamDevice device(buffer);
    PdfTokenizer tokenizer;
    PdfVariant variant;
    REQUIRE(tokenizer.TryReadNextVariant(device, variant));

    INFO(utls::Format("   -> Expected Datatype: {}", (int)dataType));
    INFO(utls::Format("   -> Got      Datatype: {}", (int)variant.GetDataType()));
    REQUIRE(variant.GetDataType() == dataType);

    string variantStr;
    variant.ToString(variantStr);
    INFO(utls::Format("   -> Convert To String: {}", variantStr));

    REQUIRE(variantStr == expected);
}

void TestStream(const string_view& buffer, const char* tokens[])
{
    SpanStreamDevice device(buffer);
    PdfTokenizer tokenizer;
    string_view token;
    unsigned i = 0;
    while (tokens[i] != nullptr)
    {
        REQUIRE(tokenizer.TryReadNextToken(device, token));
        REQUIRE(token == tokens[i]);

        i++;
    }

    // We are at the end, so GetNextToken has to return false!
    REQUIRE(!tokenizer.TryReadNextToken(device, token));
}

void TestStreamIsNextToken(const string_view& buffer, const char* tokens[])
{
    SpanStreamDevice device(buffer);
    PdfTokenizer tokenizer;

    unsigned i = 0;
    string_view token;
    while (tokens[i] != nullptr)
        REQUIRE((tokenizer.TryReadNextToken(device, token) && token == tokens[i++]));
}
