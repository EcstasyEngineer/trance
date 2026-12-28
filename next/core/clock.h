// Time. Real time is read in one place and handed on as nanoseconds, so that everything else can be tested and filmed.
#pragma once

#include <chrono>
#include <cstdint>

namespace core {

// Real time from some fixed moment.
inline std::uint64_t now_ns() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Patterns are written in seconds and played in ticks, this many a second when the show runs at its normal speed.
inline constexpr double TICKS_A_SECOND = 120.0;

// A picture of a film covers `seconds` for every `pictures`, such as 1 and 30, or 1001 and 30000: exact, however long the film.
struct FilmRate {
    std::uint32_t pictures = 30;
    std::uint32_t seconds = 1;
};

}  // namespace core
