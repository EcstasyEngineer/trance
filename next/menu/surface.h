// Keeps what a window shows in step with the page. The window itself is the only copy of the picture. Windows moves what scrolled inside of
// it and fills what is plain, both with next to no work; only letters, corners and controls are drawn, by the processor.
#pragma once

#include <Windows.h>

#include <memory>

#include "menu/ui.h"

namespace menu::ui {

class Surface {
public:
    // With `simple` all of a part is drawn, for tests to compare with.
    explicit Surface(Texts& texts, bool simple = false) : painter_(texts), simple_(simple) {}
    Surface(const Surface&) = delete;

    // Draws the scene into `to`, which still shows what was drawn last, but for what `lost` names. `redo` gets what is lost now, such as
    // what a move should have brought in from beyond the edge of the screen; it may be none.
    void draw(HDC to, Scene& scene, const Pixels& all, float scale, const std::vector<Pixels>& lost, HRGN redo);
    // What is there is not what was drawn last.
    void forget() { whole_ = true; }
    // Nothing has moved for a while: gives back what only drawing needs.
    void rest();
    // Pixels drawn since the start.
    std::uint64_t drawn() const { return drawn_; }

private:
    Painter painter_;
    Drawing shown_;
    Pieces pieces_;
    // What is drawn before any of it is shown, one piece after the other.
    std::unique_ptr<std::uint32_t[]> memory_;
    size_t room_ = 0;
    float scale_ = 1;
    bool whole_ = true, simple_ = false;
    std::uint64_t drawn_ = 0;
};

}  // namespace menu::ui
