// Draws the steps of a drawing into memory: letters as DirectWrite shapes them, corners, lines and pictures by hand. All of it on the
// thread that asks. Direct2D would look the same, but spreads even a word over a dozen threads and takes far longer to begin than to draw.
#include <Windows.h>
#include <dwrite_3.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "menu/ui.h"

namespace menu::ui {

namespace {

constexpr int SUB = 16;

int byte_of(float x) { return static_cast<int>(std::lround(std::clamp(x, 0.0f, 1.0f) * 255)); }

struct Paint {
    int r, g, b;
    float a;
    std::uint32_t whole;
    explicit Paint(const Color& c) : r(byte_of(c.r)), g(byte_of(c.g)), b(byte_of(c.b)), a(std::clamp(c.a, 0.0f, 1.0f)), whole(static_cast<std::uint32_t>(r << 16 | g << 8 | b)) {}
};

int mix(int base, int top, int a) { return base + ((top - base) * a + (top >= base ? 127 : -127)) / 255; }

void blend(std::uint32_t& to, int r, int g, int b, int ar, int ag, int ab) {
    const int tr = static_cast<int>(to >> 16 & 255), tg = static_cast<int>(to >> 8 & 255), tb = static_cast<int>(to & 255);
    to = static_cast<std::uint32_t>(mix(tr, r, ar) << 16 | mix(tg, g, ag) << 8 | mix(tb, b, ab));
}

class Pen {
public:
    Pen(const Canvas& c, const Pixels& clip) : c_(c), clip_(clip) {}

    std::uint32_t* row(int y) const { return c_.bits + static_cast<std::ptrdiff_t>(y - c_.part.t) * (c_.part.r - c_.part.l) - c_.part.l; }
    const Pixels& clip() const { return clip_; }

    // Pixels from x0 up to x1 of a row, all covered as much.
    void run(int y, int x0, int x1, float cover, const Paint& p) const {
        x0 = std::max(x0, clip_.l), x1 = std::min(x1, clip_.r);
        const int a = byte_of(cover * p.a);
        if (x0 >= x1 || a == 0) return;
        std::uint32_t* to = row(y);
        if (a == 255) std::fill(to + x0, to + x1, p.whole);
        else
            for (int x = x0; x < x1; ++x) blend(to[x], p.r, p.g, p.b, a, a, a);
    }

    // From one place to another in a row, with the pixels at its ends covered in part.
    void span(int y, float l, float r, float cover, const Paint& p) const {
        if (r <= l) return;
        const int x0 = static_cast<int>(std::floor(l)), x1 = static_cast<int>(std::floor(r));
        if (x0 == x1) return run(y, x0, x0 + 1, (r - l) * cover, p);
        const float first = static_cast<float>(x0 + 1) - l;
        run(y, x0, x0 + 1, first * cover, p);
        run(y, x0 + 1, x1, cover, p);
        run(y, x1, x1 + 1, (r - static_cast<float>(x1)) * cover, p);
    }

private:
    const Canvas& c_;
    Pixels clip_;
};

struct Round {
    float l, t, r, b, radius;
    // Where the shape begins and ends at a height; nothing if it is not there.
    bool at(float y, float& x0, float& x1) const {
        if (y < t || y >= b || r <= l) return false;
        const float d = y < t + radius ? t + radius - y : y > b - radius ? y - (b - radius) : 0;
        const float in = d > 0 ? radius - std::sqrt(std::max(radius * radius - d * d, 0.0f)) : 0;
        x0 = l + in, x1 = r - in;
        return x1 > x0;
    }
};

// A shape with round corners, without what `inner` takes out of it.
void shape(const Pen& pen, const Round& o, const Round* inner, const Paint& p, std::vector<float>& sums) {
    const Pixels& clip = pen.clip();
    const int y0 = std::max(static_cast<int>(std::floor(o.t)), clip.t), y1 = std::min(static_cast<int>(std::ceil(o.b)), clip.b);
    // Rows in which nothing changes from top to bottom, and columns between the corners.
    const float hard = inner ? std::max(inner->t + inner->radius, o.t + o.radius) : o.t + o.radius;
    const float soft = inner ? std::min(inner->b - inner->radius, o.b - o.radius) : o.b - o.radius;
    const float corner = std::max(o.radius, inner ? inner->l - o.l + inner->radius : 0.0f);
    const int left = static_cast<int>(std::floor(o.l)), mid0 = static_cast<int>(std::ceil(o.l + corner)) + 1, mid1 = std::max(static_cast<int>(std::floor(o.r - corner)) - 1, mid0), right = static_cast<int>(std::floor(o.r)) + 2;
    for (int y = y0; y < y1; ++y) {
        const float top = static_cast<float>(y);
        if (top >= hard && top + 1 <= soft) {
            if (!inner) pen.span(y, o.l, o.r, 1, p);
            else pen.span(y, o.l, inner->l, 1, p), pen.span(y, inner->r, o.r, 1, p);
            continue;
        }
        // How much is covered, as steps from one pixel to the next.
        sums.assign(static_cast<size_t>(right - left + 2), 0);
        const auto add = [&](float x0, float x1, float much) {
            const auto edge = [&](float x, float m) {
                const float w = std::floor(x), f = x - w;
                const size_t i = static_cast<size_t>(static_cast<int>(w) - left);
                sums[i] += m * (1 - f);
                sums[i + 1] += m * f;
            };
            edge(x0, much), edge(x1, -much);
        };
        for (int i = 0; i < SUB; ++i) {
            const float at = top + (static_cast<float>(i) + 0.5f) / SUB;
            float a = 0, b = 0;
            if (o.at(at, a, b)) add(a, b, 1.0f / SUB);
            if (inner && inner->at(at, a, b)) add(a, b, -1.0f / SUB);
        }
        float cover = 0;
        for (int x = left; x < right; ++x) {
            cover += sums[static_cast<size_t>(x - left)];
            if (x == mid0 && mid1 > mid0) {
                pen.run(y, mid0, mid1, cover, p);
                for (++x; x < mid1; ++x) cover += sums[static_cast<size_t>(x - left)];
                cover += sums[static_cast<size_t>(x - left)];
            }
            pen.run(y, x, x + 1, cover, p);
        }
    }
}

// A picture stretched to a place, from the four pixels around each point.
void picture(const Pen& pen, const Picture& p, const Round& at) {
    const Pixels& clip = pen.clip();
    const int x0 = std::max(static_cast<int>(std::floor(at.l)), clip.l), x1 = std::min(static_cast<int>(std::ceil(at.r)), clip.r);
    const int y0 = std::max(static_cast<int>(std::floor(at.t)), clip.t), y1 = std::min(static_cast<int>(std::ceil(at.b)), clip.b);
    if (x0 >= x1 || y0 >= y1) return;
    const auto place = [](int i, float from, float to, std::uint32_t n, int& a, int& b, int& f) {
        const float u = std::clamp((static_cast<float>(i) + 0.5f - from) / (to - from) * static_cast<float>(n) - 0.5f, 0.0f, static_cast<float>(n - 1));
        a = static_cast<int>(u);
        b = std::min(a + 1, static_cast<int>(n) - 1);
        f = static_cast<int>((u - static_cast<float>(a)) * 256);
    };
    struct Column {
        int a, b, f;
        float cover;
    };
    const auto part = [](int i, float from, float to) { return std::clamp(std::min(static_cast<float>(i + 1), to) - std::max(static_cast<float>(i), from), 0.0f, 1.0f); };
    std::vector<Column> columns(static_cast<size_t>(x1 - x0));
    for (int x = x0; x < x1; ++x) {
        Column& c = columns[static_cast<size_t>(x - x0)];
        place(x, at.l, at.r, p.w, c.a, c.b, c.f);
        c.a *= 4, c.b *= 4;
        c.cover = part(x, at.l, at.r);
    }
    for (int y = y0; y < y1; ++y) {
        int a = 0, b = 0, f = 0;
        place(y, at.t, at.b, p.h, a, b, f);
        const std::uint8_t *u = p.rgba->data() + static_cast<size_t>(a) * p.w * 4, *v = p.rgba->data() + static_cast<size_t>(b) * p.w * 4;
        const float high = part(y, at.t, at.b);
        std::uint32_t* to = pen.row(y) + x0;
        for (const Column& c : columns) {
            int got[4];
            const auto one = [&](int i) { return ((u[c.a + i] * (256 - c.f) + u[c.b + i] * c.f) * (256 - f) + (v[c.a + i] * (256 - c.f) + v[c.b + i] * c.f) * f + 32768) >> 16; };
            for (int i = 0; i < 4; ++i) got[i] = one(i);
            const int cover = static_cast<int>(std::lround(static_cast<float>(got[3]) * high * c.cover));
            blend(*to++, got[0], got[1], got[2], cover, cover, cover);
        }
    }
}

// How strongly thin parts of a letter are drawn, by the gamma that Windows is set to: the numbers DirectWrite's own shaders use.
std::array<std::uint8_t, 256> strengths(float gamma, int channel) {
    static constexpr float RATIOS[13][4] = {{0, 0, 0, 0},
                                            {0.0166f, -0.0807f, 0.2227f, -0.0751f},
                                            {0.0350f, -0.1760f, 0.4325f, -0.1370f},
                                            {0.0543f, -0.2821f, 0.6302f, -0.1876f},
                                            {0.0739f, -0.3963f, 0.8167f, -0.2287f},
                                            {0.0933f, -0.5161f, 0.9926f, -0.2616f},
                                            {0.1121f, -0.6395f, 1.1588f, -0.2877f},
                                            {0.1300f, -0.7649f, 1.3159f, -0.3080f},
                                            {0.1469f, -0.8911f, 1.4644f, -0.3234f},
                                            {0.1627f, -1.0170f, 1.6051f, -0.3347f},
                                            {0.1773f, -1.1420f, 1.7385f, -0.3426f},
                                            {0.1908f, -1.2652f, 1.8650f, -0.3476f},
                                            {0.2031f, -1.3864f, 1.9851f, -0.3501f}};
    const float* g = RATIOS[std::clamp(static_cast<int>(std::lround(gamma * 10)) - 10, 0, 12)];
    const float n13 = 65536.0f / (255 * 255), n24 = 256.0f / 255, f = static_cast<float>(channel) / 255;
    std::array<std::uint8_t, 256> all{};
    for (int i = 0; i < 256; ++i) {
        const float a = static_cast<float>(i) / 255;
        all[static_cast<size_t>(i)] = static_cast<std::uint8_t>(byte_of(a + a * (1 - a) * ((g[0] * n13 * f + g[1] * n24) * a + (g[2] * n13 * f + g[3] * n24))));
    }
    return all;
}

}  // namespace

void ink(const Drawing& d, Texts& texts, const Canvas& to, float scale, bool clear) {
    std::vector<float> sums;
    const auto px = [&](float x) { return static_cast<int>(std::lround(x * scale)); };
    Color last{-1, 0, 0, 0};
    std::array<std::uint8_t, 256> strong[3];
    // What lies under something that covers all of the part is not seen.
    size_t first = d.steps.size();
    while (first > 0 && !(d.steps[first - 1].kind == Drawing::Step::Kind::Fill && covers(d.steps[first - 1], to.part))) --first;
    for (size_t i = first > 0 ? first - 1 : 0; i < d.steps.size(); ++i) {
        const Drawing::Step& s = d.steps[i];
        Pixels clip = s.marks.cut(to.part);
        if (s.clip.w >= 0) clip = clip.cut({px(s.clip.x), px(s.clip.y), px(s.clip.right()), px(s.clip.bottom())});
        if (clip.empty()) continue;
        const Pen pen(to, clip);
        const Rect& r = s.at;
        const Round at{r.x * scale, r.y * scale, r.right() * scale, r.bottom() * scale, std::min(s.radius, std::min(r.w, r.h) / 2) * scale};
        const Paint p(s.color);
        if (s.kind == Drawing::Step::Kind::Picture) {
            picture(pen, s.picture, at);
        } else if (s.kind == Drawing::Step::Kind::Stroke) {
            const float w = s.w * scale / 2;
            const Round out{at.l - w, at.t - w, at.r + w, at.b + w, at.radius > 0 ? at.radius + w : 0}, in{at.l + w, at.t + w, at.r - w, at.b - w, std::max(at.radius - w, 0.0f)};
            shape(pen, out, &in, p, sums);
        } else if (s.kind == Drawing::Step::Kind::Fill) {
            if (s.radius > 0 || r.h >= 2) {
                shape(pen, at, nullptr, p, sums);
            } else {
                // Thin lines are as thick everywhere.
                const int top = px(r.y), high = std::max(px(r.h), 1);
                for (int y = std::max(top, clip.t); y < std::min(top + high, clip.b); ++y) pen.span(y, at.l, at.r, 1, p);
            }
        } else {
            if (s.color.r != last.r || s.color.g != last.g || s.color.b != last.b) {
                last = s.color;
                const float gamma = clear ? texts.gamma() : 1.0f;
                strong[0] = strengths(gamma, p.r), strong[1] = strengths(gamma, p.g), strong[2] = strengths(gamma, p.b);
            }
            const int a = byte_of(p.a);
            for (const Texts::Letter& l : texts.letters(std::string_view(d.bytes).substr(s.text, s.text_n), s.font, s.wrap || s.cut ? r.w : -1, s.cut)) {
                // Quarters of a pixel sideways, whole ones upright.
                const int quarters = static_cast<int>(std::floor((r.x + l.x) * scale * 4)), y0 = static_cast<int>(std::lround((r.y + l.y) * scale));
                const int x0 = quarters >> 2;
                if (y0 + static_cast<int>(l.em * scale * 2) < clip.t || y0 - static_cast<int>(l.em * scale * 2) > clip.b) continue;
                const Texts::Mask& m = texts.mask(l, scale, quarters & 3, clear);
                const int fx = std::max(x0 + m.x, clip.l), tx = std::min(x0 + m.x + m.w, clip.r);
                for (int y = std::max(y0 + m.y, clip.t); y < std::min(y0 + m.y + m.h, clip.b); ++y) {
                    const int deep = clear ? 3 : 1;
                    const std::uint8_t* from = m.cover.data() + (static_cast<size_t>(y - y0 - m.y) * static_cast<size_t>(m.w) + static_cast<size_t>(std::max(fx - x0 - m.x, 0))) * static_cast<size_t>(deep);
                    std::uint32_t* out = pen.row(y);
                    for (int x = fx; x < tx; ++x, from += deep) {
                        const int c0 = from[0], c1 = clear ? from[1] : c0, c2 = clear ? from[2] : c0;
                        if ((c0 | c1 | c2) == 0) continue;
                        const auto got = [&](int i, int c) { return a == 255 ? strong[i][static_cast<size_t>(c)] : strong[i][static_cast<size_t>(c)] * a / 255; };
                        blend(out[x], p.r, p.g, p.b, got(0, c0), got(1, c1), got(2, c2));
                    }
                }
            }
        }
    }
}

}  // namespace menu::ui
