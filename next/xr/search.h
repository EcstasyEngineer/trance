// Finds a headset without the frame thread ever waiting for the answer, and says goodbye to a runtime the same way.
//
// What the OpenXR loader does for a plain program is done here, so that no openxr_loader.dll is needed: the active runtime is found, its
// manifest read, the maker's library loaded and versions agreed on. API layers, which are other programs' hooks, are left out.
//
// Loading a runtime, talking to its service and closing it can each take from a fraction of a second to for ever, so all of it happens on a
// thread of its own, one thing at a time, which nobody ever joins: joining a hung one would hang the exit too.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "xr/openxr.h"

namespace xr {

// What the last look for a headset found. `code` is OpenXR's result, or Windows' error when the library would not load.
struct Look {
    enum Answer {
        NotYet,
        // No headset software is the active one on this computer.
        NoRuntime,
        // SteamVR is, and it is not running. Merely asking it would start it, and bring it back five seconds after someone closes it.
        Asleep,
        BadManifest,
        NoLibrary,
        NotNegotiated,
        NoOpenGl,
        NoInstance,
        NoHeadset,
        Found,
        // It never came back. Final for the run.
        Hung
    } answer = NotYet;
    std::int32_t code = 0;
    std::string text() const;
    bool operator==(const Look&) const = default;
};

// An open runtime, and the library that it is in.
struct Instance {
    Handle handle = 0;
    GetProc get_proc = nullptr;
    HMODULE library = nullptr;
};
// Closes both. Can take seconds.
void close(const Instance& i);

// What a look brings back. With `NoHeadset` an instance may still be open, for the next look: opening and closing one every five seconds costs
// seconds of waiting each time with some, and asking an open one costs nothing.
struct Finding {
    Look look;
    Instance instance;
    std::uint64_t system = 0;
    // The path of the manifest it came from, so that a change of runtime is noticed.
    std::string source;
};

struct Manifest {
    // Ready for LoadLibrary, in UTF-8.
    std::string library;
    std::string negotiate;
    bool steamvr = false;
    bool operator==(const Manifest&) const = default;
};
// `path` is the manifest's own, from the root of its drive.
std::optional<Manifest> parse_manifest(std::string_view text, std::string_view path);
// The path of the active one: XR_RUNTIME_JSON, unless the program has more rights than usual, and then the registry. Empty: there is none.
std::string active_manifest();
// Loads the library. False, and why in `look`, if it is no runtime.
bool open_runtime(const Manifest& m, Look& look, Instance& out);
GetProc agree(Negotiate negotiate, std::int32_t& code);
// Asks for a headset, through the instance that `kept` has open or a new one from `runtime`.
Finding ask(const Instance& runtime, Finding kept);
Finding look_around(Finding kept);
bool is_running(std::wstring_view program);

inline constexpr std::uint64_t SECOND = 1'000'000'000, LOOK_EVERY = 5 * SECOND, HUNG_AFTER = 30 * SECOND;

// Times are nanoseconds from some fixed moment.
class Search {
public:
    // What does the looking; the tests have another.
    using Way = Finding (*)(Finding kept);
    explicit Search(Way way = look_around) : way_(way) {}
    // A goodbye under way gets two seconds. What is only kept for looking goes with the process: closing can take longer than an exit should.
    ~Search();
    Search(const Search&) = delete;
    Search& operator=(const Search&) = delete;

    // Never waits. Call it once a frame while there is no headset. One that was found is given once.
    std::optional<Finding> poll(std::uint64_t now);
    // Closes a runtime. The next look waits for that, and five seconds more, since whatever ended the session usually still goes on.
    void retire(const Instance& i, std::uint64_t now);

    const Look& last() const { return last_; }
    // For the tests: waits for the thread at work.
    void wait() const;
    bool busy() const { return slot_ != nullptr; }

private:
    // Shared by the thread and this, whichever goes last.
    struct Slot {
        bool closes = false;
        Finding found;
        // Whoever sets it second knows that the other is done.
        std::atomic<bool> either = false;
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ~Slot() { CloseHandle(done); }
    };
    void start(std::uint64_t now, bool closes, Finding with);
    void abandon();

    Way way_;
    Look last_;
    Finding kept_;
    std::shared_ptr<Slot> slot_;
    std::uint64_t next_ = 0, started_ = 0;
    bool hung_ = false;
};

}  // namespace xr
