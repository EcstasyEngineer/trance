#include "stage/screen.h"

#include <GL/gl.h>
#include <dwmapi.h>

#include <algorithm>
#include <array>

namespace stage {

namespace {

constexpr DWORD BORDERLESS = WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
constexpr DWORD FRAMED = WS_OVERLAPPEDWINDOW | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
constexpr LONG_PTR OVERLAY = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
constexpr UINT QUIET = SWP_NOZORDER | SWP_NOACTIVATE;
constexpr UINT RESTYLE = SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_FRAMECHANGED;

int wide(const RECT& r) { return r.right - r.left; }
int high(const RECT& r) { return r.bottom - r.top; }

RECT monitor_of(HWND hwnd) {
    MONITORINFO info{.cbSize = sizeof info};
    if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info)) return info.rcMonitor;
    return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

// Sizes the frame so that what is inside is `w` by `h` at the window's own DPI, in the middle of the work area. A window larger than the
// screen starts at the corner, so that its title bar can still be reached.
void fit_client(HWND hwnd, int w, int h) {
    RECT r{0, 0, w, h}, work{};
    AdjustWindowRectExForDpi(&r, FRAMED, FALSE, 0, GetDpiForWindow(hwnd));
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    SetWindowPos(hwnd, nullptr, work.left + std::max((wide(work) - wide(r)) / 2, 0), work.top + std::max((high(work) - high(r)) / 2, 0),
                 wide(r), high(r), QUIET);
}

template <class F>
F wgl(const char* name) {
    const auto at = reinterpret_cast<std::intptr_t>(wglGetProcAddress(name));
    return at >= -1 && at <= 3 ? nullptr : reinterpret_cast<F>(at);
}

// 0 and 1 both mean "the hardware's own".
std::uint32_t named_hz(DWORD hz) { return hz <= 1 ? 0 : hz; }

}  // namespace

// What Windows has told the window, until somebody asks. It has room for as much as can matter, and never allocates.
struct Screen::Inbox {
    std::array<Event, 64> ring;
    std::uint64_t head = 0, tail = 0;
    // The last size told, so that showing or restyling a window does not tell one that did not change.
    LPARAM size = 0;
    HMONITOR monitor = nullptr;

    void push(const Event& e) {
        // Nobody has asked for 64 events: the newest is dropped.
        if (head - tail < ring.size()) ring[head++ % ring.size()] = e;
    }
    // Of these only the last one matters.
    void push_last(const Event& e) {
        if (head > tail && ring[(head - 1) % ring.size()].kind == e.kind) ring[(head - 1) % ring.size()] = e;
        else push(e);
    }
};

LRESULT CALLBACK Screen::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<const CREATESTRUCTW*>(l)->lpCreateParams));
    auto* const box = reinterpret_cast<Inbox*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!box) return DefWindowProcW(hwnd, msg, w, l);
    switch (msg) {
        case WM_CLOSE:
            // The program decides.
            box->push({.kind = Event::Close});
            return 0;
        case WM_SIZE:
            // A minimise tells a size of nothing, which is not one to draw at.
            if (w != SIZE_MINIMIZED && std::exchange(box->size, l & 0xFFFFFFFF) != (l & 0xFFFFFFFF))
                box->push_last({.kind = Event::Resized, .width = LOWORD(l), .height = HIWORD(l)});
            return 0;
        case WM_MOVE: {
            const HMONITOR now = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), was = std::exchange(box->monitor, now);
            if (was && was != now) box->push_last({.kind = Event::Display});
            return 0;
        }
        case WM_DISPLAYCHANGE: box->push_last({.kind = Event::Display}); break;
        case WM_SETFOCUS: box->push({.kind = Event::FocusGained}); return 0;
        case WM_KILLFOCUS: box->push({.kind = Event::FocusLost}); return 0;
        case WM_ERASEBKGND:
            // OpenGL paints every pixel; erasing first would flicker.
            return 1;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            box->push({.kind = Event::KeyDown, .key = static_cast<unsigned>(w & 0xFF), .shift = GetKeyState(VK_SHIFT) < 0,
                       .ctrl = GetKeyState(VK_CONTROL) < 0, .alt = GetKeyState(VK_MENU) < 0, .repeat = (l & 0x40000000) != 0});
            // Alt+F4 is made by Windows; a bare Alt or F10 would open a menu that is not there.
            if (msg == WM_SYSKEYDOWN && w != VK_MENU && w != VK_F10) break;
            return 0;
        case WM_KEYUP:
        case WM_SYSKEYUP: return 0;
        case WM_SYSCOMMAND:
            // It would stall the show in an empty menu.
            if ((w & 0xFFF0) == SC_KEYMENU) return 0;
            break;
        case WM_GETMINMAXINFO:
            // Without this Windows makes a window as large as the display, frame included, smaller than was asked.
            reinterpret_cast<MINMAXINFO*>(l)->ptMaxTrackSize = {50000, 50000};
            return 0;
        case WM_DPICHANGED:
            // The frame that Windows suggests is right for a window that has one. It would push the others off the edges they fit.
            if ((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) && !(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED)) {
                const RECT& r = *reinterpret_cast<const RECT*>(l);
                SetWindowPos(hwnd, nullptr, r.left, r.top, wide(r), high(r), QUIET);
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

std::unique_ptr<Screen> Screen::open(const wchar_t* title, const Options& o, std::string& why) {
    // Fails harmlessly once the program has chosen.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::unique_ptr<Screen> s(new Screen);
    s->inbox_ = std::make_unique<Inbox>();
    s->vsync_ = o.vsync;
    s->unmapped_ = o.unmapped;
    s->applied_.windowed = o.framed.has_value();
    const HINSTANCE self = GetModuleHandleW(nullptr);
    const WNDCLASSEXW c{.cbSize = sizeof c, .style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC, .lpfnWndProc = procedure, .hInstance = self,
                        .hIcon = own_icon(SM_CXICON), .hCursor = LoadCursorW(nullptr, IDC_ARROW), .lpszClassName = L"trance_stage", .hIconSm = own_icon(SM_CXSMICON)};
    if (!RegisterClassExW(&c) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return why = "Windows gives no window", nullptr;
    s->hwnd_ = CreateWindowExW(0, c.lpszClassName, title, o.framed ? FRAMED : BORDERLESS, 0, 0, 64, 64, nullptr, nullptr, self, s->inbox_.get());
    if (!s->hwnd_) return why = "Windows gives no window", nullptr;
    if (o.framed) fit_client(s->hwnd_, o.framed->first, o.framed->second);
    else SetWindowPos(s->hwnd_, nullptr, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), QUIET);
    if (!s->attach(why)) return nullptr;
    // Making the window gave it a size; whoever opened it starts from `size`.
    s->inbox_->tail = s->inbox_->head;
    s->swap_interval_ = wgl<int(APIENTRY*)(int)>("wglSwapIntervalEXT");
    s->vsync_ = s->vsync_ && s->swap_interval_;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    s->frequency_ = f.QuadPart;
    // Sharp timers came with Windows 10 1803.
    s->timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!s->timer_) s->timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    s->pace();
    s->raise();
    return s;
}

bool Screen::attach(std::string& why) {
    dc_ = GetDC(hwnd_);
    const PIXELFORMATDESCRIPTOR p{.nSize = sizeof p, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
                                  .iPixelType = PFD_TYPE_RGBA, .cColorBits = 32, .cAlphaBits = 8};
    const int n = ChoosePixelFormat(dc_, &p);
    if (!n || !SetPixelFormat(dc_, n, &p)) return why = "the graphics driver has no picture format for the window", false;
    rc_ = wglCreateContext(dc_);
    if (!rc_ || !wglMakeCurrent(dc_, rc_)) return why = "the graphics driver gives no OpenGL", false;
    upgrade();
    return true;
}

// OpenGL 4.5 or the best below it. The version is asked for because OpenXR runtimes refuse a context outside of a range. The compatible
// kind has to be asked for by name: from 3.2 on the usual one refuses the shaders and GL_QUADS.
void Screen::upgrade() {
    const auto create = wgl<HGLRC(APIENTRY*)(HDC, HGLRC, const int*)>("wglCreateContextAttribsARB");
    if (!create) return;
    for (const int version : {45, 44, 43, 42, 41, 40, 33, 32, 31, 30, 21}) {
        const int wanted[] = {0x2091, version / 10, 0x2092, version % 10, 0x9126, 2, 0};
        const HGLRC rc = create(dc_, nullptr, wanted);
        if (!rc) continue;
        wglMakeCurrent(dc_, rc);
        wglDeleteContext(rc_);
        rc_ = rc;
        return;
    }
}

Screen::~Screen() {
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
    if (timer_) CloseHandle(timer_);
    wglMakeCurrent(nullptr, nullptr);
    if (rc_) wglDeleteContext(rc_);
    if (dc_) ReleaseDC(hwnd_, dc_);
    if (hwnd_) DestroyWindow(hwnd_);
}

void Screen::first(Wanted& w) {
    reconcile(w);
    if (w.hidden) return;
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    present();
    // Windows may ignore what a window asks for before it was ever shown, so an overlay is unseen until `reconcile` has asked again.
    if (w.overlay) cloak(true);
    if (!unmapped_) ShowWindow(hwnd_, w.overlay ? SW_SHOWNOACTIVATE : SW_SHOW);
    w.reassert = w.overlay;
    w.focus = !w.overlay;
}

// Off the display, although it counts as shown.
void Screen::cloak(bool on) {
    cloaked_ = on;
    const BOOL value = on;
    DwmSetWindowAttribute(hwnd_, DWMWA_CLOAK, &value, sizeof value);
}

// The window goes first: without the overlay it is solid, and would be seen so. Nothing of the overlay stays, or a window that comes
// back would let clicks through.
void Screen::hide() {
    ShowWindow(hwnd_, SW_HIDE);
    if (before_) uncover();
    raise();
}

// Puts the hidden window above the program's other hidden ones, which OpenGL drivers make. Tools that ask a program without a window to
// close, such as `taskkill`, ask the topmost, and a driver's would swallow it.
void Screen::raise() { SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE); }

// Gives the window a frame, where it last had one, or takes it away and covers the display it is on. Not for an overlay.
void Screen::frame(bool on) {
    const LONG_PTR old = GetWindowLongPtrW(hwnd_, GWL_STYLE), shown = old & WS_VISIBLE;
    const RECT m = monitor_of(hwnd_);
    if (on) {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, static_cast<LONG_PTR>(FRAMED) | shown);
        if (place_) {
            SetWindowPos(hwnd_, nullptr, place_->left, place_->top, wide(*place_), high(*place_), QUIET | SWP_FRAMECHANGED);
        } else {
            fit_client(hwnd_, wide(m) * 2 / 3, high(m) * 2 / 3);
            SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, RESTYLE | SWP_NOZORDER);
        }
        return;
    }
    // One that fills the screen or is minimised goes back first, or Windows would keep it so without a frame.
    if (old & (WS_MAXIMIZE | WS_MINIMIZE)) ShowWindow(hwnd_, SW_RESTORE);
    RECT r;
    if (GetWindowRect(hwnd_, &r)) place_ = r;
    SetWindowLongPtrW(hwnd_, GWL_STYLE, static_cast<LONG_PTR>(BORDERLESS) | shown);
    SetWindowPos(hwnd_, nullptr, m.left, m.top, wide(m), high(m), QUIET | SWP_FRAMECHANGED);
}

void Screen::cover_display() {
    if (applied_.windowed || before_ || (GetWindowLongPtrW(hwnd_, GWL_STYLE) & (WS_CAPTION | WS_MINIMIZE))) return;
    const RECT m = monitor_of(hwnd_);
    RECT r;
    if (GetWindowRect(hwnd_, &r) && EqualRect(&r, &m)) return;
    SetWindowPos(hwnd_, nullptr, m.left, m.top, wide(m), high(m), QUIET);
}

// Takes the keyboard, or flashes the taskbar's button when Windows refuses. A window that nobody can see takes nothing.
void Screen::focus() {
    if (unmapped_ || !IsWindowVisible(hwnd_)) return;
    if (!SetForegroundWindow(hwnd_)) FlashWindow(hwnd_, TRUE);
    SetActiveWindow(hwnd_);
}

// Lets clicks through, translucent and on top. With `keep` it stays where it is among the windows on top: the menus may be above it,
// while somebody drags the slider for `opacity` in them.
//
// A pixel too much on every side, and taking the layered style off and on, keep Windows from giving a window that fills the screen
// exactly a path of its own that ignores its opacity.
void Screen::cover(float opacity, bool keep) {
    if (unmapped_) return;
    const LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (keep && before_ && (ex & OVERLAY) == OVERLAY && (ex & WS_EX_TOPMOST)) {
        SetLayeredWindowAttributes(hwnd_, 0, alpha_of(opacity), LWA_ALPHA);
        return;
    }
    // Without the layered style it is solid for a moment. Nobody is to see that of one that is an overlay already.
    const bool mine = (ex & WS_EX_LAYERED) && !cloaked_ && IsWindowVisible(hwnd_);
    if (mine) cloak(true);
    if (!before_) {
        RECT r;
        const bool ok = GetWindowRect(hwnd_, &r);
        before_ = Before{ex, ok ? std::optional(r) : std::nullopt};
    }
    const RECT m = monitor_of(hwnd_);
    SetWindowPos(hwnd_, nullptr, m.left - 1, m.top - 1, wide(m) + 2, high(m) + 2, QUIET | SWP_FRAMECHANGED);
    if (ex & WS_EX_LAYERED) {
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex & ~static_cast<LONG_PTR>(WS_EX_LAYERED));
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, RESTYLE | SWP_NOZORDER);
    }
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex | OVERLAY);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, keep && (ex & WS_EX_TOPMOST) ? RESTYLE | SWP_NOZORDER : RESTYLE);
    // Now and then, for a second or so at a time, Windows reports success and leaves the window where it was. Asking again does
    // nothing; leaving the windows on top first does.
    if (!(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, RESTYLE);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, RESTYLE);
    }
    SetLayeredWindowAttributes(hwnd_, 0, alpha_of(opacity), LWA_ALPHA);
    if (mine) cloak(false);
}

// Puts back exactly the style and the place from before, without taking the focus.
void Screen::uncover() {
    const LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (ex & WS_EX_LAYERED) SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
    const auto old = std::exchange(before_, std::nullopt);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, old ? old->ex_style : ex & ~OVERLAY);
    if (old && old->frame) {
        const RECT& r = *old->frame;
        SetWindowPos(hwnd_, HWND_NOTOPMOST, r.left, r.top, wide(r), high(r), SWP_NOACTIVATE | SWP_FRAMECHANGED);
    } else {
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, RESTYLE);
    }
}

Change plan(Wanted& w, Applied& a) {
    Change c;
    if (w.hidden != a.hidden) {
        a.hidden = w.hidden;
        if (w.hidden) {
            // Hiding takes the overlay off too.
            w.overlay = a.overlay = false;
            c.hid = true;
        } else {
            w.reassert = w.overlay;
            w.focus = c.showed = true;
        }
    }
    if (w.overlay != a.overlay || w.reassert || (w.overlay && w.opacity != a.opacity)) {
        if (w.overlay) {
            c.cover = true;
            c.engaged = !a.overlay;
            c.raised = c.engaged || w.reassert;
            w.focus = false;
        } else {
            c.uncover = w.focus = true;
        }
        a.overlay = w.overlay;
        a.opacity = w.opacity;
        w.reassert = false;
    }
    if (w.windowed && (*w.windowed && !w.overlay) != a.windowed) {
        a.windowed = *w.windowed && !w.overlay;
        c.reframe = true;
        // Another style makes the window forget its place among the others.
        if (w.overlay) c.cover = c.raised = true;
    }
    if (w.focus && !w.hidden) {
        // An overlay cannot take it, and what was asked must not wait for some later moment.
        c.focused = !w.overlay;
        w.focus = false;
    }
    return c;
}

Change Screen::reconcile(Wanted& w) {
    const Change c = plan(w, applied_);
    if (c.hid) hide();
    if (c.uncover) uncover();
    if (c.reframe) frame(applied_.windowed);
    if (c.showed && c.cover) cloak(true);
    if (c.showed && !unmapped_) ShowWindow(hwnd_, c.cover ? SW_SHOWNOACTIVATE : SW_SHOW);
    if (c.cover) cover(w.opacity, !c.raised);
    if (cloaked_) cloak(false);
    if (c.focused) focus();
    return c;
}

std::pair<std::uint32_t, std::uint32_t> Screen::size() const {
    RECT r{};
    GetClientRect(hwnd_, &r);
    return {static_cast<std::uint32_t>(r.right), static_cast<std::uint32_t>(r.bottom)};
}

std::optional<Event> Screen::poll() {
    const auto pop = [&]() -> std::optional<Event> {
        if (inbox_->tail == inbox_->head) return std::nullopt;
        return inbox_->ring[inbox_->tail++ % inbox_->ring.size()];
    };
    for (;;) {
        if (const auto e = pop()) return e;
        MSG m;
        // This also delivers what was sent and not posted, even when it then says that there is nothing.
        if (!PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) return pop();
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

void Screen::pace_externally(bool on) {
    if (on == external_) return;
    external_ = on;
    pace();
}

void Screen::pace() {
    const bool block = vsync_ && !external_;
    if (swap_interval_) swap_interval_(block);
    limit_ = block || external_ ? 0 : refresh_hz();
}

void Screen::present() {
    SwapBuffers(dc_);
    if (!limit_) return;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    due_ = next_due(due_, now.QuadPart, frequency_ / limit_);
    if (due_ <= now.QuadPart || !timer_) return;
    // Below zero it counts from now, in 100 ns.
    LARGE_INTEGER left{.QuadPart = (now.QuadPart - due_) * 10'000'000 / frequency_};
    if (SetWaitableTimer(timer_, &left, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer_, 1000);
}

std::pair<int, int> desktop_size() {
    // Before this the numbers would be scaled for a program that knows nothing of DPI.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    return {GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

std::uint32_t refresh_hz(HWND window) {
    DEVMODEW mode{.dmSize = sizeof mode};
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    const bool named = window && GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info);
    if (named && EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)) return named_hz(mode.dmDisplayFrequency);
    return EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) ? named_hz(mode.dmDisplayFrequency) : 0;
}

HICON own_icon(int across) {
    const int side = GetSystemMetrics(across);
    const auto own = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, side, side, LR_SHARED));
    return own ? own : LoadIconW(nullptr, IDI_APPLICATION);
}

}  // namespace stage
