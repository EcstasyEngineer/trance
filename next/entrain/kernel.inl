// Included by kernel_sse2.cpp and kernel_avx.cpp, which define `V`, four doubles. Nothing from the standard library may be used here: the
// linker keeps one copy of an inline function, and one made with AVX would end the program on a processor without it.

namespace entrain {

namespace {

inline V ramp(Ramp r) {
    const double all[4] = {r.first, r.first + r.step, r.first + 2.0 * r.step, r.first + 3.0 * r.step};
    return load(all);
}

struct Turning {
    V c, s, turn_c, turn_s, bend_c, bend_s;

    explicit Turning(const Spin& o) : c(load(o.c)), s(load(o.s)), turn_c(load(o.turn_c)), turn_s(load(o.turn_s)), bend_c(splat(o.bend_c)), bend_s(splat(o.bend_s)) {}
    template <bool bends>
    void step() {
        const V now = c * turn_c - s * turn_s;
        s = s * turn_c + c * turn_s;
        c = now;
        if constexpr (bends) {
            const V t = turn_c * bend_c - turn_s * bend_s;
            turn_s = turn_s * bend_c + turn_c * bend_s;
            turn_c = t;
        }
    }
};

template <bool pulses, bool bends>
void add_as(const Tone& t, double* left, double* right, std::size_t n) {
    Turning a(t.left), b(t.right), p(t.pulse);
    V gain = ramp(t.gain);
    const V gain_step = splat(4.0 * t.gain.step);
    V half = ramp(t.half);
    const V half_step = splat(4.0 * t.half.step);
    const V one = splat(1.0);
    for (std::size_t i = 0; i < n; i += 4) {
        if constexpr (pulses) {
            // The gates are 0.5 * (1 -+ cos), mixed against the bare tone by depth.
            const V swing = half * p.c;
            const V open = one - half;
            store(left + i, load(left + i) + gain * a.s * (open - swing));
            store(right + i, load(right + i) + gain * b.s * (open + swing));
            p.template step<bends>();
            half = half + half_step;
        } else {
            store(left + i, load(left + i) + gain * a.s);
            store(right + i, load(right + i) + gain * b.s);
        }
        a.template step<bends>();
        b.template step<bends>();
        gain = gain + gain_step;
    }
}

// One whose pitch stands still has a bend of nothing, which changes nothing.
void add(const Tone& t, double* left, double* right, std::size_t n) {
    const bool bends = t.left.bends || t.right.bends || (t.pulses && t.pulse.bends);
    if (t.pulses) return bends ? add_as<true, true>(t, left, right, n) : add_as<true, false>(t, left, right, n);
    return bends ? add_as<false, true>(t, left, right, n) : add_as<false, false>(t, left, right, n);
}

void scale(Ramp r, double* left, double* right, std::size_t n) {
    V gain = ramp(r);
    const V step = splat(4.0 * r.step);
    for (std::size_t i = 0; i < n; i += 4) {
        store(left + i, load(left + i) * gain);
        store(right + i, load(right + i) * gain);
        gain = gain + step;
    }
}

void measure(const double* left, const double* right, std::size_t n, double* square, double* peak) {
    V sum = load(square);
    V top = load(peak);
    for (std::size_t i = 0; i < n; i += 4) {
        const V l = load(left + i);
        const V r = load(right + i);
        sum = sum + l * l + r * r;
        top = larger(top, larger(size_of(l), size_of(r)));
    }
    store(square, sum);
    store(peak, top);
}

std::size_t finish(const double* left, const double* right, float level, float* out, std::size_t n) {
    const V low = splat(-1.0);
    const V high = splat(1.0);
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) give(out + 2 * i, smaller(larger(load(left + i), low), high), smaller(larger(load(right + i), low), high), level);
    return i;
}

}  // namespace

}  // namespace entrain
