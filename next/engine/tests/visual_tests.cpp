// What lines choose and draw, frame by frame, against a host that writes everything down; then whole patterns, with a hand on the inputs
// and on the file. After blood/visual/visual_tests.blood and playing_tests.blood.
#include <cmath>
#include <limits>
#include <string>

#include "core/random.h"
#include "engine/tests/check.h"
#include "visual/visual.h"

namespace {

using std::string;
using visual::Playing;

string num(float x) { return std::to_string(static_cast<int>(std::lround(x * 1000.0f))); }

struct Host : core::Host {
    // What `get_image` hands out; none while a theme is not ready.
    core::Picture current{7, 1, 1};
    // Seconds that a frame covers, times 60.
    double frames = 1.0;
    // What `random` answers, last first, as parts of 1000; 0 once empty.
    std::vector<std::uint32_t> rolls;
    string log;

    void say(const string& s) { log += (log.empty() ? "" : " ") + s; }
    static string side(bool second) { return second ? "2" : "1"; }
    core::Picture get_image(bool second) override {
        say("pick " + side(second));
        return current;
    }
    void change_film(bool second) override { say("movie " + side(second)); }
    void change_title(bool second) override { say("choose word " + side(second)); }
    void change_rows(bool second) override { say("choose subtext " + side(second)); }
    void change_caption(bool second) override { say("choose caption " + side(second)); }
    std::uint32_t random(std::uint32_t n) override {
        if (rolls.empty()) return 0;
        const std::uint64_t x = rolls.back();
        rolls.pop_back();
        return static_cast<std::uint32_t>(x * n / 1000);
    }
    void turn_spiral(float amount) override { say("turn " + num(amount)); }
    void draw_picture(core::Anim anim, core::Picture p, float alpha, float origin, float zoom, core::Slot) override {
        say((anim == core::Anim::None ? "still" : anim == core::Anim::Primary ? "moving1" : "moving2") + std::to_string(p.id) + " " + num(alpha) + " " + num(origin) + " " + num(zoom));
    }
    void draw_title(const core::draw::Title&) override { say("word"); }
    void draw_rows(const core::draw::Subtext&) override { say("subtext"); }
    void draw_caption(float, float) override { say("caption"); }
    void draw_spiral() override { say("spiral"); }
};

Playing opened(std::string_view source) {
    lang::Error why;
    auto p = Playing::open(source, why);
    CHECK(p.has_value());
    return p ? std::move(*p) : std::move(*Playing::open("pattern p for 1s { word }", why));
}

// What each tick chooses and each frame draws, one frame a tick.
string play(Playing& p, Host& h, int ticks) {
    h.log.clear();
    for (int i = 0; i < ticks; ++i) {
        p.tick(h);
        p.render(h, h.frames / 60.0, 0.0);
        h.say("|");
    }
    return h.log;
}

// The first `ticks` frames of a pattern whose block lasts 4 ticks.
string first(const string& body, int ticks, Host& h) {
    Playing p = opened("pattern p for 0.1s { every 0.033s { " + body + " } }");
    return play(p, h, ticks);
}
string first(const string& body, int ticks) {
    Host h;
    return first(body, ticks, h);
}

bool ends(const string& s, std::string_view with) { return std::string_view(s).ends_with(with); }
bool has(const string& s, std::string_view what) { return s.find(what) != string::npos; }

TEST("a motion follows its block, and swells halfway") {
    CHECK(first("image from theme 1 zoom 0 -> 0.4 opacity 0.5", 5) == "pick 1 still7 500 0 0 | still7 500 0 100 | still7 500 0 200 | still7 500 0 300 | pick 1 still7 500 0 0 |");
    CHECK(first("image from theme 1 zoom 0.2 -> 1 -> 0", 4) == "pick 1 still7 1000 0 200 | still7 1000 0 600 | still7 1000 0 1000 | still7 1000 0 500 |");
    // Over the whole pattern of 12 ticks, and `zoom` on top of `approach`.
    CHECK(ends(first("image from theme 1 zoom 0 -> 0.4 approach 0 -> 0.6 over p", 5), "still7 1000 150 450 | pick 1 still7 1000 200 200 |"));
}

TEST("a fade rises, stays and falls") {
    CHECK(first("image from theme 1 fade in 0.017s out 0.017s", 4) == "pick 1 still7 0 0 0 | still7 500 0 0 | still7 1000 0 0 | still7 500 0 0 |");
    CHECK(first("image from theme 1 opacity 0.5 fade in 0.009s hold 0s out 0.009s", 4) == "pick 1 still7 0 0 0 | still7 500 0 0 | still7 0 0 0 | still7 0 0 0 |");
}

TEST("`show` is a part of the block, and `chance` decides once for all of it") {
    CHECK(first("word from theme 1 show 0.25..0.75", 4) == "choose word 1 | word | word | |");
    Host h;
    h.rolls = {900, 100, 499};
    CHECK(first("word from theme 1 chance 0.5", 9, h) == "choose word 1 word | word | word | word | choose word 1 word | word | word | word | |");
}

TEST("never and always ask for no randomness, and `1/0` is never") {
    Host h;
    h.rolls = {5};
    CHECK(!has(first("word from theme 1 chance 0 caption from theme 1 chance 1/0", 12, h), "choose"));
    h.log.clear();
    CHECK(first("word from theme 1 chance 1 caption from theme 1 chance 1/1", 1, h) == "choose word 1 choose caption 1 word caption |" && h.rolls.size() == 1);
}

TEST("a count takes every nth, and a word shows only then") {
    CHECK(first("word from theme 1 every 3rd", 24) == "| | | | | | | | choose word 1 word | word | word | word | | | | | | | | | choose word 1 word | word | word | word |");
    CHECK(first("image from theme 2 anim every 2nd", 8) ==
          "pick 2 movie 2 still7 1000 0 0 | still7 1000 0 0 | still7 1000 0 0 | still7 1000 0 0 | pick 2 movie 2 moving27 1000 0 0 | moving27 1000 0 0 | moving27 1000 0 0 | moving27 1000 0 0 |");
}

TEST("a picture and its film come from one toss, and each image keeps its own") {
    Host h;
    h.rolls = {100};
    CHECK(first("image anim", 1, h) == "pick 1 movie 1 moving17 1000 0 0 |");
    h.rolls = {900};
    CHECK(first("image anim", 1, h) == "pick 2 movie 2 moving27 1000 0 0 |");
    Playing p = opened("pattern p for 1s { image from theme 1 anim every 1s { image from theme 2 anim opacity 0.5 } }");
    CHECK(ends(play(p, h, 1), "moving17 1000 0 0 moving27 500 0 0 |"));
}

TEST("a block that starts later shows nothing before it does") {
    Playing p = opened("pattern p for 0.1s { every 0.033s after 0.017s { word from theme 1 } }");
    Host h;
    CHECK(play(p, h, 12) == "| | choose word 1 word | word | word | word | choose word 1 word | word | word | word | choose word 1 word | word |");
    // On the next round the last word goes on until then.
    CHECK(play(p, h, 3) == "word | word | choose word 1 word |");
}

TEST("a picture that was not ready is asked for until it comes, once a frame") {
    Playing p = opened("pattern p for 1s { image from theme 2 }");
    Host h;
    h.current = {};
    CHECK(play(p, h, 1) == "pick 2 pick 2 still0 1000 0 0 |");
    h.current = {4, 1, 1};
    CHECK(play(p, h, 2) == "pick 2 still4 1000 0 0 | still4 1000 0 0 |");
}

TEST("a new theme shows at each picture's own next cut") {
    Playing p = opened("pattern p for 0.1s { every 0.033s { image from theme 1 } every 0.05s { image from theme 1 opacity 0.5 } }");
    Host h;
    play(p, h, 3);
    // The show changes themes here, in the middle of both.
    h.current = {9, 1, 1};
    CHECK(play(p, h, 4) ==
          "still7 1000 0 0 still7 500 0 0 | pick 1 still9 1000 0 0 still7 500 0 0 | still9 1000 0 0 still7 500 0 0 | pick 1 still9 1000 0 0 still9 500 0 0 |");
    // And a theme with nothing ready takes nothing away.
    h.current = {};
    CHECK(ends(play(p, h, 2), "pick 1 still9 1000 0 0 still9 500 0 0 |"));
    std::vector<std::uint64_t> held;
    p.held(held);
    CHECK((held == std::vector<std::uint64_t>{9, 9}));
}

TEST("`sometimes` takes the place of `usually`, and has its own clock") {
    Playing p = opened("pattern p for 1s { usually { every 0.017s { word from theme 1 } } sometimes chance 0.5 every 0.017s for 0.033s apart 0.025s { image from theme 1 zoom 0 -> 0.4 } }");
    Host h;
    h.rolls = {100, 100, 900};
    const string usual = "choose word 1 word | word | ";
    const string some = "pick 1 still7 1000 0 0 | still7 1000 0 100 | still7 1000 0 200 | still7 1000 0 300 |";
    // It is tried at ticks 0 and 2; ends after 5; and is left alone until 9, so the next try is at 10.
    CHECK(play(p, h, 14) == usual + some + " " + usual + usual + some);
}

// ---- inputs ----

const char* const KNOBS = R"(
pattern p for 0.067s {
  input depth 0..1 = 0.5
  input often 0..1 = 1
  input cut 0.009s..0.067s = 0.034s
  every cut { image from theme 1 zoom 0 -> depth }
  every 0.017s { word from theme 1 chance often }
  spiral speed depth
})";

float dial(const Playing& p, std::string_view name) {
    for (const core::Dial& d : p.inputs()) {
        if (d.name == name) return d.now;
    }
    return -1.0f;
}

TEST("a pattern lists its inputs and holds them at their defaults") {
    const Playing p = opened(KNOBS);
    const auto d = p.inputs();
    CHECK(d.size() == 3);
    CHECK(d[0].name == "depth" && d[0].low == 0 && d[0].high == 1 && d[0].start == 0.5f && d[0].now == 0.5f && d[0].goal == 0.5f && !d[0].time);
    CHECK(d[2].name == "cut" && d[2].time && d[2].now == 0.034f);
    CHECK(p.name() == "p" && p.length() == 8 && p.position() == 0);
}

TEST("a glide takes a second unless told otherwise, whatever the frame rate, and arrives exactly") {
    for (int parts : {1, 7, 48, 500}) {
        for (double seconds : {1.0, 2.0}) {
            Playing p = opened(KNOBS);
            Host h;
            p.tick(h);
            CHECK(seconds == 1.0 ? p.set("depth", 1.0f) : p.set("depth", 1.0f, seconds));
            CHECK(dial(p, "depth") == 0.5f);
            // Stop half way, then finish.
            for (int i = 0; i < parts; ++i) p.render(h, seconds / 2 / parts, 0.0);
            CHECK(std::abs(dial(p, "depth") - 0.75f) < 0.0001f);
            for (int i = 0; i < parts + 1; ++i) p.render(h, seconds / 2 / parts, 0.0);
            CHECK(dial(p, "depth") == 1.0f);
        }
    }
    Playing p = opened(KNOBS);
    Host h;
    p.tick(h);
    CHECK(p.set("depth", 1.0f, 0.0) && dial(p, "depth") == 1.0f);
    CHECK(p.set("depth", 0.0f));
    p.render(h, 0.0, 0.0);
    CHECK(dial(p, "depth") == 1.0f);
}

TEST("before the first tick an input is simply set; out of range goes to the end; strangers and NaN are refused") {
    Playing p = opened(KNOBS);
    CHECK(p.set("depth", 0.9f) && dial(p, "depth") == 0.9f);
    CHECK(p.set("depth", 99.0f) && dial(p, "depth") == 1.0f);
    CHECK(p.set("depth", -std::numeric_limits<float>::infinity()) && dial(p, "depth") == 0.0f);
    CHECK(!p.set("depth", std::numeric_limits<float>::quiet_NaN()) && dial(p, "depth") == 0.0f);
    CHECK(!p.set("width", 1.0f) && !p.set("", 1.0f));
}

TEST("following a map sets what it names and lets go of the rest, and repeating it changes nothing") {
    Playing p = opened(KNOBS);
    p.follow({{"depth", 1.0f}, {"elsewhere", 3.0f}});
    CHECK(dial(p, "depth") == 1.0f && dial(p, "often") == 1.0f);
    Host h;
    p.tick(h);
    for (int i = 0; i < 2; ++i) {
        p.follow({});
        p.render(h, 0.5, 0.0);
    }
    CHECK(dial(p, "depth") == 0.5f);
}

TEST("a steered cut finishes before the next takes the new length") {
    Playing p = opened("pattern p for 0.167s { input cut 0.009s..0.1s = 0.05s every cut { image from theme 1 zoom 0 -> 0.6 } }");
    Host h;
    play(p, h, 3);
    p.set("cut", 0.025f, 0.0);
    CHECK(play(p, h, 7) == "still7 1000 0 300 | still7 1000 0 400 | still7 1000 0 500 | pick 1 still7 1000 0 0 | still7 1000 0 200 | still7 1000 0 400 | pick 1 still7 1000 0 0 |");
}

TEST("the odds of `sometimes` follow an input, and 0 is never") {
    Playing p = opened("pattern p for 1s { input rarity 0..9 = 0 sometimes chance 1/rarity every 0.017s for 0.017s { word from theme 1 } }");
    Host h;
    CHECK(!has(play(p, h, 10), "word"));
    p.set("rarity", 1.0f, 0.0);
    CHECK(has(play(p, h, 4), "word"));
}

// ---- saving a file while it plays ----

// Has everything that a save must carry: nested blocks, a speed-up, steps, a steered cut, counts, chance and fades.
const char* const BUSY = R"(
pattern busy for 0.8s {
  input cut 0.009s..0.08s = 0.025s
  input mood 0..1 = 0.5
  every cut { image zoom 0 -> mood anim every 3rd opacity 0.5 }
  every 0.058s after 0.025s { word chance mood }
  pattern slow for 0.1s { every 0.05s { image from theme 2 fade in 0.017s out 0.017s } }
  then pattern fast for 0.1s { every 0.025s { caption every 2nd } }
  every 0.075s -> 0.025s { image zoom 0 -> mood approach 0 opacity 0.4 }
  usually { every 0.042s { subtext } }
  sometimes chance 1/3 every 0.033s for 0.1s apart 0.067s {
    every 0.025s { caption chance [1 - mood] }
    image zoom 0 -> 0.5 -> 0 opacity 0 -> 0.5 over busy
  }
  spiral speed mood
})";

struct Dice {
    std::uint32_t x;
    std::uint32_t pick(std::uint32_t n) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        return x % n;
    }
    std::vector<std::uint32_t> cast() {
        std::vector<std::uint32_t> out;
        for (int i = 0; i < 12; ++i) out.push_back(pick(1000));
        return out;
    }
};

void steer(Playing& p, std::uint32_t x) {
    if (x % 5 == 0) p.set("mood", static_cast<float>(x % 11) / 10.0f, x % 3 * 0.05);
    if (x % 7 == 0) p.set("cut", static_cast<float>(x % 9) / 100.0f, x % 2 * 0.05);
}

void save(Playing& p, std::string_view source) {
    Playing next = opened(source);
    p.swap(next);
}

TEST("saving the same source changes nothing, at any moment") {
    for (std::uint32_t seed = 1; seed <= 40; ++seed) {
        Playing a = opened(BUSY), b = opened(BUSY);
        Host ha, hb;
        Dice d{seed * 7919};
        for (std::uint32_t i = 0; i < 250; ++i) {
            ha.current = hb.current = {i + 1, 1, 1};
            ha.rolls = hb.rolls = d.cast();
            const std::uint32_t hand = d.pick(100'000);
            steer(a, hand);
            steer(b, hand);
            if (i % (seed + 1) == seed) save(b, BUSY);
            CHECK(play(a, ha, 1) == play(b, hb, 1));
            CHECK(ha.rolls.size() == hb.rolls.size() && a.done() == b.done());
        }
    }
}

TEST("editing how something looks moves nothing else") {
    Playing p = opened("pattern p for 0.533s { every 0.133s { image from theme 1 zoom 0 -> 0.4 } every 0.067s { word from theme 1 } }");
    Host h;
    play(p, h, 20);
    h.current = {9, 1, 1};
    save(p, "pattern p for 0.533s { every 0.133s { image from theme 1 zoom 0 -> 0.8 } every 0.267s { caption from theme 1 } every 0.067s { word from theme 1 } spiral }");
    CHECK(p.position() == 20);
    // The same picture at the same point of its cut, and the word still there. The new caption waits for its own cut.
    CHECK(play(p, h, 1) == "still7 1000 0 200 word turn 1000 spiral |");
    CHECK(!has(play(p, h, 11), "caption") && has(play(p, h, 1), "choose caption 1"));
}

TEST("pictures survive a rename, a wrapper and a new neighbour") {
    for (const char* after : {"pattern q for 0.533s { every 0.133s { image } }", "pattern p for 1.6s { every 0.133s { image } }",
                              "pattern p for 0.533s { every 0.133s after 0.033s { image } every 0.075s { image opacity 0.5 } }",
                              "pattern p for 0.533s { every 0.133s { image every 0.033s { word } } }",
                              "pattern p for 0.533s { every 0.133s { word show 0..0.5 } every 0.133s { image opacity 0.5 } }",
                              "pattern p for 0.533s { every 0.133s { image from theme 2 anim } }"}) {
        Playing p = opened("pattern p for 0.533s { every 0.133s { image } }");
        Host h;
        play(p, h, 5);
        save(p, after);
        std::vector<std::uint64_t> held;
        p.held(held);
        // Only a block that is now another one has to wait for its cut.
        CHECK((held == std::vector<std::uint64_t>{7}) || has(after, "word show"));
    }
}

TEST("of two pictures in a block, each keeps its own when they are edited") {
    struct Two final : Host {
        core::Picture get_image(bool second) override { return {second ? 2u : 1u, 1, 1}; }
    } t;
    Playing p = opened("pattern p for 0.2s { every 0.1s { image from theme 1 image from theme 2 opacity 0.5 } }");
    p.tick(t);
    save(p, "pattern p for 0.2s { every 0.1s { word image from theme 2 opacity 0.5 image from theme 1 opacity 0.4 } }");
    p.render(t, 0.0, 0.0);
    CHECK(t.log == "still2 500 0 0 still1 400 0 0");
}

TEST("a shorter version that is already over ends the cycle") {
    Playing p = opened("pattern p for 0.533s { every 0.133s { image from theme 1 } }");
    Host h;
    play(p, h, 40);
    save(p, "pattern p for 0.267s { every 0.133s { image from theme 1 } }");
    CHECK(p.done() && p.position() == 32);
    CHECK(has(play(p, h, 1), "pick 1") && p.position() == 1);
}

TEST("inputs keep their value across a save, and new defaults are glided to") {
    Playing p = opened("pattern p for 1s { input a 0..1 = 0.2 input b 0..1 = 0.2 input c 0..1 = 0.9 spiral speed [a + b + c] }");
    Host h;
    p.tick(h);
    p.set("a", 0.8f);
    p.render(h, 0.5, 0.0);
    const float half = dial(p, "a");
    save(p, "pattern p for 1s { input b 0..1 = 0.6 input a 0..1 = 0.1 input c 0..0.5 = 0.5 input d 0..9 = 4 spiral speed [a + b + c + d] }");
    // What is no longer allowed goes to the end of its range at once: beyond it a picture could be gone.
    CHECK(dial(p, "a") == half && dial(p, "b") == 0.2f && dial(p, "c") == 0.5f && dial(p, "d") == 4.0f);
    p.render(h, 1.0, 0.0);
    CHECK(dial(p, "a") == 0.8f && dial(p, "b") == 0.6f);
}

// Whole statements, so that most sources made of them are patterns.
const char* const LINES[] = {
    "every n { image opacity 0.5 zoom m }", "every 0.05s { image opacity m anim every 2nd }", "every 0.042s after 0.017s { word chance m }",
    "image fade in 0.02s out 0.02s", "pattern a for 0.1s { every n { image opacity 0.3 } }",
    "pattern a for 0.05s { every 0.017s { image opacity 0.5 } } then pattern b for 0.15s { every 0.025s { word } }",
    "every 0.042s -> 0.017s { image opacity 0.5 zoom 0 -> m }", "every 0.017s -> 0.05s -> 0.017s ease early { word show 0..0.5 }",
    "usually { every 0.025s { caption } } sometimes chance 0.5 every 0.017s for 0.05s apart 0.017s { image opacity 0.5 every n { word } }",
    "sometimes chance m every 0.025s for 0.1s { every 0.05s -> 0.01s { subtext } }",
    "every 0.1s { usually { word } sometimes chance 1/2 every 0.01s for 0.03s { caption } }",
    "every 0.1s { every 0.05s after 0.025s { every 0.02s { caption chance m } } }", "subtext every 2nd"};

string random_source(Dice& t) {
    string s = "pattern p for 0." + std::to_string(2 * (1 + t.pick(4))) + "s { input n 0.01s..0.05s = 0.0" + std::to_string(1 + t.pick(5)) + "s input m 0..1 = 0.5 ";
    for (std::uint32_t i = t.pick(5); i > 0; --i) s += string(LINES[t.pick(13)]) + " ";
    return s + "every n { word } spiral speed m }";
}

TEST("no edit, value or moment goes wrong, and every round keeps its length") {
    int played = 0;
    for (std::uint32_t seed = 1; seed <= 1500; ++seed) {
        Dice t{seed * 7919};
        lang::Error why;
        auto p = Playing::open(random_source(t), why);
        if (!p) continue;
        ++played;
        Host h;
        std::uint32_t shown = 0;
        for (int i = 0; i < 150; ++i) {
            switch (t.pick(12)) {
            case 0:
                if (auto next = Playing::open(random_source(t), why)) {
                    p->swap(*next);
                    shown = std::min(shown, p->length());
                }
                break;
            case 1: p->set("n", static_cast<float>(t.pick(6)) / 100.0f, 0.05); break;
            case 2: p->set("m", static_cast<float>(t.pick(3)) / 2.0f); break;
            case 3: p->restart(); break;
            default: break;
            }
            if (p->position() == 0) shown = 0;
            h.rolls = t.cast();
            h.log.clear();
            p->tick(h);
            p->render(h, 1.0 / 60.0, 0.0);
            shown = shown == p->length() ? 1 : shown + 1;
            CHECK(p->position() == shown && p->done() == (shown == p->length()));
        }
    }
    CHECK(played == 1500);
}

// Says nothing and remembers the extremes.
struct Mute final : core::Host {
    core::Rng rng{1};
    double sum = 0.0;
    float least = 1.0f, most = 0.0f;
    std::uint64_t n = 0;
    core::Picture get_image(bool) override { return {++n, 1, 1}; }
    void change_film(bool) override {}
    void change_title(bool) override {}
    void change_rows(bool) override {}
    void change_caption(bool) override {}
    std::uint32_t random(std::uint32_t k) override { return static_cast<std::uint32_t>(rng.below(k)); }
    void turn_spiral(float a) override { sum += a; }
    void draw_picture(core::Anim, core::Picture, float alpha, float origin, float zoom, core::Slot) override {
        sum += alpha + origin + zoom;
        least = std::min(least, alpha);
        most = std::max(most, alpha);
    }
    void draw_title(const core::draw::Title&) override {}
    void draw_rows(const core::draw::Subtext&) override {}
    void draw_caption(float, float) override {}
    void draw_spiral() override {}
};

TEST("steering, ticking and drawing allocate nothing, nor does taking over from an edit that was prepared") {
    Playing p = opened(BUSY);
    Mute h;
    for (int round = 0; round < 5; ++round) {
        Playing next = opened(BUSY);
        next.prepare(p.script());
        const std::size_t before = check::allocations();
        for (int i = 0; i < 300; ++i) {
            p.set("mood", i % 50 < 25 ? 1.0f : 0.0f);
            p.tick(h);
            p.render(h, 1.0 / 120.0, 0.0);
        }
        p.swap(next);
        CHECK(check::allocations() == before);
    }
    CHECK(h.sum > 0.0);
}

TEST("every built-in can be steered to the ends of its ranges, by names they share") {
    for (const lang::Builtin& b : lang::BUILTINS) {
        Playing p = opened(b.source);
        for (const char* name : {"depth", "words", "swirl"}) CHECK(dial(p, name) >= 0.0f);
        for (const bool high : {false, true}) {
            for (const core::Dial& d : p.inputs()) CHECK(p.set(d.name, high ? d.high : d.low, 0.0));
            Mute h;
            for (std::uint32_t i = p.length(); i > 0; --i) {
                p.tick(h);
                p.render(h, 1.0 / 60.0, 0.0);
            }
            CHECK(p.done() && std::isfinite(h.sum) && h.least >= 0.0f && h.most <= 1.00001f);
        }
    }
}

}  // namespace
