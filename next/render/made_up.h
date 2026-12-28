// For tests: made-up pictures, and somebody who lends them.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "core/scene.h"

namespace render::made_up {

using Data = std::vector<std::uint8_t>;

// Red rises to the right and green downwards, so that a misplaced texel shows. A `seed` above 0 adds checks with hard edges.
inline Data pixels(std::uint32_t w, std::uint32_t h, std::uint32_t seed) {
    Data d(std::size_t{w} * h * 4);
    std::uint8_t* to = d.data();
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x, to += 4) {
            to[0] = static_cast<std::uint8_t>(x * 255 / w);
            to[1] = static_cast<std::uint8_t>(y * 255 / h);
            to[2] = static_cast<std::uint8_t>(seed ? (x / 8 + y / 8 + seed) % 2 * 200 : 0);
            to[3] = 255;
        }
    return d;
}

// Lends pictures, and spoils their pixels as soon as it has them back, so that a copy that comes too late shows.
class Shelf final : public core::Lender {
public:
    // `careless` spoils them when it lends them, which is wrong.
    explicit Shelf(bool careless = false) : careless_(careless) {}

    void add(core::Picture p, Data d, core::Layout layout = core::Layout::Rgba, core::Colours colours = {}) { lent_.push_back(std::make_unique<Lent>(Lent{p, std::move(d), layout, colours})); }
    // Lends no more of this one.
    void stop(std::uint64_t id) {
        for (auto& l : lent_)
            if (l->picture.id == id) l->stopped = true;
        tidy();
    }
    bool empty() const { return lent_.empty(); }
    int out() const { return out_; }

    std::optional<core::Piece> piece(std::size_t most) override {
        for (auto& l : lent_) {
            const std::uint32_t all = core::texels_down(l->picture, l->layout);
            if (l->stopped || l->cut == all) continue;
            const std::size_t row = core::row_bytes(l->picture, l->layout);
            const std::uint32_t rows = std::min(std::max(static_cast<std::uint32_t>(most / row), 1u), all - l->cut);
            const std::span<std::uint8_t> part(l->data.data() + l->cut * row, rows * row);
            const core::Rows r{l->picture, l->cut, rows, std::as_bytes(part), l->layout, l->colours};
            l->cut += rows;
            ++l->out;
            ++out_;
            if (careless_) std::fill(part.begin(), part.end(), std::uint8_t{0xEE});
            return std::optional<core::Piece>(std::in_place, *this, r);
        }
        return std::nullopt;
    }
    std::size_t waiting() const override {
        std::size_t n = 0;
        for (const auto& l : lent_) n += l->data.size();
        return n;
    }

private:
    struct Lent {
        core::Picture picture;
        Data data;
        core::Layout layout;
        core::Colours colours;
        std::uint32_t cut = 0, out = 0;
        bool stopped = false;
    };
    void placed(const core::Rows& r) override {
        --out_;
        for (auto& l : lent_)
            if (l->picture.id == r.picture.id) --l->out;
        tidy();
    }
    void tidy() {
        std::erase_if(lent_, [](const auto& l) {
            if (l->out || (!l->stopped && l->cut < core::texels_down(l->picture, l->layout))) return false;
            std::fill(l->data.begin(), l->data.end(), std::uint8_t{0xEE});
            return true;
        });
    }
    std::vector<std::unique_ptr<Lent>> lent_;
    int out_ = 0;
    bool careless_;
};

}  // namespace render::made_up
