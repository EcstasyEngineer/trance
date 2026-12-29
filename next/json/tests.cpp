#include "json/check.h"
#include "json/json.h"

using core::Json;
using std::string;

namespace {

core::Misread why;
Json value(const char* s) { return core::read_json(s, why).value_or(Json{}); }
std::optional<core::Show> show(const char* file, const char* changes = "{}") { return json::resolve(file, value(changes), why); }

TEST("no file at all is a complete show") { CHECK(show("") == core::Show{}); }

TEST("a change covers the file and null uncovers it") {
    const char* file = R"({"fps":90,"themes":{"coast":{"weight":3}}})";
    Json changes = core::overlay(json::object(), value(R"({"fps":60,"themes":{"coast":{"on":false}}})"));
    auto s = json::resolve(file, changes, why);
    CHECK(s && s->fps == 60 && !s->themes[0].second.on && s->themes[0].second.weight == 3);
    changes = core::overlay(std::move(changes), value(R"({"fps":null})"));
    s = json::resolve(file, changes, why);
    CHECK(s && s->fps == 90 && !s->themes[0].second.on);
}

TEST("nothing out of range can be read, and it is refused by name") {
    const std::pair<const char*, const char*> all[] = {{R"({"fps":0})", "fps"}, {R"({"zoom":2})", "zoom"}, {R"({"opacity":-0.1})", "opacity"},
        {R"({"sound":{"bed_db":40}})", "bed_db"}, {R"({"sound":{"bed":[{"hz":5}]}})", "hz"}, {R"({"fsp":60})", "fsp"}};
    for (const auto& [text, name] : all) {
        CHECK(!core::read_show(text, why) && why.why.find(name) != string::npos);
        CHECK(!show("", text));
    }
}

TEST("themes change every 20 seconds unless the show says otherwise") {
    CHECK(core::Show{}.theme_change == core::Turn::Time && core::Show{}.theme_seconds == 20);
    CHECK(show(R"({"theme_change":"off"})")->theme_change == core::Turn::Off);
}

TEST("a drone has at most 16 tones, and a show without one has the first") {
    core::Show s;
    CHECK(s.sound.bed.size() == 2 && s.sound.bed[0].hz == 312);
    s.sound.bed.assign(16, {});
    CHECK(core::read_show(core::write(s), why) == s);
    s.sound.bed.emplace_back();
    CHECK(!core::read_show(core::write(s), why) && why.why.find("at most 16 tones") != string::npos);
    CHECK(show(R"({"sound":{"bed":[]}})")->sound.bed.empty());
}

TEST("a request says how long inputs take, or leaves it at a second") {
    const auto over = [](const char* line) {
        const auto r = core::read_request(line, true, why);
        return r ? std::get<core::ask::Change>(*r).over : -1.0f;
    };
    CHECK(over(R"({"change":{"show":{}}})") == core::GLIDE);
    CHECK(over(R"({"change":{"show":{},"over":600}})") == 600);
    CHECK(over(R"({"change":{"show":{},"over":-1}})") == -1);
}

TEST("a remote cannot name files, open folders or end the player") {
    for (const char* line : {R"({"see":{"path":"a.png"}})", R"({"open":{"folder":"x"}})", R"("quit")"}) {
        CHECK(core::read_request(line, false, why) && !core::read_request(line, true, why));
    }
}

TEST("a theme is brought in by name, also from afar, and an older player would refuse the word") {
    const std::string line = core::write(core::Request{core::ask::Bring{"coast/night"}});
    CHECK(line == R"({"bring":{"theme":"coast/night"}})");
    for (const bool remote : {false, true}) {
        const auto r = core::read_request(line, remote, why);
        CHECK(r && std::get<core::ask::Bring>(*r).theme == "coast/night");
    }
    CHECK(!core::read_request(R"({"bring":{}})", true, why) && !core::read_request(R"("bring")", true, why));
    // How any version answers a word that it does not know; `tist` and the menus look for this.
    CHECK(!core::read_request(R"({"later":{"theme":"x"}})", true, why) && why.why.find("a request") != std::string::npos);
}

TEST("answers come back as they were, a picture too, and what a newer player adds does no harm") {
    core::reply::Picture p;
    for (int i = 0; i < 5; ++i) {
        const auto back = core::read_reply(core::write(core::Reply(p)), why);
        CHECK(back && std::get<core::reply::Picture>(*back).png == p.png);
        p.png.push_back(static_cast<std::uint8_t>(250 + i));
    }
    CHECK(core::write(core::Reply(p)) == R"({"picture":"+vv8/f4="})");
    const auto e = core::read_reply(R"({"error":{"why":{"text":"no","new":[1,{}]}}})", why);
    CHECK(e && std::get<core::reply::Error>(*e).why.text == "no");
    for (const char* bad : {"", "3", R"({"source":{}})", R"({"picture":"a"})", R"({"picture":"????"})", R"({"error":3})", R"("ok" x)"}) CHECK(!core::read_reply(bad, why));
}

TEST("a show whose tones do not move together says nothing of it, for those who do not know the word") {
    core::Show s;
    CHECK(core::write(s).find("link") == std::string::npos);
    s.sound.link = 0.5f;
    CHECK(core::write(s).find("\"link\":0.5") != std::string::npos);
}

TEST("text that is not UTF-8 does not get in, and neither does endless nesting") {
    CHECK(!core::read_json("\"\xff\"", why) && !core::read_json("\"\xc0\xaf\"", why) && !core::read_json("\"\xed\xa0\x80\"", why) && !core::read_json("\"\xe2\x82\"", why));
    CHECK(core::read_json("\"\xf0\x9f\x98\x80\"", why));
    CHECK(!core::read_json(string(100000, '['), why) && !core::read_json(string(100000, '{'), why));
}

TEST("saving changes only what was changed, however often") {
    string file = "{\r\n\t\"fps\" : 90,\r\n\t\"zoom\":0.50\r\n}\r\n";
    file = core::merged(file, value(R"({"fps":60})"));
    CHECK(file == "{\r\n\t\"fps\" : 60,\r\n\t\"zoom\":0.50\r\n}\r\n");
    file = core::merged(file, value(R"({"themes":{"a":{"on":false}}})"));
    CHECK(core::read_show(file, why) && file.starts_with("{\r\n\t\"fps\" : 60,\r\n\t\"zoom\":0.50,\r\n\t\"themes\":{"));
    CHECK(core::merged(file, value(R"({"themes":{"a":{"on":false}}})")) == file);
}

TEST("lines and columns count from 1, and by characters") {
    CHECK(json::line_of("a\n\xc3\xa9x", 4) == std::pair<std::size_t, std::size_t>(2, 2));
    CHECK(json::place_of(R"({"a":{"b":7}})", {"a", "b"}) == 10 && json::place_of("{}", {"a"}) == 0);
}

}  // namespace

int main() { return check::run(); }
