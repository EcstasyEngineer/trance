// Settings by path, such as `sound.bed_db` or `themes.coast/night.on`. Everything here is worked out from the schema of a show, so
// a setting added to core/show.h needs nothing here. blood/tist/settings.blood is the reference, word for word.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/message.h"

namespace tist {

using core::Json;
using std::string;
using std::string_view;
using Strings = std::vector<string>;

// Something the person or agent got wrong, or that went wrong, in words for them. Thrown.
struct Trouble {
    string why;
    // There is no player to talk to.
    bool nobody = false;
};
[[noreturn]] void fail(string why);

// A setting, and what followed it on the line.
struct Place {
    Strings path;
    const Json* schema = nullptr;
    string rest;
    // Worth saying, though it stops nothing.
    string note;
    // What the person typed, as a value the setting can take. `null` takes any setting back to what the file says.
    Json value(string_view text) const;
};

// What a line can name and what is there now.
struct Sight {
    Json show;
    core::Now now;

    Sight() = default;
    Sight(const core::Show& s, core::Now n);

    // Reads the setting that `line` starts with. Names from the show may hold spaces, dots and slashes: the longest name that
    // exists wins, and quotes settle what is left.
    Place place(string_view line) const;
    // Holds a partial show to the rules the player has, before any of it is sent. Gives what is worth saying although it stops
    // nothing.
    Strings check(const Json& patch) const;
    // The names that exist under `themes`, `patterns` or `inputs`.
    Strings names(string_view group) const;
    // The input of the playing pattern with this name, or nothing.
    const core::Dial* input(string_view name) const;
    // A time as a person types it, `20s`, is the number of seconds that the setting takes.
    string bare(const Place& p, string_view text) const;
    // The settings, where an input nobody has set has the value the pattern gives it.
    Json whole() const;
    // What the show has at this place now.
    Json at(const Place& p) const;
    // The name of the drone, if its tones are those of one that has a name.
    string_view drone() const;
    // Nothing is seen or heard, by somebody's wish or because this player was started from afar.
    bool hidden() const;
};

// The schema of a show, read once.
const Json& schema();
// A member of an object, or nothing.
const Json* part(const Json& v, string_view key);
Strings keys_of(const Json& v);
// The schema of one member; nothing it says when there is none.
const Json& inside(const Json& schema, string_view key);
// "object", "number" and so on.
string_view kind(const Json& schema);
string_view about(const Json& schema);
// A group whose members are named by the show, not by the schema.
bool is_names(const Json& schema);
// What a setting is when nothing says otherwise.
Json defaults(const Json& schema);
// The ends of a number's range, in words: ` from 1 to 240`.
string from_to(const Json& schema);

Json text(string_view s);
Json whole_number(std::uint64_t n);
Json number(double x);
std::optional<double> number_in(const Json& v);
Json list(std::vector<Json> items);
Json object(std::vector<std::pair<string, Json>> members);
Json laid(Json base, const Json& layer);
// A partial show that sets one place.
Json patch(const Strings& path, Json value);

// Splits `0.7 over 3s` into the value and the seconds, if any were given.
std::pair<string, std::optional<float>> glide(string_view text);
// How a patch looks part of the way there: numbers move from where they are, anything else is there at once.
Json blend(const Json& from, const Json& to, const Json& schema, double part_of);

// A number without decimals it does not need, and no more than four; and with its unit if it is a time.
string brief(float x);
string amount(float x, bool time);
string join(const Strings& all, string_view between);
string dotted(const Strings& path);
string_view trimmed(string_view s);
string lower(string_view s);
bool contains(const Strings& all, string_view one);
// Where the word at the start of `s` ends.
std::size_t stop(string_view s);
// The name closest to a misspelt one, or empty when nothing is close.
string nearest(string_view word, const Strings& names);
Trouble unknown(const Strings& path, string_view word, const Strings& known, const Strings& deeper = {});

}  // namespace tist
