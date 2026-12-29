#include "tist/link.h"

#include <algorithm>
#include <charconv>

namespace tist {

namespace {

// How long another computer gets to answer the door, and any player to answer a question.
constexpr DWORD CALL = 4000, ANSWER = 10000;
// How long to listen for players on this network.
constexpr DWORD FIND = 700;
// How long trance may take from its start to its first answer.
constexpr DWORD START = 20000;

// Everything there is to connect to: players here, computers known from before, and others that answer.
std::vector<Seat> look_around(const string& book) {
    std::vector<Seat> seats;
    for (std::uint32_t id : wire::players()) {
        if (auto folder = folder_of(id)) seats.push_back({"On this computer", "#" + std::to_string(id), "", std::move(*folder), false});
    }
    return all_seats(std::move(seats), computers_in(book), wire::find_players(FIND), wire::own_places());
}

}  // namespace

std::uint32_t number_in(string_view place) {
    std::uint32_t n = 0;
    if (!place.starts_with('#')) return 0;
    const auto [end, bad] = std::from_chars(place.data() + 1, place.data() + place.size(), n);
    return bad == std::errc() && end == place.data() + place.size() ? n : 0;
}

string sentence(string why) {
    if (why.empty()) return why;
    if (why[0] >= 'a' && why[0] <= 'z') why[0] = static_cast<char>(why[0] - 32);
    return why.ends_with('.') ? why : why + ".";
}

std::vector<Seat> all_seats(std::vector<Seat> seats, const Computers& known, const std::vector<wire::Nearby>& near_ones, const Strings& own) {
    const bool here = !seats.empty();
    const auto ours = [&](const string& place) { return here && std::any_of(own.begin(), own.end(), [&](const string& o) { return same(o, place); }); };
    for (const Computer& k : known) {
        string place = k.place;
        // Home networks hand out new addresses, so the one it answers from now is better than the one we kept.
        for (const wire::Nearby& n : near_ones) {
            if (same(n.name, k.name)) place = n.address;
        }
        if (!ours(place)) seats.push_back({k.name, place, k.code, "", true});
    }
    for (const wire::Nearby& n : near_ones) {
        const bool old = std::any_of(known.begin(), known.end(), [&](const Computer& k) { return same(k.name, n.name) || k.place == n.address; });
        if (!old && !ours(n.address)) seats.push_back({n.name.empty() ? n.address : n.name, n.address, "", "", true});
    }
    return seats;
}

Link::Link(string book) : book_(std::move(book)) {}
Link::~Link() = default;

void Link::dial() {
    if (calling_ || !goal_) return;
    called_ = *goal_;
    calling_ = std::make_unique<Task<Client>>();
    calling_->thread = std::thread([task = calling_.get(), goal = called_, started = std::exchange(started_, {})] {
        const std::uint32_t number = number_in(goal.place);
        Client c = number ? wire::Client::connect(number, task->why, CALL) : wire::Client::call(goal.place, goal.code, task->why, CALL);
        for (const ULONGLONG start = GetTickCount64(); !c && started && started->runs(50) && GetTickCount64() - start < START;) c = wire::Client::connect(number, task->why, CALL);
        if (c && c->watch(task->why, CALL)) task->made = std::move(c);
        SetEvent(task->done);
    });
}

void Link::ask(Question q) {
    asked_at_ = GetTickCount64();
    if (std::holds_alternative<question::Find>(q)) {
        if (finding_) return;
        finding_ = std::make_unique<Task<std::vector<Seat>>>();
        finding_->thread = std::thread([task = finding_.get(), book = book_] {
            task->made = look_around(book);
            SetEvent(task->done);
        });
        return;
    }
    waiting_ = true;
    if (auto* call = std::get_if<question::Call>(&q)) {
        client_.reset();
        next_.reset();
        goal_ = {std::move(call->place), std::move(call->code)};
        joining_ = true;
        dial();
    } else if (auto* start = std::get_if<question::Start>(&q)) {
        client_.reset();
        next_.reset();
        goal_.reset();
        wire::Error why;
        started_ = wire::Starting::start(start->folder, why, false);
        if (!started_) {
            failed_ = sentence(why.text());
            return;
        }
        goal_ = {"#" + std::to_string(started_->number()), ""};
        joining_ = true;
        dial();
    } else if (std::holds_alternative<question::Leave>(q)) {
        client_.reset();
        next_.reset();
        goal_.reset();
        joining_ = false;
        left_ = true;
    } else {
        core::Request& request = std::get<question::Do>(q).request;
        if (client_) {
            send(request);
        } else {
            next_ = std::move(request);
            dial();
        }
    }
}

void Link::send(const core::Request& request) {
    wire::Error why;
    // What goes wrong here comes out when listening.
    client_->send(request, why);
}

std::optional<Answer> Link::gone(string why) {
    client_.reset();
    next_.reset();
    joining_ = waiting_ = false;
    return answer::Gone{std::move(why)};
}

std::optional<Answer> Link::hear() {
    const auto over = [](const auto& task) { return task && WaitForSingleObject(task->done, 0) == WAIT_OBJECT_0; };
    if (left_) {
        left_ = waiting_ = false;
        return answer::Reply{core::reply::Ok{}};
    }
    if (!failed_.empty()) return gone(std::exchange(failed_, {}));
    if (over(finding_)) {
        seats_ = std::move(finding_->made);
        finding_.reset();
        return answer::Found{seats_};
    }
    if (over(calling_)) {
        const auto task = std::move(calling_);
        if (goal_ != called_) {
            // Somebody chose another meanwhile, or none.
            dial();
        } else if (!task->made) {
            return gone(sentence(task->why.text()));
        } else {
            client_ = std::move(task->made);
        }
    }
    if (!client_) return {};
    if (joining_) return arrive();
    if (next_) {
        send(*next_);
        next_.reset();
    }
    wire::Error why;
    if (auto heard = client_->hear(why)) {
        if (heard->changed) return answer::Changed{};
        waiting_ = false;
        return answer::Reply{std::move(heard->reply)};
    }
    if (why.kind != wire::Error::Kind::None) return gone(sentence(why.text()));
    if (waiting_ && GetTickCount64() - asked_at_ >= ANSWER) return gone("It has not answered for " + std::to_string(ANSWER / 1000) + " seconds.");
    return {};
}

// The player chosen is reached: a computer that let us in is kept for next time.
Answer Link::arrive() {
    joining_ = waiting_ = false;
    if (number_in(goal_->place)) return answer::Joined{"This computer", false, ""};
    string name = goal_->place;
    for (const Seat& s : seats_) {
        if (s.place == goal_->place) name = s.name;
    }
    wire::Error why;
    if (keep_in(book_, {name, goal_->place, wire::code_in(goal_->code)}, why)) return answer::Joined{name, true, ""};
    return answer::Joined{name, true, "The pairing code could not be saved, so it has to be typed again next time: " + why.text() + "."};
}

std::vector<HANDLE> Link::ready() const {
    std::vector<HANDLE> all;
    if (finding_) all.push_back(finding_->done);
    if (calling_) all.push_back(calling_->done);
    if (client_) all.push_back(client_->ready());
    return all;
}

DWORD Link::rest() const {
    if (left_ || !failed_.empty()) return 0;
    DWORD most = client_ ? client_->rest() : INFINITE;
    if (client_ && waiting_) {
        const ULONGLONG gone = GetTickCount64() - asked_at_;
        most = std::min(most, gone >= ANSWER ? 0 : static_cast<DWORD>(ANSWER - gone));
    }
    return most;
}

}  // namespace tist
