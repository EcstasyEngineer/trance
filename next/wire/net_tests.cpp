// Everything here stays on this computer's loopback address, which no firewall asks about and nobody else can reach.
#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>

#include "core/codec.h"
#include "core/random.h"
#include "json/check.h"
#include "wire/free_ports.h"
#include "wire/tests.h"

using namespace wire;

namespace {

const std::string CODE = "K7QD-M2XP-9RTW-4HJC", WRONG = "K7QD-M2XP-9RTW-4HJD";

// A port of our own for each test.
std::uint16_t port(int k) {
    static const int first = check::free_ports(L"trance.test-wire", 20000, 10, 2500);
    return static_cast<std::uint16_t>(first + k);
}
std::string place(int k) { return "127.0.0.1:" + std::to_string(port(k)); }
Rules on(bool save = false) { return {true, save, CODE}; }

core::reply::Look shown() {
    core::reply::Look l;
    l.now.folder = "C:\\People\\Somebody\\my show\\";
    l.now.pattern = "drift";
    l.now.found_patterns = {"drift"};
    l.now.notes = {{"drift.pattern", 2, 0, "cannot read c:/people/somebody/MY SHOW/drift.pattern now"}};
    return l;
}

Said turn(Server& s) {
    return work(s, [](const core::Request& r) -> core::Reply {
        if (std::holds_alternative<core::ask::Look>(r)) return shown();
        if (std::holds_alternative<core::ask::Picture>(r)) return core::reply::Picture{std::vector<std::uint8_t>(200000, 7)};
        return core::reply::Ok{};
    });
}

struct House {
    std::unique_ptr<Server> s;
    int k;
    Error why;

    House(int n, const Rules& rules) : k(n) {
        s = Server::open(why, GetCurrentProcessId() * 64 + 2 + static_cast<std::uint32_t>(n) * 4);
        CHECK(s != nullptr);
        s->share_at(rules, LOOPBACK, port(n));
        CHECK(s->sharing().trouble.empty());
    }

    // `call` waits, so it has a thread while the player does its half on this one.
    std::unique_ptr<Client> come(const std::string& code) {
        std::unique_ptr<Client> c;
        why = {};
        std::atomic<bool> done = false;
        std::thread t([&] {
            c = Client::call(place(k), code, why, 2000);
            done = true;
            SetEvent(s->ready());
        });
        while (!done) {
            turn(*s);
            WaitForSingleObject(s->ready(), std::min<DWORD>(s->rest(), 50));
        }
        t.join();
        return c;
    }

    // What comes for `c`, while the player works; `seen` is what the player was asked meanwhile.
    std::optional<Heard> talk(Client& c, Said& seen) {
        for (int i = 0; i < 1000; ++i) {
            for (std::string& line : turn(*s)) seen.push_back(line);
            why = {};
            auto heard = c.hear(why);
            if (heard || why.kind != Error::Kind::None) return heard;
            const HANDLE both[] = {c.ready(), s->ready()};
            WaitForMultipleObjects(2, both, FALSE, 2);
        }
        return {};
    }
    std::string said(Client& c, std::string_view line, Said& seen) {
        CHECK(c.send_line(line, why));
        const auto heard = talk(c, seen);
        return heard ? core::write(heard->reply) : why.text();
    }
    std::string refusal(Client& c, std::string_view line) {
        Said seen;
        CHECK(c.send_line(line, why));
        const auto heard = talk(c, seen);
        const auto* e = heard ? std::get_if<core::reply::Error>(&heard->reply) : nullptr;
        return e ? e->why.text : "";
    }
    void turns(int n) {
        for (int i = 0; i < n; ++i) {
            CHECK(turn(*s).empty());
            Sleep(1);
        }
    }
};

const std::string OK = "\"ok\"";
bool has(std::string_view text, std::string_view part) { return text.find(part) != text.npos; }

// A connection that says whatever it likes.
struct Raw {
    Net net;
    Handle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Error why;
    Socket s;
    Raw(int k, DWORD ms = 2000) : s(dial(place(k), event.get(), ms, why)) {}
    void send(std::string_view bytes) { ::send(s.get(), bytes.data(), static_cast<int>(bytes.size()), 0); }
};

// A request that names `n` inputs, counted from `first`.
std::string naming(int first, int n) {
    std::string line = "{\"change\":{\"show\":{\"inputs\":{";
    for (int i = 0; i < n; ++i) line += (i ? ",\"" : "\"") + std::to_string(first + i) + "\":1";
    return line + "}}}}";
}

}  // namespace

TEST("a remote with the code steers and sees, and learns nothing about this computer's disk") {
    House h(0, on());
    auto c = h.come("k7qd m2xp 9rtw 4hjc");
    CHECK(c);
    if (!c) return;
    Said seen;
    CHECK(h.said(*c, "{\"change\":{\"show\":{\"fps\":90}}}", seen) == OK && seen == Said{"{\"change\":{\"show\":{\"fps\":90},\"over\":1.0}}"});
    seen.clear();
    CHECK(h.said(*c, "\"next\"", seen) == OK && seen == Said{"\"next\""});
    seen.clear();
    CHECK(h.said(*c, "{\"change\":{\"show\":null,\"over\":600}}", seen) == OK && has(seen.at(0), "\"over\":600.0"));
    const std::string looked = h.said(*c, "\"look\"", seen);
    CHECK(has(looked, "\"folder\":\"my show\"") && has(looked, "cannot read my show/drift.pattern now") && !has(looked, "omebody"));
    CHECK(c->send(core::ask::Picture{9999}, h.why));
    const auto seen_it = h.talk(*c, seen);
    const auto* png = seen_it ? std::get_if<core::reply::Picture>(&seen_it->reply) : nullptr;
    CHECK(png && png->png == std::vector<std::uint8_t>(200000, 7));
    CHECK(h.s->sharing().remotes == 1);
}

TEST("a remote cannot open, quit, name a file or save, whatever it sends") {
    House h(1, on());
    auto c = h.come(CODE);
    CHECK(c);
    if (!c) return;
    for (const char* line : {"\"quit\"", "{\"open\":{\"folder\":\"C:\\\\\"}}", "{\"see\":{\"path\":\"C:\\\\x.png\"}}", "{\"picture\":{\"side\":9,\"path\":\"x\"}}", "{\"allow\":true}", "\"rules\""}) {
        CHECK(h.refusal(*c, line).starts_with("not a request: "));
    }
    CHECK(has(h.refusal(*c, "\"save\""), "not allowed remotes to save"));
    h.s->share_at(on(true), LOOPBACK, port(1));
    Said seen;
    CHECK(h.said(*c, "\"save\"", seen) == OK && seen == Said{"\"save\""});
}

TEST("what remotes can pile up is bounded") {
    House h(2, on());
    auto c = h.come(CODE);
    CHECK(c);
    if (!c) return;
    CHECK(has(h.refusal(*c, "{\"play\":{\"source\":\"" + std::string(32769, ' ') + "\"}}"), "at most 32768 bytes"));
    CHECK(h.refusal(*c, "{\"play\":{\"source\":\"" + std::string(500000, ' ') + "\"}}") == "a request can be at most 262144 bytes");
    std::string why;
    int taken = 0;
    for (int k = 0; k < 20 && why.empty(); ++k) {
        why = h.refusal(*c, "{\"change\":{\"show\":{\"inputs\":{\"" + std::to_string(k) + std::string(100000, ' ') + "\":1}}}}");
        taken += why.empty();
    }
    CHECK(taken == 5 && has(why, "too many different things"));
}

TEST("what remotes can name is counted, so that looking it up never takes long") {
    House h(10, on());
    auto c = h.come(CODE);
    CHECK(c);
    if (!c) return;
    CHECK(has(h.refusal(*c, naming(100000, 20000)), "at most 4096 things at once"));
    CHECK(h.refusal(*c, naming(100000, 3000)).empty());
    // The same ones again are no more than before.
    CHECK(h.refusal(*c, naming(100000, 3000)).empty());
    CHECK(has(h.refusal(*c, naming(200000, 3000)), "too many different things"));
    // Starting again makes room.
    CHECK(h.refusal(*c, "\"reset\"").empty() && h.refusal(*c, naming(200000, 3000)).empty());
}

TEST("wrong codes are counted, and after five that address has to wait") {
    House h(3, on());
    for (int i = 0; i < 5; ++i) CHECK(!h.come(WRONG) && h.why.kind == Error::Kind::NotPaired);
    // Now even the right one is not looked at.
    CHECK(!h.come(CODE) && h.why.kind == Error::Kind::NotPaired);
    // Many at once are no way around it: only four from one address may stand at the door.
    House other(11, on());
    {
        const Greeting wrong(secret_of(WRONG), random_key());
        const std::string_view hello(reinterpret_cast<const char*>(wrong.message().data()), 48);
        for (int i = 0; i < 2; ++i) {
            std::vector<std::unique_ptr<Raw>> crowd;
            for (int j = 0; j < 4; ++j) crowd.push_back(std::make_unique<Raw>(11)), crowd.back()->send(hello);
            other.turns(10);
        }
    }
    CHECK(!other.come(CODE));
}

TEST("off means nothing listens, and turning it off or changing the code ends connections") {
    House h(4, Rules{false, false, CODE});
    CHECK(!Raw(4, 300).s && find_at(LOOPBACK, port(4), 50).empty());
    for (const Rules& next : {Rules{false, false, CODE}, Rules{true, false, WRONG}}) {
        h.s->share_at(on(), LOOPBACK, port(4));
        auto c = h.come(CODE);
        CHECK(c);
        if (!c) return;
        h.s->share_at(next, LOOPBACK, port(4));
        Said seen;
        c->send(core::ask::Look{}, h.why);
        CHECK(!h.talk(*c, seen) && h.why.kind == Error::Kind::Gone && seen.empty());
    }
}

TEST("junk, silence, half a greeting and a recorded one get nowhere and leave nothing") {
    House h(5, on());
    const Greeting greeting(secret_of(CODE), random_key());
    const std::string hello(reinterpret_cast<const char*>(greeting.message().data()), 48), junk(5000, 'G');
    Raw a(5), b(5), c(5);
    a.send(junk);
    b.send(hello.substr(0, 20));
    c.send(hello);
    h.turns(30);
    // Whoever plays back a greeting is let in no further: without the key, nothing opens.
    c.send(junk);
    h.turns(30);
    CHECK(h.s->sharing().remotes == 0 && h.s->callers() == 1);
    // The one that says no more is sent away in time, and the player knows when that is without looking.
    CHECK(h.s->rest() <= 5001);
    const ULONGLONG start = GetTickCount64();
    while (h.s->callers() > 0 && GetTickCount64() - start < 7000) {
        WaitForSingleObject(h.s->ready(), h.s->rest());
        CHECK(turn(*h.s).empty());
    }
    CHECK(h.s->callers() == 0 && GetTickCount64() - start >= 2500);
    CHECK(h.come(CODE));
}

TEST("several remotes and a slow one do not get in each other's way") {
    House h(6, on());
    auto a = h.come(CODE), b = h.come(CODE);
    auto near_one = Client::connect(GetCurrentProcessId() * 64 + 2 + 6 * 4, h.why);
    CHECK(a && b && near_one);
    if (!a || !b || !near_one) return;
    // Asks for much and never reads it.
    for (int i = 0; i < 200; ++i) CHECK(a->send(core::ask::Picture{1200}, h.why) && a->send(core::ask::Look{}, h.why));
    CHECK(near_one->send(core::ask::Look{}, h.why));
    for (int k = 60; k < 80; ++k) {
        Said seen;
        const std::string line = "{\"change\":{\"show\":{\"fps\":" + std::to_string(k) + "},\"over\":1.0}}";
        CHECK(h.said(*b, line, seen) == OK && std::count(seen.begin(), seen.end(), line) == 1);
    }
    Said seen;
    const auto looked = h.talk(*near_one, seen);
    CHECK(looked && has(core::write(looked->reply), "\"folder\":\"C:"));
}

TEST("one address cannot take every place, and a flood of requests is slowed") {
    House h(7, on());
    {
        std::vector<std::unique_ptr<Raw>> crowd;
        for (int i = 0; i < 8; ++i) crowd.push_back(std::make_unique<Raw>(7));
        h.turns(10);
        CHECK(h.s->callers() == 4);
    }
    h.turns(10);
    auto c = h.come(CODE);
    CHECK(c);
    if (!c) return;
    std::string many;
    for (int i = 0; i < 500; ++i) many += "\"watch\"\n\"reset\"\n";
    CHECK(c->send_line(many, h.why));
    std::size_t done = 0;
    for (const ULONGLONG start = GetTickCount64(); GetTickCount64() - start < 300; Sleep(1)) {
        done += turn(*h.s).size();
        while (c->hear(h.why)) {
        }
    }
    CHECK(done >= 40 && done < 150);
}

TEST("a player is found by asking, and says no more than was asked") {
    House h(8, on());
    const Net net;
    Socket asker(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    u_long never_wait = 1;
    ioctlsocket(asker.get(), static_cast<long>(FIONBIO), &never_wait);
    sockaddr_in there{};
    there.sin_family = AF_INET;
    there.sin_port = htons(port(8));
    there.sin_addr.s_addr = LOOPBACK;
    char question[80] = {};
    const auto ask = [&](int n) { sendto(asker.get(), question, n, 0, reinterpret_cast<const sockaddr*>(&there), sizeof there); };
    for (int bad : {63, 64, 8}) ask(bad);
    std::memcpy(question, "trance?1", 8);
    for (int bad : {63, 65, 8}) ask(bad);
    ask(64);
    Sleep(20);
    CHECK(turn(*h.s).empty());
    Sleep(20);
    char reply[80] = {};
    CHECK(recv(asker.get(), reply, 80, 0) == 64 && std::memcmp(reply, "trance!1", 8) == 0 && printable(reply + 8) == printable(this_computer().substr(0, 55)));
    CHECK(recv(asker.get(), reply, 80, 0) < 0);
}

TEST("damaged and hostile lines through a good lock are answered or dropped, never worse") {
    core::Rng dice(7);
    House h(9, on());
    auto c = h.come(CODE);
    CHECK(c);
    if (!c) return;
    static constexpr const char* PIECES[] = {"{", "}", "\"", "change", ":", "look", "[", "null", "1e999", "\\u0000", "show", ",", "picture", "side", "\n"};
    for (int i = 0; i < 20; ++i) {
        std::string line;
        for (std::uint64_t n = dice.below(30); n > 0; --n) line += PIECES[dice.below(15)];
        CHECK(c->send_line(line, h.why));
    }
    for (int i = 0; i < 50; ++i) turn(*h.s), c->hear(h.why), Sleep(1);
    CHECK(c->send(core::ask::Reset{}, h.why));
    Said seen;
    for (int i = 0; i < 100 && std::count(seen.begin(), seen.end(), "\"reset\"") == 0; ++i) h.talk(*c, seen);
    CHECK(std::count(seen.begin(), seen.end(), "\"reset\"") == 1);
}

TEST("this computer knows its own name without the network having been started") {
    const auto all = own_places();
    CHECK(!all.empty() && std::none_of(all.begin(), all.end(), [](const std::string& p) { return p.empty(); }));
}
