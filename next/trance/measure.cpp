// `measure FOLDER WIDTH HEIGHT SECONDS [MB of memory to pretend]` plays a show as trance.exe does, but draws it into a picture of that size,
// silently and in a window that never shows, and says what it cost. Programs on this computer can steer it as they would the real one.
// blood/measure says the same in the same words.
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "core/clock.h"
#include "trance/player.h"
#include "trance/real.h"
#include "trance/windows.h"
#include "wire/wire.h"

namespace {

using u64 = std::uint64_t;
using u32 = std::uint32_t;

void gaps(const std::vector<trance::Tick>& ticks) {
    if (ticks.size() < 200) return;
    std::vector<u32> all;
    for (std::size_t i = 120; i + 1 < ticks.size(); ++i) all.push_back(static_cast<u32>(ticks[i + 1].at - ticks[i].at));
    std::vector<u32> sorted = all;
    std::sort(sorted.begin(), sorted.end());
    const std::size_t n = sorted.size();
    const u32 usual = std::max(sorted[n / 2], 1u);
    u64 many = 0, lost = 0;
    for (const u32 g : all) {
        if (g <= usual * 3 / 2) continue;
        ++many;
        lost += (g + usual / 2) / usual - 1;
    }
    std::fprintf(stderr, "gaps: %llu in 1000 s, middle %u us, 1 in 100 over %u, most %u; %llu long ones, %llu refreshes lost\n",
                 n * 1'000'000'000 / std::max<u64>(ticks.back().at - ticks[120].at, 1), usual, sorted[n * 99 / 100], sorted[n - 1], many, lost);
    int said = 0;
    for (std::size_t i = 120; i + 1 < ticks.size() && said < 25; ++i) {
        const trance::Tick &b = ticks[i], &z = ticks[i + 1];
        const u32 g = static_cast<u32>(z.at - b.at);
        if (g <= usual * 3 / 2 && !b.late) continue;
        ++said;
        std::fprintf(stderr, "  at %llu ms gap %u us: heard %u, work %u, present %u, then slept %u; late %u\n", b.at / 1000, g, b.heard, b.work, b.present, z.slept, b.late);
    }
}

}  // namespace

int wmain(int count, wchar_t** args) {
    const u64 began = core::now_ns();
    if (count < 5) return std::fputs("measure FOLDER WIDTH HEIGHT SECONDS [MB]\n", stderr), 1;
    const auto number = [&](int i) { return i < count ? static_cast<u32>(_wtoi(args[i])) : 0; };
    trance::Real::Last last;
    // Smaller than the last bit of a sample: the drone is made and played as always, and nobody hears it.
    const auto parts = trance::real_parts({.ram = u64{number(5)} << 20, .canvas = {number(2), number(3)}, .gain = 1.0e-30f, .last = &last});
    trance::Figures f{.keep = true};
    const std::string why = trance::play({.path = trance::whole_path(wire::narrow(args[1])), .alone = true, .began = began, .seconds = number(4), .unseen = number(2) != 0}, *parts, f);
    if (!why.empty()) return std::fprintf(stderr, "%s\n", why.c_str()), 1;
    PROCESS_MEMORY_COUNTERS m{.cb = sizeof m};
    K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m);
    FILETIME made, ended, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &made, &ended, &kernel, &user);
    const auto hundreds = [](FILETIME t) { return u64{t.dwHighDateTime} << 32 | t.dwLowDateTime; };
    const u64 took = std::max<u64>((core::now_ns() - began) / 1'000'000, 1);
    std::fprintf(stderr, "window after %llu ms, first picture after %llu; %llu frames in %llu ms, %llu late, %llu drawn without a picture, %llu frames of films late; the display does %u a second\n",
                 f.window / 1'000'000, f.picture / 1'000'000, f.frames, took, f.late, last.missing, last.films, f.hz);
    gaps(f.ticks);
    std::vector<u32> work;
    for (const trance::Tick& t : f.ticks) {
        work.push_back(t.heard + t.work);
        if (t.heard + t.work > 4000) std::fprintf(stderr, "  long work at %llu ms, frame %zu: heard %u, work %u\n", t.at / 1000, work.size(), t.heard, t.work);
    }
    std::sort(work.begin(), work.end());
    if (const std::size_t n = work.size()) std::fprintf(stderr, "work in a frame: %u us middle, %u for 99 in 100, %u for 999 in 1000, %u most\n", work[n / 2], work[n * 99 / 100], work[n * 999 / 1000], work[n - 1]);
    std::fprintf(stderr, "memory: %llu MB in use at most, %llu set aside; pictures on the card %llu MB at the end; processor %llu%% of one core\n", static_cast<u64>(m.PeakWorkingSetSize) >> 20,
                 static_cast<u64>(m.PeakPagefileUsage) >> 20, last.textures >> 20, (hundreds(kernel) + hundreds(user)) / 100 / took);
    return 0;
}
