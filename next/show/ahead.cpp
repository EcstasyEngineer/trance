#include "show/ahead.h"

#include <algorithm>

namespace show {

void Listing::need(Disk& disk) {
    State was = Free;
    if (!state.compare_exchange_strong(was, Begun)) {
        while ((was = state.load()) != Done) state.wait(was);
        return;
    }
    error = disk.list(place, found);
    // Windows' own order is nearly this one, and mostly it is.
    const auto by_name = [](const Found& a, const Found& b) { return a.name < b.name; };
    if (!std::is_sorted(found.begin(), found.end(), by_name)) std::sort(found.begin(), found.end(), by_name);
    state = Done;
    state.notify_all();
}

Ahead::Ahead(Disk& disk, int threads) : disk_(disk) {
    for (int i = 0; i < threads; ++i) threads_.emplace_back([this] { work(); });
}

Ahead::~Ahead() {
    {
        const std::lock_guard lock(mutex_);
        over_ = true;
    }
    news_.notify_all();
    for (std::thread& t : threads_) t.join();
}

std::shared_ptr<Listing> Ahead::begin(std::string place) {
    auto one = std::make_shared<Listing>();
    one->place = std::move(place);
    {
        const std::lock_guard lock(mutex_);
        all_.push_back(one);
    }
    news_.notify_one();
    return one;
}

void Ahead::work() {
    std::unique_lock lock(mutex_);
    for (;;) {
        news_.wait(lock, [this] { return over_ || next_ < all_.size(); });
        if (over_) return;
        const std::shared_ptr<Listing> one = std::move(all_[next_++]);
        lock.unlock();
        // What has been begun is somebody else's.
        if (one->state == Listing::Free) one->need(disk_);
        lock.lock();
    }
}

}  // namespace show
