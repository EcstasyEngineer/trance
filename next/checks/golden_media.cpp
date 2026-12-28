// blood/media's tests: small files made with Pillow, by the sum of the pixels it reads from them, and files that lie.
#include <algorithm>
#include <cmath>

#include "checks/media_test.h"
#include "core/random.h"

namespace golden {

std::vector<Sample> samples(const string& folder) {
    std::vector<Sample> all;
    const string text = all_of(folder + "/../checks/media/samples.txt");
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        const string line = text.substr(at, end - at);
        at = end + 1;
        if (line.empty() || line[0] == '#') continue;
        string f[5];
        std::size_t from = 0;
        for (string& x : f) {
            const std::size_t bar = std::min(line.find('|', from), line.size());
            x = line.substr(from, bar - from);
            from = bar + 1;
        }
        all.push_back({f[0], static_cast<std::uint32_t>(std::stoul(f[1])), static_cast<std::uint32_t>(std::stoul(f[2])), f[3], unhex(f[4])});
    }
    return all;
}

namespace {

using media::Buffer, media::Error, media::Fault, media::Gif, media::Still, media::Wish;
using std::size_t, std::uint32_t, std::uint8_t, std::uint64_t;
using File = std::vector<uint8_t>;

uint32_t crc(const uint8_t* d, size_t n) {
    uint32_t c = ~0u;
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k) c = c & 1 ? c >> 1 ^ 0xedb8'8320 : c >> 1;
    }
    return ~c;
}

Error why;

std::optional<Still> load(File file, uint32_t side = media::MAX_SIDE, size_t memory = size_t{1} << 30, bool loose = false) {
    why = {};
    // Exactly as long, so that a sanitizer sees whoever reads on.
    Buffer bytes(file.size());
    std::copy(file.begin(), file.end(), bytes.data());
    return media::load(std::move(bytes), Wish{[side](uint32_t, uint32_t) { return side; }, loose, memory}, why);
}

size_t bytes(const Still& s) { return size_t{s.width} * s.height * 4; }
bool same(const std::optional<Still>& s, const uint8_t* rgba, size_t n) { return s && bytes(*s) == n && std::memcmp(s->rgba.data(), rgba, n) == 0; }

bool refused(File file, Fault as, uint32_t side = media::MAX_SIDE, size_t memory = size_t{1} << 30) {
    return !load(std::move(file), side, memory) && why.fault == as;
}

File picture(uint32_t w, uint32_t h) {
    File out;
    for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) for (const uint32_t v : {x * 9, y * 7, x * y, 255u}) out.push_back(static_cast<uint8_t>(v));
    return out;
}

const Sample& named(const std::vector<Sample>& all, string_view name) {
    return *std::find_if(all.begin(), all.end(), [&](const Sample& s) { return s.name == name; });
}

void stills(const std::vector<Sample>& all) {
    for (const Sample& s : all) {
        if (s.crc == "0") continue;
        const auto p = load(s.file);
        compare(s.name, p ? number(p->width) + "x" + number(p->height) + " " + hex(crc(p->rgba.data(), bytes(*p)), 8) : why.text(), number(s.width) + "x" + number(s.height) + " " + s.crc);
    }
    holds("what is not a picture is named as such", refused({'t', 'e', 'x', 't'}, Fault::Unknown) && refused({}, Fault::Unknown) && refused({0xff, 0xd8, 0xff, 0xd9}, Fault::Damaged) &&
                                                        refused({0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'}, Fault::Damaged));

    for (const auto& [w, h] : {std::pair{200u, 150u}, {33u, 1u}, {1u, 1u}}) {
        const File rgba = picture(w, h);
        holds("a written PNG reads back the same", same(load(media::png(w, h, rgba)), rgba.data(), rgba.size()));
    }
    const File flat(400 * 300 * 4, 255);
    const File small = media::png(400, 300, flat);
    holds("a flat PNG is small", small.size() < 2500 && same(load(small), flat.data(), flat.size()));
    core::Rng rng(5);
    for (int i = 0; i < 300; ++i) {
        const auto w = static_cast<uint32_t>(1 + rng.below(40)), h = static_cast<uint32_t>(1 + rng.below(12));
        const auto few = 1 + rng.below(256);
        File rgba(size_t{w} * h * 4);
        for (size_t k = 0; k < rgba.size(); ++k) rgba[k] = k % 4 == 3 ? 255 : static_cast<uint8_t>(rng.below(few));
        if (!same(load(media::png(w, h, rgba)), rgba.data(), rgba.size())) holds("written PNGs survive any pixels", false);
    }

    File png = named(all, "PNG, 8-bit RGBA, all filters").file;
    const auto whole = load(png);
    png[32] ^= 0x55;
    png.back() ^= 0x55;
    holds("a checksum that is wrong does not hide a PNG", whole && same(load(png), whole->rgba.data(), bytes(*whole)));

    const File rgba = picture(64, 200);
    File cut = media::png(64, 200, rgba);
    cut.resize(cut.size() / 2);
    const auto part = load(cut);
    holds("a picture cut short shows what came before the cut, and nothing after", part && part->height == 200 && std::memcmp(part->rgba.data(), rgba.data(), 64 * 4 * 20) == 0 && part->rgba[bytes(*part) - 1] == 0);
    const File jpeg = named(all, "JPEG, 4:2:0").file;
    const auto full = load(jpeg), ended = load(File(jpeg.begin(), jpeg.end() - 2)), short_one = load(File(jpeg.begin(), jpeg.end() - 40));
    holds("a JPEG without its end is whole, and one cut short still shows", full && same(ended, full->rgba.data(), bytes(*full)) && short_one && short_one->height == 13);
    const File webp = named(all, "WebP, lossy with alpha").file;
    holds("a lossy WebP cut short still shows", load(File(webp.begin(), webp.end() - 40)).has_value());

    const auto half = load(media::png(400, 100, picture(400, 100)), 200), thin = load(media::png(3, 300, picture(3, 300)), 7);
    holds("a large picture comes out at the size asked for", half && half->width == 200 && half->height == 50 && thin && thin->width == 1 && thin->height == 7);
    File stripes;
    for (int i = 0; i < 64; ++i) for (int k = 0; k < 4; ++k) stripes.push_back(k == 3 ? 255 : i & 1 ? 200 : 0);
    const auto mean = load(media::png(8, 8, stripes), 4);
    holds("it is averaged by area", mean && bytes(*mean) == 64 && std::all_of(mean->rgba.data(), mean->rgba.data() + 64, [](uint8_t v) { return v == 100 || v == 255; }) && mean->rgba[0] == 100);

    const File smooth = named(all, "smooth").file;
    const auto large = load(smooth);
    for (uint32_t n = 1; n < 8; ++n) {
        const auto s = load(smooth, 8 * n);
        // The same, by the way that never decodes smaller.
        File again;
        for (size_t i = 0; large && i < bytes(*large); ++i) again.push_back(large->rgba[i]);
        const auto want = load(media::png(64, 48, again), 8 * n);
        int most = 255;
        if (s && want && s->width == 8 * n && s->height == 6 * n) {
            most = 0;
            for (size_t i = 0; i < bytes(*s); ++i) most = std::max(most, std::abs(s->rgba[i] - want->rgba[i]));
        }
        holds("a JPEG at " + number(n) + " eighths looks like the whole one shrunk: " + number(static_cast<uint64_t>(most)), most <= 14);
    }
    const auto loose = [&](uint32_t side) { const auto s = load(smooth, side, size_t{1} << 30, true); return s ? s->width : 0; };
    holds("a JPEG may come a little smaller where that saves a step", loose(38) == 32 && loose(11) == 11 && loose(63) == 56 && load(smooth, 36)->width == 36);
}

// Three 1x1 GIF frames and so on are made of this: a frame of one pixel at `x`, `y` in colour 0 or 1.
void dot(File& gif, int dispose, int hundredths, int x, int y, int color) {
    for (const int v : {0x21, 0xf9, 4, dispose << 2, hundredths, 0, 0, 0, 0x2c, x, 0, y, 0, 1, 0, 1, 0, 0, 2, 2, color == 0 ? 0x44 : 0x4c, 1, 0}) gif.push_back(static_cast<uint8_t>(v));
}

// 2 by 2, black then white, on a white background.
const File HEAD = {'G', 'I', 'F', '8', '9', 'a', 2, 0, 2, 0, 0xf0, 1, 0, 0, 0, 0, 0xff, 0xff, 0xff};

File moving() {
    File g = HEAD;
    dot(g, 0, 10, 0, 0, 0);
    dot(g, 2, 3, 1, 0, 1);
    dot(g, 3, 0, 0, 0, 1);
    dot(g, 0, 1, 1, 1, 1);
    g.push_back(';');
    return g;
}

media::Fetch from(const File& file, size_t* most = nullptr) {
    return [&file, most](uint64_t at, size_t len, uint8_t* to) {
        if (most) *most = std::max(*most, len);
        if (at + len > file.size()) return false;
        std::memcpy(to, file.data() + at, len);
        return true;
    };
}

std::optional<Gif> opened(const File& file, uint32_t side = media::MAX_SIDE, size_t memory = size_t{1} << 30) {
    why = {};
    return Gif::open(file.size(), Wish{[side](uint32_t, uint32_t) { return side; }, false, memory}, from(file), why);
}

void gifs(const std::vector<Sample>& all) {
    const File file = moving();
    auto g = opened(file);
    holds("a GIF opens", g && g->width() == 2 && g->height() == 2 && g->about() == 4);
    if (!g) return;
    string got;
    for (int round = 0; round < 2; ++round, g->reset()) {
        while (g->next(from(file))) {
            for (int i = 0; i < 4; ++i) got += g->rgba()[i * 4 + 3] == 0 ? '-' : g->rgba()[i * 4] == 0 ? 'B' : 'W';
            got += " " + number(static_cast<uint64_t>(std::lround(g->delay() * 100))) + " ";
        }
    }
    compare("frames add up, give back what they borrowed, and never show the background colour", got, "B--- 10 BW-- 3 W--- 10 B--W 10 B--- 10 BW-- 3 W--- 10 B--W 10 ");
    for (size_t cut = 0; cut < file.size(); ++cut) {
        const File some(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(cut));
        auto s = opened(some);
        size_t n = 0;
        if (s) while (s->next(from(some))) ++n;
        if (s ? n > 4 || n < (cut - 19) / 23 : cut >= 19 + 8 + 11) holds("a GIF cut at " + number(cut) + " plays the frames it has", false);
    }
    auto tiny = opened(file, 1);
    holds("frames come out at the size asked for", tiny && tiny->width() == 1 && tiny->next(from(file)) && tiny->rgba()[3] == 64 && tiny->rgba()[0] == 0);
    holds("what is not a GIF is refused", !opened({'n', 'o', 't', ' ', 'o', 'n', 'e'}) && why.fault == Fault::Unknown && !opened(HEAD) && why.fault == Fault::Damaged);
    File one = HEAD;
    dot(one, 0, 0, 0, 0, 0);
    one.push_back(';');
    holds("moving pictures are told from still ones", media::gif_moves(file) && !media::gif_moves(one) && !media::gif_moves(File{}) && !media::gif_moves(named(all, "interlaced GIF").file));

    // Frames of noise, so that they are large, some of them larger than a stretch.
    File noise = {'G', 'I', 'F', '8', '9', 'a', 0, 8, 0, 4, 0x80, 0, 0, 0, 0, 0, 0xff, 0xff, 0xff};
    core::Rng rng(3);
    std::vector<uint32_t> sums;
    for (const int size : {900, 700'000, 1'500'000, 400'000, 10, 1'200'000}) {
        for (const int v : {0x21, 0xf9, 4, 0, 5, 0, 0, 0, 0x2c, 0, 0, 0, 0, 0, 8, 0, 4, 0, 2}) noise.push_back(static_cast<uint8_t>(v));
        for (int i = 0; i < size / 255; ++i) {
            noise.push_back(255);
            for (int k = 0; k < 255; ++k) noise.push_back(static_cast<uint8_t>(k == 0 ? 0x44 : rng.below(2) * 0x49));
        }
        noise.push_back(0);
    }
    noise.push_back(';');
    size_t most = 0;
    auto s = opened(noise);
    bool good = s.has_value();
    for (int round = 0; good && round < 2; ++round, s->reset()) {
        size_t n = 0;
        for (; s->next(from(noise, &most)); ++n) {
            const uint32_t sum = crc(s->rgba(), 100'000);
            if (round == 0) sums.push_back(sum);
            else good &= sums[n] == sum;
        }
        good &= n == 6;
    }
    holds("a GIF is read a stretch at a time, and plays the same again", good && most <= 2 << 20);
}

// A few bytes can claim anything.
void hostile(const std::vector<Sample>& all) {
    const auto put16 = [](File& f, size_t at, uint32_t v) { f[at] = static_cast<uint8_t>(v >> 8), f[at + 1] = static_cast<uint8_t>(v); };
    const auto put32 = [&](File& f, size_t at, uint32_t v) { put16(f, at, v >> 16), put16(f, at + 2, v); };
    File jpeg = named(all, "smooth").file;
    size_t at = 0;
    while (jpeg[at] != 0xff || jpeg[at + 1] != 0xc0) ++at;
    put16(jpeg, at + 5, 60000);
    put16(jpeg, at + 7, 60000);
    const auto j = load(jpeg, 100);
    holds("a JPEG that claims to be huge comes out small", j && bytes(*j) == 40000);
    holds("or is refused where there is little memory", refused(jpeg, Fault::TooBig, 100, 32 << 20));
    for (const char* name : {"PNG, 8-bit RGBA, all filters", "interlaced PNG, 4-bit palette"}) {
        File png = named(all, name).file;
        put32(png, 16, 60000);
        put32(png, 20, 60000);
        const auto p = load(png, 100);
        holds(string(name) + " that claims to be huge comes out small", p && bytes(*p) == 40000);
        put32(png, 16, 0x7fff'ffff);
        holds(string(name) + " wider than any is refused", refused(png, Fault::TooBig, 100));
        put32(png, 16, 0xffff'ffff);
        holds(string(name) + " of a size that is none is damaged", refused(png, Fault::Damaged, 100));
    }
    File gif = named(all, "interlaced GIF").file;
    gif[6] = gif[8] = 0x60, gif[7] = gif[9] = 0xea;
    holds("a huge GIF is refused", refused(gif, Fault::TooBig, 100));
    gif[6] = gif[8] = 0, gif[7] = gif[9] = 0x10;
    holds("a large GIF is held against the memory", !opened(gif, 100, 64 << 20) && why.fault == Fault::TooBig);
    File bmp = named(all, "BMP, 4 bits").file;
    bmp[18] = bmp[22] = 0x60, bmp[19] = bmp[23] = 0xea;
    holds("a huge BMP is damaged", refused(bmp, Fault::Damaged, 100));
    // 16383 by 16383, or 16384.
    File lossy = named(all, "WebP, lossy with alpha").file;
    for (size_t i = 0; i + 7 < lossy.size(); ++i) if (lossy[i] == 0x9d && lossy[i + 1] == 1 && lossy[i + 2] == 0x2a) lossy[i + 3] = lossy[i + 5] = 0xff, lossy[i + 4] = lossy[i + 6] = 0x3f;
    holds("a lossy WebP is held against the memory", refused(lossy, Fault::TooBig, 100, 256 << 20));
    File lossless = named(all, "WebP, lossless").file;
    lossless[21] = lossless[22] = lossless[23] = 0xff, lossless[24] |= 0x0f;
    holds("a lossless WebP is held against the memory", refused(lossless, Fault::TooBig, 100, 64 << 20));

    // Grey, 8192 by 8192, and scans of nothing: each goes over a million blocks in some bytes.
    File many = {0xff, 0xd8, 0xff, 0xc2, 0, 11, 8, 0x20, 0, 0x20, 0, 1, 1, 0x11, 0, 0xff, 0xc4, 0, 20, 0x10, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xe0};
    for (int i = 0; i < 2000; ++i) {
        for (const int v : {0xff, 0xda, 0, 8, 1, 1, 0, 1, 63, 0}) many.push_back(static_cast<uint8_t>(v));
        many.insert(many.end(), 40, 0);
    }
    const auto m = load(many, 100);
    holds("a progressive JPEG is gone over only so many times, and shows what there was", m && m->width == 100);
}

// Every way a camera can be held, of a b c over d e f, and of a picture of many rows, shrunk and not.
void turning() {
    const char* stored[8] = {"abcdef", "cbafed", "fedcba", "defabc", "adbecf", "cfbead", "fcebda", "daebfc"};
    const File whole = picture(50, 37);
    for (uint32_t way = 1; way <= 8; ++way) {
        // An eXIf chunk that says so, after the first chunk of the PNG.
        const auto held = [&](uint32_t w, uint32_t h, const File& rgba) {
            File png = media::png(w, h, rgba);
            const File chunk = {0, 0, 0, 26, 'e', 'X', 'I', 'f', 'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0, 0x12, 1, 3, 0, 1, 0, 0, 0, static_cast<uint8_t>(way), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
            png.insert(png.begin() + 33, chunk.begin(), chunk.end());
            return png;
        };
        File six;
        for (const char* c = stored[way - 1]; *c; ++c) six.insert(six.end(), {static_cast<uint8_t>(*c), 0, 0, 255});
        const auto s = load(way < 5 ? held(3, 2, six) : held(2, 3, six));
        string got;
        for (int i = 0; s && s->width == 3 && i < 6; ++i) got += static_cast<char>(s->rgba[static_cast<size_t>(i) * 4]);
        compare("orientation " + number(way) + " is undone", got, "abcdef");
        // Turned as `way` says and then back again, by the way that undoes it.
        const auto once = load(held(50, 37, whole)), small = load(held(50, 37, whole), 25);
        const bool turned = way > 4;
        bool good = once && small && once->width == (turned ? 37u : 50u) && small->width == (turned ? 19u : 25u) && small->height == (turned ? 25u : 19u);
        for (uint32_t y = 0; good && y < 37; ++y) {
            for (uint32_t x = 0; x < 50; ++x) {
                const bool fx = way == 2 || way == 3 || way == 7 || way == 8, fy = way == 3 || way == 4 || way == 6 || way == 7;
                const uint32_t a = fx ? 49 - x : x, b = fy ? 36 - y : y, tx = turned ? b : a, ty = turned ? a : b;
                good &= std::memcmp(once->rgba.data() + (size_t{ty} * once->width + tx) * 4, &whole[(size_t{y} * 50 + x) * 4], 4) == 0;
            }
        }
        holds("a larger one too, " + number(way), good);
    }
}

void damage(const std::vector<Sample>& all) {
    core::Rng rng(11);
    bool good = true;
    for (int i = 0; i < 6000; ++i) {
        File file = all[rng.below(all.size())].file;
        for (std::uint64_t k = 1 + rng.below(5); k > 0; --k) file[rng.below(file.size())] = static_cast<uint8_t>(rng.below(256));
        if (rng.below(3) == 0) file.resize(file.size() - rng.below(file.size()));
        const auto p = load(file, 64, 64 << 20, rng.below(2) == 0);
        if (p) good &= p->width >= 1 && p->height >= 1 && p->width <= 64 && p->height <= 64 && p->rgba.size() >= bytes(*p);
        // Every byte of it is there to be read.
        if (p) good &= crc(p->rgba.data(), bytes(*p)) != 1;
    }
    for (int i = 0; i < 2000; ++i) {
        File file = moving();
        for (std::uint64_t k = 1 + rng.below(5); k > 0; --k) file[6 + rng.below(file.size() - 6)] = static_cast<uint8_t>(rng.below(256));
        file[7] = file[9] = 0;
        auto g = opened(file, 50);
        if (g) for (int n = 0; n < 20 && g->next(from(file)); ++n) good &= g->width() <= 50;
    }
    holds("damaged pictures end well", good);
}

void check(const string& folder) {
    const auto all = samples(folder);
    stills(all);
    gifs(all);
    turning();
    hostile(all);
    damage(all);
}

const Part part("media", check);

}  // namespace

}  // namespace golden
