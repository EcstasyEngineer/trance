// The rules of a show, one by one, against a scripted bank. After blood/engine/*_tests.blood.
#include "engine/engine.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <string>

#include "engine/tests/check.h"

namespace {

using core::Show;
using core::u32;
using engine::Engine;
using engine::Entry;
using std::string;
using Texts = std::function<string(u32)>;

// Themes are numbered from 1. A picture's id is its theme times 1000 and a count, or 900 and up for a film's frames.
struct Script final : core::Bank {
    std::uint64_t side[2] = {1, 2};
    // The theme whose film each side shows, until the next cut.
    std::uint64_t film[2] = {1, 2};
    bool films = false;
    // The next theme is loaded.
    bool ready = true;
    std::uint64_t themes = 3, cuts = 0, ticks = 0, changes = 0, phrases = 0, said = 0;
    std::vector<string> say;

    core::Picture image(bool second) override {
        ++cuts;
        return {side[second] * 1000 + cuts % 900, 4, 3};
    }
    void change_film(bool second) override { film[second] = side[second]; }
    core::Picture frame(core::Picture picture, bool second, bool moves) override {
        return moves && films ? core::Picture{film[second] * 1000 + 900 + ticks / 4 % 100, 4, 3} : picture;
    }
    void phrase(bool, core::Use use, string& out) override {
        if (!say.empty()) {
            said += use == core::Use::Title;
            out += say[(std::max<std::uint64_t>(said, 1) - 1) % say.size()];
            return;
        }
        out += ++phrases % 2 == 0 ? "sinking\nslowly down" : "a long and winding phrase that never quite comes to its end";
    }
    void font(string& out) override { out += side[0] % 2 == 1 ? "C:/some/folder/of/fonts/one.ttf" : "C:/some/folder/of/fonts/two.ttf"; }
    core::Turned change_themes() override {
        if (themes < 3) return core::Turned::Alone;
        if (!ready) return core::Turned::Loading;
        side[0] = std::exchange(side[1], side[1] % themes + 1);
        ++changes;
        return core::Turned::Changed;
    }
    void tick() override { ++ticks; }
};

Entry entry(u32 id, u32 weight, u32 rev = 1) { return {id, rev, weight, "p" + std::to_string(id)}; }

// A pattern of `ticks`, with one picture.
string short_one(const string& name, u32 ticks) { return "pattern " + name + " for " + std::to_string(ticks / 120.0) + "s { image from theme 1 }"; }
string ten(u32 id) { return short_one("p" + std::to_string(id), 10); }

// The eight built-ins.
std::vector<Entry> all() {
    std::vector<Entry> out;
    for (u32 i = 0; i < 8; ++i) out.push_back(entry(i, 1));
    return out;
}
string text_of(u32 id) { return string(lang::BUILTINS[id].source); }

struct Player {
    Script bank;
    Engine e;
    Texts texts;
    u32 fps;

    Player(const Show& show, std::vector<Entry> entries, Texts source, std::uint64_t seed, std::vector<string> say = {})
        : e(bank, seed), texts(std::move(source)), fps(show.fps) {
        bank.say = std::move(say);
        e.apply(show);
        e.patterns(std::move(entries));
        serve();
        e.frame(0);
    }
    // Opens what is wanted at once.
    void serve() {
        while (auto o = e.order()) hand(engine::open(*o, texts(*o->pattern)));
    }
    void hand(engine::Opened o) { e.take(o); }
    void play(const string& source) { hand(engine::open(e.play(), source)); }
    // One frame of exactly one tick.
    void one() {
        CHECK(e.film({fps, 1}) == 1);
        serve();
    }
    void ticks(int n) {
        for (int i = 0; i < n; ++i) one();
    }
    const core::draw::Picture& shown() const { return std::get<core::draw::Picture>(e.scene().commands.at(0)); }
    float input(std::string_view name) const {
        for (const core::Dial& d : e.inputs()) {
            if (d.name == name) return d.now;
        }
        return -1.0f;
    }
};

string text(const core::Frame& f) {
    string out = f.title + "/" + f.caption + "/" + f.font;
    const auto add = [&](auto... xs) { ((out += " " + std::to_string(xs)), ...); };
    for (const core::Command& c : f.commands) {
        if (const auto* p = std::get_if<core::draw::Picture>(&c)) add(p->picture.id, p->alpha, p->origin, p->zoom);
        if (const auto* s = std::get_if<core::draw::Spiral>(&c)) add(s->phase, s->width, s->kind);
        add(c.index());
    }
    return out;
}

TEST("a pattern stays for another round as it should") {
    // Of 2048 ticks: half the time, or drawn again. Of 1024: only when drawn again. At 60 ticks a second everything lasts twice as long.
    struct Case {
        u32 ticks, fps;
        double stays;
    };
    for (const Case& x : {Case{2048, 120, 0.5}, {1024, 120, 0.0}, {1024, 60, 0.5}, {4096, 120, 0.75}, {2048, 240, 0.0}}) {
        Show s;
        s.fps = x.fps;
        Player p(s, {entry(1, 1), entry(2, 3)}, [&](u32 id) { return short_one("p" + std::to_string(id), x.ticks); }, 7);
        std::map<string, std::pair<int, int>> rounds;
        string was;
        for (int i = 0; i < 3000; ++i) {
            p.serve();
            p.e.film({1, x.ticks / x.fps});
            if (x.ticks % x.fps) p.e.film({x.fps, x.ticks % x.fps});
            p.serve();
            const string now(p.e.pattern());
            CHECK(p.e.position() == x.ticks);
            if (!was.empty()) {
                ++rounds[was].first;
                rounds[was].second += now == was;
            }
            was = now;
        }
        for (const auto& [name, share] : {std::pair{"p1", 0.25}, {"p2", 0.75}}) {
            const double want = x.stays + (1.0 - x.stays) * share;
            CHECK(std::abs(double(rounds[name].second) / rounds[name].first - want) < 0.06);
        }
    }
}

TEST("a pattern that is off is never drawn, and the one on screen plays out") {
    Player p({}, {entry(1, 1), entry(2, 0)}, ten, 1);
    for (int i = 0; i < 100; ++i) {
        p.one();
        CHECK(p.e.pattern() == "p1");
    }
    while (p.e.position() != 4) p.one();
    p.e.patterns({entry(1, 0), entry(2, 1)});
    p.serve();
    for (u32 i = 5; i < 11; ++i) {
        p.one();
        CHECK(p.e.pattern() == "p1" && p.e.position() == i);
    }
    p.one();
    CHECK(p.e.pattern() == "p2" && p.e.position() == 1);
    // With everything off, what plays goes on.
    p.e.patterns({entry(1, 0), entry(2, 0)});
    p.ticks(40);
    CHECK(p.e.pattern() == "p2" && p.e.position() == 1);
}

TEST("a pattern that was drawn comes on without a gap, and one that comes late waits for the end of a round") {
    Player p({}, {entry(1, 1), entry(2, 0)}, ten, 1);
    p.one();
    p.e.patterns({entry(1, 0), entry(2, 1)});
    const auto o = p.e.order();
    CHECK(o && o->pattern == 2u && !p.e.order());
    // Not opened in time: p1 goes round again.
    for (int i = 0; i < 14; ++i) p.e.film({120, 1});
    CHECK(p.e.pattern() == "p1" && p.e.position() == 5);
    p.hand(engine::open(*o, ten(2)));
    for (int i = 0; i < 5; ++i) p.e.film({120, 1});
    CHECK(p.e.pattern() == "p1" && p.e.position() == 10);
    p.e.film({120, 1});
    CHECK(p.e.pattern() == "p2" && p.e.position() == 1);
}

TEST("play cuts in and holds, release cuts in again, and a mistake changes nothing") {
    Player p({}, {entry(1, 1)}, ten, 1);
    p.ticks(3);
    engine::Opened bad = engine::open(p.e.play(), "pattern x for 1s {");
    CHECK(!bad.pattern && !bad.why.message.empty());
    p.e.take(bad);
    p.one();
    CHECK(p.e.pattern() == "p1" && p.e.position() == 4 && !p.e.holding());
    p.play(short_one("mine", 6));
    for (u32 i = 0; i < 20; ++i) {
        p.one();
        CHECK(p.e.pattern() == "mine" && p.e.holding() && p.e.position() == i % 6 + 1);
    }
    // Another over it.
    p.play(short_one("other", 6));
    p.one();
    CHECK(p.e.pattern() == "other" && p.e.position() == 1);
    p.e.release();
    p.serve();
    p.one();
    CHECK(p.e.pattern() == "p1" && p.e.position() == 1 && !p.e.holding());
}

TEST("what was asked for before a release, or before another play, never comes on") {
    Player p({}, {entry(1, 1)}, ten, 1);
    const auto first = p.e.play();
    const auto second = p.e.play();
    p.hand(engine::open(second, short_one("second", 6)));
    p.one();
    p.hand(engine::open(first, short_one("first", 6)));
    p.one();
    CHECK(p.e.pattern() == "second" && p.e.position() == 2);
    const auto third = p.e.play();
    p.e.release();
    p.serve();
    p.hand(engine::open(third, short_one("third", 6)));
    for (int i = 0; i < 30; ++i) {
        p.one();
        CHECK(p.e.pattern() == "p1");
    }
}

TEST("an edit changes the pattern where it is without allocating, and only the latest counts") {
    Player p({}, {entry(1, 1)}, ten, 1);
    p.ticks(4);
    const core::Picture was = p.shown().picture;
    p.e.patterns({entry(1, 1, 2)});
    const auto old = p.e.order();
    p.e.patterns({entry(1, 1, 3)});
    const auto fresh = p.e.order();
    CHECK(old && fresh);
    engine::Opened a = engine::open(*fresh, "pattern p1 for 0.1667s { image from theme 1 opacity 0.5 }");
    engine::Opened b = engine::open(*old, "pattern p1 for 0.1667s { image from theme 1 opacity 0.25 }");
    const std::size_t before = check::allocations();
    p.e.take(a);
    p.e.take(b);
    p.e.film({120, 1});
    CHECK(check::allocations() == before);
    CHECK(p.e.position() == 5 && p.shown().picture == was && p.shown().alpha == 0.5f);
    // What it was before is handed back, to be thrown away elsewhere.
    CHECK(a.pattern && a.pattern->length() == 10);
}

TEST("a pattern that cannot be opened is left out until it changes") {
    const Texts broken = [](u32 id) { return id == 1 ? ten(1) : string("nonsense"); };
    Player p({}, {entry(1, 1), entry(2, 100)}, broken, 3);
    p.ticks(50);
    CHECK(p.e.pattern() == "p1");
    p.texts = ten;
    p.e.patterns({entry(1, 1), entry(2, 100, 2)});
    p.serve();
    p.ticks(11);
    CHECK(p.e.pattern() == "p2");
}

TEST("a pattern whose file is gone plays out and does not return") {
    Player p({}, {entry(1, 1), entry(2, 0)}, ten, 1);
    p.ticks(3);
    p.e.patterns({entry(2, 1)});
    p.serve();
    p.ticks(7);
    CHECK(p.e.pattern() == "p1" && p.e.position() == 10);
    for (int i = 0; i < 30; ++i) {
        p.one();
        CHECK(p.e.pattern() == "p2");
    }
}

TEST("pausing and hiding hold everything, and the time does not come back") {
    for (const bool hide : {false, true}) {
        Player p({}, all(), text_of, 5);
        for (int i = 0; i < 300; ++i) {
            p.e.frame(16'666'667);
            p.serve();
        }
        const u32 at = p.e.position();
        const auto ticks = p.bank.ticks;
        const string shown = text(p.e.scene());
        Show off;
        off.paused = !hide;
        if (hide) off.screen = core::Screen::Hidden;
        p.e.apply(off);
        p.e.next_themes();
        for (int i = 0; i < 100; ++i) CHECK(p.e.frame(100'000'000) == 0);
        CHECK(p.e.position() == at && p.bank.ticks == ticks && text(p.e.scene()) == shown && p.bank.changes == 0);
        p.e.apply({});
        // The first frame covers time that was paused.
        CHECK(p.e.frame(100'000'000) == 0);
        CHECK(p.e.frame(16'666'667) == 2);
        CHECK(p.bank.ticks == ticks + 2 && p.bank.changes == 1);
    }
}

TEST("after a long stop at most a quarter of a second is made up for") {
    Player p({}, all(), text_of, 5);
    for (int i = 0; i < 100; ++i) p.e.frame(16'666'667);
    CHECK(p.e.frame(3'600'000'000'000) == 30);
}

// ---- themes ----

TEST("themes change by time, to the tick") {
    for (const auto& [fps, seconds] : {std::pair{120u, 20.0}, {60u, 20.0}, {90u, 0.5}, {7u, 3.0}, {240u, 1.0 / 3.0}}) {
        Show s;
        s.fps = fps;
        s.theme_seconds = static_cast<float>(seconds);
        Player p(s, {entry(1, 1)}, ten, 1);
        const auto every = static_cast<std::uint64_t>(std::round(fps * seconds));
        for (std::uint64_t i = 1; i < every * 3 + 2; ++i) {
            p.one();
            CHECK(p.bank.changes == (i - 1) / every);
        }
    }
}

TEST("themes change by chance only as a pattern starts again, and not at all when off") {
    Show s;
    s.theme_change = core::Turn::Chance;
    Player p(s, {entry(1, 1)}, ten, 1);
    std::uint64_t was = 0;
    for (int i = 0; i < 40'000; ++i) {
        p.one();
        if (p.bank.changes != was) CHECK(p.e.position() == 1);
        was = p.bank.changes;
    }
    CHECK(was > 900 && was < 1100);
    s.theme_change = core::Turn::Off;
    p.e.apply(s);
    p.ticks(5000);
    CHECK(p.bank.changes == was);
}

TEST("the next themes come when asked for in every mode, once, as soon as they are loaded") {
    for (const core::Turn mode : {core::Turn::Time, core::Turn::Chance, core::Turn::Off}) {
        Show s;
        s.theme_change = mode;
        s.theme_chance = 0.0f;
        Player p(s, {entry(1, 1)}, ten, 1);
        p.bank.ready = false;
        p.e.next_themes();
        p.ticks(500);
        CHECK(p.bank.changes == 0 && p.e.loading());
        p.bank.ready = true;
        p.ticks(500);
        CHECK(p.bank.changes == 1 && !p.e.loading());
    }
}

struct Look {
    string font, small;
    u32 kind = 0, width = 0;
    bool operator==(const Look&) const = default;
};
Look look(const Engine& e) {
    Look l{e.scene().font, e.scene().small_font};
    for (const core::Command& c : e.scene().commands) {
        if (const auto* s = std::get_if<core::draw::Spiral>(&c)) l.kind = s->kind, l.width = s->width;
    }
    return l;
}
string spiral(u32) { return "pattern s for 0.5s { image spiral }"; }

TEST("with nothing to change to, a request is over and the look stays") {
    Show s;
    s.theme_seconds = 0.1f;
    Player p(s, {entry(1, 1)}, spiral, 1);
    p.bank.themes = 1;
    p.one();
    const Look was = look(p.e);
    p.e.next_themes();
    for (int i = 0; i < 500; ++i) {
        p.one();
        CHECK(look(p.e) == was && !p.e.loading());
    }
}

TEST("a picture and its film stay until their own next cut when themes change") {
    Show s;
    s.theme_change = core::Turn::Off;
    Player p(s, {entry(1, 1)}, [](u32) { return string("pattern p for 0.5s { image from theme 1 anim }"); }, 1);
    p.bank.films = true;
    for (int i = 0; i < 10; ++i) p.e.film({120, 1});
    p.e.next_themes();
    for (int i = 11; i < 80; ++i) {
        p.e.film({120, 1});
        CHECK(p.bank.changes == 1);
        CHECK(p.shown().picture.id / 1000 == (i <= 60 ? 1u : 2u));
    }
}

TEST("fonts and the spiral's shape change with the themes and at no other time") {
    Show s;
    s.theme_change = core::Turn::Off;
    Player p(s, {entry(1, 1)}, spiral, 9);
    p.ticks(5);
    Look was = look(p.e);
    CHECK(!was.font.empty() && !was.small.empty());
    for (int i = 0; i < 20'000; ++i) {
        p.one();
        CHECK(look(p.e) == was);
    }
    int fonts = 0, small = 0, shapes = 0;
    for (int i = 0; i < 4000; ++i) {
        p.e.next_themes();
        p.one();
        const Look now = look(p.e);
        fonts += now.font != was.font;
        small += now.small != was.small;
        shapes += now.kind != was.kind || now.width != was.width;
        was = now;
    }
    // Themes 1, 2 and 3 have two fonts between them; a new spiral can be the one before, one time in 42.
    CHECK(fonts > 300 && fonts < 700 && small > 300 && small < 700 && shapes > 2800 && shapes < 3050);
}

// ---- words ----

string words(u32) { return "pattern p for 0.1s { every 0.05s { word } every 0.1s { caption subtext } }"; }

TEST("a title says its phrase word by word, and other words are on one line") {
    Player p({}, {entry(1, 1)}, words, 1);
    string said;
    std::string last;
    for (int i = 0; i < 200; ++i) {
        p.e.film({20, 1});
        const core::Frame& f = p.e.scene();
        if (f.title != last) said += f.title + " ";
        last = f.title;
        CHECK(f.title.find_first_of(" \n") == string::npos);
        CHECK(!f.caption.empty() && f.caption.find('\n') == string::npos && f.rows.size() == 16);
        for (const string& r : f.rows) CHECK(!r.empty() && r.find('\n') == string::npos);
    }
    CHECK(said.find("sinking slowly down") != string::npos || said.find("a long and winding phrase that never quite comes to its end") != string::npos);
}

TEST("words that the show pins are shown whole and in turn, and captions repeat them") {
    Show s;
    s.words.say = {"let go", "and\nbreathe"};
    Player p(s, {entry(1, 1)}, words, 1, s.words.say);
    for (int i = 0; i < 10; ++i) {
        p.e.film({20, 1});
        CHECK(p.e.scene().title == s.words.say[i % 2] && p.e.scene().rows.size() == 1);
        CHECK(p.e.scene().caption == "let go");
    }
    // And back to sixteen rows without a trace.
    s.words.say.clear();
    p.bank.say.clear();
    p.e.apply(s);
    for (int i = 0; i < 4; ++i) p.e.film({20, 1});
    CHECK(p.e.scene().rows.size() == 16);
}

TEST("a stamp goes up whenever its text or font is another") {
    Show s;
    s.theme_seconds = 0.1f;
    Player p(s, all(), text_of, 2);
    core::Frame was = p.e.scene();
    for (int i = 0; i < 20'000; ++i) {
        p.one();
        const core::Frame& f = p.e.scene();
        CHECK((f.title == was.title && f.font == was.font) || f.title_stamp > was.title_stamp);
        CHECK((f.caption == was.caption && f.small_font == was.small_font) || f.caption_stamp > was.caption_stamp);
        CHECK((f.rows == was.rows && f.small_font == was.small_font) || f.rows_stamp > was.rows_stamp);
        was = f;
    }
}

// ---- inputs and settings ----

string steered(u32 id) {
    const string n = std::to_string(id);
    return "pattern p" + n + " for 0.5s { input depth 0..1 = 0." + n + " input own" + n + " 0..1 = 0.5 every 0.1s { image zoom 0 -> depth opacity own" + n + " } }";
}

TEST("an input glides through a change of pattern and an edit, and arrives when it was told to") {
    Player p({}, {entry(1, 1), entry(2, 0)}, steered, 1);
    for (int i = 0; i < 30; ++i) p.e.film({120, 1});
    Show s;
    s.inputs = {{"depth", 0.9f}};
    p.e.apply(s, 2.0f);
    p.e.patterns({entry(1, 0), entry(2, 1)});
    p.serve();
    for (int i = 1; i <= 300; ++i) {
        p.e.film({120, 1});
        if (i == 60) {
            CHECK(p.e.pattern() == "p2");
            p.e.patterns({entry(1, 0), entry(2, 1, 2)});
            p.serve();
        }
        // The frame a pattern starts in, it has moved already.
        CHECK(std::abs(p.input("depth") - (0.1f + 0.8f * std::min(i, 240) / 240.0f)) < 0.001f);
    }
    // Let go, it returns to what the pattern has.
    p.e.apply({}, 0.0f);
    CHECK(p.input("depth") == 0.2f);
}

TEST("a change of one setting starts nothing else again") {
    Player plain({}, all(), text_of, 4), changed({}, all(), text_of, 4);
    for (int i = 0; i < 6000; ++i) {
        // Nothing of this is for the engine, or it changes no pixel yet.
        if (i % 50 == 0) {
            Show s;
            s.opacity = i % 100 == 0 ? 0.5f : 0.1f;
            s.zoom = 0.3f;
            s.theme_chance = 0.9f;
            s.sound.mute = i % 100 == 0;
            changed.e.apply(s);
        }
        plain.one();
        changed.one();
        CHECK(text(plain.e.scene()) == text(changed.e.scene()));
    }
}

TEST("how to draw it comes from the show's colours and zoom") {
    Show show;
    show.zoom = 0.25f;
    show.spiral.a = "#ff000080";
    show.spiral.b = "#00FF00";
    show.words.colour = "red";
    const engine::Style s = engine::style(show);
    CHECK(s.zoom == 0.25f && (s.spiral_a == engine::Colour{1, 0, 0, 128.0f / 255.0f}));
    CHECK((s.spiral_b == engine::Colour{0, 1, 0, 1}) && s.words == engine::Colour{});
}

// ---- a whole show ----

TEST("the same seed and settings give the same film") {
    for (std::uint64_t seed : {1, 77, 123456}) {
        Show s;
        s.theme_seconds = 3.0f;
        Player a(s, all(), text_of, seed), b(s, all(), text_of, seed), other(s, all(), text_of, seed + 1);
        bool differs = false;
        for (int i = 0; i < 6000; ++i) {
            for (Player* p : {&a, &b, &other}) {
                p->e.film({30, 1});
                p->serve();
            }
            const string shown = text(a.e.scene());
            CHECK(shown == text(b.e.scene()));
            differs |= shown != text(other.e.scene());
        }
        CHECK(differs);
    }
}

TEST("a window shows the content of the film, tick for tick") {
    Player window({}, all(), text_of, 11), film({}, all(), text_of, 11);
    std::uint64_t ticks = 0;
    for (int i = 0; i < 40'000; ++i) {
        // 144 Hz with jitter.
        ticks += window.e.frame(i % 2 == 0 ? 6'800'000 : 7'088'889);
        window.serve();
        while (film.bank.ticks < ticks) film.one();
        CHECK(window.e.pattern() == film.e.pattern() && window.e.scene().title == film.e.scene().title && window.bank.cuts == film.bank.cuts);
        if (film.bank.ticks > 0) CHECK(window.e.position() == film.e.position());
    }
    CHECK(ticks > 33'000);
}

TEST("a film gets every tick, also at 29.97 pictures a second") {
    Player p({}, all(), text_of, 1);
    std::uint64_t ticks = 0;
    for (int i = 0; i < 30'000; ++i) {
        const u32 n = p.e.film({30'000, 1001});
        CHECK(n == 4 || n == 5);
        ticks += n;
    }
    // The first picture waits for a whole tick only where there is less than one.
    CHECK(ticks == 1001 * 120);
}

TEST("a film's first picture shows something, however many pictures there are to a tick") {
    for (const auto& [fps, rate] : {std::pair{1u, 120u}, {90u, 120u}, {120u, 144u}, {120u, 120u}, {240u, 120u}}) {
        Show s;
        s.fps = fps;
        Script bank;
        Engine e(bank, 1);
        e.apply(s);
        e.patterns({entry(1, 1)});
        while (auto o = e.order()) {
            engine::Opened done = engine::open(*o, ten(1));
            e.take(done);
        }
        u32 ticks = e.film({rate, 1});
        CHECK(ticks >= 1 && !e.scene().commands.empty());
        // And it goes at the show's speed from there.
        for (u32 i = 1; i < rate; ++i) ticks += e.film({rate, 1});
        CHECK(ticks == fps || ticks == fps + 1);
        for (u32 i = 0; i < rate; ++i) ticks += e.film({rate, 1});
        CHECK(ticks == 2 * fps || ticks == 2 * fps + 1);
    }
}

TEST("steps that are not on screen let go of pictures that there is no room for, and of no others") {
    string text = "pattern long for 3.1s { pattern a for 0.1s { image from theme 1 }";
    for (int i = 0; i < 30; ++i) text += " then pattern b" + std::to_string(i) + " for 0.1s { image from theme 1 }";
    text += " }";
    Player p({}, {entry(1, 1)}, [&](u32) { return text; }, 1);
    p.ticks(200);
    std::vector<std::uint64_t> ids;
    p.e.held(ids);
    CHECK(ids.size() > 10 && p.e.scene().commands.size() == 1);
    const std::uint64_t on = p.shown().picture.id;
    const std::uint64_t kept = *std::find_if(ids.begin(), ids.end(), [&](auto x) { return x != on; });
    std::erase(ids, kept);
    p.e.forget(ids);
    ids.clear();
    p.e.held(ids);
    CHECK(std::count(ids.begin(), ids.end(), on) > 0 && std::count(ids.begin(), ids.end(), kept) == 1);
    CHECK(std::all_of(ids.begin(), ids.end(), [&](auto x) { return x == on || x == kept; }));
}

TEST("no frame of a quarter of an hour allocates, from the first on, whatever happens in the show") {
    Show s;
    s.theme_seconds = 5.0f;
    Player p(s, all(), text_of, 3);
    p.bank.films = true;
    std::size_t most = 0;
    u32 rev = 1;
    for (int i = 0; i < 54'000; ++i) {
        // From a remote, now and then; that may allocate.
        if (i % 700 == 0) {
            s.inputs = {{"depth", i % 1400 == 0 ? 0.2f : 0.8f}};
            p.e.apply(s, 3.0f);
        }
        if (i % 1100 == 0) {
            auto list = all();
            for (Entry& e : list) e.rev = ++rev;
            p.e.patterns(list);
        }
        if (i % 5000 == 4000) p.play(text_of(i / 5000 % 8));
        if (i % 5000 == 4500) p.e.release();
        std::vector<engine::Opened> done;
        while (auto o = p.e.order()) done.push_back(engine::open(*o, text_of(*o->pattern)));
        const std::size_t before = check::allocations();
        for (engine::Opened& o : done) p.e.take(o);
        p.e.frame(16'666'667);
        most = std::max(most, check::allocations() - before);
    }
    CHECK(most == 0);
}

TEST("a picture comes closer evenly in a film of 25 pictures a second") {
    Player p({}, {entry(1, 1)}, [](u32) { return string("pattern p1 for 4s { image from theme 1 zoom 0 -> 0.8 }"); }, 1);
    p.e.film({25, 1});
    float last = p.shown().zoom;
    for (int i = 0; i < 90; ++i) {
        p.e.film({25, 1});
        CHECK(std::abs(p.shown().zoom - last - 0.8f / 100.0f) < 1.0e-5f);
        last = p.shown().zoom;
    }
}

// ---- in any order ----

// Ticks, pauses, edits, plays, themes and settings in every order that a long walk comes across. What is asked to be opened lies with a
// helper that may take as long as it likes and hand things back in any order, with the text as it was when the order went out. After each
// step the engine is held against a list of what must be so, kept apart from it.
TEST("in any order of ticks, pauses, edits, plays, late themes and patterns switched on and off, a show keeps its rules") {
    // The name of a pattern says its version, so that what is on screen can be told from outside. An edit changes its length, and adds a
    // line or takes it away.
    const auto source = [](const string& name) {
        const int ticks = name.starts_with("one") ? 2 + (name[4] - '0') % 2 : name == "two" ? 3 : 2;
        return "pattern " + name + " for " + std::to_string(ticks / 120.0) + "s { image from theme 1 " + (ticks == 3 ? "" : "every 0.0084s { image from theme 2 opacity 0.5 }") + " }";
    };
    struct Sent {
        engine::Order order;
        string name;
        int play = -1;
    };
    for (std::uint64_t seed = 1; seed <= 40; ++seed) {
        core::Rng dice(seed * 1000);
        Script bank;
        Engine e(bank, seed);
        std::vector<Sent> sent;
        u32 rev = 0;
        bool on[2] = {true, true}, paused = false, hidden = false, asked = false;
        core::Turn mode = core::Turn::Time;
        int wanted = -1, held = -1, age = 0, plays = 0;
        u32 length = 0;
        const auto told = [&] {
            Show s;
            s.paused = paused;
            if (hidden) s.screen = core::Screen::Hidden;
            s.theme_change = mode;
            s.theme_seconds = 0.025f;
            s.theme_chance = 0.5f;
            e.apply(s);
        };
        // Entries without a name of their own: `pattern()` then falls back to nothing, so the name comes from the entry.
        const auto list = [&] { e.patterns({{0, rev, on[0], "one"}, {1, 0, on[1], "two"}}); };
        const auto lengths = [&](const string& name) { return name.empty() || name.starts_with("one") ? 0u : name.starts_with("two") ? 3u : 2u; };
        told();
        list();
        for (int step = 0; step < 20'000; ++step) {
            while (auto o = e.order()) sent.push_back({*o, *o->pattern == 0 ? "one_" + std::to_string(rev % 4) : "two"});
            const string was(e.pattern());
            const u32 at = e.position();
            const auto ticks = bank.ticks, changes = bank.changes, cuts = bank.cuts;
            std::vector<std::uint64_t> kept;
            e.held(kept);
            const auto what = dice.below(24);
            if (what < 12) {
                const u32 n = 1 + static_cast<u32>(dice.below(2));
                const u32 ran = e.film({120, n});
                CHECK(ran == (paused || hidden ? 0 : n) && bank.ticks - ticks == ran);
                const string now(e.pattern());
                const auto turned = bank.changes - changes;
                if (ran == 0) {
                    CHECK(now == was && e.position() == at && turned == 0);
                } else {
                    // Edits change the length of the first, so only the others are counted out here.
                    length = lengths(now);
                    if (now == was && length) CHECK(e.position() == (at - 1 + n) % length + 1 || (now.starts_with("mine") && e.position() <= n));
                    if (now != was) {
                        CHECK(e.position() <= n);
                        if (lengths(was) && !was.starts_with("mine") && at + n <= lengths(was)) CHECK(held >= 0);
                        if (now.starts_with("mine")) CHECK(held >= 0);
                        if (now == "one") CHECK(on[0]);
                        if (now == "two") CHECK(on[1]);
                    }
                    if (held >= 0) CHECK(now == "mine_" + std::to_string(held));
                    if (n == 1 && bank.ready) {
                        const bool due = asked || (mode == core::Turn::Time && age >= 3);
                        if (due) CHECK(turned == 1);
                        if (!due && mode != core::Turn::Chance) CHECK(turned == 0);
                    }
                    if (!bank.ready) CHECK(turned == 0);
                    if (turned) {
                        asked = false;
                        age = n == 1 ? 1 : -1;
                    } else if (age >= 0) {
                        age = std::min<int>(age + n, 3);
                    }
                    // With two ticks it is not known here in which it changed, so begin again with the next setting.
                    if (age < 0) {
                        mode = core::Turn::Off;
                        told();
                        age = 0;
                    }
                }
            } else {
                switch (what) {
                case 12: case 13: case 14: case 15: case 16:
                    if (!sent.empty()) {
                        const std::size_t i = dice.below(sent.size());
                        const Sent s = sent[i];
                        sent.erase(sent.begin() + static_cast<std::ptrdiff_t>(i));
                        engine::Opened o = engine::open(s.order, source(s.name));
                        CHECK(o.pattern.has_value());
                        e.take(o);
                        if (s.play >= 0 && s.play == wanted) {
                            held = wanted;
                            wanted = -1;
                        }
                    }
                    break;
                case 17:
                    ++rev;
                    list();
                    break;
                case 18: {
                    const auto which = dice.below(2);
                    on[which] = !on[which];
                    list();
                    break;
                }
                case 19:
                    if (dice.below(4) != 0) break;
                    wanted = plays++;
                    sent.push_back({e.play(), "mine_" + std::to_string(wanted), wanted});
                    break;
                case 20:
                    wanted = held = -1;
                    e.release();
                    break;
                case 21: (dice.below(2) ? paused : hidden) ^= true; told(); break;
                case 22:
                    if (dice.below(2)) {
                        bank.ready = !bank.ready;
                    } else {
                        asked = true;
                        e.next_themes();
                    }
                    break;
                default:
                    mode = mode == core::Turn::Time ? core::Turn::Chance : mode == core::Turn::Chance ? core::Turn::Off : core::Turn::Time;
                    age = 0;
                    told();
                }
                CHECK(e.pattern() == was && bank.ticks == ticks);
            }
            CHECK(e.holding() == (held >= 0));
            // Whatever is in the frame was kept by the bank, or is new.
            for (const core::Command& c : e.scene().commands) {
                const auto* p = std::get_if<core::draw::Picture>(&c);
                if (!p) continue;
                const bool fresh = (p->picture.id % 1000 + 899 - cuts % 900) % 900 < bank.cuts - cuts;
                CHECK(fresh || std::count(kept.begin(), kept.end(), p->picture.id));
            }
        }
    }
}

// ---- how many ticks a frame gets ----

// Runs `frames` at `hz` with jitter of up to `jitter` seconds to either side of each.
struct Dealt {
    // How many got each number of ticks.
    std::uint64_t counts[8] = {};
    // Of the frames with the rarer number, how many there are, and how many did not come at the usual distance from the last.
    std::uint64_t odd = 0, uneven = 0;
};

double unit(core::Rng& rng) { return static_cast<double>(rng.next() >> 11) * 0x1p-53; }

Dealt deal(double hz, u32 fps, double jitter, int frames, std::uint64_t seed) {
    engine::Pace p;
    core::Rng rng(seed);
    Dealt out;
    const double low = std::floor(fps / hz);
    const double share = fps / hz - low;
    const u32 rare = static_cast<u32>(share > 0.5 ? low : low + 1);
    const double apart = 1.0 / std::min(share, 1.0 - share);
    int last = 0;
    double was = 0.0;
    // It begins anywhere in the refresh.
    const double start = unit(rng) / hz;
    for (int i = 0; i < frames; ++i) {
        const double at = start + (i + 1) / hz + (unit(rng) * 2.0 - 1.0) * jitter;
        const u32 n = p.ticks(at - was, fps);
        was = at;
        if (i < 200) continue;
        ++out.counts[std::min(n, 7u)];
        if (n != rare) continue;
        if (last > 0) {
            ++out.odd;
            out.uneven += std::abs(i - last - apart) >= 1.0;
        }
        last = i;
    }
    return out;
}

TEST("where ticks fit the display, every frame gets the same in spite of jitter") {
    struct Case {
        double hz;
        u32 fps, each;
    };
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        for (const Case& x : {Case{60, 120, 2}, {120, 120, 1}, {240, 240, 1}, {60, 60, 1}, {30, 120, 4}, {60, 240, 4}}) CHECK(deal(x.hz, x.fps, 0.0003, 20'000, seed).counts[x.each] == 19'800);
        // Two refreshes to a tick: every second frame has one.
        CHECK(deal(240, 120, 0.0003, 20'000, seed).counts[0] == 9'900);
    }
}

TEST("a display that is a little off makes up for it with one frame now and then") {
    // 59.94 Hz: 0.12 ticks a second have to go somewhere.
    const Dealt d = deal(59.94, 120, 0.0003, 60'000, 1);
    const std::uint64_t odd = 59'800 - d.counts[2];
    CHECK(odd <= 125 && odd >= 110 && d.counts[0] == 0 && d.counts[4] == 0);
}

TEST("where they do not fit, the odd frames are as far apart as they go") {
    std::uint64_t odd = 0, uneven = 0;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        for (const auto& [hz, rare] : {std::pair{144.0, 0}, {90.0, 2}, {75.0, 1}, {100.0, 2}}) {
            const Dealt d = deal(hz, 120, 0.0003, 60'000, seed);
            // Where the display happens to begin just at the edge of a tick, jitter can still move some.
            CHECK(d.odd + 1 == d.counts[rare] && d.uneven * 10 <= d.odd);
            odd += d.odd;
            uneven += d.uneven;
        }
    }
    CHECK(uneven * 100 <= odd);
}

TEST("however time is cut up, no tick is lost or added, and a late frame gets what it is due at once") {
    engine::Pace p;
    core::Rng rng(5);
    double time = 0.0, total = 0.0;
    for (int i = 0; i < 50'000; ++i) {
        // Refreshes of any length, late frames among them.
        const double s = rng.below(20) == 0 ? unit(rng) * 0.25 : 0.004 + unit(rng) * 0.004;
        time += s;
        total += p.ticks(s, 120);
        CHECK(std::abs(time * 120.0 - total) < 1.8);
    }
    engine::Pace q;
    for (int i = 0; i < 600; ++i) q.ticks(1.0 / 60.0, 120);
    CHECK(q.ticks(3.0 / 60.0, 120) == 6);
    CHECK(q.ticks(1.0 / 60.0, 120) == 2);
}

TEST("movement is even on every display, though ticks are not") {
    for (const auto& [hz, fits] : {std::pair{144.0, false}, {90.0, false}, {75.0, false}, {60.0, true}, {120.0, true}, {30.0, true}}) {
        engine::Pace p;
        core::Rng rng(3);
        double was = 0.0, place = 0.0, ticks = 0.0;
        for (int i = 0; i < 20'000; ++i) {
            const double at = (i + 1) / hz + (unit(rng) * 2.0 - 1.0) * 0.0003;
            ticks += p.ticks(at - was, 120);
            was = at;
            const double step = (ticks + p.ahead() - place) * hz / 120.0;
            place = ticks + p.ahead();
            // Where they fit, ticks alone are even and nothing is added to them.
            if (i > 200) CHECK(step > 0.98 && step < 1.02 && (!fits || p.ahead() == 0.0));
        }
    }
}

}  // namespace
