// A stand-in for the player: the real door, the real settings and the real pattern reader, but no window and no sound. For testing
// the console, and for working on the menus without the player. As a program: next_stand_in FOLDER [SECONDS [PORT]]. With a port it
// also takes remotes there, as far as this computer's own loopback address, with the code CODE.
#pragma once

#include <atomic>
#include <memory>
#include <thread>

#include "tist/sight.h"
#include "wire/wire.h"

namespace tist {

inline constexpr string_view CODE = "K7QD-M2XP-9RTW-4HJC";

class StandIn {
public:
    // Runs on a thread of its own under `number`, until it is asked to quit or this goes.
    StandIn(std::uint32_t number, string folder, std::uint16_t port = 0, bool hidden = false);
    ~StandIn();
    StandIn(const StandIn&) = delete;
    // Whether it could open its door.
    bool good() const { return door_ != nullptr; }
    bool ended() const { return ended_; }

private:
    void live();

    std::unique_ptr<wire::Server> door_;
    string folder_;
    bool hidden_;
    std::atomic<bool> stop_ = false, ended_ = false;
    HANDLE wake_;
    std::thread thread_;
};

}  // namespace tist
