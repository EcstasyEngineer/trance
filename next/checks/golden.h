// For the checks against next/golden: one file golden_NAME.cpp for each, which defines `Part` with the name NAME.
#pragma once

#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace golden {

using std::string;
using std::string_view;

// A check, called with the folder of the golden data. There is one of these in every golden_NAME.cpp.
struct Part {
    Part(string_view name, void (*check)(const string& folder));
};

// Counts a check, and shows the first places where something differs.
void compare(const string& where, string_view got, string_view want);

// The records of a file, with their fields.
std::vector<std::vector<string>> records(const string& path);
// Everything in a file.
string all_of(const string& path);

string hex(std::uint64_t x, int digits);
inline string bits(float x) { return hex(std::bit_cast<std::uint32_t>(x), 8); }
inline string bits(double x) { return hex(std::bit_cast<std::uint64_t>(x), 16); }
inline string number(std::uint64_t x) { return std::to_string(x); }
// `text` without `part`, which came after Blood and which its data therefore cannot have.
inline string without(string text, string_view part) {
    if (const std::size_t at = text.find(part); at != string::npos) text.erase(at, part.size());
    return text;
}
inline constexpr string_view LINK = ",\"link\":0.0";
// The low 32 bits of FNV-1a.
string sum(string_view text);

}  // namespace golden
