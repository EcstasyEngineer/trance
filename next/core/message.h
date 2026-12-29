// What is said between a player and whoever steers it: the menus, tist on this computer or another, an agent. Between programs each
// message is one line of JSON; next/golden/wire.txt has them all. Inside the player they are handed over as they are.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "core/show.h"

namespace core {

// Any JSON value. An object keeps its members in the order written, and a number its exact text.
struct Json {
    enum class Kind : std::uint8_t { Null, False, True, Number, Text, List, Object };
    Kind kind = Kind::Null;
    // Of a number or a text.
    std::string text;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> members;
};

// How long inputs take to get to a new value when a request does not say, in seconds. The most is an hour.
inline constexpr float GLIDE = 1.0f;

namespace ask {
// Every setting as it is now, and what is on screen.
struct Look {};
// A partial `Show` laid over the file; `null` takes a value back to what the file says.
struct Change {
    Json show;
    float over = GLIDE;
};
// Write the changes into the file, or drop them.
struct Save {};
struct Reset {};
// Play the pattern in this text until something else is asked for. Empty goes back to the show's own choice.
struct Play {
    std::string source;
};
// Bring in the next theme, as soon as it is loaded.
struct Next {};
// Bring in this theme next, also when it is off or others have `only`. A player from before 5.0 does not know the word and refuses.
struct Bring {
    std::string theme;
};
// The text of a pattern by name, one that came with trance or from the folder.
struct Read {
    std::string pattern;
};
// What is on screen, as a PNG at most `side` pixels wide and high.
struct Picture {
    std::uint32_t side = 0;
};
// Only from this computer: a PNG file of the screen, another folder, the end.
struct See {
    std::string path;
};
struct Open {
    std::string folder;
};
struct Quit {};
}  // namespace ask
using Request = std::variant<ask::Look, ask::Change, ask::Save, ask::Reset, ask::Play, ask::Next, ask::Read, ask::Picture, ask::Bring, ask::See, ask::Open, ask::Quit>;

// An input of the playing pattern: its range, where it starts, where it is and where it is heading. `time`: in seconds.
struct Dial {
    std::string name;
    float low = 0, high = 0, start = 0, now = 0, goal = 0;
    bool time = false;
};

// A problem worth fixing. `file` is empty when it is not about a file; `line` and `col` are 0 when unknown.
struct Note {
    std::string file;
    std::uint64_t line = 0, col = 0;
    std::string text;
    bool operator==(const Note&) const = default;
};

struct Now {
    std::string folder;
    // The name of the settings file in it. Empty from a player that does not say.
    std::string file;
    std::string pattern;
    // `play` holds one pattern in place of the show's own choice.
    bool held = false;
    std::vector<std::string> themes;
    // The next theme is still being loaded, and a change waits for it.
    bool loading = false;
    // One calm line about the headset, or empty where there is none.
    std::string headset;
    // Frames that came late since the start.
    std::uint64_t late = 0;
    // Every theme folder and pattern found, on or not.
    std::vector<std::string> found_themes, found_patterns;
    std::vector<Dial> inputs;
    bool changed = false;
    std::vector<Note> notes;
};

namespace reply {
struct Ok {};
struct Look {
    Show show;
    Now now;
};
struct Source {
    std::string text;
};
struct Picture {
    std::vector<std::uint8_t> png;
};
struct Error {
    Note why;
};
}  // namespace reply
using Reply = std::variant<reply::Ok, reply::Look, reply::Source, reply::Picture, reply::Error>;

// The network, as blood/wire has it. Either version's tist has to be able to steer either player, so none of this may change.
namespace wire {
// Pipes are `\\.\pipe\trance-PROCESS`; the environment variable TRANCE_PIPES sets another beginning than `trance-`.
inline constexpr std::wstring_view PIPES = L"trance-";
// TCP for remotes, and UDP for finding players: 64 bytes that begin with FIND are answered with FOUND and the computer's name.
inline constexpr std::uint16_t PORT = 8726;
inline constexpr std::string_view FIND = "trance?1";
inline constexpr std::string_view FOUND = "trance!1";
// A caller that sends WATCH gets CHANGED whenever something about the show is different.
inline constexpr std::string_view WATCH = "\"watch\"";
inline constexpr std::string_view CHANGED = "\"changed\"";
// The lock: one message of HELLO bytes each way, then messages of two bytes of length, high first, and at most SEALED + 16 bytes. The
// secret is the SHA-256 of the pairing code. blood/wire/net_tests.blood has a whole conversation byte by byte.
inline constexpr std::string_view NOISE = "Noise_NNpsk0_25519_ChaChaPoly_SHA256";
inline constexpr std::string_view PROLOGUE = "trance remote";
inline constexpr std::size_t HELLO = 48;
inline constexpr std::size_t SEALED = 16384;
// Limits of the player: see the constants at the top of blood/wire/server.blood for the rest.
inline constexpr std::size_t LONGEST_REQUEST = 1048576;
inline constexpr std::size_t LONGEST_REMOTE_REQUEST = 262144;
inline constexpr std::size_t LONGEST_REMOTE_PATTERN = 32768;
inline constexpr std::size_t LONGEST_ANSWER = 67108864;
}  // namespace wire

}  // namespace core
