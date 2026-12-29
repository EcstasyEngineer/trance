// Presses the real controls with no window on the desktop, against a made-up player and a folder that is only in memory. The tests are
// those of blood/menu, by the same names; those at the end are new.
#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

#include "json/check.h"
#include "json/json.h"
#include "menu/fake.h"
#include "menu/surface.h"
#include "menu/window.h"

using namespace menu;
using fake::Bench;
using fake::BROKEN;
using fake::DRIFT;
using ui::Id;
using ui::path;
using std::string;
using std::string_view;
using Do = Act::Do;
using EK = Edit::Kind;
using SK = Slot::Kind;
using TK = Touch::Kind;
using EvK = ui::Event::Kind;
namespace q = core::ask;

namespace {

constexpr Mods CTRL{.cmd = true}, SHIFT{.shift = true};
constexpr const char* ROOT = "D:/shows/evening/";

Act set(Edit e, bool done = true) { return {.what = Do::Set, .on = done, .edit = std::move(e)}; }
Act type(SK slot, string text, size_t at = 0) { return {.what = Do::Type, .slot = {slot, at}, .text = std::move(text)}; }
Act enter(SK slot) { return {.what = Do::Enter, .slot = {slot}}; }
Act open(Group g, string name) { return {.what = Do::Open, .group = g, .text = std::move(name)}; }
Act write(string text) { return {.what = Do::Sheet, .touch = {.kind = TK::Text, .text = std::move(text)}}; }

Id page(const Bench& b) { return page_id(b.m); }
Id body() { return path(0, "root", "body"); }
Id row_id(const Bench& b, size_t i) { return path(page(b), "list", "rows", i, "row"); }
// The control with this name for a screen reader.
Id named(const Bench& b, string_view name) {
    for (const ui::Node& n : b.scene.nodes())
        if (n.takes() && b.scene.spoken(n) == name) return n.id;
    return 0;
}
const string& words(const Bench& b) {
    static const string none;
    return b.m.draft ? b.m.draft->sheet.text : none;
}
template <class T>
bool asked(const std::vector<core::Request>& all) {
    return std::any_of(all.begin(), all.end(), [](const core::Request& r) { return std::holds_alternative<T>(r); });
}
core::Theme theme(const Bench& b, string_view name) {
    const core::Show s = b.f.settings();
    const core::Theme* t = menu::find(s.themes, name);
    return t ? *t : core::Theme{};
}
float input(const Bench& b, string_view name) {
    const core::Show s = b.f.settings();
    const float* x = menu::find(s.inputs, name);
    return x ? *x : -1;
}
void pointer(Bench& b, EvK kind, float x, float y, int clicks = 1, Mods mods = {}) { b.event({.kind = kind, .x = x, .y = y, .clicks = clicks, .mods = mods}); }
void click(Bench& b, float x, float y, int clicks = 1) {
    pointer(b, EvK::Down, x, y, clicks);
    pointer(b, EvK::Up, x, y, clicks);
}

// What is wrong with a page as it lies: something out of its place, over its neighbour, or cut off.
string layout_fault(Bench& b) {
    const auto& nodes = b.scene.nodes();
    for (size_t i = 0; i < nodes.size(); ++i) {
        const ui::Node& n = nodes[i];
        const string where = "node " + std::to_string(i) + " \"" + string(b.scene.words(n)) + "\"";
        if (i > 0) {
            const ui::Node& p = nodes[n.parent];
            if (!p.box.clip && (n.at.x < p.at.x - 0.6f || n.at.right() > p.at.right() + 0.6f)) return where + " sticks out sideways";
            if (!p.box.clip && p.kind != ui::Node::Kind::Scroll && n.at.bottom() > p.at.bottom() + 0.6f) return where + " sticks out below";
        }
        if (n.kind == ui::Node::Kind::Row)
            for (size_t j = i + 1; j < n.end && nodes[j].end < n.end; j = nodes[j].end)
                if (nodes[j].at.right() > nodes[nodes[j].end].at.x + 0.6f) return where + " has children on top of each other";
        const bool cut = n.kind == ui::Node::Kind::Button ? n.line > n.at.w - n.box.pad.l - n.box.pad.r + 1 : n.kind == ui::Node::Kind::Text && !n.wrapped && n.line > n.at.w - n.box.pad.l - n.box.pad.r + 1;
        // The verdict under the editor is one line, whatever it says.
        if (n.kind == ui::Node::Kind::Text && n.wrapped && b.scene.words(n).find(' ') == string_view::npos) return where + " breaks inside of a word";
        if (cut && n.id != path(body(), "editor", "verdict")) return where + " is cut off";
    }
    return {};
}
#define CHECK_LAYOUT(b)                                        \
    do {                                                       \
        const string fault = layout_fault(b);                  \
        if (!fault.empty()) std::printf("%s\n", fault.c_str()); \
        CHECK(fault.empty());                                  \
    } while (false)

}  // namespace

TEST("every page fits at the smallest and at a large size") {
    for (const bool large : {false, true}) {
        const float w = large ? 1400 : MIN_W, h = large ? 900 : MIN_H;
        for (size_t s = 0; s < SECTIONS; ++s) {
            Bench b(false, 300);
            b.size(w, h);
            b.go(static_cast<Section>(s));
            CHECK_LAYOUT(b);
            CHECK(b.find(page(b)));
        }
        for (int step = 0; step < 4; ++step) {
            Bench b(true, 300);
            b.size(w, h);
            if (step > 0) b.act({.what = Do::Call, .text = "living-room", .code = "x"});
            if (step == 2) b.go(Section::Themes), b.act(open(Group::Theme, "coast"));
            if (step == 3) b.f.gone = true, b.now += 5000, b.after();
            CHECK_LAYOUT(b);
            CHECK(b.find(page(b)));
        }
    }
}

TEST("a drag sends one partial change per turn, and nothing but what moved") {
    Bench b(false, 0);
    b.heard();
    const ui::Rect at = b.find(path(page(b), "dials", "look", "zoom", "slider"))->at;
    const float y = at.y + at.h / 2;
    pointer(b, EvK::Down, at.x + 40, y);
    pointer(b, EvK::Move, at.x + 90, y);
    CHECK(b.m.dragging);
    const auto moving = b.heard();
    CHECK(!moving.empty());
    for (const core::Request& r : moving) {
        const auto* change = std::get_if<q::Change>(&r);
        CHECK(change && change->show.members.size() == 1 && change->show.members[0].first == "zoom");
    }
    pointer(b, EvK::Up, at.x + 90, y);
    CHECK(!b.m.dragging && b.m.now.changed);
    const auto end = b.heard();
    CHECK(end.size() == 2 && std::holds_alternative<q::Look>(end[1]));
    CHECK(b.m.show == b.f.settings());
}

TEST("on, only and weight reach the player, and a name with a slash stays one name") {
    Bench b(false, 0);
    b.go(Section::Themes);
    b.press(path(row_id(b, 2), "on"));
    CHECK(!theme(b, "coast/night").on);
    b.press(path(row_id(b, 2), "only"));
    b.press(path(row_id(b, 1), "only"));
    CHECK(theme(b, "coast").only && theme(b, "coast").weight == 8);
    // One that is off does not play even with Only.
    CHECK(share_of(pool_of(b.m.show, Group::Theme, b.m.now.found_themes), row_of(b.m.show, Group::Theme, "coast")) == 100.0f);
    b.scene.focus(path(row_id(b, 1), "weight"), true);
    b.key(VK_RIGHT);
    CHECK(theme(b, "coast").weight == 9);
}

TEST("all these off changes only what the search found, in one request") {
    Bench b(false, 300);
    b.go(Section::Themes);
    b.act(type(SK::Find, "SET 10"));
    b.heard();
    b.press(path(page(b), "tools", "all-off"));
    CHECK(b.heard().size() == 2);
    CHECK(!theme(b, "library/set 1000").on && !theme(b, "library/set 1099").on);
    CHECK(!menu::find(b.f.settings().themes, "library/set 1100") && theme(b, "coast").on);
}

TEST("playing one pattern turns it on, and going back to shuffle leaves no only behind") {
    Bench b(false, 0);
    // flash_text is off in the file.
    b.press(named(b, "Play only flash_text"));
    const core::Show s = b.f.settings();
    CHECK(*menu::find(s.patterns, "flash_text") == core::PatternChoice{.only = true});
    b.press(named(b, "Play only drift"));
    CHECK(onlys(b.f.settings(), Group::Pattern) == std::vector<string>{"drift"});
    b.press(named(b, "All patterns"));
    CHECK(onlys(b.f.settings(), Group::Pattern).empty());
}

TEST("unsaved changes show, undo asks first, and save clears them") {
    Bench b(false, 0);
    const Id top = path(body(), "top");
    CHECK(!b.find(path(top, "save")));
    b.type("p");
    b.key('P');
    CHECK(b.f.settings().paused && b.find(path(top, "save")));
    b.press(path(top, "undo"));
    CHECK(b.f.settings().paused);
    b.press(path(top, "reset"));
    CHECK(!b.f.settings().paused && !b.m.now.changed && !b.m.show.paused);
    b.key('M');
    b.key('S', CTRL);
    CHECK(!b.m.now.changed && b.f.settings().sound.mute);
    CHECK(asked<q::Save>(b.heard()));
}

TEST("inputs of the playing pattern are sliders with the pattern's own range, and typed numbers stay in it") {
    Bench b(false, 0);
    b.scene.focus(path(page(b), "dials", "inputs", 1u, "slider"), true);
    b.key(VK_END);
    CHECK(input(b, "picture_time") == 4.0f);
    b.key(VK_HOME);
    CHECK(input(b, "picture_time") == 0.3f);
    b.act(type(SK::Input, "2.5s", 1));
    CHECK(input(b, "picture_time") == 2.5f);
    b.act(type(SK::Input, "9000", 1));
    CHECK(input(b, "picture_time") == 4.0f);
    b.act(type(SK::Input, "42x", 1));
    CHECK(input(b, "picture_time") == 4.0f && b.m.typed == "42x");
}

TEST("what is on is ticked, names never change, and unticking goes back to what was there") {
    Bench b(false, 0);
    const Id tiles = path(page(b), "controls");
    // The made-up show plays in a window.
    b.press(path(tiles, "overlay"));
    CHECK(b.f.settings().screen == core::Screen::Overlay);
    b.press(path(tiles, "hidden"));
    CHECK(b.f.settings().screen == core::Screen::Hidden);
    b.press(path(tiles, "hidden"));
    CHECK(b.f.settings().screen == core::Screen::Overlay);
    b.press(path(tiles, "overlay"));
    CHECK(b.f.settings().screen == core::Screen::Window);
}

TEST("words said now replace the themes' own until they are taken back") {
    Bench b(false, 0);
    b.act(type(SK::SayNow, " breathe "));
    b.act(enter(SK::SayNow));
    CHECK(b.f.settings().words.say == std::vector<string>{"breathe"});
    b.press(named(b, "Back to the themes' words"));
    CHECK(b.f.settings().words.say.empty());
    // More lines join those that are said, and each can go again.
    for (const char* line : {"sink", "drift", "deeper"}) {
        b.act(type(SK::SayNow, line));
        b.act({.what = Do::Enter, .on = false, .slot = {SK::SayNow}});
    }
    b.press(named(b, "Stop saying drift"));
    CHECK(b.f.settings().words.say == std::vector<string>{"sink", "deeper"});
}

TEST("the usual things fit on Now playing without scrolling, and the switches never move") {
    Bench b(false, 300);
    // As the window opens: 1402 by 1016 at 150 percent.
    const auto top = [&](const char* key) { return b.find(path(page(b), key))->at; };
    CHECK(top("drones").bottom() <= b.h && b.find(named(b, "Play only drift"))->at.bottom() <= b.h);
    const float controls = top("controls").y, levels = top("levels").y, playing = top("playing").y;
    b.f.now.inputs.clear();
    b.press(path(page(b), "controls", "overlay"));
    b.now += 5000;
    b.after();
    CHECK(b.m.now.inputs.empty() && top("controls").y == controls && top("levels").y == levels && top("playing").y == playing);
    b.scene.focus(path(page(b), "levels", "overlay", "opacity", "slider"), true);
    b.key(VK_END);
    CHECK(b.f.settings().opacity == 1.0f);
    b.press(named(b, "Full screen"));
    CHECK(b.f.settings().screen == core::Screen::Full && !b.find(path(page(b), "levels", "overlay")));
}

TEST("a colour is mixed under its swatch, and names in a file are shown as words") {
    Bench b(false, 0);
    CHECK(!b.find(path(page(b), "mixer")) && named(b, "Picture time") && !named(b, "picture_time"));
    b.press(named(b, "Spiral, first colour, mix"));
    b.scene.focus(path(page(b), "mixer", "channels", "left", "Red", "slider"), true);
    b.key(VK_END);
    CHECK(b.f.settings().spiral.a.starts_with("#FF59F2"));
    b.press(named(b, "Close the mixer"));
    CHECK(!b.find(path(page(b), "mixer")));
}

TEST("themes can be singled out one after another, and let go together") {
    Bench b(false, 0);
    b.press(named(b, "Play only coast/night"));
    // city is off in the file: choosing it turns it on.
    b.press(named(b, "Play only city"));
    CHECK(theme(b, "coast/night").only && theme(b, "city") == core::Theme{.only = true});
    b.press(named(b, "All themes"));
    CHECK(onlys(b.f.settings(), Group::Theme).empty());
}

TEST("only one question is on its way, and a slider waits its turn with its latest value") {
    Bench b(true, 0);
    b.act({.what = Do::Call, .text = "living-room", .code = "x"});
    for (const float x : {0.1f, 0.2f, 0.3f}) {
        Wishes w;
        on(b.m, set({.kind = EK::Zoom, .x = x}, false), w);
        const auto next = next_ask(b.m, b.now);
        CHECK(x < 0.15f ? next && next->edit.x == 0.1f : !next);
    }
    // A slow network shows it, and an answer clears it.
    CHECK(!overdue(b.m, b.now + 1000) && overdue(b.m, b.now + 2000) && !overdue(b.m, b.now + 3000));
    CHECK(got(b.m, core::Reply{core::reply::Ok{}}, fake::read) && !b.m.slow);
    const auto next = next_ask(b.m, b.now + 3000);
    CHECK(next && next->kind == Ask::Kind::Change && next->edit.x == 0.3f);
    got(b.m, core::Reply{core::reply::Ok{}}, fake::read);
    // While the hand is on it, nothing the player says moves it.
    const auto then = next_ask(b.m, b.now + 9000);
    CHECK(then && then->kind == Ask::Kind::Picture);
    CHECK(b.m.show.zoom == 0.3f);
}

TEST("a remote is asked which player, and never for what only the person there may do") {
    Bench b(true, 0);
    const Id list = path(page(b), "found");
    CHECK(b.m.seats.size() == 3);
    // One without a code sends the hand to the field for it.
    b.press(path(list, 2u, "row", "go"));
    CHECK(b.m.place == "192.168.1.31" && b.m.joined.empty());
    b.press(path(list, 1u, "row", "go"));
    CHECK(b.m.joined == "192.168.1.20" && b.m.away && b.m.show == b.f.settings());
    CHECK(b.m.shot.still.w == 320);
    for (size_t i = 0; i < sections(b.m); ++i) {
        b.go(static_cast<Section>(i));
        CHECK(b.m.section != Section::Remote);
    }
    const auto all = b.heard();
    CHECK(!asked<q::Open>(all) && !asked<q::Quit>(all) && !asked<q::See>(all) && !asked<q::Save>(all));
    // It loses the player, says so, and finds it again by itself.
    b.f.gone = true;
    b.now += 5000;
    b.after();
    CHECK(!b.m.gone.empty() && page(b) == path(body(), "gone"));
    b.f.gone = false;
    b.now += 5000;
    b.after();
    CHECK(b.m.gone.empty() && !b.m.now.notes.empty());
    b.act({.what = Do::Leave});
    CHECK(choosing(b.m) && b.m.now.notes.empty() && b.m.seats.size() == 3);
    // The number of a player on this computer is not put in the fields for others.
    const string typed = b.m.place;
    b.act({.what = Do::Call, .text = "#12"});
    CHECK(b.m.place == typed);
    b.act({.what = Do::Leave});
    // What went wrong on the way in is said on the first page.
    b.m.sent = Ask{.kind = Ask::Kind::Call};
    got(b.m, Joined{"x", true, "The code could not be kept."}, fake::read);
    b.scene.build(b.w, b.h, [&](ui::View& v) { draw(b.m, v); });
    CHECK(b.find(path(page(b), "refused")));
}

TEST("trance can be started from where a player is chosen or lost, but only here") {
    Bench b(true, 0);
    CHECK(!named(b, "Start trance"));
    b.f.seats.erase(b.f.seats.begin());
    b.act({.what = Do::FindPlayers});
    b.press(named(b, "Start trance"));
    CHECK(b.f.started == "" && b.m.joined == "This computer" && !choosing(b.m) && b.m.now.pattern == "drift");
    // It is quit from here: the way back is the same show.
    b.f.gone = true;
    b.now += 5000;
    b.after();
    CHECK(!b.m.gone.empty());
    b.press(named(b, "Start trance"));
    CHECK(b.f.started == "D:/shows/evening" && b.m.gone.empty() && b.m.calling.empty());
    // One on another computer has to be started there.
    b.act({.what = Do::Leave});
    b.act({.what = Do::Call, .text = "living-room", .code = "x"});
    b.f.gone = true;
    b.now += 5000;
    b.after();
    CHECK(!b.m.gone.empty() && b.m.away && !named(b, "Start trance"));
}

TEST("remote control is allowed, given a new code and turned off from the page inside the player") {
    Bench b(false, 0);
    b.f.sharing.rules = {};
    b.go(Section::Remote);
    const Id at = page(b);
    CHECK(!b.find(path(at, "code")));
    b.press(path(at, "allow", "allow", "switch"));
    CHECK(b.f.sharing.rules.allow && b.find(path(at, "code")));
    b.f.sharing.rules.code = "AAAA-AAAA-AAAA-AAAA";
    b.press(path(at, "code", "row", "new"));
    CHECK(b.f.sharing.rules.code == "K7QD-M2XP-9RTW-4HJC");
    b.press(path(at, "code", "row", "copy"));
    CHECK(b.clip == "K7QD-M2XP-9RTW-4HJC");
    b.press(path(at, "allow", "allow", "switch"));
    CHECK(!b.f.sharing.rules.allow);
}

TEST("files are skipped by name, kinds by a pattern, and both can be taken back") {
    Bench b(false, 0);
    b.go(Section::Themes);
    b.press(path(row_id(b, 3), "open"));
    CHECK(b.m.theme == "coast/storm" && b.m.files.size() == 64);
    const Id files = path(page(b), "files");
    const auto skip = [&] { return theme(b, "coast/storm").skip; };
    // IMG_10000.jpg goes out; IMG_10074.jpg, out in the file, comes back.
    b.press(path(files, 0u, "row", "use"));
    b.press(path(files, 2u, "row", "use"));
    CHECK(skip() == std::vector<string>{"*.gif", "IMG_10000.jpg"});
    b.act(type(SK::Skip, " *.webm "));
    b.act(enter(SK::Skip));
    CHECK(skip().back() == "*.webm");
    b.press(path(page(b), "skip", ui::Key("wild", 0)));
    CHECK(skip() == std::vector<string>{"IMG_10000.jpg", "*.webm"});
    b.act({.what = Do::Peek, .text = b.m.files[1].name});
    CHECK(b.m.preview && b.m.preview->still.w == 480 && b.m.preview->still.h == 300 && b.m.preview->note.empty());
    const auto peek = [&](const char* file) {
        b.act({.what = Do::Peek, .text = file});
        return *b.m.preview;
    };
    CHECK(peek("words.txt").lines.starts_with("salt air"));
    CHECK(peek("not there.jpg").note.find("It cannot be read") != string::npos);
    // A clip is played by the window, and its pictures come one by one.
    CHECK(peek("surf.webm").still.rgba.empty() && b.m.clip == string(ROOT) + "coast/storm/surf.webm");
    roll(b.m, {2, 1, std::vector<std::uint8_t>(8, 9), {}});
    CHECK(b.m.preview->still.w == 2);
    b.act({.what = Do::Peek});
    CHECK(!b.m.preview && b.m.clip.empty());
    // A file that arrives while the page is open joins the list.
    b.disk.replace(string(ROOT) + "coast/storm/new.png", "x");
    CHECK(follow_disk(b.m, b.disk) && b.m.files.size() == 65);
}

TEST("the editor takes typing, selection, undo and paste through the real input path") {
    Bench b(false, 0);
    b.go(Section::Patterns);
    b.press(path(row_id(b, 7), "open"));
    CHECK(words(b) == DRIFT);
    const ui::Rect at = b.find(path(body(), "editor", "sheet"))->at;
    // The first line, just past its end.
    click(b, at.right() - 10, at.y + 14);
    b.key(VK_RETURN);
    b.type("a"), b.type("b"), b.type(" ");
    // Letters that are shortcuts elsewhere are only letters here.
    b.key('P');
    b.type("p");
    CHECK(words(b).starts_with("# Pictures drift closer, with a word on every second one.\nab p\npattern drift") && !b.f.settings().paused);
    for (int i = 0; i < 6; ++i) b.key('Z', CTRL);
    CHECK(words(b) == DRIFT);
    b.key('A', CTRL);
    b.key('C', CTRL);
    CHECK(b.clip == DRIFT);
    b.clip = "one\r\ntwo";
    b.key('V', CTRL);
    CHECK(words(b) == "one\ntwo");
    // Dragging back over the last line selects it, and one key replaces it.
    pointer(b, EvK::Down, at.x + 300, at.y + 34);
    pointer(b, EvK::Move, at.x + 2, at.y + 34);
    pointer(b, EvK::Up, at.x + 2, at.y + 34);
    b.type("x");
    CHECK(words(b) == "one\nx");
    b.key('A', CTRL);
    b.key('X', CTRL);
    CHECK(words(b).empty() && b.clip == "one\nx");
    CHECK_LAYOUT(b);
}

TEST("trying a pattern shows its fault at the line, and saving writes the file") {
    Bench b(false, 0);
    b.go(Section::Patterns);
    b.act(open(Group::Pattern, "custom_1"));
    // Before anything is tried, the player's note about the file is shown.
    const Fault fault = fault_in(BROKEN).value_or(Fault{});
    CHECK(fault.line == 2 && fault.text.find("0.5s") != string::npos);
    CHECK(b.m.draft && fault_shown(b.m, *b.m.draft) == fault);
    b.act({.what = Do::Try, .on = true});
    CHECK(b.m.draft->fault == fault);
    // The player is not asked for what cannot play.
    CHECK(!asked<q::Play>(b.heard()));
    b.act({.what = Do::Sheet, .touch = {.kind = TK::Key, .key = 'A', .mods = CTRL}});
    b.act({.what = Do::Pasted, .text = "pattern custom_1 for 8s { image }"});
    b.act({.what = Do::Settle, .n = b.settle});
    CHECK(!b.m.draft->fault && b.m.draft->dirty());
    CHECK(asked<q::Play>(b.heard()));
    b.key('S', CTRL);
    CHECK(b.disk.text(string(ROOT) + "custom_1.pattern") == "pattern custom_1 for 8s { image }" && !b.m.draft->dirty());
    // Leaving hands the choice of pattern back.
    b.heard();
    b.act({.what = Do::Back});
    const auto all = b.heard();
    const auto* play = all.empty() ? nullptr : std::get_if<q::Play>(&all[0]);
    CHECK(!b.m.draft && play && play->source.empty());
}

TEST("unsaved text is never dropped without asking, and a file changed elsewhere is not overwritten blindly") {
    Bench b(false, 0);
    b.go(Section::Patterns);
    const string file = string(ROOT) + "drift.pattern";
    b.act(open(Group::Pattern, "drift"));
    b.act(write("mine "));
    b.act({.what = Do::Back});
    CHECK(b.m.draft && b.m.draft->leaving != Exit::None);
    b.go(Section::Now);
    b.go(Section::Patterns);
    CHECK(words(b).starts_with("mine "));
    const string theirs = string(DRIFT) + "# theirs\n";
    b.disk.replace(file, theirs);
    b.act({.what = Do::SavePattern});
    CHECK(b.disk.text(file) == theirs);
    b.act({.what = Do::SavePattern});
    CHECK(b.disk.text(file).starts_with("mine "));
    b.act({.what = Do::NewPattern});
    b.act(type(SK::Name, "a:b"));
    b.act({.what = Do::SavePattern});
    CHECK(b.m.draft->fresh && !b.m.draft->trouble.empty());
    b.act(type(SK::Name, "coast/tide"));
    b.act({.what = Do::SavePattern});
    CHECK(b.disk.text(string(ROOT) + "coast/tide.pattern") == STARTER && !fault_in(STARTER));
}

TEST("an open pattern stays with the show it came from") {
    Bench b(false, 0);
    b.go(Section::Patterns);
    b.act(open(Group::Pattern, "drift"));
    b.act(write("mine "));
    b.go(Section::Show);
    b.f.now.folder = "D:/shows/other";
    b.m.fresh = true;
    b.go(Section::Patterns);
    CHECK(b.m.now.folder == "D:/shows/other" && b.find(path(body(), "editor", "home")));
    b.act({.what = Do::SavePattern});
    CHECK(!b.disk.there("D:/shows/other/drift.pattern") && b.disk.text(string(ROOT) + "drift.pattern").starts_with("mine "));
}

TEST("leaving a player asks about an unsaved pattern first, and takes back what was tried") {
    Bench b(true, 0);
    b.act({.what = Do::Call, .text = "living-room", .code = "x"});
    b.go(Section::Patterns);
    b.act(open(Group::Pattern, "drift"));
    b.act(write("# mine\n"));
    b.act({.what = Do::Try, .on = true});
    b.go(Section::Now);
    b.heard();
    b.act({.what = Do::Leave});
    b.act({.what = Do::Leave});
    CHECK(b.m.joined == "living-room" && words(b).starts_with("# mine") && b.m.section == Section::Patterns);
    b.act({.what = Do::KeepPattern});
    // It asks as well while the player is lost.
    b.f.gone = true;
    b.now += 5000;
    b.act({.what = Do::Leave});
    CHECK(b.m.joined == "living-room" && b.find(path(page(b), "leaving")));
    b.f.gone = false;
    b.now += 5000;
    b.after();
    b.heard();
    b.act({.what = Do::DropPattern});
    const auto all = b.heard();
    CHECK(choosing(b.m) && !b.m.draft && all.size() == 1 && std::holds_alternative<q::Play>(all[0]) && std::get<q::Play>(all[0]).source.empty());
}

TEST("quitting and switching ask first when something would be lost") {
    Bench b(false, 0);
    b.go(Section::Show);
    const Id losing = path(page(b), "losing");
    b.act({.what = Do::QuitPlayer});
    CHECK(asked<q::Quit>(b.heard()));
    b.act(set({.kind = EK::Mute, .on = true}));
    b.act({.what = Do::QuitPlayer});
    b.act({.what = Do::QuitPlayer});
    CHECK(!asked<q::Quit>(b.heard()));
    b.press(path(losing, "keep"));
    CHECK(!b.find(losing));
    b.act(type(SK::Folder, "D:/shows/other"));
    b.act(enter(SK::Folder));
    CHECK(!asked<q::Open>(b.heard()) && b.find(losing));
    // Saved in the meantime, there is nothing to lose and nothing to ask.
    b.act({.what = Do::SaveShow});
    CHECK(!b.find(losing));
    b.act(set({.kind = EK::Mute}));
    CHECK(!b.find(losing));
    b.act(type(SK::Folder, "D:/shows/other"));
    b.act(enter(SK::Folder));
    b.press(path(losing, "lose"));
    const auto all = b.heard();
    CHECK(std::any_of(all.begin(), all.end(), [](const core::Request& r) { return std::holds_alternative<q::Open>(r) && std::get<q::Open>(r).folder == "D:/shows/other"; }));
    b.act({.what = Do::Reset});
    // A pattern half written counts too.
    b.go(Section::Patterns);
    b.act({.what = Do::NewPattern});
    b.go(Section::Show);
    b.act({.what = Do::QuitPlayer});
    CHECK(!asked<q::Quit>(b.heard()));
    b.press(path(losing, "lose"));
    CHECK(asked<q::Quit>(b.heard()));
}

TEST("why the show was not saved is said on every page it can be saved from") {
    for (size_t s = 0; s < SECTIONS; ++s) {
        Bench b(false, 0);
        b.go(static_cast<Section>(s));
        b.m.refused = "show.json was also changed outside trance.";
        b.after();
        CHECK(b.find(path(page(b), "refused")));
    }
    Bench b(false, 0);
    b.go(Section::Patterns);
    b.act(open(Group::Pattern, "drift"));
    b.m.refused = "show.json was also changed outside trance.";
    b.after();
    CHECK(b.find(path(body(), "editor", "refused")));
}

TEST("a pattern file is known by the name it really has, and one too long to read again is not written") {
    Bench b(false, 0);
    b.go(Section::Patterns);
    const string file = string(ROOT) + "Loud.PATTERN";
    b.disk.replace(file, DRIFT);
    b.act(open(Group::Pattern, "Loud"));
    CHECK(words(b) == DRIFT);
    b.disk.replace(file, string(DRIFT) + "# theirs\n");
    CHECK(follow_disk(b.m, b.disk) && words(b).ends_with("# theirs\n"));
    b.act(write("mine "));
    b.disk.replace(file, DRIFT);
    b.act({.what = Do::SavePattern});
    CHECK(b.disk.text(file) == DRIFT);
    b.act({.what = Do::SavePattern});
    CHECK(b.disk.text(file).starts_with("mine ") && !b.disk.there(string(ROOT) + "Loud.pattern"));
    const string before = b.disk.text(file);
    b.m.draft->sheet.text = string(MAX_PATTERN + 1, '#');
    b.act({.what = Do::SavePattern});
    b.act({.what = Do::SavePattern});
    CHECK(b.disk.text(file) == before && b.m.draft->trouble.find("1 MB") != string::npos);
}

TEST("an answer for a pattern that is no longer open changes nothing") {
    Bench b(false, 0);
    b.act(open(Group::Pattern, "drift"));
    b.m.sent = Ask{.kind = Ask::Kind::Read, .text = "parallel"};
    got(b.m, core::Reply{core::reply::Source{"something else"}}, fake::read);
    CHECK(words(b) == DRIFT && !b.m.draft->builtin);
}

TEST("a new pattern that is broken is on the list, to be put right") {
    Bench b(false, 0);
    // The player has nothing of it to play, only its note.
    b.f.now.found_patterns = {"drift", "tide"};
    b.m.fresh = true;
    b.go(Section::Patterns);
    b.press(path(row_id(b, 2), "open"));
    CHECK(words(b) == BROKEN);
}

TEST("the lists say what can play, as the show's folder decides it") {
    const std::vector<string> found = {"a", "b", "c"};
    struct Case {
        const char* themes;
        std::vector<float> shares;  // -1 is none
    };
    for (const Case& c : {Case{"{}", {33.333f, 33.333f, 33.333f}}, Case{R"({"a":{"on":false},"b":{"weight":3}})", {0, 75, 25}}, Case{R"({"a":{"only":true,"weight":0}})", {100, 0, 0}}, Case{R"({"a":{"only":true,"on":false}})", {-1, -1, -1}},
                          Case{R"({"gone":{"only":true}})", {-1, -1, -1}}, Case{R"({"a":{"only":true,"weight":0},"b":{"only":true,"weight":3}})", {25, 75, 0}}, Case{R"({"a":{"weight":0},"b":{"weight":0},"c":{"weight":0}})", {-1, -1, -1}}}) {
        core::Misread why;
        const auto show = core::read_show(string("{\"themes\":") + c.themes + "}", why);
        CHECK(show.has_value());
        if (!show) continue;
        const Pool pool = pool_of(*show, Group::Theme, found);
        for (size_t i = 0; i < 3; ++i) {
            const auto share = share_of(pool, row_of(*show, Group::Theme, found[i]));
            CHECK(std::abs(share.value_or(-1) - c.shares[i]) < 0.01f);
        }
    }
    // An Only that keeps everything out can be cleared where that is said.
    Bench b(false, 0);
    core::Misread why;
    b.f.layer = *core::read_json(R"({"themes":{"gone":{"only":true}}})", why);
    b.m.fresh = true;
    b.go(Section::Themes);
    b.press(path(page(b), "only", "clear"));
    CHECK(onlys(b.f.settings(), Group::Theme).empty() && !b.find(path(page(b), "only")));
}

TEST("a pattern that came with trance can be read, tried, and saved as one's own") {
    Bench b(false, 0);
    b.go(Section::Patterns);
    b.act(open(Group::Pattern, "parallel"));
    CHECK(words(b).starts_with("pattern parallel for 8s") && b.m.draft->builtin && !b.m.draft->dirty());
    b.act(write("# mine\n"));
    b.act({.what = Do::SavePattern});
    CHECK(b.disk.text(string(ROOT) + "parallel.pattern").starts_with("# mine\npattern parallel"));
    // From another computer it can be tried, and there is nothing to save it to.
    Bench c(true, 0);
    c.act({.what = Do::Call, .text = "living-room", .code = "x"});
    c.go(Section::Patterns);
    c.act(open(Group::Pattern, "drift"));
    CHECK(words(c).starts_with("pattern drift for 8s"));
    c.act(write("x"));
    c.act({.what = Do::SavePattern});
    c.key('S', CTRL);
    CHECK(c.disk.text(string(ROOT) + "drift.pattern") == DRIFT && !c.find(path(body(), "editor", "head", "save")));
}

TEST("controls carry their own names for a screen reader") {
    Bench b(false, 0);
    b.go(Section::Themes);
    const Id row = row_id(b, 2);
    const auto is = [&](const char* key, string_view name, ui::Role role) {
        const ui::Node* n = b.find(path(row, key));
        return n && b.scene.spoken(*n) == name && n->role == role;
    };
    CHECK(is("on", "coast/night", ui::Role::Switch) && b.find(path(row, "on"))->on);
    CHECK(is("weight", "coast/night, how often", ui::Role::Slider) && b.scene.slide_of(*b.find(path(row, "weight"))).shown == "1");
    CHECK(is("only", "Only coast/night", ui::Role::Switch));
    CHECK(is("open", "Files of coast/night", ui::Role::Button));
    // Everything that can be pressed has one, on every page.
    for (size_t s = 0; s < SECTIONS; ++s) {
        b.go(static_cast<Section>(s));
        for (const ui::Node& n : b.scene.nodes())
            if (n.takes()) CHECK(!b.scene.spoken(n).empty() && n.role != ui::Role::None);
    }
}

TEST("a theme says what it takes from the folders above it") {
    Bench b(false, 0);
    b.go(Section::Themes);
    using V = std::vector<string>;
    CHECK(ancestors(b.m, "coast/storm") == V{"coast"} && heirloom(b.m, "coast/storm") == "coast");
    CHECK(heirloom(b.m, "coast/night").empty() && ancestors(b.m, "/").empty() && ancestors(b.m, "forest") == V{"/"});
    b.act(set({.kind = EK::Inherit, .on = true, .name = "coast"}));
    CHECK(ancestors(b.m, "coast/storm") == V{"coast", "/"});
    // The list says it too, and there it can be turned on and off.
    const Id night = named(b, "coast/night also uses what coast holds");
    CHECK(night && !b.find(night)->on && b.find(named(b, "coast/storm also uses what coast holds"))->on && !named(b, "(top folder) also uses what top folder holds"));
    b.press(night);
    CHECK(theme(b, "coast/night").inherit && b.find(night)->on);
    b.press(night);
    CHECK(!theme(b, "coast/night").inherit);
    CHECK(ancestors(b.m, "a/b/c") == V{"/"} && heritage(b.m, "coast/storm").starts_with("From coast, and from there (top folder)."));
}

TEST("themes change by time, by chance or not at all, and the next one can be had now") {
    Bench b(false, 0);
    b.go(Section::Themes);
    const Id how = path(page(b), "changes");
    b.press(path(how, "how", "chance"));
    CHECK(b.f.settings().theme_change == core::Turn::Chance && b.find(path(how, "odds")) && !b.find(path(how, "seconds")));
    b.press(path(how, "how", "off"));
    CHECK(b.f.settings().theme_change == core::Turn::Off && !b.find(path(how, "odds")));
    b.press(path(how, "how", "time"));
    b.scene.focus(path(how, "seconds", "slider"), true);
    b.key(VK_END);
    CHECK(b.f.settings().theme_change == core::Turn::Time && b.f.settings().theme_seconds == 3600.0f);
    b.heard();
    b.press(path(how, "how", "next"));
    CHECK(asked<q::Next>(b.heard()) && b.m.now.themes == std::vector<string>{"coast/night", "coast/storm"});
    // The same from the keyboard, on any page.
    b.go(Section::Sound);
    b.key('N');
    CHECK(asked<q::Next>(b.heard()));
}

TEST("a theme can be brought in now, whatever is on or only, and an older player says that it cannot") {
    Bench b(false, 0);
    b.go(Section::Themes);
    const core::Show before = b.f.settings();
    // city is off.
    b.press(named(b, "Play city now"));
    CHECK(asked<q::Bring>(b.heard()) && b.m.now.themes == std::vector<string>{"coast/night", "city"});
    CHECK(b.f.settings() == before && !b.m.now.changed && !named(b, "Play city now"));
    b.f.old = true;
    b.press(named(b, "Play forest now"));
    CHECK(b.m.refused.starts_with("This trance is older") && b.m.now.themes.back() == "city");
}

TEST("a file is shown beside its row, whichever the pointer or the keyboard is on") {
    Bench b(false, 0);
    b.go(Section::Themes);
    b.act(open(Group::Theme, "coast/storm"));
    const Id files = path(page(b), "files"), box = path(0, "preview");
    b.key(VK_NEXT);
    for (const size_t i : {size_t{9}, size_t{17}, size_t{24}}) {
        const ui::Rect row = b.find(path(files, i, "row"))->at;
        pointer(b, EvK::Move, row.x + 200, row.y + 10);
        CHECK(b.scene.pointed() == b.m.files[i].name);
        b.act({.what = Do::Peek, .text = string(b.scene.pointed())});
        const ui::Node* shown = b.find(box);
        CHECK(shown && shown->at.y >= 52 && shown->at.bottom() <= b.h && shown->at.w > 200 && (shown->at.y >= row.bottom() || shown->at.bottom() <= row.y));
        CHECK_LAYOUT(b);
    }
    pointer(b, EvK::Move, 300, 20);
    CHECK(b.scene.pointed().empty());
    b.scene.focus(path(files, 10u, "row", "use"), true);
    b.key(VK_TAB);
    CHECK(b.scene.pointed() == b.m.files[11].name);
}

TEST("a list of any length is one list, of which only what is near is there") {
    Bench b(false, 0);
    for (int i = 0; i < 11'000; ++i) b.disk.replace(string(ROOT) + "coast/night/" + std::to_string(100'000 + i) + ".jpg", "PIC 640 400");
    b.go(Section::Themes);
    b.act(open(Group::Theme, "coast/night"));
    CHECK(b.m.files.size() == 11'000 && b.scene.nodes().size() < 900 && !named(b, "Use 105500.jpg"));
    const auto seen = [&](string_view name) {
        const ui::Node* n = b.find(named(b, name));
        return n && n->at.y >= 52 && n->at.bottom() <= b.h;
    };
    b.key(VK_END);
    CHECK(seen("Use 110999.jpg") && b.scene.nodes().size() < 900);
    CHECK_LAYOUT(b);
    b.key(VK_HOME);
    CHECK(!seen("Use 110999.jpg") && b.scene.offset() == 0);
    // The scroll bar's handle goes from end to end.
    const ui::Rect bar = b.scene.handle();
    CHECK(bar.h >= 32);
    pointer(b, EvK::Down, bar.x + 3, bar.y + 10);
    pointer(b, EvK::Move, bar.x + 3, bar.y + 10 + (b.h - 52 - bar.h) / 2);
    CHECK(seen("Use 105500.jpg") || seen("Use 105490.jpg"));
    pointer(b, EvK::Move, bar.x + 3, 5000);
    pointer(b, EvK::Up, bar.x + 3, 5000);
    CHECK(seen("Use 110999.jpg"));
    // The keyboard goes through all of it, and what has it stays although it is far out of sight.
    b.key(VK_HOME);
    b.scene.focus(named(b, "Use 100000.jpg"), true);
    for (int i = 0; i < 300; ++i) b.key(VK_TAB);
    const ui::Node* now = b.scene.focused();
    CHECK(now && now->at.y >= 52 && now->at.bottom() <= b.h && b.scene.offset() > 2000);
    const Id at = now ? now->id : 0;
    b.key(VK_END, CTRL);
    b.scene.scroll(1e9f);
    b.after();
    CHECK(b.scene.focused() && b.scene.focused()->id == at && seen("Use 110999.jpg"));
}

TEST("a drone is chosen by name, changed by hand, and never has more than 16 tones") {
    Bench b(false, 0);
    b.go(Section::Sound);
    CHECK(drone_name(b.f.settings().sound.bed) == "bimbo-drone");
    b.press(named(b, "floating"));
    CHECK(b.f.settings().sound.bed == core::tones_of(core::DRONES[6]) && b.f.settings().sound.bed_db == -24.0f);
    const Id add = path(page(b), "add", "button");
    b.press(add);
    CHECK(drone_name(b.f.settings().sound.bed) == "your own" && b.f.settings().sound.bed.size() == 5);
    for (int i = 0; i < 20; ++i) b.press(add);
    CHECK(b.f.settings().sound.bed.size() == 16 && b.m.refused.empty());
}

TEST("pitch, ear difference and pulse move together as far as wanted, and there and back is where it began") {
    const core::Tone t{200, 4, 5, -3};
    CHECK(bent(t, Part::Pitch, 100, 0) == core::Tone{100, 4, 5, -3});
    CHECK(bent(t, Part::Pitch, 100, 1) == core::Tone{100, 2, 2.5f, -3});
    const core::Tone half = bent(t, Part::Pulse, 1.25f, 0.5f);
    CHECK(half.pulse == 1.25f && std::abs(half.hz - 100) < 0.01f && std::abs(half.binaural - 2) < 0.001f);
    CHECK(bent(t, Part::Level, -9, 1) == core::Tone{200, 4, 5, -9});
    // A steady tone stays steady, and beginning to pulse takes nothing along.
    CHECK(bent({200, 4, 0, 0}, Part::Pitch, 400, 1) == core::Tone{400, 8, 0, 0} && bent({200, 4, 0, 0}, Part::Pulse, 8, 1) == core::Tone{200, 4, 8, 0});
    const core::Tone most = bent(t, Part::Pulse, 40, 1), least = bent(t, Part::Pulse, 0, 1);
    CHECK(most == core::Tone{1000, 32, 40, -3} && least.pulse == 0 && least.hz == 20 && least.binaural > 0);

    Bench b(false, 0);
    b.go(Section::Sound);
    b.act({.what = Do::ShowTone, .n = 0});
    const Id slider = path(page(b), "tones", 0u, "pane", "pitch", "slider");
    const std::vector<core::Tone> before = b.f.settings().sound.bed;
    b.scene.focus(slider, true);
    b.key(VK_LEFT);
    CHECK(b.f.settings().sound.bed[0].binaural == before[0].binaural);
    b.key(VK_RIGHT);
    b.act(set({.kind = EK::Link, .x = 1}));
    CHECK(b.f.settings().sound.link == 1.0f && b.f.settings().sound.bed == before);
    const auto place = [&](float hz) {
        const ui::Rect r = b.find(slider)->at;
        return r.x + ui::THUMB / 2 + (r.w - ui::THUMB) * ui::range_ratio(limits().pitch, hz);
    };
    const float y = b.find(slider)->at.y + b.find(slider)->at.h / 2;
    pointer(b, EvK::Down, place(before[0].hz), y);
    pointer(b, EvK::Move, place(156), y);
    const core::Tone moved = b.f.settings().sound.bed[0];
    CHECK(std::abs(moved.hz - 156) < 3 && std::abs(moved.binaural / before[0].binaural - moved.hz / before[0].hz) < 0.001f && std::abs(moved.pulse / before[0].pulse - moved.hz / before[0].hz) < 0.001f);
    CHECK(b.f.settings().sound.bed[1] == before[1]);
    // As far as it goes, where the others stop at their limits, and back in one drag.
    pointer(b, EvK::Move, place(1000), y);
    pointer(b, EvK::Move, place(20), y);
    pointer(b, EvK::Move, place(before[0].hz), y);
    pointer(b, EvK::Up, place(before[0].hz), y);
    CHECK(b.f.settings().sound.bed == before);
    // And key by key.
    for (int i = 0; i < 30; ++i) b.key(VK_PRIOR);
    CHECK(b.f.settings().sound.bed[0].hz > 600);
    for (int i = 0; i < 30; ++i) b.key(VK_NEXT);
    CHECK(b.f.settings().sound.bed == before);
}

TEST("a player that began hidden is shown as its file says") {
    Bench b(false, 0);
    // What the player lays over the file when it is started hidden.
    core::Misread why;
    b.f.layer = *core::read_json(R"({"screen":"hidden"})", why);
    b.m = {};
    b.m.gone.clear();
    b.after();
    CHECK(b.m.show.screen == core::Screen::Hidden);
    b.press(path(page(b), "controls", "hidden"));
    CHECK(b.f.settings().screen == core::Screen::Window && b.m.show.screen == core::Screen::Window);
}

// --- Parts that need neither a page nor a player ---

TEST("what is sent and what is shown at once are the same change") {
    const core::Show start = fake::sample(0).settings();
    const string file = core::write(start);
    const std::vector<Edit> edits = {
        {.kind = EK::Screen, .screen = core::Screen::Overlay}, {.kind = EK::Paused, .on = true}, {.kind = EK::Opacity, .x = 0.35f}, {.kind = EK::Fps, .x = 90}, {.kind = EK::Zoom, .x = 0.125f},
        {.kind = EK::Colour, .paint = Paint::Words, .name = "#112233"}, {.kind = EK::Colour, .paint = Paint::Shadow, .name = "#11223344"}, {.kind = EK::Colour, .paint = Paint::SpiralA, .name = "#000000"},
        {.kind = EK::Colour, .paint = Paint::SpiralB, .name = "#FFFFFF"}, {.kind = EK::Reverse, .on = true}, {.kind = EK::Say, .names = {"a \"b\"", "c\n"}}, {.kind = EK::Say}, {.kind = EK::Mute, .on = true},
        {.kind = EK::ThemeChange, .turn = core::Turn::Chance}, {.kind = EK::ThemeChange, .turn = core::Turn::Off}, {.kind = EK::ThemeSeconds, .x = 45}, {.kind = EK::ThemeChance, .x = 0.5f}, {.kind = EK::BedDb, .x = -31.5f}, {.kind = EK::Link, .x = 0.5f},
        {.kind = EK::Bed, .tones = {{99.5f, 1.25f, 0, -3}}}, {.kind = EK::Bed}, {.kind = EK::Input, .x = -4.5f, .name = "drift speed"}, {.kind = EK::Input, .x = 1000000, .name = "new one"},
        {.kind = EK::RowOn, .group = Group::Theme, .name = "coast"}, {.kind = EK::RowOnly, .group = Group::Theme, .on = true, .name = "brand new"}, {.kind = EK::RowWeight, .group = Group::Pattern, .x = 12, .name = "drift"},
        {.kind = EK::RowOn, .group = Group::Pattern, .name = "null"}, {.kind = EK::Rows, .group = Group::Theme, .names = {"coast", "x/y"}}, {.kind = EK::Rows, .group = Group::Pattern},
        {.kind = EK::Alone, .group = Group::Pattern, .name = "flash_text", .names = {"drift", "flash_text"}}, {.kind = EK::Alone, .group = Group::Theme, .names = {"coast"}},
        {.kind = EK::Inherit, .on = true, .name = "city"}, {.kind = EK::Skip, .name = "coast/storm", .names = {"*.png"}}, {.kind = EK::Skip, .name = "coast/storm"},
    };
    for (const Edit& e : edits) {
        core::Misread why;
        const auto sent = json::resolve(file, patch(e), why);
        core::Show grown = start;
        apply(grown, e);
        CHECK(sent.has_value() && *sent == grown);
        const bool lone = e.kind == EK::RowOn || e.kind == EK::RowOnly || e.kind == EK::Rows || e.kind == EK::Alone;
        CHECK(same_place(e, e) == !lone);
    }
    CHECK(!same_place(edits[5], edits[6]) && !same_place(edits[20], edits[21]) && same_place(edits[0], {.kind = EK::AsSaved}));
}

TEST("shares: weights, off, only") {
    core::Show s;
    s.themes = {{"a", {true, 30}}, {"b", {true, 10}}, {"c", {false, 60}}};
    const std::vector<string> found = {"a", "b", "c"};
    const Pool p = pool_of(s, Group::Theme, found);
    CHECK(p.total == 40 && share_of(p, row_of(s, Group::Theme, "a")) == 75.0f && share_of(p, row_of(s, Group::Theme, "c")) == 0.0f);
    s.themes[1].second.only = true;
    const Pool o = pool_of(s, Group::Theme, found);
    CHECK(share_of(o, row_of(s, Group::Theme, "b")) == 100.0f && share_of(o, row_of(s, Group::Theme, "a")) == 0.0f);
    CHECK(!share_of({}, {}));
}

TEST("skip entries") {
    CHECK(glob("*.gif", "Loop.GIF") && !glob("*.gif", "loop.gif.png") && glob("a?c", "abc") && !glob("a?c", "ac"));
    CHECK(glob("*", "") && glob("**x*", "aaxb") && !glob("", "a") && glob("IMG_*7*.jpg", "img_10037.jpg") && glob("a?c", "aéc"));
    const std::vector<string> skip = {"a.png", "*.gif"};
    CHECK(skipped_by(skip, "b.gif") == &skip[1] && !skipped_by(skip, "b.png"));
}

TEST("names for new patterns") {
    const std::vector<string> taken = {"drift"};
    for (const char* bad : {"", "Drift", "a:b", "a\\b", "../x", "x/", "/x", "a.", "a\nb", "con?"}) CHECK(!name_problem(bad, taken).empty());
    for (const char* good : {"drift 2", "coast/tide", "été"}) CHECK(name_problem(good, taken).empty());
    CHECK(free_name({"mine1", "MINE2"}) == "mine3");
}

TEST("colours and numbers") {
    CHECK(colour_of("#ff800040") == Rgba{255, 128, 0, 64} && colour_of(" FF8000 ") == Rgba{255, 128, 0, 255});
    CHECK(!colour_of("#12") && !colour_of("gg0000") && !colour_of("") && !colour_of("#") && !colour_of("-12345"));
    CHECK(hex_of({1, 171, 255}) == "#01ABFF" && hex_of({1, 171, 255, 16}) == "#01ABFF10");
    CHECK(fixed_text(9.0909f, 1) == "9.1" && fixed_text(-24, 1) == "-24.0" && fixed_text(-0.01f, 1) == "0.0" && fixed_text(1.05f, 3) == "1.050");
    CHECK(plain(7.5f) == "7.5" && plain(100) == "100" && plain(0) == "0" && plain(-0.25f) == "-0.25");
    CHECK(plain(3e30f) == "huge" && plain(NAN) == "huge");
    CHECK(parse_weight(" 25000 ") == 1000u && !parse_weight("-1") && !parse_number("inf") && parse_number("1e3") == 1000.0f);
    CHECK(tail("aéb", 2) == "…b" && matches("City/Rain", "ty/r") && !matches("city", "rain") && matches("", ""));
}

TEST("a slider lands on the value it shows, and never leaves its range") {
    std::mt19937 random(7);
    for (const ui::Range& r : {ui::Range{0, 100, 1}, ui::Range{20, 1000, 1, true}, ui::Range{-60, -6, 0.5f}, ui::Range{0, 3600, 1, true}, ui::Range{0, 1, 1.0f / 255, false, true}}) {
        for (int i = 0; i < 500; ++i) {
            const float x = range_at(r, static_cast<float>(random() % 10001) / 10000);
            CHECK(x >= r.lo && x <= r.hi && std::abs(range_at(r, range_ratio(r, x)) - x) <= r.step);
        }
        CHECK(range_snap(r, NAN) == r.lo && range_at(r, NAN) == r.lo);
    }
}

namespace {
void hit(Sheet& s, std::uint32_t key, Mods mods = {}) { s.touch({.kind = TK::Key, .key = key, .mods = mods}, {5, 20}); }
}  // namespace

TEST("any run of keys keeps the caret on a character, and undo goes all the way back") {
    const std::uint32_t keys[] = {VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_HOME, VK_END, VK_BACK, VK_DELETE, VK_RETURN, VK_PRIOR, VK_NEXT};
    const string start = "ab\té…\n\n  漢字 {\nlast 👩‍👩‍👧 one";
    for (unsigned seed = 1; seed < 60; ++seed) {
        std::mt19937 random(seed);
        Sheet s = sheet_of(start);
        for (int i = 0; i < 80; ++i) {
            const unsigned pick = random() % 13;
            if (pick < 11) hit(s, keys[pick], {.shift = random() % 3 == 0, .cmd = random() % 7 == 0});
            else if (pick == 11) s.touch({.kind = TK::Text, .text = "é"}, {5, 20});
            else s.touch({.kind = TK::Press, .line = random() % 9, .cell = random() % 11, .clicks = static_cast<int>(random() % 4), .extend = random() % 2 == 0}, {5, 20});
            CHECK(s.caret.at <= s.text.size() && s.caret.mark <= s.text.size() && boundary(s.text, s.caret.at) && boundary(s.text, s.caret.mark));
            const size_t line = line_of(s.text, s.caret.at);
            if (pick < 12) CHECK(line >= s.top && line < s.top + 5);
        }
        while (s.step_back(false)) {}
        CHECK(s.text == start);
        while (s.step_back(true)) {}
        CHECK(s.past.size() <= UNDO);
    }
}

TEST("the caret keeps its column over short lines and tabs count as two") {
    Sheet s = sheet_of("abcdef\nx\n\tcdefg\r\nend");
    CHECK(s.text == "abcdef\nx\n\tcdefg\nend" && line_count(s.text) == 4);
    s.caret = {5, 5};
    hit(s, VK_DOWN);
    CHECK(s.caret.at == 8);
    hit(s, VK_DOWN);
    CHECK(cells(s.text, 9, s.caret.at) == 5);
    hit(s, VK_DOWN, SHIFT);
    CHECK(s.selected() == "fg\nend");
}

TEST("Enter keeps the indentation and goes one step in after a brace") {
    Sheet s = sheet_of("  every 8f {");
    hit(s, VK_END);
    hit(s, VK_RETURN);
    CHECK(s.text == "  every 8f {\n    ");
}

TEST("pictures that cannot be read say so, and text in any encoding is shown") {
    fake::Memory disk;
    for (const string_view bytes : {string_view(), string_view("\x89"), string_view("\x89PNG\r\n\x1a\n")}) {
        disk.replace("d/a.png", bytes);
        const Preview p = preview_of(disk, read_still, "d", "a.png");
        CHECK(p.still.rgba.empty() && !p.note.empty());
    }
    disk.replace("d/a.txt", string_view("\xff\xfeh\0i\0", 6));
    CHECK(preview_of(disk, read_still, "d", "a.txt").lines == "hi\n");
    // One red and one half clear pixel, as Windows reads them.
    const unsigned char bmp[] = {'B', 'M', 62, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 1, 0, 24, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 0, 255, 0, 0, 0};
    const Still s = read_still(bmp, 480);
    CHECK(s.w == 2 && s.h == 1 && s.rgba == std::vector<std::uint8_t>{255, 0, 0, 255, 0, 255, 0, 255});
}

TEST("sliders go as far as the types do") {
    const Limits& l = limits();
    CHECK(l.fps.lo == 1 && l.fps.hi == 240 && l.seconds.hi == 3600 && l.loudness.lo == -60 && l.loudness.hi == -6);
    CHECK(l.pitch.lo == 20 && l.pitch.hi == 1000 && l.ears.hi == 40 && l.pulse.hi == 40 && l.level.lo == -24 && l.chance.hi == 1);
}

TEST("a drone is known by its tones, and any other set is your own") {
    for (const core::Drone& d : core::DRONES) CHECK(drone_name(core::tones_of(d)) == d.name);
    CHECK(drone_name({}) == "none" && drone_name({NEW_TONE}) == "your own");
    CHECK(time_words(20) == "20 s" && time_words(0.5f) == "0.5 s" && time_words(125) == "2 min 5 s" && time_words(3600) == "60 min");
}

TEST("each part of a line has the colour of what it is") {
    const string line = "every 0.5s { image zoom 0..depth } # so";
    string seen;
    for (size_t at = 0; at < line.size();) {
        Ink ink{};
        const size_t to = piece(line, at, line.size(), ink);
        CHECK(to > at);
        seen += "pwnc"[static_cast<size_t>(ink)];
        at = to;
    }
    CHECK(seen == "wnpwwnpppc");
}

TEST("the opacity slider spends its first tenth below one percent, and every step is one Windows can show") {
    const ui::Range& r = limits().opacity;
    CHECK(range_at(r, 0) == 0 && range_at(r, 1) == 1 && range_at(r, 0.1f) < 0.0125f && range_at(r, 0.5f) < 0.26f && range_snap(r, r.step) == r.step);
}

// --- The real window and its thread, never shown ---

namespace {

// Answers until `done`, for at most five seconds.
template <class F>
bool attend(Booth& b, fake::Player& f, int& closed, F&& done) {
    for (int i = 0; i < 2500; ++i) {
        while (auto note = b.next()) {
            if (note->question) b.answer(note->id, f.answer(*note->question));
            else ++closed;
        }
        if (done()) return true;
        WaitForSingleObject(b.asked(), 2);
    }
    return false;
}

HWND own_window() {
    HWND at = nullptr;
    while ((at = FindWindowExW(nullptr, at, WINDOW_CLASS, nullptr)) != nullptr) {
        DWORD process = 0;
        GetWindowThreadProcessId(at, &process);
        if (process == GetCurrentProcessId()) break;
    }
    return at;
}

bool soon(bool (*what)()) {
    for (int i = 0; i < 200; ++i) {
        if (what()) return true;
        Sleep(10);
    }
    return false;
}

}  // namespace

TEST("the window types into the editor, resizes the page, and rests without drawing") {
    fake::Player f = fake::sample(300);
    fake::Memory disk;
    fake::furnish(disk);
    Model m;
    std::vector<Ask> asks;
    Window w(m, disk, {.read = fake::read, .plays = fake::plays}, [&](const Ask& a) { asks.push_back(a); });
    // Whoever works at this computer may be holding Shift just now, and a thread begins with the keys as they are.
    BYTE held[256]{};
    held[VK_SHIFT] = held[VK_LSHIFT] = 0x80;
    SetKeyboardState(held);
    if (!w.open(true)) {
        std::puts("no window here, so it was not tested");
        return;
    }
    const auto turns = [&](int ms) {
        for (const std::uint64_t end = clock_ms() + static_cast<std::uint64_t>(ms); clock_ms() < end;) {
            w.tick();
            for (const Ask& a : std::exchange(asks, {})) w.take(f.answer(question_of(a)));
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(1);
        }
    };
    turns(50);
    CHECK(m.gone.empty() && m.now.pattern == "drift");
    w.act({.what = Do::Go, .section = Section::Patterns});
    w.act({.what = Do::Open, .group = Group::Pattern, .text = "drift"});
    // Just past the end of the first line.
    const ui::Rect at = w.scene().find(path(body(), "editor", "sheet"))->at;
    const LPARAM where = MAKELPARAM(std::lround((at.right() - 20) * w.scale()), std::lround((at.y + 14) * w.scale()));
    PostMessageW(w.hwnd(), WM_LBUTTONDOWN, 0, where);
    PostMessageW(w.hwnd(), WM_LBUTTONUP, 0, where);
    for (const wchar_t c : {L' ', L'h', L'i', wchar_t{0xD83D}, wchar_t{0xDE00}}) PostMessageW(w.hwnd(), WM_CHAR, c, 1);
    // On a busy computer this takes longer than a moment, but it comes.
    for (int i = 0; i < 100 && m.draft->sheet.text.find("\U0001F600") == string::npos; ++i) turns(20);
    CHECK(m.draft && m.draft->sheet.text.starts_with("# Pictures drift closer, with a word on every second one. hi😀\n"));
    SetWindowPos(w.hwnd(), nullptr, 0, 0, 1200, 820, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    turns(30);
    RECT r{};
    GetClientRect(w.hwnd(), &r);
    CHECK(std::abs(w.scene().nodes()[0].at.w - static_cast<float>(r.right) / w.scale()) < 0.1f);
    turns(500);
    const unsigned before = w.drawn();
    turns(2500);
    CHECK(w.drawn() == before);
    // Text no one saved keeps the window open the first time it is asked to close.
    SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    CHECK(!w.closed() && m.draft->leaving == Exit::Shut);
    SendMessageW(w.hwnd(), WM_CLOSE, 0, 0);
    CHECK(w.closed());
}

TEST("resting on a clip plays it beside its row, and moving on stops that") {
    fake::Player f = fake::sample(0);
    fake::Memory disk;
    fake::furnish(disk);
    Model m;
    std::vector<Ask> asks;
    Window w(m, disk, {.read = fake::read, .plays = fake::plays}, [&](const Ask& a) { asks.push_back(a); });
    if (!w.open(true)) return;
    const auto turns = [&](int ms) {
        for (const std::uint64_t end = clock_ms() + static_cast<std::uint64_t>(ms); clock_ms() < end;) {
            w.tick();
            for (const Ask& a : std::exchange(asks, {})) w.take(f.answer(question_of(a)));
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            Sleep(1);
        }
    };
    turns(50);
    w.act({.what = Do::Go, .section = Section::Themes});
    w.act(open(Group::Theme, "coast/storm"));
    const auto on = [&](string_view file) {
        const auto at = static_cast<size_t>(std::find_if(m.files.begin(), m.files.end(), [&](const File& x) { return x.name == file; }) - m.files.begin());
        const Id row = path(page_id(m), "files", at, "row");
        w.act({.what = Do::Scroll, .pt = -1e9f});
        w.act({.what = Do::Scroll, .pt = static_cast<float>(at) * 27});
        const ui::Rect r = w.scene().find(row)->at;
        w.event({.kind = EvK::Move, .x = r.x + 200, .y = r.y + 10});
    };
    on("surf.webm");
    turns(20);
    CHECK(!m.preview);
    turns(500);
    CHECK(m.preview && m.preview->name == "surf.webm" && m.preview->still.w == 160 && m.preview->rev > 5);
    // The same with one that cannot be opened, and nothing at all beside the rows.
    on("loop.gif");
    turns(300);
    CHECK(m.preview && m.preview->name == "loop.gif" && m.preview->note == "It is damaged.");
    w.event({.kind = EvK::Move, .x = 300, .y = 20});
    turns(200);
    CHECK(!m.preview && m.clip.empty());
    const unsigned before = w.drawn();
    turns(300);
    CHECK(w.drawn() == before);
}

TEST("inside the player the menus live on a thread of their own, which costs nothing until they are wanted") {
    fake::Player f = fake::sample(300);
    fake::Memory disk;
    int closed = 0;
    Booth b({.unseen = true, .read = fake::read, .disk = &disk});
    CHECK(!b.next() && !b.is_up());
    b.changed();
    CHECK(b.show(false) && b.show(true));
    for (int round = 0; round < 3; ++round) {
        f.heard.clear();
        CHECK(attend(b, f, closed, [&] { return !f.heard.empty(); }));
        // A change is looked at soon, without being asked twice.
        f.heard.clear();
        b.changed();
        CHECK(attend(b, f, closed, [&] { return !f.heard.empty(); }));
        b.show(false);
        Sleep(60);
        attend(b, f, closed, [] { return true; });
        Sleep(60);
        f.heard.clear();
        b.changed();
        Sleep(60);
        CHECK(!b.next() && f.heard.empty() && !own_window());
        if (round < 2) b.show(true);
    }
    CHECK(closed == 0);
}

TEST("over an overlay the menus are above all other windows, also when they were open before it") {
    fake::Memory disk;
    Booth b({.unseen = true, .read = fake::read, .disk = &disk});
    const auto above = [] { return own_window() && (GetWindowLongPtrW(own_window(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    const auto below = [] { return own_window() && (GetWindowLongPtrW(own_window(), GWL_EXSTYLE) & WS_EX_TOPMOST) == 0; };
    // Said before they are open.
    b.keep_above(true);
    b.show(true);
    CHECK(soon(above));
    b.keep_above(false);
    CHECK(soon(below));
    b.keep_above(true);
    CHECK(soon(above));
}

// --- Not in Blood's tests ---

TEST("the keyboard reaches every control, shows where it is, and scrolls there") {
    Bench b(false, 0);
    b.size(MIN_W, MIN_H);
    size_t all = 0;
    for (const ui::Node& n : b.scene.nodes()) all += n.takes();
    std::vector<Id> seen;
    for (size_t i = 0; i < all; ++i) {
        b.key(VK_TAB);
        const ui::Node* n = b.scene.focused();
        CHECK(n && n->at.y >= 0 && n->at.bottom() <= b.h && std::find(seen.begin(), seen.end(), n->id) == seen.end());
        if (n) seen.push_back(n->id);
    }
    CHECK(seen.size() == all && b.scene.offset() > 0);
    b.key(VK_TAB);
    CHECK(b.scene.focused()->id == seen[0]);
    b.key(VK_TAB, SHIFT);
    CHECK(b.scene.focused()->id == seen.back());
    // Space presses, arrows nudge, and elsewhere they scroll.
    b.scene.focus(path(page(b), "dials", "look", "reverse", "switch"), true);
    b.key(VK_SPACE);
    CHECK(b.f.settings().spiral.reverse);
    b.scene.focus(path(page(b), "dials", "look", "zoom", "slider"), true);
    const float zoom = b.m.show.zoom;
    b.key(VK_LEFT);
    b.key(VK_PRIOR);
    CHECK(std::abs(b.f.settings().zoom - zoom - 0.09f) < 0.001f);
    b.key(VK_PRIOR, SHIFT);
    const double down = b.scene.offset();
    b.scene.focus(0, false);
    b.key(VK_UP);
    CHECK(b.scene.offset() < down);
    b.key('2', CTRL);
    CHECK(b.m.section == Section::Patterns);
}

TEST("a field takes typing, keeps half a number, and gives way when it is left") {
    Bench b(false, 0);
    const Id field = path(page(b), "dials", "inputs", 0u, "value");
    const ui::Rect at = b.find(field)->at;
    click(b, at.x + 60, at.y + 15);
    CHECK(b.scene.focused() && b.scene.focused()->id == field);
    b.key('A', CTRL);
    b.type("3");
    b.type(".");
    CHECK(b.scene.words(*b.find(field)) == "3." && input(b, "swirl") == 3.0f);
    b.type("5");
    CHECK(input(b, "swirl") == 3.5f);
    b.key('Z', CTRL);
    b.key('Z', CTRL);
    CHECK(b.scene.words(*b.find(field)) == "2.6");
    // The slider beside it wins over what was typed.
    const ui::Rect bar = b.find(path(page(b), "dials", "inputs", 0u, "slider"))->at;
    click(b, bar.x + 1, bar.y + bar.h / 2);
    CHECK(input(b, "swirl") == 0.0f && b.scene.words(*b.find(field)) == "0" && b.m.typed.empty());
    // A double click takes a word, and a paste has only one line.
    const Id say = path(page(b), "say", "text");
    b.scene.focus(say, true);
    b.type("let it");
    const ui::Rect box = b.find(say)->at;
    click(b, box.x + 14, box.y + 15);
    click(b, box.x + 14, box.y + 15, 2);
    b.key('C', CTRL);
    CHECK(b.clip == "let");
    b.clip = "a\r\nb";
    b.key('V', CTRL);
    b.key(VK_RETURN);
    CHECK(b.f.settings().words.say == std::vector<string>{"a b it"});
}

TEST("drawing only what changed gives the same picture as drawing all of it") {
    for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f}) {
        Bench b(false, 60);
        b.scene.scale(scale);
        b.size(MIN_W, MIN_H);
        const ui::Pixels all{0, 0, std::lround(MIN_W * scale), std::lround(MIN_H * scale)};
        struct Canvas {
            HDC dc = CreateCompatibleDC(nullptr);
            std::uint32_t* bits = nullptr;
            HGDIOBJ was;
            Canvas(int w, int h) {
                const BITMAPINFO info{.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = w, .biHeight = -h, .biPlanes = 1, .biBitCount = 32}};
                was = SelectObject(dc, CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0));
            }
            ~Canvas() {
                DeleteObject(SelectObject(dc, was));
                DeleteDC(dc);
            }
        } kept(all.r, all.b), fresh(all.r, all.b);
        ui::Surface partial(b.texts), whole(b.texts, true);
        std::mt19937 random(static_cast<unsigned>(scale * 100));
        const auto some = [&](float most) { return static_cast<float>(random() % 1000) / 1000 * most; };
        int wrong = 0;
        std::uint64_t steps = 0;
        for (int i = 0; i < 260; ++i) {
            switch (random() % 15) {
                case 0: b.go(static_cast<Section>(random() % SECTIONS)); break;
                case 1: b.key(VK_TAB); break;
                case 2: b.act({.what = Do::Open, .group = Group::Pattern, .text = "drift"}); break;
                case 3: b.type("a b\n"); break;
                case 4:
                    b.act({.what = Do::Set, .on = false, .edit = {.kind = EK::BedDb, .x = -60 + some(54)}});
                    break;
                case 5: pointer(b, EvK::Down, 220 + some(500), 60 + some(400)); break;
                case 6: pointer(b, EvK::Up, some(MIN_W), some(MIN_H)); break;
                case 11:
                    // A list with something shown over it, which has to stay in its place when the list moves.
                    b.go(Section::Themes);
                    if (b.m.theme.empty()) b.act(open(Group::Theme, "coast/storm"));
                    b.act({.what = Do::Peek, .text = b.m.files[random() % 30].name});
                    break;
                case 7: b.act({.what = Do::ShowColour, .n = random() % 4}); break;
                case 8: pointer(b, EvK::Move, some(MIN_W), some(MIN_H)); break;
                default: b.event({.kind = EvK::Wheel, .x = 400, .y = 300, .dy = some(260) - 130}); break;
            }
            // Now and then something else has been over a part of the window.
            std::vector<ui::Pixels> lost;
            if (random() % 4 == 0) {
                const int x = static_cast<int>(some(MIN_W * scale)), y = static_cast<int>(some(MIN_H * scale));
                lost.push_back(ui::Pixels{x, y, x + 150, y + 90}.cut(all));
                GdiFlush();
                for (int v = lost[0].t; v < lost[0].b; ++v)
                    for (int u = lost[0].l; u < lost[0].r; ++u) kept.bits[static_cast<size_t>(v) * static_cast<size_t>(all.r) + static_cast<size_t>(u)] = 0xFF00FF;
            }
            partial.draw(kept.dc, b.scene, all, scale, lost, nullptr);
            whole.forget();
            whole.draw(fresh.dc, b.scene, all, scale, {}, nullptr);
            GdiFlush();
            ++steps;
            int most = 0;
            size_t at = 0;
            for (size_t p = 0; p < static_cast<size_t>(all.r) * static_cast<size_t>(all.b); ++p) {
                const std::uint32_t x = kept.bits[p], y = fresh.bits[p];
                if (((x ^ y) & 0xFFFFFF) == 0) continue;
                for (int s = 0; s < 24; s += 8)
                    if (const int d = std::abs(static_cast<int>(x >> s & 255) - static_cast<int>(y >> s & 255)); d > most) most = d, at = p;
            }
            // Scrolling may round one smoothed edge the other way.
            if (most > 1 && ++wrong <= 3) std::printf("scale %.2f step %d: %d levels off at %zu,%zu\n", scale, i, most, at % static_cast<size_t>(all.r), at / static_cast<size_t>(all.r));
        }
        CHECK(wrong == 0);
        CHECK(partial.drawn() * 2 < whole.drawn());
    }
}

TEST("Space pauses unless something has the keyboard, and O lays the show over the desktop") {
    Bench b(false, 0);
    b.key(VK_SPACE);
    CHECK(b.f.settings().paused);
    b.key('P');
    CHECK(!b.f.settings().paused);
    b.key('O');
    CHECK(b.f.settings().screen == core::Screen::Overlay);
    b.key('O');
    CHECK(b.f.settings().screen == core::Screen::Window);
    // On a control it presses that one.
    b.scene.focus(path(page(b), "controls", "mute"), true);
    b.key(VK_SPACE);
    CHECK(b.f.settings().sound.mute && !b.f.settings().paused);
    // Where text goes both are letters.
    b.scene.focus(path(page(b), "say", "text"), false);
    b.key(VK_SPACE);
    b.type(" ");
    b.key('O');
    b.type("o");
    CHECK(b.m.typed == " o" && !b.f.settings().paused && b.f.settings().screen == core::Screen::Window);
}

TEST("a key that is held down switches once") {
    Bench b(false, 0);
    b.key('M');
    CHECK(b.f.settings().sound.mute);
    for (int i = 0; i < 5; ++i) b.event({.kind = EvK::Key, .key = 'M', .again = true});
    CHECK(b.f.settings().sound.mute);
    b.event({.kind = EvK::Key, .key = VK_F2, .again = true});
    CHECK(!b.quit);
    b.key(VK_F2);
    CHECK(b.quit);
}

TEST("a late answer from before the menus were closed is not taken for another's") {
    fake::Player f = fake::sample(0);
    fake::Memory disk;
    int closed = 0;
    Booth b({.unseen = true, .read = fake::read, .disk = &disk});
    b.show(true);
    std::optional<Note> old;
    for (int i = 0; i < 500 && !old; ++i) {
        old = b.next();
        if (!old) Sleep(2);
    }
    CHECK(old && old->question);
    if (!old) return;
    b.show(false);
    b.show(true);
    b.answer(old->id, Gone{"This is old."});
    f.heard.clear();
    CHECK(attend(b, f, closed, [&] { return f.heard.size() >= 2; }));
    CHECK(closed == 0);
}

int wmain(int count, wchar_t** args) {
    const std::wstring_view what = count > 1 ? args[1] : L"";
    if (what == L"shots" && count == 3) return fake::shots(args[2]);
    if (what == L"bench") return fake::bench();
    if (what == L"demo") {
        // Appears on the desktop: for people to try.
        fake::Player f = fake::sample(300);
        fake::Memory disk;
        fake::furnish(disk);
        bool closed = false;
        Booth b({.remote = count > 2, .read = fake::read, .disk = &disk});
        b.show(true);
        while (!closed) {
            WaitForSingleObject(b.asked(), INFINITE);
            while (auto note = b.next()) {
                if (note->question) b.answer(note->id, f.answer(*note->question));
                else closed = true;
            }
        }
        return 0;
    }
    return check::run();
}
