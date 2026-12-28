// Proves the device path without a sound: plays with a gain so low that every sample comes out as 0, while the calling thread is busy for
// 50 ms at a time, as a slow frame would be. Then mutes, and sees the device closed. Exits 1 if the device ever ran dry, 2 if there was
// no device.
#include <algorithm>
#include <cstdio>
#include <thread>

#include "core/clock.h"
#include "sound/sound.h"

int main() {
    int status = 0;
    // Twice, so closing and opening the device again is covered too.
    for (int round = 0; round < 2; ++round) {
        sound::Sound s;
        std::uint64_t longest = 0;
        for (std::size_t i = 0; i < 24; ++i) {
            for (const auto start = core::now_ns(); core::now_ns() - start < 50'000'000;) {}
            core::Sound want;
            // Another drone every time.
            want.bed = core::tones_of(core::DRONES[i % 8]);
            const auto asked = core::now_ns();
            // The smallest number above 0: the drone's peaks, below 0.16, times this are 0.
            s.set(want, false, 1.0e-45f);
            longest = std::max(longest, core::now_ns() - asked);
        }
        const sound::Stats on = s.stats();
        core::Sound quiet;
        quiet.mute = true;
        s.set(quiet, false);
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        const sound::Stats off = s.stats();
        std::printf("rate %u, muted %u, underruns %llu, error %d, longest set %llu us\n", on.rate, off.rate, static_cast<unsigned long long>(off.underruns), off.error,
                    static_cast<unsigned long long>(longest / 1000));
        if (off.underruns > 0) status = 1;
        else if (on.rate == 0) status = 2;
    }
    return status;
}
