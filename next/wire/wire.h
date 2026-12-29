// How the console, the menus and agents reach a running player: a named pipe for each player that only the same user can open,
// one JSON message a line, and the same lines over a locked connection for other computers, once the person at the player allows
// it. blood/wire is the reference, and either version talks to the other.
//
// Nothing here polls. `Server` and `Client` each belong to one thread, which sleeps on `ready()` for at most `rest()`:
//
//     while (running) {
//         WaitForSingleObject(server->ready(), server->rest());       // or MsgWaitForMultipleObjects with other events
//         while (auto asked = server->poll()) server->answer(*asked, reply_to(asked->request));
//     }
//
// An idle player is not woken at all. An answer may come later than the next `poll`: that caller's next request waits for it.
#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/message.h"

namespace wire {

struct Error {
    enum class Kind : std::uint8_t {
        // Nothing went wrong, or nothing has come yet.
        None,
        // No player with that number is running.
        NoPlayer,
        // A pipe has the right name but belongs to another user, so it is not trusted.
        NotOurs,
        // The player has as many callers as it takes.
        Busy,
        Gone,
        Late,
        // The player's program is missing: `what` is where it was looked for.
        NoProgram,
        // There is no such computer, or nothing on it answers.
        Unreachable,
        // It answered and hung up: the code is wrong, or it has had enough of wrong ones for now.
        NotPaired,
        NotACode,
        // It said no, in `what`.
        Declined,
        // It sent something that is not an answer.
        Damaged,
        // Windows refused something else.
        Refused,
    };
    Kind kind = Kind::None;
    std::string what;
    std::uint32_t code = 0;
    std::string text() const;
};

// Whether other computers may steer the player on this one, and the code they need. It belongs to the computer and its user: a
// show cannot carry it, and nothing a remote or tist can ask for changes it.
struct Rules {
    bool allow = false;
    // Remotes may also write their changes into the show's file.
    bool save = false;
    std::string code;
    bool operator==(const Rules&) const = default;
};

// What the menus show about it.
struct Sharing {
    Rules rules;
    // Remotes connected now, and where this computer can be reached.
    std::size_t remotes = 0;
    std::vector<std::string> addresses;
    // Why it is not listening although it should, or empty.
    std::string trouble;
    bool operator==(const Sharing&) const = default;
};

// A pairing code, such as `K7QD-M2XP-9RTW-4HJC`: 80 bits, so trying codes is hopeless even for someone who recorded a connection.
std::string new_code();
// The code in `text` however it was typed, or empty.
std::string code_in(std::string_view text);

// The largest side of a picture that can be asked for.
inline constexpr std::uint32_t LARGEST_PICTURE = 1200;

struct Asked {
    // Of a picture, the side is already within bounds.
    core::Request request;
    std::uint64_t caller = 0;
};

// The player's door. Everything is on the thread that answers requests, never on the one that draws.
class Server {
public:
    // Opens this process's pipe, or another number's, for tests. Remote control stays off until `remember` or `set_rules`.
    static std::unique_ptr<Server> open(Error& why, std::uint32_t number = GetCurrentProcessId());
    // Gives callers a quarter of a second to take their last answers.
    virtual ~Server() = default;

    // Goes by the rules this computer has kept, and keeps later changes there. Once, at the start.
    virtual void remember() = 0;
    // Only the person at the player may cause this: the tray and the menus. Turning it off, or a new code, ends every connection.
    virtual void set_rules(const Rules& rules) = 0;
    // The same without keeping it, and at another place, such as 127.0.0.1. For tests.
    virtual void share_at(const Rules& rules, std::uint32_t address, std::uint16_t port) = 0;
    virtual Sharing sharing() const = 0;

    // Set when there may be something to do, and in how many milliseconds there will be in any case.
    virtual HANDLE ready() const = 0;
    virtual DWORD rest() const = 0;
    // The next request, if one has arrived. Call it until there is none, and only then sleep.
    virtual std::optional<Asked> poll() = 0;
    // If the caller has left meanwhile, the answer goes nowhere. A remote is not told where things are on this computer's disk.
    virtual void answer(const Asked& asked, const core::Reply& reply) = 0;
    // Tells callers that watch that something about the show is different: once, until they have read it.
    virtual void changed() = 0;
    // Programs that are connected, near and far.
    virtual std::size_t callers() const = 0;
};

struct Heard {
    // Something about the show is different; `reply` is nothing.
    bool changed = false;
    core::Reply reply;
};

// The other side. It may wait, and always for a limited time.
class Client {
public:
    // Waits up to `ms` when the player has as many callers as it takes, and otherwise not at all.
    static std::unique_ptr<Client> connect(std::uint32_t player, Error& why, DWORD ms = 2000);
    // The player on another computer: its name or address, and a port after a colon if it is not the usual one. Looking up a name
    // may add seconds to `ms`.
    static std::unique_ptr<Client> call(std::string_view place, std::string_view code, Error& why, DWORD ms);
    virtual ~Client() = default;

    virtual bool remote() const = 0;
    // Asks one thing and waits for the answer. After a failure, connect again.
    virtual std::optional<core::Reply> ask(const core::Request& request, Error& why, DWORD ms) = 0;
    // Asks to be told of changes; `hear` then says so.
    virtual std::optional<core::Reply> watch(Error& why, DWORD ms) = 0;

    // Without waiting: send, then `hear` until it gives nothing, and sleep on `ready` for at most `rest`.
    virtual bool send(const core::Request& request, Error& why) = 0;
    virtual bool send_line(std::string_view line, Error& why) = 0;
    // Nothing, with `why` at None, means nothing has come yet.
    virtual std::optional<Heard> hear(Error& why) = 0;
    virtual HANDLE ready() const = 0;
    virtual DWORD rest() const = 0;
};

// The numbers of the players that are running, lowest first. A number is the player's process.
std::vector<std::uint32_t> players();

// A player on another computer.
struct Nearby {
    std::string name, address;
    bool operator==(const Nearby&) const = default;
};
// Asks the local network once which players allow remote control, and collects answers for `ms`. Anybody can answer, so names hold
// nothing that steers a console or turns the text around.
std::vector<Nearby> find_players(DWORD ms);
// Everything this computer goes by on the network: its addresses and its name.
std::vector<std::string> own_places();

// What the player is told, before the folder, so that it begins with nothing to see or hear.
inline constexpr std::string_view HIDDEN = "--hidden";

// A player that was started and may not listen yet. It outlives this program.
class Starting {
public:
    // Runs the trance.exe beside this program on `folder`, a whole path, or on what it takes by itself if that is empty. Hidden unless
    // somebody at this screen asked for it.
    static std::unique_ptr<Starting> start(std::string_view folder, Error& why, bool hidden = true);
    ~Starting() { CloseHandle(process_); }
    Starting(const Starting&) = delete;
    // What `connect` takes.
    std::uint32_t number() const { return number_; }
    // Whether it is still there, waiting up to `ms` for it to end.
    bool runs(DWORD ms) const { return WaitForSingleObject(process_, ms) == WAIT_TIMEOUT; }

private:
    Starting(HANDLE process, std::uint32_t number) : process_(process), number_(number) {}
    HANDLE process_;
    std::uint32_t number_;
};

// Small files of this program's, in this user's part of this computer: `%LOCALAPPDATA%\trance\NAME`.
std::string own_file(std::string_view name);
// Everything in it, or empty.
std::string read_own(const std::string& path);
// Replaces it whole, so that a crash leaves the old or the new one.
bool write_own(const std::string& path, std::string_view text, Error& why);

std::wstring wide(std::string_view text);
std::string narrow(std::wstring_view text);

}  // namespace wire
