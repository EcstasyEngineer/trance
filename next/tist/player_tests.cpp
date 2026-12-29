// The console and an agent against the stand-in player, over a real pipe and this computer's loopback address.
#include "core/clock.h"
#include "core/codec.h"
#include "tist/link.h"
#include "tist/mcp.h"
#include "tist/stand_in.h"
#include "wire/free_ports.h"
#include "tist/tests.h"
#include "trance/moving.h"
#include "trance/tiny_webm.h"

using namespace tist;

namespace {

// One line at the console, and what it printed.
string typed(Player& p, string_view line) {
    try {
        return obey(p, split_words(line), line, false).text;
    } catch (const Trouble& t) {
        return "refused: " + t.why;
    }
}

// One tool call by an agent: the text or the kind of picture that came back.
string called(string_view tool, string_view arguments, const string& pick) {
    const string line = "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"" + string(tool) + "\",\"arguments\":" + string(arguments) + "}}";
    const string raw = message(line, {pick, "", ""});
    core::Misread why;
    const auto v = core::read_json(raw, why);
    const Json* done = v ? part(*v, "result") : nullptr;
    const Json* content = done ? part(*done, "content") : nullptr;
    if (!content || content->items.empty()) return raw;
    const Json& first = content->items[0];
    const string said = part(first, "text") ? part(first, "text")->text : part(first, "mimeType")->text + " of " + std::to_string(part(first, "data")->text.size()) + " characters";
    return (part(*done, "isError") ? "refused: " : "") + said;
}

std::uint16_t port(int k) {
    static const int first = check::free_ports(L"trance.test-tist", 47000, 4, 900);
    return static_cast<std::uint16_t>(first + k);
}

Answer hear(Link& l) {
    for (const ULONGLONG start = GetTickCount64(); GetTickCount64() - start < 12000;) {
        while (auto a = l.hear()) {
            // Notices come whenever they like.
            if (!std::holds_alternative<answer::Changed>(*a)) return std::move(*a);
        }
        const auto all = l.ready();
        if (!all.empty()) WaitForMultipleObjects(static_cast<DWORD>(all.size()), all.data(), FALSE, std::min<DWORD>(l.rest(), 1000));
    }
    return answer::Gone{"nothing came"};
}
Answer put(Link& l, Question q) {
    l.ask(std::move(q));
    return hear(l);
}
// What came back, as text: a reply as JSON, or what else it was.
string said(const Answer& a) {
    if (const auto* r = std::get_if<answer::Reply>(&a)) {
        const auto* e = std::get_if<core::reply::Error>(&r->reply);
        return e ? "refused: " + e->why.text : core::write(r->reply);
    }
    if (const auto* j = std::get_if<answer::Joined>(&a)) return "joined " + j->name + (j->remote ? " far" : " here") + j->trouble;
    if (const auto* g = std::get_if<answer::Gone>(&a)) return "gone: " + g->why;
    return "found";
}
question::Do want(core::Request r) { return {std::move(r)}; }
core::Request fps(int n) { return core::ask::Change{object({{"fps", whole_number(static_cast<std::uint64_t>(n))}})}; }

}  // namespace

TEST("a person changes a running player through the pipe") {
    const Folder f;
    furnish(f);
    StandIn player(door(45), f.path);
    CHECK(player.good());
    const auto p = Player::to({std::to_string(door(45)), "", ""});
    const auto told = [](bool ok, string_view line, const string& got) {
        if (!ok) std::printf("after \"%.*s\" it said: %s\n", static_cast<int>(line.size()), line.data(), got.c_str());
        return ok;
    };
    const auto is = [&](string_view line, string_view text) { const string got = typed(*p, line); CHECK(told(got == text, line, got)); };
    const auto includes = [&](string_view line, string_view text) { const string got = typed(*p, line); CHECK(told(has(got, text), line, got)); };
    is("fps", "fps  100\n");
    is("fps 60", "fps  60\n");
    is("fps 600", "refused: fps takes a whole number from 1 to 240, not 600");
    is("themes.coast/night 2.5.on false", "themes.coast/night 2.5.on  false\n");
    includes("look", "unsaved");
    includes("look", "coast/night 2.5 (off)");
    is("fps null", "fps  100\n");
    is("reset", "back to the file\n");
    is("themes.coast/night 2.5.on", "themes.coast/night 2.5.on  true\n");
    is("fsp 60", "refused: no setting or command is called fsp; did you mean fps?");
    is("look now", "refused: look takes nothing after it");
    // Steering. The player takes an input there by itself; other numbers are sent step by step.
    is("inputs.depth", "inputs.depth  0.4  (0 to 0.9)\n");
    const std::uint64_t start = core::now_ns();
    includes("inputs.depth 0.75 over 30s", "on its way to 0.75");
    CHECK(core::now_ns() - start < 1'000'000'000);
    is("fps 90 over 300ms", "fps  90\n");
    CHECK(core::now_ns() - start >= 300'000'000);
    is("inputs.stay 0.2s over 0s", "inputs.stay  0.2s  (0.1s to 2s; 0.5s if left alone)\n");
    includes("inputs.stay 9", "note: stay goes from 0.1s to 2s in this pattern, so it stops at 2s\n");
    // How themes change, and the next one.
    is("theme_change chance", "theme_change  chance\n");
    is("theme_seconds 45s", "theme_seconds  45.0\n");
    is("theme_chance 2", "refused: theme_chance takes a number from 0 to 1, not 2");
    const string before = typed(*p, "look");
    includes("next", "the next theme");
    includes("look", "loading   the next theme");
    Sleep(500);
    CHECK(!has(typed(*p, "look"), before.substr(before.find("playing"), before.find('\n', before.find("playing")) - before.find("playing"))));
    // The drones.
    CHECK(typed(*p, "drone").starts_with("drone  bimbo-drone\nthere are bimbo-drone, reactor,"));
    is("drone warm", "drone  warm\n");
    is("drone wram", "refused: no drone is called wram; did you mean warm?");
    includes("sound.bed hz 100", "100.0");
    CHECK(typed(*p, "drone").starts_with("drone  your own"));
    string many = "sound.bed hz 100";
    for (int i = 0; i < 16; ++i) many += " / hz 100";
    includes(many, "at most 16 tones");
    includes("inputs.depth 7", "note: depth goes from 0 to 0.9 in this pattern, so it stops at 0.9\n");
    includes("inputs.depht 1", "note: the playing pattern does not read depht; it reads depth, stay\n");
    // Patterns: one the show has, one in a file, one with a mistake.
    is("read drift", SEA);
    includes("read parallel", "pattern parallel for");
    is("read driftt", "refused: nothing in patterns is called driftt; did you mean drift?");
    includes("play parallel", "playing   parallel");
    includes("look", "\nheld ");
    includes("look", "inputs.swirl");
    is("play", "back to the show's own patterns\n");
    CHECK(!has(typed(*p, "look"), "\nheld "));
    f.put("tries/mine.txt", "pattern mine for 1s { every 0.1s { image } }");
    includes("play " + f.path + "/tries/mine.txt", "playing   mine");
    f.put("tries/bad.txt", "pattern bad for 1s {\n  every 8 { image }\n}");
    const string bad = typed(*p, "play " + f.path + "/tries/bad.txt");
    CHECK(has(bad, "bad.txt:2:") && has(bad, "\n    every 8 { image }\n") && bad.ends_with("^"));
    includes("look", "playing   mine");
    includes("play nowhere.pattern", "refused: cannot read nowhere.pattern");
    // Written only when asked, and what the owner wrote stays.
    is("fps 60", "fps  60\n");
    is("save", "saved\n");
    CHECK(has(f.get("show.json"), "\"fps\": 60"));
    includes("open " + f.path + "/not there", "refused: there is no ");
    is("quit", "the player quit\n");
}

TEST("an agent looks, changes and sees through the pipe") {
    const Folder f;
    furnish(f);
    StandIn player(door(49), f.path);
    const string pick = std::to_string(door(49));
    const auto p = Player::to({pick, "", ""});
    const auto begins = [&](string_view tool, string_view arguments, string_view text) { CHECK(called(tool, arguments, pick).starts_with(text)); };
    const auto includes = [&](string_view tool, string_view arguments, string_view text) { CHECK(has(called(tool, arguments, pick), text)); };
    begins("look", "{}", "{\"show\":{\"screen\":\"full\"");
    // With several players an agent says which, whatever the program was started with.
    CHECK(has(called("look", "{\"player\":\"" + pick + "\"}", "nobody"), "\"low\":0.0,\"high\":0.9") && has(called("look", "{\"player\":" + pick + "}", "nobody"), "\"show\""));
    CHECK(called("look", "{\"guide\":true}", "nobody") == GUIDE && called("look", "{\"pattern\":\"drift\"}", pick) == SEA);
    begins("look", "{\"patern\":\"drift\"}", "refused: ");
    begins("change", "{\"next\":\"coast\"}", "coast comes next");
    CHECK(called("change", "{\"next\":\"cost\"}", pick) == "refused: nothing in themes is called cost; did you mean coast?");
    begins("change", "{\"show\":{\"fps\":60,\"themes\":{\"coast\":{\"on\":false}}}}", "changed\n");
    begins("change", "{\"show\":{\"inputs\":{\"depth\":0.5}},\"over\":0.2,\"save\":true}", "changed, saved\n");
    CHECK(typed(*p, "fps") == "fps  60\n" && has(typed(*p, "inputs.depth"), "0.5"));
    begins("change", "{\"show\":{\"fsp\":60}}", "refused: ");
    begins("change", "{\"fps\":60}", "refused: ");
    begins("change", "{}", "refused: nothing to change");
    CHECK(called("change", "{\"show\":{\"themes\":{\"cost\":{\"on\":false}}}}", pick) == "refused: nothing in themes is called cost; did you mean coast?");
    begins("change", "{\"show\":{\"inputs\":{\"depht\":1}}}", "changed\nnote: the playing pattern does not read depht");
    const string tried = called("change", "{\"play\":\"pattern mine for 1s {\\n  input hue 0..5 = 2\\n  every 0.1s { image }\\n  spiral speed hue\\n}\"}", pick);
    CHECK(tried.starts_with("holding the pattern\n") && has(tried, "inputs.hue 2  (0 to 5)"));
    includes("change", "{\"play\":\"pattern bad for 1s {\\n  every 8 { image }\\n}\"}", "\n    every 8 { image }\n");
    includes("change", "{\"play\":\"parallel\"}", "inputs.swirl");
    begins("change", "{\"play\":\"\"}", "back to");
    begins("change", "{\"next\":true,\"drone\":\"sacred\"}", "the drone is sacred, the next theme comes");
    CHECK(typed(*p, "drone").starts_with("drone  sacred"));
    begins("change", "{\"drone\":\"hum\"}", "refused: no drone is called hum");
    includes("change", "{\"show\":{\"inputs\":{\"depth\":0.1}},\"over\":600}", "on its way to 0.1");
    includes("change", "{\"show\":{\"fps\":90},\"over\":600}", "only inputs can take longer than 45 seconds");
    CHECK(called("change", "{\"show\":{\"fps\":900}}", pick) == "refused: fps goes from 1 to 240");
    includes("change", "{\"show\":{\"screen\":\"hidden\"}}", "hidden and silent");
    begins("see", "{}", "image/jpeg of ");
    includes("dance", "{}", "there are look, change and see");
}

TEST("without a player, everything says so and nothing hangs") {
    const auto p = Player::to({"no such folder anywhere", "", ""});
    CHECK(typed(*p, "fps").starts_with("refused: no") && called("look", "{}", "no such folder anywhere").starts_with("refused: no"));
}

TEST("the menus' connection reaches a player over the network, steers it, and comes back after a break") {
    const Folder f;
    furnish(f);
    StandIn player(door(53), f.path, port(0));
    const string place = "127.0.0.1:" + std::to_string(port(0)), book = f.path + "\\computers.json";
    Link l(book);
    CHECK(has(said(put(l, question::Call{place, "K7QD-M2XP-9RTW-4HJD"})), "does not accept that pairing code"));
    CHECK(said(put(l, question::Call{place, "k7qd m2xp 9rtw 4hjc"})) == "joined " + place + " far");
    // The folder comes without the way to it.
    const string looked = said(put(l, want(core::ask::Look{})));
    CHECK(has(looked, "\"folder\":\"trance-tist-") && has(looked, "\"drift\""));
    CHECK(said(put(l, want(fps(77)))) == "\"ok\"" && has(said(put(l, want(core::ask::Look{}))), "\"fps\":77"));
    const string far_too_fast = said(put(l, want(fps(7777))));
    CHECK(far_too_fast.starts_with("refused: ") && has(far_too_fast, "fps"));
    const Answer seen = put(l, want(core::ask::Picture{320}));
    const auto* reply = std::get_if<answer::Reply>(&seen);
    const auto* png = reply ? std::get_if<core::reply::Picture>(&reply->reply) : nullptr;
    CHECK(png && png->png.size() > 8 && png->png[1] == 'P');
    // Neither is anywhere in the menus of a remote, and the player would not understand them.
    CHECK(said(put(l, want(core::ask::Quit{}))).starts_with("refused: ") && said(put(l, want(core::ask::Open{"C:\\"}))).starts_with("refused: "));
    CHECK(has(said(put(l, want(core::ask::Save{}))), "not allowed remotes to save"));
    // There is no trance.exe beside this program.
    {
        Link none(book);
        CHECK(has(said(put(none, question::Start{f.path})), "gone: The player is not where it should be"));
    }
    // The next question calls again.
    l.lose();
    CHECK(has(said(put(l, want(core::ask::Look{}))), "\"fps\":77") && said(put(l, question::Leave{})) == "\"ok\"");
    // Choosing another while the first is still being called ends at the other.
    l.ask(question::Call{"127.0.0.1:1", string(CODE)});
    CHECK(said(put(l, question::Leave{})) == "\"ok\"" && said(put(l, question::Call{place, string(CODE)})) == "joined " + place + " far");
    CHECK(has(said(put(l, want(core::ask::Look{}))), "\"fps\":77") && computers_in(book) == Computers{{place, place, string(CODE)}});
    // A folder stands where the file should be: that is said, and the connection stands.
    Link other(f.path + "\\coast");
    CHECK(has(said(put(other, question::Call{place, string(CODE)})), "The pairing code could not be saved") && said(put(other, want(core::ask::Look{}))) != "");
    // On the same computer the pipe does it, and may quit.
    CHECK(said(put(l, question::Call{"#" + std::to_string(door(53)), ""})) == "joined This computer here" && said(put(l, want(core::ask::Quit{}))) == "\"ok\"");
    // On its way out it may still answer a question or two.
    string last;
    for (int i = 0; i < 200 && !last.starts_with("gone: "); ++i) {
        if (i) Sleep(10);
        last = said(put(l, want(core::ask::Look{})));
    }
    CHECK(last.starts_with("gone: "));
}

TEST("a command line reaches another computer too, and knows what it cannot do there") {
    const Folder f;
    furnish(f);
    StandIn player(door(57), f.path, port(1));
    const string place = "127.0.0.1:" + std::to_string(port(1)), book = f.path + "\\computers.json";
    CHECK(pair_in(book, {place, "K7QD-M2XP", "9RTW-4HJC"}).starts_with("paired with"));
    const Computers all = computers_in(book);
    CHECK(known(all, place) && known(all, place)->code == CODE);
    {
        const auto p = Player::to({"", place, string(CODE)});
        CHECK(typed(*p, "fps 66") == "fps  66\n" && typed(*p, "inputs.depth 0.75 over 20s").starts_with("inputs.depth  "));
        CHECK(typed(*p, "next").starts_with("the next theme") && typed(*p, "drone warm") == "drone  warm\n");
        CHECK(typed(*p, "next coast").starts_with("coast comes next") && has(typed(*p, "next cost"), "did you mean coast?"));
        CHECK(typed(*p, "quit").starts_with("refused: only someone at") && typed(*p, "open " + f.path).starts_with("refused: only someone at"));
        CHECK(has(typed(*p, "play parallel"), "playing   parallel") && typed(*p, "read drift") == SEA);
        CHECK(has(typed(*p, "see " + f.path + "\\seen.png"), "seen.png") && f.get("seen.png").starts_with("\x89PNG"));
    }
    const auto p = Player::to({std::to_string(door(57)), "", ""});
    CHECK(typed(*p, "fps") == "fps  66\n" && typed(*p, "quit") == "the player quit\n");
}

TEST("computers known, found and moved are one list") {
    const Computers known{{"living-room", "192.168.1.20", "A"}, {"attic", "attic", "B"}};
    const std::vector<wire::Nearby> near_ones{{"LIVING-ROOM", "192.168.1.77"}, {"", "192.168.1.5"}};
    const auto places = [](const std::vector<Seat>& seats) {
        Strings all;
        for (const Seat& s : seats) all.push_back(s.place);
        return all;
    };
    const auto seats = all_seats({}, known, near_ones, {"192.168.1.5"});
    CHECK((places(seats) == Strings{"192.168.1.77", "attic", "192.168.1.5"}) && seats[0].code == "A" && seats[2].code.empty() && seats[2].name == "192.168.1.5");
    // With a player here, this computer's own answers over the network are not listed again.
    CHECK((places(all_seats({{"On this computer", "#12", "", "", false}}, known, near_ones, {"192.168.1.5", "ATTIC"})) == Strings{"#12", "192.168.1.77"}));
    CHECK(with_one(known, {"Attic", "10.0.0.2", "C"}).size() == 2);
    CHECK(number_in("#12") == 12 && number_in("12") == 0 && number_in("#x") == 0 && sentence("it broke") == "It broke." && sentence("").empty());
}

TEST("a clip moves in the menus' previews, round and round") {
    const Folder f;
    string why;
    CHECK(write_file(f.path + "\\a.webm", {reinterpret_cast<const char*>(tiny_webm), sizeof tiny_webm}, why));
    auto film = trance::Moving::open(f.path + "/a.webm", why);
    CHECK(film);
    std::vector<std::vector<std::uint8_t>> seen;
    for (int i = 0; film && i < 5; ++i) {
        menu::Still s;
        float seconds = 0;
        CHECK(film->next(s, seconds) && s.w == 18 && s.h == 10 && s.rgba.size() == 720 && s.rgba[3] == 255 && seconds > 0);
        seen.push_back(std::move(s.rgba));
    }
    CHECK(seen.size() == 5 && seen[0] != seen[1] && seen[3] == seen[0] && seen[4] == seen[1]);
    film.reset();
    CHECK(DeleteFileW(wire::wide(f.path + "\\a.webm").c_str()));
    CHECK(!trance::Moving::open(f.path + "/show.json", why) && !why.empty());
}
