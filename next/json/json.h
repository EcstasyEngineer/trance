// What `show` and the menus need beyond core/codec.h, all of which this part implements.
#pragma once

#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/codec.h"

namespace json {

// The show that comes of the file's text and the changes made so far. A `null` in them leaves the file's value showing. An error's
// place is in the merged text, so read the file by itself first to point at the owner's line.
std::optional<core::Show> resolve(std::string_view file, const core::Json& changes, core::Misread& why);

core::Json text(std::string_view value);
core::Json number(float value);
core::Json boolean(bool value);
core::Json object();
// Sets a member of an object, or adds it at the end. Anything else becomes an object first.
void set(core::Json& object, std::string_view name, core::Json value);
// The first member of that name, or nothing.
const core::Json* find(const core::Json& object, std::string_view name);
// As `write` puts them: the shortest text that reads back as the same number, and a text in quotes.
void put(std::string& out, float value);
void put(std::string& out, std::string_view text);

bool is_colour(std::string_view text);
// The line and column of a byte, both counted from 1. The column counts characters.
std::pair<std::size_t, std::size_t> line_of(std::string_view text, std::size_t at);
// Where the value named by `path` is in a text that has been read without error; 0 when it is not there.
std::size_t place_of(std::string_view text, std::initializer_list<std::string_view> path);

std::string base64(const std::vector<std::uint8_t>& bytes);

// For all parts of `json`: past spaces, tabs and line ends.
std::size_t skip_space(std::string_view text, std::size_t at);
// Bytes of the character at `at`, or 0 when it is not UTF-8.
std::size_t char_size(std::string_view text, std::size_t at);
// The text between two quotes that begins at `at`, and where it ends. False when it is none.
bool read_text(std::string_view all, std::size_t& at, std::string& out);

}  // namespace json
