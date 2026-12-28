#include "film/studio.h"

#include <algorithm>

#include "stage/screen.h"
#include "trance/let_go.h"
#include "trance/open_show.h"

namespace film {

namespace {

constexpr const char* NO_GRAPHICS = "The graphics driver cannot draw this: it lacks what trance needs of OpenGL.";

std::string words_of(const core::Note& n) {
    if (n.file.empty()) return n.text;
    return n.line ? n.file + ":" + std::to_string(n.line) + ":" + std::to_string(n.col) + ": " + n.text : n.file + " " + n.text;
}

class RealStudio final : public Studio {
public:
    static std::unique_ptr<RealStudio> open(const Plan& p, std::string& why) {
        const auto folder = trance::open_show(p.show, why);
        if (!folder) return nullptr;
        auto loader = themes::Loader::start(themes::Memory::of(themes::ram()));
        if (!loader) return why = "Windows starts no more threads.", nullptr;
        std::unique_ptr<RealStudio> s(new RealStudio(p, folder->root(), std::move(loader)));
        // What changes on disk after this is for the next film.
        do {
            if (const auto u = folder->poll()) s->bank_.apply(*u);
        } while (folder->more());
        s->show_ = folder->show();
        // A film is always seen and heard.
        s->show_.paused = false;
        s->show_.screen = core::Screen::Full;
        for (const auto& x : folder->patterns()) {
            if (!x) continue;
            s->patterns_.push_back({x->id, x->rev, x->weight, x->name});
            s->sources_.push_back(x);
        }
        for (const core::Note& n : folder->notes()) s->notes_.push_back(words_of(n));
        return s->light(p) ? std::move(s) : (why = NO_GRAPHICS, nullptr);
    }
    ~RealStudio() override {
        if (renderer_) {
            while (!renderer_->reclaim()) Sleep(1);
            renderer_->drop(canvas_);
            renderer_.reset();
        }
        loader_->close(bank_);
    }

    core::Bank& bank() override { return bank_; }
    const core::Show& show() const override { return show_; }
    const std::vector<engine::Entry>& patterns() const override { return patterns_; }
    std::string_view source(std::uint32_t pattern) const override {
        for (const auto& x : sources_) {
            if (x->id == pattern) return x->source;
        }
        return {};
    }

    bool ready(std::uint64_t elapsed_ns, engine::Engine& e) override {
        while (screen_->poll()) {
        }
        renderer_->trade(bank_);
        bank_.update(elapsed_ns);
        loader_->turn(bank_);
        trance::let_go(bank_, e, *renderer_, ids_, gone_);
        renderer_->trade(bank_);
        return !bank_.hungry();
    }
    std::uint64_t progress() const override {
        const themes::Figures f = bank_.figures();
        std::uint64_t sum = bank_.note_count();
        const auto add = [&](std::uint64_t x) { sum = (sum ^ x) * 0x100000001b3; };
        add(f.graphics);
        add(f.main);
        for (const std::size_t n : f.pictures) add(n);
        for (const std::size_t n : f.frames) add(n);
        return sum;
    }
    void wait() override {
        // Pixels on their way to the graphics card take a fraction of a millisecond, and nobody rings when they are there.
        if (bank_.figures().main) Sleep(0);
        else loader_->wait(20);
    }

    unsigned draw(const core::Frame& frame) override {
        renderer_->settle(frame);
        for (const std::string* font : {&frame.font, &frame.small_font}) {
            if (renderer_->lacks(*font) && std::find(bad_.begin(), bad_.end(), *font) == bad_.end()) bad_.push_back(*font);
        }
        renderer_->draw(frame, {.framebuffer = canvas_.framebuffer, .width = width_, .height = height_});
        return canvas_.texture;
    }

    std::vector<std::string> notes() const override {
        std::vector<std::string> all = notes_;
        for (const core::Note& n : bank_.notes()) {
            // A clip can have been tried for more than one theme.
            if (const std::string line = words_of(n); std::find(all.begin(), all.end(), line) == all.end()) all.push_back(line);
        }
        for (const std::string& path : bad_) {
            all.push_back((path.starts_with(root_ + "/") ? path.substr(root_.size() + 1) : path) + " cannot be read as a font, so its words are in another");
        }
        return all;
    }

private:
    RealStudio(const Plan& p, const std::string& root, std::unique_ptr<themes::Loader> loader)
        : root_(root), width_(p.width), height_(p.height), loader_(std::move(loader)),
          bank_({.root = root, .width = p.width, .height = p.height, .memory = themes::Memory::of(themes::ram()), .system_font = themes::system_font(), .seed = p.seed, .film = true}) {}

    // OpenGL wants a window. This one is never on screen.
    bool light(const Plan& p) {
        std::string why;
        screen_ = stage::Screen::open(L"trance-render", {.framed = std::pair{64, 64}, .vsync = false, .unmapped = true}, why);
        if (!screen_) return false;
        renderer_ = render::Renderer::open(root_, p.height, themes::system_font(), why);
        if (!renderer_) return false;
        renderer_->style = render::style_of(show_);
        renderer_->canvas(canvas_, p.width, p.height);
        return true;
    }

    std::string root_;
    std::uint32_t width_, height_;
    std::unique_ptr<themes::Loader> loader_;
    themes::Bank bank_;
    core::Show show_;
    std::vector<engine::Entry> patterns_;
    std::vector<std::shared_ptr<const core::catalog::Pattern>> sources_;
    std::vector<std::string> notes_, bad_;
    std::vector<std::uint64_t> ids_, gone_;
    std::unique_ptr<stage::Screen> screen_;
    std::unique_ptr<render::Renderer> renderer_;
    render::Canvas canvas_;
};

}  // namespace

std::unique_ptr<Studio> studio(const Plan& plan, std::string& why) { return RealStudio::open(plan, why); }

}  // namespace film
