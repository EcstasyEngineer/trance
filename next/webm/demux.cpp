#include "webm/demux.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <string_view>

namespace webm {

using std::int64_t, std::nullopt, std::optional, std::size_t, std::uint64_t, std::uint8_t;

const char* text(Fault fault) {
    switch (fault) {
        case Fault::Unread: return "cannot be read";
        case Fault::NotWebm: return "is not a WebM file";
        case Fault::Damaged: return "is damaged";
        case Fault::NoVideo: return "has no video in it";
        case Fault::Av1: return "is AV1 video, and trance plays VP8 and VP9";
        case Fault::H264: return "is H.264 video, and trance plays VP8 and VP9";
        case Fault::H265: return "is H.265 video, and trance plays VP8 and VP9";
        case Fault::OtherCodec: return "is video of a kind trance does not know; it plays VP8 and VP9";
        case Fault::Frame: return "cannot be played: a frame in it is damaged";
        case Fault::Profile: return "cannot be played: only 8-bit 4:2:0 VP9 video is supported";
        case Fault::TooBig: return "cannot be played: its frames are too large";
        case Fault::Empty: return "has no frames in it";
        default: return "";
    }
}

namespace {

// No recorder makes a cluster nearly this long; a damaged size can ask for anything.
constexpr uint64_t LONGEST_CLUSTER = 1 << 27;
// How much is read to look at the headers in it.
constexpr uint64_t GLANCE = 65536;
// Later than any film; keeps the sums of a damaged file in range.
constexpr int64_t LATEST = int64_t{1} << 61;

enum Id : uint64_t {
    EBML = 0x1A45DFA3, SEGMENT = 0x18538067, INFO = 0x1549A966, TICK = 0x2AD7B1, TRACKS = 0x1654AE6B, TRACK = 0xAE, NUMBER = 0xD7,
    TYPE = 0x83, CODEC = 0x86, DEFAULT_DURATION = 0x23E383, VIDEO = 0xE0, AUDIO = 0xE1, WIDTH = 0xB0, HEIGHT = 0xBA,
    FRAME_RATE = 0x2383E3, CUES = 0x1C53BB6B, CLUSTER = 0x1F43B675, TIMECODE = 0xE7, SIMPLE_BLOCK = 0xA3, GROUP = 0xA0, BLOCK = 0xA1,
    ADDITIONS = 0x75A1, MORE = 0xA6, ADD_ID = 0xEE, ADDITIONAL = 0xA5, ALPHA_MODE = 0x53C0, COLOUR = 0x55B0, MATRIX = 0x55B1,
    RANGE = 0x55B9,
};

// `at` is where what it holds begins.
struct Element {
    uint64_t id = 0, at = 0, size = 0;
    bool unknown = false;
    uint64_t end() const { return at + size; }
};
struct Varint { uint64_t value, len; };

// `keep` leaves the length marker in the value, as element ids are written.
optional<Varint> varint(Bytes d, uint64_t at, uint64_t stop, bool keep) {
    if (at >= stop || d[at] == 0) return nullopt;
    const uint64_t len = static_cast<uint64_t>(std::countl_zero(d[at])) + 1;
    if (len > stop - at) return nullopt;
    uint64_t value = d[at] & (keep ? 0xff : 0xff >> len);
    for (uint64_t i = 1; i < len; ++i) value = value << 8 | d[at + i];
    return Varint{value, len};
}

// The header at `at`. `stop` bounds the header only: callers differ in how they treat a payload that overruns.
optional<Element> element(Bytes d, uint64_t at, uint64_t stop) {
    const auto id = varint(d, at, stop, true);
    if (!id || id->len > 4) return nullopt;
    const auto size = varint(d, at + id->len, stop, false);
    if (!size) return nullopt;
    return Element{id->value, at + id->len + size->len, size->value, size->value == (uint64_t{1} << (7 * size->len)) - 1};
}

// The child at `at`, wholly inside its parent.
optional<Element> child(Bytes d, uint64_t at, uint64_t stop) {
    const auto e = element(d, at, stop);
    return e && e->size <= stop - e->at ? e : nullopt;
}

// Calls `use` with each child of `parent`, until it answers false. False if one of them is malformed or refused.
template <class Use>
bool each(Bytes d, const Element& parent, Use use) {
    for (uint64_t at = parent.at; at < parent.end();) {
        const auto e = child(d, at, parent.end());
        if (!e || !use(*e)) return false;
        at = e->end();
    }
    return true;
}

bool number(Bytes d, const Element& e, uint64_t& out) {
    if (e.size == 0 || e.size > 8) return false;
    uint64_t v = 0;
    for (const uint8_t b : d.subspan(e.at, e.size)) v = v << 8 | b;
    if (v > INT64_MAX) return false;
    out = v;
    return true;
}
bool positive(Bytes d, const Element& e, uint64_t& out) { return number(d, e, out) && out > 0; }
bool is(Bytes d, const Element& e, uint64_t what) {
    uint64_t v = 0;
    return number(d, e, v) && v == what;
}

struct Track {
    uint64_t number = 0, kind = 0;
    Fault codec_fault = Fault::OtherCodec;
    Codec codec = Codec::Vp8;
    uint64_t default_duration_ns = 0, width = 0, height = 0;
    double frame_rate = 0;
    Said colour;
    bool alpha = false;
};

bool read_video(Bytes d, const Element& video, Track& t) {
    return each(d, video, [&](const Element& e) {
        switch (e.id) {
            case WIDTH: return positive(d, e, t.width);
            case HEIGHT: return positive(d, e, t.height);
            case FRAME_RATE: {
                if (e.size != 4 && e.size != 8) return false;
                uint64_t bits = 0;
                for (const uint8_t b : d.subspan(e.at, e.size)) bits = bits << 8 | b;
                t.frame_rate = e.size == 4 ? std::bit_cast<float>(static_cast<std::uint32_t>(bits)) : std::bit_cast<double>(bits);
                return t.frame_rate > 0;
            }
            case ALPHA_MODE: t.alpha = is(d, e, 1); return true;
            case COLOUR:
                // Colours are only a hint, so what cannot be read of them is left unsaid.
                t.colour = {};
                each(d, e, [&](const Element& c) {
                    if (c.id == MATRIX && !number(d, c, t.colour.matrix)) t.colour.matrix = 0;
                    if (c.id == RANGE) t.colour.full = is(d, c, 2);
                    return true;
                });
                return true;
            default: return true;
        }
    });
}

void read_codec(Bytes id, Track& t) {
    std::string_view name(reinterpret_cast<const char*>(id.data()), id.size());
    // The id is a C string, so nothing after a NUL counts.
    name = name.substr(0, name.find('\0'));
    t.codec_fault = Fault::None;
    if (name.starts_with("V_VP8")) t.codec = Codec::Vp8;
    else if (name.starts_with("V_VP9")) t.codec = Codec::Vp9;
    else if (name.starts_with("V_AV1")) t.codec_fault = Fault::Av1;
    else if (name.starts_with("V_MPEG4/ISO/AVC")) t.codec_fault = Fault::H264;
    else if (name.starts_with("V_MPEGH/ISO/HEVC")) t.codec_fault = Fault::H265;
    else t.codec_fault = Fault::OtherCodec;
}

bool read_track(Bytes d, const Element& entry, Track& t) {
    optional<Element> video;
    bool audio = false;
    const bool good = each(d, entry, [&](const Element& e) {
        switch (e.id) {
            case NUMBER: return positive(d, e, t.number) && t.number <= 127;
            case TYPE: return positive(d, e, t.kind) && t.kind <= 254;
            case CODEC: read_codec(d.subspan(e.at, e.size), t); return true;
            case DEFAULT_DURATION: return number(d, e, t.default_duration_ns);
            case VIDEO: video = e; return true;
            case AUDIO: audio = true; return true;
            default: return true;
        }
    });
    if (!good || t.number == 0 || t.kind == 0 || audio != (t.kind == 2) || video.has_value() != (t.kind == 1)) return false;
    return !video || read_video(d, *video, t);
}

// The first VP8 or VP9 video track, or else the first video track of any kind, or none. False: the table is malformed.
bool read_tracks(Bytes d, const Element& tracks, optional<Track>& found) {
    uint64_t seen[2] = {};
    return each(d, tracks, [&](const Element& e) {
        if (e.id != TRACK || e.size == 0) return true;
        Track t;
        if (!read_track(d, e, t)) return false;
        const uint64_t bit = uint64_t{1} << t.number % 64;
        if (seen[t.number / 64] & bit) return false;
        seen[t.number / 64] |= bit;
        if (t.kind == 1 && (!found || (found->codec_fault != Fault::None && t.codec_fault == Fault::None))) found = t;
        return true;
    });
}

// Finds the segment. The EBML header may sit behind up to 1 KiB of junk, and what it says is ignored.
optional<Element> find_segment(Bytes d) {
    const size_t glance = std::min<size_t>(d.size(), 1024);
    uint64_t at = static_cast<uint64_t>(std::find(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(glance), uint8_t{0x1A}) - d.begin());
    if (const auto e = element(d, at, d.size()); e && e->id == EBML) at = e->size <= d.size() - e->at ? e->end() : e->at;
    while (at < d.size()) {
        const auto e = element(d, at, d.size());
        if (!e || e->id == SEGMENT) return e;
        if (e->unknown || e->size > d.size() - e->at) return nullopt;
        at = e->end();
    }
    return nullopt;
}

// Some bytes of the file, from `base` on.
struct Window {
    const Fetch& fetch;
    std::vector<uint8_t> bytes;
    uint64_t base = 0;

    // Makes sure `len` bytes from `at` are here, or as many as there are before `stop`.
    bool hold(uint64_t at, uint64_t len, uint64_t stop) {
        const uint64_t want = std::min(len, stop - at);
        if (at >= base && at + want <= base + bytes.size()) return true;
        base = at;
        bytes.resize(std::min(std::max(want, GLANCE), stop - at));
        if (fetch(at, bytes.size(), bytes.data())) return true;
        bytes.clear();
        return false;
    }
    // The header at `at` of the file.
    optional<Element> header(uint64_t at, uint64_t stop) {
        if (!hold(at, 12, stop)) return nullopt;
        auto e = element(bytes, at - base, std::min<uint64_t>(stop - base, bytes.size()));
        if (e) e->at += base;
        return e;
    }
    // `e` as it is in `bytes`.
    Element here(Element e) const {
        e.at -= base;
        return e;
    }
};

// A block's time against its cluster's, from the first bytes of the block or of the group around it. 0 if it is hidden behind something
// else, which costs one frame's length.
int64_t first_offset(Bytes d, bool grouped) {
    uint64_t at = 0;
    if (grouped) {
        const auto e = element(d, 0, d.size());
        if (!e || e->id != BLOCK) return 0;
        at = e->at;
    }
    const auto track = varint(d, at, d.size(), false);
    if (!track || at + track->len + 2 > d.size()) return 0;
    at += track->len;
    return static_cast<std::int16_t>(d[at] << 8 | d[at + 1]);
}

enum class Surveyed : uint8_t { Good, Empty, Malformed };

// Finds the time of a cluster's first block and, if it had no size, where it ends.
Surveyed survey(Window& w, Movie::Cluster& c) {
    const uint64_t stop = c.at + c.size;
    uint64_t at = c.at, time = 0;
    bool found = false;
    while (at < stop) {
        const auto e = w.header(at, stop);
        if (!e) return Surveyed::Malformed;
        if (!c.sized && (e->id == CLUSTER || e->id == CUES)) break;
        if (e->size > 0) {
            const bool over = e->size > stop - e->at;
            if (e->unknown || (c.sized && over)) return Surveyed::Malformed;
            if (over) break;
            if (e->id == TIMECODE) {
                if (e->size > 8 || !w.hold(e->at, e->size, stop) || !number(w.bytes, w.here(*e), time)) return Surveyed::Malformed;
                time = std::min<uint64_t>(time, LATEST);
            }
            const bool block = e->id == SIMPLE_BLOCK || e->id == GROUP;
            if (block && !found) {
                if (!w.hold(e->at, 64, stop)) return Surveyed::Malformed;
                found = true;
                c.time = static_cast<int64_t>(time) + first_offset(Bytes(w.bytes).subspan(e->at - w.base), e->id == GROUP);
            }
            // The rest only matters for finding the end.
            if (block && c.sized) break;
        }
        at = e->end();
    }
    if (!c.sized) c.size = at - c.at;
    return found ? Surveyed::Good : Surveyed::Empty;
}

struct Layout {
    uint64_t tick = 1'000'000;
    bool has_info = false, has_tracks = false;
    optional<Track> track;
    std::vector<Movie::Cluster> clusters;
};

bool read_segment(uint64_t size, const Element& segment, Window& w, Layout& out) {
    // A size that overruns the file is a truncated download: play what is there.
    const bool bounded = !segment.unknown && segment.size <= size - segment.at;
    const uint64_t stop = bounded ? segment.end() : size;
    bool in_header = true;
    // Damage after some film: what came before it plays.
    const auto enough = [&] { return !out.clusters.empty(); };
    for (uint64_t at = segment.at; at < stop;) {
        const auto e = w.header(at, stop);
        if (!e) return enough();
        if (e->id == CLUSTER) in_header = false;
        if (e->size == 0) {
            at = e->at;
            continue;
        }
        if (e->unknown) {
            if (e->id != CLUSTER) return enough();
            Movie::Cluster c{e->at, stop - e->at, false};
            const Surveyed s = survey(w, c);
            if (s == Surveyed::Malformed) return enough();
            // Without blocks its end is found the slow way, header by header.
            if (s == Surveyed::Empty) {
                at = e->at;
                continue;
            }
            if (c.size > LONGEST_CLUSTER) return false;
            out.clusters.push_back(c);
            at = c.at + c.size;
            continue;
        }
        // A cluster cut off by the end of the file is dropped whole.
        if (e->size > stop - e->at) return !(bounded || in_header);
        at = e->end();
        if (e->id == CLUSTER) {
            Movie::Cluster c{e->at, e->size, true};
            const Surveyed s = survey(w, c);
            if (s == Surveyed::Malformed) return enough();
            if (s == Surveyed::Empty) continue;
            if (c.size > LONGEST_CLUSTER) return false;
            out.clusters.push_back(c);
        } else if (in_header && (e->id == INFO || e->id == TRACKS)) {
            if (e->size > LONGEST_CLUSTER / 16 || !w.hold(e->at, e->size, stop)) return false;
            if (std::exchange(e->id == INFO ? out.has_info : out.has_tracks, true)) return false;
            const bool good = e->id == TRACKS ? read_tracks(w.bytes, w.here(*e), out.track) : each(w.bytes, w.here(*e), [&](const Element& c) {
                return c.id != TICK || positive(w.bytes, c, out.tick);
            });
            if (!good) return false;
        }
    }
    return true;
}

// Reads a cluster up to its first block, after its time, which must come first.
bool open_cluster(Bytes d, bool sized, Movie::Cursor& c) {
    bool timed = false;
    uint64_t at = 0;
    while (at < d.size()) {
        const auto e = element(d, at, d.size());
        if (!e) return false;
        if (!sized && (e->id == CLUSTER || e->id == CUES)) break;
        const bool over = e->size > d.size() - e->at;
        if (e->unknown || (sized && over)) return false;
        if (e->id == SIMPLE_BLOCK || e->id == GROUP) break;
        if (e->id == TIMECODE) {
            uint64_t time = 0;
            if (over || !number(d, *e, time)) return false;
            c.timecode = static_cast<int64_t>(std::min<uint64_t>(time, LATEST));
            timed = true;
        }
        at = e->end();
    }
    c.at = at;
    return timed;
}

using Block = Movie::Block;
using Lacing = Movie::Lacing;

// Decodes the next explicit lace size into `b.size`.
bool next_size(Bytes d, Block& b) {
    if (b.lacing == Lacing::Xiph) {
        b.size = 0;
        for (uint8_t v = 255; v == 255;) {
            if (b.size_at >= b.stop) return false;
            v = d[b.size_at++];
            b.size += v;
        }
        return b.size > 0;
    }
    const auto v = varint(d, b.size_at, b.stop, false);
    if (!v) return false;
    b.size_at += v->len;
    auto size = static_cast<int64_t>(v->value);
    if (!b.first) size += static_cast<int64_t>(b.size) - ((int64_t{1} << (7 * v->len - 1)) - 1);
    b.first = false;
    if (size <= 0) return false;
    b.size = static_cast<size_t>(size);
    return true;
}

// Checks the whole block before any of it plays, so that a bad lace is refused instead of half played.
bool read_block(Bytes d, uint64_t start, uint64_t stop, Block& b) {
    const auto track = varint(d, start, stop, false);
    if (!track) return false;
    uint64_t at = start + track->len;
    if (track->value == 0 || stop - at < 3) return false;
    b = {};
    b.track = track->value;
    b.time = static_cast<std::int16_t>(d[at] << 8 | d[at + 1]);
    const int lacing = d[at + 2] & 6;
    at += 3;
    b.left = 1;
    b.at = at;
    b.stop = stop;
    if (at >= stop) return false;
    if (lacing == 0) return true;
    b.left = size_t{d[at]} + 1;
    b.size_at = at + 1;
    if (lacing == 4) {
        b.lacing = Lacing::Fixed;
        b.at = at + 1;
        b.size = (stop - b.at) / b.left;
        return b.size > 0 && (stop - b.at) % b.left == 0;
    }
    b.lacing = lacing == 2 ? Lacing::Xiph : Lacing::Ebml;
    Block probe = b;
    if (b.left == 1 && b.lacing == Lacing::Ebml && (!next_size(d, probe) || probe.size != stop - probe.size_at)) return false;
    uint64_t total = 0;
    for (size_t i = 1; i < b.left; ++i) {
        if (!next_size(d, probe)) return false;
        total += probe.size;
        // Also keeps the sum of 255 hostile sizes from overflowing.
        if (total >= stop - probe.size_at) return false;
    }
    b.at = probe.size_at;
    return b.at < stop;
}

// Addition 1 of a block, which in WebM is its transparency. A malformed one is as good as none.
optional<Element> read_alpha(Bytes d, const Element& additions) {
    optional<Element> found;
    bool done = false;
    const bool good = each(d, additions, [&](const Element& more) {
        if (done || more.id != MORE) return true;
        uint64_t which = 1;
        optional<Element> data;
        if (!each(d, more, [&](const Element& e) {
                if (e.id == ADDITIONAL) data = e;
                return e.id != ADD_ID || number(d, e, which);
            })) return false;
        if (which == 1) found = data, done = true;
        return true;
    });
    return good || done ? found : nullopt;
}

bool read_group(Bytes d, const Element& group, Block& b) {
    bool found = false;
    optional<Element> alpha;
    const bool good = each(d, group, [&](const Element& e) {
        if (e.id == ADDITIONS) alpha = read_alpha(d, e);
        if (e.id != BLOCK || e.size == 0 || found) return true;
        return found = read_block(d, e.at, e.end(), b);
    });
    if (!good || !found) return false;
    // One addition cannot belong to several laced frames.
    if (alpha && b.left == 1) b.alpha_at = alpha->at, b.alpha_len = alpha->size;
    return true;
}

enum class Step : uint8_t { Block, End, Malformed };

// Goes past everything else to the next block of the open cluster.
Step next_block(Bytes d, bool sized, Movie::Cursor& c, Block& b) {
    while (c.at < d.size()) {
        const auto e = element(d, c.at, d.size());
        if (!e) return Step::Malformed;
        if (!sized && (e->id == CLUSTER || e->id == CUES)) break;
        if (e->size == 0) {
            c.at = e->at;
            continue;
        }
        const bool block = e->id == SIMPLE_BLOCK || e->id == GROUP;
        if (e->unknown) return Step::Malformed;
        if (e->size > d.size() - e->at) {
            c.at = d.size();
            return block && sized ? Step::Malformed : Step::End;
        }
        c.at = e->end();
        if (block) return (e->id == GROUP ? read_group(d, *e, b) : read_block(d, e->at, c.at, b)) ? Step::Block : Step::Malformed;
    }
    return Step::End;
}

}  // namespace

optional<Movie> Movie::open(uint64_t size, const Fetch& fetch, Fault& why) {
    Window w{fetch, {}, 0};
    why = Fault::Unread;
    if (size > 0 && !w.hold(0, GLANCE, size)) return nullopt;
    why = Fault::NotWebm;
    const auto segment = find_segment(w.bytes);
    if (!segment) return nullopt;
    Layout l;
    why = Fault::Damaged;
    if (!read_segment(size, *segment, w, l) || !l.has_info || !l.has_tracks) return nullopt;
    why = l.track ? l.track->codec_fault : Fault::NoVideo;
    if (why != Fault::None) return nullopt;
    const Track& t = *l.track;
    Movie m;
    m.codec = t.codec;
    m.width = t.width;
    m.height = t.height;
    m.default_duration_ns = t.default_duration_ns;
    m.frame_rate = t.frame_rate;
    m.colour = t.colour;
    m.alpha = t.alpha;
    m.track_ = t.number;
    m.tick_ns_ = static_cast<int64_t>(l.tick);
    m.clusters_ = std::move(l.clusters);
    return m;
}

int64_t Movie::in_ns(int64_t ticks) const { return ticks < 0 ? -1 : std::min(ticks, LATEST / tick_ns_) * tick_ns_; }

int64_t Movie::least_ns() const {
    return clusters_.size() < 2 ? 0 : std::max<int64_t>(in_ns(clusters_.back().time) - in_ns(clusters_.front().time), 0);
}

optional<Packet> Movie::next(std::vector<uint8_t>& chunk, Cursor& c, const Fetch& fetch, Fault& why) const {
    for (;;) {
        why = Fault::None;
        if (auto p = step(chunk, c, why); p || why != Fault::None) return p;
        if (c.cluster >= clusters_.size()) return nullopt;
        const Cluster& cluster = clusters_[c.cluster];
        chunk.resize(static_cast<size_t>(cluster.size));
        why = Fault::Unread;
        if (!fetch(cluster.at, chunk.size(), chunk.data())) return nullopt;
        why = Fault::Damaged;
        if (!open_cluster(chunk, cluster.sized, c)) return nullopt;
        c.opened = true;
    }
}

optional<int64_t> Movie::due(Bytes chunk, Cursor ahead, bool (*shows)(Bytes)) const {
    // Past this many hidden ones something is wrong.
    for (int i = 0; i < 8; ++i) {
        Fault why = Fault::None;
        const auto p = step(chunk, ahead, why);
        if (why != Fault::None) return nullopt;
        if (!p) return ahead.cluster >= clusters_.size() ? nullopt : optional(in_ns(clusters_[ahead.cluster].time));
        if (shows(chunk.subspan(p->at, p->len))) return p->time_ns;
    }
    return nullopt;
}

// The next packet of the open cluster. Nothing once it has no more, with the cursor before the next one.
optional<Packet> Movie::step(Bytes d, Cursor& c, Fault& why) const {
    for (;;) {
        if (Block& b = c.block; b.left > 0) {
            if (--b.left == 0) b.size = b.stop - b.at;
            else if (b.lacing == Lacing::Xiph || b.lacing == Lacing::Ebml) next_size(d, b);
            const Packet p{b.at, b.size, in_ns(b.time), b.alpha_at, b.alpha_len};
            b.at += b.size;
            return p;
        }
        if (!c.opened) return nullopt;
        Block b;
        switch (next_block(d, clusters_[c.cluster].sized, c, b)) {
            case Step::Malformed: why = Fault::Damaged; return nullopt;
            case Step::End:
                ++c.cluster;
                c.opened = false;
                return nullopt;
            case Step::Block:
                if (b.track != track_) break;
                b.time += c.timecode;
                c.block = b;
        }
    }
}

}  // namespace webm
