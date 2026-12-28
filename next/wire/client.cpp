// The console's side.
#include <algorithm>

#include "core/codec.h"
#include "wire/inside.h"

namespace wire {

namespace {

// How long a connection to another computer may be quiet before a blank line says that we are still here.
constexpr ULONGLONG NUDGE = 10000;

class Caller final : public Client {
public:
    Caller(Handle event, Handle pipe) : event_(std::move(event)), end_(std::move(pipe), event_.get()) {}
    Caller(Handle event, std::unique_ptr<Net> net, Socket socket, const Lock& lock)
        : event_(std::move(event)), net_(std::move(net)), end_(std::move(socket), event_.get()), spoke_(GetTickCount64()) {
        end_.set_lock(lock);
    }

    bool remote() const override { return net_ != nullptr; }
    HANDLE ready() const override { return event_.get(); }

    DWORD rest() const override {
        if (!remote()) return INFINITE;
        const ULONGLONG gone = GetTickCount64() - spoke_;
        return gone > NUDGE ? 0 : static_cast<DWORD>(NUDGE + 1 - gone);
    }

    bool send(const core::Request& request, Error& why) override { return send_line(core::write(request), why); }

    bool send_line(std::string_view line, Error& why) override {
        end_.put(line);
        spoke_ = GetTickCount64();
        end_.flush();
        // What this started may have hidden that an answer came.
        SetEvent(event_.get());
        if (!end_.gone()) return true;
        why = error(Error::Kind::Gone);
        return false;
    }

    std::optional<core::Reply> ask(const core::Request& request, Error& why, DWORD ms) override { return ask_line(core::write(request), why, ms); }
    std::optional<core::Reply> watch(Error& why, DWORD ms) override { return ask_line(core::wire::WATCH, why, ms); }

    std::optional<Heard> hear(Error& why) override {
        why = {};
        if (changed_) {
            changed_ = false;
            return Heard{true, {}};
        }
        return listen(why);
    }

private:
    std::optional<core::Reply> ask_line(std::string_view line, Error& why, DWORD ms) {
        if (!send_line(line, why)) return {};
        const ULONGLONG end = GetTickCount64() + ms;
        for (;;) {
            why = {};
            auto heard = listen(why);
            if (heard && !heard->changed) return std::move(heard->reply);
            if (heard) {
                // Kept for `hear`.
                changed_ = true;
                continue;
            }
            if (why.kind != Error::Kind::None) return {};
            const ULONGLONG now = GetTickCount64();
            if (now >= end) {
                why = error(Error::Kind::Late);
                return {};
            }
            WaitForSingleObject(event_.get(), std::min(static_cast<DWORD>(end - now), rest()));
        }
    }

    std::optional<Heard> listen(Error& why) {
        if (remote() && GetTickCount64() - spoke_ > NUDGE) {
            spoke_ = GetTickCount64();
            end_.put("");
        }
        do {
            end_.started = false;
            end_.flush();
            if (!end_.fill(core::wire::LONGEST_ANSWER)) {
                why = {Error::Kind::Damaged, "an answer too long to be one"};
                return {};
            }
        } while (end_.started && !end_.gone() && !end_.lines.first());
        const auto line = end_.lines.first();
        if (!line) {
            if (end_.gone()) why = error(Error::Kind::Gone);
            return {};
        }
        Heard heard;
        core::Misread bad;
        if (line->starts_with(core::wire::CHANGED)) {
            heard.changed = true;
        } else if (auto reply = core::read_reply(*line, bad)) {
            heard.reply = std::move(*reply);
        } else {
            why = {Error::Kind::Damaged, bad.why};
        }
        end_.lines.drop();
        if (why.kind != Error::Kind::None) return {};
        return heard;
    }

    Handle event_;
    std::unique_ptr<Net> net_;
    End end_;
    // A notice came while waiting for an answer.
    bool changed_ = false;
    // When something was last sent, for a connection to another computer.
    ULONGLONG spoke_ = 0;
};

// The handshake, until `end`.
std::optional<Lock> introduce(SOCKET s, HANDLE event, const Key& secret, ULONGLONG end) {
    const Greeting greeting(secret, random_key());
    const int size = static_cast<int>(core::wire::HELLO);
    if (::send(s, reinterpret_cast<const char*>(greeting.message().data()), size, 0) != size) return {};
    Hello answer;
    int got = 0;
    for (;;) {
        const int n = recv(s, reinterpret_cast<char*>(answer.data()) + got, size - got, 0);
        if (n > 0 && (got += n) == size) return greeting.finish(answer);
        if (n > 0) continue;
        const ULONGLONG now = GetTickCount64();
        if (n == 0 || WSAGetLastError() != WSAEWOULDBLOCK || now >= end) return {};
        WaitForSingleObject(event, static_cast<DWORD>(end - now));
    }
}

}  // namespace

std::unique_ptr<Client> Client::connect(std::uint32_t player, Error& why, DWORD ms) {
    Handle pipe = reach(player, ms, why);
    if (!pipe) return {};
    return std::make_unique<Caller>(Handle(CreateEventW(nullptr, FALSE, FALSE, nullptr)), std::move(pipe));
}

std::unique_ptr<Client> Client::call(std::string_view place, std::string_view typed, Error& why, DWORD ms) {
    const std::string code = code_in(typed);
    if (code.empty()) {
        why = error(Error::Kind::NotACode);
        return {};
    }
    auto net = std::make_unique<Net>();
    if (!*net) {
        why = refused("use the network", static_cast<DWORD>(WSAGetLastError()));
        return {};
    }
    Handle event(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    Socket socket = dial(place, event.get(), ms, why);
    if (!socket) return {};
    const auto lock = introduce(socket.get(), event.get(), secret_of(code), GetTickCount64() + ms);
    if (!lock) {
        why = error(Error::Kind::NotPaired, place);
        return {};
    }
    return std::make_unique<Caller>(std::move(event), std::move(net), std::move(socket), *lock);
}

}  // namespace wire
