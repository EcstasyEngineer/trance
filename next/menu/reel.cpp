#include "menu/reel.h"

#include <algorithm>

namespace menu {

Reel::Reel(Plays plays, std::function<void()> news) : plays_(plays), news_(std::move(news)) {}

Reel::~Reel() {
    if (!thread_) return;
    stop_ = true;
    SetEvent(told_);
    WaitForSingleObject(thread_, INFINITE);
    CloseHandle(thread_);
    CloseHandle(told_);
}

void Reel::play(std::string path) {
    if (!thread_) {
        if (path.empty() || !plays_) return;
        told_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        thread_ = CreateThread(
            nullptr, 0,
            [](void* reel) -> DWORD {
                static_cast<Reel*>(reel)->live();
                return 0;
            },
            this, 0, nullptr);
        if (!thread_) {
            CloseHandle(told_);
            return;
        }
        SetThreadPriority(thread_, THREAD_PRIORITY_LOWEST);
    }
    AcquireSRWLockExclusive(&lock_);
    path_ = std::move(path);
    shown_.reset();
    ++turn_;
    ReleaseSRWLockExclusive(&lock_);
    SetEvent(told_);
}

std::optional<Still> Reel::take() {
    AcquireSRWLockExclusive(&lock_);
    std::optional<Still> latest = std::exchange(shown_, {});
    ReleaseSRWLockExclusive(&lock_);
    return latest;
}

void Reel::live() {
    std::unique_ptr<Moving> film;
    unsigned turn = 0;
    ULONGLONG due = 0;
    const auto show = [&](Still s) {
        AcquireSRWLockExclusive(&lock_);
        const bool good = turn == turn_;
        if (good) shown_ = std::move(s);
        ReleaseSRWLockExclusive(&lock_);
        if (good) news_();
    };
    while (!stop_) {
        const ULONGLONG now = GetTickCount64();
        if (turn == turn_ && (!film || now < due)) {
            WaitForSingleObject(told_, film ? static_cast<DWORD>(due - now) : INFINITE);
            continue;
        }
        if (turn != turn_) {
            // The file of the last one is let go first.
            film.reset();
            AcquireSRWLockExclusive(&lock_);
            turn = turn_;
            const std::string path = path_;
            ReleaseSRWLockExclusive(&lock_);
            if (path.empty()) continue;
            std::string why;
            film = plays_(path, why);
            if (!film) show({.why = why});
            due = GetTickCount64();
            continue;
        }
        Still s;
        float seconds = 0.1f;
        if (!film->next(s, seconds)) {
            show({.why = s.why});
            film.reset();
            continue;
        }
        show(std::move(s));
        // One that cannot be decoded in time plays slower instead of piling up.
        due = std::max(due + static_cast<ULONGLONG>(std::clamp(seconds, 0.02f, 10.0f) * 1000), GetTickCount64());
    }
}

}  // namespace menu
