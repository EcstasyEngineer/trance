#include "tist/commands.h"

#include <algorithm>

#include "core/codec.h"
#include "json/json.h"
#include "tist/computers.h"
#include "tist/files.h"
#include "wire/wire.h"

namespace tist {

namespace {

constexpr std::size_t LONGEST_INPUT = 4194304;

string in_json(const core::Reply& reply) { return core::write(reply) + "\n"; }

string or_newline(string text) {
    if (!text.ends_with('\n')) text += '\n';
    return text;
}

Strings drones() {
    Strings all;
    for (const core::Drone& d : core::DRONES) all.emplace_back(d.name);
    return all;
}

// Holds one pattern on screen: one the show has, by name, or one in a file.
string play(Player& player, const string& what, bool json) {
    const Sight s = sight(player);
    string from, source;
    if (contains(s.now.found_patterns, what)) {
        source = source_of(player, s, what);
    } else if (exists(what) || what.ends_with(".pattern")) {
        from = what;
        source = read_text(what);
    } else {
        throw unknown({"patterns"}, what, s.now.found_patterns);
    }
    hold(player, source, from);
    return json ? in_json(core::reply::Ok{}) : status_text(sight(player));
}

// Chooses a drone by name, which fills in its tones, or says which one plays.
string drone(Player& player, const string& name, bool json) {
    if (!name.empty()) {
        const Sight s = sight(player);
        change(player, s, drone_patch(name), {});
    }
    const string here(sight(player).drone());
    if (json) return core::write(here.empty() ? Json{} : text(here)) + "\n";
    return "drone  " + (here.empty() ? "your own, or none; sound.bed has its tones" : here) + "\n" + (name.empty() ? "there are " + join(drones(), ", ") + "\n" : "");
}

// The request a first word stands for, if it is one.
std::optional<core::Request> request_of(string_view word, const string& rest) {
    if (word == "play") return core::ask::Play{};
    if (word == "see") return core::ask::See{whole_path(rest.empty() ? "trance.png" : rest)};
    if (word == "open") {
        if (rest.empty()) fail("open needs a folder: open C:\\shows\\sea");
        return core::ask::Open{whole_path(rest)};
    }
    std::optional<core::Request> request;
    if (word == "look") request = core::ask::Look{};
    if (word == "save") request = core::ask::Save{};
    if (word == "reset") request = core::ask::Reset{};
    if (word == "next") request = core::ask::Next{};
    if (word == "quit") request = core::ask::Quit{};
    if (request && !rest.empty()) fail(string(word) + " takes nothing after it");
    return request;
}

Strings paths_from(string_view word, string_view path, bool folders) {
    const std::size_t cut = path.find_last_of("\\/") + 1;
    const string start = lower(path.substr(cut));
    Strings ways;
    for (const Entry& e : list_folder(cut == 0 ? "." : string(path.substr(0, cut)))) {
        if (!lower(e.name).starts_with(start) || (folders && !e.folder)) continue;
        ways.push_back(string(word) + string(path.substr(0, cut)) + e.name + (e.folder ? "\\" : ""));
    }
    return ways;
}

// Completion at the prompt: files after a word that takes one, otherwise what the show has. It works with no player too.
Strings ways_on(Player& player, const string& so_far) {
    const auto there = [&]() -> std::optional<Sight> {
        try {
            return sight(player);
        } catch (const Trouble&) {
            return {};
        }
    };
    for (string_view word : {"open ", "check ", "see ", "import ", "play "}) {
        if (!so_far.starts_with(word)) continue;
        Strings ways = paths_from(word, string_view(so_far).substr(word.size()), word == "open ");
        if (word != "play ") return ways;
        if (const auto s = there()) {
            for (string& w : complete(*s, so_far)) ways.push_back(std::move(w));
        }
        return ways;
    }
    return complete(there().value_or(blank()), so_far);
}

// A run of lines, which may turn to another player on the way.
class Talk {
public:
    Talk(Target who, bool json) : who_(std::move(who)), player_(Player::to(who_)), json_(json) {}

    Player& player() { return *player_; }

    int take(string_view line) {
        Strings words = split_words(line);
        const bool named = !words.empty() && (words[0] == "player" || words[0] == "at");
        try {
            const Target before = who_;
            take_target(words, who_);
            if (who_ != before) player_ = Player::to(who_);
        } catch (const Trouble& t) {
            complain(t.why);
            return 1;
        }
        if (words.empty()) return 0;
        return run(*player_, words, named ? join(words, " ") : string(line), json_);
    }

    bool unsaved() {
        try {
            return sight(*player_).now.changed;
        } catch (const Trouble&) {
            return false;
        }
    }

private:
    Target who_;
    std::unique_ptr<Player> player_;
    bool json_;
};

}  // namespace

void take_target(Strings& words, Target& who) {
    if (words.empty() || (words[0] != "player" && words[0] != "at")) return;
    const bool far_away = words[0] == "at";
    if (words.size() < 2) fail(far_away ? "at needs the name of a computer you have paired with" : "player needs a number or part of a folder, as look lists them when several run");
    who = far_away ? target_at(words[1]) : Target{words[1], {}, {}};
    words.erase(words.begin(), words.begin() + 2);
}

Strings split_words(string_view line) {
    Strings words;
    for (std::size_t at = 0; at < line.size();) {
        if (line[at] == ' ') {
            ++at;
            continue;
        }
        if (line[at] == '"') {
            const std::size_t end = line.find('"', at + 1);
            if (end != line.npos && (end + 1 == line.size() || line[end + 1] == ' ')) {
                words.emplace_back(line.substr(at + 1, end - at - 1));
                at = end + 1;
                continue;
            }
        }
        const std::size_t end = std::min(line.find(' ', at), line.size());
        words.emplace_back(line.substr(at, end - at));
        at = end;
    }
    return words;
}

int run(Player& player, const Strings& words, string_view line, bool json) {
    try {
        const Done done = obey(player, words, line, json);
        say(done.text);
        return done.well ? 0 : 1;
    } catch (const Trouble& t) {
        if (json) {
            say(in_json(core::reply::Error{{.text = t.why}}));
        } else {
            complain(t.why);
        }
        return t.nobody ? 2 : 1;
    }
}

Done obey(Player& player, const Strings& words, string_view line, bool json) {
    const string word = words[0] == "--help" || words[0] == "-h" || words[0] == "/?" ? "help" : words[0];
    const string rest = join(Strings(words.begin() + 1, words.end()), " ");
    if (word == "help") {
        if (rest == "settings") return {settings_text()};
        if (rest.empty()) return {help_text(nullptr)};
        const Place p = blank().place(rest);
        return {help_text(&p)};
    }
    if (word == "guide") return {string(GUIDE)};
    if (word == "mcp") fail("mcp is for agents, and has to be the only thing on the command line");
    if (word == "pair") return {pair_in(book(), Strings(words.begin() + 1, words.end()))};
    if (word == "import") return {import(Strings(words.begin() + 1, words.end()))};
    if (word == "check") {
        if (rest.empty()) fail("check needs a folder or a pattern file: check C:\\shows\\sea");
        const auto notes = check(rest);
        string out;
        if (json) {
            std::vector<Json> all;
            for (const core::Note& n : notes) {
                all.push_back(object({{"file", text(n.file)}, {"line", whole_number(n.line)}, {"col", whole_number(n.col)}, {"text", text(n.text)}}));
            }
            return {core::write(list(std::move(all))) + "\n", notes.empty()};
        }
        if (notes.empty()) return {"nothing is wrong with " + rest + "\n"};
        for (const core::Note& n : notes) out += note_text(n) + "\n";
        return {out + std::to_string(notes.size()) + (notes.size() == 1 ? " problem\n" : " problems\n"), false};
    }
    if (word == "read") {
        const string source = source_of(player, sight(player), rest);
        return {json ? in_json(core::reply::Source{source}) : or_newline(source)};
    }
    if (word == "drone") return {drone(player, rest, json)};
    if (word == "next" && !rest.empty()) {
        bring(player, rest);
        return {json ? in_json(core::reply::Ok{}) : rest + " comes next, as soon as it is loaded\n"};
    }
    if (word == "play" && !rest.empty()) return {play(player, rest, json)};
    if (const auto request = request_of(word, rest)) return {ask_for(player, *request, json)};

    Sight s = sight(player);
    const Place p = s.place(line);
    Strings notes;
    if (!p.rest.empty()) {
        const string_view k = kind(*p.schema);
        std::pair<string, std::optional<float>> said{p.rest, {}};
        if (k == "number" || k == "integer") said = glide(p.rest);
        const Json wanted = patch(p.path, p.value(s.bare(p, said.first)));
        notes = s.check(wanted);
        change(player, s, wanted, said.second);
        s = sight(player);
    } else if (!p.note.empty()) {
        notes.push_back(p.note);
    }
    if (json) return {core::write(s.at(p)) + "\n"};
    string out = setting_text(s, p);
    for (const string& note : notes) out += "note: " + note + "\n";
    return {out};
}

Sight blank() {
    core::Now now;
    now.found_themes = now.found_patterns = {"NAME"};
    now.inputs = {{"NAME", 0, 1, 0, 0, 0, false}};
    return {core::Show{}, now};
}

string source_of(Player& player, const Sight& s, string_view name) {
    if (name.empty()) fail("read needs a pattern; there is " + join(s.now.found_patterns, ", "));
    if (!contains(s.now.found_patterns, name)) throw unknown({"patterns"}, name, s.now.found_patterns);
    core::Reply reply = player.ask(core::ask::Read{string(name)});
    if (const auto* e = std::get_if<core::reply::Error>(&reply)) fail(note_text(e->why));
    auto* source = std::get_if<core::reply::Source>(&reply);
    if (!source) fail("the player did not say what is in " + string(name));
    return std::move(source->text);
}

Json drone_patch(string_view name) {
    for (const core::Drone& d : core::DRONES) {
        if (d.name != name) continue;
        core::Show with;
        with.sound.bed = core::tones_of(d);
        return patch({"sound", "bed"}, *part(*part(Sight(with, {}).show, "sound"), "bed"));
    }
    const string near_one = nearest(name, drones());
    fail("no drone is called " + string(name) + (near_one.empty() ? "; there are " + join(drones(), ", ") : "; did you mean " + near_one + "?"));
}

void hold(Player& player, string_view source, string_view file) {
    const core::Reply reply = player.ask(core::ask::Play{string(source)});
    if (const auto* e = std::get_if<core::reply::Error>(&reply)) {
        core::Note why = e->why;
        if (why.file.empty()) why.file = file;
        fail(note_in(why, source));
    }
}

string ask_for(Player& player, const core::Request& request, bool json) {
    const auto* open = std::get_if<core::ask::Open>(&request);
    const auto* see = std::get_if<core::ask::See>(&request);
    if (open && !exists(open->folder)) fail("there is no " + open->folder);
    // From another computer the picture itself comes, and is written here.
    if (see && player.remote()) {
        const auto png = picture(player, wire::LARGEST_PICTURE);
        string why;
        if (!write_file(see->path, {reinterpret_cast<const char*>(png.data()), png.size()}, why)) fail("cannot write " + see->path + ": " + why);
        return json ? in_json(core::reply::Ok{}) : see->path + "\n";
    }
    core::Reply reply = core::reply::Ok{};
    try {
        reply = player.ask(request);
    } catch (const Trouble& t) {
        if (!t.nobody || !open) throw;
        start_player(open->folder);
    }
    if (const auto* e = std::get_if<core::reply::Error>(&reply)) fail(note_text(e->why));
    if (json) return in_json(reply);
    if (const auto* look = std::get_if<core::reply::Look>(&reply)) return look_text({look->show, look->now});
    if (open) return status_text(sight(player));
    if (see) return see->path + "\n";
    if (std::holds_alternative<core::ask::Play>(request)) return "back to the show's own patterns\n";
    if (std::holds_alternative<core::ask::Next>(request)) return "the next theme comes as soon as it is loaded\n";
    if (std::holds_alternative<core::ask::Save>(request)) return "saved\n";
    if (std::holds_alternative<core::ask::Reset>(request)) return "back to the file\n";
    if (std::holds_alternative<core::ask::Quit>(request)) return "the player quit\n";
    return "";
}

int converse(Target who, bool json) {
    Talk talk(std::move(who), json);
    try {
        say(status_text(sight(talk.player())));
    } catch (const Trouble& t) {
        say(t.why + "\n");
    }
    say("\nTab completes, help explains, exit leaves this and lets the show go on.\n");
    bool warned = false;
    for (;;) {
        const auto line = read_line("> ", [&](const string& so_far) { return ways_on(talk.player(), so_far); });
        if (!line || *line == "exit") return 0;
        // People type quit to leave a prompt. It ends the show, so ask when that would lose something.
        if (*line == "quit" && !warned && talk.unsaved()) {
            warned = true;
            say("There are unsaved changes. save keeps them; quit again ends the player without them; exit only leaves this.\n");
            continue;
        }
        warned = false;
        talk.take(*line);
    }
}

int follow(Target who, bool json) {
    Talk talk(std::move(who), json);
    int worst = 0;
    string received;
    for (;;) {
        const bool more = read_in(received);
        // The last line may lack its newline.
        if (!more && !received.empty()) received += '\n';
        std::size_t from = 0;
        for (std::size_t end; (end = received.find('\n', from)) != received.npos; from = end + 1) {
            string_view line = trimmed(string_view(received).substr(from, end - from));
            // Windows programs like to begin with a mark.
            if (line.starts_with("\xEF\xBB\xBF")) line.remove_prefix(3);
            if (!line.empty() && !line.starts_with('#')) worst = std::max(worst, talk.take(line));
        }
        received.erase(0, from);
        if (!more || received.size() > LONGEST_INPUT) return worst;
    }
}

}  // namespace tist
