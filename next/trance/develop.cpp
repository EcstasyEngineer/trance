// Makes the pictures that somebody asked for.
#include "show/disk.h"
#include "trance/talk.h"
#include "trance/windows.h"

namespace trance {

void develop(Lines& lines, Parts& parts) {
    std::vector<std::uint8_t> rgba;
    while (!lines.shots.closed()) {
        auto shot = lines.shots.take();
        if (!shot) {
            wait({lines.shots.event()}, INFINITE);
            continue;
        }
        std::vector<std::uint8_t> png;
        if (shot->snap) {
            const Size size = shot->snap->fetch(rgba);
            // It lies in the graphics card's memory, which is wanted back.
            lines.stage.post(stage::Took{std::move(shot->snap), shot->small});
            png = parts.png(size, rgba);
        }
        core::Reply reply = core::reply::Ok{};
        if (png.empty()) {
            reply = refusal("There is no picture now.");
        } else if (shot->path.empty()) {
            reply = core::reply::Picture{std::move(png)};
        } else if (const show::Error e = show::windows().replace(shot->path, {reinterpret_cast<const char*>(png.data()), png.size()})) {
            reply = refusal("The picture could not be written to " + shot->path + ": " + show::in_words(e) + ".");
        }
        lines.desk.post(desk::Drawn{shot->no, std::move(reply)});
        // One of a whole screen is not worth keeping room for.
        if (rgba.capacity() > 8 << 20) std::vector<std::uint8_t>().swap(rgba);
    }
}

}  // namespace trance
