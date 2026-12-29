#include "tist/player.h"

#include <algorithm>

#include "core/clock.h"
#include "core/codec.h"
#include "json/json.h"
#include "tist/text.h"
#include "wire/wire.h"

namespace tist {

namespace {

using core::Reply;
using core::Request;
using Kind = wire::Error::Kind;

// How long an answer may take. The player answers between two frames; a picture or another folder takes longer.
constexpr DWORD SOON = 5000, LATER = 30000;
constexpr DWORD GLIDE_STEP = 33;
// How long a player gets to start.
constexpr DWORD START = 10000;
// Said to a person and to an agent, who both have something called `open`.
constexpr string_view NOBODY = "no player is running; open starts one on a folder";

template <class T>
bool is(const Request& r) {
    return std::holds_alternative<T>(r);
}

DWORD time_for(const Request& r) { return is<core::ask::See>(r) || is<core::ask::Open>(r) || is<core::ask::Picture>(r) ? LATER : SOON; }

// Those that run. Windows' list of pipes can miss one while it changes, so nobody is said to be missing after one look.
std::vector<std::uint32_t> running(const string& pick) {
    std::vector<std::uint32_t> all;
    const bool number = !pick.empty() && pick.find_first_not_of("0123456789") == string::npos;
    for (int look = 0; look < 3; ++look) {
        if (look) Sleep(10);
        for (std::uint32_t id : wire::players()) {
            if (std::find(all.begin(), all.end(), id) == all.end()) all.push_back(id);
        }
        if (!number ? !all.empty() : std::any_of(all.begin(), all.end(), [&](std::uint32_t id) { return std::to_string(id) == pick; })) break;
    }
    return all;
}

std::uint32_t find(const string& pick) {
    const auto all = running(pick);
    if (pick.empty() && all.size() == 1) return all[0];
    for (std::uint32_t id : all) {
        if (std::to_string(id) == pick) return id;
    }
    std::vector<std::pair<std::uint32_t, string>> found;
    for (std::uint32_t id : all) {
        const auto folder = folder_of(id);
        if (folder && lower(*folder).find(lower(pick)) != string::npos) found.emplace_back(id, *folder);
    }
    if (found.size() == 1) return found[0].first;
    if (found.empty()) {
        if (pick.empty() || all.empty()) throw Trouble{string(NOBODY), true};
        fail("none of the " + std::to_string(all.size()) + " running players is number " + pick + " or has " + pick + " in its folder");
    }
    string why = std::to_string(found.size()) + " players are running; say which with player, and its number or part of its folder:";
    for (const auto& [id, folder] : found) why += "\n  " + std::to_string(id) + "  " + folder;
    fail(why);
}

class Real final : public Player {
public:
    explicit Real(Target who) : who_(std::move(who)) {}

    bool remote() const override { return !who_.place.empty(); }

    Reply ask(const Request& r) override {
        wire::Error why;
        std::optional<Reply> reply;
        if (remote()) {
            if (is<core::ask::Open>(r) || is<core::ask::Quit>(r) || is<core::ask::See>(r)) fail("only someone at " + who_.place + " can do that");
            if (!kept_) kept_ = wire::Client::call(who_.place, who_.code, why, SOON);
            if (!kept_) throw Trouble{why.text(), why.kind == Kind::Unreachable};
            reply = kept_->ask(r, why, time_for(r));
            // One that broke is not used again.
            if (!reply) kept_.reset();
        } else {
            const auto c = wire::Client::connect(find(who_.pick), why);
            if (!c) throw Trouble{why.text(), why.kind == Kind::NoPlayer};
            reply = c->ask(r, why, time_for(r));
        }
        if (!reply) fail(why.text());
        return std::move(*reply);
    }

private:
    Target who_;
    std::unique_ptr<wire::Client> kept_;
};

}  // namespace

std::unique_ptr<Player> Player::to(Target who) { return std::make_unique<Real>(std::move(who)); }

std::optional<string> folder_of(std::uint32_t player) {
    wire::Error why;
    const auto c = wire::Client::connect(player, why);
    if (!c) return {};
    const auto reply = c->ask(core::ask::Look{}, why, SOON);
    const auto* look = reply ? std::get_if<core::reply::Look>(&*reply) : nullptr;
    return look ? look->now.folder : "(does not answer)";
}

void tell(Player& player, const Request& request) {
    const Reply reply = player.ask(request);
    if (const auto* e = std::get_if<core::reply::Error>(&reply)) fail(note_text(e->why));
}

void bring(Player& player, const string& theme) {
    const Sight s = sight(player);
    if (!contains(s.now.found_themes, theme)) throw unknown({"themes"}, theme, s.now.found_themes);
    const Reply reply = player.ask(core::ask::Bring{theme});
    const auto* e = std::get_if<core::reply::Error>(&reply);
    if (!e) return;
    // Its reader stops at the word.
    if (e->why.text.find("a request") != string::npos) fail("this trance is older and cannot be told which theme comes next; next alone works");
    fail(note_text(e->why));
}

Sight sight(Player& player) {
    Reply reply = player.ask(core::ask::Look{});
    if (const auto* e = std::get_if<core::reply::Error>(&reply)) fail(note_text(e->why));
    auto* look = std::get_if<core::reply::Look>(&reply);
    if (!look) fail("the player did not say what it is showing");
    return {look->show, std::move(look->now)};
}

std::vector<std::uint8_t> picture(Player& player, std::uint32_t side) {
    Reply reply = player.ask(core::ask::Picture{side});
    if (const auto* e = std::get_if<core::reply::Error>(&reply)) fail(e->why.text);
    auto* p = std::get_if<core::reply::Picture>(&reply);
    if (!p) fail("the player sent something unreadable: no picture");
    return std::move(p->png);
}

void change(Player& player, const Sight& s, const Json& patch, std::optional<float> over) {
    if (!over) {
        tell(player, core::ask::Change{patch});
        return;
    }
    Json rest = json::object();
    for (const auto& [name, value] : patch.members) {
        if (name == "inputs") {
            tell(player, core::ask::Change{object({{name, value}}), *over});
        } else {
            rest.members.emplace_back(name, value);
        }
    }
    if (rest.members.empty()) return;
    const double all = static_cast<double>(*over) * 1e9;
    const std::uint64_t start = core::now_ns();
    const Json from = s.whole();
    for (;;) {
        const double part_of = all == 0.0 ? 1.0 : std::min(static_cast<double>(core::now_ns() - start) / all, 1.0);
        tell(player, core::ask::Change{blend(from, rest, schema(), part_of)});
        if (part_of >= 1.0) return;
        Sleep(GLIDE_STEP);
    }
}

void start_player(string_view folder) {
    wire::Error why;
    const auto p = wire::Starting::start(folder, why);
    if (!p) fail(why.text());
    for (const ULONGLONG start = GetTickCount64(); GetTickCount64() - start < START;) {
        if (const auto c = wire::Client::connect(p->number(), why)) {
            if (c->ask(core::ask::Look{}, why, SOON)) return;
        }
        if (!p->runs(5)) fail("the player stopped as soon as it started; run trance.exe with that folder yourself to see why");
    }
    fail("the player started but does not answer");
}

}  // namespace tist
