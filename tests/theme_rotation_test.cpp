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
  using Mode = ThemeRotationClock::Mode;
  ThemeRotationClock clock;
  clock.configure(Mode::Timed, 20, 25);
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
  clock.configure(Mode::Timed, 20, 25);
  check(clock.elapsed_ms == same && clock.last == same_last,
        "an unchanged interval keeps elapsed time and the last result");

  clock.configure(Mode::Timed, 10, 25);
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
  clock.configure(Mode::Off, 10, 25);
  check(clock.status() == "rotation=off rotation_remaining_ms=0 rotation_last=off",
        "off (" + clock.status() + ")");
  check(clock.take_log(true).empty(), "off produces no rotation line");
  clock.advance_ms(60000);
  clock.section_changed(0);
  check(!clock.due(), "neither time nor a section change is due while off");

  clock.configure(Mode::Timed, 5, 25);
  check(clock.elapsed_ms == 0 && clock.last == ThemeRotationClock::Last::None && !clock.due(),
        "timed again from off starts a full interval");
  clock.advance_ms(1000);
  clock.section_changed(0);
  check(!clock.due(), "a section change does nothing while timed");
  clock.configure(Mode::Timed, 900, 25);
  check(clock.interval_seconds == 600 && clock.elapsed_ms == 1000 && !clock.due(),
        "values above 600 clamp and keep elapsed time");
  clock.configure(Mode::Timed, 0, 25);
  check(clock.interval_seconds == 1 && clock.status().find("rotation=1s") == 0,
        "0 seconds is not off (" + clock.status() + ")");

  clock.configure(Mode::Chance, 20, 30);
  check(clock.status() == "rotation=30% rotation_remaining_ms=0 rotation_last=none",
        "chance (" + clock.status() + ")");
  clock.advance_ms(10000000);
  check(!clock.due(), "time does nothing in chance mode");
  clock.section_changed(30);
  check(!clock.due(), "a roll at the percent misses");
  clock.section_changed(29);
  check(clock.due(), "a roll under the percent hits");
  clock.section_changed(99);
  check(clock.due(), "a later miss does not cancel a hit still waiting on the cache");
  clock.configure(Mode::Chance, 40, 30);
  check(clock.due(), "editing the unused seconds does not drop the hit");
  clock.acknowledge();
  check(!clock.due(), "one hit is one advance");
  check(clock.take_log(true) == "rotation: chance=30% result=advanced\n", "chance log line");
  clock.configure(Mode::Chance, 20, 0);
  for (uint32_t roll = 0; roll < 100; ++roll) {
    clock.section_changed(roll);
  }
  check(!clock.due(), "0% never hits");
  clock.configure(Mode::Chance, 20, 250);
  clock.section_changed(99);
  check(clock.chance_percent == 100 && clock.due(), "100% always hits, and above it clamps");
  clock.configure(Mode::Timed, 20, 100);
  check(!clock.due() && clock.remaining_ms() == 20000,
        "a pending hit does not carry into timed mode");

  if (g_fail) {
    std::cout << g_fail << " check(s) failed\n";
    return 1;
  }
  std::cout << "theme_rotation_test ok\n";
  return 0;
}
