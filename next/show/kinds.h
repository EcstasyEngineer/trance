// What a file is, decided by its name alone, which names the owner left out, and the text in text files.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace show {

enum class Kind : std::uint8_t {
    Picture,
    // Pictures that move: GIF and WebM.
    Clip,
    Font,
    // A `.txt` file: one phrase a line.
    Words,
    Pattern,
    // Never content: settings, notes, backups, half-finished downloads. Passed over in silence.
    Junk,
    // Everything else, sound files too: trance has no way to show or play it. Reported.
    Unreadable,
};
// The case of letters does not matter.
Kind kind_of(std::string_view name);
// What follows the last dot, in small letters, or nothing.
std::string extension(std::string_view name);
// Whether files with this ending hold only sound. They get a sentence of their own: trance's one sound is the drone.
bool is_sound(std::string_view ending);

// Whether two paths are the same on Windows, where neither the case of a letter nor the kind of slash matters.
bool same_name(std::string_view a, std::string_view b);
// Whether one of the rules leaves `name` out. Each is a whole name or a pattern with `*` and `?`.
bool skipped(std::string_view name, const std::vector<std::string>& rules);

// The text of a file as UTF-8: it may be that, UTF-16 if it says so, or the Western Windows code page, in which older editors wrote
// accents. Nothing when it says UTF-16 and is not.
std::optional<std::string> text_of(std::string_view bytes);

// Letters of a phrase. The thread that draws lays each out within a frame, so a file without line breaks must not become one.
inline constexpr std::size_t LONGEST_PHRASE = 300;
// The phrases of a `.txt` file: one a line, in capitals, a longer one broken in two at the space nearest its middle. `cut` counts
// those that were too long and end earlier, between two words if there are any.
std::vector<std::string> phrases(std::string_view text, std::size_t& cut);
// The capital of a Latin, Greek or Cyrillic letter, and anything else as it is.
std::uint32_t upper(std::uint32_t c);

}  // namespace show
