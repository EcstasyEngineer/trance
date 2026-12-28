// The loops of the drone, for four frames at a time, once for every processor and once for those with AVX. Both do the same operations in
// the same order, without fused multiply-adds, so they give the same samples to the bit.
#pragma once

#include <cstddef>

namespace entrain {

// An oscillator as four consecutive points on the unit circle, and the turn that takes them four frames on. While the frequency glides
// the turn itself turns, by the same angle each step.
struct Spin {
    double c[4], s[4], turn_c[4], turn_s[4];
    double bend_c, bend_s;
    bool bends;
};

struct Ramp {
    double first, step;
};

struct Tone {
    Spin left, right, pulse;
    bool pulses;
    Ramp gain;
    // Half of how deep the pulses go.
    Ramp half;
};

// `n` is rounded up to a multiple of 4, which the buffers have room for.
struct Kernel {
    // Adds a tone.
    void (*add)(const Tone& tone, double* left, double* right, std::size_t n);
    void (*scale)(Ramp gain, double* left, double* right, std::size_t n);
    // Adds the squares of both sides to `square`, and keeps the largest of either in `peak`, by lane.
    void (*measure)(const double* left, const double* right, std::size_t n, double* square, double* peak);
    // The samples as they go out, clipped and at one level. Does the largest part of `n` that is a multiple of 4 and gives how many.
    std::size_t (*finish)(const double* left, const double* right, float level, float* out, std::size_t n);
};

extern const Kernel SSE2;
extern const Kernel AVX;
// The best one here.
const Kernel& kernel();

}  // namespace entrain
