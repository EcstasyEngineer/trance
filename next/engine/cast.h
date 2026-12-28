// Which pattern plays. blood/engine/cast.blood is the reference. Used by the engine; others only need Entry, Order, Opened and `open`.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/random.h"
#include "visual/visual.h"

namespace engine {

using core::u32;

// A pattern of the show, as the catalog lists it but for its text.
struct Entry {
    u32 id = 0;
    // Goes up when its text changes.
    u32 rev = 0;
    // How often it is chosen, against the others. 0 is never.
    u32 weight = 0;
    std::string name;
};

// Something to open with `open`, away from the frame loop.
struct Order {
    // The pattern of the show whose text is wanted; or none, for the one that somebody asked to play.
    std::optional<u32> pattern;
    std::uint64_t ticket = 0;
    // What it takes over from, when it is a new version of the pattern on screen.
    std::shared_ptr<const visual::Script> was;
};

// What became of an order. Hand it to `Engine::take` whatever it is.
struct Opened {
    std::uint64_t ticket = 0;
    std::optional<visual::Playing> pattern;
    // Why there is none.
    lang::Error why;
};

// Reads a pattern and makes it ready to play. Takes up to some milliseconds.
Opened open(const Order& order, std::string_view source);

// The rules:
//
// - A pattern plays to its end. Then it either stays for another round or the next is drawn by weight, which may be the same again.
// - One that takes `STAY_TICKS` or less never stays; a longer one stays with a chance of `1 - STAY_TICKS / length`, so half the time at
//   17 seconds. One that is off, or gone, does not stay.
// - With nothing to choose from, what plays goes on.
// - `play` cuts in at once and holds until it is let go, which cuts in as well.
//
// The draw is made when a round begins, so that the next pattern can be opened while this one plays. Every order has a ticket of its
// own, and only the one that is still wanted is taken: whatever comes later than that is dropped.
class Cast {
public:
    // In the 120 ticks a second that patterns are written for.
    static constexpr std::uint64_t STAY_TICKS = 1024;

    struct Who {
        enum class Kind : std::uint8_t { Nobody, Own, Played };
        Kind kind = Kind::Nobody;
        // Of the show's own.
        u32 id = 0, rev = 0;
    };

    Cast() { orders_.reserve(8); }

    // The next order that is still wanted.
    std::optional<Order> pending();
    Order play();
    void release(core::Rng& rng, u32 fps);
    // The patterns there are now, all of them.
    void list(std::vector<Entry> pool, core::Rng& rng, u32 fps);
    // Before each tick. True when another pattern has come on, which has not had its first tick yet.
    bool step(core::Rng& rng, u32 fps);
    // Takes in what was opened. True if `o` has a new version of the pattern on screen, for the caller to put in its place.
    bool take(Opened& o, core::Rng& rng, u32 fps);

    // The pattern on screen; none before the first.
    std::optional<visual::Playing> now;
    Who who() const { return who_; }
    // `play` holds what is on screen, or comes next.
    bool holding() const { return holding_; }
    const Entry* entry(u32 id) const;

private:
    // What follows when the pattern on screen has ended.
    struct Next {
        enum class Kind : std::uint8_t { Same, Ordered, Ready };
        Kind kind = Kind::Same;
        Who who;
        std::uint64_t ticket = 0;
        std::optional<visual::Playing> playing;
    };
    struct Edit {
        std::uint64_t ticket;
        u32 rev;
    };

    Order order(std::optional<u32> what) { return {what, ++tickets_, nullptr}; }
    bool wants(std::uint64_t ticket) const;
    std::uint64_t weight(const Entry& e) const;
    void decide(core::Rng& rng, u32 fps);

    std::vector<Entry> pool_;
    // Ids and revs that could not be opened.
    std::vector<std::pair<u32, u32>> broken_;
    Who who_;
    Next next_;
    bool holding_ = false;
    // The ticket of a `play` that is still being opened, and of a new version of the pattern on screen.
    std::optional<std::uint64_t> asked_;
    std::optional<Edit> edit_;
    std::uint64_t tickets_ = 0;
    std::vector<Order> orders_;
};

}  // namespace engine
