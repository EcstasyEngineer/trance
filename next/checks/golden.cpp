// Compares this version with next/golden, which Blood wrote: golden FOLDER PART. A part that differs shows the first places where.
#include "checks/golden.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>

namespace golden {

namespace {

int failures = 0;
int checks = 0;

using Named = std::pair<string_view, void (*)(const string&)>;
std::vector<Named>& parts() {
    static std::vector<Named> all;
    return all;
}

}  // namespace

Part::Part(string_view name, void (*check)(const string&)) { parts().emplace_back(name, check); }

string all_of(const string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

void compare(const string& where, string_view got, string_view want) {
    ++checks;
    if (got == want || ++failures > 5) return;
    std::size_t at = 0;
    while (at < got.size() && at < want.size() && got[at] == want[at]) ++at;
    const auto shown = [&](string_view s) { return string(s.substr(at > 60 ? at - 60 : 0, 300)); };
    std::printf("%s, from byte %zu:\n  here  %s\n  Blood %s\n", where.c_str(), at, shown(got).c_str(), shown(want).c_str());
}

// The records of a file, with their fields.
std::vector<std::vector<string>> records(const string& path) {
    const string all = all_of(path);
    std::vector<std::vector<string>> out;
    std::vector<string> fields(1);
    for (std::size_t i = 0; i < all.size(); ++i) {
        const char c = all[i];
        if (c == '\t') {
            fields.emplace_back();
        } else if (c == '\n') {
            out.push_back(std::move(fields));
            fields.assign(1, {});
        } else if (c == '\\' && i + 1 < all.size()) {
            const char e = all[++i];
            fields.back() += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e;
        } else {
            fields.back() += c;
        }
    }
    if (out.empty()) {
        std::printf("%s cannot be read\n", path.c_str());
        ++failures;
    }
    return out;
}

string hex(std::uint64_t x, int digits) {
    string s(static_cast<std::size_t>(digits), '0');
    for (int i = digits; i-- > 0; x >>= 4) s[static_cast<std::size_t>(i)] = "0123456789abcdef"[x & 15];
    return s;
}

string sum(string_view text) {
    std::uint64_t h = 0xcbf2'9ce4'8422'2325;
    for (char c : text) h = (h ^ static_cast<unsigned char>(c)) * 0x100'0000'01b3;
    return hex(h & 0xffff'ffff, 8);
}

}  // namespace golden

int main(int count, char** words) {
    using namespace golden;
    for (const auto& [name, check] : parts()) {
        if (count != 3 || name != words[2]) continue;
        check(words[1]);
        std::printf("%s: %d of %d differ\n", words[2], failures, checks);
        return failures > 0 || checks == 0;
    }
    std::puts("golden FOLDER PART");
    return 2;
}
