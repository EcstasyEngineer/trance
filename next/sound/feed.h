// The audio thread's loop, apart from Windows' devices so that tests can take a device away.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "entrain/entrain.h"
#include "sound/sound.h"

namespace sound {

// All there is to say to the thread: the newest replaces the ones before.
struct Want {
    core::Sound sound;
    bool paused = false;
    float gain = 1.0f;
};

// What the thread and the others share.
class Line {
public:
    Line();
    ~Line();
    void set(Want want);
    // The end. Nothing may be set after it.
    void close();
    // Applies what was set since the last time, first waiting for something if `wait`. False when it is over.
    bool listen(entrain::Bed& bed, bool wait);
    // Waits, but no longer than until the end. False when it is over.
    bool rest(std::uint32_t ms);

    std::atomic<std::uint64_t> underruns{0};
    std::atomic<std::uint32_t> rate{0};
    std::atomic<std::int32_t> error{0};

private:
    std::atomic<Want*> newest_{nullptr};
    std::atomic<bool> over_{false};
    void* wake_;
    void* end_;
};

// What went wrong with a device; every reason leads to the same retry.
struct Lost {
    std::int32_t code = 0;
    explicit operator bool() const { return code != 0; }
};

// An output device. Every call but the last two may lose it.
class Output {
public:
    virtual ~Output() = default;
    // The default device of now. Unless this fails, `close` follows in the end.
    virtual Lost open(std::uint32_t& rate, std::uint32_t& frames) = 0;
    virtual Lost start() = 0;
    // Waits until the device wants more. False when it has not for a second.
    virtual bool wait() = 0;
    // The frames still to be played.
    virtual Lost queued(std::uint32_t& frames) = 0;
    virtual Lost put(std::span<const float> frames) = 0;
    // Whether another device is the default now.
    virtual bool moved() = 0;
    virtual void close() = 0;
    // The time in ns, and time passing between two tries, which the end cuts short.
    virtual std::uint64_t now() = 0;
    virtual void rest(std::uint32_t ms) = 0;
};

// Until `line` is closed. Opens a device only when there is something to hear. One that is gone or busy is tried again shortly; a new
// default one is opened at once.
void keep_playing(Line& line, Output& output);

// On the default device, for the thread that calls it.
void feed(Line& line);

}  // namespace sound
