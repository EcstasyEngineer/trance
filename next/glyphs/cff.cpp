// PostScript outlines: just enough of CFF and Type 2 charstrings to draw a letter. Hints are skipped. A charstring is a small program, so its
// steps, calls, operands and pieces are all counted.
#include <array>
#include <cmath>

#include "glyphs/face.h"

namespace glyphs {

namespace {

constexpr int MOST_CALLS = 10;
constexpr std::size_t MOST_STACK = 513;
// Real letters take a few hundred, the most ornate a few thousand.
constexpr std::uint32_t MOST_STEPS = 100'000;
constexpr std::size_t MOST_SEGS = 20'000, MOST_DICT = 65'536;

struct Range {
    std::size_t from, to;
};

std::size_t offset(const Index& x, Bytes d, std::size_t i) {
    std::size_t v = 0;
    for (std::size_t k = 0; k < x.size; ++k) v = v << 8 | u8(d, x.offsets + i * x.size + k);
    return v;
}

Index open_index(Bytes d, std::size_t at) {
    Index x;
    x.count = u16(d, at);
    x.end = at + 2;
    if (!x.count) return x;
    x.size = u8(d, at + 2);
    if (!x.size || x.size > 4) throw BadFont{};
    x.offsets = at + 3;
    x.data = at + 2 + (x.count + 1) * x.size;
    x.end = x.data + offset(x, d, x.count);
    return x;
}

Range item(const Index& x, Bytes d, std::size_t i) {
    if (i >= x.count) throw BadFont{};
    const Range r{x.data + offset(x, d, i), x.data + offset(x, d, i + 1)};
    if (r.to < r.from || r.to > d.size()) throw BadFont{};
    return r;
}

std::int32_t small_number(std::uint32_t b, std::uint32_t low) {
    const auto n = static_cast<std::int32_t>(b), l = static_cast<std::int32_t>(low);
    return b <= 250 ? (n - 247) * 256 + l + 108 : -(n - 251) * 256 - l - 108;
}

struct Pair {
    std::size_t first = 0, last = 0;
};

// The last two operands of `op` in a dict, or zeroes. All that is read here are offsets and sizes.
Pair dict(Bytes d, Range r, std::uint32_t op) {
    if (r.to - r.from > MOST_DICT) throw BadFont{};
    std::size_t at = r.from;
    std::int32_t before = 0, last = 0;
    while (at < r.to) {
        const std::uint32_t b = u8(d, at++);
        if (b <= 21) {
            const std::uint32_t code = b == 12 ? 0x0C00 | u8(d, at++) : b;
            if (code == op) {
                if (before < 0 || last < 0) throw BadFont{};
                return {static_cast<std::size_t>(before), static_cast<std::size_t>(last)};
            }
            before = last = 0;
            continue;
        }
        before = last;
        if (b == 28) {
            last = i16(d, at);
            at += 2;
        } else if (b == 29) {
            last = static_cast<std::int32_t>(u32(d, at));
            at += 4;
        } else if (b == 30) {
            last = 0;
            while ((u8(d, at) & 15) != 15) ++at;
            ++at;
        } else if (b >= 32 && b <= 246) {
            last = static_cast<std::int32_t>(b) - 139;
        } else if (b >= 247 && b <= 254) {
            last = small_number(b, u8(d, at++));
        } else {
            throw BadFont{};
        }
    }
    return {};
}

// The subroutines that a dict's own data names. Their place counts from there.
Index subroutines(Bytes d, std::size_t cff, Range r) {
    const Pair own = dict(d, r, 18);
    if (!own.first) return {};
    const std::size_t from = cff + own.last, subrs = dict(d, {from, from + own.first}, 19).last;
    return subrs ? open_index(d, from + subrs) : Index{};
}

std::size_t font_of(const Cff& c, Bytes d, std::uint32_t glyph) {
    if (!c.select) return 0;
    if (!u8(d, c.select)) return u8(d, c.select + 1 + glyph);
    for (std::size_t i = 0, n = u16(d, c.select + 1); i < n; ++i) {
        const std::size_t range = c.select + 3 + i * 3;
        if (glyph < u16(d, range + 3)) return u8(d, range + 2);
    }
    throw BadFont{};
}

class Machine {
public:
    Machine(const Cff& c, Bytes d, const Index& locals, std::vector<Seg>& out) : c_(c), d_(d), locals_(locals), out_(out) {}

    // Runs one charstring; true when it ended the letter. A width at its start is passed over: `hmtx` has it.
    bool run(Range r, int depth) {
        if (depth > MOST_CALLS) throw BadFont{};
        std::size_t at = r.from;
        while (at < r.to) {
            const std::uint32_t b = u8(d_, at++);
            if (++steps_ > MOST_STEPS || n_ >= MOST_STACK || out_.size() > MOST_SEGS) throw BadFont{};
            if (b >= 32 || b == 28) {
                float v;
                if (b == 28) {
                    v = static_cast<float>(i16(d_, at));
                    at += 2;
                } else if (b <= 246) {
                    v = static_cast<float>(static_cast<std::int32_t>(b) - 139);
                } else if (b == 255) {
                    v = static_cast<float>(static_cast<std::int32_t>(u32(d_, at))) / 65536.0f;
                    at += 4;
                } else {
                    v = static_cast<float>(small_number(b, u8(d_, at++)));
                }
                stack_[n_++] = v;
                continue;
            }
            const float* const s = stack_.data();
            std::size_t i = 0;
            switch (b) {
                case 1: case 3: case 18: case 23: hints_ += n_ / 2; break;
                case 19: case 20:
                    hints_ += n_ / 2;
                    at += (hints_ + 7) / 8;
                    break;
                case 4: need(1); move(0, s[n_ - 1]); break;
                case 22: need(1); move(s[n_ - 1], 0); break;
                case 21: need(2); move(s[n_ - 2], s[n_ - 1]); break;
                case 5:
                    for (; i + 2 <= n_; i += 2) line(s[i], s[i + 1]);
                    break;
                case 6: case 7:
                    for (; i < n_; ++i) (i % 2 == 0) == (b == 6) ? line(s[i], 0) : line(0, s[i]);
                    break;
                case 8: case 24:
                    for (; i + 6 <= n_; i += 6) curve(i);
                    if (b == 24) {
                        need(i + 2);
                        line(s[i], s[i + 1]);
                    }
                    break;
                case 25:
                    for (; i + 8 <= n_; i += 2) line(s[i], s[i + 1]);
                    curve(i);
                    break;
                case 26: straight(false); break;
                case 27: straight(true); break;
                case 30: alternate(false); break;
                case 31: alternate(true); break;
                case 10: case 29: {
                    const Index& subrs = b == 10 ? locals_ : c_.globals;
                    need(1);
                    const std::int64_t which = static_cast<std::int64_t>(stack_[--n_]) + (subrs.count < 1240 ? 107 : subrs.count < 33900 ? 1131 : 32768);
                    if (which < 0) throw BadFont{};
                    if (run(item(subrs, d_, static_cast<std::size_t>(which)), depth + 1)) return true;
                    continue;
                }
                case 11: return false;
                case 12: flex(u8(d_, at++)); break;
                case 14:
                    // Four operands ask for an accent made of two other letters, which no OpenType font should use.
                    if (n_ >= 4) throw BadFont{};
                    return true;
                default: throw BadFont{};
            }
            n_ = 0;
        }
        return false;
    }

private:
    void need(std::size_t n) const {
        if (n_ < n) throw BadFont{};
    }
    void move(float dx, float dy) {
        at_ = {at_.x + dx, at_.y + dy};
        out_.push_back({Seg::Move, at_, {}, {}});
    }
    void line(float dx, float dy) {
        at_ = {at_.x + dx, at_.y + dy};
        out_.push_back({Seg::Line, at_, {}, {}});
    }
    void curve(P a, P b, P c) {
        const P one{at_.x + a.x, at_.y + a.y}, two{one.x + b.x, one.y + b.y};
        at_ = {two.x + c.x, two.y + c.y};
        out_.push_back({Seg::Cubic, one, two, at_});
    }
    // Six operands from `i`.
    void curve(std::size_t i) {
        need(i + 6);
        const float* const s = &stack_[i];
        curve({s[0], s[1]}, {s[2], s[3]}, {s[4], s[5]});
    }
    // Each curve starts along one axis and ends along the other.
    void alternate(bool across) {
        for (std::size_t i = 0; i + 4 <= n_; i += 4, across = !across) {
            const float* const s = &stack_[i];
            const float odd = n_ - i == 5 ? s[4] : 0;
            if (across) curve({s[0], 0}, {s[1], s[2]}, {odd, s[3]});
            else curve({0, s[0]}, {s[1], s[2]}, {s[3], odd});
        }
    }
    // Curves that start and end along the same axis.
    void straight(bool across) {
        std::size_t i = n_ % 4 % 2;
        float odd = i ? stack_[0] : 0;
        for (; i + 4 <= n_; i += 4, odd = 0) {
            const float* const s = &stack_[i];
            if (across) curve({s[0], odd}, {s[1], s[2]}, {s[3], 0});
            else curve({odd, s[0]}, {s[1], s[2]}, {0, s[3]});
        }
    }
    // Two curves with some operands left out.
    void flex(std::uint32_t op) {
        const std::size_t wanted = op == 34 ? 7 : op == 35 ? 12 : op == 36 ? 9 : op == 37 ? 11 : throw BadFont{};
        need(wanted);
        const float* const s = stack_.data();
        if (op == 35) {
            curve(0);
            curve(6);
        } else if (op == 34) {
            curve({s[0], 0}, {s[1], s[2]}, {s[3], 0});
            curve({s[4], 0}, {s[5], -s[2]}, {s[6], 0});
        } else if (op == 36) {
            curve({s[0], s[1]}, {s[2], s[3]}, {s[4], 0});
            curve({s[5], 0}, {s[6], s[7]}, {s[8], -(s[1] + s[3] + s[7])});
        } else {
            const float dx = s[0] + s[2] + s[4] + s[6] + s[8], dy = s[1] + s[3] + s[5] + s[7] + s[9];
            curve({s[0], s[1]}, {s[2], s[3]}, {s[4], s[5]});
            curve({s[6], s[7]}, {s[8], s[9]}, std::fabs(dx) > std::fabs(dy) ? P{s[10], -dy} : P{-dx, s[10]});
        }
    }

    const Cff& c_;
    Bytes d_;
    const Index& locals_;
    std::vector<Seg>& out_;
    std::array<float, MOST_STACK + 1> stack_;
    std::size_t n_ = 0, hints_ = 0;
    std::uint32_t steps_ = 0;
    P at_;
};

}  // namespace

Cff open_cff(Bytes d, std::size_t cff) {
    const Index names = open_index(d, cff + u8(d, cff + 2)), tops = open_index(d, names.end);
    Cff c;
    c.globals = open_index(d, open_index(d, tops.end).end);
    const Range top = item(tops, d, 0);
    const std::size_t strings = dict(d, top, 17).last;
    if (!strings) throw BadFont{};
    c.strings = open_index(d, cff + strings);
    const std::size_t fonts_at = dict(d, top, 0x0C24).last;
    if (!fonts_at) {
        c.locals.push_back(subroutines(d, cff, top));
        return c;
    }
    const Index fonts = open_index(d, cff + fonts_at);
    // A letter names its dict with one byte.
    if (fonts.count > 256) throw BadFont{};
    for (std::size_t i = 0; i < fonts.count; ++i) c.locals.push_back(subroutines(d, cff, item(fonts, d, i)));
    const std::size_t select = dict(d, top, 0x0C25).last;
    if (!select) throw BadFont{};
    c.select = cff + select;
    return c;
}

void cff_outline(const Cff& c, Bytes d, std::uint32_t glyph, std::vector<Seg>& out) {
    const std::size_t font = font_of(c, d, glyph);
    if (font >= c.locals.size()) throw BadFont{};
    Machine(c, d, c.locals[font], out).run(item(c.strings, d, glyph), 0);
}

}  // namespace glyphs
