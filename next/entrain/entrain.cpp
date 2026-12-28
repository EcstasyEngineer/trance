#include "entrain/entrain.h"

#include <algorithm>
#include <cmath>

#include "entrain/kernel.h"

namespace entrain {

namespace {

// Frames a second while the loudness of a set of tones is measured, whatever rate it plays at.
constexpr std::uint32_t MEASURED_AT = 44100;
// Most frames between fresh starts from an exact phase. A multiple of 4.
constexpr std::size_t SEGMENT = 512;
constexpr double TAU = 6.283185307179586;
constexpr double PEAK_CEILING = 0.8;

// How many frames a change of tones takes: 0.3 s. Long enough to bend rather than splice, short enough that a slider still feels
// immediate.
std::uint64_t glide_frames(std::uint32_t rate) { return std::max<std::uint64_t>(std::uint64_t{rate} * 3 / 10, 1); }

double db_to_gain(double db) { return std::pow(10.0, db / 20.0); }

// A layer already at its configured target, at phase 0.
Layer layer_of(const core::Tone& t) {
    const double center = t.hz;
    const double half = static_cast<double>(t.binaural) / 2.0;
    return {.left_hz = Glide::at(center - half),
            .right_hz = Glide::at(center + half),
            .pulse_hz = Glide::at(t.pulse),
            .depth = Glide::at(t.pulse > 0.0f ? 1.0 : 0.0),
            .gain = Glide::at(db_to_gain(t.db))};
}

// Glides a sounding layer to `t`, keeping its phases.
void morph(Layer& l, const Layer& t, std::uint64_t frames) {
    l.dying = false;
    l.left_hz.to(t.left_hz.target, frames);
    l.right_hz.to(t.right_hz.target, frames);
    if (t.depth.target > 0.0) {
        // With no gate audible the rate can jump. A gate going off keeps its rate and only loses depth.
        if (l.depth.current <= 0.0) {
            l.pulse_hz = t.pulse_hz;
        } else {
            l.pulse_hz.to(t.pulse_hz.target, frames);
        }
    }
    l.depth.to(t.depth.target, frames);
    l.gain.to(t.gain.target, frames);
}

// The phase `k` frames on, in turns. The frequency steps before each frame is sounded, so frame `k` has advanced by `hz.step`
// 1 + 2 + .. + `k` times.
double phase_at(double phase, const Glide& hz, double k, double frame) { return phase + frame * (k * hz.current + hz.step * (k * (k + 1.0) * 0.5)); }

// Cosine and sine of a phase given in turns.
void circle(double turns, double& c, double& s) {
    s = std::sin(TAU * turns);
    c = std::cos(TAU * turns);
}

Spin spin(double phase, const Glide& hz, double frame) {
    Spin o;
    for (int i = 0; i < 4; ++i) circle(phase_at(phase, hz, i, frame), o.c[i], o.s[i]);
    const double base = 4.0 * frame * hz.current;
    const double bend = frame * hz.step;
    o.bends = bend != 0.0;
    if (!o.bends) {
        circle(base, o.turn_c[0], o.turn_s[0]);
        for (int i = 1; i < 4; ++i) {
            o.turn_c[i] = o.turn_c[0];
            o.turn_s[i] = o.turn_s[0];
        }
        o.bend_c = 1.0;
        o.bend_s = 0.0;
        return o;
    }
    for (int i = 0; i < 4; ++i) circle(base + (10.0 + 4.0 * i) * bend, o.turn_c[i], o.turn_s[i]);
    circle(16.0 * bend, o.bend_c, o.bend_s);
    return o;
}

double wrap(double turns) { return turns - std::floor(turns); }

// Adds `n` frames of this layer and advances it. No glide may end inside them.
void add(Layer& l, double* left, double* right, std::size_t n, double frame) {
    Tone t;
    t.left = spin(l.left_phase, l.left_hz, frame);
    t.right = spin(l.right_phase, l.right_hz, frame);
    t.pulses = l.depth.current > 0.0 || l.depth.left > 0;
    t.pulse = t.pulses ? spin(l.pulse_phase, l.pulse_hz, frame) : Spin{};
    t.gain = {l.gain.current + l.gain.step, l.gain.step};
    t.half = {0.5 * (l.depth.current + l.depth.step), 0.5 * l.depth.step};
    kernel().add(t, left, right, n);
    const double k = static_cast<double>(n);
    l.left_phase = wrap(phase_at(l.left_phase, l.left_hz, k, frame));
    l.right_phase = wrap(phase_at(l.right_phase, l.right_hz, k, frame));
    // Rolls even with the gate shut, so a gate opening again resumes from a live phase.
    if (l.pulse_hz.current > 0.0) l.pulse_phase = wrap(phase_at(l.pulse_phase, l.pulse_hz, k, frame));
    for (Glide* g : {&l.left_hz, &l.right_hz, &l.pulse_hz, &l.depth, &l.gain}) g->skip(n);
}

// Sums the layers, before master gain, over the longest run up to `want` in which every glide is a straight line. Gives its length and
// advances the layers past it.
std::size_t sum(std::vector<Layer>& layers, double* left, double* right, std::uint64_t want, std::uint32_t rate) {
    std::uint64_t n = std::min<std::uint64_t>(want, SEGMENT);
    for (const Layer& l : layers) {
        for (const Glide* g : {&l.left_hz, &l.right_hz, &l.pulse_hz, &l.depth, &l.gain}) n = g->limit(n);
    }
    // The kernels work in fours, so they may write up to three frames past `n`.
    std::fill_n(left, (n + 3) & ~std::uint64_t{3}, 0.0);
    std::fill_n(right, (n + 3) & ~std::uint64_t{3}, 0.0);
    for (Layer& l : layers) add(l, left, right, n, 1.0 / rate);
    return n;
}

// The gain that puts the tones' RMS together at `master_db`, capped so its peak stays under the ceiling. Measured over two seconds, to
// cover the slow beats and pulses.
double calibrate(const std::vector<Layer>& targets, double master_db) {
    if (targets.empty()) return 0.0;
    std::vector<Layer> layers = targets;
    alignas(32) double left[SEGMENT], right[SEGMENT];
    double square[4] = {}, peak[4] = {};
    constexpr std::uint64_t frames = 2 * MEASURED_AT;
    for (std::uint64_t at = 0; at < frames;) {
        // Both this and `SEGMENT` are multiples of 4, so nothing past the end is measured.
        const std::size_t n = sum(layers, left, right, frames - at, MEASURED_AT);
        kernel().measure(left, right, n, square, peak);
        at += n;
    }
    const double rms = std::sqrt((square[0] + square[1] + square[2] + square[3]) / (2.0 * frames));
    const double top = std::max({peak[0], peak[1], peak[2], peak[3]});
    const double by_rms = rms > 0.000000001 ? db_to_gain(master_db) / rms : 0.0;
    const double by_peak = top > 0.000000001 ? PEAK_CEILING / top : by_rms;
    return std::min(by_peak, by_rms);
}

double clip(double x) { return x > 1.0 ? 1.0 : x < -1.0 ? -1.0 : x; }

}  // namespace

void Glide::to(double t, std::uint64_t frames) {
    const double s = (t - current) / static_cast<double>(frames);
    *this = s == 0.0 ? at(t) : Glide{current, t, s, frames};
}

// Ends when it would have, counted in frames of another length.
void Glide::retime(std::uint32_t from, std::uint32_t rate) {
    if (left > 0) to(target, std::max<std::uint64_t>(left * rate / from, 1));
}

// `n` must not pass the end of the glide.
void Glide::skip(std::uint64_t n) {
    if (left == 0) return;
    left -= n;
    if (left == 0) {
        *this = at(target);
    } else {
        current += step * static_cast<double>(n);
    }
}

void Bed::set(const core::Sound& sound, bool paused, float gain) {
    paused_ = paused;
    gain_ = gain;
    const bool same = sound_.bed == sound.bed && sound_.bed_db == sound.bed_db;
    sound_ = sound;
    if (same) return;
    std::vector<Layer> targets;
    for (const core::Tone& t : sound.bed) targets.push_back(layer_of(t));
    const double master = calibrate(targets, sound.bed_db);
    if (level_ == 0.0f) {
        layers_ = std::move(targets);
        master_ = Glide::at(master);
        return;
    }
    const std::uint64_t frames = glide_frames(rate_);
    for (std::size_t i = 0; i < targets.size(); ++i) {
        if (i < layers_.size()) {
            morph(layers_[i], targets[i], frames);
        } else {
            layers_.push_back(targets[i]);
            layers_[i].gain = {};
            layers_[i].gain.to(targets[i].gain.target, frames);
        }
    }
    for (std::size_t i = targets.size(); i < layers_.size(); ++i) {
        layers_[i].dying = true;
        layers_[i].gain.to(0.0, frames);
    }
    master_.to(master, frames);
}

void Bed::set_rate(std::uint32_t rate) {
    for (Layer& l : layers_) {
        for (Glide* g : {&l.left_hz, &l.right_hz, &l.pulse_hz, &l.depth, &l.gain}) g->retime(rate_, rate);
    }
    master_.retime(rate_, rate);
    rate_ = rate;
}

void Bed::fill(std::span<float> out) {
    const float want = wanted();
    if (silent()) {
        std::fill(out.begin(), out.end(), 0.0f);
        level_ = want;
        return;
    }
    alignas(32) double left[SEGMENT], right[SEGMENT];
    const float slew = 1.0f / static_cast<float>(std::max(rate_ / 100, 1u));
    const std::size_t frames = out.size() / 2;
    for (std::size_t at = 0; at < frames;) {
        // An empty bed holds its master where it is, so the next layers start from it.
        const std::size_t n = sum(layers_, left, right, master_.limit(frames - at), rate_);
        kernel().scale({master_.current, master_.step}, left, right, n);
        master_.skip(n);
        float* to = out.data() + 2 * at;
        std::size_t i = 0;
        for (; i < n && level_ != want; ++i) {
            level_ = want > level_ ? std::min(want, level_ + slew) : std::max(want, level_ - slew);
            to[2 * i] = static_cast<float>(clip(left[i])) * level_;
            to[2 * i + 1] = static_cast<float>(clip(right[i])) * level_;
        }
        i += kernel().finish(left + i, right + i, level_, to + 2 * i, n - i);
        for (; i < n; ++i) {
            to[2 * i] = static_cast<float>(clip(left[i])) * level_;
            to[2 * i + 1] = static_cast<float>(clip(right[i])) * level_;
        }
        at += n;
    }
    // Drops layers whose fade-out has finished. They sit only at the tail.
    while (!layers_.empty() && layers_.back().dying && layers_.back().gain.current == 0.0) layers_.pop_back();
}

}  // namespace entrain
