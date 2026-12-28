// Where the small text floats.
#pragma once

#include <cmath>
#include <cstdint>

namespace glyphs {

// Each axis in -1..1.
struct Spot {
    float x = 0, y = 0;

    // A new one clearly away from this and off the middle row. `random(n)` is uniform in 0..n.
    template <class Random>
    Spot next(Random&& random) const {
        Spot to = *this;
        while (std::fabs(to.x - x) < 0.125f) {
            const float sign = random(2u) == 0 ? 1.0f : -1.0f;
            to.x = sign * static_cast<float>(random(64u)) / 128.0f;
        }
        while (std::fabs(to.y - y) < 0.25f) {
            const float sign = random(2u) == 0 ? 1.0f : -1.0f;
            to.y = sign * static_cast<float>(16 + random(112u)) / 128.0f;
        }
        return to;
    }
};

}  // namespace glyphs
