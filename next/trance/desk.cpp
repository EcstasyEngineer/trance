#include "trance/desk.h"

#include <algorithm>

#include "core/clock.h"
#include "json/json.h"
#include "lang/lang.h"
#include "trance/windows.h"

namespace trance {

using core::Json;
using core::Screen;

namespace {

constexpr std::uint64_t MS = 1'000'000;
// How often it asks what is on screen while somebody watches, and how long an answer to a look waits for it.
constexpr std::uint64_t WATCH = 500 * MS;
constexpr std::uint64_t PATIENCE = 300 * MS;
// Requests that are answered before it looks at the tray again.
constexpr int AT_ONCE = 8;

Json setting(std::string_view name, Json value) {
    Json o = json::object();
    json::set(o, name, std::move(value));
    return o;
}

Json word(Screen s) { return json::text(core::names_of(s)[static_cast<std::size_t>(s)]); }

}  // namespace

Seeing split_screen(Json& patch, Screen now) {
    const Json* screen = json::find(patch, "screen");
    if (!screen) return Seeing::Same;
    const auto says = [&](Screen s) { return screen->kind == Json::Kind::Text && screen->text == core::names_of(s)[static_cast<std::size_t>(s)]; };
    const Seeing seeing = says(Screen::Hidden) ? Seeing::Hide : Seeing::Show;
    // What the settings say already is not a change that could be saved.
    if (seeing == Seeing::Hide || says(now)) std::erase_if(patch.members, [](const auto& m) { return m.first == "screen"; });
    return seeing;
}

Desk::Desk(bool alone, Lines& lines, Parts& parts) : lines_(lines), parts_(parts) {
    std::string why;
    door_ = parts.door(why);
    if (!door_) troubles_.push_back("Other programs cannot reach this one: " + why);
    if (alone) return;
    booth_ = parts.booth();
    tray_ = parts.tray(lines.curtain);
}

Desk::~Desk() {
    // No more hiding by a tray that is about to go, and no menus that ask.
    tray_.reset();
    booth_.reset();
    if (!door_) return;
    const core::Reply over = refusal("trance is ending.");
    for (const Sent& s : told_) reply(s.who, over);
    for (const Numbered& n : looks_) reply(n.who, over);
    for (const Numbered& n : shots_) reply(n.who, over);
}

bool Desk::turn() {
    more_ = false;
    // Whoever sits here comes first, however much others ask for.
    if (tray_) {
        while (const auto ask = tray_->next()) hear(*ask);
        if (auto why = tray_->trouble(); why && !why->empty()) {
            troubles_.push_back(std::move(*why));
            news_ = true;
        }
    }
    while (auto m = lines_.desk.take()) std::visit([&](auto& x) { hear(x); }, *m);
    if (booth_) {
        while (auto m = booth_->next()) hear(*m);
    }
    if (door_) {
        int n = 0;
        while (n < AT_ONCE) {
            auto asked = door_->poll();
            if (!asked) break;
            ++n;
            carry_out({Who::Kind::Door, asked->caller}, asked->request);
        }
        more_ = n == AT_ONCE;
    }
    const std::uint64_t now = core::now_ns();
    // The one that draws answers in its next frame, unless somebody drags the window by its frame. Then the last is good enough.
    if (waiting_ && now - waiting_ > PATIENCE) answer_looks(no_);
    if (watched() && now - asked_ > WATCH) {
        asked_ = now;
        lines_.stage.post(stage::Look{++no_});
    }
    if (news_) tell_news();
    return !over_;
}

void Desk::sleep() {
    if (more_) return;
    const std::uint64_t now = core::now_ns();
    std::uint32_t ms = INFINITE;
    const auto until = [&](std::uint64_t when) { ms = std::min(ms, when <= now ? 0 : static_cast<std::uint32_t>((when - now) / MS + 1)); };
    if (waiting_) until(waiting_ + PATIENCE);
    if (watched()) until(asked_ + WATCH);
    if (door_) ms = std::min(ms, door_->rest());
    wait({lines_.desk.event(), tray_ ? tray_->ready() : nullptr, booth_ ? booth_->ready() : nullptr, door_ ? door_->ready() : nullptr}, ms);
}

void Desk::tell_news() {
    news_ = false;
    if (door_) door_->changed();
    if (booth_) booth_->changed();
    if (tray_) {
        tray_->set_status({lines_.curtain.unseen(), facts_.show.paused, facts_.show.screen == Screen::Overlay, door_ && door_->sharing().rules.allow, facts_.changed});
    }
}

void Desk::reply(const Who& who, const core::Reply& answer) {
    if (who.kind == Who::Kind::Door && door_) door_->answer(who.caller, answer);
    if (who.kind == Who::Kind::Menus && booth_) booth_->answer(answer);
}

// Everything goes out of sight, and the menus with it.
void Desk::hide() {
    news_ = true;
    if (!lines_.curtain.down()) lines_.curtain.fall();
    if (booth_) {
        booth_->show(false);
        booth_->keep_above(false);
    }
}

// The tray and the key ask for this.
void Desk::set_unseen(bool on) {
    if (on) return hide();
    // If the show itself says hidden, there is no other screen to go back to.
    if (facts_.show.screen == Screen::Hidden) return change({}, setting("screen", word(Screen::Full)), core::GLIDE, lines_.curtain.falls());
    lines_.curtain.rise(lines_.curtain.falls());
    if (booth_) booth_->keep_above(covers());
    news_ = true;
}

void Desk::change(Who who, Json patch, float over, std::uint32_t falls) {
    const Seeing seeing = split_screen(patch, facts_.show.screen);
    if (seeing == Seeing::Hide) hide();
    if (patch.kind == Json::Kind::Object && patch.members.empty()) {
        if (seeing == Seeing::Show && lines_.curtain.rise(falls)) {
            if (booth_) booth_->keep_above(covers());
            news_ = true;
        }
        return reply(who, core::reply::Ok{});
    }
    // It is shown once the settings have changed, so that nobody sees it the old way for a moment.
    told_.push_back({who, seeing == Seeing::Show, falls});
    lines_.keeper.post(keeper::Change{std::move(patch), over});
}

void Desk::forward(Who who, ToKeeper wanted) {
    told_.push_back({who});
    lines_.keeper.post(std::move(wanted));
}

void Desk::look(Who who) {
    if (!waiting_) waiting_ = core::now_ns();
    looks_.push_back({++no_, who});
    lines_.stage.post(stage::Look{no_});
}

void Desk::photograph(Who who, std::uint32_t side, std::string path) {
    shots_.push_back({++no_, who});
    lines_.stage.post(stage::Picture{no_, side, std::move(path)});
}

void Desk::carry_out(Who who, core::Request& request) {
    const core::Reply ok = core::reply::Ok{};
    std::visit(
        [&](auto& r) {
            using T = std::decay_t<decltype(r)>;
            if constexpr (std::is_same_v<T, core::ask::Look>) {
                look(who);
            } else if constexpr (std::is_same_v<T, core::ask::Change>) {
                change(who, std::move(r.show), r.over, lines_.curtain.falls());
            } else if constexpr (std::is_same_v<T, core::ask::Save>) {
                forward(who, keeper::Save{});
            } else if constexpr (std::is_same_v<T, core::ask::Reset>) {
                forward(who, keeper::Reset{});
            } else if constexpr (std::is_same_v<T, core::ask::Read>) {
                forward(who, keeper::Read{std::move(r.pattern)});
            } else if constexpr (std::is_same_v<T, core::ask::Open>) {
                forward(who, keeper::Open{std::move(r.folder)});
            } else if constexpr (std::is_same_v<T, core::ask::Next>) {
                lines_.stage.post(stage::Next{});
                reply(who, ok);
            } else if constexpr (std::is_same_v<T, core::ask::Bring>) {
                if (std::find(facts_.themes.begin(), facts_.themes.end(), r.theme) == facts_.themes.end()) return reply(who, refusal("there is no theme called " + r.theme));
                lines_.stage.post(stage::Bring{std::move(r.theme)});
                reply(who, ok);
            } else if constexpr (std::is_same_v<T, core::ask::See>) {
                photograph(who, 0, std::move(r.path));
            } else if constexpr (std::is_same_v<T, core::ask::Picture>) {
                photograph(who, r.side, {});
            } else if constexpr (std::is_same_v<T, core::ask::Play>) {
                lang::Error e;
                news_ = true;
                if (r.source.find_first_not_of(" \t\r\n") == std::string::npos) {
                    lines_.stage.post(stage::Release{});
                } else if (!lang::read(r.source, e)) {
                    return reply(who, core::reply::Error{{.line = e.line, .col = e.col, .text = std::move(e.message)}});
                } else {
                    lines_.stage.post(stage::Play{std::move(r.source)});
                }
                reply(who, ok);
            } else {
                static_assert(std::is_same_v<T, core::ask::Quit>);
                reply(who, ok);
                lines_.stage.post(stage::Quit{});
            }
        },
        request);
}

void Desk::hear(desk::Hertz& m) { lines_.stage.post(stage::Hertz{parts_.refresh_hz(m.window)}); }

// F2 in the window with the pictures. If that covers the screen, menus that are open are behind it and wanted in front.
void Desk::hear(desk::Menus&) {
    if (booth_) booth_->show(!booth_->up() || facts_.show.screen == Screen::Full);
}
void Desk::hear(desk::Hide&) { hide(); }
void Desk::hear(desk::Raised&) {
    if (booth_) booth_->keep_above(covers());
}
void Desk::hear(desk::Pause&) { change({}, setting("paused", json::boolean(!facts_.show.paused)), core::GLIDE, lines_.curtain.falls()); }
void Desk::hear(desk::Mute&) { change({}, setting("sound", setting("mute", json::boolean(!facts_.show.sound.mute))), core::GLIDE, lines_.curtain.falls()); }
void Desk::hear(desk::Lay&) { change({}, setting("screen", word(covers() ? solid_ : Screen::Overlay)), core::GLIDE, lines_.curtain.falls()); }

void Desk::hear(desk::Said& m) {
    if (told_.empty()) return;
    const Sent sent = told_.front();
    told_.pop_front();
    if (sent.reveals && !std::holds_alternative<core::reply::Error>(m.reply) && lines_.curtain.rise(sent.falls)) {
        if (booth_) booth_->keep_above(covers());
        news_ = true;
    }
    reply(sent.who, m.reply);
}

void Desk::hear(Facts& m) {
    const bool was = covers();
    facts_ = std::move(m);
    lines_.curtain.set_dark(facts_.show.screen == Screen::Hidden);
    if (booth_ && covers() != was) booth_->keep_above(covers());
    if (facts_.show.screen == Screen::Full || facts_.show.screen == Screen::Window) solid_ = facts_.show.screen;
    news_ = true;
}

void Desk::hear(desk::Seen& m) {
    const Seen& a = m.seen;
    const Seen& b = seen_;
    // Inputs move all the time.
    news_ |= a.pattern != b.pattern || a.held != b.held || a.themes != b.themes || a.loading != b.loading || a.headset != b.headset || a.late != b.late || a.notes != b.notes;
    seen_ = std::move(m.seen);
    answer_looks(m.no);
}

void Desk::hear(desk::Drawn& m) {
    const auto at = std::find_if(shots_.begin(), shots_.end(), [&](const Numbered& n) { return n.no == m.no; });
    if (at == shots_.end()) return;
    const Who who = at->who;
    shots_.erase(at);
    reply(who, m.reply);
}

void Desk::hear(const TrayAsk& a) {
    using Kind = TrayAsk::Kind;
    switch (a.kind) {
        case Kind::Hidden: set_unseen(a.on); break;
        case Kind::Paused: change({}, setting("paused", json::boolean(a.on)), core::GLIDE, lines_.curtain.falls()); break;
        case Kind::Overlay: change({}, setting("screen", word(a.on ? Screen::Overlay : solid_)), core::GLIDE, lines_.curtain.falls()); break;
        case Kind::Remote:
            if (!door_) break;
            {
                Rules r = door_->sharing().rules;
                r.allow = a.on;
                door_->set_rules(r);
            }
            if (a.on && booth_) booth_->show_remote();
            news_ = true;
            break;
        case Kind::CopyCode: {
            const Rules r = door_ ? door_->sharing().rules : Rules{};
            // If another program holds the clipboard, the page with the code is the next best.
            if (r.allow && !tray_->put_text(r.code) && booth_) booth_->show_remote();
            break;
        }
        case Kind::Menus:
            if (booth_) booth_->show(true);
            break;
        case Kind::Quit: lines_.stage.post(stage::Quit{}); break;
    }
}

void Desk::hear(FromMenus& m) {
    const auto sharing = [&] { return door_ ? door_->sharing() : Sharing{.trouble = "Windows gave no door."}; };
    if (auto* request = std::get_if<core::Request>(&m)) {
        carry_out({Who::Kind::Menus}, *request);
    } else if (std::holds_alternative<AskSharing>(m)) {
        booth_->answer(sharing());
    } else if (const auto* rules = std::get_if<Rules>(&m)) {
        if (door_) door_->set_rules(*rules);
        booth_->answer(sharing());
        news_ = true;
    }
}

// Several looks before one frame have one answer.
void Desk::answer_looks(std::uint64_t up_to) {
    const auto rest = std::stable_partition(looks_.begin(), looks_.end(), [&](const Numbered& n) { return n.no <= up_to; });
    if (rest != looks_.begin()) {
        const core::Reply all = status();
        for (auto n = looks_.begin(); n != rest; ++n) reply(n->who, all);
        looks_.erase(looks_.begin(), rest);
    }
    waiting_ = looks_.empty() ? 0 : core::now_ns();
}

core::Reply Desk::status() const {
    core::reply::Look r;
    r.show = facts_.show;
    if (lines_.curtain.down()) r.show.screen = Screen::Hidden;
    core::Now& n = r.now;
    n.folder = facts_.folder;
    n.file = facts_.file;
    n.pattern = seen_.pattern;
    n.held = seen_.held;
    n.themes = seen_.themes;
    n.loading = seen_.loading;
    n.headset = seen_.headset;
    n.late = seen_.late;
    n.found_themes = facts_.themes;
    n.found_patterns = facts_.patterns;
    n.inputs = seen_.inputs;
    n.changed = facts_.changed;
    n.notes = facts_.notes;
    n.notes.insert(n.notes.end(), seen_.notes.begin(), seen_.notes.end());
    for (const std::string& t : troubles_) n.notes.push_back({.text = t});
    return r;
}

void attend(bool alone, Lines& lines, Parts& parts) {
    Desk d(alone, lines, parts);
    while (d.turn()) d.sleep();
}

}  // namespace trance
