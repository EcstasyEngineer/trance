// What the player needs from the parts that others write, and no more. `Parts` makes them; main.cpp has the real ones, and the tests
// have stand-ins. Each belongs to the thread that makes it unless it says otherwise.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "core/catalog.h"
#include "core/message.h"
#include "core/show.h"
#include "trance/mail.h"

namespace trance {

struct Size {
    std::uint32_t width = 0, height = 0;
    bool operator==(const Size&) const = default;
};

// ---- On the thread that draws ----

// Something from the window. Of keys only those pressed once and without Ctrl, Alt or Shift.
struct Event {
    enum class Kind : std::uint8_t { Close, Resized, Display, Focused, Escape, F2, P, M, N };
    Kind kind;
    // Of `Resized`.
    Size size = {};
};

// What the window should be, as blood/stage/desk.blood has it. The last two are done once and then false again.
struct Wanted {
    bool hidden = false, overlay = false;
    // In a frame, or over all of its display. Unsaid, it stays as it is.
    std::optional<bool> windowed;
    float opacity = 0.35f;
    bool focus = false;
    // Write the overlay again even if nothing changed.
    bool reassert = false;
    bool operator==(const Wanted&) const = default;
};
// What `reconcile` did. `raised`: the overlay went above all other windows.
struct Change {
    bool showed = false, engaged = false, focused = false, raised = false;
};

// stage: the window, opened hidden, with its OpenGL context current.
class Stage {
public:
    virtual ~Stage() = default;
    // Shows it for the first time as `w` says, black, or leaves it hidden.
    virtual void open(Wanted& w) = 0;
    virtual std::optional<Event> poll() = 0;
    // Makes the window what `w` says. Nothing is done when it is that already.
    virtual Change reconcile(Wanted& w) = 0;
    // Has a window without a frame cover the display that it is on now.
    virtual void cover_display() = 0;
    virtual void hide() = 0;
    // (0, 0) while minimised.
    virtual Size size() = 0;
    virtual bool minimised() = 0;
    // Shows what has been drawn, and waits for the display.
    virtual void present() = 0;
    // From now on a headset sets the pace, or no longer.
    virtual void pace_externally(bool on) = 0;
    // For `Parts::refresh_hz`.
    virtual void* window() = 0;
};

// A pattern to be opened away from the frames: `engine::Order`, and then `engine::Opened`. `open` runs on the thread that keeps the
// folder, and so does the destructor.
class Reading {
public:
    virtual ~Reading() = default;
    // The one of the show whose text is wanted, or nothing for one that somebody asked to play.
    virtual std::optional<std::uint32_t> pattern() const = 0;
    virtual void open(std::string_view source) = 0;
};

// What is on screen, for `core::Now`.
struct Seen {
    std::string pattern;
    bool held = false;
    std::vector<std::string> themes;
    bool loading = false;
    std::string headset;
    std::uint64_t late = 0;
    std::vector<core::Dial> inputs;
    // Files that could not be shown.
    std::vector<core::Note> notes;
};

// themes and engine: all of one folder's show that is not on the graphics card. The destructor must not wait for files.
class Content {
public:
    virtual ~Content() = default;
    virtual void update(const core::catalog::Update& u) = 0;
    // Every pattern there is now.
    virtual void patterns(std::span<const std::shared_ptr<const core::catalog::Pattern>> all) = 0;
    // The engine holds still when `show` is paused or hidden.
    virtual void apply(const core::Show& show, float over) = 0;

    virtual std::unique_ptr<Reading> order() = 0;
    virtual std::unique_ptr<Reading> play() = 0;
    virtual void release() = 0;
    // What is left in it goes back to the thread that opened it.
    virtual void take(Reading& r) = 0;
    virtual void next_themes() = 0;

    // Real time goes by, also while the show holds still: what has been loaded comes in, and more is asked for.
    virtual void turn(std::uint64_t ns) = 0;
    virtual void frame(std::uint64_t ns) = 0;
    virtual void resize(Size size) = 0;
    // Files are being loaded, so `turn` is wanted soon.
    virtual bool busy() const = 0;
    // Any theme can be shown.
    virtual bool begun() const = 0;
    // No picture has come yet; and files that could not be shown.
    virtual bool blank() const = 0;
    virtual bool troubled() const = 0;
    // All but `headset` and `late`. At most the two themes that are on.
    virtual void see(Seen& into) const = 0;
};

// The picture on its way back from the graphics card. Made and destroyed on the thread that draws.
class Snap {
public:
    virtual ~Snap() = default;
    enum class State : std::uint8_t { Waiting, Ready, Failed };
    // Whether the graphics card is done with it. Asks and never waits.
    virtual State state() = 0;
    // The size, and the pixels as RGBA from the top row on, all solid. From another thread, once it is ready.
    virtual Size fetch(std::vector<std::uint8_t>& rgba) = 0;
};

struct Target {
    // Of the window, or of a headset's eye: 0 for the left, 1 for the right, and none for the window.
    std::uint32_t framebuffer = 0;
    Size size;
    std::optional<int> eye;
};

// render and glyphs: everything on the graphics card.
class Painter {
public:
    virtual ~Painter() = default;
    virtual void style(const core::Show& show) = 0;
    // Whether nothing of `c` is on its way to the graphics card any more. After that, `follow` another.
    virtual bool reclaim(Content& c) = 0;
    // Forgets all pictures and letters: the show at `root` is next.
    virtual void follow(const std::string& root) = 0;
    // Once a frame, outside of a pass: takes in pictures and letters, lets go of what is not needed. True when a text has changed.
    virtual bool turn(Content& c) = 0;
    // `ns` of the show have gone by since the last frame.
    virtual void begin_frame(std::uint64_t ns) = 0;
    // `notice` is said instead of pictures, or empty.
    virtual void paint(const Target& target, Content& c, std::string_view notice) = 0;
    // Its letters are not there yet.
    virtual bool waits(std::string_view notice) = 0;
    // Something has been drawn that is not black.
    virtual bool shown() const = 0;
    // Begins to fetch the picture, at most `side` pixels wide and high, or as large as it is with 0. `just_painted`: the window has it
    // already. Nothing if there cannot be one.
    virtual std::unique_ptr<Snap> snap(std::uint32_t side, Size whole, bool just_painted, Content& c, std::string_view notice) = 0;
};

// xr. Without one everything here does nothing.
class Headset {
public:
    virtual ~Headset() = default;
    virtual void update() = 0;
    // It sets the pace, and `render` and `idle` wait for it.
    virtual bool paces() const = 0;
    virtual Size eye_size() const = 0;
    virtual void render(const std::function<void(const Target&)>& draw) = 0;
    // Nothing was drawn. False when the caller still has to wait by itself.
    virtual bool idle() = 0;
    virtual bool desktop_due() = 0;
    // One calm line, or empty.
    virtual std::string status() const = 0;
};

// sound. `set` never waits.
class Voice {
public:
    virtual ~Voice() = default;
    virtual void set(const core::Sound& sound, bool still) = 0;
};

// ---- On the desk's thread. `ready` is an event that is set when there may be something, or null. ----

// As in wire/wire.h.
struct Rules {
    bool allow = false, save = false;
    std::string code;
    bool operator==(const Rules&) const = default;
};
struct Sharing {
    Rules rules;
    std::size_t remotes = 0;
    std::vector<std::string> addresses;
    std::string trouble;
};
struct Asked {
    core::Request request;
    std::uint64_t caller = 0;
};

// wire: where programs that steer come in, from near and far.
class Door {
public:
    virtual ~Door() = default;
    virtual void* ready() const = 0;
    // In how many milliseconds there is something to do in any case.
    virtual std::uint32_t rest() const = 0;
    virtual std::optional<Asked> poll() = 0;
    virtual void answer(std::uint64_t caller, const core::Reply& reply) = 0;
    virtual void changed() = 0;
    virtual std::size_t callers() const = 0;
    virtual void set_rules(const Rules& rules) = 0;
    virtual Sharing sharing() const = 0;
};

// What the menus want: they were closed; a request; how things stand with remotes; other rules for those.
struct Closed {};
struct AskSharing {};
using FromMenus = std::variant<Closed, core::Request, AskSharing, Rules>;

// menu: the menus on a thread of their own, which begins with the first `show`.
class Booth {
public:
    virtual ~Booth() = default;
    virtual void* ready() const = 0;
    virtual void show(bool on) = 0;
    // Opens them on the page for remote control.
    virtual void show_remote() = 0;
    virtual bool up() const = 0;
    // They have to be above everything else, because the show is.
    virtual void keep_above(bool on) = 0;
    virtual std::optional<FromMenus> next() = 0;
    // To the last question. The menus stay usable until then.
    virtual void answer(const core::Reply& reply) = 0;
    virtual void answer(const Sharing& sharing) = 0;
    virtual void changed() = 0;
};

// What somebody chose in the tray. One with a tick says what it should be, not that it should change.
struct TrayAsk {
    enum class Kind : std::uint8_t { Hidden, Paused, Overlay, Remote, CopyCode, Menus, Quit };
    Kind kind;
    bool on = false;
};
struct TrayStatus {
    bool hidden = false, paused = false, overlay = false, remote = false;
    // Quitting would lose changes, so the tray asks first.
    bool unsaved = false;
    bool operator==(const TrayStatus&) const = default;
};

// stage: the icon and Shift+F11, on a thread of their own. That thread itself calls `Curtain::press` for the key, and `Curtain::fall`
// for Hidden turned on, before it passes on `Hidden` with what came of it: so hiding waits for nobody.
class Tray {
public:
    virtual ~Tray() = default;
    virtual void* ready() const = 0;
    virtual std::optional<TrayAsk> next() = 0;
    // Once: another program has Shift+F11.
    virtual bool key_refused() = 0;
    virtual void set_status(const TrayStatus& s) = 0;
    // Onto the clipboard, which another program may hold.
    virtual bool put_text(std::string_view text) = 0;
};

class Parts {
public:
    virtual ~Parts() = default;
    // On the thread that draws. What gives nothing has said why in `why`.
    virtual std::unique_ptr<Voice> voice() = 0;
    // For the show at `root`, or for none yet. `before` is the one it takes over from, whose pictures' numbers must not come again.
    virtual std::unique_ptr<Content> content(const std::string& root, const Content* before, std::string& why) = 0;
    virtual std::unique_ptr<Stage> screen(std::string& why) = 0;
    virtual std::unique_ptr<Painter> painter(Stage& stage, Content& content, std::string& why) = 0;
    virtual std::unique_ptr<Headset> headset() = 0;
    // On the desk's. Without a door `why` says so; the menus and the tray may be null.
    virtual std::unique_ptr<Door> door(std::string& why) = 0;
    virtual std::unique_ptr<Booth> booth() = 0;
    virtual std::unique_ptr<Tray> tray(Curtain& curtain) = 0;
    // From any. The refresh rate of the display with that window, or of the first, which can take a while; and a picture as a PNG.
    virtual std::uint32_t refresh_hz(void* window) = 0;
    virtual std::vector<std::uint8_t> png(Size size, std::span<const std::uint8_t> rgba) = 0;
};

}  // namespace trance
