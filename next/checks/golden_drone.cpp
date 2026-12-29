// The samples of the drone: see blood/golden/drones.blood.
#include <algorithm>

#include "checks/golden.h"
#include "entrain/entrain.h"

namespace golden {

namespace {

// As loud as Blood has it unless a show says otherwise. Here that is another number.
constexpr float BLOOD = -28;

core::Sound named(string_view name) {
    core::Sound s{.bed_db = BLOOD};
    s.bed = core::tones_of(*std::find_if(core::DRONES.begin(), core::DRONES.end(), [&](const core::Drone& d) { return d.name == name; }));
    return s;
}

core::Sound one(core::Tone t) {
    core::Sound s{.bed_db = BLOOD};
    s.bed = {t};
    return s;
}

void drones(const string& folder) {
    const auto all = records(folder + "/drone.txt");
    std::size_t at = 0;
    // `n` frames; those that `keep` are compared, as left and right.
    const auto play = [&](entrain::Bed& b, const string& where, std::size_t n, std::size_t every) {
        std::vector<float> sound(n * 2);
        b.fill(sound);
        for (std::size_t i = 0; i < n; i += every) compare(where + ", frame " + number(i), bits(sound[2 * i]) + bits(sound[2 * i + 1]), all[at++][0]);
    };
    for (const core::Drone& d : core::DRONES) {
        compare("the name", all[at++][1], d.name);
        entrain::Bed b(48000);
        b.set(named(d.name), false);
        play(b, string(d.name), 256, 1);
        play(b, string(d.name) + " later", 480000, 997);
    }
    entrain::Bed b(48000);
    for (int step = 0; step < 30; ++step) {
        core::Sound s = named("descent");
        switch (step) {
        case 0: b.set(named("bimbo-drone"), false); break;
        case 3: b.set(named("reactor"), false); break;
        case 5: b.set(named("descent"), false); break;
        case 9:
            s.bed_db = -20.0f;
            b.set(s, false);
            break;
        case 13:
            s.mute = true;
            b.set(s, false);
            break;
        case 14: b.set(named("sacred"), false, 0.5f); break;
        case 16: b.set(named("sacred"), true); break;
        case 17: b.set(named("sacred"), false); break;
        case 18: b.set(one({.hz = 100.0f}), false); break;
        case 20: b.set_rate(44100); break;
        case 21: b.set(one({.hz = 100.0f, .pulse = 2.0f}), false); break;
        case 23:
            s.bed.clear();
            b.set(s, false);
            break;
        case 26: b.set(named("warm"), false); break;
        case 27: b.cut(); break;
        case 28: b.leave(); break;
        }
        const string where = "step " + number(static_cast<std::uint64_t>(step));
        compare(where, b.silent() ? "silent" : "heard", all[at++][2]);
        play(b, where, 4800, 40);
    }
    compare("records", number(at), number(all.size()));
}

const Part part("drone", drones);

}  // namespace

}  // namespace golden
