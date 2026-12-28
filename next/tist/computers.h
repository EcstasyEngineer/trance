// The other computers this one has been paired with. Their codes are kept like the player keeps its own: in a file in this user's
// part of this computer, `%LOCALAPPDATA%\trance\computers.json`.
#pragma once

#include "tist/player.h"
#include "wire/wire.h"

namespace tist {

struct Computer {
    string name;
    // Its address, or its name again.
    string place;
    string code;
    bool operator==(const Computer&) const = default;
};
using Computers = std::vector<Computer>;

// The file they are in. Tests use another.
string book();
Computers computers_in(const string& book);
// Keeps one, in place of an older entry for the same computer. The latest is first.
bool keep_in(const string& book, const Computer& c, wire::Error& why);
Computers with_one(const Computers& old, const Computer& c);
// The one called `name`, or at that address, or nothing.
const Computer* known(const Computers& all, string_view name);
bool same(string_view a, string_view b);
// Connects to a computer once to see that the code is right, and keeps it.
string pair_in(const string& book, const Strings& words);
// The target for `at NAME`.
Target target_at(string_view name);

}  // namespace tist
