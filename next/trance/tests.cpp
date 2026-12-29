// The player with stand-ins for the parts of others: no window, no sound, no pipe.
#include <algorithm>
#include <cmath>
#include <functional>
#include <thread>

#include "core/clock.h"
#include "json/check.h"
#include "json/json.h"
#include "show/disk.h"
#include "trance/beat.h"
#include "trance/desk.h"
#include "trance/player.h"
#include "trance/windows.h"

using namespace trance;
using core::now_ns;
using std::string;
using std::string_view;

namespace {

constexpr std::uint64_t MS = 1'000'000;

// ---- Beat ----

struct Paced {
    std::uint64_t odd = 0, sum = 0, late = 0;
};
// Plays `frames` refreshes of `ns`, each off by up to `jitter`, with `lost` more refreshes after every `every`th frame.
Paced pace_of(std::uint32_t hz, double ns, double jitter, std::uint64_t frames, std::uint64_t every, double lost) {
    Beat b(hz);
    std::uint32_t dice = 3;
    Paced p;
    double clock = 1e9;
    for (std::uint64_t i = 0; i < frames; ++i) {
        dice = dice * 1664525 + 1013904223;
        const double off = (dice >> 8) / 8388608.0 - 1.0;
        const std::uint64_t gave = b.step(static_cast<std::uint64_t>(clock + off * jitter));
        p.odd += i > 800 && std::abs(static_cast<double>(gave) / ns - 1.0) > 0.02;
        p.sum += gave;
        clock += ns;
        if (every && i % every == every - 1) clock += lost * ns;
    }
    p.late = b.late();
    return p;
}

TEST("every frame stands for one refresh, whatever the jitter") {
    // 59.94 Hz is called 59, and 143.86 Hz 144. A display that Windows did not mean comes at a rate of its own.
    for (const auto& [hz, ns] : {std::pair{60u, 16'666'667.0}, {59u, 16'683'350.0}, {144u, 6'951'202.0}, {60u, 6'944'444.0}, {60u, 11'111'111.0}}) {
        const Paced p = pace_of(hz, ns, ns * 0.2, 20'000, 0, 0);
        CHECK(p.odd == 0 && p.late == 0 && std::abs(static_cast<double>(p.sum) / ns / 19'999.0 - 1.0) < 0.002);
    }
}

TEST("frames that come late are counted, once each") {
    const Paced one = pace_of(60, 16'666'667.0, 1e6, 20'000, 500, 1);
    CHECK(one.late >= 39 && one.late <= 40 && std::abs(static_cast<double>(one.sum) / 16'666'667.0 - 20'039.0) < 30);
    const Paced three = pace_of(60, 16'666'667.0, 1e6, 5'000, 1'000, 3);
    CHECK(three.late >= 12 && three.late <= 15);
}

TEST("a frame that the queue makes up for is not late, and neither is a rest") {
    Beat b(60);
    std::uint64_t at = 1'000'000'000;
    for (int i = 0; i < 2000; ++i, at += 16'666'667) b.step(at + (i % 100 == 50 ? 15 * MS : 0));
    CHECK(b.late() == 0);
    for (int i = 0; i < 1000; ++i, at += 16'666'667) {
        if (i % 200 == 100) {
            b.rest();
            at += 5'000 * MS;
        }
        CHECK(b.step(at) < 20 * MS);
    }
    CHECK(b.late() == 0);
}

TEST("a display that sleeps does not make the loop run away") {
    Beat b(60);
    int frames = 0;
    for (std::uint64_t at = 1'000 * MS; at < 11'000 * MS; ++frames) {
        b.step(at);
        at += 100'000 + b.spare();
    }
    CHECK(frames > 590 && frames < 630 && b.late() == 0);
}

TEST("a window that is resized or moved loses no time") {
    Beat b(60);
    std::uint64_t at = 1'000 * MS, sum = 0;
    for (int i = 0; i < 600; ++i, at += 16'666'667) {
        if (i % 3 == 1) b.tune(60);
        sum += b.step(at);
    }
    CHECK(sum > 9'900 * MS && sum < 10'100 * MS);
    for (const std::uint32_t hz : {144u, 60u, 144u, 60u}) {
        b.tune(hz);
        sum = 0;
        for (std::uint32_t i = 0; i < hz; ++i, at += 1'000 * MS / hz) sum += b.step(at);
        CHECK(std::abs(static_cast<double>(sum) / 1e9 - 1.0) < 2.0 / 60);
    }
}

// ---- What the threads share ----

TEST("the curtain falls at once, and rises only for who knows of its last fall") {
    Curtain c(nullptr);
    CHECK(!c.unseen() && c.press() && c.down() && c.falls() == 1);
    // The key again asks for the opposite, which is not for the curtain to do.
    CHECK(!c.press() && c.down());
    const auto before = c.falls();
    c.fall();
    CHECK(!c.rise(before) && c.down() && c.rise(c.falls()) && !c.down());
    CHECK(!c.rise(c.falls()));
    c.set_dark(true);
    CHECK(c.unseen() && !c.press() && !c.down());
}

TEST("a mailbox loses nothing and keeps the order of each sender") {
    Mailbox<std::pair<int, int>> box;
    constexpr int EACH = 20'000;
    std::vector<std::thread> all;
    for (int s = 0; s < 4; ++s) {
        all.emplace_back([&box, s] {
            for (int i = 0; i < EACH; ++i) box.post(std::pair{s, i});
        });
    }
    int next[4] = {};
    int got = 0;
    bool order = true;
    while (got < 4 * EACH) {
        while (const auto m = box.take()) {
            order &= m->second == next[m->first]++;
            ++got;
        }
        if (got < 4 * EACH) CHECK(WaitForSingleObject(box.event(), 5000) == WAIT_OBJECT_0);
    }
    for (auto& t : all) t.join();
    CHECK(order && box.idle() && !box.closed());
    box.close();
    CHECK(box.closed());
}

// ---- Stand-ins ----

core::Json value(string_view text) {
    core::Misread why;
    return core::read_json(text, why).value();
}

struct Folder {
    string root;
    Folder() {
        wchar_t temp[MAX_PATH];
        GetTempPathW(MAX_PATH, temp);
        static int n = 0;
        show::narrow(temp, root);
        root += "trance player test " + std::to_string(GetCurrentProcessId()) + " " + std::to_string(++n);
        CreateDirectoryW(show::wide_path(root).c_str(), nullptr);
    }
    ~Folder() {
        std::vector<show::Found> all;
        show::windows().list(root, all);
        for (const auto& f : all) DeleteFileW(show::wide_path(root + "/" + f.name).c_str());
        RemoveDirectoryW(show::wide_path(root).c_str());
    }
    void put(string_view name, string_view text) const { show::windows().replace(root + "/" + string(name), text); }
    string get(string_view name) const {
        string s;
        show::windows().read(root + "/" + string(name), 1 << 24, s);
        return s;
    }
    bool has(string_view name) const { return show::windows().there(root + "/" + string(name)); }
};

// What the test and the threads of the player both reach.
struct World {
    std::mutex mutex;
    // The theme that was last asked for by name.
    std::string brought;
    std::vector<Asked> asked;
    std::vector<std::pair<std::uint64_t, core::Reply>> answers;
    std::vector<TrayAsk> tray;
    std::vector<Event> events;
    HANDLE door_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE tray_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Curtain* curtain = nullptr;
    std::uint64_t callers = 0;
    // What came of things, and when.
    std::atomic<std::uint64_t> hidden_at = 0, silent_at = 0;
    std::atomic<bool> hidden = true, silent = true;
    std::atomic<int> shows = 0, frames = 0, loops = 0, folders = 0, plays = 0, takes = 0;
    std::atomic<bool> fail_shots = false;
    std::atomic<std::uint32_t> screen_width = 1920;
    // How long each frame and each making of a PNG takes.
    std::atomic<int> present_ms = 4, fetch_ms = 0;
    string notice, clipboard;
    TrayStatus status;
    Rules rules{.code = "K7QD-M2XP-9RTW-4HJC"};
    bool menus_up = false, menus_above = false;

    ~World() {
        CloseHandle(door_event);
        CloseHandle(tray_event);
    }

    // As a program outside does it: asks, and waits for the answer.
    std::uint64_t ask(core::Request r) {
        const std::lock_guard lock(mutex);
        asked.push_back({std::move(r), ++callers});
        SetEvent(door_event);
        return callers;
    }
    std::optional<core::Reply> answer(std::uint64_t caller, int ms = 5000) {
        for (const std::uint64_t end = now_ns() + static_cast<std::uint64_t>(ms) * MS; now_ns() < end; Sleep(1)) {
            const std::lock_guard lock(mutex);
            for (const auto& [who, reply] : answers) {
                if (who == caller) return reply;
            }
        }
        return {};
    }
    core::Reply say(core::Request r) { return answer(ask(std::move(r))).value_or(refusal("no answer")); }
    core::Reply change(string_view patch) { return say(core::ask::Change{value(patch)}); }
    core::reply::Look look() {
        const core::Reply r = say(core::ask::Look{});
        return std::holds_alternative<core::reply::Look>(r) ? std::get<core::reply::Look>(r) : core::reply::Look{};
    }
    void choose(TrayAsk a) {
        if (a.kind == TrayAsk::Kind::Hidden && a.on) curtain->fall();
        const std::lock_guard lock(mutex);
        tray.push_back(a);
        SetEvent(tray_event);
    }
    void press(Event::Kind k) {
        const std::lock_guard lock(mutex);
        events.push_back({k, {}});
    }
    template <class F>
    static bool soon(F&& f, int ms = 5000) {
        for (const std::uint64_t end = now_ns() + static_cast<std::uint64_t>(ms) * MS; now_ns() < end; Sleep(1)) {
            if (f()) return true;
        }
        return f();
    }
};

bool ok(const core::Reply& r) { return std::holds_alternative<core::reply::Ok>(r); }
const string* error(const core::Reply& r) {
    const auto* e = std::get_if<core::reply::Error>(&r);
    return e ? &e->why.text : nullptr;
}

struct FakeDoor final : Door {
    World& w;
    explicit FakeDoor(World& world) : w(world) {}
    void* ready() const override { return w.door_event; }
    std::uint32_t rest() const override { return INFINITE; }
    std::optional<Asked> poll() override {
        const std::lock_guard lock(w.mutex);
        if (w.asked.empty()) return {};
        Asked a = std::move(w.asked.front());
        w.asked.erase(w.asked.begin());
        return a;
    }
    void answer(std::uint64_t caller, const core::Reply& reply) override {
        const std::lock_guard lock(w.mutex);
        w.answers.emplace_back(caller, reply);
    }
    void changed() override {}
    std::size_t callers() const override { return 0; }
    void set_rules(const Rules& r) override {
        const std::lock_guard lock(w.mutex);
        w.rules = r;
    }
    Sharing sharing() const override {
        const std::lock_guard lock(w.mutex);
        return {.rules = w.rules};
    }
};

struct FakeBooth final : Booth {
    World& w;
    explicit FakeBooth(World& world) : w(world) {}
    void* ready() const override { return nullptr; }
    void show(bool on) override { w.menus_up = on; }
    void show_remote() override { w.menus_up = true; }
    bool up() const override { return w.menus_up; }
    void keep_above(bool on) override { w.menus_above = on; }
    std::optional<FromMenus> next() override { return {}; }
    void answer(const core::Reply&) override {}
    void answer(const Sharing&) override {}
    void changed() override {}
};

struct FakeTray final : Tray {
    World& w;
    explicit FakeTray(World& world) : w(world) {}
    void* ready() const override { return w.tray_event; }
    std::optional<TrayAsk> next() override {
        const std::lock_guard lock(w.mutex);
        if (w.tray.empty()) return {};
        const TrayAsk a = w.tray.front();
        w.tray.erase(w.tray.begin());
        return a;
    }
    std::optional<string> trouble() override { return {}; }
    void set_status(const TrayStatus& s) override {
        const std::lock_guard lock(w.mutex);
        w.status = s;
    }
    bool put_text(string_view text) override {
        w.clipboard = text;
        return true;
    }
};

struct FakeReading final : Reading {
    std::optional<std::uint32_t> id;
    string source;
    std::thread::id home;
    std::optional<std::uint32_t> pattern() const override { return id; }
    void open(string_view text) override {
        source = text;
        home = std::this_thread::get_id();
    }
    ~FakeReading() override { CHECK(source.empty() || home == std::this_thread::get_id()); }
};

struct FakeContent final : Content {
    World& w;
    string root, playing;
    bool held = false, wants = false, is_blank = true, still = false;
    std::vector<std::shared_ptr<const core::catalog::Pattern>> all;
    std::vector<string> themes;
    FakeContent(World& world, string r) : w(world), root(std::move(r)) {}
    void update(const core::catalog::Update& u) override {
        for (const auto& t : u.themes) {
            themes.push_back(t->name);
            is_blank &= t->pictures.empty();
        }
    }
    void patterns(std::span<const std::shared_ptr<const core::catalog::Pattern>> p) override {
        all.assign(p.begin(), p.end());
        wants |= playing.empty();
    }
    void apply(const core::Show& s, float) override { still = s.paused || s.screen == core::Screen::Hidden; }
    std::unique_ptr<Reading> order() override {
        if (!std::exchange(wants, false) || all.empty()) return nullptr;
        auto r = std::make_unique<FakeReading>();
        r->id = all[0]->id;
        return r;
    }
    std::unique_ptr<Reading> play() override {
        ++w.plays;
        return std::make_unique<FakeReading>();
    }
    void release() override { held = false; }
    void take(Reading& r) override {
        ++w.takes;
        const auto& f = static_cast<FakeReading&>(r);
        playing = f.source;
        held = !f.id;
    }
    void next_themes() override {}
    void bring_theme(const std::string& name) override { w.brought = name; }
    void turn(std::uint64_t) override { ++w.loops; }
    void frame(std::uint64_t ns) override { CHECK(!still || ns == 0); }
    void resize(Size) override {}
    bool busy() const override { return false; }
    bool begun() const override { return !themes.empty(); }
    bool blank() const override { return is_blank; }
    bool troubled() const override { return false; }
    void see(Seen& s) const override {
        s.pattern = playing.substr(0, playing.find('\n'));
        s.held = held;
        s.themes = themes;
    }
};

struct FakePainter final : Painter {
    World& w;
    explicit FakePainter(World& world) : w(world) { }
    ~FakePainter() override {
        if (developer.joinable()) developer.join();
    }
    std::thread developer;
    std::atomic<bool> busy = false;
    void style(const core::Show&) override {}
    bool reclaim(Content&) override { return true; }
    void follow(const string&) override {}
    bool turn(Content&, string_view notice) override {
        const std::lock_guard lock(w.mutex);
        w.notice = notice;
        return false;
    }
    bool waits() const override { return false; }
    void paint(const Target&, Content&) override {}
    bool shown() const override { return true; }
    bool photograph(std::uint32_t side, Size whole, Content&, std::function<void(string)> got) override {
        if (busy) return false;
        if (developer.joinable()) developer.join();
        busy = true;
        const std::uint32_t wide = side ? std::min(side, whole.width) : whole.width;
        developer = std::thread([this, wide, got = std::move(got)] {
            Sleep(static_cast<DWORD>(w.fetch_ms));
            got(w.fail_shots ? string() : string{static_cast<char>(wide >> 8), static_cast<char>(wide), 9});
            busy = false;
        });
        return true;
    }
};

struct FakeScreen final : Stage {
    World& w;
    Wanted now;
    explicit FakeScreen(World& world) : w(world) {}
    void open(Wanted& wanted) override {
        now = wanted;
        w.hidden = wanted.hidden;
        w.shows += !wanted.hidden;
    }
    std::optional<Event> poll() override {
        const std::lock_guard lock(w.mutex);
        if (w.events.empty()) return {};
        const Event e = w.events.front();
        w.events.erase(w.events.begin());
        return e;
    }
    Change reconcile(Wanted& wanted) override {
        Change c;
        if (wanted.hidden != now.hidden) {
            if (wanted.hidden) w.hidden_at = now_ns();
            w.hidden = wanted.hidden;
            c.showed = !wanted.hidden;
            w.shows += c.showed;
        }
        now = wanted;
        return c;
    }
    void cover_display() override {}
    void hide() override { w.hidden = true; }
    Size size() override { return {w.screen_width, 1080}; }
    bool minimised() override { return false; }
    void present() override {
        ++w.frames;
        Sleep(static_cast<DWORD>(w.present_ms));
    }
    void pace_externally(bool) override {}
    void* window() override { return this; }
};

struct NoHeadset final : Headset {
    void update() override {}
    bool paces() const override { return false; }
    Size eye_size() const override { return {}; }
    void render(const std::function<void(const Target&)>&) override {}
    bool idle() override { return false; }
    bool desktop_due() override { return true; }
    string status() const override { return {}; }
};

struct FakeVoice final : Voice {
    World& w;
    explicit FakeVoice(World& world) : w(world) {}
    void set(const core::Sound&, bool still) override {
        if (still && !w.silent) w.silent_at = now_ns();
        w.silent = still;
    }
};

struct FakeParts final : Parts {
    World& w;
    explicit FakeParts(World& world) : w(world) {}
    std::unique_ptr<Voice> voice() override { return std::make_unique<FakeVoice>(w); }
    std::unique_ptr<Content> content(const string& root, const Content*, string&) override {
        ++w.folders;
        return std::make_unique<FakeContent>(w, root);
    }
    std::unique_ptr<Stage> screen(string&) override { return std::make_unique<FakeScreen>(w); }
    std::unique_ptr<Painter> painter(Stage&, Content&, string&) override { return std::make_unique<FakePainter>(w); }
    std::unique_ptr<Headset> headset() override { return std::make_unique<NoHeadset>(); }
    std::unique_ptr<Door> door(string&) override { return std::make_unique<FakeDoor>(w); }
    std::unique_ptr<Booth> booth() override { return std::make_unique<FakeBooth>(w); }
    std::unique_ptr<Tray> tray(Curtain& c) override {
        w.curtain = &c;
        return std::make_unique<FakeTray>(w);
    }
    std::uint32_t refresh_hz(void*) override { return 240; }
};

// The whole player on a real folder, on a thread of its own.
struct Playing {
    World w;
    FakeParts parts{w};
    Folder folder;
    Figures figures;
    string why = "still playing";
    std::thread thread;
    explicit Playing(string_view settings = "", bool hidden = false, bool picture = true) {
        if (!settings.empty()) folder.put("show.json", settings);
        if (picture) folder.put("a.png", "1");
        thread = std::thread([this, hidden] { why = play({.path = folder.root, .hidden = hidden, .began = now_ns()}, parts, figures); });
        // The first answer tells that everybody is there.
        World::soon([&] { return !w.look().now.pattern.empty(); });
    }
    ~Playing() { end(); }
    string end() {
        if (thread.joinable()) {
            w.say(core::ask::Quit{});
            thread.join();
        }
        return why;
    }
};

// ---- The desk and the keeper ----

core::Screen screen_of(const core::reply::Look& l) { return l.show.screen; }

TEST("being hidden is no setting") {
    const auto split = [](const char* text, core::Screen now) {
        core::Json patch = value(text);
        const Seeing s = split_screen(patch, now);
        return std::pair{core::write(patch), s};
    };
    CHECK(split(R"({"screen":"hidden","fps":90})", core::Screen::Full) == std::pair{string(R"({"fps":90})"), Seeing::Hide});
    CHECK(split(R"({"screen":"overlay"})", core::Screen::Full) == std::pair{string(R"({"screen":"overlay"})"), Seeing::Show});
    // The menus go back to what was there before with this, which is nothing to save.
    CHECK(split(R"({"screen":"window"})", core::Screen::Window) == std::pair{string("{}"), Seeing::Show});
    CHECK(split(R"({"screen":null})", core::Screen::Full) == std::pair{string(R"({"screen":null})"), Seeing::Show});
    CHECK(split(R"({"fps":90})", core::Screen::Full) == std::pair{string(R"({"fps":90})"), Seeing::Same});
}

TEST("saving while hidden keeps the screen that the owner chose") {
    Playing p(R"({"screen":"window"})");
    CHECK(ok(p.w.change(R"({"screen":"hidden"})")));
    CHECK(screen_of(p.w.look()) == core::Screen::Hidden && !p.w.look().now.changed);
    CHECK(ok(p.w.change(R"({"fps":90})")) && ok(p.w.say(core::ask::Save{})) && ok(p.w.change(R"({"screen":null})")));
    const auto l = p.w.look();
    CHECK(screen_of(l) == core::Screen::Window && l.now.file == "show.json" && l.show.fps == 90);
    const string text = p.folder.get("show.json");
    CHECK(text.find("window") != string::npos && text.find("90") != string::npos && text.find("hidden") == string::npos);
    CHECK(p.end().empty());
}

TEST("one that was started hidden saves no trace of it, and shows itself when a screen is chosen") {
    Playing p("", true);
    CHECK(screen_of(p.w.look()) == core::Screen::Hidden && p.w.hidden && p.w.shows == 0);
    CHECK(ok(p.w.change(R"({"paused":true})")) && ok(p.w.say(core::ask::Save{})));
    // A wrong name shows nothing.
    CHECK(error(p.w.change(R"({"screen":"sideways"})")) && screen_of(p.w.look()) == core::Screen::Hidden && p.w.shows == 0);
    CHECK(ok(p.w.change(R"({"screen":"overlay"})")));
    CHECK(screen_of(p.w.look()) == core::Screen::Overlay && World::soon([&] { return !p.w.hidden; }));
    const string text = p.folder.get("show.json");
    CHECK(text.find("paused") != string::npos && text.find("screen") == string::npos);
}

TEST("patterns are read, refused with their place, played and let go, and other folders opened") {
    Playing p;
    const core::Reply read = p.w.say(core::ask::Read{"accelerate"});
    CHECK(std::holds_alternative<core::reply::Source>(read) && std::get<core::reply::Source>(read).text.find("pattern accelerate") != string::npos);
    CHECK(error(p.w.say(core::ask::Read{"none"})));
    const core::Reply bad = p.w.say(core::ask::Play{"pattern x for 8s {\n  evry 1s { image }\n}\n"});
    CHECK(error(bad) && std::get<core::reply::Error>(bad).why.line == 2);
    CHECK(ok(p.w.say(core::ask::Play{"pattern mine for 8s { image }\n"})));
    CHECK(World::soon([&] { return p.w.look().now.held && p.w.look().now.pattern == "pattern mine for 8s { image }"; }));
    CHECK(ok(p.w.say(core::ask::Play{" \n"})) && World::soon([&] { return !p.w.look().now.held; }));
    CHECK(error(p.w.say(core::ask::Open{"C:\\no\\such\\folder"})));
    Folder other;
    other.put("b.png", "1");
    other.put("night.json", R"({"fps":33})");
    CHECK(ok(p.w.say(core::ask::Open{other.root + "\\night.json"})));
    CHECK(World::soon([&] { return !p.w.look().now.pattern.empty(); }));
    const auto l = p.w.look();
    CHECK(l.now.file == "night.json" && l.show.fps == 33 && l.now.folder.size() == other.root.size() && l.now.themes.size() == 1);
    CHECK(p.w.folders == 3);
}

TEST("of many patterns asked for at once only the last is opened") {
    Playing p;
    p.w.present_ms = 50;
    std::vector<std::uint64_t> all;
    for (int i = 0; i < 200; ++i) all.push_back(p.w.ask(core::ask::Play{"pattern n" + std::to_string(i) + " for 8s { image }"}));
    CHECK(ok(p.w.answer(all.back()).value()));
    CHECK(World::soon([&] { return p.w.look().now.pattern == "pattern n199 for 8s { image }"; }));
    CHECK(p.w.plays < 50);
}

// ---- Hiding ----

TEST("Escape hides within a frame, closes the menus, and is no change of the settings") {
    Playing p;
    CHECK(World::soon([&] { return p.w.frames > 5; }) && !p.w.hidden && !p.w.silent);
    p.w.press(Event::Kind::F2);
    CHECK(World::soon([&] { return p.w.menus_up; }));
    const auto at = now_ns();
    p.w.press(Event::Kind::Escape);
    CHECK(World::soon([&] { return p.w.hidden && p.w.silent; }));
    CHECK(p.w.hidden_at - at < 40 * MS && p.w.silent_at - at < 40 * MS);
    CHECK(World::soon([&] { return !p.w.menus_up; }));
    const auto l = p.w.look();
    CHECK(l.show.screen == core::Screen::Hidden && !l.now.changed);
    p.w.choose({TrayAsk::Kind::Hidden, false});
    CHECK(World::soon([&] { return !p.w.hidden && !p.w.silent; }));
}

TEST("the keys at the player pause, mute and lay it over the desktop, and take that back") {
    Playing p;
    CHECK(World::soon([&] { return p.w.frames > 5; }));
    const core::Screen before = p.w.look().show.screen;
    for (const bool on : {true, false}) {
        for (const auto key : {Event::Kind::Pause, Event::Kind::Mute, Event::Kind::Overlay}) p.w.press(key);
        CHECK(World::soon([&] {
            const core::Show s = p.w.look().show;
            return s.paused == on && s.sound.mute == on && s.screen == (on ? core::Screen::Overlay : before);
        }));
    }
}

TEST("hiding waits for nobody, whatever others send meanwhile") {
    Playing p;
    CHECK(World::soon([&] { return p.w.frames > 5; }));
    // The largest patterns that may come from here, looks, pictures and changes of what is shown.
    string large = "pattern x for 8s { image }";
    large += string((1 << 20) - 100, ' ') + "# end";
    std::atomic<bool> stop = false;
    std::thread flood([&] {
        while (!stop) {
            {
                const std::lock_guard lock(p.w.mutex);
                if (p.w.answers.size() > 4000) p.w.answers.clear();
            }
            p.w.ask(core::ask::Play{large});
            p.w.ask(core::ask::Look{});
            p.w.ask(core::ask::Picture{400});
            p.w.ask(core::ask::Change{value(R"({"zoom":0.3})")});
            Sleep(1);
        }
    });
    Sleep(300);
    std::uint64_t worst = 0;
    Sleep(300);
    for (int i = 0; i < 5; ++i) {
        const auto at = now_ns();
        p.w.choose({TrayAsk::Kind::Hidden, true});
        CHECK(World::soon([&] { return p.w.hidden && p.w.silent; }));
        worst = std::max({worst, p.w.hidden_at - at, p.w.silent_at - at});
        Sleep(20);
        CHECK(p.w.hidden);
        p.w.choose({TrayAsk::Kind::Hidden, false});
        CHECK(World::soon([&] { return !p.w.hidden; }));
        Sleep(30);
    }
    stop = true;
    flood.join();
    std::printf("  hidden after at most %.1f ms\n", static_cast<double>(worst) / 1e6);
    CHECK(worst < 50 * MS);
}

TEST("what was asked before the last hiding does not bring the picture back") {
    World w;
    FakeParts parts(w);
    Lines lines;
    Desk d(false, lines, parts);
    lines.desk.post(Facts{.show = {}});
    d.turn();
    w.ask(core::ask::Change{value(R"({"screen":"overlay"})")});
    lines.curtain.fall();
    d.turn();
    // Hidden again while the settings are being changed.
    lines.curtain.fall();
    Facts f;
    f.show.screen = core::Screen::Overlay;
    lines.desk.post(std::move(f));
    lines.desk.post(desk::Said{core::reply::Ok{}});
    d.turn();
    CHECK(lines.curtain.down() && w.answers.size() == 1 && ok(w.answers[0].second));
    // And when nothing came between, it does.
    w.ask(core::ask::Change{value(R"({"screen":"full"})")});
    d.turn();
    CHECK(lines.curtain.down());
    lines.desk.post(desk::Said{core::reply::Ok{}});
    d.turn();
    CHECK(!lines.curtain.down());
}

TEST("a file that says hidden can be revealed") {
    Playing p(R"({"screen":"hidden"})");
    CHECK(p.w.hidden && p.w.status.hidden);
    p.w.choose({TrayAsk::Kind::Hidden, false});
    CHECK(World::soon([&] { return !p.w.hidden; }) && p.w.look().show.screen == core::Screen::Full && p.w.look().now.changed);
}

TEST("the tray's ticks, going back from an overlay, and the pairing code only while it is of use") {
    Playing p(R"({"screen":"window"})");
    p.w.choose({TrayAsk::Kind::Overlay, true});
    p.w.choose({TrayAsk::Kind::Paused, true});
    p.w.choose({TrayAsk::Kind::CopyCode});
    const auto status = [&] {
        const std::lock_guard lock(p.w.mutex);
        return p.w.status;
    };
    CHECK(World::soon([&] { return status() == TrayStatus{false, true, true, false, true}; }) && p.w.clipboard.empty() && p.w.menus_above);
    p.w.choose({TrayAsk::Kind::Overlay, false});
    CHECK(World::soon([&] { return p.w.look().show.screen == core::Screen::Window && !p.w.menus_above; }));
    p.w.choose({TrayAsk::Kind::Remote, true});
    p.w.choose({TrayAsk::Kind::CopyCode});
    CHECK(World::soon([&] { return status().remote && p.w.clipboard == "K7QD-M2XP-9RTW-4HJC" && p.w.menus_up; }));
    p.w.choose({TrayAsk::Kind::Quit});
    p.thread.join();
    CHECK(p.why.empty() && p.w.hidden);
}

// ---- Answers and pictures ----

TEST("each answer goes to who asked for it, whichever comes first, and one look answers all before it") {
    World w;
    FakeParts parts(w);
    Lines lines;
    Desk d(true, lines, parts);
    const auto preview = w.ask(core::ask::Picture{384}), second = w.ask(core::ask::Picture{384}), file = w.ask(core::ask::See{"x.png"});
    d.turn();
    std::vector<std::uint64_t> no;
    while (auto m = lines.stage.take()) no.push_back(std::get<stage::Picture>(*m).no);
    CHECK(no.size() == 3);
    // The file is there before the second preview.
    lines.desk.post(desk::Drawn{no[0], core::reply::Picture{{1}}});
    lines.desk.post(desk::Drawn{no[2], core::reply::Ok{}});
    d.turn();
    CHECK(w.answers.size() == 2 && w.answers[0].first == preview && w.answers[1].first == file && ok(w.answers[1].second));
    const auto a = w.ask(core::ask::Look{}), b = w.ask(core::ask::Look{}), c = w.ask(core::ask::Look{});
    d.turn();
    no.clear();
    while (auto m = lines.stage.take()) no.push_back(std::get<stage::Look>(*m).no);
    // The last was asked after the frame.
    lines.desk.post(desk::Seen{no[1], {}});
    d.turn();
    CHECK(w.answers.size() == 4 && w.answers[2].first == a && w.answers[3].first == b);
    lines.desk.post(desk::Seen{no[2], {}});
    d.turn();
    CHECK(w.answers.size() == 5 && w.answers[4].first == c);
    (void)second;
}

TEST("an answer comes within a millisecond or two of a frame, and idling costs next to nothing") {
    Playing p(R"({"paused":true})");
    Sleep(1200);
    const int before = p.w.loops;
    const int frames = p.w.frames;
    Sleep(2000);
    const int loops = p.w.loops - before;
    std::printf("  paused: %d loops and %d frames in 2 s\n", loops, p.w.frames - frames);
    CHECK(loops <= 40 && p.w.frames - frames >= 1);
    std::uint64_t sum = 0;
    for (int i = 0; i < 50; ++i) {
        const auto at = now_ns();
        const auto id = p.w.ask(core::ask::Read{"accelerate"});
        while (true) {
            const std::lock_guard lock(p.w.mutex);
            if (std::any_of(p.w.answers.begin(), p.w.answers.end(), [&](const auto& x) { return x.first == id; })) break;
        }
        sum += now_ns() - at;
    }
    std::printf("  an answer from the folder takes %.3f ms\n", static_cast<double>(sum) / 50e6);
    CHECK(sum / 50 < 5 * MS);
}

TEST("pictures reach files and callers, a wrong path and a card that fails are said") {
    Playing p;
    CHECK(ok(p.w.say(core::ask::See{p.folder.root + "/shot.png"})) && p.folder.get("shot.png") == string("\x07\x80\x09", 3));
    const auto r = p.w.say(core::ask::Picture{300});
    CHECK(std::holds_alternative<core::reply::Picture>(r) && std::get<core::reply::Picture>(r).png == std::vector<std::uint8_t>{1, 44, 9});
    const auto bad = p.w.say(core::ask::See{p.folder.root + "/no/such.png"});
    CHECK(error(bad) && error(bad)->find("could not be written") != string::npos);
    p.w.fail_shots = true;
    CHECK(error(p.w.say(core::ask::Picture{300})));
}

TEST("whoever still waits for a picture is told of the end") {
    for (int pause = 0; pause < 60; pause += 10) {
        Playing p;
        p.w.fetch_ms = 30;
        std::vector<std::uint64_t> all;
        for (int i = 0; i < 6; ++i) all.push_back(p.w.ask(core::ask::See{p.folder.root + "/shot" + std::to_string(i) + ".png"}));
        for (int i = 0; i < 3; ++i) all.push_back(p.w.ask(core::ask::Picture{384}));
        Sleep(static_cast<DWORD>(pause));
        CHECK(p.end().empty());
        for (const auto id : all) CHECK(p.w.answer(id, 50));
    }
}

TEST("a folder that is not there ends the player, and an empty one says what to do") {
    World w;
    FakeParts parts(w);
    Figures f;
    const string why = play({.path = "C:\\no\\such\\folder", .began = now_ns()}, parts, f);
    CHECK(why == "C:/no/such/folder cannot be opened: it is not there" && w.shows == 0);
    Playing p("", false, false);
    const auto said = [&](string_view text) {
        return World::soon([&] {
            const std::lock_guard lock(p.w.mutex);
            return text.empty() ? p.w.notice.empty() : p.w.notice.starts_with(text);
        });
    };
    CHECK(said("There are no pictures or films in this folder yet."));
    p.folder.put("a.png", "1");
    CHECK(said(""));
}

}  // namespace

int main() { return check::run(); }
