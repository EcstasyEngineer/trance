// The part of Matroska that playing a WebM needs: the track table, clusters, blocks, lacing, and the second picture that carries
// transparency. It accepts and refuses the same files as libwebm. It never holds more of a file than one cluster, some seconds of film.
// blood/webm/demux.blood is the reference.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace webm {

// Puts exactly `len` bytes from `at` of the file into `to`, or says it cannot.
using Fetch = std::function<bool(std::uint64_t at, std::size_t len, std::uint8_t* to)>;
using Bytes = std::span<const std::uint8_t>;

enum class Codec : std::uint8_t { Vp8, Vp9 };

enum class Fault : std::uint8_t {
    None, Unread, NotWebm, Damaged, NoVideo, Av1, H264, H265, OtherCodec,
    // Of the pictures in it.
    Frame, Profile, TooBig, Empty,
};
// In words, to follow the name of the file.
const char* text(Fault fault);

// What the file says of its colours, as the numbers of ITU-T H.273; 0 is unsaid.
struct Said {
    std::uint64_t matrix = 0;
    bool full = false;
    bool operator==(const Said&) const = default;
};

struct Packet {
    std::size_t at = 0, len = 0;
    std::int64_t time_ns = 0;
    // The transparency that goes with it, or nothing.
    std::size_t alpha_at = 0, alpha_len = 0;
};

class Movie {
public:
    // Reads the headers and finds every cluster of a file `size` bytes long.
    static std::optional<Movie> open(std::uint64_t size, const Fetch& fetch, Fault& why);

    Codec codec = Codec::Vp8;
    // As the track declares it, or 0. The pictures themselves may differ, and may change size on the way.
    std::uint64_t width = 0, height = 0;
    // 0 when the file does not say.
    std::uint64_t default_duration_ns = 0;
    double frame_rate = 0;
    Said colour;
    // Packets come with a second picture whose brightness is how solid this one is.
    bool alpha = false;

    // Nanoseconds from the first picture to the start of the last cluster: the film is longer than that by some seconds at most.
    std::int64_t least_ns() const;

    // The undelivered frames of one block. `size_at` walks the lace sizes while `at` walks the data behind them.
    enum class Lacing : std::uint8_t { None, Xiph, Fixed, Ebml };
    struct Block {
        std::uint64_t track = 0;
        std::int64_t time = 0;
        Lacing lacing = Lacing::None;
        std::size_t left = 0, size_at = 0, size = 0;
        bool first = true;
        std::size_t at = 0, stop = 0, alpha_at = 0, alpha_len = 0;
    };
    // A place in the film; at first its start.
    struct Cursor {
        std::size_t cluster = 0;
        bool opened = false;
        std::size_t at = 0;
        std::int64_t timecode = 0;
        Block block;
    };

    // The next packet of the video track, or nothing at the end of the file or where it is damaged, which `why` tells apart. `chunk`
    // holds the cluster being played, and is the same from call to call; the packet's bytes are in it.
    std::optional<Packet> next(std::vector<std::uint8_t>& chunk, Cursor& c, const Fetch& fetch, Fault& why) const;
    // When the next packet that shows a picture is due, from what is at hand; at the end of a cluster, when the next one begins.
    std::optional<std::int64_t> due(Bytes chunk, Cursor ahead, bool (*shows)(Bytes)) const;

    struct Cluster {
        std::uint64_t at = 0, size = 0;
        // Not so in the file: it ends at the next cluster or cue table.
        bool sized = false;
        // When its first block shows, in ticks.
        std::int64_t time = 0;
    };

private:
    std::int64_t in_ns(std::int64_t ticks) const;
    std::optional<Packet> step(Bytes chunk, Cursor& c, Fault& why) const;

    std::uint64_t track_ = 0;
    std::int64_t tick_ns_ = 1'000'000;
    std::vector<Cluster> clusters_;
};

}  // namespace webm
