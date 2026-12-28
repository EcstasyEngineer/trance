// How long an answer takes, and how fast the lock is. next_wire_bench [NUMBER] asks a running player, or without one a door of its own.
// Nothing here is a test: run it by hand, beside the same with Blood's player.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "core/clock.h"
#include "core/codec.h"
#include "wire/inside.h"

using namespace wire;

namespace {

void show(const char* what, std::vector<double>& us) {
    std::sort(us.begin(), us.end());
    std::printf("%-34s middle %8.1f us   99 of 100 %8.1f us   longest %8.1f us\n", what, us[us.size() / 2], us[us.size() * 99 / 100], us.back());
}

bool measure(const char* what, Client& c, const core::Request& r, int times) {
    Error why;
    std::vector<double> us;
    for (int i = 0; i < times; ++i) {
        const std::uint64_t start = core::now_ns();
        if (!c.ask(r, why, 5000)) {
            std::printf("%s: %s\n", what, why.text().c_str());
            return false;
        }
        us.push_back(static_cast<double>(core::now_ns() - start) / 1000.0);
        // As far apart as people and agents ask.
        Sleep(3);
    }
    show(what, us);
    return true;
}

double cpu_ms() {
    FILETIME a, b, k, u;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
    const auto of = [](FILETIME t) { return static_cast<double>(static_cast<std::uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 1e4; };
    return of(k) + of(u);
}

}  // namespace

int main(int count, char** words) {
    Error why;
    if (count > 1) {
        const auto c = Client::connect(static_cast<std::uint32_t>(std::atoi(words[1])), why);
        if (!c) return std::puts(why.text().c_str()), 1;
        return !measure("look, this player", *c, core::ask::Look{}, 500);
    }
    const std::uint32_t number = GetCurrentProcessId() * 64 + 1;
    const std::uint16_t port = 28731;
    auto s = Server::open(why, number);
    if (!s) return std::puts(why.text().c_str()), 1;
    s->share_at({true, false, "K7QD-M2XP-9RTW-4HJC"}, LOOPBACK, port);
    const HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread player([&] {
        const HANDLE both[] = {done, s->ready()};
        while (WaitForMultipleObjects(2, both, FALSE, s->rest()) != WAIT_OBJECT_0) {
            while (auto asked = s->poll()) {
                if (std::holds_alternative<core::ask::Look>(asked->request)) {
                    s->answer(*asked, core::reply::Look{});
                } else if (std::holds_alternative<core::ask::Picture>(asked->request)) {
                    s->answer(*asked, core::reply::Picture{std::vector<std::uint8_t>(3'000'000, 77)});
                } else {
                    s->answer(*asked, core::reply::Ok{});
                }
            }
        }
    });
    const double before = cpu_ms();
    Sleep(5000);
    std::printf("an idle door: %.2f ms of the processor in 5 s\n", cpu_ms() - before);
    if (const auto c = Client::connect(number, why)) measure("look, this computer", *c, core::ask::Look{}, 500), measure("a picture of 3 MB, this computer", *c, core::ask::Picture{1200}, 30);
    if (const auto c = Client::call("127.0.0.1:28731", "K7QD-M2XP-9RTW-4HJC", why, 2000)) {
        measure("look, locked", *c, core::ask::Look{}, 200);
    }
    SetEvent(done);
    player.join();
    CloseHandle(done);

    {
        std::vector<double> to, from;
        for (int i = 0; i < 20; ++i) {
            core::Misread bad;
            const std::uint64_t a = core::now_ns();
            const std::string line = core::write(core::Reply(core::reply::Picture{std::vector<std::uint8_t>(3'000'000, 77)}));
            const std::uint64_t b = core::now_ns();
            if (!core::read_reply(line, bad)) return 1;
            to.push_back(static_cast<double>(b - a) / 1000.0);
            from.push_back(static_cast<double>(core::now_ns() - b) / 1000.0);
        }
        show("writing a picture as JSON", to);
        show("reading it", from);
    }

    std::vector<std::uint8_t> data(core::wire::SEALED + TAG, 5);
    const Key key = random_key();
    const std::uint64_t start = core::now_ns();
    constexpr int ROUNDS = 40000;
    for (int i = 0; i < ROUNDS; ++i) seal(key, {static_cast<std::uint8_t>(i)}, {}, Bytes(data).first(core::wire::SEALED), data.data());
    const double s_seal = static_cast<double>(core::now_ns() - start) / 1e9;
    std::printf("sealing: %.0f MB/s (%02x)\n", ROUNDS * static_cast<double>(core::wire::SEALED) / 1e6 / s_seal, data[7]);
    std::vector<double> us;
    for (int i = 0; i < 300; ++i) {
        Hello answer;
        const std::uint64_t from = core::now_ns();
        const Greeting g(key, random_key());
        const auto lock = welcome(key, random_key(), g.message(), answer);
        if (!lock || !g.finish(answer)) return 1;
        us.push_back(static_cast<double>(core::now_ns() - from) / 1000.0);
    }
    show("a handshake, both halves", us);
    return 0;
}
