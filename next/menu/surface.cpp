#include "menu/surface.h"

#include <algorithm>
#include <cmath>

namespace menu::ui {

void Surface::rest() {
    memory_.reset();
    room_ = 0;
}

void Surface::draw(HDC to, Scene& scene, const Pixels& all, float scale, const std::vector<Pixels>& lost, HRGN redo) {
    if (scale != scale_) whole_ = true;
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
        c.parts.push_back(q);
        if (c.up != 0) c.parts.push_back(Pixels{q.l, q.t - c.up, q.r, q.b - c.up}.cut(view));
    }
    pieces_.plain.clear();
    pieces_.drawn.clear();
    for (const Pixels& p : c.parts) {
        if (p.empty()) continue;
        if (simple_) pieces_.drawn.push_back(p);
        else take_apart(shown_, p, pieces_);
    }

    // All that takes time comes first, so that no more than an instant lies between the first thing seen and the last.
    size_t size = 0;
    for (const Pixels& p : pieces_.drawn) size += static_cast<size_t>(p.r - p.l) * static_cast<size_t>(p.b - p.t);
    if (size > room_) {
        memory_.reset();
        memory_ = std::make_unique_for_overwrite<std::uint32_t[]>(size);
        room_ = size;
    }
    std::uint32_t* bits = memory_.get();
    for (const Pixels& p : pieces_.drawn) {
        ink(shown_, painter_.texts, {bits, p}, scale_, true);
        bits += static_cast<size_t>(p.r - p.l) * static_cast<size_t>(p.b - p.t);
    }
    drawn_ += size;
    if (c.up != 0) {
        const RECT v{view.l, view.t, view.r, view.b};
        ScrollDC(to, 0, -c.up, &v, &v, redo, nullptr);
    }
    const auto byte = [](float x) { return static_cast<int>(std::lround(x * 255)); };
    const HGDIOBJ brush = SelectObject(to, GetStockObject(DC_BRUSH));
    for (const Pieces::Plain& p : pieces_.plain) {
        SetDCBrushColor(to, RGB(byte(p.color.r), byte(p.color.g), byte(p.color.b)));
        PatBlt(to, p.at.l, p.at.t, p.at.r - p.at.l, p.at.b - p.at.t, PATCOPY);
    }
    SelectObject(to, brush);
    bits = memory_.get();
    for (const Pixels& p : pieces_.drawn) {
        const int w = p.r - p.l, h = p.b - p.t;
        const BITMAPINFO info{.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = w, .biHeight = -h, .biPlanes = 1, .biBitCount = 32}};
        SetDIBitsToDevice(to, p.l, p.t, static_cast<DWORD>(w), static_cast<DWORD>(h), 0, 0, 0, static_cast<UINT>(h), bits, &info, DIB_RGB_COLORS);
        bits += static_cast<size_t>(w) * static_cast<size_t>(h);
    }
    if (redo) {
        for (const Pixels& p : c.parts) {
            const HRGN done = CreateRectRgn(p.l, p.t, p.r, p.b);
            CombineRgn(redo, redo, done, RGN_DIFF);
            DeleteObject(done);
        }
    }
}

}  // namespace menu::ui
