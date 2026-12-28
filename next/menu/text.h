// Small text helpers for the pages and the disk.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/show.h"

namespace menu {

std::wstring wide(std::string_view s);
std::string narrow(std::wstring_view s);

struct Rgba {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    bool operator==(const Rgba&) const = default;
};
// `#RRGGBB`, with `AA` added when it is not opaque.
std::string hex_of(Rgba c);
// Six or eight hex digits, with or without `#`.
std::optional<Rgba> colour_of(std::string_view text);

std::string_view trim(std::string_view s);
std::string join(const std::vector<std::string>& all, std::string_view between);
bool same_letters(std::string_view a, std::string_view b);

// `x` with a fixed number of decimals, so that a value does not change width while it moves.
std::string fixed_text(float x, int places);
// As few decimals as say the number to within a thousandth.
std::string plain(float x);
// `20 s`, `2 min 5 s`.
std::string time_words(float seconds);
// What the drone is called, or that it is one of the owner's making.
std::string_view drone_name(const std::vector<core::Tone>& bed);
// Whether `filter` is part of the name. Case only folds for ASCII, which is enough to find a folder by name.
bool matches(std::string_view name, std::string_view filter);
// The end of a long name, which is the part that tells files apart.
std::string tail(std::string_view path, size_t most);
std::optional<float> parse_number(std::string_view text);
std::optional<std::uint32_t> parse_weight(std::string_view text);

// Whether a file name matches a `skip` entry: `*` stands for anything, `?` for one character, and case is ignored.
bool glob(std::string_view entry, std::string_view name);
// The first `skip` entry that leaves `name` out, or none.
const std::string* skipped_by(const std::vector<std::string>& skip, std::string_view name);
inline bool wild(std::string_view entry) { return entry.find_first_of("*?") != std::string_view::npos; }

// UTF-8, UTF-16 if it says so, and otherwise the Western Windows code page, which is what older editors wrote accents in.
std::string text_of(std::string_view bytes);

enum class Kind : std::uint8_t { Other, Picture, Clip, Font, Words, Pattern };
Kind kind_of(std::string_view name);

}  // namespace menu
