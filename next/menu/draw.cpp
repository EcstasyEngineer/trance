// Texts and painting: the part of the toolkit that talks to DirectWrite and Direct2D.
#include <Windows.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite_3.h>

#include <algorithm>
#include <cmath>
#include <cstring>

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
    l.size = {m.widthIncludingTrailingWhitespace, m.height};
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
    // Two drawings in a row without it, and a text is forgotten.
    std::erase_if(laid_, [&](const auto& l) { return turn_ - l.second.used > 1; });
    ++turn_;
}

Painter::Painter(Texts& t) : texts(t) {}
Painter::~Painter() = default;

void Painter::target(ID2D1RenderTarget* to) {
    if (to != to_) {
        brush_.reset();
        pictures_.clear();
    }
    to_ = to;
    if (!to) return;
    float x = 96, y = 96;
    to->GetDpi(&x, &y);
    scale_ = x / 96;
    for (auto at = pictures_.begin(); at != pictures_.end();) {
        if (std::exchange(at->second.second, false)) ++at;
        else at = pictures_.erase(at);
    }
}

void Painter::ink(Color c) {
    const D2D1_COLOR_F color{c.r, c.g, c.b, c.a};
    if (!brush_) to_->CreateSolidColorBrush(color, brush_.out());
    else brush_->SetColor(color);
}

float Painter::snap(float x) const { return std::round(x * scale_) / scale_; }

void Painter::fill(const Rect& r, float radius, Color c) {
    if (c.a <= 0 || r.w <= 0 || r.h <= 0) return;
    ink(c);
    if (!brush_) return;
    radius = std::min(radius, std::min(r.w, r.h) / 2);
    if (radius > 0) {
        to_->FillRoundedRectangle({rect_of(r), radius, radius}, brush_.get());
        return;
    }
    // Thin lines are as thick everywhere.
    Rect s = r;
    if (r.h < 2) s = {r.x, snap(r.y), r.w, std::max(snap(r.h), 1 / scale_)};
    to_->FillRectangle(rect_of(s), brush_.get());
}

void Painter::stroke(const Rect& r, float radius, float w, Color c) {
    if (c.a <= 0 || w <= 0) return;
    ink(c);
    if (!brush_) return;
    const Rect in = r.inset(w / 2);
    radius = std::max(std::min(radius, std::min(r.w, r.h) / 2) - w / 2, 0.0f);
    to_->DrawRoundedRectangle({rect_of(in), radius, radius}, brush_.get(), w);
}

void Painter::text(std::string_view s, const Font& font, const Rect& r, Color c, bool wrap, bool cut) {
    if (s.empty()) return;
    ink(c);
    if (!brush_) return;
    if (wrap) {
        if (IDWriteTextLayout* l = texts.layout(s, font, r.w, false)) to_->DrawTextLayout({r.x, r.y}, l, brush_.get());
        return;
    }
    const Metrics m = texts.measure(s, font, -1);
    const float y = r.y + (r.h - m.h) / 2;
    if (cut && m.w > r.w + 1 && r.w > 20) {
        if (IDWriteTextLayout* l = texts.layout(s, font, r.w, true)) to_->DrawTextLayout({r.x, y}, l, brush_.get());
        return;
    }
    const float slack = std::max(r.w - m.w, 0.0f);
    const float x = r.x + (font.align == Align::Center ? slack / 2 : font.align == Align::End ? slack : 0);
    if (IDWriteTextLayout* l = texts.layout(s, {font.size, font.face}, -1, false)) to_->DrawTextLayout({x, y}, l, brush_.get());
}

void Painter::picture(const Picture& p, const Rect& r) {
    if (!p.rgba || p.w == 0 || p.h == 0 || p.rgba->size() < size_t{4} * p.w * p.h) return;
    auto& [bitmap, used] = pictures_[p.rev];
    used = true;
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
}

void Painter::push(const Rect& clip) { to_->PushAxisAlignedClip(rect_of({clip.x, clip.y, std::max(clip.w, 0.0f), std::max(clip.h, 0.0f)}), D2D1_ANTIALIAS_MODE_ALIASED); }
void Painter::pop() { to_->PopAxisAlignedClip(); }

}  // namespace menu::ui
