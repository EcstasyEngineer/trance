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

Still decode(Buffer& file, const Wish& wish) {
    const std::span<uint8_t> d(file.data(), file.size());
    if (starts(d, "\xff\xd8", 2)) return jpeg(file, wish);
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

std::optional<Still> load(Buffer file, const Wish& wish, Error& why) {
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

void turn_rows(const uint8_t* rows, size_t first, size_t count, size_t w, size_t h, uint32_t way, uint8_t* out) {
    const bool flip_x = way == 2 || way == 3 || way == 7 || way == 8;
    const bool flip_y = way == 3 || way == 4 || way == 6 || way == 7;
    // Where the pixel at the left of a row goes, and how far from it the next one does and the one below.
    const auto across = static_cast<std::ptrdiff_t>(way > 4 ? h : 1) * (flip_x ? -4 : 4);
    const auto down = static_cast<std::ptrdiff_t>(way > 4 ? 1 : w) * (flip_y ? -4 : 4);
    const size_t x0 = flip_x ? w - 1 : 0, y0 = flip_y ? h - 1 - first : first;
    uint8_t* const start = out + (way > 4 ? x0 * h + y0 : y0 * w + x0) * 4;
    // In tiles, or a turned picture would fetch a line of memory for every pixel.
    constexpr size_t TILE = 16;
    for (size_t ty = 0; ty < count; ty += TILE) {
        const size_t stop = std::min(ty + TILE, count);
        for (size_t x = 0; x < w; ++x) {
            uint8_t* to = start + static_cast<std::ptrdiff_t>(x) * across + static_cast<std::ptrdiff_t>(ty) * down;
            for (size_t y = ty; y < stop; ++y, to += down) store_raw(to, load_raw<uint32_t>(rows + (y * w + x) * 4));
        }
    }
}

Still upright(Still s, uint32_t way) {
    if (way < 2 || way > 8) return s;
    Buffer out(size_t{s.width} * s.height * 4);
    turn_rows(s.rgba.data(), 0, s.height, s.width, s.height, way, out.data());
    if (way > 4) std::swap(s.width, s.height);
    s.rgba = std::move(out);
    return s;
}

}  // namespace media
