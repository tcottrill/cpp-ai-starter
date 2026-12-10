// Self-contained tests for the shared WebP decoder. No framework.
// Build and run: tests\build_and_run.bat [c++17|c++20]
//
// The decoder has no encoder to round-trip with, so the tests use small WebP
// files in tests\data written by Pillow (libwebp) with make_test_data.py, and
// next to each a .rgba file holding Pillow's decode of it. The loader must match
// those pixels exactly: libwebp is the reference. Other checks build containers
// by hand from those files (missing pad byte, stray ALPH, animation flag) and
// throw truncated and mutated input at the decoder.
//
// Usage: webp_loader_tests [data_folder]

#include "webp_loader.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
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

typedef std::vector<unsigned char> Bytes;

struct Case {
    const char* name;
    int w, h, channels;
};
// Every file in tests\data (see make_test_data.py for what each one exercises).
static const Case kCases[] = {
    {"lossy_17x33_q75", 17, 33, 3},
    {"lossy_64x48_q10", 64, 48, 3},
    {"lossy_64x48_q100_m6", 64, 48, 3},
    {"lossy_1x1", 1, 1, 3},
    {"lossy_alpha_17x33", 17, 33, 4},
    {"lossy_alpha_17x33_aq30", 17, 33, 4},
    {"lossless_17x33", 17, 33, 3},
    {"lossless_alpha_17x33", 17, 33, 4},
    {"lossless_1x1", 1, 1, 3},
    {"lossless_pal2_17x33", 17, 33, 3},
    {"lossless_pal11_17x33", 17, 33, 3},
    {"lossless_pal200_alpha_17x33", 17, 33, 4},
    {"nearlossless_64x48", 64, 48, 3},
};

// ---------------------------------------------------------------- helpers

static fs::path g_data;

static Bytes read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static std::FILE* open_rb(const std::string& path) {
    std::FILE* f = nullptr;
#if defined(_MSC_VER)
    if (fopen_s(&f, path.c_str(), "rb") != 0) f = nullptr;
#else
    f = std::fopen(path.c_str(), "rb");
#endif
    return f;
}

static fs::path webp_path(const Case& c) { return g_data / (std::string(c.name) + ".webp"); }
static Bytes webp(const Case& c) { return read_file(webp_path(c)); }
static Bytes reference(const Case& c) { return read_file(g_data / (std::string(c.name) + ".rgba")); }

struct FreePixels {
    void operator()(unsigned char* p) const { webp_loader::image_free(p); }
};
typedef std::unique_ptr<unsigned char, FreePixels> Pixels;

struct Loaded {
    Pixels px;
    int w = -1, h = -1, src = -1;
    Bytes bytes(int channels) const {
        if (!px) return Bytes();
        return Bytes(px.get(), px.get() + (size_t)w * h * channels);
    }
};

static Loaded decode(const Bytes& b, int desired) {
    Loaded l;
    l.px.reset(webp_loader::load_from_memory(b.empty() ? nullptr : b.data(), (int)b.size(), &l.w, &l.h, &l.src, desired));
    return l;
}

static uint32_t le32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static void put32(Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = (unsigned char)(v >> (8 * i));
}
static void append_chunk(Bytes& out, const char* tag, const unsigned char* data, size_t n) {
    out.insert(out.end(), tag, tag + 4);
    for (int i = 0; i < 4; ++i) out.push_back((unsigned char)(n >> (8 * i)));
    out.insert(out.end(), data, data + n);
    if (n % 2) out.push_back(0);
}
static Bytes riff(const Bytes& chunks) {
    Bytes out = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'};
    out.insert(out.end(), chunks.begin(), chunks.end());
    put32(out, 4, (uint32_t)(out.size() - 8));
    return out;
}
// VP8X header chunk with the given flags and canvas size.
static void append_vp8x(Bytes& out, unsigned char flags, int w, int h) {
    unsigned char d[10] = {flags, 0, 0, 0,
                           (unsigned char)(w - 1), (unsigned char)((w - 1) >> 8), (unsigned char)((w - 1) >> 16),
                           (unsigned char)(h - 1), (unsigned char)((h - 1) >> 8), (unsigned char)((h - 1) >> 16)};
    append_chunk(out, "VP8X", d, sizeof d);
}

static bool find_data_dir(int argc, char** argv) {
    std::vector<fs::path> candidates;
    if (argc > 1) candidates.push_back(argv[1]);
    candidates.push_back("data");
    candidates.push_back("tests/data");
    candidates.push_back("../data");
    candidates.push_back("../tests/data");
    for (const auto& c : candidates) {
        std::error_code ec;
        if (fs::exists(c / "lossy_17x33_q75.webp", ec)) { g_data = c; return true; }
    }
    return false;
}

// ---------------------------------------------------------------- tests

// Pixels from every entry point must equal libwebp's decode.
static void test_reference_pixels() {
    for (const Case& c : kCases) {
        const Bytes file = webp(c);
        const Bytes ref = reference(c);
        CHECK(!file.empty() && ref.size() == (size_t)c.w * c.h * 4);

        Loaded rgba = decode(file, webp_loader::rgba);
        CHECK(rgba.px && rgba.w == c.w && rgba.h == c.h && rgba.src == c.channels);
        CHECK(webp_loader::failure_reason() == nullptr);
        const bool same = rgba.bytes(4) == ref;
        CHECK(same);
        if (!same) std::printf("  pixels differ: %s\n", c.name);

        // keep_channels returns the source's channels.
        Loaded keep = decode(file, webp_loader::keep_channels);
        CHECK(keep.px && keep.src == c.channels);
        if (keep.px) {
            bool ok = true;
            for (size_t i = 0; i < (size_t)c.w * c.h; ++i)
                for (int k = 0; k < c.channels; ++k)
                    ok &= keep.px.get()[i * c.channels + k] == ref[i * 4 + k];
            CHECK(ok);
        }

        int w = 0, h = 0, ch = 0;
        CHECK(webp_loader::info_from_memory(file.data(), (int)file.size(), &w, &h, &ch));
        CHECK(w == c.w && h == c.h && ch == c.channels);

        // Path, narrow filename and FILE* entry points.
        Loaded p;
        p.px.reset(webp_loader::load(webp_path(c), &p.w, &p.h, &p.src, 4));
        CHECK(p.bytes(4) == ref);
        const std::string narrow = webp_path(c).string();
        Loaded n;
        n.px.reset(webp_loader::load(narrow.c_str(), &n.w, &n.h, &n.src, 4));
        CHECK(n.bytes(4) == ref);
        CHECK(webp_loader::info(webp_path(c), &w, &h, &ch) && w == c.w && h == c.h);
        CHECK(webp_loader::info(narrow.c_str(), &w, &h, &ch) && w == c.w && h == c.h);

        if (std::FILE* f = open_rb(narrow)) {
            w = h = ch = 0;
            CHECK(webp_loader::info_from_file(f, &w, &h, &ch) && w == c.w && h == c.h && ch == c.channels);
            CHECK(std::ftell(f) == 0); // info restores the position
            Loaded s;
            s.px.reset(webp_loader::load_from_file(f, &s.w, &s.h, &s.src, 4));
            CHECK(s.bytes(4) == ref);
            CHECK(std::ftell(f) == (long)file.size()); // load leaves it after the container
            std::fclose(f);
        } else {
            CHECK(false);
        }

        // Null output pointers are allowed.
        Pixels quiet(webp_loader::load_from_memory(file.data(), (int)file.size(), nullptr, nullptr, nullptr));
        CHECK(quiet != nullptr);
        CHECK(webp_loader::info_from_memory(file.data(), (int)file.size(), nullptr, nullptr, nullptr));
    }
}

// Gray, gray+alpha and RGB are derived from RGBA in a fixed way.
static void test_channel_conversions() {
    for (const Case& c : kCases) {
        const Bytes file = webp(c);
        Loaded rgba = decode(file, 4);
        if (!rgba.px) { CHECK(false); continue; }
        const size_t count = (size_t)c.w * c.h;
        for (int desired = 1; desired <= 3; ++desired) {
            Loaded l = decode(file, desired);
            CHECK(l.px && l.w == c.w && l.h == c.h && l.src == c.channels);
            if (!l.px) continue;
            bool ok = true;
            for (size_t i = 0; i < count; ++i) {
                const unsigned char* s = rgba.px.get() + i * 4;
                const unsigned char* d = l.px.get() + i * desired;
                if (desired == 3) {
                    ok &= d[0] == s[0] && d[1] == s[1] && d[2] == s[2];
                } else {
                    ok &= d[0] == (unsigned char)((77 * s[0] + 150 * s[1] + 29 * s[2]) >> 8);
                    if (desired == 2) ok &= d[1] == s[3];
                }
            }
            CHECK(ok);
        }
    }
}

static void test_flip() {
    const Case& c = kCases[4]; // lossy with alpha, odd height
    const Bytes file = webp(c);
    Loaded up = decode(file, 4);
    webp_loader::set_flip_vertically_on_load(1);
    Loaded down = decode(file, 4);
    webp_loader::set_flip_vertically_on_load(0);
    CHECK(up.px && down.px);
    if (up.px && down.px) {
        bool ok = true;
        const size_t row = (size_t)c.w * 4;
        for (int y = 0; y < c.h; ++y)
            ok &= std::memcmp(up.px.get() + y * row, down.px.get() + (c.h - 1 - y) * row, row) == 0;
        CHECK(ok);
    }
}

// Bad input fails cleanly with a reason; success clears it again.
static void test_failures() {
    int w = 7, h = 7, c = 7;
    auto fails = [&](const Bytes& b, int desired = 4) {
        w = h = c = 7;
        Pixels p(webp_loader::load_from_memory(b.empty() ? nullptr : b.data(), (int)b.size(), &w, &h, &c, desired));
        const bool failed = !p && webp_loader::failure_reason() != nullptr && w == 7 && h == 7 && c == 7;
        return failed;
    };
    const Bytes good = webp(kCases[0]);

    CHECK(!webp_loader::load_from_memory(nullptr, 100, &w, &h, &c));
    CHECK(webp_loader::failure_reason() != nullptr);
    CHECK(!webp_loader::load_from_memory(good.data(), -1, &w, &h, &c));
    CHECK(fails(Bytes()));
    CHECK(fails(Bytes(64, 0)));
    CHECK(fails(good, 5));
    CHECK(fails(good, -1));
    CHECK(!webp_loader::info_from_memory(nullptr, 0, &w, &h, &c));

    Bytes not_webp = good;
    not_webp[8] = 'X';
    CHECK(fails(not_webp));
    Bytes oversize = good;
    put32(oversize, 4, (uint32_t)good.size()); // claims more than the file holds
    CHECK(fails(oversize));

    // Every truncation of every file fails without crashing.
    int truncations_ok = 0, truncations = 0;
    for (const Case& k : kCases) {
        const Bytes file = webp(k);
        for (size_t n = 0; n < file.size(); ++n) {
            ++truncations;
            truncations_ok += fails(Bytes(file.begin(), file.begin() + n));
        }
    }
    CHECK(truncations_ok == truncations);

    // Animated containers are refused.
    {
        Bytes chunks;
        append_vp8x(chunks, 0x02, 17, 33);
        const Bytes inner = webp(kCases[0]);
        chunks.insert(chunks.end(), inner.begin() + 12, inner.end());
        CHECK(fails(riff(chunks)));
        CHECK(!webp_loader::info_from_memory(riff(chunks).data(), (int)riff(chunks).size(), &w, &h, &c));
    }
    // VP8X canvas that disagrees with the image.
    {
        Bytes chunks;
        append_vp8x(chunks, 0, 18, 33);
        const Bytes inner = webp(kCases[0]);
        chunks.insert(chunks.end(), inner.begin() + 12, inner.end());
        CHECK(fails(riff(chunks)));
    }

    CHECK(!webp_loader::load("no_such_file.webp", &w, &h, &c));
    CHECK(!webp_loader::load(g_data / "no_such_file.webp", &w, &h, &c));
    CHECK(!webp_loader::load(static_cast<const char*>(nullptr), &w, &h, &c));
    CHECK(!webp_loader::load_from_file(nullptr, &w, &h, &c));
    CHECK(!webp_loader::info_from_file(nullptr, &w, &h, &c));
    CHECK(!webp_loader::info(static_cast<const char*>(nullptr), &w, &h, &c));

    Pixels ok(webp_loader::load_from_memory(good.data(), (int)good.size(), &w, &h, &c));
    CHECK(ok && webp_loader::failure_reason() == nullptr);
}

// Containers libwebp accepts that are not what an encoder normally writes.
static void test_unusual_containers() {
    // An odd-sized final chunk whose pad byte is missing.
    bool tried = false;
    for (const Case& k : kCases) {
        const Bytes file = webp(k);
        const uint32_t n = le32(file.data() + 16);
        if (std::memcmp(file.data() + 12, "VP8X", 4) == 0 || n % 2 == 0 || file.size() != 20 + n + 1) continue;
        Bytes cut(file.begin(), file.end() - 1);
        put32(cut, 4, (uint32_t)(cut.size() - 8));
        CHECK(decode(cut, 4).bytes(4) == reference(k));
        tried = true;
        break;
    }
    CHECK(tried);

    // Bytes after the RIFF container are ignored.
    {
        Bytes tail = webp(kCases[6]);
        tail.insert(tail.end(), 37, 0xAB);
        CHECK(decode(tail, 4).bytes(4) == reference(kCases[6]));
    }

    // VP8X with an ALPH chunk ahead of a VP8L image: the ALPH is ignored, and
    // an unknown chunk after the image is skipped.
    {
        const Case& k = kCases[7]; // lossless with alpha
        const Bytes inner = webp(k);
        Bytes chunks;
        append_vp8x(chunks, 0x10, k.w, k.h);
        const unsigned char alph[3] = {0, 1, 2};
        append_chunk(chunks, "ALPH", alph, sizeof alph);
        chunks.insert(chunks.end(), inner.begin() + 12, inner.end());
        const unsigned char exif[5] = {'h', 'e', 'l', 'l', 'o'};
        append_chunk(chunks, "EXIF", exif, sizeof exif);
        Loaded l = decode(riff(chunks), 4);
        CHECK(l.bytes(4) == reference(k) && l.src == 4);
    }

    // A lossy image moved into an extended container keeps its pixels.
    {
        const Case& k = kCases[0];
        const Bytes inner = webp(k);
        Bytes chunks;
        append_vp8x(chunks, 0, k.w, k.h);
        const unsigned char iccp[4] = {1, 2, 3, 4};
        append_chunk(chunks, "ICCP", iccp, sizeof iccp);
        chunks.insert(chunks.end(), inner.begin() + 12, inner.end());
        Loaded l = decode(riff(chunks), 0);
        CHECK(l.px && l.src == 3);
        CHECK(decode(riff(chunks), 4).bytes(4) == reference(k));
    }
}

// Random damage never crashes, and a failure always has a reason.
static void test_mutations() {
    std::mt19937 rng(20261208);
    std::vector<Bytes> seeds;
    for (const Case& k : kCases) seeds.push_back(webp(k));
    int reasons_ok = 0, failures = 0;
    for (int it = 0; it < 20000; ++it) {
        Bytes b = seeds[rng() % seeds.size()];
        const int edits = 1 + (int)(rng() % 6);
        for (int e = 0; e < edits; ++e) {
            const size_t pos = 12 + rng() % (b.size() - 12);
            switch (rng() % 3) {
            case 0: b[pos] ^= (unsigned char)(1u << (rng() % 8)); break;
            case 1: b[pos] = (unsigned char)rng(); break;
            default: b[pos] = (rng() & 1) ? 0 : 255; break;
            }
        }
        int w, h, c;
        webp_loader::info_from_memory(b.data(), (int)b.size(), &w, &h, &c);
        Pixels p(webp_loader::load_from_memory(b.data(), (int)b.size(), &w, &h, &c, (int)(rng() % 5)));
        if (!p) {
            ++failures;
            reasons_ok += webp_loader::failure_reason() != nullptr;
        }
    }
    CHECK(reasons_ok == failures);
}

// Several threads decode at once with identical results; failure reasons are per thread.
static void test_threads() {
    const Case& k = kCases[2];
    const Bytes file = webp(k);
    const Bytes ref = reference(k);
    int results[4] = {0, 0, 0, 0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([&, t] {
            int good = 0;
            for (int i = 0; i < 20; ++i) {
                good += decode(file, 4).bytes(4) == ref && webp_loader::failure_reason() == nullptr;
                decode(Bytes(file.begin(), file.begin() + 30), 4);
                good += webp_loader::failure_reason() != nullptr;
            }
            results[t] = good;
        });
    for (auto& t : threads) t.join();
    for (int r : results) CHECK(r == 40);
}

int main(int argc, char** argv) {
    if (!find_data_dir(argc, argv)) {
        std::printf("Cannot find the test data folder (tests\\data). Pass it as the first argument.\n");
        return 2;
    }
    test_reference_pixels();
    test_channel_conversions();
    test_flip();
    test_failures();
    test_unusual_containers();
    test_mutations();
    test_threads();

    webp_loader::set_flip_vertically_on_load(0);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
