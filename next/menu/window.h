// The menus' window, on the thread that made it.
#pragma once

#include <Windows.h>
#include <d2d1.h>

#include <functional>
#include <optional>

#include "menu/model.h"

namespace menu {

class Reader;

inline constexpr const wchar_t* WINDOW_CLASS = L"trance_menu";

class Window : public ui::Clipboard {
public:
    // `ask` takes a question to the player; `m` stays its owner's, with everything the menus remember.
    Window(Model& m, show::Disk& disk, Reads read, std::function<void(const Ask&)> ask);
    ~Window();
    Window(const Window&) = delete;
    // False when Windows gives no window or nothing to draw it with.
    bool open(bool unseen);
    HWND hwnd() const { return hwnd_; }
    bool closed() const { return closed_; }
    // What is due by now, and how many milliseconds nothing more will be.
    DWORD tick();
    void take(Answer answer);
    void go(Section to);
    void keep_above(bool on);
    void to_front();
    void act(Act a);
    void carry_out(std::vector<Act> acts);
    void event(const ui::Event& e);
    void redraw();
    ui::Scene& scene() { return scene_; }
    Model& model() { return m_; }
    float scale() const { return scale_; }
    // How often it was drawn: nothing may move while nothing changes.
    unsigned drawn() const { return drawn_; }

private:
    static LRESULT CALLBACK proc(HWND hwnd, UINT what, WPARAM w, LPARAM l);
    LRESULT handle(UINT what, WPARAM w, LPARAM l);
    void build();
    void paint(HDC to);
    void pointer(ui::Event::Kind kind, LPARAM l);
    std::string get() override;
    void put(const std::string& text) override;

    Model& m_;
    show::Disk& disk_;
    Reads read_;
    std::function<void(const Ask&)> ask_;
    HWND hwnd_ = nullptr;
    ui::Texts texts_;
    ui::Scene scene_{texts_};
    ui::Painter painter_{texts_};
    ui::Com<ID2D1Factory> factory_;
    // Drawn by the processor and copied into the window: a few milliseconds, only when something changed. The graphics card and its
    // memory stay with the show, and nothing is lost with the device or while the window is covered.
    ui::Com<ID2D1DCRenderTarget> target_;
    float scale_ = 1;
    bool closed_ = false, above_ = false, unseen_ = false, inside_ = false;
    std::wstring title_;
    wchar_t half_ = 0;
    // The last press, to count double and triple ones.
    DWORD press_at_ = 0;
    POINT press_{};
    int clicks_ = 0;
    std::uint64_t settle_at_ = UINT64_MAX, disk_at_ = 0;
    size_t settle_ = 0;
    int fronts_ = 0;
    unsigned drawn_ = 0;
    Reader* reader_ = nullptr;
};

std::uint64_t clock_ms();

// Puts a window above all others, or back among them. True once it is so.
bool set_above(HWND hwnd, bool on);

// For screen readers: see reader.cpp.
Reader* reader_for(Window& w);
LRESULT answer_reader(Reader* r, HWND hwnd, WPARAM w, LPARAM l);
void tell_reader(Reader* r);
void drop_reader(Reader* r);

}  // namespace menu
