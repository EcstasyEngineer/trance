// What the files of this part share, and its tests look at.
#pragma once

#include <winsock2.h>
// After winsock2.h.
#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "wire/lock.h"
#include "wire/wire.h"

namespace wire {

Error refused(std::string_view what, DWORD code = GetLastError());
Error error(Error::Kind kind, std::string_view what = {});

struct Closer {
    void operator()(HANDLE h) const { CloseHandle(h); }
};
using Handle = std::unique_ptr<void, Closer>;

// Winsock, for as long as this is there.
class Net {
public:
    Net() {
        WSADATA about;
        up_ = WSAStartup(0x0202, &about) == 0;
    }
    ~Net() {
        if (up_) WSACleanup();
    }
    Net(const Net&) = delete;
    explicit operator bool() const { return up_; }

private:
    bool up_;
};

class Socket {
public:
    Socket() = default;
    explicit Socket(SOCKET s) : at_(s) {}
    Socket(Socket&& o) noexcept : at_(o.release()) {}
    Socket& operator=(Socket&& o) noexcept {
        reset(o.release());
        return *this;
    }
    ~Socket() { reset(); }
    explicit operator bool() const { return at_ != INVALID_SOCKET; }
    SOCKET get() const { return at_; }
    SOCKET release() {
        const SOCKET s = at_;
        at_ = INVALID_SOCKET;
        return s;
    }
    void reset(SOCKET s = INVALID_SOCKET) {
        if (at_ != INVALID_SOCKET) closesocket(at_);
        at_ = s;
    }

private:
    SOCKET at_ = INVALID_SOCKET;
};

// Addresses are IPv4, in network order.
inline constexpr std::uint32_t LOOPBACK = 0x0100'007F;
// These never wait, and set `event` when there is something to do.
Socket listen_at(std::uint32_t address, std::uint16_t port, HANDLE event, Error& why);
// Hears questions from remotes that look for players. Nothing is ever sent unasked.
Socket listen_for_finders(std::uint32_t address, std::uint16_t port, HANDLE event);
Socket next_caller(SOCKET listener, HANDLE event, std::uint32_t& address);
void answer_finders(SOCKET finders, std::string_view name);
Socket dial(std::string_view place, HANDLE event, DWORD ms, Error& why);
std::vector<Nearby> find_at(std::uint32_t address, std::uint16_t port, DWORD ms);
std::string this_computer();
std::vector<std::string> own_addresses();
std::string printable(std::string_view bytes);

// The number in a pipe's name, or 0.
std::uint32_t player_number(std::wstring_view pipe, std::wstring_view prefix);
// How the names of players' pipes begin. TRANCE_PIPES sets another beginning, so that tests and the owner's players never meet.
std::wstring pipe_prefix();
// Lets this user in and nobody else.
struct LocalCloser {
    void operator()(void* at) const { LocalFree(at); }
};
using Descriptor = std::unique_ptr<void, LocalCloser>;
Descriptor only_me(Error& why);
// One more place for a caller to connect to. The first one fails if anybody already holds the name.
Handle new_place(std::uint32_t number, void* descriptor, bool first, Error& why);
// Opens player `number`'s pipe, waiting up to `ms` for a free place.
Handle reach(std::uint32_t number, DWORD ms, Error& why);

// Lines out of what comes in pieces.
class Lines {
public:
    // Adds what arrived. False, once, when a line grows past `most`: what follows of it is thrown away.
    bool take(std::string_view bytes, std::size_t most);
    // The first whole line, without its end; `drop` forgets it.
    std::optional<std::string_view> first();
    void drop();

private:
    std::string kept_;
    // Where the first line begins, and up to where there is known to be no end of it.
    std::size_t start_ = 0, scanned_ = 0;
    bool dropping_ = false;
};

// One side of a connection: whole lines in, whole lines out, never waiting. Everything it starts sets `event` when it ends. Starting
// something clears the event, which may have been set for something else: so nobody may sleep on it before a whole look at everything
// that started nothing. `started` says whether anything was.
class End {
public:
    End(Handle pipe, HANDLE event) : pipe_(std::move(pipe)), event_(event) {}
    End(Socket socket, HANDLE event) : socket_(std::move(socket)), event_(event) {}
    ~End();
    End(const End&) = delete;

    // For the player's side of a pipe: whether somebody has connected.
    bool accepted();
    SOCKET socket() const { return socket_.get(); }
    void set_lock(const Lock& lock, std::string_view first = {}) {
        lock_ = lock;
        raw_out_ = first;
    }
    std::uint64_t opened() const { return lock_.opened(); }

    // Reads until there is a whole line or nothing more to read. False when a line was too long.
    bool fill(std::size_t most);
    Lines lines;
    void put(std::string_view line);
    void flush();
    // Something still has to go out.
    bool owes() const { return !out_.empty() || !raw_out_.empty() || writing_.on; }
    // Nothing more can go in or out. What came before is still in `lines`.
    void end() { gone_ = true; }
    bool gone() const { return gone_; }

    bool started = false;

private:
    struct Doing : OVERLAPPED {
        bool on = false;
    };
    enum class Went { Done, Waits, Failed };
    // How something that was begun with Windows' answer `ok` goes.
    Went went(Doing& d, DWORD& bytes);
    void begin(Doing& d);
    bool fill_sealed(std::size_t most);
    void flush_pipe();
    void flush_sealed();

    Handle pipe_;
    Socket socket_;
    HANDLE event_;
    Doing reading_{}, writing_{}, accepting_{};
    std::unique_ptr<char[]> chunk_;
    bool gone_ = false, accepted_ = false;
    // What waits to go out, and what Windows is writing, which has to stay where it is.
    std::string out_, sending_;
    std::size_t sent_ = 0;
    Lock lock_;
    std::string raw_in_, raw_out_;
    std::size_t raw_used_ = 0, raw_sent_ = 0;
};

// What the player makes of a line. `why` is for a caller whose line was not a request.
enum class Line { Blank, Watch, Ask, Bad };
Line read_line(std::string_view line, bool remote, core::Request& request, std::string& why);
// What a remote gets to see of a reply. `folder` is the show's, as last told.
core::Reply from_afar(const core::Reply& reply, std::string_view folder);

// The rules kept in a file. What cannot be read counts as off.
Rules rules_in(const std::string& path);
std::string write_rules(const Rules& rules);

}  // namespace wire
