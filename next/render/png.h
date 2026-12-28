// PNG for pictures of the screen: quick, small enough, and nothing that such a picture does not need.
#pragma once

#include <cstdint>
#include <string>

namespace render {

// Of RGBA8, `width * height * 4` bytes. Alpha is left out, since the screen has none. `upside_down`: the bottom row comes first, as OpenGL gives it.
std::string png(std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba, bool upside_down = false);

}  // namespace render
