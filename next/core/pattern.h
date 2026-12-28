// A pattern as `lang` reads it, and as `sched` and `visual` play it: lists that point into each other, so that playing neither
// looks up names nor allocates. docs/blood-pattern-language.md says what it all means.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace core {

using u32 = std::uint32_t;
inline constexpr u32 NONE = UINT32_MAX;

// Which of the two themes that are playing. `Either` is tossed each time something is chosen.
enum class Side : std::uint8_t { One, Two, Either };

struct Span {
    u32 start = 0;
    u32 len = 0;
    bool operator==(const Span&) const = default;
};

// A step of a `[sum]`, in postfix order. `Number` uses `number`, `Input` uses `input`.
struct Op {
    enum class Kind : std::uint8_t { Number, Input, Add, Subtract, Multiply, Divide, Min, Max };
    Kind kind = Kind::Number;
    u32 input = 0;
    double number = 0.0;
    bool operator==(const Op&) const = default;
};

// A number, an input by its place in `Pattern::inputs`, or a `[sum]` as a stretch of `Pattern::ops`. Times are in seconds.
struct Value {
    enum class Kind : std::uint8_t { Number, Input, Sum };
    Kind kind = Kind::Number;
    // The input, or where the sum is.
    Span at;
    double number = 0.0;

    static Value of(double x) { return {.kind = Kind::Number, .number = x}; }
    static Value input(u32 i) { return {.kind = Kind::Input, .at = {i, 0}}; }
    static Value sum(Span s) { return {.kind = Kind::Sum, .at = s}; }
    bool is(double x) const { return kind == Kind::Number && number == x; }
    bool operator==(const Value&) const = default;
};

// How often: `value` times in 1, or, with `one_in`, once in `value` and never when that is 0.
struct Chance {
    Value value = Value::of(1.0);
    bool one_in = false;
};

// `A`, `A -> B` and `A -> B -> C`, by how many of `points` there are. `block` is the one whose length it takes.
struct Motion {
    std::uint8_t count = 1;
    u32 block = NONE;
    Value points[3];

    static Motion still(double x) { return {.points = {Value::of(x)}}; }
    bool is(double x) const { return count == 1 && points[0].is(x); }
};

// In ticks. Without `hold` it stays as long as its block leaves room for.
struct Fade {
    u32 rise = 0;
    std::optional<u32> hold;
    u32 fall = 0;
};

enum class LineKind : std::uint8_t { Image, Word, Caption, Subtext, Spiral };

// Something on screen.
struct Line {
    LineKind kind = LineKind::Image;
    Side side = Side::Either;
    // An image that moves, each `nth` time. For words, `nth` is how often they show.
    bool moves = false;
    u32 nth = 1;
    u32 block = 0;
    Chance chance;
    Motion zoom = Motion::still(0.0);
    Motion approach = Motion::still(0.0);
    Motion opacity = Motion::still(1.0);
    Motion speed = Motion::still(1.0);
    std::optional<Fade> fade;
    // The part of its block in which it shows.
    std::optional<std::pair<double, double>> show;
};

enum class BlockKind : std::uint8_t {
    // `pattern` and `every`, and what is inside `usually` and `sometimes`. It repeats until its owner ends.
    Block,
    // Blocks joined by `then`: one child at a time.
    Steps,
    // Two children, `usually` and `sometimes`: one of them at a time.
    Chance,
};

// A block, in the order of the source: `Pattern::blocks[0]` is the whole pattern, the first child of block `i` is `i + 1`, and its
// next sibling is `end`. Lengths are in ticks.
struct Block {
    BlockKind kind = BlockKind::Block;
    // Something is chosen when it starts.
    bool enters = false;
    // Empty but for a `pattern`.
    std::string name;
    u32 end = 0;
    // 0 for `Steps`, for `Chance`, and for `usually`, which lasts until something else comes.
    u32 length = 0;
    // When it first starts, after its owner does.
    u32 after = 0;
    // Its lengths one after another, in `Pattern::cuts`. They fill its owner exactly.
    Span cuts;
    // Its length in seconds, asked again each time it starts.
    std::optional<Value> pace;
    // For `Chance`: how often it is tried, and how long it leaves alone after a `sometimes`.
    u32 every = 0;
    u32 apart = 0;
    Chance chance;
};

// Something that the outside may turn while the pattern plays, within low..high. `time` says it is in seconds.
struct Input {
    std::string name;
    double low = 0.0;
    double high = 0.0;
    double start = 0.0;
    bool time = false;
};

struct Pattern {
    std::string name;
    std::vector<Input> inputs;
    std::vector<Block> blocks;
    std::vector<Line> lines;
    std::vector<Op> ops;
    std::vector<u32> cuts;
};

}  // namespace core
