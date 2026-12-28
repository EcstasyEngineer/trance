// The few things a show needs from the disk. A listing gives size and time with each name, so one pass finds everything and what
// changed. Tests put a disk in memory in its place.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace show {

enum class What : std::uint8_t {
    File,
    Folder,
    // A link to a folder. Following it could loop, and changes behind it are not reported.
    Link,
};

struct Found {
    std::string name;
    What what = What::File;
    std::uint64_t size = 0, time = 0;
};

// Windows' number for what went wrong, or 0. `TOO_LONG` is ours.
using Error = std::uint32_t;
inline constexpr Error TOO_LONG = 0xffff'ffff;
bool not_there(Error e);
// `it is not there`, `Windows does not allow it` and so on.
std::string in_words(Error e);

// Something under a watched folder, from it, with forward slashes. `edited`: it was there before and still is.
struct Touched {
    std::string path;
    bool edited = false;
};

// Hears of changes under a folder. It only says where to look: `Folder` lists the place again and believes the listing, so what comes
// late, twice or out of order does no harm.
class Watch {
public:
    enum class Heard : std::uint8_t {
        Quiet,
        // Every change is in the list.
        Named,
        // More happened than Windows remembers.
        TooMuch,
        // The folder or its drive has gone, or this file system does not report changes.
        Lost,
    };
    virtual ~Watch() = default;
    // What has happened since the last call, without waiting.
    virtual Heard hear(std::vector<Touched>& into) = 0;
    // Whether the folder that is watched is no longer the one at its old path: a watch goes with a folder that is moved.
    virtual bool moved_away() const = 0;
    // Set when there is something to hear.
    virtual void* event() const = 0;
};

class Disk {
public:
    virtual ~Disk() = default;
    // What is directly inside, in no particular order, without hidden files.
    virtual Error list(const std::string& folder, std::vector<Found>& into) = 0;
    virtual bool there(const std::string& path) = 0;
    // False while another program still has it open for writing.
    virtual bool finished(const std::string& path) = 0;
    // The whole file, if it has at most `most` bytes.
    virtual Error read(const std::string& path, std::size_t most, std::string& into) = 0;
    // Puts `bytes` in its place in one step: whatever happens, it holds the old contents or the new, never part of them.
    virtual Error replace(const std::string& path, std::string_view bytes) = 0;
    // Nothing where changes are not reported.
    virtual std::unique_ptr<Watch> watch(const std::string& folder) = 0;
};

// The one of this computer.
Disk& windows();

// For Windows' functions, long paths included; and back, false when it is no Unicode.
std::wstring wide_path(std::string_view path);
bool narrow(std::wstring_view text, std::string& into);

}  // namespace show
