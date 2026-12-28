#include "tist/convert.h"

#include <algorithm>
#include <charconv>
#include <functional>
#include <initializer_list>

#include "core/codec.h"
#include "json/json.h"

namespace tist {

namespace {

constexpr string_view NO_SOUNDS = "Trance plays no sound files: its only sound is the drone.";
constexpr string_view PATTERN = ".pattern";
constexpr string_view WORDS_FILE = "words from the session.txt";

// An old theme and the folder that is that theme now.
struct Home {
    string old, folder;
    Json settings;
};

// Reading what may be missing or of the wrong type. Either way it is as if the old file had left it out.

const Json& object_in(const Json& v, string_view name) {
    static const Json none;
    const Json* x = part(v, name);
    return x && x->kind == Json::Kind::Object ? *x : none;
}
const std::vector<Json>& list_in(const Json& v, string_view name) {
    static const std::vector<Json> none;
    const Json* x = part(v, name);
    return x && x->kind == Json::Kind::List ? x->items : none;
}
string text_of(const Json& v) { return v.kind == Json::Kind::Text ? v.text : ""; }
string text_in(const Json& v, string_view name) {
    const Json* x = part(v, name);
    return x ? text_of(*x) : "";
}
bool flag(const Json& v, string_view name) {
    const Json* x = part(v, name);
    return x && x->kind == Json::Kind::True;
}
std::uint64_t whole(const Json& v, string_view name) {
    const Json* x = part(v, name);
    std::uint64_t n = 0;
    if (!x || x->kind != Json::Kind::Number) return 0;
    const auto [end, bad] = std::from_chars(x->text.data(), x->text.data() + x->text.size(), n);
    return bad == std::errc() && end == x->text.data() + x->text.size() ? n : 0;
}
Json number_or_0(const Json& v, string_view name) {
    const Json* x = part(v, name);
    const auto n = x ? number_in(*x) : std::nullopt;
    return n && *n > -1e6 && *n < 1e6 ? *x : whole_number(0);
}
double value_of(const Json& v) { return number_in(v).value_or(0.0); }

// A colour the old file left out was fully transparent.
Json colour(const Json& v, string_view name) {
    const string c = text_in(v, name);
    return text(json::is_colour(c) ? c : "#00000000");
}
// `v`, or the nearest a show allows.
Json held(const Json& v, double low, double high) {
    const double x = value_of(v);
    return x > high ? number(high) : x < low ? number(low) : v;
}
Json share(const Json& v, string_view name) {
    const Json x = number_or_0(v, name);
    return value_of(x) < 0.0 ? whole_number(0) : value_of(x) > 1.0 ? whole_number(1) : x;
}

// Members in order, without comments, which start with `_`.
void each(const Json& v, const std::function<void(const string&, const Json&)>& f) {
    if (v.kind != Json::Kind::Object) return;
    for (const auto& m : v.members) {
        if (!m.first.starts_with('_')) f(m.first, m.second);
    }
}
void unfamiliar(const Json& v, const string& who, std::initializer_list<string_view> known, Strings& lost) {
    each(v, [&](const string& name, const Json&) {
        if (std::find(known.begin(), known.end(), name) == known.end()) lost.push_back(who + " has something called \"" + name + "\", which is not known here.");
    });
}

void add(Json& o, string_view name, Json value) { o.members.emplace_back(string(name), std::move(value)); }

std::pair<string, string> split(const string& path) {
    const std::size_t slash = path.rfind('/');
    if (slash == path.npos) return {"", path};
    return {path.substr(0, slash), path.substr(slash + 1)};
}
bool is_pattern(string_view path) { return lower(path).ends_with(PATTERN); }
string without_ending(const string& path) { return path.substr(0, path.size() - PATTERN.size()); }

// Every folder that holds a file the theme shows.
Strings folders_of(const Json& theme) {
    Strings all;
    for (const char* kind : {"image_path", "animation_path", "font_path"}) {
        for (const Json& path : list_in(theme, kind)) {
            string folder = split(tidy(text_of(path)).value_or("")).first;
            if (folder.empty()) folder = "/";
            if (!contains(all, folder)) all.push_back(folder);
        }
    }
    return all;
}

class Converting {
public:
    Converting(const Json& session, const Strings& builtins) : s_(session), builtins_(builtins) {}

    Converted all() {
        unfamiliar(s_, "The session", {"format", "format_version", "first_playlist_item", "playlist", "program_map", "theme_map", "theme_scan_root", "variable_map"}, lost());
        place_themes();
        const string first = say_what_plays();
        Strings taken;
        bool any = false;
        for (const bool only_first : {true, false}) {
            each(object_in(s_, "program_map"), [&](const string& name, const Json& p) {
                if ((name == first) != only_first) return;
                const string file = any ? free_name(name, taken) : "show";
                if (!any) taken.push_back("show");
                any = true;
                string text = core::merged("", program(name, p));
                core::Misread bad;
                // Never hand over a file the player would refuse.
                if (core::read_show(text, bad)) {
                    out_.files.push_back({file + ".json", std::move(text)});
                } else {
                    lost().push_back("The program \"" + name + "\" could not be carried over: " + bad.why + ".");
                }
            });
        }
        if (!any) lost().push_back("The session has no programs, so there are no settings to carry over. Every folder beside it plays.");
        if (out_.files.size() > 1) lost().push_back("Each program is a show of its own now. trance plays show.json; to play another, open that file.");
        for (auto& w : words_) out_.files.push_back(std::move(w));
        return std::move(out_);
    }

private:
    Strings& lost() { return out_.lost; }

    // Works out which folder each old theme is, keeping what the theme said about itself.
    void place_themes() {
        const Json* root = part(s_, "theme_scan_root");
        const bool described = root && root->kind == Json::Kind::Object;
        const string base = tidy(described ? text_in(*root, "dir") : text_in(s_, "theme_scan_root")).value_or("/");
        if (base != "/") lost().push_back("Only the folder \"" + base + "\" used to be searched for themes. Now every folder beside the session is a theme, until it is turned off.");
        const Json* again = root ? part(*root, "auto_rescan") : nullptr;
        if (again && again->kind == Json::Kind::False) {
            lost().push_back("The session kept out folders added later. Now new folders join by themselves, until they are turned off.");
        }
        each(object_in(s_, "theme_map"), [&](const string& name, const Json& t) { place_theme(name, t, base); });
    }

    void place_theme(const string& name, const Json& t, const string& base) {
        const string who = "The theme \"" + name + "\"";
        unfamiliar(t, who, {"scan", "image_path", "animation_path", "font_path", "text_line", "audio_path"}, lost());
        Json settings = json::object();
        std::optional<string> folder;
        const Strings listed = folders_of(t);
        if (!list_in(t, "audio_path").empty()) lost().push_back("The sounds of the theme \"" + name + "\" are not carried over. " + string(NO_SOUNDS));
        if (const Json* scan = part(t, "scan")) {
            folder = tidy(scan->kind == Json::Kind::Text ? scan->text : text_in(*scan, "dir"));
            if (flag(*scan, "inherit")) add(settings, "inherit", json::boolean(true));
            Json skip = list({});
            for (const Json& path : list_in(*scan, "exclude")) {
                const string whole_path = tidy(text_of(path)).value_or("");
                const auto [at, file] = split(whole_path);
                if ((at.empty() ? "/" : at) == folder.value_or("") && !file.empty()) {
                    skip.items.push_back(text(file));
                } else {
                    lost().push_back(who + " left out \"" + whole_path + "\", which is not in its folder. A theme can only leave out files it uses.");
                }
            }
            if (!skip.items.empty()) add(settings, "skip", std::move(skip));
            if (!listed.empty()) lost().push_back(who + " listed single files besides its folder. Only the folder is carried over.");
        } else if (listed.size() == 1) {
            folder = listed[0];
            lost().push_back(who + " was a list of files from \"" + listed[0] + "\". Now it is that whole folder.");
        } else if (listed.size() > 1) {
            lost().push_back(who + " was a list of files from " + std::to_string(listed.size()) + " folders (" + join(listed, ", ") +
                             "). A theme is one folder now, so it is not carried over; put its files in a folder to have it back.");
        } else if (name == "/root/") {
            folder = base;
        } else {
            folder = tidy(base == "/" ? name : base + "/" + name);
        }
        if (!folder) {
            if (listed.empty()) lost().push_back(who + " names a folder outside the session's own, so it is not carried over.");
        } else if (folder->starts_with('.') || folder->find("/.") != string::npos) {
            lost().push_back(who + " is in a hidden folder. Hidden folders are not looked at.");
        } else if (std::any_of(homes_.begin(), homes_.end(), [&](const Home& h) { return h.folder == *folder; })) {
            lost().push_back(who + " uses the same folder as another one. They are one theme now, with the other's settings.");
        } else {
            if (const auto& lines = list_in(t, "text_line"); !lines.empty()) word_list(*folder, name, lines);
            homes_.push_back({name, *folder, std::move(settings)});
        }
    }

    void word_list(const string& folder, const string& name, const std::vector<Json>& lines) {
        string all;
        for (const Json& l : lines) {
            // The old player kept phrases already broken in two. They are broken again when read.
            string line = text_of(l);
            std::replace_if(line.begin(), line.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
            all += line + "\n";
        }
        const string path = (folder == "/" ? "" : folder + "/") + string(WORDS_FILE);
        lost().push_back("The words of the theme \"" + name + "\" were kept in the session. They are in \"" + path + "\" now.");
        words_.push_back({path, all});
    }

    // Says what goes with the playlist, and returns the program that plays first.
    string say_what_plays() {
        const Json& items = object_in(s_, "playlist");
        Strings names, sounds, variables;
        each(items, [&](const string& name, const Json& item) {
            names.push_back(name);
            for (const Json& e : list_in(item, "audio_event")) {
                const string path = text_in(e, "path");
                if (!path.empty() && !contains(sounds, path)) sounds.push_back(path);
            }
        });
        if (names.size() > 1) lost().push_back("The playlist (" + join(names, ", ") + ") is not carried over. A script or an agent can change shows, and react as well.");
        if (!sounds.empty()) lost().push_back("Sounds started by the playlist are not carried over: " + join(sounds, ", ") + ". " + string(NO_SOUNDS));
        each(object_in(s_, "variable_map"), [&](const string& name, const Json&) { variables.push_back(name); });
        if (!variables.empty()) lost().push_back("Variables are not carried over: " + join(variables, ", ") + ".");
        // A list of items starts with its first. A session can name itself in a circle, so stop somewhere.
        string at = text_in(s_, "first_playlist_item");
        for (int i = 0; i < 16; ++i) {
            const Json* item = part(items, at);
            if (!item) return "";
            if (const Json* p = part(*item, "standard")) return text_in(*p, "program");
            const auto& steps = list_in(*item, "subroutine");
            if (steps.empty()) return "";
            at = text_of(steps[0]);
        }
        return "";
    }

    Json program(const string& name, const Json& p) {
        const string who = "The program \"" + name + "\"";
        unfamiliar(p, who,
                   {"enabled_theme", "visual_type", "custom_visual_pattern", "global_fps", "zoom_intensity", "spiral_colour_a", "spiral_colour_b", "reverse_spiral_direction", "main_text_colour",
                    "shadow_text_colour", "entrainment"},
                   lost());
        Json show = json::object();
        // The old file leaves out whatever is zero, and the old player then ran at the slowest speed it had.
        add(show, "fps", whole_number(std::clamp<std::uint64_t>(whole(p, "global_fps"), 1, 240)));
        add(show, "zoom", share(p, "zoom_intensity"));
        Json spiral = object({{"a", colour(p, "spiral_colour_a")}, {"b", colour(p, "spiral_colour_b")}});
        if (flag(p, "reverse_spiral_direction")) add(spiral, "reverse", json::boolean(true));
        add(show, "spiral", std::move(spiral));
        add(show, "words", object({{"colour", colour(p, "main_text_colour")}, {"shadow", colour(p, "shadow_text_colour")}}));
        if (const Json* bed = part(p, "entrainment")) add(show, "sound", sound(*bed, who));
        add(show, "themes", themes_of(p, who));
        add(show, "patterns", patterns_of(p, who));
        return show;
    }

    Json sound(const Json& bed, const string& who) {
        Json tones = list({});
        for (const Json& l : list_in(bed, "layer")) {
            if (value_of(number_or_0(l, "center_hz")) < 20.0) {
                lost().push_back(who + " had a tone too low to hear. It is left out.");
                continue;
            }
            tones.items.push_back(object({
                {"hz", held(number_or_0(l, "center_hz"), 20, 1000)},
                {"binaural", held(number_or_0(l, "binaural_hz"), 0, 40)},
                {"pulse", held(number_or_0(l, "pulse_hz"), 0, 40)},
                {"db", held(number_or_0(l, "amplitude_db"), -24, 0)},
            }));
        }
        Json out = json::object();
        const Json level = number_or_0(bed, "master_db");
        if (value_of(level) != 0.0) add(out, "bed_db", held(level, -60, -6));
        add(out, "bed", std::move(tones));
        return out;
    }

    // One theme or pattern as the settings say it, or empty when it is as it would be anyway.
    static Json row(bool on, std::uint64_t weight, bool only, Json o = json::object()) {
        if (!on) {
            add(o, "on", json::boolean(false));
        } else if (weight != 1 && !(only && weight == 0)) {
            add(o, "weight", whole_number(std::min<std::uint64_t>(weight, UINT32_MAX)));
        }
        if (on && only) add(o, "only", json::boolean(true));
        return o;
    }
    static void add_row(Json& out, const string& name, Json said) {
        if (!said.members.empty()) add(out, name, std::move(said));
    }

    Json themes_of(const Json& p, const string& who) {
        const auto& rows = list_in(p, "enabled_theme");
        const Json& known = object_in(s_, "theme_map");
        bool playing = false;
        Strings pins;
        for (const Json& r : rows) {
            const string theme = text_in(r, "theme_name");
            if (!part(known, theme)) continue;
            playing |= whole(r, "random_weight") > 0;
            if (flag(r, "pinned")) pins.push_back(theme);
        }
        if (pins.size() == 1) lost().push_back(who + " kept the theme \"" + pins[0] + "\" on screen beside the others. Now it plays alone.");
        Json out = json::object();
        for (const Home& home : homes_) {
            std::uint64_t weight = 0;
            bool only = false;
            for (const Json& r : rows) {
                if (text_in(r, "theme_name") != home.old) continue;
                weight = whole(r, "random_weight");
                only = flag(r, "pinned");
            }
            // With nothing turned on, the old player turned on everything.
            if (!playing && pins.empty()) weight = 1;
            add_row(out, home.folder, row(weight > 0 || only, weight, only, home.settings));
        }
        return out;
    }

    Json patterns_of(const Json& p, const string& who) {
        Json out = json::object();
        const auto& rows = list_in(p, "visual_type");
        const auto& custom = list_in(p, "custom_visual_pattern");
        const bool playing = std::any_of(rows.begin(), rows.end(), [](const Json& r) { return whole(r, "random_weight") > 0 || flag(r, "pinned"); }) ||
            std::any_of(custom.begin(), custom.end(), [](const Json& r) { return flag(r, "enabled") && flag(r, "pinned"); });
        Strings had;
        bool all_on = true;
        for (const char* old : {"accelerate", "slow_flash", "sub_text", "flash_text", "parallel", "super_parallel", "animation", "super_fast"}) {
            std::uint64_t weight = playing ? 0 : 1;
            bool only = false;
            for (const Json& r : rows) {
                if (!playing || text_in(r, "type") != old) continue;
                weight = whole(r, "random_weight");
                only = flag(r, "pinned");
            }
            const bool on = weight > 0 || only;
            all_on &= on;
            const string name = old == string_view("parallel") && contains(builtins_, "simple") ? "simple" : old;
            if (!contains(builtins_, name)) {
                if (on) lost().push_back(who + " used the pattern \"" + old + "\", which this version does not have.");
                continue;
            }
            had.push_back(name);
            add_row(out, name, row(on, weight, only));
        }
        // Somebody who chose among the old patterns did not choose the new ones.
        for (const string& name : builtins_) {
            if (!all_on && !contains(had, name)) add_row(out, name, row(false, 0, false));
        }
        Strings mine;
        for (const Json& r : custom) {
            const string title = text_in(r, "name");
            const auto path = tidy(text_in(r, "file"));
            if (!path) {
                lost().push_back(who + " used the pattern \"" + title + "\" from outside the session's folder.");
                continue;
            }
            if (!is_pattern(*path)) {
                lost().push_back(who + " used the pattern \"" + title + "\" from \"" + *path + "\". Rename that file so it ends in .pattern and it plays again.");
                continue;
            }
            const string name = without_ending(*path);
            if (contains(mine, name)) {
                lost().push_back(who + " used the file \"" + *path + "\" for two patterns. It is one pattern now, with the first one's settings.");
                continue;
            }
            const bool on = flag(r, "enabled");
            add_row(out, name, row(on, whole(r, "random_weight"), on && flag(r, "pinned")));
            mine.push_back(name);
        }
        // Every pattern file in the folder plays now, so those of the other programs are turned off here.
        each(object_in(s_, "program_map"), [&](const string&, const Json& other) {
            for (const Json& r : list_in(other, "custom_visual_pattern")) {
                const string path = tidy(text_in(r, "file")).value_or("");
                if (!is_pattern(path) || contains(mine, without_ending(path))) continue;
                add_row(out, without_ending(path), row(false, 0, false));
                mine.push_back(without_ending(path));
            }
        });
        return out;
    }

    const Json& s_;
    const Strings& builtins_;
    Converted out_;
    std::vector<Home> homes_;
    std::vector<Converted::Made> words_;
};

}  // namespace

Converted convert(string_view session, const Strings& builtins) {
    core::Misread bad;
    const auto s = core::read_json(session, bad);
    if (!s) fail("The session cannot be read: " + bad.why + ", at byte " + std::to_string(bad.at) + ".");
    if (text_in(*s, "format") != "trance-session") fail("This is not a session saved by trance: its \"format\" is not \"trance-session\".");
    if (whole(*s, "format_version") > 1) fail("This session comes from a newer version of trance than this can read.");
    return Converting(*s, builtins).all();
}

std::optional<string> tidy(string_view path) {
    if (path.find(':') != path.npos || path.starts_with('/') || path.starts_with('\\')) return {};
    string out;
    while (!path.empty()) {
        const std::size_t end = std::min(path.find_first_of("\\/"), path.size());
        const string_view p = path.substr(0, end);
        path.remove_prefix(std::min(end + 1, path.size()));
        if (p.empty() || p == ".") continue;
        if (p == "..") return {};
        if (!out.empty()) out += '/';
        out += p;
    }
    return out.empty() ? "/" : out;
}

string free_name(string_view program, Strings& taken) {
    string name(trimmed(program));
    for (char& c : name) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < ' ' || (byte < 0x80 && string_view("<>:\"/\\|?*.").find(c) != string_view::npos)) c = '_';
    }
    if (name.empty()) name = "program";
    string tried = name;
    for (int n = 2; std::any_of(taken.begin(), taken.end(), [&](const string& t) { return lower(t) == lower(tried); }); ++n) tried = name + "-" + std::to_string(n);
    taken.push_back(tried);
    return tried;
}

}  // namespace tist
