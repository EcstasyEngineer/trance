#include "media/parts.h"

namespace media {

namespace {

uint32_t flip(uint32_t bgr) { return bgr >> 16 | (bgr & 0xff00) | (bgr & 255) << 16; }

// Many programs put alpha in the fourth byte without saying so; the rest leave it zero throughout.
bool has_alpha(Bytes d, size_t pixels, size_t count) {
    for (size_t at = pixels + 3; count > 0 && at < d.size(); --count, at += 4) if (d[at] != 0) return true;
    return false;
}

struct Channel {
    uint32_t mask = 0, shift = 0, most = 0;
};

// A row cut short by the end of the file is black from there on.
void put_row(Bytes row, uint8_t* to, size_t w, size_t depth, const uint32_t* lut, const Channel* channels) {
    const size_t size = depth / 8;
    for (size_t x = 0; x < w; ++x) {
        const size_t at = x * depth / 8;
        uint32_t word = 0xff00'0000;
        if (at + std::max<size_t>(size, 1) > row.size()) {
        } else if (depth <= 8) {
            word = lut[row[at] >> (8 - depth - (x * depth & 7)) & ((1u << depth) - 1)];
        } else if (depth == 24) {
            word |= flip(le24(&row[at]));
        } else {
            const uint32_t v = depth == 16 ? le16(&row[at]) : le32(&row[at]);
            word = channels[3].mask == 0 ? 0xff00'0000 : 0;
            for (uint32_t i = 0; i < 4; ++i) {
                const Channel& c = channels[i];
                if (c.most == 0) continue;
                const uint32_t s = v >> c.shift & c.most;
                word |= (c.most == 255 ? s : static_cast<uint32_t>(uint64_t{s} * 255 / c.most)) << (i * 8);
            }
        }
        store_raw(to + x * 4, word);
    }
}

// Unpacks run-length data into one byte a pixel, in the file's row order.
std::vector<uint8_t> unrun(Bytes d, size_t at, size_t w, size_t h, bool nibbles) {
    std::vector<uint8_t> out(w * h);
    size_t x = 0, y = 0;
    while (at + 2 <= d.size() && y < h) {
        const size_t n = d[at];
        const uint8_t v = d[at + 1];
        at += 2;
        if (n == 0 && v == 0) {
            x = 0;
            ++y;
        } else if (n == 0 && v == 1) {
            break;
        } else if (n == 0 && v == 2) {
            if (at + 2 > d.size()) break;
            x += d[at];
            y += d[at + 1];
            at += 2;
        } else {
            const bool literal = n == 0;
            const size_t count = literal ? v : n;
            for (size_t i = 0; i < count; ++i, ++x) {
                const size_t from = at + (nibbles ? i / 2 : i);
                if (literal && from >= d.size()) break;
                uint8_t b = literal ? d[from] : v;
                if (nibbles) b = i & 1 ? b & 15 : b >> 4;
                if (x < w) out[y * w + x] = b;
            }
            if (literal) at += ((nibbles ? (count + 1) / 2 : count) + 1) & ~size_t{1};
        }
    }
    return out;
}

}  // namespace

Still bmp(Bytes d, const Wish& wish) {
    if (d.size() < 26) refuse(Fault::Damaged);
    const size_t head = le32(&d[14]);
    const bool old = head == 12;
    if (!old && (head < 40 || d.size() < 54)) refuse(Fault::Damaged);
    const int64_t w = old ? static_cast<int64_t>(le16(&d[18])) : static_cast<int32_t>(le32(&d[18]));
    const int64_t tall = old ? static_cast<int64_t>(le16(&d[20])) : static_cast<int32_t>(le32(&d[22]));
    const size_t depth = le16(&d[old ? 24 : 28]);
    const uint32_t packing = old ? 0 : le32(&d[30]);
    if (w <= 0 || tall == 0 || (depth != 1 && depth != 4 && depth != 8 && depth != 16 && depth != 24 && depth != 32)) refuse(Fault::Damaged);
    const auto width = static_cast<size_t>(w), height = static_cast<size_t>(tall < 0 ? -tall : tall);
    const bool runs = (packing == 1 && depth == 8) || (packing == 2 && depth == 4);
    if (!runs && packing != 0 && !((packing == 3 || packing == 6) && (depth == 16 || depth == 32))) refuse(Fault::Unsupported);
    const size_t pixels = le32(&d[10]);
    if (pixels >= d.size()) refuse(Fault::Damaged);

    uint32_t lut[256];
    std::fill(std::begin(lut), std::end(lut), 0xff00'0000u);
    if (depth <= 8) {
        const size_t size = old ? 3 : 4;
        for (size_t i = 0; i < size_t{1} << depth; ++i) {
            const size_t at = 14 + head + i * size;
            if (at + 3 > pixels) break;
            lut[i] = 0xff00'0000 | flip(le24(&d[at]));
        }
    }
    // Red, green, blue, alpha.
    Channel channels[4];
    const uint32_t plain[2][4] = {{0x7c00, 0x3e0, 0x1f, 0}, {0xff'0000, 0xff00, 0xff, 0}};
    for (size_t i = 0; i < 4; ++i) channels[i].mask = plain[depth != 16][i];
    if (packing == 3 || packing == 6) {
        if (d.size() < 70) refuse(Fault::Damaged);
        for (size_t i = 0; i < 4; ++i) if (i < 3 || packing == 6 || head >= 56) channels[i].mask = le32(&d[54 + i * 4]);
    } else if (depth == 32 && has_alpha(d, pixels, width * height)) {
        channels[3].mask = 0xff00'0000;
    }
    for (Channel& c : channels) {
        if (c.mask == 0) continue;
        while (!(c.mask >> c.shift & 1)) ++c.shift;
        c.most = c.mask >> c.shift;
    }

    const size_t stride = (width * depth + 31) / 32 * 4;
    // Some of a picture is worth showing, but not a few rows out of thousands: that is a damaged size.
    if ((runs ? width * height / 128 : stride * height) / 64 > d.size()) refuse(Fault::Damaged);
    if (runs && width * height > wish.memory / 2) refuse(Fault::TooBig, width, height);
    Canvas c(width, height, wish.side(static_cast<uint32_t>(width), static_cast<uint32_t>(height)), runs ? wish.memory - width * height : wish.memory);
    std::vector<uint8_t> indexes;
    if (runs) indexes = unrun(d, pixels, width, height, depth == 4);
    for (size_t y = 0; y < height; ++y) {
        const size_t from = tall < 0 ? y : height - 1 - y;
        const size_t start = pixels + from * stride;
        if (runs) {
            for (size_t x = 0; x < width; ++x) store_raw(c.row() + x * 4, lut[indexes[from * width + x]]);
        } else if (start < d.size()) {
            put_row(d.subspan(start, std::min(stride, d.size() - start)), c.row(), width, depth, lut, channels);
        } else {
            std::memset(c.row(), 0, width * 4);
        }
        c.next();
    }
    return c.finish();
}

}  // namespace media
