// Sessions saved by the old C++ version, turned into shows. Reads no files and writes none; the caller does both. For `tist import`.
#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace show {

struct Made {
    // From the session's folder, with forward slashes. Never outside it. The caller must not write over a file that is already there.
    std::string path;
    std::string text;
};

struct Converted {
    // One settings file for each program, the one the session starts with as `show.json`; then word lists that were kept inside the
    // session.
    std::vector<Made> files;
    // What is different or gone, in plain words.
    std::vector<std::string> lost;
};

// `builtins` are the names of the patterns this player has without any file. Nothing when it is no session, and then `why` says so.
std::optional<Converted> convert(std::string_view session, std::span<const std::string_view> builtins, std::string& why);

}  // namespace show
