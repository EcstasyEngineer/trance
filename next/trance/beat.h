// The rhythm of the display: how much time each frame stands for, which frames came late, and when to wait because nothing else does.
// blood/trance/beat.blood is the reference.
//
// `present` returns early or late by a little, and may be some frames ahead of the display. So a frame is given the time of a whole
// number of refreshes, which is what will be seen, and one that comes late counts only if it is not made up for at once.
#pragma once

#include <cstdint>

namespace trance {

class Beat {
public:
    explicit Beat(std::uint32_t hz) { find(hz); }

    // What Windows says of the display with the window. If that is something else than before, the rhythm is found anew; the time since
    // the last frame counts all the same.
    void tune(std::uint32_t hz);
    // Finds the rhythm anew, for when a headset sets the pace from now on, or no longer.
    void start_over(std::uint32_t hz) { find(hz); }
    // Playing was interrupted: the time until the next frame does not count.
    void rest() { last_ = 0; }
    // A frame begins at `now`. Gives the time that it stands for, in ns.
    std::uint64_t step(std::uint64_t now);
    // How long to wait before the next frame, in ns. Nothing, as long as the display holds the frames up; one that sleeps, or a window
    // that nobody can see, does not.
    std::uint64_t spare() const;

    std::uint64_t late() const { return late_; }
    double usual() const { return usual_; }

private:
    void find(std::uint32_t hz);
    double period() const;

    // Seconds a refresh takes, as Windows says, in whole hertz; and from one frame to the next, as they come.
    double said_ = 0, usual_ = 0;
    // When the last frame began, in ns; 0 before the first and after a rest.
    std::uint64_t last_ = 0;
    double owed_ = 0;
    // Refreshes that have passed for each frame drawn, less one, summed up; the least it was; and for how many frames it has been
    // clearly over that.
    double drift_ = 0, least_ = 0;
    std::uint32_t over_ = 0;
    // Frames ahead of the clock.
    double ahead_ = 0;
    std::uint64_t late_ = 0;
    // The first frames find the rhythm; there is little to see yet.
    std::uint32_t young_ = 0;
};

}  // namespace trance
