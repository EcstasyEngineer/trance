#include "xr/headset.h"

#include <algorithm>

namespace xr {

namespace {

constexpr std::int64_t SRGB8_ALPHA8 = 0x8C43, RGBA8 = 0x8058;
constexpr std::uint32_t DESKTOP_AT_LEAST = 8, CALM_FRAMES = 900;
// An image is normally free at once. A second without one means that the runtime is stuck, and the desktop must go on.
constexpr std::int64_t IMAGE_WAIT = 1'000'000'000;
// No code that OpenXR has: an image that did not come in that time.
constexpr Result TIMED_OUT = -1000;
constexpr const char* GONE = "the headset or its software went away";

std::string number(std::int64_t n) { return std::to_string(n); }

}  // namespace

std::pair<int, int> gl_version(const char* s) {
    int part[2] = {};
    for (int i = 0; i < 2; ++i) {
        const char* const from = s;
        while (s && *s >= '0' && *s <= '9' && part[i] < 1000) part[i] = part[i] * 10 + *s++ - '0';
        if (!s || (!i && (s == from || *s++ != '.'))) return {0, 0};
    }
    return {part[0], part[1]};
}

// With sRGB the bytes that the shaders write go through as they are. Plain RGBA8 is taken for linear and encoded again, which washes the picture out.
std::int64_t pick_format(const std::vector<std::int64_t>& formats) {
    for (const std::int64_t f : {SRGB8_ALPHA8, RGBA8})
        if (std::find(formats.begin(), formats.end(), f) != formats.end()) return f;
    return formats[0];
}

void Share::frame(std::int64_t at, std::int64_t period) {
    const bool late = shown && period > 0 && at - shown > period + period / 2;
    shown = at;
    count = count + 1 >= every ? 0 : count + 1;
    if (late) {
        every = std::min(every * 2, DESKTOP_AT_LEAST);
        patience = std::min(patience * 2, 32u);
        calm = 0;
        // Not the frame after a late one, which is when it would hurt again.
        count = 1;
    } else if (every > 1 && ++calm >= CALM_FRAMES * patience) {
        every /= 2;
        calm = count = 0;
    }
}

void Headset::update(std::uint64_t now) {
    if (!attached()) {
        const auto found = search_.poll(now);
        if (!found) return;
        instance_ = found->instance;
        if (attach(*found)) {
            stopped_.reset();
        } else {
            worked_ = false;
            over_ = note_;
            detach(now);
        }
        return;
    }
    while (!over_) {
        Event e{{16}};
        const Result code = xr_.PollEvent(instance_.handle, &e);
        if (code == EVENT_UNAVAILABLE) return;
        // Without events nobody hears of the session any more, so this is as good as losing it.
        if (!ok(code, "xrPollEvent")) break;
        if (e.kind == 17) over_ = GONE;
        if (e.kind == 18) react(e.state);
    }
    detach(now);
}

void Headset::react(std::int32_t state) {
    switch (state) {
        case 2: {
            const SessionBeginInfo info{{10}, STEREO};
            running_ = ok(xr_.BeginSession(session_, &info), "xrBeginSession");
            worked_ = worked_ || running_;
            share_ = {};
            break;
        }
        case 6:
            // Taking the headset off sends this, and putting it on again a 2, so the session stays. Without this answer it is dead, and nothing
            // would ever say so.
            ok(xr_.EndSession(session_), "xrEndSession");
            running_ = false;
            break;
        case 7: over_ = GONE; break;
        // Somebody chose to quit in the headset, which is no failure.
        case 8: over_ = ""; break;
    }
}

bool Headset::ok(Result code, const char* call) {
    if (code >= 0) return true;
    // An instance or a session that is lost is how a runtime that was closed usually shows.
    if (!over_) over_ = code == -13 || code == -17 ? GONE : "the headset stopped taking pictures (" + std::string(call) + ", " + number(code) + ")";
    return false;
}

// Takes a headset on, with everything in the context that is current. What went wrong, or what it is like, is then in `note_`.
bool Headset::attach(const Finding& f) {
    const auto refuse = [&](std::string text) {
        note_ = std::move(text);
        return false;
    };
    const auto step = [&](Result code, const char* call) { return code >= 0 || refuse(std::string(call) + " failed (" + number(code) + ")"); };
#define XR_LOAD(name, takes)                                                                                                  \
    {                                                                                                                         \
        Function function = nullptr;                                                                                          \
        const Result code = instance_.get_proc(instance_.handle, "xr" #name, &function);                                      \
        if (code < 0 || !function) return refuse("xr" #name " is missing (" + number(code) + ")");                            \
        xr_.name = reinterpret_cast<Result(__stdcall*) takes>(function);                                                      \
    }
    XR_FUNCTIONS(XR_LOAD)
#undef XR_LOAD
    std::string why;
    if (!wglGetCurrentContext() || !gl_.load(why)) return refuse("there is no OpenGL window to show");

    // First, because a runtime may refuse a session until it has been asked.
    GraphicsRequirements range{{1000023005}};
    if (!step(xr_.GetOpenGLGraphicsRequirementsKHR(instance_.handle, f.system, &range), "xrGetOpenGLGraphicsRequirementsKHR")) return false;
    const auto [major, minor] = gl_version(reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    // More than it asks for is only untested.
    if ((static_cast<std::uint64_t>(major) << 48 | static_cast<std::uint64_t>(minor) << 32) < range.least)
        return refuse("it needs OpenGL " + number(static_cast<std::int64_t>(range.least >> 48)) + "." + number(range.least >> 32 & 0xFFFF) + " and this is " + number(major) + "." + number(minor));
    const GraphicsBinding binding{{1000023000}, wglGetCurrentDC(), wglGetCurrentContext()};
    const SessionCreateInfo session{{8, &binding}, 0, f.system};
    if (!step(xr_.CreateSession(instance_.handle, &session, &session_), "xrCreateSession")) return false;
    // The space of the head: what is placed in it goes with the head.
    const SpaceCreateInfo space{{37}, 1, {}};
    if (!step(xr_.CreateReferenceSpace(session_, &space, &space_), "xrCreateReferenceSpace")) return false;

    std::uint32_t n = 0;
    if (!step(xr_.EnumerateViewConfigurationViews(instance_.handle, f.system, STEREO, 0, &n, nullptr), "xrEnumerateViewConfigurationViews")) return false;
    std::vector<View> views(n, View{{41}});
    if (!step(xr_.EnumerateViewConfigurationViews(instance_.handle, f.system, STEREO, n, &n, views.data()), "xrEnumerateViewConfigurationViews")) return false;
    if (views.empty() || !views[0].width || !views[0].height) return refuse("it has no eyes");
    width_ = views[0].width;
    height_ = views[0].height;
    if (!step(xr_.EnumerateEnvironmentBlendModes(instance_.handle, f.system, STEREO, 0, &n, nullptr), "xrEnumerateEnvironmentBlendModes")) return false;
    std::vector<std::int32_t> blends(n, 1);
    if (!step(xr_.EnumerateEnvironmentBlendModes(instance_.handle, f.system, STEREO, n, &n, blends.data()), "xrEnumerateEnvironmentBlendModes")) return false;
    if (blends.empty()) return refuse("it has no way to blend");
    blend_ = blends[0];
    if (!step(xr_.EnumerateSwapchainFormats(session_, 0, &n, nullptr), "xrEnumerateSwapchainFormats")) return false;
    std::vector<std::int64_t> formats(n);
    if (!step(xr_.EnumerateSwapchainFormats(session_, n, &n, formats.data()), "xrEnumerateSwapchainFormats")) return false;
    if (formats.empty()) return refuse("it has no picture format");
    const std::int64_t format = pick_format(formats);

    for (std::size_t eye = 0; eye < 2; ++eye) {
        // To draw into and to sample from.
        const SwapchainCreateInfo info{{9}, 0, 0x21, format, 1, width_, height_, 1, 1, 1};
        if (!step(xr_.CreateSwapchain(session_, &info, &swapchains_[eye]), "xrCreateSwapchain")) return false;
        if (!step(xr_.EnumerateSwapchainImages(swapchains_[eye], 0, &n, nullptr), "xrEnumerateSwapchainImages")) return false;
        std::vector<SwapchainImage> images(n, SwapchainImage{{1000023004}});
        if (!step(xr_.EnumerateSwapchainImages(swapchains_[eye], n, &n, images.data()), "xrEnumerateSwapchainImages")) return false;
        if (eye) right_ = fbos_.size();
        for (const SwapchainImage& image : images) {
            GLuint id = 0;
            gl_.GenFramebuffers(1, &id);
            fbos_.push_back(id);
            gl_.BindFramebuffer(stage::FRAMEBUFFER, id);
            gl_.FramebufferTexture2D(stage::FRAMEBUFFER, stage::COLOR_ATTACHMENT0, GL_TEXTURE_2D, image.texture, 0);
            const bool good = gl_.CheckFramebufferStatus(stage::FRAMEBUFFER) == stage::FRAMEBUFFER_COMPLETE;
            gl_.BindFramebuffer(stage::FRAMEBUFFER, 0);
            if (!good) return refuse("its pictures cannot be drawn into");
        }
        // Both hang in the same place. What makes them deep is in the pictures.
        quads_[eye] = {{36}, 0, space_, static_cast<std::int32_t>(eye) + 1, {swapchains_[eye], 0, 0, static_cast<std::int32_t>(width_), static_cast<std::int32_t>(height_), 0},
                       Pose{.z = -QUAD_DISTANCE}, QUAD_WIDTH, QUAD_WIDTH * static_cast<float>(height_) / static_cast<float>(width_)};
    }
    note_ = number(width_) + "x" + number(height_) + " for each eye, format " + number(format);
    return true;
}

// Lets go of everything, also of what was only half made. The runtime itself is closed by the thread that looks, because that can take seconds.
void Headset::detach(std::uint64_t now) {
    if (!instance_.handle) return;
    const std::string why = over_.value_or("");
    if (worked_ && !why.empty()) stopped_ = why;
    note_ = why;
    if (!fbos_.empty()) gl_.DeleteFramebuffers(static_cast<GLsizei>(fbos_.size()), fbos_.data());
    fbos_.clear();
    // The textures are the runtime's and go with these.
    for (Handle& s : swapchains_)
        if (const Handle h = std::exchange(s, 0)) xr_.DestroySwapchain(h);
    if (const Handle h = std::exchange(space_, 0)) xr_.DestroySpace(h);
    if (const Handle h = std::exchange(session_, 0)) xr_.DestroySession(h);
    running_ = worked_ = has_picture_ = false;
    over_.reset();
    search_.retire(std::exchange(instance_, {}), now);
}

Status Headset::status() const {
    if (running_) return {Status::Showing, ""};
    if (attached()) return {Status::Ready, ""};
    return stopped_ ? Status{Status::Stopped, *stopped_} : Status{};
}

std::string Headset::why() const {
    const Look& last = search_.last();
    return attached() || last.answer == Look::Found || last.answer == Look::NotYet ? note_ : last.text();
}

// Waits for the moment at which the runtime wants the next frame, which is all that keeps the time while a session runs.
Headset::Frame Headset::begin() {
    Frame f;
    // The frame that failed may still be open, and `update` is about to end all this.
    if (over_) return f;
    const Info wait{33}, start{46};
    FrameState state{{44}};
    if (!ok(xr_.WaitFrame(session_, &wait, &state), "xrWaitFrame")) return f;
    f.paced = true;
    f.time = state.display_time;
    f.wanted = state.should_render == 1;
    share_.frame(state.display_time, state.period);
    f.begun = ok(xr_.BeginFrame(session_, &start), "xrBeginFrame");
    return f;
}

// A frame that was begun has to be ended. Without `show` the headset goes empty.
bool Headset::end(const Frame& f, bool show) {
    const void* const layers[] = {&quads_[0], &quads_[1]};
    const FrameEndInfo info{{12}, f.time, blend_, show ? 2u : 0u, show ? layers : nullptr};
    return ok(xr_.EndFrame(session_, &info), "xrEndFrame");
}

void Headset::render(const std::function<void(GLuint, float)>& draw) {
    if (!running_) return;
    const Frame f = begin();
    if (!f.begun) return;
    const bool drawn = f.wanted && draw_eyes(draw);
    // One that the runtime refused is not to be shown again.
    if (end(f, drawn) && drawn) has_picture_ = true;
}

bool Headset::idle(bool blank) {
    if (!running_) return false;
    const Frame f = begin();
    // Showing nothing between two frames of the show would flicker.
    if (f.begun) end(f, !blank && has_picture_ && f.wanted);
    return f.paced;
}

// False when either eye cannot be drawn, and then neither may be shown.
bool Headset::draw_eyes(const std::function<void(GLuint, float)>& draw) {
    std::size_t held = 0;
    for (std::size_t eye = 0; eye < 2; ++eye) {
        const Info acquire{55};
        std::uint32_t index = 0;
        // All that this can fail with speaks of a broken session, so trying again would leave a black headset that seems to work.
        if (!ok(xr_.AcquireSwapchainImage(swapchains_[eye], &acquire, &index), "xrAcquireSwapchainImage")) break;
        const ImageWaitInfo wait{{56}, IMAGE_WAIT};
        const Result code = xr_.WaitSwapchainImage(swapchains_[eye], &wait);
        // One that was not waited for to the end can never be given back. That the time is up is no failure to OpenXR.
        if (!ok(code == TIMEOUT_EXPIRED ? TIMED_OUT : code, "xrWaitSwapchainImage")) break;
        ++held;
        const std::size_t at = (eye ? right_ : 0) + index;
        if (at < fbos_.size()) draw(fbos_[at], eye ? EYE_OFFSET : -EYE_OFFSET);
        gl_.BindFramebuffer(stage::FRAMEBUFFER, 0);
    }
    bool ready = held == 2;
    for (std::size_t eye = 0; eye < held; ++eye) {
        const Info release{57};
        ready = ok(xr_.ReleaseSwapchainImage(swapchains_[eye], &release), "xrReleaseSwapchainImage") && ready;
    }
    return ready;
}

}  // namespace xr
