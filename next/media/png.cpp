#include "media/parts.h"

namespace media {

namespace {

// Where each pass of an interlaced picture starts and how far apart its pixels are: x, y, across, down.
constexpr size_t ADAM7[7][4] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};

constexpr uint32_t name(const char* s) {
    return static_cast<uint32_t>(s[0]) << 24 | static_cast<uint32_t>(s[1]) << 16 | static_cast<uint32_t>(s[2]) << 8 | static_cast<uint32_t>(s[3]);
}

struct Png {
    size_t w = 0, h = 0, depth = 0;
    uint8_t color = 0;
    bool interlaced = false;
    // What each stored value of up to 8 bits looks like: a palette, or shades of grey.
    uint32_t lut[256];
    // The one colour that is see-through, as stored.
    bool has_clear = false;
    uint32_t clear[3] = {};
    uint32_t way = 1;
    // The data of all the IDAT chunks, one after the other.
    Bytes packed;

    size_t channels() const { return color == 2 ? 3 : color == 4 ? 2 : color == 6 ? 4 : 1; }
    size_t row_bytes(size_t across) const { return (across * channels() * depth + 7) / 8; }
};

// Walks the chunks, and moves their data together. Their checksums are not checked: a file that fails one still shows a picture, or
// most of one.
Png read(std::span<uint8_t> d) {
    if (d.size() < 33 || be32(&d[12]) != name("IHDR")) refuse(Fault::Damaged);
    Png p;
    p.w = be32(&d[16]);
    p.h = be32(&d[20]);
    p.depth = d[24];
    p.color = d[25];
    p.interlaced = d[28] == 1;
    std::fill(std::begin(p.lut), std::end(p.lut), 0xff00'0000u);
    // Which depths go with the colour type, one bit each.
    const uint32_t depths = p.color == 0 ? 0x1'0116 : p.color == 3 ? 0x116 : p.color == 2 || p.color == 4 || p.color == 6 ? 0x1'0100 : 0;
    if (p.depth > 16 || !(depths >> p.depth & 1) || p.w == 0 || p.h == 0 || p.w >> 31 || p.h >> 31) refuse(Fault::Damaged);
    if (d[26] != 0 || d[27] != 0 || d[28] > 1) refuse(Fault::Unsupported);
    if (p.color == 0 && p.depth <= 8) {
        const uint32_t most = (1u << p.depth) - 1;
        for (uint32_t i = 0; i <= most; ++i) p.lut[i] = i * (255 / most) * 0x01'0101 | 0xff00'0000;
    }
    size_t first = 0, end = 0;
    for (size_t at = 33; at + 8 <= d.size();) {
        const uint32_t kind = be32(&d[at + 4]);
        const size_t n = std::min<size_t>(be32(&d[at]), d.size() - at - 8);
        uint8_t* const body = d.data() + at + 8;
        const size_t samples = p.channels() * 2;
        if (kind == name("IDAT")) {
            if (first == 0) first = end = at + 8;
            if (end != at + 8) std::memmove(d.data() + end, body, n);
            end += n;
        } else if (kind == name("PLTE") && p.color == 3) {
            for (size_t i = 0; i < std::min<size_t>(n / 3, 256); ++i) p.lut[i] = 0xff00'0000 | le24(body + i * 3);
        } else if (kind == name("tRNS")) {
            if (p.color == 3) {
                for (size_t i = 0; i < std::min<size_t>(n, 256); ++i) p.lut[i] = (p.lut[i] & 0xff'ffff) | static_cast<uint32_t>(body[i]) << 24;
            } else if (n >= samples && p.color == 0 && p.depth <= 8) {
                p.lut[body[1]] &= 0xff'ffff;
            } else if (n >= samples && p.color <= 2) {
                for (size_t i = 0; i < 3; ++i) p.clear[i] = be16(body + i * (samples / 3));
                p.has_clear = true;
            }
        } else if (kind == name("eXIf")) {
            p.way = exif_orientation({body, n});
        } else if (kind == name("IEND")) {
            break;
        }
        at += n + 12;
    }
    p.packed = Bytes(d).subspan(first, end - first);
    if (p.packed.size() < 2 || (p.packed[0] & 15) != 8) refuse(Fault::Damaged);
    return p;
}

__forceinline __m128i paeth(__m128i left, __m128i up, __m128i corner) {
    const __m128i zero = _mm_setzero_si128();
    const __m128i a = _mm_unpacklo_epi8(left, zero), b = _mm_unpacklo_epi8(up, zero), c = _mm_unpacklo_epi8(corner, zero);
    const __m128i pa = _mm_sub_epi16(b, c), pb = _mm_sub_epi16(a, c);
    const __m128i da = _mm_abs_epi16(pa), db = _mm_abs_epi16(pb), dc = _mm_abs_epi16(_mm_add_epi16(pa, pb));
    const __m128i least = _mm_min_epi16(dc, _mm_min_epi16(da, db));
    const __m128i pick = _mm_blendv_epi8(_mm_blendv_epi8(c, b, _mm_cmpeq_epi16(least, db)), a, _mm_cmpeq_epi16(least, da));
    return _mm_packus_epi16(pick, pick);
}

// The filters that look left, a whole pixel of SPAN bytes at a time.
template <size_t SPAN>
void unfilter_pixels(int filter, uint8_t* row, const uint8_t* above, size_t n) {
    __m128i left = _mm_setzero_si128(), corner = left;
    const __m128i ones = _mm_set1_epi8(1);
    size_t i = 0;
    if constexpr (SPAN == 4) {
        if (filter == 1) {
            for (; i + 16 <= n; i += 16) {
                __m128i v = load_16(row + i);
                v = _mm_add_epi8(v, _mm_slli_si128(v, 4));
                v = _mm_add_epi8(v, _mm_slli_si128(v, 8));
                v = _mm_add_epi8(v, left);
                store_16(row + i, v);
                left = _mm_shuffle_epi32(v, 0xff);
            }
        }
    }
    const auto put = [&](size_t at) {
        const int v = _mm_cvtsi128_si32(left);
        if constexpr (SPAN == 4) {
            store_raw(row + at, v);
        } else {
            store_raw(row + at, static_cast<uint16_t>(v));
            row[at + 2] = static_cast<uint8_t>(v >> 16);
        }
    };
    const auto pixel = [](const uint8_t* from) { return _mm_cvtsi32_si128(static_cast<int>(le32(from))); };
    if (filter == 1) {
        for (; i < n; i += SPAN) left = _mm_add_epi8(left, pixel(row + i)), put(i);
    } else if (filter == 3) {
        for (; i < n; i += SPAN) {
            const __m128i up = pixel(above + i);
            // The mean rounded down.
            const __m128i mean = _mm_sub_epi8(_mm_avg_epu8(left, up), _mm_and_si128(_mm_xor_si128(left, up), ones));
            left = _mm_add_epi8(pixel(row + i), mean);
            put(i);
        }
    } else {
        for (; i < n; i += SPAN) {
            const __m128i up = pixel(above + i);
            left = _mm_add_epi8(pixel(row + i), paeth(left, up, corner));
            corner = up;
            put(i);
        }
    }
}

// `row` and `above` have at least 32 spare bytes, which this may scribble on.
void unfilter(int filter, uint8_t* row, const uint8_t* above, size_t n, size_t span) {
    if (filter == 0 || filter > 4) return;
    if (filter == 2) {
        for (size_t i = 0; i < n; i += 16) store_16(row + i, _mm_add_epi8(load_16(row + i), load_16(above + i)));
        return;
    }
    if (span == 3) return unfilter_pixels<3>(filter, row, above, n);
    if (span == 4) return unfilter_pixels<4>(filter, row, above, n);
    for (size_t i = 0; i < n; ++i) {
        const int left = i < span ? 0 : row[i - span], up = above[i], corner = i < span ? 0 : above[i - span];
        int add = left;
        if (filter == 3) {
            add = (left + up) >> 1;
        } else if (filter == 4) {
            const int a = std::abs(up - corner), b = std::abs(left - corner), c = std::abs(left + up - corner * 2);
            add = a <= b && a <= c ? left : b <= c ? up : corner;
        }
        row[i] = static_cast<uint8_t>(row[i] + add);
    }
}

// Turns `w` stored pixels into RGBA from `to` on, `step` bytes apart. If that is 4, up to 16 bytes past the end are written.
void expand(const Png& p, const uint8_t* row, uint8_t* to, size_t w, size_t step) {
    if (p.depth <= 8 && (p.color == 3 || p.color == 0)) {
        if (p.depth == 8) {
            for (size_t x = 0; x < w; ++x) store_raw(to + x * step, p.lut[row[x]]);
            return;
        }
        const uint32_t mask = (1u << p.depth) - 1;
        for (size_t x = 0; x < w; ++x) {
            const size_t bit = x * p.depth;
            store_raw(to + x * step, p.lut[row[bit >> 3] >> (8 - p.depth - (bit & 7)) & mask]);
        }
        return;
    }
    if (p.color == 6 && p.depth == 8 && step == 4) {
        std::memcpy(to, row, w * 4);
        return;
    }
    const size_t wide = p.depth / 8, span = p.channels() * wide;
    const size_t green = p.color == 2 || p.color == 6 ? wide : 0;
    const size_t alpha = p.color == 4 ? wide : p.color == 6 ? wide * 3 : 0;
    size_t x = 0;
    if (p.color == 2 && wide == 1 && step == 4 && !p.has_clear) {
        const __m128i spread = _mm_setr_epi8(0, 1, 2, -1, 3, 4, 5, -1, 6, 7, 8, -1, 9, 10, 11, -1);
        const __m128i solid = _mm_set1_epi32(static_cast<int>(0xff00'0000));
        for (; x < w; x += 4) store_16(to + x * 4, _mm_or_si128(_mm_shuffle_epi8(load_16(row + x * 3), spread), solid));
        return;
    }
    for (; x < w; ++x) {
        // Of 16-bit samples the high byte comes first, and is all that is kept.
        const uint8_t* const s = row + x * span;
        const uint32_t rgb = s[0] | s[green] << 8 | s[green * 2] << 16;
        uint32_t a = alpha > 0 ? s[alpha] : 255;
        if (p.has_clear) {
            bool same = true;
            for (size_t k = 0; k < 3; ++k) same &= (wide == 2 ? be16(s + green * k) : s[green * k]) == p.clear[k];
            if (same) a = 0;
        }
        store_raw(to + x * step, rgb | a << 24);
    }
}

}  // namespace

Still png_still(std::span<uint8_t> d, const Wish& wish) {
    const Png p = read(d);
    // How far back a filter looks: the same byte of the pixel before.
    const size_t span = std::max<size_t>(p.channels() * p.depth / 8, 1);
    if (p.w > 16'777'216) refuse(Fault::TooBig, p.w, p.h);
    const auto w32 = static_cast<uint32_t>(p.w), h32 = static_cast<uint32_t>(p.h);
    const uint32_t side = p.way > 4 ? wish.side(h32, w32) : wish.side(w32, h32);
    const size_t most = p.row_bytes(p.w);
    if (most * 5 > wish.memory) refuse(Fault::TooBig, p.w, p.h);
    Inflate z(2, most + 1);
    std::vector<uint8_t> rows[2] = {std::vector<uint8_t>(most + 48), std::vector<uint8_t>(most + 48)};
    int now = 0;
    // Unpacks one row and undoes its filter; null when the data runs out.
    const auto next_row = [&](size_t n) -> const uint8_t* {
        const uint8_t* const from = z.more(p.packed, n + 1);
        if (!from) return nullptr;
        uint8_t* const row = rows[now].data();
        std::memcpy(row, from + 1, n);
        unfilter(from[0], row, rows[now ^ 1].data(), n, span);
        now ^= 1;
        return row;
    };
    if (!p.interlaced) {
        Canvas c(p.w, p.h, side, wish.memory);
        for (size_t y = 0; y < p.h; ++y) {
            const uint8_t* const row = next_row(most);
            if (!row) break;
            expand(p, row, c.row(), p.w, 4);
            c.next();
        }
        return upright(c.finish(), p.way);
    }
    // Each pass fills in a finer grid, so a shrunk picture needs only the first few.
    const size_t step = spare_scale(p.w, p.h, side);
    const size_t w = (p.w + step - 1) / step, h = (p.h + step - 1) / step;
    const Size to = fitted(w, h, side);
    if (w > wish.memory / 4 / h || w * h * 4 + (to.w == w ? 0 : to.w * to.h * 4) > wish.memory) refuse(Fault::TooBig, p.w, p.h);
    Buffer rgba(w * h * 4 + 64);
    std::memset(rgba.data(), 0, w * h * 4);
    const int passes = step == 1 ? 7 : step == 2 ? 5 : step == 4 ? 3 : 1;
    bool whole = true;
    for (int i = 0; i < passes && whole; ++i) {
        const auto [x0, y0, dx, dy] = ADAM7[i];
        if (p.w <= x0) continue;
        const size_t across = (p.w - x0 + dx - 1) / dx;
        std::fill(rows[now ^ 1].begin(), rows[now ^ 1].end(), uint8_t{0});
        for (size_t y = y0; y < p.h; y += dy) {
            const uint8_t* const row = next_row(p.row_bytes(across));
            if (!row) {
                whole = false;
                break;
            }
            // Pixels next to each other come only in the last pass, or the last wanted, which writes past the end of its row: what
            // is there comes later, but for the row below, which has its even pixels already.
            uint8_t* const at = rgba.data() + (y / step * w + x0 / step) * 4;
            const size_t apart = dx / step * 4;
            if (apart > 4) {
                expand(p, row, at, across, apart);
            } else {
                uint8_t past[16];
                std::memcpy(past, at + across * 4, 16);
                expand(p, row, at, across, 4);
                std::memcpy(at + across * 4, past, 16);
            }
        }
    }
    return upright(shrink_whole(Still{static_cast<uint32_t>(w), static_cast<uint32_t>(h), std::move(rgba)}, side), p.way);
}

// Writing: quick, small enough, and nothing the picture does not need.

namespace {

struct BitsOut {
    std::vector<uint8_t>& bytes;
    uint64_t held = 0;
    uint32_t count = 0;

    void put(uint32_t v, uint32_t n) {
        held |= uint64_t{v} << count;
        count += n;
        for (; count >= 8; count -= 8, held >>= 8) bytes.push_back(static_cast<uint8_t>(held));
    }
};

void push_be32(std::vector<uint8_t>& out, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(v >> s));
}

uint32_t backwards(uint32_t v, uint32_t n) {
    uint32_t r = 0;
    for (uint32_t i = 0; i < n; ++i) r |= (v >> i & 1) << (n - 1 - i);
    return r;
}

// Writes a row less what is in `from`; returns how much was left, as a sum of sizes. Up to 16 bytes past the end are written.
uint32_t filter_row(const uint8_t* row, const uint8_t* from, uint8_t* out, size_t n) {
    __m128i sum = _mm_setzero_si128();
    for (size_t i = 0; i < n; i += 16) {
        const __m128i v = _mm_sub_epi8(load_16(row + i), load_16(from + i));
        store_16(out + i, v);
        sum = _mm_add_epi64(sum, _mm_sad_epu8(_mm_min_epu8(v, _mm_sub_epi8(_mm_setzero_si128(), v)), _mm_setzero_si128()));
    }
    return static_cast<uint32_t>(_mm_cvtsi128_si32(sum) + _mm_extract_epi32(sum, 2));
}

// Rows of RGB less the pixel before or the pixel above, whichever leaves less of the row.
std::vector<uint8_t> filtered(size_t w, size_t h, const uint8_t* rgba) {
    const size_t n = w * 3;
    // Room to work a vector at a time past the end of the last row.
    std::vector<uint8_t> out((n + 1) * h + 32);
    // A row starts at 3, after a black pixel.
    std::vector<uint8_t> row(n + 40), above(n + 40);
    const __m128i tight = _mm_setr_epi8(0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, -1, -1, -1, -1);
    for (size_t y = 0; y < h; ++y) {
        const uint8_t* const from = rgba + y * w * 4;
        size_t x = 0;
        for (; x + 4 <= w; x += 4) store_16(&row[3 + x * 3], _mm_shuffle_epi8(load_16(from + x * 4), tight));
        for (; x < w; ++x) std::memcpy(&row[3 + x * 3], from + x * 4, 3);
        std::memset(&row[3 + n], 0, 32);
        uint8_t* const to = &out[y * (n + 1)];
        const uint32_t left = filter_row(&row[3], row.data(), to + 1, n);
        to[0] = 1;
        // The one above replaces it only if it does better.
        if (y > 0) {
            if (filter_row(&row[3], &above[3], to + 1, n) < left) to[0] = 2;
            else filter_row(&row[3], row.data(), to + 1, n);
        }
        row.swap(above);
    }
    out.resize((n + 1) * h);
    return out;
}

constexpr size_t SYMBOLS = 286;

// Huffman code lengths of at most 15 bits.
void code_lengths(uint32_t (&counts)[SYMBOLS], uint8_t (&out)[SYMBOLS]) {
    for (;;) {
        uint32_t weight[SYMBOLS * 2] = {}, depth[SYMBOLS * 2] = {}, most = 0;
        size_t parent[SYMBOLS * 2] = {}, nodes = SYMBOLS;
        std::copy(std::begin(counts), std::end(counts), weight);
        for (;;) {
            // The two lightest left; a few hundred of them, so plain looking is quick enough.
            constexpr size_t NONE = SYMBOLS * 2;
            size_t a = NONE, b = NONE;
            for (size_t i = 0; i < nodes; ++i) {
                if (weight[i] == 0) continue;
                if (a == NONE || weight[i] < weight[a]) b = a, a = i;
                else if (b == NONE || weight[i] < weight[b]) b = i;
            }
            if (b == NONE) break;
            weight[nodes] = weight[a] + weight[b];
            parent[a] = parent[b] = nodes++;
            weight[a] = weight[b] = 0;
        }
        for (size_t i = nodes; i-- > 0;) {
            if (parent[i] > 0) depth[i] = depth[parent[i]] + 1;
            most = std::max(most, depth[i]);
        }
        if (most <= 15) {
            for (size_t i = 0; i < SYMBOLS; ++i) out[i] = static_cast<uint8_t>(counts[i] > 0 && depth[i] == 0 ? 1 : depth[i]);
            return;
        }
        // Too lopsided: flatten the counts and try again.
        for (uint32_t& c : counts) if (c > 0) c = c / 2 + 1;
    }
}

// Calls `use` with the symbol and extra bits of each literal and run in a block.
template <class Use>
void each_token(const std::vector<uint8_t>& d, size_t from, size_t to, Use use) {
    for (size_t i = from; i < to;) {
        const uint8_t v = d[i];
        size_t n = 0;
        if (i > 0 && d[i - 1] == v) while (n < 258 && i + n < to && d[i + n] == v) ++n;
        if (n < 3) {
            use(v, 0u);
            ++i;
            continue;
        }
        uint32_t s = 28;
        while (LENGTHS[s] >> 4 > n) --s;
        use(257 + s, static_cast<uint32_t>(n) - (LENGTHS[s] >> 4));
        i += n;
    }
}

// Zlib data in which only a repeat of the last byte is shortened. After filtering that is nearly all a search for longer matches
// would find in a rendered frame, at a fraction of the time and code.
void deflate(const std::vector<uint8_t>& d, std::vector<uint8_t>& out) {
    // Bytes a block; each gets codes of its own.
    constexpr size_t BLOCK = 65536;
    out.push_back(0x78);
    out.push_back(0x01);
    BitsOut b{out};
    for (size_t from = 0; from < d.size();) {
        const size_t to = std::min(from + BLOCK, d.size());
        // Counts of literals and lengths; there is one distance.
        uint32_t counts[SYMBOLS] = {}, codes[SYMBOLS] = {}, next = 0;
        uint8_t lengths[SYMBOLS];
        counts[256] = 1;
        each_token(d, from, to, [&](uint32_t symbol, uint32_t) { ++counts[symbol]; });
        code_lengths(counts, lengths);
        b.put(to == d.size() ? 5 : 4, 3);
        // All 286 codes, one distance; their lengths are sent plainly, as 4-bit codes for 0 to 15.
        b.put(29, 5);
        b.put(0, 5);
        b.put(15, 4);
        for (const uint8_t s : LENGTH_ORDER) b.put(s < 16 ? 4 : 0, 3);
        for (size_t i = 0; i <= SYMBOLS; ++i) b.put(backwards(i < SYMBOLS ? lengths[i] : 1, 4), 4);
        for (uint32_t n = 1; n < 16; ++n, next <<= 1) {
            for (size_t i = 0; i < SYMBOLS; ++i) if (lengths[i] == n) codes[i] = backwards(next++, n);
        }
        each_token(d, from, to, [&](uint32_t symbol, uint32_t extra) {
            b.put(codes[symbol], lengths[symbol]);
            // The extra bits, then the distance's only code, a single 0.
            if (symbol > 256) b.put(extra, (LENGTHS[symbol - 257] & 15) + 1);
        });
        b.put(codes[256], lengths[256]);
        from = to;
    }
    b.put(0, 7);
    uint32_t one = 1, two = 0;
    for (size_t i = 0; i < d.size();) {
        // No sum overflows in this many.
        for (const size_t stop = std::min(i + 5552, d.size()); i < stop; ++i) one += d[i], two += one;
        one %= 65521;
        two %= 65521;
    }
    push_be32(out, two << 16 | one);
}

}  // namespace

std::vector<uint8_t> png(uint32_t width, uint32_t height, Bytes rgba) {
    if (width == 0 || height == 0 || rgba.size() < size_t{width} * height * 4) return {};
    uint32_t sums[256];
    for (uint32_t i = 0; i < 256; ++i) {
        sums[i] = i;
        for (int k = 0; k < 8; ++k) sums[i] = sums[i] & 1 ? sums[i] >> 1 ^ 0xedb8'8320 : sums[i] >> 1;
    }
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    const auto chunk = [&](const char* kind, auto body) {
        const size_t at = out.size();
        push_be32(out, 0);
        out.insert(out.end(), kind, kind + 4);
        body();
        store_raw(&out[at], _byteswap_ulong(static_cast<uint32_t>(out.size() - at - 8)));
        uint32_t crc = 0xffff'ffff;
        for (size_t i = at + 4; i < out.size(); ++i) crc = sums[(crc ^ out[i]) & 255] ^ crc >> 8;
        push_be32(out, ~crc);
    };
    chunk("IHDR", [&] {
        push_be32(out, width);
        push_be32(out, height);
        out.insert(out.end(), {8, 2, 0, 0, 0});
    });
    chunk("IDAT", [&] { deflate(filtered(width, height, rgba.data()), out); });
    chunk("IEND", [] {});
    return out;
}

}  // namespace media
