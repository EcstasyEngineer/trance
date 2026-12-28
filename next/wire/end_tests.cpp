#include <functional>

#include "core/random.h"
#include "json/check.h"
#include "wire/inside.h"

using namespace wire;

namespace {

// Everything handed on when `text` arrives in pieces, with `!` where a line was too long.
std::vector<std::string> lines_of(std::string_view text, std::size_t most, const std::function<std::size_t()>& piece) {
    Lines l;
    std::vector<std::string> all;
    while (!text.empty()) {
        const std::string_view part = text.substr(0, piece());
        if (!l.take(part, most)) all.push_back("!");
        text.remove_prefix(part.size());
        while (auto line = l.first()) {
            all.emplace_back(*line);
            l.drop();
        }
    }
    return all;
}

}  // namespace

TEST("lines come out the same however they are cut") {
    core::Rng dice(5);
    for (int round = 0; round < 300; ++round) {
        std::string text;
        for (std::uint64_t n = dice.below(60); n > 0; --n) text += dice.below(4) == 0 ? "\n" : "ab";
        CHECK(lines_of(text, 1000, [] { return 1000; }) == lines_of(text, 1000, [&] { return dice.below(9) + 1; }));
    }
}

TEST("a line that is too long is reported once and the lines around it survive") {
    for (std::size_t piece = 1; piece < 12; ++piece) {
        CHECK(lines_of("one\n0123456789012345678901234567890123456789\ntwo\n", 16, [&] { return piece; }) == std::vector<std::string>{"one", "!", "two"});
    }
}

TEST("codes are read however they are typed, and made from every letter") {
    CHECK(code_in("k7qd m2xp 9rtw 4hjc") == "K7QD-M2XP-9RTW-4HJC" && code_in("K7QDM2XP9RTW4HJC") == "K7QD-M2XP-9RTW-4HJC");
    for (const char* bad : {"", "K7QD", "K7QD-M2XP-9RTW-4HJ0", "K7QD-M2XP-9RTW-4HJCC", "K7QD-M2XP-9RTW-4HJ\xC3\xA9"}) CHECK(code_in(bad).empty());
    const std::string a = new_code();
    CHECK(a.size() == 19 && code_in(a) == a && a != new_code());
}

TEST("rules are kept and read back, and anything damaged means off") {
    wchar_t temp[400];
    GetTempPathW(400, temp);
    const std::string path = narrow(temp) + "trance-rules-test-" + std::to_string(GetCurrentProcessId()) + ".json";
    Error why;
    CHECK(rules_in(path) == Rules{});
    const Rules r{true, true, "K7QD-M2XP-9RTW-4HJC"};
    CHECK(write_own(path, write_rules(r), why) && rules_in(path) == r);
    for (const char* bad : {"{\"allow\":true}", "{\"allow\":true,\"code\":\"K7QD-M2XP-9RTW-4HJC\",\"port\":1}", "{\"allow\":true,\"code\":\"K7QD\"}", "{\"allow\":tr", ""}) {
        CHECK(write_own(path, bad, why) && !rules_in(path).allow);
    }
    DeleteFileW(wide(path).c_str());
}

TEST("only pipes that begin the way ours do are players, so test runs and the owner's never mix") {
    CHECK(player_number(L"trance-12", L"trance-") == 12 && player_number(L"trance.test-12", L"trance.test-") == 12);
    for (const wchar_t* other : {L"trance.test-12", L"trance-", L"trance-1x", L"trance-99999999999", L"trance-4294967296", L"other"}) CHECK(player_number(other, L"trance-") == 0);
}

TEST("the name of a player cannot steer a console") {
    CHECK(printable("a\x1b[2J\xC2\x9B" "2J\x7F\xE2\x80\xAE\xE2\x81\xA6\xE2\x80\x8B\xC3\xA9 b\n") == "a[2J2J\xC3\xA9 b");
}
