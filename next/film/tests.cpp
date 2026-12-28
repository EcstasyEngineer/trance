// The whole program but for its command line, in a window that is never shown. After blood/film/film_tests.blood and
// blood/mp4/*_tests.blood; but films are taken apart again, and compared picture by picture and sample by sample in order.
#include <windows.h>

#include <GL/gl.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "engine/tests/check.h"
#include "entrain/entrain.h"
#include "film/film.h"
#include "film/mp4.h"
#include "film/nv12.h"
#include "film/standin.h"
#include "film/wide.h"

namespace {

using film::Bad;
using film::Movie;
using film::Options;
using film::Plan;
using Microsoft::WRL::ComPtr;
using std::string;
using Kind = Bad::Kind;
using Bytes = std::vector<std::uint8_t>;

// A folder of its own, that goes when this does.
struct Folder {
    string path;
    Folder() {
        wchar_t temp[MAX_PATH + 1];
        GetTempPathW(MAX_PATH, temp);
        static int count = 0;
        path = film::narrow(temp) + "trance-film-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++count);
        CreateDirectoryW(film::wide(path).c_str(), nullptr);
    }
    ~Folder() {
        for (const string& f : files()) DeleteFileW(film::wide(path + "/" + f).c_str());
        RemoveDirectoryW(film::wide(path).c_str());
    }
    std::vector<string> files() const {
        std::vector<string> out;
        WIN32_FIND_DATAW found;
        const HANDLE h = FindFirstFileW(film::wide(path + "/*").c_str(), &found);
        do {
            if (found.cFileName[0] != L'.') out.push_back(film::narrow(found.cFileName));
        } while (FindNextFileW(h, &found));
        FindClose(h);
        return out;
    }
    string operator/(const char* name) const { return path + "/" + name; }
};

string text_of(const string& path) {
    std::ifstream f(film::wide(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void write_text(const string& path, const string& text) { std::ofstream(film::wide(path), std::ios::binary) << text; }

// ---- what somebody types ----

std::optional<Plan> planned(std::vector<string> words) {
    string why;
    auto p = film::plan(words, why);
    CHECK(p.has_value() == why.empty());
    return p;
}

TEST("a film is described in plain words") {
    CHECK(planned({"show", "a.mp4", "1h30m"}) == Plan({.show = "show", .film = "a.mp4", .seconds = 5400}));
    CHECK(planned({"show", "A.MP4", "90", "size", "1280x720", "replace", "fps", "24", "seed", "9", "quality", "60"}) ==
          Plan({.show = "show", .film = "A.MP4", .seconds = 90, .width = 1280, .height = 720, .fps = 24, .quality = 60, .seed = 9, .replace = true}));
    for (const auto& [text, seconds] : {std::pair{"5m", 300u}, {"1m30s", 90u}, {"90s", 90u}, {"24h", 86400u}, {"90", 90u}}) CHECK(planned({"show", "a.mp4", text})->seconds == seconds);
    for (const char* text : {"", "0", "m", "5m5", "5s5m", "5x", "25h", "-5", "1.5m", "9999999"}) CHECK(!planned({"show", "a.mp4", text}));
    CHECK(!planned({}) && !planned({"show", "a.mp4"}) && !planned({"show", "a.avi", "5m"}) && !planned({"show", ".mp4", "5m"}));
    for (const auto& [name, value] : {std::pair{"size", "16x16"}, {"size", "1920"}, {"size", "8000x4000"}, {"size", "640x480x2"}, {"fps", "0"}, {"fps", "241"}, {"quality", "101"}, {"speed", "2"}}) {
        CHECK(!planned({"show", "a.mp4", "5m", name, value}));
    }
    CHECK(!planned({"show", "a.mp4", "5m", "seed"}));
}

TEST("how far it is, and how long it still takes") {
    CHECK(film::clock(5) == "0:05" && film::clock(3661) == "1:01:01");
    CHECK(film::progress(0, 600, 60, 0) == "0%, 0:00 of 0:10");
    CHECK(film::progress(300, 600, 60, 10'000'000'000) == "50%, 0:05 of 0:10, 30 pictures a second, 0:10 left");
}

TEST("the pictures share out every sample of the sound") {
    for (std::uint32_t fps = 1; fps <= 240; ++fps) {
        std::uint64_t sum = 0;
        for (std::uint64_t k = 0; k < fps * 3; ++k) sum += film::samples(k, fps);
        CHECK(sum == 3 * film::SAMPLE_RATE);
        CHECK(film::steps(fps) * fps >= 120 && (film::steps(fps) - 1) * fps < 120);
    }
}

TEST("what does not move for a minute is given up, and what moves slowly is not") {
    const std::uint64_t second = 1'000'000'000;
    film::Patience p;
    for (std::uint64_t i = 0; i < 500; ++i) CHECK(p.lasts(i * second, i / 50));
    for (std::uint64_t i = 500; i < 511; ++i) CHECK(p.lasts(i * second, 9));
    CHECK(!p.lasts(512 * second, 9) && !p.lasts(513 * second, 9));
    // Something came after all.
    CHECK(p.lasts(514 * second, 10));
}

TEST("pictures stay in time for ten hours") {
    for (const core::FilmRate r : {core::FilmRate{60, 1}, {24000, 1001}, {30000, 1001}, {60000, 1001}, {120, 1}, {144, 1}, {240, 1}}) {
        const std::uint64_t last = 36000ull * r.pictures / r.seconds;
        for (const std::uint64_t n : {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{2}, std::uint64_t{3}, last / 7, last / 2, last - 1, last}) {
            // Twice the difference from the exact time, times fps, is at most fps: half a unit of 100 ns.
            const std::uint64_t got = film::picture_time(r, n) * r.pictures * 2, want = n * r.seconds * 10'000'000 * 2;
            CHECK(got <= want + r.pictures && want <= got + r.pictures);
        }
    }
}

// ---- films taken apart ----

struct Seen {
    std::uint64_t time;
    // Averages over the middle quarter.
    double y, u, v;
};
struct Contents {
    std::uint32_t width = 0, height = 0, rate = 0;
    std::vector<Seen> pictures;
    std::vector<float> sound;
};

constexpr DWORD VIDEO = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), AUDIO = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);

Contents take_apart(const string& path) {
    Contents out;
    CO_MTA_USAGE_COOKIE cookie;
    CoIncrementMTAUsage(&cookie);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    {
        ComPtr<IMFSourceReader> reader;
        CHECK(SUCCEEDED(MFCreateSourceReaderFromURL(film::wide(path).c_str(), nullptr, &reader)));
        if (!reader) return out;
        const auto decode = [&](DWORD stream, const GUID& major, const GUID& sub) {
            ComPtr<IMFMediaType> want, got;
            MFCreateMediaType(&want);
            want->SetGUID(MF_MT_MAJOR_TYPE, major);
            want->SetGUID(MF_MT_SUBTYPE, sub);
            CHECK(SUCCEEDED(reader->SetCurrentMediaType(stream, nullptr, want.Get())));
            CHECK(SUCCEEDED(reader->GetCurrentMediaType(stream, &got)));
            return got;
        };
        const auto each = [&](DWORD stream, auto&& use) {
            for (;;) {
                DWORD flags = 0;
                LONGLONG time = 0;
                ComPtr<IMFSample> sample;
                if (FAILED(reader->ReadSample(stream, 0, nullptr, &flags, &time, &sample))) return CHECK(false);
                if (sample) {
                    ComPtr<IMFMediaBuffer> buffer;
                    sample->ConvertToContiguousBuffer(&buffer);
                    BYTE* data = nullptr;
                    DWORD used = 0;
                    buffer->Lock(&data, nullptr, &used);
                    use(static_cast<std::uint64_t>(time), data, used);
                    buffer->Unlock();
                }
                if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) return;
            }
        };
        MFGetAttributeSize(decode(VIDEO, MFMediaType_Video, MFVideoFormat_NV12).Get(), MF_MT_FRAME_SIZE, &out.width, &out.height);
        each(VIDEO, [&](std::uint64_t time, const BYTE* data, DWORD) {
            // The memory it comes in is larger than the picture where the decoder rounds up.
            ComPtr<IMFMediaType> now;
            UINT32 wide = 0, high = 0;
            reader->GetCurrentMediaType(VIDEO, &now);
            MFGetAttributeSize(now.Get(), MF_MT_FRAME_SIZE, &wide, &high);
            double sum[3] = {}, n = 0, m = 0;
            for (UINT32 y = out.height * 3 / 8; y < out.height * 5 / 8; ++y) {
                for (UINT32 x = out.width * 3 / 8; x < out.width * 5 / 8; ++x, ++n) sum[0] += data[y * wide + x];
            }
            for (UINT32 y = out.height * 3 / 16; y < out.height * 5 / 16; ++y) {
                for (UINT32 x = out.width * 3 / 16; x < out.width * 5 / 16; ++x, ++m) {
                    sum[1] += data[(high + y) * wide + 2 * x];
                    sum[2] += data[(high + y) * wide + 2 * x + 1];
                }
            }
            out.pictures.push_back({time, sum[0] / n, sum[1] / m, sum[2] / m});
        });
        decode(AUDIO, MFMediaType_Audio, MFAudioFormat_Float)->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &out.rate);
        each(AUDIO, [&](std::uint64_t, const BYTE* data, DWORD used) {
            const auto* from = reinterpret_cast<const float*>(data);
            out.sound.insert(out.sound.end(), from, from + used / 4);
        });
    }
    MFShutdown();
    CoDecrementMTAUsage(cookie);
    return out;
}

// BT.709 in limited range.
std::array<double, 3> planes_of(const std::array<float, 3>& rgb) {
    const double y = 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2];
    return {16 + 219 * y, 128 + 224 * (rgb[2] - y) / 1.8556, 128 + 224 * (rgb[0] - y) / 1.5748};
}

constexpr std::array<std::array<float, 3>, 8> COLOURS{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 1}, {0, 0, 0}, {1, 1, 0}, {0.5f, 0.25f, 0.75f}, {0, 1, 1}}};

// Every picture is another colour.
Bytes drawn(const Options& o, std::uint64_t n) {
    const auto c = planes_of(COLOURS[n % 8]);
    Bytes out(std::size_t{o.width} * o.height * 3 / 2);
    std::fill_n(out.begin(), std::size_t{o.width} * o.height, static_cast<std::uint8_t>(std::lround(c[0])));
    for (std::size_t i = std::size_t{o.width} * o.height; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>(std::lround(c[1 + i % 2]));
    return out;
}

// A click every half second, of which the right ear hears every other one.
float click(std::uint64_t t, std::uint64_t ear) {
    const std::uint64_t k = t % 24000;
    if (k >= 240 || (ear == 1 && t % 48000 >= 24000)) return 0.0f;
    return static_cast<float>(std::sin(static_cast<double>(k) * 0.2617993877991494) * 0.7);
}

constexpr Options SMALL{.width = 320, .height = 180, .rate = {60, 1}};

TEST("every picture and click comes back in its place and colour") {
    Options software = SMALL, slow = SMALL, narrow = SMALL;
    software.hardware = false;
    slow.rate = {30000, 1001};
    narrow.width = 178;
    narrow.height = 144;
    for (const Options& o : {SMALL, software, slow, narrow}) {
        const Folder dir;
        Bad bad;
        const std::uint64_t n = 150;
        std::uint64_t t = 0;
        {
            const auto m = Movie::open(dir / "film.mp4", o, bad);
            CHECK(m);
            if (!m) return;
            for (std::uint64_t i = 0; i < n; ++i) {
                CHECK(m->picture(drawn(o, i), o.width, bad));
                std::vector<float> some;
                for (; t * o.rate.pictures < (i + 1) * o.rate.seconds * film::SAMPLE_RATE; ++t) {
                    some.push_back(click(t, 0));
                    some.push_back(click(t, 1));
                }
                CHECK(m->sound(some, bad));
            }
            CHECK(m->finish(bad) && bad == Bad{});
        }
        CHECK(dir.files() == std::vector<string>{"film.mp4"});
        const Contents c = take_apart(dir / "film.mp4");
        CHECK(c.width == o.width && c.height == o.height && c.rate == film::SAMPLE_RATE && c.pictures.size() == n);
        for (std::size_t i = 0; i < c.pictures.size(); ++i) {
            const auto want = planes_of(COLOURS[i % 8]);
            const Seen& s = c.pictures[i];
            CHECK(std::abs(s.y - want[0]) < 1.6 && std::abs(s.u - want[1]) < 1.6 && std::abs(s.v - want[2]) < 1.6);
            CHECK(std::abs(static_cast<double>(s.time) - static_cast<double>(film::picture_time(o.rate, i))) < 500);
        }
        CHECK(c.sound.size() / 2 >= t && c.sound.size() / 2 <= t + 2048);
        // Each click is loudest where it was put, to 2 ms, in the ears that should hear it.
        for (std::uint64_t at = 24000; at + 24000 < t; at += 24000) {
            for (std::uint64_t ear = 0; ear < 2; ++ear) {
                std::uint64_t best = 0;
                float most = 0.0f;
                for (std::uint64_t i = at - 4800; i < at + 4800; ++i) {
                    if (std::abs(c.sound[2 * i + ear]) > most) most = std::abs(c.sound[2 * i + ear]), best = i;
                }
                if (ear == 1 && at % 48000 != 0) CHECK(most < 0.05f);
                else CHECK(most > 0.4f && best + 96 >= at && best <= at + 240 + 96);
            }
        }
    }
}

Bad refusal(const string& path, const Options& o) {
    Bad bad;
    Movie::open(path, o, bad);
    return bad;
}

TEST("nothing is lost or left behind when a film cannot be written") {
    const Folder dir;
    const string path = dir / "film.mp4";
    write_text(path, "an older film");
    {
        Bad bad;
        const auto m = Movie::open(path, SMALL, bad);
        CHECK(m);
        // The same film twice at once.
        CHECK(refusal(path, SMALL).kind == Kind::CannotWrite);
        for (std::uint64_t i = 0; i < 20; ++i) CHECK(m && m->picture(drawn(SMALL, i), SMALL.width, bad));
    }
    CHECK(text_of(path) == "an older film");
    CHECK(refusal(dir / "no/such/folder.mp4", SMALL).kind == Kind::CannotWrite);
    CHECK(refusal(dir.path, SMALL).kind == Kind::CannotWrite);
    CHECK(refusal(dir / "a?b.mp4", SMALL).kind == Kind::CannotWrite);
    // Too large for any encoder.
    CHECK(refusal(path, {.width = 16000, .height = 16000, .rate = {60, 1}}).kind == Kind::NoEncoder);
    CHECK(dir.files() == std::vector<string>{"film.mp4"});
}

TEST("a film that is there already is only replaced if that is wanted, and one that could not get its name is kept") {
    const Folder dir;
    const string path = dir / "film.mp4";
    Options o = SMALL;
    o.replace = false;
    Bad bad;
    {
        const auto m = Movie::open(path, o, bad);
        // Somebody else's comes in the meantime.
        write_text(path, "another film");
        CHECK(m && m->picture(drawn(o, 0), o.width, bad));
        CHECK(m && m->sound(std::vector<float>(1600), bad) && !m->finish(bad) && bad.kind == Kind::CannotWrite);
    }
    CHECK(text_of(path) == "another film" && text_of(path + ".part").size() > 100);
    CHECK(refusal(path, o) == (Bad{Kind::CannotWrite, 80}));
    // With that out of the way, trying again leaves the whole film from before alone, however often.
    DeleteFileW(film::wide(path).c_str());
    const string whole = text_of(path + ".part");
    write_text(path + ".1.part", "one from before that");
    CHECK(refusal(path, o) == Bad{});
    CHECK(text_of(path + ".2.part") == whole && text_of(path + ".1.part") == "one from before that");
    // What a render that was cut short left behind is worth nothing.
    write_text(path + ".part", "half a film");
    CHECK(refusal(path, o) == Bad{});
    CHECK(dir.files().size() == 2);
}

TEST("what makes no sense is refused, and pictures far ahead of the sound rather than waiting for ever") {
    CHECK(refusal("x.mp4", {.width = 0, .height = 180, .rate = {60, 1}}).kind == Kind::Input);
    CHECK(refusal("x.mp4", {.width = 321, .height = 180, .rate = {60, 1}}).kind == Kind::Input);
    CHECK(refusal("x.mp4", {.width = 320, .height = 180, .rate = {0, 1}}).kind == Kind::Input);
    CHECK(refusal("x.mp4", {.width = 320, .height = 180, .rate = {60, 1}, .quality = 101}).kind == Kind::Input);
    const Folder dir;
    Bad bad;
    const auto m = Movie::open(dir / "film.mp4", SMALL, bad);
    const Bytes px = drawn(SMALL, 0);
    CHECK(m && !m->picture(std::span(px).first(px.size() - 1), SMALL.width, bad) && bad.kind == Kind::Input);
    int taken = 0;
    while (m && taken < 200 && m->picture(px, SMALL.width, bad)) ++taken;
    CHECK(bad.kind == Kind::SoundBehind && taken == 61);
}

// ---- from the graphics card ----

TEST("the planes are the BT.709 formula, with chroma level with the left pixel, also at odd sizes") {
    // An OpenGL context as the stand-in makes it.
    string why;
    const auto studio = film::stand_in()({.width = 64, .height = 64}, why);
    CHECK(studio);
    if (!studio) return;
    core::Rng rng(4);
    for (const auto& [w, h] : {std::pair{64, 32}, {320, 180}, {33, 35}, {38, 36}, {101, 57}}) {
        Bytes px(static_cast<std::size_t>(w) * h * 4);
        // Mostly extremes, where rounding and overflow would show.
        for (auto& b : px) {
            const auto x = rng.below(256);
            b = static_cast<std::uint8_t>(x < 80 ? 0 : x > 175 ? 255 : x);
        }
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        const auto planes = film::Planes::open(static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), why);
        CHECK(planes);
        if (!planes) return;
        // OpenGL's first row is the picture's last.
        const auto at = [&](int x, int y, int c) { return px[static_cast<std::size_t>((h - 1 - std::min(y, h - 1)) * w + std::clamp(x, 0, w - 1)) * 4 + c] / 255.0f; };
        planes->put(texture);
        planes->put(texture);
        double worst = 0.0;
        for (int round = 0; round < 2; ++round) {
            CHECK(planes->take([&](std::span<const std::uint8_t> got, std::size_t stride) {
                const int W = (w + 1) & ~1, H = (h + 1) & ~1;
                for (int y = 0; y < H; ++y) {
                    for (int x = 0; x < W; ++x) worst = std::max(worst, std::abs(planes_of({at(x, y, 0), at(x, y, 1), at(x, y, 2)})[0] - got[y * stride + x]));
                }
                for (int y = 0; y < H; y += 2) {
                    for (int x = 0; x < W; x += 2) {
                        std::array<float, 3> c{};
                        for (int i = 0; i < 3; ++i) {
                            for (int row = 0; row < 2; ++row) c[i] += (at(x - 1, y + row, i) + 2 * at(x, y + row, i) + at(x + 1, y + row, i)) / 8;
                        }
                        const auto want = planes_of(c);
                        for (int k = 0; k < 2; ++k) worst = std::max(worst, std::abs(want[1 + k] - got[(H + y / 2) * stride + x + k]));
                    }
                }
                return true;
            }));
        }
        CHECK(worst < 0.52);
        glDeleteTextures(1, &texture);
    }
}

// ---- whole films ----

TEST("a film shows what the engine drew, picture by picture, with the drone, and is the same twice") {
    const Folder dir;
    core::Show show;
    show.theme_seconds = 1.0f;
    const Plan p{.show = "any", .film = dir / "a.mp4", .seconds = 3, .width = 322, .height = 181, .fps = 30};
    const auto go = [](std::uint64_t) { return false; };
    film::StandInLog first, second;
    std::vector<string> notes;
    string why;
    CHECK(film::make(p, film::stand_in(show, &first), go, notes, why) && why.empty() && notes.size() == 1);
    // Never over another.
    CHECK(!film::make(p, film::stand_in(show), go, notes, why) && !why.empty());
    Plan q = p;
    q.film = dir / "b.mp4";
    CHECK(film::make(q, film::stand_in(show, &second), go, notes, why));
    CHECK(first.middles.size() == 90 && first.middles == second.middles);

    const Contents a = take_apart(p.film), b = take_apart(q.film);
    CHECK(a.width == 322 && a.height == 182 && a.pictures.size() == 90 && b.pictures.size() == 90);
    int changes = 0;
    for (std::size_t i = 0; i < std::min(a.pictures.size(), b.pictures.size()); ++i) {
        const auto want = planes_of(first.middles[i]);
        for (const Seen& s : {a.pictures[i], b.pictures[i]}) CHECK(std::abs(s.y - want[0]) < 2.5 && std::abs(s.u - want[1]) < 2.5 && std::abs(s.v - want[2]) < 2.5);
        changes += i > 0 && std::abs(want[0] - planes_of(first.middles[i - 1])[0]) > 5;
    }
    // Or it would prove nothing about their order.
    CHECK(changes > 5);

    // The drone from the start, and silent at the very end. AAC is not exact, and may shift all by some samples.
    entrain::Bed bed(film::SAMPLE_RATE);
    bed.set(show.sound, false);
    std::vector<float> drone(film::SAMPLE_RATE * 2 * 3);
    bed.fill(drone);
    CHECK(a.sound.size() >= drone.size() && a.sound.size() <= drone.size() + 4096);
    double error = 0.0, power = 0.0;
    for (std::size_t i = 9600; i < drone.size() - 9600; ++i) {
        error += std::pow(a.sound[i] - drone[i], 2);
        power += std::pow(drone[i], 2);
    }
    CHECK(error < power * 0.01);
    for (std::size_t i = drone.size() - 8; i < drone.size(); ++i) CHECK(std::abs(a.sound[i]) < 0.004f);
    CHECK(a.sound == b.sound);
}

TEST("a film with half the pictures has every second one of the other") {
    const Folder dir;
    std::vector<string> notes;
    string why;
    film::StandInLog fast, slow;
    const auto go = [](std::uint64_t) { return false; };
    CHECK(film::make({.film = dir / "a.mp4", .seconds = 2, .width = 64, .height = 64, .fps = 60}, film::stand_in({}, &fast), go, notes, why));
    CHECK(film::make({.film = dir / "b.mp4", .seconds = 2, .width = 64, .height = 64, .fps = 30}, film::stand_in({}, &slow), go, notes, why));
    CHECK(fast.middles.size() == 120 && slow.middles.size() == 60);
    for (std::size_t i = 0; i < slow.middles.size(); ++i) CHECK(slow.middles[i] == fast.middles[2 * i]);
}

TEST("a slow show has something in its first picture, and a film that is stopped leaves what was there") {
    const Folder dir;
    std::vector<string> notes;
    string why;
    core::Show show;
    show.fps = 1;
    film::StandInLog log;
    Plan p{.film = dir / "a.mp4", .seconds = 1, .width = 64, .height = 64, .fps = 60};
    CHECK(film::make(p, film::stand_in(show, &log), [](std::uint64_t) { return false; }, notes, why));
    CHECK(log.middles.size() == 60 && (log.middles[0] != std::array<float, 3>{}) && log.middles[0] == log.middles[59]);
    const string before = text_of(p.film);
    p.replace = true;
    p.seed = 2;
    CHECK(!film::make(p, film::stand_in(show), [](std::uint64_t done) { return done >= 20; }, notes, why) && why.empty());
    CHECK(text_of(p.film) == before && dir.files().size() == 1);
}

}  // namespace
