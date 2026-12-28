// Textures for the bank's pictures, and pictures of what was drawn, by a thread that has an OpenGL context of its own.
//
// That thread makes the textures and sends the pixels a slice at a time, a few of them on their way at once, so that no picture, however
// large, holds up a frame. The frame thread must never ask OpenGL for an answer: the driver works on a thread of its own, and whoever asks
// waits until that has got past the last swap of buffers, up to a whole refresh.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/scene.h"
#include "stage/gl.h"

namespace render {

// First in, first out, and no new memory once it has grown as far as it needs.
template <class T>
class Queue {
public:
    std::size_t size() const { return count_; }
    bool empty() const { return !count_; }
    T& front() { return *slots_[at_]; }
    template <class... From>
    void push(From&&... from) {
        if (count_ == slots_.size()) grow();
        slots_[(at_ + count_++) % slots_.size()].emplace(std::forward<From>(from)...);
    }
    void pop() {
        slots_[at_].reset();
        at_ = (at_ + 1) % slots_.size();
        --count_;
    }

private:
    void grow() {
        std::vector<std::optional<T>> more(slots_.empty() ? 16 : slots_.size() * 2);
        for (std::size_t i = 0; i < count_; ++i) more[i].emplace(std::move(*slots_[(at_ + i) % slots_.size()]));
        slots_.swap(more);
        at_ = 0;
    }
    std::vector<std::optional<T>> slots_;
    std::size_t at_ = 0, count_ = 0;
};

class Pictures {
public:
    struct Texture {
        std::uint64_t id;
        // 0 until the first slice has arrived.
        GLuint name = 0;
        core::Picture picture;
        core::Layout layout;
        core::Colours colours;
        // How many rows are there, and how many slices on their way.
        std::uint32_t rows = 0, flying = 0;
        // Dropped while something was on its way.
        bool dead = false;
        bool whole() const { return !dead && rows == core::texels_down(picture, layout); }
    };

    explicit Pictures(const stage::Gl& gl) : gl_(gl) {}
    // Gives back whatever was lent, so the lender has to outlive this.
    ~Pictures();
    // With the frame thread's context current. False if the driver has no second one.
    bool open();

    // Gives back what has been sent, and has more sent.
    void trade(core::Lender& lender);
    // Takes nothing new. True once everything is given back, which takes a frame or two.
    bool reclaim();
    // Frees a picture, there or not. One that nobody knows is no mistake.
    void drop(std::uint64_t id);
    void clear();
    const Texture* find(std::uint64_t id) const;
    // Of all textures.
    std::size_t bytes() const;

    // Has the texture, `width` by `height` in RGBA, made into a PNG for `got`, which is called on yet another thread. `after`: a mark that the
    // frame thread made after drawing into it, or null. An empty one if it could not be. One at a time: not while `busy`.
    void photograph(GLuint texture, std::uint32_t width, std::uint32_t height, void* after, std::function<void(std::string)> got);
    // The texture of the last one is still being read.
    bool busy() const { return busy_; }

private:
    struct Shot {
        std::uint32_t width = 0, height = 0;
        std::function<void(std::string)> got;
        std::vector<std::uint8_t> rgba;
    };
    struct Order {
        core::Rows rows;
        // For a photograph: from which texture, and after what.
        GLuint texture = 0;
        void* after = nullptr;
    };
    struct Answer {
        std::uint64_t id;
        GLuint name;
    };
    // On its way to or from the graphics card, there once that has passed `mark`.
    struct Afloat {
        std::uint64_t id;
        GLuint name;
        void* mark;
    };

    void fetch();
    void carry();
    void obey(const Order& o);
    void land();
    void* mark() const;
    bool passed(void* mark) const;
    void develop();

    const stage::Gl& gl_;
    stage::Second second_;
    // The frame thread's own.
    std::vector<Texture> live_;
    Queue<core::Piece> lent_;
    std::size_t out_ = 0;
    std::vector<Answer> taken_;

    // The sending thread's own.
    std::vector<Answer> begun_;
    Queue<Afloat> afloat_;
    std::size_t sent_ = 0;
    GLuint dock_ = 0, tray_ = 0;
    std::byte* memory_ = nullptr;

    std::mutex lock_;
    std::condition_variable news_, exposed_;
    Queue<Order> orders_;
    std::vector<Answer> answers_;
    Shot shot_;
    Queue<Shot> dark_;
    std::atomic<bool> busy_ = false;
    bool over_ = false;
    std::thread carrier_, developer_;
};

}  // namespace render
