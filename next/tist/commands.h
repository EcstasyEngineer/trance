// What tist does with words. Trouble is thrown by all but `run` and `take`.
#pragma once

#include "tist/player.h"
#include "tist/text.h"

namespace tist {

// What to print, and whether it is good news.
struct Done {
    string text;
    bool well = true;
};
// Does one thing. `line` is `words` as they were typed: a value may have quotes and spaces of its own.
Done obey(Player& player, const Strings& words, string_view line, bool json);
// The same, and says how it went: 0 when everything worked, 1 when something was refused or is wrong, 2 when no player is running.
int run(Player& player, const Strings& words, string_view line, bool json);
// The words of a line, where quotes at the start of a word hold it together.
Strings split_words(string_view line);
// Takes `player NAME` or `at COMPUTER` off the front.
void take_target(Strings& words, Target& who);

// Asks what to do until told to leave.
int converse(Target who, bool json);
// Does each line as it comes in, until the input ends. Answers the worst that happened.
int follow(Target who, bool json);
// Serves an agent over standard input and output until the host closes them.
int serve(const Target& who);

// Enough to talk about settings with no player.
Sight blank();
// The text of a pattern the show has.
string source_of(Player& player, const Sight& s, string_view name);
// Has the player play `source`. A mistake in it comes back with its line.
void hold(Player& player, string_view source, string_view file);
Json drone_patch(string_view name);
// Asks for one of the things that are not settings, and says what came of it.
string ask_for(Player& player, const core::Request& request, bool json);

// Everything wrong with a show's folder, a settings file in one, or a `.pattern` file.
std::vector<core::Note> check(const string& path);

// Turns a session of the old version into a show. Either every file is written or none is.
string import(const Strings& words);

}  // namespace tist
