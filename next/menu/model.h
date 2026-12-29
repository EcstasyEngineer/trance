// The menus' own memory (which page, which row is open, what is half typed) and what each action does to it. Everything else is
// `core::Show` and `core::Now`, as the player last gave them.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "menu/act.h"
#include "menu/text.h"
#include "menu/ui.h"
#include "show/kinds.h"

namespace menu {

inline constexpr float WIDTH = 920, HEIGHT = 640, MIN_W = 760, MIN_H = 480;

inline constexpr size_t SECTIONS = 6;
std::string_view title_of(Section s);

// Milliseconds. A changed pattern is tried once typing has paused this long.
inline constexpr std::uint64_t SETTLE = 400;
// How long after a look the next one waits when something is said to have changed, and when nothing is; and for a player on another
// computer, where a look costs traffic.
inline constexpr std::uint64_t LOOK_SOON = 150, LOOK_LATE = 1000, LOOK_LATE_FAR = 3000;
inline constexpr std::uint64_t PICTURE_EVERY = 1000, SHARING_EVERY = 1000, DISK_EVERY = 2000;
// Silence longer than this is worth mentioning.
inline constexpr std::uint64_t SLOW = 1500;
// The side of the small live picture of a remote.
inline constexpr std::uint32_t PICTURE_SIDE = 384;
inline constexpr std::uint32_t PREVIEW_PX = 480;
inline constexpr std::uint64_t MAX_FILE = 64'000'000;
// As much as the show reads of one.
inline constexpr std::uint64_t MAX_PATTERN = 1 << 20;
inline constexpr core::Tone NEW_TONE{200, 3, 4, -6};

// Something wrong at a place in the text. Lines count from 1; 0 means that the place is not known.
struct Fault {
    std::uint64_t line = 0;
    std::string text;
    bool operator==(const Fault&) const = default;
};
// What is wrong with a pattern, by the player's own reader.
std::optional<Fault> fault_in(std::string_view source);

// What was asked for and waits, because it would lose something that is not saved. Out of the editor, to another player, or out of
// these menus: those lose an open pattern. The other two lose the changes to the show.
enum class Exit : std::uint8_t { None, Editor, Leave, Shut, Switch, Quit };

// One pattern file being edited.
struct Draft {
    // The folder of the show it belongs to, whichever plays now.
    std::string home;
    std::string name;
    // It has no file yet.
    bool fresh = false;
    Sheet sheet;
    // The text on disk, with plain newlines.
    std::string saved;
    bool crlf = false;
    std::uint64_t stamp = 0;
    // Why it cannot be shown or written.
    std::string trouble;
    bool readable = true;
    // What is wrong with the text, once typing has paused.
    std::optional<Fault> fault;
    bool trying = false;
    // Counts edits, so that only the pause after the last one counts.
    size_t edit = 0;
    // What it stands in the way of while it is not saved.
    Exit leaving = Exit::None;
    // Someone else changed the file since it was read.
    bool moved = false;
    // It has no file: it came with trance. Saving makes one, which then plays instead.
    bool builtin = false;
    bool dirty() const { return readable && sheet.text != saved; }
};

struct File {
    std::string name;
    show::Kind kind;
    bool operator==(const File&) const = default;
};

struct Preview {
    std::string name;
    Still still;
    std::uint64_t rev = 0;
    std::string note, lines;
};

struct Ask {
    enum class Kind : std::uint8_t { Look, Change, Save, Reset, Next, Play, Read, Folder, Quit, Picture, Sharing, Share, Find, Call, Leave, Start };
    Kind kind = Kind::Look;
    std::string text, code;
    Edit edit;
    Rules rules;
};
Question question_of(const Ask& ask);

// What the loop has to do itself: it alone reaches the disk.
struct Chore {
    enum class Kind : std::uint8_t { Files, Peek, ReadPattern, WritePattern };
    Kind kind;
    std::string file;
};

struct Model {
    core::Show show;
    core::Now now;
    // Why there is no player, or empty when there is one.
    std::string gone = "Looking for it.";
    // These menus are tist.exe, which chooses its player, and not part of the player.
    bool remote = false;
    // The player tist.exe is connected to, and whether it runs on another computer.
    std::string joined;
    bool away = false;
    std::vector<Seat> seats;
    bool finding = false;
    // The place being connected to, and what is typed for it.
    std::string calling, place, code;
    std::optional<Sharing> sharing;
    // The question that has no answer yet, and since when.
    std::optional<Ask> sent;
    std::uint64_t sent_at = 0;
    bool slow = false;
    // Something changed since the last look.
    bool fresh = true;
    std::uint64_t looked = 0, shared = 0, pictured = 0;
    // The latest picture of the player's screen.
    Preview shot;
    // The last thing the player refused.
    std::string refused;
    Section section = Section::Now;
    std::string theme;
    std::optional<Draft> draft;
    std::optional<Paint> open_colour;
    std::optional<size_t> open_tone;
    // The tone that is being moved, as it was at first and as it is now, so that moving it back ends where it began.
    struct Bend {
        size_t tone;
        Part part;
        float link;
        core::Tone from, to;
    };
    std::optional<Bend> bend;
    bool ask_reset = false;
    // `Switch` or `Quit`, until it is settled whether to lose what is not saved, and the folder to switch to.
    Exit losing = Exit::None;
    std::string losing_to;
    std::string filter;
    std::vector<File> files;
    std::string files_trouble;
    std::optional<Preview> preview;
    // The path of the clip in it, which plays.
    std::string clip;
    Slot slot;
    std::string typed;
    // A slider is moving, so what the player says about it is already old.
    bool dragging = false;
    std::vector<Ask> asks;
    std::vector<Chore> chores;
    // For the clipboard: text to put there, or a wish for what is on it.
    std::optional<std::string> copied;
    bool wants_paste = false;
    // What the screen was before it was hidden, if that was seen, and before it was an overlay, so that unticking goes back there.
    std::optional<core::Screen> seen;
    core::Screen solid = core::Screen::Full;
    std::uint64_t revs = 0;
};

// What `on` asks of the window.
struct Wishes {
    bool quit = false;
    float scroll = 0;
    // The edit to come back to after a pause, or 0.
    size_t settle = 0;
};

void on(Model& m, Act act, Wishes& w);

// tist.exe before it has a player.
inline bool choosing(const Model& m) { return m.remote && m.joined.empty(); }
inline size_t sections(const Model& m) { return m.remote ? SECTIONS - 1 : SECTIONS; }
// What the answer to `losing` would lose, in words, or nothing.
std::string losses(const Model& m);
// Every pattern of the show by name. The player lists those it can play; one that never could is known by its note.
std::vector<std::string> patterns_of(const Model& m);
const core::Note* note_about(const Model& m, std::string_view file);
// A note as one line: `drift.pattern, line 2: expected a duration`.
std::string note_line(const core::Note& n);
const std::vector<std::string>& theme_skip(const Model& m);
// What a new pattern begins as.
extern const std::string_view STARTER;
std::string free_name(const std::vector<std::string>& taken);
// Why `name` cannot name a new pattern, or nothing.
std::string name_problem(std::string_view name, const std::vector<std::string>& taken);

// The next question for the player, if it is time for one. There is never more than one on its way, so a slow network gets as many
// changes as it can carry and always the latest.
std::optional<Ask> next_ask(Model& m, std::uint64_t now);
// How long until there may be one, or `UINT64_MAX`.
std::uint64_t next_ask_at(const Model& m);
// Takes in one answer. True when something on screen is different.
bool got(Model& m, Answer answer, Reads read);
// Notices a player that takes its time. True when that is news.
bool overdue(Model& m, std::uint64_t now);

// --- disk.cpp ---

std::string folder_of(const std::string& show, std::string_view theme);
Preview preview_of(show::Disk& disk, Reads read, const std::string& folder, const std::string& name);
// The next picture of the clip in the preview.
void roll(Model& m, Still still);
// Carries out what `on` could only ask of the disk. True when there was anything.
bool do_chores(Model& m, show::Disk& disk, Reads read);
// Follows the folder while something from it is open, so that files that come and go are seen here too.
bool follow_disk(Model& m, show::Disk& disk);

// --- view.cpp ---

void draw(const Model& m, ui::View& v);
ui::Id page_id(const Model& m);
std::vector<std::string> ancestors(const Model& m, std::string name);
std::string heirloom(const Model& m, const std::string& name);
std::string heritage(const Model& m, const std::string& name);
Fault fault_shown(const Model& m, const Draft& d);
// How far each slider goes, taken from the fields of the show.
struct Limits {
    ui::Range fps, zoom, opacity, seconds, chance, loudness, pitch, ears, pulse, level, link;
};
const Limits& limits();

}  // namespace menu
