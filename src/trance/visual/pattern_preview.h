#pragma once
#include <cstdint>
#include <string>
namespace pattern {
// Runs a pattern through the production parser, clocks and render evaluation for `frames`
// frames and prints every effect and draw as one text line. Media selections are recorded
// as requests, not resolved, so equal seeds give equal traces. No window, GL or audio.
// Returns a process exit code.
int preview(const std::string& source, uint32_t frames, uint32_t seed);
}
