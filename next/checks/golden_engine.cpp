// Two whole shows with changes made while they run: see blood/golden/shows.blood.
#include <algorithm>

#include "checks/golden.h"
#include "engine/engine.h"
#include "lang/lang.h"

namespace golden {

namespace {

// A bank by the book. Themes are numbered from 1. A picture's id is its theme times 1000 and a count, or 900 and up for a film's frames.
struct Script final : core::Bank {
    std::uint64_t side[2] = {1, 2};
    std::uint64_t film[2] = {1, 2};
    bool ready = true, pinned = false;
    std::uint64_t cuts = 0, ticks = 0, phrases = 0;

    core::Picture image(bool second) override {
        ++cuts;
        return {side[second] * 1000 + cuts % 900, 4, 3};
    }
    void change_film(bool second) override { film[second] = side[second]; }
    core::Picture frame(core::Picture picture, bool second, bool moves) override {
        return moves ? core::Picture{film[second] * 1000 + 900 + ticks / 4 % 100, 4, 3} : picture;
    }
    void phrase(bool second, core::Use use, string& out) override {
        if (pinned) {
            phrases += use == core::Use::Title;
            out += "pinned\nphrase " + number(phrases);
            return;
        }
        // Every eleventh time there is none.
        if (++phrases % 11 != 0) out += "theme " + number(side[second]) + "\nphrase  " + number(phrases);
    }
    void font(string& out) override { out += "font " + number(side[0]); }
    core::Turned change_themes() override {
        if (!ready) return core::Turned::Loading;
        side[0] = std::exchange(side[1], side[1] % 5 + 1);
        return core::Turned::Changed;
    }
    void tick() override { ++ticks; }
};

string replaced(string s, string_view what, string_view with) {
    for (std::size_t at = 0; (at = s.find(what, at)) != string::npos; at += with.size()) s.replace(at, what.size(), with);
    return s;
}

string text_of(std::uint32_t id, bool edited) {
    const string text(lang::BUILTINS[id].source);
    return edited ? replaced(replaced(text, "anim every 4th", "anim every 3rd"), "= 0.5", "= 0.4") : text;
}

std::vector<engine::Entry> entries(std::uint32_t rev) {
    std::vector<engine::Entry> out;
    for (std::uint32_t i = 0; i < 8; ++i) out.push_back({i, rev, 1 + i % 3, string(lang::BUILTINS[i].name)});
    return out;
}

struct Words {
    const core::Frame& f;
    string s;
    void add(std::initializer_list<float> xs) {
        for (float x : xs) s += (s.back() == ':' ? "" : ",") + bits(x);
    }
    void operator()(const core::draw::Picture& p) {
        s += " picture:" + number(p.picture.id);
        add({p.alpha, p.origin, p.zoom});
        s += "," + number(static_cast<std::uint64_t>(p.slot));
    }
    void operator()(const core::draw::Spiral& p) { s += " spiral:" + bits(p.phase) + "," + number(p.width) + "," + number(p.kind); }
    void operator()(const core::draw::Title& t) {
        s += " title:";
        add({t.origin, t.zoom, t.shadow_origin, t.shadow_zoom});
        s += "," + f.title + "," + number(f.title_stamp) + "," + f.font;
    }
    void operator()(const core::draw::Subtext& t) {
        s += " subtext:";
        add({t.alpha, t.origin});
        s += "," + number(f.rows_stamp) + "," + f.small_font;
        for (const string& r : f.rows) s += "," + r;
    }
    void operator()(const core::draw::SmallSubtext& t) {
        s += " small:";
        add({t.alpha, t.origin, t.x, t.y});
        s += "," + f.caption + "," + number(f.caption_stamp) + "," + f.small_font;
    }
};

string picture_of(const engine::Engine& e) {
    Words w{e.scene(), string(e.pattern()) + " " + (e.holding() ? "held " : "") + (e.loading() ? "loading " : "")};
    for (const core::Command& c : e.scene().commands) std::visit(w, c);
    for (const core::Dial& i : e.inputs()) w.s += " " + i.name + "=" + bits(i.now) + ">" + bits(i.goal);
    return w.s;
}

void shows(const string& folder) {
    const auto all = records(folder + "/engine.txt");
    for (std::size_t at = 0; at < all.size();) {
        const auto& head = all[at++];
        Script bank;
        engine::Engine e(bank, std::stoull(head[1]));
        core::Show s;
        bool edited = false;
        e.apply(s);
        e.patterns(entries(1));
        string sums;
        for (std::uint64_t t = 0, frames = std::stoull(head[2]); t < frames; ++t) {
            float over = core::GLIDE;
            switch (t) {
            case 600: s.fps = 60; break;
            case 1200:
                bank.ready = false;
                e.next_themes();
                break;
            case 1300: bank.ready = true; break;
            case 1800: s.fps = 240; break;
            case 2400:
                s.inputs = {{"depth", 0.8f}};
                over = 2.0f;
                break;
            case 3000:
                edited = true;
                e.patterns(entries(2));
                break;
            case 3600: {
                engine::Opened o = engine::open(e.play(), "pattern mine for 2s { input depth 0..1 = 0.5 every 0.1s { image zoom depth } word }");
                e.take(o);
                break;
            }
            case 3700: s.inputs.clear(); break;
            case 3900: e.release(); break;
            case 4200:
                s.fps = 120;
                s.theme_change = core::Turn::Chance;
                s.theme_chance = 1.0f;
                break;
            case 4800:
                s.words.say = {"pinned"};
                s.spiral.reverse = true;
                bank.pinned = true;
                break;
            case 5000: s.paused = true; break;
            case 5010: s.paused = false; break;
            case 5200: {
                auto only = entries(2);
                for (int i = 0; i < 7; ++i) only[i].weight = 0;
                e.patterns(only);
                break;
            }
            case 5600:
                s.inputs = {{"depth", 0.2f}};
                over = 0.0f;
                break;
            }
            e.apply(s, over);
            while (auto o = e.order()) {
                engine::Opened done = engine::open(*o, text_of(*o->pattern, edited));
                e.take(done);
            }
            e.film({60, 1});
            const string now = picture_of(e);
            const string where = "show " + head[1] + ", frame " + number(t);
            if (t % 50 == 0) compare(where, now, all[at++][1]);
            sums += sum(now);
            if (t % 10 == 9) {
                compare("the ten up to " + where, sums, all[at++][0]);
                sums.clear();
            }
        }
        std::vector<std::uint64_t> held;
        e.held(held);
        string list;
        for (std::uint64_t id : held) list += (list.empty() ? "" : ", ") + number(id);
        compare("held at the end of show " + head[1], "[" + list + "]", all[at++][1]);
    }
}

const Part part("engine", shows);

}  // namespace

}  // namespace golden
