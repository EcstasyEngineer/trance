#include "render/png.h"

#include <emmintrin.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace render {

namespace {

using std::uint32_t;
using std::uint64_t;
using std::uint8_t;

// Bytes in a block; each has codes of its own.
constexpr std::size_t BLOCK = 65536;
constexpr std::size_t CODES = 286;
constexpr uint8_t LENGTH_ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
// The shortest run of each code from 257 on, and how many bits tell the rest.
struct Run {
    uint32_t from, bits;
};
constexpr std::array<Run, 29> RUNS = [] {
    std::array<Run, 29> r{};
    uint32_t from = 3;
    for (uint32_t i = 0; i < 28; ++i) {
        const uint32_t bits = i < 8 ? 0 : i / 4 - 1;
        r[i] = {from, bits};
        from += 1u << bits;
    }
    r[28] = {258, 0};
    return r;
}();
constexpr std::array<uint8_t, 259> RUN_OF = [] {
    std::array<uint8_t, 259> of{};
    for (uint32_t n = 3; n < 259; ++n)
        for (uint8_t s = 0; s < 29; ++s)
            if (RUNS[s].from <= n) of[n] = s;
    return of;
}();

uint32_t reversed(uint32_t v, uint32_t bits) {
    uint32_t r = 0;
    for (; bits; --bits, v >>= 1) r = r << 1 | (v & 1);
    return r;
}

struct Bits {
    std::string& out;
    uint64_t held = 0;
    uint32_t count = 0;
    void put(uint32_t v, uint32_t n) {
        held |= uint64_t{v} << count;
        for (count += n; count >= 8; count -= 8, held >>= 8) out += static_cast<char>(held);
    }
};

// Calls `use` with the code and the rest of its run for everything in a block. Only repeats of the last byte are shortened: once the rows are
// filtered, that is nearly all that a search for more would find in a drawn picture.
template <class F>
void each(const uint8_t* d, std::size_t from, std::size_t to, F&& use) {
    for (std::size_t i = from; i < to;) {
        const uint8_t v = d[i];
        uint32_t n = 0;
        if (i && d[i - 1] == v)
            while (n < 258 && i + n < to && d[i + n] == v) ++n;
        if (n < 3) {
            use(v, 0u);
            ++i;
        } else {
            const uint32_t s = RUN_OF[n];
            use(257 + s, n - RUNS[s].from);
            i += n;
        }
    }
}

// Huffman's lengths, of at most 15 bits.
std::array<uint8_t, CODES> code_lengths(std::array<uint32_t, CODES> counts) {
    for (;;) {
        std::array<uint32_t, CODES * 2> weight{}, parent{}, depth{};
        std::copy(counts.begin(), counts.end(), weight.begin());
        std::size_t nodes = CODES;
        for (;;) {
            // The two lightest that are left; of a few hundred, plain looking is quick enough.
            std::size_t a = weight.size(), b = weight.size();
            for (std::size_t i = 0; i < nodes; ++i) {
                if (!weight[i]) continue;
                if (a == weight.size() || weight[i] < weight[a]) {
                    b = a;
                    a = i;
                } else if (b == weight.size() || weight[i] < weight[b]) {
                    b = i;
                }
            }
            if (b == weight.size()) break;
            weight[nodes] = weight[a] + weight[b];
            parent[a] = parent[b] = static_cast<uint32_t>(nodes++);
            weight[a] = weight[b] = 0;
        }
        uint32_t most = 0;
        for (std::size_t i = nodes; i--;) {
            if (parent[i]) depth[i] = depth[parent[i]] + 1;
            most = std::max(most, depth[i]);
        }
        if (most <= 15) {
            std::array<uint8_t, CODES> out;
            for (std::size_t i = 0; i < CODES; ++i) out[i] = static_cast<uint8_t>(counts[i] && !depth[i] ? 1 : depth[i]);
            return out;
        }
        // Too lopsided: make the counts more alike and try again.
        for (uint32_t& c : counts)
            if (c) c = c / 2 + 1;
    }
}

void deflate(const std::vector<uint8_t>& data, std::string& out) {
    out += "\x78\x01";
    Bits b{out};
    const uint8_t* const d = data.data();
    for (std::size_t from = 0; from < data.size();) {
        const std::size_t to = std::min(from + BLOCK, data.size());
        std::array<uint32_t, CODES> counts{};
        counts[256] = 1;
        each(d, from, to, [&](uint32_t code, uint32_t) { ++counts[code]; });
        const auto lengths = code_lengths(counts);
        b.put(to == data.size() ? 5 : 4, 3);
        // All codes, one distance; how long they are is sent plainly, 4 bits each.
        b.put(29, 5);
        b.put(0, 5);
        b.put(15, 4);
        for (const uint8_t s : LENGTH_ORDER) b.put(s < 16 ? 4 : 0, 3);
        for (std::size_t i = 0; i <= CODES; ++i) b.put(reversed(i < CODES ? lengths[i] : 1, 4), 4);
        std::array<uint32_t, CODES> codes{};
        uint32_t next = 0;
        for (uint32_t n = 1; n < 16; ++n, next <<= 1)
            for (std::size_t i = 0; i < CODES; ++i)
                if (lengths[i] == n) codes[i] = reversed(next++, n);
        each(d, from, to, [&](uint32_t code, uint32_t rest) {
            b.put(codes[code], lengths[code]);
            // What is left of the run, and then the only distance, a single 0.
            if (code > 256) b.put(rest, RUNS[code - 257].bits + 1);
        });
        b.put(codes[256], lengths[256]);
        from = to;
    }
    b.put(0, 7);
    uint32_t one = 1, two = 0;
    for (std::size_t i = 0; i < data.size();) {
        // As many as cannot run over.
        for (const std::size_t to = std::min(i + 5552, data.size()); i < to; ++i) two += one += d[i];
        one %= 65521;
        two %= 65521;
    }
    for (const uint32_t v : {two >> 8, two, one >> 8, one}) out += static_cast<char>(v);
}

// Writes `row` less `near`, and gives how much is left of it.
uint32_t filter(const uint8_t* row, const uint8_t* near_by, uint8_t* out, std::size_t n) {
    const __m128i zero = _mm_setzero_si128();
    __m128i sum = zero;
    for (std::size_t i = 0; i < n; i += 16) {
        const __m128i v = _mm_sub_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(row + i)), _mm_loadu_si128(reinterpret_cast<const __m128i*>(near_by + i)));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + i), v);
        sum = _mm_add_epi64(sum, _mm_sad_epu8(_mm_min_epu8(v, _mm_sub_epi8(zero, v)), zero));
    }
    return static_cast<uint32_t>(_mm_cvtsi128_si32(sum) + _mm_cvtsi128_si32(_mm_srli_si128(sum, 8)));
}

// Rows of RGB less the pixel before or the one above, whichever leaves less.
std::vector<uint8_t> filtered(std::size_t w, std::size_t h, const uint8_t* rgba, bool upside_down) {
    const std::size_t n = w * 3;
    // Room to work on 16 bytes at a time past the end.
    std::vector<uint8_t> out((n + 1) * h + 32), row(n + 40), above(n + 40);
    for (std::size_t y = 0; y < h; ++y) {
        const uint8_t* const from = rgba + (upside_down ? h - 1 - y : y) * w * 4;
        // A row begins at 3, after a black pixel.
        for (std::size_t x = 0; x < w; ++x) std::memcpy(&row[3 + x * 3], from + x * 4, 3);
        uint8_t* const to = &out[y * (n + 1)];
        const uint32_t left = filter(&row[3], &row[0], to + 1, n);
        if (y && filter(&row[3], &above[3], to + 1, n) < left) {
            to[0] = 2;
        } else {
            if (y) filter(&row[3], &row[0], to + 1, n);
            to[0] = 1;
        }
        row.swap(above);
    }
    out.resize((n + 1) * h);
    return out;
}

void number(std::string& out, uint32_t v) {
    for (int i = 24; i >= 0; i -= 8) out += static_cast<char>(v >> i);
}

// Puts size and sum around what `fill` adds.
template <class F>
void chunk(std::string& out, const char* kind, F&& fill) {
    static constexpr std::array<uint32_t, 256> sums = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int k = 0; k < 8; ++k) v = v & 1 ? v >> 1 ^ 0xEDB88320 : v >> 1;
            t[i] = v;
        }
        return t;
    }();
    const std::size_t at = out.size();
    number(out, 0);
    out += kind;
    fill();
    const uint32_t size = static_cast<uint32_t>(out.size() - at - 8);
    for (int i = 0; i < 4; ++i) out[at + static_cast<std::size_t>(i)] = static_cast<char>(size >> (24 - 8 * i));
    uint32_t crc = ~0u;
    for (std::size_t i = at + 4; i < out.size(); ++i) crc = sums[(crc ^ static_cast<uint8_t>(out[i])) & 255] ^ crc >> 8;
    number(out, ~crc);
}

}  // namespace

std::string png(uint32_t width, uint32_t height, const uint8_t* rgba, bool upside_down) {
    std::string out = "\x89PNG\r\n\x1a\n";
    out.reserve(std::size_t{width} * height + 1024);
    chunk(out, "IHDR", [&] {
        number(out, width);
        number(out, height);
        out.append("\x08\x02\0\0\0", 5);
    });
    chunk(out, "IDAT", [&] { deflate(filtered(width, height, rgba, upside_down), out); });
    chunk(out, "IEND", [] {});
    return out;
}

}  // namespace render
