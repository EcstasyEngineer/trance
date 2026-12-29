// The drone, and the whole audio thread against a device in software. No real device is opened. After blood/entrain/entrain_tests.blood
// and blood/sound/sound_tests.blood.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <thread>

#include "core/random.h"
#include "engine/tests/check.h"
#include "entrain/entrain.h"
#include "entrain/kernel.h"
#include "sound/feed.h"

namespace {

using core::Tone;
using entrain::Bed;
using Samples = std::vector<float>;

core::Sound tones(std::vector<Tone> bed, float db = -28.0f) {
    core::Sound s;
    s.bed = std::move(bed);
    s.bed_db = db;
    return s;
}
core::Sound drone(std::string_view name) {
    for (const core::Drone& d : core::DRONES) {
        if (d.name == name) return tones(core::tones_of(d));
    }
    CHECK(false);
    return {};
}
core::Sound muted(core::Sound s) {
    s.mute = true;
    return s;
}

// The next `n` frames, in blocks of 10 ms and a rest, as the audio thread asks for them.
Samples next(Bed& b, std::size_t n, std::size_t block = 480) {
    Samples out(2 * n, 9.0f);
    for (std::size_t at = 0; at < n; at += block) b.fill(std::span(out).subspan(2 * at, 2 * std::min(block, n - at)));
    return out;
}

// One that has come all the way up. The tones start at phase 0 when it is heard, so 10 ms of them have gone by.
Bed playing(const core::Sound& s, std::uint32_t rate) {
    Bed b(rate);
    b.set(s, false);
    next(b, rate / 100);
    return b;
}

double rms(std::span<const float> xs) {
    double sum = 0.0;
    for (float x : xs) sum += double(x) * x;
    return std::sqrt(sum / static_cast<double>(xs.size()));
}

TEST("processors with AVX and without make the same samples to the bit") {
    core::Rng rng(1);
    const auto some = [&](double low, double high) { return low + (high - low) * rng.unit(); };
    for (int round = 0; round < 2000; ++round) {
        entrain::Tone t;
        for (entrain::Spin* s : {&t.left, &t.right, &t.pulse}) {
            for (double* xs : {s->c, s->s, s->turn_c, s->turn_s}) std::generate_n(xs, 4, [&] { return some(-1, 1); });
            s->bends = rng.below(2) == 1;
            s->bend_c = s->bends ? some(-1, 1) : 1.0;
            s->bend_s = s->bends ? some(-1, 1) : 0.0;
        }
        t.pulses = rng.below(2) == 1;
        t.gain = {some(0, 1), some(-0.001, 0.001)};
        t.half = {some(0, 0.5), some(-0.001, 0.001)};
        const std::size_t n = 4 * (1 + rng.below(16));
        double a[2][64] = {}, b[2][64] = {};
        double sa[8] = {}, sb[8] = {};
        float fa[128] = {}, fb[128] = {};
        const auto run = [&](const entrain::Kernel& k, double (&x)[2][64], double* s, float* f) {
            k.add(t, x[0], x[1], n);
            k.add(t, x[0], x[1], n);
            k.scale(t.gain, x[0], x[1], n);
            k.measure(x[0], x[1], n, s, s + 4);
            CHECK(k.finish(x[0], x[1], 0.7f, f, n - 1) == n - 4);
        };
        run(entrain::SSE2, a, sa, fa);
        if (&entrain::kernel() == &entrain::SSE2) return;
        run(entrain::AVX, b, sb, fb);
        CHECK(std::memcmp(a, b, sizeof a) == 0 && std::memcmp(sa, sb, sizeof sa) == 0 && std::memcmp(fa, fb, sizeof fa) == 0);
    }
}

// The drone by its definition: two sines a tone, each frame's phase worked out by itself.
TEST("the drones are what their numbers say, within 1e-7, at the rate of any device") {
    const double tau = 6.283185307179586;
    for (const auto& [name, rate] : {std::pair{"bimbo-drone", 44100u}, {"bimbo-drone", 48000u}, {"reactor", 48000u}, {"descent", 96000u}}) {
        const core::Sound s = drone(name);
        Bed b(rate);
        b.set(s, false);
        const Samples got = next(b, rate * 3);
        // The gain is found by comparing the two, from where it has come up.
        double ab = 0.0, bb = 0.0, worst = 0.0;
        for (int pass = 0; pass < 2; ++pass) {
            for (std::size_t i = rate / 100; i < rate * 3u; ++i) {
                double want[2] = {};
                for (const Tone& t : s.bed) {
                    const double at = double(i) / rate;
                    const double beat = std::cos(tau * t.pulse * at);
                    const double gain = std::pow(10.0, t.db / 20.0);
                    want[0] += gain * std::sin(tau * (t.hz - t.binaural / 2.0) * at) * 0.5 * (1.0 - beat);
                    want[1] += gain * std::sin(tau * (t.hz + t.binaural / 2.0) * at) * 0.5 * (1.0 + beat);
                }
                for (int ear = 0; ear < 2; ++ear) {
                    if (pass == 0) {
                        ab += want[ear] * got[2 * i + ear];
                        bb += want[ear] * want[ear];
                    } else {
                        worst = std::max(worst, std::abs(want[ear] * ab / bb - got[2 * i + ear]));
                    }
                }
            }
        }
        CHECK(worst < 1.0e-7);
    }
}

TEST("block size does not change the sound") {
    Bed whole = playing(drone("bimbo-drone"), 48000), parts = playing(drone("bimbo-drone"), 48000);
    const core::Sound after = tones({{200, 6, 0, 0}}, -20);
    whole.set(after, false);
    parts.set(after, false);
    const Samples a = next(whole, 15000, 15000), b = next(parts, 15000, 125);
    for (std::size_t i = 0; i < a.size(); ++i) CHECK(std::abs(a[i] - b[i]) < 0.0000001f);
}

TEST("bed_db sets the level at any rate, and peaks are capped") {
    for (std::uint32_t rate : {44100u, 48000u}) {
        Bed b = playing(tones({{312, 3, 5, 0}}, -20), rate);
        CHECK(std::abs(rms(next(b, 2 * rate, rate / 100)) - 0.1) < 0.00001);
    }
    Bed hot = playing(tones({{100, 0, 0.5f, 0}, {100, 0, 0.5f, 0}}, -6), 44100);
    float peak = 0.0f;
    for (float x : next(hot, 88200, 441)) peak = std::max(peak, std::abs(x));
    CHECK(peak > 0.799f && peak < 0.801f);
}

// How strongly one ear holds `hz`: the length of its correlation with a turning vector, 1 for a full sine.
double strength(const Samples& out, int ear, double hz, double rate) {
    double c = 0.0, s = 0.0;
    const std::size_t n = out.size() / 2;
    for (std::size_t i = 0; i < n; ++i) {
        const double at = 6.283185307179586 * hz * static_cast<double>(i) / rate;
        s += std::sin(at) * out[2 * i + ear];
        c += std::cos(at) * out[2 * i + ear];
    }
    return 2.0 * std::sqrt(s * s + c * c) / static_cast<double>(n);
}

TEST("each ear has its own pitch, and the ears pulse in opposite phase") {
    // Two whole seconds, over which 310.5 and 313.5 Hz are both exact and do not leak into each other.
    Bed split = playing(tones({{312, 3, 0, 0}}, -20), 48000);
    const Samples out = next(split, 96000);
    const double full = 0.1 * std::sqrt(2.0);
    CHECK(std::abs(strength(out, 0, 310.5, 48000) - full) < 0.0001 && strength(out, 0, 313.5, 48000) < 0.0001);
    CHECK(std::abs(strength(out, 1, 313.5, 48000) - full) < 0.0001 && strength(out, 1, 310.5, 48000) < 0.0001);

    Bed pulse(44100);
    pulse.set(tones({{441, 0, 1, 0}}, -20), false);
    const Samples p = next(pulse, 88200);
    // Peak level of each ear over one carrier cycle, a second in and half a pulse later.
    float level[4] = {};
    for (std::size_t i = 0; i < 100; ++i) {
        for (std::size_t k = 0; k < 4; ++k) level[k] = std::max(level[k], std::abs(p[2 * (44100 + (k / 2) * 22050 + i) + k % 2]));
    }
    CHECK(level[0] < 0.001f && level[1] > 0.2f && level[2] > 0.2f && level[3] < 0.001f);
}

struct Ears {
    float left = 0.0f, right = 0.0f;
};
// The largest step between neighbouring frames in either ear, starting from the frame `last`.
float steepest(const Samples& out, Ears& last) {
    float worst = 0.0f;
    for (std::size_t i = 0; i < out.size(); i += 2) {
        worst = std::max({worst, std::abs(out[i] - last.left), std::abs(out[i + 1] - last.right)});
        last = {out[i], out[i + 1]};
    }
    return worst;
}

// A step of the waveform itself: what 5 seconds of `sound` do at most when nothing is changed.
float natural(const core::Sound& s, std::uint32_t rate) {
    Bed b = playing(s, rate);
    const Samples out = next(b, rate * 5);
    Ears first{out[0], out[1]};
    return steepest(out, first);
}

TEST("pitch and pulse glide side by side, so that both drop at once") {
    // Fast, so that there is enough of both to count in the 0.3 seconds it takes.
    Bed b = playing(tones({{1000, 0, 40, 0}}), 48'000);
    next(b, 48'000);
    b.set(tones({{500, 0, 20, 0}}), false);
    const Samples s = next(b, 14'400);
    // Turns of the tone and beats of the pulse, in the left ear, in each third of that.
    std::array<double, 3> turns{}, beats{};
    for (std::size_t part = 0; part < 3; ++part) {
        double loud = 0, top = 0;
        bool up = false;
        for (std::size_t i = part * 4800 + 1; i < (part + 1) * 4800; ++i) {
            const double was = s[2 * (i - 1)], is = s[2 * i];
            if (was < 0 && is >= 0) ++turns[part];
            loud = std::max(std::abs(is), loud * 0.997);
            top = std::max(top, loud);
            // Between loud and soft there is one beat.
            if (!up && loud > top * 0.6) up = true, ++beats[part];
            if (up && loud < top * 0.25) up = false;
        }
    }
    // 917, 750 and 583 Hz on the way, and 36.7, 30 and 23.3 beats a second.
    for (const auto& [part, want] : {std::pair{0, 91.7}, {1, 75.0}, {2, 58.3}}) {
        CHECK(std::abs(turns[static_cast<std::size_t>(part)] - want) <= 2.5);
        CHECK(std::abs(beats[static_cast<std::size_t>(part)] - want / 25) <= 1.1);
    }
    CHECK(beats[0] > beats[2] && turns[0] > turns[2]);
}

TEST("nothing clicks: tones, loudness, mute, pause, start and end") {
    for (std::uint32_t rate : {44100u, 48000u}) {
        const core::Sound from = drone("bimbo-drone");
        const float steady = natural(from, rate);
        // The fade adds a hundredth of a peak below 0.16 over a hundredth of a second.
        const float fade = 0.16f / static_cast<float>(rate / 100);
        core::Sound low = from;
        low.bed_db = -40.0f;
        for (const core::Sound& to : {muted(from), low, drone("reactor"), tones({{90, 8, 0, -3}}), tones({}), from}) {
            const float limit = std::max(steady, natural(to, rate)) + fade;
            // Wherever in the wave and the pulse it falls.
            for (std::size_t lead : {0, 37, 2000, 4801}) {
                Bed b(rate);
                Ears last;
                const auto smooth = [&](std::size_t n) { CHECK(steepest(next(b, n, rate / 100), last) <= limit); };
                const auto still = [&] { CHECK(b.silent() && last.left == 0.0f && last.right == 0.0f); };
                b.set(from, false);
                smooth(480 + lead);
                b.set(to, false);
                smooth(300);
                // Back before it is done, and there again.
                b.set(from, false);
                smooth(1000);
                b.set(to, false);
                smooth(15000);
                b.set(to, true);
                smooth(700);
                still();
                b.set(from, false);
                smooth(3000);
                b.leave();
                smooth(700);
                still();
                b.cut();
                smooth(700);
                CHECK(!b.silent());
            }
        }
    }
}

TEST("gain, mute, pause and the end reach their level in 10 ms and no sooner") {
    Bed b = playing(drone("bimbo-drone"), 48000);
    const core::Sound quiet = muted(drone("bimbo-drone"));
    b.set(quiet, false);
    next(b, 479);
    CHECK(!b.silent());
    next(b, 2);
    CHECK(b.silent());
    // Still muted when the pause ends, and paused when the mute does.
    b.set(quiet, true);
    b.set(drone("bimbo-drone"), true);
    CHECK(b.silent());
    b.set(drone("bimbo-drone"), false, 0.25f);
    CHECK(!b.silent());
    next(b, 480);
    b.leave();
    next(b, 119);
    CHECK(!b.silent());
    next(b, 2);
    CHECK(b.silent());
}

TEST("a pause goes on from where it stopped") {
    Bed plain = playing(drone("bimbo-drone"), 48000), paused = plain;
    paused.set(drone("bimbo-drone"), true);
    next(paused, 960);
    for (float x : next(paused, 5000)) CHECK(x == 0.0f);
    paused.set(drone("bimbo-drone"), false);
    // It faded out over one block and stood still from there.
    next(plain, 480);
    next(plain, 480);
    next(paused, 480);
    CHECK(next(plain, 4800) == next(paused, 4800));
}

TEST("a change of rate goes on in the middle of a change of tones") {
    // The same change, seen at two rates, ends at the same drone.
    Bed b = playing(drone("bimbo-drone"), 48000);
    b.set(tones({{300, 0, 0, 0}}, -20), false);
    next(b, 7200);
    b.set_rate(96000);
    next(b, 14400, 960);
    const Samples out = next(b, 192000, 960);
    CHECK(std::abs(strength(out, 0, 300, 96000) - 0.1 * std::sqrt(2.0)) < 0.0001);
}

TEST("an emptied bed fades out, stands still and comes back") {
    Bed b = playing(drone("bimbo-drone"), 44100);
    b.set(tones({}), false);
    next(b, 13230, 441);
    CHECK(b.silent());
    for (float x : next(b, 1000)) CHECK(x == 0.0f);
    b.set(drone("bimbo-drone"), false);
    CHECK(!b.silent());
    const Samples back = next(b, 88200, 441);
    CHECK(std::abs(rms(std::span(back).subspan(2 * 13230)) - std::pow(10.0, -28.0 / 20.0)) < 0.002);
}

TEST("the same again changes nothing, and filling a block allocates nothing, gliding or not") {
    Bed a = playing(drone("bimbo-drone"), 44100), b = playing(drone("bimbo-drone"), 44100);
    b.set(drone("bimbo-drone"), false);
    CHECK(next(a, 5000) == next(b, 5000));
    Samples out(2 * 4410);
    for (int round = 0; round < 2; ++round) {
        const std::size_t before = check::allocations();
        for (int i = 0; i < 4; ++i) b.fill(out);
        CHECK(check::allocations() == before);
        b.set(tones({{90, 8, 0, -3}}, -20), false);
    }
}

// ---- the audio thread ----

enum class Happens { Nothing, Unplugged, Dumb, Dry, Moved };

// Time passes only while waiting. What reaches the speaker is kept, one list for each time a device was opened.
struct Bench final : sound::Output {
    // What each opening gives: a rate, or 0 to refuse.
    std::vector<std::uint32_t> turns;
    // What happens in the so-manieth opening at the so-manieth wait.
    std::function<Happens(int, int)> event;
    int opened = 0, closed = 0, waits = 0;
    bool live = false;
    std::uint32_t room = 0, left = 0;
    std::uint64_t time = 0;
    std::vector<Samples> heard;

    Happens what() { return event(opened, waits); }
    sound::Lost open(std::uint32_t& rate, std::uint32_t& frames) override {
        CHECK(!live && opened < static_cast<int>(turns.size()));
        rate = turns.at(opened++);
        heard.emplace_back();
        if (rate == 0) return {-2004287484};
        frames = room = rate * 6 / 100;
        live = true;
        left = 0;
        waits = 0;
        return {};
    }
    sound::Lost start() override {
        CHECK(live && left == room);
        return {};
    }
    bool wait() override {
        CHECK(live);
        ++waits;
        // A device that takes 10 ms of sound in 100 ms: nothing here depends on the two agreeing, and it is quicker.
        time += 100'000'000;
        const Happens h = what();
        if (h == Happens::Dumb) return false;
        left = h == Happens::Dry ? 0 : left - std::min(left, turns[opened - 1] / 100);
        return true;
    }
    sound::Lost queued(std::uint32_t& frames) override {
        frames = left;
        return {what() == Happens::Unplugged ? -2004287484 : 0};
    }
    sound::Lost put(std::span<const float> samples) override {
        left += static_cast<std::uint32_t>(samples.size() / 2);
        CHECK(live && left <= room);
        heard.back().insert(heard.back().end(), samples.begin(), samples.end());
        return {};
    }
    bool moved() override { return what() == Happens::Moved; }
    void close() override {
        CHECK(live);
        live = false;
        ++closed;
    }
    std::uint64_t now() override { return time; }
    void rest(std::uint32_t ms) override { time += ms * 1'000'000ull; }
};

// The default drone moves less than 0.0075 in a frame at 44.1 kHz, fading or not, and its peaks are above 0.1.
bool is_smooth(const Samples& heard) {
    Ears from;
    float top = 0.0f;
    for (float x : heard) top = std::max(top, std::abs(x));
    return steepest(heard, from) < 0.0075f && top > 0.05f;
}
bool ends_silent(const Samples& heard) { return heard.back() == 0.0f && heard[heard.size() - 2] == 0.0f; }

TEST("sound outlives a device that is refused, unplugged, struck dumb and replaced") {
    sound::Line line;
    line.set({});
    Bench b;
    b.turns = {0, 0, 48000, 0, 44100, 96000, 48000};
    b.event = [&](int turn, int wait) {
        if (turn == 7 && wait == 20) line.close();
        if (turn == 3 && wait > 20) return Happens::Unplugged;
        if (turn == 5) return wait > 20 ? Happens::Dumb : wait == 7 ? Happens::Dry : Happens::Nothing;
        return turn == 6 && wait >= 20 ? Happens::Moved : Happens::Nothing;
    };
    sound::keep_playing(line, b);
    CHECK(b.opened == 7 && b.closed == 4 && !b.live);
    CHECK(line.underruns == 1 && line.rate == 0 && line.error == -2);
    // Each device starts from silence and is smooth throughout, and those that were let go were left in silence.
    for (int turn : {2, 4, 5, 6}) CHECK(is_smooth(b.heard[turn]));
    CHECK(ends_silent(b.heard[5]) && ends_silent(b.heard[6]));
}

TEST("mute, pause and gain reach a playing device without a click, and the newest wins") {
    sound::Line line;
    line.set({});
    Bench b;
    b.turns = {44100};
    b.event = [&](int, int wait) {
        switch (wait) {
        case 5: line.set({muted({}), false}); break;
        case 8: line.set({}); break;
        case 12: line.set({{}, true}); break;
        case 15: line.set({{}, false, 0.5f}); break;
        case 20:
            line.set({muted({}), false});
            line.set({drone("warm"), false});
            break;
        case 60: line.close(); break;
        }
        return Happens::Nothing;
    };
    // Each `event` is asked three times a wait, so say things once.
    auto all = std::move(b.event);
    b.event = [&, last = 0](int turn, int wait) mutable {
        if (wait == last) return Happens::Nothing;
        last = wait;
        return all(turn, wait);
    };
    sound::keep_playing(line, b);
    CHECK(b.opened == 1 && is_smooth(b.heard[0]) && ends_silent(b.heard[0]));
}

TEST("with nothing to hear the device is closed after a second, and the thread sleeps until something is set") {
    for (const sound::Want& quiet : {sound::Want{muted({})}, sound::Want{{}, true}, sound::Want{tones({})}}) {
        sound::Line line;
        line.set({});
        Bench b;
        b.turns = {48000, 48000};
        int waited = 0;
        std::thread waker;
        b.event = [&](int turn, int wait) {
            if (turn == 1 && wait == 10) line.set(quiet);
            if (turn == 1) waited = wait;
            if (turn == 1 && wait == 18) waker = std::thread([&] {
                while (line.rate != 0) std::this_thread::yield();
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                line.set({});
            });
            if (turn == 2 && wait == 10) line.close();
            return Happens::Nothing;
        };
        // Once for each wait.
        auto all = std::move(b.event);
        b.event = [&, last = 0](int turn, int wait) mutable {
            if (turn * 1000 + wait == last) return Happens::Nothing;
            last = turn * 1000 + wait;
            return all(turn, wait);
        };
        sound::keep_playing(line, b);
        waker.join();
        CHECK(b.opened == 2 && b.closed == 2);
        // A wait is a tenth of a second here. The empty bed takes 0.3 s of sound to fade first.
        CHECK(waited >= 19 && waited < 60);
        CHECK(is_smooth(b.heard[0]) && ends_silent(b.heard[0]) && is_smooth(b.heard[1]));
    }
}

TEST("a show that starts silent opens no device, and the end is over at once") {
    sound::Line line;
    line.set({muted({})});
    Bench b;
    std::thread end([&] { line.close(); });
    sound::keep_playing(line, b);
    end.join();
    CHECK(b.opened == 0);
    // The real thread, paused, so that this computer's device is left alone.
    sound::Sound s;
    s.set({}, true);
    CHECK(s.stats() == sound::Stats{});
}

TEST("what the probe plays on a real device is made of zeros") {
    Bed b(48000);
    for (const core::Drone& d : core::DRONES) {
        b.set(drone(d.name), false, 1.0e-45f);
        CHECK(!b.silent());
        for (float x : next(b, 48000, 48000)) CHECK(x == 0.0f);
        CHECK(!b.silent());
    }
}

}  // namespace
