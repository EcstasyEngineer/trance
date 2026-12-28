#include "sound/sound.h"

#include <thread>

#include "sound/feed.h"

namespace sound {

struct Sound::Player {
    Line line;
    std::thread feeder{[this] { feed(line); }};
    ~Player() {
        line.close();
        feeder.join();
    }
};

Sound::Sound() : player_(std::make_unique<Player>()) {}
Sound::~Sound() = default;

void Sound::set(const core::Sound& sound, bool paused, float gain) { player_->line.set({sound, paused, gain}); }

Stats Sound::stats() const {
    const Line& l = player_->line;
    return {l.underruns.load(std::memory_order_relaxed), l.rate.load(std::memory_order_relaxed), l.error.load(std::memory_order_relaxed)};
}

}  // namespace sound
