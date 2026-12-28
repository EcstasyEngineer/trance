// What works when the window cannot be reached: an icon in the tray with a menu, and Shift+F11 anywhere, which hides everything.
//
// Each entry is there because the window may not hear you: an overlay lets clicks through and gets no keys, and a hidden player has no
// window. What is on is ticked, and the words never change.
#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "stage/screen.h"

namespace stage {

struct Request {
    // `Safety` is Shift+F11: hide everything, or show it again. `CopyCode`: put the pairing code on the clipboard, with `put_text`.
    enum Kind { Safety, Hidden, Paused, Overlay, Remote, CopyCode, Menus, Quit } kind;
    // An entry with a tick asks for the opposite of the tick that was seen, for the state can change under an open menu.
    bool on = false;
    bool operator==(const Request&) const = default;
};

// What is ticked.
struct Status {
    bool hidden = false, paused = false, overlay = false, remote = false;
    // Quitting would lose changes of the settings, so choosing it asks first.
    bool unsaved = false;
    bool operator==(const Status&) const = default;
};

// Writes a request into `w` if it is about the window or the pause. False: it is for somebody else.
bool ask(Wanted& w, const Request& r);

// A thread of its own, since an open menu holds up whoever opened it. Icon and key go when this does. Any thread may call it.
class Tray {
public:
    // `first` is called on the tray's own thread for each request before anybody else gets it, and may put another in its place. The tests
    // leave out the icon and the key.
    explicit Tray(bool icon = true, bool key = true, std::function<void(Request&)> first = {});
    ~Tray();
    Tray(const Tray&) = delete;
    Tray& operator=(const Tray&) = delete;

    // The next thing asked for, the oldest first.
    std::optional<Request> next();
    // `event` is set whenever something is asked, for a thread that waits. It must outlive the tray.
    void notify(HANDLE event) { event_ = event; }
    void show(const Status& s) { status_ = s.hidden * 1u + s.paused * 2u + s.overlay * 4u + s.remote * 8u + s.unsaved * 16u; }
    // What went wrong with the icon and the key, in words, once that is known; empty if nothing did.
    std::optional<std::string> trouble();
    HWND window() const { return hwnd_; }

private:
    static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    LRESULT on(UINT msg, WPARAM w, LPARAM l);
    void run(bool icon, bool key, HANDLE ready);
    void push(Request r);
    void pick(UINT id);
    void open_menu();
    bool sure();
    bool icon(DWORD what);

    const std::function<void(Request&)> first_;
    std::atomic<HWND> hwnd_ = nullptr;
    std::atomic<HANDLE> event_ = nullptr;
    std::atomic<unsigned> status_ = 0;
    // 1 once it is known, 2 with the icon, 4 with the key.
    std::atomic<unsigned> started_ = 0;
    bool wants_icon_, wants_key_, told_ = false, asking_ = false;
    UINT taskbar_ = 0;
    std::mutex lock_;
    std::vector<Request> asked_;
    std::thread thread_;
};

// The menu, with `status` as bits in the order of `Status`.
HMENU tray_menu(unsigned status);
// What an entry of it asks for.
std::optional<Request> request_of(UINT id);

// Puts text (UTF-8) on the clipboard for `owner`. False when another program keeps it to itself. The text is a secret, so Windows is asked to
// keep it out of the clipboard's history and off other computers.
bool put_text(HWND owner, std::string_view text);

}  // namespace stage
