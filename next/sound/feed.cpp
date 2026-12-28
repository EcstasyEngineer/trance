#include "sound/feed.h"

#include <windows.h>

#include <algorithm>

namespace sound {

namespace {

constexpr std::uint64_t SECOND = 1'000'000'000;

struct Playing {
    Line& line;
    Output& out;
    entrain::Bed& bed;
    std::uint32_t room;
    std::vector<float>& block;

    // Makes and hands over `free` frames, at most a block at a time.
    Lost top_up(std::uint32_t free) {
        while (free > 0) {
            const auto n = std::min(free, static_cast<std::uint32_t>(block.size() / 2));
            const std::span<float> part(block.data(), std::size_t{n} * 2);
            bed.fill(part);
            if (const Lost lost = out.put(part)) return lost;
            free -= n;
        }
        return {};
    }

    // Until it is over, nothing is heard for a second, or another device is the default; or this one is lost.
    Lost run() {
        if (const Lost lost = top_up(room)) return lost;
        if (const Lost lost = out.start()) return lost;
        std::uint64_t looked = out.now();
        std::uint64_t heard = looked;
        for (;;) {
            // The device signals every period; a second of silence means it is gone without saying so.
            if (!out.wait()) return {-2};
            if (!line.listen(bed, false)) break;
            std::uint32_t queued = 0;
            if (const Lost lost = out.queued(queued)) return lost;
            if (queued == 0) line.underruns.fetch_add(1, std::memory_order_relaxed);
            if (const Lost lost = top_up(room - std::min(queued, room))) return lost;
            const std::uint64_t now = out.now();
            if (!bed.silent()) heard = now;
            if (now - heard >= SECOND) return {};
            if (now - looked >= SECOND) {
                looked = now;
                if (out.moved()) break;
            }
        }
        // Fade out before letting go, rather than cutting the device off in mid-wave: silence at the end of its buffer, then as long as
        // that takes to play.
        bed.leave();
        bool fading = true;
        for (int i = 0; i < 12 && out.wait(); ++i) {
            std::uint32_t queued = 0;
            if (const Lost lost = out.queued(queued)) return lost;
            if (fading && queued < room) {
                if (const Lost lost = top_up(room - queued)) return lost;
                fading = !bed.silent();
            } else if (queued == 0) {
                break;
            }
        }
        return {};
    }
};

}  // namespace

Line::Line() : wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)), end_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

Line::~Line() {
    delete newest_.load();
    if (wake_) CloseHandle(wake_);
    if (end_) CloseHandle(end_);
}

void Line::set(Want want) {
    delete newest_.exchange(new Want(std::move(want)), std::memory_order_acq_rel);
    SetEvent(wake_);
}

void Line::close() {
    over_.store(true, std::memory_order_release);
    SetEvent(end_);
    SetEvent(wake_);
}

bool Line::listen(entrain::Bed& bed, bool wait) {
    for (;;) {
        if (const std::unique_ptr<const Want> want{newest_.exchange(nullptr, std::memory_order_acq_rel)}) {
            bed.set(want->sound, want->paused, want->gain);
            break;
        }
        if (!wait || over_.load(std::memory_order_acquire)) break;
        WaitForSingleObject(wake_, INFINITE);
    }
    return !over_.load(std::memory_order_acquire);
}

bool Line::rest(std::uint32_t ms) { return WaitForSingleObject(end_, ms) != WAIT_OBJECT_0; }

void keep_playing(Line& line, Output& out) {
    entrain::Bed bed(48000);
    std::vector<float> block;
    while (line.listen(bed, bed.silent())) {
        if (bed.silent()) continue;
        std::uint32_t rate = 0, frames = 0;
        Lost lost = out.open(rate, frames);
        if (!lost) {
            bed.set_rate(rate);
            block.resize(std::size_t{std::max(rate / 100, 1u)} * 2);
            line.rate.store(rate, std::memory_order_relaxed);
            lost = Playing{line, out, bed, frames, block}.run();
            out.close();
        }
        line.rate.store(0, std::memory_order_relaxed);
        // The next device did not hear what went before.
        bed.cut();
        if (lost) {
            line.error.store(lost.code, std::memory_order_relaxed);
            out.rest(200);
        }
    }
}

}  // namespace sound
