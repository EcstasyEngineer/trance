// Pixels from textures, in a window that is never shown.
#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <new>

#include "core/clock.h"
#include "core/random.h"
#include "glyphs/spot.h"
#include "json/check.h"
#include "lang/lang.h"
#include "render/made_up.h"
#include "render/png.h"
#include "render/reference.h"
#include "stage/screen.h"
#include "visual/visual.h"

namespace {
// Only what this thread asks for.
thread_local bool counting = false;
std::size_t allocated = 0;
}  // namespace
void* operator new(std::size_t n) {
    if (counting) ++allocated;
    if (void* const p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace render;
using made_up::Data;
using made_up::Shelf;
using std::string;

namespace {

constexpr std::uint32_t W = 160, H = 100;
constexpr const char* ARIAL = "C:/Windows/Fonts/arial.ttf";

struct Stand {
    std::unique_ptr<stage::Screen> screen;
    std::unique_ptr<Renderer> r;
    stage::Gl gl;
    Canvas canvas, eyes;

    explicit Stand(std::uint32_t height = 300) {
        string why;
        screen = stage::Screen::open(L"trance test", {.framed = std::pair(64, 64), .vsync = false, .unmapped = true}, why);
        r = Renderer::open("", height, ARIAL, why);
        if (!r) std::puts(why.c_str());
        gl.load(why);
        r->style = {0.5f, {0.9f, 0.1f, 0.5f, 0.4f}, {0.1f, 0, 0.3f, 0.7f}, {1, 0.9f, 0.8f, 0.9f}, {0.2f, 0, 0.4f, 0.6f}};
        r->canvas(canvas, W, H);
    }
    ~Stand() {
        CHECK(glGetError() == 0);
        r->drop(canvas);
    }
    Target target(float eye = 0) const { return {canvas.framebuffer, W, H, eye}; }
    // Waits until all of it is there.
    void lend(Shelf& s) {
        while (!s.empty()) {
            r->trade(s);
            Sleep(0);
        }
    }
    core::Picture put(core::Picture p, std::uint32_t seed) {
        Shelf s;
        s.add(p, made_up::pixels(p.width, p.height, seed));
        lend(s);
        return p;
    }
    // One of the caller's own.
    GLuint raw(std::uint32_t w, std::uint32_t h, const void* data, GLenum kind = GL_RGBA) {
        GLuint name;
        glGenTextures(1, &name);
        glBindTexture(GL_TEXTURE_2D, name);
        for (const GLenum side : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, side, GL_CLAMP);
        for (const GLenum way : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, way, GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, kind, GL_UNSIGNED_BYTE, data);
        return name;
    }
    // Top row first.
    Data read() {
        Data d(W * H * 4), out;
        gl.BindFramebuffer(stage::FRAMEBUFFER, canvas.framebuffer);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, d.data());
        for (std::uint32_t y = H; y--;) out.insert(out.end(), d.begin() + y * W * 4, d.begin() + (y + 1) * W * 4);
        return out;
    }
    Data drawn(const core::Frame& f, float eye = 0) {
        r->draw(f, target(eye));
        return read();
    }
};

struct Difference {
    int most = 0, over = 0;
};
Difference differ(const Data& a, const Data& b) {
    Difference d;
    CHECK(a.size() == b.size());
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        const int x = std::abs(a[i] - b[i]);
        d.most = std::max(d.most, x);
        d.over += x > 2;
    }
    return d;
}
bool lit(const Data& d) {
    for (std::size_t i = 0; i < d.size(); ++i)
        if (i % 4 != 3 && d[i]) return true;
    return false;
}

core::draw::Picture show(core::Picture p, float alpha = 1, float origin = 0, float zoom = 0) { return {p, alpha, origin, zoom, core::Slot::Primary}; }
core::Frame frame(std::vector<core::Command> c) { return {.commands = std::move(c)}; }

// The renderer's zoom goes by the style, the reference's does not.
void old_picture(Reference& c, GLuint texture, const core::draw::Picture& d) { c.image(texture, d.picture, d.alpha, d.origin, zoomed(d.origin, d.zoom, c.style.zoom)); }

TEST("pictures are as they were in every shape, zoom and eye") {
    Stand s;
    Reference c(s.r->style);
    // Smooth, and at least 256 across: smaller ones fade at the edge, and there the old corners show where the colour jumps.
    const std::pair<std::uint32_t, std::uint32_t> shapes[] = {{320, 200}, {256, 256}, {1280, 256}, {256, 1152}};
    const std::pair<float, float> zooms[] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {0.5f, 0.2f}, {1.0f, 0.3f}, {0.3f, 0.9f}, {0.4f, 0.4f}};
    for (std::size_t i = 0; i < 4; ++i) {
        const core::Picture p = s.put({i + 1, shapes[i].first, shapes[i].second}, 0);
        const Data pixels = made_up::pixels(p.width, p.height, 0);
        const GLuint texture = s.raw(p.width, p.height, pixels.data());
        for (const float eye : {0.0f, -0.19f, 0.19f, 4.1f})
            for (const auto& [origin, zoom] : zooms) {
                // Its tiles would be a third of a pixel across: both ways flicker, each in its own.
                if (i >= 2 && origin == 1) continue;
                const auto d = show(p, 1, origin, zoom);
                const Data mine = s.drawn(frame({d}), eye);
                c.begin(s.target(eye));
                old_picture(c, texture, d);
                CHECK(lit(mine) && differ(mine, s.read()).over == 0);
            }
        glDeleteTextures(1, &texture);
    }
    CHECK(s.r->missing == 0);
}

TEST("pictures fade over each other as they did") {
    Stand s;
    Reference c(s.r->style);
    const core::Picture p = s.put({1, 96, 64}, 3);
    const Data pixels = made_up::pixels(96, 64, 3);
    const GLuint texture = s.raw(96, 64, pixels.data());
    const std::vector<core::Command> all{show(p, 1, 0, 0.2f), show(p, 0.5f, 0, 0.6f), show(p, 0.25f, 0.5f, 0.1f)};
    const Data mine = s.drawn(frame(all));
    CHECK(s.r->drawn() == 3);
    c.begin(s.target());
    for (const auto& d : all) old_picture(c, texture, std::get<core::draw::Picture>(d));
    CHECK(differ(mine, s.read()).over == 0);
    glDeleteTextures(1, &texture);
}

TEST("a picture is upright, and nothing is drawn beyond the planes") {
    Stand s;
    Data d;
    for (std::uint32_t y = 0; y < H; ++y)
        for (std::uint32_t x = 0; x < W; ++x) d.insert(d.end(), {static_cast<std::uint8_t>(y < H / 2 ? 255 : 0), static_cast<std::uint8_t>(x < W / 2 ? 255 : 0), 0, 255});
    Shelf shelf;
    const core::Picture p{1, W, H};
    shelf.add(p, d);
    s.lend(shelf);
    const Data got = s.drawn(frame({show(p)}));
    const auto at = [&](std::size_t x, std::size_t y) { return std::pair<int, int>(got[(y * W + x) * 4], got[(y * W + x) * 4 + 1]); };
    CHECK(at(20, 20) == std::pair(255, 255) && at(140, 20) == std::pair(255, 0));
    CHECK(at(20, 80) == std::pair(0, 255) && at(140, 80) == std::pair(0, 0));
    for (const float zoom : {2.4f, -0.6f, NAN}) CHECK(!lit(s.drawn(frame({show(p, 1, 0, zoom)}))));
}

TEST("every spiral is as it was, for every eye") {
    Stand s;
    Reference c(s.r->style);
    for (const float eye : {0.0f, -0.19f, 0.19f, -4.128f})
        for (std::uint32_t kind = 0; kind < 7; ++kind) {
            const core::draw::Spiral d{0.3f, 360 / (1 + kind % 6), kind};
            const Data mine = s.drawn(frame({d}), eye);
            c.begin(s.target(eye));
            c.spiral(d);
            CHECK(lit(mine) && differ(mine, s.read()).over == 0);
        }
}

// Letters laid out beside the renderer, in an atlas of their own.
struct Letters {
    glyphs::Fonts fonts;
    std::vector<glyphs::Patch> patches;
    explicit Letters(std::uint32_t height) : fonts("", height) {}
    const glyphs::Font& ready(std::string_view text, glyphs::Kind kind) {
        for (;; take()) {
            const glyphs::Font* const f = fonts.choose(ARIAL);
            if (f && fonts.ready(*f, text, kind)) return *f;
        }
    }
    void take() {
        fonts.wait();
        std::move(fonts.patches.begin(), fonts.patches.end(), std::back_inserter(patches));
        fonts.patches.clear();
    }
    std::vector<glyphs::Corner> set(std::string_view text, glyphs::Kind kind, float& w, float& h) {
        std::vector<glyphs::Corner> out;
        glyphs::Setter t(ready(text, kind), kind, out);
        t.add(text);
        t.centre();
        w = t.width();
        h = t.height();
        return out;
    }
    GLuint atlas(Stand& s, glyphs::Kind kind, std::uint32_t& size) {
        const std::uint64_t id = fonts.choose(ARIAL)->atlas(kind);
        size = 0;
        for (const auto& p : patches)
            if (p.atlas == id) size = std::max(size, p.size);
        Data d(std::size_t{size} * size * 4, 255);
        for (std::size_t i = 3; i < d.size(); i += 4) d[i] = 0;
        for (const auto& p : patches)
            for (std::uint32_t y = 0; p.atlas == id && y < p.h; ++y)
                for (std::uint32_t x = 0; x < p.w; ++x) d[((p.y + y) * std::size_t{size} + p.x + x) * 4 + 3] = p.alpha[y * p.w + x];
        return s.raw(size, size, d.data());
    }
};

core::Frame worded(std::vector<core::Command> c) {
    core::Frame f = frame(std::move(c));
    f.font = f.small_font = ARIAL;
    f.title = "drift down";
    f.caption = "softly";
    f.rows = {"let go", "deeper and deeper", "drift", "watch the spiral turn", "breathe"};
    f.title_stamp = f.caption_stamp = f.rows_stamp = 1;
    return f;
}

TEST("titles, rows and captions are as they were, for every eye") {
    Stand s;
    Reference c(s.r->style);
    Letters l(300);
    const core::Frame f = worded({core::draw::Title{0.2f, 0.6f, 0.5f, 0.1f}}), g = worded({core::draw::Subtext{0.7f, 0.4f}}), k = worded({core::draw::SmallSubtext{0.7f, 0.4f, 0.25f, -0.5f}});
    s.r->settle(f);
    float w, h, cw, ch;
    const auto title = l.set(f.title, glyphs::Kind::Large, w, h);
    const auto caption = l.set(f.caption, glyphs::Kind::Small, cw, ch);
    for (const auto& row : f.rows) l.ready(row, glyphs::Kind::Small);
    std::uint32_t large, tiny;
    const GLuint big = l.atlas(s, glyphs::Kind::Large, large), little = l.atlas(s, glyphs::Kind::Small, tiny);
    const float bl = static_cast<float>(large), sl = static_cast<float>(tiny);
    for (const float eye : {0.0f, -0.19f, 0.19f}) {
        const View v{W, H, eye != 0};
        const Colour faint = quantise(s.r->style.shadow, 0.7f);
        Data mine = s.drawn(f, eye);
        const float scale = title_scale(w, h, v);
        c.begin(s.target(eye));
        c.text(big, bl, title, quantise(s.r->style.shadow, 1), 1.2f * scale, 0, 0, 0.5f, 0.3f);
        c.text(big, bl, title, quantise(s.r->style.words, 1), scale, 0, 0, 0.2f, 0.4f);
        CHECK(lit(mine) && differ(mine, s.read()).over == 0);

        mine = s.drawn(g, eye);
        std::vector<glyphs::Corner> corners;
        const Rows rows = compose(*l.fonts.choose(ARIAL), g.rows, v, corners);
        const std::span<const glyphs::Corner> all(corners);
        c.begin(s.target(eye));
        c.text(little, sl, all.first(rows.centre), faint, rows.scale, 0, 0, 0, 0);
        c.text(little, sl, all.subspan(rows.centre), faint, rows.scale, 0, 0, 0.4f, 0.4f);
        CHECK(lit(mine) && differ(mine, s.read()).over == 0);

        mine = s.drawn(k, eye);
        c.begin(s.target(eye));
        c.text(little, sl, caption, faint, caption_height(v) / (ch / H), 0.125f, -0.25f, 0.4f, 0.4f);
        CHECK(lit(mine) && differ(mine, s.read()).over == 0);
    }
    glDeleteTextures(1, &big);
    glDeleteTextures(1, &little);
    CHECK(s.r->missing == 0);
}

// A pattern's host with six pictures and no bank.
struct Host final : core::Host {
    explicit Host(std::uint64_t seed) : rng(seed) {}
    core::Rng rng;
    core::Frame f = worded({});
    core::Picture pictures[6];
    std::uint64_t cuts = 0, ticks = 0;
    float phase = 0;
    glyphs::Spot spot;
    core::Picture get_image(bool) override { return pictures[++cuts % 6]; }
    void change_film(bool) override {}
    void change_title(bool) override {
        ++f.title_stamp;
        f.title = f.rows[f.title_stamp % 5];
    }
    void change_rows(bool) override { ++f.rows_stamp; }
    void change_caption(bool) override {
        ++f.caption_stamp;
        f.caption = f.rows[f.caption_stamp % 5];
        spot = spot.next([&](std::uint32_t n) { return random(n); });
    }
    std::uint32_t random(std::uint32_t n) override { return static_cast<std::uint32_t>(rng.below(n)); }
    void turn_spiral(float amount) override {
        phase -= amount / (32 * std::sqrt(60.0f));
        phase -= std::floor(phase);
    }
    void draw_picture(core::Anim anim, core::Picture p, float alpha, float origin, float zoom, core::Slot slot) override {
        if (anim != core::Anim::None) p = pictures[ticks / 4 % 6];
        if (p.id) f.commands.push_back(core::draw::Picture{p, alpha, origin, zoom, slot});
    }
    void draw_title(const core::draw::Title& t) override { f.commands.push_back(t); }
    void draw_rows(const core::draw::Subtext& t) override { f.commands.push_back(t); }
    void draw_caption(float alpha, float origin) override { f.commands.push_back(core::draw::SmallSubtext{alpha, origin, spot.x, spot.y}); }
    void draw_spiral() override { f.commands.push_back(core::draw::Spiral{phase, 60, static_cast<std::uint32_t>(cuts % 7)}); }
};

// Beside this, 112 outputs that Blood's own renderer drew of the eight patterns were compared once, and none was off by more than 1.
TEST("all eight patterns are drawn as they were") {
    Stand s;
    Reference c(s.r->style);
    const std::pair<std::uint32_t, std::uint32_t> shapes[] = {{960, 540}, {512, 768}, {1500, 300}, {300, 1200}, {1280, 720}, {640, 640}};
    GLuint textures[6];
    core::Picture pictures[6];
    for (std::uint32_t i = 0; i < 6; ++i) {
        pictures[i] = s.put({i + 1, shapes[i].first, shapes[i].second}, 0);
        const Data d = made_up::pixels(pictures[i].width, pictures[i].height, 0);
        textures[i] = s.raw(pictures[i].width, pictures[i].height, d.data());
    }
    int pieces = 0;
    for (const auto& b : lang::BUILTINS) {
        lang::Error why;
        auto playing = visual::Playing::open(b.source, why);
        CHECK(playing);
        if (!playing) continue;
        Host host(7);
        std::copy(std::begin(pictures), std::end(pictures), host.pictures);
        for (int t = 0; t < 400; ++t) {
            if (playing->done()) playing->restart();
            playing->tick(host);
            ++host.ticks;
            host.f.commands.clear();
            playing->render(host, 1 / 120.0, 0);
            if (t % 37 != 5) continue;
            s.r->settle(host.f);
            for (const float eye : {0.0f, -4.128f}) {
                const Data mine = s.drawn(host.f, eye);
                CHECK(lit(mine));
                // Words have a test of their own; here all else, in its order.
                core::Frame f = host.f;
                std::erase_if(f.commands, [](const core::Command& x) { return !std::holds_alternative<core::draw::Picture>(x) && !std::holds_alternative<core::draw::Spiral>(x); });
                const Data bare = s.drawn(f, eye);
                c.begin(s.target(eye));
                for (const auto& x : f.commands) {
                    ++pieces;
                    if (const auto* p = std::get_if<core::draw::Picture>(&x)) old_picture(c, textures[p->picture.id - 1], *p);
                    else c.spiral(std::get<core::draw::Spiral>(x));
                }
                CHECK(differ(bare, s.read()).over == 0);
            }
        }
    }
    CHECK(pieces > 200 && s.r->missing == 0);
    glDeleteTextures(6, textures);
}

// Films as planes.

struct Film {
    Data planes, rgba;
};
// Smooth colours, so that how the few values of colour are spread does not matter; the same in RGBA.
Film film(std::uint32_t w, std::uint32_t h, const core::Colours& k, bool alpha) {
    const std::uint32_t across = (w + 1) & ~1u, low = (h + 1) / 2;
    Film f{Data(std::size_t{across} * (h + low + (alpha ? h : 0))), Data(std::size_t{w} * h * 4)};
    const auto u = [&](float x) { return 60 + 120 * x / static_cast<float>(w); };
    const auto v = [&](float y) { return 200 - 130 * y / static_cast<float>(h); };
    for (std::uint32_t y = 0; y < low; ++y)
        for (std::uint32_t x = 0; x < across / 2; ++x) {
            f.planes[(h + y) * across + x] = static_cast<std::uint8_t>(std::lround(u(static_cast<float>(2 * x) + 1)));
            f.planes[(h + y) * across + across / 2 + x] = static_cast<std::uint8_t>(std::lround(v(static_cast<float>(2 * y) + 1)));
        }
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint8_t l = static_cast<std::uint8_t>(90 + 60 * (x + y) / (w + h)), a = static_cast<std::uint8_t>(alpha ? 255 * y / h : 255);
            f.planes[y * across + x] = l;
            if (alpha) f.planes[(h + low + y) * across + x] = a;
            const float g = (static_cast<float>(l) / 255 - k.black) * k.y, cb = (u(static_cast<float>(x) + 0.5f) - 128) / 255, cr = (v(static_cast<float>(y) + 0.5f) - 128) / 255;
            const float c[] = {g + k.rv * cr, g + k.gu * cb + k.gv * cr, g + k.bu * cb};
            std::uint8_t* const to = &f.rgba[(y * w + x) * 4];
            for (int i = 0; i < 3; ++i) to[i] = static_cast<std::uint8_t>(std::lround(std::clamp(c[i], 0.0f, 1.0f) * 255));
            to[3] = a;
        }
    return f;
}

TEST("a film handed over as planes looks as it does in colours") {
    Stand s;
    // What BT.709 and BT.601 say, one for each size.
    const core::Colours high{16 / 255.0f, 1.164384f, 1.792741f, -0.213249f, -0.532909f, 2.112402f}, full{0, 1, 1.402f, -0.344136f, -0.714136f, 1.772f};
    std::uint64_t id = 0;
    for (const auto& [w, h] : {std::pair(320u, 200u), std::pair(321u, 201u), std::pair(640u, 360u), std::pair(299u, 500u)})
        for (const bool alpha : {false, true})
            for (const core::Colours& k : {high, full}) {
                const Film f = film(w, h, k, alpha);
                Shelf shelf;
                const core::Picture a{++id, w, h}, b{++id, w, h};
                shelf.add(a, f.planes, alpha ? core::Layout::PlanesAlpha : core::Layout::Planes, k);
                shelf.add(b, f.rgba);
                s.lend(shelf);
                for (const float zoom : {0.0f, 0.7f})
                    for (const float eye : {0.0f, 0.2f}) {
                        const Data mine = s.drawn(frame({show(a, 0.8f, 0, zoom)}), eye), want = s.drawn(frame({show(b, 0.8f, 0, zoom)}), eye);
                        // Rounding, twice.
                        CHECK(lit(mine) && differ(mine, want).most <= 3);
                    }
            }
    CHECK(s.r->texture_bytes() > 0);
}

TEST("no plane shows at the edge of another") {
    Stand s;
    // Grey, while what lies beside each plane would be glaring: the end of Y at the bottom and the border between U and V.
    const std::uint32_t w = 64, h = 40;
    Data d(w * (h + h / 2));
    for (std::uint32_t y = 0; y < h + h / 2; ++y)
        for (std::uint32_t x = 0; x < w; ++x) d[y * w + x] = static_cast<std::uint8_t>(y < h ? 100 : x < w / 2 ? 0 : 255);
    Shelf shelf;
    // Neither U nor V counts, only what bleeds into Y; and the other way round with Y that does not count.
    shelf.add({1, w, h}, d, core::Layout::Planes, {0, 1, 0, 0, 0, 0});
    shelf.add({2, w, h}, d, core::Layout::Planes, {0, 0, 1, 0, 0, -1});
    s.lend(shelf);
    const Data a = s.drawn(frame({show({1, w, h})})), b = s.drawn(frame({show({2, w, h})}));
    for (std::size_t i = 0; i < a.size(); i += 4) {
        CHECK(a[i] == 100 && a[i + 1] == 100 && a[i + 2] == 100);
        CHECK(std::abs(b[i] - 127) <= 1 && b[i + 1] == 0 && std::abs(b[i + 2] - 128) <= 1);
    }
}

// How pictures get there.

// They come and go at random while others are on their way, many are dropped halfway, and then the program ends in the middle of it. Gives how
// many of those that arrived are not what was sent.
int jostle(std::uint64_t seed, bool careless) {
    Shelf shelf(careless);
    Stand s;
    core::Rng rng(seed);
    struct Here {
        core::Picture p;
        std::uint32_t number;
    };
    std::vector<Here> here;
    int wrong = 0, checked = 0;
    for (std::uint32_t i = 0; i < 60; ++i) {
        if (!rng.below(3)) {
            const std::pair<std::uint32_t, std::uint32_t> sizes[] = {{700, 500}, {320, 200}, {1800, 1100}, {160, 100}};
            const auto [w, h] = sizes[rng.below(4)];
            here.push_back({{i + 1, w, h}, i + 1});
            shelf.add(here.back().p, made_up::pixels(w, h, i + 1));
        }
        if (!rng.below(6) && !here.empty()) {
            const std::size_t k = rng.below(here.size());
            s.r->drop(here[k].p.id);
            shelf.stop(here[k].p.id);
            here.erase(here.begin() + static_cast<std::ptrdiff_t>(k));
        }
        s.r->trade(shelf);
        Sleep(1);
        if (rng.below(4)) continue;
        for (const Here& x : here) {
            if (!s.r->has(x.p.id)) continue;
            ++checked;
            const Data pixels = made_up::pixels(x.p.width, x.p.height, x.number), got = s.drawn(frame({show(x.p)}));
            Shelf one;
            const core::Picture again{1000 + x.p.id, x.p.width, x.p.height};
            // By this thread itself, without the way that is tested.
            const GLuint texture = s.raw(x.p.width, x.p.height, pixels.data());
            Reference c(s.r->style);
            c.begin(s.target());
            old_picture(c, texture, show(x.p));
            // The checks have hard edges, where the old way of drawing can be a pixel off.
            wrong += differ(got, s.read()).over > static_cast<int>(got.size() / 50);
            glDeleteTextures(1, &texture);
        }
    }
    // Ends with copies on their way.
    shelf.add({99, 2000, 1500}, made_up::pixels(2000, 1500, 1));
    s.r->trade(shelf);
    CHECK(shelf.out() > 0 && checked > 0 && s.r->missing == 0);
    s.r->drop(s.canvas);
    s.r.reset();
    CHECK(shelf.out() == 0);
    string why;
    s.r = Renderer::open("", 300, ARIAL, why);
    return wrong;
}

TEST("whatever is dropped or closed meanwhile, what arrives is what was sent") {
    for (std::uint64_t seed = 1; seed <= 6; ++seed) CHECK(jostle(seed, false) == 0);
}

TEST("pixels freed too soon are noticed") { CHECK(jostle(1, true) > 0); }

TEST("one lender can go while the renderer goes on with another") {
    Stand s;
    {
        Shelf old;
        old.add({1, 2000, 1500}, made_up::pixels(2000, 1500, 1));
        s.r->trade(old);
        CHECK(old.out() > 0);
        while (!s.r->reclaim()) Sleep(0);
        CHECK(old.out() == 0);
    }
    s.r->move_to("elsewhere");
    CHECK(s.r->texture_bytes() == 0);
    s.put({2, 160, 100}, 1);
    CHECK(s.r->has(2) && !s.r->has(1));
}

TEST("a dropped picture is not drawn, and is counted as missing") {
    Stand s;
    const core::Picture p = s.put({1, W, H}, 0);
    CHECK(lit(s.drawn(frame({show(p)}))) && s.r->missing == 0 && s.r->drawn() == 1 && s.r->texture_bytes() == W * H * 4);
    s.r->drop(1);
    CHECK(!lit(s.drawn(frame({show(p)}))) && s.r->missing == 1 && s.r->drawn() == 0 && s.r->texture_bytes() == 0);
}

// Words.

TEST("old words stay until the new ones are there, which is said") {
    Stand s;
    core::Frame f = worded({core::draw::Title{0, 0, 0, 0}});
    s.r->settle(f);
    const Data before = s.drawn(f);
    f.title = "\u6df1\u6d77";
    ++f.title_stamp;
    // Drawn by nobody yet.
    CHECK(!s.r->turn(f) && !s.r->settled() && differ(s.drawn(f), before).most == 0);
    int turns = 0;
    while (!s.r->turn(f)) {
        Sleep(1);
        ++turns;
    }
    CHECK(turns > 0 && s.r->settled() && differ(s.drawn(f), before).over > 0);
    // What has been drawn before is there at once.
    f.title = "drift down";
    ++f.title_stamp;
    CHECK(s.r->turn(f) && differ(s.drawn(f), before).most == 0);
    CHECK(!s.r->turn(f));
}

TEST("letters stay as they are when their atlas grows") {
    Stand s(90);
    core::Frame f = worded({core::draw::Title{0, 0, 0, 0}});
    s.r->settle(f);
    const Data before = s.drawn(f);
    f.title.clear();
    for (int i = 0; i < 300; ++i) f.title += {static_cast<char>(0xD0 + i / 64), static_cast<char>(0x80 + i % 64)};
    ++f.title_stamp;
    s.r->settle(f);
    f.title = "drift down";
    ++f.title_stamp;
    s.r->settle(f);
    CHECK(lit(before) && differ(s.drawn(f), before).most == 0 && s.r->missing == 0);
}

TEST("a notice is said over everything, and goes again") {
    Stand s;
    const core::Frame none = frame({});
    while (!s.r->turn(none, "There is nothing to show")) Sleep(1);
    const Data said = s.drawn(none);
    CHECK(lit(said));
    CHECK(s.r->turn(none) && !lit(s.drawn(none)));
}

TEST("a settled frame allocates nothing, however many outputs there are") {
    Stand s;
    const core::Picture p = s.put({1, 64, 64}, 0);
    const core::Frame f = worded({show(p, 1, 0, 0.3f), core::draw::Spiral{0.1f, 60, 3}, core::draw::Subtext{0.5f, 0.2f}, core::draw::SmallSubtext{1, 0, 0.1f, 0.1f}, core::draw::Title{0, 0.2f, 0, 0.1f}});
    s.r->settle(f);
    Shelf none;
    const auto whole = [&] {
        s.r->trade(none);
        s.r->turn(f);
        for (const float eye : {-0.2f, 0.2f, 0.0f}) s.r->draw(f, s.target(eye));
    };
    // The alphabets are drawn meanwhile.
    for (int i = 0; i < 100; ++i) {
        whole();
        Sleep(1);
    }
    allocated = 0;
    counting = true;
    for (int i = 0; i < 50; ++i) whole();
    counting = false;
    CHECK(allocated == 0 && s.r->missing == 0);
}

// Pictures of the screen.

// As Windows reads it: RGBA, the top row first.
Data decoded(const string& file, UINT& w, UINT& h) {
    Data d;
    w = h = 0;
    static const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* f = nullptr;
    IWICStream* s = nullptr;
    IWICBitmapDecoder* c = nullptr;
    IWICBitmapFrameDecode* p = nullptr;
    IWICBitmapSource* rgba = nullptr;
    if (SUCCEEDED(com) && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) && SUCCEEDED(f->CreateStream(&s))
        && SUCCEEDED(s->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(file.data())), static_cast<DWORD>(file.size())))
        && SUCCEEDED(f->CreateDecoderFromStream(s, nullptr, WICDecodeMetadataCacheOnLoad, &c)) && SUCCEEDED(c->GetFrame(0, &p))
        && SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, p, &rgba)) && SUCCEEDED(rgba->GetSize(&w, &h))) {
        d.resize(std::size_t{w} * h * 4);
        if (FAILED(rgba->CopyPixels(nullptr, w * 4, static_cast<UINT>(d.size()), d.data()))) d.clear();
    }
    for (IUnknown* const x : std::initializer_list<IUnknown*>{rgba, p, c, s, f})
        if (x) x->Release();
    return d;
}

TEST("a PNG holds what was put in") {
    core::Rng r(9);
    for (const auto& [w, h, kind] : {std::tuple(1u, 1u, 0), std::tuple(5u, 7u, 1), std::tuple(333u, 200u, 0), std::tuple(333u, 200u, 1), std::tuple(640u, 400u, 2), std::tuple(17u, 3000u, 3)}) {
        Data d = made_up::pixels(w, h, 1);
        for (std::size_t i = 0; i < d.size(); ++i) {
            if (i % 4 == 3) continue;
            if (kind == 1) d[i] = static_cast<std::uint8_t>(r.below(256));
            if (kind == 2) d[i] = 0;
            // Counts like Fibonacci's give the longest codes.
            if (kind == 3) d[i] = static_cast<std::uint8_t>(std::countr_zero(r.next() | 1ull << 40) * 5);
        }
        UINT gw, gh;
        CHECK(decoded(png(w, h, d.data()), gw, gh) == d && gw == w && gh == h);
        Data turned;
        for (std::uint32_t y = h; y--;) turned.insert(turned.end(), d.begin() + y * std::size_t{w} * 4, d.begin() + (y + 1) * std::size_t{w} * 4);
        CHECK(decoded(png(w, h, turned.data(), true), gw, gh) == d);
    }
}

TEST("a photograph is of the frame that was asked for, and opaque, while the show goes on") {
    Stand s;
    std::vector<core::Picture> p;
    for (std::uint32_t i = 0; i < 4; ++i) p.push_back(s.put({i + 1, W, H}, i + 1));
    for (std::size_t i = 0; i < 24; ++i) {
        // Another size now and then.
        const std::uint32_t w = i % 8 == 7 ? 2 * W : W, h = i % 8 == 7 ? 2 * H : H;
        const core::Frame f = frame({show(p[i % 4], 0.8f)});
        std::atomic<bool> done = false;
        string got;
        CHECK(s.r->photograph(f, w, h, [&](string file) {
            got = std::move(file);
            done = true;
        }));
        // What is drawn after it does not matter.
        for (int k = 0; !done; ++k) {
            s.drawn(frame({show(p[(i + 1) % 4])}));
            if (k > 5000) break;
        }
        CHECK(done);
        if (!done) return;
        UINT gw, gh;
        const Data d = decoded(got, gw, gh);
        CHECK(gw == w && gh == h && d.size() == std::size_t{w} * h * 4);
        if (w != W) continue;
        Data want = s.drawn(f);
        for (std::size_t k = 3; k < want.size(); k += 4) want[k] = 255;
        CHECK(lit(want) && d == want);
        for (int k = 0; !s.r->photograph(f, 1, 1, [](string) {}) && k < 1000; ++k) Sleep(1);
        for (int k = 0; !s.r->photograph(f, 1, 1, [](string) {}) && k < 1000; ++k) Sleep(1);
        Sleep(5);
    }
}

// Numbers.

bool near_by(float a, float b) { return std::fabs(a - b) <= 0.0001f * std::max(1.0f, std::fabs(b)); }

TEST("tiles are as many as the old loop made") {
    const auto counted = [](float size, float reach) {
        float n = 0;
        while (size * (2 * n - 1) < reach) ++n;
        return n;
    };
    core::Rng r(2);
    for (int i = 0; i < 20'000; ++i) {
        const float size = static_cast<float>(r.below(1000) + 4) / 1000, reach = 1 + static_cast<float>(r.below(100)) / 200;
        CHECK(tiles(size, reach) == counted(size, reach));
    }
    for (const float size : {1.0f, 0.5f, 0.2f, 1.0f / 3, 0.4f, 0.0625f}) CHECK(tiles(size, 1) == counted(size, 1));
}

TEST("a place is where the old shader put it, and beyond the planes there is none") {
    core::Rng r(4);
    const auto share = [&] { return static_cast<float>(r.below(101)) / 100; };
    for (int i = 0; i < 5000; ++i) {
        const float far_plane = 1 + static_cast<float>(r.below(256)), eye = share() * 2 - 1, zoom = share(), origin = share(), x = share() * 2 - 1;
        const auto at = place(far_plane, eye, origin, zoom, 0.5f, 0.25f, 0.1f, -0.2f);
        CHECK(at);
        const float s = (1 - origin) * far_plane + origin, w = far_plane - zoom * (far_plane - 1);
        CHECK(near_by(at->sx * x + at->x, (s * (0.5f * x + 0.1f) - eye) / w) && near_by(at->sy * x + at->y, s * (0.25f * x - 0.2f) / w));
    }
    CHECK(!place(129, 0, 0, 1.5f, 1, 1, 0, 0) && !place(129, 0, 0, -0.5f, 1, 1, 0, 0) && !place(129, 0, 0, NAN, 1, 1, 0, 0));
    const Place whole{1, 1, 0, 0};
    CHECK(place(129, 0, 0, 0, 1, 1, 0, 0) == whole && place(129, 0, 1, 1, 1, 1, 0, 0) == whole && place(1, 0, 0.3f, 0.8f, 1, 1, 0, 0) == whole);
    CHECK(near_by(cover(129, 0.5f, 0.5f), 1) && cover(129, 0, 0.9f) == 1 && cover(129, 1, 0) == 0.0625f);
}

TEST("sizes, colours and settings") {
    const core::Picture wide{1, 200, 100};
    CHECK(tile_size(wide, {100, 100}) == std::pair(1.0f, 0.5f) && tile_size(wide, {100, 100, true}) == std::pair(0.4f, 0.2f));
    CHECK(tile_size({1, 100, 100}, {1600, 800}) == std::pair(0.5f, 1.0f));
    // 100 wide of 1600 is a sixteenth, so ten times fits five eighths; 9 high of 900 would allow 33.
    CHECK(near_by(title_scale(100, 9, {1600, 900}), 10) && near_by(title_scale(100, 9, {1600, 900, true}), 6) && near_by(title_scale(10, 90, {1600, 900}), 10.0f / 3));
    const Colour c = quantise({0.5f, 1, 2, 1}, 0.5f);
    CHECK(near_by(c.r, 127.0f / 255) && c.g == 1 && c.b == 1 && near_by(c.a, 127.0f / 255));
    CHECK(colour_of("#FF00ff80") == Colour{1, 0, 1, 128 / 255.0f} && colour_of("#000000") == Colour{0, 0, 0, 1} && colour_of("red") == Colour{} && colour_of("#00000g") == Colour{});
    core::Show show;
    show.zoom = 0.25f;
    CHECK(style_of(show).zoom == 0.25f && style_of(show).words == Colour{1, 150 / 255.0f, 200 / 255.0f, 224 / 255.0f});
}

TEST("rows fill the view on both sides of the middle one") {
    Letters l(300);
    const glyphs::Font& font = l.ready("abc", glyphs::Kind::Small);
    std::vector<glyphs::Corner> out;
    const View v{640, 480};
    const Rows rows = compose(font, {"abc"}, v, out);
    CHECK(rows.centre > 0 && out.size() == 17 * rows.centre);
    // Two and a bit of their heights apart, above first.
    const float gap = (0.125f + 1.0f / 512) * 480 / (2 * rows.scale);
    CHECK(near_by(out[rows.centre].y, out[0].y - gap) && near_by(out[rows.centre * 2].y, out[0].y + gap));
    const Rows eyes = compose(font, {"abc"}, {640, 480, true}, out);
    CHECK(out.size() == 33 * eyes.centre);
    CHECK(compose(font, {" "}, v, out) == Rows{} && out.empty() && compose(font, {}, v, out) == Rows{});
    // However wide the view, a row is no more than 64 lines.
    const Rows huge = compose(font, {"a"}, {1'000'000, 10}, out);
    CHECK(huge.centre == 64 * 4);
}

}  // namespace

int main() { return check::run(); }
