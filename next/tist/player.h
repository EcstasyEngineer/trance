// Talking to the player: finding it, asking it, starting it, and moving its settings over time.
#pragma once

#include <memory>

#include "tist/sight.h"

namespace tist {

// Which player is meant. On this computer `pick` is its number or part of its folder, and empty is the only one there is. With a
// `place` it runs on another computer, and `code` lets us in.
struct Target {
    string pick, place, code;
    bool operator==(const Target&) const = default;
};

// The player this console controls. What cannot be done is thrown as Trouble.
class Player {
public:
    // The real one. On this computer it connects anew for each request, so a player may come and go between two lines at the
    // prompt. A connection to another computer takes several trips over the network, so it is kept as long as this is there:
    // gliding sends thirty changes a second.
    static std::unique_ptr<Player> to(Target who);
    virtual ~Player() = default;
    virtual core::Reply ask(const core::Request& request) = 0;
    // Whether it runs on another computer, where only a part of all this is allowed.
    virtual bool remote() const = 0;
};

// The folder of a player on this computer; nothing for another user's, or one that has just gone.
std::optional<string> folder_of(std::uint32_t player);

// Asks, and turns a refusal into Trouble.
void tell(Player& player, const core::Request& request);
Sight sight(Player& player);
// Brings in the theme with this name next.
void bring(Player& player, const string& theme);
// What is on screen, as a PNG at most `side` pixels wide and high.
std::vector<std::uint8_t> picture(Player& player, std::uint32_t side);

// Lays `patch` over the show, taking `over` seconds to get there. The player itself takes the inputs there and this does not wait
// for them. Other numbers are sent step by step, and everything else changes at the start.
void change(Player& player, const Sight& s, const Json& patch, std::optional<float> over);

// Starts the player beside this program on `folder` and waits until it answers. It begins hidden and silent.
void start_player(string_view folder);

}  // namespace tist
