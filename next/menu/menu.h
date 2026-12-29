// The menus, inside trance.exe and as the window of tist.exe. They show what the player says and ask it for changes; they play
// nothing. blood/menu is the reference.
//
// They live on a thread of their own that begins with the first `show`, so that neither opening a window nor drawing one ever holds
// up a frame. Whoever owns the player keeps a `Booth`, waits for `asked`, takes each `next` and answers it, now or later:
//
//     menu::Booth menus({.remote = false});
//     menus.show(true);
//     while (auto note = menus.next()) if (note->question) menus.answer(note->id, answer_to(*note->question));
//
// They ask one thing at a time and never wait for the answer, so a player that is busy or far away cannot freeze their window. In
// tist.exe `remote` is true: they then first ask which player they are for.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "core/message.h"
#include "show/disk.h"

namespace menu {

// Whether other computers may steer this player. `code` is the pairing code; an empty one asks for a new one.
struct Rules {
    bool allow = false;
    bool save = false;
    std::string code;
    bool operator==(const Rules&) const = default;
};
// What the menus show about it. `trouble` says why it is not listening although it should.
struct Sharing {
    Rules rules;
    std::uint64_t remotes = 0;
    std::vector<std::string> addresses;
    std::string trouble;
    bool operator==(const Sharing&) const = default;
};

// A player to connect to. `place` is what `Call` takes; one on this computer begins with `#`. `code` is the one kept from last time.
struct Seat {
    std::string name, place, about, code;
    bool away = false;
    bool operator==(const Seat&) const = default;
};

namespace ask {
// Only asked inside trance.exe, so that a remote has no way to change it. Both are answered by `Sharing`.
struct Sharing {};
struct Share {
    Rules rules;
};
// Only asked by tist.exe. Answered by `Found`, `Joined` and `Found` again.
struct Find {};
struct Call {
    std::string place, code;
};
struct Leave {};
// Start trance on this computer with this show, or if that is empty with the last one. Answered by `Joined`, or `Gone`.
struct Start {
    std::string folder;
};
}  // namespace ask
using Question = std::variant<core::Request, ask::Sharing, ask::Share, ask::Find, ask::Call, ask::Leave, ask::Start>;

struct Found {
    std::vector<Seat> seats;
};
// Connected. `trouble` is said although it stops nothing.
struct Joined {
    std::string name;
    bool away = false;
    std::string trouble;
};
// There is nobody to ask, and why.
struct Gone {
    std::string why;
};
// Not an answer: something about the show is different.
struct Changed {};
using Answer = std::variant<core::Reply, Sharing, Found, Joined, Gone, Changed>;

// A picture as RGBA, or why there is none.
struct Still {
    std::uint32_t w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    std::string why;
};
// Reads one, no longer than `side` either way. Called on the menus' thread.
using Reads = Still (*)(std::span<const std::uint8_t> bytes, std::uint32_t side);
// By Windows' own decoders. The part `media` knows more kinds.
Still read_still(std::span<const std::uint8_t> bytes, std::uint32_t side);

// A clip as it plays.
struct Moving {
    virtual ~Moving() = default;
    // The next picture and how long it stays; after the last comes the first. False, and why, when there is none.
    virtual bool next(Still& out, float& seconds) = 0;
};
// Opens one, or says why not. Called on a thread of its own.
using Plays = std::unique_ptr<Moving> (*)(const std::string& path, std::string& why);

struct Options {
    bool remote = false;
    // For tests: a window that never appears.
    bool unseen = false;
    Reads read = read_still;
    // None: clips have no preview.
    Plays plays = nullptr;
    // The show's folder, as far as the menus read and write it themselves. None: the disk of this computer.
    show::Disk* disk = nullptr;
};

struct Note {
    // None: the person closed the menus.
    std::optional<Question> question;
    // What an answer to it says, so that one that comes after the menus were closed and opened again is not taken for another's.
    std::uint64_t id = 0;
};

// The player's end. All of it belongs to one thread.
class Booth {
public:
    explicit Booth(Options options = {});
    // Closes the window and waits for the thread to end.
    ~Booth();
    Booth(const Booth&) = delete;
    Booth& operator=(const Booth&) = delete;

    // Opens or closes the menus; open ones come to the front. Returns at once; false when Windows gives no thread for them.
    bool show(bool on);
    // Opens them on the page for remote control: whoever allows it in the tray needs the code that is on that page.
    bool show_remote();
    // Whether the menus have to be above everything else, because the show is. Say it again whenever the show went on top anew.
    void keep_above(bool on);
    bool is_up() const { return up_; }

    // The next thing from the menus, or nothing. Never waits.
    std::optional<Note> next();
    // A Windows event, set whenever there may be a `next`: to wait for it together with other things.
    void* asked() const;
    // `id` is the question's. `Gone` may also come without a question, with 0.
    void answer(std::uint64_t id, Answer answer);
    // Something about the show is different. Cheap when the menus are closed.
    void changed();

private:
    struct Shared;
    std::unique_ptr<Shared> shared_;
    bool up_ = false, above_ = false;
};

}  // namespace menu
