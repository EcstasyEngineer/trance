// Pictures of every page at two window sizes, drawn without a window. The same as blood/menu/shots, to be laid beside them.
#include <Windows.h>
#include <wincodec.h>

#include <algorithm>
#include <cstdio>
#include <tuple>

#include "menu/fake.h"
#include "menu/surface.h"

namespace menu::fake {

bool save(Bench& b, const std::wstring& path, float scale) {
    ui::Com<IWICImagingFactory> wic;
    ui::Com<IWICBitmap> bitmap;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.out())))) return false;
    const UINT w = static_cast<UINT>(b.w * scale), h = static_cast<UINT>(b.h * scale);
    ui::Painter p(b.texts);
    p.begin(scale);
    b.scene.paint(p);
    std::vector<std::uint32_t> bits(size_t{w} * h);
    ink(p.take(), b.texts, {bits.data(), {0, 0, static_cast<int>(w), static_cast<int>(h)}}, scale, false);
    if (FAILED(wic->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGR, w * 4, w * h * 4, reinterpret_cast<BYTE*>(bits.data()), bitmap.out()))) return false;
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
        for (const auto& [end, w, h, scale] : {std::tuple{L"", MIN_W, MIN_H + 40, 1.0f}, {L"-wide", 1360.0f, 860.0f, 1.0f}, {L"-double", WIDTH, HEIGHT, 2.0f}}) {
            b.size(w, h);
            ok = save(b, folder + L"\\" + name + end + L".png", scale) && ok;
        }
        b.size(WIDTH, HEIGHT);
    };
    const wchar_t* const names[] = {L"now", L"patterns", L"themes", L"sound", L"show", L"remote"};
    for (size_t i = 0; i < SECTIONS; ++i) {
        Bench b(false, 300);
        b.go(static_cast<Section>(i));
        keep(b, names[i]);
    }
    const auto set = [](Edit e) { return Act{.what = Do::Set, .edit = std::move(e)}; };
    const auto touch = [](Touch t) { return Act{.what = Do::Sheet, .touch = std::move(t)}; };
    {
        Bench b(false, 300);
        b.act(set({.kind = EK::Screen, .screen = core::Screen::Overlay}));
        b.act({.what = Do::ShowColour, .n = static_cast<size_t>(Paint::SpiralA)});
        keep(b, L"now-overlay");
    }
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
    LARGE_INTEGER f, a, z;
    QueryPerformanceFrequency(&f);
    const auto ms = [&] { return static_cast<double>(z.QuadPart - a.QuadPart) * 1000 / static_cast<double>(f.QuadPart); };
    for (const auto& [w, h, scale] : {std::tuple{WIDTH, HEIGHT, 1.5f}, {2560.0f, 1400.0f, 1.5f}}) {
        const ui::Pixels all{0, 0, static_cast<int>(w * scale), static_cast<int>(h * scale)};
        const HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
        const HGDIOBJ was = SelectObject(dc, CreateCompatibleBitmap(screen, all.r, all.b));
        ReleaseDC(nullptr, screen);
        Bench b(false, 300);
        b.scene.scale(scale);
        b.size(w, h);
        b.go(Section::Themes);
        ui::Surface s(b.texts);
        const auto run = [&](const char* name, auto&& step) {
            constexpr int N = 60;
            double sum = 0, worst = 0;
            const std::uint64_t before = s.drawn();
            for (int i = -6; i < N; ++i) {
                step(i);
                QueryPerformanceCounter(&a);
                s.draw(dc, b.scene, all, scale, {}, nullptr);
                GdiFlush();
                QueryPerformanceCounter(&z);
                if (i >= 0) sum += ms(), worst = std::max(worst, ms());
            }
            std::printf("%5d x %4d %-16s %6.2f ms, at most %6.2f, %8.0f pixels\n", all.r, all.b, name, sum / N, worst, static_cast<double>(s.drawn() - before) / (N + 6));
        };
        run("a whole page", [&](int) { s.forget(); });
        run("a wheel notch", [&](int i) { b.scene.scroll(i % 20 < 10 ? 24.0f : -24.0f), b.scene.settle(); });
        b.scene.scroll(-1e6f), b.scene.settle();
        run("a slider", [&](int i) { b.act({.what = Act::Do::Set, .on = false, .edit = {.kind = Edit::Kind::ThemeSeconds, .x = static_cast<float>(20 + (i + 6) % 40)}}); });
        run("the pointer", [&](int i) { b.event({.kind = ui::Event::Kind::Move, .x = 60, .y = static_cast<float>(60 + 34 * ((i + 6) % 7))}); });
        DeleteObject(SelectObject(dc, was));
        DeleteDC(dc);
    }
    // Saying a page anew, which every change does, with as many files as large shows have.
    Bench b(false, 300);
    for (int i = 0; i < 11'000; ++i) b.disk.replace("D:/shows/evening/coast/night/" + std::to_string(100'000 + i) + ".jpg", "PIC 640 400");
    b.go(Section::Themes);
    b.act({.what = Act::Do::Open, .group = Group::Theme, .text = "coast/night"});
    for (const float down : {0.0f, 1e9f}) {
        b.scene.scroll(down);
        QueryPerformanceCounter(&a);
        for (int i = 0; i < 100; ++i) b.scene.build(b.w, b.h, [&](ui::View& v) { draw(b.m, v); });
        QueryPerformanceCounter(&z);
        std::printf("saying a page of %zu files: %.2f ms\n", b.m.files.size(), ms() / 100);
    }
    return 0;
}

}  // namespace menu::fake
