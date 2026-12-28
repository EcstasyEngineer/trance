#include "menu/menu.h"

#include <Windows.h>

#include <deque>

#include "menu/window.h"

namespace menu {

namespace {

struct Letter {
    enum class Kind : std::uint8_t { Answer, Show, Remote, Above, Stop } kind;
    bool on = false;
    std::uint64_t id = 0;
    Answer answer{};
};

struct Locked {
    explicit Locked(SRWLOCK& l) : lock(l) { AcquireSRWLockExclusive(&lock); }
    ~Locked() { ReleaseSRWLockExclusive(&lock); }
    SRWLOCK& lock;
};

template <class T>
std::optional<T> take(SRWLOCK& lock, std::deque<T>& from) {
    const Locked l(lock);
    if (from.empty()) return {};
    std::optional<T> first(std::move(from.front()));
    from.pop_front();
    return first;
}

}  // namespace

struct Booth::Shared {
    Options options;
    SRWLOCK lock = SRWLOCK_INIT;
    HANDLE told = CreateEventW(nullptr, FALSE, FALSE, nullptr), asked = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE thread = nullptr;
    std::deque<Letter> letters;
    std::deque<Note> notes;

    ~Shared() {
        CloseHandle(told);
        CloseHandle(asked);
    }
    void tell(Letter l) {
        {
            const Locked locked(lock);
            letters.push_back(std::move(l));
        }
        SetEvent(told);
    }
    void say(Note n) {
        {
            const Locked locked(lock);
            notes.push_back(std::move(n));
        }
        SetEvent(asked);
    }
    void live();
};

// The thread's whole life: it sleeps until the menus are wanted, and closes the window completely when they are not, so that closed
// menus cost no drawing, no graphics memory and no messages. Which page they were on is remembered.
void Booth::Shared::live() {
    std::unique_ptr<Disk> real;
    if (!options.disk) real = real_disk();
    Disk& disk = options.disk ? *options.disk : *real;
    Model m;
    m.remote = options.remote;
    if (m.remote) {
        m.gone.clear();
        m.finding = true;
        m.asks.push_back({.kind = Ask::Kind::Find});
    }
    bool above = false;
    std::uint64_t id = 0;
    while (true) {
        bool wanted = false;
        while (!wanted) {
            WaitForSingleObject(told, INFINITE);
            while (auto l = take(lock, letters)) {
                if (l->kind == Letter::Kind::Stop) return;
                if (l->kind == Letter::Kind::Show) wanted = l->on;
                if (l->kind == Letter::Kind::Above) above = l->on;
                if (l->kind == Letter::Kind::Remote) {
                    Wishes w;
                    on(m, {.what = Act::Do::Go, .section = Section::Remote}, w);
                }
            }
        }
        // Whatever was asked before the window closed has no answer coming that anyone waits for.
        m.sent.reset();
        m.dragging = false;
        m.fresh = true;
        m.looked = 0;
        const auto ask = [&](const Ask& a) { say({question_of(a), ++id}); };
        // Asked before the window is there, so that the first picture in it is already the right one.
        if (const auto first = next_ask(m, clock_ms())) {
            ask(*first);
            WaitForSingleObject(told, 60);
        }
        {
            Window window(m, disk, ask);
            bool stop = false;
            // What has come, until there is no more.
            const auto read = [&] {
                while (auto l = take(lock, letters)) {
                    switch (l->kind) {
                        case Letter::Kind::Answer:
                            // One that answers nothing we ask now is too late.
                            if (l->id != 0 && (l->id != id || !m.sent)) break;
                            if (window.hwnd()) window.take(std::move(l->answer));
                            else got(m, std::move(l->answer), disk);
                            break;
                        case Letter::Kind::Show:
                            wanted = l->on;
                            if (l->on) window.to_front();
                            break;
                        case Letter::Kind::Remote:
                            if (window.hwnd()) window.go(Section::Remote);
                            else {
                                Wishes w;
                                on(m, {.what = Act::Do::Go, .section = Section::Remote}, w);
                            }
                            break;
                        case Letter::Kind::Above:
                            above = l->on;
                            if (window.hwnd()) window.keep_above(above);
                            break;
                        case Letter::Kind::Stop: stop = true; break;
                    }
                }
            };
            read();
            if (!stop && wanted && window.open(options.unseen)) {
                window.keep_above(above);
                window.to_front();
                while (!stop && wanted && !window.closed()) {
                    const DWORD wait = window.tick();
                    MsgWaitForMultipleObjectsEx(1, &told, wait, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                    MSG msg;
                    while (!window.closed() && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                        TranslateMessage(&msg);
                        DispatchMessageW(&msg);
                    }
                    read();
                }
                // What was still to be said, such as that a pattern is no longer tried, is not lost with the window.
                if (!stop) {
                    while (!m.asks.empty()) {
                        ask(m.asks.front());
                        m.asks.erase(m.asks.begin());
                    }
                }
                if (window.closed() && wanted) say({});
            } else if (!stop && wanted) {
                say({});
            }
            if (stop) return;
        }
    }
}

Booth::Booth(Options options) : shared_(std::make_unique<Shared>()) { shared_->options = options; }

Booth::~Booth() {
    if (!shared_->thread) return;
    shared_->tell({Letter::Kind::Stop});
    WaitForSingleObject(shared_->thread, INFINITE);
    CloseHandle(shared_->thread);
}

bool Booth::show(bool on) {
    if (!shared_->thread) {
        if (!on) return true;
        shared_->thread = CreateThread(
            nullptr, 0,
            [](void* shared) -> DWORD {
                static_cast<Shared*>(shared)->live();
                return 0;
            },
            shared_.get(), 0, nullptr);
        if (!shared_->thread) return false;
        // When there is more work than processors, the pictures come first.
        SetThreadPriority(shared_->thread, THREAD_PRIORITY_BELOW_NORMAL);
    }
    up_ = on;
    if (on && above_) shared_->tell({Letter::Kind::Above, true});
    shared_->tell({Letter::Kind::Show, on});
    return true;
}

bool Booth::show_remote() {
    if (!show(true)) return false;
    shared_->tell({Letter::Kind::Remote});
    return true;
}

void Booth::keep_above(bool on) {
    above_ = on;
    if (up_) shared_->tell({Letter::Kind::Above, on});
}

std::optional<Note> Booth::next() {
    std::optional<Note> n = take(shared_->lock, shared_->notes);
    if (n && !n->question) up_ = false;
    return n;
}

void* Booth::asked() const { return shared_->asked; }

void Booth::answer(std::uint64_t id, Answer answer) {
    if (shared_->thread) shared_->tell({Letter::Kind::Answer, false, id, std::move(answer)});
}

void Booth::changed() {
    if (up_) shared_->tell({Letter::Kind::Answer, false, 0, Changed{}});
}

}  // namespace menu
