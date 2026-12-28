// blood/show/convert.blood is the reference, word for word.
#include "show/convert.h"

#include <algorithm>
#include <charconv>
#include <iterator>

#include "json/json.h"
#include "show/kinds.h"

namespace show {

using core::Json;
using std::string;
using std::string_view;
using Strings = std::vector<string>;

namespace {

constexpr string_view NO_SOUNDS = "Trance plays no sound files: its only sound is the drone.";
constexpr string_view PATTERN = ".pattern";

// Reading what may be missing or of the wrong type. Either way it is as if the old file had left it out.

const Json NOTHING;

const Json& at(const Json& v, string_view name) {
    const Json* x = v.kind == Json::Kind::Object ? json::find(v, name) : nullptr;
    return x ? *x : NOTHING;
}
bool has(const Json& v, string_view name) { return v.kind == Json::Kind::Object && json::find(v, name); }
string words(const Json& v) { return v.kind == Json::Kind::Text ? v.text : string(); }
string text_in(const Json& v, string_view name) { return words(at(v, name)); }
bool flag(const Json& v, string_view name) { return at(v, name).kind == Json::Kind::True; }
const std::vector<Json>& list(const Json& v, string_view name) {
    const Json& x = at(v, name);
    return x.kind == Json::Kind::List ? x.items : NOTHING.items;
}
std::optional<std::uint64_t> whole(const Json& v, string_view name) {
    const Json& x = at(v, name);
    std::uint64_t n = 0;
    if (x.kind != Json::Kind::Number) return {};
    const auto got = std::from_chars(x.text.data(), x.text.data() + x.text.size(), n);
    if (got.ec != std::errc() || got.ptr != x.text.data() + x.text.size()) return {};
    return n;
}
std::uint64_t count(const Json& v, string_view name) { return whole(v, name).value_or(0); }

Json whole_number(std::uint64_t n) { return {.kind = Json::Kind::Number, .text = std::to_string(n)}; }
// The number itself with the text it had, for as long as it is a sensible one.
std::pair<Json, double> number(const Json& v, string_view name) {
    const Json& x = at(v, name);
    double n = 0;
    if (x.kind == Json::Kind::Number && std::from_chars(x.text.data(), x.text.data() + x.text.size(), n).ec == std::errc() && n > -1e6 && n < 1e6) return {x, n};
    return {whole_number(0), 0.0};
}
// It, or the nearest a show allows.
Json held(const std::pair<Json, double>& x, float low, float high) {
    return x.second >= low && x.second <= high ? x.first : json::number(x.second > high ? high : low);
}

// Members in order, without comments, which start with `_`.
template <class F>
void each(const Json& v, F&& f) {
    if (v.kind != Json::Kind::Object) return;
    for (const auto& [name, value] : v.members) {
        if (!name.starts_with('_')) f(name, value);
    }
}

template <class T>
bool contains(const T& all, string_view x) {
    return std::find(std::begin(all), std::end(all), x) != std::end(all);
}

void unknown(const Json& v, const string& who, std::initializer_list<string_view> known, Strings& lost) {
    each(v, [&](const string& name, const Json&) {
        if (!contains(known, name)) lost.push_back(who + " has something called \"" + name + "\", which is not known here.");
    });
}

string join(const Strings& all, string_view between) {
    string s;
    for (const string& x : all) {
        if (&x != &all[0]) s += between;
        s += x;
    }
    return s;
}

// A colour the old file left out was fully transparent.
Json colour(const Json& v, string_view name) {
    const string c = text_in(v, name);
    return json::text(json::is_colour(c) ? c : "#00000000");
}

// A path from the session's folder in one form: forward slashes, no `.`, and `/` for the folder itself. Nothing when it would lead
// outside.
std::optional<string> tidy(string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.find(':') != path.npos || path.starts_with('/')) return {};
    Strings parts;
    for (std::size_t from = 0; from <= path.size();) {
        const std::size_t end = std::min(path.find('/', from), path.size());
        string p = path.substr(from, end - from);
        from = end + 1;
        if (p.empty() || p == ".") continue;
        if (p == "..") return {};
        parts.push_back(std::move(p));
    }
    return parts.empty() ? "/" : join(parts, "/");
}

// The folder and the name.
std::pair<string, string> split(const string& path) {
    const std::size_t slash = path.rfind('/');
    if (slash == path.npos) return {"", path};
    return {path.substr(0, slash), path.substr(slash + 1)};
}
string folder_of(const string& path) {
    string f = split(path).first;
    return f.empty() ? "/" : f;
}

// An old theme and the folder that is that theme now.
struct Place {
    string old, folder;
    Json settings;
};

class Conversion {
public:
    Conversion(const Json& session, std::span<const string_view> builtins) : s_(session), builtins_(builtins) {}

    Converted run() {
        unknown(s_, "The session", {"format", "format_version", "first_playlist_item", "playlist", "program_map", "theme_map", "theme_scan_root", "variable_map"}, lost_);
        place_themes();
        const string first = say_what_plays();
        Strings taken;
        bool any = false;
        for (const bool only_first : {true, false}) {
            each(at(s_, "program_map"), [&](const string& name, const Json& p) {
                if ((name == first) != only_first) return;
                const string file = any ? free_name(name, taken) : "show";
                if (!any) taken.push_back("show");
                any = true;
                string text = core::merged("", program("The program \"" + name + "\"", p));
                // Never hand over a file the player would refuse.
                core::Misread bad;
                if (core::read_show(text, bad)) {
                    out_.files.push_back({file + ".json", std::move(text)});
                } else {
                    lost_.push_back("The program \"" + name + "\" could not be carried over: " + bad.why + ".");
                }
            });
        }
        if (!any) lost_.push_back("The session has no programs, so there are no settings to carry over. Every folder beside it plays.");
        if (out_.files.size() > 1) lost_.push_back("Each program is a show of its own now. trance plays show.json; to play another, open that file.");
        std::move(words_.begin(), words_.end(), std::back_inserter(out_.files));
        return std::move(out_);
    }

private:
    // Works out which folder each old theme is, keeping what the theme said about itself.
    void place_themes() {
        const Json& root = at(s_, "theme_scan_root");
        const string base = tidy(root.kind == Json::Kind::Object ? text_in(root, "dir") : words(root)).value_or("/");
        if (base != "/") lost_.push_back("Only the folder \"" + base + "\" used to be searched for themes. Now every folder beside the session is a theme, until it is turned off.");
        if (at(root, "auto_rescan").kind == Json::Kind::False) lost_.push_back("The session kept out folders added later. Now new folders join by themselves, until they are turned off.");
        each(at(s_, "theme_map"), [&](const string& name, const Json& t) { place_theme(name, t, base); });
    }

    void place_theme(const string& name, const Json& t, const string& base) {
        const string who = "The theme \"" + name + "\"";
        unknown(t, who, {"scan", "image_path", "animation_path", "font_path", "text_line", "audio_path"}, lost_);
        Json settings = json::object();
        std::optional<string> folder;
        const Strings listed = folders_of(t);
        if (!list(t, "audio_path").empty()) lost_.push_back("The sounds of the theme \"" + name + "\" are not carried over. " + string(NO_SOUNDS));
        if (has(t, "scan")) {
            const Json& scan = at(t, "scan");
            folder = tidy(scan.kind == Json::Kind::Text ? scan.text : text_in(scan, "dir"));
            if (flag(scan, "inherit")) json::set(settings, "inherit", json::boolean(true));
            Json skip{.kind = Json::Kind::List};
            for (const Json& path : list(scan, "exclude")) {
                const string all = tidy(words(path)).value_or("");
                const string file = split(all).second;
                if (folder_of(all) == folder.value_or("") && !file.empty()) {
                    skip.items.push_back(json::text(file));
                } else {
                    lost_.push_back(who + " left out \"" + all + "\", which is not in its folder. A theme can only leave out files it uses.");
                }
            }
            if (!skip.items.empty()) json::set(settings, "skip", std::move(skip));
            if (!listed.empty()) lost_.push_back(who + " listed single files besides its folder. Only the folder is carried over.");
        } else if (listed.size() == 1) {
            folder = listed[0];
            lost_.push_back(who + " was a list of files from \"" + listed[0] + "\". Now it is that whole folder.");
        } else if (listed.size() > 1) {
            lost_.push_back(who + " was a list of files from " + std::to_string(listed.size()) + " folders (" + join(listed, ", ") +
                            "). A theme is one folder now, so it is not carried over; put its files in a folder to have it back.");
        } else if (name == "/root/") {
            folder = base;
        } else {
            folder = tidy(base == "/" ? name : base + "/" + name);
        }
        const auto& lines = list(t, "text_line");
        if (!folder) {
            if (listed.empty()) lost_.push_back(who + " names a folder outside the session's own, so it is not carried over.");
        } else if (folder->starts_with('.') || folder->find("/.") != folder->npos) {
            lost_.push_back(who + " is in a hidden folder. Hidden folders are not looked at.");
        } else if (std::any_of(places_.begin(), places_.end(), [&](const Place& p) { return p.folder == *folder; })) {
            lost_.push_back(who + " uses the same folder as another one. They are one theme now, with the other's settings.");
        } else {
            if (!lines.empty()) keep_words(*folder, name, lines);
            places_.push_back({name, std::move(*folder), std::move(settings)});
        }
    }

    void keep_words(const string& folder, const string& name, const std::vector<Json>& lines) {
        string text;
        for (const Json& l : lines) {
            // The old player kept phrases already broken in two. They are broken again when read.
            string line = words(l);
            std::replace_if(line.begin(), line.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
            text += line + "\n";
        }
        const string path = folder == "/" ? "words from the session.txt" : folder + "/words from the session.txt";
        lost_.push_back("The words of the theme \"" + name + "\" were kept in the session. They are in \"" + path + "\" now.");
        words_.push_back({path, std::move(text)});
    }

    // Every folder that holds a file the theme shows.
    static Strings folders_of(const Json& theme) {
        Strings all;
        for (const char* kind : {"image_path", "animation_path", "font_path"}) {
            for (const Json& path : list(theme, kind)) {
                string folder = folder_of(tidy(words(path)).value_or(""));
                if (!contains(all, folder)) all.push_back(std::move(folder));
            }
        }
        return all;
    }

    // Says what goes with the playlist, and returns the program that plays first.
    string say_what_plays() {
        const Json& items = at(s_, "playlist");
        Strings names, sounds, variables;
        each(items, [&](const string& name, const Json& item) {
            names.push_back(name);
            for (const Json& e : list(item, "audio_event")) {
                string path = text_in(e, "path");
                if (!path.empty() && !contains(sounds, path)) sounds.push_back(std::move(path));
            }
        });
        if (names.size() > 1) lost_.push_back("The playlist (" + join(names, ", ") + ") is not carried over. A script or an agent can change shows, and react as well.");
        if (!sounds.empty()) lost_.push_back("Sounds started by the playlist are not carried over: " + join(sounds, ", ") + ". " + string(NO_SOUNDS));
        each(at(s_, "variable_map"), [&](const string& name, const Json&) { variables.push_back(name); });
        if (!variables.empty()) lost_.push_back("Variables are not carried over: " + join(variables, ", ") + ".");
        // A list of items starts with its first. A session can name itself in a circle, so stop somewhere.
        string next = text_in(s_, "first_playlist_item");
        for (int i = 0; i < 16; ++i) {
            const Json& item = at(items, next);
            if (has(item, "standard")) return text_in(at(item, "standard"), "program");
            const auto& steps = list(item, "subroutine");
            if (steps.empty()) return {};
            next = words(steps[0]);
        }
        return {};
    }

    Json program(const string& who, const Json& p) {
        unknown(p, who,
                {"enabled_theme", "visual_type", "custom_visual_pattern", "global_fps", "zoom_intensity", "spiral_colour_a", "spiral_colour_b", "reverse_spiral_direction",
                 "main_text_colour", "shadow_text_colour", "entrainment"},
                lost_);
        Json show = json::object();
        // The old file leaves out whatever is zero, and the old player then ran at the slowest speed it had.
        json::set(show, "fps", whole_number(std::clamp<std::uint64_t>(count(p, "global_fps"), 1, 240)));
        const auto zoom = number(p, "zoom_intensity");
        json::set(show, "zoom", zoom.second < 0 ? whole_number(0) : zoom.second > 1 ? whole_number(1) : zoom.first);
        Json spiral = json::object();
        json::set(spiral, "a", colour(p, "spiral_colour_a"));
        json::set(spiral, "b", colour(p, "spiral_colour_b"));
        if (flag(p, "reverse_spiral_direction")) json::set(spiral, "reverse", json::boolean(true));
        json::set(show, "spiral", std::move(spiral));
        Json words = json::object();
        json::set(words, "colour", colour(p, "main_text_colour"));
        json::set(words, "shadow", colour(p, "shadow_text_colour"));
        json::set(show, "words", std::move(words));
        if (has(p, "entrainment")) json::set(show, "sound", bed_of(at(p, "entrainment"), who));
        json::set(show, "themes", themes_of(p, who));
        json::set(show, "patterns", patterns_of(p, who));
        return show;
    }

    Json bed_of(const Json& bed, const string& who) {
        Json tones{.kind = Json::Kind::List};
        for (const Json& l : list(bed, "layer")) {
            const auto hz = number(l, "center_hz");
            if (!(hz.second >= 20)) {
                lost_.push_back(who + " had a tone too low to hear. It is left out.");
                continue;
            }
            Json tone = json::object();
            json::set(tone, "hz", held(hz, 20, 1000));
            json::set(tone, "binaural", held(number(l, "binaural_hz"), 0, 40));
            json::set(tone, "pulse", held(number(l, "pulse_hz"), 0, 40));
            json::set(tone, "db", held(number(l, "amplitude_db"), -24, 0));
            tones.items.push_back(std::move(tone));
        }
        Json sound = json::object();
        const auto level = number(bed, "master_db");
        if (level.second != 0) json::set(sound, "bed_db", held(level, -60, -6));
        json::set(sound, "bed", std::move(tones));
        return sound;
    }

    // One theme or pattern as the settings say it, or nothing when it is as it would be anyway.
    static Json row(bool on, std::uint64_t weight, bool only, Json o = json::object()) {
        if (!on) {
            json::set(o, "on", json::boolean(false));
        } else if (weight != 1 && !(only && !weight)) {
            json::set(o, "weight", whole_number(std::min<std::uint64_t>(weight, UINT32_MAX)));
        }
        if (on && only) json::set(o, "only", json::boolean(true));
        return o;
    }
    static void add(Json& all, const string& name, Json said) {
        if (!said.members.empty()) all.members.emplace_back(name, std::move(said));
    }

    Json themes_of(const Json& p, const string& who) {
        const auto& rows = list(p, "enabled_theme");
        bool playing = false;
        Strings pins;
        for (const Json& r : rows) {
            const string theme = text_in(r, "theme_name");
            if (!has(at(s_, "theme_map"), theme)) continue;
            playing |= count(r, "random_weight") > 0;
            if (flag(r, "pinned")) pins.push_back(theme);
        }
        if (pins.size() == 1) lost_.push_back(who + " kept the theme \"" + pins[0] + "\" on screen beside the others. Now it plays alone.");
        Json out = json::object();
        for (const Place& place : places_) {
            std::uint64_t weight = 0;
            bool only = false;
            for (const Json& r : rows) {
                if (text_in(r, "theme_name") != place.old) continue;
                weight = count(r, "random_weight");
                only = flag(r, "pinned");
            }
            // With nothing turned on, the old player turned on everything.
            if (!playing && pins.empty()) weight = 1;
            add(out, place.folder, row(weight > 0 || only, weight, only, place.settings));
        }
        return out;
    }

    Json patterns_of(const Json& p, const string& who) {
        Json out = json::object();
        const auto& rows = list(p, "visual_type");
        const auto& custom = list(p, "custom_visual_pattern");
        const bool playing = std::any_of(rows.begin(), rows.end(), [](const Json& r) { return count(r, "random_weight") > 0 || flag(r, "pinned"); }) ||
                             std::any_of(custom.begin(), custom.end(), [](const Json& r) { return flag(r, "enabled") && flag(r, "pinned"); });
        Strings had;
        bool all_on = true;
        for (const char* old : {"accelerate", "slow_flash", "sub_text", "flash_text", "parallel", "super_parallel", "animation", "super_fast"}) {
            std::uint64_t weight = playing ? 0 : 1;
            bool only = false;
            for (const Json& r : rows) {
                if (!playing || text_in(r, "type") != old) continue;
                weight = count(r, "random_weight");
                only = flag(r, "pinned");
            }
            const bool on = weight > 0 || only;
            all_on &= on;
            const string name = old == string_view("parallel") && contains(builtins_, "simple") ? "simple" : old;
            if (!contains(builtins_, name)) {
                if (on) lost_.push_back(who + " used the pattern \"" + old + "\", which this version does not have.");
                continue;
            }
            had.push_back(name);
            add(out, name, row(on, weight, only));
        }
        // Somebody who chose among the old patterns did not choose the new ones.
        if (!all_on) {
            for (const string_view name : builtins_) {
                if (!contains(had, name)) add(out, string(name), row(false, 0, false));
            }
        }
        Strings mine;
        for (const Json& r : custom) {
            const string title = text_in(r, "name");
            const auto path = tidy(text_in(r, "file"));
            if (!path) {
                lost_.push_back(who + " used the pattern \"" + title + "\" from outside the session's folder.");
                continue;
            }
            if (kind_of(*path) != Kind::Pattern) {
                lost_.push_back(who + " used the pattern \"" + title + "\" from \"" + *path + "\". Rename that file so it ends in .pattern and it plays again.");
                continue;
            }
            const string name = path->substr(0, path->size() - PATTERN.size());
            if (contains(mine, name)) {
                lost_.push_back(who + " used the file \"" + *path + "\" for two patterns. It is one pattern now, with the first one's settings.");
                continue;
            }
            const bool on = flag(r, "enabled");
            add(out, name, row(on, count(r, "random_weight"), on && flag(r, "pinned")));
            mine.push_back(name);
        }
        // Every pattern file in the folder plays now, so those of the other programs are turned off here.
        each(at(s_, "program_map"), [&](const string&, const Json& other) {
            for (const Json& r : list(other, "custom_visual_pattern")) {
                const string path = tidy(text_in(r, "file")).value_or("");
                if (kind_of(path) != Kind::Pattern) continue;
                const string name = path.substr(0, path.size() - PATTERN.size());
                if (contains(mine, name)) continue;
                add(out, name, row(false, 0, false));
                mine.push_back(name);
            }
        });
        return out;
    }

    // A file name for a program that no other has: Windows refuses some characters, and ignores case.
    static string free_name(string_view program, Strings& taken) {
        while (!program.empty() && static_cast<unsigned char>(program.front()) <= ' ') program.remove_prefix(1);
        while (!program.empty() && static_cast<unsigned char>(program.back()) <= ' ') program.remove_suffix(1);
        string name(program.empty() ? "program" : program);
        for (char& c : name) {
            if (static_cast<unsigned char>(c) < ' ' || string_view("<>:\"/\\|?*.").find(c) != string_view::npos) c = '_';
        }
        // Names of devices, which Windows does not give to files.
        for (const char* device : {"con", "prn", "aux", "nul", "com", "lpt"}) {
            const string_view stem = string_view(name).substr(0, 3);
            if (same_name(stem, device) && (name.size() == 3 || (name.size() == 4 && name[3] >= '0' && name[3] <= '9'))) name = "program " + name;
        }
        string tried = name;
        for (int n = 2; std::any_of(taken.begin(), taken.end(), [&](const string& t) { return same_name(t, tried); }); ++n) tried = name + "-" + std::to_string(n);
        taken.push_back(tried);
        return tried;
    }

    const Json& s_;
    std::span<const string_view> builtins_;
    Converted out_;
    Strings& lost_ = out_.lost;
    std::vector<Made> words_;
    std::vector<Place> places_;
};

}  // namespace

std::optional<Converted> convert(string_view session, std::span<const string_view> builtins, string& why) {
    core::Misread bad;
    const auto s = core::read_json(session, bad);
    if (!s) {
        why = "The session cannot be read: " + bad.why + ", at byte " + std::to_string(bad.at) + ".";
        return {};
    }
    if (text_in(*s, "format") != "trance-session") {
        why = "This is not a session saved by trance: its \"format\" is not \"trance-session\".";
        return {};
    }
    if (count(*s, "format_version") > 1) {
        why = "This session comes from a newer version of trance than this can read.";
        return {};
    }
    return Conversion(*s, builtins).run();
}

}  // namespace show
