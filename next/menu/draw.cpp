// Texts and painting: the part of the toolkit that talks to DirectWrite and Direct2D.
#include <Windows.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite_3.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "menu/text.h"
#include "menu/ui.h"

namespace menu::ui {

namespace {

float light(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float dark(float l) { return l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1 / 2.4f) - 0.055f; }

D2D1_RECT_F rect_of(const Rect& r) { return {r.x, r.y, r.right(), r.bottom()}; }

}  // namespace

Color over(Color base, Color top, float a) { return {base.r + (top.r - base.r) * a, base.g + (top.g - base.g) * a, base.b + (top.b - base.b) * a, base.a}; }
Color lit(Color base, Color top, float a) {
    const auto mix = [&](float x, float y) { return dark(light(x) * (1 - a) + light(y) * a); };
    return {mix(base.r, top.r), mix(base.g, top.g), mix(base.b, top.b), base.a};
}

Texts::Texts() {
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(factory_.out()));
    if (!factory_) return;
    // No contrast or gamma of its own: letters are as strong as they are thick.
    factory_->CreateCustomRenderingParams(1.0f, 0.0f, 0.0f, DWRITE_PIXEL_GEOMETRY_FLAT, DWRITE_RENDERING_MODE_CLEARTYPE_NATURAL_SYMMETRIC, plain_.out());
    Com<IDWriteFactory6> six;
    if (SUCCEEDED(factory_->QueryInterface(six.out()))) {
        Com<IDWriteFontCollection2> all;
        UINT32 at = 0;
        BOOL there = FALSE;
        if (SUCCEEDED(six->GetSystemFontCollection(FALSE, DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC, all.out())) && SUCCEEDED(all->FindFamilyName(L"Segoe UI Variable", &at, &there)) && there)
            all->QueryInterface(variable_.out());
    }
}
Texts::~Texts() = default;

IDWriteRenderingParams* Texts::clear() {
    if (clear_) return clear_.get();
    UINT contrast = 1400, order = FE_FONTSMOOTHINGORIENTATIONRGB;
    SystemParametersInfoW(SPI_GETFONTSMOOTHINGCONTRAST, 0, &contrast, 0);
    SystemParametersInfoW(SPI_GETFONTSMOOTHINGORIENTATION, 0, &order, 0);
    factory_->CreateCustomRenderingParams(std::clamp(static_cast<float>(contrast) / 1000, 1.0f, 2.2f), 0.0f, 1.0f, order == FE_FONTSMOOTHINGORIENTATIONBGR ? DWRITE_PIXEL_GEOMETRY_BGR : DWRITE_PIXEL_GEOMETRY_RGB,
                                          DWRITE_RENDERING_MODE_CLEARTYPE_NATURAL_SYMMETRIC, clear_.out());
    return clear_.get();
}

Texts::Laid& Texts::laid(std::string_view text, const Font& font, float width, bool cut) {
    std::string key(12, '\0');
    const float numbers[2] = {width, font.size};
    std::memcpy(key.data(), numbers, 8);
    key[8] = static_cast<char>(font.face);
    key[9] = static_cast<char>(font.align);
    key[10] = cut;
    key += text;
    Laid& l = laid_[std::move(key)];
    l.used = turn_;
    if (l.layout) return l;

    Com<IDWriteTextFormat>& format = formats_[static_cast<std::uint32_t>(font.size * 64) << 2 | static_cast<std::uint32_t>(font.face)];
    if (!format) {
        const DWRITE_FONT_WEIGHT weight = font.face == Face::Medium ? DWRITE_FONT_WEIGHT_MEDIUM : font.face == Face::Semibold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        const bool mono = font.face == Face::Mono;
        Com<IDWriteFactory6> six;
        if (!mono && variable_ && SUCCEEDED(factory_->QueryInterface(six.out()))) {
            const float optical = font.size < 12 ? 8.0f : font.size < 20 ? 10.5f : 36.0f;
            const DWRITE_FONT_AXIS_VALUE axes[] = {{DWRITE_FONT_AXIS_TAG_WEIGHT, static_cast<float>(weight)}, {DWRITE_FONT_AXIS_TAG_OPTICAL_SIZE, optical}};
            Com<IDWriteTextFormat3> f;
            if (SUCCEEDED(six->CreateTextFormat(L"Segoe UI Variable", variable_.get(), axes, 2, font.size, L"en-us", f.out()))) f->QueryInterface(format.out());
        }
        if (!format) {
            BOOL there = FALSE;
            Com<IDWriteFontCollection> all;
            UINT32 at = 0;
            if (mono && SUCCEEDED(factory_->GetSystemFontCollection(all.out()))) all->FindFamilyName(L"Cascadia Mono", &at, &there);
            factory_->CreateTextFormat(mono ? (there ? L"Cascadia Mono" : L"Consolas") : L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, font.size, L"en-us", format.out());
        }
    }
    if (!format) return l;
    const std::wstring w = wide(text);
    const float most = width < 0 ? 1e6f : width;
    if (FAILED(factory_->CreateTextLayout(w.c_str(), static_cast<UINT32>(w.size()), format.get(), most, 1e6f, l.layout.out()))) return l;
    if (width < 0 || cut) l.layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (cut) {
        Com<IDWriteInlineObject> dots;
        factory_->CreateEllipsisTrimmingSign(format.get(), dots.out());
        const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        l.layout->SetTrimming(&trim, dots.get());
    }
    DWRITE_TEXT_METRICS m{};
    l.layout->GetMetrics(&m);
    std::vector<DWRITE_LINE_METRICS> lines(std::max(m.lineCount, 1u));
    UINT32 count = 0;
    l.layout->GetLineMetrics(lines.data(), m.lineCount, &count);
    l.size = {m.widthIncludingTrailingWhitespace, m.height, lines[0].baseline};
    return l;
}

IDWriteTextLayout* Texts::layout(std::string_view text, const Font& font, float width, bool cut) { return laid(text, font, width, cut).layout.get(); }
Metrics Texts::measure(std::string_view text, const Font& font, float width) { return laid(text, font, width, false).size; }

float Texts::x_of(std::string_view text, const Font& font, size_t at) {
    IDWriteTextLayout* l = layout(text, font, -1, false);
    float x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS m{};
    if (l) l->HitTestTextPosition(static_cast<UINT32>(wide(text.substr(0, at)).size()), FALSE, &x, &y, &m);
    return x;
}

size_t Texts::at_x(std::string_view text, const Font& font, float x) {
    IDWriteTextLayout* l = layout(text, font, -1, false);
    BOOL after = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    if (!l || FAILED(l->HitTestPoint(x, 1, &after, &inside, &m))) return text.size();
    const size_t to = m.textPosition + (after ? m.length : 0);
    const std::wstring w = wide(text);
    return std::min(narrow(std::wstring_view(w).substr(0, to)).size(), text.size());
}

float Texts::cell() {
    if (cell_ == 0) cell_ = measure("0000000000", {.size = 13, .face = Face::Mono}, -1).w / 10;
    return cell_ > 0 ? cell_ : 7.6f;
}

void Texts::sweep() {
    // Kept for a while, since most drawings are only of a part.
    if (++turn_ % 64 == 0) std::erase_if(laid_, [&](const auto& l) { return turn_ - l.second.used > 128; });
}

Pixels Pixels::cut(const Pixels& o) const { return {std::max(l, o.l), std::max(t, o.t), std::min(r, o.r), std::min(b, o.b)}; }
Pixels Pixels::with(const Pixels& o) const {
    if (empty()) return o;
    if (o.empty()) return *this;
    return {std::min(l, o.l), std::min(t, o.t), std::max(r, o.r), std::max(b, o.b)};
}

namespace {

std::int64_t area(const Pixels& p) { return p.empty() ? 0 : std::int64_t{p.r - p.l} * (p.b - p.t); }

struct Sum {
    std::uint64_t h = 0xcbf2'9ce4'8422'2325;
    void add(std::uint64_t x) { h = (h ^ x) * 0x9E37'79B1'85EB'CA87, h ^= h >> 29; }
    // Rounded, since the same place comes out a little different when a page is scrolled.
    void add(float x) { add(static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(x * 32 + 0.3f)))); }
    void add(const Color& c) { add(static_cast<std::uint64_t>(c.r * 255 + 0.5f) << 32 | static_cast<std::uint64_t>(c.g * 255 + 0.5f) << 16 | static_cast<std::uint64_t>(c.b * 255 + 0.5f)); }
    void add(const Rect& r, float down) { add(r.x), add(r.y + down), add(r.w), add(r.h); }
};

}  // namespace

Change change(const Drawing& from, const Drawing& to, const Pixels& all) {
    Change c;
    // Another page, or one that is so far away that nothing of it can stay.
    const bool same = from.page == to.page && from.view == to.view && std::abs(to.down - from.down) < std::max(to.view.b - to.view.t, 1);
    if (same) c.up = to.down - from.down;
    std::vector<Pixels>& parts = c.parts;
    const auto touch = [&](const Pixels& p) {
        const Pixels q = p.cut(all);
        if (!q.empty()) parts.push_back(q);
    };
    const Pixels& v = to.view;
    if (!same) touch(from.view), touch(v);
    if (c.up > 0) touch({v.l, v.b - c.up, v.r, v.b});
    if (c.up < 0) touch({v.l, v.t, v.r, v.t - c.up});
    // Everything that was not there before, or is not there any more. What moved with the page counts as where it is now.
    std::vector<std::pair<std::uint64_t, bool>> before, now;
    std::unordered_map<std::uint64_t, int> left;
    for (const Drawing::Step& s : from.steps) ++left[s.what];
    for (const Drawing::Step& s : to.steps)
        if (--left[s.what] < 0) touch(s.marks);
    for (const Drawing::Step& s : from.steps) {
        int& n = left[s.what];
        if (n <= 0) continue;
        --n;
        Pixels m = s.marks;
        if (c.up != 0 && s.moves) m = Pixels{m.l, m.t - c.up, m.r, m.b - c.up}.cut(v);
        touch(m);
    }
    // Few parts: two that are near each other are drawn as one.
    for (bool again = true; again;) {
        again = false;
        for (size_t i = 0; i < parts.size() && !again; ++i) {
            for (size_t j = i + 1; j < parts.size(); ++j) {
                const Pixels both = parts[i].with(parts[j]);
                if (area(both) > area(parts[i]) + area(parts[j]) + 6000 && parts.size() <= 12) continue;
                parts[i] = both;
                parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(j));
                again = true;
                break;
            }
        }
    }
    std::int64_t sum = 0;
    for (const Pixels& p : parts) sum += area(p);
    if (sum * 10 > area(all) * 7) return {0, {all}};
    return c;
}

// Whether the part is covered wholly by a step that is one plain colour there.
static bool covers(const Drawing::Step& s, const Pixels& p) {
    const Pixels& c = s.solid;
    if (p.l < c.l || p.t < c.t || p.r > c.r || p.b > c.b) return false;
    return s.corner == 0 || (p.l >= c.l + s.corner && p.r <= c.r - s.corner) || (p.t >= c.t + s.corner && p.b <= c.b - s.corner);
}

void take_apart(const Drawing& d, const Pixels& part, Pieces& into) {
    // Squares, each either plain or not. Larger ones draw too much around small things, smaller ones are more work to count.
    constexpr int SIDE = 24;
    const int w = (part.r - part.l + SIDE - 1) / SIDE, h = (part.b - part.t + SIDE - 1) / SIDE;
    if (w <= 0 || h <= 0) return;
    std::vector<std::uint8_t> busy(static_cast<size_t>(w) * static_cast<size_t>(h));
    std::vector<Pieces::Plain> plain;
    const auto square = [&](int x, int y) { return Pixels{part.l + x * SIDE, part.t + y * SIDE, std::min(part.l + (x + 1) * SIDE, part.r), std::min(part.t + (y + 1) * SIDE, part.b)}; };
    for (const Drawing::Step& s : d.steps) {
        const Pixels m = s.marks.cut(part);
        if (m.empty()) continue;
        const int x0 = (m.l - part.l) / SIDE, x1 = (m.r - part.l - 1) / SIDE, y0 = (m.t - part.t) / SIDE, y1 = (m.b - part.t - 1) / SIDE;
        const bool line = s.kind == Drawing::Step::Kind::Fill && s.solid.b - s.solid.t < 4 && !s.solid.empty();
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                std::uint8_t& is = busy[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
                const Pixels q = square(x, y);
                if (s.kind != Drawing::Step::Kind::Fill) is = 1;
                // Whatever was there is covered.
                else if (covers(s, q)) is = 0;
                else if (!line || q.l < s.solid.l || q.r > s.solid.r) is = 1;
            }
        }
        if (s.kind != Drawing::Step::Kind::Fill || s.solid.empty()) continue;
        const Pixels wide{s.solid.l, s.solid.t + s.corner, s.solid.r, s.solid.b - s.corner}, tall{s.solid.l + s.corner, s.solid.t, s.solid.r - s.corner, s.solid.b};
        if (const Pixels p = wide.cut(part); !p.empty()) plain.push_back({p, s.color});
        if (const Pixels p = tall.cut(part); s.corner > 0 && !p.empty()) plain.push_back({p, s.color});
    }
    // Rows of busy squares, and rows that are alike as one.
    std::vector<Pixels> open;
    for (int y = 0; y < h; ++y) {
        std::vector<Pixels> now;
        for (int x = 0; x < w; ++x) {
            if (!busy[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]) continue;
            Pixels run = square(x, y);
            int empty = 0;
            for (int i = x + 1; i < w && empty < 3; ++i) {
                if (busy[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(i)]) run.r = square(i, y).r, x = i, empty = 0;
                else ++empty;
            }
            now.push_back(run);
        }
        for (Pixels& run : now) {
            const auto above = std::find_if(open.begin(), open.end(), [&](const Pixels& o) { return o.b == run.t && std::abs(o.l - run.l) <= 2 * SIDE && std::abs(o.r - run.r) <= 2 * SIDE; });
            if (above == open.end()) continue;
            run = run.with(*above);
            open.erase(above);
        }
        into.drawn.insert(into.drawn.end(), open.begin(), open.end());
        open = std::move(now);
    }
    into.drawn.insert(into.drawn.end(), open.begin(), open.end());
    into.plain.insert(into.plain.end(), plain.begin(), plain.end());
}

Painter::Painter(Texts& t) : texts(t) {}
Painter::~Painter() = default;

void Painter::begin(float scale) {
    d_ = {};
    clips_.clear();
    scale_ = scale;
    down_ = 0;
    moves_ = false;
}

void Painter::push(const Rect& clip, Id page, float down) {
    clips_.push_back({clip, clips_.empty() ? clip : clip.cut(clips_.back().all), page != 0});
    if (page == 0) return;
    moves_ = true;
    down_ = down;
    const Rect& r = clips_.back().all;
    const auto px = [&](float x) { return static_cast<int>(std::lround(x * scale_)); };
    d_.page = page;
    d_.view = {px(r.x), px(r.y), px(r.right()), px(r.bottom())};
    d_.down = px(down);
}

void Painter::pop() {
    if (clips_.back().page) {
        moves_ = false;
        down_ = 0;
    }
    clips_.pop_back();
}

void Painter::add(Drawing::Step s, const Rect& marks) {
    const Rect m = clips_.empty() ? marks : marks.cut(clips_.back().all);
    if (m.w <= 0 || m.h <= 0) return;
    s.clip = {0, 0, -1, -1};
    if (!clips_.empty()) {
        const Rect& r = clips_.back().all;
        const auto whole = [&](float x) { return std::floor(x * scale_ + 0.501f) / scale_; };
        const float x = whole(r.x), y = whole(r.y + down_) - down_;
        s.clip = {x, y, whole(r.right()) - x, whole(r.bottom() + down_) - down_ - y};
    }
    // The pixels it touches, and one more for what is smoothed at its edge.
    s.marks = {static_cast<int>(std::floor(m.x * scale_)) - 1, static_cast<int>(std::floor(m.y * scale_)) - 1, static_cast<int>(std::ceil(m.right() * scale_)) + 1, static_cast<int>(std::ceil(m.bottom() * scale_)) + 1};
    s.moves = moves_;
    if (moves_) s.marks = s.marks.cut(d_.view);
    if (s.kind == Drawing::Step::Kind::Fill) {
        // Thin lines are whole pixels upright: see `draw`.
        const bool thin = s.at.h < 2 && s.radius == 0;
        const int top = static_cast<int>(std::lround(s.at.y * scale_));
        s.solid = {static_cast<int>(std::ceil(s.at.x * scale_)), thin ? top : static_cast<int>(std::ceil(s.at.y * scale_)), static_cast<int>(std::floor(s.at.right() * scale_)),
                   thin ? top + std::max(static_cast<int>(std::lround(s.at.h * scale_)), 1) : static_cast<int>(std::floor(s.at.bottom() * scale_))};
        s.corner = static_cast<int>(std::ceil(s.radius * scale_));
        if (s.clip.w >= 0) {
            const auto px = [&](float x) { return static_cast<int>(std::lround(x * scale_)); };
            const Pixels c{px(s.clip.x), px(s.clip.y), px(s.clip.right()), px(s.clip.bottom())};
            // Cut corners are not where they seem to be: only the middle is sure.
            if (s.corner > 0 && !(s.solid.cut(c) == s.solid)) s.solid = Pixels{s.solid.l, s.solid.t + s.corner, s.solid.r, s.solid.b - s.corner}, s.corner = 0;
            s.solid = s.solid.cut(c);
        }
        if (s.solid.r - s.solid.l < 2 * s.corner || s.solid.b - s.solid.t < 2 * s.corner) s.solid = {}, s.corner = 0;
    }
    Sum sum;
    sum.add(static_cast<std::uint64_t>(s.kind) | static_cast<std::uint64_t>(s.wrap) << 8 | static_cast<std::uint64_t>(s.cut) << 9 | static_cast<std::uint64_t>(s.font.face) << 16 | static_cast<std::uint64_t>(s.font.align) << 24 |
            static_cast<std::uint64_t>(moves_) << 32);
    sum.add(s.at, down_);
    // The edge of the page itself stays where it is, and what comes into view there is drawn anyway.
    if (!clips_.empty() && !clips_.back().page) sum.add(clips_.back().own, down_);
    sum.add(s.color);
    sum.add(s.radius), sum.add(s.w), sum.add(s.font.size);
    sum.add(s.picture.rev);
    for (const char c : std::string_view(d_.bytes).substr(s.text, s.text_n)) sum.add(static_cast<std::uint64_t>(static_cast<unsigned char>(c)));
    s.what = sum.h;
    d_.steps.push_back(s);
}

// A place in sixteenths of a pixel and a quarter of one more. Direct2D cuts to sixteenths, and on the edge between two the smallest error
// would tell a part from the whole.
Rect Painter::settled(const Rect& r) const {
    const auto at = [&](float x) { return (std::floor(x * scale_ * 16 + 0.51f) + 0.25f) / 16 / scale_; };
    const float x = at(r.x), y = at(r.y + down_) - down_;
    return {x, y, at(r.right()) - x, at(r.bottom() + down_) - down_ - y};
}

void Painter::fill(const Rect& r, float radius, Color c) {
    if (c.a <= 0 || r.w <= 0 || r.h <= 0) return;
    add({.kind = Drawing::Step::Kind::Fill, .color = c, .at = radius > 0 || r.h >= 2 ? settled(r) : r, .radius = std::min(radius, std::min(r.w, r.h) / 2)}, r);
}

void Painter::stroke(const Rect& r, float radius, float w, Color c) {
    if (c.a <= 0 || w <= 0) return;
    add({.kind = Drawing::Step::Kind::Stroke, .color = c, .at = settled(r.inset(w / 2)), .radius = std::max(std::min(radius, std::min(r.w, r.h) / 2) - w / 2, 0.0f), .w = w}, r);
}

void Painter::text(std::string_view s, const Font& font, const Rect& r, Color c, bool wrap, bool cut) {
    if (s.empty()) return;
    Drawing::Step step{.kind = Drawing::Step::Kind::Text, .wrap = wrap, .font = font, .color = c, .at = r, .text = static_cast<std::uint32_t>(d_.bytes.size()), .text_n = static_cast<std::uint32_t>(s.size())};
    float w = r.w, h = r.h;
    const Metrics m = texts.measure(s, font, wrap ? r.w : -1);
    if (!wrap) {
        step.cut = cut && m.w > r.w + 1 && r.w > 20;
        step.at.y = r.y + (r.h - m.h) / 2;
        if (!step.cut) {
            const float slack = std::max(r.w - m.w, 0.0f);
            step.at.x += font.align == Align::Center ? slack / 2 : font.align == Align::End ? slack : 0;
            step.at.w = w = m.w;
            step.font.align = Align::Start;
        }
        step.at.h = h = m.h;
    }
    // Letters stand on whole pixels. Which one is settled here, since halfway between two it would depend on the part that is drawn; the
    // little more keeps that so for the lines below.
    const float stand = std::floor((step.at.y + down_ + m.base) * scale_ + 0.501f) - std::round(down_ * scale_);
    step.at.y = (stand + 0.02f) / scale_ - m.base;
    step.at.x = (std::floor(step.at.x * scale_ * 16 + 0.51f) + 0.25f) / 16 / scale_;
    d_.bytes += s;
    // Letters may reach a little out of their box.
    add(step, Rect{step.at.x, step.at.y, w, h}.inset(-3));
}

void Painter::picture(const Picture& p, const Rect& r) {
    if (!p.rgba || p.w == 0 || p.h == 0 || p.rgba->size() < size_t{4} * p.w * p.h) return;
    add({.kind = Drawing::Step::Kind::Picture, .at = settled(r), .picture = p}, r);
}

void Painter::drop() {
    brush_.reset();
    pictures_.clear();
    to_ = nullptr;
}

void Painter::ink(Color c) {
    const D2D1_COLOR_F color{c.r, c.g, c.b, c.a};
    if (!brush_) to_->CreateSolidColorBrush(color, brush_.out());
    else brush_->SetColor(color);
}

void Painter::play(const Drawing& d, ID2D1RenderTarget* to, const Pixels& part) {
    if (to_ != to) drop();
    to_ = to;
    ++turn_;
    const Rect own{static_cast<float>(part.l) / scale_, static_cast<float>(part.t) / scale_, static_cast<float>(part.r - part.l) / scale_, static_cast<float>(part.b - part.t) / scale_};
    to->PushAxisAlignedClip(rect_of(own), D2D1_ANTIALIAS_MODE_ALIASED);
    Rect clip{};
    bool clipped = false;
    for (const Drawing::Step& s : d.steps) {
        if (s.marks.cut(part).empty()) continue;
        const bool wants = s.clip.w >= 0;
        if (wants != clipped || (wants && (s.clip.x != clip.x || s.clip.y != clip.y || s.clip.w != clip.w || s.clip.h != clip.h))) {
            if (clipped) to->PopAxisAlignedClip();
            clip = s.clip;
            clipped = wants;
            if (wants) to->PushAxisAlignedClip(rect_of(clip), D2D1_ANTIALIAS_MODE_ALIASED);
        }
        draw(d, s);
    }
    if (clipped) to->PopAxisAlignedClip();
    to->PopAxisAlignedClip();
    std::erase_if(pictures_, [&](const auto& p) { return turn_ - p.second.second > 200; });
}

void Painter::draw(const Drawing& d, const Drawing::Step& s) {
    const Rect& r = s.at;
    if (s.kind == Drawing::Step::Kind::Picture) {
        const Picture& p = s.picture;
        auto& [bitmap, used] = pictures_[p.rev];
        used = turn_;
        if (!bitmap) {
            std::vector<std::uint8_t> bgra = *p.rgba;
            for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
                const unsigned a = bgra[i + 3];
                std::swap(bgra[i], bgra[i + 2]);
                for (size_t j = 0; a < 255 && j < 3; ++j) bgra[i + j] = static_cast<std::uint8_t>((bgra[i + j] * a + 127) / 255);
            }
            to_->CreateBitmap({p.w, p.h}, bgra.data(), p.w * 4, D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), bitmap.out());
        }
        if (bitmap) to_->DrawBitmap(bitmap.get(), rect_of(r));
        return;
    }
    ink(s.color);
    if (!brush_) return;
    if (s.kind == Drawing::Step::Kind::Stroke) {
        to_->DrawRoundedRectangle({rect_of(r), s.radius, s.radius}, brush_.get(), s.w);
    } else if (s.kind == Drawing::Step::Kind::Text) {
        if (IDWriteTextLayout* l = texts.layout(std::string_view(d.bytes).substr(s.text, s.text_n), s.font, s.wrap || s.cut ? r.w : -1, s.cut)) to_->DrawTextLayout({r.x, r.y}, l, brush_.get());
    } else if (s.radius > 0) {
        to_->FillRoundedRectangle({rect_of(r), s.radius, s.radius}, brush_.get());
    } else {
        // Thin lines are as thick everywhere.
        const auto snap = [&](float x) { return std::round(x * scale_) / scale_; };
        to_->FillRectangle(rect_of(r.h < 2 ? Rect{r.x, snap(r.y), r.w, std::max(snap(r.h), 1 / scale_)} : r), brush_.get());
    }
}

}  // namespace menu::ui
