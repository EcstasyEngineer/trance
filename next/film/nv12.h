// Turns drawn pictures into what the encoder takes, on the graphics card, and brings them back without waiting for each: BT.709 in limited
// range, chroma level with the left pixel of each pair. Only 1.5 bytes a pixel come back in place of 4, and the processor converts nothing.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace film {

class Planes {
public:
    // For pictures of this size, in the OpenGL context that is current now and has to be for every call. Null, and why. An odd size is made
    // even by repeating the last column or row.
    static std::unique_ptr<Planes> open(std::uint32_t width, std::uint32_t height, std::string& why);
    ~Planes();
    Planes(const Planes&) = delete;
    Planes& operator=(const Planes&) = delete;

    std::uint32_t width() const { return width_; }
    std::uint32_t height() const { return height_; }

    // A picture that was drawn into `texture`, which is as large as the pictures are, with OpenGL's first row at the bottom. The texture can
    // be drawn into again at once. Changes the program, vertex array, framebuffer, viewport, blending and the texture bound at unit 0. There
    // must be room: `under_way() < DEPTH`.
    void put(unsigned texture);
    // Gives the oldest that was put to `take`, waiting until it is there: rows `stride` bytes apart. False if the driver failed.
    bool take(const std::function<bool(std::span<const std::uint8_t> nv12, std::size_t stride)>& got);
    std::size_t under_way() const { return count_; }
    static constexpr std::size_t DEPTH = 3;

private:
    struct Gl;
    Planes(std::uint32_t width, std::uint32_t height);
    bool build(std::string& why);

    std::unique_ptr<Gl> gl_;
    std::uint32_t across_, down_, width_, height_;
    unsigned program_ = 0, array_ = 0, target_ = 0, framebuffer_ = 0;
    unsigned buffers_[DEPTH] = {};
    std::size_t first_ = 0, count_ = 0;
};

}  // namespace film
