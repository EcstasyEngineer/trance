// The clocks of a playing pattern: which of its blocks are on, and how far each has got. A block's index is its place in
// `core::Pattern::blocks`, so callers can keep their own tables by block. blood/sched/sched.blood is the reference.
#pragma once

#include <span>
#include <vector>

#include "core/pattern.h"

namespace sched {

using core::u32;

// What a block that starts wants to know.
class Answers {
public:
    // The length in ticks of a paced block that starts now.
    virtual u32 length(u32 block) = 0;
    // Whether a `sometimes` comes now.
    virtual bool happens(u32 block) = 0;

protected:
    ~Answers() = default;
};

class Tree {
public:
    // The clocks of a pattern that has not started. A paced block needs the length it has until it is asked.
    Tree(std::span<const core::Block> blocks, std::span<const u32> cuts);

    // Back to before the first tick.
    void reset();
    // Runs one tick. Appends to `entered` each block that starts with it and has something to choose, owners first.
    void advance(std::vector<u32>& entered, Answers& answers) { step(0, entered, answers); }

    // Takes over from `old` in the middle of its cycle. This is a fresh tree; `twins[i]` is the block of `old` that block `i` stands
    // for, or `core::NONE`, and a block has a twin only if its owner has one.
    //
    // The new tree goes on from the same tick, or ends its cycle there if it is not that long. Every clock then reads what it would
    // after running that far from the start. Chance and pace have no such answer, so those blocks go on from where their twins are,
    // as long as the clocks around both agree.
    void resume(const Tree& old, std::span<const u32> twins);

    u32 length(u32 at) const { return cells_[at].length; }
    // Ticks run of the present turn: 0 before the first, `length` on the last.
    u32 position(u32 at) const { return cells_[at].pos; }
    bool active(u32 at) const { return live_[at] != 0; }
    // Whether its last tick has run; the next one starts it again.
    bool complete(u32 at) const { return cells_[at].pos == cells_[at].length; }
    // The tick on screen, from 0. Only for a block that is on.
    u32 frame(u32 at) const { return cells_[at].pos == 0 ? 0 : cells_[at].pos - 1; }
    // `frame / length`, so 0 up to but not including 1.
    float progress(u32 at) const { return static_cast<float>(frame(at)) / static_cast<float>(length(at)); }

private:
    // The tests go through every state there is.
    friend struct Inspect;

    struct Cell {
        core::BlockKind kind;
        bool enters;
        // Its length is asked again each time it starts.
        bool paced;
        // Chance: `sometimes` is on.
        bool held;
        u32 end;
        u32 length;
        // Ticks run: 0 before the first and `length` on the last. Chance: ticks its owner has run.
        u32 pos;
        // Block: which of its cuts comes next. Steps: the child that is on.
        u32 turn;
        // Block: when it first starts. Chance: the pause after a `sometimes`.
        u32 after;
        // Chance: ticks between tries, and ticks left of the pause.
        u32 every;
        u32 wait;
        core::Span cuts;
    };

    void step(u32 at, std::vector<u32>& entered, Answers& answers);
    void place(u32 at, u32 pos, u32 length);
    void seek(u32 at, u32 n);
    void seek_inside(u32 at, u32 n);
    void carry(const Tree& old, std::span<const u32> twins, u32 at);
    void light(u32 at, bool on);

    std::vector<Cell> cells_;
    std::vector<u32> cuts_;
    // Which blocks are on screen.
    std::vector<std::uint8_t> live_;
};

}  // namespace sched
