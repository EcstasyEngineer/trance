#include "menu/window.h"

#include <dwmapi.h>
#include <imm.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace menu {

using ui::Event;

namespace {

constexpr UINT_PTR TIMER = 1;
constexpr UINT ROLLED = WM_APP + 1;
// Milliseconds that the pointer rests on a file before it is shown: the first, and the next while one is shown already.
constexpr std::uint64_t REST_FIRST = 180, REST_NEXT = 60;
// How often to ask Windows for the front. It may say no while the window is being made.
constexpr int TRIES = 12;
// Milliseconds without a drawing until its memory is given back.
constexpr std::uint64_t REST = 1500;

Mods mods_now() { return {GetKeyState(VK_SHIFT) < 0, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_MENU) < 0}; }

SIZE outer(HWND hwnd, float w, float h, float scale) {
    RECT r{0, 0, std::lround(w * scale), std::lround(h * scale)};
    AdjustWindowRectExForDpi(&r, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)), static_cast<UINT>(std::lround(scale * 96)));
    return {r.right - r.left, r.bottom - r.top};
}

bool is_above(HWND hwnd) { return (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; }

}  // namespace

std::uint64_t clock_ms() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return static_cast<std::uint64_t>(t.QuadPart / (f.QuadPart / 1000));
}

// Now and then Windows reports success and leaves the window where it was. Asking again does nothing then, but asking for the opposite
// first does.
bool set_above(HWND hwnd, bool on) {
    const auto put = [&](bool up) { SetWindowPos(hwnd, up ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE); };
    put(on);
    if (is_above(hwnd) == on) return true;
    put(!on);
    put(on);
    return is_above(hwnd) == on;
}

Window::Window(Model& m, show::Disk& disk, const Options& options, std::function<void(const Ask&)> ask)
    : m_(m), disk_(disk), read_(options.read), ask_(std::move(ask)), reel_(options.plays, [this] { PostMessageW(hwnd_, ROLLED, 0, 0); }) {}

Window::~Window() {
    if (reader_) drop_reader(std::exchange(reader_, nullptr));
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }
}

bool Window::open(bool unseen) {
    unseen_ = unseen;
    if (unseen_) {
        // What somebody holds down at the real keyboard is not meant for a window in a test. This is the state of this thread alone.
        BYTE none[256]{};
        SetKeyboardState(none);
    }
    if (!texts_.ok()) return false;
    const HINSTANCE self = GetModuleHandleW(nullptr);
    WNDCLASSEXW c{.cbSize = sizeof c, .lpfnWndProc = proc, .hInstance = self, .hIcon = LoadIconW(self, MAKEINTRESOURCEW(1)), .hCursor = LoadCursorW(nullptr, IDC_ARROW), .lpszClassName = WINDOW_CLASS};
    RegisterClassExW(&c);
    // For the whole thread, since it measures the window from outside of its messages too.
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    hwnd_ = CreateWindowExW(0, WINDOW_CLASS, L"", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, nullptr, nullptr, self, this);
    if (!hwnd_) return false;
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    scale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96;
    MONITORINFO on{.cbSize = sizeof on};
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &on);
    // In the middle of the screen, and no larger than that.
    SIZE size = outer(hwnd_, WIDTH, HEIGHT, scale_);
    size = {std::min(size.cx, on.rcWork.right - on.rcWork.left), std::min(size.cy, on.rcWork.bottom - on.rcWork.top)};
    const LONG x = (on.rcWork.left + on.rcWork.right - size.cx) / 2, y = (on.rcWork.top + on.rcWork.bottom - size.cy) / 2;
    SetWindowPos(hwnd_, nullptr, x, y, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
    build();
    if (!unseen_) {
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        // At once, so that it is never seen empty.
        UpdateWindow(hwnd_);
    }
    return true;
}

void Window::build() {
    RECT r{};
    GetClientRect(hwnd_, &r);
    scene_.scale(scale_);
    scene_.build(static_cast<float>(r.right) / scale_, static_cast<float>(r.bottom) / scale_, [this](ui::View& v) { draw(m_, v); });
    const std::wstring title = !m_.remote ? L"trance menus" : m_.joined.empty() ? L"tist" : L"tist: " + wide(m_.joined);
    if (title != title_) SetWindowTextW(hwnd_, (title_ = title).c_str());
    if (reader_) tell_reader(reader_);
}

void Window::redraw() {
    build();
    refresh();
}

// Asks for a drawing once everything else has been read. One pixel is enough to be asked; what differs is found out then.
void Window::refresh() {
    if (std::exchange(stale_, true)) return;
    const RECT one{0, 0, 1, 1};
    InvalidateRect(hwnd_, &one, FALSE);
}

void Window::paint() {
    RECT r{};
    GetClientRect(hwnd_, &r);
    std::vector<ui::Pixels> lost;
    const HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (GetUpdateRgn(hwnd_, region, FALSE) > NULLREGION) {
        std::vector<std::uint64_t> data(GetRegionData(region, 0, nullptr) / 8 + 1);
        auto* all = reinterpret_cast<RGNDATA*>(data.data());
        if (GetRegionData(region, static_cast<DWORD>(data.size() * 8), all)) {
            const auto* one = reinterpret_cast<const RECT*>(all->Buffer);
            for (DWORD i = 0; i < all->rdh.nCount; ++i) lost.push_back({one[i].left, one[i].top, one[i].right, one[i].bottom});
        }
    }
    ValidateRect(hwnd_, nullptr);
    if (std::exchange(stale_, false)) std::erase(lost, ui::Pixels{0, 0, 1, 1});
    if (r.right > 0 && r.bottom > 0) {
        const HDC dc = GetDC(hwnd_);
        SetRectRgn(region, 0, 0, 0, 0);
        surface_.draw(dc, scene_, {0, 0, r.right, r.bottom}, scale_, lost, region);
        ReleaseDC(hwnd_, dc);
        if (GetRgnBox(region, &r) > NULLREGION) InvalidateRgn(hwnd_, region, FALSE);
        ++drawn_;
        rest_at_ = clock_ms() + REST;
    }
    DeleteObject(region);
}

// All of it, for whoever asks the window for a picture of itself.
void Window::print(HDC to) {
    RECT r{};
    GetClientRect(hwnd_, &r);
    ui::Surface all(texts_);
    all.draw(to, scene_, {0, 0, r.right, r.bottom}, scale_, {}, nullptr);
}

void Window::carry_out(std::vector<Act> acts) {
    for (Act& a : acts) {
        Wishes w;
        on(m_, std::move(a), w);
        do_chores(m_, disk_, read_);
        if (w.settle) {
            settle_ = w.settle;
            settle_at_ = clock_ms() + SETTLE;
        }
        if (w.quit) closed_ = true;
        if (m_.copied) put(*std::exchange(m_.copied, {}));
        if (std::exchange(m_.wants_paste, false)) {
            std::string text = get();
            if (!text.empty()) carry_out({{.what = Act::Do::Pasted, .text = std::move(text), .grid = a.grid}});
        }
        if (w.scroll != 0) {
            build();
            scene_.scroll(w.scroll);
        }
    }
}

void Window::act(Act a) {
    std::vector<Act> one;
    one.push_back(std::move(a));
    carry_out(std::move(one));
    redraw();
}

// Shows more of what the pointer or the keyboard is on, once it has stayed there.
void Window::look_closer() {
    const std::string_view now = scene_.pointed();
    if (now == peek_) return;
    peek_ = now;
    peek_at_ = clock_ms() + (now.empty() || m_.preview ? REST_NEXT : REST_FIRST);
}

void Window::event(const Event& e) {
    std::vector<Act> acts;
    const bool different = scene_.input(e, *this, acts);
    if (acts.empty()) {
        // Only the page moved, or what is under the pointer is another.
        if (!different) return look_closer();
        scene_.settle();
        if (!scene_.covered()) build();
        refresh();
        look_closer();
        return;
    }
    carry_out(std::move(acts));
    redraw();
    look_closer();
}

void Window::take(Answer answer) {
    if (got(m_, std::move(answer), read_)) redraw();
}

void Window::go(Section to) { act({.what = Act::Do::Go, .section = to}); }

DWORD Window::tick() {
    const std::uint64_t now = clock_ms();
    bool different = false;
    while (auto ask = next_ask(m_, now)) ask_(*ask);
    if (overdue(m_, now)) different = true;
    if (settle_at_ <= now) {
        settle_at_ = UINT64_MAX;
        carry_out({{.what = Act::Do::Settle, .n = settle_}});
        different = true;
    }
    if (peek_at_ <= now) {
        peek_at_ = UINT64_MAX;
        carry_out({{.what = Act::Do::Peek, .text = m_.theme.empty() ? "" : peek_}});
        different = true;
    }
    if (clip_ != m_.clip) reel_.play(clip_ = m_.clip);
    const bool follows = (m_.section == Section::Themes && !m_.theme.empty()) || m_.draft;
    if (follows && disk_at_ + DISK_EVERY <= now) {
        disk_at_ = now;
        different = follow_disk(m_, disk_) || different;
    }
    if (different) redraw();
    if (fronts_ > 0) {
        --fronts_;
        if (GetForegroundWindow() == hwnd_) fronts_ = 0;
        else {
            if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
            // In front to look at, even if Windows keeps the keyboard where it is.
            set_above(hwnd_, true);
            if (!above_) set_above(hwnd_, false);
            SetForegroundWindow(hwnd_);
        }
    }
    if (rest_at_ <= now) {
        rest_at_ = UINT64_MAX;
        surface_.rest();
    }
    std::uint64_t next = std::min({settle_at_, rest_at_, peek_at_, next_ask_at(m_)});
    if (m_.sent && !m_.slow) next = std::min(next, m_.sent_at + SLOW);
    if (follows) next = std::min(next, disk_at_ + DISK_EVERY);
    if (fronts_ > 0) next = std::min(next, now + 30);
    return next == UINT64_MAX ? INFINITE : next > now ? static_cast<DWORD>(std::min<std::uint64_t>(next - now, 60'000)) : 0;
}

void Window::keep_above(bool on) {
    above_ = on;
    set_above(hwnd_, on);
}

void Window::to_front() {
    if (!unseen_) fronts_ = TRIES;
}

std::string Window::get() {
    std::string text;
    if (unseen_ || !OpenClipboard(hwnd_)) return text;
    if (const HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* s = static_cast<const wchar_t*>(GlobalLock(h))) {
            text = narrow({s, wcsnlen(s, GlobalSize(h) / sizeof(wchar_t))});
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return text;
}

void Window::put(const std::string& text) {
    if (unseen_ || !OpenClipboard(hwnd_)) return;
    std::wstring w;
    for (const wchar_t c : wide(text)) {
        if (c == L'\n') w += L'\r';
        w += c;
    }
    EmptyClipboard();
    const size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    if (const HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* to = GlobalLock(h)) {
            memcpy(to, w.c_str(), bytes);
            GlobalUnlock(h);
        }
        if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
    }
    CloseClipboard();
}

void Window::pointer(Event::Kind kind, LPARAM l) {
    const POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    if (kind == Event::Kind::Down) {
        const DWORD now = static_cast<DWORD>(GetMessageTime());
        const bool again = now - press_at_ <= GetDoubleClickTime() && std::abs(p.x - press_.x) <= GetSystemMetrics(SM_CXDOUBLECLK) && std::abs(p.y - press_.y) <= GetSystemMetrics(SM_CYDOUBLECLK);
        clicks_ = again ? clicks_ % 3 + 1 : 1;
        press_at_ = now;
        press_ = p;
    }
    event({.kind = kind, .x = static_cast<float>(p.x) / scale_, .y = static_cast<float>(p.y) / scale_, .clicks = clicks_, .mods = mods_now()});
}

LRESULT CALLBACK Window::proc(HWND hwnd, UINT what, WPARAM w, LPARAM l) {
    if (what == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || !self->hwnd_) return DefWindowProcW(hwnd, what, w, l);
    return self->handle(what, w, l);
}

LRESULT Window::handle(UINT what, WPARAM w, LPARAM l) {
    switch (what) {
        case WM_PAINT: paint(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PRINTCLIENT: print(reinterpret_cast<HDC>(w)); return 0;
        case WM_SIZE:
            if (w == SIZE_MINIMIZED) return 0;
            surface_.forget();
            redraw();
            return 0;
        case WM_DPICHANGED: {
            scale_ = static_cast<float>(HIWORD(w)) / 96;
            const RECT* r = reinterpret_cast<const RECT*>(l);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            redraw();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            const SIZE least = outer(hwnd_, MIN_W, MIN_H, scale_);
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {least.cx, least.cy};
            return 0;
        }
        // While an edge is dragged Windows runs a loop of its own; what is due is done from in there.
        case WM_ENTERSIZEMOVE: SetTimer(hwnd_, TIMER, 50, nullptr); return 0;
        case WM_EXITSIZEMOVE: KillTimer(hwnd_, TIMER); return 0;
        case WM_TIMER: tick(); return 0;
        case WM_MOUSEMOVE:
            if (!inside_) {
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd_, 0};
                inside_ = TrackMouseEvent(&t) != FALSE;
            }
            pointer(Event::Kind::Move, l);
            return 0;
        case WM_MOUSELEAVE:
            inside_ = false;
            event({.kind = Event::Kind::Out});
            return 0;
        case WM_LBUTTONDOWN:
            // One in a test must not take the mouse from whoever works here.
            if (!unseen_) SetCapture(hwnd_);
            pointer(Event::Kind::Down, l);
            return 0;
        case WM_LBUTTONUP:
            pointer(Event::Kind::Up, l);
            ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED: event({.kind = Event::Kind::Cancel}); return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd_, &p);
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            const float notch = lines == WHEEL_PAGESCROLL ? 400.0f : static_cast<float>(std::min(lines, 100u)) * 8;
            event({.kind = Event::Kind::Wheel, .x = static_cast<float>(p.x) / scale_, .y = static_cast<float>(p.y) / scale_, .dy = -static_cast<float>(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA * notch});
            return 0;
        }
        case WM_KEYDOWN:
            event({.kind = Event::Kind::Key, .key = static_cast<std::uint32_t>(w), .mods = mods_now(), .again = (l & 1 << 30) != 0});
            return 0;
        case WM_CHAR: {
            const auto c = static_cast<wchar_t>(w);
            if (c < 32 || c == 127) return 0;
            std::wstring s;
            if (IS_HIGH_SURROGATE(c)) {
                half_ = c;
                return 0;
            }
            if (IS_LOW_SURROGATE(c)) s += half_;
            s += c;
            event({.kind = Event::Kind::Text, .mods = mods_now(), .text = narrow(s)});
            return 0;
        }
        case WM_IME_STARTCOMPOSITION: {
            // Composed characters appear where they will go.
            const ui::Rect at = scene_.caret();
            if (const HIMC ime = ImmGetContext(hwnd_)) {
                COMPOSITIONFORM f{.dwStyle = CFS_POINT, .ptCurrentPos = {std::lround(at.x * scale_), std::lround(at.y * scale_)}};
                ImmSetCompositionWindow(ime, &f);
                ImmReleaseContext(hwnd_, ime);
            }
            break;
        }
        case ROLLED:
            if (auto still = reel_.take(); still && clip_ == m_.clip) {
                roll(m_, std::move(*still));
                redraw();
            }
            return 0;
        case WM_CLOSE: act({.what = Act::Do::Shut}); return 0;
        case WM_GETOBJECT:
            // Only screen readers ask, so nothing of theirs is loaded before.
            if (static_cast<long>(l) == -25 /* UiaRootObjectId */) {
                if (!reader_) reader_ = reader_for(*this);
                if (reader_) return answer_reader(reader_, hwnd_, w, l);
            }
            break;
        default: break;
    }
    return DefWindowProcW(hwnd_, what, w, l);
}

}  // namespace menu
