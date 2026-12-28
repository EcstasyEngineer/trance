// Content-tick pacing: the long-run rate is exact, a steady display gets a steady
// cadence despite wake-up jitter, and a stall is not replayed.
#include <trance/frame_pacer.h>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <random>

namespace
{
  int failures = 0;

  void check(bool ok, const char* what)
  {
    if (!ok) {
      std::cerr << "FAIL: " << what << '\n';
      ++failures;
    }
  }

  struct Run {
    std::map<uint32_t, int> ticks;    // ticks in a frame -> frames
    std::map<uint32_t, int> spacing;  // frames between ticks -> occurrences
    double rate = 0;
  };

  // Frames wake at the refresh plus up to `jitter_ms` of delay. The delay is per frame and
  // does not accumulate, as with a blocking swap.
  Run run(double refresh_hz, uint32_t fps, double jitter_ms, double phase_ticks)
  {
    std::mt19937 rng{1};
    FramePacer pacer;
    pacer.advance(phase_ticks / fps, fps);
    Run result;
    double last = 0;
    uint64_t total = 0;
    const int warm = 200;
    const int frames = 20000;
    uint32_t since = 0;
    for (int i = 1; i <= warm + frames; ++i) {
      const double now = i / refresh_hz + jitter_ms / 1000. * double(rng()) / double(rng.max());
      const uint32_t ticks = pacer.advance(now - last, fps);
      last = now;
      ++since;
      if (i > warm) {
        ++result.ticks[ticks];
        total += ticks;
        if (ticks) {
          ++result.spacing[since];
        }
      }
      if (ticks) {
        since = 0;
      }
    }
    result.rate = double(total) / (frames / refresh_hz);
    return result;
  }
}

int main()
{
  for (double phase = 0.; phase < 1.; phase += 0.125) {
    const auto same = run(60., 60, 4., phase);
    check(same.ticks.size() == 1 && same.ticks.count(1), "60 on 60 ticks once every frame");
    const auto twice = run(60., 120, 4., phase);
    check(twice.ticks.size() == 1 && twice.ticks.count(2), "120 on 60 ticks twice every frame");
    const auto half = run(120., 60, 2., phase);
    check(half.spacing.size() == 1 && half.spacing.count(2), "60 on 120 ticks every other frame");

    // A real panel: one extra tick per beat (1000 frames), and never an empty frame.
    const auto ntsc = run(59.94, 60, 2., phase);
    check(!ntsc.ticks.count(0), "60 on 59.94 never drops a tick");
    check(ntsc.ticks.count(2) && ntsc.ticks.at(2) <= 21, "60 on 59.94 doubles once per beat");
  }

  for (double refresh : {24., 50., 59.94, 60., 75., 90., 100., 119.88, 120., 144., 165., 240.}) {
    for (uint32_t fps : {1u, 24u, 60u, 90u, 120u, 240u}) {
      const auto r = run(refresh, fps, 1., 0.3);
      // Two ticks of slack: the window can start and end anywhere in a cadence.
      const double seconds = 20000 / refresh;
      check(std::abs(r.rate - fps) * seconds <= 2.01, "long-run rate is global_fps");
      check(r.ticks.rbegin()->first <= uint32_t(fps / refresh) + 2,
            "no bursts on a steady display");
    }
  }

  {
    // A missed refresh is made up on the frame that follows it.
    FramePacer pacer;
    for (int i = 0; i < 100; ++i) {
      pacer.advance(1. / 60, 60);
    }
    uint32_t total = pacer.advance(3. / 60, 60);
    for (int i = 0; i < 3; ++i) {
      total += pacer.advance(1. / 60, 60);
    }
    check(total >= 5 && total <= 7, "a short hitch is caught up");
  }
  {
    // Eight hours asleep, and a clock that went backwards.
    FramePacer pacer;
    for (int i = 0; i < 100; ++i) {
      pacer.advance(1. / 60, 60);
    }
    check(pacer.advance(8 * 3600., 60) <= 16, "a long stall is not replayed");
    check(pacer.advance(-3600., 60) <= 1, "negative time runs nothing");
    uint32_t total = 0;
    for (int i = 0; i < 60; ++i) {
      total += pacer.advance(1. / 60, 60);
    }
    check(total >= 59 && total <= 61, "pacing resumes after a stall");
  }
  if (!failures) {
    std::cout << "frame pacer: ok\n";
  }
  return failures ? 1 : 0;
}
