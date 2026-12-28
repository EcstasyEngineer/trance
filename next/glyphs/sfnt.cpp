#include <algorithm>
#include <cmath>

#include "glyphs/face.h"

namespace glyphs {

namespace {

constexpr std::size_t MOST_POINTS = 65'536;
// More pairs than any font has, so that tables laid over each other cannot fill the memory.
constexpr std::size_t MOST_PAIRS = 131'072;

constexpr std::uint32_t tag(const char (&name)[5]) {
    return static_cast<std::uint32_t>(name[0]) << 24 | static_cast<std::uint32_t>(name[1]) << 16 | static_cast<std::uint32_t>(name[2]) << 8 | static_cast<std::uint32_t>(name[3]);
}

struct Table {
    std::size_t at = 0, size = 0;
};

Table find(Bytes d, std::size_t dir, std::uint32_t name) {
    const std::size_t n = u16(d, dir + 4);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t record = dir + 12 + i * 16;
        if (u32(d, record) == name) return {u32(d, record + 8), u32(d, record + 12)};
    }
    return {};
}

Table need(Bytes d, std::size_t dir, std::uint32_t name) {
    const Table t = find(d, dir, name);
    if (!t.at) throw BadFont{};
    return t;
}

// As FreeType chooses: what is meant for setting type if the font asks for it, then `hhea`, then what else OS/2 has.
std::int32_t line_height(Bytes d, std::size_t hhea, std::size_t os2) {
    if (os2 && u16(d, os2 + 62) & 128) return i16(d, os2 + 68) - i16(d, os2 + 70) + i16(d, os2 + 72);
    const std::int32_t up = i16(d, hhea + 4), down = i16(d, hhea + 6);
    if (up || down || !os2) return up - down + i16(d, hhea + 8);
    const std::int32_t type_up = i16(d, os2 + 68), type_down = i16(d, os2 + 70);
    if (type_up || type_down) return type_up - type_down + i16(d, os2 + 72);
    return static_cast<std::int32_t>(u16(d, os2 + 74) + u16(d, os2 + 76));
}

}  // namespace

struct Face::Building {
    std::vector<Point> points;
    // Where each contour ends.
    std::vector<std::size_t> ends;
    // How many letters one may still be made of.
    std::uint32_t fuel = 256;
};

Face::Face(std::vector<std::uint8_t> data) : data_(std::move(data)) {
    const Bytes d = data_;
    if (d.size() < 12) throw BadFont{};
    const std::size_t dir = u32(d, 0) == tag("ttcf") ? u32(d, 12) : 0;
    const std::uint32_t kind = u32(d, dir);
    if (kind != 0x00010000 && kind != tag("true") && kind != tag("OTTO")) throw BadFont{};
    const std::size_t head = need(d, dir, tag("head")).at, hhea = need(d, dir, tag("hhea")).at;
    upem_ = u16(d, head + 18);
    glyphs_ = u16(d, need(d, dir, tag("maxp")).at + 4);
    metrics_ = u16(d, hhea + 34);
    if (!upem_ || !metrics_) throw BadFont{};
    if (const Table cff = find(d, dir, tag("CFF ")); cff.at) {
        cff_ = std::make_unique<Cff>(open_cff(d, cff.at));
    } else {
        const Table glyf = need(d, dir, tag("glyf"));
        glyf_ = glyf.at;
        glyf_size_ = glyf.size;
        loca_ = need(d, dir, tag("loca")).at;
        long_ = u16(d, head + 50) != 0;
    }

    // The best table of characters: all of Unicode, then its first 65536, then a symbol font's own.
    const std::size_t cmap = need(d, dir, tag("cmap")).at;
    int best = 0;
    for (std::size_t i = 0, n = u16(d, cmap + 2); i < n; ++i) {
        const std::size_t record = cmap + 4 + i * 8;
        const std::uint32_t platform = u16(d, record), encoding = u16(d, record + 2);
        const std::size_t at = cmap + u32(d, record + 4);
        const std::uint32_t format = at + 2 <= d.size() ? u16(d, at) : 0;
        if (format != 4 && format != 6 && format != 12) continue;
        const int score = (platform == 3 && encoding == 10) || (platform == 0 && encoding == 4)  ? 3
                          : (platform == 3 && encoding == 1) || (platform == 0 && encoding != 5) ? 2
                          : platform == 3 && encoding == 0                                       ? 1
                                                                                                 : 0;
        if (score <= best) continue;
        best = score;
        map_ = at;
        symbol_ = score == 1;
    }
    if (!best) throw BadFont{};
    try {
        kern_ = read_kern(d, find(d, dir, tag("kern")).at);
    } catch (const BadFont&) {
    }
    line_ = line_height(d, hhea, find(d, dir, tag("OS/2")).at);
    hmtx_ = need(d, dir, tag("hmtx")).at;
}

std::uint32_t Face::glyph_of(std::uint32_t code) const noexcept {
    try {
        const std::uint32_t glyph = lookup(code);
        return glyph < glyphs_ ? glyph : 0;
    } catch (const BadFont&) {
        return 0;
    }
}

std::uint32_t Face::lookup(std::uint32_t code) const {
    const Bytes d = data_;
    if (symbol_ && code < 0x100) code += 0xF000;
    const std::uint32_t format = u16(d, map_);
    if (format != 12 && code > 0xFFFF) return 0;
    if (format == 4) {
        const std::size_t twice = u16(d, map_ + 6), ends = map_ + 14;
        std::size_t i = 0;
        while (i < twice && u16(d, ends + i) < code) i += 2;
        if (i >= twice) return 0;
        const std::uint32_t start = u16(d, ends + twice + 2 + i);
        if (start > code) return 0;
        const std::uint32_t delta = u16(d, ends + twice * 2 + 2 + i);
        const std::size_t range_at = ends + twice * 3 + 2 + i;
        const std::uint32_t range = u16(d, range_at);
        if (!range) return (code + delta) & 0xFFFF;
        const std::uint32_t glyph = u16(d, range_at + range + std::size_t{code - start} * 2);
        return glyph ? (glyph + delta) & 0xFFFF : 0;
    }
    if (format == 6) {
        const std::uint32_t first = u16(d, map_ + 6);
        return code < first || code - first >= u16(d, map_ + 8) ? 0 : u16(d, map_ + 10 + std::size_t{code - first} * 2);
    }
    for (std::size_t i = 0, n = u32(d, map_ + 12); i < n; ++i) {
        const std::size_t group = map_ + 16 + i * 12;
        const std::uint32_t first = u32(d, group);
        if (first > code) return 0;
        if (code <= u32(d, group + 4)) return u32(d, group + 8) + (code - first);
    }
    return 0;
}

// Horizontal pairs of the common kind, sorted. A pair in two tables adds up.
std::vector<KernPair> read_kern(Bytes d, std::size_t table) {
    std::vector<KernPair> out;
    if (!table || u16(d, table)) return out;
    std::size_t at = table + 4;
    for (std::uint32_t t = 0, tables = u16(d, table + 2); t < tables; ++t) {
        if ((u16(d, at + 4) & ~8u) == 1) {
            for (std::size_t i = 0, n = u16(d, at + 6); i < n; ++i) {
                if (out.size() >= MOST_PAIRS) throw BadFont{};
                out.push_back({u32(d, at + 14 + i * 6), i16(d, at + 18 + i * 6)});
            }
        }
        at += u16(d, at + 2);
    }
    if (out.empty()) return out;
    std::stable_sort(out.begin(), out.end(), [](const KernPair& a, const KernPair& b) { return a.key < b.key; });
    std::size_t last = 0;
    for (std::size_t i = 1; i < out.size(); ++i) {
        // Far more than any real pair, and never too much to add to.
        if (out[i].key == out[last].key) out[last].value = std::clamp(out[last].value + out[i].value, -MOST_KERN, MOST_KERN);
        else out[++last] = out[i];
    }
    out.resize(last + 1);
    return out;
}

std::int32_t Face::kerning(std::uint32_t left, std::uint32_t right) const noexcept {
    const std::uint32_t key = left << 16 | right;
    const auto at = std::lower_bound(kern_.begin(), kern_.end(), key, [](const KernPair& p, std::uint32_t k) { return p.key < k; });
    return at != kern_.end() && at->key == key ? at->value : 0;
}

std::uint32_t Face::advance(std::uint32_t glyph) const { return u16(data_, hmtx_ + std::size_t{std::min(glyph, metrics_ - 1)} * 4); }

void Face::outline(std::uint32_t glyph, std::vector<Seg>& out) const {
    out.clear();
    if (cff_) return cff_outline(*cff_, data_, glyph, out);
    Building b;
    const std::int32_t left = append(glyph, b);
    // The left bearing, not the outline's own x, places a letter.
    const std::size_t bearing = glyph < metrics_ ? std::size_t{glyph} * 4 + 2 : (std::size_t{metrics_} + glyph) * 2;
    const float shift = static_cast<float>(i16(data_, hmtx_ + bearing) - left);
    for (Point& p : b.points) p.x += shift;

    std::size_t start = 0;
    for (const std::size_t end : b.ends) {
        const std::span<const Point> points(b.points.data() + start, end - start);
        start = end;
        const std::size_t n = points.size();
        if (!n) continue;
        const auto at = [&](std::size_t i) { return P{points[i].x, points[i].y}; };
        const auto middle = [](P a, P c) { return P{(a.x + c.x) * 0.5f, (a.y + c.y) * 0.5f}; };
        if (n == 1) {
            // Nothing to fill, but it counts towards the box.
            out.push_back({Seg::Move, at(0), {}, {}});
            continue;
        }
        // Between two points off the curve lies one on it, and that can even be the first.
        const P from = points[0].on ? at(0) : points[n - 1].on ? at(n - 1) : middle(at(n - 1), at(0));
        out.push_back({Seg::Move, from, {}, {}});
        bool bends = false;
        P by;
        const auto go = [&](P to) { out.push_back(bends ? Seg{Seg::Quad, by, to, {}} : Seg{Seg::Line, to, {}, {}}); };
        for (std::size_t i = points[0].on ? 1 : 0; i < n; ++i) {
            const P p = at(i);
            if (points[i].on) {
                go(p);
                bends = false;
            } else {
                if (bends) go(middle(by, p));
                bends = true;
                by = p;
            }
        }
        go(from);
    }
}

// Adds a letter's points and gives the left edge that it says it has.
std::int32_t Face::append(std::uint32_t glyph, Building& b) const {
    const Bytes d = data_;
    if (glyph >= glyphs_) throw BadFont{};
    const std::size_t g = glyph;
    const std::size_t from = long_ ? u32(d, loca_ + g * 4) : std::size_t{u16(d, loca_ + g * 2)} * 2;
    const std::size_t to = long_ ? u32(d, loca_ + g * 4 + 4) : std::size_t{u16(d, loca_ + g * 2 + 2)} * 2;
    if (from >= to || from >= glyf_size_) return 0;
    const std::size_t at = glyf_ + from;
    const std::int32_t contours = i16(d, at), left = i16(d, at + 2);
    if (contours >= 0) simple(at + 10, static_cast<std::size_t>(contours), b);
    else compound(at + 10, b);
    return left;
}

void Face::simple(std::size_t at, std::size_t contours, Building& b) const {
    const Bytes d = data_;
    if (!contours) return;
    const std::size_t base = b.points.size();
    std::size_t count = 0;
    for (std::size_t i = 0; i < contours; ++i) {
        const std::size_t end = std::size_t{u16(d, at + i * 2)} + 1;
        if (end < count) throw BadFont{};
        count = end;
        b.ends.push_back(base + end);
    }
    if (base + count > MOST_POINTS) throw BadFont{};
    const std::size_t flags = at + contours * 2 + 2 + u16(d, at + contours * 2);

    // The numbers follow the flags, so those are read once to find where they end, and once to use them.
    std::size_t p = flags, wide = 0;
    const auto repeats = [&](std::uint32_t flag) -> std::size_t {
        const std::size_t run = flag & 8 ? std::size_t{u8(d, p + 1)} + 1 : 1;
        p += flag & 8 ? 2 : 1;
        return run;
    };
    std::size_t n = 0;
    while (n < count) {
        const std::uint32_t flag = u8(d, p);
        const std::size_t run = repeats(flag);
        wide += run * (flag & 2 ? 1 : flag & 16 ? 0 : 2);
        n += run;
    }
    if (n > count) throw BadFont{};
    std::size_t xs = p, ys = p + wide;
    p = flags;
    const auto step = [&](std::size_t& from, bool small, bool same) -> std::int64_t {
        if (small) {
            const std::int32_t v = static_cast<std::int32_t>(u8(d, from++));
            return same ? v : -v;
        }
        if (same) return 0;
        from += 2;
        return i16(d, from - 2);
    };
    std::int64_t x = 0, y = 0;
    while (b.points.size() < base + count) {
        const std::uint32_t flag = u8(d, p);
        for (std::size_t run = repeats(flag); run; --run) {
            x += step(xs, (flag & 2) != 0, (flag & 16) != 0);
            y += step(ys, (flag & 4) != 0, (flag & 32) != 0);
            b.points.push_back({static_cast<float>(x), static_cast<float>(y), (flag & 1) != 0});
        }
    }
}

// A letter made of others.
void Face::compound(std::size_t at, Building& b) const {
    const Bytes d = data_;
    const std::size_t base = b.points.size();
    const auto part = [&](std::size_t from) { return static_cast<float>(i16(d, from)) / 16384.0f; };
    for (bool more = true; more;) {
        if (!b.fuel--) throw BadFont{};
        const std::uint32_t flags = u16(d, at), child = u16(d, at + 2);
        const bool wide = flags & 1;
        const std::size_t args = at + 4;
        at = args + (wide ? 4 : 2);
        float xx = 1, xy = 0, yx = 0, yy = 1;
        if (flags & 0x8) {
            xx = yy = part(at);
            at += 2;
        } else if (flags & 0x40) {
            xx = part(at);
            yy = part(at + 2);
            at += 4;
        } else if (flags & 0x80) {
            xx = part(at);
            yx = part(at + 2);
            xy = part(at + 4);
            yy = part(at + 6);
            at += 8;
        }
        const std::size_t first = b.points.size();
        append(child, b);
        for (std::size_t i = first; i < b.points.size(); ++i) {
            const Point p = b.points[i];
            b.points[i] = {p.x * xx + p.y * xy, p.x * yx + p.y * yy, p.on};
        }
        float dx, dy;
        if (flags & 2) {
            dx = static_cast<float>(wide ? i16(d, args) : static_cast<std::int8_t>(u8(d, args)));
            dy = static_cast<float>(wide ? i16(d, args + 2) : static_cast<std::int8_t>(u8(d, args + 1)));
            if (flags & 0x800) {
                dx *= std::hypot(xx, xy);
                dy *= std::hypot(yy, yx);
            }
        } else {
            const std::size_t parent = base + (wide ? u16(d, args) : u8(d, args)), own = first + (wide ? u16(d, args + 2) : u8(d, args + 1));
            if (parent >= first || own >= b.points.size()) throw BadFont{};
            dx = b.points[parent].x - b.points[own].x;
            dy = b.points[parent].y - b.points[own].y;
        }
        for (std::size_t i = first; i < b.points.size(); ++i) {
            b.points[i].x += dx;
            b.points[i].y += dy;
        }
        more = flags & 0x20;
    }
}

}  // namespace glyphs
