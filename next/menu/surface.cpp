#include "menu/surface.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace menu::ui {

namespace {

// Lets Direct2D draw into the memory of a GDI bitmap, with no copy in between.
class Shared final : public IWICBitmap, public IWICBitmapLock {
public:
    Shared(void* bits, int w, int h) : bits_(static_cast<BYTE*>(bits)), w_(static_cast<UINT>(w)), h_(static_cast<UINT>(h)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (iid == __uuidof(IWICBitmapLock)) *out = static_cast<IWICBitmapLock*>(this);
        else if (iid == __uuidof(IUnknown) || iid == __uuidof(IWICBitmapSource) || iid == __uuidof(IWICBitmap)) *out = static_cast<IWICBitmap*>(this);
        else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }

    HRESULT STDMETHODCALLTYPE GetSize(UINT* w, UINT* h) override {
        *w = w_, *h = h_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelFormat(WICPixelFormatGUID* format) override {
        *format = GUID_WICPixelFormat32bppBGR;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetResolution(double* x, double* y) override {
        *x = *y = 96;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CopyPalette(IWICPalette*) override { return WINCODEC_ERR_PALETTEUNAVAILABLE; }
    HRESULT STDMETHODCALLTYPE CopyPixels(const WICRect*, UINT, UINT, BYTE*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Lock(const WICRect* part, DWORD, IWICBitmapLock** lock) override {
        at_ = part ? *part : WICRect{0, 0, static_cast<INT>(w_), static_cast<INT>(h_)};
        AddRef();
        *lock = this;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetPalette(IWICPalette*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetResolution(double, double) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE GetStride(UINT* stride) override {
        *stride = w_ * 4;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataPointer(UINT* size, WICInProcPointer* data) override {
        const UINT from = static_cast<UINT>(at_.Y) * w_ * 4 + static_cast<UINT>(at_.X) * 4;
        *data = bits_ + from;
        *size = static_cast<UINT>(at_.Height - 1) * w_ * 4 + static_cast<UINT>(at_.Width) * 4;
        return S_OK;
    }

private:
    ~Shared() = default;
    std::atomic<ULONG> refs_ = 1;
    BYTE* bits_;
    UINT w_, h_;
    WICRect at_{};
};

}  // namespace

bool Surface::open(bool clear, bool simple) {
    clear_ = clear;
    simple_ = simple;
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
}

bool Surface::ready(HDC to, const Pixels& all) {
    if (target_ && size_ == all) return true;
    rest();
    const BITMAPINFO info{.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = all.r, .biHeight = -all.b, .biPlanes = 1, .biBitCount = 32}};
    void* bits = nullptr;
    const HBITMAP bitmap = CreateDIBSection(to, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) return false;
    memory_ = CreateCompatibleDC(to);
    was_ = SelectObject(memory_, bitmap);
    size_ = all;
    Com<IWICBitmap> shared;
    *shared.out() = new Shared(bits, all.r, all.b);
    const D2D1_RENDER_TARGET_PROPERTIES how{D2D1_RENDER_TARGET_TYPE_SOFTWARE, {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE}, scale_ * 96, scale_ * 96};
    if (FAILED(factory_->CreateWicBitmapRenderTarget(shared.get(), how, target_.out()))) return false;
    if (!clear_) target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target_->SetTextRenderingParams(clear_ ? painter_.texts.clear() : painter_.texts.plain());
    return true;
}

void Surface::draw(HDC to, Scene& scene, const Pixels& all, float scale, const std::vector<Pixels>& lost, HRGN redo) {
    if (scale != scale_) {
        rest();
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
    if (!pieces_.drawn.empty()) {
        if (!ready(to, all)) {
            whole_ = true;
            return;
        }
        target_->BeginDraw();
        for (const Pixels& p : pieces_.drawn) {
            painter_.play(shown_, target_.get(), p);
            drawn_ += static_cast<std::uint64_t>(p.r - p.l) * static_cast<std::uint64_t>(p.b - p.t);
        }
        if (FAILED(target_->EndDraw())) {
            rest();
            whole_ = true;
        }
    }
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
    for (const Pixels& p : pieces_.drawn) BitBlt(to, p.l, p.t, p.r - p.l, p.b - p.t, memory_, p.l, p.t, SRCCOPY);
    if (redo) {
        for (const Pixels& p : c.parts) {
            const HRGN done = CreateRectRgn(p.l, p.t, p.r, p.b);
            CombineRgn(redo, redo, done, RGN_DIFF);
            DeleteObject(done);
        }
    }
}

}  // namespace menu::ui
