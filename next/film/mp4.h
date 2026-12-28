// Writes an MP4 film: H.264 pictures and AAC sound, through the encoders that Windows and the graphics driver bring. blood/mp4 is the
// reference.
//
//     film::Bad bad;
//     auto m = film::Movie::open("show.mp4", {.width = 1920, .height = 1080, .rate = {60, 1}}, bad);
//     m->picture(planes, bad);                   // each in turn
//     m->sound(samples, bad);                    // left and right in turn, about as far along as the pictures
//     m->finish(bad);                            // without it nothing is left of the film
//
// Until `finish` the film is `show.mp4.part`; a film already at `show.mp4` stays until the new one is whole. A whole film that could not get
// its name, and so is still `show.mp4.part`, becomes `show.mp4.1.part` when the next one begins.
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>

#include "core/clock.h"

namespace film {

inline constexpr std::uint32_t SAMPLE_RATE = 48'000;

struct Options {
    // An even number each: H.264 cannot store another.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    core::FilmRate rate;
    // How true every picture stays, 1 to 100, however fast they change; the file takes what space that needs.
    std::uint32_t quality = 80;
    // Use the graphics chip's encoder where there is one.
    bool hardware = true;
    // Take the place of a film that is there already. Otherwise it is left alone, also one that appears meanwhile.
    bool replace = true;
};

// What went wrong. `code` is Windows' error number.
struct Bad {
    enum class Kind : std::uint8_t {
        None,
        // A size, rate or amount of data that makes no sense.
        Input,
        // The sound is over a second behind the pictures, and both have to go into the file side by side.
        SoundBehind,
        // The file cannot be made or replaced.
        CannotWrite,
        DiskFull,
        // No encoder here takes H.264 at this size and rate.
        NoEncoder,
        // Windows or the graphics driver gave up along the way.
        Failed,
    };
    Kind kind = Kind::None;
    std::uint32_t code = 0;
    std::string text() const;
    bool operator==(const Bad&) const = default;
};

// When picture `n` begins, in units of 100 ns: always worked out from the start, so nothing adds up.
std::uint64_t picture_time(core::FilmRate rate, std::uint64_t n);

class Movie {
public:
    // Null, and why.
    static std::unique_ptr<Movie> open(const std::string& path, const Options& o, Bad& bad);
    // Stops, and removes what was written, unless it was finished.
    ~Movie();
    Movie(const Movie&) = delete;
    Movie& operator=(const Movie&) = delete;

    // The next picture, or false. NV12, BT.709 in limited range: `height` rows of a byte of luma for every pixel, then half as many with a
    // pair of chroma for every four. Rows are `stride` bytes apart.
    bool picture(std::span<const std::uint8_t> nv12, std::size_t stride, Bad& bad);
    // The next stretch of sound, of any length: left and right in turn, -1 to 1. It may run ahead of the pictures, but not fall more than a
    // second behind; give silence where there is none.
    bool sound(std::span<const float> samples, Bad& bad);
    // Completes the file and gives it its name. If that name has become taken meanwhile, the whole film stays as `.part`.
    bool finish(Bad& bad);

private:
    struct Parts;
    explicit Movie(std::unique_ptr<Parts> parts);
    std::unique_ptr<Parts> p_;
};

}  // namespace film
