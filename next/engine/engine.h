// A show in time: which pattern plays, when themes change, how many ticks a frame gets, and what is on screen. It has no window, clock,
// file, thread or sound of its own; a player and a program that makes films drive the same one. blood/engine is the reference.
//
//     engine::Engine e(bank, seed);
//     e.apply(show);                             // at the start, and whenever a setting has changed
//     e.patterns(entries);                       // the same for the patterns of the show
//     loop {
//         while (auto o = e.order()) ..          // to a helper thread, which calls `engine::open(*o, source)`
//         while (..) e.take(opened);             // what has come back from it; what is left in it goes back to that thread
//         e.frame(elapsed_ns);                   // real time since the last call; or `e.film({30, 1})`
//         ..                                     // for each output: draw `e.scene()`
//         e.forget(excess);                      // what the bank has no more room for, if any
//         e.held(ids);                           // pictures that the bank must keep
//     }
//
// The helper thread should be the one that keeps the show's folder, so that it never opens an older text than the one the engine was
// last told of.
//
// `frame` and `film` do not allocate, except to make room for a phrase longer than any before it, and `take` never does. They free the
// memory of a pattern that has ended.
//
// For a film to come out the same each time, serve every order and wait until the bank has the next themes loaded before each picture.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/clock.h"
#include "core/message.h"
#include "core/scene.h"
#include "core/show.h"
#include "engine/cast.h"
#include "engine/pace.h"
#include "engine/scene.h"

namespace engine {

class Engine {
public:
    // `bank` has to outlive it.
    Engine(core::Bank& bank, std::uint64_t seed) : scene_(bank, seed) {}
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Takes over what differs in `show` and leaves everything else as it is. Inputs take `over` seconds to get where they are sent.
    void apply(const core::Show& show, float over = core::GLIDE);
    // Every pattern of the show. The one on screen goes on, and is changed where it is when its text has changed.
    void patterns(std::vector<Entry> all) { cast_.list(std::move(all), scene_.rng, fps_); }
    // The next pattern to open, if one is needed.
    std::optional<Order> order() { return cast_.pending(); }
    // Asks for a pattern that is not one of the show's. Open its text with this order. It comes on as soon as it is taken, and holds
    // until `release`. If it is refused nothing changes.
    Order play() { return cast_.play(); }
    // Back to the show's own choice.
    void release() { cast_.release(scene_.rng, fps_); }
    // Takes in what was opened. What nobody wants any more stays in `o`, as does the old version of an edited pattern.
    void take(Opened& o);
    // Brings in the next themes as soon as they are loaded, whatever the setting.
    void next_themes() { turns_.asked = true; }

    // Plays what `elapsed_ns` of real time covers and writes the frame down. Gives the ticks that were played.
    u32 frame(std::uint64_t elapsed_ns);
    // The same for the next picture of a film. The first has always had a tick, so that there is something to see.
    u32 film(core::FilmRate rate);
    const core::Frame& scene() const { return scene_.frame; }

    // Lets go of those of `pictures` that are not on screen now. Without this a long pattern keeps one for each of its lines.
    void forget(std::span<const std::uint64_t> pictures);
    // Appends the pictures that are on screen, or will be when it goes on. The bank must keep those; may repeat one.
    void held(std::vector<std::uint64_t>& out) const;

    // For `core::Now`. It is time for other themes and they are not loaded yet.
    bool loading() const { return turns_.waits; }
    // The name of the pattern on screen, or nothing before the first.
    std::string_view pattern() const;
    // How far it is in its cycle, in ticks.
    u32 position() const { return cast_.now ? cast_.now->position() : 0; }
    // Whether a `play` holds the screen.
    bool holding() const { return cast_.holding(); }
    // What the pattern on screen lets one steer.
    std::vector<core::Dial> inputs() const;

private:
    // When the next pair of themes is due. Time is counted in ticks, so a film gets the same as a player.
    struct Turns {
        core::Turn mode = core::Turn::Off;
        // By time: seconds this pair has been on, up to `after`.
        double age = 0.0;
        double after = 0.0;
        float chance = 0.0f;
        // By chance: it has come up.
        bool hit = false;
        // Somebody asked for the next.
        bool asked = false;
        // It is time, but they are not loaded yet.
        bool waits = false;
    };
    // An input on its way to where the show has it, for the next pattern with one of that name to go on from.
    struct Glide {
        std::string name;
        double now, goal, left;
    };

    void run(u32 ticks, double seconds, double ahead);
    void tick();
    void turn();
    void steer(const core::Named<float>& values, float seconds);

    Scene scene_;
    Cast cast_;
    Pace pace_;
    Turns turns_;
    u32 fps_ = 120;
    // Paused or hidden.
    bool still_ = false;
    // The time before the next frame was not played.
    bool resumed_ = true;
    // Of a film: what is left over of a tick, in parts of one picture a second; and whether it has had its first tick.
    std::uint64_t rest_ = 0;
    bool begun_ = false;
    core::Named<float> values_;
    std::vector<Glide> glides_;
};

struct Colour {
    float r = 0, g = 0, b = 0, a = 0;
    bool operator==(const Colour&) const = default;
};

// How to draw the show. A colour that cannot be read is nothing at all.
struct Style {
    float zoom = 0;
    Colour spiral_a, spiral_b, words, shadow;
};
Style style(const core::Show& show);

}  // namespace engine
