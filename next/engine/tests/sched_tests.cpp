// The timing promise for every pattern of up to a few parts, not for one example: whatever chance decides, an input asks for or an edit
// changes, each tick belongs to exactly one turn of each block, for ever. After blood/sched/every_tests.blood.
//
// A pattern's clocks have finitely many settings, so all of them can be visited. `Slow` says what the next tick has to be from the last
// one, in the words of the language page and without the runtime's shortcuts: where the runtime jumps ahead, it counts tick by tick. The
// two are compared on every step from every reachable setting, so what is shown holds for sessions of any length.
#include <algorithm>
#include <deque>
#include <optional>
#include <string>
#include <unordered_set>

#include "engine/tests/check.h"
#include "sched/sched.h"

using core::Block;
using core::BlockKind;
using core::u32;

namespace sched {

// The tests' way into a tree.
struct Inspect {
    using Cell = Tree::Cell;
    static std::vector<Cell>& cells(Tree& t) { return t.cells_; }
    static std::vector<u32>& cuts(Tree& t) { return t.cuts_; }
    static std::vector<std::uint8_t>& live(Tree& t) { return t.live_; }
};

}  // namespace sched

namespace {

using sched::Inspect;
using sched::Tree;

// Parts beside and inside each other. What a block's length is comes later.
struct Shape {
    enum Kind { Plain, Late, Paced, Quick, Steps, Chance } kind;
    std::vector<Shape> kids;
    // Of `Chance`: `kids` is `usually`.
    std::vector<Shape> some;
};
using Row = std::vector<Shape>;

std::vector<Shape> parts(u32 n, bool open);

// Every way to put `n` parts beside each other, and inside.
std::vector<Row> rows(u32 n, bool open) {
    if (n == 0) return {Row{}};
    std::vector<Row> out;
    for (u32 first = 1; first <= n; ++first) {
        for (const Shape& one : parts(first, open)) {
            for (const Row& rest : rows(n - first, open)) {
                Row row{one};
                row.insert(row.end(), rest.begin(), rest.end());
                out.push_back(row);
            }
        }
    }
    return out;
}

// Every single part made of `n`. `open` is whether its owner's length varies, which rules out what the parser refuses there.
std::vector<Shape> parts(u32 n, bool open) {
    std::vector<Shape> out;
    for (const Row& kids : rows(n - 1, false)) {
        out.push_back({Shape::Plain, kids, {}});
        out.push_back({Shape::Late, kids, {}});
    }
    for (const Row& kids : rows(n - 1, true)) {
        out.push_back({Shape::Paced, kids, {}});
        if (!open) out.push_back({Shape::Quick, kids, {}});
    }
    for (u32 left = 1; left < n && !open; ++left) {
        for (const Row& a : rows(left - 1, false)) {
            for (const Row& b : rows(n - left - 1, false)) out.push_back({Shape::Steps, {{Shape::Plain, a, {}}, {Shape::Plain, b, {}}}, {}});
        }
    }
    for (u32 left = 0; left < n; ++left) {
        for (const Row& a : rows(left, true)) {
            for (const Row& b : rows(n - 1 - left, false)) out.push_back({Shape::Chance, a, b});
        }
    }
    return out;
}

// Blocks with their lengths, which `code` picks: each choice among n takes its remainder by n.
struct Build {
    u32 code, top;
    std::vector<Block> blocks;
    std::vector<u32> cuts;

    u32 pick(u32 n) {
        const u32 digit = code % n;
        code /= n;
        return digit;
    }
    void add(Block head, const Row& kids, u32 owner) {
        const std::size_t at = blocks.size();
        blocks.push_back(std::move(head));
        for (const Shape& k : kids) shape(k, owner);
        blocks[at].end = static_cast<u32>(blocks.size());
    }
    void shape(const Shape& s, u32 owner) {
        Block b{.enters = true};
        switch (s.kind) {
        case Shape::Plain:
            b.length = 1 + pick(top);
            return add(b, s.kids, b.length);
        case Shape::Late:
            b.length = 2 + pick(top);
            b.after = 1 + pick(b.length - 1);
            return add(b, s.kids, b.length);
        case Shape::Paced:
            b.length = 1 + pick(top);
            b.pace = core::Value::input(0);
            return add(b, s.kids, 1);
        case Shape::Quick: {
            // One, two or three cuts that fill the owner.
            const u32 start = static_cast<u32>(cuts.size());
            u32 left = owner;
            while (left > 0 && cuts.size() < start + 2) {
                cuts.push_back(1 + pick(left));
                left -= cuts.back();
            }
            if (left > 0) cuts.push_back(left);
            b.length = cuts[start];
            b.cuts = {start, static_cast<u32>(cuts.size()) - start};
            return add(b, s.kids, 1);
        }
        case Shape::Steps: return add({.kind = BlockKind::Steps}, s.kids, owner);
        case Shape::Chance: {
            const std::size_t at = blocks.size();
            const u32 hold = 1 + pick(top);
            blocks.push_back({.kind = BlockKind::Chance, .every = 2, .apart = pick(3)});
            add(b, s.kids, owner);
            b.length = hold;
            add(b, s.some, hold);
            blocks[at].end = static_cast<u32>(blocks.size());
        }
        }
    }
};

struct Event {
    bool comes = false;
    u32 asks = 0, top = 1;
    // Different blocks are asked for different lengths.
    u32 length(u32 at) const { return (asks + at) % top + 1; }
};

// The pattern as the language page describes it, one tick at a time.
struct Slow {
    Tree t;
    Event e;
    std::vector<u32> entered{};
    u32 asked = 0;

    // `began` says that the owner starts with this tick. `loud` is false for ticks that nobody sees.
    void run(u32 at, bool began, bool loud) {
        auto& cells = Inspect::cells(t);
        const Inspect::Cell c = cells[at];
        Inspect::Cell& now = cells[at];
        switch (c.kind) {
        case BlockKind::Block: {
            if (began && c.after > 0) {
                // Its last turn before this one began before its owner did.
                now.after = 0;
                for (u32 i = 0; i < c.length - c.after; ++i) run(at, i == 0, false);
                run(at, false, loud);
                now.after = c.after;
                return;
            }
            const bool begins = began || c.pos == c.length;
            if (begins) {
                now.pos = 0;
                if (c.cuts.len > 0) {
                    const u32 which = began ? 0 : c.turn;
                    now.length = Inspect::cuts(t)[c.cuts.start + which];
                    now.turn = which + 1 == c.cuts.len ? 0 : which + 1;
                } else if (c.paced && loud) {
                    now.length = e.length(at);
                }
                if (loud) entered.push_back(at);
            }
            ++now.pos;
            for (u32 kid = at + 1; kid < c.end; kid = cells[kid].end) run(kid, begins, loud);
            break;
        }
        case BlockKind::Steps: {
            const bool over = !began && cells[c.turn].pos == cells[c.turn].length;
            u32 on = began ? at + 1 : over ? cells[c.turn].end : c.turn;
            if (on == c.end) on = at + 1;
            now.turn = on;
            run(on, began || over, loud);
            break;
        }
        case BlockKind::Chance: {
            const u32 usual = at + 1;
            const u32 some = cells[usual].end;
            const u32 into = began ? 0 : c.pos;
            const bool held = !began && c.held;
            const u32 wait = began ? 0 : c.wait;
            const bool over = held && cells[some].pos == cells[some].length;
            const bool tries = loud && !held && wait == 0 && into % c.every == 0;
            asked += tries;
            const bool comes = tries && e.comes;
            now.pos = into + 1;
            now.held = comes || (held && !over);
            now.wait = over && c.after > 0 ? c.after - 1 : over || wait == 0 ? 0 : wait - 1;
            if (comes) {
                run(some, true, loud);
            } else if (held && !over) {
                run(some, false, loud);
            } else {
                run(usual, began || over, loud);
            }
        }
        }
    }
};

// What is on, from the top.
void seen_from(Tree& t, u32 at, std::vector<std::uint8_t>& on) {
    const auto& cells = Inspect::cells(t);
    on[at] = 1;
    const Inspect::Cell& c = cells[at];
    if (c.kind == BlockKind::Steps) return seen_from(t, c.turn, on);
    if (c.kind == BlockKind::Chance) return seen_from(t, c.held ? cells[at + 1].end : at + 1, on);
    for (u32 kid = at + 1; kid < c.end; kid = cells[kid].end) seen_from(t, kid, on);
}

// Runs the tick and says which block broke a rule, plus 1, or 0.
u32 next_tick(Tree& t, const Event& e) {
    Slow s{t, e};
    s.run(0, t.position(0) == 0, true);
    struct Answers final : sched::Answers {
        const Event& e;
        u32 asked = 0;
        explicit Answers(const Event& event) : e(event) {}
        u32 length(u32 at) override { return e.length(at); }
        bool happens(u32) override {
            ++asked;
            return e.comes;
        }
    } answers(e);
    std::vector<u32> entered;
    t.advance(entered, answers);
    // Ticks that nobody saw were not on.
    if (entered != s.entered) return 100;
    if (answers.asked != s.asked) return 101;
    std::vector<std::uint8_t> on(Inspect::cells(t).size());
    seen_from(s.t, 0, on);
    for (std::size_t i = 0; i < on.size(); ++i) {
        const auto& a = Inspect::cells(t)[i];
        const auto& b = Inspect::cells(s.t)[i];
        if (Inspect::live(t)[i] != on[i] || (on[i] && (a.pos != b.pos || a.length != b.length || a.held != b.held || a.wait != b.wait))) return static_cast<u32>(i) + 1;
    }
    return 0;
}

// Whether a block is timed as it was. `every` and what `usually` holds say nothing of when chance comes.
bool untouched(Tree& to, Tree& t, u32 at) {
    const auto& a = Inspect::cells(to)[at];
    const auto& b = Inspect::cells(t)[at];
    if (a.paced) return true;
    if (a.kind == BlockKind::Chance) return a.after >= b.after;
    if (a.after != b.after || a.cuts.len != b.cuts.len) return false;
    for (u32 i = 0; i < a.cuts.len; ++i) {
        if (Inspect::cuts(to)[a.cuts.start + i] != Inspect::cuts(t)[b.cuts.start + i]) return false;
    }
    return a.cuts.len > 0 || a.length == b.length;
}

// Puts `to` in the place of `t`, and says which block broke a rule, plus 1, or 0.
u32 edit(Tree& to, Tree& t) {
    auto& cells = Inspect::cells(to);
    const u32 n = static_cast<u32>(cells.size());
    std::vector<u32> twins(n);
    for (u32 i = 0; i < n; ++i) twins[i] = i;
    to.resume(t, twins);
    if (to.position(0) != std::min(t.position(0), to.length(0))) return 1;
    if (to.position(0) == 0) return 0;
    const bool cut = t.position(0) > to.length(0);
    std::vector<std::uint8_t> on(n), same(n, 1);
    seen_from(to, 0, on);
    for (u32 at = 0; at < n; ++at) {
        const auto& c = cells[at];
        const auto& o = Inspect::cells(t)[at];
        if (Inspect::live(to)[at] != on[at]) return at + 1;
        // Nothing on screen is outside its turn.
        if (on[at] && c.kind == BlockKind::Block && (c.pos == 0 || c.pos > c.length)) return at + 1;
        // Whatever nobody edited, nor anything around it, is where it was.
        if (!same[at] || cut) continue;
        if (at > 0 && on[at] && (!Inspect::live(t)[at] || c.pos != o.pos || c.length != o.length || c.held != o.held || c.wait != o.wait)) return at + 1;
        bool alike = true;
        for (u32 kid = at + 1; kid < c.end; kid = cells[kid].end) alike &= bool(same[kid] = untouched(to, t, kid));
        if (c.kind == BlockKind::Steps && !alike) std::fill(same.begin() + at + 1, same.begin() + c.end, std::uint8_t{0});
        for (u32 k = at + 1; k < c.end; ++k) {
            if (!same[k]) std::fill(same.begin() + k, same.begin() + cells[k].end, std::uint8_t{0});
        }
    }
    return 0;
}

// All of a tree that can change, a byte each, after its version.
std::string save(Tree& t, std::size_t version) {
    std::string out(reinterpret_cast<const char*>(&version), 2);
    for (std::size_t i = 0; i < Inspect::cells(t).size(); ++i) {
        const auto& c = Inspect::cells(t)[i];
        for (u32 x : {c.length, c.pos, c.turn, c.wait, u32{c.held}, u32{Inspect::live(t)[i]}}) out += static_cast<char>(x);
    }
    return out;
}

Tree load(const std::vector<Tree>& versions, const std::string& m) {
    Tree t = versions[static_cast<unsigned char>(m[0]) + 256u * static_cast<unsigned char>(m[1])];
    for (std::size_t i = 0; i < Inspect::cells(t).size(); ++i) {
        auto& c = Inspect::cells(t)[i];
        const auto byte = [&](std::size_t k) { return u32{static_cast<unsigned char>(m[2 + i * 6 + k])}; };
        if (c.length != UINT32_MAX) c.length = byte(0);
        c.pos = byte(1);
        c.turn = byte(2);
        c.wait = byte(3);
        c.held = byte(4) != 0;
        Inspect::live(t)[i] = static_cast<std::uint8_t>(byte(5));
    }
    return t;
}

// The versions of `row` in each of `cycles`, with blocks of up to about `top` ticks: about `most` for each cycle, evenly spread if there
// are more.
std::vector<Tree> versions_of(const Row& row, const std::vector<u32>& cycles, u32 top, u32 most) {
    std::vector<Tree> out;
    for (u32 cycle : cycles) {
        const auto made = [&](u32 code) -> std::optional<Tree> {
            Build b{code, top, {}, {}};
            b.add({.enters = true, .length = cycle}, row, cycle);
            // It says more than there is to pick.
            if (b.code != 0) return std::nullopt;
            return Tree(b.blocks, b.cuts);
        };
        // A short block leaves fewer choices than a long one, so there are gaps.
        std::vector<Tree> all;
        for (u32 code = 0, last = 0; code < last + 500; ++code) {
            if (auto t = made(code)) {
                all.push_back(std::move(*t));
                last = code;
            }
        }
        for (std::size_t i = 0; i < all.size(); i += all.size() <= most ? 1 : (all.size() / most | 1)) out.push_back(all[i]);
    }
    return out;
}

struct Found {
    std::size_t shapes = 0, versions = 0, settings = 0, wrong = 0;
};

// Goes through every setting that ticks, chance, inputs and edits lead to.
void explore(const std::vector<Tree>& versions, u32 top, Found& f) {
    std::unordered_set<std::string> seen;
    std::deque<std::string> todo;
    const auto reach = [&](std::string m) {
        const auto [at, fresh] = seen.insert(std::move(m));
        if (fresh) todo.push_back(*at);
    };
    bool asks = false, rolls = false;
    for (std::size_t i = 0; i < versions.size(); ++i) {
        Tree t = versions[i];
        reach(save(t, i));
        for (const auto& c : Inspect::cells(t)) {
            asks |= c.paced;
            rolls |= c.kind == BlockKind::Chance;
        }
    }
    while (!todo.empty()) {
        const std::string m = std::move(todo.front());
        todo.pop_front();
        const std::size_t version = static_cast<unsigned char>(m[0]) + 256u * static_cast<unsigned char>(m[1]);
        for (u32 a = 0; a < (asks ? top : 1); ++a) {
            for (int comes = 0; comes <= int{rolls}; ++comes) {
                Tree t = load(versions, m);
                f.wrong += next_tick(t, {comes == 1, a, top}) != 0;
                reach(save(t, version));
            }
        }
        for (std::size_t i = 0; i < versions.size(); ++i) {
            Tree t = load(versions, m);
            Tree to = versions[i];
            f.wrong += edit(to, t) != 0;
            reach(save(to, i));
        }
        if (f.wrong) return;
    }
    f.settings += seen.size();
}

Found go_through(u32 n, const std::vector<u32>& cycles, u32 top, u32 most) {
    Found f;
    for (const Row& row : rows(n, false)) {
        const std::vector<Tree> versions = versions_of(row, cycles, top, most);
        ++f.shapes;
        f.versions += versions.size();
        explore(versions, top, f);
    }
    return f;
}

TEST("every pattern of one part keeps every tick, whatever chance, inputs and edits do") {
    const Found f = go_through(1, {1, 2, 3, 5, 6}, 4, 1000);
    CHECK(f.shapes == 5 && f.settings > 5'000 && f.wrong == 0);
}

TEST("every pattern of two parts keeps every tick, whatever chance, inputs and edits do") {
    const Found f = go_through(2, {4}, 3, 40);
    CHECK(f.shapes == 53 && f.settings > 40'000 && f.wrong == 0);
}

TEST("every pattern of three parts keeps every tick, whatever chance, inputs and edits do") {
    const Found f = go_through(3, {3}, 2, 3);
    CHECK(f.shapes == 711 && f.versions > 2'000 && f.settings > 50'000 && f.wrong == 0);
}

TEST("going through every pattern notices a turn that is cut short while it runs") {
    std::vector<Tree> versions = versions_of({{Shape::Paced, {}, {}}}, {4}, 3, 1000);
    Tree t = versions.back();
    CHECK(next_tick(t, {false, 1, 3}) == 0);
    Tree wrong = t;
    // The runtime and the slow way then start from different clocks.
    Slow s{wrong, {false, 1, 3}};
    Inspect::cells(t)[1].length = Inspect::cells(t)[1].pos;
    s.run(0, false, true);
    next_tick(t, {false, 1, 3});
    CHECK(Inspect::cells(t)[1].pos != Inspect::cells(s.t)[1].pos);
}

TEST("starting blocks that begin later takes no longer the deeper they lie in each other") {
    // As deep as the language allows. One look at each block at a time is over at once; two for each level is not over today.
    const u32 deep = 32;
    std::vector<Block> blocks{{.enters = true, .end = deep + 1, .length = 64}};
    for (u32 i = 0; i < deep; ++i) blocks.push_back({.enters = true, .end = deep + 1, .length = 64, .after = 63});
    Tree t(blocks, {});
    for (u32 i = 0; i < 200; ++i) {
        struct None final : sched::Answers {
            u32 length(u32) override { return 1; }
            bool happens(u32) override { return false; }
        } none;
        std::vector<u32> entered;
        t.advance(entered, none);
        CHECK(t.position(0) == i % 64 + 1);
        for (u32 at = 1; at <= deep; ++at) CHECK(t.position(at) >= 1 && t.position(at) <= 64);
    }
}

}  // namespace
