// Pictures for the menus, by the decoder that the show has: `menu::Options::read`.
#pragma once

#include <algorithm>

#include "media/media.h"
#include "menu/menu.h"

namespace trance {

inline menu::Still still(std::span<const std::uint8_t> bytes, std::uint32_t side) {
    media::Buffer file(bytes.size());
    std::copy(bytes.begin(), bytes.end(), file.data());
    media::Error e;
    auto made = media::load(std::move(file), {.side = [side](std::uint32_t, std::uint32_t) { return side; }}, e);
    if (!made) return {.why = e.text()};
    return {made->width, made->height, {made->rgba.data(), made->rgba.data() + std::size_t{made->width} * made->height * 4}, {}};
}

}  // namespace trance
