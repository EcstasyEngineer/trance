// Pictures of every page at two window sizes, drawn without a window. The same as blood/menu/shots, to be laid beside them.
#include <Windows.h>
#include <d2d1.h>
#include <wincodec.h>

#include <algorithm>
#include <cstdio>
#include <tuple>

#include "menu/fake.h"

namespace menu::fake {

bool save(Bench& b, const std::wstring& path, float scale) {
    ui::Com<IWICImagingFactory> wic;
    ui::Com<IWICBitmap> bitmap;
    ui::Com<ID2D1Factory> factory;
    ui::Com<ID2D1RenderTarget> target;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.out())))) return false;
    const UINT w = static_cast<UINT>(b.w * scale), h = static_cast<UINT>(b.h * scale);
    if (FAILED(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bitmap.out())) || FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.out()))) return false;
    const D2D1_RENDER_TARGET_PROPERTIES how{D2D1_RENDER_TARGET_TYPE_SOFTWARE, {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED}, 96 * scale, 96 * scale};
    if (FAILED(factory->CreateWicBitmapRenderTarget(bitmap.get(), how, target.out()))) return false;
    {
        ui::Painter p(b.texts);
        target->BeginDraw();
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        target->SetTextRenderingParams(b.texts.plain());
        p.target(target.get());
        b.scene.paint(p);
        if (FAILED(target->EndDraw())) return false;
    }
    ui::Com<IWICStream> stream;
    ui::Com<IWICBitmapEncoder> png;
    ui::Com<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    return SUCCEEDED(wic->CreateStream(stream.out())) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) && SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, png.out())) &&
           SUCCEEDED(png->Initialize(stream.get(), WICBitmapEncoderNoCache)) && SUCCEEDED(png->CreateNewFrame(frame.out(), nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(w, h)) &&
           SUCCEEDED(frame->SetPixelFormat(&format)) && SUCCEEDED(frame->WriteSource(bitmap.get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(png->Commit());
}

int shots(const std::wstring& folder) {
    using Do = Act::Do;
    using EK = Edit::Kind;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = true;
    const auto keep = [&](Bench& b, const wchar_t* name) {
        for (const auto& [end, w, h, scale] : {std::tuple{L"", MIN_W, MIN_H + 40, 1.0f}, {L"-wide", 1360.0f, 860.0f, 1.0f}, {L"-double", MIN_W, MIN_H + 40, 2.0f}}) {
            b.size(w, h);
            ok = save(b, folder + L"\\" + name + end + L".png", scale) && ok;
        }
        b.size(WIDTH, HEIGHT);
    };
    const wchar_t* const names[] = {L"now", L"patterns", L"themes", L"look", L"sound", L"screen", L"show", L"remote"};
    for (size_t i = 0; i < SECTIONS; ++i) {
        Bench b(false, 300);
        b.go(static_cast<Section>(i));
        if (static_cast<Section>(i) == Section::Look) b.act({.what = Do::ShowColour, .n = static_cast<size_t>(Paint::SpiralA)});
        keep(b, names[i]);
    }
    const auto set = [](Edit e) { return Act{.what = Do::Set, .edit = std::move(e)}; };
    const auto touch = [](Touch t) { return Act{.what = Do::Sheet, .touch = std::move(t)}; };
    {
        Bench b(false, 0);
        b.go(Section::Sound);
        b.act({.what = Do::ShowTone, .n = 0});
        b.act(set({.kind = EK::Bed, .tones = {{136, 0, 4.5f, 0}, NEW_TONE}}));
        keep(b, L"sound-own");
    }
    {
        Bench b(false, 0);
        b.f.sharing = {};
        b.go(Section::Remote);
        keep(b, L"remote-off");
    }
    {
        Bench b(false, 300);
        b.go(Section::Themes);
        b.act({.what = Do::Open, .group = Group::Theme, .text = "coast/storm"});
        b.act({.what = Do::Peek, .text = "IMG_10037.jpg"});
        b.act(set({.kind = EK::RowWeight, .group = Group::Theme, .x = 9, .name = "coast/storm"}));
        keep(b, L"theme-open");
    }
    {
        Bench b(false, 0);
        b.go(Section::Patterns);
        b.act({.what = Do::Open, .group = Group::Pattern, .text = "custom_1"});
        keep(b, L"pattern-error");
        b.act({.what = Do::DropPattern});
        b.act({.what = Do::Open, .group = Group::Pattern, .text = "drift"});
        b.act({.what = Do::Try, .on = true});
        b.scene.focus(ui::path(0, "root", "body", "editor", "sheet"), false);
        b.act(touch({.kind = Touch::Kind::Press, .line = 9, .cell = 200}));
        b.act(touch({.kind = Touch::Kind::Key, .key = VK_RETURN}));
        b.act(touch({.kind = Touch::Kind::Text, .text = "every 4s { caption from theme 2 }   # small and faint"}));
        b.act(touch({.kind = Touch::Kind::Press, .line = 3, .cell = 2}));
        b.act(touch({.kind = Touch::Kind::Drag, .line = 4, .cell = 14}));
        b.act({.what = Do::Back});
        keep(b, L"pattern-edit");
    }
    {
        // The questions before something is lost, and an Only that leaves nothing to play.
        Bench b(false, 0);
        b.go(Section::Patterns);
        b.act(set({.kind = EK::RowOnly, .group = Group::Pattern, .on = true, .name = "custom_1"}));
        b.act(set({.kind = EK::RowOn, .group = Group::Pattern, .on = false, .name = "custom_1"}));
        keep(b, L"patterns-only");
        b.act({.what = Do::Open, .group = Group::Pattern, .text = "drift"});
        b.act(touch({.kind = Touch::Kind::Text, .text = "# Mine\n"}));
        b.go(Section::Show);
        b.act({.what = Do::Type, .slot = {Slot::Kind::Folder}, .text = "D:/shows/morning"});
        b.act({.what = Do::Enter, .slot = {Slot::Kind::Folder}});
        keep(b, L"show-losing");
        b.f.now.folder = "D:/shows/morning";
        b.m.fresh = true;
        b.go(Section::Patterns);
        keep(b, L"pattern-elsewhere");
    }
    {
        Bench b(true, 300);
        keep(b, L"tist-seats");
        b.act({.what = Do::Call, .text = "living-room", .code = "K7QD-M2XP-9RTW-4HJC"});
        b.now += 5000;
        b.after();
        keep(b, L"tist-now");
        b.go(Section::Show);
        keep(b, L"tist-show");
        b.f.gone = true;
        b.now += 5000;
        b.after();
        keep(b, L"tist-lost");
    }
    CoUninitialize();
    if (!ok) std::puts("not every picture could be written");
    return ok ? 0 : 1;
}

int bench() {
    ui::Com<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.out()))) return 1;
    LARGE_INTEGER f, a, z;
    QueryPerformanceFrequency(&f);
    for (const auto& [w, h, scale] : {std::tuple{WIDTH, HEIGHT, 1.0f}, {WIDTH, HEIGHT, 1.5f}, {1920.0f, 1040.0f, 1.0f}, {1920.0f, 1040.0f, 2.0f}}) {
        const RECT all{0, 0, static_cast<LONG>(w * scale), static_cast<LONG>(h * scale)};
        const HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
        const HBITMAP bitmap = CreateCompatibleBitmap(screen, all.right, all.bottom);
        ReleaseDC(nullptr, screen);
        const HGDIOBJ was = SelectObject(dc, bitmap);
        for (const auto type : {D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1_RENDER_TARGET_TYPE_HARDWARE}) {
            ui::Com<ID2D1DCRenderTarget> target;
            const D2D1_RENDER_TARGET_PROPERTIES how{type, {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE}, 96 * scale, 96 * scale};
            if (FAILED(factory->CreateDCRenderTarget(&how, target.out()))) continue;
            Bench b(false, 300);
            b.size(w, h);
            ui::Painter p(b.texts);
            for (const Section s : {Section::Now, Section::Themes, Section::Show}) {
                b.go(s);
                double say = 0, draws = 0, worst = 0;
                constexpr int N = 40;
                for (int i = -5; i < N; ++i) {
                    QueryPerformanceCounter(&a);
                    b.scene.build(w, h, [&](ui::View& v) { draw(b.m, v); });
                    QueryPerformanceCounter(&z);
                    if (i >= 0) say += static_cast<double>(z.QuadPart - a.QuadPart) * 1000 / static_cast<double>(f.QuadPart);
                    a = z;
                    target->BindDC(dc, &all);
                    target->BeginDraw();
                    target->SetTextRenderingParams(b.texts.plain());
                    p.target(target.get());
                    b.scene.paint(p);
                    target->EndDraw();
                    b.texts.sweep();
                    QueryPerformanceCounter(&z);
                    const double ms = static_cast<double>(z.QuadPart - a.QuadPart) * 1000 / static_cast<double>(f.QuadPart);
                    if (i >= 0) draws += ms, worst = std::max(worst, ms);
                }
                std::printf("%5ld x %4ld %s page %d: said in %.2f ms, drawn in %.2f ms, at most %.2f\n", all.right, all.bottom, type == D2D1_RENDER_TARGET_TYPE_SOFTWARE ? "processor" : "card     ", static_cast<int>(s), say / N, draws / N, worst);
            }
        }
        SelectObject(dc, was);
        DeleteObject(bitmap);
        DeleteDC(dc);
    }
    return 0;
}

}  // namespace menu::fake
