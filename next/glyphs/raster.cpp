#include <algorithm>
#include <cmath>
#include <limits>

#include "glyphs/face.h"

namespace glyphs {

Box fit(std::vector<Seg>& segs, double scale) {
    if (segs.empty()) return {};
    constexpr float far = std::numeric_limits<float>::infinity();
    P lo{far, far}, hi{-far, -far};
    const auto place = [&](P& p) {
        p.x = static_cast<float>(std::floor(static_cast<double>(p.x) * scale * 64.0 + 0.5) / 64.0);
        p.y = static_cast<float>(std::floor(-static_cast<double>(p.y) * scale * 64.0 + 0.5) / 64.0);
        // Not `min` and `max`, which would lose what is no number.
        if (!(p.x >= lo.x)) lo.x = p.x;
        if (!(p.y >= lo.y)) lo.y = p.y;
        if (!(p.x <= hi.x)) hi.x = p.x;
        if (!(p.y <= hi.y)) hi.y = p.y;
    };
    bool numbers = true;
    for (Seg& s : segs) {
        place(s.a);
        if (s.kind >= Seg::Quad) place(s.b);
        if (s.kind == Seg::Cubic) place(s.c);
        numbers = numbers && std::isfinite(s.a.x + s.a.y + s.b.x + s.b.y + s.c.x + s.c.y);
    }
    const float left = std::floor(lo.x), top = std::floor(lo.y), right = std::ceil(hi.x), bottom = std::ceil(hi.y);
    if (!numbers || !(right > left && bottom > top && right <= 32767 && bottom <= 32767 && left >= -32768 && top >= -32768)) return {};
    return {static_cast<std::int32_t>(left), static_cast<std::int32_t>(top), static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top)};
}

namespace {

// Adds one straight edge. Points lie in the picture, borders included; one worked out along a curve can come out a hair beyond.
void edge(float* cells, std::size_t row, std::size_t rows, P a, P b) {
    if (a.y == b.y) return;
    const bool down = a.y < b.y;
    const float sign = down ? 1.0f : -1.0f;
    const P top = down ? a : b, end = down ? b : a;
    const float slope = (end.x - top.x) / (end.y - top.y), width = static_cast<float>(row - 2);
    float x = std::min(std::max(top.x, 0.0f), width);
    const std::size_t to = std::min(static_cast<std::size_t>(std::max(std::ceil(end.y), 0.0f)), rows);
    for (std::size_t y = static_cast<std::size_t>(std::max(std::floor(top.y), 0.0f)); y < to; ++y) {
        const float dy = std::min(static_cast<float>(y + 1), end.y) - std::max(static_cast<float>(y), top.y);
        const float next = std::min(std::max(x + slope * dy, 0.0f), width), d = dy * sign;
        const float x0 = std::min(x, next), x1 = std::max(x, next);
        const float floor = std::floor(x0), ceil = std::ceil(x1);
        const std::size_t first = static_cast<std::size_t>(floor), last = static_cast<std::size_t>(ceil);
        float* const line = cells + y * row;
        if (last <= first + 1) {
            const float mean = 0.5f * (x + next) - floor;
            line[first] += d - d * mean;
            line[first + 1] += d * mean;
        } else {
            const float s = 1.0f / (x1 - x0), from = x0 - floor, into = x1 - ceil + 1.0f;
            const float head = 0.5f * s * (1.0f - from) * (1.0f - from), tail = 0.5f * s * into * into;
            line[first] += d * head;
            if (last == first + 2) {
                line[first + 1] += d * (1.0f - head - tail);
            } else {
                const float second = s * (1.5f - from);
                line[first + 1] += d * (second - head);
                for (std::size_t i = first + 2; i < last - 1; ++i) line[i] += d * s;
                const float done = second + static_cast<float>(last - first - 3) * s;
                line[last - 1] += d * (1.0f - done - tail);
            }
            line[last] += d * tail;
        }
        x = next;
    }
}

}  // namespace

std::vector<std::uint8_t> paint(std::span<const Seg> segs, const Box& box, std::uint32_t padding, std::vector<float>& cover) {
    if (!box.width || !box.height) return {};
    const std::size_t w = box.width, h = box.height, stride = w + 2 * std::size_t{padding};
    std::vector<std::uint8_t> out(stride * (h + 2 * std::size_t{padding}));
    // An edge on the right border still writes one cell past it.
    const std::size_t row = w + 2;
    if (cover.size() < row * h) cover.resize(row * h);
    float* const cells = cover.data();
    const P origin{static_cast<float>(box.left), static_cast<float>(box.top)};
    const auto here = [&](P p) { return P{p.x - origin.x, p.y - origin.y}; };
    P start, at;
    const auto to = [&](P p) {
        edge(cells, row, h, at, p);
        at = p;
    };
    for (const Seg& s : segs) {
        const P from = at;
        if (s.kind == Seg::Move) {
            to(start);
            start = at = here(s.a);
        } else if (s.kind == Seg::Line) {
            to(here(s.a));
        } else if (s.kind == Seg::Quad) {
            const P c = here(s.a), end = here(s.b);
            const float n = std::ceil(std::sqrt(std::hypot(at.x - 2.0f * c.x + end.x, at.y - 2.0f * c.y + end.y) * 2.5f)) + 1.0f;
            for (std::uint32_t i = 1; i < static_cast<std::uint32_t>(n); ++i) {
                const float t = static_cast<float>(i) / n, u = 1.0f - t;
                to({u * u * from.x + 2.0f * u * t * c.x + t * t * end.x, u * u * from.y + 2.0f * u * t * c.y + t * t * end.y});
            }
            to(end);
        } else {
            const P b = here(s.a), c = here(s.b), end = here(s.c);
            const float bend = std::max(std::hypot(at.x - 2.0f * b.x + c.x, at.y - 2.0f * b.y + c.y), std::hypot(b.x - 2.0f * c.x + end.x, b.y - 2.0f * c.y + end.y));
            const float n = std::ceil(std::sqrt(bend * 7.5f)) + 1.0f;
            for (std::uint32_t i = 1; i < static_cast<std::uint32_t>(n); ++i) {
                const float t = static_cast<float>(i) / n, u = 1.0f - t;
                to({u * u * (u * from.x + 3.0f * t * b.x) + t * t * (3.0f * u * c.x + t * end.x), u * u * (u * from.y + 3.0f * t * b.y) + t * t * (3.0f * u * c.y + t * end.y)});
            }
            to(end);
        }
    }
    to(start);
    for (std::size_t y = 0; y < h; ++y) {
        float* const line = cells + y * row;
        std::uint8_t* const pixels = out.data() + (y + padding) * stride + padding;
        float sum = 0;
        std::uint8_t shade = 0;
        for (std::size_t x = 0; x < w; ++x) {
            // Only a cell that an edge crossed can change the shade, and most are not.
            if (const float change = line[x]; change != 0) {
                sum += change;
                line[x] = 0;
                shade = static_cast<std::uint8_t>(std::min(std::fabs(sum), 1.0f) * 255.0f + 0.5f);
            }
            pixels[x] = shade;
        }
        line[w] = line[w + 1] = 0;
    }
    return out;
}

}  // namespace glyphs
