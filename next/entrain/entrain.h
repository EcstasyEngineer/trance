// The drone: the only sound trance makes. blood/entrain/entrain.blood is the reference, sample for sample.
//
// Each tone is a left and a right carrier, split by the binaural beat, under pulses that run 180 degrees apart in the two ears, so it
// still drives on speakers. Each oscillator is a rotating vector, four frames a step, set again from an exact phase every `SEGMENT`
// frames. Tones are made at the rate they are played at, so nothing is ever resampled.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "core/show.h"

namespace entrain {

// A parameter walking to `target` by `step` a frame for `left` more frames. Counting frames makes every segment a straight line with a
// known end.
struct Glide {
    double current = 0.0, target = 0.0, step = 0.0;
    std::uint64_t left = 0;

    static Glide at(double value) { return {value, value, 0.0, 0}; }
    void to(double target, std::uint64_t frames);
    void retime(std::uint32_t from, std::uint32_t to);
    void skip(std::uint64_t n);
    std::uint64_t limit(std::uint64_t n) const { return left > 0 && left < n ? left : n; }
};

// Phases are in turns, 0 to 1.
struct Layer {
    Glide left_hz, right_hz, pulse_hz;
    // 0 is a continuous tone and 1 the full gate. Turning the gate on or off moves this, because a rate gliding to zero slows without
    // ever arriving and stepping the envelope clicks.
    Glide depth;
    Glide gain;
    // Dropped from the configuration and fading out. Only ever set past the configured layers.
    bool dying = false;
    double left_phase = 0.0, right_phase = 0.0, pulse_phase = 0.0;
};

// Everything that decides the next frame. Whoever plays it, a device or a film, calls `fill` for as many frames as it needs next, and
// gets the same sound.
class Bed {
public:
    // A bed with no tones, for a device or film of `rate` frames a second.
    explicit Bed(std::uint32_t rate) : rate_(rate) { sound_.bed.clear(); }

    // Goes over to `sound`, in 0.3 s for tones and loudness and 10 ms for mute and pause; what is the same already is left alone. While
    // nothing can be heard, tones change at once. Tones match by position: new ones fade in and dropped ones fade out. Measuring new
    // tones takes about 0.1 ms for each.
    //
    // `gain`, 0 to 1, is no setting: with it a device can be tried without anybody hearing it.
    void set(const core::Sound& sound, bool paused, float gain = 1.0f);
    // Goes on at another rate, in the middle of whatever it was doing.
    void set_rate(std::uint32_t rate);
    // The end: fades out over the next 10 ms, whatever is set.
    void leave() { leaving_ = true; }
    // Silent from here, without a fade, because nobody is listening any more. It comes up again by itself.
    void cut() {
        leaving_ = false;
        level_ = 0.0f;
    }
    // Whether nothing is heard, and nothing will be until something else is set.
    bool silent() const { return layers_.empty() || (level_ == 0.0f && wanted() == 0.0f); }
    // Fills `out` with the next frames, left and right in turn, -1 to 1. Allocates nothing. The tones stand still while it is silent.
    void fill(std::span<float> out);

private:
    float wanted() const { return leaving_ || paused_ || sound_.mute ? 0.0f : gain_; }

    std::vector<Layer> layers_;
    Glide master_;
    std::uint32_t rate_;
    // What was asked for, to know a change from a repeat.
    core::Sound sound_;
    bool paused_ = false;
    bool leaving_ = false;
    float gain_ = 1.0f;
    // How much of it is let through, 0 to 1. It follows `wanted`, the whole way in 10 ms, so that nothing starts or stops with a click.
    float level_ = 0.0f;
};

}  // namespace entrain
