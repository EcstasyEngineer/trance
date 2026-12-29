#include <thread>
// No test shows a window, takes the focus or opens the clipboard where somebody sits. Those that need a window that is seen, or the tray, do
// nothing there: they are for a desktop of their own (`CreateDesktop`), on which nobody looks.
#include <dwmapi.h>

#include <array>
#include <map>
#include <queue>
#include <set>
#include <tuple>

#include "core/clock.h"
#include "json/check.h"
#include "stage/gl.h"
#include "stage/screen.h"
#include "stage/tray.h"

using namespace stage;

namespace {

bool unwatched() {
    wchar_t name[64] = {};
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof name, nullptr);
    const bool own = _wcsicmp(name, L"Default") != 0;
    if (!own) std::puts("  (left out: only for a desktop that nobody looks at)");
    return own;
}

std::unique_ptr<Screen> open(std::optional<std::pair<int, int>> framed, bool vsync = true) {
    std::string why;
    auto s = Screen::open(L"trance test", {.framed = framed, .vsync = vsync}, why);
    if (!s) std::puts(why.c_str());
    return s;
}
RECT rect(HWND h) {
    RECT r{};
    GetWindowRect(h, &r);
    return r;
}
RECT display() { return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)}; }
bool same(const RECT& a, const RECT& b) { return EqualRect(&a, &b); }
LONG_PTR style(HWND h) { return GetWindowLongPtrW(h, GWL_STYLE); }
LONG_PTR ex_style(HWND h) { return GetWindowLongPtrW(h, GWL_EXSTYLE); }
Event next(Screen& s) { return s.poll().value_or(Event{.kind = Event::FocusLost, .key = 999}); }

TEST("a window opens hidden with the size asked for") {
    // The last is larger than most displays.
    for (const auto& [w, h] : {std::pair(1280, 720), std::pair(333, 211), std::pair(5000, 3000)}) {
        const auto s = open(std::pair(w, h));
        const HWND hwnd = s->window();
        CHECK(s->size() == std::pair<std::uint32_t, std::uint32_t>(w, h));
        CHECK(!IsWindowVisible(hwnd) && GetForegroundWindow() != hwnd && !s->minimised() && !s->poll());
    }
}

TEST("full screen covers the display without a frame") {
    const auto s = open({});
    CHECK(same(rect(s->window()), display()) && !(style(s->window()) & WS_CAPTION));
    CHECK(refresh_hz(s->window()) > 0 && refresh_hz() > 0);
}

TEST("messages arrive as events, in order") {
    const auto s = open(std::pair(320, 240));
    const HWND h = s->window();
    PostMessageW(h, WM_KEYDOWN, VK_F2, 1);
    PostMessageW(h, WM_KEYDOWN, 'M', 0x40000001);
    PostMessageW(h, WM_CLOSE, 0, 0);
    Event e = next(*s);
    CHECK(e.kind == Event::KeyDown && e.key == VK_F2 && !e.repeat);
    e = next(*s);
    CHECK(e.kind == Event::KeyDown && e.key == 'M' && e.repeat);
    CHECK(next(*s).kind == Event::Close);
    // Closing is only a wish.
    CHECK(IsWindow(h) && !s->poll());
}

TEST("of many sizes the last one counts, and one that did not change is not told") {
    const auto s = open(std::pair(320, 240));
    const HWND h = s->window();
    const auto size = [&](int w) { SetWindowPos(h, nullptr, 0, 0, w, 300, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); };
    for (const int w : {400, 500, 600}) size(w);
    const Event e = next(*s);
    CHECK(e.kind == Event::Resized && std::pair(e.width, e.height) == s->size());
    size(600);
    PostMessageW(h, WM_SIZE, SIZE_MINIMIZED, 0);
    CHECK(!s->poll());
    // More than anybody reads: the oldest stay, and the window still works.
    for (int i = 0; i < 70; ++i) SendMessageW(h, WM_CLOSE, 0, 0);
    int n = 0;
    while (const auto x = s->poll()) n += x->kind == Event::Close;
    CHECK(n == 64);
}

TEST("another display is told, and the window can be made to cover it") {
    const auto s = open({});
    const HWND h = s->window();
    while (s->poll()) {}
    SetWindowPos(h, nullptr, 20, 20, 500, 400, SWP_NOZORDER | SWP_NOACTIVATE);
    while (const auto e = s->poll()) CHECK(e->kind == Event::Resized);
    PostMessageW(h, WM_DISPLAYCHANGE, 32, 0);
    CHECK(next(*s).kind == Event::Display && !s->poll());
    s->cover_display();
    CHECK(same(rect(h), display()));
    Wanted w{.windowed = true};
    s->reconcile(w);
    const RECT framed = rect(h);
    s->cover_display();
    CHECK(same(rect(h), framed));
}

TEST("the overlay goes on over a pixel too much on each side and comes off exactly") {
    for (const bool framed : {false, true}) {
        const auto s = open(framed ? std::optional(std::pair(300, 200)) : std::nullopt);
        const HWND h = s->window();
        const LONG_PTR before = style(h), ex = ex_style(h);
        const RECT place = rect(h);
        RECT around = display();
        InflateRect(&around, 1, 1);
        Wanted w{.overlay = true};
        // The second time it is only fainter, and must not take the overlay's own place for the old one.
        for (const float opacity : {0.35f, 2.0f}) {
            w.opacity = opacity;
            s->reconcile(w);
            constexpr LONG_PTR all = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST;
            CHECK(s->overlaid() && (ex_style(h) & all) == all && same(rect(h), around));
            BYTE alpha = 0;
            CHECK(GetLayeredWindowAttributes(h, nullptr, &alpha, nullptr) && alpha == alpha_of(opacity));
        }
        w.overlay = false;
        s->reconcile(w);
        CHECK(!s->overlaid() && same(rect(h), place) && ex_style(h) == ex && style(h) == before && !IsWindowVisible(h));
        CHECK(GetForegroundWindow() != h && GetActiveWindow() != h);
    }
}

TEST("a window gets its frame and loses it again, also around an overlay") {
    const auto s = open({});
    const HWND h = s->window();
    const LONG_PTR bare = style(h);
    Wanted w{.windowed = true};
    s->reconcile(w);
    const RECT framed = rect(h);
    CHECK((style(h) & WS_CAPTION) == WS_CAPTION && framed.right - framed.left < display().right);
    w.overlay = true;
    CHECK(s->reconcile(w).engaged && style(h) == bare && rect(h).right == display().right + 1);
    w.overlay = false;
    s->reconcile(w);
    CHECK(same(rect(h), framed) && !s->overlaid());
    w.windowed = false;
    s->reconcile(w);
    CHECK(same(rect(h), display()) && style(h) == bare && !IsWindowVisible(h));
    CHECK(s->reconcile(w) == Change{});
}

TEST("hiding takes the overlay off") {
    const auto s = open(std::pair(300, 200));
    Wanted w{.overlay = true};
    CHECK(s->reconcile(w).engaged);
    ask(w, {Request::Safety});
    CHECK(s->reconcile(w).hid && !s->overlaid() && !w.overlay);
}

TEST("without the display's own rhythm the window keeps its rate, and a headset's when there is one") {
    const auto s = open(std::pair(64, 64), false);
    const std::uint32_t hz = refresh_hz();
    const auto time = [&](int frames) {
        const auto from = core::now_ns();
        for (int i = 0; i < frames; ++i) s->present();
        return core::now_ns() - from;
    };
    time(2);
    // Only a floor: a busy computer may take longer, but no frame may come early.
    CHECK(!hz || time(30) > 30ull * 1'000'000'000 / hz * 9 / 10);
    s->pace_externally(true);
    CHECK(time(30) < 30ull * 1'000'000'000 / 60);
}

static_assert(next_due(0, 5000, 100) == 5000 && next_due(5000, 5030, 100) == 5100 && next_due(5100, 5350, 100) == 5350);
static_assert(alpha_of(-1) == 0 && alpha_of(0) == 0 && alpha_of(0.35f) == 89 && alpha_of(1 / 255.0f) == 1 && alpha_of(1) == 255 && alpha_of(7) == 255);

// Seen by nobody, but by Windows' account a real one.

// What was noticed of a window while it was changed: Windows tells it of every step at once, in the middle of the calls.
bool watched_overlay = false, seen_solid = false;
WNDPROC theirs = nullptr;
int steps = 0;
LRESULT CALLBACK watch(HWND h, UINT msg, WPARAM w, LPARAM l) {
    const LRESULT r = CallWindowProcW(theirs, h, msg, w, l);
    if (msg == WM_STYLECHANGED || msg == WM_WINDOWPOSCHANGED || msg == WM_SHOWWINDOW || msg == WM_NCCALCSIZE) {
        ++steps;
        DWORD cloaked = 0;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
        BYTE alpha = 255;
        DWORD how = 0;
        const bool layered = ex_style(h) & WS_EX_LAYERED;
        // Without attributes a layered window is not drawn at all.
        const bool faint = layered && (!GetLayeredWindowAttributes(h, nullptr, &alpha, &how) || !(how & LWA_ALPHA) || alpha < 200);
        if (watched_overlay && IsWindowVisible(h) && !cloaked && !faint) seen_solid = true;
    }
    return r;
}

TEST("an overlay that comes, goes, comes back or changes is never seen solid") {
    if (!unwatched()) return;
    const auto s = open({});
    const HWND h = s->window();
    theirs = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(h, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(watch)));
    watched_overlay = true;
    Wanted w{.overlay = true, .opacity = 0.3f};
    s->first(w);
    const auto good = [&] {
        s->reconcile(w);
        while (s->poll()) {}
        BYTE alpha = 0;
        DWORD cloaked = 1;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
        return !seen_solid && (w.hidden ? !IsWindowVisible(h) : IsWindowVisible(h) && !cloaked && GetLayeredWindowAttributes(h, nullptr, &alpha, nullptr) && alpha == alpha_of(w.opacity));
    };
    CHECK(good());
    for (int i = 0; i < 10; ++i) {
        w.opacity = 0.2f + 0.05f * static_cast<float>(i % 5);
        CHECK(good());
        // On and off again within a frame.
        w.reassert = true;
        CHECK(good());
        w.hidden = true;
        CHECK(good());
        w.hidden = false;
        w.overlay = true;
        CHECK(good());
    }
    CHECK(steps > 100);
    // The watcher does notice one.
    SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    CHECK(seen_solid);
    seen_solid = watched_overlay = false;
}

TEST("an overlay takes no focus, and lets what is above it stay there while its opacity changes") {
    if (!unwatched()) return;
    const HWND other = CreateWindowExW(0, L"STATIC", L"somebody's", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 300, 200, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(other);
    SetActiveWindow(other);
    const auto s = open({});
    Wanted w{.overlay = true};
    s->first(w);
    s->reconcile(w);
    CHECK(IsWindowVisible(s->window()) && GetActiveWindow() == other && GetForegroundWindow() != s->window());
    // The menus: on top as well, and above it.
    const HWND menus = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"STATIC", L"menus", WS_POPUP | WS_VISIBLE, 80, 80, 100, 100, nullptr, nullptr, nullptr, nullptr);
    const auto above = [&] {
        for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
            if (h == menus) return true;
            if (h == s->window()) return false;
        }
        return false;
    };
    CHECK(above());
    for (int i = 0; i < 20; ++i) {
        w.opacity = 0.02f * static_cast<float>(i);
        CHECK(!s->reconcile(w).raised && above());
    }
    w.reassert = true;
    // Then the menus have to go there again.
    CHECK(s->reconcile(w).raised);
    // Clicks go through to what is below.
    CHECK(WindowFromPoint({400, 60}) != s->window());
    CHECK(GetActiveWindow() != s->window());
    DestroyWindow(menus);
    DestroyWindow(other);
}

// The tray.

std::optional<Request> soon(Tray& t) {
    for (int i = 0; i < 2000; ++i) {
        if (const auto r = t.next()) return r;
        Sleep(1);
    }
    return std::nullopt;
}

TEST("messages to the tray become requests, in order") {
    HWND h;
    {
        Tray t(false, false);
        h = t.window();
        CHECK(h && !t.next());
        const HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        t.notify(e);
        PostMessageW(h, WM_HOTKEY, 1, 0);
        PostMessageW(h, WM_HOTKEY, 2, 0);
        CHECK(WaitForSingleObject(e, 2000) == WAIT_OBJECT_0);
        for (const UINT id : {2u | 16, 2u, 3u | 16, 3u, 4u | 16, 4u, 5u | 16, 5u, 6u, 7u, 77u, 8u}) PostMessageW(h, WM_COMMAND, id, 0);
        // A double click on the icon.
        PostMessageW(h, WM_APP + 1, 1, WM_LBUTTONDBLCLK);
        // From outside it is a wish for the whole program, and the icon stays until that goes.
        PostMessageW(h, WM_CLOSE, 0, 0);
        using R = Request;
        for (const R want : {R{R::Safety}, R{R::Hidden, true}, R{R::Hidden}, R{R::Paused, true}, R{R::Paused}, R{R::Overlay, true}, R{R::Overlay}, R{R::Remote, true}, R{R::Remote},
                             R{R::CopyCode}, R{R::Menus}, R{R::Quit}, R{R::Menus}, R{R::Quit}})
            CHECK(soon(t) == want);
        CHECK(IsWindow(h));
        t.notify(nullptr);
        CloseHandle(e);
    }
    CHECK(!IsWindow(h));
}

TEST("the menu ticks what is so, keeps its words, and asks for the opposite of its ticks") {
    const wchar_t* const words[] = {L"Hidden\tShift+F11", L"Paused", L"Overlay", L"", L"Allow remote control", L"Copy pairing code", L"Menus\tF2", L"", L"Quit"};
    const Request::Kind kinds[] = {Request::Hidden, Request::Paused, Request::Overlay, {}, Request::Remote, Request::CopyCode, Request::Menus, {}, Request::Quit};
    for (unsigned bits = 0; bits < 16; ++bits) {
        const HMENU menu = tray_menu(bits);
        CHECK(GetMenuItemCount(menu) == 9);
        const unsigned ticks[] = {bits & 1, bits & 2, bits & 4, 0, bits & 8, 0, 0, 0, 0};
        for (int i = 0; i < 9; ++i) {
            wchar_t text[64] = {};
            GetMenuStringW(menu, static_cast<UINT>(i), text, 64, MF_BYPOSITION);
            CHECK(std::wstring(text) == words[i]);
            if (!*words[i]) continue;
            const bool state = i < 3 || i == 4;
            const UINT now = GetMenuState(menu, static_cast<UINT>(i), MF_BYPOSITION);
            CHECK(((now & MF_CHECKED) != 0) == (ticks[i] != 0));
            // The code is of no use while nobody is let in.
            CHECK(((now & MF_GRAYED) != 0) == (i == 5 && !(bits & 8)));
            CHECK(request_of(GetMenuItemID(menu, i)) == Request{kinds[i], state && !ticks[i]});
        }
        DestroyMenu(menu);
    }
}

TEST("somebody on the tray's own thread hears a request first, and may change it") {
    std::thread::id where;
    Tray t(false, false, [&](Request& r) {
        where = std::this_thread::get_id();
        if (r.kind == Request::Safety) r = {Request::Hidden, true};
    });
    SendMessageW(t.window(), WM_HOTKEY, 1, 0);
    CHECK(t.next() == Request{Request::Hidden, true} && where != std::this_thread::get_id() && where != std::thread::id());
}

TEST("the key comes off again") {
    if (!unwatched()) return;
    std::optional<std::string> said;
    {
        Tray t;
        for (int i = 0; i < 5000 && !said; ++i) {
            said = t.trouble();
            Sleep(1);
        }
        CHECK(said && !t.trouble());
    }
    // Another trance may hold it for real; then it never was ours.
    if (said && said->find("Shift+F11 belongs") == std::string::npos) {
        CHECK(RegisterHotKey(nullptr, 1, MOD_SHIFT | MOD_NOREPEAT, VK_F11));
        UnregisterHotKey(nullptr, 1);
    }
}

// Everything that the tray, the key, the menus and a remote can ask for, in every order, with frames in between: not a sample.

struct State {
    Wanted wanted;
    Applied applied;
    // What the window has really been told.
    bool up = true, over = false;
    float opacity = 0.5f;
    bool broken = false;
    auto key() const {
        return std::tuple(wanted.hidden, wanted.overlay, wanted.paused, wanted.focus, wanted.reassert, wanted.opacity, applied.hidden, applied.overlay, applied.opacity, up, over, opacity, broken);
    }
    bool operator<(const State& o) const { return key() < o.key(); }
};

// `reconcile` with the calls written down instead of made. `forgetful` leaves the overlay on when hiding.
void frame(State& s, bool forgetful) {
    Wanted& w = s.wanted;
    const bool hide = w.hidden, over = w.overlay && !(w.hidden && !s.applied.hidden);
    const Change c = plan(w, s.applied);
    if (c.hid) {
        if (!forgetful) s.over = false;
        s.up = false;
    }
    if (c.showed) s.up = true;
    if (c.cover) {
        s.over = true;
        s.opacity = w.opacity;
    }
    if (c.uncover) s.over = false;
    // The window is as asked; the focus goes only to one that can take it, and at once; an overlay is asked for again when the window comes
    // back; and then nothing is left to do.
    s.broken = s.broken || s.up == hide || s.over != over || w.overlay != over || w.hidden != hide || (s.over && s.opacity != w.opacity)
               || (c.focused && (!s.up || s.over)) || (w.focus && s.up) || (c.showed && s.over && !c.cover) || !(plan(w, s.applied) == Change{});
}

std::pair<std::size_t, bool> explore(bool forgetful) {
    State start;
    start.wanted.opacity = start.applied.opacity = 0.5f;
    std::set<State> seen{start};
    std::queue<State> left({start});
    bool broken = false;
    const auto go = [&](State s, auto&& change) {
        change(s);
        broken = broken || s.broken;
        if (seen.insert(s).second) left.push(s);
    };
    while (!left.empty()) {
        const State s = left.front();
        left.pop();
        for (const Request::Kind k : {Request::Safety, Request::Hidden, Request::Paused, Request::Overlay, Request::Menus})
            for (const bool on : {false, true}) go(s, [&](State& x) { ask(x.wanted, {k, on}); });
        go(s, [](State& x) { x.wanted.opacity = x.wanted.opacity == 1 ? 0 : x.wanted.opacity + 0.5f; });
        go(s, [](State& x) { x.wanted.overlay = !x.wanted.overlay; });
        go(s, [](State& x) { x.wanted.reassert = x.wanted.reassert || x.wanted.overlay; });
        go(s, [&](State& x) { frame(x, forgetful); });
    }
    return {seen.size(), broken};
}

TEST("no order of requests leaves the window other than as asked") {
    const auto [states, broken] = explore(false);
    CHECK(!broken && states > 1000);
    // The same search must notice when a rule is broken.
    CHECK(explore(true).second);
}

TEST("restoring keeps the overlay off, and a double change in a frame asks once more") {
    Wanted w{.overlay = true};
    Applied a;
    CHECK(plan(w, a).engaged);
    ask(w, {Request::Overlay, false});
    ask(w, {Request::Overlay, true});
    const Change twice = plan(w, a);
    CHECK(twice.cover && !twice.engaged && twice.raised && plan(w, a) == Change{});
    ask(w, {Request::Safety});
    const Change c = plan(w, a);
    CHECK(c.hid && !c.cover && !c.uncover && !c.focused);
    ask(w, {Request::Safety});
    const Change back = plan(w, a);
    CHECK(back.showed && back.focused && !back.cover);
    CHECK(!ask(w, {Request::Quit}) && !ask(w, {Request::Menus}) && !ask(w, {Request::Remote, true}));
}

TEST("OpenGL is there, twice") {
    const auto s = open(std::pair(64, 64));
    Gl gl;
    std::string why;
    CHECK(gl.load(why));
    CHECK(!gl.program("nonsense", "nonsense", why) && !why.empty());
    Second second;
    CHECK(second.open() && wglGetCurrentDC() == s->dc());
    std::printf("  %s, %s, %llu MB of its own\n", reinterpret_cast<const char*>(glGetString(GL_VERSION)), gl.BufferStorage ? "4.4 or later" : "older than 4.4", static_cast<unsigned long long>(video_memory() >> 20));
}

}  // namespace

int main() { return check::run(); }
