// Keeps what a window shows in step with the page. The window itself is the only copy of the picture. Windows moves what scrolled inside of
// it and fills what is plain, both with next to no work; only letters, corners and controls are drawn, by the processor.
#pragma once

#include <Windows.h>
#include <d2d1.h>
#include <wincodec.h>

#include "menu/ui.h"

namespace menu::ui {

class Surface {
public:
    explicit Surface(Texts& texts) : painter_(texts) {}
    ~Surface() { rest(); }
    Surface(const Surface&) = delete;
    // With `clear` letters are smoothed as Windows is set. With `simple` all of a part is drawn, for tests to compare with.
    bool open(bool clear, bool simple = false);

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
    bool ready(HDC to, const Pixels& all);
    Painter painter_;
    Drawing shown_;
    Pieces pieces_;
    Com<ID2D1Factory> factory_;
    Com<ID2D1RenderTarget> target_;
    // As large as the window, so that everything is drawn where it is; Direct2D and GDI see the same memory.
    HDC memory_ = nullptr;
    HGDIOBJ was_ = nullptr;
    Pixels size_;
    float scale_ = 1;
    bool whole_ = true, clear_ = true, simple_ = false;
    std::uint64_t drawn_ = 0;
};

}  // namespace menu::ui
