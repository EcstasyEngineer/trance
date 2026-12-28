#include "lang/lang.h"

#include <algorithm>
#include <cmath>

#include "core/clock.h"

namespace lang {

using core::Op;
using core::Value;

std::string Error::text() const { return std::to_string(line) + ":" + std::to_string(col) + ": " + message; }

core::u32 frames(double seconds) { return static_cast<core::u32>(std::clamp(std::round(seconds * core::TICKS_A_SECOND), 1.0, 4294967295.0)); }

// `split` is what dividing by 0 gives. The reader refuses a sum that needs a deeper stack.
double sum(std::span<const Op> ops, std::span<const double> inputs, double split) {
    double stack[16];
    std::size_t n = 0;
    for (const Op& op : ops) {
        if (op.kind == Op::Kind::Number || op.kind == Op::Kind::Input) {
            stack[n++] = op.kind == Op::Kind::Number ? op.number : inputs[op.input];
            continue;
        }
        --n;
        double& a = stack[n - 1];
        const double b = stack[n];
        switch (op.kind) {
        case Op::Kind::Add: a = a + b; break;
        case Op::Kind::Subtract: a = a - b; break;
        case Op::Kind::Multiply: a = a * b; break;
        case Op::Kind::Divide: a = b == 0.0 ? split : a / b; break;
        case Op::Kind::Min: a = b < a ? b : a; break;
        default: a = b > a ? b : a; break;
        }
    }
    return stack[0];
}

double value(const Value& x, std::span<const Op> ops, std::span<const double> inputs) {
    switch (x.kind) {
    case Value::Kind::Number: return x.number;
    case Value::Kind::Input: return inputs[x.at.start];
    default: return sum(ops.subspan(x.at.start, x.at.len), inputs, 0.0);
    }
}

double motion(const core::Motion& m, std::span<const Op> ops, std::span<const double> inputs, double p) {
    const auto at = [&](int i) { return value(m.points[i], ops, inputs); };
    if (m.count == 1) return at(0);
    if (m.count == 2) {
        const double a = at(0);
        return a + (at(1) - a) * p;
    }
    const double b = at(1);
    if (p < 0.5) {
        const double a = at(0);
        return a + (b - a) * (2.0 * p);
    }
    return b + (at(2) - b) * (2.0 * p - 1.0);
}

}  // namespace lang
