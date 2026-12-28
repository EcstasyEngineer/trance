// Files and the console, as Windows has them. Paths are UTF-8; what goes wrong is told in a few words.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tist {

// The longest file that is read whole.
inline constexpr std::size_t LONGEST_FILE = 16777216;

// `path` from the root of its drive, because the player runs in another folder.
std::string whole_path(std::string_view path);
// The folder a path is in, without a slash at its end.
std::string folder_of_path(std::string_view path);
// Whether something has that name, or might: what cannot be looked at may be there.
bool exists(const std::string& path);
bool may_exist(const std::string& path);
std::optional<std::string> read_file(const std::string& path, std::string& why, std::size_t most = LONGEST_FILE);
bool write_file(const std::string& path, std::string_view bytes, std::string& why);
// Makes the folders above it too, and never touches a file that is there.
bool write_new(const std::string& path, std::string_view bytes, std::string& why);
void remove_file(const std::string& path);
struct Entry {
    std::string name;
    bool folder;
};
// What is in a folder, by name, without what is hidden.
std::vector<Entry> list_folder(const std::string& path);
// The text of a file: UTF-8, UTF-16 if it says so, and otherwise the Western Windows code page, which is what older editors wrote
// accents in.
std::string text_of(std::string_view bytes);
// The same of a file, or Trouble.
std::string read_text(const std::string& path);

void say(std::string_view text);
void complain(std::string_view text);
// False when nobody reads it any more.
bool write_out(std::string_view text);
// Adds what has come in on standard input. False at its end.
bool read_in(std::string& to);
// What is written at the console is UTF-8 as long as this is there.
class Utf8 {
public:
    Utf8();
    ~Utf8();
    Utf8(const Utf8&) = delete;

private:
    unsigned page_ = 0;
};
// Closes the console window that Windows made only for us, as it does for a double-click. One that somebody typed in stays.
void close_own_console();
// Reads a line at the console, whose own editing and history keep working. Tab calls `help_with` with the text so far; it answers
// all the ways to go on. Nothing at the end of input.
std::optional<std::string> read_line(std::string_view prompt, const std::function<std::vector<std::string>(const std::string&)>& help_with);

}  // namespace tist
