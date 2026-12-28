// How the threads hand things to each other.
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

namespace trance {

// Many may post, one takes. `take` never waits, not even for somebody who is posting just now, and makes no memory of its own.
template <class T>
class Mailbox {
public:
    Mailbox() : event_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}
    ~Mailbox() { CloseHandle(event_); }
    Mailbox(const Mailbox&) = delete;
    Mailbox& operator=(const Mailbox&) = delete;

    template <class M>
    void post(M&& m) {
        {
            const std::lock_guard lock(mutex_);
            in_.emplace_back(std::forward<M>(m));
            any_ = true;
        }
        wake();
    }
    // The next, if there is one. Whoever stops before there is none must not sleep.
    std::optional<T> take() {
        if (next_ == out_.size()) {
            out_.clear();
            next_ = 0;
            if (!any_) return {};
            const std::unique_lock lock(mutex_, std::try_to_lock);
            // The one who holds it wakes us when it is there.
            if (!lock) return {};
            std::swap(in_, out_);
            any_ = false;
        }
        return std::move(out_[next_++]);
    }

    // Whether everything that has been posted is taken.
    bool idle() const { return !any_ && next_ == out_.size(); }

    // Set when there is something to take, and by `wake`. Waiting for it resets it.
    HANDLE event() const { return event_; }
    void wake() { SetEvent(event_); }

    // Nobody will post any more.
    void close() {
        closed_ = true;
        wake();
    }
    bool closed() const { return closed_ && idle(); }

private:
    HANDLE event_;
    std::mutex mutex_;
    std::vector<T> in_, out_;
    std::size_t next_ = 0;
    std::atomic<bool> any_ = false, closed_ = false;
};

// Whether everything is hidden, seen and set from any thread. It falls at once, whatever the thread that answers requests is doing: the
// thread that draws looks at it in every frame. It rises only for somebody who knows of its last fall, so a request from before that
// cannot bring back what has been hidden since.
class Curtain {
public:
    // `wake`: set when it falls or rises.
    explicit Curtain(HANDLE wake) : wake_(wake) {}

    bool down() const { return state_ & 1; }
    // How often it has fallen.
    std::uint32_t falls() const { return state_ >> 1; }
    void fall() {
        std::uint32_t s = state_;
        while (!state_.compare_exchange_weak(s, (((s >> 1) + 1) << 1) | 1)) {
        }
        SetEvent(wake_);
    }
    bool rise(std::uint32_t falls) {
        std::uint32_t s = falls << 1 | 1;
        if (!state_.compare_exchange_strong(s, falls << 1)) return false;
        SetEvent(wake_);
        return true;
    }

    // The settings themselves say that nothing is to be seen.
    void set_dark(bool on) { dark_ = on; }
    bool unseen() const { return down() || dark_; }
    // Shift+F11. It hides here and now; bringing back takes longer, and is for the one who answers requests. Gives whether it hid.
    bool press() {
        if (unseen()) return false;
        fall();
        return true;
    }

private:
    HANDLE wake_;
    std::atomic<std::uint32_t> state_ = 0;
    std::atomic<bool> dark_ = false;
};

}  // namespace trance
