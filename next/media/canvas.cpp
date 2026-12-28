#include "media/parts.h"

namespace media {

namespace {

constexpr size_t MAX_PIXELS = 67'108'864;
// Longest row worth decoding.
constexpr size_t WIDEST = 16'777'216;

size_t part(size_t n, size_t to, size_t of) { return std::max<size_t>((n * to + of / 2) / of, 1); }

bool solid(const uint8_t* row, size_t w) {
    __m128i all = _mm_set1_epi32(-1);
    size_t x = 0;
    for (; x + 4 <= w; x += 4) all = _mm_and_si128(all, load_16(row + x * 4));
    uint32_t rest = 0xffff'ffff;
    for (; x < w; ++x) rest &= le32(row + x * 4);
    return rest >> 24 == 255 && (_mm_movemask_epi8(_mm_cmpeq_epi8(all, _mm_set1_epi8(-1))) & 0x8888) == 0x8888;
}

// A row without transparency, in whole numbers.
void squeeze_solid(const uint8_t* row, float* line, size_t w, size_t out_w) {
    size_t x = 0;
    // What is left of pixel `x`.
    size_t left = out_w;
    for (size_t o = 0; o < out_w; ++o) {
        size_t room = w;
        uint64_t r = 0, g = 0, b = 0;
        const auto add = [&](size_t take) {
            const uint32_t p = le32(row + x * 4);
            r += (p & 255) * take;
            g += (p >> 8 & 255) * take;
            b += (p >> 16 & 255) * take;
        };
        if (left < out_w || room < out_w) {
            const size_t take = std::min(left, room);
            add(take);
            room -= take;
            left -= take;
            if (left == 0) ++x, left = out_w;
        }
        const size_t full = room / out_w;
        // Red and blue in one, green in the other.
        uint64_t some = 0, others = 0;
        for (size_t k = x; k < x + full; ++k) {
            const uint64_t p = le32(row + k * 4);
            some += (p & 255) | (p & 0xff'0000) << 16;
            others += p >> 8 & 255;
        }
        x += full;
        room -= full * out_w;
        r += (some & 0xffff'ffff) * out_w;
        b += (some >> 32) * out_w;
        g += others * out_w;
        if (room > 0 && x < w) {
            add(room);
            left = out_w - room;
        }
        // Weighted by an alpha of 255, as the other way has it.
        line[o * 4] = static_cast<float>(r) * 255.0f;
        line[o * 4 + 1] = static_cast<float>(g) * 255.0f;
        line[o * 4 + 2] = static_cast<float>(b) * 255.0f;
        line[o * 4 + 3] = static_cast<float>(w) * 255.0f;
    }
}

// Averages a row down to `line`, in units where one output pixel is `w` wide and one input pixel `out_w`. Colour is weighted by
// alpha, so that what is invisible does not bleed.
void squeeze(const uint8_t* row, float* line, size_t w, size_t out_w) {
    if (solid(row, w)) return squeeze_solid(row, line, w, out_w);
    const auto unit = static_cast<float>(out_w);
    const __m128 whole = _mm_set1_ps(1);
    size_t x = 0;
    float left = unit;
    for (size_t o = 0; o < out_w; ++o) {
        auto room = static_cast<float>(w);
        __m128 sum = _mm_setzero_ps();
        while (room > 0 && x < w) {
            const float take = left < room ? left : room;
            const __m128 c = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(le32(row + x * 4)))));
            const __m128 a = _mm_shuffle_ps(c, c, 0xff);
            // Red, green and blue times alpha, and alpha itself.
            sum = _mm_add_ps(sum, _mm_mul_ps(_mm_mul_ps(_mm_blend_ps(c, whole, 8), a), _mm_set1_ps(take)));
            room -= take;
            left -= take;
            if (left <= 0) ++x, left = unit;
        }
        _mm_storeu_ps(line + o * 4, sum);
    }
}

void pour(float* sums, const float* line, size_t count, float weight) {
    const __m128 by = _mm_set1_ps(weight);
    for (size_t i = 0; i < count; i += 4) _mm_storeu_ps(sums + i, _mm_add_ps(_mm_loadu_ps(sums + i), _mm_mul_ps(_mm_loadu_ps(line + i), by)));
}

void emit(uint8_t* out, const float* sums, size_t pixels, float area) {
    const __m128 half = _mm_set1_ps(0.5f);
    for (size_t i = 0; i < pixels; ++i) {
        const float a = sums[i * 4 + 3];
        const __m128 by = _mm_set1_ps(a > 0 ? 1.0f / a : 0.0f);
        const __m128 c = _mm_blend_ps(_mm_mul_ps(_mm_loadu_ps(sums + i * 4), by), _mm_set1_ps(a / area), 8);
        const __m128i v = _mm_cvttps_epi32(_mm_add_ps(c, half));
        store_raw(out + i * 4, _mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(v, v), v)));
    }
}

// Pours row `y` of `h`, which covers `to_h` of the `h` units each output row needs, and may straddle two of them. True if it
// finished one, which is in `out` then.
bool add_row(size_t y, size_t w, size_t h, size_t to_h, const float* line, std::span<float> sums, uint8_t* out) {
    const size_t start = y * to_h, edge = (start / h + 1) * h, end = start + to_h;
    pour(sums.data(), line, sums.size(), static_cast<float>(std::min(end, edge) - start));
    if (end < edge) return false;
    emit(out, sums.data(), sums.size() / 4, static_cast<float>(h) * static_cast<float>(w));
    std::fill(sums.begin(), sums.end(), 0.0f);
    if (end > edge) pour(sums.data(), line, sums.size(), static_cast<float>(end - edge));
    return true;
}

}  // namespace

Size fitted(size_t w, size_t h, uint32_t max_side) {
    const size_t most = std::min(std::max(max_side, 1u), MAX_SIDE);
    const size_t across = std::max(w, h);
    const Size f = across <= most ? Size{w, h} : Size{part(w, most, across), part(h, most, across)};
    if (f.w * f.h <= MAX_PIXELS) return f;
    // Only near-square pictures of over 8192 a side come here.
    const size_t side = std::max(f.w, f.h);
    return {part(f.w, 8192, side), part(f.h, 8192, side)};
}

size_t spare_scale(size_t w, size_t h, uint32_t max_side) {
    const Size f = fitted(w, h, max_side);
    size_t s = 8;
    while (s > 1 && (w / s < f.w || h / s < f.h)) s /= 2;
    return s;
}

void shrink_whole(const uint8_t* rgba, size_t w, size_t h, uint8_t* out, Size to, float* line, float* sums) {
    std::fill_n(sums, to.w * 4, 0.0f);
    for (size_t y = 0; y < h; ++y) {
        squeeze(rgba + y * w * 4, line, w, to.w);
        if (add_row(y, w, h, to.h, line, {sums, to.w * 4}, out)) out += to.w * 4;
    }
}

Still shrink_whole(Still s, uint32_t max_side) {
    const Size to = fitted(s.width, s.height, max_side);
    if (to.w == s.width && to.h == s.height) return s;
    Buffer out(to.w * to.h * 4);
    std::vector<float> line(to.w * 4), sums(to.w * 4);
    shrink_whole(s.rgba.data(), s.width, s.height, out.data(), to, line.data(), sums.data());
    return {static_cast<uint32_t>(to.w), static_cast<uint32_t>(to.h), std::move(out)};
}

Canvas::Canvas(size_t w, size_t h, uint32_t max_side, size_t memory, uint32_t way) : w_(w), h_(h), way_(way) {
    if (w == 0 || h == 0) refuse(Fault::Damaged);
    if (w > WIDEST) refuse(Fault::TooBig, w, h);
    to_ = fitted(w, h, max_side);
    if (to_.w * to_.h * 4 + w * 4 > memory) refuse(Fault::TooBig, w, h);
    out_ = Buffer(to_.w * to_.h * 4 + 64);
    if (way > 1) band_ = Buffer(BAND * to_.w * 4 + 64);
    if (to_.w == w && to_.h == h) return;
    buf_ = Buffer(w * 4 + 64);
    line_.resize(to_.w * 4);
    sums_.resize(to_.w * 4);
}

void Canvas::finished() {
    ++done_;
    if (band_.empty() || (done_ % BAND != 0 && done_ != to_.h)) return;
    const size_t first = (done_ - 1) / BAND * BAND;
    turn_rows(band_.data(), first, done_ - first, to_.w, to_.h, way_, out_.data());
}

void Canvas::next() {
    if (y_ >= h_) return;
    if (buf_.empty()) {
        finished();
    } else {
        squeeze(buf_.data(), line_.data(), w_, to_.w);
        if (add_row(y_, w_, h_, to_.h, line_.data(), sums_, place())) finished();
    }
    ++y_;
}

Still Canvas::finish() {
    // The last output row may have had only some of what goes into it.
    if (!buf_.empty() && done_ < to_.h) {
        emit(place(), sums_.data(), to_.w, static_cast<float>(h_) * static_cast<float>(w_));
        finished();
    }
    if (band_.empty()) {
        if (done_ < to_.h) std::memset(place(), 0, (to_.h - done_) * to_.w * 4);
    } else {
        while (done_ < to_.h) std::memset(place(), 0, to_.w * 4), finished();
        if (way_ > 4) std::swap(to_.w, to_.h);
    }
    return {static_cast<uint32_t>(to_.w), static_cast<uint32_t>(to_.h), std::move(out_)};
}

}  // namespace media
