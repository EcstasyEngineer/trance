#ifndef TRANCE_SRC_TRANCE_THEME_ROTATION_H
#define TRANCE_SRC_TRANCE_THEME_ROTATION_H
#include <cstdint>
#include <string>

// When the theme queue advances on its own. No SFML, no theme data: the bank and
// the playback loop own when time is allowed to pass, and the director reports
// section changes.
//   Timed:  every interval_seconds of active playback.
//   Chance: chance_percent on each pattern section change.
//   Off:    never. A manual advance request is separate and works in every mode.
struct ThemeRotationClock {
  enum class Mode { Timed, Chance, Off };
  enum class Last { None, Advanced, WaitingOnCache, EmptyPool, Off };

  Mode mode = Mode::Off;
  uint32_t interval_seconds = 0;
  uint32_t chance_percent = 0;
  uint64_t elapsed_ms = 0;
  // A chance roll that hit and has not been turned into a swap yet.
  bool hit = false;
  Last last = Last::None;
  Last logged = Last::None;

  // Leaves the state alone when nothing the current mode reads has changed.
  void configure(Mode new_mode, uint32_t seconds, uint32_t percent);
  void advance_ms(uint64_t ms);
  // roll is uniform in [0, 100). Ignored outside Chance.
  void section_changed(uint32_t roll);
  bool due() const;
  void acknowledge();
  void note(Last blocked);
  uint64_t remaining_ms() const;
  std::string status() const;
  // Empty when this result was already logged. Success always returns a line.
  std::string take_log(bool always);
};

#endif
