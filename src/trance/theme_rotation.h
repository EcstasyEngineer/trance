#ifndef TRANCE_SRC_TRANCE_THEME_ROTATION_H
#define TRANCE_SRC_TRANCE_THEME_ROTATION_H
#include <cstdint>
#include <string>

// Seconds of active playback between theme-queue advances. No SFML, no theme
// data: the bank and the playback loop own when time is allowed to pass.
struct ThemeRotationClock {
  enum class Last { None, Advanced, WaitingOnCache, EmptyPool, Off };

  uint32_t interval_seconds = 0;
  uint64_t elapsed_ms = 0;
  Last last = Last::None;
  Last logged = Last::None;

  void set_interval(uint32_t seconds);
  void advance_ms(uint64_t ms);
  bool due() const;
  void acknowledge();
  void note(Last blocked);
  uint64_t remaining_ms() const;
  std::string status() const;
  // Empty when this result was already logged. Success always returns a line.
  std::string take_log(bool always);
};

#endif
