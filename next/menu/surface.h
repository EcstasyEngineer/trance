// Keeps what a window shows in step with the page. The window itself is the only copy of the picture: what scrolled is moved inside of it,
// which Windows does with next to no work, and only what is different is drawn, by the processor.
#pragma once

#include <Windows.h>
#include <d2d1.h>

#include "menu/ui.h"

namespace menu::ui {

class Surface {
public:
    explicit Surface(Texts& texts) : painter_(texts) {}
    ~Surface() { rest(); }
    Surface(const Surface&) = delete;
    bool open(bool clear);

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
    bool parts(HDC to, const std::vector<Pixels>& from, int w, int h);
    // Room above and below a part for lines of text that the edge of the scrolled page cuts through.
    int above(const Pixels& p) const { return p.t == shown_.view.t || p.b == shown_.view.b ? static_cast<int>(48 * scale_) : 0; }
    Painter painter_;
    Drawing shown_;
    Com<ID2D1Factory> factory_;
    Com<ID2D1DCRenderTarget> target_;
    HDC memory_ = nullptr;
    HGDIOBJ was_ = nullptr;
    int w_ = 0, h_ = 0;
    float scale_ = 1;
    bool whole_ = true, clear_ = true;
    std::uint64_t drawn_ = 0;
};

}  // namespace menu::ui
