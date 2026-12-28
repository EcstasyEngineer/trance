// Sessions saved by the old C++ version, turned into shows. Reads no files and writes none; the caller does both.
#pragma once

#include "tist/sight.h"

namespace tist {

struct Converted {
    struct Made {
        // From the session's folder, with forward slashes. Never outside it. The caller must not write over a file that is there.
        string path;
        string text;
    };
    // One settings file for each program, the one the session starts with as `show.json`; then word lists that were in the session.
    std::vector<Made> files;
    // What is different or gone, in plain words.
    Strings lost;
};

// `builtins` are the names of the patterns this player has without any file. Trouble when it is no session.
Converted convert(string_view session, const Strings& builtins);

// A path from the session's folder in one form: forward slashes, no `.`, and `/` for the folder itself. Nothing when it would lead
// outside.
std::optional<string> tidy(string_view path);
// A file name for a program that no other has: Windows refuses some characters, and ignores case.
string free_name(string_view program, Strings& taken);

}  // namespace tist
