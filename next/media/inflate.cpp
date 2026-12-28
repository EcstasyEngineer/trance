#include "media/parts.h"

namespace media {

namespace {

constexpr size_t WINDOW = 32768;

uint32_t reversed(uint32_t v, uint32_t n) {
    v = (v & 0x5555) << 1 | (v >> 1 & 0x5555);
    v = (v & 0x3333) << 2 | (v >> 2 & 0x3333);
    v = (v & 0x0f0f) << 4 | (v >> 4 & 0x0f0f);
    return ((v & 0xff) << 8 | v >> 8) >> (16 - n);
}

// Repeats `n` bytes from `back` behind `to`; may write up to 15 more.
__forceinline void copy_match(uint8_t* to, size_t back, size_t n) {
    if (back < 16) {
        for (size_t i = 0; i < 16; ++i) to[i] = to[i - back];
        // What is there now repeats every `back`, so also every multiple of it.
        back *= (15 + back) / back;
        if (n <= 16) return;
        to += 16;
        n -= 16;
        for (size_t i = 0; i < n; i += 16) store_16(to + i, load_16(to + i - back));
        return;
    }
    size_t i = 0;
    do {
        store_16(to + i, load_16(to + i - back));
        i += 16;
    } while (i < n);
}

}  // namespace

const uint16_t LENGTHS[29] = {
    3 << 4, 4 << 4, 5 << 4, 6 << 4, 7 << 4, 8 << 4, 9 << 4, 10 << 4, 11 << 4 | 1, 13 << 4 | 1, 15 << 4 | 1, 17 << 4 | 1,
    19 << 4 | 2, 23 << 4 | 2, 27 << 4 | 2, 31 << 4 | 2, 35 << 4 | 3, 43 << 4 | 3, 51 << 4 | 3, 59 << 4 | 3,
    67 << 4 | 4, 83 << 4 | 4, 99 << 4 | 4, 115 << 4 | 4, 131 << 4 | 5, 163 << 4 | 5, 195 << 4 | 5, 227 << 4 | 5, 258 << 4,
};
const uint8_t LENGTH_ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

__declspec(noinline) Bits Bits::tail(Bytes d, Bits b) {
    while (b.count < 56) {
        if (b.at < d.size()) b.held |= uint64_t{d[b.at]} << b.count;
        ++b.at;
        b.count += 8;
    }
    return b;
}

bool Prefix::build(const uint8_t* lengths, size_t n, bool lone) {
    std::fill(std::begin(counts_), std::end(counts_), uint16_t{0});
    size_t used = 0, last = 0;
    for (size_t i = 0; i < n; ++i) {
        if (lengths[i] == 0) continue;
        ++counts_[lengths[i]];
        ++used;
        last = i;
    }
    if (used == 1 && lone) {
        mask_ = 0;
        fast_.assign(1, static_cast<uint16_t>(last << 4));
        return true;
    }
    uint32_t longest = 0, codes[16] = {};
    int room = 1;
    uint16_t next[16] = {};
    for (uint32_t k = 1; k < 16; ++k) {
        if (counts_[k] > 0) longest = k;
        room = room * 2 - counts_[k];
        if (room < 0) return false;
        next[k] = next[k - 1] + counts_[k - 1];
        codes[k] = (codes[k - 1] + counts_[k - 1]) << 1;
    }
    // WebP has many small codes, DEFLATE few that are used a great deal.
    const uint32_t width = std::min(longest, lone ? 9u : 12u);
    const size_t size = size_t{1} << width;
    mask_ = size - 1;
    // Longer codes need the slow way, and so does whatever a code leaves unused.
    if (fast_.size() < size) fast_.assign(size, NO_CODE);
    else if (room > 0 || longest > width) std::fill_n(fast_.begin(), size, static_cast<uint16_t>(NO_CODE));
    symbols_.assign(used, 0);
    for (size_t i = 0; i < n; ++i) {
        const uint32_t k = lengths[i];
        if (k == 0) continue;
        symbols_[next[k]++] = static_cast<uint16_t>(i);
        const uint32_t code = codes[k]++;
        if (k > width) continue;
        for (size_t at = reversed(code, k); at < size; at += size_t{1} << k) fast_[at] = static_cast<uint16_t>(i << 4 | k);
    }
    return true;
}

__declspec(noinline) Prefix::Slow Prefix::slow(uint64_t held) const {
    uint32_t code = 0, first = 0, index = 0;
    for (uint32_t n = 1; n < 16; ++n) {
        code |= static_cast<uint32_t>(held >> (n - 1)) & 1;
        const uint32_t count = counts_[n];
        if (code < first + count) return {symbols_[index + code - first], n};
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return {NO_CODE, 0};
}

Inflate::Inflate(size_t at, size_t stretch) : out_(WINDOW * 2 + stretch * 2 + 320) { bits_.at = at; }

const uint8_t* Inflate::more(Bytes d, size_t want) {
    // Room for what is wanted, a match past it and a copy past that.
    const size_t limit = out_.size() - 300;
    if (end_ - start_ < want && start_ + want > limit) {
        const size_t from = start_ - std::min(start_, WINDOW);
        std::memmove(out_.data(), out_.data() + from, end_ - from);
        start_ -= from;
        end_ -= from;
    }
    while (end_ - start_ < want) {
        switch (block_) {
            case Block::Head: head(d); break;
            case Block::Stored: {
                const size_t n = std::min({stored_, limit - end_, d.size() - std::min(bits_.at, d.size())});
                if (n == 0 && stored_ > 0) {
                    block_ = Block::Done;
                    break;
                }
                std::memcpy(out_.data() + end_, d.data() + std::min(bits_.at, d.size()), n);
                end_ += n;
                bits_.at += n;
                stored_ -= n;
                if (stored_ == 0) block_ = last_ ? Block::Done : Block::Head;
                break;
            }
            case Block::Coded: coded(d, limit); break;
            case Block::Done: return nullptr;
        }
    }
    start_ += want;
    return out_.data() + start_ - want;
}

void Inflate::head(Bytes d) {
    block_ = Block::Done;
    if (last_ || bits_.over(d)) return;
    bits_.fill(d);
    last_ = bits_.take(1) == 1;
    switch (bits_.take(2)) {
        case 0: {
            // Back to the byte the bits had reached, then a length and its complement.
            const size_t at = bits_.at - bits_.count / 8;
            if (at + 4 > d.size()) return;
            bits_ = Bits{at + 4};
            stored_ = le16(d.data() + at);
            block_ = Block::Stored;
            return;
        }
        case 1: {
            uint8_t lengths[320];
            for (size_t i = 0; i < 320; ++i) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : i < 288 ? 8 : 5;
            if (literals_.build(lengths, 288, false) && distances_.build(lengths + 288, 32, false)) block_ = Block::Coded;
            return;
        }
        case 2:
            if (lengths(d)) block_ = Block::Coded;
            return;
        default: return;
    }
}

bool Inflate::lengths(Bytes d) {
    const size_t literals = bits_.take(5) + 257;
    const size_t total = literals + bits_.take(5) + 1;
    const size_t count = bits_.take(4) + 4;
    uint8_t lengths[320] = {};
    for (size_t i = 0; i < count; ++i) {
        bits_.fill(d);
        lengths[LENGTH_ORDER[i]] = static_cast<uint8_t>(bits_.take(3));
    }
    if (!literals_.build(lengths, 19, false)) return false;
    std::memset(lengths, 0, sizeof lengths);
    for (size_t i = 0; i < total;) {
        bits_.fill(d);
        const uint32_t s = literals_.next(bits_);
        if (s < 16) {
            lengths[i++] = static_cast<uint8_t>(s);
            continue;
        }
        if (s == NO_CODE || (s == 16 && i == 0) || bits_.over(d)) return false;
        const uint8_t value = s == 16 ? lengths[i - 1] : 0;
        const size_t n = s == 16 ? 3 + bits_.take(2) : s == 17 ? 3 + bits_.take(3) : 11 + bits_.take(7);
        if (i + n > total) return false;
        std::memset(lengths + i, value, n);
        i += n;
    }
    return literals_.build(lengths, literals, false) && distances_.build(lengths + literals, total - literals, false);
}

void Inflate::coded(Bytes d, size_t limit) {
    Bits b = bits_;
    uint8_t* const out = out_.data();
    size_t end = end_;
    while (end < limit) {
        b.fill(d);
        if (b.over(d)) {
            block_ = Block::Done;
            break;
        }
        uint32_t s = literals_.next(b);
        if (s < 256) {
            out[end++] = static_cast<uint8_t>(s);
            // The bits at hand are enough for two more.
            s = literals_.next(b);
            if (s < 256) {
                out[end++] = static_cast<uint8_t>(s);
                s = literals_.next(b);
                if (s < 256) {
                    out[end++] = static_cast<uint8_t>(s);
                    continue;
                }
            }
            b.fill(d);
        }
        if (s == 256) {
            block_ = last_ ? Block::Done : Block::Head;
            break;
        }
        block_ = Block::Done;
        if (s > 285) break;
        const uint32_t e = LENGTHS[s - 257];
        const size_t n = (e >> 4) + b.take(e & 15);
        const uint32_t c = distances_.next(b);
        if (c > 29) break;
        const uint32_t extra = c < 2 ? 0 : c / 2 - 1;
        const size_t back = c < 2 ? c + 1 : ((2 + (c & 1)) << extra) + 1 + b.take(extra);
        if (back > end) break;
        block_ = Block::Coded;
        copy_match(out + end, back, n);
        end += n;
    }
    bits_ = b;
    end_ = end;
}

}  // namespace media
