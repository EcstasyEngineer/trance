// The desk: the one thread that answers the tray, the menus and programs that steer, near or far. It knows the settings and what is on
// screen from the others, so it never keeps anybody waiting for long, and never holds up a frame. It sleeps until somebody wants something.
#pragma once

#include <deque>

#include "trance/talk.h"

namespace trance {

// What a change of the settings means for whether we are hidden. Being hidden is no setting, so that it is never saved.
enum class Seeing : std::uint8_t { Same, Hide, Show };
// Takes that out of a patch. `now` is the screen in the settings.
Seeing split_screen(core::Json& patch, core::Screen now);

class Desk {
public:
    // `alone`: without the tray and the menus.
    Desk(bool alone, Lines& lines, Parts& parts);
    // Whoever still waits is told that it is over.
    ~Desk();

    // Answers everybody who is there. False when it is over.
    bool turn();
    // Until there is something to do again.
    void sleep();

private:
    // Who asked, to be answered later.
    struct Who {
        enum class Kind : std::uint8_t { Nobody, Menus, Door };
        Kind kind = Kind::Nobody;
        std::uint64_t caller = 0;
    };
    // A question that the keeper has. `reveals`: it is shown when that is done, unless it was hidden again since the `falls`th time.
    struct Sent {
        Who who;
        bool reveals = false;
        std::uint32_t falls = 0;
    };
    // A question to the one that draws.
    struct Numbered {
        std::uint64_t no = 0;
        Who who;
    };

    void hear(desk::Hertz& m);
    void hear(desk::Menus&);
    void hear(desk::Hide&);
    void hear(desk::Raised&);
    void hear(desk::Pause&);
    void hear(desk::Mute&);
    void hear(desk::Lay&);
    void hear(desk::Said& m);
    void hear(Facts& m);
    void hear(desk::Seen& m);
    void hear(desk::Drawn& m);
    void hear(desk::Stop&) { over_ = true; }
    void hear(const TrayAsk& a);
    void hear(FromMenus& m);

    void carry_out(Who who, core::Request& request);
    void change(Who who, core::Json patch, float over, std::uint32_t falls);
    void forward(Who who, ToKeeper wanted);
    void look(Who who);
    void photograph(Who who, std::uint32_t side, std::string path);
    void reply(const Who& who, const core::Reply& answer);
    void answer_looks(std::uint64_t up_to);
    core::Reply status() const;

    void hide();
    void set_unseen(bool on);
    bool covers() const { return !lines_.curtain.unseen() && facts_.show.screen == core::Screen::Overlay; }
    bool watched() const { return (door_ && door_->callers()) || (booth_ && booth_->up()); }
    void tell_news();

    Lines& lines_;
    Parts& parts_;
    std::unique_ptr<Door> door_;
    std::unique_ptr<Booth> booth_;
    std::unique_ptr<Tray> tray_;
    // Who waits: for the keeper, in the order of the answers to come, for the one that draws, and for the one for pictures.
    std::deque<Sent> told_;
    std::vector<Numbered> looks_, shots_;
    std::uint64_t no_ = 0;
    Facts facts_;
    Seen seen_;
    // The screen to go back to from an overlay.
    core::Screen solid_ = core::Screen::Full;
    // Since when the oldest look waits, or 0, and when we last asked by ourselves.
    std::uint64_t waiting_ = 0, asked_ = 0;
    // Somebody may have more to say, so there is no time to sleep.
    bool more_ = false;
    bool news_ = true, over_ = false;
    std::vector<std::string> troubles_;
};

}  // namespace trance
