// What a person can do in the menus. Every control of a page carries one of these; `on` in model.cpp says what each comes to.
#pragma once

#include "menu/edit.h"
#include "menu/menu.h"
#include "menu/sheet.h"

namespace menu {

enum class Section : std::uint8_t { Now, Patterns, Themes, Sound, Show, Remote };

// Something half typed. It wins over the stored value until it makes sense or the person moves on. `at` is the input, or the colour.
struct Slot {
    enum class Kind : std::uint8_t { None, Hex, Weight, Input, Find, SayNow, Skip, Folder, Name, Place, Code };
    Kind kind = Kind::None;
    size_t at = 0;
    bool operator==(const Slot&) const = default;
};

struct Act {
    enum class Do : std::uint8_t {
        None,
        Set,         // `edit`; `on` is false while a slider is still moving
        Go,          // to `section`
        Back,        // Escape: leave the open row if there is one
        Scroll,      // by `pt`
        Save,        // Ctrl+S
        SaveShow,
        AskReset,
        Reset,
        Next,        // brings in the next theme, or the one called `text`
        Open,        // the row `text` of `group`
        Peek,        // at the file `text`, or no more at any
        Type,        // `text` into `slot`
        Enter,       // Enter, or the button beside a field; for words `on` is false to add them to those that are said
        ShowColour,  // number `n`
        ShowTone,
        Bend,        // `part` of tone `n` to `pt`, and what moves with it; `on` as in `Set`
        NewPattern,
        Sheet,       // `touch`, on a sheet of `grid`
        Settle,      // typing paused after edit `n`
        Try,         // play the text in the editor and keep following it, or stop doing so
        SavePattern,
        DropPattern,  // throws the open pattern away, and does what was waiting for that
        KeepPattern,
        Pasted,      // `text`
        CopyCode,
        QuitPlayer,
        Lose,        // quits or switches although something is lost, or does not
        KeepAll,
        Share,       // `rules`
        FindPlayers,
        Call,        // `text` is the place and `code` its code
        Leave,
        Start,       // trance, on this computer
        Shut,        // the window's close button
    };
    Do what = Do::None;
    bool on = true;
    Section section = Section::Now;
    Group group = Group::Theme;
    Slot slot;
    size_t n = 0;
    float pt = 0;
    Part part = Part::Pitch;
    std::string text, code;
    Edit edit;
    Touch touch;
    Grid grid;
    Rules rules;
};

}  // namespace menu
