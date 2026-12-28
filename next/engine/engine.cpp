#include "engine/engine.h"

#include <algorithm>
#include <utility>

namespace engine {

namespace {

// The most time one frame makes up for. After a longer stop the show goes on from where it was, instead of racing.
constexpr double MOST = 0.25;

// The last of that name counts, as in the settings file.
const float* find(const core::Named<float>& values, std::string_view name) {
    for (auto i = values.rbegin(); i != values.rend(); ++i) {
        if (i->first == name) return &i->second;
    }
    return nullptr;
}

}  // namespace

void Engine::apply(const core::Show& s, float over) {
    const bool still = s.paused || s.screen == core::Screen::Hidden;
    if (still_ && !still) resumed_ = true;
    still_ = still;
    fps_ = std::max(s.fps, 1u);
    if (s.theme_change != turns_.mode) turns_ = Turns{.mode = s.theme_change, .asked = turns_.asked};
    turns_.after = s.theme_seconds;
    turns_.chance = s.theme_chance;
    scene_.reverse = s.spiral.reverse;
    scene_.whole = !s.words.say.empty();
    steer(s.inputs, over);
}

void Engine::take(Opened& o) {
    if (!cast_.take(o, scene_.rng, fps_)) return;
    o.pattern->follow(values_, 0.0);
    cast_.now->swap(*o.pattern);
}

u32 Engine::frame(std::uint64_t elapsed_ns) {
    double seconds = std::min(static_cast<double>(elapsed_ns) / 1.0e9, MOST);
    if (still_ || std::exchange(resumed_, false)) seconds = 0.0;
    const u32 ticks = seconds > 0.0 ? pace_.ticks(seconds, fps_) : 0;
    run(ticks, seconds, pace_.ahead());
    return ticks;
}

u32 Engine::film(core::FilmRate rate) {
    u32 ticks = 0;
    if (!still_) {
        rest_ += std::uint64_t{fps_} * rate.seconds;
        // Before the first tick there is nothing to see, however many pictures there are to a tick.
        if (!std::exchange(begun_, true)) rest_ = std::max<std::uint64_t>(rest_, rate.pictures);
        ticks = static_cast<u32>(rest_ / rate.pictures);
        rest_ %= rate.pictures;
    }
    run(ticks, still_ ? 0.0 : static_cast<double>(rate.seconds) / rate.pictures, static_cast<double>(rest_) / rate.pictures);
    return ticks;
}

// `ahead` is the part of a tick that the frame is past the last one.
void Engine::run(u32 ticks, double seconds, double ahead) {
    for (u32 i = 0; i < ticks; ++i) tick();
    for (Glide& g : glides_) {
        g.now = seconds >= g.left ? g.goal : g.now + (g.goal - g.now) * (seconds / g.left);
        g.left -= seconds;
    }
    std::erase_if(glides_, [](const Glide& g) { return g.left <= 0.0; });
    scene_.frame.commands.clear();
    if (cast_.now) cast_.now->render(scene_, seconds, ahead);
}

void Engine::tick() {
    const bool over = cast_.now && cast_.now->done();
    const bool fresh = cast_.step(scene_.rng, fps_);
    // Before the round's first tick, so that a change by chance comes with the round.
    if (over && turns_.mode == core::Turn::Chance && scene_.chance(turns_.chance)) turns_.hit = true;
    turn();
    if (cast_.now) {
        visual::Playing& p = *cast_.now;
        if (fresh) {
            p.follow(values_, 0.0);
            for (const Glide& g : glides_) {
                if (find(values_, g.name)) p.set(g.name, static_cast<float>(g.now), 0.0);
            }
        }
        p.tick(scene_);
        if (fresh) {
            for (const Glide& g : glides_) {
                if (const float* v = find(values_, g.name)) p.set(g.name, *v, g.left);
            }
        }
    }
    scene_.bank.tick();
}

// Changes themes when it is time and the next are there. What is on screen stays until its own next cut.
void Engine::turn() {
    Turns& t = turns_;
    const double step = 1.0 / fps_;
    // By time, to the nearest tick.
    const bool due = t.mode == core::Turn::Time ? t.age + step / 2.0 >= t.after : t.mode == core::Turn::Chance && t.hit;
    t.waits = false;
    if (due || t.asked) {
        switch (scene_.bank.change_themes()) {
        case core::Turned::Changed:
            t.age = 0.0;
            t.hit = t.asked = false;
            scene_.restyle();
            break;
        case core::Turned::Loading: t.waits = true; break;
        case core::Turned::Alone: t.asked = false; break;
        }
    }
    if (scene_.frame.font.empty() || scene_.frame.small_font.empty()) scene_.change_fonts();
    t.age = std::min(t.age + step, t.after);
}

void Engine::steer(const core::Named<float>& values, float seconds) {
    if (values == values_) return;
    values_ = values;
    if (!cast_.now) return;
    const std::vector<core::Dial> before = cast_.now->inputs();
    cast_.now->follow(values, seconds);
    const std::vector<core::Dial> after = cast_.now->inputs();
    for (std::size_t i = 0; i < after.size(); ++i) {
        const core::Dial& d = after[i];
        if (before[i].goal == d.goal) continue;
        std::erase_if(glides_, [&](const Glide& g) { return g.name == d.name; });
        if (d.now != d.goal) glides_.push_back({d.name, d.now, d.goal, seconds});
    }
}

void Engine::forget(std::span<const std::uint64_t> pictures) {
    if (cast_.now) cast_.now->forget(pictures);
}

void Engine::held(std::vector<std::uint64_t>& out) const {
    if (cast_.now) cast_.now->held(out);
    // An edit may just have taken a line away whose picture is still in the frame.
    for (const core::Command& c : scene_.frame.commands) {
        if (const auto* p = std::get_if<core::draw::Picture>(&c)) out.push_back(p->picture.id);
    }
}

std::string_view Engine::pattern() const {
    if (cast_.who().kind == Cast::Who::Kind::Own) {
        if (const Entry* e = cast_.entry(cast_.who().id)) return e->name;
    }
    return cast_.now ? std::string_view(cast_.now->name()) : std::string_view();
}

std::vector<core::Dial> Engine::inputs() const { return cast_.now ? cast_.now->inputs() : std::vector<core::Dial>(); }

namespace {

// `#RRGGBB` or `#RRGGBBAA`.
Colour colour(std::string_view s) {
    if ((s.size() != 7 && s.size() != 9) || s[0] != '#') return {};
    float parts[4] = {0, 0, 0, 1};
    for (std::size_t i = 1; i < s.size(); i += 2) {
        int byte = 0;
        for (const char c : s.substr(i, 2)) {
            const char low = static_cast<char>(c | 32);
            const int digit = c >= '0' && c <= '9' ? c - '0' : low >= 'a' && low <= 'f' ? low - 'a' + 10 : -1;
            if (digit < 0) return {};
            byte = byte * 16 + digit;
        }
        parts[i / 2] = static_cast<float>(byte) / 255.0f;
    }
    return {parts[0], parts[1], parts[2], parts[3]};
}

}  // namespace

Style style(const core::Show& s) { return {s.zoom, colour(s.spiral.a), colour(s.spiral.b), colour(s.words.colour), colour(s.words.shadow)}; }

}  // namespace engine
