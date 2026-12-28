// blood/webm's tests. The hashes are of the pixels that Blood's decoders and colours give for the same films: every plane is turned into
// colours here as Blood does it, so they say that decoder, planes and matrix are the same to the bit.
#include <algorithm>
#include <cmath>

#include "checks/media_test.h"
#include "core/random.h"
#include "webm/webm.h"

namespace golden {

namespace {

using core::Layout, webm::Bytes, webm::Fault, webm::Film, webm::Frame, webm::Movie;
using std::size_t, std::uint32_t, std::uint64_t, std::uint8_t;
using File = std::vector<uint8_t>;

webm::Fetch from(const File& file) {
    return [&file](uint64_t at, size_t len, uint8_t* to) {
        if (at > file.size() || len > file.size() - at) return false;
        if (len > 0) std::memcpy(to, file.data() + at, len);
        return true;
    };
}

int near_to(float x) { return static_cast<int>(x < 0 ? x * 8192 - 0.5f : x * 8192 + 0.5f); }

// RGBA8 of a sheet, each blue and red difference serving two by two pixels.
File painted(const uint8_t* sheet, const Frame& f) {
    const size_t w = f.picture.width, h = f.picture.height, stride = core::texels_across(f.picture, f.layout);
    const uint8_t *u = sheet + stride * h, *v = u + stride / 2, *a = u + stride * ((h + 1) / 2);
    const core::Colours& c = f.colours;
    const int y1 = near_to(c.y), rv = near_to(c.rv), gu = near_to(c.gu), gv = near_to(c.gv), bu = near_to(c.bu), black = static_cast<int>(c.black * 255 + 0.5f);
    File out;
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            const int l = (sheet[y * stride + x] - black) * y1 + 4096, cu = u[y / 2 * stride + x / 2] - 128, cv = v[y / 2 * stride + x / 2] - 128;
            for (const int n : {l + rv * cv, l + gu * cu + gv * cv, l + bu * cu}) out.push_back(static_cast<uint8_t>(std::clamp(n >> 13, 0, 255)));
            out.push_back(f.layout == Layout::PlanesAlpha ? a[y * stride + x] : 255);
        }
    }
    return out;
}

uint64_t hash(const File& d) {
    uint64_t h = 1469598103934665603u;
    for (const uint8_t b : d) h = (h ^ b) * 1099511628211u;
    return h;
}

string play(Film& s, const File& file) {
    string out;
    media::Buffer sheet;
    Frame f;
    Fault why;
    while (s.next(sheet, f, from(file), why)) {
        out += number(f.picture.width) + "x" + number(f.picture.height) + " " + number(static_cast<uint64_t>(std::lround(f.delay * 1e6f))) + " " + number(hash(painted(sheet.data(), f))) + "\n";
    }
    return out + webm::text(why);
}

constexpr size_t PLENTY = 256 << 20;

std::unique_ptr<Film> opened(const File& file, Fault& why, uint32_t side = 4096, size_t memory = PLENTY) { return Film::open(file.size(), side, memory, from(file), why); }

string refusal(const File& file, size_t memory = PLENTY) {
    Fault why;
    const auto s = opened(file, why, 4096, memory);
    if (!s) return webm::text(why);
    const string all = play(*s, file);
    return all.find('\n') == string::npos ? all : "played";
}

// Files built in memory.

File join(std::initializer_list<File> parts) {
    File out;
    for (const File& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

// `id` is written as given: its bytes without leading zeros. Without `size`, it says it does not know its own.
File element(uint32_t id, const File& body, bool sized = true) {
    File out;
    for (int s = 24; s >= 0; s -= 8) if (id >> s) out.push_back(static_cast<uint8_t>(id >> s));
    if (sized) for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>((0x1000'0000 | body.size()) >> s));
    else out.push_back(1), out.insert(out.end(), 7, 0xff);
    return join({out, body});
}

// `lacing`: 0 none, 1 Xiph, 2 fixed, 3 EBML.
File block(int track, int time, int lacing, const File& data) {
    return join({{static_cast<uint8_t>(0x80 | track), static_cast<uint8_t>(time >> 8), static_cast<uint8_t>(time), static_cast<uint8_t>(lacing << 1)}, data});
}
File simple(int track, int time, int lacing, const File& data) { return element(0xA3, block(track, time, lacing, data)); }
File cluster(int t, const File& blocks, bool sized = true) { return element(0x1F43B675, join({element(0xE7, {static_cast<uint8_t>(t)}), blocks}), sized); }

// Audio is track 2 and comes first, video is track 1, and a tick is half a millisecond. `more` goes among the settings of the picture.
File headers(const string& codec, const File& more = {}) {
    const File audio = element(0xAE, join({element(0xD7, {2}), element(0x83, {2}), element(0xE1, {})}));
    const File size = join({element(0xB0, {64}), element(0xBA, {48}), more});
    const File video = element(0xAE, join({element(0xD7, {1}), element(0x83, {1}), element(0x86, File(codec.begin(), codec.end())), element(0xE0, size), element(0x23E383, {0x02, 0x7B, 0xC8, 0x6A})}));
    return join({element(0x1549A966, element(0x2AD7B1, {0x07, 0xA1, 0x20})), element(0x1654AE6B, join({audio, video}))});
}
File movie(const string& codec, const File& clusters, const File& more = {}) {
    return join({element(0x1A45DFA3, {}), element(0x18538067, join({headers(codec, more), clusters}))});
}

// Every packet as `time_us:bytes`, then how it ended.
string listing(const File& file) {
    string out;
    Fault why;
    const auto m = Movie::open(file.size(), from(file), why);
    if (!m) return webm::text(why);
    Movie::Cursor c;
    File chunk;
    while (const auto p = m->next(chunk, c, from(file), why)) {
        out += std::to_string(p->time_ns / 1000) + ":";
        for (size_t i = 0; i < p->len; ++i) out += number(chunk[p->at + i]) + ",";
        if (p->alpha_len > 0) out += "+";
        for (size_t i = 0; i < p->alpha_len; ++i) out += number(chunk[p->alpha_at + i]) + ",";
        out += " ";
    }
    return out + (why == Fault::None ? "end" : webm::text(why));
}

void reading() {
    Fault why;
    const auto open = [&](const File& f) { return Movie::open(f.size(), from(f), why); };
    const auto m = open(movie("V_VP9", {}));
    holds("headers give the codec and rate of the first video track", m && m->codec == webm::Codec::Vp9 && m->default_duration_ns == 41666666 && m->frame_rate == 0 && !m->alpha && m->colour == webm::Said{});
    const auto c = open(movie("V_VP9", {}, join({element(0x53C0, {1}), element(0x55B0, join({element(0x55B1, {1}), element(0x55B9, {2})}))})));
    holds("colours and transparency are read from the track", c && c->alpha && c->colour == webm::Said{1, true});
    const auto n = open(movie("V_VP9", {}, element(0x55B0, {0x55, 0xB1, 0x90})));
    holds("nonsense there does not keep the film from playing", n && n->colour == webm::Said{});

    const auto addition = [](int which, const File& data) { return element(0xA6, join({element(0xEE, {static_cast<uint8_t>(which)}), element(0xA5, data)})); };
    const File both = element(0xA0, join({element(0x75A1, join({addition(4, {9}), addition(1, {7, 8})})), element(0xA1, block(1, 3, 0, {5}))}));
    const File unnamed = element(0xA0, join({element(0xA1, block(1, 4, 0, {6})), element(0x75A1, element(0xA6, element(0xA5, {3})))}));
    const File broken = element(0xA0, join({element(0xA1, block(1, 5, 0, {6})), element(0x75A1, {0xA6, 0x90, 1})}));
    compare("a block's first addition is its transparency", listing(movie("V_VP8", cluster(0, join({both, unnamed, broken, simple(1, 6, 0, {1})})))), "1500:5,+7,8, 2000:6,+3, 2500:6, 3000:1, end");

    compare("AV1 is named", listing(movie("V_AV1", {})), "is AV1 video, and trance plays VP8 and VP9");
    compare("H.264 is named", listing(movie("V_MPEG4/ISO/AVC", {})), "is H.264 video, and trance plays VP8 and VP9");
    compare("H.265 is named", listing(movie("V_MPEGH/ISO/HEVC", {})), "is H.265 video, and trance plays VP8 and VP9");
    compare("other video is said to be unknown", listing(movie("V_THEORA", {})), "is video of a kind trance does not know; it plays VP8 and VP9");
    compare("nothing is not a WebM", listing({}), "is not a WebM file");
    const string late = listing(movie("V_VP8", element(0x1F43B675, join({element(0xE7, {0x7F, 255, 255, 255, 255, 255, 255, 255}), simple(1, 9, 0, {1})}))));
    holds("a file with nonsense times plays", late.ends_with(":1, end"));

    const File a = cluster(100, join({simple(1, 0, 0, {1, 2}), simple(2, 0, 0, {9}), simple(1, 3, 0, {3})}));
    const File b = cluster(200, join({element(0xEC, {0, 0}), element(0xA0, join({element(0x9B, {33}), element(0xA1, block(1, -4, 0, {4, 5}))}))}));
    compare("packets come from the video track only, timed by cluster and block", listing(movie("V_VP8", join({a, b}))), "50000:1,2, 51500:3, 98000:4,5, end");

    const auto laced = [&](int kind, const File& data) { return listing(movie("V_VP8", cluster(0, simple(1, 2, kind, data)))); };
    compare("Xiph lacing", laced(1, {2, 1, 2, 7, 8, 8, 9}), "1000:7, 1000:8,8, 1000:9, end");
    compare("fixed lacing", laced(2, {1, 5, 6, 7, 8}), "1000:5,6, 1000:7,8, end");
    compare("EBML lacing", laced(3, {2, 0x81, 0xC0, 7, 8, 8, 9}), "1000:7, 1000:8,8, 1000:9, end");
    for (const auto& [kind, data] : {std::pair<int, File>{1, {1, 200, 7}}, {1, {1, 0, 7}}, {2, {1, 5, 6, 7}}, {3, {1, 0x85, 7}}}) compare("bad lacing is refused before any of it plays", laced(kind, data), "is damaged");
    compare("and what came before it plays", listing(movie("V_VP8", cluster(0, join({simple(1, 0, 0, {1}), simple(1, 0, 2, {1, 5, 6, 7})})))), "0:1, is damaged");

    const File live = join({element(0x1A45DFA3, {}), element(0x18538067, join({headers("V_VP8"), cluster(0, simple(1, 0, 0, {1}), false), element(0x1F43B675, element(0xE7, {2}), false), cluster(4, simple(1, 0, 0, {2}), false)}), false)});
    compare("live files without sizes play", listing(live), "0:1, 2000:2, end");
    compare("damage between clusters keeps the film before it", listing(movie("V_VP8", join({cluster(0, simple(1, 0, 0, {1})), cluster(0, simple(1, 5, 0, {2})), {0, 0, 0, 0}}))), "0:1, 2500:2, end");
    File cut = movie("V_VP8", join({cluster(0, simple(1, 0, 0, {1})), cluster(2, simple(1, 0, 0, {2, 3, 4}))}));
    compare("a whole download plays", listing(cut), "0:1, 1000:2,3,4, end");
    cut.pop_back();
    compare("one cut short plays its whole clusters", listing(cut), "0:1, end");

    const File data(100'000, 7), long_one = movie("V_VP8", join({cluster(0, simple(1, 0, 0, data)), cluster(100, simple(1, 0, 0, data)), cluster(200, simple(1, 0, 0, data))}));
    size_t most = 0, reads = 0;
    const webm::Fetch counted = [&](uint64_t at, size_t len, uint8_t* to) { return most = std::max(most, len), ++reads, from(long_one)(at, len, to); };
    const auto l = Movie::open(long_one.size(), counted, why);
    bool good = l && most <= 65536 && l->least_ns() == 100'000'000;
    reads = 0;
    Movie::Cursor at;
    File chunk;
    for (int i = 0; good && i < 3; ++i) {
        const auto p = l->next(chunk, at, counted, why);
        const auto due = l->due(chunk, at, [](Bytes) { return true; });
        // The next cluster is known to be due without being read.
        good = p && p->time_ns == i * 50'000'000ll && due.has_value() == (i < 2) && (!due || *due == (i + 1) * 50'000'000ll);
    }
    holds("only a glance and one cluster at a time are read", good && reads == 3);

    core::Rng rng(9);
    const File whole = movie("V_VP8", join({cluster(0, join({simple(1, 0, 1, {2, 1, 2, 7, 8, 8, 9}), simple(1, 2, 3, {2, 0x81, 0xC0, 7, 8, 8, 9})})), cluster(9, simple(1, 0, 0, {5}))}));
    for (int i = 0; i < 20'000 && good; ++i) {
        File d = whole;
        for (uint64_t k = 1 + rng.below(4); k > 0; --k) d[rng.below(d.size())] = static_cast<uint8_t>(rng.below(256));
        d.resize(d.size() - rng.below(d.size()) / 4);
        const auto x = open(d);
        Movie::Cursor place;
        int n_packets = 0;
        while (x) {
            const auto p = x->next(chunk, place, from(d), why);
            if (!p) break;
            good &= p->len > 0 && p->at + p->len <= chunk.size() && ++n_packets < 1000;
            if (!good) break;
        }
    }
    holds("damaged files never point outside themselves or go on for ever", good);
}

File film(const string& codec, const std::vector<File>& packets) {
    File blocks;
    for (size_t i = 0; i < packets.size(); ++i) blocks = join({blocks, simple(1, static_cast<int>(i) * 40, 0, packets[i])});
    return movie(codec, cluster(0, blocks));
}

void playing(const string& folder) {
    File files[3];
    const string text = all_of(folder + "/../checks/media/films.txt");
    int i = 0;
    for (const char* name : {"\nVP8|", "\nVP9|", "\nALPHA|"}) {
        const size_t at = text.find(name) + std::strlen(name);
        files[i++] = unhex(string_view(text).substr(at, text.find('\n', at) - at));
    }
    const char* want[3] = {
        "18x10 33000 11654148190841022546\n18x10 33000 11415033268800825148\n18x10 33000 9339458330082474181\n",
        "17x11 33000 9497967168951527988\n17x11 33000 13256971225584919662\n17x11 33000 4223644305485120523\n",
        "18x10 40000 17251553978756992052\n18x10 40000 16725670031396278762\n",
    };
    Fault why;
    for (i = 0; i < 3; ++i) {
        const auto s = opened(files[i], why);
        if (!s) return holds("a film opens", false);
        compare("film " + number(static_cast<uint64_t>(i)), play(*s, files[i]), want[i]);
        s->reset();
        compare("film again " + number(static_cast<uint64_t>(i)), play(*s, files[i]), want[i]);
        holds("without a fault", s->fault() == Fault::None);
        // Every half, quarter and eighth of it.
        media::Buffer sheet;
        Frame f;
        for (const uint32_t side : {9u, 5u, 1u}) {
            s->reset();
            s->limit(side);
            holds("a film comes smaller", s->next(sheet, f, from(files[i]), why) && f.picture.width == (side == 9 ? files[i] == files[1] ? 8u : 9u : side == 5 ? 4u : 2u) && sheet.size() == core::picture_bytes(f.picture, f.layout));
        }
    }

    compare("nothing", refusal({}), "is not a WebM file");
    compare("a stump", refusal(File(files[0].begin(), files[0].begin() + 100)), "is damaged");
    compare("AV1", refusal(movie("V_AV1", {})), "is AV1 video, and trance plays VP8 and VP9");
    compare("no frames", refusal(movie("V_VP8", {})), "has no frames in it");
    compare("a frame that is none", refusal(film("V_VP8", {{0, 2, 3}})), "cannot be played: a frame in it is damaged");
    // Profile 1, 4:4:4.
    compare("another profile", refusal(film("V_VP9", {{0xA0, 0x49, 0x83, 0x42, 0, 0, 0, 0, 0, 0, 0, 0}})).substr(0, 17), "cannot be played:");

    // A picture, something that is none, and the picture again.
    const auto m = Movie::open(files[0].size(), from(files[0]), why);
    Movie::Cursor c;
    File chunk;
    const auto p = m->next(chunk, c, from(files[0]), why);
    const File key(chunk.begin() + static_cast<std::ptrdiff_t>(p->at), chunk.begin() + static_cast<std::ptrdiff_t>(p->at + p->len));
    const File hurt = film("V_VP8", {key, {0, 2, 3}, key});
    const auto s = opened(hurt, why);
    const string shown = play(*s, hurt);
    const size_t half = shown.find('\n') + 1;
    holds("damage in the middle costs only the frames it touches", shown.size() == half * 2 && shown.substr(0, half) == shown.substr(half) && s->fault() == Fault::Frame);

    // The largest sizes there are, in some bytes. They are refused before anything is taken.
    File large = key;
    large[6] = large[8] = 0xff, large[7] = large[9] = 0x3f;
    holds("the size of a VP8 frame is read", webm::largest(webm::Codec::Vp8, key) == 180 && webm::largest(webm::Codec::Vp8, large) == 16383 * 16383);
    compare("a VP8 that claims the largest size", refusal(film("V_VP8", {large})), "cannot be played: its frames are too large");
    const File vp9 = {0x82, 0x49, 0x83, 0x42, 0x20, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0};
    // 3 bits of colour space and one of range come before the size, so it is four bits off.
    File vp9_large = vp9;
    vp9_large[4] = 0x2f, vp9_large[8] = 0xf0;
    holds("the size of a VP9 frame is read", webm::largest(webm::Codec::Vp9, vp9_large) == 65536ull * 65536);
    compare("a VP9 that claims the largest size", refusal(film("V_VP9", {vp9_large})), "cannot be played: its frames are too large");
    File many = vp9_large;
    many.insert(many.begin(), 1, 0x88);
    many.insert(many.end(), {0xc1, 1, 16, 0xc1});
    holds("also behind another frame in the same packet", webm::largest(webm::Codec::Vp9, many) == 65536ull * 65536);
    compare("and a small one where there is no memory at all", refusal(files[1], 100), "cannot be played: its frames are too large");

    core::Rng rng(4);
    bool good = true;
    for (int k = 0; k < 3000; ++k) {
        File d = files[k % 3];
        for (uint64_t n = 1 + rng.below(6); n > 0; --n) d[rng.below(d.size())] = static_cast<uint8_t>(rng.below(256));
        good &= !refusal(d, 32 << 20).empty();
    }
    holds("damaged films end well", good);
}

void colour() {
    const auto hd = webm::colours(0.2126, 0.0722, false), sd = webm::colours(0.299, 0.114, false);
    const webm::Said none, is709{1, false}, is601{6, false};
    holds("colours follow the video, then the file, then the size", webm::colours_for(true, is601, is709, 320, 200) == hd && webm::colours_for(false, is709, none, 320, 200) == hd &&
              webm::colours_for(true, none, none, 1920, 1080) == hd && webm::colours_for(true, none, none, 640, 480) == sd && webm::colours_for(false, none, none, 1920, 1080) == sd);
    const auto said = webm::spoken(File{0x82, 0x49, 0x83, 0x42, 0x50, 0});
    holds("a VP9 key frame says its colours", said && *said == webm::Said{1, true} && !webm::spoken(File{0x82, 0x49, 0x83, 0x42, 0, 0}) && !webm::spoken(File{0x86, 0, 0, 0, 0x50}));
}

void check(const string& folder) {
    reading();
    playing(folder);
    colour();
}

const Part part("webm", check);

}  // namespace

}  // namespace golden
