#include <trance/theme_rotation.h>
#include <iostream>
#include <string>

namespace
{
  int g_fail = 0;

  void check(bool ok, const std::string& message)
  {
    if (!ok) {
      std::cout << "FAIL: " << message << "\n";
      ++g_fail;
    }
  }
}

int main()
{
  ThemeRotationClock clock;
  clock.set_interval(20);
  check(clock.status() == "rotation=20s rotation_remaining_ms=20000 rotation_last=none",
        "fresh interval (" + clock.status() + ")");
  clock.advance_ms(19999);
  check(!clock.due() && clock.remaining_ms() == 1, "19999ms is not due");
  clock.advance_ms(1);
  check(clock.due() && clock.remaining_ms() == 0, "20000ms is due");
  clock.advance_ms(5000);
  check(clock.elapsed_ms == 20000, "time past the deadline does not accumulate");

  const auto same = clock.elapsed_ms;
  const auto same_last = clock.last;
  clock.set_interval(20);
  check(clock.elapsed_ms == same && clock.last == same_last,
        "an unchanged interval keeps elapsed time and the last result");

  clock.set_interval(10);
  check(clock.due() && clock.last == ThemeRotationClock::Last::None && clock.elapsed_ms == 10000,
        "a shorter interval keeps elapsed time up to the new deadline");
  clock.acknowledge();
  check(!clock.due() && clock.elapsed_ms == 0 && clock.last == ThemeRotationClock::Last::Advanced,
        "success discards overshoot and starts at zero");
  check(clock.take_log(true) == "rotation: interval=10s result=advanced\n",
        "every success is logged");
  check(clock.take_log(true) == "rotation: interval=10s result=advanced\n",
        "a second success log is not suppressed");

  clock.note(ThemeRotationClock::Last::WaitingOnCache);
  check(clock.take_log(false) == "rotation: interval=10s result=waiting-on-cache\n",
        "the first blocked result is logged");
  check(clock.take_log(false).empty(), "an identical blocked retry is not logged");
  clock.note(ThemeRotationClock::Last::EmptyPool);
  check(clock.take_log(false) == "rotation: interval=10s result=empty-pool\n",
        "a changed blocked result is logged once");
  check(clock.due() == false && clock.elapsed_ms == 0, "a note does not make a fresh interval due");

  clock.advance_ms(10000);
  clock.note(ThemeRotationClock::Last::WaitingOnCache);
  check(clock.due() && clock.remaining_ms() == 0, "a blocked result stays due");
  clock.set_interval(0);
  check(clock.status() == "rotation=off rotation_remaining_ms=0 rotation_last=off",
        "zero is off (" + clock.status() + ")");
  check(clock.take_log(true).empty(), "off produces no rotation line");
  clock.advance_ms(60000);
  check(!clock.due(), "off does not become due");

  clock.set_interval(5);
  check(clock.elapsed_ms == 0 && clock.last == ThemeRotationClock::Last::None && !clock.due(),
        "re-enabling from off starts a full interval");
  clock.advance_ms(1000);
  clock.set_interval(900);
  check(clock.interval_seconds == 600 && clock.elapsed_ms == 1000 && !clock.due(),
        "values above 600 clamp and keep elapsed time");

  if (g_fail) {
    std::cout << g_fail << " check(s) failed\n";
    return 1;
  }
  std::cout << "theme_rotation_test ok\n";
  return 0;
}
