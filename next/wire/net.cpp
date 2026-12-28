// Sockets, which never wait except where a caller says for how long.
#include "wire/inside.h"
// After winsock2.h.
#include <ws2tcpip.h>

#include <algorithm>
#include <charconv>
#include <cstring>

namespace wire {

namespace {

// A question and its answer when looking for players. Both are the same length, so that nobody can use a player to send somebody
// else more than they sent it.
constexpr std::size_t FIND_BYTES = 64;
constexpr DWORD ON = 1;

sockaddr_in at(std::uint32_t address, std::uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = address;
    return a;
}
const sockaddr* plain(const sockaddr_in& a) { return reinterpret_cast<const sockaddr*>(&a); }

void turn_on(SOCKET s, int level, int option) { setsockopt(s, level, option, reinterpret_cast<const char*>(&ON), sizeof ON); }

Error net_refused(std::string_view what) { return refused(what, static_cast<DWORD>(WSAGetLastError())); }

// Small messages go at once, and a computer that vanished is noticed.
void prompt(SOCKET s) {
    turn_on(s, IPPROTO_TCP, TCP_NODELAY);
    turn_on(s, SOL_SOCKET, SO_KEEPALIVE);
}

struct Addresses {
    ADDRINFOW* first = nullptr;
    explicit Addresses(std::string_view name) {
        ADDRINFOW hint{};
        hint.ai_family = AF_INET;
        hint.ai_socktype = SOCK_STREAM;
        hint.ai_protocol = IPPROTO_TCP;
        if (GetAddrInfoW(wide(name).c_str(), nullptr, &hint, &first) != 0) first = nullptr;
    }
    ~Addresses() {
        if (first) FreeAddrInfoW(first);
    }
    Addresses(const Addresses&) = delete;
};
std::uint32_t address_in(const ADDRINFOW& a) { return reinterpret_cast<const sockaddr_in*>(a.ai_addr)->sin_addr.s_addr; }

std::string dotted(std::uint32_t a) {
    std::string s;
    for (int i = 0; i < 32; i += 8) s += (i ? "." : "") + std::to_string(a >> i & 255);
    return s;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= ' ') s.remove_suffix(1);
    return s;
}

// How many bytes of `s`, at most `most`, end with a whole character.
std::size_t whole(std::string_view s, std::size_t most) {
    if (s.size() <= most) return s.size();
    while (most > 0 && (s[most] & 0xC0) == 0x80) --most;
    return most;
}

}  // namespace

Socket listen_at(std::uint32_t address, std::uint16_t port, HANDLE event, Error& why) {
    Socket s(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s) {
        why = net_refused("use the network");
        return {};
    }
    // Without this another program could take the same port and get our callers.
    turn_on(s.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE);
    const sockaddr_in here = at(address, port);
    if (bind(s.get(), plain(here), sizeof here) != 0 || WSAEventSelect(s.get(), event, FD_ACCEPT) != 0 || listen(s.get(), 8) != 0) {
        why = net_refused("listen on port " + std::to_string(port) + ", which another trance or another program may be using");
        return {};
    }
    return s;
}

Socket listen_for_finders(std::uint32_t address, std::uint16_t port, HANDLE event) {
    Socket s(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    const sockaddr_in here = at(address, port);
    // Being found is a convenience, so its port may be taken.
    if (s && (WSAEventSelect(s.get(), event, FD_READ) != 0 || bind(s.get(), plain(here), sizeof here) != 0)) s.reset();
    return s;
}

Socket next_caller(SOCKET listener, HANDLE event, std::uint32_t& address) {
    sockaddr_in from{};
    int size = sizeof from;
    Socket s(accept(listener, reinterpret_cast<sockaddr*>(&from), &size));
    if (!s) return s;
    address = from.sin_addr.s_addr;
    prompt(s.get());
    if (WSAEventSelect(s.get(), event, FD_READ | FD_WRITE | FD_CLOSE) != 0) s.reset();
    return s;
}

void answer_finders(SOCKET finders, std::string_view name) {
    for (int i = 0; i < 16; ++i) {
        char text[FIND_BYTES];
        sockaddr_in from{};
        int size = sizeof from;
        const int n = recvfrom(finders, text, FIND_BYTES, 0, reinterpret_cast<sockaddr*>(&from), &size);
        // Too long a question, or word that an answer did not get there, is an error too, and there may be more behind it.
        if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) return;
        if (n != FIND_BYTES || !std::string_view(text, FIND_BYTES).starts_with(core::wire::FIND)) continue;
        std::memset(text, 0, sizeof text);
        std::memcpy(text, core::wire::FOUND.data(), 8);
        std::memcpy(text + 8, name.data(), whole(name, FIND_BYTES - 9));
        sendto(finders, text, FIND_BYTES, 0, plain(from), sizeof from);
    }
}

Socket dial(std::string_view place, HANDLE event, DWORD ms, Error& why) {
    const auto unreachable = [&] {
        why = error(Error::Kind::Unreachable, place);
        return Socket();
    };
    const std::size_t colon = place.find(':');
    unsigned port = 0;
    if (colon != place.npos) {
        const std::string_view digits = trimmed(place.substr(colon + 1));
        const auto [end, bad] = std::from_chars(digits.data(), digits.data() + digits.size(), port);
        if (bad != std::errc() || end != digits.data() + digits.size() || port > 65535) port = 0;
    }
    if (port == 0) port = core::wire::PORT;
    const std::string_view name = trimmed(place.substr(0, colon));
    if (name.empty()) return unreachable();
    const Addresses found(name);
    if (!found.first) return unreachable();
    Socket s(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s) {
        why = net_refused("use the network");
        return s;
    }
    const sockaddr_in there = at(address_in(*found.first), static_cast<std::uint16_t>(port));
    // This also makes it one that never waits.
    if (WSAEventSelect(s.get(), event, FD_READ | FD_WRITE | FD_CLOSE) != 0) return unreachable();
    connect(s.get(), plain(there), sizeof there);
    WSAPOLLFD one{s.get(), POLLOUT, 0};
    int failed = 0, size = sizeof failed;
    const bool up = WSAPoll(&one, 1, static_cast<INT>(ms)) == 1 && (one.revents & POLLOUT) &&
        getsockopt(s.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&failed), &size) == 0 && failed == 0;
    if (!up) return unreachable();
    prompt(s.get());
    return s;
}

std::string this_computer() {
    wchar_t name[256];
    return GetHostNameW(name, 256) == 0 ? narrow(name) : std::string();
}

std::vector<std::string> own_addresses() {
    std::vector<std::string> all;
    // An empty name is this computer too.
    const Addresses found(this_computer());
    for (const ADDRINFOW* a = found.first; a && all.size() < 8; a = a->ai_next) all.push_back(dotted(address_in(*a)));
    return all;
}

std::vector<std::string> own_places() {
    const Net net;
    if (!net) return {};
    std::vector<std::string> all = own_addresses();
    if (std::string name = this_computer(); !name.empty()) all.push_back(std::move(name));
    return all;
}

std::vector<Nearby> find_players(DWORD ms) { return find_at(INADDR_BROADCAST, core::wire::PORT, ms); }

std::vector<Nearby> find_at(std::uint32_t address, std::uint16_t port, DWORD ms) {
    std::vector<Nearby> found;
    const Net net;
    Socket s(net ? socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP) : INVALID_SOCKET);
    if (!s) return found;
    turn_on(s.get(), SOL_SOCKET, SO_BROADCAST);
    char text[FIND_BYTES] = {};
    std::memcpy(text, core::wire::FIND.data(), 8);
    const sockaddr_in there = at(address, port);
    sendto(s.get(), text, FIND_BYTES, 0, plain(there), sizeof there);
    const ULONGLONG end = GetTickCount64() + ms;
    while (found.size() < 32) {
        const ULONGLONG now = GetTickCount64();
        WSAPOLLFD one{s.get(), POLLIN, 0};
        if (now >= end || WSAPoll(&one, 1, static_cast<INT>(end - now)) <= 0) break;
        sockaddr_in from{};
        int size = sizeof from;
        const int n = recvfrom(s.get(), text, FIND_BYTES, 0, reinterpret_cast<sockaddr*>(&from), &size);
        const std::string_view said(text, FIND_BYTES);
        // An error is word that nobody listens there. It comes once.
        if (n != FIND_BYTES || !said.starts_with(core::wire::FOUND)) continue;
        Nearby one_more{printable(said.substr(8, said.find('\0', 8) - 8)), dotted(from.sin_addr.s_addr)};
        if (std::find(found.begin(), found.end(), one_more) == found.end()) found.push_back(std::move(one_more));
    }
    return found;
}

std::string printable(std::string_view bytes) {
    // What is no character becomes U+FFFD.
    std::wstring kept;
    for (wchar_t c : wide(bytes)) {
        const bool steers = c < ' ' || (c >= 0x7F && c < 0xA0) || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x2069);
        if (!steers) kept += c;
    }
    return narrow(kept);
}

}  // namespace wire
