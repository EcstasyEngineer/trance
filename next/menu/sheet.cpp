#include "menu/sheet.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>

#include "lang/lang.h"

namespace menu {

using std::string;
using std::string_view;

namespace {

enum Unit { Letter, Word, Line };

enum class Do : std::uint8_t { Pass, Move, Delete, All, Copy, Cut, Paste, Undo, Redo };
struct Step {
    Do what = Do::Pass;
    Unit unit = Letter;
    bool right = false;
};

Step step_of(std::uint32_t key, Mods mods) {
    if (mods.cmd && !mods.alt && (!mods.shift || key == 'Z')) {
        switch (key) {
            case 'A': return {Do::All};
            case 'C': return {Do::Copy};
            case 'X': return {Do::Cut};
            case 'V': return {Do::Paste};
            case 'Z': return {mods.shift ? Do::Redo : Do::Undo};
            case 'Y': return {Do::Redo};
            default: break;
        }
    }
    const Unit unit = mods.alt || mods.cmd ? Word : Letter;
    switch (key) {
        case VK_LEFT: return {Do::Move, unit, false};
        case VK_RIGHT: return {Do::Move, unit, true};
        case VK_HOME: return {Do::Move, Line, false};
        case VK_END: return {Do::Move, Line, true};
        case VK_BACK: return {Do::Delete, unit, false};
        case VK_DELETE: return {Do::Delete, unit, true};
        default: return {};
    }
}

bool among(char32_t c, std::initializer_list<std::pair<char32_t, char32_t>> ranges) {
    for (const auto& [low, high] : ranges)
        if (c >= low && c <= high) return true;
    return false;
}

// Marks that belong to the character before them.
bool joins(char32_t c) {
    return among(c, {{0x300, 0x36F}, {0x483, 0x489}, {0x591, 0x5BD}, {0x610, 0x61A}, {0x64B, 0x65F}, {0x93A, 0x93C}, {0x93E, 0x94F}, {0xE31, 0xE31}, {0xE34, 0xE3A}, {0xE47, 0xE4E}, {0x1AB0, 0x1AFF},
                     {0x1DC0, 0x1DFF}, {0x200C, 0x200D}, {0x20D0, 0x20FF}, {0x302A, 0x302F}, {0x3099, 0x309A}, {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0x1F3FB, 0x1F3FF}, {0xE0020, 0xE007F}, {0xE0100, 0xE01EF}});
}

bool wide(char32_t c) {
    return among(c, {{0x1100, 0x115F}, {0x2E80, 0x303E}, {0x3041, 0xA4CF}, {0xA960, 0xA97F}, {0xAC00, 0xD7A3}, {0xF900, 0xFAFF}, {0xFE30, 0xFE6F}, {0xFF00, 0xFF60}, {0xFFE0, 0xFFE6}, {0x1F300, 0x1F64F},
                     {0x1F680, 0x1F6FF}, {0x1F900, 0x1FAFF}, {0x20000, 0x3FFFD}});
}

bool flag(char32_t c) { return c >= 0x1F1E6 && c <= 0x1F1FF; }

enum class Class : std::uint8_t { Word, Space, Symbol };

Class plain_class(string_view s, size_t at) {
    const char32_t c = scalar_at(s, at);
    if (c == ' ' || (c >= 9 && c <= 13) || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000) return Class::Space;
    if (c < 128) return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '_' ? Class::Word : Class::Symbol;
    return among(c, {{0x2000, 0x206F}, {0x2190, 0x2BFF}, {0x3000, 0x303F}, {0x1F000, 0x1FAFF}}) ? Class::Symbol : Class::Word;
}

// An apostrophe between letters is one of them.
Class class_of(string_view s, size_t at) {
    const char32_t c = scalar_at(s, at);
    if (at > 0 && (c == '\'' || c == 0x2019)) {
        const size_t next = next_character(s, at);
        if (next < s.size() && plain_class(s, previous_character(s, at)) == Class::Word && plain_class(s, next) == Class::Word) return Class::Word;
    }
    return plain_class(s, at);
}

bool in_word(char b) { return b == '_' || (b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z'); }

}  // namespace

char32_t scalar_at(string_view s, size_t at, size_t* next) {
    const auto byte = [&](size_t i) { return i < s.size() ? static_cast<unsigned char>(s[i]) : 0u; };
    const unsigned b = byte(at);
    const size_t n = b < 0x80 ? 1 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
    char32_t c = n == 1 ? b : b & (0xFFu >> (n + 1));
    for (size_t i = 1; i < n; ++i) c = c << 6 | (byte(at + i) & 0x3F);
    if (next) *next = std::min(at + n, s.size());
    return c;
}

bool boundary(string_view s, size_t at) { return at == s.size() || (at < s.size() && (s[at] & 0xC0) != 0x80); }

size_t next_character(string_view s, size_t at) {
    if (at >= s.size()) return s.size();
    size_t to = at;
    const char32_t first = scalar_at(s, at, &to);
    if (first < 32) return to;
    char32_t last = first;
    while (to < s.size()) {
        size_t after = to;
        const char32_t c = scalar_at(s, to, &after);
        const bool pair = flag(first) && flag(c) && last == first && to - at == 4;
        if (!joins(c) && last != 0x200D && !pair) break;
        if (c < 32) break;
        last = pair ? 0 : c;
        to = after;
    }
    return to;
}

size_t previous_character(string_view s, size_t at) {
    if (at == 0) return 0;
    // Characters are only known from the front, but a line break always ends one.
    size_t from = at - 1;
    while (from > 0 && s[from - 1] != '\n' && at - from < 256) --from;
    while (!boundary(s, from)) --from;
    while (true) {
        const size_t to = next_character(s, from);
        if (to >= at) return from;
        from = to;
    }
}

string plain_lines(string_view text) {
    string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i)
        if (text[i] != '\r' || i + 1 == text.size() || text[i + 1] != '\n') out += text[i];
    return out;
}

Sheet sheet_of(string_view text) {
    Sheet s;
    s.text = plain_lines(text);
    return s;
}

size_t line_start(string_view text, size_t at) {
    while (at > 0 && text[at - 1] != '\n') --at;
    return at;
}
size_t line_end(string_view text, size_t at) { return std::min(text.find('\n', at), text.size()); }
size_t line_of(string_view text, size_t at) { return static_cast<size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')); }
size_t start_of(string_view text, size_t n) {
    size_t at = 0;
    for (; n > 0; --n) {
        const size_t end = line_end(text, at);
        if (end == text.size()) break;
        at = end + 1;
    }
    return at;
}

size_t next_cell(string_view text, size_t at, size_t& width) {
    width = text[at] == '\t' ? 2 : 1;
    if (static_cast<unsigned char>(text[at]) < 128) return at + 1;
    if (wide(scalar_at(text, at))) width = 2;
    return next_character(text, at);
}

size_t cells(string_view text, size_t from, size_t to) {
    size_t n = 0, w = 0;
    while (from < to) {
        from = next_cell(text, from, w);
        n += w;
    }
    return n;
}

size_t at_cell(string_view text, size_t from, size_t cell) {
    const size_t end = line_end(text, from);
    size_t n = 0, w = 0;
    while (from < end && n < cell) {
        const size_t next = next_cell(text, from, w);
        if (n + w > cell) break;
        n += w;
        from = next;
    }
    return from;
}

void Sheet::place(size_t at, bool extend) {
    caret = {at, extend ? caret.mark : at};
    run = Run::None;
}

void Sheet::reveal(Grid g) {
    const size_t line = line_of(text, caret.at);
    const size_t rows = std::max<size_t>(g.rows, 1), cols = std::max<size_t>(g.cols, 2);
    if (line < top) top = line;
    else if (line >= top + rows) top = line + 1 - rows;
    const size_t cell = cells(text, line_start(text, caret.at), caret.at);
    if (cell < left) left = cell > 8 ? cell - 8 : 0;
    else if (cell + 1 >= left + cols) left = cell + 2 - cols;
}

void Sheet::splice(size_t from, size_t to, string_view with, Run r) {
    if (r == Run::None || r != run) {
        if (past.size() >= UNDO) past.erase(past.begin());
        past.push_back({text, caret});
    }
    future.clear();
    text.replace(from, to - from, with);
    caret.at = caret.mark = from + with.size();
    goal.reset();
    run = r;
}

void Sheet::insert(string_view with) {
    const string clean = plain_lines(with);
    // A space ends a run, so undo goes back about a word at a time.
    const bool typing = clean.size() < 5 && clean.find_first_of(" \n") == string::npos && caret.at == caret.mark;
    splice(caret.low(), caret.high(), clean, typing ? Run::Typing : Run::None);
}

bool Sheet::step_back(bool redo) {
    std::vector<Shot>& from = redo ? future : past;
    if (from.empty()) return false;
    Shot shot = std::move(from.back());
    from.pop_back();
    (redo ? past : future).push_back({std::move(text), caret});
    text = std::move(shot.text);
    caret = shot.was;
    goal.reset();
    run = Run::None;
    return true;
}

// Up, Down and the page keys: `by` lines, keeping the column.
void Sheet::climb(size_t by, bool down, bool extend) {
    const size_t from = line_start(text, caret.at);
    const size_t cell = goal ? *goal : cells(text, from, caret.at);
    const size_t line = line_of(text, from), last = line_count(text) - 1;
    const size_t to = down ? std::min(line + by, last) : line > by ? line - by : 0;
    place(to == line ? (down ? text.size() : 0) : at_cell(text, start_of(text, to), cell), extend);
    goal = cell;
}

// How far a deletion or a step reaches. Home, End and their kin stop at the line; Ctrl takes them to the ends.
size_t Sheet::reach(int unit, bool right, bool whole) const {
    size_t at = caret.at;
    if (unit == Letter) return right ? next_character(text, at) : previous_character(text, at);
    if (unit == Word) {
        const auto word = [&](size_t i) { return class_of(text, i) == Class::Word; };
        if (right) {
            while (at < text.size() && !word(at)) at = next_character(text, at);
            while (at < text.size() && word(at)) at = next_character(text, at);
        } else {
            while (at > 0 && !word(previous_character(text, at))) at = previous_character(text, at);
            while (at > 0 && word(previous_character(text, at))) at = previous_character(text, at);
        }
        return at;
    }
    if (whole) return right ? text.size() : 0;
    if (right) return line_end(text, at);
    // Home goes to the first letter, and from there to the margin.
    const size_t from = line_start(text, at);
    size_t ink = from;
    while (ink < text.size() && text[ink] == ' ') ++ink;
    return at == ink ? from : ink;
}

bool wants(std::uint32_t key, Mods mods, bool one_line) {
    if (mods.alt) return false;
    if (step_of(key, mods).what != Do::Pass) return true;
    return !one_line && (key == VK_UP || key == VK_DOWN || key == VK_PRIOR || key == VK_NEXT || key == VK_RETURN);
}

After Sheet::keyed(std::uint32_t key, Mods mods, Grid g) {
    const Step step = step_of(key, mods);
    const bool some = caret.at != caret.mark;
    switch (step.what) {
        case Do::Move:
            place(some && !mods.shift && step.unit == Letter ? (step.right ? caret.high() : caret.low()) : reach(step.unit, step.right, mods.cmd), mods.shift);
            goal.reset();
            return After::Nothing;
        case Do::Delete: {
            size_t from = caret.low(), to = caret.high();
            if (!some) {
                const size_t other = reach(step.unit, step.right, false);
                if (other == from) return After::Nothing;
                (other < from ? from : to) = other;
            }
            splice(from, to, "", step.unit == Letter ? Run::Deleting : Run::None);
            return After::Changed;
        }
        case Do::All: caret = {text.size(), 0}; return After::Nothing;
        case Do::Copy: return some ? After::Copy : After::Nothing;
        case Do::Cut: return some ? After::Cut : After::Nothing;
        case Do::Paste: return After::Paste;
        case Do::Undo:
        case Do::Redo: return step_back(step.what == Do::Redo) ? After::Changed : After::Nothing;
        case Do::Pass: break;
    }
    switch (key) {
        case VK_UP: climb(1, false, mods.shift); break;
        case VK_DOWN: climb(1, true, mods.shift); break;
        case VK_PRIOR: climb(g.rows, false, mods.shift); break;
        case VK_NEXT: climb(g.rows, true, mods.shift); break;
        case VK_RETURN: {
            const size_t from = caret.low();
            string pad = "\n";
            for (size_t i = line_start(text, from); i < from && text[i] == ' '; ++i) pad += ' ';
            if (from > 0 && text[from - 1] == '{') pad += "  ";
            insert(pad);
            return After::Changed;
        }
        default: break;
    }
    return After::Nothing;
}

After Sheet::touch(const Touch& t, Grid g) {
    const size_t last = line_count(text) - 1;
    switch (t.kind) {
        case Touch::Kind::Key: {
            const After after = keyed(t.key, t.mods, g);
            reveal(g);
            return after;
        }
        case Touch::Kind::Text:
            insert(t.text);
            reveal(g);
            return After::Changed;
        case Touch::Kind::Press: {
            const size_t from = start_of(text, std::min(t.line, last)), end = line_end(text, from);
            const size_t at = at_cell(text, from, t.cell);
            place(at, t.extend);
            goal.reset();
            if (t.clicks == 2 && end > from) {
                const string_view line = string_view(text).substr(0, end);
                size_t a = at == end ? std::max(previous_character(line, at), from) : at;
                size_t b = next_character(line, a);
                const Class kind = class_of(line, a);
                while (a > from && class_of(line, previous_character(line, a)) == kind) a = previous_character(line, a);
                while (b < end && class_of(line, b) == kind) b = next_character(line, b);
                caret = {b, a};
            } else if (t.clicks > 2) {
                caret = {end < text.size() ? end + 1 : end, from};
            }
            break;
        }
        case Touch::Kind::Drag:
            place(at_cell(text, start_of(text, std::min(t.line, last)), t.cell), true);
            reveal(g);
            break;
        case Touch::Kind::Wheel: {
            wheel += t.dy;
            const float n = std::trunc(wheel / LINE);
            wheel -= n * LINE;
            const auto by = static_cast<std::ptrdiff_t>(n);
            top = static_cast<size_t>(std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(top) + by, 0, static_cast<std::ptrdiff_t>(last)));
            break;
        }
    }
    return After::Nothing;
}

size_t piece(string_view text, size_t at, size_t end, Ink& ink) {
    const char b = text[at];
    ink = Ink::Plain;
    if (b == '#') {
        ink = Ink::Comment;
        return end;
    }
    size_t to = at;
    const bool digit = b >= '0' && b <= '9';
    if (in_word(b)) {
        while (to < end && (in_word(text[to]) || (digit && text[to] == '.' && to + 1 < end && text[to + 1] != '.' && text[to - 1] != '.'))) ++to;
        ink = digit ? Ink::Number : lang::reserved(text.substr(at, to - at)) ? Ink::Word : Ink::Plain;
        while (to < end && text[to] == ' ') ++to;
        return to;
    }
    while (to < end && text[to] != '#' && !in_word(text[to])) ++to;
    return to;
}

}  // namespace menu
