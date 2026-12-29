// Plays one clip for a preview, on a thread of its own that gives way to the show.
#pragma once

#include <Windows.h>

#include <atomic>
#include <functional>
#include <optional>
#include <string>

#include "menu/menu.h"

namespace menu {

class Reel {
public:
    // `news` is called on the reel's thread whenever there may be something to `take`.
    Reel(Plays plays, std::function<void()> news);
    ~Reel();
    Reel(const Reel&) = delete;

    // Plays this file round and round in place of what played, or nothing if it is empty. Returns at once.
    void play(std::string path);
    // The latest picture of what plays now, if there is a new one. `why` says why there is none.
    std::optional<Still> take();

private:
    void live();
    Plays plays_;
    std::function<void()> news_;
    SRWLOCK lock_ = SRWLOCK_INIT;
    HANDLE told_ = nullptr, thread_ = nullptr;
    std::string path_;
    // Counts what is to be played, so that no late picture of another is shown.
    std::atomic<unsigned> turn_ = 0;
    std::optional<Still> shown_;
    std::atomic<bool> stop_ = false;
};

}  // namespace menu
