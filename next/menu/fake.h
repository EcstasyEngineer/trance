// A made-up show and a player that answers for it, so that the menus can be tried with nothing running. The tests, the pictures and the
// demo use the same one, and it is the one in blood/menu/demo.blood.
#pragma once

#include <map>

#include "menu/model.h"
#include "menu/ui.h"

namespace menu::fake {

extern const std::string_view DRIFT, BROKEN;

// A disk that is only in memory.
struct Memory final : show::Disk {
    struct Kept {
        std::string bytes;
        std::uint64_t time;
    };
    std::map<std::string, Kept> files;
    std::uint64_t now = 1;
    show::Error list(const std::string& folder, std::vector<show::Found>& into) override;
    bool there(const std::string& path) override { return files.contains(path); }
    bool finished(const std::string&) override { return true; }
    show::Error read(const std::string& path, size_t most, std::string& into) override;
    show::Error replace(const std::string& path, std::string_view bytes) override;
    std::unique_ptr<show::Watch> watch(const std::string&) override { return nullptr; }
    std::string text(const std::string& path) { return there(path) ? files[path].bytes : std::string(); }
};

// A player with a file and changes over it but no pictures.
struct Player {
    std::string file;
    core::Json layer{.kind = core::Json::Kind::Object};
    core::Now now;
    Sharing sharing;
    std::vector<Seat> seats;
    // Every request, oldest first.
    std::vector<core::Request> heard;
    bool gone = false;
    // What it was started with.
    std::optional<std::string> started;
    // From before a theme could be brought in by name.
    bool old = false;
    core::Show settings() const;
    Answer answer(const Question& q);

private:
    core::Reply reply(const core::Request& r);
};
// `extra` themes are added to the named ones, to see how a large library behaves.
Player sample(size_t extra);
void furnish(Memory& disk);
// Reads what `furnish` calls pictures, and what the player calls one of its screen.
Still read(std::span<const std::uint8_t> bytes, std::uint32_t side);

// A clip of three pictures, each of one shade.
std::unique_ptr<Moving> plays(const std::string& path, std::string& why);

// The menus with a made-up player and no window.
struct Bench final : ui::Clipboard {
    Model m;
    Player f;
    Memory disk;
    std::uint64_t now = 10'000;
    float w = WIDTH, h = HEIGHT;
    ui::Texts texts;
    ui::Scene scene{texts};
    std::string clip;
    size_t settle = 0;
    bool quit = false;

    Bench(bool remote, size_t extra);
    // Goes on until there is nothing left to ask or to do, and says the page.
    void after();
    // Does what the window does with one action.
    void act(Act a);
    void go(Section s) { act({.what = Act::Do::Go, .section = s}); }
    void event(const ui::Event& e);
    void key(std::uint32_t key, Mods mods = {}) { event({.kind = ui::Event::Kind::Key, .key = key, .mods = mods}); }
    void type(std::string_view text) { event({.kind = ui::Event::Kind::Text, .text = std::string(text)}); }
    void press(ui::Id id);
    void size(float width, float height);
    std::vector<core::Request> heard() { return std::exchange(f.heard, {}); }
    const ui::Node* find(ui::Id id) const { return scene.find(id); }
    std::string get() override { return clip; }
    void put(const std::string& text) override { clip = text; }
};

// Draws a page without a window, `scale` times as large, and keeps it as a PNG. False when it cannot.
bool save(Bench& b, const std::wstring& path, float scale);
int shots(const std::wstring& folder);
// How long pages take to say and to draw, in memory.
int bench();

}  // namespace menu::fake
