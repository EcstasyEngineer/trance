#include <algorithm>
#include <cmath>
#include <string>

#include "core/random.h"
#include "glyphs/fonts.h"
#include "glyphs/spot.h"
#include "glyphs/toy.h"
#include "json/check.h"

using namespace glyphs;
using std::string;

namespace {

// Fonts of 100 and 25 pixels in a folder that has the toy as a.ttf, b.ttf and c.ttf, and one that is broken.
struct Stand {
    string folder;
    Fonts fonts;
    std::vector<Patch> patches;

    explicit Stand(std::uint32_t height = 300, std::size_t limit = 8, const toy::Data& data = toy::font())
        : folder(toy::folder_with({"a.ttf", "b.ttf", "c.ttf"}, data)), fonts(folder, height, limit) {}
    ~Stand() { toy::remove(folder, {"a.ttf", "b.ttf", "c.ttf"}); }

    const Font& font(const char* path = "a.ttf") {
        for (;;) {
            if (const Font* f = fonts.choose(path)) return *f;
            wait();
        }
    }
    void wait() {
        fonts.wait();
        for (Patch& p : fonts.patches) patches.push_back(std::move(p));
        fonts.patches.clear();
    }
    std::vector<Corner> set(const string& text, float& w, float& h, Kind kind = Kind::Large, const char* path = "a.ttf") {
        while (!fonts.ready(font(path), text, kind)) wait();
        std::vector<Corner> out;
        Setter s(font(path), kind, out);
        s.add(text);
        s.centre();
        w = s.width();
        h = s.height();
        return out;
    }
    std::vector<Corner> set(const string& text) {
        float w, h;
        return set(text, w, h);
    }
    std::pair<float, float> size(const string& text) {
        std::pair<float, float> s;
        set(text, s.first, s.second);
        return s;
    }
    // The alpha of a texel, `dx` and `dy` into the letter with this corner.
    int alpha(const Corner& c, std::uint32_t dx, std::uint32_t dy, std::uint64_t atlas) const {
        const std::uint32_t x = static_cast<std::uint32_t>(c.u) + dx, y = static_cast<std::uint32_t>(c.v) + dy;
        for (const Patch& p : patches)
            if (p.atlas == atlas && x >= p.x && x < p.x + p.w && y >= p.y && y < p.y + p.h) return p.alpha[(y - p.y) * p.w + x - p.x];
        return -1;
    }
    std::uint64_t large() { return font().atlas(Kind::Large); }
};

using Pair = std::pair<float, float>;
Pair px(int w, int h) { return {static_cast<float>(w), static_cast<float>(h)}; }

TEST("a letter is measured by its box, not by its advance") {
    Stand s;
    CHECK(!s.font().failed());
    CHECK(s.size("A") == px(50, 70));
    // Advance 70, kerning -10, then a circle 100 wide, from the square's left edge at 10.
    CHECK(s.size("AB") == px(150, 100));
    CHECK(s.size("A A") == px(145, 70));
    CHECK(s.size("A\tA") == px(220, 70));
    CHECK(s.size("A\nA") == px(50, 170));
}

TEST("corners lie around the middle and cover the letter's texels") {
    Stand s;
    const auto c = s.set("AC");
    CHECK(c.size() == 8 && c[0].x == -65 && c[0].y == -35 && c[2].x == -15 && c[2].y == 35 && c[4].x == 15 && c[6].x == 65);
    CHECK(s.alpha(c[0], 0, 0, s.large()) == 255 && s.alpha(c[0], 49, 69, s.large()) == 255 && s.alpha(c[0], 50, 0, s.large()) == 0);
}

TEST("curves are smooth and filled") {
    Stand s;
    const auto c = s.set("B");
    CHECK(s.alpha(c[0], 50, 50, s.large()) == 255 && s.alpha(c[0], 0, 0, s.large()) == 0);
    int sum = 0;
    for (std::uint32_t y = 0; y < 100; ++y)
        for (std::uint32_t x = 0; x < 100; ++x) sum += s.alpha(c[0], x, y, s.large());
    // Four quadratic corners of a square leave out a sixth of it.
    CHECK(std::fabs(static_cast<float>(sum) / 255 / 10000 - 5.0f / 6) < 0.002f);
}

TEST("a character is one letter however many bytes it takes, and invisible ones are none") {
    Stand s;
    // Two that no font has, for they are not characters: a box each, and they share it.
    const auto c = s.set("\ufeffA\U000EFFFE\u200d\ufe0f\U000EFFFF");
    CHECK(c.size() == 3 * 4 && c[4].u == c[8].u && c[4].v == c[8].v);
    CHECK(s.size("A\u00a0A") == s.size("A A"));
}

TEST("text that is no UTF-8 is set all the same") {
    Stand s;
    CHECK(s.set("A\xFF\xC3").size() >= 4 && s.set("\xE2\x82").size() <= 8 && s.set("\xF0\x9F\x98").size() <= 12);
}

TEST("an accent of its own sits over the middle of its letter, and a second one over the first") {
    Stand s;
    const auto c = s.set("B\u0301\u0302\u0323A");
    CHECK(c.size() == 5 * 4);
    if (c.size() != 20) return;
    CHECK(std::fabs((c[4].x + c[5].x) / 2 - (c[0].x + c[1].x) / 2) <= 0.5f);
    // Above, higher still, below; and the next letter where it would be without them.
    CHECK(c[6].y < c[0].y && c[10].y < c[4].y && c[12].y > c[2].y);
    const auto plain = s.set("BA");
    CHECK(c[16].x - c[0].x == plain[4].x - plain[0].x);
}

TEST("text without ink has no size") {
    Stand s;
    CHECK(s.size(" ") == px(0, 0) && s.set("").empty());
}

TEST("a font that cannot be read borrows every letter from Windows") {
    Stand s(300, 8, {1, 2, 3});
    CHECK(s.font().failed() && s.set("hello").size() == 5 * 4);
    CHECK(s.font("missing.ttf").failed());
}

TEST("letters come once, each in a place of its own, and keep it when the atlas grows") {
    Stand s(60);
    const auto first = s.set("A");
    // 10 by 14 pixels, and two more on every side.
    CHECK(!s.patches.empty() && s.patches[0].size == 128 && s.patches[0].w == 14 && s.patches[0].h == 18);
    string text = "A";
    for (int i = 0; i < 90; ++i) text += {static_cast<char>(0xD0 + (i + 16) / 64), static_cast<char>(0x80 + (i + 16) % 64)};
    const auto c = s.set(text);
    CHECK(c[0].u == first[0].u && c[0].v == first[0].v && s.patches.back().size == 256);
    const std::uint64_t large = s.large();
    for (std::size_t i = 0; i < s.patches.size(); ++i)
        for (std::size_t k = 0; k < i; ++k) {
            const Patch &a = s.patches[i], &b = s.patches[k];
            if (a.atlas != large || b.atlas != large) continue;
            CHECK(a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y);
        }
}

TEST("the alphabet is drawn by itself, and then nothing more") {
    Stand s;
    s.font();
    for (int i = 0; i < 40; ++i) s.wait();
    const std::size_t before = s.patches.size();
    CHECK(s.fonts.ready(s.font(), "ABCABC zy!?\u2019", Kind::Large) && s.fonts.ready(s.font(), "ABCABC zy!?", Kind::Small));
    s.wait();
    CHECK(before == s.patches.size());
}

TEST("the font unused for longest goes, and its letters with it") {
    Stand s(300, 2);
    const std::uint64_t a = s.font("a.ttf").atlas(Kind::Large);
    const std::uint64_t b = s.font("b.ttf").atlas(Kind::Large);
    CHECK(a != b && s.font("a.ttf").atlas(Kind::Large) == a);
    s.font("c.ttf");
    CHECK(s.fonts.gone == std::vector<std::uint64_t>({b, b + 1}));
    CHECK(s.font((s.folder + "/a.ttf").c_str()).atlas(Kind::Large) != a);
}

TEST("another show forgets the fonts, and what was still being drawn") {
    Stand s;
    s.fonts.ready(s.font(), "ABC", Kind::Large);
    const std::uint64_t old = s.large();
    s.fonts.choose("b.ttf");
    s.fonts.move_to("nowhere");
    CHECK(std::count(s.fonts.gone.begin(), s.fonts.gone.end(), old) == 1);
    s.wait();
    CHECK(s.patches.empty() && s.font().failed());
}

TEST("setting text allocates nothing once there is room") {
    Stand s;
    const string text = "AB C\u0301 A and more than fits inside a string";
    std::vector<Corner> out = s.set(text);
    const std::size_t n = out.size();
    out.reserve(n * 2);
    const Corner* const at = out.data();
    Setter t(s.font(), Kind::Large, out);
    t.add(text);
    CHECK(out.data() == at && out.size() == 2 * n);
}

TEST("what is added piece by piece is what comes of all at once") {
    Stand s;
    const auto whole = s.set("AB CA");
    std::vector<Corner> out;
    Setter t(s.font(), Kind::Large, out);
    for (const char* piece : {"A", "B ", "CA"}) t.add(piece);
    t.centre();
    CHECK(out == whole);
}

TEST("a new spot is on screen and clearly elsewhere") {
    core::Rng r(5);
    Spot spot;
    for (int i = 0; i < 500; ++i) {
        const Spot next = spot.next([&](std::uint32_t n) { return static_cast<std::uint32_t>(r.below(n)); });
        CHECK(std::fabs(next.x - spot.x) >= 0.125f && std::fabs(next.y - spot.y) >= 0.25f);
        CHECK(std::fabs(next.x) < 0.5f && std::fabs(next.y) >= 0.125f && std::fabs(next.y) < 1);
        spot = next;
    }
}

// Draws every letter of a font, however broken.
int draw_all(toy::Data data) {
    int drawn = 0;
    std::vector<float> cover;
    try {
        const Face f(std::move(data));
        for (std::uint32_t c = 32; c < 70; ++c) {
            try {
                std::vector<Seg> segs;
                const std::uint32_t g = f.glyph_of(c);
                f.advance(g);
                f.outline(g, segs);
                const Box box = fit(segs, 4.0 / f.upem());
                if (box.width <= 32 && box.height <= 16) drawn += !paint(segs, box, 2, cover).empty();
            } catch (const BadFont&) {
            }
        }
    } catch (const BadFont&) {
    }
    CHECK(std::all_of(cover.begin(), cover.end(), [](float x) { return x == 0; }));
    return drawn;
}

TEST("a damaged font harms nobody") {
    core::Rng r(11);
    const toy::Data good = toy::font();
    CHECK(draw_all(good) > 0);
    for (int i = 0; i < 20'000; ++i) {
        toy::Data d = good;
        for (std::uint64_t n = 1 + r.below(6); n; --n) d[r.below(d.size())] = static_cast<std::uint8_t>(r.below(256));
        if (r.below(2)) d.resize(r.below(d.size()));
        draw_all(std::move(d));
    }
}

bool runs(const Cff& c, Bytes d, std::vector<Seg>& out) {
    try {
        cff_outline(c, d, 0, out);
        return true;
    } catch (const BadFont&) {
        return false;
    }
}

TEST("random charstrings harm nobody") {
    core::Rng r(3);
    for (int i = 0; i < 20'000; ++i) {
        toy::Data d(r.below(200));
        for (auto& b : d) b = static_cast<std::uint8_t>(r.below(256));
        const Index whole{.count = 1, .size = 1, .offsets = 0, .data = 0, .end = d.size()};
        std::vector<Seg> out;
        runs({.strings = whole, .globals = whole, .locals = {whole}}, d, out);
    }
}

// One charstring, `n` times `code`, with a single subroutine.
std::pair<bool, std::vector<Seg>> charstring(toy::Data code, toy::Data subr, std::size_t n = 1) {
    toy::Data d{4};
    const auto put = [&](std::size_t v) {
        for (int s = 24; s >= 0; s -= 8) d.push_back(static_cast<std::uint8_t>(v >> s));
    };
    put(1);
    put(1 + code.size() * n);
    d.insert(d.end(), {1, 1, static_cast<std::uint8_t>(1 + subr.size())});
    const std::size_t start = d.size();
    for (std::size_t i = 0; i < n; ++i) d.insert(d.end(), code.begin(), code.end());
    d.insert(d.end(), subr.begin(), subr.end());
    const Cff c{.strings = {.count = 1, .size = 4, .offsets = 1, .data = start - 1}, .locals = {{.count = 1, .size = 1, .offsets = 10, .data = start + code.size() * n - 1}}};
    std::vector<Seg> out;
    const bool ok = runs(c, d, out);
    return {ok, out};
}

TEST("charstrings run hints, subroutines, curves and flex") {
    // 0 0 hstem, 10 20 rmoveto, -107 callsubr {30 hlineto return}, hintmask with a byte, 1..6 rrcurveto, endchar.
    const auto [ok, out] = charstring({139, 139, 1, 149, 159, 21, 32, 10, 19, 255, 140, 141, 142, 143, 144, 145, 8, 14}, {169, 6, 11});
    CHECK(ok && out.size() == 3);
    if (out.size() != 3) return;
    CHECK(out[0].kind == Seg::Move && out[0].a.x == 10 && out[0].a.y == 20);
    CHECK(out[1].kind == Seg::Line && out[1].a.x == 40 && out[1].a.y == 20);
    CHECK(out[2].kind == Seg::Cubic && out[2].c.x == 49 && out[2].c.y == 32);
    // hflex: both ends on one line.
    const auto [good, flex] = charstring({139, 139, 21, 149, 149, 159, 149, 149, 149, 149, 12, 34, 14}, {11});
    CHECK(good && flex.size() == 3 && flex.back().c.x == 60 && flex.back().c.y == 0);
}

TEST("a hostile charstring runs out of steps, calls, operands and pieces") {
    // `1 hlineto` over and over: fine while short, stopped by its pieces when long.
    CHECK(charstring({140, 6}, {11}, 1000).first && charstring({140, 6}, {11}, 1000).second.size() == 1000);
    const auto [drawn, pieces] = charstring({140, 6}, {11}, 1'000'000);
    CHECK(!drawn && pieces.size() <= 20'001);
    // Hints draw nothing, so only the steps stop them.
    CHECK(charstring({140, 140, 1}, {11}, 1000).first && !charstring({140, 140, 1}, {11}, 1'000'000).first);
    // A subroutine that calls itself, and numbers without an operator.
    CHECK(!charstring({32, 10}, {32, 10}).first && !charstring({140}, {11}, 600).first);
}

TEST("a letter of letters that never ends stops, and one too large to draw shows nothing") {
    toy::Data data = toy::font();
    const toy::Data part{0, 3, 0, 2, 0, 100};
    const auto at = std::search(data.begin(), data.end(), part.begin(), part.end());
    CHECK(at != data.end());
    // Makes the C of itself instead of the A.
    at[3] = 4;
    Stand s(300, 8, data);
    CHECK(s.set("C").empty());
    std::vector<Seg> segs{{Seg::Move, {0, 0}, {}, {}}, {Seg::Line, {1e30f, 0}, {}, {}}, {Seg::Line, {0, 100}, {}, {}}};
    CHECK(fit(segs, 1).width == 0);
    segs = {{Seg::Move, {0, 0}, {}, {}}, {Seg::Line, {NAN, 5}, {}, {}}, {Seg::Line, {0, 100}, {}, {}}};
    CHECK(fit(segs, 1).width == 0);
}

TEST("a curve along the last row stays in the picture") {
    for (std::uint32_t h = 1; h < 300; ++h)
        for (const float bend : {40.0f, 90.0f, 200.0f})
            for (const double scale : {1.0, -1.0}) {
                // Upside down too, so that both flat curves are the last row once.
                const float y = -static_cast<float>(h);
                std::vector<Seg> segs{{Seg::Move, {0, 0}, {}, {}}, {Seg::Quad, {bend, 0}, {10, 0}, {}}, {Seg::Line, {10, y}, {}, {}}, {Seg::Cubic, {bend, y}, {bend / 2, y}, {0, y}}};
                const Box box = fit(segs, scale);
                std::vector<float> cover;
                CHECK(box.height == h && !paint(segs, box, 2, cover).empty());
                CHECK(cover.size() == (std::size_t{box.width} + 2) * h && std::all_of(cover.begin(), cover.end(), [](float x) { return x == 0; }));
            }
}

TEST("kerning tables laid over each other do not fill the memory, and sums are held") {
    // 65535 tables of no length, so all of them are the first, with 1000 pairs each.
    toy::Data t;
    toy::put(t, {0, 0, 65535, 0, 0, 1, 1000, 0, 0, 0});
    for (int i = 0; i < 3000; ++i) toy::put(t, {1});
    bool refused = false;
    try {
        read_kern(t, 2);
    } catch (const BadFont&) {
        refused = true;
    }
    CHECK(refused);
    // Three times 40000 times the same pair.
    t.clear();
    toy::put(t, {0, 0, 3, 0, 0, 1, 40000, 0, 0, 0});
    for (int i = 0; i < 120'000; ++i) toy::put(t, {0x7FFF});
    const auto pairs = read_kern(t, 2);
    CHECK(pairs.size() == 1 && pairs[0].value == MOST_KERN);
}

// What FreeType 2.6.1 says without hinting.
TEST("Arial has FreeType's measures") {
    Stand s(1080);
    const char* const arial = "C:/Windows/Fonts/arial.ttf";
    CHECK(!s.font(arial).failed());
    const auto size = [&](const char* text) {
        Pair p;
        s.set(text, p.first, p.second, Kind::Large, arial);
        return p;
    };
    // A is -1..241 by 0..258, g is 11..177 by -76..191, and lines are 414 apart.
    CHECK(size("A") == px(242, 258) && size("g") == px(166, 267) && size("A\nA").second == 414 + 258);
    // Advance 240, kerning -152 units: AV is tighter than A and V apart.
    const float v = size("V").first, av = size("AV").first;
    CHECK(av < 240 + v && av > 200 + v);
}

TEST("Windows' fonts fill in what Arial and Impact lack") {
    const std::pair<const char*, const char*> texts[] = {{"arial.ttf", "\u6df1\u304f\u3001\u843d\u3061\u3066"},
                                                         {"arial.ttf", "\u304f\uc228\uc744 \uc26c\uc138\uc694"},
                                                         {"impact.ttf", "\u041f\u0440\u0438\u0432\u0435\u0442 \u039a\u03b1\u03bb\u03ae \u1ec7"},
                                                         {"arial.ttf", "\u0e19\u0e2d\u0e19 \u2605 \U0001F642"}};
    for (const auto& [name, text] : texts) {
        Stand s(300);
        const string path = string("C:/Windows/Fonts/") + name;
        float w, h;
        // The box for what no font has; every letter has to differ from it.
        const auto box = s.set("\U000EFFFE", w, h, Kind::Large, path.c_str());
        const auto c = s.set(text, w, h, Kind::Large, path.c_str());
        CHECK(!c.empty() && !box.empty());
        for (std::size_t i = 0; i < c.size(); i += 4) CHECK(c[i].u != box[0].u || c[i].v != box[0].v);
    }
    // The accent of a letter in two parts lands within a few pixels of the ready-made one.
    Stand s(540);
    for (const auto& [one, two] : {std::pair("\u00e9", "e\u0301"), std::pair("\u00c9", "E\u0301"), std::pair("\u00fc", "u\u0308")}) {
        Pair a, b;
        s.set(one, a.first, a.second, Kind::Large, "C:/Windows/Fonts/arial.ttf");
        s.set(two, b.first, b.second, Kind::Large, "C:/Windows/Fonts/arial.ttf");
        CHECK(std::fabs(a.first - b.first) <= 3 && std::fabs(a.second - b.second) <= 14);
    }
}

}  // namespace

int main() { return check::run(); }
