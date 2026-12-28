// ChaCha20-Poly1305 as RFC 8439 has it. Four blocks at a time with SSE2, which every 64-bit processor has.
#include <emmintrin.h>
#include <intrin.h>

#include <cstring>

#include "wire/lock.h"

// This part is built to be small; these loops are for speed.
#pragma optimize("gt", on)

namespace wire {

namespace {

using std::uint32_t;
using std::uint64_t;
using std::uint8_t;

uint64_t word64(const uint8_t* at) {
    uint64_t x;
    std::memcpy(&x, at, 8);
    return x;
}

template <int N>
__m128i turn(__m128i x) {
    return _mm_or_si128(_mm_slli_epi32(x, N), _mm_srli_epi32(x, 32 - N));
}
// By 16 bits, which is a shuffle.
__m128i half_turn(__m128i x) { return _mm_shufflehi_epi16(_mm_shufflelo_epi16(x, 0xB1), 0xB1); }

void quarter(__m128i& a, __m128i& b, __m128i& c, __m128i& d) {
    a = _mm_add_epi32(a, b);
    d = half_turn(_mm_xor_si128(d, a));
    c = _mm_add_epi32(c, d);
    b = turn<12>(_mm_xor_si128(b, c));
    a = _mm_add_epi32(a, b);
    d = turn<8>(_mm_xor_si128(d, a));
    c = _mm_add_epi32(c, d);
    b = turn<7>(_mm_xor_si128(b, c));
}

// Blocks `first` to `first` + 3 of the key stream.
void four_blocks(const uint32_t start[16], uint32_t first, uint8_t out[256]) {
    __m128i from[16], x[16];
    for (int i = 0; i < 16; ++i) from[i] = _mm_set1_epi32(static_cast<int>(start[i]));
    from[12] = _mm_add_epi32(_mm_set1_epi32(static_cast<int>(first)), _mm_setr_epi32(0, 1, 2, 3));
    std::memcpy(x, from, sizeof x);
    for (int round = 0; round < 10; ++round) {
        quarter(x[0], x[4], x[8], x[12]);
        quarter(x[1], x[5], x[9], x[13]);
        quarter(x[2], x[6], x[10], x[14]);
        quarter(x[3], x[7], x[11], x[15]);
        quarter(x[0], x[5], x[10], x[15]);
        quarter(x[1], x[6], x[11], x[12]);
        quarter(x[2], x[7], x[8], x[13]);
        quarter(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; i += 4) {
        // Four words of four blocks, turned to four words of each block in a row.
        const __m128i a = _mm_add_epi32(x[i], from[i]), b = _mm_add_epi32(x[i + 1], from[i + 1]);
        const __m128i c = _mm_add_epi32(x[i + 2], from[i + 2]), d = _mm_add_epi32(x[i + 3], from[i + 3]);
        const __m128i ab = _mm_unpacklo_epi32(a, b), AB = _mm_unpackhi_epi32(a, b);
        const __m128i cd = _mm_unpacklo_epi32(c, d), CD = _mm_unpackhi_epi32(c, d);
        const auto put = [&](int block, __m128i v) { _mm_storeu_si128(reinterpret_cast<__m128i*>(out + block * 64 + i * 4), v); };
        put(0, _mm_unpacklo_epi64(ab, cd));
        put(1, _mm_unpackhi_epi64(ab, cd));
        put(2, _mm_unpacklo_epi64(AB, CD));
        put(3, _mm_unpackhi_epi64(AB, CD));
    }
}

struct Stream {
    uint32_t start[16];
    Stream(const Key& key, const Nonce& nonce) {
        std::memcpy(start, "expand 32-byte k", 16);
        std::memcpy(start + 4, key.data(), 32);
        start[12] = 0;
        std::memcpy(start + 13, nonce.data(), 12);
    }
    ~Stream() { __stosd(reinterpret_cast<unsigned long*>(start), 0, 16); }

    // `one_time` is block 0, for the tag; the text begins at block 1.
    void apply(Bytes in, uint8_t* out, uint8_t one_time[32]) const {
        alignas(16) uint8_t pad[256];
        four_blocks(start, 0, pad);
        std::memcpy(one_time, pad, 32);
        std::size_t used = 64;
        uint32_t block = 4;
        const uint8_t* from = in.data();
        std::size_t left = in.size();
        while (left > 0) {
            if (used == 256) {
                four_blocks(start, block, pad);
                block += 4;
                used = 0;
            }
            const std::size_t n = left < 256 - used ? left : 256 - used;
            std::size_t i = 0;
            for (; i + 16 <= n; i += 16) {
                const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(from + i));
                const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pad + used + i));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(out + i), _mm_xor_si128(a, b));
            }
            for (; i < n; ++i) out[i] = from[i] ^ pad[used + i];
            from += n;
            out += n;
            used += n;
            left -= n;
        }
        __stosb(pad, 0, sizeof pad);
    }

    void one_time_key(uint8_t out[32]) const {
        alignas(16) uint8_t pad[256];
        four_blocks(start, 0, pad);
        std::memcpy(out, pad, 32);
        __stosb(pad, 0, sizeof pad);
    }
};

// Numbers modulo 2^130 - 5, in limbs of 44, 44 and 42 bits.
class Poly {
public:
    explicit Poly(const uint8_t key[32]) {
        const uint64_t a = word64(key), b = word64(key + 8);
        r_[0] = a & 0xFFC'0FFF'FFFF;
        r_[1] = (a >> 44 | b << 20) & 0xFFF'FFC0'FFFF;
        r_[2] = b >> 24 & 0x00F'FFFF'FC0F;
        s_[0] = word64(key + 16);
        s_[1] = word64(key + 24);
    }
    ~Poly() { __stosq(reinterpret_cast<unsigned long long*>(this), 0, sizeof *this / 8); }

    // `bytes`, filled up with zeros to a multiple of 16.
    void add(Bytes bytes) {
        const uint8_t* at = bytes.data();
        std::size_t left = bytes.size();
        for (; left >= 16; left -= 16, at += 16) block(word64(at), word64(at + 8));
        if (left > 0) {
            uint8_t last[16] = {};
            std::memcpy(last, at, left);
            block(word64(last), word64(last + 8));
        }
    }

    void block(uint64_t a, uint64_t b) {
        constexpr uint64_t M44 = 0xFFF'FFFF'FFFF, M42 = 0x3FF'FFFF'FFFF;
        const uint64_t h0 = h_[0] + (a & M44), h1 = h_[1] + ((a >> 44 | b << 20) & M44), h2 = h_[2] + (b >> 24 | 1ull << 40);
        const uint64_t r0 = r_[0], r1 = r_[1], r2 = r_[2], s1 = r1 * 20, s2 = r2 * 20;
        Wide d0 = times(h0, r0), d1 = times(h0, r1), d2 = times(h0, r2);
        d0.add(times(h1, s2)), d0.add(times(h2, s1));
        d1.add(times(h1, r0)), d1.add(times(h2, s2));
        d2.add(times(h1, r1)), d2.add(times(h2, r0));
        uint64_t carry = d0.above(44);
        h_[0] = d0.low & M44;
        d1.add({carry, 0});
        carry = d1.above(44);
        h_[1] = d1.low & M44;
        d2.add({carry, 0});
        carry = d2.above(42);
        h_[2] = d2.low & M42;
        h_[0] += carry * 5;
        h_[1] += h_[0] >> 44;
        h_[0] &= M44;
    }

    void finish(uint8_t tag[16]) {
        constexpr uint64_t M44 = 0xFFF'FFFF'FFFF, M42 = 0x3FF'FFFF'FFFF;
        uint64_t h0 = h_[0], h1 = h_[1], h2 = h_[2];
        for (int i = 0; i < 2; ++i) {
            h1 += h0 >> 44, h0 &= M44;
            h2 += h1 >> 44, h1 &= M44;
            h0 += (h2 >> 42) * 5, h2 &= M42;
        }
        h1 += h0 >> 44, h0 &= M44;
        // Less 2^130 - 5, if it is not below that.
        uint64_t g0 = h0 + 5, g1 = h1 + (g0 >> 44), g2 = h2 + (g1 >> 44) - (1ull << 42);
        const uint64_t take = (g2 >> 63) - 1;
        h0 = (h0 & ~take) | (g0 & M44 & take);
        h1 = (h1 & ~take) | (g1 & M44 & take);
        h2 = (h2 & ~take) | (g2 & take);
        uint64_t low, high;
        const unsigned char carry = _addcarry_u64(0, h0 | h1 << 44, s_[0], &low);
        _addcarry_u64(carry, h1 >> 20 | h2 << 24, s_[1], &high);
        std::memcpy(tag, &low, 8);
        std::memcpy(tag + 8, &high, 8);
    }

private:
    struct Wide {
        uint64_t low, high;
        void add(Wide o) { _addcarry_u64(_addcarry_u64(0, low, o.low, &low), high, o.high, &high); }
        uint64_t above(int bits) const { return __shiftright128(low, high, static_cast<unsigned char>(bits)); }
    };
    static Wide times(uint64_t a, uint64_t b) {
        Wide w;
        w.low = _umul128(a, b, &w.high);
        return w;
    }
    uint64_t r_[3], s_[2], h_[3] = {};
};

void sign(const uint8_t key[32], Bytes about, Bytes sealed, uint8_t tag[16]) {
    Poly p(key);
    p.add(about);
    p.add(sealed);
    p.block(about.size(), sealed.size());
    p.finish(tag);
}

}  // namespace

void seal(const Key& key, const Nonce& nonce, Bytes about, Bytes plain, uint8_t* out) {
    uint8_t once[32];
    Stream(key, nonce).apply(plain, out, once);
    sign(once, about, {out, plain.size()}, out + plain.size());
}

bool open(const Key& key, const Nonce& nonce, Bytes about, Bytes sealed, uint8_t* out) {
    if (sealed.size() < TAG) return false;
    const Bytes text = sealed.first(sealed.size() - TAG);
    const Stream stream(key, nonce);
    uint8_t once[32], tag[16];
    stream.one_time_key(once);
    sign(once, about, text, tag);
    // Takes as long wherever the first difference is.
    const uint8_t* theirs = sealed.data() + text.size();
    const uint64_t wrong = (word64(tag) ^ word64(theirs)) | (word64(tag + 8) ^ word64(theirs + 8));
    if (wrong != 0) return false;
    stream.apply(text, out, once);
    return true;
}

}  // namespace wire
