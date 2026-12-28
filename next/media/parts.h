// What the decoders share. Inside, a picture that cannot be shown is thrown as an `Error`.
#pragma once

#include <smmintrin.h>

#include <algorithm>
#include <cstring>
#include <utility>

#include "media/media.h"

namespace media {

using std::int16_t, std::int32_t, std::size_t, std::uint16_t, std::uint32_t, std::uint64_t, std::uint8_t;

template <class T>
inline T load_raw(const void* at) {
    T v;
    std::memcpy(&v, at, sizeof v);
    return v;
}
template <class T>
inline void store_raw(void* at, T v) { std::memcpy(at, &v, sizeof v); }
inline __m128i load_16(const void* at) { return _mm_loadu_si128(static_cast<const __m128i*>(at)); }
inline __m128i load_8(const void* at) { return _mm_loadl_epi64(static_cast<const __m128i*>(at)); }
inline void store_16(void* at, __m128i v) { _mm_storeu_si128(static_cast<__m128i*>(at), v); }

inline uint32_t le16(const uint8_t* p) { return load_raw<uint16_t>(p); }
inline uint32_t le24(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16; }
inline uint32_t le32(const uint8_t* p) { return load_raw<uint32_t>(p); }
inline uint32_t be16(const uint8_t* p) { return p[0] << 8 | p[1]; }
inline uint32_t be32(const uint8_t* p) { return _byteswap_ulong(le32(p)); }
inline uint8_t clamp_byte(int v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); }

[[noreturn]] void refuse(Fault fault, size_t width = 0, size_t height = 0);

// The size a picture comes out at.
struct Size { size_t w = 0, h = 0; };
Size fitted(size_t w, size_t h, uint32_t max_side);
// How many times over the picture can be halved before it is smaller than it comes out: 1, 2, 4 or 8.
size_t spare_scale(size_t w, size_t h, uint32_t max_side);

// A picture already whole in memory into one of `to` pixels. `line` and `sums` have four floats for each pixel across.
void shrink_whole(const uint8_t* rgba, size_t w, size_t h, uint8_t* out, Size to, float* line, float* sums);
Still shrink_whole(Still s, uint32_t max_side);

// Where decoders put rows, top first: each into `row()`, then `next()`. A picture larger than wanted is averaged by area as its rows
// come, so the full size is never in memory; and one that has to be turned is turned some rows at a time, so that it is never there
// twice. `way` is as in EXIF. A row may be written up to 64 bytes past its end.
class Canvas {
public:
    Canvas(size_t w, size_t h, uint32_t max_side, size_t memory, uint32_t way = 1);
    uint8_t* row() { return buf_.empty() ? place() : buf_.data(); }
    void next();
    // Whatever never came is transparent.
    Still finish();

private:
    // Where the next finished row goes.
    uint8_t* place() { return band_.empty() ? out_.data() + done_ * to_.w * 4 : band_.data() + done_ % BAND * to_.w * 4; }
    void finished();
    static constexpr size_t BAND = 16;

    size_t w_, h_, y_ = 0, done_ = 0;
    uint32_t way_;
    Size to_;
    Buffer out_;
    // Only for turning.
    Buffer band_;
    // Only for shrinking.
    Buffer buf_;
    std::vector<float> line_, sums_;
};

// The orientation, 1 to 8, in a block of EXIF data; 1, upright, if it has none.
uint32_t exif_orientation(Bytes d);
// Undoes it: 2 to 4 flip, 5 to 8 also swap the axes.
Still upright(Still s, uint32_t way);
// The same for `count` rows of a `w` by `h` picture, from row `first` on, into `out`.
void turn_rows(const uint8_t* rows, size_t first, size_t count, size_t w, size_t h, uint32_t way, uint8_t* out);

// Bits from the low end first, as DEFLATE and lossless WebP pack them. Past the end come zeros.
struct Bits {
    size_t at = 0;
    uint64_t held = 0;
    uint32_t count = 0;

    // Makes at least 56 bits available.
    __forceinline void fill(Bytes d) {
        if (at + 8 <= d.size()) {
            held |= load_raw<uint64_t>(d.data() + at) << count;
            at += (63 - count) >> 3;
            count |= 56;
        } else {
            *this = tail(d, *this);
        }
    }
    // At most 32 bits that `fill` has made available.
    __forceinline uint32_t take(uint32_t n) {
        const auto v = static_cast<uint32_t>(held & ((uint64_t{1} << n) - 1));
        held >>= n;
        count -= n;
        return v;
    }
    // Whether more bits were taken than the data holds.
    bool over(Bytes d) const { return at > d.size() + count / 8; }

private:
    // Takes and gives values: a pointer to the bits would keep them out of registers everywhere.
    static Bits tail(Bytes d, Bits b);
};

inline constexpr uint32_t NO_CODE = 0xffff;

// A canonical prefix code over at most 4095 symbols of at most 15 bits.
class Prefix {
public:
    // False if the lengths describe more codes than fit. A single symbol costs no bits when `lone` says so.
    bool build(const uint8_t* lengths, size_t n, bool lone);

    // The next symbol, or NO_CODE if the bits are none. At least 15 bits must be available.
    __forceinline uint32_t next(Bits& b) const {
        const uint32_t e = fast_[b.held & mask_];
        if (e == NO_CODE) {
            const Slow s = slow(b.held);
            b.held >>= s.bits;
            b.count -= s.bits;
            return s.symbol;
        }
        b.held >>= e & 15;
        b.count -= e & 15;
        return e >> 4;
    }

private:
    struct Slow { uint32_t symbol, bits; };
    Slow slow(uint64_t held) const;

    // `symbol << 4 | length` by the next bits, or NO_CODE for longer codes.
    std::vector<uint16_t> fast_;
    uint64_t mask_ = 0;
    uint16_t counts_[16] = {};
    std::vector<uint16_t> symbols_;
};

// DEFLATE, handed out a stretch at a time, so that a picture need not be unpacked whole.
class Inflate {
public:
    // The data starts at `at` in what `more` is given; `stretch` is the most that will be asked of one `more`.
    Inflate(size_t at, size_t stretch);
    // The next `want` bytes, or null if the data ends or breaks first. They stay until the next call, with 32 readable after them.
    const uint8_t* more(Bytes d, size_t want);

private:
    enum class Block : uint8_t { Head, Stored, Coded, Done };
    void head(Bytes d);
    bool lengths(Bytes d);
    void coded(Bytes d, size_t limit);

    Bits bits_;
    Block block_ = Block::Head;
    bool last_ = false;
    size_t stored_ = 0;
    Prefix literals_, distances_;
    // Bytes before `start_` are taken but still referred to, those up to `end_` are new.
    Buffer out_;
    size_t start_ = 0, end_ = 0;
};

// Extra bits in the low four, base above, for each length symbol of DEFLATE.
extern const uint16_t LENGTHS[29];
// The order in which DEFLATE gives the lengths of the code for lengths.
extern const uint8_t LENGTH_ORDER[19];

Still jpeg(Buffer& file, const Wish& wish);
Still png_still(std::span<uint8_t> d, const Wish& wish);
Still gif_still(Bytes d, const Wish& wish);
Still webp(Bytes d, const Wish& wish);
Still bmp(Bytes d, const Wish& wish);

// Three parts the nearer row to one of the farther, into `line` from 1 on. Up to 16 past the end are read and written.
void blend_rows(const uint8_t* near_row, const uint8_t* far_row, size_t wide, int16_t* line);
// Doubles `line`, three parts the nearer sample to one of the farther.
void widen_row(size_t wide, int16_t* line, int16_t* out, int even, int odd, int shift);

}  // namespace media
