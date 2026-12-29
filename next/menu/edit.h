// Every value the menus can change. `patch` is what is sent and `apply` is the same change made here at once, so that a slider does
// not wait for the player; a test holds the two together.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/message.h"

namespace menu {

enum class Paint : std::uint8_t { Words, Shadow, SpiralA, SpiralB };
enum class Group : std::uint8_t { Theme, Pattern };

struct Edit {
    enum class Kind : std::uint8_t {
        Screen,       // `screen`
        AsSaved,      // the screen, as the file says: for a player that began hidden, where nobody knows what it was meant to be
        Paused,       // `on`
        Opacity,      // `x`, as in all that are numbers
        Fps,
        Zoom,
        ThemeChange,  // `turn`
        ThemeSeconds,
        ThemeChance,
        Colour,       // `paint`, and the colour in `name`
        Reverse,
        Say,          // `names`
        Mute,
        BedDb,
        Bed,          // `tones`
        Link,
        Input,        // `name`, `x`
        RowOn,        // one of `group`, named `name`
        RowOnly,
        RowWeight,
        Rows,         // `on` for all of `names` at once
        Alone,        // just `name`, or if that is empty none, instead of those in `names`
        Inherit,      // the theme `name`
        Skip,         // `names` for the theme `name`
    };
    Kind kind = Kind::Paused;
    Group group = Group::Theme;
    Paint paint = Paint::Words;
    core::Screen screen = core::Screen::Full;
    core::Turn turn = core::Turn::Time;
    bool on = false;
    float x = 0;
    std::string name;
    std::vector<std::string> names;
    std::vector<core::Tone> tones;
};

// Which of a tone's numbers.
enum class Part : std::uint8_t { Pitch, Ears, Pulse, Level };
// The tone with `part` moved to `x`. Of pitch, ear difference and pulse the other two follow by the same ratio to the power of `link`, as far as
// they can go. What is 0 stays 0, and nothing follows one that was.
core::Tone bent(core::Tone t, Part part, float x, float link);

// Whether both set the same thing, so that only the later one matters.
bool same_place(const Edit& a, const Edit& b);
// The partial `Show` that makes the change.
core::Json patch(const Edit& e);
void apply(core::Show& s, const Edit& e);

template <class T>
const T* find(const core::Named<T>& all, std::string_view name) {
    for (const auto& [n, value] : all)
        if (n == name) return &value;
    return nullptr;
}

// One row of a list, whichever kind it is.
using Row = core::PatternChoice;
Row row_of(const core::Show& s, Group group, std::string_view name);

// The lottery that picks what plays next. `only` narrows it, also when what has it is off or gone, and off beats both.
struct Pool {
    bool narrowed = false;
    std::uint64_t onlys = 0, total = 0;
};
Pool pool_of(const core::Show& s, Group group, const std::vector<std::string>& found);
// The part of a row in the draw in percent, or nothing when nothing at all can play.
std::optional<float> share_of(const Pool& p, const Row& r);
// Every name that has `only`, found or not, since a leftover one still narrows the rest.
std::vector<std::string> onlys(const core::Show& s, Group group);

}  // namespace menu
