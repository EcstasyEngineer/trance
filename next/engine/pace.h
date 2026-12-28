// How many ticks of content each frame gets. blood/engine/pace.blood is the reference.
#pragma once

#include <cstdint>

namespace engine {

// Turns the time between frames into ticks. Over any length of time the number is exact; how they are dealt out is this:
//
// - Where a whole number of ticks fits a refresh, or of refreshes a tick, every frame gets the same. Ordinary jitter would otherwise
//   give one frame too few and the next too many, which looks like a lost frame though none was. When the two clocks have drifted a
//   quarter of a tick apart, one frame gets one more or less.
// - Where they do not fit, such as 120 ticks on 144 or 90 Hz, no dealing is even. The ticks then follow a clock without the jitter,
//   which spreads the odd frames as far apart as they go: at 144 Hz every sixth has no tick, at 90 Hz every third two.
// - A frame that comes late gets all that it is due at once.
class Pace {
public:
    // The ticks to run now, `seconds` after the last frame. Not called for time that was paused.
    std::uint32_t ticks(double seconds, std::uint32_t fps);
    // How far the frame is past its last tick, 0 to 1, where ticks do not fit the display. Movement is drawn that much further on, so
    // it is even though the ticks are not. 0 where they fit.
    double ahead() const { return ahead_; }

private:
    void learn(double seconds);

    // Ticks due by the clock, and the same without the jitter.
    double due_ = 0.0;
    double even_ = 0.0;
    double ahead_ = 0.0;
    // What a frame usually takes, in seconds, and how many it was learned from.
    double usual_ = 0.0;
    std::uint32_t seen_ = 0;
    // Frames since the last tick, with this one.
    std::uint32_t since_ = 0;
};

}  // namespace engine
