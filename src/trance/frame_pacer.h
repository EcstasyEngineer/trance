#ifndef TRANCE_SRC_TRANCE_FRAME_PACER_H
#define TRANCE_SRC_TRANCE_FRAME_PACER_H
#include <algorithm>
#include <cmath>
#include <cstdint>

// Turns the wall-clock time between main-loop iterations into content ticks.
//
// The long-run rate is always the program's global_fps. What this adds to a plain
// accumulator is an even cadence: when the display shows a whole number of ticks per
// frame, or a whole number of frames per tick, an accumulator sitting near a tick
// boundary turns ordinary wake-up jitter into frames with no tick followed by frames
// with two. Those read as stutter on a machine that never missed a refresh. Here the
// regular cadence is kept until the accumulated error exceeds a quarter of a step.
class FramePacer
{
public:
  // The most playback time one iteration may be credited. A window drag, a debugger or a
  // suspended machine stops the loop for seconds to hours, and replaying every missed tick
  // in one iteration stalls it again. Ordinary hitches are far below this.
  static constexpr double max_step_seconds = 0.25;

  static double clamp_step(double seconds)
  {
    return std::max(0., std::min(double{max_step_seconds}, seconds));
  }

  // One iteration of active playback: returns the ticks to run now. Not called for paused
  // time, which therefore neither accrues ticks nor disturbs the cadence.
  uint32_t advance(double seconds, uint32_t ticks_per_second)
  {
    seconds = clamp_step(seconds);
    const double rate = double(ticks_per_second);
    observe(seconds);
    _due += seconds * rate;
    ++_iterations_since_tick;

    uint32_t ticks = _due >= 1. ? uint32_t(_due) : 0;
    const double per_frame = _typical_seconds * rate;
    // A frame that took much longer than usual is a missed refresh; catch up at once.
    if (per_frame > 0. && seconds < 1.5 * _typical_seconds) {
      const double burst = std::max(1., std::round(per_frame));
      const double every = std::max(1., std::round(1. / per_frame));
      if (std::abs(per_frame * every / burst - 1.) < cadence_tolerance) {
        const double planned = _iterations_since_tick >= every ? burst : 0.;
        const double left = _due - planned;
        const double margin = phase_margin * burst;
        if (left >= -margin && left < 1. + margin) {
          ticks = uint32_t(planned);
        }
      }
    }
    _due -= ticks;
    if (ticks) {
      _iterations_since_tick = 0;
    }
    return ticks;
  }

private:
  static constexpr double cadence_tolerance = 0.03;
  static constexpr double phase_margin = 0.25;

  // A slow average of the iteration time, so one late frame does not change the cadence.
  void observe(double seconds)
  {
    static constexpr uint32_t warm_up = 20;
    if (_observed < warm_up) {
      ++_observed;
    } else {
      seconds = std::max(0.5 * _typical_seconds, std::min(1.5 * _typical_seconds, seconds));
    }
    _typical_seconds += (seconds - _typical_seconds) / double(_observed);
  }

  double _due = 0.;
  double _typical_seconds = 0.;
  uint32_t _observed = 0;
  uint32_t _iterations_since_tick = 0;
};

#endif
