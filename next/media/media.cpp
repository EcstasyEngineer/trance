#include "media/media.h"

#include <new>

#include "media/parts.h"

namespace media {

std::string Error::text() const {
    switch (fault) {
        case Fault::Unknown: return "is not a JPEG, PNG, GIF, WebP or BMP picture";
        case Fault::Damaged: return "is damaged and nothing in it can be shown";
        case Fault::Unsupported: return "is a kind of picture this player cannot read";
        default: return "is too big to decode: " + std::to_string(width) + "x" + std::to_string(height);
    }
}

void refuse(Fault fault, size_t width, size_t height) {
    throw Error{fault, static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
}

namespace {

bool starts(Bytes d, const char* with, size_t n) { return d.size() >= n && std::memcmp(d.data(), with, n) == 0; }

Still decode(std::span<uint8_t> d, const Wish& wish) {
    if (starts(d, "\xff\xd8", 2)) return jpeg(d, wish);
    if (starts(d, "\x89PNG\r\n\x1a\n", 8)) return png_still(d, wish);
    if (starts(d, "GIF8", 4)) return gif_still(d, wish);
    if (d.size() >= 12 && starts(d, "RIFF", 4) && starts(d.subspan(8), "WEBP", 4)) return webp(d, wish);
    if (starts(d, "BM", 2)) return bmp(d, wish);
    refuse(Fault::Unknown);
}

// Zero for anything past the end.
size_t exif_number(Bytes d, size_t at, size_t size, bool big) {
    if (at > d.size() || size > d.size() - at) return 0;
    size_t n = 0;
    for (size_t i = 0; i < size; ++i) n = n << 8 | d[at + (big ? i : size - 1 - i)];
    return n;
}

}  // namespace

std::optional<Still> load(std::span<uint8_t> file, const Wish& wish, Error& why) {
    try {
        return decode(file, wish);
    } catch (const Error& e) {
        why = e;
    } catch (const std::bad_alloc&) {
        why = {Fault::TooBig, 0, 0};
    }
    return std::nullopt;
}

uint32_t exif_orientation(Bytes d) {
    if (starts(d, "Exif\0", 5)) return d.size() > 6 ? exif_orientation(d.subspan(6)) : 1;
    const bool big = starts(d, "MM", 2);
    if (d.size() < 8 || (!big && !starts(d, "II", 2))) return 1;
    const size_t dir = exif_number(d, 4, 4, big);
    const size_t count = exif_number(d, dir, 2, big);
    for (size_t i = 0; i < count; ++i) {
        const size_t at = dir + 2 + i * 12;
        if (at >= d.size()) break;
        if (exif_number(d, at, 2, big) == 0x112) {
            const size_t way = exif_number(d, at + 8, 2, big);
            return way >= 1 && way <= 8 ? static_cast<uint32_t>(way) : 1;
        }
    }
    return 1;
}

Still upright(Still s, uint32_t way) {
    if (way < 2 || way > 8) return s;
    const size_t w = s.width, h = s.height;
    const bool flip_x = way == 2 || way == 3 || way == 7 || way == 8;
    const bool flip_y = way == 3 || way == 4 || way == 6 || way == 7;
    const bool turned = way > 4;
    const size_t nw = turned ? h : w, nh = turned ? w : h;
    Buffer out(nw * nh * 4);
    const uint8_t* from = s.rgba.data();
    // In tiles, or a turned picture would fetch a line of memory for every pixel.
    constexpr size_t TILE = 32;
    for (size_t ty = 0; ty < nh; ty += TILE) {
        for (size_t tx = 0; tx < nw; tx += TILE) {
            for (size_t y = ty; y < std::min(ty + TILE, nh); ++y) {
                for (size_t x = tx; x < std::min(tx + TILE, nw); ++x) {
                    const size_t sx = turned ? y : x, sy = turned ? x : y;
                    const size_t at = (flip_y ? h - 1 - sy : sy) * w + (flip_x ? w - 1 - sx : sx);
                    store_raw(out.data() + (y * nw + x) * 4, load_raw<uint32_t>(from + at * 4));
                }
            }
        }
    }
    return {static_cast<uint32_t>(nw), static_cast<uint32_t>(nh), std::move(out)};
}

}  // namespace media
