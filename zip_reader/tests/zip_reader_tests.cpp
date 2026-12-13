// Self-contained tests for the shared zip reader/writer. No framework.
// Build and run: tests\build_and_run.bat [c++17|c++20]
//
// The reader cases (embedded zip, hand-built zips, Zip64, method names) come
// from the older reader-only test in SNESWindowCode; the writer, DEFLATE
// encoder and CRC cases cover what the current version added.

#include "zip_reader.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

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

// ---------------------------------------------------------------- helpers

typedef std::vector<uint8_t> Bytes;

static fs::path make_path(const std::string& utf8) {
#if defined(__cpp_lib_char8_t)
    const std::u8string u(utf8.begin(), utf8.end());
    return fs::path(u);
#else
    return fs::u8path(utf8);
#endif
}

static Bytes read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static void write_file(const fs::path& p, const Bytes& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!b.empty()) f.write((const char*)b.data(), (std::streamsize)b.size());
}

static Bytes to_bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }
static std::string to_string(const Bytes& b) { return std::string(b.begin(), b.end()); }

static size_t count_files(const fs::path& dir) {
    size_t n = 0;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) ++n;
    return n;
}

// Deterministic pseudo-random bytes (xorshift32, fixed seed).
static Bytes random_bytes(size_t n, uint32_t seed) {
    Bytes v(n);
    uint32_t s = seed ? seed : 1u;
    for (size_t i = 0; i < n; i++) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        v[i] = (uint8_t)(s >> 11);
    }
    return v;
}

static const uint8_t* ptr(const Bytes& b) { return b.empty() ? nullptr : b.data(); }

static fs::path make_temp_dir() {
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path d = fs::temp_directory_path() / ("zip_reader_tests_" + std::to_string((long long)tick));
    fs::create_directories(d);
    return d;
}

// Reads an entry by name from a zip on disk; false on any failure.
static bool read_entry(const fs::path& zipPath, const char* name, Bytes& out) {
    ZipArchive z;
    if (!z.open(zipPath)) return false;
    const ZipEntry* e = z.find(name);
    return e && z.read(*e, out);
}

// ---------------------------------------------------------------- hand-built zips

// Zip (deflate, dynamic Huffman) holding test.sfc: 40 lines "SNES test line N : the quick brown fox ...".
static const uint8_t kTestZip[] = {
    0x50,0x4b,0x03,0x04,0x14,0x00,0x00,0x00,0x08,0x00,0x4c,0xb4,0x84,0x5d,0xc4,0x02,0x38,0xcc,0xaf,0x00,0x00,0x00,0x1f,0x0a,
    0x00,0x00,0x08,0x00,0x00,0x00,0x74,0x65,0x73,0x74,0x2e,0x73,0x66,0x63,0xa5,0xd5,0x39,0x0e,0xc2,0x40,0x0c,0x40,0xd1,0x9e,
    0x53,0xf8,0x04,0x28,0xb6,0xc3,0xda,0xd3,0xd2,0xcc,0x09,0x20,0x0c,0x10,0x08,0x19,0x48,0x26,0x6c,0xa7,0x47,0xa2,0xa3,0x44,
    0xbf,0xb6,0xbe,0xab,0x27,0x3b,0xac,0x57,0x41,0x72,0xec,0xb3,0x34,0x75,0x1b,0x45,0x65,0x29,0xf9,0x18,0xe5,0x36,0xd4,0xd5,
    0x59,0xb6,0x5d,0x7a,0xb4,0xb2,0x4f,0x4f,0x39,0x0d,0x97,0x6b,0x2f,0xe9,0x1e,0xbb,0xef,0xb8,0xd9,0xbc,0x5f,0xb2,0x4b,0x87,
    0xf1,0x28,0xfc,0xf6,0x06,0x7b,0x87,0x7d,0x09,0xfb,0x09,0xec,0xa7,0xb0,0x9f,0xc1,0x7e,0x0e,0xfb,0x05,0xec,0xb5,0xa0,0x0b,
    0xa8,0x40,0xa5,0x04,0x95,0x1a,0x54,0x8a,0x50,0xa9,0x42,0xa5,0x0c,0x95,0x3a,0x54,0x0a,0x51,0xa9,0x44,0xa3,0x12,0x0d,0xdf,
    0x42,0x2a,0xd1,0xa8,0x44,0xa3,0x12,0x8d,0x4a,0x34,0x2a,0xd1,0xa8,0x44,0xa3,0x12,0x8d,0x4a,0x74,0x2a,0xd1,0xa9,0x44,0xc7,
    0x6f,0x99,0x4a,0x74,0x2a,0xd1,0xa9,0x44,0xa7,0x12,0x9d,0x4a,0x74,0x2a,0xd1,0xa9,0xc4,0xf2,0x6f,0x89,0x1f,0x50,0x4b,0x01,
    0x02,0x14,0x00,0x14,0x00,0x00,0x00,0x08,0x00,0x4c,0xb4,0x84,0x5d,0xc4,0x02,0x38,0xcc,0xaf,0x00,0x00,0x00,0x1f,0x0a,0x00,
    0x00,0x08,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x74,0x65,0x73,0x74,0x2e,
    0x73,0x66,0x63,0x50,0x4b,0x05,0x06,0x00,0x00,0x00,0x00,0x01,0x00,0x01,0x00,0x36,0x00,0x00,0x00,0xd5,0x00,0x00,0x00,0x00,
    0x00
};

// Builds a zip of Stored entries. flags/method/crc can be forced to make bad
// entries; crc 0 = the real CRC-32.
struct TestEntry { std::string name, data; uint16_t flags = 0, method = 0; uint32_t crc = 0; };

static void put16(Bytes& v, uint32_t x) { v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); }
static void put32(Bytes& v, uint32_t x) { put16(v, x & 0xFFFF); put16(v, x >> 16); }
static void put64(Bytes& v, uint64_t x) { put32(v, (uint32_t)x); put32(v, (uint32_t)(x >> 32)); }

// zip64: the central directory's sizes and offsets are 0xFFFFFFFF with the real
// values in a Zip64 extra field, and the end record points to a Zip64 end
// record through a locator (as some tools write even for small files).
static Bytes buildZip(const std::vector<TestEntry>& entries, bool zip64 = false) {
    Bytes z, cd;
    for (const TestEntry& e : entries) {
        const uint32_t crc = e.crc ? e.crc : zipCrc32((const uint8_t*)e.data.data(), e.data.size());
        const uint32_t off = (uint32_t)z.size();
        put32(z, 0x04034b50); put16(z, 20); put16(z, e.flags); put16(z, e.method); put32(z, 0);
        put32(z, crc); put32(z, (uint32_t)e.data.size()); put32(z, (uint32_t)e.data.size());
        put16(z, (uint32_t)e.name.size()); put16(z, 0);
        z.insert(z.end(), e.name.begin(), e.name.end());
        z.insert(z.end(), e.data.begin(), e.data.end());
        put32(cd, 0x02014b50); put16(cd, 20); put16(cd, 20); put16(cd, e.flags); put16(cd, e.method);
        put32(cd, 0); put32(cd, crc); put32(cd, (uint32_t)e.data.size()); put32(cd, (uint32_t)e.data.size());
        if (zip64) {
            for (int k = 0; k < 2; k++) cd.erase(cd.end() - 4, cd.end());   // sizes -> 0xFFFFFFFF
            put32(cd, 0xFFFFFFFF); put32(cd, 0xFFFFFFFF);
        }
        put16(cd, (uint32_t)e.name.size()); put16(cd, zip64 ? 28 : 0); put16(cd, 0); put16(cd, 0); put16(cd, 0);
        put32(cd, 0); put32(cd, zip64 ? 0xFFFFFFFF : off);
        cd.insert(cd.end(), e.name.begin(), e.name.end());
        if (zip64) {   // size, compressed size, offset
            put16(cd, 0x0001); put16(cd, 24);
            put64(cd, e.data.size()); put64(cd, e.data.size()); put64(cd, off);
        }
    }
    const uint32_t cdOff = (uint32_t)z.size();
    z.insert(z.end(), cd.begin(), cd.end());
    if (zip64) {
        const uint32_t recOff = (uint32_t)z.size();
        put32(z, 0x06064b50); put64(z, 44); put16(z, 45); put16(z, 45); put32(z, 0); put32(z, 0);
        put64(z, entries.size()); put64(z, entries.size()); put64(z, cd.size()); put64(z, cdOff);
        put32(z, 0x07064b50); put32(z, 0); put64(z, recOff); put32(z, 1);
        put32(z, 0x06054b50); put16(z, 0); put16(z, 0); put16(z, 0xFFFF); put16(z, 0xFFFF);
        put32(z, 0xFFFFFFFF); put32(z, 0xFFFFFFFF); put16(z, 0);
        return z;
    }
    put32(z, 0x06054b50); put16(z, 0); put16(z, 0); put16(z, (uint32_t)entries.size());
    put16(z, (uint32_t)entries.size()); put32(z, (uint32_t)cd.size()); put32(z, cdOff); put16(z, 0);
    return z;
}

// ---------------------------------------------------------------- reader tests (from SNESWindowCode)

static void test_legacy_reader() {
    // Several threads use the CRC and fixed-Huffman tables for the first time
    // at once (they used to be built behind a plain flag: a data race).
    {
        std::vector<std::thread> threads;
        int good[8] = {};
        for (int t = 0; t < 8; t++)
            threads.emplace_back([t, &good] {
                Bytes o;
                good[t] = zipReadRomFromMemory(kTestZip, sizeof(kTestZip), {".sfc"}, o) && o.size() == 2591;
            });
        for (auto& th : threads) th.join();
        int n = 0;
        for (int g : good) n += g;
        CHECK(n == 8);   // 8 threads read the zip at once
    }

    // Expected content, regenerated.
    std::string expect;
    for (int i = 1; i <= 40; i++)
        expect += "SNES test line " + std::to_string(i) + " : the quick brown fox jumps over the lazy dog.\n";

    Bytes out;
    std::string name;
    const bool ok = zipReadRomFromMemory(kTestZip, sizeof(kTestZip), {".sfc", ".smc"}, out, &name);
    CHECK(ok);                       // embedded zip read (inflate + CRC)
    CHECK(name == "test.sfc");
    CHECK(out.size() == expect.size() && std::memcmp(out.data(), expect.data(), out.size()) == 0);

    // Extension fallback (largest entry) still works with a non-matching extension list.
    Bytes out2;
    CHECK(zipReadRomFromMemory(kTestZip, sizeof(kTestZip), {".nes"}, out2) && out2 == out);

    // Corruption must be rejected, never crash.
    Bytes bad(kTestZip, kTestZip + sizeof(kTestZip));
    bad[60] ^= 0x55;
    Bytes o3;
    CHECK(!zipReadRomFromMemory(bad.data(), bad.size(), {".sfc"}, o3));      // corrupt data rejected
    Bytes trunc(kTestZip, kTestZip + 100);
    CHECK(!zipReadRomFromMemory(trunc.data(), trunc.size(), {".sfc"}, o3));  // truncated zip rejected
    // Fuzz: flip each byte, must not crash (the result may be accept or reject).
    for (size_t i = 0; i < sizeof(kTestZip); i++) {
        Bytes z(kTestZip, kTestZip + sizeof(kTestZip));
        z[i] ^= 0xFF;
        (void)zipReadRomFromMemory(z.data(), z.size(), {".sfc"}, o3);
        ++g_checks;   // reaching here without a crash is the check
    }

    // ZipArchive: entry list, find by name and CRC, read several entries
    {
        const Bytes z = buildZip({
            { "roms/", "" },                              // folder: left out of the list
            { "roms/Prog.BIN", "program bytes" },
            { "gfx.bin", "graphics" },
            { "secret.bin", "x", 1 },                     // encrypted
            { "packed.bin", "y", 0, 12 },                 // bzip2
            { "broken.bin", "data", 0, 0, 0x12345678 },   // wrong CRC
        });
        ZipArchive zip;
        CHECK(zip.openMemory(z.data(), z.size()) && zip.error() == ZipError::None);
        CHECK(zip.entries().size() == 5);   // folder entry left out of the list
        const ZipEntry* prog = zip.find("prog.bin");
        CHECK(prog && prog->name == "roms/Prog.BIN");
        CHECK(zip.find("ROMS/PROG.BIN") == prog);
        CHECK(zip.find("other/prog.bin") == nullptr);   // a different folder does not match
        CHECK(zip.find("missing.bin") == nullptr);
        const ZipEntry* gfx = zip.findCrc(zipCrc32((const uint8_t*)"graphics", 8));
        CHECK(gfx && gfx->name == "gfx.bin");
        Bytes d;
        CHECK(prog && zip.read(*prog, d) && to_string(d) == "program bytes");
        CHECK(gfx && zip.read(*gfx, d) && to_string(d) == "graphics");   // second entry, same archive
        CHECK(!zip.read(*zip.find("secret.bin"), d) && zip.error() == ZipError::Encrypted);
        CHECK(!zip.read(*zip.find("packed.bin"), d) && zip.error() == ZipError::UnsupportedMethod);
        CHECK(!zip.read(*zip.find("broken.bin"), d) && zip.error() == ZipError::CrcMismatch);
        CHECK(gfx && zip.read(*gfx, d) && zip.error() == ZipError::None);   // error cleared by a good read

        // ROM helper skips the encrypted entry, reports reasons
        ZipError err = ZipError::None;
        const Bytes enc = buildZip({ { "game.sfc", "x", 1 } });
        CHECK(!zipReadRomFromMemory(enc.data(), enc.size(), {".sfc"}, d, nullptr, &err) && err == ZipError::Encrypted);
        const Bytes empty = buildZip({});
        CHECK(!zipReadRomFromMemory(empty.data(), empty.size(), {".sfc"}, d, nullptr, &err) && err == ZipError::NoEntry);
        const uint8_t notZip[64] = { 'h', 'e', 'l', 'l', 'o' };
        CHECK(!zipReadRomFromMemory(notZip, sizeof(notZip), {".sfc"}, d, nullptr, &err) && err == ZipError::NotZip);
        Bytes lie = buildZip({ { "a.sfc", "abc" } });
        lie[lie.size() - 22 + 10] = 0xFF; lie[lie.size() - 22 + 11] = 0xFF;   // 65535 entries, no Zip64 record
        CHECK(!zipReadRomFromMemory(lie.data(), lie.size(), {".sfc"}, d, nullptr, &err) && err == ZipError::Corrupt);
        Bytes badDeflate(kTestZip, kTestZip + sizeof(kTestZip));
        badDeflate[38] = 0xFF;   // first byte of the compressed data: reserved block type
        CHECK(!zipReadRomFromMemory(badDeflate.data(), badDeflate.size(), {".sfc"}, d, nullptr, &err) && err == ZipError::BadData);
        CHECK(!zipReadRom("no_such_file.zip", {".sfc"}, d, nullptr, &err) && err == ZipError::OpenFailed);
        CHECK(std::strlen(zipErrorText(ZipError::UnsupportedMethod)) > 10);
    }

    // Zip64 records (end record, locator, extra fields)
    {
        const Bytes z = buildZip({ { "a.bin", "first" }, { "game.sfc", "the rom data" } }, true);
        ZipArchive zip;
        CHECK(zip.openMemory(z.data(), z.size()));
        CHECK(zip.entries().size() == 2 && zip.entries()[1].size == 12 && zip.entries()[1].localOffset > 0);
        Bytes d;
        CHECK(zip.find("game.sfc") && zip.read(*zip.find("game.sfc"), d) && to_string(d) == "the rom data");
        std::string name2;
        CHECK(zipReadRomFromMemory(z.data(), z.size(), {".sfc"}, d, &name2) && name2 == "game.sfc");

        Bytes broken = z;
        broken[broken.size() - 22 - 20 + 8] ^= 0x40;   // locator points elsewhere
        ZipError err = ZipError::None;
        CHECK(!zipReadRomFromMemory(broken.data(), broken.size(), {".sfc"}, d, nullptr, &err) && err == ZipError::Corrupt);
    }

    // Unsupported methods are named
    {
        CHECK(std::string(zipMethodName(9)) == "Deflate64" && std::string(zipMethodName(12)) == "bzip2" &&
              std::string(zipMethodName(14)) == "LZMA" && zipMethodName(250) == nullptr);
        const Bytes z = buildZip({ { "game.sfc", "x", 0, 14 }, { "big.sfc", "y", 0, 9 },
                                   { "odd.sfc", "z", 0, 250 }, { "aes.sfc", "w", 0, 99 } });
        ZipArchive zip;
        zip.openMemory(z.data(), z.size());
        Bytes d;
        CHECK(!zip.read(*zip.find("game.sfc"), d) && zip.error() == ZipError::UnsupportedMethod &&
              zip.errorText() == "game.sfc is compressed with LZMA (method 14); only Stored and Deflate are supported");
        CHECK(!zip.read(*zip.find("big.sfc"), d) && zip.errorText().find("Deflate64 (method 9)") != std::string::npos);
        CHECK(!zip.read(*zip.find("odd.sfc"), d) && zip.errorText().find("an unknown method (method 250)") != std::string::npos);
        CHECK(!zip.read(*zip.find("aes.sfc"), d) && zip.error() == ZipError::Encrypted &&
              zip.errorText() == "the file in the zip is encrypted (aes.sfc)");   // WinZip AES counts as encrypted
        std::string text;
        CHECK(!zipReadRomFromMemory(z.data(), z.size(), {".sfc"}, d, nullptr, nullptr, &text) &&
              text.find("LZMA") != std::string::npos);   // ROM helper passes the error text on
    }
}

// ---------------------------------------------------------------- CRC-32

static void test_crc() {
    CHECK(zipCrc32((const uint8_t*)"123456789", 9) == 0xCBF43926u);
    CHECK(zipCrc32(nullptr, 0) == 0u);
    const char* fox = "The quick brown fox jumps over the lazy dog";
    CHECK(zipCrc32((const uint8_t*)fox, std::strlen(fox)) == 0x414FA339u);
    const uint8_t zeros[4] = {0, 0, 0, 0};
    CHECK(zipCrc32(zeros, 4) == 0x2144DF1Cu);
    const uint8_t ff[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(zipCrc32(ff, 4) == 0xFFFFFFFFu);

    // Split segments equal the one-shot value, at every split point of a short
    // buffer and in 3 uneven pieces of a larger one.
    const Bytes data = random_bytes(5000, 0x1234u);
    const uint32_t whole = zipCrc32(data.data(), data.size());
    bool allSplits = true;
    for (size_t cut = 0; cut <= 70; cut++) {
        const uint32_t c = zipCrc32Update(zipCrc32Update(0, data.data(), cut), data.data() + cut, data.size() - cut);
        if (c != whole) allSplits = false;
    }
    CHECK(allSplits);
    uint32_t c = 0;
    c = zipCrc32Update(c, data.data(), 1);
    c = zipCrc32Update(c, data.data() + 1, 1999);
    c = zipCrc32Update(c, data.data() + 2000, 3000);
    CHECK(c == whole);
    CHECK(zipCrc32Update(0, (const uint8_t*)"123456789", 9) == 0xCBF43926u);
    CHECK(zipCrc32Update(0xCBF43926u, nullptr, 0) == 0xCBF43926u);
}

// ---------------------------------------------------------------- DEFLATE

static void roundtrip(const Bytes& in, bool& ok, size_t& packedSize) {
    Bytes packed;
    ok = zipDeflate(ptr(in), in.size(), packed);
    packedSize = packed.size();
    if (!ok) return;
    Bytes out(in.size() + 1);   // never empty, so a null pointer is never passed
    size_t consumed = 0;
    ok = zipInflate(packed.data(), packed.size(), out.data(), in.size(), consumed) &&
         consumed == packed.size() && std::memcmp(out.data(), in.data(), in.size()) == 0;
    // The overload without `consumed` must agree.
    ok = ok && zipInflate(packed.data(), packed.size(), out.data(), in.size());
}

static void test_deflate() {
    bool ok = false;
    size_t ps = 0;

    roundtrip(Bytes(), ok, ps);
    CHECK(ok);   // empty input
    CHECK(ps >= 1 && ps <= 8);

    roundtrip(Bytes(1, 0x41), ok, ps);
    CHECK(ok);   // 1 byte

    roundtrip(Bytes(1000000, 0), ok, ps);
    CHECK(ok);   // highly compressible
    CHECK(ps < 10000);

    Bytes text;
    for (int i = 0; text.size() < 300000; i++) {
        const std::string s = "line " + std::to_string(i % 97) + ": the quick brown fox jumps over the lazy dog\n";
        text.insert(text.end(), s.begin(), s.end());
    }
    roundtrip(text, ok, ps);
    CHECK(ok);
    CHECK(ps < text.size() / 8);

    const Bytes rnd = random_bytes(200000, 0xC0FFEEu);
    roundtrip(rnd, ok, ps);
    CHECK(ok);   // incompressible
    CHECK(ps <= rnd.size() + rnd.size() / 1000 + 64);   // stored blocks: a few bytes of overhead per 64 KB

    // 1 MB mixed buffer: text, zeros, random, a repeating short pattern, text again.
    Bytes mixed;
    mixed.insert(mixed.end(), text.begin(), text.begin() + 250000);
    mixed.insert(mixed.end(), 150000, 0);
    const Bytes r2 = random_bytes(200000, 0xBEEF1u);
    mixed.insert(mixed.end(), r2.begin(), r2.end());
    for (size_t i = 0; i < 200000; i++) mixed.push_back((uint8_t)("abcde"[i % 5]));
    mixed.insert(mixed.end(), text.begin() + 20000, text.end());
    while (mixed.size() < 1048576) mixed.push_back((uint8_t)(mixed.size() * 31u));
    mixed.resize(1048576);
    roundtrip(mixed, ok, ps);
    CHECK(ok);
    CHECK(ps < mixed.size());

    // A short repeating pattern and every single byte value.
    Bytes all(256);
    for (int i = 0; i < 256; i++) all[(size_t)i] = (uint8_t)i;
    roundtrip(all, ok, ps);
    CHECK(ok);

    // zipInflate details: `consumed` ignores trailing bytes; wrong sizes fail.
    {
        Bytes packed;
        CHECK(zipDeflate(text.data(), text.size(), packed));
        const size_t n = packed.size();
        Bytes withTail = packed;
        const Bytes junk = random_bytes(37, 9u);
        withTail.insert(withTail.end(), junk.begin(), junk.end());
        Bytes out(text.size());
        size_t consumed = 0;
        CHECK(zipInflate(withTail.data(), withTail.size(), out.data(), out.size(), consumed));
        CHECK(consumed == n);
        CHECK(out == text);

        Bytes tooSmall(text.size() - 1);
        CHECK(!zipInflate(packed.data(), packed.size(), tooSmall.data(), tooSmall.size()));   // output too small
        Bytes tooBig(text.size() + 1);
        CHECK(!zipInflate(packed.data(), packed.size(), tooBig.data(), tooBig.size()));       // output size must match exactly
        CHECK(!zipInflate(packed.data(), n / 2, out.data(), out.size()));                     // truncated input
        CHECK(!zipInflate(packed.data(), 0, out.data(), out.size()));
        const uint8_t reserved[] = { 0x07 };   // BFINAL=1, BTYPE=3 (reserved)
        uint8_t one[1];
        CHECK(!zipInflate(reserved, 1, one, 1));
    }

    // A stored block built by hand: BFINAL=1, BTYPE=0, LEN=3, NLEN=~3, "abc".
    {
        const uint8_t blk[] = { 0x01, 0x03, 0x00, 0xFC, 0xFF, 'a', 'b', 'c' };
        uint8_t out[3];
        size_t consumed = 0;
        CHECK(zipInflate(blk, sizeof(blk), out, 3, consumed) && consumed == sizeof(blk) && std::memcmp(out, "abc", 3) == 0);
        uint8_t badLen[sizeof(blk)];
        std::memcpy(badLen, blk, sizeof(blk));
        badLen[3] = 0x00;   // NLEN no longer the complement of LEN
        CHECK(!zipInflate(badLen, sizeof(badLen), out, 3));
    }
}

// ---------------------------------------------------------------- writer

static void test_writer(const fs::path& dir) {
    const Bytes alpha = to_bytes(std::string(5000, 'a') + "end");   // compresses well
    const Bytes noise = random_bytes(3000, 77u);                     // stored
    const Bytes beta = to_bytes("beta contents, version 1");

    // Create: add, close, reopen, read back with the CRC checked.
    const fs::path z1 = dir / "create.zip";
    {
        ZipWriter w;
        CHECK(w.open(z1, ZipWriteMode::Create));
        CHECK(w.add("roms/alpha.bin", alpha.data(), alpha.size()));
        CHECK(w.add("noise.dat", noise.data(), noise.size()));
        CHECK(w.add("empty.txt", nullptr, 0));
        CHECK(w.add("back\\slash.txt", beta.data(), beta.size()));   // stored with '/'
        CHECK(!fs::exists(z1));   // nothing on disk before close()
        CHECK(w.close());
        CHECK(w.error() == ZipError::None);
    }
    {
        ZipArchive z;
        CHECK(z.open(z1));
        CHECK(z.entries().size() == 4);
        const ZipEntry* a = z.find("roms/alpha.bin");
        const ZipEntry* n = z.find("noise.dat");
        const ZipEntry* e = z.find("empty.txt");
        const ZipEntry* b = z.find("back/slash.txt");
        CHECK(a && n && e && b);
        if (a && n && e && b) {
            CHECK(a->method == 8 && a->size == alpha.size() && a->compressedSize < alpha.size());
            CHECK(a->crc == zipCrc32(alpha.data(), alpha.size()));
            CHECK(n->method == 0 && n->compressedSize == n->size);   // not smaller: Stored
            CHECK(e->size == 0);
            CHECK(b->name == "back/slash.txt");
            Bytes d;
            CHECK(z.read(*a, d) && d == alpha);
            CHECK(z.read(*n, d) && d == noise);
            CHECK(z.read(*e, d) && d.empty());
            CHECK(z.read(*b, d) && d == beta);
            CHECK(z.findCrc(zipCrc32(noise.data(), noise.size())) == n);
        }
    }

    // Append: add a new entry, replace an existing name (any case, other separator).
    {
        ZipWriter w;
        CHECK(w.open(z1, ZipWriteMode::Append));
        const Bytes beta2 = to_bytes("beta contents, version 2 (longer than before)");
        CHECK(w.add("gamma.txt", beta2.data(), beta2.size()));
        CHECK(w.add("ROMS\\ALPHA.BIN", beta2.data(), beta2.size()));   // replaces roms/alpha.bin
        CHECK(w.close());
        ZipArchive z;
        CHECK(z.open(z1));
        CHECK(z.entries().size() == 5);   // 4 old + gamma - nothing duplicated
        int alphaCount = 0;
        for (const ZipEntry& e : z.entries())
            if (e.name == "roms/alpha.bin" || e.name == "ROMS/ALPHA.BIN") ++alphaCount;
        CHECK(alphaCount == 1);
        Bytes d;
        CHECK(z.find("roms/alpha.bin") && z.read(*z.find("roms/alpha.bin"), d) && d == beta2);
        CHECK(z.find("gamma.txt") && z.read(*z.find("gamma.txt"), d) && d == beta2);
        // Carried-over entries are intact.
        CHECK(z.find("noise.dat") && z.read(*z.find("noise.dat"), d) && d == noise);
        CHECK(z.find("back/slash.txt") && z.read(*z.find("back/slash.txt"), d) && d == beta);
        CHECK(z.find("empty.txt") && z.read(*z.find("empty.txt"), d) && d.empty());
    }

    // Create over an existing archive replaces everything.
    {
        ZipWriter w;
        CHECK(w.open(z1, ZipWriteMode::Create));
        CHECK(w.add("only.txt", beta.data(), beta.size()));
        CHECK(w.close());
        ZipArchive z;
        CHECK(z.open(z1) && z.entries().size() == 1 && z.find("only.txt"));
    }

    // Append to a missing file is the same as Create.
    {
        const fs::path z2 = dir / "append_missing.zip";
        ZipWriter w;
        CHECK(w.open(z2, ZipWriteMode::Append));
        CHECK(w.add("x.txt", beta.data(), beta.size()));
        CHECK(w.close());
        Bytes d;
        CHECK(read_entry(z2, "x.txt", d) && d == beta);
    }

    // A single name added twice in one session keeps the last one.
    {
        const fs::path z3 = dir / "twice.zip";
        ZipWriter w;
        CHECK(w.open(z3, ZipWriteMode::Create));
        const Bytes one = to_bytes("one"), two = to_bytes("two!");
        CHECK(w.add("same.txt", one.data(), one.size()));
        CHECK(w.add("SAME.txt", two.data(), two.size()));
        CHECK(w.close());
        ZipArchive z;
        Bytes d;
        CHECK(z.open(z3) && z.entries().size() == 1 && z.read(z.entries()[0], d) && d == two);
    }

    // zipAddFile: create, add, replace.
    {
        const fs::path z4 = dir / "addfile.zip";
        ZipError err = ZipError::NoEntry;
        const Bytes v1 = to_bytes("first"), v2 = to_bytes("second version"), other = to_bytes("other");
        CHECK(zipAddFile(z4, "a.txt", v1.data(), v1.size(), &err) && err == ZipError::None);
        CHECK(zipAddFile(z4, "b.txt", other.data(), other.size()));
        CHECK(zipAddFile(z4, "A.TXT", v2.data(), v2.size(), &err));
        ZipArchive z;
        Bytes d;
        CHECK(z.open(z4) && z.entries().size() == 2);
        CHECK(z.find("a.txt") && z.read(*z.find("a.txt"), d) && d == v2);
        CHECK(z.find("b.txt") && z.read(*z.find("b.txt"), d) && d == other);
        z.close();
        CHECK(!zipAddFile(z4, "../evil.txt", v1.data(), v1.size(), &err) && err == ZipError::BadName);
        CHECK(count_files(dir) >= 1);
    }

    // Rejected names give BadName and leave the archive alone.
    {
        const fs::path z5 = dir / "badnames.zip";
        ZipWriter w;
        CHECK(w.open(z5, ZipWriteMode::Create));
        const uint8_t b = 'x';
        const char* bad[] = { "", "/abs.txt", "\\abs.txt", "C:evil.txt", "c:\\evil.txt", "..", "../x.txt",
                              "a/../b.txt", "a\\..\\b.txt", "dir/", "dir\\", "a/b/" };
        for (const char* name : bad) {
            const bool added = w.add(name, &b, 1);
            CHECK(!added);
            CHECK(w.error() == ZipError::BadName);
            CHECK(std::strlen(zipErrorText(ZipError::BadName)) > 10);
        }
        CHECK(!w.add(std::string_view("a\0b", 3), &b, 1));   // embedded NUL
        const std::string longName(65536, 'n');
        CHECK(!w.add(longName, &b, 1));                      // over 65535 bytes
        CHECK(w.error() == ZipError::BadName);
        CHECK(w.add("fine..name.txt", &b, 1));               // ".." only counts as a whole component
        CHECK(w.add("dir/ok.txt", &b, 1));
        CHECK(w.close());
        ZipArchive z;
        CHECK(z.open(z5) && z.entries().size() == 2);
    }

    // A writer destroyed without close() writes nothing and leaves no temp file.
    {
        const fs::path z6 = dir / "never.zip";
        {
            ZipWriter w;
            CHECK(w.open(z6, ZipWriteMode::Create));
            CHECK(w.add("x.txt", beta.data(), beta.size()));
        }
        CHECK(!fs::exists(z6));

        // And an existing archive stays byte for byte the same.
        const fs::path z7 = dir / "keep.zip";
        CHECK(zipAddFile(z7, "k.txt", beta.data(), beta.size()));
        const Bytes before = read_file(z7);
        const size_t filesBefore = count_files(dir);
        {
            ZipWriter w;
            CHECK(w.open(z7, ZipWriteMode::Append));
            const Bytes more = to_bytes("more");
            CHECK(w.add("more.txt", more.data(), more.size()));
        }
        CHECK(read_file(z7) == before);
        CHECK(count_files(dir) == filesBefore);
    }

    // After close() no "<zip>.tmp..." file is left in the folder.
    {
        const fs::path sub = dir / "clean";
        fs::create_directories(sub);
        CHECK(zipAddFile(sub / "c.zip", "c.txt", beta.data(), beta.size()));
        CHECK(count_files(sub) == 1);
    }

    // Append to something that is not a zip fails with the reader's error and writes nothing.
    {
        const fs::path junk = dir / "junk.zip";
        const Bytes garbage = random_bytes(500, 5u);
        write_file(junk, garbage);
        ZipWriter w;
        CHECK(!w.open(junk, ZipWriteMode::Append));
        CHECK(w.error() == ZipError::NotZip);
        CHECK(!w.errorText().empty());
        CHECK(read_file(junk) == garbage);
    }

    // add() before open() fails cleanly.
    {
        ZipWriter w;
        const uint8_t b = 1;
        CHECK(!w.add("x", &b, 1));
        CHECK(!w.close());
    }

    // Non-ASCII entry name (UTF-8) survives the round trip.
    {
        const fs::path z8 = dir / "utf8name.zip";
        const std::string uname = "caf\xC3\xA9/\xE6\x97\xA5\xE6\x9C\xAC.txt";
        CHECK(zipAddFile(z8, uname, beta.data(), beta.size()));
        ZipArchive z;
        Bytes d;
        CHECK(z.open(z8) && z.entries().size() == 1 && z.entries()[0].name == uname);
        CHECK(z.find(uname) && z.read(*z.find(uname), d) && d == beta);
    }

    // A larger entry (1 MB mixed) written and read back.
    {
        Bytes big = random_bytes(400000, 3u);
        big.insert(big.end(), 600000, 'z');
        const fs::path z9 = dir / "big.zip";
        CHECK(zipAddFile(z9, "big.bin", big.data(), big.size()));
        Bytes d;
        CHECK(read_entry(z9, "big.bin", d) && d == big);
    }
}

// ---------------------------------------------------------------- reader from disk

static void test_reader_files(const fs::path& dir) {
    const Bytes content = to_bytes(std::string(2000, 'q'));

    // Non-ASCII archive path, for the writer and the reader.
    {
        const fs::path up = dir / make_path("arch\xC3\xADve_\xE6\x97\xA5\xE6\x9C\xAC.zip");
        CHECK(zipAddFile(up, "in.txt", content.data(), content.size()));
        CHECK(fs::exists(up));
        ZipArchive z;
        Bytes d;
        CHECK(z.open(up) && z.find("in.txt") && z.read(*z.find("in.txt"), d) && d == content);
        z.close();
        Bytes rom;
        std::string en;
        CHECK(zipReadRom(up, {".txt"}, rom, &en) && en == "in.txt" && rom == content);
    }

    // open() keeps the file open; close() releases it (Windows cannot delete an open file).
    {
        const fs::path p = dir / "release.zip";
        CHECK(zipAddFile(p, "r.txt", content.data(), content.size()));
        ZipArchive z;
        CHECK(z.open(p));
        z.close();
        std::error_code ec;
        CHECK(fs::remove(p, ec) && !ec);
    }

    // openMemory
    {
        const Bytes z = buildZip({ { "one.bin", "1111" }, { "two.bin", "22" } });
        ZipArchive a;
        CHECK(a.openMemory(z.data(), z.size()) && a.entries().size() == 2);
        Bytes d;
        CHECK(a.read(a.entries()[1], d) && to_string(d) == "22");
        CHECK(a.open(dir / "no_such.zip") == false);   // a failed open leaves the archive empty
        CHECK(a.entries().empty());
        CHECK(a.openMemory(z.data(), z.size()) && a.entries().size() == 2);   // and it can be reused
        CHECK(!a.openMemory(nullptr, 0) && a.error() == ZipError::NotZip);
        CHECK(a.entries().empty());
    }

    // find(): case, separators, bare name, exact match wins.
    {
        const Bytes z = buildZip({ { "roms/a.bin", "in folder" }, { "a.bin", "at root" }, { "sub\\dir\\Deep.BIN", "deep" } });
        ZipArchive a;
        CHECK(a.openMemory(z.data(), z.size()));
        const ZipEntry* root = a.find("a.bin");
        CHECK(root && root->name == "a.bin");                      // exact full-path match wins over roms/a.bin
        const ZipEntry* folder = a.find("ROMS/A.BIN");
        CHECK(folder && folder->name == "roms/a.bin");
        CHECK(a.find("roms\\a.bin") == folder);                    // '\' counts as '/' in the query
        CHECK(a.find("Roms\\A.bin") == folder);
        const ZipEntry* deep = a.find("deep.bin");                 // bare name matches inside folders
        CHECK(deep && deep->name == "sub\\dir\\Deep.BIN");         // name is reported as stored
        CHECK(a.find("SUB/DIR/DEEP.BIN") == deep);                 // '/' in the query matches stored '\'
        CHECK(a.find("dir/deep.bin") == nullptr);                  // partial folder path is not a match
        CHECK(a.find("") == nullptr);
        CHECK(a.find("nothing") == nullptr);

        const Bytes z2 = buildZip({ { "roms/a.bin", "in folder" }, { "a.bin", "at root" } });
        ZipArchive b;
        CHECK(b.openMemory(z2.data(), z2.size()));
        CHECK(b.find("a.bin") && b.find("a.bin")->name == "a.bin");
        // findCrc
        CHECK(b.findCrc(zipCrc32((const uint8_t*)"at root", 7)) == b.find("a.bin"));
        CHECK(b.findCrc(0xDEADBEEFu) == nullptr);
    }

    // Error cases.
    {
        ZipArchive a;
        CHECK(!a.open(dir / "missing.zip"));
        CHECK(a.error() == ZipError::OpenFailed);
        CHECK(!a.errorText().empty());

        const fs::path notzip = dir / "notzip.zip";
        write_file(notzip, random_bytes(4096, 11u));
        CHECK(!a.open(notzip));
        CHECK(a.error() == ZipError::NotZip);

        const fs::path tiny = dir / "tiny.zip";
        write_file(tiny, to_bytes("PK"));
        CHECK(!a.open(tiny));
        CHECK(a.error() == ZipError::NotZip);

        const fs::path emptyf = dir / "emptyfile.zip";
        write_file(emptyf, Bytes());
        CHECK(!a.open(emptyf));
        CHECK(a.error() == ZipError::NotZip);

        // Truncated archive: the end of central directory is gone, so NotZip
        // (the header documents NotZip as "no end of central directory record").
        const fs::path good = dir / "good.zip";
        CHECK(zipAddFile(good, "g.txt", content.data(), content.size()));
        const Bytes goodBytes = read_file(good);
        CHECK(goodBytes.size() > 40);
        for (size_t cut : { goodBytes.size() - 1, goodBytes.size() - 10, goodBytes.size() / 2, (size_t)30 }) {
            const fs::path tr = dir / "trunc.zip";
            write_file(tr, Bytes(goodBytes.begin(), goodBytes.begin() + (std::ptrdiff_t)cut));
            ZipArchive t;
            const bool opened = t.open(tr);
            CHECK(!opened);
            CHECK(t.error() == ZipError::NotZip || t.error() == ZipError::Corrupt);
            CHECK(t.entries().empty());
        }

        // Corrupted compressed byte (Deflate entry): BadData or CrcMismatch.
        const Bytes pattern = random_bytes(300, 4u);
        Bytes compressible;
        for (int i = 0; i < 40; i++) compressible.insert(compressible.end(), pattern.begin(), pattern.begin() + 100);
        const fs::path dz = dir / "defl.zip";
        CHECK(zipAddFile(dz, "d.bin", compressible.data(), compressible.size()));
        {
            ZipArchive m;
            CHECK(m.open(dz));
            const ZipEntry* e = m.find("d.bin");
            CHECK(e && e->method == 8);
            if (e && e->method == 8) {
                Bytes img = read_file(dz);
                const size_t dataOff = (size_t)e->localOffset + 30 + e->name.size();   // writer writes no local extra field
                CHECK(dataOff + e->compressedSize <= img.size());
                // Flip every compressed byte in turn. A flip is either rejected
                // with BadData or CrcMismatch, or (only when it hit padding bits
                // after the last code) the data still decodes to the original.
                int rejected = 0, unchanged = 0, wrong = 0;
                for (size_t k = 0; k < (size_t)e->compressedSize; k++) {
                    Bytes copy = img;
                    copy[dataOff + k] ^= 0x5A;
                    ZipArchive c;
                    Bytes d;
                    if (!c.openMemory(copy.data(), copy.size()) || !c.find("d.bin")) { ++wrong; continue; }
                    if (c.read(*c.find("d.bin"), d)) {
                        if (d == compressible) ++unchanged; else ++wrong;
                    } else if (c.error() == ZipError::BadData || c.error() == ZipError::CrcMismatch) {
                        ++rejected;
                    } else {
                        ++wrong;
                    }
                }
                CHECK(wrong == 0);
                CHECK(rejected >= (int)e->compressedSize - 1);   // at most the padding byte slips through
                CHECK(unchanged <= 1);
            }
        }
        // Stored entry with a flipped byte: CrcMismatch.
        {
            const Bytes zs = buildZip({ { "s.bin", "stored data here" } });
            Bytes copy = zs;
            copy[30 + 5 + 3] ^= 0x01;   // inside the data
            ZipArchive c;
            Bytes d;
            CHECK(c.openMemory(copy.data(), copy.size()) && c.find("s.bin"));
            CHECK(!c.read(*c.find("s.bin"), d) && c.error() == ZipError::CrcMismatch);
        }
        // Same through a file on disk.
        {
            const Bytes zs = buildZip({ { "s.bin", "stored data here" } });
            Bytes copy = zs;
            copy[30 + 5 + 3] ^= 0x01;
            const fs::path cp = dir / "crcbad.zip";
            write_file(cp, copy);
            ZipArchive c;
            Bytes d;
            CHECK(c.open(cp) && c.find("s.bin"));
            CHECK(!c.read(*c.find("s.bin"), d) && c.error() == ZipError::CrcMismatch);
        }
    }

    // Every ZipError value has text.
    for (int e = (int)ZipError::None; e <= (int)ZipError::WriteFailed; e++) {
        const char* t = zipErrorText((ZipError)e);
        CHECK(t && *t);
    }
}

// ---------------------------------------------------------------- large entries

static void test_large_entry(const fs::path& dir) {
    // An entry over the old 256 MiB limit goes through the writer and back
    // through the reader. Mostly zeros so it compresses quickly, with the
    // block number stamped every 4096 bytes so misplaced data is seen.
    {
        const size_t size = 300u * 1024u * 1024u + 12345u;
        Bytes big(size, 0);
        for (size_t i = 0; i + 4 <= size; i += 4096) {
            const uint32_t n = (uint32_t)(i / 4096);
            big[i] = (uint8_t)n; big[i + 1] = (uint8_t)(n >> 8);
            big[i + 2] = (uint8_t)(n >> 16); big[i + 3] = (uint8_t)(n >> 24);
        }
        const fs::path zipPath = dir / "large.zip";
        ZipWriter w;
        CHECK(w.open(zipPath, ZipWriteMode::Create));
        CHECK(w.add("big.bin", big.data(), big.size()));
        CHECK(w.close());

        ZipArchive a;
        CHECK(a.open(zipPath));
        const ZipEntry* e = a.find("big.bin");
        CHECK(e != nullptr);
        if (e) {
            CHECK(e->size == size);
            CHECK(e->method == 8);
            Bytes out;
            CHECK(a.read(*e, out));
            CHECK(a.error() == ZipError::None);
            CHECK(out.size() == size);
            CHECK(out.size() == size && std::memcmp(out.data(), big.data(), size) == 0);
        }
        a.close();
        std::error_code ec;
        fs::remove(zipPath, ec);
    }

    // The limit itself, without the memory: a directory that claims a size
    // over it is TooLarge before anything is allocated; one at the limit gets
    // past that check and fails on the impossible expansion ratio instead.
    {
        TestEntry t;
        t.name = "claim.bin";
        t.data = "x";
        t.method = 8;
        Bytes z = buildZip({t});
        const size_t cd = 30 + t.name.size() + t.data.size();   // central directory record
        const auto setSize = [&](uint32_t v) {
            z[cd + 24] = (uint8_t)v; z[cd + 25] = (uint8_t)(v >> 8);
            z[cd + 26] = (uint8_t)(v >> 16); z[cd + 27] = (uint8_t)(v >> 24);
        };
        Bytes out;
        setSize(0x7FFFFFF1u);
        ZipArchive over;
        CHECK(over.openMemory(z.data(), z.size()));
        CHECK(over.entries().size() == 1);
        if (over.entries().size() == 1) {
            CHECK(!over.read(over.entries()[0], out));
            CHECK(over.error() == ZipError::TooLarge);
        }
        setSize(0x7FFFFFF0u);
        ZipArchive at;
        CHECK(at.openMemory(z.data(), z.size()));
        CHECK(at.entries().size() == 1);
        if (at.entries().size() == 1) {
            CHECK(!at.read(at.entries()[0], out));
            CHECK(at.error() == ZipError::BadData);
        }
    }
}

// ---------------------------------------------------------------- main

int main() {
    const fs::path dir = make_temp_dir();

    test_legacy_reader();
    test_crc();
    test_deflate();
    test_writer(dir);
    test_reader_files(dir);
    test_large_entry(dir);

    std::error_code ec;
    fs::remove_all(dir, ec);

    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
