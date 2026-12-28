// What tests look at of `tist mcp`; `serve` is in commands.h.
#pragma once

#include "tist/player.h"

namespace tist {

// The answer to one message, or empty for a notification. `who` is the player meant when a call names none.
string message(string_view line, const Target& who);
// The player's PNG as a JPEG no larger than an agent looks at.
bool small_jpeg(const std::vector<std::uint8_t>& png, std::vector<std::uint8_t>& jpeg);
// What an agent is told about `play`, with an example, and at the beginning.
extern const string_view PLAY, TOLD;

}  // namespace tist
