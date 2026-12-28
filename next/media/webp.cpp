// WebP: the container, its alpha, and the lossless format; the lossy one is a VP8 key frame, which libvpx decodes. Of an animation,
// the first frame.
#include <vpx/vp8dx.h>
#include <vpx/vpx_decoder.h>

#include "media/parts.h"

namespace media {

namespace {

// Pixels are `alpha << 24 | red << 16 | green << 8 | blue` throughout.
using Pixel = uint32_t;

__forceinline Pixel add_pixels(Pixel a, Pixel b) {
    return (((a & 0xff00'ff00) + (b & 0xff00'ff00)) & 0xff00'ff00) | (((a & 0xff'00ff) + (b & 0xff'00ff)) & 0xff'00ff);
}
__forceinline Pixel mix_pixels(Pixel a, Pixel b) { return (((a ^ b) & 0xfefe'fefe) >> 1) + (a & b); }
__forceinline int byte_of(Pixel p, uint32_t i) { return static_cast<int>(p >> i * 8 & 255); }

Pixel guess(uint32_t mode, Pixel left, Pixel above, Pixel right, Pixel corner) {
    switch (mode) {
        case 1: return left;
        case 2: return above;
        case 3: return right;
        case 4: return corner;
        case 5: return mix_pixels(mix_pixels(left, right), above);
        case 6: return mix_pixels(left, corner);
        case 7: return mix_pixels(left, above);
        case 8: return mix_pixels(corner, above);
        case 9: return mix_pixels(above, right);
        case 10: return mix_pixels(mix_pixels(left, corner), mix_pixels(above, right));
        case 11: {
            int lean = 0;
            for (uint32_t i = 0; i < 4; ++i) {
                const int c = byte_of(corner, i);
                lean += std::abs(byte_of(above, i) - c) - std::abs(byte_of(left, i) - c);
            }
            return lean < 0 ? left : above;
        }
        case 12: case 13: {
            Pixel out = 0;
            for (uint32_t i = 0; i < 4; ++i) {
                const int l = byte_of(left, i), a = byte_of(above, i), c = byte_of(corner, i), m = (l + a) >> 1;
                out |= uint32_t{clamp_byte(mode == 12 ? l + a - c : m + (m - c) / 2)} << i * 8;
            }
            return out;
        }
        default: return 0xff00'0000;
    }
}

size_t tiles_across(size_t n, size_t shift) { return (n + (size_t{1} << shift) - 1) >> shift; }

constexpr uint8_t CODE_ORDER[19] = {17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

// The nearby places the first 120 distance codes mean: rows up in the high four bits, 8 less columns left in the low.
constexpr uint8_t NEAR_PLACES[120] = {
    24, 7, 23, 25, 40, 6, 39, 41, 22, 26, 38, 42, 56, 5, 55, 57, 21, 27, 54, 58, 37, 43, 72, 4, 71, 73, 20, 28, 53, 59,
    70, 74, 36, 44, 88, 69, 75, 52, 60, 3, 87, 89, 19, 29, 86, 90, 35, 45, 68, 76, 85, 91, 51, 61, 104, 2, 103, 105, 18,
    30, 102, 106, 34, 46, 84, 92, 67, 77, 101, 107, 50, 62, 120, 1, 119, 121, 83, 93, 17, 31, 100, 108, 66, 78, 118,
    122, 33, 47, 117, 123, 49, 63, 99, 109, 82, 94, 0, 116, 124, 65, 79, 16, 32, 98, 110, 48, 115, 125, 81, 95, 64, 114,
    126, 97, 111, 80, 113, 127, 96, 112,
};

// A length or distance from its symbol and extra bits.
__forceinline uint32_t number(Bits& b, uint32_t s) {
    if (s < 4) return s + 1;
    const uint32_t extra = (s - 2) >> 1;
    return ((2 + (s & 1)) << extra) + b.take(extra) + 1;
}

bool read_code(Bytes d, Bits& b, Prefix& p, size_t size) {
    uint8_t lengths[2328] = {};
    b.fill(d);
    if (b.over(d)) return false;
    if (b.take(1) == 1) {
        const bool two = b.take(1) == 1;
        const size_t first = b.take(b.take(1) == 1 ? 8 : 1);
        lengths[first] = 1;
        if (two) {
            const size_t second = b.take(8);
            if (second >= size) return false;
            lengths[second] = 1;
        }
        return first < size && p.build(lengths, size, true);
    }
    const size_t count = b.take(4) + 4;
    for (size_t i = 0; i < count; ++i) {
        b.fill(d);
        lengths[CODE_ORDER[i]] = static_cast<uint8_t>(b.take(3));
    }
    Prefix of;
    if (!of.build(lengths, 19, true)) return false;
    std::memset(lengths, 0, 19);
    b.fill(d);
    size_t left = size;
    if (b.take(1) == 1) {
        const uint32_t width = 2 + b.take(3) * 2;
        left = 2 + size_t{b.take(width)};
    }
    uint8_t before = 8;
    for (size_t i = 0; i < size && left > 0; --left) {
        b.fill(d);
        const uint32_t s = of.next(b);
        if (s < 16) {
            lengths[i++] = static_cast<uint8_t>(s);
            if (s > 0) before = static_cast<uint8_t>(s);
            continue;
        }
        if (s == NO_CODE || b.over(d)) return false;
        const size_t n = s == 16 ? 3 + b.take(2) : s == 17 ? 3 + b.take(3) : 11 + b.take(7);
        if (i + n > size) return false;
        if (s == 16) std::memset(lengths + i, before, n);
        i += n;
    }
    return p.build(lengths, size, true);
}

// How far back a pixel may be repeated from.
constexpr size_t REACH = 1'048'576;

// Entropy-coded pixels, handed out as they are wanted.
class Coded {
public:
    bool open(Bytes d, Bits& b, size_t w, size_t h, bool main);
    // Decodes until pixel number `goal` is there; false if the data ends or breaks first.
    bool more(Bytes d, size_t goal);
    const Pixel* at(size_t pixel) const { return &out_[pixel - base_]; }
    size_t width() const { return w_; }
    std::vector<Pixel> take() { return std::move(out_); }
    Bits bits() const { return bits_; }

private:
    const Prefix* group(size_t x, size_t y) const {
        return &codes_[groups_.empty() ? 0 : size_t{groups_[(y >> shift_) * tiles_across(w_, shift_) + (x >> shift_)]} * 5];
    }

    Bits bits_;
    size_t w_ = 0, total_ = 0;
    // Five codes for each group: green with lengths and cached colours, red, blue, alpha, distance.
    std::vector<Prefix> codes_;
    // Which group a tile uses; empty if there is only one.
    std::vector<uint32_t> groups_;
    size_t shift_ = 0;
    uint32_t cache_bits_ = 0;
    std::vector<Pixel> cache_;
    // `out_[0]` is pixel number `base_`; there are pixels up to `end_`.
    std::vector<Pixel> out_;
    size_t base_ = 0, end_ = 0;
};

// One of the small pictures that steer the decoding of the large one.
bool read_all(Bytes d, Bits& b, size_t w, size_t h, std::vector<Pixel>& out) {
    Coded p;
    if (!p.open(d, b, w, h, false) || !p.more(d, w * h)) return false;
    b = p.bits();
    out = p.take();
    return true;
}

bool Coded::open(Bytes d, Bits& b, size_t w, size_t h, bool main) {
    b.fill(d);
    cache_bits_ = b.take(1) == 1 ? b.take(4) : 0;
    if (cache_bits_ > 11) return false;
    if (cache_bits_ > 0) cache_.resize(size_t{1} << cache_bits_);
    size_t count = 1;
    if (main && b.take(1) == 1) {
        shift_ = b.take(3) + 2;
        const size_t tiles = tiles_across(w, shift_) * tiles_across(h, shift_);
        if (!read_all(d, b, tiles_across(w, shift_), tiles_across(h, shift_), groups_)) return false;
        groups_.resize(tiles);
        for (uint32_t& t : groups_) {
            t = t >> 8 & 0xffff;
            count = std::max<size_t>(count, t + 1);
        }
    }
    // Each code takes at least four bits, so a small file cannot ask for many.
    if (count * 5 > (d.size() - std::min(b.at, d.size())) * 2 + 64) return false;
    codes_.resize(count * 5);
    for (size_t i = 0; i < codes_.size(); ++i) {
        if (!read_code(d, b, codes_[i], i % 5 == 0 ? 280 + cache_.size() : i % 5 == 4 ? 40 : 256)) return false;
    }
    bits_ = b;
    w_ = w;
    total_ = w * h;
    // A match may run 4096 past what was asked for.
    out_.resize(std::min(total_, REACH * 2 + w * 2) + 4100);
    return true;
}

bool Coded::more(Bytes d, size_t goal) {
    if (base_ + end_ >= goal) return true;
    const size_t limit = out_.size() - 4097;
    if (goal - base_ > limit) {
        const size_t from = end_ - std::min(end_, REACH + w_);
        std::memmove(out_.data(), &out_[from], (end_ - from) * 4);
        base_ += from;
        end_ -= from;
    }
    // As much as there is room for, so that this is seldom called.
    const size_t stop = std::min(limit, total_ - base_);
    Bits b = bits_;
    size_t at = end_, x = (base_ + at) % w_, y = (base_ + at) / w_;
    if (at >= stop) return false;
    const size_t mask = (size_t{1} << shift_) - 1;
    const bool grouped = !groups_.empty(), cached = !cache_.empty();
    const uint32_t shift = 32 - cache_bits_;
    const Prefix* codes = group(x, y);
    Pixel* const out = out_.data();
    const auto keep = [&](Pixel p) { if (cached) cache_[(p * 0x1e35'a7bd) >> shift] = p; };
    while (at < stop) {
        if (grouped && (x & mask) == 0) codes = group(x, y);
        b.fill(d);
        if (b.over(d)) break;
        const uint32_t s = codes[0].next(b);
        if (s < 256) {
            const uint32_t red = codes[1].next(b);
            b.fill(d);
            const uint32_t blue = codes[2].next(b), alpha = codes[3].next(b);
            if ((red | blue | alpha) > 255) break;
            keep(out[at] = alpha << 24 | red << 16 | s << 8 | blue);
        } else if (s < 280) {
            const size_t n = number(b, s - 256);
            b.fill(d);
            const uint32_t c = codes[4].next(b);
            if (c > 39) break;
            size_t back = number(b, c);
            if (back > 120) {
                back -= 120;
            } else {
                const size_t near_by = NEAR_PLACES[back - 1], ahead = (near_by >> 4) * w_ + 8;
                back = ahead > (near_by & 15) ? ahead - (near_by & 15) : 1;
            }
            if (back > at) break;
            for (size_t i = at; i < at + n; ++i) keep(out[i] = out[i - back]);
            at += n;
            x += n;
            y += x / w_;
            x %= w_;
            if (grouped && at < stop) codes = group(x, y);
            continue;
        } else {
            const size_t i = s - 280;
            if (i >= cache_.size()) break;
            keep(out[at] = cache_[i]);
        }
        ++at;
        if (++x == w_) x = 0, ++y;
    }
    bits_ = b;
    end_ = at;
    return base_ + at >= goal;
}

// Something the encoder did to make the pixels pack better, to be undone row by row.
struct Change {
    enum Kind : uint8_t {
        // A guess from the neighbours was taken away, made one of 14 ways chosen per tile.
        Guess,
        // Red and blue had a share of the others taken away, per tile.
        Share,
        // Red and blue had green taken away.
        Green,
        // Green holds places in a list of colours.
        List,
    } kind;
    // Pixels in a row once undone.
    size_t w;
    // Tiles are `1 << shift` pixels a side; for a list, that many pixels are packed into one.
    size_t shift = 0;
    // One entry a tile, or the listed colours.
    std::vector<Pixel> table, above;

    void undo(Pixel* row, size_t y);
};

void Change::undo(Pixel* row, size_t y) {
    const Pixel* const tiles = kind == Guess || kind == Share ? &table[(y >> shift) * tiles_across(w, shift)] : nullptr;
    const size_t mask = (size_t{1} << shift) - 1;
    switch (kind) {
        case Green:
            for (size_t x = 0; x < w; ++x) {
                const uint32_t g = row[x] >> 8 & 255;
                row[x] = (row[x] & 0xff00'ff00) | (((row[x] & 0xff'00ff) + (g << 16 | g)) & 0xff'00ff);
            }
            return;
        case Share: {
            const auto part = [](uint32_t share, uint32_t of) { return static_cast<int8_t>(share) * static_cast<int8_t>(of) >> 5; };
            for (size_t x = 0; x < w; ++x) {
                const uint32_t t = tiles[x >> shift], green = row[x] >> 8;
                const uint32_t red = (row[x] >> 16) + part(t, green);
                const uint32_t blue = row[x] + part(t >> 8, green) + part(t >> 16, red);
                row[x] = (row[x] & 0xff00'ff00) | (red & 255) << 16 | (blue & 255);
            }
            return;
        }
        case List: {
            const uint32_t each = 8u >> shift;
            // From the right, because the packed pixels are at the left of the same row.
            for (size_t x = w; x-- > 0;) {
                const uint32_t at = (row[x >> shift] >> 8 & 255) >> (x & mask) * each & ((1u << each) - 1);
                row[x] = at < table.size() ? table[at] : 0;
            }
            return;
        }
        case Guess: {
            row[0] = add_pixels(row[0], y == 0 ? 0xff00'0000 : above[0]);
            // Past the right end of the row above comes the start of this one.
            above[w] = row[0];
            uint32_t mode = 1;
            for (size_t x = 1; x < w; ++x) {
                if (y > 0 && ((x & mask) == 0 || x == 1)) mode = tiles[x >> shift] >> 8 & 15;
                row[x] = add_pixels(row[x], guess(mode, row[x - 1], above[x], above[x + 1], above[x - 1]));
            }
            std::memcpy(above.data(), row, w * 4);
        }
    }
}

class Lossless {
public:
    bool open(Bytes d, Bits b, size_t w, size_t h);
    // The next finished row; false when there is no more to read. `row` has a place more than there are pixels.
    bool next(Bytes d, Pixel* row) {
        const size_t w = pixels_.width();
        if (!pixels_.more(d, (y_ + 1) * w)) return false;
        std::memcpy(row, pixels_.at(y_ * w), w * 4);
        for (size_t i = changes_.size(); i-- > 0;) changes_[i].undo(row, y_);
        ++y_;
        return true;
    }

private:
    Coded pixels_;
    std::vector<Change> changes_;
    size_t y_ = 0;
};

bool Lossless::open(Bytes d, Bits b, size_t w, size_t h) {
    uint32_t seen = 0;
    for (;;) {
        b.fill(d);
        if (b.take(1) == 0) break;
        const uint32_t kind = b.take(2);
        if (seen >> kind & 1) return false;
        seen |= 1u << kind;
        if (kind == 2) {
            changes_.push_back({Change::Green, w});
        } else if (kind == 3) {
            const size_t count = b.take(8) + 1;
            Change c{Change::List, w};
            if (!read_all(d, b, count, 1, c.table)) return false;
            c.table.resize(count);
            for (size_t i = 1; i < count; ++i) c.table[i] = add_pixels(c.table[i], c.table[i - 1]);
            c.shift = count <= 2 ? 3 : count <= 4 ? 2 : count <= 16 ? 1 : 0;
            w = tiles_across(w, c.shift);
            changes_.push_back(std::move(c));
        } else {
            Change c{kind == 0 ? Change::Guess : Change::Share, w, b.take(3) + 2};
            if (!read_all(d, b, tiles_across(w, c.shift), tiles_across(h, c.shift), c.table)) return false;
            if (kind == 0) c.above.resize(w + 1);
            changes_.push_back(std::move(c));
        }
    }
    return pixels_.open(d, b, w, h, true);
}

// What the lossless format works in: the pixels it may still refer to, and the pictures that steer it.
size_t lossless_work(size_t w, size_t h) { return std::min(w * h, REACH * 2 + w * 2) * 4 + w * h / 4; }

Still lossless(Bytes d, const Wish& wish) {
    if (d.size() < 5 || d[0] != 0x2f) refuse(Fault::Damaged);
    const uint32_t size = le32(&d[1]);
    const uint32_t w = (size & 0x3fff) + 1, h = (size >> 14 & 0x3fff) + 1;
    const uint32_t solid = size >> 28 & 1 ? 0 : 0xff00'0000;
    const size_t work = lossless_work(w, h);
    if (work > wish.memory) refuse(Fault::TooBig, w, h);
    // Before the rest, so that a size too large is refused before anything is taken for it.
    Canvas c(w, h, wish.side(w, h), wish.memory - work);
    Lossless z;
    if (!z.open(d, Bits{5}, w, h)) refuse(Fault::Damaged);
    std::vector<Pixel> row(size_t{w} + 8);
    for (size_t y = 0; y < h && z.next(d, row.data()); ++y) {
        uint8_t* const to = c.row();
        for (size_t x = 0; x < w; ++x) {
            const Pixel p = row[x];
            store_raw(to + x * 4, (p & 0xff00'ff00) | (p >> 16 & 255) | (p & 255) << 16 | solid);
        }
        c.next();
    }
    return c.finish();
}

// How solid each pixel of a lossy picture is.
std::vector<uint8_t> alpha_of(Bytes d, size_t w, size_t h) {
    std::vector<uint8_t> out(w * h, uint8_t{255});
    const Bytes body = d.subspan(1);
    if ((d[0] & 3) == 0) {
        if (body.size() < w * h) return out;
        std::memcpy(out.data(), body.data(), w * h);
    } else {
        Lossless z;
        if (!z.open(body, Bits{}, w, h)) return out;
        std::vector<Pixel> row(w + 8);
        for (size_t y = 0; y < h && z.next(body, row.data()); ++y) for (size_t x = 0; x < w; ++x) out[y * w + x] = static_cast<uint8_t>(row[x] >> 8);
    }
    const uint32_t filter = d[0] >> 2 & 3;
    if (filter == 0) return out;
    for (size_t y = 0; y < h; ++y) {
        uint8_t* const row = &out[y * w];
        const uint8_t* const above = y > 0 ? row - w : nullptr;
        for (size_t x = 0; x < w; ++x) {
            if (x == 0 && y == 0) continue;
            // The top row looks left and the left column looks up, whatever the filter.
            row[x] = static_cast<uint8_t>(row[x] + (y == 0 || (filter == 1 && x > 0) ? row[x - 1] : x == 0 || filter == 2 ? above[x] : clamp_byte(row[x - 1] + above[x] - above[x - 1])));
        }
    }
    return out;
}

// One opaque row in the colours of libwebp. Up to 32 bytes past the end are written.
void lossy_row(const uint8_t* ys, const int16_t* us, const int16_t* vs, uint8_t* out, size_t w) {
    const auto times = [](__m128i v, int k) { return _mm_mulhi_epu16(_mm_slli_epi16(v, 8), _mm_set1_epi16(static_cast<int16_t>(k))); };
    const auto plus = [](int k) { return _mm_set1_epi16(static_cast<int16_t>(k)); };
    for (size_t x = 0; x < w; x += 8) {
        const __m128i y = times(_mm_cvtepu8_epi16(load_8(ys + x)), 19077), u = load_16(us + x), v = load_16(vs + x);
        const __m128i r = _mm_srai_epi16(_mm_add_epi16(_mm_sub_epi16(y, plus(14234)), times(v, 26149)), 6);
        const __m128i g = _mm_srai_epi16(_mm_sub_epi16(_mm_add_epi16(y, plus(8708)), _mm_add_epi16(times(u, 6419), times(v, 13320))), 6);
        const __m128i b = _mm_srli_epi16(_mm_subs_epu16(_mm_adds_epu16(times(u, 33050), y), plus(17685)), 6);
        const __m128i rg = _mm_unpacklo_epi8(_mm_packus_epi16(r, r), _mm_packus_epi16(g, g));
        const __m128i ba = _mm_unpacklo_epi8(_mm_packus_epi16(b, b), _mm_set1_epi8(-1));
        store_16(out + x * 4, _mm_unpacklo_epi16(rg, ba));
        store_16(out + x * 4 + 16, _mm_unpackhi_epi16(rg, ba));
    }
}

struct Vp8 {
    vpx_codec_ctx_t at = {};
    bool good = false;
    Vp8() {
        const vpx_codec_dec_cfg_t one{1, 0, 0};
        good = vpx_codec_dec_init(&at, vpx_codec_vp8_dx(), &one, 0) == VPX_CODEC_OK;
    }
    ~Vp8() { if (good) vpx_codec_destroy(&at); }
    Vp8(const Vp8&) = delete;
};

// `whole` is how long the picture says it is. What is missing at the end is taken for zeros, so that the rows before it are there.
Still lossy(Bytes d, size_t whole, Bytes alpha, const Wish& wish) {
    if (d.size() < 10 || (d[0] & 1) != 0 || d[3] != 0x9d || d[4] != 0x01 || d[5] != 0x2a) refuse(Fault::Damaged);
    const size_t w = le16(&d[6]) & 0x3fff, h = le16(&d[8]) & 0x3fff;
    if (w == 0 || h == 0) refuse(Fault::Damaged);
    // libvpx keeps four pictures.
    const size_t work = (w + 80) * (h + 80) * 6 + (alpha.empty() ? 0 : w * h + lossless_work(w, h));
    if (work > wish.memory) refuse(Fault::TooBig, w, h);
    Canvas c(w, h, wish.side(static_cast<uint32_t>(w), static_cast<uint32_t>(h)), wish.memory - work);
    std::vector<uint8_t> padded;
    if (whole > d.size()) {
        padded.assign(d.begin(), d.end());
        padded.resize(std::min(whole, d.size() + (size_t{1} << 24)));
        d = padded;
    }
    Vp8 v;
    if (!v.good || vpx_codec_decode(&v.at, d.data(), static_cast<unsigned>(d.size()), nullptr, 0) != VPX_CODEC_OK) refuse(Fault::Damaged);
    vpx_codec_iter_t iter = nullptr;
    const vpx_image_t* const p = vpx_codec_get_frame(&v.at, &iter);
    if (!p || p->fmt != VPX_IMG_FMT_I420 || p->d_w != w || p->d_h != h) refuse(Fault::Damaged);
    std::vector<uint8_t> cover;
    if (!alpha.empty()) cover = alpha_of(alpha, w, h);
    std::vector<int16_t> line(w + 48), us(w + 48), vs(w + 48);
    const size_t wide = (w + 1) / 2, tall = (h + 1) / 2;
    for (size_t y = 0; y < h; ++y) {
        const size_t near_by = y / 2, far_off = y & 1 ? std::min(near_by + 1, tall - 1) : near_by > 0 ? near_by - 1 : 0;
        const auto smooth = [&](int plane, int16_t* to) {
            const uint8_t* const from = p->planes[plane];
            const auto stride = static_cast<size_t>(p->stride[plane]);
            blend_rows(from + near_by * stride, from + far_off * stride, wide, line.data());
            widen_row(wide, line.data(), to, 8, 8, 4);
        };
        smooth(VPX_PLANE_U, us.data());
        smooth(VPX_PLANE_V, vs.data());
        uint8_t* const to = c.row();
        lossy_row(p->planes[VPX_PLANE_Y] + y * static_cast<size_t>(p->stride[VPX_PLANE_Y]), us.data(), vs.data(), to, w);
        if (!cover.empty()) for (size_t x = 0; x < w; ++x) to[x * 4 + 3] = cover[y * w + x];
        c.next();
    }
    return c.finish();
}

}  // namespace

Still webp(Bytes d, const Wish& wish) {
    Bytes alpha;
    std::optional<Still> picture;
    uint32_t way = 1;
    for (size_t at = 12; at + 8 <= d.size();) {
        const uint32_t kind = be32(&d[at]);
        const size_t from = at + 8, size = le32(&d[at + 4]);
        const Bytes body = d.subspan(from, std::min(size, d.size() - from));
        at = from + size + (size & 1);
        if (kind == 0x4558'4946) {  // EXIF
            way = exif_orientation(body);
        } else if (picture) {
        } else if (kind == 0x414e'4d46) {  // ANMF: a frame's place and time, then its own chunks
            at = from + 16;
        } else if (kind == 0x414c'5048) {  // ALPH
            alpha = body;
        } else if (kind == 0x5650'3820) {  // VP8
            picture = lossy(body, size, alpha, wish);
        } else if (kind == 0x5650'384c) {  // VP8L
            picture = lossless(body, wish);
        }
    }
    if (!picture) refuse(Fault::Damaged);
    return upright(std::move(*picture), way);
}

}  // namespace media
