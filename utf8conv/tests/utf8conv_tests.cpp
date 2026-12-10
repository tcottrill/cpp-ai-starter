// Self-contained tests for the shared utf8conv header. No framework.
// Build and run: tests\build_and_run.bat [c++17|c++20]

#include "utf8conv.h"

#include <cstdio>
#include <string>

using namespace utf8conv;

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond) \
    do { \
        ++g_checks; \
        if (!(cond)) { \
            ++g_failed; \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

// Byte string from a literal, keeping embedded NULs. Literals use \x escapes only.
#define U8(lit) std::string(lit, sizeof(lit) - 1)

static const char32_t FFFD = 0xFFFD;

// Checks the decoded result of a UTF-8 input against UTF-32 and UTF-16 expectations.
static bool Utf8Gives(const std::string& in, const std::u32string& want32) {
    if (Utf8ToUtf32(in) != want32) return false;
    // UTF-16 must agree with UTF-32 (via the encoder-independent path).
    std::u16string want16;
    for (char32_t c : want32) {
        if (c >= 0x10000u) {
            const char32_t v = c - 0x10000u;
            want16.push_back(static_cast<char16_t>(0xD800u + (v >> 10)));
            want16.push_back(static_cast<char16_t>(0xDC00u + (v & 0x3FFu)));
        } else {
            want16.push_back(static_cast<char16_t>(c));
        }
    }
    return Utf8ToUtf16(in) == want16;
}

static void TestAscii() {
    CHECK(Utf8ToUtf16(U8("Hello, world!")) == u"Hello, world!");
    CHECK(Utf8ToUtf32(U8("Hello, world!")) == U"Hello, world!");
    CHECK(Utf16ToUtf8(u"Hello, world!") == U8("Hello, world!"));
    CHECK(Utf32ToUtf8(U"Hello, world!") == U8("Hello, world!"));
    CHECK(Utf8ToWide(U8("Hello")) == L"Hello");
    CHECK(WideToUtf8(L"Hello") == U8("Hello"));
    CHECK(IsValidUtf8(U8("Hello, world!")));
}

static void TestMultiByte() {
    // U+00E9 (2 bytes), U+20AC (3), U+65E5 (3), U+1F600 (4).
    const std::string e = U8("\xC3\xA9");
    const std::string euro = U8("\xE2\x82\xAC");
    const std::string ri = U8("\xE6\x97\xA5");
    const std::string smile = U8("\xF0\x9F\x98\x80");

    CHECK(Utf8ToUtf16(e) == std::u16string(1, char16_t(0x00E9)));
    CHECK(Utf8ToUtf16(euro) == std::u16string(1, char16_t(0x20AC)));
    CHECK(Utf8ToUtf16(ri) == std::u16string(1, char16_t(0x65E5)));
    CHECK(Utf8ToUtf16(smile) == u"\xD83D\xDE00");
    CHECK(Utf8ToUtf32(e) == std::u32string(1, char32_t(0xE9)));
    CHECK(Utf8ToUtf32(euro) == std::u32string(1, char32_t(0x20AC)));
    CHECK(Utf8ToUtf32(ri) == std::u32string(1, char32_t(0x65E5)));
    CHECK(Utf8ToUtf32(smile) == std::u32string(1, char32_t(0x1F600)));

    CHECK(Utf16ToUtf8(std::u16string(1, char16_t(0x00E9))) == e);
    CHECK(Utf16ToUtf8(std::u16string(1, char16_t(0x20AC))) == euro);
    CHECK(Utf16ToUtf8(std::u16string(1, char16_t(0x65E5))) == ri);
    CHECK(Utf16ToUtf8(u"\xD83D\xDE00") == smile);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0xE9))) == e);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0x20AC))) == euro);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0x65E5))) == ri);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0x1F600))) == smile);

    // Mixed string round trips.
    const std::string mixed = U8("a\xC3\xA9") + euro + ri + smile + U8("z");
    CHECK(Utf16ToUtf8(Utf8ToUtf16(mixed)) == mixed);
    CHECK(Utf32ToUtf8(Utf8ToUtf32(mixed)) == mixed);
    CHECK(WideToUtf8(Utf8ToWide(mixed)) == mixed);
    CHECK(IsValidUtf8(mixed));
}

static void TestBoundaries() {
    struct Case { char32_t cp; const char* bytes; std::size_t len; };
    const Case cases[] = {
        {0x007F, "\x7F", 1},
        {0x0080, "\xC2\x80", 2},
        {0x07FF, "\xDF\xBF", 2},
        {0x0800, "\xE0\xA0\x80", 3},
        {0xFFFF, "\xEF\xBF\xBF", 3},
        {0x10000, "\xF0\x90\x80\x80", 4},
        {0x10FFFF, "\xF4\x8F\xBF\xBF", 4},
        {0xD7FF, "\xED\x9F\xBF", 3},
        {0xE000, "\xEE\x80\x80", 3},
    };
    for (const Case& c : cases) {
        const std::string b(c.bytes, c.len);
        CHECK(IsValidUtf8(b));
        CHECK(Utf8ToUtf32(b) == std::u32string(1, c.cp));
        CHECK(Utf32ToUtf8(std::u32string(1, c.cp)) == b);
        CHECK(Utf16ToUtf8(Utf8ToUtf16(b)) == b);
    }
    CHECK(Utf8ToUtf16(U8("\xF0\x90\x80\x80")) == u"\xD800\xDC00");
    CHECK(Utf8ToUtf16(U8("\xF4\x8F\xBF\xBF")) == u"\xDBFF\xDFFF");
}

static void TestNulAndEmpty() {
    const std::string s = U8("a\0b\0");
    CHECK(s.size() == 4);
    CHECK(Utf8ToUtf16(s) == std::u16string(u"a\0b\0", 4));
    CHECK(Utf8ToUtf32(s) == std::u32string(U"a\0b\0", 4));
    CHECK(Utf16ToUtf8(std::u16string(u"a\0b\0", 4)) == s);
    CHECK(Utf32ToUtf8(std::u32string(U"a\0b\0", 4)) == s);
    CHECK(Utf8ToWide(s).size() == 4);
    CHECK(WideToUtf8(Utf8ToWide(s)) == s);
    CHECK(IsValidUtf8(s));

    CHECK(Utf8ToUtf16(std::string()).empty());
    CHECK(Utf8ToUtf32(std::string()).empty());
    CHECK(Utf16ToUtf8(std::u16string()).empty());
    CHECK(Utf32ToUtf8(std::u32string()).empty());
    CHECK(Utf8ToWide(std::string()).empty());
    CHECK(WideToUtf8(std::wstring()).empty());
    CHECK(IsValidUtf8(std::string()));
}

static void TestInvalidUtf8() {
    // Stray continuation bytes: one U+FFFD each.
    CHECK(Utf8Gives(U8("a\x80" "b"), U"a\xFFFD" "b"));
    CHECK(Utf8Gives(U8("\x80\x80"), std::u32string(2, FFFD)));
    CHECK(Utf8Gives(U8("\xBF"), std::u32string(1, FFFD)));
    CHECK(!IsValidUtf8(U8("a\x80" "b")));

    // Bytes that never occur: C0, C1, F5..FF.
    CHECK(Utf8Gives(U8("a\xFF" "b"), U"a\xFFFD" "b"));
    CHECK(Utf8Gives(U8("\xC0\x80"), std::u32string(2, FFFD)));
    CHECK(Utf8Gives(U8("\xC1\xBF"), std::u32string(2, FFFD)));
    CHECK(Utf8Gives(U8("\xF5\x80\x80\x80"), std::u32string(4, FFFD)));
    CHECK(Utf8Gives(U8("\xFE"), std::u32string(1, FFFD)));
    CHECK(!IsValidUtf8(U8("\xFF")));
    CHECK(!IsValidUtf8(U8("\xC0\x80")));
    CHECK(!IsValidUtf8(U8("\xC1\xBF")));
    CHECK(!IsValidUtf8(U8("\xF5\x80\x80\x80")));

    // Overlong 3-byte (E0 followed by < A0): E0 and the bad continuation each get handled as
    // a maximal subpart; the E0 alone is one U+FFFD, the 80 is a stray continuation.
    CHECK(Utf8Gives(U8("\xE0\x80\x80"), std::u32string(3, FFFD)));
    CHECK(Utf8Gives(U8("\xE0\x9F\xBF"), std::u32string(3, FFFD)));
    CHECK(Utf8Gives(U8("\xE0\xA0\x80"), std::u32string(1, char32_t(0x800))));
    CHECK(!IsValidUtf8(U8("\xE0\x9F\xBF")));

    // Overlong 4-byte (F0 followed by < 90).
    CHECK(Utf8Gives(U8("\xF0\x80\x80\x80"), std::u32string(4, FFFD)));
    CHECK(Utf8Gives(U8("\xF0\x8F\xBF\xBF"), std::u32string(4, FFFD)));
    CHECK(Utf8Gives(U8("\xF0\x90\x80\x80"), std::u32string(1, char32_t(0x10000))));
    CHECK(!IsValidUtf8(U8("\xF0\x8F\xBF\xBF")));

    // Surrogates in UTF-8 (ED followed by >= A0).
    CHECK(Utf8Gives(U8("\xED\xA0\x80"), std::u32string(3, FFFD)));
    CHECK(Utf8Gives(U8("\xED\xBF\xBF"), std::u32string(3, FFFD)));
    CHECK(Utf8Gives(U8("\xED\x9F\xBF"), std::u32string(1, char32_t(0xD7FF))));
    CHECK(!IsValidUtf8(U8("\xED\xA0\x80")));
    CHECK(!IsValidUtf8(U8("\xED\xBF\xBF")));

    // Above U+10FFFF (F4 followed by > 8F).
    CHECK(Utf8Gives(U8("\xF4\x90\x80\x80"), std::u32string(4, FFFD)));
    CHECK(Utf8Gives(U8("\xF4\xBF\xBF\xBF"), std::u32string(4, FFFD)));
    CHECK(Utf8Gives(U8("\xF4\x8F\xBF\xBF"), std::u32string(1, char32_t(0x10FFFF))));
    CHECK(!IsValidUtf8(U8("\xF4\x90\x80\x80")));

    // Truncated sequences at the end: one U+FFFD for the whole maximal subpart.
    CHECK(Utf8Gives(U8("\xC3"), std::u32string(1, FFFD)));
    CHECK(Utf8Gives(U8("\xE2"), std::u32string(1, FFFD)));
    CHECK(Utf8Gives(U8("\xE2\x82"), std::u32string(1, FFFD)));
    CHECK(Utf8Gives(U8("\xF0"), std::u32string(1, FFFD)));
    CHECK(Utf8Gives(U8("\xF0\x9F"), std::u32string(1, FFFD)));
    CHECK(Utf8Gives(U8("\xF0\x9F\x98"), std::u32string(1, FFFD)));
    CHECK(Utf8Gives(U8("ab\xE2\x82"), U"ab\xFFFD"));
    CHECK(!IsValidUtf8(U8("\xE2\x82")));
    CHECK(!IsValidUtf8(U8("\xF0\x9F\x98")));
    CHECK(!IsValidUtf8(U8("\xC3")));

    // Truncated sequence followed by a normal character: U+FFFD then the character.
    CHECK(Utf8Gives(U8("\xE2\x82") + std::string("x"), U"\xFFFD" "x"));
    CHECK(Utf8Gives(U8("\xF0\x9F\x98") + std::string("x"), U"\xFFFD" "x"));
    CHECK(Utf8Gives(U8("\xC3") + std::string("x"), U"\xFFFD" "x"));
    // Truncated by another lead byte.
    CHECK(Utf8Gives(U8("\xE2\x82\xC3\xA9"), U"\xFFFD\xE9"));
    // Truncated four-byte sequence followed by a valid one.
    CHECK(Utf8Gives(U8("\xF0\x9F\xF0\x9F\x98\x80"), U"\xFFFD\x1F600"));

    // Each maximal invalid subpart is one U+FFFD (Unicode table 3-8 example).
    CHECK(Utf8Gives(U8("\x61\xF1\x80\x80\xE1\x80\xC2\x62"), U"a\xFFFD\xFFFD\xFFFD" "b"));
    CHECK(Utf8Gives(U8("\xF1\x80\x80") + std::string("x"), U"\xFFFD" "x"));

    // Valid after invalid still decodes.
    CHECK(Utf8Gives(U8("\xFF\xC3\xA9\xFF"), U"\xFFFD\xE9\xFFFD"));

    // Output of invalid input is itself valid UTF-8 and survives the other directions.
    const std::string bad = U8("a\xFF" "b\xE2\x82" "c\xED\xA0\x80" "d");
    const std::string fixed = Utf16ToUtf8(Utf8ToUtf16(bad));
    CHECK(IsValidUtf8(fixed));
    CHECK(Utf32ToUtf8(Utf8ToUtf32(bad)) == fixed);
    CHECK(WideToUtf8(Utf8ToWide(bad)) == fixed);
}

static void TestUtf16Invalid() {
    const std::string rep = U8("\xEF\xBF\xBD");
    CHECK(Utf16ToUtf8(u"\xD800") == rep);                                  // lone high at end
    CHECK(Utf16ToUtf8(u"a\xD800" "b") == U8("a") + rep + U8("b"));         // lone high, then char
    CHECK(Utf16ToUtf8(u"\xDC00") == rep);                                  // lone low
    CHECK(Utf16ToUtf8(u"a\xDFFF" "b") == U8("a") + rep + U8("b"));
    CHECK(Utf16ToUtf8(u"\xDC00\xD800") == rep + rep);                      // reversed pair
    CHECK(Utf16ToUtf8(u"\xD800\xD800") == rep + rep);                      // two highs
    CHECK(Utf16ToUtf8(u"\xD800\xD800\xDC00") == rep + U8("\xF0\x90\x80\x80"));
    CHECK(Utf16ToUtf8(u"\xDBFF\xDFFF") == U8("\xF4\x8F\xBF\xBF"));         // valid pair
}

static void TestUtf32Invalid() {
    const std::string rep = U8("\xEF\xBF\xBD");
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0xD800))) == rep);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0xDFFF))) == rep);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0x110000))) == rep);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0xFFFFFFFF))) == rep);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0x7FFFFFFF))) == rep);
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0xD7FF))) == U8("\xED\x9F\xBF"));
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0xE000))) == U8("\xEE\x80\x80"));
    CHECK(Utf32ToUtf8(std::u32string(1, char32_t(0x10FFFF))) == U8("\xF4\x8F\xBF\xBF"));
    const char32_t mix[] = {U'a', 0x110000, U'b', 0xD800, U'c'};
    CHECK(Utf32ToUtf8(std::u32string(mix, 5)) == U8("a") + rep + U8("b") + rep + U8("c"));
}

static void TestWide() {
    const std::string smile = U8("\xF0\x9F\x98\x80");
    const std::string mixed = U8("a\xC3\xA9\xE2\x82\xAC\xE6\x97\xA5") + smile + U8("z");
    const std::wstring w = Utf8ToWide(mixed);
    CHECK(WideToUtf8(w) == mixed);
#if defined(_WIN32)
    CHECK(sizeof(wchar_t) == 2);
    CHECK(Utf8ToWide(smile).size() == 2);
    CHECK(Utf8ToWide(smile)[0] == static_cast<wchar_t>(0xD83D));
    CHECK(Utf8ToWide(smile)[1] == static_cast<wchar_t>(0xDE00));
#else
    CHECK(sizeof(wchar_t) == 4);
    CHECK(Utf8ToWide(smile).size() == 1);
    CHECK(Utf8ToWide(smile)[0] == static_cast<wchar_t>(0x1F600));
#endif
    CHECK(Utf8ToWide(U8("\xC3\xA9"))[0] == static_cast<wchar_t>(0xE9));
    // Invalid wide input follows the same rules.
    const std::string rep = U8("\xEF\xBF\xBD");
    CHECK(WideToUtf8(std::wstring(1, static_cast<wchar_t>(0xD800))) == rep);
    CHECK(WideToUtf8(std::wstring(1, static_cast<wchar_t>(0xDC00))) == rep);
    // Invalid UTF-8 into wide gives U+FFFD.
    CHECK(Utf8ToWide(U8("a\xFF" "b")) == std::wstring(L"a\xFFFD" L"b"));
}

static void TestLargeRoundTrip() {
    const std::string unit = U8("Plain ASCII, \xC3\xA9\xE2\x82\xAC\xE6\x97\xA5\xF0\x9F\x98\x80 and a NUL \0 end. ");
    std::string big;
    big.reserve(1100000);
    while (big.size() < 1000000) big += unit;
    CHECK(big.size() >= 1000000);
    CHECK(IsValidUtf8(big));
    CHECK(Utf16ToUtf8(Utf8ToUtf16(big)) == big);
    CHECK(Utf32ToUtf8(Utf8ToUtf32(big)) == big);
    CHECK(WideToUtf8(Utf8ToWide(big)) == big);
}

static void TestExhaustive() {
    bool ok = true;
    std::size_t count = 0;
    for (char32_t cp = 0; cp <= 0x10FFFF; ++cp) {
        if (cp >= 0xD800 && cp <= 0xDFFF) continue;
        const std::u32string in(1, cp);
        const std::string u8 = Utf32ToUtf8(in);
        const std::u16string u16 = Utf8ToUtf16(u8);
        const std::string u8b = Utf16ToUtf8(u16);
        const std::u32string out = Utf8ToUtf32(u8b);
        if (!IsValidUtf8(u8) || u8 != u8b || out != in) {
            ok = false;
            std::printf("exhaustive mismatch at U+%04X\n", static_cast<unsigned>(cp));
            break;
        }
        ++count;
    }
    CHECK(ok);
    CHECK(count == 0x110000u - 0x800u);
}

int main() {
    TestAscii();
    TestMultiByte();
    TestBoundaries();
    TestNulAndEmpty();
    TestInvalidUtf8();
    TestUtf16Invalid();
    TestUtf32Invalid();
    TestWide();
    TestLargeRoundTrip();
    TestExhaustive();

    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
