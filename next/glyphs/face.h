// What a TrueType or OpenType file says about its letters, and their pictures. For `fonts.cpp` and the tests.
//
// A font is data here, never a program: hinting is not run, or even looked for. The one small machine is the reader of CFF outlines, which
// stops at fixed counts of steps, nested calls, operands and pieces. Every offset is somebody else's word, so every read is checked, and a
// broken letter throws `BadFont` instead of reading elsewhere.
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace glyphs {

using Bytes = std::span<const std::uint8_t>;

struct BadFont {};

struct P {
    float x = 0, y = 0;
};

// A piece of an outline; the last of its points is where it ends.
struct Seg {
    enum Kind : std::uint8_t { Move, Line, Quad, Cubic } kind;
    P a, b, c;
};

// A letter's place on the grid of pixels, y down from the baseline.
struct Box {
    std::int32_t left = 0, top = 0;
    std::uint32_t width = 0, height = 0;
};

// Reads of numbers, the high byte first.
inline std::uint32_t u8(Bytes d, std::size_t at) { return at < d.size() ? d[at] : throw BadFont{}; }
inline std::uint32_t u16(Bytes d, std::size_t at) { return d.size() >= 2 && at <= d.size() - 2 ? static_cast<std::uint32_t>(d[at] << 8 | d[at + 1]) : throw BadFont{}; }
inline std::int32_t i16(Bytes d, std::size_t at) { return static_cast<std::int16_t>(u16(d, at)); }
inline std::uint32_t u32(Bytes d, std::size_t at) { return u16(d, at) << 16 | u16(d, at + 2); }

// A table of byte strings in a CFF font, found by a list of offsets.
struct Index {
    std::size_t count = 0, size = 1, offsets = 0, data = 0, end = 0;
};

struct Cff {
    Index strings, globals;
    // One set of subroutines for each of the font's dicts; ordinary fonts have one.
    std::vector<Index> locals;
    // Which dict a letter uses, or 0 when there is only one.
    std::size_t select = 0;
};

Cff open_cff(Bytes d, std::size_t at);
void cff_outline(const Cff& c, Bytes d, std::uint32_t glyph, std::vector<Seg>& out);

struct KernPair {
    // The left letter in the high half, the right one in the low half.
    std::uint32_t key;
    std::int32_t value;
};
inline constexpr std::int32_t MOST_KERN = 1'000'000;
std::vector<KernPair> read_kern(Bytes d, std::size_t at);

// The first face of a .ttf, .otf or .ttc. Does not change, so any thread may use it. Numbers are in the font's own units.
class Face {
public:
    // Throws `BadFont`.
    explicit Face(std::vector<std::uint8_t> data);

    std::uint32_t upem() const { return upem_; }
    // Between two baselines.
    std::int32_t line() const { return line_; }
    // The letter for a character, or 0, which is every font's box for what it lacks.
    std::uint32_t glyph_of(std::uint32_t code) const noexcept;
    std::int32_t kerning(std::uint32_t left, std::uint32_t right) const noexcept;
    // These two throw `BadFont`.
    std::uint32_t advance(std::uint32_t glyph) const;
    // Replaces `out`, y up.
    void outline(std::uint32_t glyph, std::vector<Seg>& out) const;

private:
    struct Point {
        float x, y;
        bool on;
    };
    struct Building;
    std::uint32_t lookup(std::uint32_t code) const;
    std::int32_t append(std::uint32_t glyph, Building& b) const;
    void simple(std::size_t at, std::size_t contours, Building& b) const;
    void compound(std::size_t at, Building& b) const;

    std::vector<std::uint8_t> data_;
    std::uint32_t upem_ = 0, glyphs_ = 0, metrics_ = 0;
    std::int32_t line_ = 0;
    std::size_t hmtx_ = 0, map_ = 0, loca_ = 0, glyf_ = 0, glyf_size_ = 0;
    bool symbol_ = false, long_ = false;
    std::unique_ptr<Cff> cff_;
    std::vector<KernPair> kern_;
};

// Moves an outline to pixels, on a grid of 64 to each as FreeType does it, and gives the pixels it needs. Points between which a curve is
// drawn count too, as they do there. Empty for one that has no size, or is no numbers.
Box fit(std::vector<Seg>& segs, double scale);
// The letter's alpha, with `padding` empty pixels all around: each edge adds what it covers to the pixels it crosses, and a sum along the
// row makes that into alpha. `cover` is kept between calls, and all zeroes then.
std::vector<std::uint8_t> paint(std::span<const Seg> segs, const Box& box, std::uint32_t padding, std::vector<float>& cover);

}  // namespace glyphs
