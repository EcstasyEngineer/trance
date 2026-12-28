#include "engine/cast.h"

#include <algorithm>
#include <utility>

namespace engine {

Opened open(const Order& order, std::string_view source) {
    Opened o{.ticket = order.ticket};
    o.pattern = visual::Playing::open(source, o.why);
    if (o.pattern && order.was) o.pattern->prepare(order.was);
    return o;
}

std::optional<Order> Cast::pending() {
    while (!orders_.empty()) {
        Order o = std::move(orders_.front());
        orders_.erase(orders_.begin());
        if (wants(o.ticket)) return o;
    }
    return std::nullopt;
}

bool Cast::wants(std::uint64_t ticket) const {
    return (next_.kind == Next::Kind::Ordered && next_.ticket == ticket) || (edit_ && edit_->ticket == ticket) || asked_ == ticket;
}

Order Cast::play() {
    Order o = order(std::nullopt);
    asked_ = o.ticket;
    return o;
}

void Cast::release(core::Rng& rng, u32 fps) {
    asked_.reset();
    if (!holding_) return;
    holding_ = false;
    next_.kind = Next::Kind::Same;
    decide(rng, fps);
}

const Entry* Cast::entry(u32 id) const {
    for (const Entry& e : pool_) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

void Cast::list(std::vector<Entry> pool, core::Rng& rng, u32 fps) {
    const std::vector<Entry> old = std::exchange(pool_, std::move(pool));
    std::erase_if(broken_, [&](const auto& b) {
        const Entry* e = entry(b.first);
        return !e || e->rev != b.second;
    });
    const Entry* on = who_.kind == Who::Kind::Own ? entry(who_.id) : nullptr;
    if (on && now && on->rev != (edit_ ? edit_->rev : who_.rev)) {
        Order o = order(on->id);
        o.was = now->script();
        edit_ = Edit{o.ticket, on->rev};
        orders_.push_back(std::move(o));
    }
    if (holding_) return;
    // A draw stands unless its odds were others.
    const bool same = std::equal(old.begin(), old.end(), pool_.begin(), pool_.end(), [](const Entry& a, const Entry& b) { return a.id == b.id && a.weight == b.weight; });
    const Entry* coming = next_.kind == Next::Kind::Same ? nullptr : entry(next_.who.id);
    if (!same || (next_.kind != Next::Kind::Same && (!coming || coming->rev != next_.who.rev))) decide(rng, fps);
}

std::uint64_t Cast::weight(const Entry& e) const {
    return std::find(broken_.begin(), broken_.end(), std::pair(e.id, e.rev)) == broken_.end() ? e.weight : 0;
}

void Cast::decide(core::Rng& rng, u32 fps) {
    next_.kind = Next::Kind::Same;
    std::uint64_t total = 0;
    bool stays = false;
    for (const Entry& e : pool_) {
        const std::uint64_t w = weight(e);
        total += w;
        if (w > 0 && who_.kind == Who::Kind::Own && who_.id == e.id) stays = true;
    }
    if (total == 0) return;
    if (stays && now) {
        const std::uint64_t length = std::uint64_t{now->length()} * 120 / fps;
        if (length > STAY_TICKS && rng.below(length) >= STAY_TICKS) return;
    }
    std::uint64_t at = rng.below(total);
    for (const Entry& e : pool_) {
        const std::uint64_t w = weight(e);
        if (at >= w) {
            at -= w;
            continue;
        }
        if (who_.kind == Who::Kind::Own && who_.id == e.id) return;
        Order o = order(e.id);
        next_.kind = Next::Kind::Ordered;
        next_.who = {Who::Kind::Own, e.id, e.rev};
        next_.ticket = o.ticket;
        orders_.push_back(std::move(o));
        return;
    }
}

bool Cast::step(core::Rng& rng, u32 fps) {
    const bool over = !now || now->done();
    const bool cuts = who_.kind != Who::Kind::Own || next_.who.kind == Who::Kind::Played;
    const bool changes = next_.kind == Next::Kind::Ready && (over || cuts);
    if (changes) {
        now = std::move(next_.playing);
        next_.playing.reset();
        next_.kind = Next::Kind::Same;
        who_ = next_.who;
        edit_.reset();
    }
    if ((over || changes) && next_.kind == Next::Kind::Same && !holding_ && now) decide(rng, fps);
    return changes;
}

bool Cast::take(Opened& o, core::Rng& rng, u32 fps) {
    if (asked_ == o.ticket) {
        asked_.reset();
        if (o.pattern) {
            next_.kind = Next::Kind::Ready;
            next_.who = {Who::Kind::Played, 0, 0};
            std::swap(next_.playing, o.pattern);
            holding_ = true;
        }
        return false;
    }
    if (edit_ && edit_->ticket == o.ticket) {
        if (who_.kind == Who::Kind::Own) who_.rev = edit_->rev;
        edit_.reset();
        return o.pattern.has_value();
    }
    if (next_.kind == Next::Kind::Ordered && next_.ticket == o.ticket) {
        if (o.pattern) {
            next_.kind = Next::Kind::Ready;
            std::swap(next_.playing, o.pattern);
        } else {
            broken_.emplace_back(next_.who.id, next_.who.rev);
            decide(rng, fps);
        }
    }
    return false;
}

}  // namespace engine
