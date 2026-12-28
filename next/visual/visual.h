// A pattern on screen: its clocks, what its lines have chosen, and its inputs. blood/visual is the reference.
#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/message.h"
#include "core/pattern.h"
#include "core/scene.h"
#include "lang/lang.h"
#include "sched/sched.h"

namespace visual {

using core::u32;

// A pattern with what can be worked out about it once. It never changes, so threads may share it.
struct Script {
    core::Pattern pattern;
    // The lines that choose something, by block, and each block's stretch of them.
    std::vector<u32> choosers;
    std::vector<core::Span> by_block;
    // Lines with a number that an input moves; the others are worked out only once.
    std::vector<std::uint8_t> steered;

    explicit Script(core::Pattern p);
};

class Playing {
public:
    // Reads a pattern and makes it ready to play, with its inputs at their defaults. Takes up to some milliseconds.
    static std::optional<Playing> open(std::string_view source, lang::Error& why);

    // What this one takes over from `was`, for `swap`. It allocates, so it is made where the pattern is opened, away from the frames.
    void prepare(std::shared_ptr<const Script> was);
    // Puts `next`, an edited version of the pattern, in this one's place without a jump, and leaves the old one in `next`. It allocates
    // nothing if `next` was prepared for this script.
    //
    // - It goes on from the same tick of the cycle, or ends there if the new cycle is shorter. Clocks whose timing was not edited read
    //   what they read before.
    // - A `sometimes`, or a cut whose length an input sets, finishes as it began, if the clocks around it still agree.
    // - Each line keeps its picture and its count: the lines of a block stand for those of the same kind in the old block, in order. A
    //   line that is new shows from its next cut.
    // - Inputs keep their value. One that nobody has set glides to its new default.
    void swap(Playing& next);
    const std::shared_ptr<const Script>& script() const { return script_; }

    // One content tick: moves every clock by one, then chooses for the blocks that start. Allocates nothing.
    void tick(core::Host& host);
    // Draws the frame. `seconds` of play have passed since the last one, by which the inputs glide and the spiral turns, so that
    // neither depends on how many frames or ticks there are. `ahead` is the part of a tick that has passed since the last one:
    // movement and fades are drawn that much further on.
    void render(core::Host& host, double seconds, double ahead);

    // The cycle has shown its last tick; another starts it again.
    bool done() const { return tree_.complete(0); }
    void restart() { tree_.reset(); }
    const std::string& name() const { return script_->pattern.name; }
    // Ticks in the cycle, and how many of them were shown.
    u32 length() const { return tree_.length(0); }
    u32 position() const { return tree_.position(0); }
    // Lets go of those of `pictures` that lines have which are not on screen now, for a bank with no room for them. Such a line chooses
    // anew when its block starts; one that comes back in the middle of a turn asks for another picture.
    void forget(std::span<const std::uint64_t> pictures);
    // Appends the pictures it still shows, for the bank to keep. Never the empty picture; may repeat one.
    void held(std::vector<std::uint64_t>& out) const;

    std::vector<core::Dial> inputs() const;
    // Sends an input to `value`, or to the end of its range nearest to that, in `seconds`. False when the pattern has no such
    // input or `value` is not a number.
    bool set(std::string_view name, float value, double seconds = core::GLIDE);
    // Sends every input to its value in `values`, or to its default when it has none there. Repeating it changes nothing.
    void follow(const core::Named<float>& values, double seconds = core::GLIDE);

private:
    // What a line has chosen.
    struct Pick {
        // It has something to show. Not before its block first starts, nor in a turn that its odds pass over.
        bool shows = false;
        // The picture is theme 2's.
        bool second = false;
        // The picture moves this time.
        bool moves = false;
        // Turns since the last that counted.
        u32 count = 0;
        core::Picture picture;
    };
    // An input on its way to `goal`.
    struct Knob {
        double goal;
        // Seconds until it gets there.
        double left = 0.0;
        // Somebody chose the goal; otherwise it is the pattern's default.
        bool held = false;
    };

    // The numbers of a line, as the inputs have them now: up to three points for each motion.
    struct Points {
        double zoom[3], approach[3], opacity[3], speed[3];
    };
    // Which block, line and input of the old pattern each of this one's stands for, or `core::NONE`.
    struct Mates {
        std::shared_ptr<const Script> was;
        std::vector<u32> blocks, lines, inputs;
    };

    explicit Playing(core::Pattern pattern);
    void settle(bool all);
    void enter(u32 block, core::Host& host);
    void draw(const core::Line& line, const Points& at, Pick& pick, core::Host& host, double seconds, double ahead);
    void glide(double seconds);
    void aim(std::size_t i, std::optional<double> to, double seconds);
    double amount(const core::Value& x) const { return lang::value(x, script_->pattern.ops, values_); }
    double motion(const core::Motion& m, const double* at, double ahead) const;
    double faded(const core::Fade& f, u32 block, double ahead) const;
    double odds(const core::Chance& c) const;

    std::shared_ptr<const Script> script_;
    sched::Tree tree_;
    // One for each line.
    std::vector<Pick> picks_;
    std::vector<Points> points_;
    // What each input is at.
    std::vector<double> values_;
    std::vector<Knob> knobs_;
    std::vector<u32> entered_;
    Mates mates_;
    // An input has moved since `points_` was worked out.
    bool moved_ = true;
    // Before the first tick nothing is on screen, so inputs jump instead of gliding.
    bool started_ = false;
};

}  // namespace visual
