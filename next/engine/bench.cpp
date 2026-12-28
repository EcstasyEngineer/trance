// The same measurements as `blood bench entrain visual engine`: the middle of 31 samples of about 10 ms.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "core/clock.h"
#include "engine/engine.h"
#include "entrain/entrain.h"

namespace {

double keep = 0.0;

template <class F>
void bench(const char* name, F&& once) {
    std::uint64_t times = 1;
    const auto run = [&] {
        const auto start = core::now_ns();
        for (std::uint64_t i = 0; i < times; ++i) once();
        return static_cast<double>(core::now_ns() - start);
    };
    while (run() < 10'000'000) times *= 2;
    std::vector<double> all;
    for (int i = 0; i < 31; ++i) all.push_back(run() / static_cast<double>(times));
    std::sort(all.begin(), all.end());
    std::printf("%-28s %12.1f ns  (%.1f to %.1f)\n", name, all[15], all.front(), all.back());
}

struct Mute final : core::Host {
    core::Rng rng{1};
    double sum = 0.0;
    core::Picture get_image(bool) override { return {7, 1, 1}; }
    void change_film(bool) override {}
    void change_title(bool) override {}
    void change_rows(bool) override {}
    void change_caption(bool) override {}
    std::uint32_t random(std::uint32_t n) override { return static_cast<std::uint32_t>(rng.below(n)); }
    void turn_spiral(float a) override { sum += a; }
    void draw_picture(core::Anim, core::Picture, float alpha, float origin, float zoom, core::Slot) override { sum += alpha + origin + zoom; }
    void draw_title(const core::draw::Title&) override {}
    void draw_rows(const core::draw::Subtext&) override {}
    void draw_caption(float, float) override {}
    void draw_spiral() override {}
};

struct Bank final : core::Bank {
    std::uint64_t n = 0;
    core::Picture image(bool) override { return {++n, 4, 3}; }
    void change_film(bool) override {}
    core::Picture frame(core::Picture p, bool, bool) override { return p; }
    void phrase(bool, core::Use, std::string& out) override { out += ++n % 2 == 0 ? "sinking\nslowly down" : "a long and winding phrase that never quite comes to its end"; }
    void font(std::string& out) override { out += "C:/some/folder/of/fonts/one.ttf"; }
    core::Turned change_themes() override { return core::Turned::Changed; }
    void tick() override {}
};

std::string_view source(std::string_view name) {
    for (const lang::Builtin& b : lang::BUILTINS) {
        if (b.name == name) return b.source;
    }
    return {};
}

visual::Playing open(std::string_view name) {
    lang::Error why;
    return std::move(*visual::Playing::open(source(name), why));
}

void play(const char* name, std::string_view pattern) {
    visual::Playing p = open(pattern);
    Mute h;
    int i = 0;
    bench(name, [&] {
        i = (i + 1) % 1000;
        p.set("depth", i < 500 ? 0.8f : 0.2f);
        p.tick(h);
        p.render(h, 1.0 / 60.0, 0.0);
    });
    keep += h.sum;
}

}  // namespace

int main() {
    core::Sound drone;
    entrain::Bed bed(48000);
    bed.set(drone, false);
    std::vector<float> out(960);
    bench("entrain second", [&] {
        for (int i = 0; i < 100; ++i) bed.fill(out);
    });
    keep += out[101];
    bench("entrain measure", [&] {
        drone.bed_db = drone.bed_db == -28.0f ? -27.0f : -28.0f;
        entrain::Bed b(48000);
        b.set(drone, false);
        keep += b.silent();
    });
    bench("visual open flash_text", [&] { keep += open("flash_text").length(); });
    bench("visual open accelerate", [&] { keep += open("accelerate").length(); });
    play("visual play super_fast", "super_fast");
    play("visual play accelerate", "accelerate");
    {
        visual::Playing p = open("accelerate");
        Mute h;
        bench("tick", [&] { p.tick(h); });
        bench("render", [&] { p.render(h, 1.0 / 60.0, 0.0); });
        bench("set", [&] { p.set("depth", 0.5f); });
    }
    Bank bank;
    engine::Engine e(bank, 1);
    e.apply({});
    std::vector<engine::Entry> all;
    for (std::uint32_t i = 0; i < 8; ++i) all.push_back({i, 1, 1, std::string(lang::BUILTINS[i].name)});
    e.patterns(all);
    bench("engine frame", [&] {
        e.frame(16'666'667);
        while (auto o = e.order()) {
            engine::Opened done = engine::open(*o, lang::BUILTINS[*o->pattern].source);
            e.take(done);
        }
    });
    std::printf("(%g)\n", keep);
}
