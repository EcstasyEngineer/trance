// WebM films: a file's VP8 or VP9 track as sheets of planes (`core::Layout::Planes`), with the time each is shown.
//
//     Fault why;
//     auto film = webm::Film::open(size, 1920, memory, fetch, why);
//     while (film->next(sheet, frame, fetch, why)) ..        // `why` is None at the end of the film
//     film->reset();                                         // and round again
//
// The film is read some seconds at a time. Transparency is played when the file has it. Colours follow what the video says of itself:
// BT.601, BT.709, BT.2020 and SMPTE 240M, in the limited range of television or the full one. Damage costs the frames it touches and
// those built on them; what comes after the next key frame plays.
#pragma once

#include <memory>

#include "core/scene.h"
#include "media/media.h"
#include "webm/demux.h"

namespace webm {

// Shown for this long when the file does not say.
inline constexpr float DEFAULT_DELAY = 0.05f;

struct Frame {
    // Only its size; whoever shows it gives it an id.
    core::Picture picture;
    core::Layout layout = core::Layout::Planes;
    core::Colours colours;
    // Seconds to show it for, as the file has it.
    float delay = DEFAULT_DELAY;
};

class Film {
public:
    // `max_side` is the longest side worth having. A larger picture comes at a half, a quarter or an eighth of its size: the smallest
    // of them that is still at least three quarters of that. `memory` is the most that its decoders may take.
    static std::unique_ptr<Film> open(std::uint64_t size, std::uint32_t max_side, std::size_t memory, const Fetch& fetch, Fault& why);
    virtual ~Film() = default;

    // Decodes the next frame. The buffer is taken anew only when the size changes. False at the end, and if nothing in the whole film
    // could be shown, `why` says why.
    virtual bool next(media::Buffer& sheet, Frame& frame, const Fetch& fetch, Fault& why) = 0;
    // Back to the first frame.
    virtual void reset() = 0;
    // Another limit on the size, from the next frame on.
    virtual void limit(std::uint32_t max_side) = 0;
    // The size the file declares, as it is stored and not as it will come out, or zeros.
    virtual std::uint32_t width() const = 0;
    virtual std::uint32_t height() const = 0;
    // The film is at least this many seconds long. 0 for a short one.
    virtual float at_least() const = 0;
    // The first thing wrong since the start or the last `reset`, though the rest played.
    virtual Fault fault() const = 0;
};

// What makes colours of a stream's planes, from the shares of red and blue in brightness as the standards give them.
core::Colours colours(double kr, double kb, bool full);
// The video's word first, then the file's. Where neither speaks, VP8 is BT.601 by its definition, and VP9 is what other players take it
// for: BT.709 in high definition and BT.601 below.
core::Colours colours_for(bool vp9, Said file, Said video, std::uint32_t width, std::uint32_t height);
// The colours a VP9 key frame declares, if it is one and does.
std::optional<Said> spoken(Bytes packet);
// The largest picture a packet makes a decoder take memory for, as width times height: what its frames say, before any is decoded. 0
// where they leave it as it was.
std::uint64_t largest(Codec codec, Bytes packet);

}  // namespace webm
