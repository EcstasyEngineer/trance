// Every built-in pattern by itself: see `patterns` in blood/golden/patterns.blood.
#include <algorithm>
#include <initializer_list>

#include "checks/golden.h"
#include "core/random.h"
#include "lang/lang.h"
#include "visual/visual.h"

namespace golden {

namespace {

// Writes down all that a pattern asks for, in order.
struct Recorder final : core::Host {
    string said;
    core::Rng rng;
    std::uint64_t pictures = 0;

    explicit Recorder(std::uint64_t seed) : rng(seed) {}
    static string of(std::initializer_list<float> xs) {
        string s;
        for (float x : xs) s += (s.empty() ? "" : ",") + bits(x);
        return s;
    }

    core::Picture get_image(bool second) override {
        ++pictures;
        // Now and then there is none.
        const std::uint64_t id = pictures % 97 == 1 ? 0 : pictures * 2 + second;
        said += " get:" + number(id);
        return {id, 4, 3};
    }
    void change_film(bool second) override { said += second ? " film:2" : " film:1"; }
    void change_title(bool second) override { said += second ? " word:2" : " word:1"; }
    void change_rows(bool second) override { said += second ? " rows:2" : " rows:1"; }
    void change_caption(bool second) override { said += second ? " caption:2" : " caption:1"; }
    std::uint32_t random(std::uint32_t n) override { return static_cast<std::uint32_t>(rng.below(n)); }
    void turn_spiral(float amount) override { said += " turn:" + bits(amount); }
    void draw_picture(core::Anim anim, core::Picture p, float alpha, float origin, float zoom, core::Slot slot) override {
        constexpr const char* films[] = {",still,", ",film1,", ",film2,"};
        said += " picture:" + number(p.id) + films[static_cast<int>(anim)] + of({alpha, origin, zoom}) + "," + number(static_cast<std::uint64_t>(slot));
    }
    void draw_title(const core::draw::Title& t) override { said += " title:" + of({t.origin, t.zoom, t.shadow_origin, t.shadow_zoom}); }
    void draw_rows(const core::draw::Subtext& t) override { said += " subtext:" + of({t.alpha, t.origin}); }
    void draw_caption(float alpha, float origin) override { said += " small:" + of({alpha, origin}); }
    void draw_spiral() override { said += " spiral"; }
};

void patterns(const string& folder) {
    const auto all = records(folder + "/patterns.txt");
    for (std::size_t at = 0; at < all.size();) {
        const auto& head = all[at++];
        const auto builtin = std::find_if(lang::BUILTINS.begin(), lang::BUILTINS.end(), [&](const auto& b) { return b.name == head[1]; });
        lang::Error why;
        auto p = visual::Playing::open(builtin->source, why);
        if (!p) return compare(head[1], why.text(), "");
        Recorder h(std::stoull(head[2]));
        const std::uint64_t frames = std::stoull(head[3]);
        string sums;
        for (std::uint64_t t = 0; t < frames; ++t) {
            h.said.clear();
            const core::Dial first = p->inputs().front();
            if (t == 700) p->set(first.name, first.high);
            if (t == 1500) p->set(first.name, first.low, 0.0);
            p->tick(h);
            p->render(h, 1.0 / 120.0, static_cast<double>(t % 4) / 4.0);
            const string where = head[1] + " with seed " + head[2] + ", frame " + number(t);
            if (t % 50 == 0) compare(where, h.said, all[at++][1]);
            sums += sum(h.said);
            if (t % 10 == 9) {
                compare("the ten up to " + where, sums, all[at++][0]);
                sums.clear();
            }
        }
    }
}

const Part part("patterns", patterns);

}  // namespace

}  // namespace golden
