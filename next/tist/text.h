// What a person reads: the show at a glance, one setting, help and the ends of half-typed words.
#pragma once

#include "tist/sight.h"

namespace tist {

using Rows = std::vector<std::pair<string, string>>;

// Names listed before `look` says how many more there are.
inline constexpr std::size_t MANY = 30;

string look_text(const Sight& s);
// What is on, what is wrong and what can be steered.
string status_text(const Sight& s);
// One setting, or everything under it, as lines that can be typed back.
string setting_text(const Sight& s, const Place& p);
// What the playing pattern lets you steer, and how far.
Rows input_rows(const Sight& s);
// How each command is typed, and what it does.
const Rows& commands();
extern const Rows EXAMPLES;
string help_text(const Place* place);
// Every setting there is.
string settings_text();
// Every way to go on from a half-typed line, as whole lines, without the names of files.
Strings complete(const Sight& s, string_view line);
// What all of them begin with.
string common(const Strings& ways);

// `drift.pattern:3:9: 0.5 needs a unit`, as far as it is known.
string note_text(const core::Note& n);
// The same with the line itself under it, and a mark at the place.
string note_in(const core::Note& n, string_view source);

// guide.txt: how to write a pattern and steer a show.
extern const string_view GUIDE;

}  // namespace tist
