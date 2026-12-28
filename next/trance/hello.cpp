// Not a player: the smallest program that touches everything the player will need from outside, to see what that costs.
// It opens a borderless OpenGL window, decodes the first frame of a tiny WebM with libvpx, draws it on one quad, and plays
// silence. It ends by itself; its exit code is 0 only if the frame came back from the graphics card.
#include <windows.h>

#include <audioclient.h>
#include <avrt.h>
#include <gl/GL.h>
#include <mmdeviceapi.h>
#include <vpx/vp8dx.h>
#include <vpx/vpx_decoder.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <span>
#include <thread>
#include <vector>

#include "tiny_webm.h"

namespace {

using Bytes = std::span<const std::uint8_t>;

// An EBML element: its id with the marker bits, and its body. Advances `at` past its head only.
struct Element {
    std::uint32_t id = 0;
    Bytes body;
};

bool number(Bytes in, std::size_t& at, bool keep_marker, std::uint64_t& out) {
    if (at >= in.size() || in[at] == 0) return false;
    int length = 1;
    while (!(in[at] & (0x80 >> (length - 1)))) ++length;
    if (at + length > in.size()) return false;
    out = keep_marker ? in[at] : in[at] & (0x7f >> (length - 1));
    for (int i = 1; i < length; ++i) out = out << 8 | in[at + i];
    at += length;
    return true;
}

bool element(Bytes in, std::size_t& at, Element& out) {
    std::uint64_t id = 0;
    std::uint64_t size = 0;
    if (!number(in, at, true, id) || !number(in, at, false, size)) return false;
    out.id = static_cast<std::uint32_t>(id);
    out.body = in.subspan(at, static_cast<std::size_t>(std::min<std::uint64_t>(size, in.size() - at)));
    return true;
}

struct Film {
    bool vp9 = false;
    Bytes frame;
};

void walk(Bytes in, Film& film) {
    std::size_t at = 0;
    Element e;
    while (film.frame.empty() && element(in, at, e)) {
        switch (e.id) {
        case 0x18538067:  // Segment
        case 0x1654AE6B:  // Tracks
        case 0xAE:        // TrackEntry
        case 0x1F43B675:  // Cluster
            walk(e.body, film);
            break;
        case 0x86:  // CodecID
            film.vp9 = e.body.size() >= 5 && e.body[4] == '9';
            break;
        case 0xA3:  // SimpleBlock: track, time, flags, data
            if (e.body.size() > 4) film.frame = e.body.subspan(4);
            break;
        default: break;
        }
        at += e.body.size();
    }
}

struct Picture {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

Picture decode(Bytes file) {
    Film film;
    walk(file, film);
    Picture out;
    vpx_codec_ctx_t codec{};
    vpx_codec_dec_cfg_t config{};
    config.threads = 2;
    if (film.frame.empty() || vpx_codec_dec_init(&codec, film.vp9 ? vpx_codec_vp9_dx() : vpx_codec_vp8_dx(), &config, 0)) return out;
    vpx_codec_iter_t next = nullptr;
    if (!vpx_codec_decode(&codec, film.frame.data(), static_cast<unsigned>(film.frame.size()), nullptr, 0)) {
        if (const vpx_image_t* image = vpx_codec_get_frame(&codec, &next)) {
            out.width = static_cast<int>(image->d_w);
            out.height = static_cast<int>(image->d_h);
            for (int y = 0; y < out.height; ++y) {
                for (int x = 0; x < out.width; ++x) {
                    const double l = 1.164 * (image->planes[0][y * image->stride[0] + x] - 16);
                    const double u = image->planes[1][(y / 2) * image->stride[1] + x / 2] - 128.0;
                    const double v = image->planes[2][(y / 2) * image->stride[2] + x / 2] - 128.0;
                    for (double c : {l + 1.596 * v, l - 0.392 * u - 0.813 * v, l + 2.017 * u, 255.0})
                        out.rgba.push_back(static_cast<std::uint8_t>(std::clamp(c, 0.0, 255.0)));
                }
            }
        }
    }
    vpx_codec_destroy(&codec);
    return out;
}

template <class T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T* operator->() const { return p; }
    void** out() { return reinterpret_cast<void**>(&p); }
};

// Silence, until `stop`. Counts the periods that the device asked for.
void sound(const std::atomic<bool>& stop, std::atomic<int>& periods) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    [&] {
        Com<IMMDeviceEnumerator> devices;
        Com<IMMDevice> device;
        Com<IAudioClient> client;
        Com<IAudioRenderClient> render;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), devices.out()))) return;
        if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device.p))) return;
        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.out()))) return;
        const WAVEFORMATEX format{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000 * 8, 8, 32, 0};
        const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 400000, 0, &format, nullptr))) return;
        const HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        UINT32 room = 0;
        if (wake && SUCCEEDED(client->SetEventHandle(wake)) && SUCCEEDED(client->GetBufferSize(&room)) &&
            SUCCEEDED(client->GetService(__uuidof(IAudioRenderClient), render.out()))) {
            DWORD task = 0;
            const HANDLE boost = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
            client->Start();
            while (!stop && WaitForSingleObject(wake, 1000) == WAIT_OBJECT_0) {
                UINT32 queued = 0;
                BYTE* to = nullptr;
                if (FAILED(client->GetCurrentPadding(&queued)) || FAILED(render->GetBuffer(room - queued, &to))) break;
                render->ReleaseBuffer(room - queued, AUDCLNT_BUFFERFLAGS_SILENT);
                ++periods;
            }
            client->Stop();
            if (boost) AvRevertMmThreadCharacteristics(boost);
        }
        if (wake) CloseHandle(wake);
    }();
    CoUninitialize();
}

LRESULT CALLBACK on_message(HWND window, UINT message, WPARAM w, LPARAM l) { return DefWindowProcW(window, message, w, l); }

template <class F>
F gl(const char* name) {
    return reinterpret_cast<F>(reinterpret_cast<void*>(wglGetProcAddress(name)));
}

constexpr GLenum FRAGMENT = 0x8B30;
constexpr GLenum VERTEX = 0x8B31;
constexpr GLint EDGE = 0x812F;

const char* const VERTEX_TEXT =
    "#version 130\nout vec2 at;void main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1);at=vec2(p.x,1.-p.y);gl_Position=vec4(p*2.-1.,0,1);}";
const char* const FRAGMENT_TEXT = "#version 130\nin vec2 at;out vec4 c;uniform sampler2D t;void main(){c=texture(t,at);}";

// Draws `picture` over the window some times. True if its middle pixel is in the middle of the window.
bool show(HWND window, const Picture& picture) {
    const auto create_shader = gl<GLuint(APIENTRY*)(GLenum)>("glCreateShader");
    const auto shader_source = gl<void(APIENTRY*)(GLuint, GLsizei, const char* const*, const GLint*)>("glShaderSource");
    const auto compile = gl<void(APIENTRY*)(GLuint)>("glCompileShader");
    const auto create_program = gl<GLuint(APIENTRY*)()>("glCreateProgram");
    const auto attach = gl<void(APIENTRY*)(GLuint, GLuint)>("glAttachShader");
    const auto link = gl<void(APIENTRY*)(GLuint)>("glLinkProgram");
    const auto use = gl<void(APIENTRY*)(GLuint)>("glUseProgram");
    if (!create_shader || !shader_source || !compile || !create_program || !attach || !link || !use) return false;
    const GLuint program = create_program();
    for (const auto& [kind, text] : {std::pair{VERTEX, VERTEX_TEXT}, std::pair{FRAGMENT, FRAGMENT_TEXT}}) {
        const GLuint shader = create_shader(kind);
        shader_source(shader, 1, &text, nullptr);
        compile(shader);
        attach(program, shader);
    }
    link(program);
    use(program);
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    for (GLenum filter : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, filter, GL_NEAREST);
    for (GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, wrap, EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, picture.width, picture.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, picture.rgba.data());
    RECT area{};
    GetClientRect(window, &area);
    glViewport(0, 0, area.right, area.bottom);
    const HDC dc = GetDC(window);
    std::uint8_t seen[4]{};
    // Off any edge between two pixels of the picture.
    const int x = picture.width / 2;
    const int y = picture.height / 2;
    const auto inside = [](int i, int n, LONG size) { return static_cast<int>((i + 0.5) * size / n); };
    for (int i = 0; i < 30; ++i) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glReadPixels(inside(x, picture.width, area.right), area.bottom - 1 - inside(y, picture.height, area.bottom), 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, seen);
        SwapBuffers(dc);
    }
    ReleaseDC(window, dc);
    return std::equal(seen, seen + 3, picture.rgba.data() + (static_cast<std::size_t>(y) * picture.width + x) * 4);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE self, HINSTANCE, wchar_t*, int) {
    const Picture picture = decode(tiny_webm);
    if (picture.rgba.empty()) return 1;
    std::atomic<bool> stop = false;
    std::atomic<int> periods = 0;
    std::thread player([&] { sound(stop, periods); });

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW kind{};
    kind.style = CS_OWNDC;
    kind.lpfnWndProc = on_message;
    kind.hInstance = self;
    kind.lpszClassName = L"trance_hello";
    RegisterClassW(&kind);
    const HWND window = CreateWindowExW(WS_EX_NOACTIVATE, kind.lpszClassName, L"trance", WS_POPUP | WS_VISIBLE, 0, 0, 640, 360, nullptr, nullptr, self, nullptr);
    int result = 2;
    if (window) {
        PIXELFORMATDESCRIPTOR format{sizeof format, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32};
        const HDC dc = GetDC(window);
        SetPixelFormat(dc, ChoosePixelFormat(dc, &format), &format);
        const HGLRC context = wglCreateContext(dc);
        if (context && wglMakeCurrent(dc, context)) result = show(window, picture) ? 0 : 3;
        wglMakeCurrent(nullptr, nullptr);
        if (context) wglDeleteContext(context);
        ReleaseDC(window, dc);
        DestroyWindow(window);
    }
    stop = true;
    player.join();
    // A computer without a sound device still passes the rest.
    return result == 0 && periods == 0 ? 4 : result;
}
