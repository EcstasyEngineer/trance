// The one source of chance: SplitMix64, as Blood's std.rand has it, so that equal seeds give equal choices.
#pragma once

#include <cstdint>

namespace core {

class Rng {
public:
    explicit constexpr Rng(std::uint64_t seed) : state_(seed) {}

    constexpr std::uint64_t next() {
        state_ += 0x9E37'79B9'7F4A'7C15;
        std::uint64_t z = state_;
        z = (z ^ z >> 30) * 0xBF58'476D'1CE4'E5B9;
        z = (z ^ z >> 27) * 0x94D0'49BB'1331'11EB;
        return z ^ z >> 31;
    }

    // Uniform in 0..n; n must not be 0.
    constexpr std::uint64_t below(std::uint64_t n) {
        const std::uint64_t skip = (0 - n) % n;
        std::uint64_t x = next();
        while (x < skip) x = next();
        return x % n;
    }

    // In [0, 1), a multiple of 2^-24.
    constexpr float unit() { return static_cast<float>(next() >> 40) * 0x1p-24f; }

private:
    std::uint64_t state_;
};

}  // namespace core
