#include "film/standin.h"

#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>

#include "core/random.h"

namespace film {

namespace {

constexpr GLenum FRAMEBUFFER = 0x8D40, COLOR_ATTACHMENT0 = 0x8CE0;

// A made-up bank: every picture is there at once, and each theme has pictures of one hue.
class Bank final : public core::Bank {
public:
    core::Picture image(bool second) override { return {side_[second] * 1000 + ++cuts_ % 900, 640, 480}; }
    void change_film(bool second) override { film_[second] = side_[second]; }
    core::Picture frame(core::Picture p, bool second, bool moves) override { return moves ? core::Picture{film_[second] * 1000 + 900 + ticks_ / 4 % 100, 640, 480} : p; }
    void phrase(bool, core::Use, std::string& out) override { out += "made up\nwords"; }
    void font(std::string& out) override { out += "made-up.ttf"; }
    core::Turned change_themes() override {
        side_[0] = std::exchange(side_[1], side_[1] % 5 + 1);
        return core::Turned::Changed;
    }
    void tick() override { ++ticks_; }

private:
    std::uint64_t side_[2] = {1, 2}, film_[2] = {1, 2}, cuts_ = 0, ticks_ = 0;
};

class StandIn final : public Studio {
public:
    StandIn(core::Show show, StandInLog* log) : show_(std::move(show)), log_(log) {
        for (std::uint32_t i = 0; i < lang::BUILTINS.size(); ++i) patterns_.push_back({i, 1, 1, std::string(lang::BUILTINS[i].name)});
    }
    ~StandIn() override {
        if (context_) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(context_);
        }
        if (window_) {
            ReleaseDC(window_, dc_);
            DestroyWindow(window_);
        }
    }

    // A context on a window that is never shown, and a canvas.
    bool open(const Plan& p) {
        width_ = static_cast<GLsizei>(p.width);
        height_ = static_cast<GLsizei>(p.height);
        window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, nullptr, nullptr);
        if (!window_) return false;
        dc_ = GetDC(window_);
        PIXELFORMATDESCRIPTOR format{sizeof format, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32};
        if (!SetPixelFormat(dc_, ChoosePixelFormat(dc_, &format), &format)) return false;
        context_ = wglCreateContext(dc_);
        if (!context_ || !wglMakeCurrent(dc_, context_)) return false;
        const auto get = [](auto& f, const char* name) { return (f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(reinterpret_cast<void*>(wglGetProcAddress(name)))) != nullptr; };
        void(APIENTRY * gen)(GLsizei, GLuint*) = nullptr;
        void(APIENTRY * attach)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
        if (!get(bind_, "glBindFramebuffer") || !get(gen, "glGenFramebuffers") || !get(attach, "glFramebufferTexture2D")) return false;
        glGenTextures(1, &canvas_);
        glBindTexture(GL_TEXTURE_2D, canvas_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);
        gen(1, &framebuffer_);
        bind_(FRAMEBUFFER, framebuffer_);
        attach(FRAMEBUFFER, COLOR_ATTACHMENT0, GL_TEXTURE_2D, canvas_, 0);
        return glGetError() == GL_NO_ERROR;
    }

    core::Bank& bank() override { return bank_; }
    const core::Show& show() const override { return show_; }
    const std::vector<engine::Entry>& patterns() const override { return patterns_; }
    std::string_view source(std::uint32_t pattern) const override { return lang::BUILTINS[pattern].source; }
    // Every fifth step has to be asked for twice, as if something were still being loaded.
    bool ready(std::uint64_t elapsed_ns, engine::Engine&) override { return elapsed_ns == 0 || ++steps_ % 5 != 0; }
    std::uint64_t progress() const override { return steps_; }
    void wait() override {}

    unsigned draw(const core::Frame& f) override {
        std::array<float, 3> colour{};
        int bars = 0;
        float stripe = -1.0f;
        for (const core::Command& c : f.commands) {
            if (const auto* p = std::get_if<core::draw::Picture>(&c)) {
                core::Rng rng(p->picture.id);
                const float alpha = std::clamp(p->alpha, 0.0f, 1.0f);
                for (float& x : colour) x += (rng.unit() - x) * alpha;
            } else if (const auto* s = std::get_if<core::draw::Spiral>(&c)) {
                stripe = s->phase;
            } else {
                ++bars;
            }
        }
        bind_(FRAMEBUFFER, framebuffer_);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(colour[0], colour[1], colour[2], 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        if (stripe >= 0.0f) {
            glClearColor(stripe, stripe, stripe, 1.0f);
            glScissor(0, 0, width_ / 16, height_);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        // At the top of the picture.
        glClearColor(1, 1, 1, 1);
        for (int i = 0; i < bars; ++i) {
            glScissor(width_ / 4, height_ - (2 * i + 2) * height_ / 32, width_ / 2, height_ / 32);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        glDisable(GL_SCISSOR_TEST);
        if (log_) log_->middles.push_back(colour);
        return canvas_;
    }

    std::vector<std::string> notes() const override { return {"These are made-up pictures: the show's folder is not read yet"}; }

private:
    core::Show show_;
    StandInLog* log_;
    Bank bank_;
    std::vector<engine::Entry> patterns_;
    std::uint64_t steps_ = 0;
    HWND window_ = nullptr;
    HDC dc_ = nullptr;
    HGLRC context_ = nullptr;
    GLsizei width_ = 0, height_ = 0;
    GLuint canvas_ = 0, framebuffer_ = 0;
    void(APIENTRY* bind_)(GLenum, GLuint) = nullptr;
};

}  // namespace

Open stand_in(core::Show settings, StandInLog* log) {
    // A film is always seen and heard.
    settings.paused = false;
    settings.screen = core::Screen::Full;
    return [settings = std::move(settings), log](const Plan& p, std::string& why) -> std::unique_ptr<Studio> {
        auto s = std::make_unique<StandIn>(settings, log);
        if (s->open(p)) return s;
        why = "The graphics driver cannot draw this: it lacks what trance needs of OpenGL.";
        return nullptr;
    };
}

}  // namespace film
