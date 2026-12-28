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
    rewind(0);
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
                rewind_inside(at);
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
            rewind(comes ? some : usual);
            light(at, true);
        }
        c.wait = leaves ? std::max(c.after, 1u) - 1 : c.wait > 0 ? c.wait - 1 : 0;
        ++c.pos;
        step(c.held ? some : usual, entered, answers);
        break;
    }
    }
}

// Puts a block where its owner's start finds it.
void Tree::rewind(u32 at) {
    Cell& c = cells_[at];
    c.pos = 0;
    c.turn = c.kind == BlockKind::Steps ? at + 1 : 0;
    c.held = false;
    c.wait = 0;
    rewind_inside(at);
    // One that starts later is at the end of a turn that nobody saw begin.
    if (c.kind == BlockKind::Block && c.after > 0) place(at, c.length - c.after, c.length);
}

void Tree::rewind_inside(u32 at) {
    for (u32 kid = at + 1; kid < cells_[at].end; kid = cells_[kid].end) rewind(kid);
}

// Sets a block's own clock, and what is inside as far along.
void Tree::place(u32 at, u32 pos, u32 length) {
    cells_[at].pos = pos;
    cells_[at].length = length;
    rewind_inside(at);
    for (u32 kid = at + 1; kid < cells_[at].end; kid = cells_[kid].end) seek(kid, pos);
}

// Puts a rewound block where `n` ticks of its owner leave it, if chance does nothing and a paced one keeps its length.
void Tree::seek(u32 at, u32 n) {
    if (n == 0) return;
    Cell& c = cells_[at];
    switch (c.kind) {
    case BlockKind::Block:
        if (c.cuts.len > 0) {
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
        u32 round = 0;
        for (u32 kid = at + 1; kid < c.end; kid = cells_[kid].end) round += cells_[kid].length;
        u32 left = (n - 1) % round + 1;
        u32 kid = at + 1;
        while (left > cells_[kid].length) {
            left -= cells_[kid].length;
            kid = cells_[kid].end;
        }
        c.turn = kid;
        seek(kid, left);
        break;
    }
    case BlockKind::Chance:
        c.pos = n;
        seek(at + 1, n);
        break;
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
