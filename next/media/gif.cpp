#include <new>

#include "media/parts.h"

namespace media {

namespace {

// How long a frame shows when its file says 0 or 1 hundredths: what every browser does, and what many GIFs are authored against.
constexpr float FAST_DELAY = 0.1f;
// Bytes read at a time, or more where one frame needs it.
constexpr size_t STRETCH = 1 << 20;
constexpr size_t MAX_PIXELS = 67'108'864;

size_t colors(uint8_t flags) { return flags & 0x80 ? size_t{2} << (flags & 7) : 0; }

// Past a chain of data blocks.
size_t skip(Bytes d, size_t at) {
    while (at < d.size() && d[at] != 0) at += 1 + d[at];
    return at + 1;
}

// Where the frame at or after `at` begins, past what is said about it. There may be none.
size_t frame_at(Bytes d, size_t at) {
    while (at + 10 < d.size() && d[at] == 0x21) at = skip(d, at + 2);
    return at;
}

// The next frame at or after `at`, or the end if there is none.
size_t find(Bytes d, size_t at) {
    at = frame_at(d, at);
    return at + 10 < d.size() && d[at] == 0x2c ? at : d.size();
}

// Where the frame at `start` ends with all that belongs to it, `start` itself if no frame is there, or nothing if `d` ends first.
std::optional<size_t> end_of(Bytes d, size_t start) {
    size_t at = frame_at(d, start);
    if (at + 10 >= d.size()) return std::nullopt;
    if (d[at] != 0x2c) return start;
    at = skip(d, at + 11 + colors(d[at + 9]) * 3);
    if (at > d.size()) return std::nullopt;
    return at;
}

struct Place { size_t x, y, w, h; };

// Unpacks a frame of `w` by `h` straight onto the canvas, clipped to `r`. `codes` holds, for each LZW code, the code before its last
// byte, and that byte.
void draw(Bytes d, size_t at, uint32_t* codes, uint8_t* canvas, size_t stride, Place r, size_t w, size_t h, bool interlaced, const uint32_t* lut) {
    const uint32_t least = d[at++];
    if (least < 1 || least > 11) return;
    constexpr uint32_t NONE = 4096;
    const uint32_t clear = 1u << least;
    uint32_t size = least + 1, next = clear + 2, before = NONE, first = 0, held = 0, count = 0;
    size_t block = 0, x = 0, y = 0, step = interlaced ? 8 : 1;
    uint8_t text[4096];
    for (uint32_t i = 0; i < clear; ++i) codes[i] = i;
    for (;;) {
        while (count < size) {
            if (block == 0) {
                if (at >= d.size() || d[at] == 0) return;
                block = d[at++];
            }
            if (at >= d.size()) return;
            held |= uint32_t{d[at++]} << count;
            --block;
            count += 8;
        }
        const uint32_t code = held & ((1u << size) - 1);
        held >>= size;
        count -= size;
        if (code == clear) {
            size = least + 1;
            next = clear + 2;
            before = NONE;
            continue;
        }
        if (code == clear + 1 || code > next || (code == next && before == NONE) || (before == NONE && code > clear)) return;
        // Written back to front. The one code not known yet is the last text and its own first byte.
        size_t from = sizeof text;
        uint32_t c = code;
        if (code == next) {
            text[--from] = static_cast<uint8_t>(first);
            c = before;
        }
        while (c > clear) {
            if (from == 0) return;
            text[--from] = static_cast<uint8_t>(codes[c] >> 12);
            c = codes[c] & 4095;
        }
        if (from == 0) return;
        text[--from] = static_cast<uint8_t>(c);
        first = c & 255;
        if (before != NONE && next < 4096) {
            codes[next++] = first << 12 | before;
            if (next == 1u << size && size < 12) ++size;
        }
        before = code;
        while (from < sizeof text) {
            // To the end of the text or of the row, whichever comes first.
            const size_t n = std::min(sizeof text - from, w - x);
            if (y < r.h && x < r.w) {
                uint8_t* const to = canvas + ((r.y + y) * stride + r.x + x) * 4;
                for (size_t i = 0, stop = std::min(n, r.w - x); i < stop; ++i) {
                    if (const uint32_t v = lut[text[from + i]]) store_raw(to + i * 4, v);
                }
            }
            from += n;
            x += n;
            if (x < w) break;
            x = 0;
            y += step;
            while (y >= h && step > 1 && interlaced) {
                // Every eighth row from 0, then from 4, every fourth from 2, every second from 1.
                if (step == 8 && (y & 7) == 0) {
                    y = 4;
                } else if (step == 2) {
                    return;
                } else {
                    step /= 2;
                    y = step / 2;
                }
            }
            if (y >= h) return;
        }
    }
}

}  // namespace

std::optional<Gif> Gif::open(std::uint64_t size, const Wish& wish, const Fetch& fetch, Error& why) {
    try {
        Gif g;
        g.size_ = size;
        g.bytes_.resize(static_cast<size_t>(std::min<uint64_t>(size, STRETCH)));
        const auto& d = g.bytes_;
        if (d.empty() || !fetch(0, d.size(), g.bytes_.data())) refuse(Fault::Damaged);
        if (d.size() < 4 || std::memcmp(d.data(), "GIF8", 4) != 0) refuse(Fault::Unknown);
        if (d.size() < 13) refuse(Fault::Damaged);
        size_t w = le16(&d[6]), h = le16(&d[8]);
        const size_t start = 13 + colors(d[10]) * 3;
        const size_t first = find(d, start);
        if (first >= d.size()) refuse(Fault::Damaged);
        // Some encoders leave the size out; the first frame then sets it.
        if (w == 0 || h == 0) {
            w = le16(&d[first + 1]) + le16(&d[first + 5]);
            h = le16(&d[first + 3]) + le16(&d[first + 7]);
        }
        if (w == 0 || h == 0) refuse(Fault::Damaged);
        const Size to = fitted(w, h, wish.side(static_cast<uint32_t>(w), static_cast<uint32_t>(h)));
        const bool small = to.w != w || to.h != h;
        // A frame may want all of the canvas back, which takes another.
        if (w * h > MAX_PIXELS || w * h * 8 + (small ? to.w * to.h * 4 : 0) > wish.memory) refuse(Fault::TooBig, w, h);
        g.width_ = w;
        g.height_ = h;
        g.out_w_ = static_cast<uint32_t>(to.w);
        g.out_h_ = static_cast<uint32_t>(to.h);
        g.start_ = g.at_ = start;
        g.palette_.assign(d.begin() + 13, d.begin() + static_cast<std::ptrdiff_t>(start));
        g.canvas_ = Buffer(w * h * 4);
        std::memset(g.canvas_.data(), 0, w * h * 4);
        g.codes_.resize(4097);
        if (small) {
            g.small_ = Buffer(to.w * to.h * 4);
            g.line_.resize(to.w * 4);
            g.sums_.resize(to.w * 4);
        }
        return g;
    } catch (const Error& e) {
        why = e;
    } catch (const std::bad_alloc&) {
        why = {Fault::TooBig, 0, 0};
    }
    return std::nullopt;
}

std::uint32_t Gif::about() const {
    uint32_t n = 0;
    if (base_ > 0 || bytes_.size() < start_) return 1;
    size_t at = static_cast<size_t>(start_);
    for (;; ++n) {
        const auto end = end_of(bytes_, at);
        if (!end || *end <= at) break;
        at = *end;
    }
    // The others are likely to be as long, but are not counted in full.
    if (n > 0 && size_ > bytes_.size()) n = static_cast<uint32_t>(std::max<uint64_t>(n, std::min<uint64_t>(n * (size_ - start_) / (at - start_) * 3 / 4, 1'000'000)));
    return std::max(n, 1u);
}

// Sees to it that the next frame is in memory, all of it, or as much as the file has.
void Gif::load_frame(const Fetch& fetch) {
    for (size_t want = STRETCH;;) {
        const uint64_t top = base_ + bytes_.size();
        const size_t have = at_ >= base_ && at_ <= top ? static_cast<size_t>(top - at_) : 0;
        if (at_ + have >= size_ && (have > 0 || at_ >= size_)) return;
        if (have > 0 && end_of(Bytes(bytes_).subspan(static_cast<size_t>(at_ - base_)), 0)) return;
        // A frame larger than that takes another turn.
        while (want <= have) want *= 2;
        bytes_.resize(static_cast<size_t>(std::min<uint64_t>(want, size_ - at_)));
        base_ = at_;
        if (fetch(at_, bytes_.size(), bytes_.data())) continue;
        // It plays as far as it could be read.
        bytes_.clear();
        size_ = at_;
        return;
    }
}

void Gif::reset() {
    at_ = start_;
    dispose_ = 0;
    std::memset(canvas_.data(), 0, canvas_.size());
}

bool Gif::next(const Fetch& fetch) {
    load_frame(fetch);
    if (at_ >= size_ || at_ < base_) return false;
    const Bytes d = bytes_;
    const size_t n = d.size();
    uint32_t transparent = 256, hundredths = 0;
    uint8_t dispose = 0;
    size_t at = static_cast<size_t>(at_ - base_);
    while (at + 10 < n && d[at] == 0x21) {
        if (d[at + 1] == 0xf9 && d[at + 2] >= 4) {
            const uint8_t flags = d[at + 3];
            dispose = flags >> 2 & 7;
            hundredths = le16(&d[at + 4]);
            transparent = flags & 1 ? d[at + 6] : 256;
        }
        at = skip(d, at + 2);
    }
    if (at + 10 >= n || d[at] != 0x2c) {
        at_ = size_;
        return false;
    }
    // First put back what the last frame borrowed.
    if (dispose_ == 2 || dispose_ == 3) {
        for (size_t y = 0; y < last_.h; ++y) {
            uint8_t* const to = canvas_.data() + ((last_.y + y) * width_ + last_.x) * 4;
            if (dispose_ == 2) std::memset(to, 0, last_.w * 4);
            else if (last_.w > 0) std::memcpy(to, &saved_[y * last_.w * 4], last_.w * 4);
        }
    }
    const size_t w = le16(&d[at + 5]), h = le16(&d[at + 7]);
    const uint8_t flags = d[at + 9];
    const size_t own = colors(flags), data = at + 10 + own * 3;
    const size_t left = std::min<size_t>(le16(&d[at + 1]), width_), top = std::min<size_t>(le16(&d[at + 3]), height_);
    last_ = {left, top, std::min(w, width_ - left), std::min(h, height_ - top)};
    dispose_ = dispose;
    if (dispose == 3) {
        saved_.resize(last_.w * last_.h * 4);
        for (size_t y = 0; y < last_.h && last_.w > 0; ++y) {
            std::memcpy(&saved_[y * last_.w * 4], canvas_.data() + ((top + y) * width_ + left) * 4, last_.w * 4);
        }
    }
    uint32_t lut[256];
    const Bytes table = own > 0 ? d.subspan(at + 10, std::min(data, n) - at - 10) : Bytes(palette_);
    for (size_t i = 0; i < 256; ++i) lut[i] = i * 3 + 3 <= table.size() ? 0xff00'0000 | le24(&table[i * 3]) : 0xff00'0000;
    if (transparent < 256) lut[transparent] = 0;
    if (data < n && w > 0 && h > 0) {
        draw(d, data, codes_.data(), canvas_.data(), width_, {left, top, last_.w, last_.h}, w, h, flags & 0x40, lut);
    }
    at_ = data < n ? base_ + skip(d, data + 1) : size_;
    delay_ = hundredths > 1 ? static_cast<float>(hundredths) / 100.0f : FAST_DELAY;
    if (!small_.empty()) shrink_whole(canvas_.data(), width_, height_, small_.data(), {out_w_, out_h_}, line_.data(), sums_.data());
    return true;
}

bool gif_moves(Bytes d) {
    if (d.size() < 13 || std::memcmp(d.data(), "GIF8", 4) != 0) return false;
    const size_t first = find(d, 13 + colors(d[10]) * 3);
    if (first + 10 >= d.size()) return false;
    return find(d, skip(d, first + 11 + colors(d[first + 9]) * 3)) < d.size();
}

Still gif_still(Bytes d, const Wish& wish) {
    Error why;
    const Fetch part = [&](std::uint64_t at, std::size_t len, std::uint8_t* to) { return std::memcpy(to, &d[static_cast<size_t>(at)], len) != nullptr; };
    auto g = Gif::open(d.size(), wish, part, why);
    if (!g) throw why;
    if (!g->next(part)) refuse(Fault::Damaged);
    Still s{g->width(), g->height(), Buffer(size_t{g->width()} * g->height() * 4)};
    std::memcpy(s.rgba.data(), g->rgba(), s.rgba.size());
    return s;
}

}  // namespace media
