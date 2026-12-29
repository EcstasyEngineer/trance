// What the bank is made of: choosing files and phrases, the films of a theme, and pixels on their way to the graphics card. Nothing here
// touches a file or waits. blood/themes is the reference, and its order of draws from the random numbers is kept.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "core/catalog.h"
#include "core/random.h"
#include "core/scene.h"

namespace themes {

using core::Layout, core::Picture, core::Rng;
using std::size_t, std::uint32_t, std::uint64_t, std::uint8_t;

inline constexpr size_t MB = 1 << 20;
inline constexpr uint32_t NONE = 0xffff'ffff;

// How large a picture is worth decoding.
struct Fit {
    // The screen.
    uint32_t width = 0, height = 0;
    // How much larger than fitted to the screen it gets on it.
    float grow = 1;
    // Bytes it may take to be sharp even then, and to be sharp at the size of the screen.
    uint64_t want = 0, cap = 0;
    // Most pixels, however few bytes they take.
    uint64_t pixels = UINT64_MAX;

    // The longest side to decode a picture of `w` by `h` at, whose pixels take `each` bytes. Never more than it has.
    uint32_t side(uint32_t w, uint32_t h, float each = 4) const;
};

// A decoded picture, lent by the thread that decoded it.
struct Pixels {
    const uint8_t* at = nullptr;
    uint32_t width = 0, height = 0;
    Layout layout = Layout::Rgba;
    core::Colours colours = {};
    size_t bytes() const { return core::picture_bytes({0, width, height}, layout); }
};

// One step for a decoding thread. A clip plays on a track; `epoch` tells an answer to an earlier use of the track from one to this.
namespace job {
struct Still { uint32_t file, rev; std::string path; Fit fit; };
struct Open { uint32_t track, epoch; std::string path; Fit fit; };
// `count` more frames. `first` puts it before the other track of the same thread.
struct More { uint32_t track, epoch, count; bool first; };
// After an `End`: go on from the start.
struct Again { uint32_t track, epoch; };
struct Stop { uint32_t track; };
// The pixels at this address are done with.
struct Free { const uint8_t* at; };
// Lists that are not used any more. Letting go of ten thousand names takes longer than a frame has.
struct Forget { std::shared_ptr<const core::catalog::Theme> theme; };
}  // namespace job
using Job = std::variant<job::Still, job::Open, job::More, job::Again, job::Stop, job::Free, job::Forget>;

namespace done {
struct Still { uint32_t file, rev; Pixels pixels; };
// It cannot be shown. `later`: it could not be read just now, and may be when tried again.
struct Bad { uint32_t file, rev; std::string why; bool later; };
// The clip has at least `count` frames, as far as is known.
struct Frame { uint32_t track, epoch; Pixels pixels; float delay; uint32_t count; };
// All of the clip has been given. `why` is what was wrong with it on the way, or empty.
struct End { uint32_t track, epoch; std::string why; };
struct Broken { uint32_t track, epoch; std::string why; bool later; };
}  // namespace done
using Done = std::variant<done::Still, done::Bad, done::Frame, done::End, done::Broken>;

// Choosing

// By lot over `weight(i)`, which gives a weight for each of `count`; nothing if they are all 0.
template <class Weight>
std::optional<size_t> by_lot(size_t count, Rng& rng, Weight weight) {
    uint64_t total = 0;
    for (size_t i = 0; i < count; ++i) total += weight(i);
    if (total == 0) return std::nullopt;
    uint64_t left = rng.below(total);
    for (size_t i = 0; i < count; ++i) {
        const uint64_t w = weight(i);
        if (left < w) return i;
        left -= w;
    }
    return std::nullopt;
}

// How many others come between two showings of the same thing, when there are enough; or three quarters of them if there are fewer.
inline constexpr size_t APART = 16;
inline constexpr size_t apart(size_t count) { return std::min(APART, count * 3 / 4); }

// The last sixteen things shown. A thing is a number other than 0.
struct Recent {
    std::array<uint64_t, APART> last{};
    uint64_t shown = 0;

    void add(uint64_t thing) { last[shown++ % APART] = thing; }
    // Whether fewer than `gap` others have been shown since `thing` was.
    bool holds(uint64_t thing, size_t gap) const {
        for (uint64_t i = 0; i < std::min<uint64_t>(gap, shown); ++i) if (last[(shown - 1 - i) % APART] == thing) return true;
        return false;
    }
};

// `at` is its place in the theme's list, where its path is.
struct Entry { uint32_t id, rev, at; };

// What a theme has from one folder: its own, or one it inherits from.
struct Source {
    uint32_t home = 0;
    // Those before `head` have had their turn in this round.
    std::vector<Entry> entries;
    size_t head = 0;
    // How many in a row could not be used. After two rounds of that there is nothing to choose.
    size_t misses = 0;
    Recent recent;

    bool spent() const { return misses >= entries.size() * 2; }

    // The next file of the round that `usable` accepts. Looks at a limited number of them, so nothing can mean "ask again".
    template <class Usable>
    const Entry* next(Rng& rng, Usable usable) {
        const size_t n = entries.size();
        for (int tries = 0; tries < 64; ++tries) {
            if (spent()) return nullptr;
            if (head >= n) head = 0;
            Entry& e = entries[head];
            std::swap(e, entries[head + rng.below(n - head)]);
            ++head;
            if (usable(e)) {
                misses = 0;
                return &e;
            }
            ++misses;
        }
        return nullptr;
    }

    // Any file that `usable` accepts and that has not been shown lately; failing that, any that it accepts.
    template <class Usable>
    const Entry* deal(Rng& rng, Usable usable) const {
        const size_t n = entries.size();
        if (n == 0) return nullptr;
        const size_t gap = apart(n);
        // At least one in four will do, unless most cannot be used.
        for (int tries = 0; tries < 32; ++tries) {
            const Entry& e = entries[rng.below(n)];
            if (!recent.holds(e.id, gap) && usable(e)) return &e;
        }
        const size_t from = rng.below(n);
        for (size_t k = 0; k < n; ++k) if (const Entry& e = entries[(from + k) % n]; usable(e)) return &e;
        return nullptr;
    }
};

// The phrases a theme has from one folder.
struct Said {
    uint32_t home = 0;
    Recent recent;

    static uint64_t name_of(std::string_view line);
    // Which line comes next: one that has not been said lately, neither by this theme nor, if it can be helped, by the `other` one on
    // screen.
    size_t next(const std::vector<std::string>& lines, const Recent& other, Rng& rng);
};

// A picture that is on the graphics card.
struct Resident {
    uint32_t file = 0, rev = 0;
    // The folder it comes from.
    uint32_t home = 0;
    Picture picture;
    // It has been shown since it was loaded.
    bool seen = false;
    // The file has changed since.
    bool stale = false;
};

inline uint64_t weight_of(const Picture& p) { return core::picture_bytes(p, Layout::Rgba); }

struct Theme {
    uint32_t id = 0;
    // As the folder's keeper gave it: the name, the paths, the phrases.
    std::shared_ptr<const core::catalog::Theme> given;
    // How often it comes up; 0 is never.
    uint32_t weight = 0;
    // How much of an heir's pictures are its own. As `weight`, but 1 where the theme does not come up by itself: to inherit from it was a
    // choice of its own.
    uint32_t mix = 1;
    // Its folder is gone. It stays until nothing shows it.
    bool gone = false;
    std::vector<Source> pictures, clips;
    // It has files, and none of them can be shown.
    bool barren = false;
    // There is no other clip to choose.
    bool clips_spent = false;
    std::vector<Said> said;
    std::vector<Resident> resident;

    // Asked for by name: it may be shown although it does not come up by itself, until it has left.
    bool brought = false;

    // Fonts alone put nothing on screen.
    bool drawable() const;
    bool usable() const { return !gone && !barren && (weight > 0 || brought) && drawable(); }
    uint64_t bytes() const;
    // All the pictures it can have are here.
    bool spent() const { return std::all_of(pictures.begin(), pictures.end(), [](const Source& s) { return s.spent(); }); }
    // Look again at files that could not be used.
    void refresh();
};

// Pixels on their way to the graphics card, and how much is there.

// Which `thread` lent. `cut` rows of them have been handed out, and `placed` of those have been copied.
struct Upload {
    Picture picture;
    Pixels pixels;
    uint32_t thread = 0, cut = 0, placed = 0;
    bool dead = false;
    uint32_t rows() const { return core::texels_down(picture, pixels.layout); }
    // There are rows of it to hand out.
    bool open() const { return !dead && cut < rows(); }
};

struct Outbox {
    struct Retired { uint64_t id, bytes; };
    // Which thread is to do what.
    std::vector<std::pair<uint32_t, Job>> jobs;
    std::vector<Upload> uploads;
    // Complete since the last `update`.
    std::vector<uint64_t> landed;
    // Pictures let go, whose textures go once nothing shows them.
    std::vector<Retired> retired;
    // How many of those were still shown when last looked at. The others are on their way out.
    size_t shown = 0;
    // Bytes of textures, and of pixels waiting to be sent.
    uint64_t on_card = 0, waiting = 0;
    // Pieces that have not come back.
    size_t lent = 0;
    uint64_t last_id = 0;

    void tell(uint32_t thread, Job job) { jobs.emplace_back(thread, std::move(job)); }
    // Queues pixels and names the picture they make.
    Picture send(uint32_t thread, const Pixels& p);
    // Lets go of a picture of `bytes`, sent or not.
    void retire(const Picture& p, uint64_t bytes);
    // Textures are about to go.
    bool leaving() const { return retired.size() > shown; }
    // The next rows of upload `i`.
    core::Rows cut(size_t i, size_t most);
    void placed(uint64_t id, uint32_t rows);
    // Adds the textures that can go, a few of them, leaving those that are `held`.
    void drops(std::span<const uint64_t> held, std::vector<uint64_t>& out);

private:
    void free(size_t i);
};

// Marks the ids of pictures that are frames of a clip.
inline constexpr uint64_t FRAME = uint64_t{1} << 62;
inline bool is_frame(const Picture& p) { return (p.id & FRAME) != 0; }

// One theme's clip: the one playing and the one to follow it, each with its frames decoded ahead.

// `on`: it is on the graphics card. `first` of its clip.
struct Shot {
    Picture picture;
    uint64_t bytes = 0;
    float delay = 0;
    bool first = false, on = false;
};

enum class State : uint8_t {
    Idle,
    // Decoded as it plays; at the end it starts again.
    Running,
    // All of it is here, and nothing more is decoded.
    Whole,
};

struct Track {
    uint32_t number = 0, epoch = 0;
    State state = State::Idle;
    uint32_t theme = 0, file = 0, rev = 0;
    // The file has changed or gone: another is to take its place as soon as it can.
    bool stale = false;
    std::vector<Shot> shots;
    // The one on screen. The first, unless every frame so far is still here.
    size_t at = 0;
    // Frames asked for that have not come.
    size_t asked = 0;
    // Bytes of a frame, and its pixels, once one has come.
    uint64_t weight = 0, pixels = 0;
    // It has at least this many.
    size_t count = 0;
    // The next frame to come is the clip's first.
    bool begins = true;
    // Nothing has been dropped since the start.
    bool complete = true;

    uint32_t thread() const { return number / 2 + 1; }
    size_t landed() const { return static_cast<size_t>(std::count_if(shots.begin(), shots.end(), [](const Shot& s) { return s.on; })); }
    // Enough is here to play it.
    bool ready() const;
    void retire(Outbox& out);
    // Bytes it holds or is about to.
    uint64_t bytes() const { return weight * (shots.size() + asked); }
};

struct Reel {
    Track tracks[2];
    // Which of the two plays.
    size_t on = 0;
    // The clip has come to its end once.
    bool passed = false;
    // The last of its frames has been decoded once, so its end is near.
    bool ending = false;
    // Frames that were due and not there; and how many of them waited for the graphics card, or were not even asked for because so much
    // else did.
    uint64_t late = 0, unsent = 0;

    explicit Reel(uint32_t n = 0) { tracks[0].number = n * 2, tracks[1].number = n * 2 + 1; }
    Track& playing() { return tracks[on]; }
    const Track& playing() const { return tracks[on]; }
    Track& next() { return tracks[1 - on]; }
    const Track& next() const { return tracks[1 - on]; }

    // The current frame, or the empty picture. A reel has clips of one theme only, from when a slot gets it until it is cleared.
    Picture frame() const { return playing().shots.empty() ? Picture{} : playing().shots[playing().at].picture; }
    void drop_next(Outbox& out) { if (next().state != State::Idle) next().retire(out); }
    void clear(Outbox& out);
    bool shows(uint32_t theme) const { return !playing().shots.empty() && playing().theme == theme; }
    // Another clip is needed soon. Until then an open file, whose decoder takes much memory, would be of no use.
    bool wants_next(uint32_t theme) const { return !shows(theme) || ending || playing().stale; }
    // Ready to play for `theme`, or already playing for it.
    bool can_play(uint32_t theme) const { return shows(theme) || (next().ready() && next().theme == theme); }
    // Starts the waiting clip if it is for `theme` and ready, and the one that plays is absent, not wanted any more, or at its end with a
    // `change` asked for. Answers whether it did.
    bool install(uint32_t theme, bool change, Outbox& out);
    // Moves on by `seconds`. A frame changes when its own delay is paid, so a clip keeps its file's speed. If the next one is not there in
    // time the clip waits for it, and does not hurry afterwards. Answers whether it shows another frame now.
    bool advance(float seconds, Outbox& out);
    // Opens a clip to follow the one that plays.
    void queue(uint32_t theme, uint32_t file, uint32_t rev, std::string path, const Fit& fit, Outbox& out);
    // Bytes the clip that plays needs in order not to be late, of one that needs more than a few frames.
    uint64_t wants() const;
    // Asks for as many frames as there is room for. `share` is the bytes this theme's clips may take, and `spare` what may still be put in
    // main memory. `seen`: it is on screen; one that is not needs its start and no more.
    void feed(bool seen, uint64_t share, uint64_t& spare, Outbox& out);
    // Files a frame, or gives it back if it comes too late.
    void receive(const done::Frame& f, Outbox& out);
    // Picture `id` is on the graphics card. False if it is none of these.
    bool land(uint64_t id);
    // The clip has come to its end.
    void ended(uint32_t track, uint32_t epoch, Outbox& out);
    // The clip on `track` cannot go on. If it is playing, what is left of it stays until another is ready. Answers which file and revision
    // it was, unless this is about an earlier one.
    std::optional<std::pair<uint32_t, uint32_t>> broke(uint32_t track, uint32_t epoch, Outbox& out);
    // Bytes of frames asked for that have not come.
    uint64_t coming() const { return tracks[0].weight * tracks[0].asked + tracks[1].weight * tracks[1].asked; }
    uint64_t bytes() const { return tracks[0].bytes() + tracks[1].bytes(); }
    // Bytes it is about to need: at least a few frames for the clip that plays.
    uint64_t needs() const;
    // The clip that plays has nothing to follow the frame it shows.
    bool dry() const;

private:
    bool feed_track(size_t i, bool seen, uint64_t share, uint64_t& spare, Outbox& out);

    // How much of the frame on screen has been shown, in seconds.
    float time_ = 0;
    // The next frame is due and not there.
    bool waits_ = false;
};

}  // namespace themes
