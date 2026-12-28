// The whole player but for its parts: its threads, and the loop of the one that draws. blood/trance is the reference.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "trance/parts.h"

namespace trance {

// How the program was started; tests and `measure` start it in other ways than `run`.
struct Setup {
    std::string path;
    bool hidden = false;
    // Without the tray and the menus.
    bool alone = false;
    // By `core::now_ns`.
    std::uint64_t began = 0;
    // End after so many seconds, or never.
    std::uint32_t seconds = 0;
    // The window never shows, so what is drawn counts as seen though it is not.
    bool unseen = false;
};

// Where the time of a frame went, in microseconds.
struct Tick {
    // From the start of the program to the start of the frame.
    std::uint64_t at = 0;
    // Waiting that `Beat` asked for; Windows' messages and those of the other threads; everything else up to `present`; and `present`.
    std::uint32_t slept = 0, heard = 0, work = 0, present = 0;
    // Frames that count as late now.
    std::uint32_t late = 0;
};

// For `measure`, and for whoever looks for what made a frame late.
struct Figures {
    // Nanoseconds from the start until the window was there, and until the first picture was on the display.
    std::uint64_t window = 0, picture = 0;
    std::uint64_t frames = 0, late = 0;
    std::uint32_t hz = 0;
    // Each frame, only if `keep`.
    bool keep = false;
    std::vector<Tick> ticks;
};

// Starts all threads, and ends when the one that draws does, which is this one. Gives why it could not play, or nothing.
std::string play(const Setup& setup, Parts& parts, Figures& figures);

// trance.exe [--hidden] [FOLDER]: a show in a folder, or a settings file such as `night.json` in one. Without a folder it is the one the
// program was started in, which for a double-click is the one it lies in. Gives the exit code.
int run(std::span<const std::string> words, Parts& parts);

}  // namespace trance
