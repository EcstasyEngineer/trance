// The pages. Every function here only reads the model; anything the person does leaves as an `Act`.
#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

#include "menu/model.h"

namespace menu {

using std::string;
using std::string_view;
using Do = Act::Do;
using EK = Edit::Kind;
using SK = Slot::Kind;
using ui::Align;
using ui::Box;
using ui::Color;
using ui::Face;
using ui::FILL;
using ui::fixed;
using ui::Font;
using ui::HUG;
using ui::Key;
using ui::LOOK;
using ui::Pad;
using ui::Range;
using ui::Role;
using ui::Style;
using ui::View;

namespace {

constexpr float SIDE = 184;
constexpr const char* KEYS[SECTIONS] = {"now", "patterns", "themes", "sound", "show", "remote"};

string count(size_t n) { return std::to_string(n); }

template <class T>
bool has(const std::vector<T>& all, const T& x) {
    return std::find(all.begin(), all.end(), x) != all.end();
}

Act set(Edit e, bool done = true) { return {.what = Do::Set, .on = done, .edit = std::move(e)}; }
Act plain_act(Do what) { return {.what = what}; }

// --- Controls ---

void para(View& v, Key key, string_view s, float size, Color c) { v.text(key, s, {.size = size}, c, FILL); }

void heading(View& v, string_view title, string_view detail) {
    auto col = v.col("heading", {.gap = 4});
    v.text("title", title, {22, Face::Semibold}, LOOK.text, HUG, HUG, {}, Role::Heading);
    if (!detail.empty()) para(v, "detail", detail, 13, LOOK.muted);
}

void eyebrow(View& v, Key key, string_view s) { v.text(key, s, {12, Face::Semibold}, LOOK.muted); }

constexpr Box CARD{.pad = Pad::xy(16, 6), .style = {.bg = LOOK.card, .radius = 10}};

void hairline(View& v, size_t ix = 0) { v.rect({"line", ix}, FILL, fixed(1), {.bg = LOOK.line}); }

enum class Tone : std::uint8_t { Plain, Strong, Danger };

void button(View& v, Key key, string_view label, Tone tone, bool enabled, Act act) {
    const Color bg = tone == Tone::Plain ? LOOK.raised : tone == Tone::Strong ? LOOK.accent : over(LOOK.card, LOOK.bad, 0.16f);
    const Color fg = tone == Tone::Plain ? LOOK.text : tone == Tone::Strong ? LOOK.on_accent : LOOK.bad;
    Box box{.w = HUG, .h = fixed(30), .pad = Pad::xy(12, 6), .style = {.bg = enabled ? bg : LOOK.raised, .radius = 7}};
    if (enabled) {
        box.style.hover = over(bg, LOOK.text, 0.10f);
        box.style.pressed = over(bg, LOOK.text, 0.18f);
    }
    v.button(key, label, {}, {12.5f, Face::Medium, Align::Center}, enabled ? fg : LOOK.faint, box, Role::Button, false, enabled ? std::move(act) : Act{});
}

// A small on/off button for choices that sit inside a row. Its name says which row.
void chip(View& v, Key key, string_view label, string_view spoken, float width, bool on, bool enabled, Act act) {
    const Color bg = on ? LOOK.accent : LOOK.raised;
    Box box{.w = fixed(width), .h = fixed(24), .pad = Pad::xy(4, 0), .style = {.bg = bg, .radius = 6}};
    if (enabled) box.style.hover = lit(bg, {1, 1, 1, 1}, 0.10f);
    v.button(key, label, spoken, {11.5f, Face::Medium, Align::Center}, on ? LOOK.on_accent : enabled ? LOOK.muted : LOOK.faint, box, Role::Switch, on, enabled ? std::move(act) : Act{});
}

// A quiet text button in a row.
void link(View& v, Key key, string_view label, string_view spoken, float width, Act act) {
    v.button(key, label, spoken, {12, Face::Medium, Align::Center}, LOOK.muted, {.w = fixed(width), .h = fixed(24), .pad = Pad::xy(4, 0), .style = {.hover = lit(LOOK.card, {1, 1, 1, 1}, 0.10f), .radius = 6}}, Role::Button, false,
             std::move(act));
}

void tag(View& v, Key key, string_view s, Color c) {
    v.button(key, s, {}, {11, Face::Medium}, c, {.w = HUG, .h = fixed(20), .pad = Pad::xy(7, 0), .style = {.bg = over(LOOK.card, c, 0.16f), .radius = 5}}, Role::Text, false, {});
}

// Name and explanation on the left; what is said next comes on the right.
[[nodiscard]] View::Scope setting(View& v, Key key, string_view title, string_view detail) {
    v.begin_row(key, {.gap = 16, .align = Align::Center, .pad = Pad::xy(0, 10)});
    {
        auto words = v.col("words", {.gap = 2});
        v.text("title", title, {13.5f, Face::Medium}, LOOK.text, FILL);
        if (!detail.empty()) para(v, "detail", detail, 12, LOOK.muted);
    }
    return View::Scope(v);
}

// The width a slider gets beside its name, from the width of the window.
float dial_width(const View& v) { return std::clamp((v.width() - 272) * 0.46f, 200.0f, 420.0f); }

// A slider with its name and value, for one line of a card.
void dial(View& v, Key key, string_view label, string_view shown, float value, const Range& r, ui::Send send, float thumb = ui::THUMB) {
    auto row = v.row(key, {.gap = 14, .align = Align::Center, .pad = Pad::xy(0, 7)});
    v.text("name", label, thumb > ui::THUMB ? Font{14, Face::Medium} : Font{13}, LOOK.text, FILL);
    v.slider("slider", label, shown, value, r, dial_width(v), true, thumb, std::move(send));
    v.text("value", shown, {12.5f, Face::Regular, Align::End}, LOOK.muted, fixed(84));
}

// The same for a setting that is a number.
void dial(View& v, Key key, string_view label, string_view shown, float value, const Range& r, EK kind) {
    dial(v, key, label, shown, value, r, [kind](float x, bool done) { return set({.kind = kind, .x = x}, done); });
}

// A field that keeps what is being typed until it makes sense. `stored` shows when it is not in use.
void entry(View& v, const Model& m, Key key, string_view label, Slot slot, string_view stored, ui::Size w, bool enters = false) {
    v.field(key, label, slot, m.slot == slot ? string_view(m.typed) : stored, w, enters);
}

// A message that stays until its cause goes away.
void banner(View& v, Key key, Color c, string_view s) {
    auto col = v.col(key, {.pad = Pad::xy(12, 8), .style = {.bg = over(LOOK.bg, c, 0.13f), .radius = 8}});
    v.text("text", s, {12.5f}, c, FILL, HUG, {}, Role::Live);
}

// Something is about to be lost: whether to keep it, and the way on.
void question(View& v, Key key, string_view words, const char* keep, string_view keep_label, Do keeps, const char* lose, string_view lose_label, Do loses) {
    auto row = v.row(key, {.gap = 8, .align = Align::Center});
    banner(v, "words", LOOK.warn, words);
    button(v, keep, keep_label, Tone::Plain, true, plain_act(keeps));
    button(v, lose, lose_label, Tone::Danger, true, plain_act(loses));
}

void refused(View& v, const Model& m) {
    if (!m.refused.empty()) banner(v, "refused", LOOK.bad, m.refused);
}

void leaving(View& v, const Draft& d) {
    if (d.leaving != Exit::None) question(v, "leaving", "This pattern is not saved. What should happen to it?", "keep", "Keep editing", Do::KeepPattern, "drop", "Throw it away", Do::DropPattern);
}

void gap(View& v) { v.rect("gap", FILL, fixed(1)); }

// The overlay on, or back to what was before it.
Edit overlay_edit(const Model& m) { return {.kind = EK::Screen, .screen = m.show.screen == core::Screen::Overlay ? m.solid : core::Screen::Overlay}; }

// --- Around the pages ---

// An open row gets the page to itself, under its own key, so it starts at the top and the list keeps its place.
const char* scroll_key(const Model& m) {
    if (choosing(m)) return "seats";
    if (!m.gone.empty()) return "gone";
    if (m.section == Section::Themes && !m.theme.empty()) return "theme";
    return KEYS[static_cast<size_t>(m.section)];
}

void shortcuts(View& v, const Model& m) {
    v.key(VK_ESCAPE, {}, plain_act(Do::Back));
    if (choosing(m)) return;
    // The key that opened them closes them.
    if (!m.remote) v.key(VK_F2, {}, plain_act(Do::Shut));
    for (size_t i = 0; i < sections(m); ++i) v.key(static_cast<std::uint32_t>('1' + i), {.cmd = true}, {.what = Do::Go, .section = static_cast<Section>(i)});
    v.key('S', {.cmd = true}, plain_act(Do::Save));
    v.key(VK_NEXT, {}, {.what = Do::Scroll, .pt = 400});
    v.key(VK_PRIOR, {}, {.what = Do::Scroll, .pt = -400});
    v.key(VK_DOWN, {}, {.what = Do::Scroll, .pt = 60});
    v.key(VK_UP, {}, {.what = Do::Scroll, .pt = -60});
    v.key(VK_HOME, {}, {.what = Do::Scroll, .pt = -1e9f});
    v.key(VK_END, {}, {.what = Do::Scroll, .pt = 1e9f});
    if (!m.gone.empty()) return;
    v.key('M', {}, set({.kind = EK::Mute, .on = !m.show.sound.mute}));
    // P is what it was before Space.
    for (const std::uint32_t key : {std::uint32_t{VK_SPACE}, std::uint32_t{'P'}}) v.key(key, {}, set({.kind = EK::Paused, .on = !m.show.paused}));
    v.key('O', {}, set(overlay_edit(m)));
    v.key('N', {}, plain_act(Do::Next));
}

void sidebar(View& v, const Model& m) {
    auto side = v.col("side", {.w = fixed(SIDE), .h = FILL, .gap = 2, .pad = {12, 0, 12, 12}, .style = {.bg = LOOK.side}});
    v.text("name", m.remote ? "tist" : "trance", {15, Face::Semibold}, LOOK.text, FILL, fixed(48), Pad::xy(10, 12));
    const auto item = [&](Key key, string_view label, Font font, Color ink, float h, bool here, Role role, Act act) {
        v.button(key, label, {}, font, ink, {.w = FILL, .h = fixed(h), .pad = Pad::xy(10, 0), .style = {.bg = here ? LOOK.raised : Color{}, .hover = here ? LOOK.raised : LOOK.card, .radius = 7}}, role, here, std::move(act));
    };
    if (!choosing(m)) {
        for (size_t i = 0; i < sections(m); ++i) {
            const auto s = static_cast<Section>(i);
            const bool here = s == m.section;
            item(KEYS[i], title_of(s), {13, here ? Face::Medium : Face::Regular}, here ? LOOK.text : LOOK.muted, 32, here, Role::Choice, {.what = Do::Go, .section = s});
        }
    }
    v.rect("gap", FILL, FILL);
    if (choosing(m)) return;
    const size_t n = m.now.notes.size();
    if (m.gone.empty() && n > 0) item("notes", n == 1 ? "1 problem" : count(n) + " problems", {12, Face::Medium}, LOOK.warn, 28, false, Role::Button, {.what = Do::Go, .section = Section::Show});
    if (m.remote) {
        {
            auto seat = v.row("seat", {.pad = Pad::xy(10, 0)});
            v.text("name", tail(m.joined, 22), {12}, LOOK.faint);
        }
        item("leave", "Another player", {12, Face::Medium}, LOOK.muted, 28, false, Role::Button, plain_act(Do::Leave));
    }
    const string_view word = !m.gone.empty() ? "Not connected" : m.slow ? "Waiting for an answer" : m.show.screen == core::Screen::Hidden ? "Hidden" : m.show.paused ? "Paused" : m.show.sound.mute ? "Playing, muted" : "Playing";
    v.text("status", word, {12}, word == "Playing" ? LOOK.faint : LOOK.warn, HUG, HUG, Pad::xy(10, 0), Role::Live);
}

// Always in the same place, so a glance says whether the show differs from its file.
void unsaved(View& v, const Model& m) {
    auto top = v.row("top", {.h = fixed(52), .gap = 8, .align = Align::Center, .pad = {28, 0, 28, 0}});
    gap(v);
    if (!m.gone.empty() || choosing(m)) return;
    if (!m.now.changed) {
        v.text("saved", "Saved", {12}, LOOK.faint);
    } else if (m.ask_reset) {
        v.text("sure", "Go back to what the file says?", {12.5f}, LOOK.warn);
        button(v, "keep", "Keep changes", Tone::Plain, true, plain_act(Do::AskReset));
        button(v, "reset", "Undo them all", Tone::Danger, true, plain_act(Do::Reset));
    } else {
        v.rect("dot", fixed(7), fixed(7), {.bg = LOOK.warn, .radius = ui::ROUND});
        v.text("unsaved", "Unsaved changes", {12.5f, Face::Medium}, LOOK.warn, HUG, HUG, {}, Role::Live);
        button(v, "undo", "Undo changes", Tone::Plain, true, plain_act(Do::AskReset));
        // Not `Save`: in the pattern editor that means the pattern.
        button(v, "save", "Save show", Tone::Strong, true, plain_act(Do::SaveShow));
    }
}

void gone_page(View& v, const Model& m) {
    if (m.remote) {
        if (!m.away) heading(v, "trance is not running", "Started again, it plays the show it had.");
        else heading(v, "Lost " + m.joined, "It is tried again every few seconds, and this page goes away by itself. What plays there goes on meanwhile.");
        {
            auto card = v.col("why", CARD);
            auto row = setting(v, "row", "What happened", m.gone);
        }
        auto other = v.row("other", {.gap = 8});
        if (!m.away) button(v, "start", "Start trance", Tone::Strong, true, plain_act(Do::Start));
        button(v, "button", "Choose another player", Tone::Plain, true, plain_act(Do::Leave));
    } else {
        heading(v, "One moment", "The player has not answered yet.");
    }
    if (m.draft && m.draft->dirty()) {
        banner(v, "draft", LOOK.warn, "The pattern you were editing is still here, and is not saved. It comes back with the player.");
        leaving(v, *m.draft);
    }
}

// Where tist.exe starts: every player it knows of, one press away, and room for another.
void seats_page(View& v, const Model& m) {
    heading(v, "Which player?", "This steers a trance that is running, here or on another computer.");
    if (!m.gone.empty()) banner(v, "gone", LOOK.bad, m.gone);
    if (!m.calling.empty()) banner(v, "calling", LOOK.good, "Connecting to " + m.calling + "…");
    {
        auto card = v.col("found", CARD);
        if (m.seats.empty()) {
            auto none = v.row("none", {.pad = Pad::xy(0, 10)});
            para(v, "words", m.finding ? "Looking around…" : "No trance is running here. One on another computer shows up here only if it allows remote control and is on this network.", 13, LOOK.muted);
        }
        for (size_t i = 0; i < m.seats.size(); ++i) {
            const Seat& seat = m.seats[i];
            auto col = v.col(i);
            if (i > 0) hairline(v);
            auto row = v.row("row", {.gap = 16, .align = Align::Center, .pad = Pad::xy(0, 9)});
            const bool locked = seat.away && seat.code.empty(), ready = m.calling.empty();
            {
                auto words = v.col("words", {.gap = 2});
                v.text("name", tail(seat.name, 48), {14, Face::Medium}, LOOK.text, FILL);
                para(v, "about", locked ? seat.place + ", needs its pairing code" : seat.away ? seat.place : tail(seat.about, 60), 12, LOOK.muted);
            }
            if (locked) button(v, "go", "Enter its code", Tone::Plain, ready, {.what = Do::Type, .slot = {SK::Place}, .text = seat.place});
            else button(v, "go", "Connect", Tone::Strong, ready, {.what = Do::Call, .text = seat.place, .code = seat.code});
        }
    }
    {
        auto again = v.row("again", {.gap = 8});
        // Where one runs already there is nothing to start.
        if (std::all_of(m.seats.begin(), m.seats.end(), [](const Seat& s) { return s.away; })) button(v, "start", "Start trance", Tone::Strong, m.calling.empty() && !m.finding, plain_act(Do::Start));
        button(v, "button", m.finding ? "Looking…" : "Look again", Tone::Plain, !m.finding, plain_act(Do::FindPlayers));
    }
    eyebrow(v, "other-title", "Another computer");
    auto card = v.col("other", CARD);
    {
        auto place = v.row("place", {.gap = 8, .align = Align::Center, .pad = {0, 10, 0, 8}});
        entry(v, m, "place", "Its name or address", {SK::Place}, m.place, FILL, true);
        entry(v, m, "code", "Pairing code", {SK::Code}, m.code, fixed(210), true);
        button(v, "go", "Connect", Tone::Strong, m.calling.empty() && !trim(m.place).empty() && !trim(m.code).empty(), {.what = Do::Call, .text = m.place, .code = m.code});
    }
    auto how = v.row("how", {.pad = {0, 0, 0, 10}});
    para(v, "words", "The code is in trance there, under Remote control. It is kept on this computer, so it is typed once.", 12, LOOK.muted);
}

// --- Now playing ---

// Everything one changes while it plays, in the order of how fast it has to be found. What is above the inputs never moves, whichever
// pattern plays.

// The width between the margins of a page, and whether two columns fit in it.
float page_width(const View& v) { return v.width() - SIDE - 56; }
bool two_columns(const View& v) { return page_width(v) >= 640; }

constexpr Box PANEL{.pad = Pad::xy(12, 4), .style = {.bg = LOOK.card, .radius = 10}};

// A live switch: a name that stays the same, a tick when it is so, and its key.
void tile(View& v, Key key, string_view label, string_view hint, string_view detail, bool on, Edit edit) {
    const Color bg = on ? over(LOOK.card, LOOK.accent, 0.22f) : LOOK.card;
    auto row = v.press(key, {.h = fixed(44), .gap = 6, .align = Align::Center, .pad = Pad::xy(two_columns(v) ? 12.0f : 7.0f, 0), .style = {.bg = bg, .hover = over(bg, LOOK.text, 0.08f), .radius = 9}}, label, Role::Switch, on, set(std::move(edit)));
    {
        auto box = v.row("box", {.w = fixed(16), .h = fixed(16), .align = Align::Center, .center = true, .style = {.bg = on ? LOOK.accent : Color{}, .border = on ? LOOK.accent : LOOK.faint, .border_w = 1.5f, .radius = 4}});
        if (on) v.text("tick", "✓", {11, Face::Semibold}, LOOK.on_accent);
    }
    {
        auto words = v.col("words");
        v.text("label", label, {13, Face::Semibold}, on ? LOOK.accent : LOOK.text);
        if (!detail.empty() && two_columns(v)) v.text("detail", detail, {10.5f}, LOOK.faint);
    }
    v.text("hint", hint, {11}, LOOK.faint);
}

string theme_label(string_view name);

// `picture_time` as `Picture time`. The file keeps its own name.
string spoken_name(string s) {
    std::replace(s.begin(), s.end(), '_', ' ');
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 32);
    return s;
}

// One of several names to press, only as wide as its name.
void pill(View& v, Key key, string_view label, string_view spoken, bool chosen, Role role, Act act) {
    const Color bg = chosen ? LOOK.accent : LOOK.raised;
    v.button(key, label, spoken, {11.5f, Face::Medium, Align::Center}, chosen ? LOOK.on_accent : LOOK.text,
             {.w = HUG, .h = fixed(25), .pad = Pad::xy(9, 0), .style = {.bg = bg, .hover = lit(bg, {1, 1, 1, 1}, 0.10f), .radius = 6}}, role, chosen, std::move(act));
}

struct Pill {
    string label, spoken;
    bool chosen;
    Act act;
    Role role = Role::Choice;
};

// A title, and beside it as many rows of pills as it takes.
void pills(View& v, Key key, string_view title, const std::vector<Pill>& all) {
    constexpr float NAME = 70;
    const float room = page_width(v) - NAME - 10;
    auto row = v.row(key, {.gap = 10});
    v.text("title", title, {12, Face::Semibold}, LOOK.muted, fixed(NAME), HUG, Pad::xy(0, 4));
    auto col = v.col("rows", {.gap = 5});
    for (size_t i = 0, line = 0; i < all.size(); ++line) {
        auto r = v.row(line, {.gap = 5});
        float used = 0;
        // A guess at their widths that is never too small.
        for (size_t first = i; i < all.size(); ++i) {
            const float w = static_cast<float>(all[i].label.size()) * 6.7f + 23;
            if (i > first && used + w > room) break;
            used += w;
            pill(v, {"pill", i}, all[i].label, all[i].spoken, all[i].chosen, all[i].role, all[i].act);
        }
    }
}

// A name, a slider for a hand that has no time to aim, and the value. `bar` is the slider's width.
void knob(View& v, Key key, string_view label, string_view shown, float value, const Range& r, float bar, ui::Send send) {
    auto row = v.row(key, {.h = fixed(32), .gap = 10, .align = Align::Center});
    v.text("name", label, {13, Face::Medium}, LOOK.text, FILL);
    v.slider("slider", label, shown, value, r, bar, true, ui::BIG_THUMB, std::move(send));
    v.text("value", shown, {12.5f, Face::Regular, Align::End}, LOOK.muted, fixed(64));
}
void knob(View& v, Key key, string_view label, string_view shown, float value, const Range& r, float bar, EK kind) {
    knob(v, key, label, shown, value, r, bar, [kind](float x, bool done) { return set({.kind = kind, .x = x}, done); });
}

string loudness_text(const Model& m) { return fixed_text(m.show.sound.bed_db, 1) + " dB"; }

// What is on the player's screen, a moment ago.
void screen_box(View& v, const Model& m) {
    constexpr float W = 144, H = 81;
    auto box = v.row("screen", {.w = fixed(W), .h = fixed(H), .align = Align::Center, .center = true, .style = {.bg = LOOK.side, .radius = 8}, .clip = true});
    const Still& s = m.shot.still;
    const bool hidden = m.show.screen == core::Screen::Hidden;
    if (hidden || s.w == 0 || s.h == 0) {
        v.text("none", hidden ? "Hidden" : "No picture yet", {12}, LOOK.faint);
        return;
    }
    const float w = static_cast<float>(s.w), h = static_cast<float>(s.h), scale = std::min(W / w, H / h);
    v.image("image", "What is on the screen of " + m.joined, w * scale, h * scale, {m.shot.rev, s.w, s.h, &s.rgba});
}

// What plays, and how it is shown.
void playing(View& v, const Model& m) {
    const core::Show& s = m.show;
    auto both = v.row("playing", {.gap = 14, .align = Align::Center});
    {
        auto lines = v.col("lines", {.gap = 2});
        {
            auto row = v.row("what", {.h = fixed(30), .gap = 8, .align = Align::Center});
            v.text("pattern", m.now.pattern.empty() ? "Nothing yet" : tail(m.now.pattern, m.remote || !two_columns(v) ? 16 : 28), {18, Face::Semibold}, LOOK.text, HUG, HUG, {}, Role::Heading);
            if (m.now.held) tag(v, "held", "On request", LOOK.good);
            gap(v);
            if (const string& h = m.now.headset; !h.empty()) {
                // Where there is no room, only whether it shows the picture.
                const bool on = h.find("showing") != string::npos, off = h.find("stopped") != string::npos;
                v.text("headset", two_columns(v) && !m.remote ? tail(h, 40) : on ? "Headset on" : off ? "Headset stopped" : "Headset ready", {11.5f}, LOOK.faint);
            }
            const auto way = [&](const char* key, string_view label, float w, core::Screen to) { chip(v, key, label, label, w, s.screen == to, true, set({.kind = EK::Screen, .screen = to})); };
            way("full", "Full screen", 78, core::Screen::Full);
            way("window", "Window", 62, core::Screen::Window);
        }
        auto row = v.row("themes", {.h = fixed(30), .gap = 8, .align = Align::Center});
        std::vector<string> names = m.now.themes;
        for (string& n : names) n = theme_label(n);
        const string with = names.empty() ? "No theme" : join(names, " + ");
        v.text("words", tail(with, static_cast<size_t>((page_width(v) - (m.remote ? 158 : 0) - 190) / 7.4f)), {13}, LOOK.muted, FILL);
        if (m.now.loading) v.text("loading", "Loading", {11.5f}, LOOK.faint);
        button(v, "next", "Next theme", Tone::Plain, true, plain_act(Do::Next));
    }
    // The person at the player sees the screen itself.
    if (m.remote) screen_box(v, m);
}

// The slider stands where the input is heading, because that is what a hand on it sets; the pattern glides there.
void input_row(View& v, const Model& m, size_t i, float bar, size_t letters) {
    const core::Dial& at = m.now.inputs[i];
    const float* goal = find(m.show.inputs, at.name);
    const float x = std::clamp(goal ? *goal : at.start, at.low, std::max(at.low, at.high));
    const Range r{at.low, at.high, at.high > at.low ? (at.high - at.low) / 100 : 1};
    const string shown = plain(x) + (at.time ? "s" : ""), name = spoken_name(at.name);
    auto row = v.row(i, {.h = fixed(32), .gap = 10, .align = Align::Center});
    v.text("name", tail(name, letters), {13, Face::Medium}, LOOK.text, FILL);
    v.slider("slider", name, shown, x, r, bar, goal != nullptr, ui::BIG_THUMB, [raw = at.name](float to, bool done) { return set({.kind = EK::Input, .x = to, .name = raw}, done); });
    entry(v, m, "value", name + (at.time ? ", in seconds" : ", as a number"), {SK::Input, i}, shown, fixed(64));
}

struct Paints {
    const char* title;
    const string& hex;
};
std::array<Paints, 4> paints_of(const core::Show& s) { return {{{"Words", s.words.colour}, {"Shadow of the words", s.words.shadow}, {"Spiral, first colour", s.spiral.a}, {"Spiral, second colour", s.spiral.b}}}; }

Color swatch_colour(const string& hex) {
    const Rgba c = colour_of(hex).value_or(Rgba{});
    return lit(LOOK.card, ui::rgb(static_cast<std::uint32_t>(c.r) << 16 | static_cast<std::uint32_t>(c.g) << 8 | c.b), static_cast<float>(c.a) / 255);
}

// The colour that is open, under the swatches it was opened with.
void mixer(View& v, const Model& m, float bar) {
    const auto paint = *m.open_colour;
    const auto i = static_cast<size_t>(paint);
    const Paints p = paints_of(m.show)[i];
    const Rgba c = colour_of(p.hex).value_or(Rgba{});
    auto card = v.col("mixer", PANEL);
    {
        auto row = v.row("head", {.h = fixed(36), .gap = 10, .align = Align::Center});
        v.text("title", p.title, {13, Face::Semibold}, LOOK.text, FILL);
        entry(v, m, "hex", string(p.title) + ", as hex", {SK::Hex, i}, p.hex, fixed(100));
        link(v, "close", "Close", "Close the mixer", 50, {.what = Do::ShowColour, .n = i});
    }
    const auto channel = [&](const char* name, std::uint8_t Rgba::*part) {
        const float x = c.*part;
        knob(v, name, name, fixed_text(x / 2.55f, 0) + "%", x, {0, 255, 1}, bar, [=](float to, bool done) {
            Rgba all = c;
            all.*part = static_cast<std::uint8_t>(to);
            return set({.kind = EK::Colour, .paint = paint, .name = hex_of(all)}, done);
        });
    };
    const bool two = two_columns(v);
    auto both = v.either(two, "channels", {.gap = two ? 34.0f : 0.0f});
    {
        auto left = v.col("left");
        channel("Red", &Rgba::r);
        channel("Green", &Rgba::g);
    }
    auto right = v.col("right");
    channel("Blue", &Rgba::b);
    channel("Opacity", &Rgba::a);
}

// Words typed here are shown at once, in place of the themes' own, alone or together with those that are there already.
void say_now(View& v, const Model& m) {
    const Slot slot{SK::SayNow};
    const std::vector<string>& say = m.show.words.say;
    const bool some = m.slot == slot && !trim(m.typed).empty();
    {
        auto row = v.row("say", {.gap = 8, .align = Align::Center});
        entry(v, m, "text", "Say something now", slot, "", FILL, true);
        button(v, "go", "Say it", Tone::Strong, some, {.what = Do::Enter, .slot = slot});
        if (!say.empty()) button(v, "add", "Add to these", Tone::Plain, some, {.what = Do::Enter, .on = false, .slot = slot});
    }
    if (say.empty()) return;
    std::vector<Pill> all{{"Themes' words", "Back to the themes' words", false, set({.kind = EK::Say}), Role::Button}};
    for (size_t i = 0; i < say.size(); ++i) {
        std::vector<string> rest = say;
        rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
        all.push_back({tail(say[i], 40) + "  ×", "Stop saying " + say[i], false, set({.kind = EK::Say, .names = std::move(rest)}), Role::Button});
    }
    pills(v, "saying", "Saying", all);
}

void drones(View& v, const Model& m) {
    const string_view name = drone_name(m.show.sound.bed);
    std::vector<Pill> all;
    for (const core::Drone& d : core::DRONES) all.push_back({string(d.name), string(d.name), d.name == name, set({.kind = EK::Bed, .tones = core::tones_of(d)})});
    pills(v, "drones", "Drone", all);
}

// Patterns or themes to stay with, and the way back to all of them. In the order of the list, never by what plays: a button must not move
// under the hand.
void play_only(View& v, const Model& m, Group group) {
    constexpr size_t MOST = 14;
    const bool patterns = group == Group::Pattern;
    const std::vector<string>& found = patterns ? m.now.found_patterns : m.now.found_themes;
    const std::vector<string> only = onlys(m.show, group);
    std::vector<Pill> all{{"All", patterns ? "All patterns" : "All themes", only.empty(), only.empty() ? Act{} : set({.kind = EK::Alone, .group = group, .names = only})}};
    for (size_t i = 0; i < std::min(found.size(), MOST); ++i) {
        const string& name = found[i];
        const Row r = row_of(m.show, group, name);
        Edit edit{.kind = EK::Alone, .group = group, .name = r.only ? "" : name, .names = only};
        // Themes add up; one pattern takes the place of another.
        if (!patterns) edit = {.kind = r.only || r.on ? EK::RowOnly : EK::Alone, .group = group, .on = !r.only, .name = name};
        const string label = patterns ? name : theme_label(name);
        all.push_back({tail(label, 24), "Play only " + label, r.only, set(std::move(edit))});
    }
    if (found.size() > MOST) all.push_back({count(found.size() - MOST) + " more…", patterns ? "All patterns, on their page" : "All themes, on their page", false, {.what = Do::Go, .section = patterns ? Section::Patterns : Section::Themes}, Role::Button});
    pills(v, patterns ? "only-patterns" : "only-themes", patterns ? "Patterns" : "Themes", all);
}

void now_page(View& v, const Model& m) {
    const core::Show& s = m.show;
    const bool hidden = s.screen == core::Screen::Hidden, laid = s.screen == core::Screen::Overlay, two = two_columns(v);
    const float half = (two ? (page_width(v) - 10) / 2 : page_width(v)) - 24, bar = std::clamp(half * 0.44f, 120.0f, 460.0f);
    const auto columns = [&](Key key) { return v.either(two, key, {.gap = two ? 10.0f : 6.0f}); };
    refused(v, m);
    {
        auto controls = v.row("controls", {.gap = 8});
        tile(v, "pause", "Paused", "Space", "", s.paused, {.kind = EK::Paused, .on = !s.paused});
        tile(v, "mute", "Muted", "M", "", s.sound.mute, {.kind = EK::Mute, .on = !s.sound.mute});
        tile(v, "overlay", "Overlay", "O", "", laid, overlay_edit(m));
        tile(v, "hidden", "Hidden", "Esc", "Picture and sound", hidden, {.kind = hidden && !m.seen ? EK::AsSaved : EK::Screen, .screen = hidden ? m.seen.value_or(core::Screen::Full) : core::Screen::Hidden});
    }
    {
        auto levels = columns("levels");
        {
            auto card = v.col("drone", PANEL);
            knob(v, "loudness", "Drone", loudness_text(m), s.sound.bed_db, limits().loudness, bar, EK::BedDb);
        }
        if (laid) {
            auto card = v.col("overlay", PANEL);
            knob(v, "opacity", "Opacity", fixed_text(s.opacity * 100, s.opacity < 0.1f ? 1 : 0) + "%", s.opacity, limits().opacity, bar, EK::Opacity);
        } else if (two) {
            v.rect("no-overlay", FILL, fixed(1));
        }
    }
    playing(v, m);
    {
        auto dials = columns("dials");
        {
            auto card = v.col("inputs", PANEL);
            if (m.now.inputs.empty()) v.text("none", "This pattern has no inputs", {12.5f}, LOOK.faint, HUG, fixed(32), Pad::xy(0, 7));
            for (size_t i = 0; i < m.now.inputs.size(); ++i) input_row(v, m, i, bar, static_cast<size_t>((half - bar - 84) / 7.4f));
        }
        auto card = v.col("look", PANEL);
        knob(v, "fps", "Speed", count(s.fps), static_cast<float>(s.fps), limits().fps, bar, EK::Fps);
        knob(v, "zoom", "Zoom", fixed_text(s.zoom * 100, 0) + "%", s.zoom, limits().zoom, bar, EK::Zoom);
        {
            auto row = v.row("reverse", {.h = fixed(32), .align = Align::Center});
            v.text("name", "Reverse spiral", {13, Face::Medium}, LOOK.text, FILL);
            v.toggle("switch", "Reverse spiral", s.spiral.reverse, false, set({.kind = EK::Reverse, .on = !s.spiral.reverse}));
        }
        auto row = v.row("colours", {.h = fixed(32), .gap = 8, .align = Align::Center});
        v.text("name", "Colours", {13, Face::Medium}, LOOK.text, FILL);
        const auto paints = paints_of(s);
        for (size_t i = 0; i < paints.size(); ++i) {
            const bool open = m.open_colour == static_cast<Paint>(i);
            const Color c = swatch_colour(paints[i].hex);
            v.button({"swatch", i}, "", string(paints[i].title) + ", mix", {}, {}, {.w = fixed(26), .h = fixed(24), .style = {.bg = c, .hover = lit(c, {1, 1, 1, 1}, 0.15f), .border = open ? LOOK.accent : LOOK.faint, .border_w = open ? 2.0f : 1.0f, .radius = 6}},
                     Role::Button, open, {.what = Do::ShowColour, .n = i});
        }
    }
    if (m.open_colour) mixer(v, m, bar);
    say_now(v, m);
    drones(v, m);
    play_only(v, m, Group::Pattern);
    play_only(v, m, Group::Theme);
}

// --- The lists of patterns and themes ---

bool top(string_view name) { return name.empty() || name == "." || name == "/"; }
string theme_label(string_view name) { return top(name) ? "(top folder)" : string(name); }

// Percent of the pool, as text. `--` means nothing can be picked at all.
string share_text(std::optional<float> share) { return share ? fixed_text(*share, 1) + "%" : "--"; }

// The height of a row and of the line above it, and of a file's.
constexpr float ROW = 35, FILE_ROW = 27;

// One theme or pattern: on, name, weight, its share of the draw, only, details.
void list_row(View& v, const Model& m, Group group, const string& name, const Pool& pool, string_view tagged, bool open) {
    const Row r = row_of(m.show, group, name);
    // One that is broken and never played is not in the draw.
    const std::optional<float> share = group == Group::Pattern && !has(m.now.found_patterns, name) ? 0.0f : share_of(pool, r);
    const bool plays = share && *share > 0;
    // The width of the slider, and the letters left for the name beside it.
    const float w = v.width() - SIDE, bar = w < 640 ? 76.0f : w > 900 ? 200.0f : 140.0f;
    size_t room = static_cast<size_t>((w - (group == Group::Theme ? 408 : 330) + (w < 640 ? 62 : 0) - bar) / 7.6f);
    const string shown = theme_label(name);
    const auto edit = [&](EK kind, bool on) { return set({.kind = kind, .group = group, .on = on, .name = name}); };

    auto row = v.row("row", {.h = fixed(ROW - 1), .gap = 12, .align = Align::Center});
    v.toggle("on", shown, r.on, false, edit(EK::RowOn, !r.on));
    {
        auto words = v.row("name", {.gap = 8, .align = Align::Center, .clip = true});
        // The folder above it that it can take from too. In a narrow window that is only on its own page.
        const std::vector<string> above = group == Group::Theme && !open && w >= 640 ? ancestors(m, name) : std::vector<string>{};
        const string from = above.empty() ? "" : top(above[0]) ? "top folder" : above[0];
        const core::Theme* own = find(m.show.themes, name);
        const bool heir = own && own->inherit;
        if (!tagged.empty()) room -= std::min<size_t>(room, 9);
        if (!from.empty()) room -= std::min(room, std::min<size_t>(from.size(), 14) + 5);
        v.text("text", tail(shown, std::max<size_t>(room, 8)), {13.5f, Face::Medium}, plays ? LOOK.text : LOOK.muted);
        if (!from.empty()) {
            const Color bg = heir ? over(LOOK.card, LOOK.accent, 0.20f) : Color{};
            v.button("from", "+ " + tail(from, 14), shown + " also uses what " + from + " holds", {11, Face::Medium}, heir ? LOOK.accent : LOOK.faint,
                     {.w = HUG, .h = fixed(20), .pad = Pad::xy(6, 0), .style = {.bg = bg, .hover = over(LOOK.card, LOOK.text, 0.12f), .radius = 5}}, Role::Switch, heir, set({.kind = EK::Inherit, .on = !heir, .name = name}));
        }
        if (!tagged.empty()) tag(v, "tag", tagged, tagged == "Broken" ? LOOK.bad : LOOK.good);
    }
    const auto weight = static_cast<float>(r.weight);
    v.slider("weight", shown + ", how often", count(r.weight), weight, {0, weight > 20 ? 100.0f : 20.0f, 1}, bar, plays, ui::THUMB,
             [group, name](float x, bool done) { return set({.kind = EK::RowWeight, .group = group, .x = x, .name = name}, done); });
    // The slider says as much where there is little room.
    if (w >= 640) v.text("share", share_text(share), {12.5f, Face::Regular, Align::End}, plays ? LOOK.text : LOOK.faint, fixed(50));
    chip(v, "only", "Only", "Only " + shown, 42, r.only, true, edit(EK::RowOnly, !r.only));
    if (group == Group::Theme) {
        // The one that came last has nowhere to come from.
        const bool here = !m.now.themes.empty() && m.now.themes.back() == name;
        chip(v, "now", "Play now", "Play " + shown + " now", 66, false, !here, {.what = Do::Next, .text = name});
    }
    if (open) return;
    const Act opens{.what = Do::Open, .group = group, .text = name};
    if (group == Group::Pattern) link(v, "open", "Edit", "Edit " + shown, 46, opens);
    else if (m.away) link(v, "open", "More", "More about " + shown, 46, opens);
    else link(v, "open", "Files", "Files of " + shown, 46, opens);
}

// Leaves an open row for the list it came from.
void back(View& v, string_view label) {
    auto row = v.row("back");
    button(v, "button", "‹  " + string(label), Tone::Plain, true, plain_act(Do::Back));
}

// What brings in another theme, and how to have one now.
void theme_changes(View& v, const Model& m) {
    const core::Show& s = m.show;
    const string percent = fixed_text(s.theme_chance * 100, 0) + "%";
    const string about = s.theme_change == core::Turn::Time ? "After " + time_words(s.theme_seconds) + " of play." : s.theme_change == core::Turn::Chance ? "Each time a pattern starts again, with a chance of " + percent + "." : "Only when you ask for it.";
    auto card = v.col("changes", CARD);
    {
        auto row = setting(v, "how", "Themes change", m.now.loading ? about + " The next one is loading." : about);
        const auto way = [&](const char* key, string_view label, string_view spoken, core::Turn to) { chip(v, key, label, spoken, 74, s.theme_change == to, true, set({.kind = EK::ThemeChange, .turn = to})); };
        way("time", "By time", "Themes change by time", core::Turn::Time);
        way("chance", "By chance", "Themes change by chance", core::Turn::Chance);
        way("off", "Off", "Themes do not change", core::Turn::Off);
        button(v, "next", "Next theme", Tone::Plain, true, plain_act(Do::Next));
    }
    if (s.theme_change == core::Turn::Time) dial(v, "seconds", "Stays for", time_words(s.theme_seconds), s.theme_seconds, limits().seconds, EK::ThemeSeconds);
    if (s.theme_change == core::Turn::Chance) dial(v, "odds", "Chance", percent, s.theme_chance, limits().chance, EK::ThemeChance);
}

// The search field and the switches for everything it finds.
void tools(View& v, const Model& m, Group group, const std::vector<string>& found) {
    auto row = v.row("tools", {.gap = 8, .align = Align::Center});
    entry(v, m, "find", group == Group::Theme ? "Find a theme" : "Find a pattern", {SK::Find}, m.filter, fixed(240));
    gap(v);
    std::vector<string> names;
    for (const string& n : found)
        if (matches(n, m.filter)) names.push_back(n);
    const bool some = !names.empty();
    const string which = m.filter.empty() ? "all" : "these";
    Edit edit{.kind = EK::Rows, .group = group, .on = true, .names = std::move(names)};
    button(v, "all-on", "Turn " + which + " on", Tone::Plain, some, set(edit));
    edit.on = false;
    button(v, "all-off", "Turn " + which + " off", Tone::Plain, some, set(std::move(edit)));
}

// What both lists share: the rows that match.
void rows(View& v, const Model& m, Group group, const std::vector<string>& found) {
    const bool patterns = group == Group::Pattern;
    const Pool pool = pool_of(m.show, group, patterns ? m.now.found_patterns : found);
    if (pool.narrowed) {
        auto row = v.row("only", {.gap = 8, .align = Align::Center});
        if (pool.onlys == 0) banner(v, "words", LOOK.warn, "Only is set for something that is off or gone, so nothing here can play.");
        else banner(v, "words", LOOK.good, pool.onlys == 1 ? "Only one is playing." : "Only " + count(pool.onlys) + " are playing.");
        button(v, "clear", "Clear Only", Tone::Plain, true, set({.kind = EK::Alone, .group = group, .names = onlys(m.show, group)}));
    } else if (pool.total == 0 && !found.empty()) {
        banner(v, "nothing", LOOK.warn, "Nothing here can play. Turn one on, or give it more weight.");
    }
    std::vector<size_t> hits;
    for (size_t i = 0; i < found.size(); ++i)
        if (matches(found[i], m.filter)) hits.push_back(i);
    {
        auto card = v.col("list", {.pad = Pad::xy(14, 4), .style = {.bg = LOOK.card, .radius = 10}});
        v.rows("rows", hits.size(), ROW, [&](size_t i) {
            const string& name = found[hits[i]];
            string_view tagged = patterns ? (m.now.pattern == name ? "Playing" : "") : has(m.now.themes, name) ? "Playing" : "";
            if (patterns && note_about(m, name + ".pattern")) tagged = "Broken";
            v.rect("line", FILL, fixed(1), {.bg = i > 0 ? LOOK.line : Color{}});
            list_row(v, m, group, name, pool, tagged, false);
        });
        if (hits.empty()) {
            auto none = v.row("none", {.pad = Pad::xy(0, 8)});
            para(v, "words", !found.empty() ? "Nothing has that in its name." : patterns ? "No patterns yet." : "No themes yet. Every folder with pictures, clips or words in it becomes one.", 13, LOOK.muted);
        }
    }
}

void patterns_page(View& v, const Model& m) {
    {
        auto head = v.row("head", {.gap = 12, .align = Align::Center});
        heading(v, "Patterns", "Patterns take turns. A longer bar comes up more often; the percentage is its share of the draw.");
        button(v, "new", "New pattern", Tone::Plain, true, plain_act(Do::NewPattern));
    }
    refused(v, m);
    tools(v, m, Group::Pattern, m.now.found_patterns);
    rows(v, m, Group::Pattern, patterns_of(m));
}

void themes_page(View& v, const Model& m) {
    heading(v, "Themes", "Every folder of the show is a theme. With + it also uses what the folder above it holds.");
    refused(v, m);
    theme_changes(v, m);
    tools(v, m, Group::Theme, m.now.found_themes);
    rows(v, m, Group::Theme, m.now.found_themes);
}

// --- One theme ---

string_view media_word(show::Kind k) { return k == show::Kind::Picture ? "picture" : k == show::Kind::Clip ? "clip" : k == show::Kind::Font ? "font" : "words"; }

// Names in real libraries are hashes and dates, so each row shows its picture while the pointer rests on it.
void file_row(View& v, const Model& m, const File& f, const std::vector<string>& skip) {
    const string* by = skipped_by(skip, f.name);
    const bool shown = m.preview && m.preview->name == f.name, kind_out = by && wild(*by);
    auto row = v.row("row", {.h = fixed(FILE_ROW - 1), .gap = 8, .align = Align::Center, .pad = Pad::xy(4, 0), .style = {.bg = shown ? LOOK.raised : Color{}, .hover = LOOK.raised, .radius = 6}});
    v.peeks(f.name);
    std::vector<string> names;
    for (const string& x : skip)
        if (!by || !glob(x, f.name)) names.push_back(x);
    if (!by) names.push_back(f.name);
    chip(v, "use", by ? "Out" : "In", "Use " + f.name, 36, !by, !kind_out, set({.kind = EK::Skip, .name = m.theme, .names = std::move(names)}));
    v.text("name", tail(f.name, static_cast<size_t>((v.width() - SIDE - 215) / 7.2f)), {12.5f}, by ? LOOK.faint : LOOK.text, FILL);
    if (kind_out) v.text("by", "by " + *by, {12}, LOOK.faint);
    v.text("kind", media_word(f.kind), {12}, LOOK.faint);
}

// What the row under the pointer holds, over everything else. Clips move.
void preview_box(View& v, const Model& m) {
    if (!m.preview || m.section != Section::Themes || m.theme.empty() || !m.gone.empty()) return;
    const Preview& p = *m.preview;
    auto box = v.beside("preview", p.name, {.gap = 6, .align = Align::Center, .pad = Pad::xy(8, 8), .style = {.bg = LOOK.side, .border = LOOK.faint, .border_w = 1, .radius = 9}});
    const auto w = static_cast<float>(p.still.w), h = static_cast<float>(p.still.h);
    if (w > 0 && h > 0) {
        // It fits above or below its row whatever that is, and is never larger than it is.
        const float most = std::min((v.height() - 52) / 2 - 40, 300.0f), scale = std::min({300 / w, most / h, 1.0f});
        v.image("image", p.name, w * scale, h * scale, {p.rev, p.still.w, p.still.h, &p.still.rgba});
    } else if (!m.clip.empty() && p.note.empty()) {
        v.text("opening", "Opening…", {12}, LOOK.muted);
    }
    if (!p.note.empty()) v.text("note", p.note, {12}, LOOK.muted, fixed(240));
    if (!p.lines.empty()) v.text("lines", p.lines, {12.5f}, LOOK.muted, fixed(240));
}

void theme_page(View& v, const Model& m) {
    const string& name = m.theme;
    const std::vector<string>& skip = theme_skip(m);
    const core::Theme* t = find(m.show.themes, name);
    const bool inherit = t && t->inherit;
    back(v, "All themes");
    refused(v, m);
    {
        auto card = v.col("card", CARD);
        list_row(v, m, Group::Theme, name, pool_of(m.show, Group::Theme, m.now.found_themes), has(m.now.themes, name) ? "Playing" : "", true);
        {
            auto where = v.row("where", {.gap = 8, .align = Align::Center, .pad = Pad::xy(0, 6)});
            para(v, "folder", m.away ? "On " + m.joined + "." : "Folder: " + tail(folder_of(m.now.folder, name), 64), 12.5f, LOOK.muted);
            v.text("weight-label", "Weight", {12.5f}, LOOK.muted);
            entry(v, m, "weight", "Weight, 0 to 1000", {SK::Weight}, count(row_of(m.show, Group::Theme, name).weight), fixed(64));
        }
        if (!top(name)) {
            constexpr string_view TITLE = "Also use what its parent folder holds";
            hairline(v);
            auto row = setting(v, "inherit", TITLE, heritage(m, name));
            v.toggle("switch", TITLE, inherit, false, set({.kind = EK::Inherit, .on = !inherit, .name = name}));
        }
    }
    if (m.away) {
        para(v, "elsewhere", "Its files are on the other computer and are not listed here.", 12.5f, LOOK.muted);
        return;
    }
    const size_t all = m.files.size(), out = static_cast<size_t>(std::count_if(m.files.begin(), m.files.end(), [&](const File& f) { return skipped_by(skip, f.name) != nullptr; }));
    eyebrow(v, "files-title", all == 0 ? "No files of its own" : out > 0 ? count(all) + " files, " + count(out) + " left out" : count(all) + " files, all in use");
    if (!m.files_trouble.empty()) banner(v, "files-trouble", LOOK.bad, m.files_trouble);
    {
        const Slot slot{SK::Skip};
        auto row = v.row("skip", {.gap = 8, .align = Align::Center});
        entry(v, m, "entry", "Leave out a kind, such as *.gif", slot, "", fixed(240), true);
        button(v, "add", "Leave out", Tone::Plain, m.slot == slot && !trim(m.typed).empty(), {.what = Do::Enter, .slot = slot});
        for (size_t i = 0; i < skip.size(); ++i) {
            if (!wild(skip[i])) continue;
            std::vector<string> rest;
            std::copy_if(skip.begin(), skip.end(), std::back_inserter(rest), [&](const string& x) { return x != skip[i]; });
            button(v, {"wild", i}, skip[i] + "  ×", Tone::Plain, true, set({.kind = EK::Skip, .name = name, .names = std::move(rest)}));
        }
    }
    v.rows("files", all, FILE_ROW, [&](size_t i) { file_row(v, m, m.files[i], skip); });
}

// --- The pattern editor ---

void editor(View& v, const Model& m, const Draft& d) {
    const bool changed = d.dirty();
    {
        auto head = v.row("head", {.gap = 8, .align = Align::Center});
        button(v, "back", "‹  All patterns", Tone::Plain, true, plain_act(Do::Back));
        if (d.fresh) entry(v, m, "name", "Name of the new pattern", {SK::Name}, d.name, fixed(200));
        else v.text("title", tail(d.name, 28), {17, Face::Semibold}, LOOK.text, HUG, HUG, {}, Role::Heading);
        if (changed || d.fresh) tag(v, "state", "Not saved", LOOK.warn);
        gap(v);
        button(v, "try", d.trying ? "Stop trying it" : "Try it", Tone::Plain, d.readable, {.what = Do::Try, .on = !d.trying});
        if (!m.away) button(v, "save", "Save pattern", Tone::Strong, d.readable && (changed || d.fresh), plain_act(Do::SavePattern));
    }
    refused(v, m);
    leaving(v, d);
    if (!m.away && d.home != m.now.folder) banner(v, "home", LOOK.good, "This pattern belongs to " + tail(d.home, 60) + ", and is saved there.");
    if (!d.trouble.empty()) banner(v, "trouble", LOOK.bad, d.trouble);
    if (d.builtin && changed) banner(v, "builtin", LOOK.good, d.name + " came with trance. Saving puts your version in the show's folder, and it plays instead of the original. Delete the file to have the original back.");
    if (d.moved) banner(v, "moved", LOOK.warn, d.fresh || d.builtin ? "There is a file with this name already. Save again to replace it with yours." : "Something else changed this file since you opened it. Save again to replace it with yours.");
    const Fault fault = fault_shown(m, d);
    if (d.readable) v.sheet("sheet", "Text of " + (d.name.empty() ? "the new pattern" : d.name), d.sheet, static_cast<size_t>(fault.line), fault.text);
    const bool bad = !fault.text.empty();
    const string words = fault.line > 0 ? "Line " + count(static_cast<size_t>(fault.line)) + ": " + fault.text
                         : bad          ? fault.text
                         : d.trying     ? "Playing what you see. It follows as you type."
                         : m.away        ? "Try it plays the text as it is, there and now. It can only be saved on that computer."
                                        : "Try it plays the text as it is, without saving. Saving puts it in the show.";
    v.text("verdict", words, {12.5f}, bad ? LOOK.bad : d.trying ? LOOK.good : LOOK.faint, FILL, fixed(18), {}, Role::Live);
}

// --- Sound ---

void tone_row(View& v, const Model& m, size_t i) {
    const std::vector<core::Tone>& bed = m.show.sound.bed;
    const core::Tone& t = bed[i];
    const bool open = m.open_tone == i;
    {
        auto row = v.row("row", {.h = fixed(48), .gap = 12, .align = Align::Center});
        v.text("name", plain(t.hz) + " Hz", {13.5f, Face::Medium}, LOOK.text);
        const string ears = t.binaural > 0 ? plain(t.binaural) + " Hz between the ears" : "same in both ears";
        const string pulse = t.pulse > 0 ? "pulsing " + plain(t.pulse) + " times a second" : "steady";
        para(v, "sum", ears + ", " + pulse + ", " + plain(t.db) + " dB", 12.5f, LOOK.muted);
        link(v, "open", open ? "Close" : "Change", "Change tone " + count(i + 1), 60, {.what = Do::ShowTone, .n = i});
    }
    if (!open) return;
    auto pane = v.col("pane", {.pad = {0, 0, 0, 12}});
    const auto part = [&](const char* key, string_view label, const string& shown, float x, Part which, const Range& r) {
        dial(v, key, label, shown, x, r, [i, which](float to, bool done) { return Act{.what = Do::Bend, .on = done, .n = i, .pt = to, .part = which}; });
    };
    const auto hz = [](float x, const char* zero) { return x > 0 ? fixed_text(x, 2) + " Hz" : string(zero); };
    part("pitch", "Pitch", fixed_text(t.hz, 0) + " Hz", t.hz, Part::Pitch, limits().pitch);
    part("beat", "Ear difference", hz(t.binaural, "none"), t.binaural, Part::Ears, limits().ears);
    part("pulse", "Pulse", hz(t.pulse, "steady"), t.pulse, Part::Pulse, limits().pulse);
    part("level", "Level", fixed_text(t.db, 1) + " dB", t.db, Part::Level, limits().level);
    std::vector<core::Tone> rest = bed;
    rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
    button(v, "remove", "Remove this tone", Tone::Plain, true, set({.kind = EK::Bed, .tones = std::move(rest)}));
}

void sound_page(View& v, const Model& m) {
    const core::Sound& s = m.show.sound;
    heading(v, "Sound", "The drone is the only sound there is. It works on headphones and on speakers.");
    refused(v, m);
    {
        auto card = v.col("sound", CARD);
        {
            auto row = setting(v, "mute", "Mute", "");
            v.toggle("switch", "Mute", s.mute, false, set({.kind = EK::Mute, .on = !s.mute}));
        }
        dial(v, "loudness", "Drone", loudness_text(m), s.bed_db, limits().loudness, EK::BedDb);
    }
    drones(v, m);
    eyebrow(v, "tones-title", "Its tones");
    {
        auto card = v.col("link", CARD);
        dial(v, "amount", "Move together", s.link > 0 ? fixed_text(s.link * 100, 0) + "%" : "Off", s.link, limits().link, EK::Link);
        auto about = v.row("about", {.pad = {0, 0, 0, 8}});
        para(v, "words", "Moving the pitch, the ear difference or the pulse of a tone takes the other two along: at 100% by the same ratio.", 12, LOOK.muted);
    }
    {
        auto card = v.col("tones", CARD);
        if (s.bed.empty()) {
            auto none = v.row("none", {.pad = Pad::xy(0, 10)});
            para(v, "words", "None, so nothing is heard.", 13, LOOK.muted);
        }
        for (size_t i = 0; i < s.bed.size(); ++i) {
            if (i > 0) hairline(v, i);
            auto col = v.col(i);
            tone_row(v, m, i);
        }
    }
    auto add = v.row("add", {.gap = 12, .align = Align::Center});
    std::vector<core::Tone> more = s.bed;
    more.push_back(NEW_TONE);
    const bool room = s.bed.size() < core::MOST_TONES;
    button(v, "button", "Add a tone", Tone::Plain, room, set({.kind = EK::Bed, .tones = std::move(more)}));
    para(v, "about", room ? "The ear difference is heard as a beat on headphones; the pulse is heard on speakers too." : "A drone has at most " + count(core::MOST_TONES) + " tones.", 12, LOOK.muted);
}

// --- Show and remote control ---

void losing(View& v, const Model& m, string_view label) { question(v, "losing", losses(m), "keep", "Not now", Do::KeepAll, "lose", label, Do::Lose); }

void show_page(View& v, const Model& m) {
    // A player that is older does not say what the file is called.
    heading(v, "Show", "A show is a folder: pictures, clips, words and patterns. Settings go into " + (m.now.file.empty() ? "its settings file, usually show.json," : m.now.file) + " and only when you save.");
    refused(v, m);
    const std::vector<core::Note>& notes = m.now.notes;
    if (!notes.empty()) {
        eyebrow(v, "notes-title", notes.size() == 1 ? "1 problem" : count(notes.size()) + " problems");
        // All as high as the longest needs. A guess at the letters in a line that is never too large.
        const auto letters = static_cast<size_t>((page_width(v) - 24) / 6.7f);
        size_t lines = 1;
        for (const core::Note& n : notes) lines = std::max(lines, std::min<size_t>(note_line(n).size() / letters + 1, 6));
        auto card = v.col("notes", {.pad = Pad::xy(12, 6), .style = {.bg = over(LOOK.bg, LOOK.warn, 0.13f), .radius = 8}});
        const float h = static_cast<float>(lines) * 17 + 5;
        v.rows("rows", notes.size(), h, [&](size_t i) { v.text("text", note_line(notes[i]), {12.5f}, LOOK.warn, FILL, HUG, Pad::xy(0, 2), Role::Live); });
    }
    eyebrow(v, "folder-title", "Folder");
    if (m.away) {
        para(v, "there", m.now.folder + ", on " + m.joined + ". Another folder can only be opened on that computer.", 13, LOOK.muted);
    } else {
        const Slot slot{SK::Folder};
        auto card = v.col("folder", CARD);
        auto row = v.row("row", {.gap = 8, .align = Align::Center, .pad = Pad::xy(0, 10)});
        entry(v, m, "path", "Folder of the show", slot, m.now.folder, FILL, true);
        button(v, "go", "Switch to it", Tone::Plain, m.slot == slot && !trim(m.typed).empty() && m.typed != m.now.folder, {.what = Do::Enter, .slot = slot});
    }
    if (m.losing == Exit::Switch) losing(v, m, "Switch anyway");
    eyebrow(v, "keys-title", "Keys in these menus");
    {
        auto card = v.col("keys", CARD);
        const auto way = [&](size_t i, string_view name, string_view what) {
            auto row = v.row({"way", i}, {.gap = 16, .align = Align::Center, .pad = Pad::xy(0, 7)});
            v.text("name", name, {13, Face::Medium}, LOOK.text, fixed(104));
            para(v, "what", what, 12.5f, LOOK.muted);
        };
        way(0, "Space, M, O, N", "Pause, mute, overlay and next theme, unless you are typing. On a button, Space presses it.");
        way(1, "Ctrl+S", "Save the show, or the pattern while you are editing one.");
        way(2, "Ctrl+1 to " + count(sections(m)), "Open a page.");
        way(3, "Tab, arrows", "Move between controls, nudge a slider, or scroll. Page Up, Page Down, Home and End go further.");
        way(4, "Escape", m.remote ? "Leave what is open." : "Leave what is open, or close the menus. So does F2.");
    }
    if (m.away) return;
    // In place of the button, so that it is seen where the hand is.
    if (m.losing == Exit::Quit) {
        losing(v, m, "Quit anyway");
        return;
    }
    auto quit = v.row("quit", {.gap = 12, .align = Align::Center});
    button(v, "button", "Quit trance", Tone::Danger, true, plain_act(Do::QuitPlayer));
    para(v, "about", "Closing this window leaves it playing.", 12, LOOK.muted);
}

// Only inside the player: whether others may steer it.
void remote_page(View& v, const Model& m) {
    heading(v, "Remote control", "Someone on another computer can steer this show with tist.exe. It is off unless you turn it on, it belongs to this computer and not to a show, and no remote can change it.");
    refused(v, m);
    if (!m.sharing) {
        para(v, "wait", "One moment.", 13, LOOK.muted);
        return;
    }
    const Sharing& s = *m.sharing;
    const Rules& r = s.rules;
    const auto share = [&](auto change) {
        Act a{.what = Do::Share, .rules = r};
        change(a.rules);
        return a;
    };
    if (!s.trouble.empty()) banner(v, "trouble", LOOK.bad, s.trouble);
    {
        auto card = v.col("allow", CARD);
        {
            auto row = setting(v, "allow", "Allow remote control", !r.allow ? "Nothing listens on the network." : s.remotes == 0 ? "Waiting for a remote." : s.remotes == 1 ? "One remote is connected." : count(s.remotes) + " remotes are connected.");
            v.toggle("switch", "Allow remote control", r.allow, false, share([](Rules& to) { to.allow = !to.allow; }));
        }
        hairline(v);
        auto row = setting(v, "save", "Remotes may save", "Without this their changes last until trance ends or you undo them.");
        v.toggle("switch", "Remotes may save", r.save, false, share([](Rules& to) { to.save = !to.save; }));
    }
    if (!r.allow) return;
    eyebrow(v, "code-title", "Pairing code");
    {
        auto card = v.col("code", CARD);
        {
            auto row = v.row("row", {.gap = 8, .align = Align::Center, .pad = Pad::xy(0, 12)});
            v.text("code", r.code, {24, Face::Mono}, LOOK.text, FILL);
            button(v, "copy", "Copy", Tone::Plain, true, plain_act(Do::CopyCode));
            button(v, "new", "New code", Tone::Plain, true, share([](Rules& to) { to.code.clear(); }));
        }
        hairline(v);
        auto where = v.row("where", {.pad = Pad::xy(0, 10)});
        para(v, "words", s.addresses.empty() ? "This computer has no network address now." : "This computer is " + join(s.addresses, " or ") + ".", 13, LOOK.muted);
    }
    para(v, "about",
         "Whoever has the code can steer this show and see it, also while it is hidden here, but not open other folders, reach your files or quit. A new code disconnects every remote. Use it on a home network you trust: the encryption has "
         "not been checked by outside experts. Across the internet, use a VPN such as Tailscale or WireGuard.",
         12.5f, LOOK.muted);
}

// The range of one field of the show.
template <class T>
Range range_of(string_view name, float step) {
    Range out{.step = step};
    core::each_field(static_cast<const T*>(nullptr), [&](string_view field, auto, string_view, auto... range) {
        if constexpr (sizeof...(range) == 1) {
            if (field == name) ((out.lo = range.low, out.hi = range.high), ...);
        }
    });
    return out;
}

}  // namespace

const Limits& limits() {
    static const Limits all = [] {
        Limits l;
        l.fps = range_of<core::Show>("fps", 1);
        l.zoom = range_of<core::Show>("zoom", 0.01f);
        l.opacity = range_of<core::Show>("opacity", 1.0f / 255);
        l.opacity.square = true;
        l.seconds = range_of<core::Show>("theme_seconds", 1);
        l.seconds.log = true;
        l.chance = range_of<core::Show>("theme_chance", 0.01f);
        l.loudness = range_of<core::Sound>("bed_db", 0.5f);
        l.pitch = range_of<core::Tone>("hz", 1);
        l.pitch.log = true;
        l.ears = range_of<core::Tone>("binaural", 0.05f);
        l.pulse = range_of<core::Tone>("pulse", 0.05f);
        l.level = range_of<core::Tone>("db", 0.5f);
        l.link = range_of<core::Sound>("link", 0.05f);
        return l;
    }();
    return all;
}

// What a theme gets from above: its nearest ancestor that is a theme, and on up for as long as each of those inherits too.
std::vector<string> ancestors(const Model& m, string name) {
    std::vector<string> all;
    while (!top(name)) {
        do {
            const size_t cut = name.rfind('/');
            name = cut == string::npos || cut == 0 ? "/" : name.substr(0, cut);
        } while (name != "/" && !has(m.now.found_themes, name));
        if (!has(m.now.found_themes, name)) break;
        all.push_back(name);
        const core::Theme* t = find(m.show.themes, name);
        if (!t || !t->inherit) break;
    }
    return all;
}

// The nearest folder a theme takes from now, or nothing.
string heirloom(const Model& m, const string& name) {
    const core::Theme* t = find(m.show.themes, name);
    if (!t || !t->inherit) return {};
    const std::vector<string> from = ancestors(m, name);
    return from.empty() ? "" : theme_label(from[0]);
}

string heritage(const Model& m, const string& name) {
    std::vector<string> from = ancestors(m, name);
    if (from.empty()) return "No folder above it holds anything.";
    for (string& n : from) n = theme_label(n);
    return "From " + join(from, ", and from there ") + ". Each folder is drawn by its own weight, however many files it has.";
}

// What is wrong with the text on screen: what the player said when it was tried, or its note about the saved file.
Fault fault_shown(const Model& m, const Draft& d) {
    if (d.fault) return *d.fault;
    if (d.trying || d.dirty() || d.fresh) return {};
    const core::Note* n = note_about(m, d.name + ".pattern");
    return n ? Fault{n->line, n->text} : Fault{};
}

ui::Id page_id(const Model& m) { return ui::path(0, "root", "body", scroll_key(m)); }

static void page(const Model& m, View& v) {
    auto root = v.row("root", {.h = FILL, .style = {.bg = LOOK.bg}});
    sidebar(v, m);
    {
        auto body = v.col("body", {.h = FILL});
        unsaved(v, m);
        constexpr Pad PAD{28, 0, 28, 28};
        if (m.gone.empty() && !choosing(m) && m.section == Section::Patterns && m.draft) {
            // The editor scrolls itself, so it gets the height of the window instead of a page.
            auto col = v.col("editor", {.h = FILL, .gap = 12, .pad = PAD});
            editor(v, m, *m.draft);
        } else {
            auto page = v.scroll(scroll_key(m), {.h = FILL, .gap = m.section == Section::Now && m.gone.empty() && !choosing(m) ? 10.0f : 16.0f, .pad = PAD});
            if (choosing(m)) seats_page(v, m);
            else if (!m.gone.empty()) gone_page(v, m);
            else switch (m.section) {
                case Section::Now: now_page(v, m); break;
                case Section::Patterns: patterns_page(v, m); break;
                case Section::Themes: m.theme.empty() ? themes_page(v, m) : theme_page(v, m); break;
                case Section::Sound: sound_page(v, m); break;
                case Section::Show: show_page(v, m); break;
                case Section::Remote: remote_page(v, m); break;
            }
        }
    }
}

void draw(const Model& m, View& v) {
    page(m, v);
    preview_box(v, m);
    shortcuts(v, m);
}

}  // namespace menu
