#include "sched/sched.h"

#include <algorithm>

namespace sched {

using core::BlockKind;

// How long `usually` lasts: until something else comes.
static constexpr u32 OPEN = UINT32_MAX;

Tree::Tree(std::span<const core::Block> blocks, std::span<const u32> cuts) : cuts_(cuts.begin(), cuts.end()), live_(blocks.size()) {
    cells_.reserve(blocks.size());
    for (const core::Block& b : blocks) {
        const bool chance = b.kind == BlockKind::Chance;
        cells_.push_back({.kind = b.kind,
                          .enters = b.enters,
                          .paced = b.pace.has_value(),
                          .held = false,
                          .end = b.end,
                          .length = b.kind == BlockKind::Block && b.length == 0 ? OPEN : b.length,
                          .pos = 0,
                          .turn = 0,
                          .after = chance ? b.apart : b.after,
                          .every = b.every,
                          .wait = 0,
                          .cuts = b.cuts});
    }
    reset();
}

void Tree::reset() {
    seek(0, 0);
    light(0, true);
}

// No cell is added or removed while it runs, so references stay good.
void Tree::step(u32 at, std::vector<u32>& entered, Answers& answers) {
    Cell& c = cells_[at];
    switch (c.kind) {
    case BlockKind::Block: {
        if (c.pos == c.length) {
            c.pos = 0;
            if (c.end > at + 1) {
                seek_inside(at, 0);
                light(at, true);
            }
        }
        if (c.pos == 0) {
            if (c.paced) c.length = std::max(answers.length(at), 1u);
            if (c.cuts.len > 0) {
                c.length = cuts_[c.cuts.start + c.turn];
                c.turn = (c.turn + 1) % c.cuts.len;
            }
            if (c.enters) entered.push_back(at);
        }
        for (u32 kid = at + 1; kid < c.end; kid = cells_[kid].end) step(kid, entered, answers);
        ++c.pos;
        break;
    }
    case BlockKind::Steps: {
        if (complete(c.turn)) {
            light(c.turn, false);
            c.turn = cells_[c.turn].end;
            if (c.turn == c.end) c.turn = at + 1;
            light(c.turn, true);
        }
        step(c.turn, entered, answers);
        break;
    }
    case BlockKind::Chance: {
        const u32 usual = at + 1;
        const u32 some = cells_[usual].end;
        const bool leaves = c.held && complete(some);
        // A pause of nothing still gives `usually` one turn.
        const bool comes = !c.held && c.wait == 0 && c.pos % c.every == 0 && answers.happens(at);
        if (leaves || comes) {
            c.held = comes;
            seek(comes ? some : usual, 0);
            light(at, true);
        }
        c.wait = leaves ? std::max(c.after, 1u) - 1 : c.wait > 0 ? c.wait - 1 : 0;
        ++c.pos;
        step(c.held ? some : usual, entered, answers);
        break;
    }
    }
}

void Tree::seek_inside(u32 at, u32 n) {
    for (u32 kid = at + 1; kid < cells_[at].end; kid = cells_[kid].end) seek(kid, n);
}

// Sets a block's own clock, and what is inside as far along.
void Tree::place(u32 at, u32 pos, u32 length) {
    cells_[at].pos = pos;
    cells_[at].length = length;
    seek_inside(at, pos);
}

// Puts a block, wherever it is, where `n` ticks of its owner leave it, if chance does nothing and a paced one keeps its length; with 0
// it is where its owner's start finds it. It comes to each block inside once: to start them all first and then move them on would take
// twice as long for every level.
void Tree::seek(u32 at, u32 n) {
    Cell& c = cells_[at];
    c.held = false;
    c.wait = 0;
    c.turn = 0;
    switch (c.kind) {
    case BlockKind::Block:
        if (n == 0) {
            // One that starts later is at the end of a turn that nobody saw begin.
            place(at, c.after > 0 ? c.length - c.after : 0, c.length);
        } else if (c.cuts.len > 0) {
            u32 left = n;
            u32 i = 0;
            // They fill the owner once, but a `sometimes` that was shortened while it held still has its old length.
            while (left > cuts_[c.cuts.start + i]) {
                left -= cuts_[c.cuts.start + i];
                i = (i + 1) % c.cuts.len;
            }
            c.turn = (i + 1) % c.cuts.len;
            place(at, left, cuts_[c.cuts.start + i]);
        } else {
            const u32 from = c.after > 0 ? c.length - c.after : 0;
            place(at, (n - 1 + from) % c.length + 1, c.length);
        }
        break;
    case BlockKind::Steps: {
        c.pos = 0;
        u32 on = at + 1;
        u32 left = 0;
        if (n > 0) {
            u32 round = 0;
            for (u32 kid = at + 1; kid < c.end; kid = cells_[kid].end) round += cells_[kid].length;
            left = (n - 1) % round + 1;
            while (left > cells_[on].length) {
                left -= cells_[on].length;
                on = cells_[on].end;
            }
        }
        c.turn = on;
        for (u32 kid = at + 1; kid < c.end; kid = cells_[kid].end) seek(kid, kid == on ? left : 0);
        break;
    }
    case BlockKind::Chance:
        c.pos = n;
        seek(at + 1, n);
        seek(cells_[at + 1].end, 0);
        break;
    }
}

void Tree::resume(const Tree& old, std::span<const u32> twins) {
    const u32 tick = std::min(old.cells_[0].pos, cells_[0].length);
    if (tick == 0) return;
    seek(0, tick);
    carry(old, twins, 0);
    light(0, true);
}

// Copies from `at`'s twin what `seek` could not know. The clocks around both agree.
void Tree::carry(const Tree& old, std::span<const u32> twins, u32 at) {
    const u32 was = twins[at];
    Cell& c = cells_[at];
    if (was == core::NONE || c.kind != old.cells_[was].kind) return;
    const Cell& o = old.cells_[was];
    if (c.paced && o.paced) {
        place(at, o.pos, o.length);
    } else if (c.pos != o.pos) {
        return;
    }
    if (o.kind == BlockKind::Chance) {
        c.held = o.held;
        c.wait = std::min(o.wait, c.after);
        // It lasts as long as it was given.
        const u32 branch = o.held ? cells_[at + 1].end : at + 1;
        const Cell& from = old.cells_[o.held ? old.cells_[was + 1].end : was + 1];
        place(branch, from.pos, from.length);
    }
    for (u32 kid = at + 1; kid < c.end; kid = cells_[kid].end) {
        // The other steps have not begun, whatever their twins did.
        if (o.kind != BlockKind::Steps || kid == c.turn) carry(old, twins, kid);
    }
}

// Marks a block and what is on inside it, or puts all of it out.
void Tree::light(u32 at, bool on) {
    const Cell& c = cells_[at];
    if (!on) {
        std::fill(live_.begin() + at, live_.begin() + c.end, std::uint8_t{0});
        return;
    }
    live_[at] = 1;
    u32 only = at;
    if (c.kind == BlockKind::Steps) only = c.turn;
    if (c.kind == BlockKind::Chance) only = c.held ? cells_[at + 1].end : at + 1;
    for (u32 kid = at + 1; kid < c.end; kid = cells_[kid].end) light(kid, only == at || kid == only);
}

}  // namespace sched
