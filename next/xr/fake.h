// For tests: a runtime without a headset, which counts every breach of the order in which OpenXR wants to be called.
#pragma once

#include <atomic>
#include <cstring>
#include <deque>
#include <string>
#include <string_view>

#include "stage/gl.h"
#include "xr/headset.h"

namespace xr {

struct Fake {
    // The function that fails from its `after`th call on, with `code`; `xrAcquireSwapchainImage` and so on.
    std::string fail;
    int after = 0;
    Result code = -2;
    std::atomic<int> violations = 0, instances = 0, made = 0, sessions = 0, spaces = 0, swapchains = 0;
    std::uint64_t least = 4ull << 48;
    bool opengl = true, no_images = false, unwanted = false, stuck = false;
    // Asking for the headset waits for this.
    HANDLE gate = nullptr;
    // States of the session to tell; 0 is an event that nobody handles, -1 that the instance is lost.
    std::deque<std::int32_t> events;
    bool asked = false, ready = false, stopping = false, running = false, waited = false, open = false;
    // For each eye: 0 free, 1 acquired, 2 waited for.
    int hold[2] = {};
    bool released[2] = {};
    GLuint textures[6] = {};
    int frames = 0, ended = 0, layers = 0;

    void expect(bool good) { violations += !good; }
    bool allow(const char* call) {
        if (fail != call) return true;
        return after-- > 0;
    }
    bool clean() const { return !violations && !instances && !sessions && !spaces && !swapchains; }
};
inline Fake* fake = nullptr;

namespace pretend {

constexpr Handle INSTANCE = 0x100, SESSION = 0x101, SPACE = 0x102, CHAIN = 0x104;
inline bool number_two(std::uint32_t capacity, std::uint32_t* n, std::uint32_t have) {
    *n = have;
    return capacity >= have;
}
#define FAKE(name) if (!fake->allow("xr" #name)) return fake->code

inline Result __stdcall EnumerateInstanceExtensionProperties(const char*, std::uint32_t room, std::uint32_t* n, ExtensionProperties* out) {
    FAKE(EnumerateInstanceExtensionProperties);
    if (number_two(room, n, 2)) {
        for (int i = 0; i < 2; ++i) fake->expect(out[i].kind == 2);
        std::strcpy(out[0].name, "XR_KHR_something");
        std::strcpy(out[1].name, fake->opengl ? "XR_KHR_opengl_enable" : "XR_KHR_opengl_enable2");
    }
    return 0;
}
inline Result __stdcall CreateInstance(const InstanceCreateInfo* i, Handle* out) {
    fake->expect(i->kind == 3 && i->api_version == API_VERSION && i->extension_count == 1 && !std::strcmp(i->extensions[0], "XR_KHR_opengl_enable") && !std::strcmp(i->app_name, "trance"));
    FAKE(CreateInstance);
    ++fake->instances;
    ++fake->made;
    *out = INSTANCE;
    return 0;
}
inline Result __stdcall DestroyInstance(Handle h) {
    fake->expect(h == INSTANCE && !fake->sessions);
    --fake->instances;
    return 0;
}
inline Result __stdcall GetSystem(Handle h, const SystemGetInfo* i, std::uint64_t* out) {
    if (fake->gate) WaitForSingleObject(fake->gate, 20'000);
    fake->expect(h == INSTANCE && i->kind == 4 && i->form_factor == 1);
    FAKE(GetSystem);
    *out = 77;
    return 0;
}
inline Result __stdcall GetOpenGLGraphicsRequirementsKHR(Handle, std::uint64_t system, GraphicsRequirements* out) {
    fake->expect(system == 77 && out->kind == 1000023005);
    FAKE(GetOpenGLGraphicsRequirementsKHR);
    out->least = fake->least;
    fake->asked = true;
    return 0;
}
inline Result __stdcall PollEvent(Handle, Event* e) {
    fake->expect(e->kind == 16);
    FAKE(PollEvent);
    if (fake->events.empty()) return EVENT_UNAVAILABLE;
    const std::int32_t s = fake->events.front();
    fake->events.pop_front();
    e->kind = s < 0 ? 17 : s ? 18 : 99;
    e->state = s;
    if (s == 2) fake->ready = true;
    if (s == 6) fake->stopping = true;
    return 0;
}
inline Result __stdcall CreateSession(Handle, const SessionCreateInfo* i, Handle* out) {
    const auto* const b = static_cast<const GraphicsBinding*>(i->next);
    fake->expect(fake->asked && i->kind == 8 && i->system == 77 && b->kind == 1000023000 && b->dc && b->rc);
    FAKE(CreateSession);
    ++fake->sessions;
    *out = SESSION;
    return 0;
}
inline Result __stdcall DestroySession(Handle h) {
    fake->expect(h == SESSION && !fake->spaces && !fake->swapchains);
    --fake->sessions;
    return 0;
}
inline Result __stdcall BeginSession(Handle, const SessionBeginInfo* i) {
    fake->expect(fake->ready && !fake->running && i->kind == 10 && i->views == STEREO);
    FAKE(BeginSession);
    fake->ready = false;
    fake->running = true;
    return 0;
}
inline Result __stdcall EndSession(Handle) {
    fake->expect(fake->running && fake->stopping);
    FAKE(EndSession);
    fake->running = fake->stopping = false;
    return 0;
}
inline Result __stdcall CreateReferenceSpace(Handle, const SpaceCreateInfo* i, Handle* out) {
    fake->expect(i->kind == 37 && i->space == 1 && i->pose.qw == 1);
    FAKE(CreateReferenceSpace);
    ++fake->spaces;
    *out = SPACE;
    return 0;
}
inline Result __stdcall DestroySpace(Handle) { return --fake->spaces, 0; }
inline Result __stdcall EnumerateViewConfigurationViews(Handle, std::uint64_t, std::int32_t, std::uint32_t room, std::uint32_t* n, View* out) {
    FAKE(EnumerateViewConfigurationViews);
    if (number_two(room, n, 2))
        for (int i = 0; i < 2; ++i) out[i].width = 160, out[i].height = 120;
    return 0;
}
inline Result __stdcall EnumerateEnvironmentBlendModes(Handle, std::uint64_t, std::int32_t, std::uint32_t room, std::uint32_t* n, std::int32_t* out) {
    FAKE(EnumerateEnvironmentBlendModes);
    if (number_two(room, n, 2)) out[0] = 3, out[1] = 1;
    return 0;
}
inline Result __stdcall EnumerateSwapchainFormats(Handle, std::uint32_t room, std::uint32_t* n, std::int64_t* out) {
    FAKE(EnumerateSwapchainFormats);
    if (number_two(room, n, 2)) out[0] = 0x8058, out[1] = 0x8C43;
    return 0;
}
inline Result __stdcall CreateSwapchain(Handle, const SwapchainCreateInfo* i, Handle* out) {
    fake->expect(i->kind == 9 && i->usage == 0x21 && i->format == 0x8C43 && i->width == 160 && i->height == 120 && i->samples == 1 && i->faces == 1 && i->array_size == 1 && i->mips == 1);
    FAKE(CreateSwapchain);
    *out = CHAIN + static_cast<Handle>(fake->swapchains++);
    return 0;
}
inline Result __stdcall DestroySwapchain(Handle) { return --fake->swapchains, 0; }
inline Result __stdcall EnumerateSwapchainImages(Handle h, std::uint32_t room, std::uint32_t* n, SwapchainImage* out) {
    FAKE(EnumerateSwapchainImages);
    if (number_two(room, n, 3))
        for (std::size_t i = 0; i < 3; ++i) {
            fake->expect(out[i].kind == 1000023004);
            out[i].texture = fake->no_images ? 0 : fake->textures[(h - CHAIN) * 3 + i];
        }
    return 0;
}
inline Result __stdcall AcquireSwapchainImage(Handle h, const Info* i, std::uint32_t* out) {
    fake->expect(fake->open && !fake->hold[h - CHAIN] && i->kind == 55);
    FAKE(AcquireSwapchainImage);
    fake->hold[h - CHAIN] = 1;
    *out = static_cast<std::uint32_t>(fake->frames % 3);
    return 0;
}
inline Result __stdcall WaitSwapchainImage(Handle h, const ImageWaitInfo* i) {
    fake->expect(fake->hold[h - CHAIN] == 1 && i->kind == 56 && i->timeout > 0);
    FAKE(WaitSwapchainImage);
    if (fake->stuck) return TIMEOUT_EXPIRED;
    fake->hold[h - CHAIN] = 2;
    return 0;
}
inline Result __stdcall ReleaseSwapchainImage(Handle h, const Info* i) {
    fake->expect(fake->hold[h - CHAIN] == 2 && i->kind == 57);
    FAKE(ReleaseSwapchainImage);
    fake->hold[h - CHAIN] = 0;
    fake->released[h - CHAIN] = true;
    return 0;
}
inline Result __stdcall WaitFrame(Handle, const Info* i, FrameState* out) {
    fake->expect(fake->running && !fake->waited && i->kind == 33 && out->kind == 44);
    FAKE(WaitFrame);
    ++fake->frames;
    fake->waited = true;
    out->display_time = fake->frames * 100;
    out->period = 100;
    out->should_render = !fake->unwanted;
    return 0;
}
inline Result __stdcall BeginFrame(Handle, const Info* i) {
    fake->expect(fake->waited && !fake->open && i->kind == 46);
    fake->waited = false;
    FAKE(BeginFrame);
    fake->open = true;
    // Thrown away: that is a success.
    return 9;
}
inline Result __stdcall EndFrame(Handle, const FrameEndInfo* i) {
    fake->expect(fake->open && i->kind == 12 && i->display_time == fake->frames * 100 && i->blend == 3);
    fake->open = false;
    fake->layers = 0;
    FAKE(EndFrame);
    ++fake->ended;
    fake->layers = static_cast<int>(i->layer_count);
    for (std::uint32_t k = 0; k < i->layer_count; ++k) {
        const Quad& q = *static_cast<const Quad*>(i->layers[k]);
        fake->expect(q.kind == 36 && q.space == SPACE && q.eye == static_cast<std::int32_t>(k) + 1 && q.image.swapchain == CHAIN + k && fake->released[k] && q.image.width == 160 && q.image.height == 120);
        fake->expect(q.pose.qw == 1 && q.pose.z == -1 && q.size_x == 2 && q.size_y == 1.5f);
    }
    return 0;
}
#undef FAKE

inline Result __stdcall get_proc(Handle instance, const char* name, Function* out) {
    *out = nullptr;
    if (fake->fail == std::string("lookup of ") + name) return -7;
#define FAKE_GIVE(function, takes) \
    if (!std::strcmp(name, "xr" #function)) *out = reinterpret_cast<Function>(static_cast<Result(__stdcall*) takes>(function));
    XR_FUNCTIONS(FAKE_GIVE)
#undef FAKE_GIVE
    if (*out) fake->expect(instance == INSTANCE);
    if (!std::strcmp(name, "xrEnumerateInstanceExtensionProperties")) *out = reinterpret_cast<Function>(EnumerateInstanceExtensionProperties);
    if (!std::strcmp(name, "xrCreateInstance")) *out = reinterpret_cast<Function>(CreateInstance);
    if (!std::strcmp(name, "xrDestroyInstance")) *out = reinterpret_cast<Function>(DestroyInstance);
    if (!std::strcmp(name, "xrGetSystem")) *out = reinterpret_cast<Function>(GetSystem);
    return *out ? 0 : -7;
}
inline Result __stdcall negotiate(const LoaderInfo* us, RuntimeRequest* them) {
    fake->expect(us->kind == 1 && us->version == 1 && us->size == 40 && us->least_interface == 1 && us->least_api == 1ull << 48 && them->kind == 3 && them->size == 40);
    if (fake->fail == "negotiate") return -38;
    them->interface_version = fake->fail == "interface" ? 2 : 1;
    them->api = (fake->fail == "next major" ? 2ull : fake->fail == "no version" ? 0ull : 1ull) << 48;
    them->get_proc = fake->fail == "no address" ? nullptr : get_proc;
    return 0;
}

}  // namespace pretend

inline Finding look_at_fake(Finding kept) { return ask({0, pretend::get_proc, nullptr}, std::move(kept)); }

}  // namespace xr
