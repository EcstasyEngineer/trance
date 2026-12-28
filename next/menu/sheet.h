// Text being edited: several lines, one caret, undo. The pattern editor is one, and so is every field while it is typed in.
// Positions are bytes into `text`; a cell is one column of the editor, two for a tab or a wide character.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace menu {

using std::size_t;

// Keys are Windows' virtual key codes. `cmd` is Ctrl.
struct Mods {
    bool shift = false, cmd = false, alt = false;
    bool operator==(const Mods&) const = default;
};

struct Caret {
    size_t at = 0, mark = 0;
    size_t low() const { return at < mark ? at : mark; }
    size_t high() const { return at < mark ? mark : at; }
};

// How many lines and columns fit, known only where it is drawn.
struct Grid {
    size_t rows = 20, cols = 80;
};

// Input to a sheet, already turned from points into lines and cells.
struct Touch {
    enum class Kind : std::uint8_t { Key, Text, Press, Drag, Wheel };
    Kind kind = Kind::Key;
    std::uint32_t key = 0;
    Mods mods;
    std::string text;
    size_t line = 0, cell = 0;
    int clicks = 1;
    bool extend = false;
    float dy = 0;
};

// What the owner of a sheet still has to do after a touch.
enum class After : std::uint8_t { Nothing, Changed, Copy, Cut, Paste };

struct Sheet {
    std::string text;
    Caret caret;
    // The column that Up and Down try to keep.
    std::optional<size_t> goal;
    size_t top = 0, left = 0;
    float wheel = 0;
    struct Shot {
        std::string text;
        Caret was;
    };
    std::vector<Shot> past, future;
    // Typing and deleting each undo as one run, not one letter at a time.
    enum class Run : std::uint8_t { None, Typing, Deleting } run = Run::None;

    std::string selected() const { return text.substr(caret.low(), caret.high() - caret.low()); }
    void place(size_t at, bool extend);
    // Scrolls just enough to show the caret.
    void reveal(Grid g);
    void insert(std::string_view with);
    bool step_back(bool redo);
    After keyed(std::uint32_t key, Mods mods, Grid g);
    After touch(const Touch& t, Grid g);

private:
    void splice(size_t from, size_t to, std::string_view with, Run run);
    void climb(size_t by, bool down, bool extend);
    size_t reach(int unit, bool right, bool whole) const;
};

inline constexpr float LINE = 20.0f;
inline constexpr float GUTTER = 44.0f;
inline constexpr size_t UNDO = 200;

// With plain newlines.
std::string plain_lines(std::string_view text);
Sheet sheet_of(std::string_view text);

size_t line_start(std::string_view text, size_t at);
size_t line_end(std::string_view text, size_t at);
size_t line_of(std::string_view text, size_t at);
inline size_t line_count(std::string_view text) { return line_of(text, text.size()) + 1; }
// Where line `n` starts, or the last line if there are fewer.
size_t start_of(std::string_view text, size_t n);
// The byte after the character at `at`, and how many cells it fills. A character is never empty, even a stray mark.
size_t next_cell(std::string_view text, size_t at, size_t& wide);
size_t cells(std::string_view text, size_t from, size_t to);
// The caret position nearest to `cell` on the line that starts at `from`.
size_t at_cell(std::string_view text, size_t from, size_t cell);

// Whether text that is edited wants this key. The rest, such as Escape, Tab and Ctrl+S, belong to the window.
bool wants(std::uint32_t key, Mods mods, bool one_line);

// Characters as people count them: a letter with its marks, an emoji with its modifiers.
char32_t scalar_at(std::string_view s, size_t at, size_t* next = nullptr);
size_t next_character(std::string_view s, size_t at);
size_t previous_character(std::string_view s, size_t at);
bool boundary(std::string_view s, size_t at);

// What a stretch of a line is, by which it gets its colour.
enum class Ink : std::uint8_t { Plain, Word, Number, Comment };
// Where the stretch that starts at `at` ends, and what it is. Blanks belong to what is before them.
size_t piece(std::string_view text, size_t at, size_t end, Ink& ink);

}  // namespace menu
