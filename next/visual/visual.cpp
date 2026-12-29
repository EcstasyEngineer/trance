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

Script::Script(core::Pattern p) : pattern(std::move(p)), by_block(pattern.blocks.size()) {
    // Counted, then filled, so that long patterns take no longer for each line.
    for (const Line& l : pattern.lines) by_block[l.block].len += l.kind != LineKind::Spiral;
    u32 all = 0;
    for (core::Span& s : by_block) {
        s.start = all;
        all += s.len;
        s.len = 0;
    }
    choosers.resize(all);
    for (std::size_t i = 0; i < pattern.lines.size(); ++i) {
        const Line& l = pattern.lines[i];
        const auto moves = [](const core::Motion& m) {
            return std::any_of(m.points, m.points + m.count, [](const core::Value& v) { return v.kind != core::Value::Kind::Number; });
        };
        steered.push_back(moves(l.zoom) || moves(l.approach) || moves(l.opacity) || moves(l.speed));
        if (l.kind == LineKind::Spiral) continue;
        core::Span& s = by_block[l.block];
        choosers[s.start + s.len++] = static_cast<u32>(i);
    }
}

Playing::Playing(core::Pattern pattern)
    : script_(std::make_shared<const Script>(std::move(pattern))), tree_(script_->pattern.blocks, script_->pattern.cuts),
      picks_(script_->pattern.lines.size()), points_(script_->pattern.lines.size()) {
    for (const core::Input& i : script_->pattern.inputs) {
        values_.push_back(i.start);
        knobs_.push_back({.goal = i.start});
    }
    entered_.reserve(script_->pattern.blocks.size());
    settle(true);
}

// Works out the numbers of the lines that inputs move, or of all.
void Playing::settle(bool all) {
    const core::Pattern& p = script_->pattern;
    for (std::size_t i = 0; i < points_.size(); ++i) {
        if (!all && !script_->steered[i]) continue;
        const Line& l = p.lines[i];
        const auto work = [&](const core::Motion& m, double* at) {
            for (int k = 0; k < m.count; ++k) at[k] = amount(m.points[k]);
        };
        work(l.zoom, points_[i].zoom);
        work(l.approach, points_[i].approach);
        work(l.opacity, points_[i].opacity);
        work(l.speed, points_[i].speed);
    }
    moved_ = false;
}

void Playing::tick(core::Host& host) {
    struct Answers final : sched::Answers {
        const Playing& p;
        core::Host& host;
        Answers(const Playing& playing, core::Host& h) : p(playing), host(h) {}
        u32 length(u32 at) override { return lang::frames(p.amount(*p.script_->pattern.blocks[at].pace)); }
        bool happens(u32 at) override { return visual::happens(p.odds(p.script_->pattern.blocks[at].chance), host); }
    } answers(*this, host);
    started_ = true;
    entered_.clear();
    tree_.advance(entered_, answers);
    for (u32 block : entered_) enter(block, host);
}

// Chooses what the lines of `block` show in the turn that starts now.
void Playing::enter(u32 block, core::Host& host) {
    // By reference: from a copy, MSVC 19.52 makes code that takes both numbers of the span for the index.
    const core::Span& span = script_->by_block[block];
    for (u32 i = span.start, end = span.start + span.len; i < end; ++i) {
        const Line& l = script_->pattern.lines[script_->choosers[i]];
        Pick& p = picks_[script_->choosers[i]];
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

// `lang::motion`, for points that are worked out already.
double Playing::motion(const core::Motion& m, const double* at, double ahead) const {
    if (m.count == 1) return at[0];
    const double p = tree_.progress(m.block) + ahead / tree_.length(m.block);
    if (m.count == 2) return at[0] + (at[1] - at[0]) * p;
    return p < 0.5 ? at[0] + (at[1] - at[0]) * (2.0 * p) : at[1] + (at[2] - at[1]) * (2.0 * p - 1.0);
}

double Playing::faded(const core::Fade& f, u32 block, double ahead) const {
    const double at = tree_.frame(block) + ahead;
    const double end = f.hold ? f.rise + *f.hold + f.fall : tree_.length(block);
    if (at >= end) return 0.0;
    return std::min(std::min(at / f.rise, (end - at) / f.fall), 1.0);
}

void Playing::render(core::Host& host, double seconds, double ahead) {
    glide(seconds);
    if (moved_) settle(false);
    const std::vector<Line>& lines = script_->pattern.lines;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (tree_.active(lines[i].block)) draw(lines[i], points_[i], picks_[i], host, seconds, ahead);
    }
}

void Playing::draw(const Line& l, const Points& at, Pick& p, core::Host& host, double seconds, double ahead) {
    if (l.kind == LineKind::Spiral) {
        // Speeds are for a display of 60 frames a second.
        host.turn_spiral(static_cast<float>(seconds * 60.0) * static_cast<float>(motion(l.speed, at.speed, ahead)));
        host.draw_spiral();
        return;
    }
    if (!p.shows) return;
    if (l.show) {
        const double far = tree_.progress(l.block);
        if (far < l.show->first || far >= l.show->second) return;
    }
    switch (l.kind) {
    case LineKind::Image: {
        // Its theme had nothing ready when the block started.
        if (p.picture.id == 0) p.picture = host.get_image(p.second);
        double alpha = motion(l.opacity, at.opacity, ahead);
        if (l.fade) alpha *= faded(*l.fade, l.block, ahead);
        const double origin = motion(l.approach, at.approach, ahead);
        const double zoom = origin + motion(l.zoom, at.zoom, ahead);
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

void Playing::forget(std::span<const std::uint64_t> pictures) {
    for (std::size_t i = 0; i < picks_.size(); ++i) {
        core::Picture& p = picks_[i].picture;
        if (p.id == 0 || tree_.active(script_->pattern.lines[i].block)) continue;
        if (std::find(pictures.begin(), pictures.end(), p.id) != pictures.end()) p = {};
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
        moved_ = true;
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
        const core::Input& in = script_->pattern.inputs[i];
        out.push_back({in.name, static_cast<float>(in.low), static_cast<float>(in.high), static_cast<float>(in.start), static_cast<float>(values_[i]),
                       static_cast<float>(knobs_[i].goal), in.time});
    }
    return out;
}

bool Playing::set(std::string_view name, float value, double seconds) {
    if (value != value) return false;
    for (std::size_t i = 0; i < knobs_.size(); ++i) {
        if (script_->pattern.inputs[i].name != name) continue;
        aim(i, value, seconds);
        return true;
    }
    return false;
}

void Playing::follow(const core::Named<float>& values, double seconds) {
    for (std::size_t i = 0; i < knobs_.size(); ++i) {
        std::optional<double> to;
        for (const auto& [name, value] : values) {
            if (name == script_->pattern.inputs[i].name && value == value) to = value;
        }
        aim(i, to, seconds);
    }
}

// Without `to` it is the default.
void Playing::aim(std::size_t i, std::optional<double> to, double seconds) {
    const core::Input& in = script_->pattern.inputs[i];
    Knob& k = knobs_[i];
    const double goal = std::clamp(to.value_or(in.start), in.low, in.high);
    k.held = to.has_value();
    if (goal == k.goal) return;
    k.goal = goal;
    k.left = started_ && seconds > 0.0 ? seconds : 0.0;
    if (k.left == 0.0) {
        values_[i] = goal;
        moved_ = true;
    }
}

// ---- taking over from an edited pattern ----

namespace {

// How far ahead an edit is looked past for a sibling, or a line, that is still the same.
constexpr std::size_t REACH = 64;

bool same(const core::Pattern& now, u32 at, const core::Pattern& old, u32 was) {
    const core::Block& a = now.blocks[at];
    const core::Block& b = old.blocks[was];
    return a.kind == b.kind && a.name == b.name && a.length == b.length && a.after == b.after && a.end - at == b.end - was && a.enters == b.enters;
}

std::vector<u32> inside(const core::Pattern& p, u32 at) {
    std::vector<u32> out;
    for (u32 kid = at + 1; kid < p.blocks[at].end; kid = p.blocks[kid].end) out.push_back(kid);
    return out;
}

// Takes `at` in `now` for `was` in `old`, and pairs up what is inside: first the blocks that look the same, in order, then those left
// between them by kind.
void pair(std::vector<u32>& twins, const core::Pattern& now, u32 at, const core::Pattern& old, u32 was) {
    twins[at] = was;
    const std::vector<u32> from = inside(now, at);
    const std::vector<u32> to = inside(old, was);
    if (now.blocks[at].kind == core::BlockKind::Chance) {
        // `usually` stays `usually`, whatever is in it.
        if (old.blocks[was].kind != core::BlockKind::Chance) return;
        for (int i = 0; i < 2; ++i) pair(twins, now, from[i], old, to[i]);
        return;
    }
    std::vector<std::size_t> mates(from.size(), SIZE_MAX);
    std::vector<bool> taken(to.size());
    std::size_t next = 0;
    for (std::size_t i = 0; i < from.size(); ++i) {
        for (std::size_t j = next; j < std::min(to.size(), next + REACH); ++j) {
            if (!same(now, from[i], old, to[j])) continue;
            mates[i] = j;
            taken[j] = true;
            next = j + 1;
            break;
        }
    }
    next = 0;
    for (std::size_t i = 0; i < from.size(); ++i) {
        if (mates[i] == SIZE_MAX) {
            std::size_t j = next;
            while (j < to.size() && !taken[j] && now.blocks[from[i]].kind != old.blocks[to[j]].kind) ++j;
            if (j < to.size() && !taken[j]) mates[i] = j;
        }
        if (mates[i] != SIZE_MAX) next = mates[i] + 1;
    }
    for (std::size_t i = 0; i < from.size(); ++i) {
        if (mates[i] != SIZE_MAX) pair(twins, now, from[i], old, to[mates[i]]);
    }
}

// Pairs the lines of `block` with those of `was` in the old pattern: first the lines that are the same but for their numbers, then the
// others by kind, both in order.
void pair_lines(std::vector<u32>& mates, const Script& now, u32 block, const Script& old, u32 was) {
    const core::Span& to = now.by_block[block];
    const core::Span& from = old.by_block[was];
    std::vector<bool> taken(from.len);
    for (const bool strict : {true, false}) {
        for (std::size_t i = 0; i < to.len; ++i) {
            const u32 line = now.choosers[to.start + i];
            if (mates[line] != core::NONE) continue;
            const Line& a = now.pattern.lines[line];
            for (std::size_t j = std::max(i, REACH) - REACH; j < std::min<std::size_t>(from.len, i + REACH); ++j) {
                const u32 other = old.choosers[from.start + j];
                const Line& b = old.pattern.lines[other];
                if (taken[j] || a.kind != b.kind || (strict && (a.side != b.side || a.moves != b.moves))) continue;
                mates[line] = other;
                taken[j] = true;
                break;
            }
        }
    }
}

}  // namespace

void Playing::prepare(std::shared_ptr<const Script> was) {
    const Script& now = *script_;
    const Script& old = *was;
    mates_.blocks.assign(now.pattern.blocks.size(), core::NONE);
    mates_.lines.assign(now.pattern.lines.size(), core::NONE);
    mates_.inputs.assign(now.pattern.inputs.size(), core::NONE);
    pair(mates_.blocks, now.pattern, 0, old.pattern, 0);
    for (std::size_t i = 0; i < mates_.blocks.size(); ++i) {
        if (mates_.blocks[i] != core::NONE) pair_lines(mates_.lines, now, static_cast<u32>(i), old, mates_.blocks[i]);
    }
    for (std::size_t i = 0; i < mates_.inputs.size(); ++i) {
        for (std::size_t j = 0; j < old.pattern.inputs.size(); ++j) {
            if (now.pattern.inputs[i].name == old.pattern.inputs[j].name) mates_.inputs[i] = static_cast<u32>(j);
        }
    }
    mates_.was = std::move(was);
}

void Playing::swap(Playing& next) {
    if (next.mates_.was != script_) next.prepare(script_);
    for (std::size_t i = 0; i < next.knobs_.size(); ++i) {
        const u32 j = next.mates_.inputs[i];
        if (j == core::NONE) continue;
        const core::Input& in = next.script_->pattern.inputs[i];
        Knob& k = next.knobs_[i];
        const Knob& old = knobs_[j];
        k.held = old.held;
        if (old.held) k.goal = std::clamp(old.goal, in.low, in.high);
        const double now = started_ ? std::clamp(values_[j], in.low, in.high) : k.goal;
        k.left = now == k.goal ? 0.0 : k.goal == old.goal && old.left > 0.0 ? old.left : core::GLIDE;
        next.values_[i] = now;
    }
    next.moved_ = true;
    if (started_) {
        next.started_ = true;
        // The blocks that wait for a length to be asked have the one of their inputs' defaults until then.
        next.tree_.resume(tree_, next.mates_.blocks);
        for (std::size_t i = 0; i < next.picks_.size(); ++i) {
            if (next.mates_.lines[i] != core::NONE) next.picks_[i] = picks_[next.mates_.lines[i]];
        }
    }
    std::swap(*this, next);
    // It holds on to the old script no longer than the caller does.
    std::swap(mates_, next.mates_);
}

}  // namespace visual
