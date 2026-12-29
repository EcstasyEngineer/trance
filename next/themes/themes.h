// The theme bank: what is on screen, what comes next, and getting it off the disk in time.
//
// `Bank` decides and never waits: every call is bookkeeping in memory. `Loader` reads and decodes on threads of its own. Whoever draws
// sends pictures to the graphics card. A player gives each its turn in every frame:
//
//     auto loader = Loader::start(memory);
//     Bank bank({root, width, height, memory, font, seed});
//     hurry();                                   // the frame loop goes before the threads that decode
//     loop {
//         bank.apply(update);                    // whenever the folder's keeper gave one
//         bank.update(elapsed_ns);               // real time since the last frame, paused or not
//         // every tick of the pattern, which asks the bank as a `core::Bank`, and then `bank.tick()`
//         loader->turn(bank);
//         // the pattern draws; `held` are the pictures it still shows
//         bank.drops(held, gone);                // and the textures of `gone` are deleted
//         // take pieces from the bank as a `core::Lender`, draw and present
//     }
//     loader->close(bank);                       // once every piece is back
//
// Another folder in the same window: give back every piece, `loader->close(bank, 0)`, and a new loader and bank with `Options::after` at
// the old one's `last_id`. A program that makes a film sets `Options::film` and waits while `bank.hungry()`: `loader->wait(ms)`, then the
// same turn again with no time passed.
//
// All calls are for one thread, except that the bytes of a piece may be read on another; a piece has to be given back on the bank's.
// Pixels are copied once, by whoever sends them, and stay as they are until every piece of them is back, whatever has become of the
// picture. A picture is offered to the pattern only from the `update` after its last piece came back.
//
// What is loaded: two themes are on screen, the primary and the alternate, and a third is made ready. Each holds a bounded number of
// pictures, one of which is replaced every 1.3 seconds once it has been seen, in an order that goes through the whole folder before any
// returns. Each also has a clip, and another ready to follow it. What a theme inherits is drawn, and loaded, by the weight of the folder it
// comes from and not by how many files that has; its phrases likewise. A picture, a clip or a phrase waits until 16 others from its theme
// have been shown, or three quarters of them if there are fewer. Everything is counted in bytes, see `Memory`: a picture is decoded no
// larger than the screen can show at this zoom, and smaller only if too few would fit; a clip that fits in its share is decoded once and
// loops from the graphics card, and a longer one is decoded as it plays, a few frames ahead. Where frames cannot be sent in time, later
// clips are halved, but not below 1920x1080.
//
// Changes while it plays reload only what differs. A changed picture or clip plays as it was until the new one is ready; a removed one
// stays until the pattern moves on, and so does a theme that is switched off. A file that cannot be shown is left out until it changes, and
// `notes` says why.
#pragma once

#include "core/message.h"
#include "core/show.h"
#include "themes/parts.h"

namespace themes {

// Most bytes to hold.
struct Memory {
    // Of textures.
    size_t graphics = 0;
    // Of pixels in main memory on their way there.
    size_t main = 0;
    // That one decoder may take for itself, and the largest file that is read whole.
    size_t work = 0;

    // What suits a computer with `ram` bytes of memory: a twelfth of it for textures, for graphics in the processor draw on the same. If the
    // card has memory of its own, `video` bytes of it, never over half of that.
    static Memory of(uint64_t ram, uint64_t video = 0);
};

// Pictures a theme holds at once, if there is room.
inline constexpr size_t MOST_PICTURES = 24;

struct Options {
    // The show's folder.
    std::string root;
    // The screen or window, in pixels.
    uint32_t width = 0, height = 0;
    Memory memory;
    // For themes with no font of their own; see `system_font`.
    std::string system_font;
    uint64_t seed = 0;
    // Picture ids start after this. A bank that takes another's place in the same renderer passes the old one's `last_id`.
    uint64_t after = 0;
    // For a program that makes a film. The bank then takes one step only when the one before is done, so that the same show and seed give the
    // same film however fast the computer is; see `hungry`. A player would lose time by it.
    bool film = false;
};

// Figures for a display of what the bank is doing.
struct Figures {
    // Bytes of textures, and of decoded pixels in main memory.
    uint64_t graphics = 0, main = 0;
    // Pictures of the primary theme, the alternate and the next, and clip frames on hand for the same.
    std::array<size_t, 3> pictures{}, frames{};
    // Clip frames that were due before they were there.
    uint64_t late = 0;
};

class Bank final : public core::Bank, public core::Lender {
public:
    explicit Bank(Options options);

    // Takes in what the folder's keeper found. The work is spread over the next frames.
    void apply(const core::catalog::Update& u);
    // Once a frame, paused or not, with the real time since the last call.
    void update(uint64_t elapsed_ns);
    // The screen or window has another size. What is loaded stays as it is.
    void resize(uint32_t width, uint32_t height);
    // Another limit, for a program that learns only later how much memory the graphics card has.
    void limit_to(const Memory& memory) { memory_ = memory; }

    // What a pattern asks for.
    Picture image(bool second) override;
    void change_film(bool second) override;
    Picture frame(Picture picture, bool second, bool moves) override;
    void phrase(bool second, core::Use use, std::string& out) override;
    void font(std::string& out) override;
    core::Turned change_themes() override;
    // Puts this theme next, whatever its weight. False when it is the latest already, or there is nothing to show of it.
    bool bring(std::string_view name);
    void tick() override;

    // Sending pictures to the graphics card.
    std::optional<core::Piece> piece(size_t most) override;
    size_t waiting() const override { return out_.waiting; }
    // Adds the ids of textures nobody can ask for any more, a few in each call. `held` are the pictures that the pattern's registers still
    // show; those stay until they are let go.
    void drops(std::span<const uint64_t> held, std::vector<uint64_t>& out) { if (!out_.retired.empty()) out_.drops(held, out); }
    // Appends the pictures that are only kept because somebody still holds them, while there is no room for another on the graphics card. A
    // line of a pattern that is not on screen should let go of these, before `drops`.
    void excess(std::vector<uint64_t>& out) const;
    uint64_t last_id() const { return out_.last_id; }

    // Whether playing on now would show something late: a clip without its next frame, a side with nothing where there is something to come,
    // or themes that could not be changed yet. A program that makes a film waits while this is true; a player does not.
    bool hungry() const;
    // Something is being read, decoded, sent or deleted, so another `update` is wanted soon.
    bool is_busy() const;
    // There is nothing to show: no themes, or none of which anything could be loaded.
    bool blank() const;
    // Files that cannot be shown, and why; and a count that goes up when that would say something else.
    std::vector<core::Note> notes() const;
    uint64_t note_count() const { return note_count_; }
    // The names of the primary theme, the alternate and the next, as far as there are any.
    std::vector<std::string> names() const;
    Figures figures() const;

private:
    friend class Loader;
    friend struct Peek;
    static constexpr size_t NEXT = 2, REELS = 5, NOWHERE = 99;

    // What one side of the pattern has on screen, which may be from a theme that has been changed for another.
    struct Side {
        // The reel its movie is from.
        size_t movie = NOWHERE;
        // Seconds since anything asked for its movie.
        float idle = 0;
        // It has had a picture.
        bool begun = false;
    };
    struct Load {
        uint32_t file, rev, theme, home;
        std::string path;
        // It takes the place of another.
        bool swap;
        // Once it is decoded.
        Picture picture;
    };
    // `until`: when it is to be tried again, or 0 for never.
    struct Bad {
        uint32_t file, rev, home;
        std::string path, why;
        uint64_t until;
    };
    // A theme's new lists, sorted by folder a part at a time. How many of each are still to do, from the end.
    struct Incoming {
        std::shared_ptr<const core::catalog::Theme> theme;
        size_t pictures_left, clips_left;
        std::vector<Source> pictures, clips;
        std::vector<std::pair<uint32_t, uint32_t>> found;
    };

    void placed(const core::Rows& rows) override { out_.placed(rows.picture.id, rows.rows); }

    uint64_t fitted() const { return uint64_t{width_} * height_ * 4; }
    void adopt(const core::Show& show);
    uint32_t mix_for(std::string_view name) const;
    size_t place(uint32_t id) const;
    Theme* at(uint32_t id);
    const Theme* at(uint32_t id) const { return const_cast<Bank*>(this)->at(id); }
    Theme* in_slot(size_t slot) { return slots_[slot] == NONE ? nullptr : at(slots_[slot]); }
    const Theme* in_slot(size_t slot) const { return const_cast<Bank*>(this)->in_slot(slot); }
    bool is_on(uint32_t id) const { return slots_[0] == id || slots_[1] == id || slots_[2] == id; }
    void take_in();
    void install(Incoming n);
    void unload(Theme& t, size_t k);
    std::string under_root(const std::string& path) const;

    uint32_t pick(uint32_t last);
    // It is in the place of the next one, and there is another that it could be.
    bool repeats() const;
    void arrived();
    size_t usable() const { return static_cast<size_t>(std::count_if(themes_.begin(), themes_.end(), [](const Theme& t) { return t.usable(); })); }
    void settle();
    bool good(size_t slot) const { const Theme* t = in_slot(slot); return t && t->usable(); }
    void put(size_t slot, uint32_t theme);
    size_t spare_reel(size_t leaving);
    bool in_slots(size_t r) const { return reel_of_[0] == r || reel_of_[1] == r || reel_of_[2] == r; }
    // It is on screen, or may be.
    bool watched(size_t r) const { return sides_[0].movie == r || sides_[1].movie == r; }
    bool in_use(size_t r) const { return in_slots(r) || watched(r); }
    void clear_reels();
    void leave(uint32_t id);
    bool next_is_ready() const;
    bool settled(const Theme& t) const { return t.spent() && loading_for(t.id) == 0; }

    uint64_t share() const;
    uint64_t room(const Theme& t) const;
    size_t loading_for(uint32_t theme) const;
    bool is_full(const Theme& t) const;
    bool is_crowded() const;
    uint64_t limit() const;
    bool is_bad(uint32_t file, uint32_t rev) const;
    Fit fit(uint64_t share, uint64_t many, uint64_t few) const;
    void ease(Reel& r);
    void load();
    void load_next(Theme& t, bool swap);
    void start_load(const Theme& t, uint32_t home, const Entry& e, bool swap);
    uint64_t mix_of(uint32_t home) const { const Theme* t = at(home); return t ? t->mix : 1; }
    void admit(Theme& t, const Resident& r, bool swap);
    void land(uint64_t id);
    void unfit(Bad bad, bool later);
    void retry();
    void weigh(size_t slot);
    void deliver(Done done);

    void turn_reel(size_t slot, uint64_t& spare);
    uint64_t clip_share(size_t slot, const Theme& t) const;
    bool quiet(size_t r) const;
    void queue_clip(Theme& t, Reel& r);
    std::pair<uint32_t, std::string> clip(uint32_t theme, uint32_t file) const;
    uint64_t coming() const;
    void feed();
    Picture still(bool second);
    void mark_shown(uint32_t file);
    Picture film_frame(size_t side);
    void theme_phrase(size_t side, bool spaced, std::string& out);
    bool can_make_room() const;
    void make_room();
    uint32_t urgency(const Upload& u) const;

    std::string root_;
    uint32_t width_, height_;
    float grow_;
    Memory memory_;
    std::string system_font_;
    bool film_;
    // Pixels that a frame of a clip may have, once it has shown that the graphics card cannot be sent more in time.
    uint64_t frame_limit_ = UINT64_MAX;
    // Pieces handed out so far.
    uint64_t pieces_ = 0;
    // For what is loaded and which pictures come, which depends on how fast the computer is; and for all other choices, so that a film made
    // twice from one seed has the same themes and words.
    Rng rng_, lots_;
    Outbox out_;
    // In order of `id`.
    std::vector<Theme> themes_;
    // The primary theme, the alternate, and the one that comes next.
    std::array<uint32_t, 3> slots_{NONE, NONE, NONE};
    // The one that was asked for by name, until it is on screen.
    uint32_t brought_ = NONE;
    std::array<Side, 2> sides_;
    // One for each slot, and two for what the sides still show of themes that have left. And which of them each slot has.
    std::array<Reel, REELS> reels_{Reel(0), Reel(1), Reel(2), Reel(3), Reel(4)};
    std::array<size_t, 3> reel_of_{0, 1, 2};
    std::vector<Load> loads_;
    std::vector<Bad> bad_;
    std::vector<core::Note> other_notes_;
    uint64_t note_count_ = 0;
    // Bytes of the latest picture, as a guess at the next.
    uint64_t typical_ = 0;
    // From the settings.
    float tick_;
    std::vector<std::string> say_;
    // Which of them is on screen.
    std::optional<size_t> said_;
    core::Named<core::Theme> settings_;
    std::vector<Incoming> incoming_;
    bool more_ = true;
    // Something changed that could mean other themes in the slots.
    bool unsettled_ = false;
    // Real time since the start, and since the last swap.
    uint64_t now_ = 1, swapped_ = 0, first_seen_ = 0;
    std::array<bool, 2> owed_{};
    // A new picture waits because the graphics card has its share already.
    bool tight_ = false;
    std::vector<uint64_t> landing_;
};

// The threads that read and decode: one for pictures and one for the clips of each theme, so that a large photograph never holds up a film,
// nor one film another. A thread and the frame loop share two rings of messages, one for each way, that are written by one side only and
// read by the other only; so there is no lock, and a thread that is held up in the middle of something never holds up the frame loop. A
// thread keeps what it has decoded until it hears that the pixels are done with, so the frame loop never frees a picture either.
class Loader {
public:
    // Null if Windows would not start the threads. One loader serves one bank.
    static std::unique_ptr<Loader> start(const Memory& memory);
    ~Loader();

    // Hands the bank what is finished and the threads what it wants next. Never waits.
    void turn(Bank& bank);
    // Waits up to `ms` for something to be finished. For a program that makes a film; a player never waits.
    void wait(uint32_t ms);
    // Stops the threads, and frees all pixels: every piece of `bank` has to be back, and it must not be used any more. A thread in the middle
    // of a large picture is not waited for longer than `grace_ms`; it finishes and leaves by itself, or ends with the program.
    void close(Bank& bank, uint32_t grace_ms = 300);

private:
    struct Desk;
    Loader() = default;
    void stop(uint32_t grace_ms);
    std::vector<std::shared_ptr<Desk>> desks_;
    std::vector<void*> threads_;
    std::shared_ptr<void> news_;
};

// Puts the calling thread above the ones that decode, and above other programs that keep every processor busy: Windows has a list for threads
// that owe somebody a picture or a sound at a fixed time. For the frame loop. It lasts until the thread ends.
void hurry();
// How much memory the computer has, for `Memory::of`.
uint64_t ram();
// The font for themes that name none, or "".
std::string system_font();

}  // namespace themes
