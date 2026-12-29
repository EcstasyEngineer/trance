#include "menu/model.h"

#include <algorithm>
#include <cmath>

#include "lang/lang.h"

namespace menu {

using Do = Act::Do;
using std::string;
using std::string_view;

const string_view STARTER = R"(pattern mine for 20s {
  input depth 0..0.9 = 0.3          # a control: how close pictures come

  every 1s {
    image zoom 0 -> depth
    word every 2nd show 0..0.5      # on every second picture, for half of it
  }
  spiral speed 1.5
}
)";

string_view title_of(Section s) {
    static constexpr string_view TITLES[SECTIONS] = {"Now playing", "Patterns", "Themes", "Sound", "Show", "Remote control"};
    return TITLES[static_cast<size_t>(s)];
}

std::optional<Fault> fault_in(string_view source) {
    lang::Error why;
    if (lang::read(source, why)) return {};
    return Fault{why.line, why.message};
}

namespace {

void note_screen(Model& m) {
    if (m.show.screen == core::Screen::Hidden) return;
    m.seen = m.show.screen;
    if (m.show.screen != core::Screen::Overlay) m.solid = m.show.screen;
}

void push(Model& m, Ask::Kind kind, string text = {}, string code = {}) { m.asks.push_back({.kind = kind, .text = std::move(text), .code = std::move(code)}); }

void set(Model& m, Edit edit, bool done) {
    m.dragging = !done;
    apply(m.show, edit);
    note_screen(m);
    // If the file itself says hidden, the next press asks for something that can be seen.
    if (edit.kind == Edit::Kind::AsSaved) m.seen = core::Screen::Full;
    if (!m.asks.empty() && m.asks.back().kind == Ask::Kind::Change && same_place(m.asks.back().edit, edit)) m.asks.back().edit = std::move(edit);
    else m.asks.push_back({.kind = Ask::Kind::Change, .edit = std::move(edit)});
}

void stop_typing(Model& m) {
    m.slot = {};
    m.typed.clear();
}

void bend(Model& m, size_t i, Part part, float x, bool done) {
    const core::Sound& s = m.show.sound;
    if (i >= s.bed.size()) return;
    // The player says it back with fewer digits.
    const auto near_to = [](const core::Tone& a, const core::Tone& b) {
        return std::abs(a.hz - b.hz) < 0.01f && std::abs(a.binaural - b.binaural) < 0.001f && std::abs(a.pulse - b.pulse) < 0.001f && a.db == b.db;
    };
    if (!m.bend || m.bend->tone != i || m.bend->part != part || m.bend->link != s.link || !near_to(m.bend->to, s.bed[i])) m.bend = Model::Bend{i, part, s.link, s.bed[i], {}};
    m.bend->to = bent(m.bend->from, part, x, s.link);
    Edit e{.kind = Edit::Kind::Bed, .tones = s.bed};
    e.tones[i] = m.bend->to;
    set(m, std::move(e), done);
}

void close_theme(Model& m) {
    m.theme.clear();
    m.files.clear();
    m.files_trouble.clear();
    m.preview.reset();
    m.clip.clear();
}

void lose(Model& m) {
    const Exit exit = std::exchange(m.losing, Exit::None);
    if (exit == Exit::Quit) push(m, Ask::Kind::Quit);
    if (exit == Exit::Switch) {
        stop_typing(m);
        push(m, Ask::Kind::Folder, std::move(m.losing_to));
    }
}

// Asks before `exit` if it would lose anything.
void may_lose(Model& m, Exit exit, string to = {}) {
    m.losing = exit;
    m.losing_to = std::move(to);
    if (losses(m).empty()) lose(m);
}

// Closes the editor, or if it holds unsaved text, asks what to do with it before `exit`. Answers whether it closed.
bool close_draft(Model& m, bool sure, Exit exit) {
    if (!m.draft) return true;
    if (!sure && m.draft->dirty()) {
        m.draft->leaving = exit;
        return false;
    }
    if (m.draft->trying) push(m, Ask::Kind::Play);
    m.draft.reset();
    return true;
}

void go(Model& m, Section to) {
    if (to == m.section) return;
    // An open pattern stays open, so its unsaved text is still there on the way back.
    if (m.section == Section::Themes) close_theme(m);
    stop_typing(m);
    // A question left behind is asked again when it matters.
    if (m.draft) m.draft->leaving = Exit::None;
    m.losing = Exit::None;
    m.section = to;
    m.open_colour.reset();
    m.open_tone.reset();
    m.bend.reset();
    m.ask_reset = false;
    m.filter.clear();
}

void typed(Model& m, Slot slot, const string& text) {
    using K = Slot::Kind;
    switch (slot.kind) {
        case K::Hex:
            if (colour_of(text)) {
                const string_view t = trim(text);
                set(m, {.kind = Edit::Kind::Colour, .paint = static_cast<Paint>(slot.at), .name = (t.starts_with('#') ? "" : "#") + string(t)}, true);
            }
            break;
        case K::Weight:
            if (const auto weight = parse_weight(text); weight && !m.theme.empty()) set(m, {.kind = Edit::Kind::RowWeight, .group = Group::Theme, .x = static_cast<float>(*weight), .name = m.theme}, true);
            break;
        case K::Input:
            if (slot.at < m.now.inputs.size()) {
                const core::Dial& at = m.now.inputs[slot.at];
                string_view t = trim(text);
                // `0.5s` as `0.5`.
                if (at.time && t.ends_with('s')) t.remove_suffix(1);
                if (const auto x = parse_number(t)) set(m, {.kind = Edit::Kind::Input, .x = std::clamp(*x, at.low, std::max(at.low, at.high)), .name = at.name}, true);
            }
            break;
        case K::Find:
            m.filter = text;
            return;
        case K::Name:
            if (m.draft) {
                m.draft->name = text;
                m.draft->trouble.clear();
            }
            return;
        case K::Place: m.place = text; break;
        case K::Code: m.code = text; break;
        default: break;
    }
    m.slot = slot;
    m.typed = text;
}

// Connects to another player. Both fields keep what was typed, in case it was not quite right.
void call(Model& m, string_view place, string_view code) {
    if (trim(place).empty() || !m.calling.empty()) return;
    m.calling = trim(place);
    m.gone.clear();
    push(m, Ask::Kind::Call, m.calling, string(trim(code)));
}

void entered(Model& m, Slot slot, bool alone) {
    using K = Slot::Kind;
    if (slot.kind == K::Place || slot.kind == K::Code) {
        if (!trim(m.place).empty() && !trim(m.code).empty()) call(m, m.place, m.code);
        return;
    }
    const string text(m.slot == slot ? trim(m.typed) : string_view());
    if (text.empty()) return;
    if (slot.kind == K::SayNow) {
        std::vector<string> lines;
        if (!alone) lines = m.show.words.say;
        lines.push_back(text);
        set(m, {.kind = Edit::Kind::Say, .names = std::move(lines)}, true);
    } else if (slot.kind == K::Skip) {
        std::vector<string> names = theme_skip(m);
        if (std::find(names.begin(), names.end(), text) != names.end()) return;
        names.push_back(text);
        set(m, {.kind = Edit::Kind::Skip, .name = m.theme, .names = std::move(names)}, true);
    } else if (slot.kind == K::Folder) {
        may_lose(m, Exit::Switch, text);
        return;
    } else {
        return;
    }
    stop_typing(m);
}

// Back to choosing a player.
void leave(Model& m) {
    // The player must not go on with what was only being tried.
    const bool trying = m.draft && m.draft->trying && m.gone.empty();
    m.asks.clear();
    if (trying) push(m, Ask::Kind::Play);
    push(m, Ask::Kind::Leave);
    push(m, Ask::Kind::Find);
    m.finding = true;
    m.joined.clear();
    m.calling.clear();
    m.gone.clear();
    m.now.notes.clear();
    m.now.headset.clear();
    m.refused.clear();
    m.shot = {};
    m.draft.reset();
    close_theme(m);
    m.section = Section::Now;
}

// The text changed, and is read after a pause. Until then what was said about it stands, so that nothing flickers.
void edited(Draft& d, Wishes& w) {
    ++d.edit;
    d.leaving = Exit::None;
    d.moved = false;
    w.settle = d.edit;
}

void sheet(Model& m, const Act& act, Wishes& w) {
    if (!m.draft) return;
    Draft& d = *m.draft;
    switch (d.sheet.touch(act.touch, act.grid)) {
        case After::Nothing: break;
        case After::Changed: edited(d, w); break;
        case After::Copy: m.copied = d.sheet.selected(); break;
        case After::Cut:
            m.copied = d.sheet.selected();
            d.sheet.insert("");
            d.sheet.reveal(act.grid);
            edited(d, w);
            break;
        case After::Paste: m.wants_paste = true; break;
    }
}

template <class T, class U>
void flip(std::optional<T>& open, U which) {
    if (open == static_cast<T>(which)) open.reset();
    else open = static_cast<T>(which);
}

// Whether the text of `pattern` is what the editor waits for. By the time it comes, another may be open.
bool awaits(const std::optional<Draft>& d, string_view pattern) { return d && !d->readable && d->name == pattern; }

bool replied(Model& m, const Ask& ask, core::Reply reply) {
    namespace r = core::reply;
    if (const auto* e = std::get_if<r::Error>(&reply)) {
        if (ask.kind == Ask::Kind::Read) {
            if (awaits(m.draft, ask.text)) m.draft->trouble = note_line(e->why);
        } else if (ask.kind == Ask::Kind::Play && m.draft) {
            if (m.draft->trying) m.draft->fault = Fault{e->why.line, e->why.text};
        } else {
            // A player that is older stops at the word.
            const bool old = ask.kind == Ask::Kind::Next && !ask.text.empty() && e->why.text.find("a request") != string::npos;
            m.refused = old ? "This trance is older and cannot be told which theme comes next. Next theme works." : note_line(e->why);
            m.fresh = true;
        }
        return true;
    }
    if (auto* look = std::get_if<r::Look>(&reply)) {
        m.gone.clear();
        // While a slider moves, this side knows best.
        if (m.dragging || !m.asks.empty()) {
            m.fresh = true;
            return false;
        }
        const auto same_dial = [](const core::Dial& a, const core::Dial& b) { return a.name == b.name && a.low == b.low && a.high == b.high && a.start == b.start && a.time == b.time; };
        const core::Now &a = m.now, &b = look->now;
        const bool same = m.show == look->show && a.folder == b.folder && a.pattern == b.pattern && a.held == b.held && a.themes == b.themes && a.loading == b.loading && a.headset == b.headset &&
                          a.found_themes == b.found_themes && a.found_patterns == b.found_patterns && a.changed == b.changed && std::equal(a.inputs.begin(), a.inputs.end(), b.inputs.begin(), b.inputs.end(), same_dial) &&
                          a.notes == b.notes && a.file == b.file;
        if (same) return false;
        if (a.folder != b.folder) close_theme(m);
        m.show = std::move(look->show);
        m.now = std::move(look->now);
        note_screen(m);
        if (losses(m).empty()) m.losing = Exit::None;
        return true;
    }
    if (auto* source = std::get_if<r::Source>(&reply)) {
        if (!awaits(m.draft, ask.text)) return false;
        Draft& d = *m.draft;
        d.readable = true;
        d.builtin = !m.away;
        d.sheet = sheet_of(source->text);
        d.saved = d.sheet.text;
        d.fault = fault_in(d.saved);
        return true;
    }
    if (ask.kind == Ask::Kind::Change) m.now.changed = true;
    m.refused.clear();
    m.fresh = true;
    return true;
}

}  // namespace

const std::vector<string>& theme_skip(const Model& m) {
    static const std::vector<string> none;
    const core::Theme* t = find(m.show.themes, m.theme);
    return t ? t->skip : none;
}

string losses(const Model& m) {
    if (m.losing == Exit::None) return {};
    string s = m.now.changed ? "The changes to this show are not saved." : "";
    // The remote keeps an open pattern until the player is back, and a switch leaves it open here too.
    if (m.losing != Exit::Quit || m.remote || !m.draft || !m.draft->dirty()) return s;
    if (!s.empty()) s += ' ';
    return s + (m.draft->name.empty() ? "The new pattern is not saved." : "The pattern " + m.draft->name + " is not saved.");
}

void on(Model& m, Act act, Wishes& w) {
    using A = Ask::Kind;
    switch (act.what) {
        case Do::None: break;
        case Do::Set:
            stop_typing(m);
            set(m, std::move(act.edit), act.on);
            break;
        case Do::Go: go(m, act.section); break;
        case Do::Back:
            if (m.ask_reset) m.ask_reset = false;
            else if (m.losing != Exit::None) m.losing = Exit::None;
            else if (m.section == Section::Themes && !m.theme.empty()) close_theme(m), stop_typing(m);
            else if (m.section == Section::Patterns && m.draft) {
                if (close_draft(m, false, Exit::Editor)) stop_typing(m);
            }
            // Inside the player there is a show to get back to. A remote is closed by its own button only.
            else if (!m.remote) w.quit = true;
            break;
        case Do::Scroll: w.scroll += act.pt; break;
        case Do::Save:
            // In the editor Ctrl+S means the text in front of you.
            if (m.section != Section::Patterns || !m.draft) push(m, A::Save);
            else if (!m.away) m.chores.push_back({Chore::Kind::WritePattern});
            break;
        case Do::SaveShow: push(m, A::Save); break;
        case Do::AskReset: m.ask_reset = !m.ask_reset; break;
        case Do::Reset:
            m.ask_reset = false;
            stop_typing(m);
            push(m, A::Reset);
            break;
        case Do::Next: push(m, A::Next, std::move(act.text)); break;
        case Do::Open:
            stop_typing(m);
            if (act.group == Group::Theme) {
                m.theme = std::move(act.text);
                m.chores.push_back({Chore::Kind::Files});
            } else {
                m.draft.emplace();
                m.draft->home = m.now.folder;
                m.draft->name = std::move(act.text);
                m.chores.push_back({Chore::Kind::ReadPattern});
            }
            break;
        case Do::Peek:
            m.clip.clear();
            if (act.text.empty()) m.preview.reset();
            else m.chores.push_back({Chore::Kind::Peek, std::move(act.text)});
            break;
        case Do::Type: typed(m, act.slot, act.text); break;
        case Do::Enter: entered(m, act.slot, act.on); break;
        case Do::ShowColour:
            stop_typing(m);
            flip(m.open_colour, act.n);
            break;
        case Do::Bend:
            stop_typing(m);
            bend(m, act.n, act.part, act.pt, act.on);
            break;
        case Do::ShowTone: flip(m.open_tone, act.n); break;
        case Do::NewPattern:
            stop_typing(m);
            m.draft.emplace();
            m.draft->home = m.now.folder;
            m.draft->name = free_name(patterns_of(m));
            m.draft->fresh = true;
            m.draft->sheet = sheet_of(STARTER);
            break;
        case Do::Sheet: sheet(m, act, w); break;
        case Do::Pasted:
            if (m.draft) {
                m.draft->sheet.insert(act.text);
                m.draft->sheet.reveal(act.grid);
                edited(*m.draft, w);
            }
            break;
        case Do::Settle:
            if (!m.draft || m.draft->edit != act.n) break;
            m.draft->fault = fault_in(m.draft->sheet.text);
            if (m.draft->trying && !m.draft->fault) push(m, A::Play, m.draft->sheet.text);
            break;
        case Do::Try:
            if (!m.draft) break;
            m.draft->trying = act.on;
            m.draft->fault = fault_in(m.draft->sheet.text);
            if (!act.on) push(m, A::Play);
            else if (!m.draft->fault) push(m, A::Play, m.draft->sheet.text);
            break;
        case Do::SavePattern: m.chores.push_back({Chore::Kind::WritePattern}); break;
        case Do::DropPattern: {
            const Exit exit = m.draft ? m.draft->leaving : Exit::None;
            if (exit == Exit::Leave) {
                leave(m);
                break;
            }
            close_draft(m, true, Exit::Editor);
            if (exit == Exit::Shut) w.quit = true;
            break;
        }
        case Do::KeepPattern:
            if (m.draft) m.draft->leaving = Exit::None;
            break;
        case Do::CopyCode:
            if (m.sharing) m.copied = m.sharing->rules.code;
            break;
        case Do::QuitPlayer: may_lose(m, Exit::Quit); break;
        case Do::Lose: lose(m); break;
        case Do::KeepAll: m.losing = Exit::None; break;
        case Do::Share: m.asks.push_back({.kind = A::Share, .rules = std::move(act.rules)}); break;
        case Do::FindPlayers:
            if (!m.finding) {
                m.finding = true;
                push(m, A::Find);
            }
            break;
        case Do::Call:
            // The fields are for other computers. One of the players here has only a number.
            if (!act.text.starts_with('#')) {
                m.place = act.text;
                m.code = act.code;
            }
            call(m, act.text, act.code);
            break;
        case Do::Leave:
            if (m.draft && m.draft->dirty()) {
                go(m, Section::Patterns);
                m.draft->leaving = Exit::Leave;
            } else {
                leave(m);
            }
            break;
        case Do::Start:
            if (!m.calling.empty()) break;
            m.asks.clear();
            m.calling = "trance on this computer";
            m.gone.clear();
            // The one that was lost, if it was here.
            push(m, A::Start, m.away || m.joined.empty() ? "" : m.now.folder);
            break;
        case Do::Shut:
            if (close_draft(m, !m.draft || m.draft->leaving != Exit::None, Exit::Shut)) w.quit = true;
            else m.section = Section::Patterns;
            break;
    }
}

string free_name(const std::vector<string>& taken) {
    for (size_t n = 1;; ++n) {
        string name = "mine" + std::to_string(n);
        if (name_problem(name, taken).empty()) return name;
    }
}

string name_problem(string_view name, const std::vector<string>& taken) {
    if (name.empty()) return "Give it a name.";
    if (name.size() > 100) return "That name is too long.";
    for (const char b : name)
        if (static_cast<unsigned char>(b) < 32 || string_view("\\:*?\"<>|").find(b) != string_view::npos) return "A name becomes a file name, so it cannot have \\ : * ? \" < > or |.";
    for (size_t at = 0; at <= name.size();) {
        const size_t cut = std::min(name.find('/', at), name.size());
        const string_view part = name.substr(at, cut - at);
        if (part.empty() || part.ends_with('.') || part.ends_with(' ') || part.starts_with(' ')) return "Each part of the name needs a letter or digit at its end.";
        at = cut + 1;
    }
    for (const string& t : taken)
        if (show::same_name(t, name)) return "There is already a pattern with that name.";
    return {};
}

std::vector<string> patterns_of(const Model& m) {
    std::vector<string> all = m.now.found_patterns;
    // Its text is only in its file, and that is not here.
    if (m.away) return all;
    for (const core::Note& n : m.now.notes) {
        if (show::kind_of(n.file) != show::Kind::Pattern) continue;
        const string name = n.file.substr(0, n.file.size() - 8);
        if (std::none_of(all.begin(), all.end(), [&](const string& x) { return show::same_name(x, name); })) all.push_back(name);
    }
    return all;
}

const core::Note* note_about(const Model& m, string_view file) {
    for (const core::Note& n : m.now.notes)
        if (show::same_name(n.file, file)) return &n;
    return nullptr;
}

string note_line(const core::Note& n) {
    const string line = std::to_string(n.line);
    if (n.file.empty()) return n.line ? "Line " + line + ": " + n.text : n.text;
    return n.file + (n.line ? ", line " + line : "") + ": " + n.text;
}

Question question_of(const Ask& a) {
    namespace q = core::ask;
    using K = Ask::Kind;
    switch (a.kind) {
        case K::Look: return q::Look{};
        case K::Change: return q::Change{patch(a.edit)};
        case K::Save: return q::Save{};
        case K::Reset: return q::Reset{};
        case K::Next: return a.text.empty() ? core::Request{q::Next{}} : core::Request{q::Bring{a.text}};
        case K::Play: return q::Play{a.text};
        case K::Read: return q::Read{a.text};
        case K::Folder: return q::Open{a.text};
        case K::Quit: return q::Quit{};
        case K::Picture: return q::Picture{PICTURE_SIDE};
        case K::Sharing: return ask::Sharing{};
        case K::Share: return ask::Share{a.rules};
        case K::Find: return ask::Find{};
        case K::Call: return ask::Call{a.text, a.code};
        case K::Leave: return ask::Leave{};
        case K::Start: return ask::Start{a.text};
    }
    return q::Look{};
}

namespace {
std::uint64_t look_at(const Model& m) { return m.looked + (m.fresh && m.gone.empty() ? LOOK_SOON : m.away ? LOOK_LATE_FAR : LOOK_LATE); }
}  // namespace

std::uint64_t next_ask_at(const Model& m) {
    if (m.sent) return UINT64_MAX;
    if (!m.asks.empty()) return 0;
    if (choosing(m)) return UINT64_MAX;
    std::uint64_t at = m.dragging ? UINT64_MAX : look_at(m);
    if (!m.gone.empty()) return at;
    if (m.section == Section::Remote) at = std::min(at, m.shared + SHARING_EVERY);
    if (m.remote && m.section == Section::Now) at = std::min(at, m.pictured + PICTURE_EVERY);
    return at;
}

std::optional<Ask> next_ask(Model& m, std::uint64_t now) {
    if (next_ask_at(m) > now) return {};
    Ask ask;
    if (!m.asks.empty()) {
        ask = std::move(m.asks.front());
        m.asks.erase(m.asks.begin());
    } else if (!m.dragging && look_at(m) <= now) {
        ask.kind = Ask::Kind::Look;
    } else if (m.section == Section::Remote && m.shared + SHARING_EVERY <= now) {
        ask.kind = Ask::Kind::Sharing;
    } else {
        ask.kind = Ask::Kind::Picture;
    }
    // Whatever changes from here on, this look may not know of.
    if (ask.kind == Ask::Kind::Look) {
        m.looked = now;
        m.fresh = false;
    }
    if (ask.kind == Ask::Kind::Sharing) m.shared = now;
    if (ask.kind == Ask::Kind::Picture) m.pictured = now;
    m.sent = ask;
    m.sent_at = now;
    return ask;
}

bool got(Model& m, Answer answer, Reads read) {
    if (std::holds_alternative<Changed>(answer)) {
        m.fresh = true;
        return false;
    }
    if (auto* gone = std::get_if<Gone>(&answer)) {
        m.sent.reset();
        m.slow = false;
        m.dragging = false;
        // On the way to another player it no longer matters that this one is lost.
        if (std::any_of(m.asks.begin(), m.asks.end(), [](const Ask& a) { return a.kind == Ask::Kind::Leave; })) {
            m.asks.clear();
            push(m, Ask::Kind::Leave);
            push(m, Ask::Kind::Find);
            return false;
        }
        m.asks.clear();
        m.finding = false;
        const bool same = m.gone == gone->why && m.calling.empty();
        m.calling.clear();
        m.gone = std::move(gone->why);
        return !same;
    }
    if (!m.sent) return false;
    const Ask ask = std::move(*m.sent);
    m.sent.reset();
    const bool was_slow = std::exchange(m.slow, false);
    bool changed = false;
    if (auto* reply = std::get_if<core::Reply>(&answer)) {
        if (auto* picture = std::get_if<core::reply::Picture>(reply)) {
            Still still = read(picture->png, PICTURE_SIDE);
            if (!still.rgba.empty()) {
                m.shot = {.name = "screen", .still = std::move(still), .rev = ++m.revs};
                changed = true;
            }
        } else {
            changed = replied(m, ask, std::move(*reply));
        }
    } else if (auto* sharing = std::get_if<Sharing>(&answer)) {
        changed = m.sharing != *sharing;
        m.sharing = std::move(*sharing);
    } else if (auto* found = std::get_if<Found>(&answer)) {
        // The answer to `Leave` says nothing about who is there.
        if (ask.kind == Ask::Kind::Find) m.finding = false;
        m.seats = std::move(found->seats);
        changed = true;
    } else if (auto* joined = std::get_if<Joined>(&answer)) {
        m.joined = std::move(joined->name);
        m.refused = std::move(joined->trouble);
        m.away = joined->away;
        m.calling.clear();
        m.gone.clear();
        m.fresh = true;
        m.looked = 0;
        stop_typing(m);
        changed = true;
    }
    return changed || was_slow;
}

bool overdue(Model& m, std::uint64_t now) {
    if (m.slow || !m.sent || now < m.sent_at + SLOW) return false;
    m.slow = true;
    return true;
}

}  // namespace menu
