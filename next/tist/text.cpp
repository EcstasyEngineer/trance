#include "tist/text.h"

#include <algorithm>

#include "core/codec.h"
#include "wire/wire.h"

namespace tist {

namespace {

string plain(const Json& v) { return v.kind == Json::Kind::Text ? v.text : core::write(v); }

string spaces(std::size_t n) { return string(n, ' '); }

void push_table(string& out, const Rows& rows) {
    std::size_t widest = 0;
    for (const auto& row : rows) {
        if (row.first.size() <= 36) widest = std::max(widest, row.first.size());
    }
    for (const auto& [name, about] : rows) {
        out += name;
        if (!about.empty()) out += spaces(std::max(widest, name.size()) - name.size() + 2) + about;
        out += '\n';
    }
}

void flatten(const string& path, const Json& value, Rows& rows) {
    if (value.members.empty()) {
        rows.emplace_back(path, plain(value));
        return;
    }
    for (const auto& m : value.members) flatten(path + "." + m.first, m.second, rows);
}

string input_text(const core::Dial& d) {
    string out = amount(d.now, d.time);
    if (d.now != d.goal) out += ", on its way to " + amount(d.goal, d.time);
    out += "  (" + amount(d.low, d.time) + " to " + amount(d.high, d.time);
    if (d.goal != d.start) out += "; " + amount(d.start, d.time) + " if left alone";
    return out + ")";
}

// What is unusual about a theme or a pattern, or the value of an input, in a few letters.
string mark(const Sight& s, string_view group, const string& name) {
    const Json& inner = inside(inside(schema(), group), "");
    const Json* all = part(s.show, group);
    const Json* it = all ? part(*all, name) : nullptr;
    if (!it) return kind(inner) == "object" ? "" : " (not set)";
    if (it->kind != Json::Kind::Object) return " " + plain(*it);
    const Json usual = defaults(inner);
    Strings odd;
    for (const auto& [key, value] : it->members) {
        const Json* same = part(usual, key);
        if (same && core::write(*same) == core::write(value)) continue;
        if (value.kind == Json::Kind::True) {
            odd.push_back(key);
        } else if (value.kind == Json::Kind::False) {
            odd.push_back(key == "on" ? "off" : "not " + key);
        } else {
            odd.push_back(key + " " + plain(value));
        }
    }
    return odd.empty() ? "" : " (" + join(odd, ", ") + ")";
}

string takes(const Json& schema) {
    const string_view k = kind(schema);
    if (k == "boolean") return "true or false";
    if (k == "integer") return "a whole number" + from_to(schema);
    if (k == "number") return "a number" + from_to(schema);
    if (k == "array") {
        const Json* items = part(schema, "items");
        if (!items || kind(*items) == "string") return "a list of text";
        const Json* properties = part(*items, "properties");
        return "a list of " + join(properties ? keys_of(*properties) : Strings{}, ", ");
    }
    const Json* choices = part(schema, "enum");
    if (!choices) return "text";
    Strings all;
    for (const Json& c : choices->items) all.push_back(c.text);
    return join(all, ", ");
}

void describe(const string& path, const Json& schema, const Json& usual, Rows& rows) {
    const string said(about(schema));
    if (kind(schema) != "object") {
        rows.emplace_back(path, takes(schema) + "; " + plain(usual) + (said.empty() ? "" : ". " + said));
        return;
    }
    if (!said.empty()) rows.emplace_back(path, said);
    if (is_names(schema)) {
        const Json& inner = inside(schema, "");
        describe(path + ".NAME", inner, defaults(inner), rows);
    } else if (const Json* properties = part(schema, "properties")) {
        for (const auto& m : properties->members) {
            const Json* value = part(usual, m.first);
            describe(path + "." + m.first, m.second, value ? *value : Json{}, rows);
        }
    }
}

// What a setting is in a show with no file.
Json usual_at(const Strings& path, const Json& schema) {
    static const Json none = Sight(core::Show{}, {}).show;
    const Json* here = &none;
    for (const string& step : path) {
        here = part(*here, step);
        if (!here) return defaults(schema);
    }
    return *here;
}

// `play` takes the text of a pattern from a program. Here that text comes from somewhere.
constexpr string_view PLAY_HERE = "Hold one pattern on screen, by name or from a file. With nothing after it, back to the show's own choice.";

}  // namespace

// The first are what a player can be asked, as core/message.h has them, in the words that programs get too.
const Rows& commands() {
    static const Rows all{
        {"look", "Every setting as it is now, and what is on screen."},
        {"save", "Write the changes into the file."},
        {"reset", "Drop every change since the file."},
        {"play [PATTERN|FILE]", "Play the pattern in this text until something else is asked for. Empty goes back to the show's own choice."},
        {"next [THEME]", "Bring in the next theme, as soon as it is loaded; with a name that one, even if it is off."},
        {"see [FILE.png]", "Write the picture on screen to a PNG file."},
        {"open FOLDER", "Switch to another folder."},
        {"read PATTERN", "The text of a pattern by name, one that came with trance or from the folder."},
        {"quit", "End the player."},
        {"drone [NAME]", "Choose one of the eight drones, or say which one plays."},
        {"-", "Do each line that comes in on standard input, as it comes, for scripts. # starts a comment."},
        {"prompt", "Ask what to do, line by line, with completion on Tab."},
        {"at COMPUTER", "Talk to the player on another computer. Goes first: at living-room fps 90."},
        {"pair COMPUTER CODE", "Get to know another computer, once. trance shows the code there, under Remote control."},
        {"player NUMBER|FOLDER", "Which player to talk to, by its number or part of its folder, when several run. Goes first."},
        {"check FOLDER|FILE", "Everything wrong with a show or a pattern file, without playing it."},
        {"import OLD.json [FOLDER]", "Turn a session of the old version into a show, beside it or in another folder. Never replaces a file."},
        {"guide", "How to write a pattern, with examples."},
        {"help [SETTING]", "This, or about one setting. help settings lists them all."},
        {"mcp", "Serve an agent over standard input and output, as an MCP server with three tools."},
    };
    return all;
}

const Rows EXAMPLES{
    {"fps 90", "change a setting"},
    {"fps", "show it"},
    {"fps null", "go back to what the file says"},
    {"inputs.depth 0.8 over 10s", "steer the playing pattern, taking ten seconds; any number can glide"},
    {"theme_change chance", "themes change by time, by chance or not at all: time, chance, off"},
    {"theme_seconds 45", "how long a theme stays, when they change by time"},
    {"themes.coast.on false", "names from the show may hold spaces, dots and slashes"},
    {"spiral.a FF96C8", "a colour; most shells take a # for a comment, so leave it out"},
    {"words.say let go / drift down", "a list, with \" / \" between one and the next"},
    {"sound.bed hz 200 binaural 4 / hz 136 pulse 5", "a list of things that have settings of their own"},
};

string look_text(const Sight& s) {
    string out = status_text(s) + "\n";
    Rows rows;
    for (const auto& [key, value] : s.show.members) {
        if (!is_names(inside(schema(), key))) flatten(key, value, rows);
    }
    // A drone with a name needs no list of its tones.
    if (const string_view drone = s.drone(); !drone.empty()) {
        for (auto& row : rows) {
            if (row.first == "sound.bed") row = {"drone", string(drone)};
        }
    }
    push_table(out, rows);
    for (const auto& m : s.show.members) {
        const string& key = m.first;
        if (key == "inputs" || !is_names(inside(schema(), key))) continue;
        const Strings names = s.names(key);
        Strings shown;
        for (const string& name : names) {
            if (shown.size() == MANY) break;
            shown.push_back(name + mark(s, key, name));
        }
        if (names.size() > MANY) shown.push_back("and " + std::to_string(names.size() - MANY) + " more, which " + key + " alone lists");
        out += "\n" + key + ": " + (shown.empty() ? "none" : join(shown, ", "));
    }
    return out + "\n";
}

string status_text(const Sight& s) {
    const core::Now& n = s.now;
    string out = n.folder;
    std::replace(out.begin(), out.end(), '/', '\\');
    out += "\nplaying   " + (n.pattern.empty() ? "nothing" : n.pattern);
    if (!n.themes.empty()) out += ", with " + join(n.themes, " and ");
    out += "\n";
    if (n.loading) out += "loading   the next theme\n";
    if (!n.headset.empty()) out += "headset   " + n.headset + "\n";
    if (n.late > 0) out += "late      " + std::to_string(n.late) + " frames since the start\n";
    if (s.hidden()) out += "hidden    nothing is seen or heard; screen null shows it as the show's file says\n";
    if (n.held) out += "held      this pattern stays on until play alone gives the choice back to the show\n";
    if (n.changed) out += "unsaved   there are changes: save keeps them, reset drops them\n";
    for (std::size_t i = 0; i < n.notes.size(); ++i) {
        if (i == MANY) {
            out += "problem   and " + std::to_string(n.notes.size() - MANY) + " more\n";
            break;
        }
        out += "problem   " + note_text(n.notes[i]) + "\n";
    }
    if (!n.inputs.empty()) {
        const core::Dial& d = n.inputs[0];
        out += "\nSteer it, as in: inputs." + d.name + " " + amount((d.low + d.high) / 2.0f, d.time) + " over 10s\n";
        push_table(out, input_rows(s));
    }
    return out;
}

Rows input_rows(const Sight& s) {
    Rows rows;
    for (const core::Dial& d : s.now.inputs) rows.emplace_back("inputs." + d.name, input_text(d));
    return rows;
}

string setting_text(const Sight& s, const Place& p) {
    Rows rows;
    const bool inputs = p.path[0] == "inputs";
    if (p.path.size() == 1 && is_names(*p.schema)) {
        for (const string& name : s.names(p.path[0])) {
            const core::Dial* d = inputs ? s.input(name) : nullptr;
            string said = d ? input_text(*d) : string(trimmed(mark(s, p.path[0], name)));
            if (inputs && !d) said += "  (the playing pattern does not read it)";
            rows.emplace_back(p.path[0] + "." + name, said);
        }
        if (rows.empty()) return p.path[0] + ": none\n";
    } else if (const core::Dial* d = inputs && p.path.size() == 2 ? s.input(p.path[1]) : nullptr) {
        rows.emplace_back(dotted(p.path), input_text(*d));
    } else {
        flatten(dotted(p.path), s.at(p), rows);
    }
    string out;
    push_table(out, rows);
    return out;
}

string help_text(const Place* place) {
    string out;
    Rows rows;
    if (place) {
        describe(dotted(place->path), *place->schema, usual_at(place->path, *place->schema), rows);
        push_table(out, rows);
        return out;
    }
    out = "tist steers trance while it plays. Alone it opens the menus; with words after it, it does what they say. Start here:\n\n";
    push_table(out, {{"open FOLDER", "play a folder of pictures, starting the player if need be"}, {"look", "what is on, and what can be steered"}});
    out += "\nThen name a setting:\n\n";
    push_table(out, EXAMPLES);
    out += "\n";
    rows = commands();
    for (auto& row : rows) {
        if (row.first.starts_with("play ")) row.second = PLAY_HERE;
    }
    push_table(out, rows);
    out += "\n--json at the start answers in JSON.\n";
    out += "The exit status is 0 when it worked, 1 when something was refused or is wrong, 2 when no player runs.\n";
    return out;
}

string settings_text() {
    string out = "What each takes; what it is when nothing is said; what it does.\n\n";
    Rows rows;
    for (const auto& m : part(schema(), "properties")->members) describe(m.first, m.second, usual_at({m.first}, {}), rows);
    push_table(out, rows);
    return out;
}

Strings complete(const Sight& s, string_view line) {
    Strings ways;
    // Those of `all` that begin with what is typed after `head`.
    const auto go_on = [&](const string& head, const Strings& all, string_view typed) {
        for (const string& one : all) {
            if (one.starts_with(typed)) ways.push_back(head + one);
        }
    };
    for (const char* word : {"play ", "read "}) {
        if (!line.starts_with(word)) continue;
        go_on(word, s.now.found_patterns, line.substr(5));
        return ways;
    }
    if (line.starts_with("drone ")) {
        Strings all;
        for (const core::Drone& d : core::DRONES) all.emplace_back(d.name);
        go_on("drone ", all, line.substr(6));
        return ways;
    }
    if (line.starts_with("help ")) {
        go_on("help ", complete(s, line.substr(5)), "");
        return ways;
    }
    const auto place = [&](string_view text) -> std::optional<Place> {
        try {
            return s.place(text);
        } catch (const Trouble&) {
            return {};
        }
    };
    // A value.
    if (line.find(' ') != line.npos) {
        if (const auto p = place(line); p && (!p->rest.empty() || line.ends_with(' '))) {
            Strings values;
            if (kind(*p->schema) == "boolean") values = {"true", "false"};
            if (const Json* choices = part(*p->schema, "enum")) {
                for (const Json& c : choices->items) values.push_back(c.text);
            }
            go_on(string(line.substr(0, line.size() - p->rest.size())), values, p->rest);
            return ways;
        }
    }
    // Something inside the longest place before a dot.
    for (std::size_t i = line.size(); i-- > 0;) {
        if (line[i] != '.') continue;
        const auto p = place(line.substr(0, i));
        if (!p || !p->rest.empty()) continue;
        const Json* properties = part(*p->schema, "properties");
        const Strings inner = is_names(*p->schema) ? s.names(p->path[0]) : properties ? keys_of(*properties) : Strings{};
        go_on(string(line.substr(0, i + 1)), inner, line.substr(i + 1));
        if (!ways.empty()) return ways;
    }
    for (const auto& m : s.show.members) {
        // Nobody stops at the name of a group.
        if (m.first.starts_with(line)) ways.push_back(m.first + (kind(inside(schema(), m.first)) == "object" ? "." : ""));
    }
    for (const auto& c : commands()) go_on("", {c.first.substr(0, stop(c.first))}, line);
    return ways;
}

string common(const Strings& ways) {
    if (ways.empty()) return "";
    string_view all = ways[0];
    for (const string& w : ways) {
        std::size_t k = 0;
        while (k < all.size() && k < w.size() && w[k] == all[k]) ++k;
        all = all.substr(0, k);
    }
    // Not in the middle of a character.
    std::size_t n = all.size();
    while (n > 0 && n < ways[0].size() && (ways[0][n] & 0xC0) == 0x80) --n;
    return ways[0].substr(0, n);
}

string note_text(const core::Note& n) {
    string out = n.file.empty() ? "" : n.file + (n.line ? ":" : ": ");
    if (n.line) out += std::to_string(n.line) + ":" + std::to_string(n.col) + ": ";
    return out + n.text;
}

string note_in(const core::Note& n, string_view source) {
    string out = note_text(n);
    if (n.line == 0) return out;
    for (std::uint64_t i = 1; i < n.line; ++i) {
        const std::size_t end = source.find('\n');
        // The end of the last line begins no other.
        if (end == source.npos || end + 1 == source.size()) return out;
        source.remove_prefix(end + 1);
    }
    string line(source.substr(0, source.find('\n')));
    if (line.ends_with('\r')) line.pop_back();
    const std::size_t at = std::min<std::size_t>(n.col > 0 ? n.col - 1 : 0, line.size());
    const auto before = std::count_if(line.begin(), line.begin() + static_cast<std::ptrdiff_t>(at), [](char c) { return (c & 0xC0) != 0x80; });
    std::replace(line.begin(), line.end(), '\t', ' ');
    // A place inside a character is where that begins.
    const bool within = at < line.size() && (line[at] & 0xC0) == 0x80;
    return out + "\n  " + line + "\n  " + spaces(static_cast<std::size_t>(before) - (within ? 1 : 0)) + "^";
}

}  // namespace tist
