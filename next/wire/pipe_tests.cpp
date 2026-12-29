// A player and its callers on one thread, over real pipes with numbers no process has.
#include <algorithm>
#include <atomic>
#include <thread>

#include "core/clock.h"
#include "core/codec.h"
#include "json/check.h"
#include "wire/tests.h"

using namespace wire;

namespace {

// Numbers of real players are process ids, which are multiples of four. These are not.
std::uint32_t number(std::uint32_t k) { return GetCurrentProcessId() * 64 + k * 4 + 1; }

std::unique_ptr<Server> open(std::uint32_t k) {
    Error why;
    auto s = Server::open(why, number(k));
    CHECK(s != nullptr);
    return s;
}
std::unique_ptr<Client> connect(std::uint32_t k) {
    Error why;
    auto c = Client::connect(number(k), why, 0);
    CHECK(c != nullptr);
    return c;
}

core::reply::Look look() {
    core::reply::Look l;
    l.now.folder = "C:\\shows\\sea";
    l.now.pattern = "drift";
    l.now.themes = {"coast"};
    l.now.found_themes = {"coast", "coast/night 2.5"};
    l.now.found_patterns = {"drift"};
    l.now.inputs = {{"depth", 0, 1, 0.5f, 0.25f, 0.75f, false}};
    return l;
}

std::wstring pipe_prefix_for_tests() {
    wchar_t name[64];
    const DWORD n = GetEnvironmentVariableW(L"TRANCE_PIPES", name, 64);
    return L"\\\\.\\pipe\\" + (n ? std::wstring(name, n) : L"trance-");
}

// Answers everything that has arrived the way a player would, and says what it was.
Said serve(Server& s) {
    return work(s, [](const core::Request& r) -> core::Reply {
        if (std::holds_alternative<core::ask::Look>(r)) return look();
        if (std::holds_alternative<core::ask::Picture>(r)) return core::reply::Picture{{'P', 'N', 'G'}};
        return core::reply::Ok{};
    });
}

std::string text_of(const core::Reply& r) { return core::write(r); }
// What came for a caller, waiting a moment for it: an answer, `changed`, an error's words, or nothing.
std::string hear(Server* s, Client& c) {
    Error why;
    for (int i = 0; i < 100; ++i) {
        if (s) CHECK(!s->poll());
        if (auto h = c.hear(why)) return h->changed ? "changed" : text_of(h->reply);
        if (why.kind != Error::Kind::None) return why.text();
        WaitForSingleObject(c.ready(), 1);
    }
    return "";
}
const std::string OK = "\"ok\"";

void send(Client& c, std::string_view line) {
    Error why;
    CHECK(c.send_line(line, why));
}
void leave_after(std::uint32_t k, std::string_view line) { send(*connect(k), line); }

}  // namespace

TEST("a request reaches the player and its answer comes back") {
    auto s = open(0);
    auto c = connect(0);
    send(*c, "\"look\"");
    CHECK(serve(*s) == Said{"\"look\""} && hear(nullptr, *c) == text_of(look()));
}

TEST("several callers at once each get their own answer, and answers keep their order") {
    auto s = open(1);
    auto a = connect(1);
    CHECK(serve(*s).empty());
    auto b = connect(1);
    send(*a, "\"look\"\n\"save\"");
    send(*b, "{\"play\":{\"source\":\"x\"}}");
    Said seen = serve(*s);
    std::sort(seen.begin(), seen.end());
    CHECK(seen == Said{"\"look\"", "\"save\"", "{\"play\":{\"source\":\"x\"}}"});
    CHECK(hear(nullptr, *a) == text_of(look()) && hear(nullptr, *a) == OK && hear(nullptr, *b) == OK && hear(nullptr, *b).empty());
}

TEST("a request waits until the one before it is answered") {
    auto s = open(2);
    auto c = connect(2);
    send(*c, "{\"see\":{\"path\":\"a.png\"}}\n\"save\"");
    const auto slow = s->poll();
    CHECK(slow && !s->poll());
    if (slow) s->answer(*slow, core::reply::Error{{.text = "no picture yet"}});
    CHECK(serve(*s) == Said{"\"save\""});
}

TEST("damaged requests are refused in words and the next one still works") {
    auto s = open(3);
    auto c = connect(3);
    const std::string deep(5000, '[');
    for (std::string_view line : {std::string_view("{"), {"42"}, {"null"}, {"\"dance\""}, {"{\"play\":{}}"}, {"{\"look\":1}"}, {"\"look\" \"look\""}, {"{\"play\":{\"source\":1}}"}, {"GET / HTTP/1.1"},
             {"{\"open\":{\"folder\":\"x\",\"extra\":1}}{"}, std::string_view(deep)}) {
        send(*c, line);
        CHECK(serve(*s).empty() && hear(s.get(), *c).find("\"text\":\"not a request: ") != std::string::npos);
    }
    send(*c, "\r\n  \n\t\"look\" \r");
    CHECK(serve(*s) == Said{"\"look\""});
}

TEST("a request that is too long is refused without being kept") {
    auto s = open(4);
    auto c = connect(4);
    send(*c, "{\"play\":{\"source\":\"" + std::string(40 * 65536, 'a') + "\"}}\n\"save\"");
    Said seen, heard;
    Error why;
    for (int i = 0; i < 2000 && heard.size() < 2; ++i) {
        for (std::string& line : serve(*s)) seen.push_back(line);
        if (auto h = c->hear(why)) heard.push_back(text_of(h->reply));
    }
    CHECK(seen == Said{"\"save\""} && heard.size() == 2 && heard[0].find("at most 1048576 bytes") != std::string::npos && heard[1] == OK);
}

TEST("a big answer arrives whole although the pipe holds far less") {
    auto s = open(5);
    auto c = connect(5);
    core::reply::Look big = look();
    big.now.notes.assign(40000, {"coast/night/slow.pattern", 3, 9, "expected f"});
    send(*c, "\"look\"");
    const auto asked = s->poll();
    CHECK(asked);
    if (asked) s->answer(*asked, big);
    CHECK(hear(s.get(), *c) == text_of(big));
}

TEST("a picture is asked for within bounds and comes back whole") {
    auto s = open(14);
    auto c = connect(14);
    Error why;
    CHECK(c->send(core::ask::Picture{9999}, why) && serve(*s) == Said{"{\"picture\":{\"side\":1200}}"} && hear(nullptr, *c) == "{\"picture\":\"UE5H\"}");
}

TEST("a caller that dies leaves nothing behind") {
    auto s = open(6);
    // In the middle of a request.
    leave_after(6, "\"save\"\n{\"play\":{\"sou");
    CHECK(serve(*s) == Said{"\"save\""});
    // While its request is being worked on.
    leave_after(6, "\"look\"\n\"save\"");
    const auto asked = s->poll();
    CHECK(asked && !s->poll());
    if (asked) s->answer(*asked, look());
    CHECK(serve(*s) == Said{"\"save\""});
    // Without saying anything, many times over.
    for (int i = 0; i < 50; ++i) {
        connect(6);
        CHECK(!s->poll());
    }
    CHECK(!s->poll() && s->callers() == 0);
    auto d = connect(6);
    send(*d, "\"look\"");
    CHECK(serve(*s) == Said{"\"look\""});
}

TEST("a player that quits delivers its last answer, and then callers are told it went") {
    auto s = open(7);
    auto c = connect(7);
    send(*c, "\"quit\"");
    CHECK(serve(*s) == Said{"\"quit\""});
    s.reset();
    Error why;
    CHECK(hear(nullptr, *c) == OK && hear(nullptr, *c) == "the player went away");
    CHECK(!c->ask(core::ask::Look{}, why, 50) && why.kind == Error::Kind::Gone);
    CHECK(!Client::connect(number(7), why) && why.kind == Error::Kind::NoPlayer);
}

TEST("two players can run and be told apart, and one number cannot be taken twice") {
    auto a = open(8), b = open(9);
    const auto all = players();
    CHECK(std::count(all.begin(), all.end(), number(8)) == 1 && std::count(all.begin(), all.end(), number(9)) == 1);
    Error why;
    CHECK(!Server::open(why, number(8)) && why.kind == Error::Kind::Refused);
}

TEST("a player takes sixteen callers, and a new one gets in when one leaves") {
    auto s = open(10);
    std::vector<std::unique_ptr<Client>> crowd;
    for (int i = 0; i < 16; ++i) {
        crowd.push_back(connect(10));
        serve(*s);
    }
    Error why;
    CHECK(s->callers() == 16 && !Client::connect(number(10), why, 20) && why.kind == Error::Kind::Busy);
    crowd.clear();
    serve(*s);
    CHECK(s->callers() == 0);
    connect(10);
}

TEST("a player stays in the list of those that run while callers come and go") {
    auto s = open(17);
    std::atomic<bool> over = false;
    std::thread serving([&] {
        while (!over) {
            serve(*s);
            WaitForSingleObject(s->ready(), 5);
        }
    });
    std::thread calling([&] {
        for (int i = 0; i < 1500; ++i) {
            Error why;
            Client::connect(number(17), why, 1000);
        }
        over = true;
    });
    int looks = 0, missed = 0, gone = 0;
    while (!over) {
        const auto there = [&] {
            const auto all = players();
            return std::find(all.begin(), all.end(), number(17)) != all.end();
        };
        ++looks;
        if (!there()) {
            ++missed;
            // Nothing by that name to open is the player's own fault.
            if (!WaitNamedPipeW((pipe_prefix_for_tests() + std::to_wstring(number(17))).c_str(), 1) && GetLastError() == ERROR_FILE_NOT_FOUND) ++gone;
        }
    }
    calling.join();
    serving.join();
    std::printf("looked %d times, not listed %d, not there %d\n", looks, missed, gone);
    // Windows' own list skips one that is there about once in a hundred thousand looks, which is why tist looks again.
    CHECK(looks > 20 && gone == 0 && missed <= 1);
}

TEST("a caller that watches hears of changes once, however many there were") {
    auto s = open(11);
    auto c = connect(11);
    CHECK(serve(*s).empty());
    auto quiet = connect(11);
    send(*c, "\"watch\"");
    CHECK(serve(*s).empty() && hear(nullptr, *c) == OK);
    s->changed();
    s->changed();
    CHECK(serve(*s).empty() && hear(nullptr, *c) == "changed" && hear(nullptr, *c).empty() && hear(nullptr, *quiet).empty());
}

TEST("a player that never answers is given up on in the time allowed") {
    auto s = open(13);
    auto c = connect(13);
    Error why;
    const std::uint64_t start = core::now_ns();
    CHECK(!c->ask(core::ask::Look{}, why, 200) && why.kind == Error::Kind::Late);
    const std::uint64_t took = (core::now_ns() - start) / 1'000'000;
    // Windows counts in steps of up to 16 ms, and the machine may be busy.
    CHECK(took >= 180 && took < 1500);
}

TEST("starting a player that is not there says where it was looked for") {
    Error why;
    CHECK(!Starting::start("C:\\shows\\sea", why));
    CHECK(why.text().starts_with("the player is not where it should be: ") && why.text().ends_with("\\trance.exe"));
}

TEST("an idle player sleeps, wakes at once when somebody comes or asks, and then sleeps again") {
    auto s = open(12);
    const auto woken = [&] { return WaitForSingleObject(s->ready(), 0) == WAIT_OBJECT_0; };
    const auto settle = [&] {
        // What woke it may have been its own doing.
        for (int i = 0; i < 3; ++i) CHECK(!s->poll() && s->rest() == INFINITE), woken();
        return !woken();
    };
    CHECK(settle());
    auto c = connect(12);
    CHECK(woken() && settle() && s->callers() == 1);
    send(*c, "\"look\"");
    CHECK(woken());
    const auto asked = s->poll();
    CHECK(asked && settle());
    if (asked) s->answer(*asked, look());
    CHECK(hear(nullptr, *c) == text_of(look()) && settle());
    // Nobody watches, so nobody has to be told.
    s->changed();
    CHECK(!woken());
    c.reset();
    CHECK(woken() && settle() && s->callers() == 0);
}

TEST("every word of many reaches a player that sleeps in between") {
    auto s = open(15);
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    struct Side {
        Server* s;
        HANDLE done;
        int answered = 0;
    } side{s.get(), done};
    const HANDLE thread = CreateThread(
        nullptr, 0,
        [](void* p) -> DWORD {
            auto& me = *static_cast<Side*>(p);
            const HANDLE both[] = {me.done, me.s->ready()};
            // Without the time limit that a real player has none of either: a lost wake-up shows as a caller that waits in vain.
            for (;;) {
                while (auto asked = me.s->poll()) me.s->answer(*asked, core::reply::Ok{}), ++me.answered;
                if (WaitForMultipleObjects(2, both, FALSE, me.s->rest()) == WAIT_OBJECT_0) return 0;
            }
        },
        &side, 0, nullptr);
    Error why;
    std::vector<std::unique_ptr<Client>> all;
    for (int i = 0; i < 4; ++i) all.push_back(Client::connect(number(15), why));
    int good = 0;
    for (int i = 0; i < 5000; ++i) {
        // Two at a time, so that things happen while the player is busy with others.
        Client &a = *all[static_cast<std::size_t>(i % 4)], &b = *all[static_cast<std::size_t>((i + 1) % 4)];
        const bool sent = a.send(core::ask::Next{}, why);
        good += sent && b.ask(core::ask::Next{}, why, 2000) ? 1 : 0;
        while (sent) {
            if (a.hear(why)) break;
            if (why.kind != Error::Kind::None || WaitForSingleObject(a.ready(), 2000) != WAIT_OBJECT_0) {
                good -= 1;
                break;
            }
        }
    }
    CHECK(good == 5000);
    SetEvent(done);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    CloseHandle(done);
    CHECK(side.answered == 10000);
}
