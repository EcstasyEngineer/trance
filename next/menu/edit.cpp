#include "menu/edit.h"

#include <algorithm>
#include <cmath>

#include "json/json.h"

namespace menu {

using core::Json;
using Kind = Edit::Kind;
using std::string;
using std::string_view;

core::Tone bent(core::Tone t, Part part, float x, float link) {
    if (part == Part::Level) return t.db = x, t;
    // The least that is not 0, on every slider.
    constexpr float LEAST = 0.05f;
    struct One {
        Part part;
        float core::Tone::*at;
        float low, high;
    };
    static constexpr One ALL[] = {{Part::Pitch, &core::Tone::hz, 20, 1000}, {Part::Ears, &core::Tone::binaural, 0, 40}, {Part::Pulse, &core::Tone::pulse, 0, 40}};
    const float was = t.*ALL[static_cast<size_t>(part)].at;
    const double follow = was > 0 && link > 0 ? std::pow(static_cast<double>(std::max(x, LEAST)) / was, link) : 1;
    for (const One& o : ALL) {
        if (o.part == part) t.*o.at = x;
        else if (follow != 1) t.*o.at = std::clamp(static_cast<float>(t.*o.at * follow), o.low, o.high);
    }
    return t;
}

bool same_place(const Edit& a, const Edit& b) {
    const auto screen = [](Kind k) { return k == Kind::Screen || k == Kind::AsSaved; };
    if (screen(a.kind) && screen(b.kind)) return true;
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case Kind::Colour: return a.paint == b.paint;
        case Kind::Input:
        case Kind::Inherit:
        case Kind::Skip: return a.name == b.name;
        case Kind::RowWeight: return a.group == b.group && a.name == b.name;
        case Kind::RowOn:
        case Kind::RowOnly:
        case Kind::Rows:
        case Kind::Alone: return false;
        default: return true;
    }
}

namespace {

using json::text;
Json flag(bool on) { return json::boolean(on); }

// Four decimals: enough for every control, and the file says 0.35 instead of 0.34999999.
Json number(float x) { return json::number(static_cast<float>(std::round(static_cast<double>(x) * 10000) / 10000)); }

Json whole(float x) { return {.kind = Json::Kind::Number, .text = std::to_string(static_cast<std::uint32_t>(std::max(x, 0.0f)))}; }

Json texts(const std::vector<string>& lines) {
    Json list{.kind = Json::Kind::List};
    for (const string& s : lines) list.items.push_back(text(s));
    return list;
}

using json::object;
Json object(string_view key, Json value) {
    Json o = json::object();
    o.members.emplace_back(string(key), std::move(value));
    return o;
}

string_view key_of(Group g) { return g == Group::Theme ? "themes" : "patterns"; }

// Runs `change` on one row, adding it with the defaults if the show did not name it.
template <class T, class F>
void on_row(core::Named<T>& all, string_view name, F&& change) {
    auto at = std::find_if(all.begin(), all.end(), [&](const auto& x) { return x.first == name; });
    if (at == all.end()) at = all.insert(at, {string(name), T{}});
    change(at->second);
}

void turn(core::Show& s, Group g, string_view name, Kind what, bool on, std::uint32_t weight) {
    const auto change = [&](auto& row) {
        if (what == Kind::RowOn) row.on = on;
        if (what == Kind::RowOnly) row.only = on;
        if (what == Kind::RowWeight) row.weight = weight;
    };
    if (g == Group::Theme) on_row(s.themes, name, change);
    else on_row(s.patterns, name, change);
}

void put(float& to, float x, float low, float high) {
    if (x >= low && x <= high) to = x;
}

}  // namespace

Json patch(const Edit& e) {
    const auto row = [&](string_view key, Json value) { return object(key_of(e.group), object(e.name, object(key, std::move(value)))); };
    switch (e.kind) {
        case Kind::Screen: return object("screen", text(names_of(e.screen)[static_cast<std::size_t>(e.screen)]));
        case Kind::AsSaved: return object("screen", {});
        case Kind::Paused: return object("paused", flag(e.on));
        case Kind::Opacity: return object("opacity", number(e.x));
        case Kind::Fps: return object("fps", whole(e.x));
        case Kind::Zoom: return object("zoom", number(e.x));
        case Kind::ThemeChange: return object("theme_change", text(names_of(e.turn)[static_cast<std::size_t>(e.turn)]));
        case Kind::ThemeSeconds: return object("theme_seconds", number(e.x));
        case Kind::ThemeChance: return object("theme_chance", number(e.x));
        case Kind::Colour:
            switch (e.paint) {
                case Paint::Words: return object("words", object("colour", text(e.name)));
                case Paint::Shadow: return object("words", object("shadow", text(e.name)));
                case Paint::SpiralA: return object("spiral", object("a", text(e.name)));
                default: return object("spiral", object("b", text(e.name)));
            }
        case Kind::Reverse: return object("spiral", object("reverse", flag(e.on)));
        case Kind::Say: return object("words", object("say", texts(e.names)));
        case Kind::Mute: return object("sound", object("mute", flag(e.on)));
        case Kind::BedDb: return object("sound", object("bed_db", number(e.x)));
        case Kind::Bed: {
            Json list{.kind = Json::Kind::List};
            for (const core::Tone& t : e.tones) {
                Json one = object("hz", number(t.hz));
                one.members.emplace_back("binaural", number(t.binaural));
                one.members.emplace_back("pulse", number(t.pulse));
                one.members.emplace_back("db", number(t.db));
                list.items.push_back(std::move(one));
            }
            return object("sound", object("bed", std::move(list)));
        }
        case Kind::Link: return object("sound", object("link", number(e.x)));
        case Kind::Input: return object("inputs", object(e.name, number(e.x)));
        case Kind::RowOn: return row("on", flag(e.on));
        case Kind::RowOnly: return row("only", flag(e.on));
        case Kind::RowWeight: return row("weight", whole(e.x));
        case Kind::Rows: {
            Json all = object();
            for (const string& n : e.names) all.members.emplace_back(n, object("on", flag(e.on)));
            return object(key_of(e.group), std::move(all));
        }
        case Kind::Alone: {
            Json all = object();
            for (const string& n : e.names)
                if (n != e.name) all.members.emplace_back(n, object("only", flag(false)));
            // Playing it says that it is wanted, so one that was off comes on.
            if (!e.name.empty()) {
                Json one = object("on", flag(true));
                one.members.emplace_back("only", flag(true));
                all.members.emplace_back(e.name, std::move(one));
            }
            return object(key_of(e.group), std::move(all));
        }
        case Kind::Inherit: return object("themes", object(e.name, object("inherit", flag(e.on))));
        case Kind::Skip: return object("themes", object(e.name, object("skip", texts(e.names))));
    }
    return object();
}

void apply(core::Show& s, const Edit& e) {
    switch (e.kind) {
        case Kind::Screen: s.screen = e.screen; break;
        // The next look says what that is.
        case Kind::AsSaved: break;
        case Kind::Paused: s.paused = e.on; break;
        case Kind::Opacity: put(s.opacity, e.x, 0, 1); break;
        case Kind::Fps:
            if (e.x >= 1 && e.x <= 240) s.fps = static_cast<std::uint32_t>(e.x);
            break;
        case Kind::Zoom: put(s.zoom, e.x, 0, 1); break;
        case Kind::ThemeChange: s.theme_change = e.turn; break;
        case Kind::ThemeSeconds: put(s.theme_seconds, e.x, 0, 3600); break;
        case Kind::ThemeChance: put(s.theme_chance, e.x, 0, 1); break;
        case Kind::Colour:
            (e.paint == Paint::Words ? s.words.colour : e.paint == Paint::Shadow ? s.words.shadow : e.paint == Paint::SpiralA ? s.spiral.a : s.spiral.b) = e.name;
            break;
        case Kind::Reverse: s.spiral.reverse = e.on; break;
        case Kind::Say: s.words.say = e.names; break;
        case Kind::Mute: s.sound.mute = e.on; break;
        case Kind::BedDb: put(s.sound.bed_db, e.x, -60, -6); break;
        case Kind::Bed: s.sound.bed = e.tones; break;
        case Kind::Link: put(s.sound.link, e.x, 0, 1); break;
        case Kind::Input: on_row(s.inputs, e.name, [&](float& x) { x = e.x; }); break;
        case Kind::RowOn:
        case Kind::RowOnly:
        case Kind::RowWeight: turn(s, e.group, e.name, e.kind, e.on, static_cast<std::uint32_t>(std::max(e.x, 0.0f))); break;
        case Kind::Rows:
            for (const string& n : e.names) turn(s, e.group, n, Kind::RowOn, e.on, 0);
            break;
        case Kind::Alone:
            for (const string& n : e.names)
                if (n != e.name) turn(s, e.group, n, Kind::RowOnly, false, 0);
            if (!e.name.empty()) {
                turn(s, e.group, e.name, Kind::RowOn, true, 0);
                turn(s, e.group, e.name, Kind::RowOnly, true, 0);
            }
            break;
        case Kind::Inherit: on_row(s.themes, e.name, [&](core::Theme& t) { t.inherit = e.on; }); break;
        case Kind::Skip: on_row(s.themes, e.name, [&](core::Theme& t) { t.skip = e.names; }); break;
    }
}

Row row_of(const core::Show& s, Group group, string_view name) {
    if (group == Group::Theme) {
        const core::Theme* t = find(s.themes, name);
        return t ? Row{t->on, t->weight, t->only} : Row{};
    }
    const Row* p = find(s.patterns, name);
    return p ? *p : Row{};
}

namespace {

// As the part `show` weighs what it finds.
std::uint32_t counts_for(const Pool& p, const Row& r) {
    if (!r.on || (p.narrowed && !r.only)) return 0;
    return r.only ? std::max(r.weight, 1u) : r.weight;
}

}  // namespace

Pool pool_of(const core::Show& s, Group group, const std::vector<string>& found) {
    Pool p{.narrowed = !onlys(s, group).empty()};
    for (const string& n : found) {
        const Row r = row_of(s, group, n);
        p.total += counts_for(p, r);
        if (r.on && r.only) ++p.onlys;
    }
    return p;
}

std::optional<float> share_of(const Pool& p, const Row& r) {
    if (p.total == 0) return {};
    return static_cast<float>(counts_for(p, r)) * 100.0f / static_cast<float>(p.total);
}

std::vector<string> onlys(const core::Show& s, Group group) {
    std::vector<string> names;
    if (group == Group::Theme) {
        for (const auto& [n, t] : s.themes)
            if (t.only) names.push_back(n);
    } else {
        for (const auto& [n, p] : s.patterns)
            if (p.only) names.push_back(n);
    }
    return names;
}

}  // namespace menu
