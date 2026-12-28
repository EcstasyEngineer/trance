// As much of OpenXR 1.0 and its loader's interface as is used here, laid out as the headers of Khronos have it. The sizes below come from those.
#pragma once

#include <windows.h>

#include <cstdint>

namespace xr {

using Result = std::int32_t;
using Handle = std::uint64_t;
// The bases of `Info`: what kind of structure it is, and a chain of others.
struct Info {
    std::int32_t kind;
    const void* next = nullptr;
};

// SteamVR from before 1.1 refuses the newer one, and nothing here needs it.
inline constexpr std::uint64_t API_VERSION = 1ull << 48 | 60;
inline constexpr Result EVENT_UNAVAILABLE = 4, TIMEOUT_EXPIRED = 1, FORM_FACTOR_UNAVAILABLE = -35;
inline constexpr std::int32_t STEREO = 2;

struct ExtensionProperties : Info {
    char name[128];
    std::uint32_t version;
};
struct InstanceCreateInfo : Info {
    std::uint64_t flags = 0;
    char app_name[128] = "trance";
    std::uint32_t app_version = 1;
    char engine_name[128] = "";
    std::uint32_t engine_version = 0;
    std::uint64_t api_version = API_VERSION;
    std::uint32_t layer_count = 0;
    const char* const* layers = nullptr;
    std::uint32_t extension_count = 0;
    const char* const* extensions = nullptr;
};
struct SystemGetInfo : Info {
    std::int32_t form_factor;
};
struct GraphicsRequirements : Info {
    std::uint64_t least, most;
};
struct GraphicsBinding : Info {
    HDC dc;
    HGLRC rc;
};
struct SessionCreateInfo : Info {
    std::uint64_t flags;
    std::uint64_t system;
};
struct Pose {
    float qx = 0, qy = 0, qz = 0, qw = 1, x = 0, y = 0, z = 0;
};
struct SpaceCreateInfo : Info {
    std::int32_t space;
    Pose pose;
};
struct View : Info {
    std::uint32_t width, most_width, height, most_height, samples, most_samples;
};
struct SwapchainCreateInfo : Info {
    std::uint64_t flags, usage;
    std::int64_t format;
    std::uint32_t samples, width, height, faces, array_size, mips;
};
struct SwapchainImage : Info {
    std::uint32_t texture;
};
struct ImageWaitInfo : Info {
    std::int64_t timeout;
};
struct SessionBeginInfo : Info {
    std::int32_t views;
};
struct FrameState : Info {
    std::int64_t display_time, period;
    std::uint32_t should_render;
};
struct FrameEndInfo : Info {
    std::int64_t display_time;
    std::int32_t blend;
    std::uint32_t layer_count;
    const void* const* layers;
};
struct SubImage {
    Handle swapchain;
    std::int32_t x, y, width, height;
    std::uint32_t array_index;
};
struct Quad : Info {
    std::uint64_t flags;
    Handle space;
    std::int32_t eye;
    SubImage image;
    Pose pose;
    float size_x, size_y;
};
// With what a change of the session's state says laid over its start: nothing else is read of any event.
struct Event : Info {
    Handle session;
    std::int32_t state;
    std::int64_t time;
    std::uint8_t rest[3976];
};
static_assert(sizeof(ExtensionProperties) == 152 && sizeof(InstanceCreateInfo) == 328 && sizeof(SystemGetInfo) == 24 && sizeof(GraphicsRequirements) == 32);
static_assert(sizeof(GraphicsBinding) == 32 && sizeof(SessionCreateInfo) == 32 && sizeof(SpaceCreateInfo) == 48 && sizeof(View) == 40 && sizeof(SwapchainCreateInfo) == 64);
static_assert(sizeof(SwapchainImage) == 24 && sizeof(ImageWaitInfo) == 24 && sizeof(SessionBeginInfo) == 24 && sizeof(FrameState) == 40 && sizeof(FrameEndInfo) == 40);
static_assert(sizeof(Quad) == 112 && sizeof(Event) == 4016);

using Function = void(__stdcall*)();
using GetProc = Result(__stdcall*)(Handle instance, const char* name, Function* function);

// XrNegotiateLoaderInfo and XrNegotiateRuntimeRequest.
struct LoaderInfo {
    std::int32_t kind = 1;
    std::uint32_t version = 1;
    std::size_t size = sizeof(LoaderInfo);
    std::uint32_t least_interface = 1, most_interface = 1;
    std::uint64_t least_api = 1ull << 48, most_api = 1ull << 48 | 0x3FFull << 32 | 0xFFF;
};
struct RuntimeRequest {
    std::int32_t kind = 3;
    std::uint32_t version = 1;
    std::size_t size = sizeof(RuntimeRequest);
    std::uint32_t interface_version = 0;
    std::uint64_t api = 0;
    GetProc get_proc = nullptr;
};
static_assert(sizeof(LoaderInfo) == 40 && sizeof(RuntimeRequest) == 40);
using Negotiate = Result(__stdcall*)(const LoaderInfo*, RuntimeRequest*);

// The functions of an instance that a session needs: their names without `xr`, and what they take.
#define XR_FUNCTIONS(X)                                                                                  \
    X(GetOpenGLGraphicsRequirementsKHR, (Handle, std::uint64_t, GraphicsRequirements*))                  \
    X(PollEvent, (Handle, Event*))                                                                       \
    X(CreateSession, (Handle, const SessionCreateInfo*, Handle*))                                        \
    X(DestroySession, (Handle))                                                                          \
    X(BeginSession, (Handle, const SessionBeginInfo*))                                                   \
    X(EndSession, (Handle))                                                                              \
    X(CreateReferenceSpace, (Handle, const SpaceCreateInfo*, Handle*))                                   \
    X(DestroySpace, (Handle))                                                                            \
    X(EnumerateViewConfigurationViews, (Handle, std::uint64_t, std::int32_t, std::uint32_t, std::uint32_t*, View*))             \
    X(EnumerateEnvironmentBlendModes, (Handle, std::uint64_t, std::int32_t, std::uint32_t, std::uint32_t*, std::int32_t*))      \
    X(EnumerateSwapchainFormats, (Handle, std::uint32_t, std::uint32_t*, std::int64_t*))                 \
    X(CreateSwapchain, (Handle, const SwapchainCreateInfo*, Handle*))                                    \
    X(DestroySwapchain, (Handle))                                                                        \
    X(EnumerateSwapchainImages, (Handle, std::uint32_t, std::uint32_t*, SwapchainImage*))                \
    X(AcquireSwapchainImage, (Handle, const Info*, std::uint32_t*))                                      \
    X(WaitSwapchainImage, (Handle, const ImageWaitInfo*))                                                \
    X(ReleaseSwapchainImage, (Handle, const Info*))                                                      \
    X(WaitFrame, (Handle, const Info*, FrameState*))                                                     \
    X(BeginFrame, (Handle, const Info*))                                                                 \
    X(EndFrame, (Handle, const FrameEndInfo*))

}  // namespace xr
