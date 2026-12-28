#include "visual/visual.h"

#include <algorithm>
#include <cmath>

namespace visual {

using core::Line;
using core::LineKind;
using core::Side;

namespace {

bool toss(Side side, core::Host& host) { return side == Side::Two || (side == Side::Either && host.random(2) == 1); }

constexpr u32 ODDS = 1'073'741'824;

// Never and always are exact, and ask for no randomness.
bool happens(double odds, core::Host& host) { return odds >= 1.0 || (odds > 0.0 && host.random(ODDS) < odds * ODDS); }

}  // namespace

std::optional<Playing> Playing::open(std::string_view source, lang::Error& why) {
    std::optional<core::Pattern> pattern = lang::read(source, why);
    if (!pattern) return std::nullopt;
    return Playing(std::move(*pattern));
}

Playing::Playing(core::Pattern pattern)
    : pattern_(std::move(pattern)), tree_(pattern_.blocks, pattern_.cuts), picks_(pattern_.lines.size()), by_block_(pattern_.blocks.size()) {
    // Counted, then filled, so that long patterns take no longer for each line.
    for (const Line& l : pattern_.lines) by_block_[l.block].len += l.kind != LineKind::Spiral;
    u32 all = 0;
    for (core::Span& s : by_block_) {
        s.start = all;
        all += s.len;
        s.len = 0;
    }
    choosers_.resize(all);
    for (std::size_t i = 0; i < pattern_.lines.size(); ++i) {
        if (pattern_.lines[i].kind == LineKind::Spiral) continue;
        core::Span& s = by_block_[pattern_.lines[i].block];
        choosers_[s.start + s.len++] = static_cast<u32>(i);
    }
    for (const core::Input& i : pattern_.inputs) {
        values_.push_back(i.start);
        knobs_.push_back({.goal = i.start});
    }
    entered_.reserve(pattern_.blocks.size());
}

void Playing::tick(core::Host& host) {
    struct Answers final : sched::Answers {
        const Playing& p;
        core::Host& host;
        Answers(const Playing& playing, core::Host& h) : p(playing), host(h) {}
        u32 length(u32 at) override { return lang::frames(p.amount(*p.pattern_.blocks[at].pace)); }
        bool happens(u32 at) override { return visual::happens(p.odds(p.pattern_.blocks[at].chance), host); }
    } answers(*this, host);
    started_ = true;
    entered_.clear();
    tree_.advance(entered_, answers);
    for (u32 block : entered_) enter(block, host);
}

// Chooses what the lines of `block` show in the turn that starts now.
void Playing::enter(u32 block, core::Host& host) {
    const core::Span span = by_block_[block];
    for (u32 i = span.start; i < span.start + span.len; ++i) {
        const Line& l = pattern_.lines[choosers_[i]];
        Pick& p = picks_[choosers_[i]];
        const bool counts = ++p.count >= l.nth;
        if (counts) p.count = 0;
        if (l.kind == LineKind::Image) {
            p.second = toss(l.side, host);
            p.moves = l.moves && counts;
            p.shows = true;
            // A theme that is not ready yet must not take away the picture that is there.
            if (const core::Picture picture = host.get_image(p.second); picture.id != 0) p.picture = picture;
            if (l.moves) host.change_film(p.second);
            continue;
        }
        p.shows = counts && happens(odds(l.chance), host);
        if (!p.shows) continue;
        const bool second = toss(l.side, host);
        if (l.kind == LineKind::Word) {
            host.change_title(second);
        } else if (l.kind == LineKind::Caption) {
            host.change_caption(second);
        } else {
            host.change_rows(second);
        }
    }
}

double Playing::odds(const core::Chance& c) const {
    const double x = amount(c.value);
    if (!c.one_in) return x;
    return x > 0.0 ? 1.0 / x : 0.0;
}

double Playing::motion(const core::Motion& m, double ahead) const {
    if (m.count == 1) return amount(m.points[0]);
    return lang::motion(m, pattern_.ops, values_, tree_.progress(m.block) + ahead / tree_.length(m.block));
}

double Playing::faded(const core::Fade& f, u32 block, double ahead) const {
    const double at = tree_.frame(block) + ahead;
    const double end = f.hold ? f.rise + *f.hold + f.fall : tree_.length(block);
    if (at >= end) return 0.0;
    return std::min(std::min(at / f.rise, (end - at) / f.fall), 1.0);
}

void Playing::render(core::Host& host, double seconds, double ahead) {
    glide(seconds);
    for (std::size_t i = 0; i < pattern_.lines.size(); ++i) {
        if (tree_.active(pattern_.lines[i].block)) draw(pattern_.lines[i], picks_[i], host, seconds, ahead);
    }
}

void Playing::draw(const Line& l, Pick& p, core::Host& host, double seconds, double ahead) {
    if (l.kind == LineKind::Spiral) {
        // Speeds are for a display of 60 frames a second.
        host.turn_spiral(static_cast<float>(seconds * 60.0) * static_cast<float>(motion(l.speed, ahead)));
        host.draw_spiral();
        return;
    }
    if (!p.shows) return;
    if (l.show) {
        const double at = tree_.progress(l.block);
        if (at < l.show->first || at >= l.show->second) return;
    }
    switch (l.kind) {
    case LineKind::Image: {
        // Its theme had nothing ready when the block started.
        if (p.picture.id == 0) p.picture = host.get_image(p.second);
        double alpha = motion(l.opacity, ahead);
        if (l.fade) alpha *= faded(*l.fade, l.block, ahead);
        const double origin = motion(l.approach, ahead);
        const double zoom = origin + motion(l.zoom, ahead);
        const core::Anim anim = !p.moves ? core::Anim::None : p.second ? core::Anim::Alternate : core::Anim::Primary;
        host.draw_picture(anim, p.picture, static_cast<float>(alpha), static_cast<float>(origin), static_cast<float>(zoom),
                          p.second ? core::Slot::Secondary : core::Slot::Primary);
        break;
    }
    case LineKind::Word: host.draw_title({0.75f, 0.75f, 0.0f, 0.0f}); break;
    case LineKind::Caption: host.draw_caption(0.2f, 0.5f); break;
    default: host.draw_rows({0.25f, 0.375f}); break;
    }
}

void Playing::held(std::vector<std::uint64_t>& out) const {
    for (const Pick& p : picks_) {
        if (p.picture.id != 0) out.push_back(p.picture.id);
    }
}

// In a straight line, and arriving exactly: cutting `seconds` into pieces changes nothing.
void Playing::glide(double seconds) {
    for (std::size_t i = 0; i < knobs_.size(); ++i) {
        Knob& k = knobs_[i];
        if (k.left <= 0.0) continue;
        if (seconds >= k.left) {
            k.left = 0.0;
            values_[i] = k.goal;
        } else {
            values_[i] += (k.goal - values_[i]) * (seconds / k.left);
            k.left -= seconds;
        }
    }
}

std::vector<core::Dial> Playing::inputs() const {
    std::vector<core::Dial> out;
    out.reserve(knobs_.size());
    for (std::size_t i = 0; i < knobs_.size(); ++i) {
        const core::Input& in = pattern_.inputs[i];
        out.push_back({in.name, static_cast<float>(in.low), static_cast<float>(in.high), static_cast<float>(in.start), static_cast<float>(values_[i]),
                       static_cast<float>(knobs_[i].goal), in.time});
    }
    return out;
}

bool Playing::set(std::string_view name, float value, double seconds) {
    if (std::isnan(value)) return false;
    for (std::size_t i = 0; i < knobs_.size(); ++i) {
        if (pattern_.inputs[i].name != name) continue;
        aim(i, value, seconds);
        return true;
    }
    return false;
}

void Playing::follow(const core::Named<float>& values, double seconds) {
    for (std::size_t i = 0; i < knobs_.size(); ++i) {
        std::optional<double> to;
        for (const auto& [name, value] : values) {
            if (name == pattern_.inputs[i].name && !std::isnan(value)) to = value;
        }
        aim(i, to, seconds);
    }
}

// Without `to` it is the default.
void Playing::aim(std::size_t i, std::optional<double> to, double seconds) {
    const core::Input& in = pattern_.inputs[i];
    Knob& k = knobs_[i];
    const double goal = std::clamp(to.value_or(in.start), in.low, in.high);
    k.held = to.has_value();
    if (goal == k.goal) return;
    k.goal = goal;
    k.left = started_ && seconds > 0.0 ? seconds : 0.0;
    if (k.left == 0.0) values_[i] = goal;
}

}  // namespace visual
