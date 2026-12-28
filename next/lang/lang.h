// The pattern language: source text in, a `core::Pattern` out. docs/blood-pattern-language.md describes it, and
// blood/lang/parser.blood is the reference, word for word: people read these messages.
#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "core/pattern.h"

namespace lang {

// Why a source was refused. `line` and `col` count from 1, `col` in bytes.
struct Error {
    std::string message;
    std::size_t line = 0;
    std::size_t col = 0;
    // `line:col: message`.
    std::string text() const;
};

// Any text at all is either a pattern or refused, and then `why` says so.
std::optional<core::Pattern> read(std::string_view source, Error& why);

// Whether `w` is a word of the language, and so no name.
bool reserved(std::string_view w);

// The ticks in a time: at least one.
core::u32 frames(double seconds);

// What `x` is while the inputs are at `inputs`. Dividing by 0 gives 0.
double value(const core::Value& x, std::span<const core::Op> ops, std::span<const double> inputs);

// Where a motion is when its block is `p` of the way, from 0 to 1.
double motion(const core::Motion& m, std::span<const core::Op> ops, std::span<const double> inputs, double p);

struct Builtin {
    std::string_view name;
    std::string_view blurb;
    std::string_view source;
};

// The patterns that come with trance, from lang/patterns.
extern const std::array<Builtin, 8> BUILTINS;

}  // namespace lang
