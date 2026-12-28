// Still pictures and GIF: encoded bytes in, RGBA8 out, not premultiplied, top row first. No files are touched here.
//
// A picture is shown as far as it can be read. Checksums are not checked, a file cut short keeps what came before the cut, and one
// larger than the caller can use is shrunk while it is decoded. What a file claims about its size is held against the memory allowed
// before any is taken. blood/media is the reference.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace media {

using Bytes = std::span<const std::uint8_t>;

// No result has a longer side than this, or more pixels than 67 million, whatever the caller asks for.
inline constexpr std::uint32_t MAX_SIDE = 16384;

// Bytes that nothing has written yet, for what is about to be filled. A large one goes back to Windows as soon as it is let go.
class Buffer {
public:
    Buffer() = default;
    explicit Buffer(std::size_t size) : at_(size ? new std::uint8_t[size] : nullptr), size_(size) {}
    Buffer(Buffer&& other) noexcept : at_(std::move(other.at_)), size_(std::exchange(other.size_, 0)) {}
    Buffer& operator=(Buffer&& other) noexcept {
        at_ = std::move(other.at_);
        size_ = std::exchange(other.size_, 0);
        return *this;
    }

    std::uint8_t* data() { return at_.get(); }
    const std::uint8_t* data() const { return at_.get(); }
    std::size_t size() const { return size_; }
    operator Bytes() const { return {at_.get(), size_}; }
    bool empty() const { return size_ == 0; }
    std::uint8_t operator[](std::size_t i) const { return at_[i]; }
    void clear() { at_.reset(), size_ = 0; }
    // Exactly this large, and what was in it is lost if it was not. The old one goes before the new one comes.
    void hold(std::size_t size) {
        if (size_ == size) return;
        clear();
        *this = Buffer(size);
    }

private:
    std::unique_ptr<std::uint8_t[]> at_;
    std::size_t size_ = 0;
};

// `rgba` may be longer than width * height * 4.
struct Still {
    std::uint32_t width = 0, height = 0;
    Buffer rgba;
};

enum class Fault : std::uint8_t {
    // Not a JPEG, PNG, GIF, WebP or BMP.
    Unknown,
    // One of those, but nothing in it can be shown.
    Damaged,
    // Intact as far as can be told, in a variety nothing common writes.
    Unsupported,
    // Decoding it would take more memory than allowed.
    TooBig,
};

struct Error {
    Fault fault = Fault::Unknown;
    std::uint32_t width = 0, height = 0;
    // One line for a person, to follow the name of the file.
    std::string text() const;
};

// The longest side worth having of a picture this large.
using Side = std::function<std::uint32_t(std::uint32_t width, std::uint32_t height)>;

struct Wish {
    Side side = [](std::uint32_t, std::uint32_t) { return MAX_SIDE; };
    // A JPEG may come up to a quarter smaller than `side` where that saves work.
    bool loose = false;
    // Most bytes a decoder may take, its result included and the file not.
    std::size_t memory = std::size_t{1} << 30;
};

// Decodes JPEG, PNG, GIF, WebP and BMP by content, never by name; of an animation, the first frame. Turned upright if its EXIF data
// says it is not. Larger pictures than wished for are shrunk, and smaller ones left alone. The file's bytes are let go as soon as
// they are not needed any more.
std::optional<Still> load(Buffer file, const Wish& wish, Error& why);

// A PNG of a picture of the screen, `width * height * 4` bytes of RGBA8. Alpha is dropped.
std::vector<std::uint8_t> png(std::uint32_t width, std::uint32_t height, Bytes rgba);

// Puts exactly `len` bytes from `at` of a file into `to`, or says it cannot.
using Fetch = std::function<bool(std::uint64_t at, std::size_t len, std::uint8_t* to)>;

// A GIF, played one whole picture at a time. It keeps a stretch of the file and one picture, not every frame. As in browsers, the
// background colour is ignored: what no frame covers is transparent, and whatever can be read of a damaged file plays.
class Gif {
public:
    static std::optional<Gif> open(std::uint64_t size, const Wish& wish, const Fetch& fetch, Error& why);

    // Makes the next frame; false after the last one, until `reset`. Allocates nothing once its buffers have grown.
    bool next(const Fetch& fetch);
    void reset();

    std::uint32_t width() const { return out_w_; }
    std::uint32_t height() const { return out_h_; }
    // The picture after the last `next`.
    const std::uint8_t* rgba() const { return small_.empty() ? canvas_.data() : small_.data(); }
    // Seconds to show it; never zero.
    float delay() const { return delay_; }
    // It has at least about this many frames: all of a small file are counted before the first `next`, and the rest of a large one guessed.
    std::uint32_t about() const;

private:
    struct Rect { std::size_t x = 0, y = 0, w = 0, h = 0; };
    void load_frame(const Fetch& fetch);

    // The file from `base_` on; `size_` is that of all of it.
    std::vector<std::uint8_t> bytes_;
    std::uint64_t base_ = 0, size_ = 0, start_ = 0, at_ = 0;
    std::size_t width_ = 0, height_ = 0;
    std::uint32_t out_w_ = 0, out_h_ = 0;
    std::vector<std::uint8_t> palette_, saved_;
    Buffer canvas_, small_;
    std::vector<float> line_, sums_;
    std::vector<std::uint32_t> codes_;
    Rect last_;
    std::uint8_t dispose_ = 0;
    float delay_ = 0.1f;
};

// Whether a GIF has a second frame, without unpacking any.
bool gif_moves(Bytes file);

}  // namespace media
