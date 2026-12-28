// The window that the show is in: full screen, in a frame, or as an overlay over everything that lets clicks through.
//
// Tray, hotkey, menus and remotes only edit a `Wanted`. `Screen::reconcile` compares it with the window once a frame, so that nothing
// else decides about the window. A `Screen` stays on the thread that opened it.
#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace stage {

struct Options {
    // In a frame, around this many pixels. Without them it covers the first display.
    std::optional<std::pair<int, int>> framed;
    bool vsync = true;
    // Never put the window on screen or take the focus, whatever is asked later: for tests and measurements.
    bool unmapped = false;
};

struct Event {
    enum Kind { Close, Resized, Display, FocusGained, FocusLost, KeyDown } kind;
    // `Display`: the window is on another display, or the displays have changed. `cover_display`, and ask for `refresh_hz` again.
    // For `Resized`, in pixels. Never sent for a minimise.
    std::uint32_t width = 0, height = 0;
    // For `KeyDown`: Windows' number for the key. Letters and digits are their own capitals.
    unsigned key = 0;
    bool shift = false, ctrl = false, alt = false, repeat = false;
    bool operator==(const Event&) const = default;
};

struct Wanted {
    bool hidden = false;
    bool overlay = false;
    // In a frame, or over all of its display. Unsaid, it stays as it was opened. An overlay has no frame.
    std::optional<bool> windowed;
    float opacity = 0.35f;
    bool paused = false;
    // Once: take the focus as soon as the window can hold it.
    bool focus = false;
    // Once: write the overlay's state again even if nothing changed, for when Windows may have ignored it.
    bool reassert = false;
    bool operator==(const Wanted&) const = default;
};

// What the window has, as far as we know.
struct Applied {
    bool hidden = false;
    bool windowed = false;
    bool overlay = false;
    float opacity = 0.35f;
    bool operator==(const Applied&) const = default;
};

// What `reconcile` changed, for whoever has to follow.
struct Change {
    // Pause and mute everything.
    bool hid = false;
    // Restore the mute, go on unless paused, and draw a frame even then.
    bool showed = false;
    // The overlay was just put up.
    bool engaged = false;
    bool focused = false;
    // The overlay went above all other windows, so what has to be seen over it, such as the menus, must go there again.
    bool raised = false;
    // Which calls to make; for `reconcile` alone.
    bool reframe = false, cover = false, uncover = false;
    bool operator==(const Change&) const = default;
};

// The half of `reconcile` without a window: settles `w`, updates `a` and says what to do.
Change plan(Wanted& w, Applied& a);

class Screen {
public:
    // Hidden, with its OpenGL context current on this thread. Null, and the reason in `why`, if Windows or the driver refuse.
    static std::unique_ptr<Screen> open(const wchar_t* title, const Options& o, std::string& why);
    ~Screen();
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    // Shows the window for the first time, black, unless it is to be hidden. What is left to do is noted in `w` for `reconcile`.
    void first(Wanted& w);
    // Hides, takes the overlay off, frames, shows, puts the overlay on and takes the focus, as asked. Makes no call when nothing changed.
    // An overlay is never seen solid, not even for one refresh, whichever way it comes or goes.
    Change reconcile(Wanted& w);

    // The next thing that happened, or nothing. Does not return while somebody drags the frame, because Windows sees to that itself.
    std::optional<Event> poll();
    // Swaps buffers, then waits out the frame if neither the display nor a headset does.
    void present();
    // A headset sets the pace from now on, so that the window must neither wait for its display nor hold frames back; or no longer.
    void pace_externally(bool on);

    // Has a window without a frame cover the display that it is on now. An overlay does so when it is asked for again: `reassert`.
    void cover_display();

    HWND window() const { return hwnd_; }
    HDC dc() const { return dc_; }
    // In pixels; 0 by 0 while minimised.
    std::pair<std::uint32_t, std::uint32_t> size() const;
    bool minimised() const { return IsIconic(hwnd_); }
    bool overlaid() const { return before_.has_value(); }

private:
    struct Before {
        LONG_PTR ex_style;
        std::optional<RECT> frame;
    };
    struct Inbox;

    Screen() = default;
    static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    bool attach(std::string& why);
    void upgrade();
    void pace();
    void raise();
    void cloak(bool on);
    void hide();
    void frame(bool on);
    void focus();
    void cover(float opacity, bool keep);
    void uncover();

    HWND hwnd_ = nullptr;
    HDC dc_ = nullptr;
    HGLRC rc_ = nullptr;
    std::unique_ptr<Inbox> inbox_;
    // What to put back when the overlay comes off. Noted once each time: later it would be the overlay's own.
    std::optional<Before> before_;
    // Where the window was when it last had a frame.
    std::optional<RECT> place_;
    Applied applied_;
    int(APIENTRY* swap_interval_)(int) = nullptr;
    bool vsync_ = true, external_ = false, unmapped_ = false, cloaked_ = false;
    // Frames a second that `present` sleeps to; 0 is off.
    std::uint32_t limit_ = 0;
    HANDLE timer_ = nullptr;
    std::int64_t frequency_ = 1, due_ = 0;
};

// The size of the first display in pixels.
std::pair<int, int> desktop_size();
// Refreshes a second of the display that `window` is on, or of the first one; 0 when Windows does not say. This can take its time, so
// while the show runs it is better asked on another thread.
std::uint32_t refresh_hz(HWND window = nullptr);
// The program's own icon, resource 1, in the size that system metric `across` gives: SM_CXICON or SM_CXSMICON. Nobody frees it.
HICON own_icon(int across);

// When the next frame is due. Steps by whole periods, so that rounding never adds up; a late frame starts the count again.
constexpr std::int64_t next_due(std::int64_t due, std::int64_t now, std::int64_t period) {
    const std::int64_t next = due + period;
    return next < now || next > now + period ? now : next;
}
constexpr BYTE alpha_of(float opacity) { return static_cast<BYTE>((opacity > 0 ? opacity < 1 ? opacity : 1.0f : 0.0f) * 255.0f + 0.5f); }

}  // namespace stage
