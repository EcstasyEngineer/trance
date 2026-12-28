// What a running pattern asks for, where that comes from, and what goes to the screen.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace core {

// A decoded picture by handle; id 0 is the empty picture. The pixels are in the bank and the texture in the renderer.
struct Picture {
    std::uint64_t id = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool operator==(const Picture&) const = default;
};

// The theme a picture is from.
enum class Slot : std::uint8_t { None, Primary, Secondary };

// The film to show in place of a picture.
enum class Anim : std::uint8_t { None, Primary, Alternate };

// A frame's drawing as plain data: written down once, and drawn as it is in every output.
namespace draw {
struct Picture {
    core::Picture picture;
    float alpha, origin, zoom;
    Slot slot;
};
struct Spiral {
    float phase;
    std::uint32_t width, kind;
};
struct Title {
    float origin, zoom, shadow_origin, shadow_zoom;
};
struct Subtext {
    float alpha, origin;
};
struct SmallSubtext {
    float alpha, origin, x, y;
};
}  // namespace draw
using Command = std::variant<draw::Picture, draw::Spiral, draw::Title, draw::Subtext, draw::SmallSubtext>;

// A frame, ready to draw in as many outputs as there are. A stamp goes up when its text or font changes, which is when that has to
// be laid out again. `commands` and the texts belong to the engine and stay until its next frame.
struct Frame {
    std::vector<Command> commands;
    // The path of the font for titles, and of the one for everything else. Empty draws nothing.
    std::string font, small_font;
    std::string title, caption;
    std::vector<std::string> rows;
    std::uint64_t title_stamp = 0, caption_stamp = 0, rows_stamp = 0;
};

// What a pattern asks of whoever plays it: the engine, or a test. `second` is theme 2.
//
// Themes change on the show's clock, not the pattern's, and whatever is on screen then stays until its own next cut.
class Host {
public:
    virtual ~Host() = default;

    virtual Picture get_image(bool second) = 0;
    virtual void change_film(bool second) = 0;
    virtual void change_title(bool second) = 0;
    virtual void change_rows(bool second) = 0;
    virtual void change_caption(bool second) = 0;
    // Uniform in 0..n; n must not be 0. The only randomness a pattern may use.
    virtual std::uint32_t random(std::uint32_t n) = 0;

    virtual void turn_spiral(float amount) = 0;
    // With `anim`, that side's film, or `picture` where there is none.
    virtual void draw_picture(Anim anim, Picture picture, float alpha, float origin, float zoom, Slot slot) = 0;
    virtual void draw_title(const draw::Title& at) = 0;
    virtual void draw_rows(const draw::Subtext& at) = 0;
    virtual void draw_caption(float alpha, float origin) = 0;
    virtual void draw_spiral() = 0;
};

// What a phrase is for: the large words, a small one anywhere, or the rows behind the pictures.
enum class Use : std::uint8_t { Title, Caption, Rows };

// What came of asking for the next themes. `Loading`: they are not ready yet. `Alone`: there is no other to change to.
enum class Turned : std::uint8_t { Changed, Loading, Alone };

// Where pictures, films, words and fonts come from: the bank, or a test. No call may wait, and none allocates once things have
// settled. Strings are added to `out`; nothing is added when there is nothing.
class Bank {
public:
    virtual ~Bank() = default;

    // The next picture; the empty one if there is nothing yet, and then what is on screen should stay.
    virtual Picture image(bool second) = 0;
    // The next film, from the next cut on. Until then the one that is on goes on, even if its theme has gone.
    virtual void change_film(bool second) = 0;
    // What to draw now for a `picture` that `image` gave: with `moves`, the frame of that side's film, if there is one. If the
    // picture was itself a frame of a film, because its theme has nothing else, the frame that film is at. Or else itself.
    virtual Picture frame(Picture picture, bool second, bool moves) = 0;
    // Words that the show pins come whole and in turn: a title takes the next, and the others repeat it. A line break is where a
    // long phrase is broken on screen.
    virtual void phrase(bool second, Use use, std::string& out) = 0;
    // The path of a font of theme 1, in UTF-8.
    virtual void font(std::string& out) = 0;
    // Brings in the next themes, if they are loaded. What is on screen stays: a picture as long as it is reported as held, and a
    // film until `change_film`.
    virtual Turned change_themes() = 0;
    // A tick of content has passed.
    virtual void tick() = 0;
};

// How a picture's pixels lie in its texture.
enum class Layout : std::uint8_t {
    // RGBA8, not premultiplied.
    Rgba,
    // A frame of a film as it was decoded, a byte a texel: `height` rows of brightness, and below them half as many (rounded up)
    // with the blue difference in the left half and the red one in the right, each at half the size.
    Planes,
    // The same, and below that `height` rows of how solid it is.
    PlanesAlpha,
};

// The size of its texture, in texels. A sheet of planes is an even number across. Whoever draws one keeps what is sampled half a
// texel inside each part, or its neighbour shows at the edge.
constexpr std::uint32_t texels_across(const Picture& p, Layout l) { return l == Layout::Rgba ? p.width : (p.width + 1) & ~1u; }
constexpr std::uint32_t texels_down(const Picture& p, Layout l) {
    return l == Layout::Rgba ? p.height : p.height + (p.height + 1) / 2 + (l == Layout::PlanesAlpha ? p.height : 0);
}
constexpr std::size_t row_bytes(const Picture& p, Layout l) { return std::size_t{texels_across(p, l)} * (l == Layout::Rgba ? 4 : 1); }
constexpr std::size_t picture_bytes(const Picture& p, Layout l) { return row_bytes(p, l) * texels_down(p, l); }

// What makes colours of planes, all from 0 to 1: with y less `black`, times `y`, and u and v less 128/255, red is y + rv v, green
// is y + gu u + gv v, and blue is y + bu u.
struct Colours {
    float black = 0, y = 1, rv = 0, gu = 0, gv = 0, bu = 0;
    bool operator==(const Colours&) const = default;
};

// Rows of a picture's texture on their way to the graphics card, tightly packed, top row first.
struct Rows {
    Picture picture;
    std::uint32_t first_row = 0;
    std::uint32_t rows = 0;
    std::span<const std::byte> bytes;
    Layout layout = Layout::Rgba;
    Colours colours = {};
};

// Rows that are lent. They go back when this is gone, by which time the graphics card must have been told of them.
class Lender;
class Piece {
public:
    Piece(Lender& owner, const Rows& rows) : owner_(&owner), rows_(rows) {}
    Piece(Piece&& other) noexcept : owner_(other.owner_), rows_(other.rows_) { other.owner_ = nullptr; }
    Piece& operator=(Piece&&) = delete;
    inline ~Piece();
    const Rows& rows() const { return rows_; }

private:
    Lender* owner_;
    Rows rows_;
};

// Where a renderer gets its pictures.
class Lender {
public:
    virtual ~Lender() = default;
    // The next rows to send, at most `most` bytes but at least a row. Those of one picture come in order, from `first_row` 0, for
    // which the texture is made; pieces of different pictures may alternate. Another thread may read them.
    virtual std::optional<Piece> piece(std::size_t most) = 0;
    // Bytes of pictures that are not on the graphics card yet.
    virtual std::size_t waiting() const = 0;

private:
    friend class Piece;
    virtual void placed(const Rows& rows) = 0;
};

inline Piece::~Piece() {
    if (owner_) owner_->placed(rows_);
}

}  // namespace core
