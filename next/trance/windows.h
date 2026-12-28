// The few things only Windows can do for this program.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace trance {

// `path` from the root of its drive.
std::string whole_path(std::string_view path);

// Says why the program ends, in a window of its own that stays until it is closed: whoever double-clicked has no other place to read it.
void complain(std::string_view why);

// Puts the calling thread above the ones that decode, and above other programs that keep every processor busy: Windows has a list for
// threads that owe somebody a picture or a sound at a fixed time. For the thread that draws, which works for a small part of each frame
// and otherwise waits.
class Hurry {
public:
    Hurry();
    ~Hurry();
    Hurry(const Hurry&) = delete;
    Hurry& operator=(const Hurry&) = delete;

private:
    HANDLE entry_ = nullptr;
};

// Waits more exactly than `Sleep` does.
class Nap {
public:
    Nap();
    ~Nap();
    Nap(const Nap&) = delete;
    Nap& operator=(const Nap&) = delete;
    void sleep(std::uint64_t ns);

private:
    HANDLE timer_;
};

// Waits until one of `events` is set or `ms` have gone by, and with `messages` also until Windows has something for this thread's
// windows. Leaves out those that are null.
void wait(std::initializer_list<void*> events, std::uint32_t ms, bool messages = false);

}  // namespace trance
