// Texts, laid out by DirectWrite, and the list of what is on a page.
#include <Windows.h>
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

// Takes the letters out of a text that is laid out, with the fonts that were found for them.
class Speller final : public IDWriteTextRenderer {
public:
    Speller(std::vector<Com<IDWriteFontFace>>& faces, std::vector<Texts::Letter>& to) : faces_(faces), to_(to) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        const bool known = iid == __uuidof(IUnknown) || iid == __uuidof(IDWritePixelSnapping) || iid == __uuidof(IDWriteTextRenderer);
        *out = known ? this : nullptr;
        return known ? S_OK : E_NOINTERFACE;
    }
    // Lives on the stack for one call.
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* is) override { return *is = TRUE, S_OK; }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) override { return *m = {1, 0, 0, 1, 0, 0}, S_OK; }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* p) override { return *p = 1, S_OK; }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE, const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION*, IUnknown*) override {
        size_t face = 0;
        while (face < faces_.size() && faces_[face].get() != run->fontFace) ++face;
        if (face == faces_.size()) {
            run->fontFace->AddRef();
            *faces_.emplace_back().out() = run->fontFace;
        }
        const bool back = run->bidiLevel & 1;
        for (UINT32 i = 0; i < run->glyphCount; ++i) {
            const float wide = run->glyphAdvances ? run->glyphAdvances[i] : 0;
            const DWRITE_GLYPH_OFFSET off = run->glyphOffsets ? run->glyphOffsets[i] : DWRITE_GLYPH_OFFSET{};
            if (back) x -= wide;
            to_.push_back({static_cast<std::uint16_t>(face), run->glyphIndices[i], run->fontEmSize, x + (back ? -off.advanceOffset : off.advanceOffset), y - off.ascenderOffset});
            if (!back) x += wide;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void* c, FLOAT x, FLOAT y, IDWriteInlineObject* o, BOOL side, BOOL back, IUnknown* e) override { return o->Draw(c, this, x, y, side, back, e); }

private:
    std::vector<Com<IDWriteFontFace>>& faces_;
    std::vector<Texts::Letter>& to_;
};

}  // namespace

Color over(Color base, Color top, float a) { return {base.r + (top.r - base.r) * a, base.g + (top.g - base.g) * a, base.b + (top.b - base.b) * a, base.a}; }
Color lit(Color base, Color top, float a) {
    const auto mix = [&](float x, float y) { return dark(light(x) * (1 - a) + light(y) * a); };
    return {mix(base.r, top.r), mix(base.g, top.g), mix(base.b, top.b), base.a};
}

Texts::Texts() {
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(factory_.out()));
    if (!factory_) return;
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

float Texts::gamma() {
    if (gamma_ > 0) return gamma_;
    UINT contrast = 1400, order = FE_FONTSMOOTHINGORIENTATIONRGB;
    SystemParametersInfoW(SPI_GETFONTSMOOTHINGCONTRAST, 0, &contrast, 0);
    SystemParametersInfoW(SPI_GETFONTSMOOTHINGORIENTATION, 0, &order, 0);
    blue_first_ = order == FE_FONTSMOOTHINGORIENTATIONBGR;
    return gamma_ = std::clamp(static_cast<float>(contrast) / 1000, 1.0f, 2.2f);
}

const std::vector<Texts::Letter>& Texts::letters(std::string_view text, const Font& font, float width, bool cut) {
    Laid& l = laid(text, font, width, cut);
    if (!std::exchange(l.spelled, true) && l.layout) {
        Speller s(faces_, l.letters);
        l.layout->Draw(nullptr, &s, 0, 0);
    }
    return l.letters;
}

const Texts::Mask& Texts::mask(const Letter& l, float scale, int quarter, bool clear) {
    const std::uint64_t key = std::uint64_t{l.face} << 40 | std::uint64_t{l.index} << 24 | static_cast<std::uint64_t>(std::lround(l.em * scale * 32)) << 4 | static_cast<std::uint64_t>(quarter) << 1 | static_cast<std::uint64_t>(clear);
    if (const auto it = masks_.find(key); it != masks_.end()) return it->second;
    Mask& m = masks_[key];
    const DWRITE_GLYPH_RUN run{.fontFace = faces_[l.face].get(), .fontEmSize = l.em * scale, .glyphCount = 1, .glyphIndices = &l.index};
    Com<IDWriteFactory2> two;
    Com<IDWriteGlyphRunAnalysis> shape;
    const DWRITE_TEXTURE_TYPE type = clear ? DWRITE_TEXTURE_CLEARTYPE_3x1 : DWRITE_TEXTURE_ALIASED_1x1;
    RECT r{};
    if (FAILED(factory_->QueryInterface(two.out())) ||
        FAILED(two->CreateGlyphRunAnalysis(&run, nullptr, DWRITE_RENDERING_MODE_CLEARTYPE_NATURAL_SYMMETRIC, DWRITE_MEASURING_MODE_NATURAL, DWRITE_GRID_FIT_MODE_DEFAULT,
                                           clear ? DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE : DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, static_cast<float>(quarter) / 4, 0, shape.out())) ||
        FAILED(shape->GetAlphaTextureBounds(type, &r)) || r.right <= r.left || r.bottom <= r.top)
        return m;
    std::vector<std::uint8_t> cover(static_cast<size_t>(r.right - r.left) * static_cast<size_t>(r.bottom - r.top) * (clear ? 3 : 1));
    if (FAILED(shape->CreateAlphaTexture(type, &r, cover.data(), static_cast<UINT32>(cover.size())))) return m;
    if (clear && (gamma(), blue_first_))
        for (size_t i = 0; i + 2 < cover.size(); i += 3) std::swap(cover[i], cover[i + 2]);
    m = {r.left, r.top, r.right - r.left, r.bottom - r.top, std::move(cover)};
    return m;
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
    // Every letter of every size at four places: far more than the pages have.
    if (masks_.size() > 6000) masks_.clear();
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
    // What lies over the page is moved with it, which it should not be.
    if (c.up != 0) {
        for (const Drawing::Step& s : from.steps) {
            const Pixels m = s.marks.cut(v);
            if (s.over && !m.empty()) touch(m), touch(Pixels{m.l, m.t - c.up, m.r, m.b - c.up}.cut(v));
        }
        for (const Drawing::Step& s : to.steps)
            if (s.over) touch(s.marks.cut(v));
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
    if (sum > area(all)) return {0, {all}};
    return c;
}

bool covers(const Drawing::Step& s, const Pixels& p) {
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
        // A shape with round corners has more to it than what is surely plain, however little of it shows.
        const bool line = s.kind == Drawing::Step::Kind::Fill && s.radius == 0 && s.solid.b - s.solid.t < 4 && !s.solid.empty();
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

void Painter::push(const Rect& clip, Id page, double down) {
    clips_.push_back({clip, clips_.empty() ? clip : clip.cut(clips_.back().all), page != 0});
    if (page == 0) return;
    moves_ = true;
    down_ = std::llround(down * scale_);
    const Rect& r = clips_.back().all;
    const auto px = [&](float x) { return static_cast<int>(std::lround(x * scale_)); };
    d_.page = page;
    d_.view = {px(r.x), px(r.y), px(r.right()), px(r.bottom())};
    d_.down = static_cast<int>(down_);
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
        const float x = whole(r.x), y = whole(r.y);
        s.clip = {x, y, whole(r.right()) - x, whole(r.bottom()) - y};
    }
    // The pixels it touches, and one more for what is smoothed at its edge.
    s.marks = {static_cast<int>(std::floor(m.x * scale_)) - 1, static_cast<int>(std::floor(m.y * scale_)) - 1, static_cast<int>(std::ceil(m.right() * scale_)) + 1, static_cast<int>(std::ceil(m.bottom() * scale_)) + 1};
    s.moves = moves_;
    s.over = d_.page != 0 && !moves_;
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
    // In sixteenths of a pixel, down the page: whole numbers, since a page can be very long.
    const auto place = [&](const Rect& r) {
        const auto at = [&](float x) { return static_cast<std::int64_t>(std::floor(x * scale_ * 16 + 0.51f)); };
        for (const std::int64_t x : {at(r.x), at(r.y) + down_ * 16, at(r.w), at(r.h)}) sum.add(static_cast<std::uint64_t>(x));
    };
    sum.add(static_cast<std::uint64_t>(s.kind) | static_cast<std::uint64_t>(s.wrap) << 8 | static_cast<std::uint64_t>(s.cut) << 9 | static_cast<std::uint64_t>(s.font.face) << 16 | static_cast<std::uint64_t>(s.font.align) << 24 |
            static_cast<std::uint64_t>(moves_) << 32);
    place(s.at);
    // The edge of the page itself stays where it is, and what comes into view there is drawn anyway.
    if (!clips_.empty() && !clips_.back().page) place(clips_.back().own);
    sum.add(s.color);
    sum.add(s.radius), sum.add(s.w), sum.add(s.font.size);
    sum.add(s.picture.rev);
    for (const char c : std::string_view(d_.bytes).substr(s.text, s.text_n)) sum.add(static_cast<std::uint64_t>(static_cast<unsigned char>(c)));
    s.what = sum.h;
    d_.steps.push_back(s);
}

// A place in sixteenths of a pixel and a quarter of one more, so that the small errors of scrolling never change what is drawn.
Rect Painter::settled(const Rect& r) const {
    const auto at = [&](float x) { return (std::floor(x * scale_ * 16 + 0.51f) + 0.25f) / 16 / scale_; };
    const float x = at(r.x), y = at(r.y);
    return {x, y, at(r.right()) - x, at(r.bottom()) - y};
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
    const float stand = std::floor((step.at.y + m.base) * scale_ + 0.501f);
    step.at.y = (stand + 0.02f) / scale_ - m.base;
    step.at.x = (std::floor(step.at.x * scale_ * 16 + 0.51f) + 0.25f) / 16 / scale_;
    d_.bytes += s;
    step.letters = &texts.letters(s, step.font, wrap || step.cut ? step.at.w : -1, step.cut);
    // Letters may reach a little out of their box.
    add(step, Rect{step.at.x, step.at.y, w, h}.inset(-3));
}

void Painter::picture(const Picture& p, const Rect& r) {
    if (!p.rgba || p.w == 0 || p.h == 0 || p.rgba->size() < size_t{4} * p.w * p.h) return;
    add({.kind = Drawing::Step::Kind::Picture, .at = settled(r), .picture = p}, r);
}

}  // namespace menu::ui
