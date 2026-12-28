// What the threads say to each other. One draws and never waits; one keeps the folder; one, the desk, answers the tray, the menus and
// programs from outside; and one makes the pictures that somebody asked for.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "core/catalog.h"
#include "core/message.h"
#include "trance/mail.h"
#include "trance/parts.h"

namespace trance {

// To the one that draws.
namespace stage {
// Another folder from here on.
struct Folder {
    std::string root;
};
// What is different in the folder and the settings. Inputs take `over` seconds. `bare`: there is nothing in it.
struct Found {
    core::catalog::Update update;
    float over = core::GLIDE;
    bool bare = false;
};
// The folder that the program was started with cannot be opened.
struct Refused {
    std::string why;
};
// `book` says for which folder.
struct Opened {
    std::uint32_t book = 0;
    std::unique_ptr<Reading> pattern;
};
// A pattern that is not the show's, and an end to it.
struct Play {
    std::string source;
};
struct Release {};
struct Next {};
// Asks for a `Seen`.
struct Look {
    std::uint64_t no = 0;
};
// The picture on screen, at most `side` pixels wide and high, for whoever asked, or into the file at `path` and as large as it is. The
// answer has the same `no`: one can overtake another.
struct Picture {
    std::uint64_t no = 0;
    std::uint32_t side = 0;
    std::string path;
};
// The display with the window refreshes so many times a second.
struct Hertz {
    std::uint32_t hz = 0;
};
// It has been copied.
struct Took {
    std::unique_ptr<Snap> snap;
    bool small = false;
};
struct Quit {};
}  // namespace stage
using ToStage = std::variant<stage::Folder, stage::Found, stage::Refused, stage::Opened, stage::Play, stage::Release, stage::Next, stage::Look, stage::Picture,
                             stage::Hertz, stage::Took, stage::Quit>;

// To the one that keeps the folder. The first five are answered, in turn, by `desk::Said`.
namespace keeper {
struct Change {
    core::Json patch;
    float over = core::GLIDE;
};
struct Save {};
struct Reset {};
struct Read {
    std::string pattern;
};
struct Open {
    std::string folder;
};
// The one that draws needs a pattern: the show's own, or this text.
struct Pattern {
    std::uint32_t book = 0;
    std::unique_ptr<Reading> order;
    std::string source;
};
// To be let go of here, where it may take its time.
struct Done {
    std::unique_ptr<Reading> pattern;
};
}  // namespace keeper
using ToKeeper = std::variant<keeper::Change, keeper::Save, keeper::Reset, keeper::Read, keeper::Open, keeper::Pattern, keeper::Done>;

// What the folder and the settings are, for `core::Now`.
struct Facts {
    std::string folder, file;
    core::Show show;
    std::vector<std::string> themes, patterns;
    bool changed = false;
    std::vector<core::Note> notes;
};

// To the desk.
namespace desk {
// Asks for `stage::Hertz` of the display with this window.
struct Hertz {
    void* window = nullptr;
};
struct Menus {};
// Escape, in the window with the pictures, which is hidden by now.
struct Hide {};
// The overlay went above all other windows.
struct Raised {};
struct Pause {};
struct Mute {};
struct Said {
    core::Reply reply;
};
// For every `Look` up to the `no`th.
struct Seen {
    std::uint64_t no = 0;
    trance::Seen seen;
};
// What came of a `stage::Picture`.
struct Drawn {
    std::uint64_t no = 0;
    core::Reply reply;
};
struct Stop {};
}  // namespace desk
using ToDesk = std::variant<desk::Hertz, desk::Menus, desk::Hide, desk::Raised, desk::Pause, desk::Mute, desk::Said, Facts, desk::Seen, desk::Drawn, desk::Stop>;

// To the one for pictures. Without `snap` there is none.
struct Shot {
    std::uint64_t no = 0;
    std::unique_ptr<Snap> snap;
    std::string path;
    bool small = false;
};

struct Lines {
    Mailbox<ToStage> stage;
    Mailbox<ToKeeper> keeper;
    Mailbox<ToDesk> desk;
    Mailbox<Shot> shots;
    Curtain curtain{stage.event()};
};

inline core::Reply refusal(std::string why) { return core::reply::Error{{.text = std::move(why)}}; }

// The threads but for the one that draws. Each ends when its box is closed, and the desk when it is told to.
void keep(const std::string& path, Lines& lines);
void attend(bool alone, Lines& lines, Parts& parts);
void develop(Lines& lines, Parts& parts);

}  // namespace trance
