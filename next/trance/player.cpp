// The thread that draws. It owns the window, the engine and everything on the graphics card, and it never waits for anything but the
// display: what takes time is asked of another thread, and until it comes what is there stays on screen.
#include "trance/player.h"

#include <algorithm>
#include <cstdio>
#include <thread>

#include "core/clock.h"
#include "trance/beat.h"
#include "trance/talk.h"
#include "trance/windows.h"

namespace trance {

using core::now_ns;

namespace {

constexpr std::uint64_t MS = 1'000'000;
// How long the first pictures are waited for before the window is made: that takes longer than reading them, so they are begun before.
constexpr std::uint64_t HEAD_START = 60 * MS;
// How long the window waits for the settings, which say what kind it is.
constexpr std::uint64_t SETTINGS = 1000 * MS;
// Nothing new comes by itself while the show holds still, but a display that was off, or a driver that started anew, may have lost what
// was on it.
constexpr std::uint64_t AGAIN = 1000 * MS;
// How long a loop with nothing to draw sleeps when nobody wakes it: while something is on its way, and otherwise.
constexpr std::uint32_t SOON_MS = 4, LATER_MS = 250;
// The most time that a frame gives to news from the other threads. The rest waits for the next.
constexpr std::uint64_t NEWS = 2 * MS;
// Pictures for files that are on their way at once. Each is as large as the screen.
constexpr std::size_t FILES = 2;

class Player {
public:
    Player(const Setup& setup, Parts& parts, Lines& lines, Voice& voice, Figures& figures)
        : setup_(setup), parts_(parts), lines_(lines), voice_(voice), figures_(figures), away_(setup.hidden) {}

    std::string perform() {
        const Hurry hurry;
        std::string why;
        content_ = parts_.content({}, nullptr, why);
        if (!content_) return why;
        const std::uint64_t until = now_ns() + HEAD_START;
        while (now_ns() < until && !quit_ && !content_->begun() && !bare_) prelude();
        if (!quit_) why = on_stage();
        return refused_.empty() ? why : refused_;
    }

private:
    struct Wish {
        std::uint64_t no;
        std::uint32_t side;
        std::string path;
    };
    struct Coming {
        std::uint64_t no;
        std::uint32_t side;
        std::string path;
        std::unique_ptr<Snap> snap;
    };

    bool unseen() const { return away_ || show_.screen == core::Screen::Hidden; }
    bool still() const { return show_.paused || unseen(); }
    void draw_soon(std::uint32_t frames) { draws_ = std::max(draws_, frames); }

    // ---- News from the other threads ----

    // Takes in what there is, for a limited time. False when there may be more.
    bool listen() {
        const std::uint64_t until = now_ns() + NEWS;
        // Another folder waits until the last one's pictures are back, and everything behind it with it.
        while (!next_) {
            auto m = lines_.stage.take();
            if (!m) break;
            draw_soon(2);
            std::visit([&](auto& x) { take(x); }, *m);
            if (now_ns() > until) break;
        }
        // Of many that were asked for at once only the last is ever seen.
        if (wanted_) {
            lines_.keeper.post(keeper::Pattern{book_, content_->play(), std::move(*wanted_)});
            wanted_.reset();
        }
        return lines_.stage.idle();
    }

    // Goes by the curtain, which falls at once and rises only when the news from before that are in.
    void hear() {
        const bool down = lines_.curtain.down();
        const bool all = listen();
        all_heard_ = all;
        const bool now = lines_.curtain.down();
        if (now == away_ || (!now && (down || !all))) return;
        away_ = now;
        voiced_ = false;
        draw_soon(2);
        follow(core::GLIDE);
    }

    void take(stage::Folder& m) { next_ = std::move(m.root); }
    void take(stage::Found& m) {
        const auto& u = m.update;
        if (u.show) {
            show_ = *u.show;
            known_ = ever_known_ = true;
            voiced_ = false;
            styled_ = false;
            follow(m.over);
        }
        if (!u.patterns.empty() || !u.gone_patterns.empty()) {
            std::erase_if(patterns_, [&](const auto& p) {
                return std::find(u.gone_patterns.begin(), u.gone_patterns.end(), p->id) != u.gone_patterns.end() ||
                       std::any_of(u.patterns.begin(), u.patterns.end(), [&](const auto& n) { return n->id == p->id; });
            });
            patterns_.insert(patterns_.end(), u.patterns.begin(), u.patterns.end());
            std::sort(patterns_.begin(), patterns_.end(), [](const auto& a, const auto& b) { return a->id < b->id; });
            content_->patterns(patterns_);
        }
        bare_ = m.bare;
        content_->update(u);
    }
    void take(stage::Refused& m) {
        refused_ = std::move(m.why);
        quit_ = true;
    }
    void take(stage::Opened& m) {
        if (m.book == book_) content_->take(*m.pattern);
        lines_.keeper.post(keeper::Done{std::move(m.pattern)});
    }
    void take(stage::Play& m) { wanted_ = std::move(m.source); }
    void take(stage::Release&) {
        wanted_.reset();
        content_->release();
    }
    void take(stage::Next&) { content_->next_themes(); }
    void take(stage::Look& m) { look_ = m.no; }
    void take(stage::Picture& m) { wishes_.push_back({m.no, m.side, std::move(m.path)}); }
    void take(stage::Hertz& m) { hz_ = m.hz; }
    void take(stage::Took& m) {
        m.snap.reset();
        --lent_;
        small_lent_ -= m.small;
    }
    void take(stage::Quit&) { quit_ = true; }

    // The engine holds still while everything is hidden as well.
    void follow(float over) {
        if (!away_) return content_->apply(show_, over);
        const core::Screen own = std::exchange(show_.screen, core::Screen::Hidden);
        content_->apply(show_, over);
        show_.screen = own;
    }

    // Starts on another folder. Nothing of the last one may be on its way to the graphics card.
    void move_to(std::string root) {
        // Without threads for a new one the old one stays, and is told of the new files as if they were its own.
        std::string why;
        auto next = parts_.content(root, content_.get(), why);
        if (!next) return;
        content_ = std::move(next);
        ++book_;
        patterns_.clear();
        wanted_.reset();
        // Until its settings are known the window stays as it is.
        known_ = false;
        bare_ = false;
        if (painter_) painter_->follow(root);
        root_ = std::move(root);
    }

    // For the time before there is anything to draw on.
    void prelude() {
        const std::uint64_t before = now_ns();
        wait({lines_.stage.event()}, 1);
        hear();
        if (next_) {
            move_to(std::move(*next_));
            next_.reset();
        }
        content_->turn(now_ns() - before);
        opens();
    }

    void opens() {
        while (auto o = content_->order()) lines_.keeper.post(keeper::Pattern{book_, std::move(o), {}});
    }

    // ---- The window ----

    std::string on_stage() {
        std::string why;
        screen_ = parts_.screen(why);
        if (!screen_) return why;
        const std::uint64_t until = now_ns() + SETTINGS;
        while (!known_ && !quit_ && now_ns() < until) prelude();
        if (quit_) return {};
        arrange();
        screen_->open(wanted_window_);
        figures_.window = now_ns() - setup_.began;
        painter_ = parts_.painter(*screen_, *content_, why);
        if (!painter_) return why;
        painter_->follow(root_);
        headset_ = parts_.headset();
        loop();
        // Nobody should have to look at a picture that stands still while everything is put away.
        if (!unseen()) screen_->hide();
        put_away();
        return {};
    }

    void put_away() {
        // The memory for pictures goes with the window. First whoever writes to it or reads from it has to be done.
        while (!painter_->reclaim(*content_)) Sleep(1);
        while (lent_) {
            if (auto m = lines_.stage.take()) {
                if (auto* t = std::get_if<stage::Took>(&*m)) take(*t);
            } else {
                wait({lines_.stage.event()}, 100);
            }
        }
        coming_.clear();
        headset_.reset();
        painter_.reset();
        screen_.reset();
        content_.reset();
    }

    void arrange() {
        wanted_window_.hidden = unseen();
        wanted_window_.overlay = !wanted_window_.hidden && show_.screen == core::Screen::Overlay;
        // The settings of a folder that has just been opened are not known yet.
        if (!wanted_window_.hidden) wanted_window_.windowed = show_.screen == core::Screen::Window;
        wanted_window_.opacity = show_.opacity;
    }

    void ask_rate() { lines_.desk.post(desk::Hertz{screen_->window()}); }

    void events() {
        while (const auto e = screen_->poll()) {
            using Kind = Event::Kind;
            switch (e->kind) {
                case Kind::Close: quit_ = true; break;
                case Kind::Resized:
                    size_ = e->size;
                    ask_rate();
                    draw_soon(3);
                    break;
                case Kind::Display:
                    // The window may be too large now, or partly on no display at all.
                    if (wanted_window_.overlay) {
                        wanted_window_.reassert = true;
                    } else {
                        screen_->cover_display();
                    }
                    ask_rate();
                    draw_soon(3);
                    break;
                case Kind::Focused: draw_soon(1); break;
                // Hidden by this very frame. The desk closes the menus.
                case Kind::Escape:
                    lines_.curtain.fall();
                    lines_.desk.post(desk::Hide{});
                    break;
                case Kind::F2: lines_.desk.post(desk::Menus{}); break;
                case Kind::P: lines_.desk.post(desk::Pause{}); break;
                case Kind::M: lines_.desk.post(desk::Mute{}); break;
                case Kind::N: content_->next_themes(); break;
            }
        }
    }

    // What to say instead of pictures, or nothing.
    std::string_view notice() const {
        if (!known_ || !content_->blank()) return {};
        if (bare_) return "There are no pictures or films in this folder yet. Put some in, and they will play.";
        if (content_->troubled()) return "Nothing in this folder can be shown. The menus say why: press F2.";
        return {};
    }

    // ---- Pictures for others ----

    // Begins as many as may be on their way at once: one small one, and a few for files.
    void photograph(bool shown, std::string_view said) {
        if (wishes_.empty()) return;
        const auto busy = [&](bool small) { return static_cast<std::size_t>(std::count_if(coming_.begin(), coming_.end(), [&](const Coming& c) { return (c.side > 0) == small; })); };
        const Size whole = size_.width && size_.height ? size_ : Size{1280, 720};
        std::erase_if(wishes_, [&](Wish& w) {
            if (w.side ? busy(true) + small_lent_ > 0 : busy(false) >= FILES) return false;
            auto snap = painter_->snap(w.side, whole, shown, *content_, said);
            if (snap) {
                coming_.push_back({w.no, w.side, std::move(w.path), std::move(snap)});
            } else {
                lines_.shots.post(Shot{w.no, nullptr, std::move(w.path)});
            }
            return true;
        });
    }

    // Hands on those that the graphics card is done with.
    void deliver() {
        std::erase_if(coming_, [&](Coming& c) {
            const Snap::State s = c.snap->state();
            if (s == Snap::State::Waiting) return false;
            if (s == Snap::State::Failed) {
                c.snap.reset();
            } else {
                ++lent_;
                small_lent_ += c.side > 0;
            }
            lines_.shots.post(Shot{c.no, std::move(c.snap), std::move(c.path), c.side > 0});
            return true;
        });
    }

    // ---- The loop ----

    void loop() {
        Beat beat(parts_.refresh_hz(nullptr));
        Nap nap;
        Headset& headset = *headset_;
        size_ = screen_->size();
        bool paced = false;
        std::uint64_t last = now_ns(), drawn = last;
        std::string said;
        ask_rate();
        while (!quit_) {
            // A headset waits by itself.
            const std::uint64_t spare = paced ? 0 : beat.spare();
            if (spare) nap.sleep(spare);
            const std::uint64_t began = now_ns();
            if (setup_.seconds && began - setup_.began > setup_.seconds * 1000 * MS) break;

            events();
            hear();
            if (next_ && painter_->reclaim(*content_)) {
                move_to(std::move(*next_));
                next_.reset();
            }
            const std::uint64_t heard = now_ns();

            arrange();
            const Change change = screen_->reconcile(wanted_window_);
            if (change.showed || change.engaged || change.focused) draw_soon(3);
            if (change.raised) lines_.desk.post(desk::Raised{});
            if (change.showed) ask_rate();
            if (hz_) {
                beat.tune(*hz_);
                figures_.hz = *hz_;
                hz_.reset();
            }
            headset.update();
            if (headset.paces() != paced) {
                paced = headset.paces();
                screen_->pace_externally(paced);
                beat.start_over(figures_.hz);
                ask_rate();
                if (paced) content_->resize(headset.eye_size());
            }
            const bool still = this->still();
            // Also while the next folder's settings are awaited: hiding must be silent at once.
            if (!voiced_ && ever_known_) {
                voiced_ = true;
                voice_.set(show_.sound, still);
            }
            if (!styled_ && known_) {
                styled_ = true;
                painter_->style(show_);
            }

            // While nothing moves only what is on its way goes on.
            const std::uint64_t late = beat.late();
            std::uint64_t ns = 0;
            if (still) {
                beat.rest();
            } else {
                ns = beat.step(began);
            }
            content_->turn(began - last);
            last = began;
            opens();
            const bool draw = !still || draws_ || !wishes_.empty() || began - drawn > AGAIN;
            if (draw) {
                content_->frame(ns);
                // What the ticks asked for is under way at once.
                content_->turn(0);
            }
            if (painter_->turn(*content_)) draw_soon(1);
            if (draw || look_) said = notice();
            if (!said.empty() && painter_->waits(said)) draw_soon(1);
            if (look_) {
                Seen seen;
                content_->see(seen);
                seen.headset = headset.status();
                seen.late = beat.late();
                lines_.desk.post(desk::Seen{std::exchange(look_, 0), std::move(seen)});
            }

            const bool visible = setup_.unseen || (!wanted_window_.hidden && !screen_->minimised());
            bool waits = true;
            if (draw) {
                if (draws_) --draws_;
                drawn = began;
                painter_->begin_frame(ns);
            }
            if (still) {
                waits = !headset.idle();
            } else if (headset.paces()) {
                headset.render([&](const Target& eye) { painter_->paint(eye, *content_, said); });
                waits = false;
            }
            const bool shown = draw && visible && size_.width && headset.desktop_due();
            if (shown) painter_->paint({.size = size_}, *content_, said);
            photograph(shown, said);
            deliver();
            const std::uint64_t worked = now_ns();
            if (shown) {
                screen_->present();
                waits = false;
                // Only now has it left for the display.
                if (!figures_.picture && painter_->shown()) figures_.picture = now_ns() - setup_.began;
            }
            if (draw && !still) ++figures_.frames;
            if (figures_.keep) {
                const auto us = [](std::uint64_t t) { return static_cast<std::uint32_t>(t / 1000); };
                figures_.ticks.push_back({(began - setup_.began) / 1000, us(spare), us(heard - began), us(worked - heard), us(now_ns() - worked), static_cast<std::uint32_t>(beat.late() - late)});
            }
            // Playing on unseen, for instance minimised, is paced by `beat`.
            if (waits && still) sleep(began, drawn);
        }
        figures_.late = beat.late();
    }

    // Until somebody wants something, or what is on its way may have come.
    void sleep(std::uint64_t began, std::uint64_t drawn) {
        if (!all_heard_ || next_) {
            if (next_) wait({}, 1);
            return;
        }
        std::uint32_t ms = LATER_MS;
        if (content_->busy() || !coming_.empty() || !wishes_.empty()) ms = SOON_MS;
        if (draws_) ms = 0;
        if (!unseen()) ms = std::min(ms, static_cast<std::uint32_t>((drawn + AGAIN - std::min(began, drawn + AGAIN)) / MS + 1));
        if (ms) wait({lines_.stage.event()}, ms, true);
    }

    const Setup& setup_;
    Parts& parts_;
    Lines& lines_;
    Voice& voice_;
    Figures& figures_;

    std::unique_ptr<Content> content_;
    std::unique_ptr<Stage> screen_;
    std::unique_ptr<Painter> painter_;
    std::unique_ptr<Headset> headset_;
    std::vector<std::shared_ptr<const core::catalog::Pattern>> patterns_;
    std::string root_;

    core::Show show_;
    // The settings are known; the sound and the renderer have been told of them.
    bool known_ = false, ever_known_ = false, voiced_ = false, styled_ = false;
    // Nothing to be seen or heard, whatever the settings say.
    bool away_;
    bool quit_ = false;
    // There is nothing in the folder to show.
    bool bare_ = false;
    bool all_heard_ = true;
    std::string refused_;
    // Counts the folders, so that a pattern from the last one is not taken for one of this.
    std::uint32_t book_ = 0;
    // Another folder waits until the last one's pictures are back.
    std::optional<std::string> next_;
    // A pattern that somebody wants to see.
    std::optional<std::string> wanted_;
    // Frames to draw though nothing moves.
    std::uint32_t draws_ = 3;
    // The last `Look` that has no answer yet, or 0.
    std::uint64_t look_ = 0;
    std::optional<std::uint32_t> hz_;

    Wanted wanted_window_;
    Size size_;
    std::vector<Wish> wishes_;
    std::vector<Coming> coming_;
    // Pictures that are with the one who copies them.
    std::size_t lent_ = 0, small_lent_ = 0;
};

}  // namespace

std::string play(const Setup& setup, Parts& parts, Figures& figures) {
    Lines lines;
    if (setup.hidden) lines.curtain.fall();
    // It goes last, so that what plays has faded out.
    const std::unique_ptr<Voice> voice = parts.voice();
    // First of all: listing the folder takes the time in which the window is made.
    std::thread keeper([&] { keep(setup.path, lines); });
    std::thread desk([&] { attend(setup.alone, lines, parts); });
    std::thread developer([&] { develop(lines, parts); });
    std::string why;
    {
        Player player(setup, parts, lines, *voice, figures);
        why = player.perform();
        lines.desk.post(desk::Stop{});
        desk.join();
        lines.keeper.close();
        keeper.join();
        lines.shots.close();
        developer.join();
    }
    return why;
}

int run(std::span<const std::string> words, Parts& parts) {
    Setup setup{.began = now_ns()};
    if (!words.empty() && words[0] == "--hidden") {
        setup.hidden = true;
        words = words.subspan(1);
    }
    std::string why;
    if (words.size() > 1 || (words.size() == 1 && words[0].starts_with("--"))) {
        why = "trance plays one folder:\n\ntrance.exe [--hidden] FOLDER";
    } else {
        setup.path = whole_path(words.empty() ? "" : words[0]);
        Figures figures;
        why = play(setup, parts, figures);
    }
    if (why.empty()) return 0;
    std::fprintf(stderr, "%s\n", why.c_str());
    // Somebody who starts it hidden does so from afar, and nobody may be there to close a window.
    if (!setup.hidden) complain(why);
    return 1;
}

}  // namespace trance
