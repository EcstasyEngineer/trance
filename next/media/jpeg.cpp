#include <cmath>

#include "media/parts.h"

namespace media {

namespace {

// A progressive scan can go over a large picture in a few hundred bytes, so a small file could keep a decoder busy for hours.
// Encoders go over each block about ten times. Scans past this many times, or this many blocks if that is more, are left out.
constexpr size_t MOST_PASSES = 20;
constexpr size_t MOST_WALKED = 67'108'864;

// Coefficient order to raster order; the spare entries catch runs off the end of damaged blocks.
constexpr uint8_t ZIGZAG[80] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
    63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63,
};

// One colour component.
struct Plane {
    uint8_t id = 0;
    // Blocks across and down in one group of blocks (an MCU).
    size_t h = 1, v = 1;
    size_t quant = 0;
    // Pixels across a decoded block.
    size_t edge = 8;
    // Blocks held, a whole number of groups.
    size_t across = 0, down = 0;
    size_t dc_table = 0, ac_table = 4;
    int dc = 0;
    Buffer pixels;
    // Progressive only: every coefficient, until the last scan is in.
    std::vector<int16_t> coefs;
};

struct Code {
    // `length << 8 | symbol` by the next 10 bits; 0 for longer codes.
    uint16_t fast[1024];
    // By the next 10 bits, where they hold a code for coefficients and its number whole: `number << 8 | zeros before it << 4 |
    // bits`; else 0.
    int16_t whole[1024];
    // By length: the first code past the last of that length, left-aligned to 16 bits.
    uint32_t past[17];
    // What to add to a code of that length for its place in `symbols`.
    int offset[17];
    uint8_t symbols[256];
};

size_t up(size_t n, size_t by) { return (n + by - 1) / by; }

// Where a scan's bits are: `held` has `count` of them from the top down.
struct Reader {
    size_t at = 0;
    uint64_t held = 0;
    uint32_t count = 0, pad = 0;

    // Makes at least 57 bits available: zeros, counted in `pad`, once the data reaches a marker or its end.
    __forceinline void fill(Bytes d) {
        if (count > 56) return;
        if (at + 8 <= d.size()) {
            const uint64_t v = _byteswap_uint64(load_raw<uint64_t>(d.data() + at));
            // No byte is 0xff, so none is stuffing or a marker.
            if (((~v - 0x0101'0101'0101'0101) & v & 0x8080'8080'8080'8080) == 0) {
                held |= v >> count;
                const uint32_t n = (64 - count) >> 3;
                at += n;
                count += n * 8;
                return;
            }
        }
        *this = slow_fill(d, *this);
    }
    __forceinline int take(uint32_t n) {
        const auto v = static_cast<int>(held >> 1 >> (63 - n));
        held <<= n;
        count -= n;
        return v;
    }
    // A number stored in `n` bits, negative if the first is 0.
    __forceinline int number(uint32_t n) {
        const int v = take(n);
        return n > 0 && v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
    }
    __forceinline uint32_t symbol(const Code& t) {
        uint32_t e = t.fast[held >> 54];
        if (e == 0) {
            e = slow_symbol(t, static_cast<uint32_t>(held >> 48));
            // No such code: use the bits up so that the scan ends.
            if (e == 0) pad += 64;
        }
        held <<= e >> 8;
        count -= e >> 8;
        return e & 255;
    }
    // More bits were used than there were.
    bool starved() const { return pad > count; }

private:
    static __declspec(noinline) Reader slow_fill(Bytes d, Reader b) {
        while (b.count <= 56) {
            uint64_t v = 0;
            if (b.at < d.size() && d[b.at] != 0xff) {
                v = d[b.at++];
            } else if (b.at + 1 < d.size() && d[b.at + 1] == 0) {
                v = 0xff;
                b.at += 2;
            } else {
                b.pad += 8;
            }
            // Clear what an earlier wide load left below `count`.
            b.held = (b.held >> 1 >> (63 - b.count) << 1 << (63 - b.count)) | v << (56 - b.count);
            b.count += 8;
        }
        return b;
    }
    static __declspec(noinline) uint32_t slow_symbol(const Code& t, uint32_t next) {
        for (uint32_t n = 1; n < 17; ++n) {
            if (next < t.past[n]) return n << 8 | t.symbols[(static_cast<int>(next >> (16 - n)) + t.offset[n]) & 255];
        }
        return 0;
    }
};

// From blocks of coefficients to pixels. `quant` is in raster order.

using Rows8 = __m128i[8];

__forceinline void turn(Rows8& v) {
    for (int round = 0; round < 3; ++round) {
        const __m128i a = _mm_unpacklo_epi16(v[0], v[4]), b = _mm_unpackhi_epi16(v[0], v[4]);
        const __m128i c = _mm_unpacklo_epi16(v[1], v[5]), d = _mm_unpackhi_epi16(v[1], v[5]);
        const __m128i e = _mm_unpacklo_epi16(v[2], v[6]), f = _mm_unpackhi_epi16(v[2], v[6]);
        const __m128i g = _mm_unpacklo_epi16(v[3], v[7]), h = _mm_unpackhi_epi16(v[3], v[7]);
        v[0] = a, v[1] = b, v[2] = c, v[3] = d, v[4] = e, v[5] = f, v[6] = g, v[7] = h;
    }
}

__forceinline __m128i two(int a, int b) { return _mm_set1_epi32((b << 16) | (a & 0xffff)); }

// a * x + b * y in 32 bits, the low four and the high four.
struct Wide {
    __m128i low, high;
    __forceinline Wide(__m128i l, __m128i h) : low(l), high(h) {}
    __forceinline Wide(__m128i x, int a, __m128i y, int b)
        : low(_mm_madd_epi16(_mm_unpacklo_epi16(x, y), two(a, b))), high(_mm_madd_epi16(_mm_unpackhi_epi16(x, y), two(a, b))) {}
    __forceinline Wide operator+(const Wide& o) const { return {_mm_add_epi32(low, o.low), _mm_add_epi32(high, o.high)}; }
    __forceinline Wide operator-(const Wide& o) const { return {_mm_sub_epi32(low, o.low), _mm_sub_epi32(high, o.high)}; }
    template <int SHIFT>
    __forceinline __m128i down() const {
        const __m128i half = _mm_set1_epi32(1 << (SHIFT - 1));
        return _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(low, half), SHIFT), _mm_srai_epi32(_mm_add_epi32(high, half), SHIFT));
    }
};

// The IJG "slow" integer transform, eight columns at once, so that pictures match other viewers exactly.
template <int SHIFT>
__forceinline void butterfly(Rows8& v) {
    const Wide e0(v[0], 8192, v[4], 8192), e1(v[0], 8192, v[4], -8192);
    const Wide e2(v[2], 4433, v[6], -10704), e3(v[2], 10703, v[6], 4433);
    const Wide o0 = Wide(v[7], -11363, v[1], 2260) + Wide(v[3], -6436, v[5], 9633);
    const Wide o1 = Wide(v[7], 9633, v[1], 6437) + Wide(v[3], -11362, v[5], 2261);
    const Wide o2 = Wide(v[7], -6436, v[1], 9633) + Wide(v[3], -2259, v[5], -11362);
    const Wide o3 = Wide(v[7], 2260, v[1], 11363) + Wide(v[3], 9633, v[5], 6437);
    const Wide a = e0 + e3, b = e1 + e2, c = e1 - e2, d = e0 - e3;
    v[0] = (a + o3).down<SHIFT>(), v[7] = (a - o3).down<SHIFT>();
    v[1] = (b + o2).down<SHIFT>(), v[6] = (b - o2).down<SHIFT>();
    v[2] = (c + o1).down<SHIFT>(), v[5] = (c - o1).down<SHIFT>();
    v[3] = (d + o0).down<SHIFT>(), v[4] = (d - o0).down<SHIFT>();
}

// cos((2x + 1) u pi / 2n) for blocks of n pixels, eight places for each u, in 8192ths, scaled so that a flat block keeps its level.
struct Waves {
    int16_t at[8][8][8];
    Waves() {
        for (int n = 0; n < 8; ++n) {
            for (int u = 0; u < 8; ++u) {
                for (int x = 0; x < 8; ++x) {
                    const double w = u >= n || x >= n ? 0 : u == 0 ? 1 : 1.41421356237 * std::cos((2 * x + 1) * u * 3.14159265359 / (2 * n));
                    at[n][u][x] = static_cast<int16_t>(std::floor(w * 8192 + 0.5));
                }
            }
        }
    }
};

template <int SHIFT>
__forceinline void small_pass(Rows8& v, const int16_t (&wave)[8][8], size_t n) {
    Rows8 out;
    for (size_t x = 0; x < n; ++x) {
        Wide sum(v[0], wave[0][x], v[1], wave[1][x]);
        for (size_t u = 2; u < n; u += 2) sum = sum + Wide(v[u], wave[u][x], v[u + 1], wave[u + 1][x]);
        out[x] = sum.template down<SHIFT>();
    }
    for (size_t x = 0; x < n; ++x) v[x] = out[x];
    for (size_t x = n; x < 8; ++x) v[x] = _mm_setzero_si128();
}

// Turns a block of coefficients into pixels and clears it for the next. `last`: 0 if it has only the first.
void inverse(int16_t* block, uint32_t last, const int16_t* quant, const Waves& waves, size_t edge, uint8_t* out, size_t stride) {
    if (last == 0) {
        const uint8_t v = clamp_byte(((block[0] * quant[0] + 4) >> 3) + 128);
        block[0] = 0;
        for (size_t y = 0; y < edge; ++y) {
            if (edge == 8) store_raw(out + y * stride, v * 0x0101'0101'0101'0101ull);
            else std::memset(out + y * stride, v, edge);
        }
        return;
    }
    Rows8 v;
    for (size_t i = 0; i < 8; ++i) {
        v[i] = _mm_mullo_epi16(load_16(block + i * 8), load_16(quant + i * 8));
        store_16(block + i * 8, _mm_setzero_si128());
    }
    const auto both = [&](size_t n) {
        small_pass<11>(v, waves.at[n], n);
        turn(v);
        small_pass<18>(v, waves.at[n], n);
    };
    if (edge == 8) {
        butterfly<11>(v);
        turn(v);
        butterfly<18>(v);
    } else if (edge == 4) {
        both(4);
    } else {
        both(edge);
    }
    turn(v);
    const __m128i level = _mm_set1_epi8(-128);
    for (size_t y = 0; y < edge; y += 2) {
        const __m128i p = _mm_xor_si128(_mm_packs_epi16(v[y], v[y + 1]), level);
        uint8_t* const a = out + y * stride;
        if (edge == 8) {
            _mm_storel_epi64(reinterpret_cast<__m128i*>(a), p);
            _mm_storeh_pi(reinterpret_cast<__m64*>(a + stride), _mm_castsi128_ps(p));
            continue;
        }
        uint8_t rows[16];
        store_16(rows, p);
        std::memcpy(a, rows, edge);
        if (y + 1 < edge) std::memcpy(a + stride, rows + 8, edge);
    }
}

struct Jpeg {
    size_t w = 0, h = 0;
    bool progressive = false;
    std::vector<Plane> planes;
    size_t h_most = 1, v_most = 1;
    // The longest side worth having.
    uint32_t side = MAX_SIDE;
    // Pixels across a decoded block of the finest component: 8, or fewer when shrinking.
    size_t edge = 8;
    size_t memory = 0;
    int16_t quants[4][64];
    std::vector<Code> tables = std::vector<Code>(8);
    Waves waves;
    size_t restart = 0;
    // What an Adobe marker says of the colours: 0 as stored, 1 YCbCr, 2 YCCK; 255 without one.
    uint8_t adobe = 255;
    uint32_t way = 1;
    // Blocks left of a run without coefficients.
    uint32_t empty = 0;
    // Rows of the full picture that something was decoded for.
    size_t drawn = 0;
    // Blocks gone over by all scans so far.
    size_t walked = 0;

    void frame(Bytes b, const Wish& wish);
    void read_quants(Bytes b);
    void read_codes(Bytes b);
    size_t scan(Bytes d, Bytes head, size_t start);
    uint32_t block(Bytes d, Reader& from, Plane& p, int16_t* to) const;
    void refine(Bytes d, Reader& b, Plane& p, int16_t* coefs, uint32_t from, uint32_t to, uint32_t high, uint32_t low);
    void finish();
    Still paint();
    void stretch(const Plane& p, size_t w, size_t h, size_t y, int16_t* line, int16_t* out) const;
};

// Pixels across a decoded block, 1 to 8: the fewest that give the size asked for. If `loose`, the most that give no more than that,
// unless it is under three quarters of it.
size_t edge_for(size_t w, size_t h, uint32_t max_side, bool loose) {
    const Size f = fitted(w, h, max_side);
    size_t n = 1;
    while (n < 8 && (w * n < f.w * 8 || h * n < f.h * 8)) ++n;
    const size_t across = std::max(w, h), want = std::max(f.w, f.h) * 8;
    return loose && n > 1 && across * n > want && across * (n - 1) * 4 >= want * 3 ? n - 1 : n;
}

void Jpeg::frame(Bytes b, const Wish& wish) {
    if (b.size() < 6) refuse(Fault::Damaged);
    const size_t n = b[5];
    if (b[0] != 8 || (n != 1 && n != 3 && n != 4)) refuse(Fault::Unsupported);
    if (b.size() < 6 + n * 3) refuse(Fault::Damaged);
    h = be16(&b[1]);
    w = be16(&b[3]);
    if (w == 0 || h == 0) refuse(Fault::Damaged);
    std::vector<Plane> all(n);
    for (size_t i = 0; i < n; ++i) {
        Plane& p = all[i];
        p.id = b[6 + i * 3];
        p.h = b[7 + i * 3] >> 4;
        p.v = b[7 + i * 3] & 15;
        p.quant = b[8 + i * 3] & 3;
        if (p.h < 1 || p.h > 4 || p.v < 1 || p.v > 4) refuse(Fault::Damaged);
        // A lone component is stored plainly, whatever its factors say.
        if (n == 1) p.h = p.v = 1;
        h_most = std::max(h_most, p.h);
        v_most = std::max(v_most, p.v);
    }
    const auto w32 = static_cast<uint32_t>(w), h32 = static_cast<uint32_t>(h);
    side = way > 4 ? wish.side(h32, w32) : wish.side(w32, h32);
    edge = edge_for(w, h, side, wish.loose);
    const size_t across = up(w, h_most * 8), down = up(h, v_most * 8);
    const Size to = fitted(up(w * edge, 8), up(h * edge, 8), side);
    // The result, twice if it has to be turned.
    size_t work = to.w * to.h * (way > 1 ? 8 : 4);
    for (Plane& p : all) {
        p.across = across * p.h;
        p.down = down * p.v;
        // Shrunk, a coarser component may as well keep detail as have it made up again.
        p.edge = edge;
        while (p.edge * 2 <= 8 && p.h * p.edge * 2 <= h_most * edge && p.v * p.edge * 2 <= v_most * edge) p.edge *= 2;
        work += p.across * p.down * (p.edge * p.edge + (progressive ? 128 : 0));
    }
    if (work > wish.memory) refuse(Fault::TooBig, w, h);
    memory = wish.memory;
    for (Plane& p : all) {
        // Rows are read a vector at a time, past the end of the last.
        const size_t size = p.across * p.down * p.edge * p.edge + 32;
        if (progressive) p.coefs.resize(p.across * p.down * 64);
        else p.pixels = Buffer(size), std::memset(p.pixels.data(), 128, size);
    }
    planes = std::move(all);
}

void Jpeg::read_quants(Bytes b) {
    for (size_t at = 0; at < b.size();) {
        const bool wide = b[at] >> 4 != 0;
        const size_t id = b[at] & 3;
        ++at;
        if (at + (wide ? 128 : 64) > b.size()) return;
        for (size_t i = 0; i < 64; ++i) quants[id][ZIGZAG[i]] = static_cast<int16_t>(wide ? be16(&b[at + i * 2]) : b[at + i]);
        at += wide ? 128 : 64;
    }
}

void Jpeg::read_codes(Bytes b) {
    for (size_t at = 0; at + 17 <= b.size();) {
        Code& t = tables[(b[at] >> 4 & 1) * 4 + (b[at] & 3)];
        const uint8_t* const counts = &b[at + 1];
        at += 17;
        size_t total = 0;
        for (size_t i = 0; i < 16; ++i) total += counts[i];
        if (total > 256 || at + total > b.size()) return;
        std::memset(t.fast, 0, sizeof t.fast);
        std::memset(t.symbols, 0, sizeof t.symbols);
        uint32_t code = 0;
        size_t k = 0;
        for (uint32_t n = 1; n < 17; ++n) {
            t.offset[n] = static_cast<int>(k) - static_cast<int>(code);
            for (size_t i = 0; i < counts[n - 1]; ++i, ++k, ++code) {
                const uint8_t symbol = b[at + k];
                t.symbols[k] = symbol;
                if (n > 10) continue;
                const size_t first = size_t{code} << (10 - n);
                for (size_t j = first; j < std::min<size_t>(first + (size_t{1} << (10 - n)), 1024); ++j) t.fast[j] = static_cast<uint16_t>(n << 8 | symbol);
            }
            t.past[n] = code << (16 - n);
            code <<= 1;
        }
        at += total;
        for (uint32_t i = 0; i < 1024; ++i) {
            const uint32_t e = t.fast[i], n = e >> 8, zeros = e >> 4 & 15, size = e & 15;
            t.whole[i] = 0;
            if (size == 0 || n + size > 10) continue;
            int v = static_cast<int>(i >> (10 - n - size) & ((1u << size) - 1));
            if (v < 1 << (size - 1)) v += 1 - (1 << size);
            if (v >= -128 && v < 128) t.whole[i] = static_cast<int16_t>(v * 256 + static_cast<int>(zeros << 4 | (n + size)));
        }
    }
}

// Reads a whole block; returns 0 if it has only the first coefficient.
__forceinline uint32_t Jpeg::block(Bytes d, Reader& from, Plane& p, int16_t* to) const {
    Reader b = from;
    b.fill(d);
    p.dc += b.number(b.symbol(tables[p.dc_table]) & 15);
    to[0] = static_cast<int16_t>(p.dc);
    const Code& t = tables[p.ac_table];
    uint32_t last = 0;
    for (uint32_t i = 1; i < 64; ++i) {
        if (b.count < 32) b.fill(d);
        const int e = t.whole[b.held >> 54];
        if (e != 0) {
            i += e >> 4 & 15;
            b.held <<= e & 15;
            b.count -= e & 15;
            const uint32_t z = ZIGZAG[i];
            last |= z;
            to[z] = static_cast<int16_t>(e >> 8);
            continue;
        }
        const uint32_t s = b.symbol(t);
        if ((s & 15) == 0) {
            if (s != 0xf0) break;
            i += 15;
            continue;
        }
        i += s >> 4;
        const uint32_t z = ZIGZAG[i];
        last |= z;
        to[z] = static_cast<int16_t>(b.number(s & 15));
    }
    from = b;
    return last;
}

// One block's share of a progressive scan.
void Jpeg::refine(Bytes d, Reader& b, Plane& p, int16_t* coefs, uint32_t from, uint32_t to, uint32_t high, uint32_t low) {
    b.fill(d);
    if (from == 0) {
        if (high == 0) {
            p.dc += b.number(b.symbol(tables[p.dc_table]) & 15);
            coefs[0] = static_cast<int16_t>(p.dc * (1 << low));
        } else if (b.take(1) == 1) {
            coefs[0] |= static_cast<int16_t>(1 << low);
        }
        return;
    }
    const Code& t = tables[p.ac_table];
    if (high == 0) {
        if (empty > 0) {
            --empty;
            return;
        }
        for (uint32_t i = from; i <= to; ++i) {
            if (b.count < 32) b.fill(d);
            const uint32_t s = b.symbol(t), run = s >> 4;
            if ((s & 15) == 0) {
                if (run < 15) {
                    empty = (1u << run) - 1 + static_cast<uint32_t>(b.take(run));
                    return;
                }
                i += 15;
                continue;
            }
            i += run;
            coefs[ZIGZAG[i]] = static_cast<int16_t>(b.number(s & 15) * (1 << low));
        }
        return;
    }
    // One more bit for each coefficient seen before, and new ones in between.
    const int bit = 1 << low;
    const auto sharpen = [&](int16_t& c) {
        if (b.count == 0) b.fill(d);
        if (b.take(1) == 1 && (c & bit) == 0) c = static_cast<int16_t>(c > 0 ? c + bit : c - bit);
    };
    uint32_t i = from;
    if (empty == 0) {
        while (i <= to) {
            if (b.count < 32) b.fill(d);
            const uint32_t s = b.symbol(t);
            uint32_t run = s >> 4;
            int fresh = 0;
            if ((s & 15) != 0) {
                fresh = b.take(1) == 1 ? bit : -bit;
            } else if (run < 15) {
                empty = (1u << run) + static_cast<uint32_t>(b.take(run));
                break;
            }
            while (i <= to) {
                int16_t& c = coefs[ZIGZAG[i++]];
                if (c != 0) {
                    sharpen(c);
                } else if (run == 0) {
                    c = static_cast<int16_t>(fresh);
                    break;
                } else {
                    --run;
                }
            }
        }
    }
    if (empty > 0) {
        for (; i <= to; ++i) if (int16_t& c = coefs[ZIGZAG[i]]; c != 0) sharpen(c);
        --empty;
    }
}

// Decodes one scan and returns where the next marker may be.
size_t Jpeg::scan(Bytes d, Bytes head, size_t start) {
    if (head.empty()) return start;
    const size_t n = head[0];
    if (n < 1 || n > 4 || head.size() < 4 + n * 2) return start;
    Plane* which[4] = {};
    for (size_t i = 0; i < n; ++i) {
        for (Plane& p : planes) {
            if (p.id != head[1 + i * 2] || std::find(which, which + i, &p) != which + i) continue;
            p.dc_table = head[2 + i * 2] >> 4 & 3;
            p.ac_table = 4 + (head[2 + i * 2] & 3);
            which[i] = &p;
            break;
        }
        if (!which[i]) return start;
    }
    const uint8_t* const tail = &head[1 + n * 2];
    const uint32_t from = std::min<uint32_t>(tail[0], 63), to = std::min<uint32_t>(tail[1], 63), high = tail[2] >> 4, low = tail[2] & 15;
    if (low > 13 || (progressive && n > 1 && from > 0)) return start;
    // A scan of one component has only the blocks the picture needs; of several, whole groups.
    const bool lone = n == 1;
    Plane& p0 = *which[0];
    const size_t across = lone ? up(w * p0.h, h_most * 8) : p0.across / p0.h;
    const size_t down = lone ? up(h * p0.v, v_most * 8) : p0.down / p0.v;
    const size_t total = across * down;
    size_t whole = 0;
    for (const Plane& p : planes) whole += p.across * p.down;
    for (size_t k = 0; k < n; ++k) walked += lone ? total : total * which[k]->h * which[k]->v;
    if (walked > std::max(whole * MOST_PASSES, MOST_WALKED)) return start;
    Reader b;
    b.at = start;
    const size_t every = restart == 0 ? total : restart;
    alignas(16) int16_t coefs[64] = {};
    for (size_t at = 0; at < total;) {
        for (Plane& p : planes) p.dc = 0;
        empty = 0;
        for (const size_t stop = std::min(at + every, total); at < stop; ++at) {
            const size_t x = at % across, y = at / across;
            for (size_t k = 0; k < n; ++k) {
                Plane& p = *which[k];
                const size_t ph = lone ? 1 : p.h, pv = lone ? 1 : p.v;
                for (size_t v = 0; v < pv; ++v) {
                    for (size_t i = 0; i < ph; ++i) {
                        const size_t bx = x * ph + i, by = y * pv + v;
                        if (progressive) {
                            refine(d, b, p, &p.coefs[(by * p.across + bx) * 64], from, to, high, low);
                            continue;
                        }
                        const uint32_t last = block(d, b, p, coefs);
                        if (b.starved()) {
                            std::memset(coefs, 0, sizeof coefs);
                            continue;
                        }
                        const size_t stride = p.across * p.edge;
                        inverse(coefs, last, quants[p.quant], waves, p.edge, p.pixels.data() + (by * stride + bx) * p.edge, stride);
                    }
                }
            }
            if (b.starved()) {
                at = stop;
                break;
            }
            drawn = std::max(drawn, up((y + 1) * 8 * v_most, lone ? p0.v : 1));
        }
        // On to the next marker. A restart marker says, modulo 8, which stretch follows it.
        while (b.at + 1 < d.size() && !(d[b.at] == 0xff && d[b.at + 1] != 0 && d[b.at + 1] != 0xff)) ++b.at;
        if (b.at + 1 >= d.size() || d[b.at + 1] < 0xd0 || d[b.at + 1] > 0xd7) return b.at;
        if (restart > 0) {
            const size_t lost = ((d[b.at + 1] & 7) + 9 - at / every) & 7;
            // Far ahead is likelier to be a damaged marker than lost data.
            if (lost < 5) at += lost * every;
        }
        const size_t next = b.at + 2;
        b = Reader{};
        b.at = next;
    }
    return b.at;
}

// Turns a progressive picture's coefficients into pixels.
void Jpeg::finish() {
    for (Plane& p : planes) {
        p.pixels = Buffer(p.across * p.down * p.edge * p.edge + 32);
        std::memset(p.pixels.data() + p.pixels.size() - 32, 128, 32);
        const size_t stride = p.across * p.edge;
        for (size_t i = 0; i < p.across * p.down; ++i) {
            int16_t* const c = &p.coefs[i * 64];
            __m128i any = _mm_insert_epi16(load_16(c), 0, 0);
            for (size_t k = 8; k < 64; k += 8) any = _mm_or_si128(any, load_16(c + k));
            inverse(c, !_mm_testz_si128(any, any), quants[p.quant], waves, p.edge, p.pixels.data() + i / p.across * stride * p.edge + i % p.across * p.edge, stride);
        }
        std::vector<int16_t>().swap(p.coefs);
    }
}

// YCbCr to RGBA with the IJG decoder's rounding, or plain RGB. Up to 32 bytes past the end are written.
void colors(const int16_t* ys, const int16_t* us, const int16_t* vs, uint8_t* out, size_t w, bool plain) {
    const __m128i solid = _mm_set1_epi8(-1), middle = _mm_set1_epi16(128), ones = _mm_set1_epi16(2);
    const __m128i half = _mm_set1_epi32(32768);
    for (size_t x = 0; x < w; x += 8) {
        const __m128i y = load_16(ys + x);
        __m128i r = y, g = load_16(us + x), b = load_16(vs + x);
        if (!plain) {
            const __m128i u = _mm_sub_epi16(g, middle), v = _mm_sub_epi16(b, middle);
            // Factors of over a half are written as what they lack of one or two wholes, which fits 16 bits.
            const auto top = [](const Wide& t) { return _mm_packs_epi32(_mm_srai_epi32(t.low, 16), _mm_srai_epi32(t.high, 16)); };
            r = _mm_add_epi16(_mm_add_epi16(y, v), top(Wide(v, 26345, ones, 16384)));
            b = _mm_add_epi16(_mm_add_epi16(y, _mm_add_epi16(u, u)), top(Wide(u, -14942, ones, 16384)));
            g = _mm_add_epi16(_mm_sub_epi16(y, v), top(Wide(u, -22554, v, 18734) + Wide(half, half)));
        }
        const __m128i rg = _mm_unpacklo_epi8(_mm_packus_epi16(r, r), _mm_packus_epi16(g, g));
        const __m128i ba = _mm_unpacklo_epi8(_mm_packus_epi16(b, b), solid);
        store_16(out + x * 4, _mm_unpacklo_epi16(rg, ba));
        store_16(out + x * 4 + 16, _mm_unpackhi_epi16(rg, ba));
    }
}

// Darkens a row of CMY by its black. Adobe stores all four inverted, and calls YCCK's first three RGB.
void ink(const int16_t* black, uint8_t* out, size_t w, uint8_t adobe) {
    for (size_t x = 0; x < w; ++x) {
        const uint32_t k = static_cast<uint32_t>(adobe == 255 ? 255 - black[x] : black[x]);
        for (size_t i = x * 4; i < x * 4 + 3; ++i) {
            const uint32_t v = adobe == 0 ? out[i] : 255u - out[i];
            out[i] = static_cast<uint8_t>((v * k + 127) / 255);
        }
    }
}

// Brings every component to full size and the colours to RGB.
Still Jpeg::paint() {
    const size_t pw = up(w * edge, 8), ph = up(h * edge, 8), n = planes.size();
    Canvas c(pw, ph, side, memory);
    // One row of each component, a sample of margin at either end, room to overrun by a vector.
    std::vector<int16_t> rows[4], line(pw + 48);
    for (size_t k = 0; k < n; ++k) rows[k].resize(pw + 48);
    const bool plain = adobe == 0 || (adobe == 255 && n == 3 && planes[0].id == 'R' && planes[1].id == 'G' && planes[2].id == 'B');
    // What a cut-off file does not reach is left out.
    for (size_t y = 0; y < std::min(ph, drawn * edge / 8); ++y) {
        for (size_t k = 0; k < n; ++k) stretch(planes[k], pw, ph, y, line.data(), rows[k].data());
        uint8_t* const to = c.row();
        if (n == 1) {
            colors(rows[0].data(), rows[0].data(), rows[0].data(), to, pw, true);
        } else {
            colors(rows[0].data(), rows[1].data(), rows[2].data(), to, pw, plain || (n == 4 && adobe == 255));
            if (n == 4) ink(rows[3].data(), to, pw, adobe);
        }
        c.next();
    }
    planes.clear();
    return c.finish();
}

// One row of a component at the picture's size. Half-size components, nearly all there are, are smoothed the way the IJG decoder does;
// anything rarer is repeated.
void Jpeg::stretch(const Plane& p, size_t pw, size_t ph, size_t y, int16_t* line, int16_t* out) const {
    const size_t stride = p.across * p.edge;
    // How much finer than its factors say the component was decoded.
    const size_t fh = p.h * p.edge / edge, fv = p.v * p.edge / edge;
    const size_t wide = up(pw * fh, h_most), tall = up(ph * fv, v_most);
    const size_t row = y * fv / v_most;
    const uint8_t* const near_row = p.pixels.data() + row * stride;
    const bool across = edge > 1 && fh * 2 == h_most && wide > 2;
    const bool between = edge > 1 && fv * 2 == v_most && (across || fh == h_most);
    if (between) {
        const size_t other = y & 1 ? std::min(row + 1, tall - 1) : row == 0 ? 0 : row - 1;
        blend_rows(near_row, p.pixels.data() + other * stride, wide, line);
        if (!across) {
            const int bias = y & 1 ? 2 : 1;
            for (size_t x = 0; x < wide; ++x) line[x + 1] = static_cast<int16_t>((line[x + 1] + bias) >> 2);
        }
    } else {
        int16_t* const to = !across && fh == h_most ? out : line + 1;
        for (size_t x = 0; x < wide; x += 8) store_16(to + x, _mm_cvtepu8_epi16(load_8(near_row + x)));
        if (to == out) return;
    }
    if (across) {
        if (between) widen_row(wide, line, out, 8, 7, 4);
        else widen_row(wide, line, out, 1, 2, 2);
    } else if (fh == h_most) {
        std::memcpy(out, line + 1, pw * 2);
    } else {
        for (size_t x = 0; x < pw; ++x) out[x] = line[x * fh / h_most + 1];
    }
}

}  // namespace

void blend_rows(const uint8_t* near_row, const uint8_t* far_row, size_t wide, int16_t* line) {
    const __m128i three = _mm_set1_epi16(3);
    for (size_t x = 0; x < wide; x += 8) {
        const __m128i a = _mm_cvtepu8_epi16(load_8(near_row + x)), b = _mm_cvtepu8_epi16(load_8(far_row + x));
        store_16(line + x + 1, _mm_add_epi16(_mm_mullo_epi16(a, three), b));
    }
}

void widen_row(size_t wide, int16_t* line, int16_t* out, int even, int odd, int shift) {
    line[0] = line[1];
    line[wide + 1] = line[wide];
    const __m128i three = _mm_set1_epi16(3), e = _mm_set1_epi16(static_cast<int16_t>(even)), o = _mm_set1_epi16(static_cast<int16_t>(odd));
    const __m128i by = _mm_cvtsi32_si128(shift);
    for (size_t i = 0; i < wide; i += 8) {
        const __m128i here = _mm_mullo_epi16(load_16(line + i + 1), three);
        const __m128i a = _mm_sra_epi16(_mm_add_epi16(_mm_add_epi16(here, load_16(line + i)), e), by);
        const __m128i b = _mm_sra_epi16(_mm_add_epi16(_mm_add_epi16(here, load_16(line + i + 2)), o), by);
        store_16(out + i * 2, _mm_unpacklo_epi16(a, b));
        store_16(out + i * 2 + 8, _mm_unpackhi_epi16(a, b));
    }
}

Still jpeg(Bytes d, const Wish& wish) {
    const auto j = std::make_unique<Jpeg>();
    std::fill_n(&j->quants[0][0], 256, int16_t{1});
    for (size_t at = 2; at + 4 <= d.size();) {
        // Anything between segments is skipped, as are the fill bytes before a marker.
        const uint8_t kind = d[at + 1];
        if (d[at] != 0xff || kind == 0 || kind == 0xff) {
            ++at;
            continue;
        }
        if ((kind >= 0xd0 && kind <= 0xd8) || kind == 1) {
            at += 2;
            continue;
        }
        if (kind == 0xd9) break;
        const size_t size = be16(&d[at + 2]);
        if (size < 2) {
            at += 2;
            continue;
        }
        const Bytes body = d.subspan(at + 4, std::min(size - 2, d.size() - at - 4));
        at += 2 + size;
        switch (kind) {
            case 0xc0: case 0xc1: case 0xc2:
                if (j->planes.empty()) {
                    j->progressive = kind == 0xc2;
                    j->frame(body, wish);
                }
                break;
            case 0xc3: case 0xc5: case 0xc6: case 0xc7: case 0xc9: case 0xca: case 0xcb: case 0xcd: case 0xce: case 0xcf:
                refuse(Fault::Unsupported);
            case 0xc4: j->read_codes(body); break;
            case 0xdb: j->read_quants(body); break;
            case 0xdd: if (body.size() >= 2) j->restart = be16(&body[0]); break;
            case 0xda: if (!j->planes.empty()) at = j->scan(d, body, at); break;
            case 0xe1: if (body.size() >= 5 && std::memcmp(&body[0], "Exif\0", 5) == 0) j->way = exif_orientation(body); break;
            case 0xee: if (body.size() >= 12 && std::memcmp(&body[0], "Adobe", 5) == 0) j->adobe = body[11]; break;
            default: break;
        }
    }
    if (j->drawn == 0) refuse(Fault::Damaged);
    if (j->progressive) j->finish();
    const uint32_t way = j->way;
    return upright(j->paint(), way);
}

}  // namespace media
