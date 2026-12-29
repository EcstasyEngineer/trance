// The player's side: one door for programs on this computer, and, once the person at the player allows it, for remotes.
#include <algorithm>

#include "core/codec.h"
#include "wire/inside.h"

namespace wire {

namespace {

using core::Reply;
using core::Request;
using std::size_t;
using std::string;
using std::string_view;
using std::uint64_t;
using Clock = ULONGLONG;

// Programs on this computer that can be connected at once.
constexpr size_t MOST_CALLERS = 16;
// Remotes that can be connected at once, and from one address, counting those that are still proving themselves.
constexpr size_t MOST_REMOTES = 8, MOST_FROM_ONE = 4;
// All the settings remotes have named together. Without a limit, inventing names would fill the memory.
constexpr size_t MOST_REMOTE_LAYER = 524288;
// And how many they are, in one request and together. Each is looked up among the rest, and whoever wants to hide the player waits
// meanwhile.
constexpr size_t MOST_REMOTE_NAMES = 4096;
// The least time between two pictures for one remote.
constexpr Clock PICTURE_REST = 500;
// A remote that has not proved itself by now, or that said nothing for so long, is dropped.
constexpr Clock PROVE = 5000, SILENCE = 30000;
// Between two requests of one remote, and how many of them may come at once.
constexpr Clock REST = 5, BURST = 200;
// Wrong codes from one address before it has to wait, and for how long.
constexpr unsigned WRONG_CODES = 5;
constexpr Clock LOCKOUT = 60000;
constexpr int VISITS = 16;
constexpr Clock NEVER = ~Clock{0};

bool slash(char c) { return c == '\\' || c == '/'; }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

string_view without_end(string_view folder) {
    while (!folder.empty() && slash(folder.back())) folder.remove_suffix(1);
    return folder;
}
string_view last_part(string_view folder) {
    folder = without_end(folder);
    return folder.substr(folder.find_last_of("\\/") + 1);
}

// `text` where `folder`, however its slashes lean and whatever its capitals, is only its last part.
string cut(string_view text, string_view folder) {
    folder = without_end(folder);
    if (folder.empty()) return string(text);
    const auto alike = [](char a, char b) { return a == b || (slash(a) && slash(b)) || lower(a) == lower(b); };
    string out;
    for (;;) {
        const auto at = std::search(text.begin(), text.end(), folder.begin(), folder.end(), alike);
        const auto n = static_cast<size_t>(at - text.begin());
        out += text.substr(0, n);
        if (n == text.size()) return out;
        out += last_part(folder);
        text.remove_prefix(n + folder.size());
    }
}

// Names and list entries, at every depth.
size_t names_in(const core::Json& v) {
    size_t n = v.members.size() + v.items.size();
    for (const auto& m : v.members) n += names_in(m.second);
    for (const auto& i : v.items) n += names_in(i);
    return n;
}

Reply refusal(string why) { return core::reply::Error{{.text = std::move(why)}}; }

struct Remote {
    std::uint32_t address = 0;
    // Its first message, as far as it has come.
    Hello hello{};
    size_t got = 0;
    bool greeted = false;
    // Something it sent could be opened, so it holds the keys. A recorded greeting played back never gets this far.
    bool proven = false;
    // When it connected, and later when it was last heard.
    Clock heard = 0;
    Clock rest = 0;
    // A picture it asked for before its time, and when the last one went.
    std::optional<std::uint32_t> picture;
    Clock pictured = 0;
};

struct Caller {
    uint64_t number;
    End end;
    // Nobody has connected yet.
    bool open = true;
    // Its last request has not been answered. The next one waits, so answers keep their order.
    bool asked = false;
    bool watching = false, changed = false;
    std::optional<Remote> remote;

    template <class Where>
    Caller(uint64_t n, Where where, HANDLE event) : number(n), end(std::move(where), event) {}
};

// The network, while remote control is on.
struct Street {
    Net net;
    Socket listener, finders;
    string name;
};

struct Guess {
    std::uint32_t address;
    unsigned count;
    Clock at;
};

class Door final : public Server {
public:
    Door(std::uint32_t number, Descriptor descriptor, Handle event, Handle first) : number_(number), descriptor_(std::move(descriptor)), event_(std::move(event)) {
        add(std::move(first));
    }

    ~Door() override {
        const Clock end = GetTickCount64() + 250;
        for (;;) {
            const bool waiting = std::any_of(callers_.begin(), callers_.end(), [](auto& c) {
                c->end.flush();
                return c->end.owes() && !c->end.gone();
            });
            if (!waiting || GetTickCount64() >= end) return;
            Sleep(2);
        }
    }

    void remember() override {
        file_ = own_file("remote.json");
        share_at(rules_in(file_), 0, core::wire::PORT);
    }

    void set_rules(const Rules& rules) override {
        share_at(rules, 0, core::wire::PORT);
        Error why;
        if (!file_.empty() && !write_own(file_, write_rules(rules_), why)) trouble_ = "This will be forgotten when trance ends: " + why.text();
    }

    void share_at(const Rules& rules, std::uint32_t address, std::uint16_t port) override {
        const bool same = rules_.code == rules.code && rules.allow;
        rules_ = rules;
        if (rules_.allow && rules_.code.empty()) rules_.code = new_code();
        secret_ = secret_of(rules_.code);
        trouble_.clear();
        if (!same) {
            for (auto& c : callers_) {
                if (c->remote) dismiss(*c);
            }
        }
        if (!rules_.allow) street_.reset();
        if (rules_.allow && !street_) {
            Error why;
            auto street = std::make_unique<Street>();
            if (street->net) {
                street->listener = listen_at(address, port, event_.get(), why);
            } else {
                why = refused("use the network", static_cast<DWORD>(WSAGetLastError()));
            }
            if (street->listener) {
                street->finders = listen_for_finders(address, port, event_.get());
                street->name = this_computer();
                street_ = std::move(street);
            } else {
                trouble_ = why.text();
            }
        }
        SetEvent(event_.get());
    }

    Sharing sharing() const override {
        const auto n = std::count_if(callers_.begin(), callers_.end(), [](const auto& c) { return c->remote && c->remote->proven && !c->end.gone(); });
        return {rules_, static_cast<size_t>(n), street_ ? own_addresses() : std::vector<string>{}, trouble_};
    }

    HANDLE ready() const override { return event_.get(); }

    DWORD rest() const override {
        if (next_ == NEVER) return INFINITE;
        const Clock now = GetTickCount64();
        return next_ <= now ? 0 : static_cast<DWORD>(next_ - now);
    }

    std::optional<Asked> poll() override {
        // Whatever is started clears the event, so only a look that starts nothing may be followed by sleep. A caller that keeps us
        // busy without asking anything must not keep the rest of this thread waiting.
        for (int i = 0; i < 4; ++i) {
            next_ = NEVER;
            started_ = false;
            tidy();
            const Clock now = GetTickCount64();
            const size_t n = callers_.size();
            for (size_t k = 0; k < n; ++k) {
                const size_t at = (first_ + k) % n;
                Caller& c = *callers_[at];
                c.end.started = false;
                auto request = c.remote ? remote_request(c, now) : next_line(c, core::wire::LONGEST_REQUEST);
                started_ |= c.end.started;
                // One that has gone is cleared away, and a new place takes the one that was taken.
                started_ |= c.end.gone();
                if (request) {
                    first_ = at + 1;
                    return Asked{std::move(*request), c.number};
                }
            }
            if (!started_) return {};
        }
        next_ = 0;
        return {};
    }

    void answer(const Asked& asked, const Reply& reply) override {
        if (const auto* look = std::get_if<core::reply::Look>(&reply)) folder_ = look->now.folder;
        for (auto& c : callers_) {
            if (c->number != asked.caller) continue;
            deliver(*c, c->remote ? from_afar(reply, folder_) : reply);
            break;
        }
        // It may have asked more already, and what this started may have hidden something else.
        SetEvent(event_.get());
    }

    void changed() override {
        bool any = false;
        for (auto& c : callers_) {
            if (c->watching && !c->changed) any = c->changed = true;
        }
        if (any) SetEvent(event_.get());
    }

    size_t callers() const override {
        return static_cast<size_t>(std::count_if(callers_.begin(), callers_.end(), [](const auto& c) { return !c->open; }));
    }

private:
    template <class Where>
    Caller& add(Where where) {
        callers_.push_back(std::make_unique<Caller>(next_number_++, std::move(where), event_.get()));
        started_ = true;
        return *callers_.back();
    }

    // What it still had to say does not matter any more.
    static void dismiss(Caller& c) {
        c.end.end();
        c.asked = true;
    }

    static void deliver(Caller& c, const Reply& reply) {
        c.asked = false;
        c.end.put(core::write(reply));
        c.end.flush();
    }

    static void refuse(Caller& c, string why) {
        c.end.put(core::write(refusal(std::move(why))));
        c.end.flush();
    }

    void wake_at(Clock when) { next_ = std::min(next_, when); }

    // Drops callers that left, keeps one place open for the next, and lets remotes in.
    void tidy() {
        // The next place comes before the last one goes: a player without any is not in the list of those that run.
        keep_open();
        std::erase_if(callers_, [](const auto& c) { return c->end.gone() && (c->asked || !c->end.lines.first()); });
        keep_open();
        if (!street_) return;
        if (street_->finders) answer_finders(street_->finders.get(), street_->name);
        take_callers();
    }

    void keep_open() {
        const auto near_ones = static_cast<size_t>(std::count_if(callers_.begin(), callers_.end(), [](const auto& c) { return !c->remote; }));
        // Without a place the player still plays and present callers still work, so it tries again.
        if (callers() == callers_.size() && near_ones < MOST_CALLERS) {
            Error why;
            if (Handle pipe = new_place(number_, descriptor_.get(), false, why)) {
                add(std::move(pipe));
            } else {
                wake_at(GetTickCount64() + 1000);
            }
        }
    }

    void take_callers() {
        for (int i = 0; i < 4; ++i) {
            std::uint32_t address = 0;
            Socket s = next_caller(street_->listener.get(), event_.get(), address);
            if (!s) return;
            started_ = true;
            size_t far_ones = 0, twins = 0;
            for (const auto& c : callers_) {
                if (!c->remote) continue;
                ++far_ones;
                if (c->remote->address == address) ++twins;
            }
            const Clock now = GetTickCount64();
            if (far_ones >= MOST_REMOTES || twins >= MOST_FROM_ONE || locked_out(address, now)) continue;
            Caller& c = add(std::move(s));
            c.open = false;
            c.remote.emplace();
            c.remote->address = address;
            c.remote->heard = now;
        }
    }

    bool locked_out(std::uint32_t address, Clock now) const {
        return std::any_of(guesses_.begin(), guesses_.end(), [&](const Guess& g) { return g.address == address && g.count >= WRONG_CODES && now - g.at < LOCKOUT; });
    }

    // Old ones are forgotten, and with many addresses the oldest makes room.
    void wrong_code(std::uint32_t address, Clock now) {
        const auto same = std::find_if(guesses_.begin(), guesses_.end(), [&](const Guess& g) { return g.address == address; });
        if (same != guesses_.end()) {
            same->count = now - same->at < LOCKOUT ? same->count + 1 : 1;
            same->at = now;
        } else if (guesses_.size() < 64) {
            guesses_.push_back({address, 1, now});
        } else {
            *std::min_element(guesses_.begin(), guesses_.end(), [](const Guess& a, const Guess& b) { return a.at < b.at; }) = {address, 1, now};
        }
    }

    // Moves a new remote through the handshake. True once it may speak.
    bool greeted(Caller& c, Clock now) {
        Remote& r = *c.remote;
        while (!r.greeted) {
            const int n = recv(c.end.socket(), reinterpret_cast<char*>(r.hello.data() + r.got), static_cast<int>(r.hello.size() - r.got), 0);
            if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) return false;
            if (n <= 0) {
                c.end.end();
                return false;
            }
            r.got += static_cast<size_t>(n);
            if (r.got < r.hello.size()) continue;
            Hello answer;
            // Several may have come in before the first of them was found wrong.
            const auto lock = locked_out(r.address, now) ? std::nullopt : welcome(secret_, random_key(), r.hello, answer);
            if (!lock) {
                wrong_code(r.address, now);
                c.end.end();
                return false;
            }
            c.end.set_lock(*lock, {reinterpret_cast<const char*>(answer.data()), answer.size()});
            r.greeted = true;
        }
        return true;
    }

    std::optional<Request> remote_request(Caller& c, Clock now) {
        if (c.end.gone() && c.asked) return {};
        auto request = remote_ask(c, now);
        const Remote& r = *c.remote;
        const Clock limit = r.proven ? SILENCE : PROVE;
        if (now - r.heard > limit) {
            dismiss(c);
            return {};
        }
        // While it waits for the player, its time does not run.
        if (!c.asked) wake_at(r.heard + limit + 1);
        return request;
    }

    std::optional<Request> remote_ask(Caller& c, Clock now) {
        if (!greeted(c, now)) return {};
        Remote& r = *c.remote;
        // Waiting for the player is not silence.
        if (c.asked) r.heard = now;
        const uint64_t before = c.end.opened();
        if (r.picture) {
            c.end.flush();
            if (now - r.pictured < PICTURE_REST) {
                wake_at(r.pictured + PICTURE_REST);
                return {};
            }
            r.pictured = now;
            c.asked = true;
            const std::uint32_t side = *r.picture;
            r.picture.reset();
            return core::ask::Picture{side};
        }
        if (r.rest > now) {
            c.end.flush();
            wake_at(r.rest);
            return {};
        }
        auto wanted = next_line(c, core::wire::LONGEST_REMOTE_REQUEST);
        if (c.end.opened() != before) {
            r.heard = now;
            r.proven = true;
        }
        if (!wanted) return {};
        r.rest = std::max(r.rest, now > BURST ? now - BURST : 0) + REST;
        if (const auto* p = std::get_if<core::ask::Picture>(&*wanted)) {
            if (now - r.pictured < PICTURE_REST) {
                r.picture = p->side;
                wake_at(r.pictured + PICTURE_REST);
                return {};
            }
            r.pictured = now;
        }
        if (string no = forbidden(*wanted); !no.empty()) {
            deliver(c, refusal(std::move(no)));
            c.end.started = true;
            return {};
        }
        return wanted;
    }

    // Why a remote may not do this now, or empty.
    string forbidden(const Request& request) {
        if (std::holds_alternative<core::ask::Save>(request) && !rules_.save) return "the person at the player has not allowed remotes to save";
        if (const auto* play = std::get_if<core::ask::Play>(&request); play && play->source.size() > core::wire::LONGEST_REMOTE_PATTERN) {
            return "a pattern from a remote can be at most " + std::to_string(core::wire::LONGEST_REMOTE_PATTERN) + " bytes";
        }
        if (std::holds_alternative<core::ask::Reset>(request)) asked_for_ = {};
        if (const auto* change = std::get_if<core::ask::Change>(&request)) {
            if (names_in(change->show) > MOST_REMOTE_NAMES) return "a remote can change at most " + std::to_string(MOST_REMOTE_NAMES) + " things at once";
            core::Json all = core::overlay(asked_for_, change->show);
            if (names_in(all) > MOST_REMOTE_NAMES || core::write(all).size() > MOST_REMOTE_LAYER) return "remotes have changed too many different things; reset first";
            asked_for_ = std::move(all);
        }
        return "";
    }

    std::optional<Request> next_line(Caller& c, size_t most) {
        if (c.open) {
            if (!c.end.accepted()) return {};
            c.open = false;
            // The next one needs a place.
            c.end.started = true;
        }
        c.end.flush();
        if (c.changed && !c.end.owes()) {
            c.changed = false;
            c.end.put(core::wire::CHANGED);
            c.end.flush();
        }
        // A caller that does not read its answers gets no more of them.
        if (c.asked || c.end.owes()) return {};
        for (int i = 0; i < VISITS; ++i) {
            if (!c.end.fill(most)) refuse(c, "a request can be at most " + std::to_string(most) + " bytes");
            const auto line = c.end.lines.first();
            if (!line) return {};
            Request request;
            string why;
            const Line what = read_line(*line, c.remote.has_value(), request, why);
            c.end.lines.drop();
            switch (what) {
                case Line::Blank: break;
                case Line::Ask: c.asked = true; return request;
                case Line::Bad: refuse(c, "not a request: " + why); break;
                case Line::Watch:
                    c.watching = true;
                    c.end.put(core::write(Reply(core::reply::Ok{})));
                    c.end.flush();
                    break;
            }
        }
        c.end.started = true;
        return {};
    }

    std::uint32_t number_;
    Descriptor descriptor_;
    Handle event_;
    // Before the callers, whose sockets need it.
    std::unique_ptr<Street> street_;
    Net net_;
    std::vector<std::unique_ptr<Caller>> callers_;
    uint64_t next_number_ = 0;
    // Who is looked at first, so one busy caller cannot shut out the rest.
    size_t first_ = 0;
    // When there is something to do in any case, and whether this look has started anything.
    Clock next_ = 0;
    bool started_ = false;
    Rules rules_;
    Key secret_{};
    string trouble_;
    // Where the rules are kept, or empty in tests.
    string file_;
    std::vector<Guess> guesses_;
    // What remotes changed so far, to keep its size in check.
    core::Json asked_for_;
    // The show's folder as last told, which no remote needs to know.
    string folder_;
};

}  // namespace

std::unique_ptr<Server> Server::open(Error& why, std::uint32_t number) {
    Descriptor descriptor = only_me(why);
    if (!descriptor) return {};
    Handle event(CreateEventW(nullptr, FALSE, TRUE, nullptr));
    Handle pipe = new_place(number, descriptor.get(), true, why);
    if (!event || !pipe) return {};
    return std::make_unique<Door>(number, std::move(descriptor), std::move(event), std::move(pipe));
}

Line read_line(string_view line, bool remote, Request& request, string& why) {
    const size_t from = line.find_first_not_of(" \t\r\n");
    if (from == line.npos) return Line::Blank;
    if (line.substr(from).starts_with(core::wire::WATCH)) return Line::Watch;
    core::Misread bad;
    auto read = core::read_request(line, remote, bad);
    if (!read) {
        why = bad.why + " at byte " + std::to_string(bad.at);
        return Line::Bad;
    }
    request = std::move(*read);
    if (auto* p = std::get_if<core::ask::Picture>(&request)) p->side = std::clamp(p->side, 16u, LARGEST_PICTURE);
    return Line::Ask;
}

Reply from_afar(const Reply& reply, string_view folder) {
    const auto without = [&](const core::Note& n) { return core::Note{cut(n.file, folder), n.line, n.col, cut(n.text, folder)}; };
    if (const auto* look = std::get_if<core::reply::Look>(&reply)) {
        core::reply::Look told = *look;
        told.now.folder = last_part(folder);
        for (core::Note& n : told.now.notes) n = without(n);
        return told;
    }
    if (const auto* e = std::get_if<core::reply::Error>(&reply)) return core::reply::Error{without(e->why)};
    return reply;
}

}  // namespace wire
