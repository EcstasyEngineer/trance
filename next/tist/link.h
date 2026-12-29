// The connection behind tist's menus: they ask, and hear, and never wait. What can take long runs on threads of its own.
//
//     link.ask(question::Find{});
//     while (auto a = link.hear()) show(*a);            // then sleep on `ready()` for at most `rest()`
//
// A connection that breaks is said to be lost, and the next question calls again.
#pragma once

#include <memory>
#include <thread>
#include <variant>

#include "tist/computers.h"

namespace tist {

// A player that can be chosen. `place` is `#NUMBER` for one on this computer.
struct Seat {
    string name, place, code;
    // The folder of one on this computer.
    string about;
    bool remote = false;
    bool operator==(const Seat&) const = default;
};

namespace question {
// Which players there are.
struct Find {};
// Turn to this one.
struct Call {
    string place, code;
};
struct Leave {};
// Start trance on this computer, for all to see, and turn to it. `folder` as `wire::Starting` takes it.
struct Start {
    string folder;
};
struct Do {
    core::Request request;
};
}  // namespace question
using Question = std::variant<question::Find, question::Call, question::Leave, question::Start, question::Do>;

namespace answer {
struct Found {
    std::vector<Seat> seats;
};
// `trouble`: the code could not be kept for next time.
struct Joined {
    string name;
    bool remote = false;
    string trouble;
};
struct Reply {
    core::Reply reply;
};
// Something about the show is different.
struct Changed {};
// The player is lost, or was never reached.
struct Gone {
    string why;
};
}  // namespace answer
using Answer = std::variant<answer::Found, answer::Joined, answer::Reply, answer::Changed, answer::Gone>;

class Link {
public:
    // `book` is where computers that let us in are kept.
    explicit Link(string book);
    // Waits for calls that nobody wants any more; they end by themselves within seconds.
    ~Link();
    Link(const Link&) = delete;

    void ask(Question q);
    std::optional<Answer> hear();
    // What to wait for with MsgWaitForMultipleObjects, and how long at most.
    std::vector<HANDLE> ready() const;
    DWORD rest() const;
    // Closes the connection as if it had broken, for tests.
    void lose() { client_.reset(); }

private:
    struct Goal {
        string place, code;
        bool operator==(const Goal&) const = default;
    };
    // Something that runs on a thread of its own and ends with a T.
    template <class T>
    struct Task {
        T made{};
        wire::Error why;
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::thread thread;
        ~Task() {
            if (thread.joinable()) thread.join();
            CloseHandle(done);
        }
    };
    using Client = std::unique_ptr<wire::Client>;

    void dial();
    void send(const core::Request& request);
    Answer arrive();
    std::optional<Answer> gone(string why);

    string book_;
    Client client_;
    std::unique_ptr<Task<Client>> calling_;
    // Whom `calling_` calls. Somebody may choose another meanwhile.
    Goal called_;
    std::unique_ptr<Task<std::vector<Seat>>> finding_;
    // The player chosen, which is called again when it is lost.
    std::optional<Goal> goal_;
    // It was started a moment ago, and may not listen yet.
    std::shared_ptr<wire::Starting> started_;
    // Why it was not, until that is said.
    string failed_;
    // Waits for the connection: a request, or, with `joining_`, word that it is there.
    std::optional<core::Request> next_;
    bool joining_ = false, left_ = false, waiting_ = false;
    ULONGLONG asked_at_ = 0;
    std::vector<Seat> seats_;
};

// `seats` are the players on this computer. With remote control on, one of them also answers over the network, by one of the names
// and addresses in `own`. It is not listed again there, where it would ask for a code that nobody here needs.
std::vector<Seat> all_seats(std::vector<Seat> seats, const Computers& known, const std::vector<wire::Nearby>& near_ones, const Strings& own);
// The player's number in the place of one on this computer, or 0.
std::uint32_t number_in(string_view place);
// Errors are written to follow a program's name. On a page they stand alone.
string sentence(string why);

}  // namespace tist
