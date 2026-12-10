// SPDX-License-Identifier: MIT
#include "webp_loader.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>
#include <utility>
#include <vector>

namespace webp_loader {
namespace {
using Word = std::uint32_t;
using Pixels = std::vector<Word>;
constexpr std::size_t limit = 256u << 20;
thread_local const char *error = nullptr;
std::atomic<bool> flip_rows{false};
struct Invalid {
    const char *reason;
};
void require(bool valid, const char *reason) {
    if (!valid)
        throw Invalid{reason};
}
int le16(const byte *p) { return p[0] | (p[1] << 8); }
int le24(const byte *p) { return le16(p) | (p[2] << 16); }
Word le32(const byte *p) { return le24(p) | (Word(p[3]) << 24); }
int clamp8(int n) { return std::clamp(n, 0, 255); }
struct Span {
    const byte *p = nullptr;
    std::size_t n = 0;
};
struct Header {
    int w = 0, h = 0, channels = 3;
    bool lossless = false;
    Span image, alpha;
};
std::size_t container_size(const byte *p) {
    require(!std::memcmp(p, "RIFF", 4) && !std::memcmp(p + 8, "WEBP", 4), "Expected RIFF/WebP");
    Word n = le32(p + 4);
    require(n >= 4 && n <= limit - 8, "Invalid or oversized RIFF container");
    return n + 8;
}
Header parse(Span input) {
    require(input.p && input.n >= 12, "Incomplete WebP header");
    auto end = container_size(input.p);
    require(end <= input.n, "Truncated WebP container");
    Header h;
    int canvas_w = 0, canvas_h = 0;
    bool alpha_flag = false;
    for (std::size_t pos = 12; pos < end;) {
        require(end - pos >= 8, "Incomplete WebP chunk header");
        auto tag = input.p + pos;
        Span chunk{tag + 8, le32(tag + 4)};
        pos += 8;
        require(chunk.n <= end - pos, "Truncated WebP chunk");
        // Tolerate a missing pad byte after an odd-sized final chunk, as libwebp does.
        pos += chunk.n + std::min<std::size_t>(chunk.n % 2, end - pos - chunk.n);
        auto is = [&](const char *name) { return std::memcmp(tag, name, 4) == 0; };
        auto p = chunk.p;
        if (is("VP8X")) {
            require(tag == input.p + 12 && chunk.n == 10, "Invalid extended WebP header");
            require(!(p[0] & 2), "Animated WebP is unsupported");
            alpha_flag = (p[0] & 16) != 0;
            canvas_w = le24(p + 4) + 1;
            canvas_h = le24(p + 7) + 1;
        } else if (is("ALPH")) {
            require(canvas_w && !h.alpha.p && !h.image.p && chunk.n, "Invalid WebP alpha chunk");
            h.alpha = chunk;
        } else if (is("ANIM") || is("ANMF")) {
            throw Invalid{"Animated WebP is unsupported"};
        } else if (is("VP8L") || is("VP8 ")) {
            require(!h.image.p, "Duplicate WebP image");
            h.image = chunk;
            h.lossless = is("VP8L");
            if (h.lossless) {
                // VP8L carries its own alpha; libwebp ignores a stray ALPH chunk.
                h.alpha = {};
                require(chunk.n >= 5 && p[0] == 47 && !(p[4] & 224), "Invalid VP8L header");
                Word bits = le32(p + 1);
                h.w = 1 + (bits & 16383);
                h.h = 1 + ((bits >> 14) & 16383);
                h.channels = ((bits >> 28) & 1) || alpha_flag ? 4 : 3;
            } else {
                require(chunk.n >= 10 && !(p[0] & 1) && (p[0] & 16) && ((p[0] >> 1) & 7) <= 3 &&
                            !std::memcmp(p + 3, "\x9d\x01\x2a", 3),
                        "Invalid VP8 key frame");
                h.w = le16(p + 6) & 16383;
                h.h = le16(p + 8) & 16383;
                h.channels = h.alpha.p ? 4 : 3;
            }
        }
    }
    require(h.w && h.h && (!canvas_w || (canvas_w == h.w && canvas_h == h.h)), "Invalid WebP dimensions");
    require(std::size_t(h.w) * h.h <= limit / 4, "WebP image exceeds pixel limit");
    return h;
}

// VP8L fields arrive least-significant bit first. Prefix codes are traversed
// in tree order, one transmitted bit at a time.
struct Bits {
    Span data;
    std::size_t offset = 0;
    int get(int count) {
        require(offset + count <= data.n * std::uint64_t(8), "Incomplete VP8L bitstream");
        unsigned value = 0;
        for (int i = 0; i < count; ++i, ++offset)
            value |= unsigned((data.p[offset / 8] >> (offset % 8)) & 1) << i;
        return int(value);
    }
};

struct Prefix {
    std::array<int, 16> counts{}, first{}, base{};
    std::vector<int> symbols;

    void build(const std::vector<int> &lengths) {
        for (int n : lengths)
            if (n)
                ++counts[n];
        int total = 0;
        for (int n = 1; n <= 15; ++n) {
            first[n] = (first[n - 1] + counts[n - 1]) * 2;
            base[n] = total;
            total += counts[n];
            require(first[n] + counts[n] <= (1 << n), "Oversubscribed VP8L prefix code");
        }
        // A lone symbol is read with zero bits whatever its stated length (as in libwebp).
        require(total == 1 || first[15] + counts[15] == 32768, "Incomplete VP8L prefix code");
        symbols.resize(total);
        auto cursor = base;
        for (int i = 0; i < int(lengths.size()); ++i)
            if (lengths[i])
                symbols[cursor[lengths[i]]++] = i;
    }
    int read(Bits &b) const {
        if (symbols.size() == 1)
            return symbols.front();
        int code = 0;
        for (int n = 1; n <= 15; ++n) {
            code = 2 * code + b.get(1);
            int index = code - first[n];
            if (index >= 0 && index < counts[n])
                return symbols[base[n] + index];
        }
        throw Invalid{"Invalid VP8L prefix"};
    }
    void unpack(Bits &b, int alphabet) {
        std::vector<int> lengths(alphabet);
        if (b.get(1)) {
            int number = 1 + b.get(1);
            int bits = b.get(1) ? 8 : 1;
            for (int i = 0; i < number; ++i) {
                int s = b.get(i ? 8 : bits);
                require(s < alphabet, "Invalid VP8L simple symbol");
                lengths[s] = 1;
            }
        } else {
            constexpr int order[]{17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
            std::vector<int> meta(19);
            int n = 4 + b.get(4);
            for (int i = 0; i < n; ++i)
                meta[order[i]] = b.get(3);
            Prefix tree;
            tree.build(meta);
            int codes = alphabet;
            if (b.get(1))
                codes = 2 + b.get(2 + 2 * b.get(3));
            require(codes <= alphabet, "Invalid VP8L code count");
            int previous = 8;
            for (int i = 0; i < alphabet && codes--;) {
                int symbol = tree.read(b), count = 1, value = symbol;
                if (symbol >= 16) {
                    count = symbol == 18 ? 11 + b.get(7) : 3 + b.get(symbol == 16 ? 2 : 3);
                    value = symbol == 16 ? previous : 0;
                }
                require(count <= alphabet - i, "VP8L code repeat exceeds alphabet");
                if (value)
                    previous = value;
                std::fill_n(lengths.begin() + i, count, value);
                i += count;
            }
        }
        build(lengths);
    }
};
int tile_count(int n, int shift) { return (n + (1 << shift) - 1) >> shift; }
int expanded(Bits &b, int prefix) {
    if (prefix < 4)
        return prefix + 1;
    int extra = (prefix >> 1) - 1;
    return 1 + ((2 + (prefix & 1)) << extra) + b.get(extra);
}
Word pack(int a, int r, int g, int b) {
    return Word(a & 255) << 24 | Word(r & 255) << 16 | Word(g & 255) << 8 | Word(b & 255);
}
int channel(Word p, int i) { return (p >> (8 * i)) & 255; }
Word plus(Word a, Word b) {
    constexpr Word mask = 0x00ff00ff;
    return (((a & mask) + (b & mask)) & mask) | (((a & ~mask) + (b & ~mask)) & ~mask);
}
Word average(Word a, Word b) { return (a & b) + (((a ^ b) & 0xfefefefe) >> 1); }
// Spatial distance codes from RFC 9649, section 3.6.2.2.
constexpr int offsets[120][2] = {
    {0, 1},  {1, 0},  {1, 1},  {-1, 1}, {0, 2},  {2, 0},  {1, 2},  {-1, 2}, {2, 1},  {-2, 1}, {2, 2}, {-2, 2},
    {0, 3},  {3, 0},  {1, 3},  {-1, 3}, {3, 1},  {-3, 1}, {2, 3},  {-2, 3}, {3, 2},  {-3, 2}, {0, 4}, {4, 0},
    {1, 4},  {-1, 4}, {4, 1},  {-4, 1}, {3, 3},  {-3, 3}, {2, 4},  {-2, 4}, {4, 2},  {-4, 2}, {0, 5}, {3, 4},
    {-3, 4}, {4, 3},  {-4, 3}, {5, 0},  {1, 5},  {-1, 5}, {5, 1},  {-5, 1}, {2, 5},  {-2, 5}, {5, 2}, {-5, 2},
    {4, 4},  {-4, 4}, {3, 5},  {-3, 5}, {5, 3},  {-5, 3}, {0, 6},  {6, 0},  {1, 6},  {-1, 6}, {6, 1}, {-6, 1},
    {2, 6},  {-2, 6}, {6, 2},  {-6, 2}, {4, 5},  {-4, 5}, {5, 4},  {-5, 4}, {3, 6},  {-3, 6}, {6, 3}, {-6, 3},
    {0, 7},  {7, 0},  {1, 7},  {-1, 7}, {5, 5},  {-5, 5}, {7, 1},  {-7, 1}, {4, 6},  {-4, 6}, {6, 4}, {-6, 4},
    {2, 7},  {-2, 7}, {7, 2},  {-7, 2}, {3, 7},  {-3, 7}, {7, 3},  {-7, 3}, {5, 6},  {-5, 6}, {6, 5}, {-6, 5},
    {8, 0},  {4, 7},  {-4, 7}, {7, 4},  {-7, 4}, {8, 1},  {8, 2},  {6, 6},  {-6, 6}, {8, 3},  {5, 7}, {-5, 7},
    {7, 5},  {-7, 5}, {8, 4},  {6, 7},  {-6, 7}, {7, 6},  {-7, 6}, {8, 5},  {7, 7},  {-7, 7}, {8, 6}, {8, 7},
};
Pixels entropy(Bits &b, int w, int h, bool use_groups) {
    int cache_bits = 0;
    if (b.get(1)) {
        cache_bits = b.get(4);
        require(cache_bits >= 1 && cache_bits <= 11, "Invalid VP8L cache size");
    }
    Pixels cache(cache_bits ? std::size_t{1} << cache_bits : 0);
    int shift = 0, columns = 0, groups = 1;
    Pixels map;
    if (use_groups && b.get(1)) {
        shift = 2 + b.get(3);
        columns = tile_count(w, shift);
        map = entropy(b, columns, tile_count(h, shift), false);
        for (auto &p : map) {
            p = (p >> 8) & 65535;
            groups = std::max(groups, int(p) + 1);
        }
    }
    using Group = std::array<Prefix, 5>;
    std::vector<Group> tables(groups);
    std::size_t table_bytes = tables.size() * sizeof(Group);
    for (auto &group : tables)
        for (int i = 0; i < 5; ++i) {
            group[i].unpack(b, i == 0 ? 280 + int(cache.size()) : i == 4 ? 40 : 256);
            table_bytes += group[i].symbols.size() * sizeof(int);
            require(table_bytes <= limit, "VP8L prefix tables exceed memory limit");
        }
    Pixels result(std::size_t(w) * h);
    std::size_t pos = 0;
    auto emit = [&](Word p) {
        result[pos++] = p;
        if (cache_bits)
            cache[(p * Word(0x1e35a7bd)) >> (32 - cache_bits)] = p;
    };
    while (pos < result.size()) {
        auto &group = tables[map.empty() ? 0 : map[((pos / w) >> shift) * columns + ((pos % w) >> shift)]];
        int s = group[0].read(b);
        if (s < 256) {
            int r = group[1].read(b);
            int blue = group[2].read(b);
            int a = group[3].read(b);
            emit(pack(a, r, s, blue));
        } else if (s < 280) {
            int count = expanded(b, s - 256);
            int d = expanded(b, group[4].read(b));
            int distance = d > 120 ? d - 120 : std::max(1, offsets[d - 1][0] + w * offsets[d - 1][1]);
            require(std::size_t(distance) <= pos && std::size_t(count) <= result.size() - pos,
                    "Invalid VP8L backward reference");
            while (count--)
                emit(result[pos - distance]);
        } else {
            emit(cache[s - 280]);
        }
    }
    return result;
}

Word predict(int mode, Word l, Word t, Word tl, Word tr) {
    switch (mode) {
    case 1:
        return l;
    case 2:
        return t;
    case 3:
        return tr;
    case 4:
        return tl;
    case 5:
        return average(average(l, tr), t);
    case 6:
        return average(l, tl);
    case 7:
        return average(l, t);
    case 8:
        return average(tl, t);
    case 9:
        return average(t, tr);
    case 10:
        return average(average(l, tl), average(t, tr));
    case 11: {
        int score = 0;
        for (int i = 0; i < 4; ++i)
            score += std::abs(channel(t, i) - channel(tl, i)) - std::abs(channel(l, i) - channel(tl, i));
        return score < 0 ? l : t;
    }
    case 12:
    case 13: {
        Word p = 0;
        for (int i = 0; i < 4; ++i) {
            int sum = channel(l, i) + channel(t, i), corner = channel(tl, i);
            int v = mode == 12 ? sum - corner : sum / 2 + (sum / 2 - corner) / 2;
            p |= Word(clamp8(v)) << (8 * i);
        }
        return p;
    }
    default: // 0, and the unassigned 14 and 15, which libwebp also maps to black
        return 0xff000000;
    }
}
int signed_byte(int x) {
    x &= 255;
    return x < 128 ? x : x - 256;
}
// Floor division by a power of two, including for negative values in C++17.
int down(int n, int bits) { return n >= 0 ? n / (1 << bits) : -1 - ((-1 - n) / (1 << bits)); }

Pixels lossless(Span data, int w, int h) {
    struct Transform {
        int kind, width, shift;
        Pixels parameters;
    };
    Bits b{data};
    std::vector<Transform> transforms;
    int seen = 0;
    while (b.get(1)) {
        Transform tr{b.get(2), w, 0, {}};
        require(!(seen & (1 << tr.kind)), "Repeated VP8L transform");
        seen |= 1 << tr.kind;
        if (tr.kind < 2) {
            tr.shift = 2 + b.get(3);
            tr.parameters = entropy(b, tile_count(w, tr.shift), tile_count(h, tr.shift), false);
        } else if (tr.kind == 3) {
            int colors = 1 + b.get(8);
            tr.parameters = entropy(b, colors, 1, false);
            for (int i = 1; i < colors; ++i)
                tr.parameters[i] = plus(tr.parameters[i], tr.parameters[i - 1]);
            tr.shift = colors <= 2 ? 3 : colors <= 4 ? 2 : colors <= 16 ? 1 : 0;
            tr.parameters.resize(std::size_t{1} << (8 >> tr.shift));
            w = tile_count(w, tr.shift);
        }
        transforms.push_back(std::move(tr));
    }
    Pixels image = entropy(b, w, h, true);
    for (auto it = transforms.rbegin(); it != transforms.rend(); ++it) {
        const auto &tr = *it;
        if (tr.kind == 3) {
            int bits = 8 >> tr.shift, mask = (1 << bits) - 1;
            Pixels unpacked(std::size_t(tr.width) * h);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < tr.width; ++x) {
                    int bundle = channel(image[y * w + (x >> tr.shift)], 1);
                    unpacked[y * tr.width + x] =
                        tr.parameters[(bundle >> ((x % (1 << tr.shift)) * bits)) & mask];
                }
            image.swap(unpacked);
            w = tr.width;
            continue;
        }
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                int i = y * w + x;
                Word p = image[i];
                int g = channel(p, 1);
                if (tr.kind == 2) {
                    image[i] = plus(p, pack(0, g, 0, g));
                    continue;
                }
                Word param = tr.parameters[(y >> tr.shift) * tile_count(w, tr.shift) + (x >> tr.shift)];
                if (tr.kind == 1) {
                    auto delta = [](int k, int c) { return down(signed_byte(k) * signed_byte(c), 5); };
                    int r = channel(p, 2) + delta(channel(param, 0), g);
                    int blue = channel(p, 0) + delta(channel(param, 1), g) + delta(channel(param, 2), r);
                    image[i] = pack(channel(p, 3), r, g, blue);
                } else {
                    Word base;
                    if (!y)
                        base = x ? image[i - 1] : 0xff000000;
                    else if (!x)
                        base = image[i - w];
                    else
                        base = predict(channel(param, 1) & 15, image[i - 1], image[i - w], image[i - w - 1],
                                       image[i - w + 1]);
                    image[i] = plus(p, base);
                }
            }
    }
    return image;
}

// Normative VP8 probability and quantizer values (RFC 6386, sections 11, 13 and 14).
constexpr byte mode_prob[] = {
    231, 120, 48,  89,  115, 113, 120, 152, 112, 152, 179, 64,  126, 170, 118, 46,  70,  95,  175, 69,  143,
    80,  85,  82,  72,  155, 103, 56,  58,  10,  171, 218, 189, 17,  13,  152, 144, 71,  10,  38,  171, 213,
    144, 34,  26,  114, 26,  17,  163, 44,  195, 21,  10,  173, 121, 24,  80,  195, 26,  62,  44,  64,  85,
    170, 46,  55,  19,  136, 160, 33,  206, 71,  63,  20,  8,   114, 114, 208, 12,  9,   226, 81,  40,  11,
    96,  182, 84,  29,  16,  36,  134, 183, 89,  137, 98,  101, 106, 165, 148, 72,  187, 100, 130, 157, 111,
    32,  75,  80,  66,  102, 167, 99,  74,  62,  40,  234, 128, 41,  53,  9,   178, 241, 141, 26,  8,   107,
    104, 79,  12,  27,  217, 255, 87,  17,  7,   74,  43,  26,  146, 73,  166, 49,  23,  157, 65,  38,  105,
    160, 51,  52,  31,  115, 128, 87,  68,  71,  44,  114, 51,  15,  186, 23,  47,  41,  14,  110, 182, 183,
    21,  17,  194, 66,  45,  25,  102, 197, 189, 23,  18,  22,  88,  88,  147, 150, 42,  46,  45,  196, 205,
    43,  97,  183, 117, 85,  38,  35,  179, 61,  39,  53,  200, 87,  26,  21,  43,  232, 171, 56,  34,  51,
    104, 114, 102, 29,  93,  77,  107, 54,  32,  26,  51,  1,   81,  43,  31,  39,  28,  85,  171, 58,  165,
    90,  98,  64,  34,  22,  116, 206, 23,  34,  43,  166, 73,  68,  25,  106, 22,  64,  171, 36,  225, 114,
    34,  19,  21,  102, 132, 188, 16,  76,  124, 62,  18,  78,  95,  85,  57,  50,  48,  51,  193, 101, 35,
    159, 215, 111, 89,  46,  111, 60,  148, 31,  172, 219, 228, 21,  18,  111, 112, 113, 77,  85,  179, 255,
    38,  120, 114, 40,  42,  1,   196, 245, 209, 10,  25,  109, 100, 80,  8,   43,  154, 1,   51,  26,  71,
    88,  43,  29,  140, 166, 213, 37,  43,  154, 61,  63,  30,  155, 67,  45,  68,  1,   209, 142, 78,  78,
    16,  255, 128, 34,  197, 171, 41,  40,  5,   102, 211, 183, 4,   1,   221, 51,  50,  17,  168, 209, 192,
    23,  25,  82,  125, 98,  42,  88,  104, 85,  117, 175, 82,  95,  84,  53,  89,  128, 100, 113, 101, 45,
    75,  79,  123, 47,  51,  128, 81,  171, 1,   57,  17,  5,   71,  102, 57,  53,  41,  49,  115, 21,  2,
    10,  102, 255, 166, 23,  6,   38,  33,  13,  121, 57,  73,  26,  1,   85,  41,  10,  67,  138, 77,  110,
    90,  47,  114, 101, 29,  16,  10,  85,  128, 101, 196, 26,  57,  18,  10,  102, 102, 213, 34,  20,  43,
    117, 20,  15,  36,  163, 128, 68,  1,   26,  138, 31,  36,  171, 27,  166, 38,  44,  229, 67,  87,  58,
    169, 82,  115, 26,  59,  179, 63,  59,  90,  180, 59,  166, 93,  73,  154, 40,  40,  21,  116, 143, 209,
    34,  39,  175, 57,  46,  22,  24,  128, 1,   54,  17,  37,  47,  15,  16,  183, 34,  223, 49,  45,  183,
    46,  17,  33,  183, 6,   98,  15,  32,  183, 65,  32,  73,  115, 28,  128, 23,  128, 205, 40,  3,   9,
    115, 51,  192, 18,  6,   223, 87,  37,  9,   115, 59,  77,  64,  21,  47,  104, 55,  44,  218, 9,   54,
    53,  130, 226, 64,  90,  70,  205, 40,  41,  23,  26,  57,  54,  57,  112, 184, 5,   41,  38,  166, 213,
    30,  34,  26,  133, 152, 116, 10,  32,  134, 75,  32,  12,  51,  192, 255, 160, 43,  51,  39,  19,  53,
    221, 26,  114, 32,  73,  255, 31,  9,   65,  234, 2,   15,  1,   118, 73,  88,  31,  35,  67,  102, 85,
    55,  186, 85,  56,  21,  23,  111, 59,  205, 45,  37,  192, 55,  38,  70,  124, 73,  102, 1,   34,  98,
    102, 61,  71,  37,  34,  53,  31,  243, 192, 69,  60,  71,  38,  73,  119, 28,  222, 37,  68,  45,  128,
    34,  1,   47,  11,  245, 171, 62,  17,  19,  70,  146, 85,  55,  62,  70,  75,  15,  9,   9,   64,  255,
    184, 119, 16,  37,  43,  37,  154, 100, 163, 85,  160, 1,   63,  9,   92,  136, 28,  64,  32,  201, 85,
    86,  6,   28,  5,   64,  255, 25,  248, 1,   56,  8,   17,  132, 137, 255, 55,  116, 128, 58,  15,  20,
    82,  135, 57,  26,  121, 40,  164, 50,  31,  137, 154, 133, 25,  35,  218, 51,  103, 44,  131, 131, 123,
    31,  6,   158, 86,  40,  64,  135, 148, 224, 45,  183, 128, 22,  26,  17,  131, 240, 154, 14,  1,   209,
    83,  12,  13,  54,  192, 255, 68,  47,  28,  45,  16,  21,  91,  64,  222, 7,   1,   197, 56,  21,  39,
    155, 60,  138, 23,  102, 213, 85,  26,  85,  85,  128, 128, 32,  146, 171, 18,  11,  7,   63,  144, 171,
    4,   4,   246, 35,  27,  10,  146, 174, 171, 12,  26,  128, 190, 80,  35,  99,  180, 80,  126, 54,  45,
    85,  126, 47,  87,  176, 51,  41,  20,  32,  101, 75,  128, 139, 118, 146, 116, 128, 85,  56,  41,  15,
    176, 236, 85,  37,  9,   62,  146, 36,  19,  30,  171, 255, 97,  27,  20,  71,  30,  17,  119, 118, 255,
    17,  18,  138, 101, 38,  60,  138, 55,  70,  43,  26,  142, 138, 45,  61,  62,  219, 1,   81,  188, 64,
    32,  41,  20,  117, 151, 142, 20,  21,  163, 112, 19,  12,  61,  195, 128, 48,  4,   24,
};
constexpr byte update_prob[] = {
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 176, 246, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 223, 241, 252, 255, 255, 255, 255, 255, 255, 255, 255, 249, 253, 253, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 244, 252, 255, 255, 255, 255, 255, 255, 255, 255, 234, 254, 254, 255, 255, 255, 255,
    255, 255, 255, 255, 253, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 246, 254, 255, 255, 255,
    255, 255, 255, 255, 255, 239, 253, 254, 255, 255, 255, 255, 255, 255, 255, 255, 254, 255, 254, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 248, 254, 255, 255, 255, 255, 255, 255, 255, 255, 251, 255, 254, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 253, 254,
    255, 255, 255, 255, 255, 255, 255, 255, 251, 254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 254, 255,
    254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 254, 253, 255, 254, 255, 255, 255, 255, 255, 255, 250,
    255, 254, 255, 254, 255, 255, 255, 255, 255, 255, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 217, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 225, 252, 241, 253, 255, 255, 254, 255, 255, 255, 255, 234, 250, 241, 250, 253, 255, 253, 254,
    255, 255, 255, 255, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 223, 254, 254, 255, 255, 255, 255,
    255, 255, 255, 255, 238, 253, 254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 248, 254, 255, 255, 255,
    255, 255, 255, 255, 255, 249, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 253, 255, 255, 255, 255, 255, 255, 255, 255, 255, 247, 254, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 253, 254,
    255, 255, 255, 255, 255, 255, 255, 255, 252, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 253,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 254, 253, 255, 255, 255, 255, 255, 255, 255, 255, 250, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 186, 251, 250, 255, 255, 255, 255, 255, 255, 255, 255, 234, 251, 244, 254, 255, 255, 255,
    255, 255, 255, 255, 251, 251, 243, 253, 254, 255, 254, 255, 255, 255, 255, 255, 253, 254, 255, 255, 255,
    255, 255, 255, 255, 255, 236, 253, 254, 255, 255, 255, 255, 255, 255, 255, 255, 251, 253, 253, 254, 254,
    255, 255, 255, 255, 255, 255, 255, 254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 254, 254, 254, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 254, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 254, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 254,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 248, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 250, 254, 252, 254, 255, 255, 255, 255, 255, 255, 255, 248, 254, 249, 253, 255,
    255, 255, 255, 255, 255, 255, 255, 253, 253, 255, 255, 255, 255, 255, 255, 255, 255, 246, 253, 253, 255,
    255, 255, 255, 255, 255, 255, 255, 252, 254, 251, 254, 254, 255, 255, 255, 255, 255, 255, 255, 254, 252,
    255, 255, 255, 255, 255, 255, 255, 255, 248, 254, 253, 255, 255, 255, 255, 255, 255, 255, 255, 253, 255,
    254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 251, 254, 255, 255, 255, 255, 255, 255, 255, 255, 245,
    251, 254, 255, 255, 255, 255, 255, 255, 255, 255, 253, 253, 254, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 251, 253, 255, 255, 255, 255, 255, 255, 255, 255, 252, 253, 254, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 252, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 249, 255, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 254, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 253, 255, 255, 255, 255, 255, 255, 255, 255, 250, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255,
};
constexpr byte initial_prob[] = {
    128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 253, 136, 254, 255, 228, 219, 128, 128, 128,
    128, 128, 189, 129, 242, 255, 227, 213, 255, 219, 128, 128, 128, 106, 126, 227, 252, 214, 209, 255, 255,
    128, 128, 128, 1,   98,  248, 255, 236, 226, 255, 255, 128, 128, 128, 181, 133, 238, 254, 221, 234, 255,
    154, 128, 128, 128, 78,  134, 202, 247, 198, 180, 255, 219, 128, 128, 128, 1,   185, 249, 255, 243, 255,
    128, 128, 128, 128, 128, 184, 150, 247, 255, 236, 224, 128, 128, 128, 128, 128, 77,  110, 216, 255, 236,
    230, 128, 128, 128, 128, 128, 1,   101, 251, 255, 241, 255, 128, 128, 128, 128, 128, 170, 139, 241, 252,
    236, 209, 255, 255, 128, 128, 128, 37,  116, 196, 243, 228, 255, 255, 255, 128, 128, 128, 1,   204, 254,
    255, 245, 255, 128, 128, 128, 128, 128, 207, 160, 250, 255, 238, 128, 128, 128, 128, 128, 128, 102, 103,
    231, 255, 211, 171, 128, 128, 128, 128, 128, 1,   152, 252, 255, 240, 255, 128, 128, 128, 128, 128, 177,
    135, 243, 255, 234, 225, 128, 128, 128, 128, 128, 80,  129, 211, 255, 194, 224, 128, 128, 128, 128, 128,
    1,   1,   255, 128, 128, 128, 128, 128, 128, 128, 128, 246, 1,   255, 128, 128, 128, 128, 128, 128, 128,
    128, 255, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 198, 35,  237, 223, 193, 187, 162, 160, 145,
    155, 62,  131, 45,  198, 221, 172, 176, 220, 157, 252, 221, 1,   68,  47,  146, 208, 149, 167, 221, 162,
    255, 223, 128, 1,   149, 241, 255, 221, 224, 255, 255, 128, 128, 128, 184, 141, 234, 253, 222, 220, 255,
    199, 128, 128, 128, 81,  99,  181, 242, 176, 190, 249, 202, 255, 255, 128, 1,   129, 232, 253, 214, 197,
    242, 196, 255, 255, 128, 99,  121, 210, 250, 201, 198, 255, 202, 128, 128, 128, 23,  91,  163, 242, 170,
    187, 247, 210, 255, 255, 128, 1,   200, 246, 255, 234, 255, 128, 128, 128, 128, 128, 109, 178, 241, 255,
    231, 245, 255, 255, 128, 128, 128, 44,  130, 201, 253, 205, 192, 255, 255, 128, 128, 128, 1,   132, 239,
    251, 219, 209, 255, 165, 128, 128, 128, 94,  136, 225, 251, 218, 190, 255, 255, 128, 128, 128, 22,  100,
    174, 245, 186, 161, 255, 199, 128, 128, 128, 1,   182, 249, 255, 232, 235, 128, 128, 128, 128, 128, 124,
    143, 241, 255, 227, 234, 128, 128, 128, 128, 128, 35,  77,  181, 251, 193, 211, 255, 205, 128, 128, 128,
    1,   157, 247, 255, 236, 231, 255, 255, 128, 128, 128, 121, 141, 235, 255, 225, 227, 255, 255, 128, 128,
    128, 45,  99,  188, 251, 195, 217, 255, 224, 128, 128, 128, 1,   1,   251, 255, 213, 255, 128, 128, 128,
    128, 128, 203, 1,   248, 255, 255, 128, 128, 128, 128, 128, 128, 137, 1,   177, 255, 224, 255, 128, 128,
    128, 128, 128, 253, 9,   248, 251, 207, 208, 255, 192, 128, 128, 128, 175, 13,  224, 243, 193, 185, 249,
    198, 255, 255, 128, 73,  17,  171, 221, 161, 179, 236, 167, 255, 234, 128, 1,   95,  247, 253, 212, 183,
    255, 255, 128, 128, 128, 239, 90,  244, 250, 211, 209, 255, 255, 128, 128, 128, 155, 77,  195, 248, 188,
    195, 255, 255, 128, 128, 128, 1,   24,  239, 251, 218, 219, 255, 205, 128, 128, 128, 201, 51,  219, 255,
    196, 186, 128, 128, 128, 128, 128, 69,  46,  190, 239, 201, 218, 255, 228, 128, 128, 128, 1,   191, 251,
    255, 255, 128, 128, 128, 128, 128, 128, 223, 165, 249, 255, 213, 255, 128, 128, 128, 128, 128, 141, 124,
    248, 255, 255, 128, 128, 128, 128, 128, 128, 1,   16,  248, 255, 255, 128, 128, 128, 128, 128, 128, 190,
    36,  230, 255, 236, 255, 128, 128, 128, 128, 128, 149, 1,   255, 128, 128, 128, 128, 128, 128, 128, 128,
    1,   226, 255, 128, 128, 128, 128, 128, 128, 128, 128, 247, 192, 255, 128, 128, 128, 128, 128, 128, 128,
    128, 240, 128, 255, 128, 128, 128, 128, 128, 128, 128, 128, 1,   134, 252, 255, 255, 128, 128, 128, 128,
    128, 128, 213, 62,  250, 255, 255, 128, 128, 128, 128, 128, 128, 55,  93,  255, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128,
    128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 202, 24,  213, 235, 186, 191,
    220, 160, 240, 175, 255, 126, 38,  182, 232, 169, 184, 228, 174, 255, 187, 128, 61,  46,  138, 219, 151,
    178, 240, 170, 255, 216, 128, 1,   112, 230, 250, 199, 191, 247, 159, 255, 255, 128, 166, 109, 228, 252,
    211, 215, 255, 174, 128, 128, 128, 39,  77,  162, 232, 172, 180, 245, 178, 255, 255, 128, 1,   52,  220,
    246, 198, 199, 249, 220, 255, 255, 128, 124, 74,  191, 243, 183, 193, 250, 221, 255, 255, 128, 24,  71,
    130, 219, 154, 170, 243, 182, 255, 255, 128, 1,   182, 225, 249, 219, 240, 255, 224, 128, 128, 128, 149,
    150, 226, 252, 216, 205, 255, 171, 128, 128, 128, 28,  108, 170, 242, 183, 194, 254, 223, 255, 255, 128,
    1,   81,  230, 252, 204, 203, 255, 192, 128, 128, 128, 123, 102, 209, 247, 188, 196, 255, 233, 128, 128,
    128, 20,  95,  153, 243, 164, 173, 255, 203, 128, 128, 128, 1,   222, 248, 255, 216, 213, 128, 128, 128,
    128, 128, 168, 175, 246, 252, 235, 205, 255, 255, 128, 128, 128, 47,  116, 215, 255, 211, 212, 255, 255,
    128, 128, 128, 1,   121, 236, 253, 212, 214, 255, 255, 128, 128, 128, 141, 84,  213, 252, 201, 202, 255,
    219, 128, 128, 128, 42,  80,  160, 240, 162, 185, 255, 205, 128, 128, 128, 1,   1,   255, 128, 128, 128,
    128, 128, 128, 128, 128, 244, 1,   255, 128, 128, 128, 128, 128, 128, 128, 128, 238, 1,   255, 128, 128,
    128, 128, 128, 128, 128, 128,
};
constexpr int dc_step[] = {
    4,   5,   6,   7,   8,   9,   10,  10,  11,  12,  13,  14,  15,  16,  17,  17,  18,  19,  20,
    20,  21,  21,  22,  22,  23,  23,  24,  25,  25,  26,  27,  28,  29,  30,  31,  32,  33,  34,
    35,  36,  37,  37,  38,  39,  40,  41,  42,  43,  44,  45,  46,  46,  47,  48,  49,  50,  51,
    52,  53,  54,  55,  56,  57,  58,  59,  60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,
    71,  72,  73,  74,  75,  76,  76,  77,  78,  79,  80,  81,  82,  83,  84,  85,  86,  87,  88,
    89,  91,  93,  95,  96,  98,  100, 101, 102, 104, 106, 108, 110, 112, 114, 116, 118, 122, 124,
    126, 128, 130, 132, 134, 136, 138, 140, 143, 145, 148, 151, 154, 157,
};
constexpr int ac_step[] = {
    4,   5,   6,   7,   8,   9,   10,  11,  12,  13,  14,  15,  16,  17,  18,  19,  20,  21,  22,
    23,  24,  25,  26,  27,  28,  29,  30,  31,  32,  33,  34,  35,  36,  37,  38,  39,  40,  41,
    42,  43,  44,  45,  46,  47,  48,  49,  50,  51,  52,  53,  54,  55,  56,  57,  58,  60,  62,
    64,  66,  68,  70,  72,  74,  76,  78,  80,  82,  84,  86,  88,  90,  92,  94,  96,  98,  100,
    102, 104, 106, 108, 110, 112, 114, 116, 119, 122, 125, 128, 131, 134, 137, 140, 143, 146, 149,
    152, 155, 158, 161, 164, 167, 170, 173, 177, 181, 185, 189, 193, 197, 201, 205, 209, 213, 217,
    221, 225, 229, 234, 239, 245, 249, 254, 259, 264, 269, 274, 279, 284,
};
static_assert(sizeof(mode_prob) == 10 * 10 * 9 && sizeof(update_prob) == 4 * 8 * 3 * 11 &&
                  sizeof(initial_prob) == sizeof(update_prob) && std::size(dc_step) == 128 &&
                  std::size(ac_step) == 128,
              "VP8 table sizes");

// VP8 binary arithmetic coding. Only the current partition may supply bytes.
struct BoolReader {
    Span data{};
    std::size_t next = 0;
    int range = 255, value = 0, left = 0, reservoir = 0;
    explicit BoolReader(Span s = {}) : data(s) {
        if (s.n)
            value = s.p[next++];
    }
    int bit(int probability = 128) {
        require(data.n && next <= data.n + 1, "Truncated VP8 partition");
        int split = 1 + ((range - 1) * probability >> 8);
        int high = value >= split;
        if (high) {
            value -= split;
            range -= split;
        } else
            range = split;
        while (range < 128) {
            if (!left) {
                require(next <= data.n, "Truncated VP8 arithmetic code");
                reservoir = next < data.n ? data.p[next] : 0;
                ++next;
                left = 8;
            }
            value = 2 * value + ((reservoir >> --left) & 1);
            range *= 2;
        }
        return high;
    }
    int literal(int n) {
        int v = 0;
        while (n--)
            v = 2 * v + bit();
        return v;
    }
    int optional_delta(int n) {
        if (!bit())
            return 0;
        int v = literal(n);
        return bit() ? -v : v;
    }
};

struct Coding {
    byte coeff[sizeof(initial_prob)]{};
    int q[4][4][2]{};
    int segment_p[3]{255, 255, 255}, levels[4]{}, ref_delta = 0, mode_delta = 0;
    int partitions = 1, skip_p = -1, sharp = 0;
    bool map = false, simple = false, filter = false;
    explicit Coding(BoolReader &b) {
        b.literal(2); // key-frame color space and clamping hint
        bool absolute = false;
        int segment_q[4]{}, segment_filter[4]{};
        if (b.bit()) {
            map = b.bit() != 0;
            if (b.bit()) {
                absolute = b.bit() != 0;
                for (auto &v : segment_q)
                    v = b.optional_delta(7);
                for (auto &v : segment_filter)
                    v = b.optional_delta(6);
            }
            if (map)
                for (auto &v : segment_p)
                    if (b.bit())
                        v = b.literal(8);
        }
        simple = b.bit() != 0;
        int level = b.literal(6);
        filter = level != 0;
        sharp = b.literal(3);
        if (b.bit() && b.bit()) {
            for (int i = 0; i < 8; ++i) {
                int v = b.optional_delta(6);
                if (i == 0)
                    ref_delta = v;
                if (i == 4)
                    mode_delta = v;
            }
        }
        partitions = 1 << b.literal(2);
        int base = b.literal(7);
        int delta[5];
        for (auto &v : delta)
            v = b.optional_delta(4);
        for (int s = 0; s < 4; ++s) {
            int quant = (absolute ? 0 : base) + segment_q[s];
            auto index = [&](int offset) { return std::clamp(quant + offset, 0, 127); };
            q[s][0][0] = q[s][3][0] = dc_step[index(delta[0])];
            q[s][0][1] = q[s][3][1] = ac_step[index(0)];
            q[s][1][0] = 2 * dc_step[index(delta[1])];
            q[s][1][1] = std::max(8, 155 * ac_step[index(delta[2])] / 100);
            q[s][2][0] = std::min(132, dc_step[index(delta[3])]);
            q[s][2][1] = ac_step[index(delta[4])];
            // Clamped once, after the mode and reference deltas are added.
            levels[s] = (absolute ? 0 : level) + segment_filter[s];
        }
        b.bit(); // refresh entropy probabilities (no subsequent frames)
        for (std::size_t i = 0; i < sizeof(coeff); ++i)
            coeff[i] = b.bit(update_prob[i]) ? byte(b.literal(8)) : initial_prob[i];
        if (b.bit())
            skip_p = b.literal(8);
    }
};

using Block = std::array<int, 16>;
int magnitude(BoolReader &b, const byte *p) {
    if (!b.bit(p[2]))
        return 1;
    if (!b.bit(p[3]))
        return b.bit(p[4]) ? 3 + b.bit(p[5]) : 2;
    constexpr int extra[6][12]{{159},
                               {165, 145},
                               {173, 148, 140},
                               {176, 155, 140, 135},
                               {180, 157, 141, 134, 130},
                               {254, 254, 243, 230, 196, 177, 153, 140, 133, 130, 129}};
    constexpr int base[]{5, 7, 11, 19, 35, 67};
    int category;
    if (!b.bit(p[6]))
        category = b.bit(p[7]);
    else {
        int side = b.bit(p[8]);
        category = 2 + 2 * side + b.bit(p[9 + side]);
    }
    int n = 0;
    for (int prob : extra[category]) {
        if (!prob)
            break;
        n = 2 * n + b.bit(prob);
    }
    return base[category] + n;
}
// Returns the position of the end-of-block token (16 if none), as libwebp does:
// neighbor contexts and inner-edge filtering depend on it, not only on the values.
int coefficients(BoolReader &b, const Coding &c, int segment, int type, int ctx, Block &block) {
    constexpr int band[]{0, 1, 2, 3, 6, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6, 7};
    constexpr int zig[]{0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15};
    auto probs = [&](int i, int context) { return c.coeff + ((type * 8 + band[i]) * 3 + context) * 11; };
    for (int i = (type == 0); i < 16; ++i) {
        auto p = probs(i, ctx);
        if (!b.bit(p[0]))
            return i;
        while (!b.bit(p[1])) { // zero token: the next one cannot end the block
            if (++i == 16)
                return 16;
            p = probs(i, 0);
        }
        int v = magnitude(b, p);
        ctx = std::min(v, 2);
        if (b.bit())
            v = -v;
        block[zig[i]] = v * c.q[segment][type][i != 0];
    }
    return 16;
}

// Separable four-point inverse transforms. Scale factors are fixed by VP8.
void inverse(Block &block, bool walsh) {
    for (int pass = 0; pass < 2; ++pass)
        for (int line = 0; line < 4; ++line) {
            int start = pass ? line * 4 : line, step = pass ? 1 : 4;
            int x[4];
            for (int i = 0; i < 4; ++i)
                x[i] = block[start + i * step];
            int a, b, c, d;
            if (walsh) {
                a = x[0] + x[3];
                b = x[1] + x[2];
                c = x[1] - x[2];
                d = x[0] - x[3];
                x[0] = a + b;
                x[1] = c + d;
                x[2] = a - b;
                x[3] = d - c;
            } else {
                auto mul = [](int v, int k) {
                    auto n = std::int64_t(v) * k;
                    return int(n >= 0 ? n / 65536 : -1 - ((-1 - n) / 65536));
                };
                a = x[0] + x[2];
                b = x[0] - x[2];
                c = mul(x[1], 35468) - x[3] - mul(x[3], 20091);
                d = x[1] + mul(x[1], 20091) + mul(x[3], 35468);
                x[0] = a + d;
                x[1] = b + c;
                x[2] = b - c;
                x[3] = a - d;
            }
            for (int i = 0; i < 4; ++i)
                block[start + i * step] = pass ? down(x[i] + (walsh ? 3 : 4), 3) : x[i];
        }
}

enum Mode { DC, TM, Vertical, Horizontal, LD, RD, VR, VL, HD, HU, Small };
int small_mode(BoolReader &b, int top, int left) {
    auto p = mode_prob + (top * 10 + left) * 9;
    if (!b.bit(p[0]))
        return DC;
    if (!b.bit(p[1]))
        return TM;
    if (!b.bit(p[2]))
        return Vertical;
    if (!b.bit(p[3]))
        return b.bit(p[4]) ? (b.bit(p[5]) ? VR : RD) : Horizontal;
    if (!b.bit(p[6]))
        return LD;
    if (!b.bit(p[7]))
        return VL;
    return b.bit(p[8]) ? HU : HD;
}

struct Plane {
    int stride;
    std::vector<byte> pixels;
    Plane(int w, int h) : stride(w), pixels(std::size_t(w) * h) {}
    byte &at(int x, int y) { return pixels[y * stride + x]; }
    int sample(int x, int y) const {
        if (y < 0)
            return 127;
        if (x < 0)
            return 129;
        return pixels[y * stride + std::min(x, stride - 1)];
    }
    void predict_large(int x, int y, int size, int mode) {
        int sum = 0, count = 0;
        if (y) {
            for (int i = 0; i < size; ++i)
                sum += at(x + i, y - 1);
            count += size;
        }
        if (x) {
            for (int i = 0; i < size; ++i)
                sum += at(x - 1, y + i);
            count += size;
        }
        int dc = count ? (sum + count / 2) / count : 128;
        int corner = sample(x - 1, y - 1);
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i) {
                int t = sample(x + i, y - 1), l = sample(x - 1, y + j);
                at(x + i, y + j) = byte(mode == DC           ? dc
                                        : mode == Vertical   ? t
                                        : mode == Horizontal ? l
                                                             : clamp8(l + t - corner));
            }
    }
    void predict_small(int x, int y, int mode) {
        // The rightmost subblocks reuse the four top-right samples from
        // above the macroblock, even on its second through fourth rows.
        int edge[13];
        for (int i = 0; i < 4; ++i)
            edge[3 - i] = sample(x - 1, y + i);
        edge[4] = sample(x - 1, y - 1);
        for (int i = 0; i < 8; ++i)
            edge[5 + i] = sample(x + i, (x % 16 == 12 && i >= 4 ? y - y % 16 : y) - 1);
        auto e = [&](int i) { return edge[std::clamp(i + 4, 0, 12)]; };
        auto two = [&](int i, int dir) { return (e(i) + e(i + dir) + 1) / 2; };
        auto three = [&](int i, int dir) { return (e(i - dir) + 2 * e(i) + e(i + dir) + 2) / 4; };
        int dc = (e(-4) + e(-3) + e(-2) + e(-1) + e(1) + e(2) + e(3) + e(4) + 4) / 8;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) {
                int v = 0;
                switch (mode) {
                case DC:
                    v = dc;
                    break;
                case TM:
                    v = clamp8(e(1 + i) + e(-1 - j) - e(0));
                    break;
                case Vertical:
                    v = three(1 + i, 1);
                    break;
                case Horizontal:
                    v = three(-1 - j, 1);
                    break;
                case LD:
                    v = three(2 + i + j, 1);
                    break;
                case RD:
                    v = three(i - j, 1);
                    break;
                case VR:
                case HD: {
                    int dir = mode == VR ? 1 : -1;
                    int k = mode == VR ? 2 * i - j : 2 * j - i;
                    v = k < 0   ? three((k + 1) * dir, 1)
                        : k % 2 ? three(((k + 1) / 2) * dir, 1)
                                : two((k / 2) * dir, dir);
                    break;
                }
                case VL: {
                    int k = i + j / 2 + 1;
                    v = i == 3 && j >= 2 ? three(3 + j + 1, 1) : j % 2 ? three(k + 1, 1) : two(k, 1);
                    break;
                }
                case HU: {
                    int k = -1 - j - i / 2;
                    v = i % 2 ? three(std::max(-5, k - 1), 1) : two(k, -1);
                    break;
                }
                }
                at(x + i, y + j) = byte(v);
            }
    }
    void add(int x, int y, Block &values) {
        inverse(values, false);
        for (int i = 0; i < 16; ++i) {
            byte &p = at(x + i % 4, y + i / 4);
            p = byte(clamp8(p + values[i]));
        }
    }
};
struct Filter {
    int level = 0;
    bool internal = false;
};
void filter_edge(Plane &plane, int x, int y, int size, bool vertical, bool outer, bool simple, int level,
                 int sharp) {
    int interior = level;
    if (sharp)
        interior = std::min(interior >> (sharp > 4 ? 2 : 1), 9 - sharp);
    interior = std::max(1, interior);
    int threshold = 2 * (level + (outer ? 2 : 0)) + interior;
    int hev = (level >= 15) + (level >= 40);
    int step = vertical ? 1 : plane.stride;
    auto clip = [](int v) { return std::clamp(v, -128, 127); };
    for (int k = 0; k < size; ++k) {
        byte *q = &plane.at(x + (vertical ? 0 : k), y + (vertical ? k : 0));
        auto v = [&](int i) { return int(q[i * step]); };
        auto add = [&](int i, int n) { q[i * step] = byte(clamp8(v(i) + n)); };
        if (2 * std::abs(v(-1) - v(0)) + std::abs(v(-2) - v(1)) / 2 > threshold)
            continue;
        if (!simple) {
            int largest = 0;
            for (int i = 1; i <= 3; ++i) {
                largest = std::max(largest, std::abs(v(i) - v(i - 1)));
                largest = std::max(largest, std::abs(v(-i) - v(-i - 1)));
            }
            if (largest > interior)
                continue;
        }
        bool high = simple || std::max(std::abs(v(-2) - v(-1)), std::abs(v(1) - v(0))) > hev;
        int force = clip(3 * (v(0) - v(-1)) + ((high || outer) ? clip(v(-2) - v(1)) : 0));
        if (outer && !high) {
            for (int i = 0; i < 3; ++i) {
                int change = down((27 - 9 * i) * force + 63, 7);
                add(-1 - i, change);
                add(i, -change);
            }
        } else {
            int change = down(clip(force + 4), 3);
            add(-1, down(clip(force + 3), 3));
            add(0, -change);
            if (!high) {
                int half = down(change + 1, 1);
                add(-2, half);
                add(1, -half);
            }
        }
    }
}

struct Neighbors {
    int modes[4]{}, nonzero[9]{};
};
struct Frame {
    int cols, rows;
    Plane y, u, v;
    std::vector<Filter> filters;
    Frame(int w, int h)
        : cols((w + 15) / 16), rows((h + 15) / 16), y(cols * 16, rows * 16), u(cols * 8, rows * 8),
          v(cols * 8, rows * 8), filters(cols * rows) {}

    void macroblock(int mx, int my, BoolReader &control, BoolReader &tokens, const Coding &c, Neighbors &top,
                    Neighbors &left) {
        int segment = 0;
        if (c.map) {
            int side = control.bit(c.segment_p[0]);
            segment = 2 * side + control.bit(c.segment_p[1 + side]);
        }
        bool skip = c.skip_p >= 0 && control.bit(c.skip_p);
        int mode = Small;
        if (control.bit(145)) {
            if (control.bit(156))
                mode = control.bit(128) ? TM : Horizontal;
            else
                mode = control.bit(163) ? Vertical : DC;
        }
        int modes[16];
        for (int i = 0; i < 16; ++i) {
            int &a = top.modes[i % 4];
            int &l = left.modes[i / 4];
            modes[i] = mode == Small ? small_mode(control, a, l) : mode;
            a = l = modes[i];
        }
        int uv_mode = DC;
        if (control.bit(142))
            uv_mode = !control.bit(114) ? Vertical : control.bit(183) ? TM : Horizontal;
        bool any = false;
        auto read = [&](int type, int col, int row, Block &block) {
            int &a = top.nonzero[col];
            int &l = left.nonzero[row];
            int first = type == 0;
            bool nz = !skip && coefficients(tokens, c, segment, type, a + l, block) > first;
            a = l = nz;
            // Y2 counts only through the DC values it gives the luma blocks.
            if (type != 1)
                any |= nz || block[0] != 0;
        };
        Block dc{};
        if (mode != Small) {
            read(1, 8, 8, dc);
            inverse(dc, true);
            y.predict_large(mx * 16, my * 16, 16, mode);
        }
        for (int i = 0; i < 16; ++i) {
            int x = mx * 16 + i % 4 * 4, row = my * 16 + i / 4 * 4;
            Block block{};
            block[0] = dc[i];
            read(mode == Small ? 3 : 0, i % 4, i / 4, block);
            if (mode == Small)
                y.predict_small(x, row, modes[i]);
            y.add(x, row, block);
        }
        for (int chroma = 0; chroma < 2; ++chroma) {
            Plane &plane = chroma ? v : u;
            plane.predict_large(mx * 8, my * 8, 8, uv_mode);
            for (int i = 0; i < 4; ++i) {
                Block block{};
                int offset = 4 + chroma * 2;
                read(2, offset + i % 2, offset + i / 2, block);
                plane.add(mx * 8 + i % 2 * 4, my * 8 + i / 2 * 4, block);
            }
        }
        auto &f = filters[my * cols + mx];
        f.level = std::clamp(c.levels[segment] + c.ref_delta + (mode == Small ? c.mode_delta : 0), 0, 63);
        f.internal = any || mode == Small;
    }
    void finish(const Coding &c) {
        if (!c.filter)
            return;
        for (int my = 0; my < rows; ++my)
            for (int mx = 0; mx < cols; ++mx) {
                auto f = filters[my * cols + mx];
                if (!f.level)
                    continue;
                for (Plane *plane : {&y, &u, &v}) {
                    if (c.simple && plane != &y)
                        break;
                    int size = plane == &y ? 16 : 8;
                    for (bool vertical : {true, false})
                        for (int k = 0; k < size; k += 4) {
                            if (k ? !f.internal : !(vertical ? mx : my))
                                continue;
                            filter_edge(*plane, mx * size + (vertical ? k : 0),
                                        my * size + (vertical ? 0 : k), size, vertical, k == 0, c.simple,
                                        f.level, c.sharp);
                        }
                }
            }
    }
};

Pixels lossy(const Header &h) {
    Span data = h.image;
    std::size_t length = le24(data.p) >> 5;
    require(length <= data.n - 10, "Invalid VP8 control partition");
    BoolReader control({data.p + 10, length});
    Coding coding(control);
    std::size_t pos = 10 + length + 3 * (coding.partitions - 1);
    require(pos <= data.n, "Incomplete VP8 partition directory");
    std::vector<BoolReader> residual;
    for (int i = 0; i < coding.partitions; ++i) {
        auto n = i + 1 == coding.partitions ? data.n - pos : std::size_t(le24(data.p + 10 + length + 3 * i));
        require(n <= data.n - pos, "Invalid VP8 residual partition");
        residual.emplace_back(Span{data.p + pos, n});
        pos += n;
    }
    Frame frame(h.w, h.h);
    std::vector<Neighbors> above(frame.cols);
    for (int y = 0; y < frame.rows; ++y) {
        Neighbors left;
        for (int x = 0; x < frame.cols; ++x)
            frame.macroblock(x, y, control, residual[y % coding.partitions], coding, above[x], left);
    }
    frame.finish(coding);
    Pixels image(std::size_t(h.w) * h.h);
    // Chroma samples are centered on 2x2 luma squares. Replicate actual
    // image edges before bilinear interpolation (ignore macroblock padding).
    for (int y = 0; y < h.h; ++y)
        for (int x = 0; x < h.w; ++x) {
            int cx = x / 2, cy = y / 2;
            int nx = std::clamp(cx + (x % 2 ? 1 : -1), 0, (h.w - 1) / 2);
            int ny = std::clamp(cy + (y % 2 ? 1 : -1), 0, (h.h - 1) / 2);
            auto chroma = [&](Plane &p) {
                return (9 * p.at(cx, cy) + 3 * (p.at(nx, cy) + p.at(cx, ny)) + p.at(nx, ny) + 8) / 16;
            };
            int yy = frame.y.at(x, y), u = chroma(frame.u), v = chroma(frame.v);
            // Limited-range BT.601, with fixed-point component products.
            int l = (yy * 19077) >> 8;
            int r = down(l + ((v * 26149) >> 8) - 14234, 6);
            int g = down(l - ((u * 6419) >> 8) - ((v * 13320) >> 8) + 8708, 6);
            int b = down(l + ((u * 33050) >> 8) - 17685, 6);
            image[y * h.w + x] = pack(255, clamp8(r), clamp8(g), clamp8(b));
        }
    return image;
}

void apply_alpha(const Header &h, Pixels &pixels) {
    int flags = h.alpha.p[0], method = flags & 3, filter = (flags >> 2) & 3;
    require(method <= 1 && (flags >> 4) <= 1, "Invalid WebP alpha encoding");
    Span payload{h.alpha.p + 1, h.alpha.n - 1};
    Pixels expanded_alpha;
    if (method)
        expanded_alpha = lossless(payload, h.w, h.h);
    else
        require(payload.n >= pixels.size(), "Incomplete raw WebP alpha");
    for (int y = 0; y < h.h; ++y)
        for (int x = 0; x < h.w; ++x) {
            int i = y * h.w + x;
            int a = method ? channel(expanded_alpha[i], 1) : payload.p[i];
            if (filter && (x || y)) {
                int l = x ? channel(pixels[i - 1], 3) : 0;
                int t = y ? channel(pixels[i - h.w], 3) : 0;
                int prediction;
                if (!x)
                    prediction = t;
                else if (!y)
                    prediction = l;
                else if (filter == 3)
                    prediction = clamp8(l + t - channel(pixels[i - h.w - 1], 3));
                else
                    prediction = filter == 1 ? l : t;
                a += prediction;
            }
            pixels[i] = (pixels[i] & 0xffffff) | Word(a & 255) << 24;
        }
}
struct Outputs {
    int *width, *height, *channels;
    void set(const Header &h) const {
        if (width)
            *width = h.w;
        if (height)
            *height = h.h;
        if (channels)
            *channels = h.channels;
    }
};
byte *decode(Span input, int desired, Outputs out) {
    require(desired >= 0 && desired <= 4, "Invalid requested channel count");
    bool flip = flip_rows.load(std::memory_order_relaxed);
    Header h = parse(input);
    Pixels pixels = h.lossless ? lossless({h.image.p + 5, h.image.n - 5}, h.w, h.h) : lossy(h);
    if (h.alpha.p)
        apply_alpha(h, pixels);
    // A VP8L writer can leave the advisory alpha bit clear even when some
    // reconstructed samples are transparent. Preserve them with keep_channels.
    if (h.lossless && h.channels == 3 &&
        std::any_of(pixels.begin(), pixels.end(), [](Word p) { return (p >> 24) != 255; }))
        h.channels = 4;
    int count = desired ? desired : h.channels;
    auto result = static_cast<byte *>(std::malloc(pixels.size() * count));
    require(result != nullptr, "Insufficient memory for WebP pixels");
    for (int y = 0; y < h.h; ++y) {
        auto row = result + std::size_t(flip ? h.h - 1 - y : y) * h.w * count;
        for (int x = 0; x < h.w; ++x) {
            Word p = pixels[y * h.w + x];
            int r = channel(p, 2), g = channel(p, 1), b = channel(p, 0);
            if (count <= 2)
                row[0] = byte((77 * r + 150 * g + 29 * b) >> 8);
            else {
                row[0] = byte(r);
                row[1] = byte(g);
                row[2] = byte(b);
            }
            if (count % 2 == 0)
                row[count - 1] = byte(channel(p, 3));
            row += count;
        }
    }
    out.set(h);
    return result;
}
template <class Work> auto guarded(Work work) noexcept -> decltype(work()) {
    error = nullptr;
    try {
        return work();
    } catch (const Invalid &e) {
        error = e.reason;
    } catch (const std::bad_alloc &) {
        error = "Insufficient memory for WebP";
    } catch (...) {
        error = "WebP input or allocation failed";
    }
    return {};
}
template <class Read> std::vector<byte> container(Read read) {
    std::vector<byte> bytes(12);
    require(read(bytes.data(), 12) == 12, "Incomplete WebP header");
    auto size = container_size(bytes.data());
    while (bytes.size() < size) {
        auto offset = bytes.size(), n = std::min<std::size_t>(size - offset, 65536);
        bytes.resize(offset + n);
        require(read(bytes.data() + offset, n) == n, "Truncated WebP container");
    }
    return bytes;
}
std::vector<byte> file_bytes(std::FILE *f) {
    require(f != nullptr, "Null WebP stream");
    return container([&](byte *p, std::size_t n) { return std::fread(p, 1, n, f); });
}
std::vector<byte> path_bytes(const std::filesystem::path &path) {
    std::ifstream stream(path, std::ios::binary);
    require(stream.is_open(), "Cannot open WebP file");
    return container([&](byte *p, std::size_t n) {
        stream.read(reinterpret_cast<char *>(p), std::streamsize(n));
        return std::size_t(stream.gcount());
    });
}
Span span(const std::vector<byte> &bytes) { return {bytes.data(), bytes.size()}; }
} // namespace

byte *load_from_memory(const byte *data, int length, int *w, int *h, int *c, int desired) noexcept {
    return guarded([&] { return decode({data, std::size_t(std::max(0, length))}, desired, {w, h, c}); });
}
byte *load_from_file(std::FILE *f, int *w, int *h, int *c, int desired) noexcept {
    return guarded([&] { return decode(span(file_bytes(f)), desired, {w, h, c}); });
}
byte *load(const std::filesystem::path &path, int *w, int *h, int *c, int desired) noexcept {
    return guarded([&] { return decode(span(path_bytes(path)), desired, {w, h, c}); });
}
byte *load(const char *path, int *w, int *h, int *c, int desired) noexcept {
    return guarded([&] {
        require(path != nullptr, "Null WebP filename");
        return decode(span(path_bytes(path)), desired, {w, h, c});
    });
}
bool info_from_memory(const byte *data, int length, int *w, int *h, int *c) noexcept {
    return guarded([&] {
        Outputs{w, h, c}.set(parse({data, std::size_t(std::max(0, length))}));
        return true;
    });
}
bool info_from_file(std::FILE *f, int *w, int *h, int *c) noexcept {
    return guarded([&] {
        std::fpos_t pos;
        require(f && std::fgetpos(f, &pos) == 0, "WebP info requires a seekable file");
        Header header;
        try {
            header = parse(span(file_bytes(f)));
        } catch (...) {
            require(std::fsetpos(f, &pos) == 0, "Cannot restore WebP stream position");
            throw;
        }
        require(std::fsetpos(f, &pos) == 0, "Cannot restore WebP stream position");
        Outputs{w, h, c}.set(header);
        return true;
    });
}
bool info(const std::filesystem::path &path, int *w, int *h, int *c) noexcept {
    return guarded([&] {
        Outputs{w, h, c}.set(parse(span(path_bytes(path))));
        return true;
    });
}
bool info(const char *path, int *w, int *h, int *c) noexcept {
    return guarded([&] {
        require(path != nullptr, "Null WebP filename");
        Outputs{w, h, c}.set(parse(span(path_bytes(path))));
        return true;
    });
}
void image_free(void *pixels) noexcept { std::free(pixels); }
const char *failure_reason() noexcept { return error; }
void set_flip_vertically_on_load(int flip) noexcept { flip_rows.store(flip != 0, std::memory_order_relaxed); }
} // namespace webp_loader
