#include "stage/tray.h"

#include <shellapi.h>

#include <cstring>

namespace stage {

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
// Not WM_CLOSE, which others send: `taskkill` to the first window it finds.
constexpr UINT WM_TRAY_STOP = WM_APP + 3;
// Added to an entry that is not ticked, and so asks to be.
constexpr UINT TURN_ON = 16;

constexpr UINT id_of(Request::Kind k) { return static_cast<UINT>(k) + 1; }

bool put(UINT format, const void* bytes, std::size_t size) {
    const HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!block) return false;
    if (void* const at = GlobalLock(block)) {
        std::memcpy(at, bytes, size);
        GlobalUnlock(block);
        // From here on the memory belongs to Windows, unless it says no.
        if (SetClipboardData(format, block)) return true;
    }
    GlobalFree(block);
    return false;
}

}  // namespace

bool ask(Wanted& w, const Request& r) {
    switch (r.kind) {
        case Request::Safety: w.hidden = !w.hidden; return true;
        case Request::Hidden: w.hidden = r.on; return true;
        case Request::Paused: w.paused = r.on; return true;
        case Request::Overlay:
            w.overlay = r.on;
            // On and off again within one frame comes to nothing, though two changes were seen.
            w.reassert = true;
            return true;
        default: return false;
    }
}

std::optional<Request> request_of(UINT id) {
    const UINT kind = id & ~TURN_ON;
    if (kind < id_of(Request::Safety) || kind > id_of(Request::Quit)) return std::nullopt;
    return Request{static_cast<Request::Kind>(kind - 1), (id & TURN_ON) != 0};
}

HMENU tray_menu(unsigned status) {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return nullptr;
    const auto state = [&](int bit, Request::Kind k, const wchar_t* text) {
        const bool on = status >> bit & 1;
        AppendMenuW(menu, on ? MF_CHECKED : 0, on ? id_of(k) : id_of(k) | TURN_ON, text);
    };
    state(0, Request::Hidden, L"Hidden\tShift+F11");
    state(1, Request::Paused, L"Paused");
    state(2, Request::Overlay, L"Overlay");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    state(3, Request::Remote, L"Allow remote control");
    // Of no use while nobody is let in.
    AppendMenuW(menu, status & 8 ? 0 : MF_GRAYED, id_of(Request::CopyCode), L"Copy pairing code");
    AppendMenuW(menu, 0, id_of(Request::Menus), L"Menus\tF2");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, 0, id_of(Request::Quit), L"Quit");
    // Bold, because a double click on the icon does it.
    SetMenuDefaultItem(menu, id_of(Request::Menus), FALSE);
    return menu;
}

Tray::Tray(bool icon, bool key, std::function<void(Request&)> first) : first_(std::move(first)), wants_icon_(icon), wants_key_(key) {
    const HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread_ = std::thread([=, this] { run(icon, key, ready); });
    WaitForSingleObject(ready, INFINITE);
    CloseHandle(ready);
}

Tray::~Tray() {
    if (const HWND h = hwnd_) PostMessageW(h, WM_TRAY_STOP, 0, 0);
    thread_.join();
}

std::optional<Request> Tray::next() {
    const std::lock_guard hold(lock_);
    if (asked_.empty()) return std::nullopt;
    const Request r = asked_.front();
    asked_.erase(asked_.begin());
    return r;
}

std::optional<std::string> Tray::trouble() {
    const unsigned s = started_;
    if (told_ || !s) return std::nullopt;
    told_ = true;
    if (!hwnd_) return "There is no icon in the tray and no Shift+F11: Windows gave no window for them.";
    std::string words;
    if (wants_icon_ && !(s & 2)) words = "Windows did not take the icon for the tray.";
    if (wants_key_ && !(s & 4)) words += (words.empty() ? "" : " ") + std::string("Shift+F11 belongs to another program, perhaps another trance. The tray icon hides this one.");
    return words;
}

void Tray::push(Request r) {
    if (first_) first_(r);
    {
        const std::lock_guard hold(lock_);
        // Nobody listens any more.
        if (asked_.size() < 256) asked_.push_back(r);
    }
    if (const HANDLE e = event_) SetEvent(e);
}

void Tray::pick(UINT id) {
    const auto r = request_of(id);
    if (r && (r->kind != Request::Quit || !(status_ & 16) || sure())) push(*r);
}

// Asks whoever chose Quit, in a box of Windows' own. It holds up only this thread. False too while it is open already.
bool Tray::sure() {
    if (asking_) return false;
    asking_ = true;
    // On top, as the show may lie over everything.
    const bool yes = MessageBoxW(hwnd_, L"The changes to this show are not saved. Quit anyway?", L"trance", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_SETFOREGROUND | MB_TOPMOST) == IDYES;
    asking_ = false;
    return yes;
}

bool Tray::icon(DWORD what) {
    NOTIFYICONDATAW d{.cbSize = sizeof d, .hWnd = hwnd_, .uID = 1, .uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP, .uCallbackMessage = WM_TRAY, .hIcon = own_icon(SM_CXSMICON)};
    std::memcpy(d.szTip, L"trance", sizeof L"trance");
    return Shell_NotifyIconW(what, &d);
}

void Tray::open_menu() {
    const HMENU menu = tray_menu(status_);
    if (!menu) return;
    // As Windows' documents have it: the owner has to be in front, or a click elsewhere does not close the menu, and the empty message
    // afterwards keeps it from coming back.
    SetForegroundWindow(hwnd_);
    POINT at{};
    GetCursorPos(&at);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, at.x, at.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK Tray::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        auto* const t = static_cast<Tray*>(reinterpret_cast<const CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(t));
        t->hwnd_ = hwnd;
    }
    auto* const t = reinterpret_cast<Tray*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return t ? t->on(msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
}

LRESULT Tray::on(UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
        case WM_TRAY:
            if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) open_menu();
            if (LOWORD(l) == WM_LBUTTONDBLCLK) {
                // Windows lets a program come to the front right after a click on its icon, but not a moment later, when the menus are
                // there. Whoever is in front may hand that on. Without an icon nobody clicked.
                if (started_ & 2) SetForegroundWindow(hwnd_);
                push({Request::Menus});
            }
            return 0;
        case WM_TRAY_STOP: DestroyWindow(hwnd_); return 0;
        case WM_CLOSE:
            // Only from outside. Taking it as the end of this window alone would leave a hidden player with no way back.
            push({Request::Quit});
            return 0;
        case WM_HOTKEY:
            if (w == 1) push({Request::Safety});
            return 0;
        case WM_COMMAND: pick(LOWORD(w)); return 0;
        case WM_DESTROY:
            if (started_ & 4) UnregisterHotKey(hwnd_, 1);
            if (started_ & 2) icon(NIM_DELETE);
            PostQuitMessage(0);
            return 0;
    }
    // Explorer says this to all when it starts again, having forgotten every icon.
    if (taskbar_ && msg == taskbar_) {
        if (icon(NIM_ADD)) started_ |= 2;
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, w, l);
}

void Tray::run(bool want_icon, bool want_key, HANDLE ready) {
    const HINSTANCE self = GetModuleHandleW(nullptr);
    const WNDCLASSW c{.lpfnWndProc = procedure, .hInstance = self, .lpszClassName = L"trance_system_control"};
    RegisterClassW(&c);
    // Hidden rather than one for messages only, which would not hear Explorer.
    const HWND h = CreateWindowExW(0, c.lpszClassName, L"trance", 0, 0, 0, 64, 64, nullptr, nullptr, self, this);
    hwnd_ = h;
    SetEvent(ready);
    if (!h) {
        started_ = 1;
        return;
    }
    unsigned done = 1;
    if (want_icon) {
        taskbar_ = RegisterWindowMessageW(L"TaskbarCreated");
        // Explorer can take seconds over it.
        if (icon(NIM_ADD)) done |= 2;
    }
    // Holding the key must not flicker.
    if (want_key && RegisterHotKey(h, 1, MOD_SHIFT | MOD_NOREPEAT, VK_F11)) done |= 4;
    started_ = done;
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

bool put_text(HWND owner, std::string_view text) {
    std::wstring wide(text.size(), 0);
    wide.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size()))));
    bool open = false;
    for (int i = 0; i < 10 && !open; ++i) {
        open = OpenClipboard(owner);
        if (!open) Sleep(5);
    }
    if (!open) return false;
    EmptyClipboard();
    const DWORD no = 0;
    for (const wchar_t* name : {L"ExcludeClipboardContentFromMonitorProcessing", L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard"})
        put(RegisterClipboardFormatW(name), &no, sizeof no);
    const bool ok = put(CF_UNICODETEXT, wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
    CloseClipboard();
    return ok;
}

}  // namespace stage
