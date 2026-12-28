// Where things land on screen.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/scene.h"
#include "core/show.h"
#include "glyphs/fonts.h"

namespace render {

struct Colour {
    float r = 0, g = 0, b = 0, a = 0;
    bool operator==(const Colour&) const = default;
};

// The show's settings for drawing.
struct Style {
    // How deep pictures move in.
    float zoom = 0.5f;
    Colour spiral_a, spiral_b, words, shadow;
};
Style style_of(const core::Show& s);
// `#RRGGBB` or `#RRGGBBAA`; nothing at all if it is neither.
Colour colour_of(std::string_view text);

// How far the far plane is, the near one being at 1.
inline constexpr float FAR_PLANE = 129.0f;

struct View {
    std::uint32_t width = 0, height = 0;
    // A headset fills much more of what one sees, so eyes draw smaller.
    bool eye = false;
    bool operator==(const View&) const = default;
};

// A scale and then an offset, from the thing's own measures to the screen's -1 to 1.
struct Place {
    float sx, sy, x, y;
    bool operator==(const Place&) const = default;
};
// Nothing when `zoom` lies outside of the near and the far plane. The planes themselves are drawn: the middle one of the rows lies on the far
// one. `eye` is how far the eye is to the side.
std::optional<Place> place(float far_plane, float eye, float origin, float zoom, float sx, float sy, float x, float y);

// From no zoom at all to the full amount.
constexpr float zoomed(float origin, float zoom, float strength) { return origin + (zoom - origin) * strength; }

// Half the size of a tile of a picture, across and down.
std::pair<float, float> tile_size(const core::Picture& p, const View& v);
// How much smaller all the tiles come out, so that there can be enough of them. Never below a sixteenth, which nobody means.
float cover(float far_plane, float origin, float zoom);
// Tiles from the middle outwards, that one included, until `reach` is covered.
float tiles(float size, float reach);

// Colours of words come in 256 steps, and so does what is left of them when they fade.
Colour quantise(const Colour& c, float alpha);

float title_scale(float width, float height, const View& v);
// Shares of the view's height: of a row of the small words, and of the one that floats.
constexpr float row_height(const View& v) { return v.eye ? 0.03125f : 0.0625f; }
constexpr float caption_height(const View& v) { return v.eye ? 1.0f / 24.0f : 0.125f; }

// Rows of text that fill a view: the first `centre` corners are the middle row, which never moves.
struct Rows {
    float scale = 0;
    std::size_t centre = 0;
    bool operator==(const Rows&) const = default;
};
// Repeats `lines` as often as it takes. Replaces `out`.
Rows compose(const glyphs::Font& font, const std::vector<std::string>& lines, const View& v, std::vector<glyphs::Corner>& out);

}  // namespace render
