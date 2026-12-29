// The pages. Every function here only reads the model; anything the person does leaves as an `Act`.
#include <Windows.h>

#include <algorithm>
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
constexpr const char* KEYS[SECTIONS] = {"now", "patterns", "themes", "look", "sound", "screen", "show", "remote"};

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
        heading(v, "Lost " + m.joined, "It is tried again every few seconds, and this page goes away by itself. What plays there goes on meanwhile.");
        {
            auto card = v.col("why", CARD);
            auto row = setting(v, "row", "What happened", m.gone);
        }
        auto other = v.row("other");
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
            para(v, "words", m.finding ? "Looking around…" : "No trance is running here. Start it, then look again. One on another computer shows up here only if it allows remote control and is on this network.", 13, LOOK.muted);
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
        auto again = v.row("again");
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

// A large live control: a name that stays the same, and a tick when it is so.
void tile(View& v, Key key, string_view label, string_view hint, bool on, Edit edit) {
    const Color bg = on ? over(LOOK.card, LOOK.accent, 0.22f) : LOOK.card;
    auto row = v.press(key, {.h = fixed(68), .gap = 10, .align = Align::Center, .pad = Pad::xy(14, 12), .style = {.bg = bg, .hover = over(bg, LOOK.text, 0.08f), .radius = 10}}, label, Role::Switch, on, set(std::move(edit)));
    {
        auto box = v.row("box", {.w = fixed(20), .h = fixed(20), .align = Align::Center, .center = true, .style = {.bg = on ? LOOK.accent : Color{}, .border = on ? LOOK.accent : LOOK.faint, .border_w = 1.5f, .radius = 5}});
        if (on) v.text("tick", "✓", {13, Face::Semibold}, LOOK.on_accent);
    }
    auto words = v.col("words", {.gap = 1});
    v.text("label", label, {15, Face::Semibold}, on ? LOOK.accent : LOOK.text);
    v.text("hint", hint, {12}, LOOK.faint);
}

string theme_label(string_view name);

// One of several names to press.
void pick(View& v, size_t i, string_view name, bool chosen, Edit edit) {
    const Color bg = chosen ? over(LOOK.card, LOOK.accent, 0.22f) : LOOK.card;
    const auto letters = static_cast<size_t>((v.width() - SIDE - 104) / 4 / 7.6f);
    v.button({"pick", i}, tail(name, letters), name, {12.5f, Face::Medium, Align::Center}, chosen ? LOOK.accent : LOOK.text,
             {.w = FILL, .h = fixed(42), .pad = Pad::xy(8, 11), .style = {.bg = bg, .hover = over(bg, LOOK.text, 0.08f), .radius = 8}}, Role::Choice, chosen, set(std::move(edit)));
}

// `n` buttons, four to a row, all of one width.
template <class F>
void picks(View& v, Key key, size_t n, F&& one) {
    auto col = v.col(key, {.gap = 8});
    for (size_t row = 0; row * 4 < n; ++row) {
        auto r = v.row(row, {.gap = 8});
        for (size_t i = row * 4; i < row * 4 + 4; ++i) {
            if (i < n) one(i);
            else v.rect({"none", i}, FILL, fixed(1));
        }
    }
}

void loudness(View& v, const Model& m, float thumb) {
    const float x = m.show.sound.bed_db;
    dial(v, "loudness", "Loudness of the drone", fixed_text(x, 1) + " dB", x, limits().loudness, [](float to, bool done) { return set({.kind = EK::BedDb, .x = to}, done); }, thumb);
}

// What is on the player's screen, a moment ago.
void screen_box(View& v, const Model& m) {
    constexpr float W = 240, H = 135;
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

// The slider stands where the input is heading, because that is what a hand on it sets; the pattern glides there.
void input_row(View& v, const Model& m, size_t i) {
    const core::Dial& at = m.now.inputs[i];
    const float* goal = find(m.show.inputs, at.name);
    const float x = std::clamp(goal ? *goal : at.start, at.low, std::max(at.low, at.high));
    const Range r{at.low, at.high, at.high > at.low ? (at.high - at.low) / 100 : 1};
    const string shown = plain(x) + (at.time ? "s" : "");
    auto row = v.row(i, {.gap = 14, .align = Align::Center, .pad = Pad::xy(0, 6)});
    v.text("name", tail(at.name, 34), {14, Face::Medium}, LOOK.text, FILL);
    v.slider("slider", at.name, shown, x, r, dial_width(v), goal != nullptr, ui::BIG_THUMB, [name = at.name](float to, bool done) { return set({.kind = EK::Input, .x = to, .name = name}, done); });
    entry(v, m, "value", at.name + (at.time ? ", in seconds" : ", as a number"), {SK::Input, i}, shown, fixed(84));
}

// Words typed here are shown at once, in place of the themes' own.
void say_now(View& v, const Model& m) {
    const Slot slot{SK::SayNow};
    auto card = v.col("say", CARD);
    {
        auto row = v.row("row", {.gap = 8, .align = Align::Center, .pad = Pad::xy(0, 7)});
        entry(v, m, "text", "Say something now", slot, "", FILL, true);
        button(v, "go", "Say it", Tone::Strong, m.slot == slot && !trim(m.typed).empty(), {.what = Do::Enter, .slot = slot});
    }
    if (m.show.words.say.empty()) return;
    auto row = v.row("saying", {.gap = 8, .align = Align::Center, .pad = {0, 0, 0, 7}});
    para(v, "words", "Only saying: " + tail(join(m.show.words.say, ", "), 60), 12.5f, LOOK.good);
    button(v, "stop", "Back to the themes' words", Tone::Plain, true, set({.kind = EK::Say}));
}

// The title of a row of picks, and the way back from one.
void pick_title(View& v, Key key, string_view title, string_view release, Group group, const std::vector<string>& were) {
    auto row = v.row(key, {.h = fixed(30), .gap = 8, .align = Align::Center});
    eyebrow(v, "pick", title);
    gap(v);
    if (!were.empty()) button(v, "release", release, Tone::Plain, true, set({.kind = EK::Alone, .group = group, .names = were}));
}

void now_page(View& v, const Model& m) {
    const core::Show& s = m.show;
    const bool hidden = s.screen == core::Screen::Hidden, laid = s.screen == core::Screen::Overlay;
    refused(v, m);
    {
        auto top = v.row("top", {.gap = 20, .align = Align::Center});
        {
            auto playing = v.col("playing", {.gap = 4});
            eyebrow(v, "eyebrow", hidden ? "Hidden: nothing is seen or heard" : s.paused ? "Paused" : m.now.held ? "Playing what was asked for" : "Now playing");
            v.text("pattern", m.now.pattern.empty() ? "Nothing yet" : tail(m.now.pattern, m.remote ? 20 : 32), {34, Face::Semibold}, LOOK.text, FILL, HUG, {}, Role::Heading);
            {
                auto themes = v.row("themes", {.gap = 12, .align = Align::Center});
                const string with = m.now.themes.empty() ? "No theme is showing" : "With " + join(m.now.themes, " and ");
                para(v, "words", m.now.loading ? with + ". The next theme is loading." : with, 13, LOOK.muted);
                button(v, "next", "Next theme", Tone::Plain, true, plain_act(Do::Next));
            }
            if (!m.now.headset.empty()) para(v, "headset", m.now.headset, 13, LOOK.muted);
        }
        // The person at the player sees the screen itself.
        if (m.remote) screen_box(v, m);
    }
    {
        auto controls = v.row("controls", {.gap = 10});
        tile(v, "pause", "Paused", "Space", s.paused, {.kind = EK::Paused, .on = !s.paused});
        tile(v, "mute", "Muted", "M", s.sound.mute, {.kind = EK::Mute, .on = !s.sound.mute});
        tile(v, "overlay", "Overlay", "O", laid, overlay_edit(m));
        tile(v, "hidden", "Hidden", "Esc", hidden, {.kind = hidden && !m.seen ? EK::AsSaved : EK::Screen, .screen = hidden ? m.seen.value_or(core::Screen::Full) : core::Screen::Hidden});
    }
    {
        auto card = v.col("inputs", CARD);
        for (size_t i = 0; i < m.now.inputs.size(); ++i) input_row(v, m, i);
        if (!m.now.inputs.empty()) hairline(v);
        loudness(v, m, ui::BIG_THUMB);
    }
    say_now(v, m);

    const std::vector<string> alone = onlys(s, Group::Pattern), some = onlys(s, Group::Theme);
    pick_title(v, "pick-title", "Play only", "Back to shuffle", Group::Pattern, alone);
    const std::vector<string>&all = m.now.found_patterns, &themes = m.now.found_themes;
    const size_t shown = std::min<size_t>(all.size(), 12), first = std::min<size_t>(themes.size(), 12);
    if (shown == 0) para(v, "none", "No patterns were found.", 13, LOOK.muted);
    picks(v, "picks", shown, [&](size_t i) { pick(v, i, all[i], m.now.pattern == all[i], {.kind = EK::Alone, .group = Group::Pattern, .name = all[i], .names = alone}); });
    if (all.size() > shown) para(v, "more", "The other " + count(all.size() - shown) + " are on the Patterns page.", 12, LOOK.faint);
    pick_title(v, "themes-title", "Only these themes", "All of them again", Group::Theme, some);
    if (first == 0) para(v, "no-themes", "No themes were found.", 13, LOOK.muted);
    // In the order of the list, never by what plays: a button must not move under the hand.
    picks(v, "theme-picks", first, [&](size_t i) {
        const Row r = row_of(s, Group::Theme, themes[i]);
        pick(v, i, theme_label(themes[i]), r.only, {.kind = r.only || r.on ? EK::RowOnly : EK::Alone, .group = Group::Theme, .on = !r.only, .name = themes[i]});
    });
    if (themes.size() > first) para(v, "more-themes", "The other " + count(themes.size() - first) + " are on the Themes page.", 12, LOOK.faint);
}

// --- The lists of patterns and themes ---

bool top(string_view name) { return name.empty() || name == "." || name == "/"; }
string theme_label(string_view name) { return top(name) ? "(top folder)" : string(name); }

// Percent of the pool, as text. `--` means nothing can be picked at all.
string share_text(std::optional<float> share) { return share ? fixed_text(*share, 1) + "%" : "--"; }

// One theme or pattern: on, name, weight, its share of the draw, only, details.
void list_row(View& v, const Model& m, Group group, const string& name, const Pool& pool, string_view tagged, bool open) {
    const Row r = row_of(m.show, group, name);
    // One that is broken and never played is not in the draw.
    const std::optional<float> share = group == Group::Pattern && !has(m.now.found_patterns, name) ? 0.0f : share_of(pool, r);
    const bool plays = share && *share > 0;
    // The width of the slider, and the letters left for the name beside it.
    const float w = v.width() - SIDE, bar = w < 640 ? 100.0f : w > 900 ? 200.0f : 140.0f;
    size_t room = static_cast<size_t>((w - 330 - bar) / 7.6f);
    const string shown = theme_label(name);
    const auto edit = [&](EK kind, bool on) { return set({.kind = kind, .group = group, .on = on, .name = name}); };

    auto row = v.row("row", {.h = fixed(44), .gap = 12, .align = Align::Center});
    v.toggle("on", shown, r.on, false, edit(EK::RowOn, !r.on));
    {
        auto words = v.row("name", {.gap = 8, .align = Align::Center, .clip = true});
        const string from = group == Group::Theme && !open ? heirloom(m, name) : "";
        if (!tagged.empty()) room -= std::min<size_t>(room, 6);
        if (!from.empty()) room -= std::min(room, std::min<size_t>(from.size(), 12) + 3);
        v.text("text", tail(shown, std::max<size_t>(room, 8)), {13.5f, Face::Medium}, plays ? LOOK.text : LOOK.muted);
        if (!from.empty()) v.text("from", "+ " + tail(from, 12), {12}, LOOK.faint);
        if (!tagged.empty()) tag(v, "tag", tagged, tagged == "Broken" ? LOOK.bad : LOOK.good);
    }
    const auto weight = static_cast<float>(r.weight);
    v.slider("weight", shown + ", how often", count(r.weight), weight, {0, weight > 20 ? 100.0f : 20.0f, 1}, bar, plays, ui::THUMB,
             [group, name](float x, bool done) { return set({.kind = EK::RowWeight, .group = group, .x = x, .name = name}, done); });
    v.text("share", share_text(share), {12.5f, Face::Regular, Align::End}, plays ? LOOK.text : LOOK.faint, fixed(50));
    chip(v, "only", "Only", "Only " + shown, 42, r.only, true, edit(EK::RowOnly, !r.only));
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

void pager(View& v, size_t page, size_t all, Do turn) {
    const size_t pages = (all + PAGE - 1) / PAGE;
    if (pages < 2) return;
    auto row = v.row("pager", {.gap = 8, .align = Align::Center, .pad = Pad::xy(0, 6)});
    button(v, "prev", "Previous", Tone::Plain, page > 0, {.what = turn, .n = page > 0 ? page - 1 : 0});
    v.text("where", "Page " + count(page + 1) + " of " + count(pages), {12.5f}, LOOK.muted);
    button(v, "next", "Next", Tone::Plain, page + 1 < pages, {.what = turn, .n = page + 1});
}

// What both lists share: the rows that match, a page at a time.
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
    size_t hits = 0;
    const size_t first = m.page * PAGE;
    {
        auto card = v.col("list", CARD);
        for (size_t i = 0; i < found.size(); ++i) {
            const string& name = found[i];
            if (!matches(name, m.filter)) continue;
            if (hits >= first && hits < first + PAGE) {
                auto col = v.col(i);
                if (hits > first) hairline(v);
                string_view tagged = patterns ? (m.now.pattern == name ? "Playing" : "") : has(m.now.themes, name) ? "Playing" : "";
                if (patterns && note_about(m, name + ".pattern")) tagged = "Broken";
                list_row(v, m, group, name, pool, tagged, false);
            }
            ++hits;
        }
        if (hits == 0) {
            auto none = v.row("none", {.pad = Pad::xy(0, 8)});
            para(v, "words", !found.empty() ? "Nothing has that in its name." : patterns ? "No patterns yet." : "No themes yet. Every folder with pictures, clips or words in it becomes one.", 13, LOOK.muted);
        }
    }
    pager(v, m.page, hits, Do::Turn);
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
    heading(v, "Themes", "Every folder of the show is a theme. New folders and files join by themselves.");
    refused(v, m);
    theme_changes(v, m);
    tools(v, m, Group::Theme, m.now.found_themes);
    rows(v, m, Group::Theme, m.now.found_themes);
}

// --- One theme ---

string_view media_word(show::Kind k) { return k == show::Kind::Picture ? "picture" : k == show::Kind::Clip ? "clip" : k == show::Kind::Font ? "font" : "words"; }

// Names in real libraries are hashes and dates, so each row can show its picture.
void file_row(View& v, const Model& m, size_t n, const File& f, const std::vector<string>& skip) {
    const string* by = skipped_by(skip, f.name);
    const bool shown = m.preview && m.preview->name == f.name, kind_out = by && wild(*by);
    auto row = v.row(n, {.h = fixed(28), .gap = 8, .align = Align::Center, .pad = Pad::xy(4, 0), .style = {.bg = shown ? LOOK.raised : Color{}, .hover = LOOK.raised, .radius = 6}});
    std::vector<string> names;
    for (const string& x : skip)
        if (!by || !glob(x, f.name)) names.push_back(x);
    if (!by) names.push_back(f.name);
    chip(v, "use", by ? "Out" : "In", "Use " + f.name, 36, !by, !kind_out, set({.kind = EK::Skip, .name = m.theme, .names = std::move(names)}));
    v.text("name", tail(f.name, static_cast<size_t>((v.width() - SIDE - 270) / 7.2f)), {12.5f}, by ? LOOK.faint : LOOK.text, FILL);
    if (kind_out) v.text("by", "by " + *by, {12}, LOOK.faint);
    v.text("kind", media_word(f.kind), {12}, LOOK.faint);
    link(v, "look", "Look", "Look at " + f.name, 46, {.what = Do::Peek, .text = f.name});
}

void preview_box(View& v, const Model& m) {
    if (!m.preview) return;
    const Preview& p = *m.preview;
    auto row = v.row("preview", {.gap = 14, .align = Align::Center, .pad = Pad::xy(12, 12), .style = {.bg = LOOK.side, .radius = 8}});
    const auto w = static_cast<float>(p.still.w), h = static_cast<float>(p.still.h);
    if (w > 0 && h > 0) {
        // Fit the longer edge and never enlarge.
        const float scale = std::min(240 / std::max(w, h), 1.0f);
        v.image("image", p.name, w * scale, h * scale, {p.rev, p.still.w, p.still.h, &p.still.rgba});
    }
    auto words = v.col("words", {.gap = 4});
    para(v, "name", tail(p.name, 60), 12.5f, LOOK.text);
    if (!p.note.empty()) para(v, "note", p.note, 12, LOOK.muted);
    if (!p.lines.empty()) para(v, "lines", p.lines, 12.5f, LOOK.muted);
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
    preview_box(v, m);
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
    {
        auto files = v.col("files", {.gap = 1});
        for (size_t n = m.files_page * PAGE; n < std::min(all, (m.files_page + 1) * PAGE); ++n) file_row(v, m, n, m.files[n], skip);
    }
    pager(v, m.files_page, all, Do::TurnFiles);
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

// --- Look ---

void colour_row(View& v, size_t i, const Model& m, string_view title, const string& hex) {
    const Rgba c = colour_of(hex).value_or(Rgba{});
    const auto paint = static_cast<Paint>(i);
    const bool open = m.open_colour == paint;
    {
        auto row = v.row({"colour", i}, {.h = fixed(48), .gap = 12, .align = Align::Center});
        const Color solid = ui::rgb(static_cast<std::uint32_t>(c.r) << 16 | static_cast<std::uint32_t>(c.g) << 8 | c.b);
        v.rect("swatch", fixed(28), fixed(28), {.bg = lit(LOOK.card, solid, static_cast<float>(c.a) / 255), .border = LOOK.faint, .border_w = 1, .radius = 6});
        v.text("title", title, {13.5f, Face::Medium}, LOOK.text, FILL);
        entry(v, m, "hex", string(title) + ", as hex", {SK::Hex, i}, hex, fixed(110));
        link(v, "open", open ? "Close" : "Mix", "Mix " + string(title), 54, {.what = Do::ShowColour, .n = i});
    }
    if (!open) return;
    auto mix = v.col({"mix", i}, {.pad = {40, 0, 0, 10}});
    const auto channel = [&](const char* name, std::uint8_t Rgba::*part) {
        const float x = c.*part;
        dial(v, name, name, fixed_text(x / 2.55f, 0) + "%", x, {0, 255, 1}, [=](float to, bool done) {
            Rgba all = c;
            all.*part = static_cast<std::uint8_t>(to);
            return set({.kind = EK::Colour, .paint = paint, .name = hex_of(all)}, done);
        });
    };
    channel("Red", &Rgba::r);
    channel("Green", &Rgba::g);
    channel("Blue", &Rgba::b);
    channel("Opacity", &Rgba::a);
}

void look_page(View& v, const Model& m) {
    const core::Show& s = m.show;
    heading(v, "Look", "");
    refused(v, m);
    {
        auto card = v.col("motion", CARD);
        dial(v, "fps", "Speed", count(s.fps) + " steps/s", static_cast<float>(s.fps), limits().fps, EK::Fps);
        dial(v, "zoom", "Zoom", fixed_text(s.zoom * 100, 0) + "%", s.zoom, limits().zoom, EK::Zoom);
        hairline(v);
        constexpr string_view TITLE = "Turn the spiral the other way";
        auto row = setting(v, "reverse", TITLE, "");
        v.toggle("switch", TITLE, s.spiral.reverse, false, set({.kind = EK::Reverse, .on = !s.spiral.reverse}));
    }
    eyebrow(v, "colours-title", "Colours");
    {
        auto card = v.col("colours", CARD);
        colour_row(v, 0, m, "Words", s.words.colour);
        hairline(v, 1);
        colour_row(v, 1, m, "Shadow of the words", s.words.shadow);
        hairline(v, 2);
        colour_row(v, 2, m, "Spiral, first colour", s.spiral.a);
        hairline(v, 3);
        colour_row(v, 3, m, "Spiral, second colour", s.spiral.b);
    }
    eyebrow(v, "say-title", "Words of your own");
    const std::vector<string>& say = s.words.say;
    const Slot slot{SK::Say};
    auto card = v.col("say", CARD);
    {
        auto about = v.row("about", {.pad = {0, 8, 0, 4}});
        para(v, "words", say.empty() ? "The themes' own words are used. Add a line to show only lines from here." : "Only these are shown, instead of the themes' own words.", 12.5f, LOOK.muted);
    }
    for (size_t i = 0; i < say.size(); ++i) {
        auto line = v.row({"line-of", i}, {.h = fixed(34), .gap = 8, .align = Align::Center});
        v.text("text", tail(say[i], 70), {13}, LOOK.text, FILL);
        std::vector<string> rest = say;
        rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
        link(v, "remove", "Remove", "Remove " + say[i], 60, set({.kind = EK::Say, .names = std::move(rest)}));
    }
    auto add = v.row("add", {.gap = 8, .align = Align::Center, .pad = Pad::xy(0, 8)});
    entry(v, m, "text", "Add a line", slot, "", FILL, true);
    button(v, "go", "Add", Tone::Plain, m.slot == slot && !trim(m.typed).empty(), {.what = Do::Enter, .slot = slot});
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
    const auto part = [&](const char* key, string_view label, const string& shown, float core::Tone::*field, const Range& r) {
        dial(v, key, label, shown, t.*field, r, [&m, i, field](float x, bool done) {
            Edit e{.kind = EK::Bed, .tones = m.show.sound.bed};
            if (i < e.tones.size()) e.tones[i].*field = x;
            return set(std::move(e), done);
        });
    };
    const auto hz = [](float x, const char* zero) { return x > 0 ? fixed_text(x, 2) + " Hz" : string(zero); };
    part("pitch", "Pitch", fixed_text(t.hz, 0) + " Hz", &core::Tone::hz, limits().pitch);
    part("beat", "Ear difference", hz(t.binaural, "none"), &core::Tone::binaural, limits().ears);
    part("pulse", "Pulse", hz(t.pulse, "steady"), &core::Tone::pulse, limits().pulse);
    part("level", "Level", fixed_text(t.db, 1) + " dB", &core::Tone::db, limits().level);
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
        loudness(v, m, ui::THUMB);
    }
    const string_view name = drone_name(s.bed);
    eyebrow(v, "drone-title", "The drone: " + string(name));
    picks(v, "drones", core::DRONES.size(), [&](size_t i) { pick(v, i, core::DRONES[i].name, core::DRONES[i].name == name, {.kind = EK::Bed, .tones = core::tones_of(core::DRONES[i])}); });
    eyebrow(v, "tones-title", "Its tones");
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

// --- Screen, show and remote control ---

void screen_page(View& v, const Model& m) {
    const core::Show& s = m.show;
    heading(v, "Screen", "");
    refused(v, m);
    {
        struct Way {
            core::Screen to;
            const char *title, *about;
        };
        static constexpr Way WAYS[] = {{core::Screen::Full, "Full screen", "Covers the display."},
                                       {core::Screen::Window, "Window", "An ordinary window that can be moved and resized."},
                                       {core::Screen::Overlay, "Overlay", "Lies over the desktop. Clicks pass straight through to whatever is underneath."},
                                       {core::Screen::Hidden, "Hidden", "Nothing is seen or heard until it is shown again."}};
        auto card = v.col("where", CARD);
        for (const Way& way : WAYS) {
            if (&way != WAYS) hairline(v, static_cast<size_t>(way.to));
            auto row = setting(v, way.title, way.title, way.about);
            v.toggle("switch", way.title, s.screen == way.to, true, set({.kind = EK::Screen, .screen = way.to}));
        }
        hairline(v, 9);
        dial(v, "opacity", "How solid the overlay is", fixed_text(s.opacity * 100, s.opacity < 0.1f ? 1 : 0) + "%", s.opacity, limits().opacity, EK::Opacity);
    }
    if (!m.now.headset.empty()) para(v, "headset", m.now.headset, 13, LOOK.muted);
    if (!m.remote) para(v, "stay", "These menus are a window of their own, so they stay usable whatever is chosen here.", 12.5f, LOOK.muted);
}

void losing(View& v, const Model& m, string_view label) { question(v, "losing", losses(m), "keep", "Not now", Do::KeepAll, "lose", label, Do::Lose); }

void show_page(View& v, const Model& m) {
    // A player that is older does not say what the file is called.
    heading(v, "Show", "A show is a folder: pictures, clips, words and patterns. Settings go into " + (m.now.file.empty() ? "its settings file, usually show.json," : m.now.file) + " and only when you save.");
    refused(v, m);
    const std::vector<core::Note>& notes = m.now.notes;
    if (!notes.empty()) {
        eyebrow(v, "notes-title", notes.size() == 1 ? "1 problem" : count(notes.size()) + " problems");
        auto col = v.col("notes", {.gap = 6});
        for (size_t i = 0; i < std::min<size_t>(notes.size(), 20); ++i) banner(v, {"note", i}, LOOK.warn, note_line(notes[i]));
        if (notes.size() > 20) para(v, "rest", "and " + count(notes.size() - 20) + " more", 12, LOOK.faint);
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
        way(3, "Tab, arrows", "Move between controls, nudge a slider, or scroll. Page Up and Page Down go further.");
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

void draw(const Model& m, View& v) {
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
            auto page = v.scroll(scroll_key(m), {.h = FILL, .gap = 16, .pad = PAD});
            if (choosing(m)) seats_page(v, m);
            else if (!m.gone.empty()) gone_page(v, m);
            else switch (m.section) {
                case Section::Now: now_page(v, m); break;
                case Section::Patterns: patterns_page(v, m); break;
                case Section::Themes: m.theme.empty() ? themes_page(v, m) : theme_page(v, m); break;
                case Section::Look: look_page(v, m); break;
                case Section::Sound: sound_page(v, m); break;
                case Section::Screen: screen_page(v, m); break;
                case Section::Show: show_page(v, m); break;
                case Section::Remote: remote_page(v, m); break;
            }
        }
    }
    shortcuts(v, m);
}

}  // namespace menu
