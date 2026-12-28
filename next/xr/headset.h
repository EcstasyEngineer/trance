// The show in a headset, through OpenXR. Looks for one in the background, takes it on, feeds it, and lets go of it at any failure. Without a
// headset, or any software for one, it is only silent.
//
//     xr::Headset headset;
//     // in each frame, with the window's OpenGL context current:
//     headset.update(core::now_ns());
//     screen.pace_externally(headset.paces());
//     if (nothing moves) { if (!headset.idle(true)) sleep; }
//     else {
//         headset.render([&](GLuint framebuffer, float eye) { renderer.draw(frame, {framebuffer, headset.width(), headset.height(), eye}); });
//         if (headset.desktop_due()) draw the window
//     }
//
// It has to go before the window does.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "stage/gl.h"
#include "xr/search.h"

namespace xr {

// The picture hangs 1 m ahead and is 2 m wide: about 90 degrees across, which fills most of a Quest 3 or a Vive without reaching the distorted
// edge of the lens.
inline constexpr float QUAD_DISTANCE = 1.0f, QUAD_WIDTH = 2.0f;
// How far an eye is to the side, for the renderer, whose far plane is at 129: as with a real screen there and eyes 64 mm apart.
inline constexpr float EYE_OFFSET = 129.0f * 0.032f / (QUAD_WIDTH / 2 / QUAD_DISTANCE);

struct Status {
    enum Kind {
        // No headset, no software for one, or it is not running. Normal, and not worth a word.
        None,
        // Connected, and not worn or not showing this.
        Ready,
        Showing,
        // One that was showing failed. Stays until one is there again.
        Stopped
    } kind = None;
    std::string reason;
    bool operator==(const Status&) const = default;
};

// How often the desktop may draw while a headset shows: every `every`th of its frames. One that came late halves that, down to an eighth. A
// calm stretch doubles it again, and each new loss makes that stretch longer, so a computer that cannot do both does not keep trying.
struct Share {
    std::uint32_t every = 1, count = 0, calm = 0, patience = 1;
    std::int64_t shown = 0;
    // A frame of the headset, on the lens at `at`, with `period` between two.
    void frame(std::int64_t at, std::int64_t period);
    bool due() const { return !count; }
};

class Headset {
public:
    explicit Headset(Search::Way way = look_around) : search_(way) {}
    // With the window's OpenGL context current. Takes at most two seconds more than the runtime's own calls for the session.
    ~Headset() { detach(0); }
    Headset(const Headset&) = delete;
    Headset& operator=(const Headset&) = delete;

    // Once a frame, with the window's OpenGL context current. The one step that can hold up a frame is taking on a headset that was just
    // found, because OpenXR wants that done where the context is.
    void update(std::uint64_t now);

    // Draws a frame: `draw` is called once for each eye, with its framebuffer and how far it is to the side. Nothing unless `paces`.
    void render(const std::function<void(GLuint framebuffer, float eye)>& draw);
    // For a frame in which nothing was drawn, since a running session is owed frames all the same. With `blank` the headset goes empty,
    // otherwise the last frame stays. False when the caller still has to keep the time.
    bool idle(bool blank);

    bool attached() const { return session_ || !fbos_.empty(); }
    // The headset sets the pace: `render` and `idle` wait for its next frame, so the window must not wait for anything.
    bool paces() const { return running_; }
    // Whether to draw the window too in this frame. Always, until the headset's frames come late; then less often.
    bool desktop_due() const { return !running_ || share_.due(); }
    // Pixels for each eye; 0 without a headset.
    std::uint32_t width() const { return attached() ? width_ : 0; }
    std::uint32_t height() const { return attached() ? height_ : 0; }
    Status status() const;
    // What the last look, or the last headset, came to, for somebody who asks why there is no picture. Not to be shown unasked.
    std::string why() const;

private:
    struct Functions {
#define XR_FIELD(name, takes) Result(__stdcall* name) takes = nullptr;
        XR_FUNCTIONS(XR_FIELD)
#undef XR_FIELD
    };
    struct Frame {
        std::int64_t time = 0;
        bool wanted = false, begun = false, paced = false;
    };

    bool attach(const Finding& f);
    void detach(std::uint64_t now);
    // Remembers the first thing that failed. That ends the session at the next `update`.
    bool ok(Result code, const char* call);
    void react(std::int32_t state);
    Frame begin();
    bool end(const Frame& f, bool show);
    bool draw_eyes(const std::function<void(GLuint, float)>& draw);

    Search search_;
    stage::Gl gl_;
    Functions xr_;
    Instance instance_;
    Handle session_ = 0, space_ = 0;
    std::array<Handle, 2> swapchains_{};
    // One for each image of the swapchains, those of the left eye first.
    std::vector<GLuint> fbos_;
    std::size_t right_ = 0;
    std::array<Quad, 2> quads_{};
    std::uint32_t width_ = 0, height_ = 0;
    std::int32_t blend_ = 1;
    // Between the begin and the end of the session; it has been once; and both swapchains have a picture that can be shown again.
    bool running_ = false, worked_ = false, has_picture_ = false;
    // Set by the first failure, after which nothing more is asked of the session. Its reason is empty when somebody chose to quit in the headset.
    std::optional<std::string> over_;
    std::optional<std::string> stopped_;
    std::string note_;
    Share share_;
};

// The version at the start of what OpenGL says of itself, as 4 and 6; 0 and 0 when there is none.
std::pair<int, int> gl_version(const char* text);
std::int64_t pick_format(const std::vector<std::int64_t>& formats);

}  // namespace xr
