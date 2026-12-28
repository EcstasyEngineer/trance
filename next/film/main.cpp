// `trance-render SHOW FILM.mp4 LENGTH`: makes a film of a show. Exit status: 0 when the film is there, 1 when it is not, 2 when the words made
// no sense.
#include <windows.h>

#include <cmath>

#include "core/clock.h"
#include "film/film.h"
#include "film/standin.h"
#include "film/wide.h"

namespace {

// Text in UTF-8, in a console in whatever letters it takes.
void put(DWORD stream, std::string_view text) {
    const HANDLE out = GetStdHandle(stream);
    DWORD mode = 0, done = 0;
    if (GetConsoleMode(out, &mode)) {
        const std::wstring w = film::wide(text);
        WriteConsoleW(out, w.data(), static_cast<DWORD>(w.size()), &done, nullptr);
    } else {
        WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &done, nullptr);
    }
}
void say(std::string_view text) { put(STD_OUTPUT_HANDLE, text); }
void complain(std::string_view text) { put(STD_ERROR_HANDLE, std::string(text) + "\n"); }

// Set when somebody wants to stop.
HANDLE asked = nullptr;

// 0 is Ctrl+C and 1 Ctrl+Break; the rest close the window or the session, and the program ends when this returns.
BOOL WINAPI interrupted(DWORD what) {
    // Asked for a second time, Windows ends the program at once.
    if (!asked || (what < 2 && WaitForSingleObject(asked, 0) == WAIT_OBJECT_0)) return FALSE;
    SetEvent(asked);
    if (what >= 2) Sleep(4500);
    return TRUE;
}

// The one line that says how far it is.
class Line {
public:
    Line(std::uint64_t all, std::uint32_t fps) : all_(all), fps_(fps) {
        DWORD mode = 0;
        on_ = GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &mode) != 0;
    }
    void tell(std::uint64_t done) {
        const std::uint64_t now = core::now_ns();
        if (!on_ || now < next_) return;
        next_ = now + 250'000'000;
        // Loading the first pictures says nothing about how fast it will be.
        if (done == 0) first_ = now;
        write(film::progress(done, all_, fps_, now - first_));
    }
    void clear() {
        if (width_ == 0) return;
        write("");
        put(STD_ERROR_HANDLE, "\r");
    }

private:
    void write(const std::string& text) {
        const std::size_t width = text.size();
        put(STD_ERROR_HANDLE, "\r" + text + std::string(width_ > width ? width_ - width : 0, ' '));
        width_ = width;
    }
    std::uint64_t all_, next_ = 0, first_ = 0;
    std::uint32_t fps_;
    bool on_ = false;
    std::size_t width_ = 0;
};

}  // namespace

int wmain(int count, wchar_t** args) {
    std::vector<std::string> words;
    for (int i = 1; i < count; ++i) words.push_back(film::narrow(args[i]));
    if (words.empty() || words[0] == "help" || words[0] == "--help" || words[0] == "/?") {
        say(film::HELP);
        return 0;
    }
    std::string why;
    const auto p = film::plan(words, why);
    if (!p) {
        complain(why + "\nWith nothing after it, trance-render says how it is used.");
        return 2;
    }
    asked = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(interrupted, TRUE);
    Line line(p->pictures(), p->fps);
    const std::uint64_t start = core::now_ns();
    std::vector<std::string> notes;
    // The place to join the real folder, bank and renderer: a `film::Open` that gives a `film::Studio` of them.
    const film::Open open = film::stand_in();
    const auto stop = [&](std::uint64_t done) {
        line.tell(done);
        return WaitForSingleObject(asked, 0) == WAIT_OBJECT_0;
    };
    const bool made = film::make(*p, open, stop, notes, why);
    line.clear();
    if (!made) {
        complain(why.empty() ? "Stopped. Nothing is left of the film." : why);
        return 1;
    }
    say(p->film + ": " + film::clock(p->seconds) + " long, made in " + film::clock((core::now_ns() - start) / 1'000'000'000) + "\n");
    for (const std::string& n : notes) say("- " + n + "\n");
    return 0;
}
