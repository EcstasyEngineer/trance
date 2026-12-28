// What becomes of the pictures that somebody asked for.
#include "show/disk.h"
#include "trance/talk.h"

namespace trance {

void deliver(Lines& lines, std::uint64_t no, const std::string& path, std::string png) {
    core::Reply reply = core::reply::Ok{};
    if (png.empty()) {
        reply = refusal("There is no picture now.");
    } else if (path.empty()) {
        reply = core::reply::Picture{{png.begin(), png.end()}};
    } else if (const show::Error e = show::windows().replace(path, png)) {
        reply = refusal("The picture could not be written to " + path + ": " + show::in_words(e) + ".");
    }
    lines.desk.post(desk::Drawn{no, std::move(reply)});
}

}  // namespace trance
