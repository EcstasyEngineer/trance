// Lines, values and texts, without a player.
#include "core/codec.h"
#include "json/json.h"
#include "lang/lang.h"
#include "tist/convert.h"
#include "tist/mcp.h"
#include "tist/tests.h"

using namespace tist;

namespace {

Sight a_show() {
    core::Show s;
    s.fps = 90;
    s.themes = {{"coast/night 2.5", {.on = false, .weight = 3}}, {"sea.on", {}}};
    s.inputs = {{"depth", 0.5f}};
    core::Now n;
    n.folder = "C:\\shows\\sea";
    n.pattern = "drift";
    n.themes = {"coast"};
    n.found_themes = {"coast", "coast/night 2.5", "sea", "sea.on"};
    n.found_patterns = {"drift", "drift two"};
    n.held = n.changed = true;
    n.inputs = {{"depth", 0, 0.9f, 0.4f, 0.25f, 0.5f, false}, {"speed", 0, 8, 3, 3, 3, false}, {"stay", 0.1f, 2, 0.5f, 0.5f, 0.5f, true}};
    n.notes = {{"clash.pattern", 3, 9, "expected f"}};
    return {s, n};
}

template <class F>
string tried(F&& f) {
    try {
        return f();
    } catch (const Trouble& t) {
        return t.why;
    }
}
string where(string_view line) {
    return tried([&] {
        const Place p = a_show().place(line);
        return join(p.path, "|") + " <- " + p.rest;
    });
}
string patched(string_view line) {
    return tried([&] {
        const Place p = a_show().place(line);
        return core::write(patch(p.path, p.value(p.rest)));
    });
}
Json json_of(string_view text) {
    core::Misread why;
    const auto v = core::read_json(text, why);
    CHECK(v);
    return v.value_or(Json{});
}
string checked(string_view json) {
    try {
        return join(a_show().check(json_of(json)), "|");
    } catch (const Trouble& t) {
        return "refused: " + t.why;
    }
}
core::Show show_of(const string& text) {
    core::Misread why;
    const auto s = core::read_show(text, why);
    CHECK(s);
    return s.value_or(core::Show{});
}
const core::Theme* theme(const core::Show& s, string_view name) {
    for (const auto& t : s.themes) {
        if (t.first == name) return &t.second;
    }
    return nullptr;
}
const core::PatternChoice* pattern(const core::Show& s, string_view name) {
    for (const auto& p : s.patterns) {
        if (p.first == name) return &p.second;
    }
    return nullptr;
}

}  // namespace

TEST("a path finds its setting, with any name the show has") {
    CHECK(where("fps 60") == "fps <- 60" && where("sound.bed_db") == "sound|bed_db <- ");
    CHECK(where("themes.coast.on false") == "themes|coast|on <- false" && where("themes.coast/night 2.5.on true") == "themes|coast/night 2.5|on <- true");
    CHECK(where("themes.coast/night 2.5") == "themes|coast/night 2.5 <- " && where("themes.coast/night 2.5 null") == "themes|coast/night 2.5 <- null");
    CHECK(where("patterns.drift two.weight 4") == "patterns|drift two|weight <- 4" && where("inputs.depth 0.7") == "inputs|depth <- 0.7");
    // A theme called `sea.on` exists, and so does `sea`. Quotes say which is meant.
    CHECK(where("themes.sea.on.on false") == "themes|sea.on|on <- false" && where("themes.\"sea\".on false") == "themes|sea|on <- false");
}

TEST("a wrong path names the nearest right one") {
    const std::map<string, string> all{
        {"fsp 60", "no setting or command is called fsp; did you mean fps?"},
        {"depth 1", "no setting or command is called depth; did you mean inputs.depth?"},
        {"coast.on false", "no setting or command is called coast; did you mean themes.coast?"},
        {"loko", "no setting or command is called loko; did you mean look?"},
        {"qqqqqqqq", "no setting or command is called qqqqqqqq; help lists them all"},
        {"sound.bed_bd 1", "nothing in sound is called bed_bd; did you mean bed_db?"},
        {"themes.cost.on false", "nothing in themes is called cost; did you mean coast?"},
        {"themes.night 2.5.on false", "nothing in themes is called night 2.5; did you mean coast/night 2.5?"},
        {"patterns.zzzzzzzz.on true", "nothing in patterns is called zzzzzzzz; there is drift, drift two"},
        {"themes.coast.weigth 3", "nothing in themes.coast is called weigth; did you mean weight?"},
        {"fps.x 1", "fps has nothing inside it"},
        {"sound. 1", "a name is missing after the dot"},
        {"themes.\"coast.on 1", "the quotes in \"coast.on 1 do not close"},
    };
    for (const auto& [line, said] : all) CHECK(where(line) == said);
    CHECK(a_show().place("inputs.depht 1").note == "the playing pattern does not read depht; it reads depth, speed, stay" && a_show().place("inputs.depth 1").note.empty());
}

TEST("values are read by what the setting takes") {
    const std::map<string, string> all{
        {"fps 60", "{\"fps\":60}"},
        {"fps null", "{\"fps\":null}"},
        {"themes.coast.on off", "{\"themes\":{\"coast\":{\"on\":false}}}"},
        {"words.colour #FF96C8", "{\"words\":{\"colour\":\"#FF96C8\"}}"},
        {"words.say sink deeper", "{\"words\":{\"say\":[\"sink deeper\"]}}"},
        {"words.say [\"a\", \"b\"]", "{\"words\":{\"say\":[\"a\",\"b\"]}}"},
        // The ways that survive a shell, which eats quotes and takes # for a comment.
        {"words.say let go / drift down/up", "{\"words\":{\"say\":[\"let go\",\"drift down/up\"]}}"},
        {"words.colour FF96C8", "{\"words\":{\"colour\":\"#FF96C8\"}}"},
        {"words.say FF96C8", "{\"words\":{\"say\":[\"FF96C8\"]}}"},
        {"sound.bed hz 200 binaural 4 / hz 136 pulse 5", "{\"sound\":{\"bed\":[{\"hz\":200.0,\"binaural\":4.0},{\"hz\":136.0,\"pulse\":5.0}]}}"},
        {"sound.bed hx 200", "sound.bed takes names and values, with \" / \" between one and the next; the names are hz, binaural, pulse, db"},
        {"sound.bed hz 200 puls 4", "nothing in sound.bed is called puls; did you mean pulse?"},
        {"sound.bed hz high", "sound.bed.hz takes a number from 20 to 1000, not high"},
        {"spiral {\"reverse\":true}", "{\"spiral\":{\"reverse\":true}}"},
        {"screen Window", "screen is one of full, window, overlay, hidden, not Window; did you mean window?"},
        {"fps fast", "fps takes a whole number from 1 to 240, not fast"},
        {"fps -1", "fps takes a whole number from 1 to 240, not -1"},
        {"zoom nan", "zoom takes a number from 0 to 1, not nan"},
        {"sound.bed_db -70", "sound.bed_db takes a number from -60 to -6, not -70"},
        {"themes.coast.weight -1", "themes.coast.weight takes a whole number from 0 up, not -1"},
        {"inputs.depth much", "inputs.depth takes a number, not much"},
        {"paused maybe", "paused is true or false, not maybe"},
        {"sound 3", "sound holds several settings; name one, as in sound.mute"},
    };
    for (const auto& [line, said] : all) CHECK(patched(line) == said);
    CHECK(patched("words.say [let go,drift]").starts_with("words.say: that is not JSON, perhaps because the shell took its quotes"));
    const Sight s = a_show();
    CHECK(s.bare(s.place("inputs.stay 0.5s"), "0.5s") == "0.5" && s.bare(s.place("inputs.speed 1s"), "1s") == "1s" && s.bare(s.place("theme_seconds 20s"), "20s") == "20");
}

TEST("a glide is split from its value") {
    CHECK(!glide("0.7").second && glide("0.7 over 3s") == std::pair(string("0.7"), std::optional(3.0f)));
    CHECK(glide("0.7 over 500 ms").second == 0.5f && glide("1 over 2").second == 2.0f);
    for (const char* bad : {"1 over soon", "1 over -1s", "1 over 11000s"}) CHECK(has(tried([&] { return glide(bad).first; }), "is not a time up to an hour"));
}

TEST("a glide moves numbers, keeps whole ones whole and changes the rest at once") {
    const Sight s = a_show();
    const string to = "{\"fps\":61,\"zoom\":1,\"paused\":true,\"inputs\":{\"depth\":1.0,\"speed\":4}}";
    // Nobody has set speed, so it starts from what the pattern gives it.
    CHECK(core::write(blend(s.whole(), json_of(to), schema(), 0.5)) == "{\"fps\":76,\"zoom\":0.75,\"paused\":true,\"inputs\":{\"depth\":0.75,\"speed\":3.5}}");
    CHECK(core::write(blend(s.show, json_of(to), schema(), 1.0)) == to);
}

TEST("a change is held to the player's rules before it is sent") {
    const std::map<string, string> all{
        {"{\"fps\":90,\"inputs\":{\"depth\":0.9,\"speed\":null},\"themes\":{\"coast\":null}}", ""},
        {"{\"inputs\":{\"depth\":3,\"speed\":-1}}", "depth goes from 0 to 0.9 in this pattern, so it stops at 0.9|speed goes from 0 to 8 in this pattern, so it stops at 0"},
        {"{\"fps\":500}", "refused: fps goes from 1 to 240"},
        {"{\"inputs\":{\"stay\":9}}", "stay goes from 0.1s to 2s in this pattern, so it stops at 2s"},
        {"{\"sound\":{\"bed\":[{\"hz\":4}]}}", "refused: hz goes from 20 to 1000"},
        {"{\"spiral\":{\"a\":\"red\"}}", "refused: a colour must be #RRGGBB or #RRGGBBAA"},
        {"{\"fsp\":1}", "refused: no setting or command is called fsp; did you mean fps?"},
        {"{\"themes\":{\"cost\":{\"on\":false}}}", "refused: nothing in themes is called cost; did you mean coast?"},
        {"{\"fps\":\"fast\"}", "refused: fps: expected a whole number"},
    };
    for (const auto& [patch, said] : all) CHECK(checked(patch) == said);
    CHECK(has(checked("{\"themes\":{\"coast\":{\"weigth\":2}}}"), "weigth"));
}

TEST("words keep together what quotes hold") {
    CHECK(split_words("import \"C:\\old shows\\a.json\"  D:\\new") == Strings{"import", "C:\\old shows\\a.json", "D:\\new"});
    CHECK(split_words("words.say [\"a\", \"b c\"]") == Strings{"words.say", "[\"a\",", "\"b", "c\"]"} && split_words("  ").empty());
}

TEST("a note shows the line it is about") {
    CHECK(note_in({"a.pattern", 2, 9, "expected f"}, "pattern a for 8f {\n  every 4 {}\n}") == "a.pattern:2:9: expected f\n    every 4 {}\n          ^");
    CHECK(note_in({"", 9, 1, "gone"}, "x") == "9:1: gone" && note_in({"", 1, 99, "end"}, "\xC3\xA9") == "1:99: end\n  \xC3\xA9\n   ^");
    CHECK(note_in({"", 2, 1, "gone"}, "x\n") == "2:1: gone" && note_in({"", 1, 3, "x"}, "a\xC3\xA9 b\r\n") == "1:3: x\n  a\xC3\xA9 b\n   ^");
    CHECK(note_text({"show.json", 0, 0, "no"}) == "show.json: no" && note_text({"", 0, 0, "no"}) == "no");
}

TEST("what the prompt can complete") {
    const Sight s = a_show();
    const std::vector<std::pair<string, Strings>> all{
        {"fp", {"fps"}},
        {"inp", {"inputs."}},
        {"inputs.", {"inputs.depth", "inputs.speed", "inputs.stay"}},
        {"drone d", {"drone descent", "drone dreamy"}},
        {"themes.co", {"themes.coast", "themes.coast/night 2.5"}},
        {"themes.coast/night 2.", {"themes.coast/night 2.5"}},
        {"themes.coast/night 2.5.w", {"themes.coast/night 2.5.weight"}},
        {"themes.coast/night 2.5.on", {"themes.coast/night 2.5.on", "themes.coast/night 2.5.only"}},
        {"themes.coast/night 2.5.on f", {"themes.coast/night 2.5.on false"}},
        {"screen w", {"screen window"}},
        {"paused ", {"paused true", "paused false"}},
        {"sa", {"save"}},
        {"zzz", {}},
        {"play dr", {"play drift", "play drift two"}},
        {"help sound.m", {"help sound.mute"}},
    };
    for (const auto& [line, ways] : all) CHECK(complete(s, line) == ways);
    CHECK(common({"themes.coast", "themes.coast/night 2.5"}) == "themes.coast" && common({"a\xC3\xA9", "a\xC3\xA8"}) == "a");
}

TEST("look says what a person needs") {
    const string text = look_text(a_show());
    CHECK(text.starts_with("C:\\shows\\sea\nplaying   drift, with coast\nheld "));
    for (const char* part : {"\nunsaved ", "problem   clash.pattern:3:9: expected f\n", "\nfps             90\n", "\nsound.bed_db    -33.0\n", "\ndrone           bimbo-drone\n",
             "themes: coast, coast/night 2.5 (off, weight 3), sea, sea.on\n",
             "\ninputs.depth  0.25, on its way to 0.5  (0 to 0.9; 0.4 if left alone)\ninputs.speed  3  (0 to 8)\ninputs.stay   0.5s  (0.1s to 2s)\n"}) {
        CHECK(has(text, part));
    }
    CHECK(!has(text, "sound.bed "));
    Sight hidden = a_show();
    hidden.now.loading = true;
    hidden.now.headset = "The headset is showing it too";
    hidden.show = laid(hidden.show, json_of("{\"screen\":\"hidden\"}"));
    const string said = status_text(hidden);
    CHECK(has(said, "\nhidden ") && has(said, "\nloading   the next theme\n") && has(said, "\nheadset   The headset"));
}

TEST("a setting is shown the way it can be typed") {
    const Sight s = a_show();
    CHECK(setting_text(s, s.place("fps")) == "fps  90\n" && setting_text(s, s.place("themes.coast.weight")) == "themes.coast.weight  1\n");
    CHECK(setting_text(s, s.place("spiral")) == "spiral.a        #FF96C832\nspiral.b        #00000032\nspiral.reverse  false\n");
    CHECK(setting_text(s, s.place("inputs")).ends_with("\ninputs.speed  3  (0 to 8)\ninputs.stay   0.5s  (0.1s to 2s)\n") && setting_text(s, s.place("inputs.speed")) == "inputs.speed  3  (0 to 8)\n");
}

TEST("help knows every setting, every request and only working examples") {
    const string help = help_text(nullptr) + "\n" + settings_text();
    for (const char* key : {"screen", "fps", "sound.bed_db", "themes.NAME.weight", "patterns.NAME.on", "inputs.NAME"}) CHECK(has(help, "\n" + string(key) + " "));
    for (const char* word : {"look", "save", "reset", "next", "drone", "play", "see", "open", "read", "quit", "help", "import", "check", "guide", "player", "mcp"}) CHECK(has(help, "\n" + string(word)));
    CHECK(has(help, "Speed of everything, in ticks a second, 1 to 240.") && has(help, "full, window, overlay, hidden; full") && has(help, "a whole number from 1 to 240; 120") && has(help, "a number from -60 to -6; -33"));
    for (const auto& e : EXAMPLES) {
        const string bad = tried([&] {
            const Place p = a_show().place(e.first);
            if (!p.rest.empty()) p.value(glide(p.rest).first);
            return string();
        });
        CHECK(bad.empty());
    }
}

TEST("the agent protocol") {
    const Target nobody{"no such folder anywhere", "", ""};
    const auto said = [&](string_view line) { return message(line, nobody); };
    const string hello = said("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2024-11-05\"}}");
    CHECK(has(hello, "\"protocolVersion\":\"2024-11-05\"") && has(hello, "\"tools\":{}") && has(hello, "\"instructions\""));
    CHECK(has(said("{\"id\":\"a\",\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"1999-01-01\"}}"), "\"protocolVersion\":\"2025-11-25\""));
    CHECK(said("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}").empty() && said("  \r").empty() && said("{\"id\":1,\"result\":{}}").empty());
    CHECK(said("{\"id\":2,\"method\":\"ping\"}") == "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{}}" && has(said("{\"id\":3,\"method\":\"resources/list\"}"), "-32601"));
    CHECK(has(said("{nope"), "-32700") && has(said("[]"), "-32600") && has(said("{\"id\":1}"), "-32600"));
    const string all = said("{\"id\":4,\"method\":\"tools/list\"}");
    CHECK(!has(all, "\n") && !has(all, "volume"));
    for (const char* part : {"\"name\":\"look\"", "\"name\":\"change\"", "\"name\":\"see\"", "\"maximum\":240", "\"bimbo-drone\"", "\"next\""}) CHECK(has(all, part));
}

TEST("every example given to people and agents is a pattern the player reads") {
    std::vector<string> all;
    for (std::size_t at = GUIDE.find("```"); at != GUIDE.npos;) {
        const std::size_t end = GUIDE.find("```", at + 3);
        all.emplace_back(GUIDE.substr(at + 3, end - at - 3));
        at = GUIDE.find("```", end + 3);
    }
    CHECK(all.size() >= 2);
    // The one in the description of `play` is what an agent sees first.
    const std::size_t from = PLAY.find("pattern drift");
    all.emplace_back(PLAY.substr(from, PLAY.find("\n}\n") + 2 - from));
    for (const string& e : all) {
        lang::Error why;
        CHECK(lang::read(e, why));
    }
}

TEST("what the guide says exists, and it tells nobody how fast is too fast") {
    for (const char* name : {"theme_change", "theme_seconds", "theme_chance", "fps", "zoom", "screen", "paused", "inputs", "themes", "patterns", "words", "sound", "spiral"}) {
        CHECK(has(GUIDE, "`" + string(name) + "`") && part(*part(schema(), "properties"), name));
    }
    for (const char* word : {"never ", "seizure", "at least 48", "holds cuts back", "readab"}) CHECK(!has(GUIDE, word) && !has(TOLD, word) && !has(PLAY, word));
}

TEST("text comes out of every encoding that Windows programs write") {
    CHECK(text_of("\xEF\xBB\xBF" "caf\xC3\xA9") == "caf\xC3\xA9" && text_of("caf\xE9 \x80") == "caf\xC3\xA9 \xE2\x82\xAC" && text_of("").empty());
    CHECK(text_of(string_view("\xFF\xFE" "a\0\xE9\0", 6)) == "a\xC3\xA9" && text_of(string_view("\xFE\xFF\0a\0\xE9", 6)) == "a\xC3\xA9");
}

// The names that Blood's test uses; `simple` stands for what was `parallel`.
static const Strings NAMES{"accelerate", "slow_flash", "sub_text", "flash_text", "simple", "super_parallel", "animation", "super_fast"};

TEST("a plain session loses nothing") {
    const Converted c = convert(R"({
  "first_playlist_item": "default", "format": "trance-session", "format_version": 1,
  "playlist": { "default": { "standard": { "program": "default" } } },
  "program_map": { "default": {
    "enabled_theme": [ { "random_weight": 1, "theme_name": "/root/" } ],
    "entrainment": { "layer": [
      { "binaural_hz": 3.0, "center_hz": 312.0, "pulse_hz": 5.0 },
      { "amplitude_db": -6.0, "binaural_hz": 3.0, "center_hz": 60.0, "pulse_hz": 3.25 } ], "master_db": -28.0 },
    "global_fps": 120, "main_text_colour": "#FF96C8E0", "shadow_text_colour": "#000000C0",
    "spiral_colour_a": "#FF96C832", "spiral_colour_b": "#00000032",
    "visual_type": [ { "random_weight": 1, "type": "accelerate" }, { "random_weight": 1, "type": "slow_flash" },
      { "random_weight": 1, "type": "sub_text" }, { "random_weight": 1, "type": "flash_text" }, { "random_weight": 1, "type": "parallel" },
      { "random_weight": 1, "type": "super_parallel" }, { "random_weight": 1, "type": "animation" }, { "random_weight": 1, "type": "super_fast" } ],
    "zoom_intensity": 0.5 } },
  "theme_map": { "/root/": { "scan": "." } }, "theme_scan_root": "." })",
        NAMES);
    CHECK(c.lost.empty() && c.files.size() == 1 && c.files[0].path == "show.json" && show_of(c.files[0].text) == core::Show{.sound = {.bed_db = -28}});
}

TEST("a full session says what became of everything") {
    const Converted c = convert(R"({ "format": "trance-session", "format_version": 1, "first_playlist_item": "start", "_note": "mine",
      "playlist": { "start": { "subroutine": ["one", "two"] },
        "one": { "standard": { "program": "Calm: slow" }, "audio_event": [ { "type": "play", "path": "music\\a.mp3" } ] },
        "two": { "standard": { "program": "main" }, "next_item": [ { "playlist_item_name": "one", "random_weight": 1 } ] } },
      "variable_map": { "mood": { "value": ["a"] } },
      "theme_scan_root": { "dir": "media", "auto_rescan": false },
      "theme_map": {
        "coast": { "scan": { "dir": "./media\\coast/", "inherit": true, "exclude": ["media/coast/x.png", "other/y.png"] } },
        "/root/": { "scan": "media" },
        "picked": { "image_path": ["pics\\1.png", "pics/2.png"], "text_line": ["LET\nGO", "CAFÉ"], "audio_path": ["music/hum.ogg"] },
        "scattered": { "image_path": ["a/1.png", "b/2.png"] },
        "outside": { "scan": "../elsewhere" } },
      "program_map": {
        "main": { "global_fps": 500, "zoom_intensity": 7, "enabled_theme": [ { "theme_name": "picked", "random_weight": 3 } ],
          "visual_type": [ { "type": "parallel", "random_weight": 2 }, { "type": "animation", "random_weight": 1, "pinned": true } ],
          "custom_visual_pattern": [ { "name": "Mine", "file": "patterns/mine.pattern", "random_weight": 4, "enabled": true }, { "name": "T", "file": "t.txt" } ] },
        "Calm: slow": { "global_fps": 60, "reverse_spiral_direction": true, "enabled_theme": [ { "theme_name": "coast", "pinned": true } ], "colour": 1 } } })",
        NAMES);
    CHECK(c.files.size() == 3);
    if (c.files.size() != 3) return;
    CHECK(c.files[0].path == "show.json" && c.files[1].path == "main.json" && c.files[2].path == "pics/words from the session.txt" && c.files[2].text == "LET GO\nCAFÉ\n");
    const core::Show calm = show_of(c.files[0].text), main = show_of(c.files[1].text);
    CHECK(calm.fps == 60 && calm.spiral.reverse && calm.zoom == 0.0f && calm.themes.size() == 3);
    const core::Theme* coast = theme(calm, "media/coast");
    CHECK(coast && *coast == core::Theme{.only = true, .inherit = true, .skip = {"x.png"}});
    CHECK(theme(calm, "pics") && !theme(calm, "pics")->on && theme(calm, "media") && !theme(calm, "media")->on);
    // Nothing was chosen among the patterns, so all play, but not the other program's own.
    CHECK(calm.patterns.size() == 1 && pattern(calm, "patterns/mine") && !pattern(calm, "patterns/mine")->on);
    CHECK(main.fps == 240 && main.zoom == 1.0f && theme(main, "pics") && theme(main, "pics")->weight == 3);
    CHECK(pattern(main, "simple") && pattern(main, "simple")->weight == 2 && pattern(main, "animation") && pattern(main, "animation")->only);
    CHECK(pattern(main, "super_fast") && !pattern(main, "super_fast")->on && pattern(main, "patterns/mine") && *pattern(main, "patterns/mine") == core::PatternChoice{.weight = 4});
    const string all = join(c.lost, "\n");
    for (const char* word : {"playlist (start, one, two)", "music\\a.mp3. Trance plays no sound files: its only sound is the drone.", "mood", "\"media\" used to be", "folders added later", "other/y.png",
             "2 folders (a, b)", "outside the session's own", "called \"colour\"", "ends in .pattern", "plays alone", "whole folder", "words from the session.txt", "sounds of the theme \"picked\" are not"}) {
        CHECK(has(all, word));
    }
    CHECK(!has(all, "_note"));
}

TEST("what is not a session is refused") {
    const auto refused = [&](string_view text) { return !tried([&] { return convert(text, NAMES), string(); }).empty(); };
    for (const char* bad : {"", "{", "[]", "7", "{\"format\":\"trance-system\"}", "{\"format\":\"trance-session\",\"format_version\":9}"}) CHECK(refused(bad));
    // Hollow, or with everything of the wrong type: nothing to carry over, and nothing breaks.
    CHECK(convert("{\"format\":\"trance-session\"}", NAMES).files.empty());
    CHECK(convert("{\"format\":\"trance-session\",\"playlist\":[],\"program_map\":7,\"theme_map\":{\"a\":3},\"theme_scan_root\":[]}", NAMES).files.empty());
    const Converted wrong = convert(
        "{\"format\":\"trance-session\",\"first_playlist_item\":\"a\",\"playlist\":{\"a\":{\"subroutine\":[\"a\"]}},\"program_map\":{\"../../x\":{\"global_fps\":\"no\",\"enabled_theme\":{},"
        "\"entrainment\":{\"layer\":[1]},\"spiral_colour_a\":\"red\",\"visual_type\":[[]]}, \"CON\":{}}}",
        NAMES);
    CHECK(wrong.files.size() == 2 && wrong.files[0].path == "show.json" && !has(wrong.files[1].path, "/"));
    for (const auto& f : wrong.files) show_of(f.text);
}

TEST("tones an old program had out of range come across as near as a show allows") {
    const Converted c = convert(
        "{\"format\":\"trance-session\",\"first_playlist_item\":\"a\",\"playlist\":{\"a\":{\"standard\":{\"program\":\"p\"}}},\"program_map\":{\"p\":{\"entrainment\":{\"master_db\":3,\"layer\":["
        "{\"center_hz\":1500,\"binaural_hz\":-2,\"pulse_hz\":99,\"amplitude_db\":6},{\"center_hz\":4}]}}}}",
        NAMES);
    const core::Show s = show_of(c.files.at(0).text);
    CHECK(has(join(c.lost, "\n"), "too low to hear") && s.sound.bed_db == -6.0f && s.sound.bed == std::vector<core::Tone>{{1000, 0, 40, 0}});
}

TEST("file names for programs, and paths that stay inside") {
    Strings taken{"show"};
    CHECK(free_name("Show", taken) == "Show-2" && free_name("../a:b", taken) == "___a_b" && free_name("  ", taken) == "program" && free_name("s\xC3\xA9" "ance", taken) == "s\xC3\xA9" "ance");
    CHECK(tidy("a\\.\\b//c") == "a/b/c" && !tidy("..\\a") && !tidy("C:\\a") && !tidy("/a") && tidy("") == "/");
}

TEST("an old session becomes a show, and no file is ever replaced") {
    const Folder f;
    const string old = R"({ "format": "trance-session", "format_version": 1, "first_playlist_item": "a", "playlist": { "a": { "standard": { "program": "a" } } },
      "theme_map": { "coast": { "scan": "coast", "text_line": ["LET\nGO"] } },
      "program_map": { "a": { "global_fps": 90, "enabled_theme": [ { "theme_name": "coast", "random_weight": 2 } ] } } })";
    f.put("old one/my.session.json", old);
    const string from = f.path + "/old one/my.session.json";
    const string said = import({from});
    CHECK(has(said, "wrote ") && has(said, "What is different now"));
    const core::Show made = show_of(f.get("old one\\show.json"));
    CHECK(made.fps == 90 && theme(made, "coast") && theme(made, "coast")->weight == 2 && f.get("old one\\coast\\words from the session.txt") == "LET GO\n");
    const auto refused = [&](const Strings& words) { return tried([&] { return import(words), string(); }); };
    // The second time everything is in the way, and one file alone is enough to stop the rest.
    CHECK(refused({from}).starts_with("nothing was written"));
    f.put("new/coast/words from the session.txt", "mine");
    CHECK(!refused({from, f.path + "/new"}).empty() && !exists(f.path + "/new/show.json") && f.get("new\\coast\\words from the session.txt") == "mine");
    CHECK(has(import({from, f.path + "/other"}), "are still in"));
    f.put("odd.json", "{}");
    CHECK(!refused({}).empty() && !refused({f.path + "/none.json"}).empty() && has(refused({f.path + "/odd.json"}), "not a session"));
    // Where a file of ours cannot be made, what was made before it goes again.
    f.put("half/coast", "a file where the folder should be");
    CHECK(refused({from, f.path + "/half"}).starts_with("nothing was written") && !exists(f.path + "/half/show.json"));
}

TEST("check goes through a whole show as the player finds it") {
    const Folder f;
    f.put("show.json", R"({"inputs":{"dept":1}})");
    f.put("coast/empty.jpg", "");
    f.put("coast/not.png", "not a picture");
    f.put("coast/not.webm", "not a film");
    f.put("coast/not.ttf", "not a font");
    f.put("bad.pattern", "tunnel {");
    std::vector<string> said;
    for (const core::Note& n : tist::check(f.path)) said.push_back(note_text(n));
    const string all = join(said, "\n");
    for (const char* line : {"coast/empty.jpg: is empty", "coast/not.png: is not a JPEG", "coast/not.webm: is not a WebM file", "coast/not.ttf: is not a font", "bad.pattern:1:", "inputs.dept: no pattern reads it; did you mean depth?"}) CHECK(has(all, line));
    CHECK(said.size() == 6);
}

TEST("check says what is wrong with a pattern, and where") {
    const Folder f;
    f.put("drift.pattern", SEA);
    f.put("bad.pattern", "pattern bad for 1s {\n  every 8 { image }\n}");
    const auto bad = tist::check(f.path + "\\bad.pattern");
    CHECK(tist::check(f.path + "\\drift.pattern").empty() && bad.size() == 1 && bad[0].line == 2 && note_text(bad[0]).starts_with(f.path + "\\bad.pattern:2:9: "));
    CHECK(!tried([&] { return tist::check(f.path + "\\nowhere"), string(); }).empty());
}
