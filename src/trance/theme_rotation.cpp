#include <trance/theme_rotation.h>
#include <common/session.h>
#include <sstream>

namespace
{
  const char* last_name(ThemeRotationClock::Last last)
  {
    switch (last) {
    case ThemeRotationClock::Last::Advanced:
      return "advanced";
    case ThemeRotationClock::Last::WaitingOnCache:
      return "waiting-on-cache";
    case ThemeRotationClock::Last::EmptyPool:
      return "empty-pool";
    case ThemeRotationClock::Last::Off:
      return "off";
    case ThemeRotationClock::Last::None:
      return "none";
    }
    return "none";
  }
}

void ThemeRotationClock::set_interval(uint32_t seconds)
{
  if (seconds > kMaxThemeRotationSeconds) {
    seconds = kMaxThemeRotationSeconds;
  }
  if (seconds == interval_seconds) {
    return;
  }
  const bool was_off = interval_seconds == 0;
  interval_seconds = seconds;
  logged = Last::None;
  if (seconds == 0) {
    elapsed_ms = 0;
    last = Last::Off;
    return;
  }
  if (was_off) {
    elapsed_ms = 0;
    last = Last::None;
    return;
  }
  const uint64_t deadline = uint64_t(seconds) * 1000ull;
  if (elapsed_ms > deadline) {
    elapsed_ms = deadline;
  }
  last = Last::None;
}

void ThemeRotationClock::advance_ms(uint64_t ms)
{
  if (interval_seconds == 0 || ms == 0 || due()) {
    return;
  }
  const uint64_t deadline = uint64_t(interval_seconds) * 1000ull;
  if (ms >= deadline - elapsed_ms) {
    elapsed_ms = deadline;
  } else {
    elapsed_ms += ms;
  }
}

bool ThemeRotationClock::due() const
{
  return interval_seconds > 0 && elapsed_ms >= uint64_t(interval_seconds) * 1000ull;
}

void ThemeRotationClock::acknowledge()
{
  elapsed_ms = 0;
  last = Last::Advanced;
}

void ThemeRotationClock::note(Last blocked)
{
  last = blocked;
}

uint64_t ThemeRotationClock::remaining_ms() const
{
  if (interval_seconds == 0 || due()) {
    return 0;
  }
  return uint64_t(interval_seconds) * 1000ull - elapsed_ms;
}

std::string ThemeRotationClock::status() const
{
  std::ostringstream out;
  if (interval_seconds == 0) {
    out << "rotation=off rotation_remaining_ms=0 rotation_last=off";
    return out.str();
  }
  out << "rotation=" << interval_seconds << "s rotation_remaining_ms=" << remaining_ms()
      << " rotation_last=" << last_name(last);
  return out.str();
}

std::string ThemeRotationClock::take_log(bool always)
{
  if (interval_seconds == 0) {
    return {};
  }
  if (!always && last == logged) {
    return {};
  }
  if (last != Last::Advanced && last != Last::WaitingOnCache && last != Last::EmptyPool) {
    return {};
  }
  logged = last;
  return "rotation: interval=" + std::to_string(interval_seconds) + "s result=" + last_name(last) +
         "\n";
}
