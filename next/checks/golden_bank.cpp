// The rules of the bank: blood/themes' tests, with its stand-in for the threads and the renderer, which checks as it goes that no texture is used
// before it is complete or after it is dropped, and that every pixel lent is given back.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <map>
#include <new>
#include <set>

#include "checks/media_test.h"
#include "media/media.h"
#include "themes/themes.h"

// Counted, for the promise that asking the bank allocates nothing.
static std::atomic<std::uint64_t> allocations{0};
void* operator new(std::size_t n) {
    ++allocations;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace themes {

// The bank from inside.
struct Peek {
    Bank& b;
    std::vector<std::pair<uint32_t, Job>>& jobs() { return b.out_.jobs; }
    void deliver(Done d) { b.deliver(std::move(d)); }
    std::array<uint32_t, 3>& slots() { return b.slots_; }
    std::vector<Theme>& all() { return b.themes_; }
    Reel& reel(size_t r) { return b.reels_[r]; }
    size_t reel_of(size_t slot) { return b.reel_of_[slot]; }
    bool in_slots(size_t r) { return b.in_slots(r); }
    size_t movie(size_t side) { return b.sides_[side].movie; }
    Picture film_frame(size_t side) { return b.film_frame(side); }
    static constexpr size_t REELS = Bank::REELS, NOWHERE = Bank::NOWHERE;
};

}  // namespace themes

namespace golden {

namespace {

using namespace themes;
using core::Turned, core::Use, core::catalog::File, core::catalog::Update;
using Lists = core::catalog::Theme;

// Files are what their names say: `4x3-a.png` is that size, `4x3x10-a.gif` has ten frames, and `broken.png` cannot be read.
struct Shape { uint32_t w = 0, h = 0, frames = 0; };
Shape shape(const string& path) {
    uint32_t n[3] = {};
    size_t k = 0;
    for (size_t i = path.rfind('/') + 1; i < path.size(); ++i) {
        if (path[i] >= '0' && path[i] <= '9') n[k] = n[k] * 10 + static_cast<uint32_t>(path[i] - '0');
        else if (path[i] == 'x' && k < 2) ++k;
        else break;
    }
    return {n[0], n[1], std::max(n[2], 1u)};
}

struct FakeClip { uint32_t track, epoch, width, height, frames; Layout layout; uint32_t at = 0, wanted = 0; bool ended = false; };

struct Stage {
    std::vector<FakeClip> clips;
    uint64_t next_at = 1'000'000;
    // Addresses lent and not given back, with their bytes.
    std::map<const uint8_t*, size_t> lent;
    // Textures, how many rows each has and is to have, and its bytes.
    struct Texture { Picture picture; uint32_t rows, all; uint64_t bytes; };
    std::vector<Texture> textures;
    std::vector<uint64_t> held;
    // Answers wait here while `slow`.
    bool slow = false;
    std::vector<Done> waiting;
    size_t loads = 0;
    // Bytes sent in a frame, and pieces another thread is still copying, if copies take until the next frame.
    size_t budget = 1'000'000'000'000;
    std::vector<core::Piece> copying;
    bool porter = false;
    float delay = 0.1f;
    uint64_t most_graphics = 0, most_main = 0;
    bool good = true;

    void expect(bool so) { good &= so; }

    Pixels lend(uint32_t w, uint32_t h, Layout layout = Layout::Rgba) {
        const Pixels p{reinterpret_cast<const uint8_t*>(next_at), w, h, layout};
        next_at += p.bytes() + 64;
        lent[p.at] = p.bytes();
        return p;
    }

    void obey(job::Still& j) {
        ++loads;
        Shape s = shape(j.path);
        if (s.w == 0 || s.h == 0) return waiting.push_back(done::Bad{j.file, j.rev, "is damaged", j.path.find("later") != string::npos});
        const uint32_t side = j.fit.side(s.w, s.h), across = std::max(s.w, s.h);
        if (side < across) s.w = std::max(static_cast<uint32_t>(uint64_t{s.w} * side / across), 1u), s.h = std::max(static_cast<uint32_t>(uint64_t{s.h} * side / across), 1u);
        waiting.push_back(done::Still{j.file, j.rev, lend(s.w, s.h)});
    }
    void obey(job::Open& j) {
        std::erase_if(clips, [&](const FakeClip& c) { return c.track == j.track; });
        const Shape s = shape(j.path);
        if (s.w == 0 || s.h == 0) return waiting.push_back(done::Broken{j.track, j.epoch, "is damaged", false});
        const Layout layout = j.path.ends_with(".webm") ? Layout::Planes : Layout::Rgba;
        // Films are only ever halved.
        const uint32_t by = uint64_t{j.fit.side(s.w, s.h, layout == Layout::Planes ? 1.5f : 4.0f)} * 3 <= uint64_t{std::max(s.w, s.h)} * 2 ? 2 : 1;
        clips.push_back({j.track, j.epoch, s.w / by, s.h / by, s.frames, layout});
    }
    void obey(job::More& j) { for (FakeClip& c : clips) if (c.track == j.track && c.epoch == j.epoch) c.wanted += j.count; }
    void obey(job::Again& j) { for (FakeClip& c : clips) if (c.track == j.track && c.epoch == j.epoch) c.ended = false; }
    void obey(job::Stop& j) { std::erase_if(clips, [&](const FakeClip& c) { return c.track == j.track; }); }
    void obey(job::Free& j) { expect(lent.erase(j.at) == 1); }
    void obey(job::Forget&) {}

    void decode() {
        for (FakeClip& c : clips) {
            while (c.wanted > 0 && !c.ended) {
                if (c.at == c.frames) {
                    c.at = 0;
                    c.ended = true;
                    waiting.push_back(done::End{c.track, c.epoch, ""});
                    continue;
                }
                ++c.at;
                --c.wanted;
                waiting.push_back(done::Frame{c.track, c.epoch, lend(c.width, c.height, c.layout), delay, c.frames > 100 ? c.frames : 0});
            }
        }
    }

    void finish(core::Piece p) {
        const core::Rows& r = p.rows();
        bool found = false;
        for (Texture& t : textures) if (t.picture.id == r.picture.id) expect(t.rows == r.first_row), t.rows += r.rows, found = true;
        // It may have been dropped on the way.
        (void)found;
    }

    // One frame of a player that has all the time in the world, without the pattern's part.
    void turn(themes::Bank& b, uint64_t ns) {
        Peek in{b};
        b.update(ns);
        if (!slow) for (Done& d : std::exchange(waiting, {})) in.deliver(std::move(d));
        for (auto& [thread, job] : std::exchange(in.jobs(), {})) std::visit([&](auto& j) { obey(j); }, job);
        decode();
        std::vector<uint64_t> gone;
        b.drops(held, gone);
        for (const uint64_t id : gone) expect(std::erase_if(textures, [&](const Texture& t) { return t.picture.id == id; }) == 1);
        for (core::Piece& p : std::exchange(copying, {})) finish(std::move(p));
        for (size_t left = budget; left > 0;) {
            auto p = b.piece(porter ? 5000 : 1 << 20);
            if (!p) break;
            const core::Rows r = p->rows();
            left -= std::min(left, r.bytes.size());
            // The memory it points into is still lent.
            const auto* at = reinterpret_cast<const uint8_t*>(r.bytes.data());
            auto l = lent.upper_bound(at);
            expect(l != lent.begin() && at + r.bytes.size() <= std::prev(l)->first + std::prev(l)->second);
            if (r.first_row == 0) textures.push_back({r.picture, 0, core::texels_down(r.picture, r.layout), core::picture_bytes(r.picture, r.layout)});
            if (porter) copying.push_back(std::move(*p));
            else finish(std::move(*p));
        }
        uint64_t bytes = 0;
        for (const Texture& t : textures) bytes += t.bytes;
        const Figures f = b.figures();
        expect(f.graphics == bytes);
        most_graphics = std::max(most_graphics, bytes);
        most_main = std::max(most_main, f.main);
    }

    // What is about to be drawn is there, all of it.
    void check(const Picture& p) {
        if (p.id != 0) expect(std::any_of(textures.begin(), textures.end(), [&](const Texture& t) { return t.picture.id == p.id && t.rows == t.all; }));
    }
    void settle(themes::Bank& b) { for (int i = 0; i < 200; ++i) turn(b, 1'000'000); }
};

themes::Bank a_bank(size_t mb = 300) { return themes::Bank({"", 1920, 1080, {mb * MB, 32 * MB, 256 * MB}, "", 7}); }

// `count` of each name with `*` for a number. `home` is the folder they are in, and ids are its number in thousands.
std::vector<File> some_files(uint32_t home, const string& name, uint32_t count, uint32_t from = 1) {
    std::vector<File> all;
    for (uint32_t i = 0; i < count; ++i) {
        string path = number(home) + "/" + name;
        if (const size_t star = path.find('*'); star != string::npos) path.replace(star, 1, number(i));
        all.push_back({home * 1000 + from + i, 1, home, path});
    }
    return all;
}
std::vector<File> both(std::vector<File> a, const std::vector<File>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
std::vector<string> lines(const string& start, int count) {
    std::vector<string> all;
    for (int i = 0; i < count; ++i) all.push_back(start + std::to_string(i));
    return all;
}

std::shared_ptr<Lists> a_theme(uint32_t id, uint32_t weight, std::vector<File> pictures, std::vector<File> clips = {}, std::vector<string> words = {}) {
    return std::make_shared<Lists>(Lists{id, "theme " + number(id), weight, std::move(pictures), std::move(clips), {}, {{id, std::move(words)}}});
}
Update told(std::vector<std::shared_ptr<const Lists>> all) {
    Update u;
    u.themes = std::move(all);
    return u;
}
Update gone(uint32_t id) {
    Update u;
    u.gone = {id};
    return u;
}

// A line of a pattern, with what it chose at its last cut.
struct Line {
    bool second, moves;
    Picture picture;
    // What `visual` does when a block starts.
    void cut(themes::Bank& b) {
        if (const Picture p = b.image(second); p.id != 0) picture = p;
        if (moves) b.change_film(second);
    }
    Picture shown(themes::Bank& b) const { return b.frame(picture, second, moves); }
};

string say(themes::Bank& b, bool second, Use use) {
    string out;
    b.phrase(second, use, out);
    return out;
}
bool next(themes::Bank& b) { return b.change_themes() == Turned::Changed; }
void cut_both(themes::Bank& b) { b.change_film(false), b.change_film(true); }

// 10 pictures of its own, two pixels wide, and `parent` inherited ones of one pixel, from theme 2, which does not come up itself.
Update heir(uint32_t own, uint32_t parent, uint32_t weight, uint32_t parent_weight) {
    Update u = told({a_theme(1, weight, both(some_files(1, "2x1-*.png", own), some_files(2, "1x1-*.png", parent))), a_theme(2, 0, some_files(2, "1x1-*.png", parent))});
    core::Show show;
    show.themes.push_back({"theme 1", {.weight = weight}});
    show.themes.push_back({"Theme 2", parent_weight == 0 ? core::Theme{.on = false} : core::Theme{.weight = parent_weight}});
    u.show = std::make_shared<core::Show>(show);
    return u;
}

struct Counted { int own = 0, again = 0; size_t different = 0; };
Counted sample(themes::Bank& b, Stage& s, int n) {
    Counted c;
    uint64_t last = 0;
    std::set<uint64_t> seen;
    for (int i = 0; i < n; ++i) {
        const Picture p = b.image(false);
        s.expect(p.id != 0);
        s.check(p);
        c.own += p.width == 2;
        c.again += p.id == last;
        last = p.id;
        seen.insert(p.id);
        s.turn(b, 8'000'000);
    }
    c.different = seen.size();
    return c;
}

void choosing() {
    {
        auto b = a_bank();
        Stage s;
        b.apply(heir(20, 100, 4, 0));
        s.settle(b);
        const Counted c = sample(b, s, 300);
        holds("every pick is loaded, and none comes twice running", s.good && c.again == 0 && c.different >= 20);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(heir(10, 280, 4, 0));
        s.settle(b);
        const Counted c = sample(b, s, 3000);
        // 80 in a hundred by weight. By number of files it would be 3.
        holds("a small folder is not drowned by the large one it inherits from", s.good && c.own >= 2100 && c.own <= 2700 && c.again == 0);
        b.apply(heir(10, 280, 1, 4));
        const Counted d = sample(b, s, 3000);
        holds("a changed weight changes the mixture at once", s.good && d.own >= 300 && d.own <= 900);
    }
    {
        // Twenty folders deep, and only the last has pictures and words.
        auto b = a_bank();
        Stage s;
        auto t = a_theme(1, 1, {}, {});
        for (uint32_t home = 1; home <= 40; ++home) {
            for (const File& f : some_files(home, home > 20 ? "2x1-*.png" : "broken-*.png", 1)) t->pictures.push_back(f);
            t->words.push_back({home + 100, home == 40 ? std::vector<string>{"DEEP"} : std::vector<string>{}});
        }
        b.apply(told({t}));
        s.settle(b);
        for (int i = 0; i < 100; ++i) s.turn(b, 8'000'000);
        holds("inheritance can be as deep as it likes", b.image(false).width == 2 && say(b, false, Use::Title) == "DEEP");
    }
    for (const uint32_t count : {2u, 5u, 12u, 40u}) {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "4x1-*.png", count), {}, lines("LINE ", static_cast<int>(count)))}));
        s.settle(b);
        const size_t gap = apart(std::min(count, 24u));
        std::vector<uint64_t> pictures;
        std::vector<string> phrases;
        bool good = true;
        for (int i = 0; i < 500; ++i) {
            const uint64_t p = b.image(false).id;
            const string text = say(b, false, Use::Caption);
            for (size_t k = 1; k <= std::min(gap, pictures.size()); ++k) good &= pictures[pictures.size() - k] != p;
            for (size_t k = 1; k <= std::min(apart(count), phrases.size()); ++k) good &= phrases[phrases.size() - k] != text;
            pictures.push_back(p);
            phrases.push_back(text);
        }
        holds("nothing returns before sixteen others, or three quarters of them", good);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "4x1-*.png", 200))}));
        s.settle(b);
        std::set<uint32_t> loaded;
        int turns = 0;
        for (; loaded.size() < 200 && turns < 3000; ++turns) {
            for (const Resident& r : Peek{b}.all()[0].resident) loaded.insert(r.file);
            b.image(false);
            s.turn(b, 100'000'000);
        }
        // 200 files at one in 1.28 seconds, and some to spare.
        holds("a large folder is gone through before anything returns", turns < 3000 && s.loads <= 201 && s.good);
    }
}

void speaking() {
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "4x1-*.png", 1), {}, {"DRIFT | SINK"})}));
        s.settle(b);
        compare("a bar in a line is a bar", say(b, false, Use::Title), "DRIFT | SINK");
    }
    {
        auto b = a_bank();
        core::Show show;
        show.words.say = {"one", "two | three", "four"};
        Update u = told({a_theme(1, 1, some_files(1, "4x1-*.png", 1), {}, {"NO"})});
        u.show = std::make_shared<core::Show>(show);
        b.apply(u);
        string got = say(b, false, Use::Caption) + "," + say(b, true, Use::Rows) + ";";
        for (int i = 0; i < 5; ++i) {
            got += say(b, false, Use::Title);
            for (int k = 0; k < 3; ++k) got += "," + say(b, true, Use::Caption) + "," + say(b, false, Use::Rows);
            got += ";";
        }
        string want = "one,one;";
        for (const char* w : {"one", "two | three", "four", "one", "two | three"}) {
            want += w;
            for (int k = 0; k < 6; ++k) want += string(",") + w;
            want += ";";
        }
        compare("the show's own words come whole and in order, and only a large word moves on", got, want);
        // Other settings leave them where they are, and other words start again.
        show.zoom = 0.1f;
        u = {};
        u.show = std::make_shared<core::Show>(show);
        b.apply(u);
        got = say(b, false, Use::Title);
        show.words.say = {"five", "six"};
        u.show = std::make_shared<core::Show>(show);
        b.apply(u);
        compare("other settings leave them where they are", got + say(b, false, Use::Title), "fourfive");
    }
    {
        auto b = a_bank();
        Stage s;
        auto t = a_theme(1, 1, some_files(1, "4x1-*.png", 1), {}, lines("OWN ", 10));
        t->words.push_back({2, lines("PARENT ", 500)});
        Update u = told({t, a_theme(2, 0, {}, {}, lines("PARENT ", 500))});
        core::Show show;
        show.themes.push_back({"theme 1", {.weight = 3}});
        u.show = std::make_shared<core::Show>(show);
        b.apply(u);
        s.settle(b);
        int own[3] = {};
        for (int i = 0; i < 4000; ++i) {
            own[0] += say(b, false, Use::Title).starts_with("OWN");
            own[1] += say(b, true, Use::Caption).starts_with("OWN");
            own[2] += say(b, false, Use::Rows).starts_with("OWN");
        }
        // Three in four. By number it would be one in fifty.
        holds("inherited words come by the weight of their folder", std::all_of(own, own + 3, [](int n) { return n > 2800 && n < 3200; }));
    }
    {
        themes::Bank b({"R", 100, 100, {100 * MB, 10 * MB, 100 * MB}, "S", 1});
        Stage s;
        string out;
        b.font(out);
        b.phrase(false, Use::Title, out);
        b.apply(told({a_theme(1, 1, some_files(1, "1x1-*.png", 1))}));
        s.settle(b);
        out += "|";
        b.font(out);
        auto own = a_theme(1, 1, some_files(1, "1x1-*.png", 1));
        own->fonts = {{9, 1, 1, "a.ttf"}};
        b.apply(told({own}));
        s.settle(b);
        out += "|";
        b.font(out);
        compare("no font without themes, then the system's, then the theme's own", out, "|S|R/a.ttf");
    }
}

void changing() {
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "2x1-*.png", 1)), a_theme(2, 0, {}, some_files(2, "1x1x2-*.gif", 1))}));
        s.settle(b);
        Line all[2] = {{false, true, {}}, {true, true, {}}};
        for (Line& l : all) l.cut(b);
        bool good = true;
        for (int i = 0; i < 200; ++i) {
            b.tick();
            s.turn(b, 8'000'000);
            for (const Line& l : all) good &= l.shown(b).width == 2;
        }
        holds("clips stay in their own theme, and a theme without any shows its pictures instead", good && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, {}, some_files(1, "1x1x2-*.gif", 1))}));
        s.settle(b);
        // A line that does not ask for a movie gets one all the same, or it would look frozen.
        Line l{false, false, {}};
        l.cut(b);
        int changes = 0;
        uint64_t last = l.shown(b).id;
        bool good = last != 0;
        // Ten frames a second for a second.
        for (int i = 0; i < 120; ++i) {
            b.tick();
            s.held = {l.picture.id};
            s.turn(b, 8'000'000);
            const uint64_t now = l.shown(b).id;
            changes += now != last;
            last = now;
        }
        holds("a theme of clips alone answers for pictures too, and its clip keeps the file's speed", good && changes == 10 && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        std::vector<std::shared_ptr<const Lists>> all;
        // The width says which theme it is, and the height whether it is a movie.
        for (uint32_t id = 1; id <= 4; ++id) all.push_back(a_theme(id, 1, some_files(id, number(id) + "x1-*.png", 6), some_files(id, number(id) + "x2x3-*.gif", 2, 500)));
        b.apply(told(all));
        s.settle(b);
        Line l[4] = {{false, false, {}}, {true, false, {}}, {false, true, {}}, {true, true, {}}};
        for (Line& x : l) x.cut(b);
        Rng rng(5);
        int changes = 0;
        bool good = true;
        for (int i = 0; i < 6000; ++i) {
            Picture before[4];
            s.held.clear();
            for (int k = 0; k < 4; ++k) before[k] = l[k].shown(b), s.held.push_back(l[k].picture.id);
            const auto old = Peek{b}.slots();
            if (i % 300 == 299) next(b);
            b.tick();
            changes += Peek{b}.slots() != old;
            s.turn(b, 8'000'000);
            for (int k = 0; k < 4; ++k) {
                const Picture now = l[k].shown(b);
                s.check(now);
                // Still the same picture, or the same movie.
                good &= now.width == before[k].width && now.height == before[k].height && (k >= 2 || now.id == before[k].id);
            }
            // Not often: sometimes themes change twice between two cuts.
            for (int k = 0; k < 4; ++k) {
                if (rng.below(400) != 0) continue;
                l[k].cut(b);
                good &= l[k].shown(b).width == Peek{b}.slots()[static_cast<size_t>(k % 2)];
                s.check(l[k].shown(b));
            }
        }
        holds("when themes change, each picture and movie stays until its own next cut", good && s.good && changes == 20);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, {}, some_files(1, "1x1x2-*.gif", 1)), a_theme(2, 1, {}, some_files(2, "2x1x2-*.gif", 1)), a_theme(3, 1, {}, some_files(3, "3x1x2-*.gif", 1))}));
        s.settle(b);
        cut_both(b);
        next(b);
        b.tick();
        Peek in{b};
        bool good = !in.in_slots(in.movie(0));
        for (int i = 0; i < 70; ++i) b.tick();
        good &= in.movie(0) == Peek::NOWHERE && in.movie(1) == Peek::NOWHERE;
        s.settle(b);
        for (size_t r = 0; r < Peek::REELS; ++r) good &= in.in_slots(r) || in.reel(r).bytes() == 0;
        holds("a movie nobody shows any more is given up without a cut", good && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, {}, some_files(1, "1x1x2-*.gif", 1)), a_theme(2, 1, {}, {}, {"ONLY WORDS"})}));
        s.settle(b);
        Line l{false, true, {}};
        for (int i = 0; i < 10 && Peek{b}.slots()[0] != 1; ++i) next(b), b.tick(), s.settle(b);
        l.cut(b);
        bool good = true;
        for (int i = 0; i < 4; ++i) {
            next(b);
            b.tick();
            s.held = {l.picture.id};
            s.settle(b);
            l.cut(b);
            good &= l.shown(b).width == 1;
            s.check(l.shown(b));
        }
        holds("a cut to a theme with nothing to show keeps what is there", good && s.good);
    }
    for (uint32_t count = 2; count <= 4; ++count) {
        auto b = a_bank();
        Stage s;
        std::vector<std::shared_ptr<const Lists>> all;
        // One comes up far more often than the others.
        for (uint32_t id = 1; id <= count; ++id) all.push_back(a_theme(id, id == 1 ? 50 : 1, some_files(id, number(id) + "x1-*.png", 2)));
        b.apply(told(all));
        s.settle(b);
        bool good = true;
        for (int i = 0; i < 500; ++i) {
            const auto x = Peek{b}.slots();
            good &= x[0] != x[1] && x[1] != x[2];
            next(b);
            b.tick();
            good &= Peek{b}.slots()[0] == x[1] && Peek{b}.slots()[1] == x[2];
            for (int k = 0; k < 20; ++k) s.turn(b, 1'000'000);
        }
        holds("the next theme is never the one just picked, if there is another", good && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "1x1-*.png", 2))}));
        s.settle(b);
        next(b);
        b.tick();
        const bool alone = Peek{b}.slots() == std::array<uint32_t, 3>{1, 1, 1};
        b.apply(told({a_theme(2, 1, some_files(2, "2x1-*.png", 2))}));
        s.settle(b);
        holds("a theme that comes to a show with one becomes the next at once", alone && Peek{b}.slots()[2] == 2 && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "1x1-*.png", 9)), a_theme(2, 1, some_files(2, "2x1-*.png", 9)), a_theme(3, 1, some_files(3, "3x1-*.png", 9))}));
        s.settle(b);
        const uint32_t off = Peek{b}.slots()[0], kept = Peek{b}.slots()[1];
        b.apply(told({a_theme(off, 0, some_files(off, number(off) + "x1-*.png", 9))}));
        for (int i = 0; i < 200; ++i) {
            s.turn(b, 8'000'000);
            const Picture p = b.image(false);
            s.expect(p.id != 0);
            s.check(p);
        }
        const auto x = Peek{b}.slots();
        holds("a theme that is switched off is replaced, and nothing goes black", s.good && x[0] != off && x[2] != off && x[1] == kept);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "1x1-*.png", 9))}));
        s.settle(b);
        b.apply(gone(1));
        s.settle(b);
        bool good = b.image(false).id != 0;
        b.apply(told({a_theme(2, 1, some_files(2, "2x1-*.png", 9))}));
        s.settle(b);
        good &= b.image(false).width == 2 && b.image(true).width == 2 && Peek{b}.all().size() == 1;
        holds("the last theme there is keeps playing when it is gone", good && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        bool good = b.change_themes() == Turned::Loading;
        b.apply({});
        good &= b.change_themes() == Turned::Alone;
        b.apply(told({a_theme(1, 1, some_files(1, "1x1-*.png", 2))}));
        s.settle(b);
        good &= b.change_themes() == Turned::Alone && !b.hungry();
        // Off, so it is none to change to.
        b.apply(told({a_theme(2, 0, some_files(2, "2x1-*.png", 2))}));
        s.settle(b);
        good &= b.change_themes() == Turned::Alone && !b.hungry();
        s.slow = true;
        b.apply(told({a_theme(3, 1, some_files(3, "3x1-*.png", 2))}));
        for (int i = 0; i < 50; ++i) {
            good &= b.change_themes() == Turned::Loading && b.hungry();
            s.turn(b, 1);
        }
        s.slow = false;
        s.settle(b);
        good &= !b.hungry() && b.change_themes() == Turned::Changed;
        s.settle(b);
        {
            // One that is off, brought in by name: it comes next, stays for its turn, and does not come up again by itself.
            auto c = a_bank();
            Stage t;
            c.apply(told({a_theme(1, 1, some_files(1, "1x1-*.png", 2)), a_theme(2, 0, some_files(2, "2x1-*.png", 2)), a_theme(3, 1, some_files(3, "3x1-*.png", 2))}));
            t.settle(c);
            bool brought = c.bring("theme 2") && !c.bring("theme 9") && c.change_themes() == Turned::Loading;
            t.settle(c);
            brought &= c.change_themes() == Turned::Changed && c.image(true).width == 2 && !c.bring("theme 2");
            t.settle(c);
            brought &= c.change_themes() == Turned::Changed && c.image(false).width == 2 && c.image(true).width != 2;
            for (int i = 0; i < 12; ++i) {
                t.settle(c);
                brought &= c.change_themes() == Turned::Changed && c.image(true).width != 2 && c.image(false).width != 2;
            }
            holds("a theme brought in by name comes next although it is off, and once", brought && t.good);
            // Beside only one that comes up by itself, which has to come back afterwards.
            auto d = a_bank();
            Stage u;
            d.apply(told({a_theme(1, 1, some_files(1, "1x1-*.png", 2)), a_theme(2, 0, some_files(2, "2x1-*.png", 2))}));
            u.settle(d);
            brought = d.bring("theme 2");
            u.settle(d);
            brought &= d.change_themes() == Turned::Changed && d.image(true).width == 2;
            for (int i = 0; i < 2; ++i) {
                u.settle(d);
                brought &= d.change_themes() == Turned::Changed;
            }
            u.settle(d);
            brought &= d.change_themes() == Turned::Alone && d.image(false).width == 1 && d.image(true).width == 1;
            holds("the only theme there is comes back after one that was brought in", brought && u.good);
        }
        holds("asking for other themes says whether they are ready, still loading, or not there at all", good && b.image(true).width == 3 && s.good);
    }
}

void failing() {
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "2x1-*.png", 3)), a_theme(2, 9, some_files(2, "broken-*.png", 2), some_files(2, "broken-*.gif", 2, 500), {"WORDS"})}));
        s.settle(b);
        bool good = true;
        for (int i = 0; i < 300; ++i) {
            for (int k = 0; k < 20; ++k) s.turn(b, 1'000'000);
            next(b);
            good &= b.image(false).id != 0 && b.image(true).id != 0;
        }
        holds("a theme of which nothing can be shown leaves the rotation", good && s.good && b.notes().size() == 4);
        b.apply(told({a_theme(2, 9, {{2001, 2, 2, "2/3x3-whole.png"}})}));
        holds("notes about files that changed or went are taken back", (s.turn(b, 1), b.notes().empty()));
        s.settle(b);
        next(b);
        s.settle(b);
        next(b);
        const auto x = Peek{b}.slots();
        holds("until a file of it changes", x[0] == 2 || x[1] == 2 || x[2] == 2);
    }
    for (const bool film : {false, true}) {
        themes::Bank b({"", 1920, 1080, {60 * MB, 32 * MB, 256 * MB}, "", 7, 0, film});
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "2x1-*.png", 3)), a_theme(2, 9, {}, some_files(2, "broken-*.gif", 2, 500), {"WORDS"})}));
        for (int i = 0; i < 200; ++i) s.turn(b, 0);
        holds("nobody waits for a theme of which nothing can be shown", !b.hungry() && b.change_themes() == Turned::Alone);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, both(some_files(1, "2x1-*.png", 1), some_files(1, "broken-*.png", 16, 100)))}));
        s.settle(b);
        bool good = true;
        for (int i = 0; i < 2000; ++i) {
            s.turn(b, 8'000'000);
            good &= b.image(false).id != 0 && b.image(true).id != 0;
        }
        holds("files that fail leave no gap, are told of once, and are not tried again", good && s.good && s.loads == 17 && b.notes().size() == 16 && b.notes()[0].text == "is damaged");
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, both(some_files(1, "broken-*.png", 2), some_files(2, "1x1-*.png", 1)))}));
        s.settle(b);
        bool good = true;
        for (int i = 0; i < 1000; ++i) s.turn(b, 8'000'000), good &= b.image(false).width == 1;
        holds("a folder of broken files does not starve what the theme inherits", good && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "broken-later-*.png", 1))}));
        s.settle(b);
        const size_t once = s.loads;
        for (int i = 0; i < 1000; ++i) s.turn(b, 12'000'000);
        holds("a file that could not be read is tried again later", once == 1 && s.loads == 2);
    }
}

void reloading() {
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, some_files(1, "4x1-*.png", 5))}));
        s.settle(b);
        bool good = s.loads == 5;
        const auto old = Peek{b}.all()[0].resident;
        // One is edited, one is deleted, one is new.
        auto files = some_files(1, "4x1-*.png", 6);
        files[2].rev = 2;
        files[2].path = "1/9x1-2.png";
        files.erase(files.begin() + 4);
        b.apply(told({a_theme(1, 1, files)}));
        s.slow = true;
        s.turn(b, 1'000'000);
        s.turn(b, 1'000'000);
        const auto has = [&](uint32_t file, uint32_t width) { return std::any_of(Peek{b}.all()[0].resident.begin(), Peek{b}.all()[0].resident.end(), [&](const Resident& r) { return r.file == file && r.picture.width == width; }); };
        // Until it is ready the old one is still there.
        good &= has(1003, 4) && !has(1005, 4);
        s.slow = false;
        s.settle(b);
        good &= s.loads == 7 && Peek{b}.all()[0].resident.size() == 5 && has(1003, 9);
        for (const Resident& r : Peek{b}.all()[0].resident) {
            if (r.file < 1006 && r.file != 1003) good &= std::any_of(old.begin(), old.end(), [&](const Resident& o) { return o.file == r.file && o.picture.id == r.picture.id; });
        }
        holds("only what has changed is loaded again", good && s.good);
    }
    for (const bool first : {false, true}) {
        // The same picture again, while its earlier revision is being decoded.
        auto b = a_bank();
        Stage s;
        if (!first) b.apply(told({a_theme(1, 1, {{1001, 1, 1, "1/4x1.png"}})})), s.settle(b);
        s.slow = true;
        b.apply(told({a_theme(1, 1, {{1001, 2, 1, "1/5x1.png"}})}));
        s.turn(b, 1'000'000);
        s.turn(b, 1'000'000);
        b.apply(told({a_theme(1, 1, {{1001, 3, 1, "1/6x1.png"}})}));
        s.turn(b, 1'000'000);
        s.slow = false;
        s.settle(b);
        holds("a picture changed again while it is loaded comes as it is now", b.image(false).width == 6 && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, {}, some_files(1, "4x1x5-*.gif", 1))}));
        s.settle(b);
        cut_both(b);
        auto files = some_files(1, "6x1x5-*.gif", 1);
        files[0].rev = 2;
        b.apply(told({a_theme(1, 1, {}, files)}));
        s.slow = true;
        bool good = true;
        for (int i = 0; i < 20; ++i) b.tick(), s.turn(b, 8'000'000), good &= Peek{b}.film_frame(0).width == 4;
        s.slow = false;
        for (int i = 0; i < 20; ++i) b.tick(), s.turn(b, 8'000'000), good &= Peek{b}.film_frame(0).id != 0;
        holds("a changed clip plays as it was until the new one is ready", good && Peek{b}.film_frame(0).width == 6 && s.good);
    }
}

void films() {
    bool good = true;
    // 1 MB a frame, 100 MB for a side that has no pictures, and half as much again when the next theme needs little.
    for (uint32_t frames = 100; frames <= 160; ++frames) {
        auto b = a_bank();
        Stage s;
        s.delay = 0.01f;
        b.apply(told({a_theme(1, 1, {}, some_files(1, "512x512x" + number(frames) + "-*.gif", 1))}));
        s.settle(b);
        Line l{false, true, {}};
        l.cut(b);
        for (int i = 0; i < 1200; ++i) b.tick(), l.shown(b), s.turn(b, 8'000'000);
        const Track& t = Peek{b}.reel(Peek{b}.reel_of(0)).playing();
        // All of it, or only what is ahead: never in between, where it would be decoded for ever though it is here.
        good &= s.good && ((t.state == State::Whole && t.shots.size() == frames) || t.shots.size() <= 45);
    }
    holds("a clip that just fits is decoded once", good);

    for (const uint32_t frames : {40u, 400u}) {
        auto b = a_bank();
        Stage s;
        s.delay = 1.0f / 30.0f;
        b.apply(told({a_theme(1, 1, {}, some_files(1, "512x512x" + number(frames) + "-*.gif", 1))}));
        s.settle(b);
        cut_both(b);
        uint64_t last = 0;
        int changes = 0;
        for (int i = 0; i < 4000; ++i) {
            b.tick();
            const uint64_t now = Peek{b}.film_frame(0).id;
            changes += now != last;
            last = now;
            s.turn(b, 8'000'000);
        }
        const Reel& r = Peek{b}.reel(Peek{b}.reel_of(0));
        good = s.good && r.late == 0 && (frames == 40 ? r.playing().state == State::Whole && r.playing().shots.size() == 40 : r.playing().state == State::Running && r.playing().shots.size() <= 14);
        // 4000 ticks at 120 a second are 1000 frames at 30.
        holds("a clip that fits is decoded once, and a long one a few frames ahead: " + number(frames), good && changes >= 999 && changes <= 1001);
    }
    {
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, {}, some_files(1, "4x4x10-*.gif", 4))}));
        s.settle(b);
        cut_both(b);
        const auto playing = [&] { return Peek{b}.reel(Peek{b}.reel_of(0)).playing().file; };
        const uint32_t first = playing();
        good = true;
        for (int i = 0; i < 140; ++i) {
            b.change_film(false);
            b.tick();
            Peek{b}.film_frame(0);
            s.turn(b, 8'000'000);
            if (i < 110) good &= playing() == first;
        }
        holds("a clip changes only when it is asked to and has been round", good && playing() != first && s.good);
    }
    {
        // Blood stopped at the first of these: a clip all of which is there before it starts never said that its end was near.
        auto b = a_bank();
        Stage s;
        b.apply(told({a_theme(1, 1, {}, some_files(1, "4x4x1-*.gif", 6))}));
        s.settle(b);
        std::set<uint32_t> seen;
        for (int i = 0; i < 2000; ++i) {
            if (i % 30 == 0) b.change_film(false);
            b.tick();
            Peek{b}.film_frame(0);
            s.turn(b, 8'000'000);
            seen.insert(Peek{b}.reel(Peek{b}.reel_of(0)).playing().file);
        }
        holds("clips of a single frame follow one another too", seen.size() == 6 && s.good);
    }
    {
        auto b = a_bank();
        Stage s;
        s.delay = 1.0f / 30.0f;
        b.apply(told({a_theme(1, 1, some_files(1, "4x4-*.png", 4), some_files(1, "512x512x900-*.gif", 1, 500))}));
        s.settle(b);
        cut_both(b);
        for (int i = 0; i < 600; ++i) b.tick(), s.turn(b, 8'000'000);
        const uint64_t given = s.next_at;
        for (int i = 0; i < 600; ++i) b.tick(), s.turn(b, 8'000'000);
        holds("a clip nobody looks at is not decoded", s.next_at == given && s.good);
    }
}

void limits() {
    struct Case { size_t mb; uint32_t w, h; size_t main; };
    for (const Case c : {Case{170, 1920, 1080, 48}, {170, 3840, 2160, 48}, {512, 1920, 1080, 128}, {768, 3840, 2160, 128}}) {
        themes::Bank b({"", c.w, c.h, {c.mb * MB, c.main * MB, 256 * MB}, "", 3});
        Stage s;
        s.delay = 1.0f / 30.0f;
        // 12 million pixels each, and films of the size of the screen.
        std::vector<std::shared_ptr<const Lists>> all;
        for (uint32_t id = 1; id <= 4; ++id) {
            all.push_back(a_theme(id, 1, some_files(id, "4032x3024-*.jpg", 40), id % 2 == 0 ? some_files(id, number(c.w) + "x" + number(c.h) + "x300-*.webm", 3, 500) : std::vector<File>{}));
        }
        b.apply(told(all));
        s.settle(b);
        for (int i = 0; i < 4000; ++i) {
            b.tick();
            const Picture p = b.image(i % 2 == 0);
            s.check(p);
            s.held = {p.id};
            s.check(Peek{b}.film_frame(i % 3 == 0));
            if (i % 400 == 0) next(b);
            s.turn(b, 8'000'000);
        }
        const Figures f = b.figures();
        holds("memory stays within its bounds at " + number(c.w) + " with " + number(c.mb) + " MB: " + number(s.most_graphics / MB) + " and " + number(s.most_main / MB) + " MB, late " + number(f.late),
              s.good && f.late == 0 && s.most_graphics <= c.mb * MB && s.most_main <= c.main * MB * 3 / 2 && f.pictures[0] >= 2 && f.pictures[1] >= 2);
    }
    {
        auto b = a_bank();
        // One row at a time, copied by another thread.
        Stage s;
        s.budget = 1;
        s.porter = true;
        s.delay = 1.0f / 30.0f;
        b.apply(told({a_theme(1, 1, some_files(1, "64x48-*.png", 5), some_files(1, "32x16x4-*.webm", 2, 500))}));
        int shown = 0;
        for (int i = 0; i < 6000; ++i) {
            b.tick();
            const Picture p = b.image(false);
            s.check(p);
            s.check(Peek{b}.film_frame(1));
            shown += p.id != 0;
            s.turn(b, 1'000'000);
        }
        s.copying.clear();
        holds("a renderer with little time gets there too, and never shows half a picture", s.good && shown > 5000 && Peek{b}.all()[0].resident.size() == 5);
    }
    // Of 3840x2160 and 30 a second as planes, 3.1 MB have to be sent in each of 120 refreshes.
    struct Slow { size_t budget; const char* size; uint32_t comes, files; };
    for (const Slow c : {Slow{8 * MB, "3840x2160", 3840, 3}, {3 * MB / 2, "3840x2160", 1920, 3}, {3 * MB / 2, "3840x2160", 1920, 1}, {3 * MB / 8, "1920x1080", 1920, 3}}) {
        themes::Bank b({"", 3840, 2160, {768 * MB, 128 * MB, 256 * MB}, "", 3});
        Stage s;
        s.budget = c.budget;
        s.delay = 1.0f / 30.0f;
        b.apply(told({a_theme(1, 1, {}, some_files(1, string(c.size) + "x400-*.webm", c.files, 500))}));
        Picture last;
        for (int i = 0; i < 6000; ++i) {
            if (i % 240 == 0) b.change_film(false);
            b.tick();
            last = Peek{b}.film_frame(0);
            s.held = {last.id};
            s.turn(b, 8'333'333);
        }
        compare(string("films that cannot be sent in time are opened at half the size, and others are not: ") + c.size, number(last.width), number(c.comes));
    }
    {
        themes::Bank b({"", 1920, 1080, {768 * MB, 128 * MB, 256 * MB}, "", 3});
        // Half of what each film needs in a refresh.
        Stage s;
        s.budget = 3 * MB / 4;
        s.delay = 1.0f / 30.0f;
        std::vector<std::shared_ptr<const Lists>> all;
        for (uint32_t id = 1; id <= 4; ++id) all.push_back(a_theme(id, 1, {}, some_files(id, "1920x1080x400-*.webm", 3, 500)));
        b.apply(told(all));
        int changes = 0;
        for (int i = 0; i < 6000; ++i) {
            if (i % 240 == 0) cut_both(b);
            changes += i % 600 == 599 && next(b);
            b.tick();
            s.held = {Peek{b}.film_frame(0).id, Peek{b}.film_frame(1).id};
            s.turn(b, 8'333'333);
        }
        holds("the next theme gets ready though films take all that can be sent", changes >= 9 && s.good);
    }
    const Fit hd{1920, 1080, 1, 1 << 30, 1 << 30};
    Fit f = hd;
    string sides;
    for (const auto& [w, h] : {std::pair{4032u, 3024u}, {3024u, 4032u}, {6000u, 1000u}, {640u, 480u}}) sides += number(f.side(w, h)) + " ";
    f.grow = 1.5f;
    sides += number(f.side(4032, 3024)) + " ";
    f.want = 0;
    sides += number(f.side(4032, 3024)) + " ";
    f.cap = 4 * 720 * 540;
    sides += number(f.side(4032, 3024)) + " ";
    f = hd;
    f.pixels = 1920 * 1080 / 4;
    sides += number(f.side(3840, 2160, 1.5f));
    compare("a picture is decoded as large as it is shown and no larger", sides, "1440 1080 1920 640 2160 1440 720 960");
    holds("what suits a computer", Memory::of(2ull << 30).graphics == (2ull << 30) / 12 && Memory::of(2ull << 30).main == 64 * MB && Memory::of(2ull << 30).work == 256 * MB && Memory::of(64ull << 30).graphics == 768 * MB &&
                                       Memory::of(64ull << 30, 512 * MB).graphics == 256 * MB);
}

bool mix_up(uint64_t seed) {
    Rng rng(seed);
    themes::Bank b({"", 640, 480, {20 * MB, 8 * MB, 100 * MB}, "", rng.next()});
    Stage s;
    std::vector<uint32_t> revs(6, 1);
    for (int step = 0; step < 2000; ++step) {
        switch (rng.below(60)) {
            case 0: case 1: {
                const auto id = static_cast<uint32_t>(rng.below(5) + 1);
                auto pictures = both(some_files(id, "640x480-*.png", static_cast<uint32_t>(rng.below(12))), some_files(id, "broken-*.png", static_cast<uint32_t>(rng.below(3)), 300));
                if (rng.below(2) == 0) pictures = both(pictures, some_files(id % 5 + 1, "320x480-*.png", 6));
                auto clips = some_files(id, rng.below(2) == 0 ? "64x64x*-c.gif" : "63x65x*-c.webm", static_cast<uint32_t>(rng.below(8)), 500);
                if (rng.below(3) == 0) ++revs[id];
                for (File& x : pictures) if (x.id % 3 == 0) x.rev = revs[id];
                for (File& x : clips) if (x.id % 2 == 0) x.rev = revs[id];
                b.apply(told({a_theme(id, static_cast<uint32_t>(rng.below(3)), pictures, clips, {"A", "C"})}));
                break;
            }
            case 2: b.apply(gone(static_cast<uint32_t>(rng.below(5) + 1))); break;
            case 3: next(b); break;
            case 4: s.slow = !s.slow; break;
            case 5: b.change_film(rng.below(2) == 0); break;
            case 6: s.held = {b.image(rng.below(2) == 0).id}; break;
            case 7: s.budget = 1 + rng.below(3'000'000); break;
            case 8: s.porter = !s.porter; break;
            default: break;
        }
        if (rng.below(4) > 0) b.tick();
        const bool side = rng.below(2) == 0;
        s.check(rng.below(2) == 0 ? Peek{b}.film_frame(side) : b.image(side));
        s.turn(b, rng.below(40'000'000));
        say(b, side, Use::Title);
    }
    // Everything lent is either in use or on its way.
    s.slow = s.porter = false;
    s.budget = size_t{1} << 40;
    s.settle(b);
    return s.good && s.lent.size() <= 8;
}

// A minute of film, by what it shows, each file being of a size of its own. The decoder answers when `seed` says.
string a_film(uint64_t seed) {
    themes::Bank b({"", 1920, 1080, {60 * MB, 32 * MB, 256 * MB}, "", 7, 0, true});
    Stage s;
    s.delay = 1.0f / 25.0f;
    Rng rng(seed);
    std::vector<std::shared_ptr<const Lists>> all;
    for (uint32_t id = 1; id <= 4; ++id) {
        std::vector<File> pictures, clips;
        for (uint32_t i = 1; i <= 40; ++i) pictures.push_back({id * 1000 + i, 1, id, number(id) + "/" + number(900 + i * 7) + "x" + number(id * 100) + "-a.png"});
        for (uint32_t i = 1; i <= 4; ++i) clips.push_back({id * 1000 + 500 + i, 1, id, number(id) + "/" + number(300 + i) + "x" + number(id * 100) + "x" + number(20 + i * 90) + "-a.webm"});
        all.push_back(a_theme(id, id, pictures, clips, lines("LINE ", 30)));
    }
    b.apply(told(all));
    Line l[2] = {{false, false, {}}, {true, true, {}}};
    string seen;
    for (int picture = 0; picture < 1800; ++picture) {
        s.slow = rng.below(3) == 0;
        s.turn(b, 33'333'333);
        for (int turns = 0; b.hungry(); ++turns) {
            s.slow = rng.below(4) != 0;
            s.turn(b, 0);
            if (turns > 10'000) return "waits for ever";
        }
        for (int tick = 0; tick < 4; ++tick) {
            const int at = picture * 4 + tick;
            if (at % 600 == 599) s.expect(next(b));
            for (int k = 0; k < 2; ++k) if (at % (50 + k * 30) == 0) l[k].cut(b);
            b.tick();
        }
        s.held = {l[0].picture.id, l[1].picture.id};
        for (const Line& x : l) seen += number(x.shown(b).width) + "x" + number(x.shown(b).height) + " ";
        seen += say(b, picture % 2 == 0, Use::Title) + "\n";
    }
    return s.good && b.figures().late == 0 ? seen : "bad";
}

void rendering() {
    auto b = a_bank();
    Stage s;
    s.delay = 1.0f / 60.0f;
    b.apply(told({a_theme(1, 1, some_files(1, "64x48-*.png", 5), some_files(1, "640x480x500-*.webm", 1, 500))}));
    uint64_t last = 0;
    int changes = 0, waits = 0;
    bool good = true;
    for (int i = 0; i < 3000; ++i) {
        // Answers come once in forty turns, twenty frames' worth of time.
        s.slow = (i + waits) % 40 != 0;
        s.turn(b, 8'333'333);
        while (b.hungry() && waits < 1'000'000) {
            ++waits;
            s.slow = (i + waits) % 40 != 0;
            s.turn(b, 0);
        }
        if (i == 0) b.change_film(false);
        good &= b.image(false).id != 0;
        b.tick();
        const uint64_t now = Peek{b}.film_frame(0).id;
        changes += now != last;
        last = now;
    }
    // 3000 ticks at 120 a second of a film with 60.
    holds("a program that waits while the bank is hungry never misses a frame, however slow the decoder", good && s.good && waits > 100 && b.figures().late == 0 && changes >= 1498 && changes <= 1502);
    const string first = a_film(1);
    holds("a film can be made", first.size() > 10'000);
    for (uint64_t seed = 2; seed <= 4; ++seed) compare("and comes out the same however slow the decoder is", sum(a_film(seed)), sum(first));
}

void thrift() {
    auto b = a_bank();
    Stage s;
    std::vector<std::shared_ptr<const Lists>> all;
    for (uint32_t id = 1; id <= 3; ++id) all.push_back(a_theme(id, 1, some_files(id, "20x10-*.png", 9), some_files(id, "8x8x30-*.gif", 1, 500), lines("A PHRASE TOO LONG TO FIT IN THE STRING ITSELF ", 30)));
    b.apply(told(all));
    s.settle(b);
    cut_both(b);
    // Round once, so that all of each clip is there.
    for (int i = 0; i < 500; ++i) {
        for (const bool second : {false, true}) b.frame({}, second, true);
        b.tick();
        s.turn(b, 8'000'000);
    }
    string out;
    out.reserve(200);
    bool good = true;
    const uint64_t before = allocations;
    for (int i = 0; i < 400; ++i) {
        const bool second = i % 2 == 0;
        out.clear();
        b.phrase(second, i % 3 == 0 ? Use::Title : i % 3 == 1 ? Use::Caption : Use::Rows, out);
        b.font(out);
        const Picture p = b.image(second);
        if (i % 50 == 0) b.change_film(second);
        good &= b.frame(p, second, true).id != 0;
        b.tick();
    }
    const uint64_t taken = allocations - before;
    holds("asking for pictures, films, words and fonts allocates nothing, not " + number(taken), good && taken == 0);
}

// What Blood chooses from as many files and phrases with the same seed.
string chosen(uint64_t seed, uint32_t n) {
    Rng r(seed);
    Source s;
    for (uint32_t i = 0; i < n; ++i) s.entries.push_back({i + 1, 1, i});
    const auto id = [](const Entry* e) { return e ? " " + number(e->id) : string(" -"); };
    string out = "next";
    // Every fifth file cannot be used.
    for (int i = 0; i < 40; ++i) out += id(s.next(r, [](const Entry& e) { return e.id % 5 != 0; }));
    out += " deal";
    for (int i = 0; i < 40; ++i) {
        const Entry* e = s.deal(r, [](const Entry& x) { return x.id % 7 != 0; });
        if (e) s.recent.add(e->id);
        out += id(e);
    }
    out += " words";
    const auto phrases = lines("phrase ", static_cast<int>(n));
    Said w;
    Recent other;
    for (int i = 0; i < 40; ++i) {
        const size_t k = w.next(phrases, other, r);
        if (k % 3 == 0) other.add(Said::name_of(phrases[k]));
        out += " " + number(k);
    }
    out += " lot";
    for (int i = 0; i < 40; ++i) {
        const auto k = by_lot(n, r, [](size_t x) { return x * x % 5; });
        out += k ? " " + number(*k) : " -";
    }
    return out;
}

void check(const string& folder) {
    for (const auto& r : records(folder + "/random.txt")) if (r[0] == "chosen") compare("chosen from " + r[2] + " with " + r[1], chosen(std::stoull(r[1]), static_cast<uint32_t>(std::stoul(r[2]))), r[3]);
    choosing();
    speaking();
    changing();
    failing();
    reloading();
    films();
    limits();
    for (uint64_t seed = 1; seed <= 60; ++seed) if (!mix_up(seed)) holds("whatever happens, nothing incomplete is drawn and nothing is lost: " + number(seed), false);
    rendering();
    thrift();
}

const Part part("bank", check);

}  // namespace

}  // namespace golden
