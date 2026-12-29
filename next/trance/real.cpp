#include "trance/real.h"

#include <algorithm>

#include "sound/sound.h"
#include "stage/screen.h"
#include "stage/tray.h"
#include "trance/let_go.h"
#include "trance/moving.h"
#include "trance/still.h"
#include "wire/wire.h"
#include "xr/headset.h"

namespace trance {

using core::now_ns;

namespace {

// What the graphics driver lacks, for somebody who may be able to do something about it.
std::string driver_words(std::string why) {
    if (!why.empty() && why[0] >= 'a' && why[0] <= 'z') why[0] -= 'a' - 'A';
    return why + ". Installing the driver from the maker of the graphics card usually helps.";
}

// ---- The show, without the graphics card ----

class RealReading final : public Reading {
public:
    explicit RealReading(engine::Order o) : order_(std::move(o)) {}
    std::optional<std::uint32_t> pattern() const override { return order_.pattern; }
    void open(std::string_view source) override { opened = engine::open(order_, source); }
    engine::Opened opened;

private:
    engine::Order order_;
};

// Where the bank finds the renderer, once there is one that takes pictures.
struct Way {
    render::Renderer* renderer = nullptr;
    bool closed = false;
    void trade(themes::Bank& bank) const {
        if (renderer && !closed) renderer->trade(bank);
    }
};

class RealContent final : public Content {
public:
    RealContent(std::unique_ptr<themes::Loader> loader, const themes::Options& options, std::uint64_t seed, const Way& way, const Real& how)
        : bank(options), engine(bank, seed), way_(way), how_(how), loader_(std::move(loader)), least_{options.width, options.height} {}
    ~RealContent() override {
        if (how_.last) how_.last->films += bank.figures().late;
        loader_->close(bank, 0);
    }

    void update(const core::catalog::Update& u) override { bank.apply(u); }
    void patterns(std::span<const std::shared_ptr<const core::catalog::Pattern>> all) override {
        std::vector<engine::Entry> entries;
        entries.reserve(all.size());
        for (const auto& p : all) entries.push_back({p->id, p->rev, p->weight, p->name});
        engine.patterns(std::move(entries));
    }
    void apply(const core::Show& show, float over) override { engine.apply(show, over); }

    std::unique_ptr<Reading> order() override {
        auto o = engine.order();
        return o ? std::make_unique<RealReading>(std::move(*o)) : nullptr;
    }
    std::unique_ptr<Reading> play() override { return std::make_unique<RealReading>(engine.play()); }
    void release() override { engine.release(); }
    void take(Reading& r) override { engine.take(static_cast<RealReading&>(r).opened); }
    void next_themes() override { engine.next_themes(); }
    void bring_theme(const std::string& name) override {
        if (bank.bring(name)) engine.next_themes();
    }

    void turn(std::uint64_t ns) override {
        // What has got to the graphics card since the last frame can be shown in this one.
        way_.trade(bank);
        if (ns) bank.update(ns);
        loader_->turn(bank);
    }
    void frame(std::uint64_t ns) override { engine.frame(ns); }
    // A headset can want more than the display. What is loaded for the larger of the two is right for both.
    void resize(Size size) override { bank.resize(std::max(size.width, least_.width), std::max(size.height, least_.height)); }
    bool busy() const override { return bank.is_busy(); }
    bool begun() const override { return !bank.names().empty(); }
    bool blank() const override { return bank.blank(); }
    bool troubled() const override { return bank.note_count() > 0; }
    void see(Seen& s) const override {
        s.pattern = engine.pattern();
        s.held = engine.holding();
        s.themes = bank.names();
        if (s.themes.size() > 2) s.themes.resize(2);
        if (s.themes.size() == 2 && s.themes[0] == s.themes[1]) s.themes.pop_back();
        s.loading = engine.loading();
        s.inputs = engine.inputs();
        s.notes = bank.notes();
    }

    themes::Bank bank;
    engine::Engine engine;

private:
    const Way& way_;
    const Real& how_;
    std::unique_ptr<themes::Loader> loader_;
    Size least_;
};

RealContent& real(Content& c) { return static_cast<RealContent&>(c); }

// ---- The window and the graphics card ----

class RealStage final : public Stage {
public:
    RealStage(std::unique_ptr<stage::Screen> s, Size canvas) : screen_(std::move(s)), canvas_(canvas) {}

    void open(Wanted& w) override {
        translate(w);
        screen_->first(wanted_);
    }
    std::optional<Event> poll() override {
        while (const auto e = screen_->poll()) {
            using Kind = Event::Kind;
            switch (e->kind) {
                case stage::Event::Close: return Event{Kind::Close};
                case stage::Event::Resized:
                    if (canvas_.width) break;
                    return Event{Kind::Resized, {e->width, e->height}};
                case stage::Event::Display: return Event{Kind::Display};
                case stage::Event::FocusGained: return Event{Kind::Focused};
                case stage::Event::FocusLost: break;
                case stage::Event::KeyDown:
                    if (e->repeat || e->shift || e->ctrl || e->alt) break;
                    switch (e->key) {
                        case VK_ESCAPE: return Event{Kind::Escape};
                        case VK_F2: return Event{Kind::F2};
                        // P is what it was before Space.
                        case VK_SPACE:
                        case 'P': return Event{Kind::Pause};
                        case 'M': return Event{Kind::Mute};
                        case 'N': return Event{Kind::Next};
                        case 'O': return Event{Kind::Overlay};
                    }
                    break;
            }
        }
        return {};
    }
    Change reconcile(Wanted& w) override {
        translate(w);
        const stage::Change c = screen_->reconcile(wanted_);
        return {c.showed, c.engaged, c.focused, c.raised};
    }
    void cover_display() override { screen_->cover_display(); }
    void hide() override {
        wanted_.hidden = true;
        screen_->reconcile(wanted_);
    }
    Size size() override {
        if (canvas_.width) return canvas_;
        const auto [w, h] = screen_->size();
        return {w, h};
    }
    bool minimised() override { return screen_->minimised(); }
    void present() override { screen_->present(); }
    void pace_externally(bool on) override { screen_->pace_externally(on); }
    void* window() override { return screen_->window(); }

private:
    // What is to be done once stays asked for until the window has done it.
    void translate(Wanted& w) {
        wanted_.hidden = w.hidden;
        wanted_.overlay = w.overlay;
        wanted_.windowed = w.windowed;
        wanted_.opacity = w.opacity;
        wanted_.focus |= std::exchange(w.focus, false);
        wanted_.reassert |= std::exchange(w.reassert, false);
    }

    std::unique_ptr<stage::Screen> screen_;
    Size canvas_;
    stage::Wanted wanted_;
};

class RealPainter final : public Painter {
public:
    RealPainter(std::unique_ptr<render::Renderer> r, Way& way, const Real& how) : renderer_(std::move(r)), way_(way), how_(how) {
        way_.renderer = renderer_.get();
        if (how.canvas.width) renderer_->canvas(canvas_, how.canvas.width, how.canvas.height);
    }
    ~RealPainter() override {
        if (how_.last) {
            how_.last->textures = renderer_->texture_bytes();
            how_.last->missing = renderer_->missing;
        }
        renderer_->drop(canvas_);
        way_.renderer = nullptr;
    }

    void style(const core::Show& show) override { renderer_->style = render::style_of(show); }
    bool reclaim(Content&) override {
        way_.closed = true;
        return renderer_->reclaim();
    }
    void follow(const std::string& root) override {
        renderer_->move_to(root);
        way_.closed = false;
    }
    bool turn(Content& c, std::string_view notice) override {
        RealContent& x = real(c);
        let_go(x.bank, x.engine, *renderer_, ids_, gone_);
        way_.trade(x.bank);
        const bool news = renderer_->turn(x.engine.scene(), notice);
        waits_ = !renderer_->settled() || renderer_->noticed() != notice;
        return news;
    }
    bool waits() const override { return waits_; }
    void paint(const Target& t, Content& c) override {
        const float eye = !t.eye ? 0 : *t.eye ? xr::EYE_OFFSET : -xr::EYE_OFFSET;
        renderer_->draw(real(c).engine.scene(), {t.eye ? t.framebuffer : canvas_.framebuffer, t.size.width, t.size.height, eye});
        shown_ |= renderer_->drawn() > 0;
    }
    bool shown() const override { return shown_; }
    bool photograph(std::uint32_t side, Size whole, Content& c, std::function<void(std::string)> got) override {
        const std::uint64_t longest = std::max(whole.width, whole.height);
        const auto fitted = [&](std::uint32_t x) { return side && longest > side ? static_cast<std::uint32_t>(std::max<std::uint64_t>(std::uint64_t{x} * side / longest, 1)) : x; };
        return renderer_->photograph(real(c).engine.scene(), fitted(whole.width), fitted(whole.height), std::move(got));
    }

private:
    std::unique_ptr<render::Renderer> renderer_;
    Way& way_;
    const Real& how_;
    render::Canvas canvas_;
    std::vector<std::uint64_t> ids_, gone_;
    bool shown_ = false, waits_ = false;
};

class RealHeadset final : public Headset {
public:
    void update() override { headset_.update(now_ns()); }
    bool paces() const override { return headset_.paces(); }
    Size eye_size() const override { return {headset_.width(), headset_.height()}; }
    void render(const std::function<void(const Target&)>& draw) override {
        headset_.render([&](GLuint framebuffer, float eye) { draw({framebuffer, eye_size(), eye < 0 ? 0 : 1}); });
    }
    bool idle() override { return headset_.idle(true); }
    bool desktop_due() override { return headset_.desktop_due(); }
    std::string status() const override {
        const xr::Status s = headset_.status();
        switch (s.kind) {
            case xr::Status::Ready: return "A headset is ready";
            case xr::Status::Showing: return "The headset is showing it too";
            case xr::Status::Stopped: return "The headset stopped: " + s.reason;
            case xr::Status::None: break;
        }
        return {};
    }

private:
    xr::Headset headset_;
};

class RealVoice final : public Voice {
public:
    explicit RealVoice(float gain) : gain_(gain) {}
    void set(const core::Sound& s, bool still) override { sound_.set(s, still, gain_); }

private:
    sound::Sound sound_;
    float gain_;
};

// ---- Who steers ----

class RealDoor final : public Door {
public:
    explicit RealDoor(std::unique_ptr<wire::Server> s) : server_(std::move(s)) { server_->remember(); }
    void* ready() const override { return server_->ready(); }
    std::uint32_t rest() const override { return server_->rest(); }
    std::optional<Asked> poll() override {
        auto a = server_->poll();
        if (!a) return {};
        return Asked{std::move(a->request), a->caller};
    }
    void answer(std::uint64_t caller, const core::Reply& reply) override { server_->answer({{}, caller}, reply); }
    void changed() override { server_->changed(); }
    std::size_t callers() const override { return server_->callers(); }
    void set_rules(const Rules& r) override { server_->set_rules({r.allow, r.save, r.code}); }
    Sharing sharing() const override {
        wire::Sharing s = server_->sharing();
        return {{s.rules.allow, s.rules.save, std::move(s.rules.code)}, s.remotes, std::move(s.addresses), std::move(s.trouble)};
    }

private:
    std::unique_ptr<wire::Server> server_;
};

class RealBooth final : public Booth {
public:
    void* ready() const override { return booth_.asked(); }
    void show(bool on) override { booth_.show(on); }
    void show_remote() override { booth_.show_remote(); }
    bool up() const override { return booth_.is_up(); }
    void keep_above(bool on) override { booth_.keep_above(on); }
    std::optional<FromMenus> next() override {
        while (auto note = booth_.next()) {
            if (!note->question) return Closed{};
            asked_ = note->id;
            if (auto* r = std::get_if<core::Request>(&*note->question)) return std::move(*r);
            if (auto* s = std::get_if<menu::ask::Share>(&*note->question)) return Rules{s->rules.allow, s->rules.save, std::move(s->rules.code)};
            if (std::holds_alternative<menu::ask::Sharing>(*note->question)) return AskSharing{};
            // The others are only asked by tist.
        }
        return {};
    }
    void answer(const core::Reply& reply) override { booth_.answer(asked_, reply); }
    void answer(const Sharing& s) override { booth_.answer(asked_, menu::Sharing{{s.rules.allow, s.rules.save, s.rules.code}, s.remotes, s.addresses, s.trouble}); }
    void changed() override { booth_.changed(); }

private:
    menu::Booth booth_{{.read = still, .plays = Moving::open}};
    std::uint64_t asked_ = 0;
};

class RealTray final : public Tray {
public:
    explicit RealTray(Curtain& curtain)
        : tray_(true, true, [&curtain](stage::Request& r) {
              // Hiding waits for nobody. The others hear what came of it.
              if (r.kind == stage::Request::Safety) r = {stage::Request::Hidden, curtain.press()};
              else if (r.kind == stage::Request::Hidden && r.on) curtain.fall();
          }) {
        tray_.notify(event_.at);
    }
    void* ready() const override { return event_.at; }
    std::optional<TrayAsk> next() override {
        const auto r = tray_.next();
        if (!r) return {};
        using Kind = TrayAsk::Kind;
        switch (r->kind) {
            case stage::Request::Hidden: return TrayAsk{Kind::Hidden, r->on};
            case stage::Request::Paused: return TrayAsk{Kind::Paused, r->on};
            case stage::Request::Overlay: return TrayAsk{Kind::Overlay, r->on};
            case stage::Request::Remote: return TrayAsk{Kind::Remote, r->on};
            case stage::Request::CopyCode: return TrayAsk{Kind::CopyCode};
            case stage::Request::Quit: return TrayAsk{Kind::Quit};
            case stage::Request::Safety:
            case stage::Request::Menus: break;
        }
        return TrayAsk{Kind::Menus};
    }
    std::optional<std::string> trouble() override { return tray_.trouble(); }
    void set_status(const TrayStatus& s) override { tray_.show({s.hidden, s.paused, s.overlay, s.remote, s.unsaved}); }
    bool put_text(std::string_view text) override { return stage::put_text(tray_.window(), text); }

private:
    // It has to outlive the tray.
    struct Bell {
        HANDLE at = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        Bell() = default;
        Bell(const Bell&) = delete;
        ~Bell() { CloseHandle(at); }
    } event_;
    stage::Tray tray_;
};

// ---- All of them ----

class RealParts final : public Parts {
public:
    explicit RealParts(const Real& how) : how_(how), ram_(how.ram ? how.ram : themes::ram()), seed_(now_ns() ^ std::uint64_t{GetCurrentProcessId()} << 32) {
        const auto [w, h] = stage::desktop_size();
        size_ = how.canvas.width ? how.canvas : Size{static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)};
        memory_ = themes::Memory::of(ram_);
        plain_ = themes::system_font();
    }

    std::unique_ptr<Voice> voice() override { return std::make_unique<RealVoice>(how_.gain); }
    std::unique_ptr<Content> content(const std::string& root, const Content* before, std::string& why) override {
        auto loader = themes::Loader::start(memory_);
        if (!loader) {
            why = "Windows would not start any more threads.";
            return nullptr;
        }
        const themes::Options o{.root = root, .width = size_.width, .height = size_.height, .memory = memory_, .system_font = plain_, .seed = seed_,
                                .after = before ? static_cast<const RealContent*>(before)->bank.last_id() : 0};
        return std::make_unique<RealContent>(std::move(loader), o, seed_ + books_++, way_, how_);
    }
    std::unique_ptr<Stage> screen(std::string& why) override {
        auto s = stage::Screen::open(L"trance", {.unmapped = how_.canvas.width != 0}, why);
        if (!s) {
            why = driver_words(std::move(why));
            return nullptr;
        }
        return std::make_unique<RealStage>(std::move(s), how_.canvas);
    }
    std::unique_ptr<Painter> painter(Stage&, Content& content, std::string& why) override {
        memory_ = themes::Memory::of(ram_, stage::video_memory());
        real(content).bank.limit_to(memory_);
        auto r = render::Renderer::open({}, size_.height, plain_, why);
        if (!r) {
            why = driver_words(std::move(why));
            return nullptr;
        }
        return std::make_unique<RealPainter>(std::move(r), way_, how_);
    }
    std::unique_ptr<Headset> headset() override { return std::make_unique<RealHeadset>(); }
    std::unique_ptr<Door> door(std::string& why) override {
        wire::Error e;
        auto s = wire::Server::open(e);
        if (!s) {
            why = e.text();
            return nullptr;
        }
        return std::make_unique<RealDoor>(std::move(s));
    }
    std::unique_ptr<Booth> booth() override { return std::make_unique<RealBooth>(); }
    std::unique_ptr<Tray> tray(Curtain& curtain) override { return std::make_unique<RealTray>(curtain); }
    std::uint32_t refresh_hz(void* window) override { return stage::refresh_hz(static_cast<HWND>(window)); }

private:
    const Real how_;
    const std::uint64_t ram_, seed_;
    Size size_;
    themes::Memory memory_;
    std::string plain_;
    std::uint32_t books_ = 0;
    Way way_;
};

}  // namespace

std::unique_ptr<Parts> real_parts(const Real& how) { return std::make_unique<RealParts>(how); }

}  // namespace trance
