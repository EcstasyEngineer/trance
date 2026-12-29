#include <windows.h>

#include <map>
#include <set>

#include "json/check.h"
#include "json/json.h"
#include "show/convert.h"
#include "show/folder.h"

using namespace show;
using core::catalog::Update;
using std::string;
using std::string_view;

namespace {

// A disk in memory that reports no changes, and a clock that the tests move.
struct Memory final : Disk {
    struct File {
        string bytes;
        std::uint64_t time;
    };
    std::map<string, File> files;
    std::set<string> folders;
    std::uint64_t ticks = 0;

    void put(const string& path, string bytes) {
        make(path.substr(0, path.rfind('/')));
        files[path] = {std::move(bytes), ++ticks};
    }
    void make(string folder) {
        while (folder.size() > 1) {
            folders.insert(folder);
            folder = folder.substr(0, folder.rfind('/'));
        }
    }
    void move(const string& from, const string& to) {
        for (auto* all : {&folders}) {
            std::set<string> next;
            for (const string& f : *all) next.insert(f == from || f.starts_with(from + "/") ? to + f.substr(from.size()) : f);
            *all = next;
        }
        std::map<string, File> next;
        for (auto& [p, f] : files) next[p.starts_with(from + "/") ? to + p.substr(from.size()) : p] = f;
        files = next;
    }
    Error list(const string& folder, std::vector<Found>& into) override {
        if (!folders.contains(folder)) return ERROR_PATH_NOT_FOUND;
        const auto inside = [&](const string& p) { return p.starts_with(folder + "/") && p.find('/', folder.size() + 1) == string::npos && p[folder.size() + 1] != '.'; };
        for (const string& f : folders) {
            if (inside(f)) into.push_back({f.substr(folder.size() + 1), What::Folder});
        }
        for (const auto& [p, f] : files) {
            if (inside(p)) into.push_back({p.substr(folder.size() + 1), What::File, f.bytes.size(), f.time});
        }
        return 0;
    }
    bool there(const string& path) override { return folders.contains(path) || files.contains(path); }
    bool finished(const string&) override { return true; }
    Error read(const string& path, std::size_t most, string& into) override {
        const auto at = files.find(path);
        if (at == files.end()) return ERROR_FILE_NOT_FOUND;
        if (at->second.bytes.size() > most) return TOO_LONG;
        into = at->second.bytes;
        return 0;
    }
    Error replace(const string& path, string_view bytes) override {
        put(path, string(bytes));
        return 0;
    }
    std::unique_ptr<Watch> watch(const string&) override { return nullptr; }
};

std::uint64_t test_time = 1;

std::optional<Fault> picky(string_view source) {
    if (source.find("bad") != source.npos) return Fault{2, 5, "no such word"};
    return {};
}

// A copy that lives on updates alone, as the other threads keep one.
struct Copy {
    std::map<std::uint32_t, core::catalog::Theme> themes;
    std::map<std::uint32_t, core::catalog::Pattern> patterns;
    int shows = 0, notes = 0;
    void take(const Update& u) {
        for (const auto id : u.gone) themes.erase(id);
        for (const auto id : u.gone_patterns) patterns.erase(id);
        for (const auto& t : u.themes) themes[t->id] = *t;
        for (const auto& p : u.patterns) patterns[p->id] = *p;
        shows += u.show != nullptr;
        notes += u.notes.has_value();
    }
    core::catalog::Theme named(string_view name) const {
        for (const auto& [id, t] : themes) {
            if (t.name == name) return t;
        }
        return {};
    }
    string names() const {
        std::set<string> all;
        for (const auto& [id, t] : themes) all.insert(t.name);
        string s;
        for (const auto& n : all) s += n + " ";
        return s;
    }
    string sources() const {
        string s;
        for (const auto& [id, p] : patterns) s += p.name + "=" + p.source + ";";
        return s;
    }
};

string paths(const std::vector<core::catalog::File>& all) {
    string s;
    for (const auto& f : all) s += (s.empty() ? "" : " ") + f.path;
    return s;
}

string words(const Folder& f) {
    string s;
    for (const auto& n : f.notes()) s += (n.file.empty() ? "" : n.file + ":" + std::to_string(n.line) + ":" + std::to_string(n.col) + ": ") + n.text + "\n";
    return s;
}

struct Fake {
    Memory disk;
    std::unique_ptr<Folder> f;
    Copy c;
    string why;
    void open(string_view path = "/s") {
        test_time = 1;
        f = Folder::open(path, {.check = picky, .builtin = {{"simple", "built in"}}, .disk = &disk, .clock = [] { return test_time; }, .helpers = 0}, why);
        if (f) news();
    }
    // Everything there is to hear.
    std::size_t news() {
        std::size_t n = 0;
        for (int i = 0; i < 40; ++i) {
            test_time += 100'000'000;
            do {
                if (const auto u = f->poll()) {
                    c.take(*u);
                    ++n;
                }
            } while (f->more());
        }
        return n;
    }
    std::optional<string> change(string_view patch) {
        core::Misread m;
        return f->change(core::read_json(patch, m).value());
    }
    string file(const char* path = "/s/show.json") { return disk.files[path].bytes; }
    bool noted(string_view text) { return words(*f).find(text) != string::npos; }
};

TEST("a folder becomes themes by name, and only its own changes are reported") {
    Fake s;
    for (const char* p : {"/s/loose.png", "/s/coast/b.jpg", "/s/coast/a.JPG", "/s/coast/night/n.gif", "/s/coast/night/hum.ogg", "/s/coast/night/rain.MP3", "/s/voices/a.wav",
                          "/s/deep/er/x.webm", "/s/coast/film.mp4", "/s/coast/.hidden/x.png"}) {
        s.disk.put(p, "1");
    }
    s.disk.put("/s/coast/words.txt", "let go\ncaf\xc3\xa9");
    s.disk.put("/s/coast/slow.PATTERN", "good");
    s.open();
    CHECK(s.c.names() == "/ coast coast/night deep/er ");
    CHECK(paths(s.c.named("coast").pictures) == "coast/a.JPG coast/b.jpg");
    CHECK(s.c.named("coast").words.size() == 1 && s.c.named("coast").words[0].lines == std::vector<string>{"LET\nGO", "CAF\xc3\x89"});
    CHECK(paths(s.c.named("coast/night").clips) == "coast/night/n.gif");
    CHECK(s.c.sources() == "simple=built in;coast/slow=good;");
    CHECK(words(*s.f) == "trance plays no sound files; 3 left out in 2 folders.\n1 .mp4 file is left out: trance cannot read that kind.\n");
    CHECK(s.news() == 0);
    s.disk.files.erase("/s/voices/a.wav");
    CHECK(s.news() == 1 && s.noted("sound files; 2 left out in coast/night."));

    const auto before = s.c.named("coast");
    s.disk.put("/s/coast/b.jpg", "22");
    s.disk.put("/s/coast/c.png", "1");
    s.disk.files.erase("/s/coast/a.JPG");
    CHECK(s.news() == 1);
    const auto after = s.c.named("coast");
    CHECK(after.id == before.id && paths(after.pictures) == "coast/b.jpg coast/c.png");
    CHECK(after.pictures[0].id == before.pictures[1].id && after.pictures[0].rev == before.pictures[1].rev + 1 && after.pictures[1].id > after.pictures[0].id);

    // A whole folder goes, with what is under it, and comes back as the same theme.
    s.disk.move("/s/coast", "/s/.away");
    s.news();
    CHECK(s.c.themes.size() == 2 && s.c.patterns.size() == 1);
    s.disk.move("/s/.away", "/s/coast");
    s.news();
    CHECK(s.c.named("coast").id == before.id && s.c.themes.size() == 4);
    for (const auto& t : s.f->themes()) CHECK(!t || s.c.themes[t->id] == *t);
}

TEST("on, only, weight, skip and inherit") {
    Fake s;
    for (const char* p : {"/s/r.png", "/s/a/a.png", "/s/a/a.gif", "/s/a/b/c/c.png"}) s.disk.put(p, "1");
    s.disk.put("/s/show.json", R"({"themes":{"A":{"weight":5},"a\\b\\c":{"inherit":true,"skip":["*.gif"]}}})");
    s.open();
    CHECK(s.c.named("a").weight == 5 && s.c.named("/").weight == 1 && s.f->notes().empty());
    CHECK(paths(s.c.named("a/b/c").pictures) == "a/b/c/c.png a/a.png" && s.c.named("a/b/c").clips.empty());
    CHECK(s.c.named("a/b/c").pictures[1].home == s.c.named("a").id && s.c.named("a/b/c").pictures[1].id == s.c.named("a").pictures[0].id);

    CHECK(!s.change(R"({"themes":{"a":{"inherit":true,"only":true},"a/b/c":{"inherit":true}}})"));
    CHECK(s.news() == 1);
    CHECK(s.c.named("a").weight == 1 && s.c.named("/").weight == 0 && s.c.named("a/b/c").weight == 0);
    CHECK(paths(s.c.named("a").pictures) == "a/a.png r.png" && paths(s.c.named("a/b/c").pictures) == "a/b/c/c.png a/a.png r.png");

    s.f->reset();
    CHECK(!s.change(R"({"themes":{"a":{"only":true,"weight":0}}})"));
    s.news();
    CHECK(s.c.named("a").weight == 1 && s.c.named("/").weight == 0);
    s.f->reset();
    // One that is not there does not let the others in.
    CHECK(!s.change(R"({"themes":{"elsewhere":{"only":true}}})"));
    s.news();
    for (const auto& [id, t] : s.c.themes) CHECK(!t.weight);
    CHECK(words(*s.f).starts_with("show.json: there is no theme \"elsewhere\".\nThere is nothing to show"));
    const Copy was = s.c;
    CHECK(!s.change(R"({"inputs":{"depth":0.5}})") && s.news() == 1 && s.c.themes == was.themes && s.c.shows == was.shows + 1);
}

TEST("a broken file keeps the last good one and says where it is broken") {
    Fake s;
    s.disk.put("/s/a.png", "1");
    s.disk.put("/s/show.json", "{ \"fps\": 90 }");
    s.disk.put("/s/p.pattern", "good");
    s.disk.put("/s/simple.pattern", "bad from the start");
    s.open();
    CHECK(s.f->show().fps == 90 && s.c.sources() == "simple=built in;p=good;" && words(*s.f) == "simple.pattern:2:5: no such word\n");
    s.disk.put("/s/show.json", "{\n  \"fps\": 60,\n  \"zoom\": \n}");
    s.disk.put("/s/p.pattern", "bad\nnow");
    s.news();
    CHECK(s.f->show().fps == 90 && s.c.sources() == "simple=built in;p=good;");
    CHECK(s.noted("p.pattern:2:5: no such word (the last good version still plays)") && words(*s.f).starts_with("show.json:4:1: "));
    s.disk.put("/s/show.json", "{\n  \"fsp\": 60\n}");
    s.news();
    CHECK(words(*s.f).starts_with("show.json:2:3: \"fsp\""));
    s.disk.put("/s/show.json", "{\n  \"spiral\": {\n    \"a\": \"pink\"\n  }\n}");
    s.news();
    CHECK(words(*s.f).starts_with("show.json:3:10: \"pink\" is not a colour such as #C81E78 or #C81E7880\n"));
    s.disk.put("/s/show.json", "{ \"fps\": 60 }");
    s.disk.put("/s/p.pattern", "good again");
    s.disk.put("/s/simple.pattern", "mine");
    s.news();
    CHECK(s.f->show().fps == 60 && s.f->notes().empty() && s.c.sources() == "p=good again;simple=mine;");
    s.disk.files.erase("/s/show.json");
    s.disk.files.erase("/s/simple.pattern");
    s.news();
    CHECK(s.f->show() == core::Show{} && s.c.sources() == "simple=built in;p=good again;");
}

TEST("changing, saving and resetting") {
    Fake s;
    const char* path = "/s/night.json";
    s.disk.put("/s/a.png", "1");
    s.disk.put(path, "{ \"fps\": 90 }");
    s.open(path);
    CHECK(s.f->file() == "night.json" && s.f->show().fps == 90 && !s.f->changed() && !s.f->save());
    for (const char* bad : {R"({"fsp":1})", R"({"fps":0})", R"({"fps":"x"})", R"({"zoom":1e99})", "7", R"({"spiral":{"a":"#12"}})"}) {
        CHECK(s.change(bad) && s.f->show().fps == 90 && !s.f->changed());
    }
    CHECK(!s.change(R"({"fps":30,"paused":true})") && s.f->show().fps == 30 && s.f->changed() && s.file(path) == "{ \"fps\": 90 }");
    s.disk.put(path, "{ \"fps\": 90, \"zoom\": 0.25 }");
    // Not noticed yet by itself.
    CHECK(s.f->save() && s.file(path) == "{ \"fps\": 90, \"zoom\": 0.25 }");
    s.news();
    CHECK(s.f->show().fps == 30 && s.f->show().zoom == 0.25f);
    CHECK(!s.f->save() && !s.f->changed() && s.file(path) == "{ \"fps\": 30, \"zoom\": 0.25, \"paused\": true }");
    // Hearing about our own writing changes nothing.
    CHECK(s.news() <= 1 && s.f->show().paused);
    CHECK(!s.change(R"({"fps":31})"));
    s.disk.put(path, "{ nonsense");
    s.news();
    CHECK(s.f->save() && s.file(path) == "{ nonsense" && s.f->show().fps == 31);
    s.f->reset();
    CHECK(s.f->show().fps == 30 && !s.f->changed() && s.disk.files.size() == 2);
    // Neither is it written over before the watch has noticed.
    s.disk.put(path, "{ \"fps\": 30 }");
    s.news();
    CHECK(!s.change(R"({"fps":31})"));
    s.disk.put(path, "{ worse");
    CHECK(s.f->save() && s.f->save() && s.file(path) == "{ worse");
    s.disk.put(path, string("\xFF\xFE\x00\xD8", 4));
    CHECK(s.f->save() && s.f->save() && s.file(path).size() == 4);
}

TEST("a save that would replace what somebody else has written since asks once") {
    Fake s;
    s.disk.put("/s/a.png", "1");
    s.disk.put("/s/show.json", R"({ "fps": 90, "zoom": 0.5, "themes": { "a": { "weight": 2 } } })");
    s.open();
    CHECK(!s.change(R"({"fps":30,"themes":{"a":{"weight":4}}})"));
    // Another setting of theirs is taken in, and there is nothing to ask.
    s.disk.put("/s/show.json", R"({ "fps": 90, "zoom": 0.25, "themes": { "a": { "weight": 2, "on": false } } })");
    s.news();
    CHECK(!s.noted("replaces") && !s.f->save());
    CHECK(s.f->show().fps == 30 && s.f->show().zoom == 0.25f && s.f->show().themes[0].second == core::Theme{.on = false, .weight = 4});
    s.news();

    CHECK(!s.change(R"({"fps":40})"));
    s.disk.put("/s/show.json", R"({ "fps": 80, "zoom": 0.25 })");
    s.news();
    CHECK(s.f->show().fps == 40 && s.noted("replaces what was written there for fps\n"));
    // Neither another edit elsewhere nor a mistake put right again makes it forget.
    const char* theirs = R"({ "fps": 80, "zoom": 0.75 })";
    s.disk.put("/s/show.json", theirs);
    s.news();
    s.disk.put("/s/show.json", "{ broken");
    s.news();
    s.disk.put("/s/show.json", theirs);
    s.news();
    const auto asked = s.f->save();
    CHECK(asked && asked->find("for fps.") != string::npos && s.file() == theirs && s.f->changed());
    CHECK(!s.f->save() && s.file() == R"({ "fps": 40, "zoom": 0.75 })");
    s.news();
    CHECK(s.f->notes().empty() || !s.noted("outside"));

    // Before the watch has heard of it, it is asked once too.
    CHECK(!s.change(R"({"fps":50})"));
    s.disk.put("/s/show.json", R"({ "fps": 60 })");
    CHECK(s.f->save() && s.file() == R"({ "fps": 60 })" && !s.f->save() && s.file() == R"({ "fps": 50 })");
    // Undoing ours, or both wanting the same, leaves nothing to ask.
    CHECK(!s.change(R"({"fps":51})"));
    s.disk.put("/s/show.json", R"({ "fps": 60 })");
    s.news();
    s.f->reset();
    s.news();
    CHECK(s.f->show().fps == 60 && s.f->notes().empty());
    CHECK(!s.change(R"({"zoom":0.7})"));
    s.disk.put("/s/show.json", R"({ "zoom": 0.70 })");
    s.news();
    CHECK(s.f->notes().empty());
}

TEST("settings too long to be read again are not written") {
    Fake s;
    s.disk.put("/s/a.png", "1");
    s.disk.put("/s/show.json", "{ \"fps\": 90 }");
    s.open();
    CHECK(!s.change(R"({"words":{"say":[")" + string(LONGEST_TEXT, 'x') + "\"]}}"));
    const auto why = s.f->save();
    CHECK(why && why->find("over 1 MB") != string::npos && s.file() == "{ \"fps\": 90 }" && s.f->changed());
}

TEST("the folder itself goes and comes back") {
    Fake s;
    s.open("/nowhere");
    CHECK(!s.f && s.why == "/nowhere cannot be opened: it is not there");
    s.disk.put("/s/a/x.png", "1");
    s.disk.put("/s/a/y.png", "1");
    s.open();
    const Copy was = s.c;
    s.disk.move("/s", "/t");
    CHECK(s.news() == 1 && s.c.themes == was.themes && s.noted("/s is not there now"));
    s.disk.move("/t", "/s");
    s.disk.files.erase("/s/a/y.png");
    s.news();
    CHECK(s.f->notes().empty() && s.c.named("a").pictures.size() == 1 && s.c.named("a").pictures[0] == was.named("a").pictures[0]);
}

TEST("the end of the first look is told even if the last folders are empty") {
    Fake s;
    s.disk.put("/s/a/x.png", "1");
    s.disk.make("/s/b");
    s.disk.make("/s/c");
    test_time = 1;
    s.f = Folder::open("/s", {.check = picky, .builtin = {}, .disk = &s.disk, .clock = [] { return test_time; }, .helpers = 0}, s.why);
    bool more = false;
    for (int i = 0; i < 100; ++i) {
        if (const auto u = s.f->poll()) more = u->more;
        if (i == 0) CHECK(more);
    }
    CHECK(!more && !s.f->opening());
}

TEST("a pattern whose file has been broken from the start is said, and one of the same name still plays") {
    Fake s;
    s.disk.put("/s/a.png", "1");
    s.disk.put("/s/simple.PATTERN", "bad");
    s.disk.put("/s/new.pattern", "bad");
    s.open();
    CHECK(s.c.sources() == "simple=built in;" && s.noted("new.pattern:2:5") && s.noted("simple.PATTERN:2:5"));
}

TEST("text in any encoding a Windows editor writes") {
    const string cafe = "caf\xC3\xA9";
    CHECK(text_of(cafe) == cafe && text_of("\xEF\xBB\xBF" + cafe) == cafe);
    CHECK(text_of(string("\xFF\xFE"
                         "c\0a\0f\0\xE9\0",
                         10)) == cafe);
    CHECK(text_of(string("\xFE\xFF"
                         "\0c\0a\0f\0\xE9",
                         10)) == cafe);
    CHECK(text_of("caf\xE9 \x93quoted\x94") == cafe + " \xE2\x80\x9Cquoted\xE2\x80\x9D");
    CHECK(text_of("") == "" && text_of("\xFF\xFE") == "" && text_of("\xFF\xFE"
                                                                    "a") == "");
    CHECK(!text_of(string("\xFF\xFE\x00\xD8", 4)));
}

std::vector<string> all_of(string_view text, std::size_t cuts = 0) {
    std::size_t cut = 0;
    auto all = phrases(text, cut);
    CHECK(cut == cuts);
    return all;
}

TEST("phrases are capitals, accents included, broken near the middle") {
    using V = std::vector<string>;
    CHECK(all_of("sink deeper\r\n\r\n   \r\nlet go\n") == V{"SINK\nDEEPER", "LET\nGO"});
    CHECK(all_of("caf\xC3\xA9 \xC3\xA9lan") == V{"CAF\xC3\x89\n\xC3\x89LAN"});
    CHECK(all_of("tiefer gr\xC3\xB6\xC3\x9F"
                 "e \xC3\xB1"
                 "and\xC3\xBA") == V{"TIEFER GR\xC3\x96\xC3\x9F"
                                     "E\n\xC3\x91"
                                     "AND\xC3\x9A"});
    CHECK(all_of("a very long and winding phrase") == V{"A VERY LONG AND\nWINDING PHRASE"});
    CHECK(all_of("one \xF0\x9F\x98\x80") == V{"ONE\n\xF0\x9F\x98\x80"} && all_of("").empty());
}

TEST("a line without an end is cut, between words and never inside a letter") {
    CHECK(all_of(string(1'000'000, 'a'), 1)[0].size() == 300 && all_of(string(300, 'a'))[0].size() == 300);
    string long_one;
    for (int i = 0; i < 100; ++i) long_one += "gr\xC3\xB6\xC3\x9F"
                                              "e ";
    const auto all = all_of(long_one + "\nshort one", 2 - 1);
    CHECK(all.size() == 2 && all[1] == "SHORT\nONE" && all[0].size() == 299 + 100 && all[0].ends_with("E"));
    Fake s;
    s.disk.put("/s/a.png", "1");
    s.disk.put("/s/w.txt", string(5000, 'a'));
    s.open();
    CHECK(words(*s.f) == "w.txt has a line of more than 300 letters, which ends there. Every line is a phrase of its own.\n");
}

TEST("capitals agree with Windows in the scripts people write") {
    for (const auto& [from, to] : {std::pair{0, 0x180}, {0x384, 0x3CF}, {0x400, 0x524}, {0x1E00, 0x1E96}, {0x1EA0, 0x1F00}, {0x4E00, 0x4E80}, {0x3040, 0x3100}}) {
        for (int c = from; c < to; ++c) {
            wchar_t big = static_cast<wchar_t>(c);
            LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE | LCMAP_LINGUISTIC_CASING, &big, 1, &big, 1, nullptr, nullptr, 0);
            // Windows leaves these alone, whose capitals are in another block.
            if (c == 0xB5 || c == 0x131 || c == 0x17F || c == 0x3C2) continue;
            if (upper(static_cast<std::uint32_t>(c)) != big) std::printf("%x -> %x, not %x\n", c, static_cast<unsigned>(big), upper(static_cast<std::uint32_t>(c)));
            CHECK(upper(static_cast<std::uint32_t>(c)) == big);
        }
    }
}

TEST("kinds go by the last ending, whatever its case, and what trance cannot decode is none") {
    CHECK(kind_of("A.JPG") == Kind::Picture && kind_of("a.b.gif") == Kind::Clip && kind_of("Notes.TXT") == Kind::Words && kind_of("a.PATTERN") == Kind::Pattern);
    for (const char* n : {"x.mp4", "x.heic", "x.aiff", "x.mp3", "a.tga", "a.qoi", "a.psd", "a.hdr", "a.ppm", "a.pgm", "a.pnm"}) CHECK(kind_of(n) == Kind::Unreadable);
    for (const char* n : {"README", "x.png.crdownload", "x.png~", "Thumbs.db", "", "x."}) CHECK(kind_of(n) == Kind::Junk);
}

TEST("skip rules") {
    const auto fits = [](string_view name, const char* rule) { return skipped(name, {rule}); };
    CHECK(fits("Beach.gif", "*.gif") && fits("beach.gif", "BEACH.GIF") && fits("\xC3\xA9.png", "?.png") && fits("abcabd", "*ab?"));
    CHECK(!fits("beach.gif", "*.png") && !fits("beach.gif", "beach") && !fits("a", "") && fits("", "*") && fits("x", "**"));
    // A rule made to be slow is not.
    CHECK(!fits(string(2000, 'a'), "*a*a*a*a*a*a*a*a*a*b"));
}

// Real files, real events and real time, in a temporary folder.
struct Real {
    string top;
    std::unique_ptr<Folder> f;
    Copy c;
    string why;
    Real() {
        wchar_t temp[MAX_PATH];
        GetTempPathW(MAX_PATH, temp);
        narrow(temp, top);
        static int n = 0;
        top += "trance show test " + std::to_string(GetCurrentProcessId()) + " " + std::to_string(++n);
        for (char& ch : top) ch = ch == '\\' ? '/' : ch;
        make(top);
    }
    ~Real() {
        f.reset();
        remove(top);
    }
    static void make(const string& folder) {
        if (folder.ends_with(':') || CreateDirectoryW(wide_path(folder).c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS) return;
        make(folder.substr(0, folder.rfind('/')));
        CreateDirectoryW(wide_path(folder).c_str(), nullptr);
    }
    static HANDLE begin(const string& path) { return CreateFileW(wide_path(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr); }
    static void put(const string& path, string_view bytes) {
        make(path.substr(0, path.rfind('/')));
        const HANDLE h = begin(path);
        DWORD done = 0;
        WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &done, nullptr);
        CloseHandle(h);
    }
    static bool move(const string& a, const string& b) { return MoveFileExW(wide_path(a).c_str(), wide_path(b).c_str(), MOVEFILE_REPLACE_EXISTING) != 0; }
    static void remove(const string& folder) {
        std::vector<Found> all;
        windows().list(folder, all);
        for (const Found& e : all) {
            if (e.what == What::Folder) {
                remove(folder + "/" + e.name);
            } else {
                DeleteFileW(wide_path(folder + "/" + e.name).c_str());
            }
        }
        RemoveDirectoryW(wide_path(folder).c_str());
    }
    void open(const string& path) { f = Folder::open(path, {.check = picky, .builtin = {}}, why); }
    // Waits as a program does, on the event and the time that the folder names.
    void wait() {
        const std::uint64_t now = core::now_ns(), due = f->due();
        const DWORD ms = due <= now ? 0 : static_cast<DWORD>((due - now) / 1'000'000 + 1);
        if (void* e = f->event()) {
            WaitForSingleObject(e, ms);
        } else {
            Sleep(ms);
        }
    }
    std::size_t turn() {
        const auto u = f->poll();
        if (u) c.take(*u);
        return u.has_value();
    }
    // Whether `done` came to be within ten seconds.
    template <class F>
    bool until(F&& done) {
        const std::uint64_t end = core::now_ns() + 10'000'000'000;
        while (core::now_ns() < end) {
            turn();
            if (!f->opening() && done()) return true;
            wait();
        }
        return false;
    }
    // Lets anything still on its way arrive, and counts what it changes.
    std::size_t quietly() {
        std::size_t n = 0;
        for (int i = 0; i < 60; ++i) {
            n += turn();
            Sleep(10);
        }
        return n;
    }
    std::size_t count() const {
        std::size_t n = 0;
        for (const auto& [id, t] : c.themes) n += t.pictures.size();
        return n;
    }
};

TEST("files and folders on a real disk, as they change") {
    Real r;
    const string s = r.top + "/s\xC3\xA9"
                             "ance", ete = s + "/coast/\xC3\xA9t\xC3\xA9.png";
    r.put(ete, "1");
    r.put(s + "/coast/a.png", "1");
    r.put(s + "/woods/w.png", "1");
    r.open(s);
    CHECK(r.f && r.f->event());
    CHECK(r.until([&] { return r.c.themes.size() == 2; }));
    CHECK(paths(r.c.named("coast").pictures) == "coast/a.png coast/\xC3\xA9t\xC3\xA9.png");
    const auto woods = r.c.named("woods");
    CHECK(r.quietly() == 0);
    // Written in place, and saved the way editors do: a new file moved over the old one.
    const auto old = r.c.named("coast").pictures[1];
    r.put(ete, "two");
    CHECK(r.until([&] { return r.c.named("coast").pictures[1].rev == 2; }));
    r.put(ete + ".tmp", "three");
    CHECK(r.move(ete + ".tmp", ete));
    CHECK(r.until([&] { return r.c.named("coast").pictures[1].rev == 3; }));
    CHECK(r.c.named("coast").pictures[1].id == old.id && r.c.named("coast").pictures.size() == 2);
    CHECK(r.move(s + "/coast/a.png", s + "/coast/b.png"));
    CHECK(r.until([&] { return r.c.named("coast").pictures[0].path == "coast/b.png"; }));
    // A folder that is moved in whole is one event, however much is in it.
    r.put(r.top + "/deep/er/x.png", "1");
    r.put(r.top + "/deep/y.png", "1");
    CHECK(r.move(r.top + "/deep", s + "/deep"));
    CHECK(r.until([&] { return r.c.named("deep/er").pictures.size() == 1 && r.c.named("deep").pictures.size() == 1; }));
    CHECK(r.move(s + "/deep", s + "/deeper"));
    CHECK(r.until([&] { return r.c.named("deeper/er").pictures.size() == 1 && r.c.named("deep").name.empty(); }));
    r.remove(s + "/deeper");
    CHECK(r.until([&] { return r.c.themes.size() == 2; }));
    // Through all of that the other theme was never touched.
    CHECK(r.c.named("woods") == woods);
    // Saving leaves whatever has the name of its temporary file alone.
    r.put(s + "/show.json", "{ \"fps\": 42 }");
    r.put(s + "/show.json.tmp", "mine");
    CHECK(r.until([&] { return r.f->show().fps == 42; }));
    core::Misread why;
    CHECK(!r.f->change(*core::read_json("{\"fps\":43}", why)) && !r.f->save());
    string kept, saved;
    CHECK(!windows().read(s + "/show.json.tmp", 100, kept) && kept == "mine");
    CHECK(!windows().read(s + "/show.json", 100, saved) && saved == "{ \"fps\": 43 }");
    r.quietly();
    CHECK(r.quietly() == 0);
}

TEST("a file is not used while it is still being written") {
    Real r;
    r.put(r.top + "/a.png", "1");
    r.open(r.top);
    CHECK(r.until([&] { return r.count() == 1; }));
    const HANDLE h = r.begin(r.top + "/slow.png");
    DWORD done = 0;
    WriteFile(h, "half", 4, &done, nullptr);
    const std::size_t early = r.quietly();
    WriteFile(h, " and half", 9, &done, nullptr);
    CloseHandle(h);
    CHECK(early == 0 && r.count() == 1);
    CHECK(r.until([&] { return r.count() == 2; }));
    CHECK(r.c.named("/").pictures[1].rev == 1 && r.quietly() == 0);
}

TEST("more changes at once than Windows will remember") {
    Real r;
    r.put(r.top + "/a/first.png", "1");
    r.open(r.top);
    CHECK(r.until([&] { return r.count() == 1; }));
    const auto name = [&](int i) { return r.top + "/a/a rather long name for a picture, number " + std::to_string(i) + ".png"; };
    // Nobody listens meanwhile, so what Windows keeps for us overflows.
    for (int i = 0; i < 1500; ++i) CloseHandle(r.begin(name(i)));
    CHECK(r.until([&] { return r.count() == 1501; }));
    for (int i = 0; i < 1500; ++i) DeleteFileW(wide_path(name(i)).c_str());
    CHECK(r.until([&] { return r.count() == 1; }));
    CHECK(r.c.named("a").pictures[0].rev == 1);
}

TEST("the show's own folder is moved away and brought back") {
    Real r;
    const string s = r.top + "/s";
    r.put(s + "/a/x.png", "1");
    r.open(s);
    CHECK(r.until([&] { return r.count() == 1; }));
    const Copy was = r.c;
    CHECK(r.move(s, s + ".away"));
    CHECK(r.until([&] { return r.f->notes().size() == 1; }));
    CHECK(r.c.themes == was.themes);
    CHECK(r.move(s + ".away", s));
    r.put(s + "/a/y.png", "1");
    CHECK(r.until([&] { return r.count() == 2 && r.f->notes().empty(); }));
    CHECK(r.c.named("a").pictures[0] == was.named("a").pictures[0]);
    // Watching again, not only looking now and then.
    CHECK(r.f->event());
    r.remove(s);
    CHECK(r.until([&] { return r.f->notes().size() == 1; }));
    r.put(s + "/a/z.png", "1");
    CHECK(r.until([&] { return paths(r.c.named("a").pictures) == "a/z.png" && r.f->notes().empty(); }));
}

TEST("paths longer than Windows used to take") {
    Real r;
    string s = r.top;
    for (int i = 0; i < 5; ++i) s += "/" + string(60, static_cast<char>('a' + i));
    r.put(s + "/x.png", "1");
    r.put(s + "/show.json", "{}");
    r.open(s);
    CHECK(r.f && r.until([&] { return r.count() == 1; }));
    core::Misread why;
    CHECK(!r.f->change(*core::read_json("{\"fps\":43}", why)) && !r.f->save());
}

// ---- Sessions of the old version ----

constexpr string_view BUILTINS[] = {"accelerate", "slow_flash", "sub_text", "flash_text", "simple", "super_parallel", "animation", "super_fast"};

// What the old version wrote for a folder it had just been given.
constexpr string_view FRESH = R"##({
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
  "theme_map": { "/root/": { "scan": "." } }, "theme_scan_root": "." })##";

constexpr string_view FULL = R"##({ "format": "trance-session", "format_version": 1, "first_playlist_item": "start", "_note": "mine",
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
        "Calm: slow": { "global_fps": 60, "reverse_spiral_direction": true, "enabled_theme": [ { "theme_name": "coast", "pinned": true } ], "colour": 1 } } })##";

core::Show shown(const Made& m) {
    core::Misread why;
    const auto s = core::read_show(m.text, why);
    CHECK(s.has_value());
    return s.value_or(core::Show{});
}
template <class T>
const T* called(const core::Named<T>& all, string_view name) {
    for (const auto& [n, v] : all) {
        if (n == name) return &v;
    }
    return nullptr;
}

TEST("a plain session loses nothing") {
    string why;
    const auto c = convert(FRESH, BUILTINS, why);
    CHECK(c && c->lost.empty() && c->files.size() == 1 && c->files[0].path == "show.json");
    // All of it is as a show is anyway, but for the drone, which keeps its level.
    CHECK(shown(c->files[0]) == core::Show{.sound = {.bed_db = -28}});
}

TEST("a full session says what became of everything") {
    string why;
    const auto c = convert(FULL, BUILTINS, why);
    CHECK(c && c->files.size() == 3 && c->files[0].path == "show.json" && c->files[1].path == "main.json" && c->files[2].path == "pics/words from the session.txt");
    CHECK(c->files[2].text == "LET GO\nCAF\xC3\x89\n");
    const core::Show calm = shown(c->files[0]), main = shown(c->files[1]);
    CHECK(calm.fps == 60 && calm.spiral.reverse && calm.zoom == 0 && calm.themes.size() == 3);
    CHECK(*called(calm.themes, "media/coast") == core::Theme{.only = true, .inherit = true, .skip = {"x.png"}});
    CHECK(!called(calm.themes, "pics")->on && !called(calm.themes, "media")->on);
    // Nothing was chosen among the patterns, so all play, but not the other program's own.
    CHECK(calm.patterns.size() == 1 && !called(calm.patterns, "patterns/mine")->on);
    CHECK(main.fps == 240 && main.zoom == 1 && called(main.themes, "pics")->weight == 3);
    CHECK(called(main.patterns, "simple")->weight == 2 && called(main.patterns, "animation")->only && !called(main.patterns, "super_fast")->on);
    CHECK(*called(main.patterns, "patterns/mine") == core::PatternChoice{.weight = 4});
    string all;
    for (const string& l : c->lost) all += l + "\n";
    for (const char* word : {"playlist (start, one, two)", "music\\a.mp3. Trance plays no sound files: its only sound is the drone.", "mood", "\"media\" used to be", "folders added later",
                             "other/y.png", "2 folders (a, b)", "outside the session's own", "called \"colour\"", "ends in .pattern", "plays alone", "whole folder",
                             "words from the session.txt", "sounds of the theme \"picked\" are not"}) {
        CHECK(all.find(word) != string::npos);
    }
    CHECK(all.find("_note") == string::npos);
}

TEST("what is not a session is refused, and a hollow one breaks nothing") {
    string why;
    for (const char* bad : {"", "{", "[]", "7", R"({"format":"trance-system"})", R"({"format":"trance-session","format_version":9})"}) CHECK(!convert(bad, BUILTINS, why) && !why.empty());
    for (const char* hollow : {R"({"format":"trance-session"})", R"({"format":"trance-session","playlist":[],"program_map":7,"theme_map":{"a":3},"theme_scan_root":[]})"}) {
        CHECK(convert(hollow, BUILTINS, why)->files.empty());
    }
    const auto wrong = convert(
        R"({"format":"trance-session","first_playlist_item":"a","playlist":{"a":{"subroutine":["a"]}},"program_map":{"../../x":{"global_fps":"no","enabled_theme":{},"entrainment":{"layer":[1]},"spiral_colour_a":"red","visual_type":[[]]}, "CON":{}}})",
        BUILTINS, why);
    CHECK(wrong && wrong->files.size() == 2 && wrong->files[0].path == "show.json" && wrong->files[1].path == "program CON.json");
    for (const Made& m : wrong->files) shown(m);
}

TEST("tones an old program had out of range come across as near as a show allows") {
    string why;
    const auto c = convert(
        R"({"format":"trance-session","first_playlist_item":"a","playlist":{"a":{"standard":{"program":"p"}}},"program_map":{"p":{"entrainment":{"master_db":3,"layer":[{"center_hz":1500,"binaural_hz":-2,"pulse_hz":99,"amplitude_db":6},{"center_hz":4}]}}}})",
        BUILTINS, why);
    const core::Show s = shown(c->files[0]);
    CHECK(c->lost.size() == 1 && c->lost[0].find("too low to hear") != string::npos);
    CHECK(s.sound.bed_db == -6 && s.sound.bed == std::vector<core::Tone>{{1000, 0, 40, 0}});
}

}  // namespace

// With a folder: how long it takes to know it, as blood/show/probe.blood measures it.
static int measure(const char* folder) {
    const auto start = core::now_ns();
    const auto ms = [&] { return static_cast<double>(core::now_ns() - start) / 1e6; };
    std::string why;
    const auto f = Folder::open(folder, {.check = picky, .builtin = {}}, why);
    if (!f) {
        std::puts(why.c_str());
        return 1;
    }
    const double opened = ms();
    double first = 0, turn = 0;
    std::size_t files = 0;
    do {
        const double from = ms();
        const auto u = f->poll();
        turn = std::max(turn, ms() - from);
        if (!first && u && !u->themes.empty()) first = ms();
    } while (f->more());
    const double all = ms();
    for (const auto& t : f->themes()) files += t ? t->pictures.size() : 0;
    std::printf("open %.2f ms, first theme %.2f ms, everything %.2f ms, longest turn %.2f ms, %zu pictures\n", opened, first, all, turn, files);
    return 0;
}

int main(int count, char** words) { return count == 2 ? measure(words[1]) : check::run(); }
