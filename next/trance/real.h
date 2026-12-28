// The parts of the player as they really are: the window, the graphics card, the bank, the drone, the headset, the menus, the tray and the
// door for programs that steer.
#pragma once

#include <memory>

#include "trance/parts.h"

namespace trance {

struct Real {
    // Bytes of memory to take the computer to have, or 0 for what it has.
    std::uint64_t ram = 0;
    // For `measure`: a picture of this size to draw into, in place of a window, which then never shows.
    Size canvas = {};
    // How loud, against what the show says.
    float gain = 1.0f;
    // For `measure`, filled in at the end: bytes of textures, late frames of films, and draws without their picture.
    struct Last {
        std::uint64_t textures = 0, films = 0, missing = 0;
    }* last = nullptr;
};

std::unique_ptr<Parts> real_parts(const Real& how = {});

}  // namespace trance
