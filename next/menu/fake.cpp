#include "menu/fake.h"

#include <algorithm>
#include <cmath>

#include "json/json.h"
#include "lang/lang.h"

namespace menu::fake {

using std::string;
using std::string_view;

const string_view DRIFT = R"(# Pictures drift closer, with a word on every second one.
pattern drift for 24s {
  input swirl 0..4 = 1.5                 # how fast the spiral turns
  input picture_time 0.3s..4s = 1s       # how long each picture stays
  input depth 0..0.9 = 0.4
  input words 0..1 = 0.5

  every picture_time {
    image zoom 0 -> depth
    word every 2nd chance words show 0..0.5
  }
  spiral speed swirl
}
)";
const string_view BROKEN = "pattern custom_1 for 8s {\n  every 0.5 { image }\n}\n";

show::Error Memory::list(const string& folder, std::vector<show::Found>& into) {
    into.clear();
    const string from = folder + "/";
    bool any = false;
    for (const auto& [path, kept] : files) {
        if (!path.starts_with(from)) continue;
        any = true;
        const string name = path.substr(from.size());
        if (name.find('/') == string::npos) into.push_back({name, show::What::File, kept.bytes.size(), kept.time});
    }
    return any ? 0u : 3u;
}
show::Error Memory::read(const string& path, size_t most, string& into) {
    into.clear();
    // As on Windows, whatever the case of the letters.
    for (const auto& [p, kept] : files) {
        if (!show::same_name(p, path)) continue;
        if (kept.bytes.size() > most) return show::TOO_LONG;
        into = kept.bytes;
        return 0;
    }
    return 2;
}
show::Error Memory::replace(const string& path, string_view bytes) {
    files[path] = {string(bytes), ++now};
    return 0;
}

core::Show Player::settings() const {
    core::Misread why;
    return json::resolve(file, layer, why).value_or(core::Show{});
}

core::Reply Player::reply(const core::Request& request) {
    namespace q = core::ask;
    namespace r = core::reply;
    heard.push_back(request);
    const auto error = [](string text) { return r::Error{{.text = std::move(text)}}; };
    if (std::holds_alternative<q::Look>(request)) return r::Look{settings(), now};
    if (const auto* change = std::get_if<q::Change>(&request)) {
        core::Json next = core::overlay(layer, change->show);
        core::Misread why;
        if (!json::resolve(file, next, why)) return error(why.why);
        layer = std::move(next);
        now.changed = true;
        const core::Show show = settings();
        for (core::Dial& d : now.inputs) {
            const float* to = menu::find(show.inputs, d.name);
            d.goal = to ? *to : d.start;
        }
    } else if (std::holds_alternative<q::Save>(request)) {
        file = core::write(settings());
        layer = json::object();
        now.changed = false;
    } else if (std::holds_alternative<q::Reset>(request)) {
        layer = json::object();
        now.changed = false;
    } else if (std::holds_alternative<q::Next>(request)) {
        // As in the player: the first of the two goes, and the next in the list comes.
        const auto& all = now.found_themes;
        const string last = now.themes.back();
        const auto at = static_cast<size_t>(std::find(all.begin(), all.end(), last) - all.begin()) + 1;
        now.themes = {last, all[at % all.size()]};
    } else if (const auto* bring = std::get_if<q::Bring>(&request)) {
        if (old) return error("expected a request, but found text");
        if (std::find(now.found_themes.begin(), now.found_themes.end(), bring->theme) == now.found_themes.end()) return error("there is no theme called " + bring->theme);
        now.themes = {now.themes.back(), bring->theme};
    } else if (const auto* play = std::get_if<q::Play>(&request)) {
        lang::Error why;
        if (!play->source.empty() && !lang::read(play->source, why)) return r::Error{{.line = why.line, .col = why.col, .text = why.message}};
    } else if (const auto* open = std::get_if<q::Open>(&request)) {
        now.folder = open->folder;
    } else if (const auto* read = std::get_if<q::Read>(&request)) {
        if (std::find(now.found_patterns.begin(), now.found_patterns.end(), read->pattern) == now.found_patterns.end()) return error("there is no " + read->pattern);
        return r::Source{"pattern " + read->pattern + " for 8s {\n  every 0.5s { image }\n}\n"};
    } else if (std::holds_alternative<q::Picture>(request)) {
        const string_view name = "PIC 320 180";
        return r::Picture{{name.begin(), name.end()}};
    }
    return r::Ok{};
}

Answer Player::answer(const Question& q) {
    if (const auto* start = std::get_if<ask::Start>(&q)) {
        started = start->folder;
        gone = false;
        return Joined{"This computer"};
    }
    if (gone) return Gone{"The other computer does not answer."};
    if (const auto* request = std::get_if<core::Request>(&q)) return reply(*request);
    if (const auto* share = std::get_if<ask::Share>(&q)) {
        sharing.rules = share->rules;
        if (sharing.rules.allow && sharing.rules.code.empty()) sharing.rules.code = "K7QD-M2XP-9RTW-4HJC";
    }
    if (std::holds_alternative<ask::Find>(q)) return Found{seats};
    if (const auto* call = std::get_if<ask::Call>(&q)) return Joined{call->place, call->place != "here"};
    if (std::holds_alternative<ask::Leave>(q)) return Found{};
    return sharing;
}

Player sample(size_t extra) {
    Player f;
    f.file = R"({
  "screen": "window", "fps": 120,
  "words": { "colour": "#FFDBF0", "say": ["let go", "deeper with every breath"] },
  "spiral": { "a": "#9E59F2", "b": "#141A40" },
  "sound": { "bed_db": -24 },
  "themes": { "coast": { "weight": 8 }, "coast/storm": { "weight": 4, "inherit": true, "skip": ["*.gif", "IMG_10074.jpg"] }, "city": { "on": false }, "city/rain": { "weight": 3 } },
  "patterns": { "slow_flash": { "weight": 5 }, "sub_text": { "weight": 5 }, "flash_text": { "on": false }, "drift": { "weight": 3 } },
  "inputs": { "swirl": 2.6, "depth": 0.75 }
})";
    f.now.folder = "D:/shows/evening";
    f.now.pattern = "drift";
    f.now.themes = {"coast", "coast/night"};
    f.now.found_themes = {"/", "coast", "coast/night", "coast/storm", "city", "city/rain", "city/rooftops at first light", "forest"};
    for (size_t i = 0; i < extra; ++i) f.now.found_themes.push_back("library/set " + std::to_string(1000 + i));
    f.now.found_patterns = {"accelerate", "slow_flash", "sub_text", "flash_text", "parallel", "super_parallel", "animation", "drift", "custom_1", "tide"};
    f.now.inputs = {{"swirl", 0, 4, 1.5f, 2.6f, 2.6f}, {"picture_time", 0.3f, 4, 1, 1, 1, true}, {"depth", 0, 0.9f, 0.4f, 0.75f, 0.75f}, {"words", 0, 1, 0.5f, 0.5f, 0.5f}};
    f.now.headset = "The headset is showing it too";
    f.now.notes = {{"custom_1.pattern", 2, 9, fault_in(BROKEN).value_or(Fault{}).text}, {"coast/storm/IMG_10222.jpg", 0, 0, "the file is damaged"}};
    f.sharing = {{true, false, "K7QD-M2XP-9RTW-4HJC"}, 1, {"192.168.1.20"}, ""};
    f.seats = {{"On this computer", "here", "D:/shows/evening", "", false}, {"living-room", "192.168.1.20", "", "K7QD-M2XP-9RTW-4HJC", true}, {"studio", "192.168.1.31", "", "", true}};
    return f;
}

void furnish(Memory& disk) {
    const string root = "D:/shows/evening/";
    disk.replace(root + "drift.pattern", DRIFT);
    disk.replace(root + "custom_1.pattern", BROKEN);
    for (int i = 0; i < 61; ++i) disk.replace(root + "coast/storm/IMG_" + std::to_string(10000 + i * 37) + ".jpg", "PIC 640 400");
    disk.replace(root + "coast/storm/surf.webm", "\x1a\x45\xdf\xa3");
    disk.replace(root + "coast/storm/loop.gif", "GIF89a");
    disk.replace(root + "coast/storm/words.txt", "salt air\nthe tide goes out\n");
}

// Soft diagonal bands, so a preview has something to show.
Still read(std::span<const std::uint8_t> bytes, std::uint32_t side) {
    Still s;
    unsigned w = 0, h = 0;
    if (std::sscanf(string(bytes.begin(), bytes.end()).c_str(), "PIC %u %u", &w, &h) != 2) return {.why = "It is damaged."};
    const float scale = std::min(1.0f, static_cast<float>(side) / static_cast<float>(std::max(w, h)));
    s.w = static_cast<std::uint32_t>(std::lround(static_cast<float>(w) * scale));
    s.h = static_cast<std::uint32_t>(std::lround(static_cast<float>(h) * scale));
    for (unsigned y = 0; y < s.h; ++y) {
        for (unsigned x = 0; x < s.w; ++x) {
            const float wave = (std::sin(static_cast<float>(x + y) / scale / 48) + 1) / 2;
            for (const float part : {40 + wave * 150, 60 + static_cast<float>(y) * 120 / static_cast<float>(s.h), 130 + (1 - wave) * 110, 255.0f}) s.rgba.push_back(static_cast<std::uint8_t>(part));
        }
    }
    return s;
}

std::unique_ptr<Moving> plays(const string& path, string& why) {
    struct Three final : Moving {
        int n = 0;
        bool next(Still& out, float& seconds) override {
            out = {160, 90, std::vector<std::uint8_t>(size_t{4} * 160 * 90, static_cast<std::uint8_t>(80 + 60 * (n++ % 3))), {}};
            seconds = 0.05f;
            return true;
        }
    };
    if (path.ends_with(".webm")) return std::make_unique<Three>();
    why = "It is damaged.";
    return nullptr;
}

Bench::Bench(bool remote, size_t extra) : f(sample(extra)) {
    furnish(disk);
    m.remote = remote;
    m.gone.clear();
    if (remote) {
        m.asks.push_back({.kind = Ask::Kind::Find});
        m.finding = true;
    }
    after();
}

void Bench::after() {
    for (int i = 0; i < 12; ++i) {
        bool busy = do_chores(m, disk, read);
        now += LOOK_SOON;
        while (const auto ask = next_ask(m, now)) {
            busy = true;
            got(m, f.answer(question_of(*ask)), read);
        }
        if (!busy) break;
    }
    scene.build(w, h, [this](ui::View& v) { draw(m, v); });
}

void Bench::act(Act a) {
    Wishes wishes;
    const Grid grid = a.grid;
    on(m, std::move(a), wishes);
    if (wishes.settle) settle = wishes.settle;
    if (wishes.quit) quit = true;
    if (m.copied) clip = *std::exchange(m.copied, {});
    if (std::exchange(m.wants_paste, false)) act({.what = Act::Do::Pasted, .text = clip, .grid = grid});
    after();
    if (wishes.scroll != 0) {
        scene.scroll(wishes.scroll);
        after();
    }
}

void Bench::event(const ui::Event& e) {
    std::vector<Act> acts;
    scene.input(e, *this, acts);
    for (Act& a : acts) act(std::move(a));
    after();
}

void Bench::press(ui::Id id) {
    std::vector<Act> acts;
    scene.press(id, acts);
    for (Act& a : acts) act(std::move(a));
}

void Bench::size(float width, float height) {
    w = width;
    h = height;
    after();
}

}  // namespace menu::fake
