// A show is a folder. `Show` is everything about it that can be changed; every field has a default, so show.json may name only
// what differs. `each_field` lists the fields once, in order, with what they mean and what they can be: reading, writing, the
// schema and the menus' sliders all come from it, so they cannot disagree. blood/live/live.blood is the reference.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core {

// By name, in the order written.
template <class T>
using Named = std::vector<std::pair<std::string, T>>;

struct Range {
    float low;
    float high;
};

// One folder of media, named by its path from the show's root, such as `coast/night`. Loose files in the root are `/`.
struct Theme {
    bool on = true;
    std::uint32_t weight = 1;
    bool only = false;
    bool inherit = false;
    std::vector<std::string> skip;
    bool operator==(const Theme&) const = default;
};

struct PatternChoice {
    bool on = true;
    std::uint32_t weight = 1;
    bool only = false;
    bool operator==(const PatternChoice&) const = default;
};

struct Spiral {
    std::string a = "#FF96C832";
    std::string b = "#00000032";
    bool reverse = false;
    bool operator==(const Spiral&) const = default;
};

struct Words {
    std::string colour = "#FF96C8E0";
    std::string shadow = "#000000C0";
    std::vector<std::string> say;
    bool operator==(const Words&) const = default;
};

struct Tone {
    float hz = 200.0f;
    float binaural = 0.0f;
    float pulse = 0.0f;
    float db = 0.0f;
    bool operator==(const Tone&) const = default;
};

struct Drone {
    std::string_view name;
    std::array<Tone, 4> tones;
    std::size_t count;
};

// In the order they are offered. The first is what a show has unless it says otherwise.
inline constexpr std::array<Drone, 8> DRONES{{
    {"bimbo-drone", {{{312, 3, 5, 0}, {60, 3, 3.25f, -6}}}, 2},
    {"reactor", {{{300, 4, 7, 0}, {225, 3.5f, 4.6f, -4}, {165, 3, 3.3f, -8}, {90, 2.5f, 2.55f, -14}}}, 4},
    {"descent", {{{200, 4, 5, 0}, {120, 3, 3.25f, -3}, {55, 2, 2.55f, -6}}}, 3},
    {"dreamy", {{{200, 4, 6, -2}, {250, 3.5f, 4.5f, -4}, {300, 3, 3.4f, -2}, {375, 2.5f, 2.6f, -8}}}, 4},
    {"celestial", {{{200, 4, 6, 0}, {250, 3.5f, 4.5f, -4}, {281.25f, 3, 3.4f, -9}, {400, 2.5f, 2.6f, -9}}}, 4},
    {"warm", {{{200, 4, 6, -2}, {250, 3.5f, 4.5f, -4}, {300, 3, 3.4f, -2}, {350, 2.5f, 2.6f, -7}}}, 4},
    {"floating", {{{200, 4, 6, -2}, {250, 3.5f, 4.5f, -4}, {312.5f, 3, 3.4f, -4}, {390.625f, 2.5f, 2.6f, -9}}}, 4},
    {"sacred", {{{180, 4, 6, 0}, {270, 3.5f, 4.5f, -4}, {360, 3, 3.4f, -6}, {450, 2.5f, 2.6f, -10}}}, 4},
}};
inline constexpr std::size_t MOST_TONES = 16;

inline std::vector<Tone> tones_of(const Drone& d) { return {d.tones.begin(), d.tones.begin() + static_cast<std::ptrdiff_t>(d.count)}; }

struct Sound {
    bool mute = false;
    float bed_db = -33.0f;
    std::vector<Tone> bed = tones_of(DRONES[0]);
    float link = 0.0f;
    bool operator==(const Sound&) const = default;
};

enum class Screen : std::uint8_t { Full, Window, Overlay, Hidden };
enum class Turn : std::uint8_t { Time, Chance, Off };
inline constexpr std::array<std::string_view, 4> names_of(Screen) { return {"full", "window", "overlay", "hidden"}; }
inline constexpr std::array<std::string_view, 3> names_of(Turn) { return {"time", "chance", "off"}; }

struct Show {
    Screen screen = Screen::Full;
    bool paused = false;
    float opacity = 0.35f;
    std::uint32_t fps = 120;
    Turn theme_change = Turn::Time;
    float theme_seconds = 20.0f;
    float theme_chance = 0.25f;
    float zoom = 0.5f;
    Spiral spiral;
    Words words;
    Sound sound;
    Named<Theme> themes;
    Named<PatternChoice> patterns;
    Named<float> inputs;
    bool operator==(const Show&) const = default;
};

inline constexpr std::string_view meaning_of(const Theme*) {
    return "One folder of media, named by its path from the show's root, such as `coast/night`. Loose files in the root are `/`.";
}

// A field: `f(name, member, meaning)`, or `f(name, member, meaning, Range)` for a number that has to stay in one.
template <class F>
constexpr void each_field(const Theme*, F&& f) {
    f("on", &Theme::on, "Off keeps it out of the show without touching its files.");
    f("weight", &Theme::weight, "How often it comes up, relative to the others.");
    f("only", &Theme::only, "While any theme has `only`, just those themes play. Patterns are counted separately.");
    f("inherit", &Theme::inherit, "Also use what its parent folder holds.");
    f("skip", &Theme::skip, "File names, or patterns such as `*.gif`, to leave out.");
}
template <class F>
constexpr void each_field(const PatternChoice*, F&& f) {
    f("on", &PatternChoice::on, "");
    f("weight", &PatternChoice::weight, "How often it is chosen, relative to the others.");
    f("only", &PatternChoice::only, "While any pattern has `only`, just those patterns play.");
}
template <class F>
constexpr void each_field(const Spiral*, F&& f) {
    f("a", &Spiral::a, "First arm colour, `#RRGGBB` or `#RRGGBBAA`.");
    f("b", &Spiral::b, "Second arm colour, `#RRGGBB` or `#RRGGBBAA`.");
    f("reverse", &Spiral::reverse, "Turn the other way.");
}
template <class F>
constexpr void each_field(const Words*, F&& f) {
    f("colour", &Words::colour, "`#RRGGBB` or `#RRGGBBAA`.");
    f("shadow", &Words::shadow, "Colour of the shadow and edge that keep words readable, `#RRGGBB` or `#RRGGBBAA`.");
    f("say", &Words::say, "Shown instead of the themes' own words while it is not empty.");
}
template <class F>
constexpr void each_field(const Tone*, F&& f) {
    f("hz", &Tone::hz, "Pitch, 20 to 1000 Hz.", Range{20, 1000});
    f("binaural", &Tone::binaural, "Difference between the ears, 0 to 40 Hz. 0 is none.", Range{0, 40});
    f("pulse", &Tone::pulse, "Beats a second, 0 to 40. 0 is steady.", Range{0, 40});
    f("db", &Tone::db, "Loudness against the other tones, -24 to 0 dB.", Range{-24, 0});
}
template <class F>
constexpr void each_field(const Sound*, F&& f) {
    f("mute", &Sound::mute, "No sound at all.");
    f("bed_db", &Sound::bed_db, "Loudness of the drone, -60 to -6 dB.", Range{-60, -6});
    f("bed", &Sound::bed,
      "The drone, the only sound there is: up to 16 tones. Each is split between the ears for headphones and pulsed for\nspeakers. Empty is none.");
    f("link", &Sound::link, "How much pitch, ear difference and pulse of a tone follow when one of them is moved in the menus: 0 not at all, 1 by\nthe same ratio.", Range{0, 1});
}
template <class F>
constexpr void each_field(const Show*, F&& f) {
    f("screen", &Show::screen, "full, window, overlay (see-through, clicks pass to the desktop) or hidden (nothing seen or heard).");
    f("paused", &Show::paused, "Hold everything where it is.");
    f("opacity", &Show::opacity, "How solid the overlay is, 0 to 1.", Range{0, 1});
    f("fps", &Show::fps, "Speed of everything, in ticks a second, 1 to 240. Patterns are written for 120.", Range{1, 240});
    f("theme_change", &Show::theme_change, "What brings in another theme: time, chance or off. A request for the next one works in all three.");
    f("theme_seconds", &Show::theme_seconds, "By time: how long a pair of themes stays, in seconds of play, 0 to 3600.", Range{0, 3600});
    f("theme_chance", &Show::theme_chance, "By chance: how likely a change is each time a pattern starts again, 0 to 1.", Range{0, 1});
    f("zoom", &Show::zoom, "How deep pictures move in, 0 to 1.", Range{0, 1});
    f("spiral", &Show::spiral, "Arm colours and direction.");
    f("words", &Show::words, "Colours of words, and words to show instead of the themes' own.");
    f("sound", &Show::sound, "The drone, how loud it is, and mute.");
    f("themes", &Show::themes, "By folder. A folder not named here plays with weight 1.");
    f("patterns", &Show::patterns, "By name. A pattern not named here plays with weight 1.");
    f("inputs", &Show::inputs, "Values for the inputs of the playing pattern, by name.");
}

}  // namespace core
