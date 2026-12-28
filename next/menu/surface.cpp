#include "menu/surface.h"

#include <algorithm>

namespace menu::ui {

bool Surface::open(bool clear) {
    clear_ = clear;
    return SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.out()));
}

void Surface::rest() {
    painter_.drop();
    target_.reset();
    if (memory_) {
        DeleteObject(SelectObject(memory_, was_));
        DeleteDC(memory_);
    }
    memory_ = nullptr;
    w_ = h_ = 0;
}

// Draws parts of the page into `to`, one below the other from its top.
bool Surface::parts(HDC to, const std::vector<Pixels>& from, int w, int h) {
    if (!target_) {
        const D2D1_RENDER_TARGET_PROPERTIES how{D2D1_RENDER_TARGET_TYPE_SOFTWARE, {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE}, scale_ * 96, scale_ * 96};
        if (FAILED(factory_->CreateDCRenderTarget(&how, target_.out()))) return false;
        if (!clear_) target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        target_->SetTextRenderingParams(clear_ ? painter_.texts.clear() : painter_.texts.plain());
    }
    const RECT at{0, 0, w, h};
    if (FAILED(target_->BindDC(to, &at))) return false;
    // To begin and to end costs more than most of what is drawn, so it is done once for all parts.
    target_->BeginDraw();
    int y = 0;
    for (const Pixels& p : from) {
        const int room = from.size() == 1 && h == p.b - p.t ? 0 : above(p);
        painter_.play(shown_, target_.get(), p, y + room);
        y += p.b - p.t + 2 * room;
        drawn_ += static_cast<std::uint64_t>(p.r - p.l) * static_cast<std::uint64_t>(p.b - p.t);
    }
    if (SUCCEEDED(target_->EndDraw())) return true;
    painter_.drop();
    target_.reset();
    return false;
}

void Surface::draw(HDC to, Scene& scene, const Pixels& all, float scale, const std::vector<Pixels>& lost, HRGN redo) {
    if (scale != scale_) {
        painter_.drop();
        target_.reset();
        whole_ = true;
    }
    scale_ = scale;
    painter_.begin(scale);
    scene.paint(painter_);
    Drawing next = painter_.take();
    Change c = std::exchange(whole_, false) ? Change{0, {all}} : change(shown_, next, all);
    shown_ = std::move(next);
    painter_.texts.sweep();
    const Pixels view = shown_.view;
    for (const Pixels& p : lost) {
        const Pixels q = p.cut(all);
        if (!q.empty()) c.parts.push_back(q);
        if (const Pixels v = q.cut(view); c.up != 0 && !v.empty()) c.parts.push_back(Pixels{v.l, v.t - c.up, v.r, v.b - c.up}.cut(view));
    }
    std::erase_if(c.parts, [](const Pixels& p) { return p.empty(); });
    if (c.parts.empty() && c.up == 0) return;
    if (std::find(c.parts.begin(), c.parts.end(), all) != c.parts.end()) {
        whole_ = !parts(to, {all}, all.r, all.b);
        return;
    }
    // All that is new is drawn aside first, so that no more than an instant lies between a move and the rest.
    int w = 0, h = 0;
    for (Pixels& p : c.parts) {
        p = with_words(shown_, p, all);
        w = std::max(w, p.r - p.l), h += p.b - p.t + 2 * above(p);
    }
    const int wide = w;
    if (!memory_ || w > w_ || h > h_) {
        w = w_ = std::max(w, w_), h_ = std::max(h, h_);
        if (memory_) DeleteObject(SelectObject(memory_, was_));
        else memory_ = CreateCompatibleDC(to);
        const BITMAPINFO info{.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = w, .biHeight = -h_, .biPlanes = 1, .biBitCount = 32}};
        void* bits = nullptr;
        const HBITMAP bitmap = CreateDIBSection(to, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        was_ = SelectObject(memory_, bitmap);
    }
    whole_ = !c.parts.empty() && !parts(memory_, c.parts, wide, h);
    GdiFlush();
    if (c.up != 0) {
        const RECT v{view.l, view.t, view.r, view.b};
        ScrollDC(to, 0, -c.up, &v, &v, redo, nullptr);
    }
    int y = 0;
    for (const Pixels& p : c.parts) {
        BitBlt(to, p.l, p.t, p.r - p.l, p.b - p.t, memory_, 0, y + above(p), SRCCOPY);
        y += p.b - p.t + 2 * above(p);
        if (redo) {
            const HRGN done = CreateRectRgn(p.l, p.t, p.r, p.b);
            CombineRgn(redo, redo, done, RGN_DIFF);
            DeleteObject(done);
        }
    }
}

}  // namespace menu::ui
