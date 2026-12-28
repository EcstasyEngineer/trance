// Lists folders on a few threads while a show is opened, before anybody asks for them: on a slow drive most of the time goes by waiting.
#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "show/disk.h"

namespace show {

struct Listing {
    std::string place;
    std::vector<Found> found;
    Error error = 0;
    // Nobody has begun, somebody has, it is there.
    enum State { Free, Begun, Done };
    std::atomic<State> state = Free;

    // Lists it and sorts it by name, unless somebody has. Waits until it is there.
    void need(Disk& disk);
};

class Ahead {
public:
    Ahead(Disk& disk, int threads);
    ~Ahead();
    std::shared_ptr<Listing> begin(std::string place);

private:
    void work();

    Disk& disk_;
    std::mutex mutex_;
    std::condition_variable news_;
    std::vector<std::shared_ptr<Listing>> all_;
    std::size_t next_ = 0;
    bool over_ = false;
    std::vector<std::thread> threads_;
};

}  // namespace show
