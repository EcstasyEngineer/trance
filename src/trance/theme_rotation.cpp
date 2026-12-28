#include <trance/theme_rotation.h>
#include <common/session.h>
#include <algorithm>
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

void ThemeRotationClock::configure(Mode new_mode, uint32_t seconds, uint32_t percent)
{
  seconds = std::max(kMinThemeRotationSeconds, std::min(kMaxThemeRotationSeconds, seconds));
  percent = std::min(kMaxThemeRotationChance, percent);
  const bool same_mode = new_mode == mode;
  const bool same = same_mode &&
      (mode == Mode::Off || (mode == Mode::Timed && seconds == interval_seconds) ||
       (mode == Mode::Chance && percent == chance_percent));
  mode = new_mode;
  interval_seconds = seconds;
  chance_percent = percent;
  if (same) {
    return;
  }
  logged = Last::None;
  last = mode == Mode::Off ? Last::Off : Last::None;
  if (!same_mode) {
    elapsed_ms = 0;
    hit = false;
  }
  if (mode == Mode::Timed) {
    elapsed_ms = std::min<uint64_t>(elapsed_ms, uint64_t(seconds) * 1000ull);
  }
}

void ThemeRotationClock::advance_ms(uint64_t ms)
{
  if (mode != Mode::Timed || ms == 0 || due()) {
    return;
  }
  const uint64_t deadline = uint64_t(interval_seconds) * 1000ull;
  if (ms >= deadline - elapsed_ms) {
    elapsed_ms = deadline;
  } else {
    elapsed_ms += ms;
  }
}

void ThemeRotationClock::section_changed(uint32_t roll)
{
  if (mode == Mode::Chance && roll < chance_percent) {
    hit = true;
  }
}

bool ThemeRotationClock::due() const
{
  switch (mode) {
  case Mode::Timed:
    return elapsed_ms >= uint64_t(interval_seconds) * 1000ull;
  case Mode::Chance:
    return hit;
  case Mode::Off:
    break;
  }
  return false;
}

void ThemeRotationClock::acknowledge()
{
  elapsed_ms = 0;
  hit = false;
  last = Last::Advanced;
}

void ThemeRotationClock::note(Last blocked)
{
  last = blocked;
}

uint64_t ThemeRotationClock::remaining_ms() const
{
  if (mode != Mode::Timed || due()) {
    return 0;
  }
  return uint64_t(interval_seconds) * 1000ull - elapsed_ms;
}

std::string ThemeRotationClock::status() const
{
  std::ostringstream out;
  if (mode == Mode::Off) {
    out << "rotation=off rotation_remaining_ms=0 rotation_last=off";
    return out.str();
  }
  if (mode == Mode::Chance) {
    out << "rotation=" << chance_percent << "%";
  } else {
    out << "rotation=" << interval_seconds << "s";
  }
  out << " rotation_remaining_ms=" << remaining_ms() << " rotation_last=" << last_name(last);
  return out.str();
}

std::string ThemeRotationClock::take_log(bool always)
{
  if (mode == Mode::Off) {
    return {};
  }
  if (!always && last == logged) {
    return {};
  }
  if (last != Last::Advanced && last != Last::WaitingOnCache && last != Last::EmptyPool) {
    return {};
  }
  logged = last;
  const std::string setting = mode == Mode::Chance
      ? "chance=" + std::to_string(chance_percent) + "%"
      : "interval=" + std::to_string(interval_seconds) + "s";
  return "rotation: " + setting + " result=" + last_name(last) + "\n";
}
