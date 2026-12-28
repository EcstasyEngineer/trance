// Plays the drone, the only sound there is, on the default output device.
//
//     sound::Sound s;
//     s.set(show.sound, paused);                 // now, and whenever either changes
//
// A thread of its own makes the drone and feeds the device. What to play is handed to it without a lock, so the caller never waits. While
// there is nothing to hear for a second, the device is closed and the thread sleeps until something is set. When this is gone, what plays
// has faded out and the device is closed.
#pragma once

#include <cstdint>
#include <memory>

#include "core/show.h"

namespace sound {

// Since the start: how often the device ran dry. `rate` is 0 while no device is open, and `error` is the last HRESULT that took one away
// (-1 no event handle, -2 the device stopped asking for data).
struct Stats {
    std::uint64_t underruns = 0;
    std::uint32_t rate = 0;
    std::int32_t error = 0;
    bool operator==(const Stats&) const = default;
};

class Sound {
public:
    Sound();
    ~Sound();
    Sound(const Sound&) = delete;
    Sound& operator=(const Sound&) = delete;

    // Plays `sound` from now on: tones, loudness and mute. `paused` is for a show that stands still or is hidden. Nothing clicks, and
    // saying the same again changes nothing. `gain` as in `entrain::Bed::set`.
    void set(const core::Sound& sound, bool paused, float gain = 1.0f);
    Stats stats() const;

private:
    struct Player;
    std::unique_ptr<Player> player_;
};

}  // namespace sound
