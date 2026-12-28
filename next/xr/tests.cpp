// Nothing here starts, asks or changes the headset software of this computer.
#include <cstdlib>
#include <new>

#include "core/random.h"
#include "json/check.h"
#include "stage/screen.h"
#include "xr/fake.h"

namespace {
thread_local bool counting = false;
std::size_t allocated = 0;
}  // namespace
void* operator new(std::size_t n) {
    if (counting) ++allocated;
    if (void* const p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace xr;
using std::string;

namespace {

stage::Screen& window() {
    static string why;
    static const auto s = stage::Screen::open(L"trance test", {.framed = std::pair(64, 64), .vsync = false, .unmapped = true}, why);
    return *s;
}

// A fake runtime, and pictures for it.
struct Stand {
    Fake f;
    Stand() {
        window();
        fake = &f;
        glGenTextures(6, f.textures);
        for (const GLuint t : f.textures) {
            glBindTexture(GL_TEXTURE_2D, t);
            glTexImage2D(GL_TEXTURE_2D, 0, 0x8C43, 160, 120, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    ~Stand() {
        CHECK(f.clean() && glGetError() == 0);
        glDeleteTextures(6, f.textures);
    }
};
// Looks until the headset is there, or the look has come to nothing.
void find(Headset& h, std::uint64_t now = 0) {
    h.update(now);
    for (int i = 0; i < 5000 && !h.attached() && h.why().empty(); ++i) {
        Sleep(1);
        h.update(now);
    }
}
// Until the runtime has been closed.
void settle() {
    for (int i = 0; i < 5000 && fake->instances; ++i) Sleep(1);
}
const auto nothing = [](GLuint, float) {};

TEST("a look finds the headset, and every other answer leaves nothing behind") {
    Stand s;
    {
        Search search(look_at_fake);
        std::optional<Finding> found;
        search.poll(0);
        search.wait();
        found = search.poll(0);
        CHECK(found && found->system == 77 && search.last().answer == Look::Found);
        search.retire(found->instance, 0);
        search.wait();
        CHECK(!search.poll(0) && s.f.clean());
    }
    struct Case {
        const char* fail;
        Result code;
        Look want;
    };
    for (const Case& c : {Case{"lookup of xrEnumerateInstanceExtensionProperties", 0, {Look::NoInstance, -7}}, Case{"xrEnumerateInstanceExtensionProperties", -2, {Look::NoInstance, -2}},
                          Case{"no opengl", 0, {Look::NoOpenGl, 0}}, Case{"xrCreateInstance", -2, {Look::NoInstance, -2}}, Case{"xrGetSystem", -13, {Look::NoHeadset, -13}}}) {
        s.f.fail = c.fail;
        s.f.code = c.code;
        s.f.after = 0;
        s.f.opengl = string(c.fail) != "no opengl";
        const Finding f = look_at_fake({});
        CHECK(f.look == c.want && !f.look.text().empty() && !f.instance.handle && s.f.clean());
    }
}

TEST("one instance serves every look until a headset comes, and is given up when it goes bad") {
    Stand s;
    s.f.fail = "xrGetSystem";
    s.f.code = FORM_FACTOR_UNAVAILABLE;
    Finding f;
    for (int i = 0; i < 3; ++i) {
        s.f.after = 0;
        f = look_at_fake(std::move(f));
        CHECK(f.look == Look{Look::NoHeadset, -35} && f.look.text() == "no headset is connected" && f.instance.handle && s.f.instances == 1 && s.f.made == 1);
    }
    s.f.code = -13;
    s.f.after = 0;
    f = look_at_fake(std::move(f));
    CHECK(f.look.code == -13 && !f.instance.handle && s.f.clean());
    s.f.code = FORM_FACTOR_UNAVAILABLE;
    s.f.after = 0;
    f = look_at_fake(std::move(f));
    s.f.fail.clear();
    f = look_at_fake(std::move(f));
    CHECK(f.look.answer == Look::Found && s.f.made == 2);
    close(f.instance);
}

TEST("a session is followed through taking the headset off and on") {
    Stand s;
    stage::Gl gl;
    string none;
    gl.load(none);
    {
        Headset h(look_at_fake);
        CHECK(h.status() == Status{} && h.desktop_due() && h.width() == 0);
        find(h);
        CHECK(h.attached() && !h.paces() && h.status().kind == Status::Ready && h.why() == "160x120 for each eye, format 35907" && h.width() == 160 && h.height() == 120);
        CHECK(s.f.swapchains == 2);
        // There, but not running: the desktop keeps the time, and nothing is sent.
        CHECK(!h.idle(false) && h.desktop_due() && !s.f.frames);
        s.f.events = {1, 0, 2};
        h.update(0);
        CHECK(h.paces() && h.status().kind == Status::Showing);
        // Nothing has been drawn yet, so there is nothing to show again.
        CHECK(h.idle(false) && s.f.layers == 0);
        std::vector<float> seen;
        h.render([&](GLuint framebuffer, float eye) {
            seen.push_back(eye);
            // Eye by eye, into the picture that is that eye's now.
            GLint texture = 0;
            gl.BindFramebuffer(stage::FRAMEBUFFER, framebuffer);
            reinterpret_cast<void(APIENTRY*)(GLenum, GLenum, GLenum, GLint*)>(wglGetProcAddress("glGetFramebufferAttachmentParameteriv"))(stage::FRAMEBUFFER, stage::COLOR_ATTACHMENT0, 0x8CD1, &texture);
            CHECK(static_cast<GLuint>(texture) == s.f.textures[(eye > 0 ? 3 : 0) + s.f.frames % 3]);
        });
        CHECK(seen == std::vector<float>({-EYE_OFFSET, EYE_OFFSET}) && s.f.layers == 2 && h.desktop_due());
        CHECK(h.idle(false) && s.f.layers == 2 && h.idle(true) && s.f.layers == 0 && s.f.ended == 4);
        // A frame that the runtime does not want is ended all the same, and not drawn.
        s.f.unwanted = true;
        h.render([&](GLuint, float) { seen.clear(); });
        CHECK(seen.size() == 2 && s.f.ended == 5 && s.f.layers == 0 && h.idle(false) && s.f.layers == 0);
        s.f.unwanted = false;
        s.f.events = {6, 1};
        h.update(0);
        CHECK(h.attached() && !h.paces() && h.status().kind == Status::Ready);
        h.render([&](GLuint, float) { seen.clear(); });
        CHECK(seen.size() == 2);
        s.f.events = {2, 3, 4, 5};
        h.update(0);
        CHECK(h.status().kind == Status::Showing);
    }
}

TEST("whatever fails while a headset is taken on, all is given back, and nobody is told") {
    struct Case {
        const char* fail;
        int after;
        Result code;
        const char* text;
    };
    for (const Case& c : {Case{"lookup of xrEndFrame", 0, 0, "xrEndFrame is missing (-7)"},
                          Case{"xrGetOpenGLGraphicsRequirementsKHR", 0, -2, "xrGetOpenGLGraphicsRequirementsKHR failed (-2)"},
                          Case{"xrCreateSession", 0, -38, "xrCreateSession failed (-38)"},
                          Case{"xrCreateReferenceSpace", 0, -31, "xrCreateReferenceSpace failed (-31)"},
                          Case{"xrEnumerateViewConfigurationViews", 0, -41, "xrEnumerateViewConfigurationViews failed (-41)"},
                          Case{"xrEnumerateViewConfigurationViews", 1, -41, "xrEnumerateViewConfigurationViews failed (-41)"},
                          Case{"xrEnumerateEnvironmentBlendModes", 1, -2, "xrEnumerateEnvironmentBlendModes failed (-2)"},
                          Case{"xrEnumerateSwapchainFormats", 0, -2, "xrEnumerateSwapchainFormats failed (-2)"},
                          Case{"xrCreateSwapchain", 1, -26, "xrCreateSwapchain failed (-26)"},
                          Case{"xrEnumerateSwapchainImages", 3, -2, "xrEnumerateSwapchainImages failed (-2)"},
                          Case{"no images", 0, 0, "its pictures cannot be drawn into"},
                          Case{"version", 0, 0, nullptr}}) {
        Stand s;
        s.f.fail = c.fail;
        s.f.after = c.after;
        s.f.code = c.code;
        s.f.no_images = string(c.fail) == "no images";
        if (!c.text) s.f.least = 9ull << 48;
        Headset h(look_at_fake);
        find(h);
        CHECK(c.text ? h.why() == c.text : h.why().starts_with("it needs OpenGL 9.0 and this is 4."));
        CHECK(!h.attached() && h.status() == Status{} && h.desktop_due());
        settle();
    }
}

TEST("a headset that was showing and fails says so once, and one that never showed does not") {
    struct Case {
        const char* fail;
        std::int32_t event;
    };
    for (const Case& c : {Case{"xrPollEvent", 0}, Case{"", -1}, Case{"", 7}, Case{"xrWaitFrame", 0}, Case{"xrEndFrame", 0}, Case{"xrEndSession", 6}, Case{"xrBeginFrame", 0},
                          Case{"xrAcquireSwapchainImage", 0}, Case{"xrWaitSwapchainImage", 0}, Case{"xrReleaseSwapchainImage", 0}, Case{"", 8}})
        for (int after = 0; after < 2; ++after) {
            Stand s;
            // 8 is Quit, chosen in the headset.
            const string reason = c.event == 8 ? "" : "the headset or its software went away";
            Headset h(look_at_fake);
            find(h);
            s.f.events = {2};
            h.update(0);
            CHECK(h.paces());
            s.f.fail = c.fail;
            s.f.code = -17;
            // A session ends only once here.
            s.f.after = s.f.fail == "xrEndSession" ? 0 : after;
            s.f.events = {c.event};
            for (int i = 0; i < 3; ++i) {
                h.render(nothing);
                h.idle(false);
                h.update(0);
            }
            CHECK(!h.attached() && h.why() == reason && h.status() == (reason.empty() ? Status{} : Status{Status::Stopped, reason}));
            settle();
        }
    Stand s;
    Headset h(look_at_fake);
    find(h);
    s.f.fail = "xrBeginSession";
    s.f.events = {2};
    h.update(0);
    CHECK(!h.attached() && h.status() == Status{});
    settle();
}

TEST("one that comes back makes the old failure history") {
    Stand s;
    Headset h(look_at_fake);
    find(h);
    s.f.events = {2, 7};
    h.update(0);
    CHECK(h.status().kind == Status::Stopped);
    // Not before five seconds have passed.
    h.update(4 * SECOND);
    settle();
    h.update(4 * SECOND);
    CHECK(s.f.made == 1 && !h.attached());
    for (int i = 0; i < 5000 && !h.attached(); ++i) {
        h.update(20 * SECOND);
        Sleep(1);
    }
    CHECK(s.f.made == 2 && h.status().kind == Status::Ready);
}

TEST("a runtime that never frees a picture is let go, and one that refuses a frame does not get it again") {
    {
        Stand s;
        Headset h(look_at_fake);
        find(h);
        s.f.events = {2};
        h.update(0);
        s.f.stuck = true;
        int drawn = 0;
        h.render([&](GLuint, float) { ++drawn; });
        h.update(0);
        CHECK(!drawn && h.status() == Status{Status::Stopped, "the headset stopped taking pictures (xrWaitSwapchainImage, -1000)"});
    }
    Stand s;
    Headset h(look_at_fake);
    find(h);
    s.f.events = {2};
    h.update(0);
    s.f.fail = "xrEndFrame";
    h.render(nothing);
    const int frames = s.f.frames;
    // Nothing more reaches a session that is about to end, and the caller is told to keep the time itself.
    CHECK(!s.f.layers && !h.idle(false) && s.f.frames == frames);
}

TEST("a look that hangs ends the search for the run, and cleans up if it ever comes back") {
    Stand s;
    s.f.gate = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    {
        Headset h(look_at_fake);
        h.update(0);
        h.update(HUNG_AFTER - 1);
        CHECK(h.why().empty());
        h.update(HUNG_AFTER);
        CHECK(h.why().find("until restart") != string::npos && h.status() == Status{});
        h.update(~0ull);
        CHECK(h.status() == Status{});
        while (!s.f.instances) Sleep(1);
        SetEvent(s.f.gate);
        settle();
        CHECK(s.f.made == 1 && s.f.instances == 0);
    }
    CloseHandle(s.f.gate);
}

TEST("random events and failures never break the order of calls, nor leave anything") {
    const char* const calls[] = {"", "xrPollEvent", "xrBeginSession", "xrEndSession", "xrWaitFrame", "xrBeginFrame", "xrAcquireSwapchainImage", "xrWaitSwapchainImage", "xrReleaseSwapchainImage", "xrEndFrame"};
    core::Rng r(21);
    for (int run = 0; run < 200; ++run) {
        Stand s;
        {
            Headset h(look_at_fake);
            find(h);
            s.f.after = static_cast<int>(r.below(30));
            s.f.fail = calls[r.below(10)];
            bool running = false;
            for (int i = 0; i < 60 && h.attached(); ++i) {
                switch (r.below(5)) {
                    case 0:
                        // Only what a good runtime could send next.
                        s.f.events = {running ? 6 : 2, 0, r.below(20) ? 5 : 7};
                        running = !running;
                        break;
                    case 1: h.idle(r.below(2) == 0); break;
                    case 2: s.f.unwanted = r.below(4) == 0; break;
                    default: h.render(nothing);
                }
                h.update(0);
            }
        }
        settle();
    }
}

TEST("a running session allocates nothing") {
    Stand s;
    Headset h(look_at_fake);
    find(h);
    s.f.events = {2};
    h.update(0);
    int eyes = 0;
    allocated = 0;
    counting = true;
    for (int i = 0; i < 100; ++i) {
        h.update(0);
        h.render([&](GLuint, float) { ++eyes; });
        h.idle(false);
    }
    counting = false;
    CHECK(eyes == 200 && s.f.ended == 200 && !allocated && h.desktop_due());
}

// Finding the runtime.

string manifest(const string& runtime) { return R"({"file_format_version":"1.0.0","runtime":)" + runtime + "}"; }

TEST("a manifest names its library as the loader reads it") {
    const string path = "C:\\Vendor\\rt.json";
    const auto steam = parse_manifest("{\n\t\"file_format_version\" : \"1.0.0\",\n\t\"runtime\" : \n\t{\n\t\t\"library_path\" : \"bin\\\\client.dll\",\n\t\t\"name\": \"SteamVR\",\n\t\t\"VALVE_runtime_is_steamvr\" : true\n\t}\n}\n", path);
    CHECK(steam == Manifest{"C:\\Vendor\\bin\\client.dll", "xrNegotiateLoaderRuntimeInterface", true});
    const std::pair<const char*, const char*> cases[] = {{R"({"library_path":".\\a.dll"})", "C:\\Vendor\\.\\a.dll"}, {R"({"library_path":"../x/a.dll"})", "C:\\Vendor\\../x/a.dll"},
                                                         {R"({"library_path":"a.dll"})", "a.dll"},                   {R"({"library_path":"D:\\b\\a.dll"})", "D:\\b\\a.dll"},
                                                         {R"({"library_path":"\\\\host\\b\\a.dll"})", "\\\\host\\b\\a.dll"}};
    for (const auto& [runtime, want] : cases) {
        const auto m = parse_manifest(manifest(runtime), path);
        CHECK(m && m->library == want);
    }
    const auto renamed = parse_manifest("\xEF\xBB\xBF" + manifest(R"({"library_path":"a.dll","functions":{"xrNegotiateLoaderRuntimeInterface":"other"}})"), path);
    CHECK(renamed && renamed->negotiate == "other" && !renamed->steamvr);
    for (const string& bad : {string(), string("{"), string("[]"), string("{}"), string("7"), manifest(R"({"library_path":7})"), manifest("{}"), manifest("[]"), manifest("null"),
                              string(R"({"file_format_version":"1.0.1","runtime":{"library_path":"a.dll"}})"), string(R"({"runtime":{"library_path":"a.dll"}})")})
        CHECK(!parse_manifest(bad, path));
}

TEST("the environment decides, and a change of runtime lets go of the one kept open") {
    Stand s;
    SetEnvironmentVariableW(L"XR_RUNTIME_JSON", L"C:\\no such folder\\rt.json");
    if (active_manifest() == "C:\\no such folder\\rt.json") {
        CHECK(look_around({}).look.answer == Look::BadManifest);
        s.f.fail = "xrGetSystem";
        s.f.code = FORM_FACTOR_UNAVAILABLE;
        Finding kept = look_at_fake({});
        kept.source = "C:\\no such folder\\rt.json";
        s.f.after = 0;
        kept = look_around(std::move(kept));
        CHECK(kept.instance.handle && kept.look.answer == Look::NoHeadset && s.f.instances == 1);
        SetEnvironmentVariableW(L"XR_RUNTIME_JSON", L"C:\\no such folder\\other.json");
        CHECK(look_around(std::move(kept)).look.answer == Look::BadManifest && s.f.clean());
    }
    SetEnvironmentVariableW(L"XR_RUNTIME_JSON", nullptr);
}

TEST("a library that is missing or something else is no runtime, and versions are agreed on") {
    Stand s;
    Look look;
    Instance out;
    CHECK(!open_runtime({"C:\\no such folder\\a.dll", "xrNegotiateLoaderRuntimeInterface"}, look, out) && look == Look{Look::NoLibrary, 126});
    CHECK(!open_runtime({"version.dll", "xrNegotiateLoaderRuntimeInterface"}, look, out) && look == Look{Look::NotNegotiated, -2});
    Result code = 0;
    CHECK(agree(pretend::negotiate, code) == pretend::get_proc);
    for (const auto& [fail, want] : {std::pair("negotiate", -38), std::pair("no address", -33), std::pair("interface", -33), std::pair("no version", -33), std::pair("next major", -33)}) {
        s.f.fail = fail;
        CHECK(!agree(pretend::negotiate, code) && code == want);
    }
    // Windows calls its own kernel "System".
    CHECK(is_running(L"system") && !is_running(L"syste") && !is_running(L"no such program.exe"));
}

TEST("the desktop draws with every frame until one is late, then gives way, then comes back") {
    Share s;
    std::int64_t at = 0;
    const auto on_time = [&](int n) {
        int drawn = 0;
        for (int i = 0; i < n; ++i) {
            s.frame(at += 100, 100);
            drawn += s.due();
        }
        return drawn;
    };
    CHECK(on_time(1000) == 1000);
    s.frame(at += 200, 100);
    CHECK(!s.due() && on_time(100) == 50);
    for (int i = 0; i < 10; ++i) s.frame(at += 300, 100);
    CHECK(s.every == 8 && on_time(80) == 10);
    // Its patience has grown as far as it goes, and still ends.
    on_time(3 * 32 * 900);
    CHECK(s.every == 1 && on_time(100) == 100);
    // A runtime that tells no period is never judged.
    s.frame(at + 9000, 0);
    CHECK(s.due());
}

TEST("versions, formats and how far apart the eyes are") {
    using V = std::pair<int, int>;
    CHECK(gl_version("4.6.0 NVIDIA 560.94") == V(4, 6) && gl_version("2.1 Mesa") == V(2, 1) && gl_version("3.") == V(3, 0) && gl_version("10.12") == V(10, 12));
    for (const char* bad : {"", ".", "4", "OpenGL ES 3.2", "4 6"}) CHECK(gl_version(bad) == V(0, 0));
    CHECK(gl_version(nullptr) == V(0, 0));
    CHECK(pick_format({0x8058, 0x8C43}) == 0x8C43 && pick_format({5, 0x8058}) == 0x8058 && pick_format({5, 6}) == 5);
    CHECK(EYE_OFFSET > 4.127f && EYE_OFFSET < 4.129f);
}

}  // namespace

int main() { return check::run(); }
