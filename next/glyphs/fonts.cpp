#include "glyphs/fonts.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace glyphs {

// One of Windows' fonts, kept open to borrow from.
struct Lender {
    const char* name;
    std::shared_ptr<const Face> face;
};

struct Fonts::Answer {
    std::uint64_t font;
    bool letter;
    std::shared_ptr<const Face> face;
    std::uint32_t code;
    Kind kind;
    Font::Glyph glyph;
    std::vector<std::uint8_t> alpha;
};

namespace {

constexpr std::string_view ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-!?():;,.'\u2019";
// Letters of the alphabets asked for at a time, so that what is on screen next never waits for many.
constexpr int AHEAD = 12;
constexpr std::uint32_t PADDING = 2;
// What every OpenGL 4.1 driver takes.
constexpr std::uint32_t MOST_SIZE = 16'384;
// In place of a letter's number in the font, with the character: it is borrowed.
constexpr std::uint32_t BORROWED = 0x8000'0000;
// The largest of Windows' has 20 MB.
constexpr std::size_t LENDERS = 3;
constexpr DWORD MOST_BYTES = 256u << 20;

// The next character. A byte that begins none counts as one that no font has.
std::uint32_t next_char(std::string_view s, std::size_t& at) {
    const auto byte = [&](std::size_t i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(s[i])); };
    const std::uint32_t b = byte(at++);
    if (b < 0x80) return b;
    const int more = b >= 0xF0 && b < 0xF5 ? 3 : b >= 0xE0 ? 2 : b >= 0xC2 ? 1 : 0;
    if (!more || b >= 0xF5 || at + static_cast<std::size_t>(more) > s.size()) return 0xFFFD;
    std::uint32_t c = b & (0x3F >> more);
    for (int i = 0; i < more; ++i) {
        const std::uint32_t x = byte(at + static_cast<std::size_t>(i));
        if ((x & 0xC0) != 0x80) return 0xFFFD;
        c = c << 6 | (x & 0x3F);
    }
    at += static_cast<std::size_t>(more);
    return c;
}

constexpr bool in(std::uint32_t c, std::uint32_t from, std::uint32_t to) { return c >= from && c <= to; }

// Characters that only steer other software: byte order marks, joiners, marks of direction and of variation.
constexpr bool silent(std::uint32_t c) {
    return c == 0xFEFF || c == 0xAD || in(c, 0x200B, 0x200F) || in(c, 0x202A, 0x202E) || in(c, 0x2060, 0x2069) || in(c, 0xFE00, 0xFE0F)
           || (c < ' ' && c != '\t' && c != '\n' && c != 11);
}
constexpr bool moves(std::uint32_t c) { return c == '\t' || c == '\n' || c == 11; }

// Spaces of any width, and a break that some editors write between lines.
constexpr std::uint32_t plain(std::uint32_t c) {
    if (c == 0xA0 || in(c, 0x2000, 0x200A) || c == 0x202F || c == 0x3000) return ' ';
    return c == 0x2028 || c == 0x2029 ? '\n' : c;
}

enum class Mark { None, Above, Below, Across };

// Where an accent goes on the letter before it.
constexpr Mark mark_of(std::uint32_t c) {
    if (c < 0x300) return Mark::None;
    if (in(c, 0x1AB0, 0x1AFF) || in(c, 0x1DC0, 0x1DFF) || in(c, 0x20D0, 0x20FF) || in(c, 0xFE20, 0xFE2F)) return Mark::Above;
    if (c >= 0x370) return Mark::None;
    if (in(c, 0x334, 0x338)) return Mark::Across;
    if (in(c, 0x316, 0x319) || in(c, 0x31C, 0x320) || in(c, 0x323, 0x333) || in(c, 0x339, 0x33C) || in(c, 0x347, 0x349) || c == 0x34D || c == 0x34E
        || in(c, 0x353, 0x356) || c == 0x359 || c == 0x35A)
        return Mark::Below;
    return Mark::Above;
}

// Windows' fonts to look for a character in, the likeliest first. Chinese and Japanese share characters and draw them differently, so kana
// earlier in the text decide.
std::array<const char*, 4> lenders_of(std::uint32_t c, bool kana) {
    const bool han = in(c, 0x2E80, 0x2FFF) || in(c, 0x3400, 0x9FFF) || in(c, 0xF900, 0xFAFF) || in(c, 0x20000, 0x3FFFF);
    if ((han && kana) || in(c, 0x3000, 0x30FF) || in(c, 0x31F0, 0x33FF) || in(c, 0xFF00, 0xFFEF)) return {"YuGothM.ttc", "msgothic.ttc", "msyh.ttc", "simsun.ttc"};
    if (han) return {"msyh.ttc", "simsun.ttc", "YuGothM.ttc", "SimsunExtG.ttf"};
    if (in(c, 0x1100, 0x11FF) || in(c, 0xA960, 0xD7FF)) return {"malgun.ttf", "gulim.ttc", "segoeui.ttf", "arial.ttf"};
    if (in(c, 0x900, 0xDFF)) return {"Nirmala.ttc", "Nirmala.ttf", "segoeui.ttf", "arial.ttf"};
    if (in(c, 0xE00, 0xEFF) || in(c, 0x1780, 0x17FF)) return {"LeelawUI.ttf", "tahoma.ttf", "segoeui.ttf", "arial.ttf"};
    if (in(c, 0xF00, 0x109F)) return {"mmrtext.ttf", "himalaya.ttf", "segoeui.ttf", "arial.ttf"};
    if (in(c, 0x1200, 0x16FF)) return {"ebrima.ttf", "gadugi.ttf", "segoeui.ttf", "arial.ttf"};
    if (in(c, 0x2190, 0x2DFF) || c >= 0x1F000) return {"seguisym.ttf", "seguiemj.ttf", "segoeui.ttf", "arial.ttf"};
    return {"segoeui.ttf", "arial.ttf", "seguisym.ttf", "sylfaen.ttf"};
}

// Null for a file that is not there or no font.
std::shared_ptr<const Face> open_face(const std::string& path) {
    std::wstring wide(path.size() + 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
    const HANDLE file = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER size{};
    std::vector<std::uint8_t> data;
    DWORD got = 0;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= MOST_BYTES) {
        data.resize(static_cast<std::size_t>(size.QuadPart));
        if (!ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &got, nullptr)) got = 0;
    }
    CloseHandle(file);
    data.resize(got);
    try {
        return std::make_shared<const Face>(std::move(data));
    } catch (const BadFont&) {
        return nullptr;
    }
}

bool absolute(std::string_view path) { return (path.size() > 1 && path[1] == ':') || path.starts_with('/') || path.starts_with('\\'); }

}  // namespace

std::uint32_t Font::Page::slot(std::uint32_t code) const {
    if (code < 128) return ascii[code];
    const auto at = std::lower_bound(others.begin(), others.end(), code, [](const Other& o, std::uint32_t c) { return o.code < c; });
    return at != others.end() && at->code == code ? at->slot : 0;
}

std::uint32_t& Font::Page::place(std::uint32_t code) {
    if (code < 128) return ascii[code];
    auto at = std::lower_bound(others.begin(), others.end(), code, [](const Other& o, std::uint32_t c) { return o.code < c; });
    if (at == others.end() || at->code != code) at = others.insert(at, {code, 0});
    return at->slot;
}

// SFML's packing: the first shelf that this height fills by 70 percent at least, or a new one a little taller.
bool Font::Page::reserve(std::uint32_t w, std::uint32_t h, std::uint32_t& x, std::uint32_t& y) {
    auto at = std::find_if(shelves.begin(), shelves.end(), [&](const Shelf& s) {
        const float ratio = static_cast<float>(h) / static_cast<float>(s.height);
        return ratio >= 0.7f && ratio <= 1.0f && w <= size - s.used;
    });
    if (at == shelves.end()) {
        const std::uint32_t tall = h + h / 10;
        while (next + tall >= size || w >= size) {
            if (size * 2 > MOST_SIZE) return false;
            size *= 2;
        }
        shelves.push_back({next, tall, 0});
        next += tall;
        at = shelves.end() - 1;
    }
    x = at->used;
    y = at->top;
    at->used += w;
    return true;
}

Fonts::Fonts(std::string root, std::uint32_t height, std::size_t limit)
    : root_(std::move(root)), px_{std::max(height / 3, 1u), std::max(height / 12, 1u)}, limit_(std::max<std::size_t>(limit, 1)), thread_([this] { work(); }) {}

Fonts::~Fonts() {
    {
        const std::lock_guard hold(lock_);
        over_ = true;
    }
    news_.notify_one();
    thread_.join();
}

void Fonts::move_to(std::string root) {
    root_ = std::move(root);
    // Answers for a font that nobody knows are forgotten, and no number comes twice.
    reading_.clear();
    patches.clear();
    for (const auto& f : fonts_) gone.insert(gone.end(), {f->atlas(Kind::Large), f->atlas(Kind::Small)});
    fonts_.clear();
}

const Font* Fonts::choose(std::string_view path) {
    const auto at = std::find_if(fonts_.begin(), fonts_.end(), [&](const auto& f) { return f->path_ == path; });
    if (at != fonts_.end()) {
        std::rotate(fonts_.begin(), at, at + 1);
        return fonts_[0].get();
    }
    if (std::any_of(reading_.begin(), reading_.end(), [&](const auto& r) { return r.first == path; })) return nullptr;
    reading_.emplace_back(path, next_);
    {
        const std::lock_guard hold(lock_);
        asks_.push_back({.path = root_.empty() || absolute(path) ? std::string(path) : root_ + "/" + std::string(path), .font = next_});
    }
    news_.notify_one();
    ++next_;
    ++away_;
    return nullptr;
}

bool Fonts::ready(const Font& font, std::string_view text, Kind kind) {
    const auto at = std::find_if(fonts_.begin(), fonts_.end(), [&](const auto& f) { return f.get() == &font; });
    return at != fonts_.end() && ask(**at, text, kind, 1 << 20);
}

// Asks for letters that are not there, at most so many.
bool Fonts::ask(Font& f, std::string_view text, Kind kind, int most) {
    Font::Page& page = f.pages_[static_cast<int>(kind)];
    bool all = true, kana = false, told = false;
    const auto one = [&](std::uint32_t code) {
        const std::uint32_t slot = page.slot(code);
        if (slot && slot != Font::ASKED) return;
        all = false;
        if (slot || most-- <= 0) return;
        page.place(code) = Font::ASKED;
        ++away_;
        told = true;
        const std::lock_guard hold(lock_);
        asks_.push_back({.face = f.face_, .font = f.id_, .px = pixels(kind), .code = code, .kind = kind, .letter = true, .kana = kana});
    };
    one(' ');
    for (std::size_t at = 0; at < text.size();) {
        const std::uint32_t code = plain(next_char(text, at));
        kana = kana || in(code, 0x3040, 0x30FF);
        if (!silent(code) && !moves(code)) one(code);
    }
    if (told) news_.notify_one();
    return all;
}

void Fonts::turn() {
    if (away_) {
        const std::lock_guard hold(lock_);
        taken_.swap(answers_);
    }
    for (Answer& a : taken_) {
        --away_;
        if (!a.letter) {
            const auto r = std::find_if(reading_.begin(), reading_.end(), [&](const auto& x) { return x.second == a.font; });
            if (r == reading_.end()) continue;
            auto f = std::make_unique<Font>();
            f->path_ = std::move(r->first);
            reading_.erase(r);
            f->id_ = a.font;
            f->face_ = std::move(a.face);
            for (int k = 0; k < 2; ++k) {
                Font::Page& p = f->pages_[k];
                p.px = static_cast<float>(px_[k]);
                if (f->face_) {
                    p.scale = static_cast<double>(px_[k]) / f->face_->upem();
                    p.line = static_cast<float>(std::floor(f->face_->line() * p.scale + 0.5));
                }
                while (p.size < px_[k] * 4 && p.size < 4096) p.size *= 2;
            }
            fonts_.insert(fonts_.begin(), std::move(f));
            if (fonts_.size() > limit_) {
                gone.insert(gone.end(), {fonts_.back()->atlas(Kind::Large), fonts_.back()->atlas(Kind::Small)});
                fonts_.pop_back();
            }
            continue;
        }
        const auto f = std::find_if(fonts_.begin(), fonts_.end(), [&](const auto& x) { return x->id_ == a.font; });
        if (f == fonts_.end()) continue;
        Font::Page& p = (*f)->pages_[static_cast<int>(a.kind)];
        // Characters can share a letter: the box for all that nobody has.
        const auto same = std::find_if(p.glyphs.begin(), p.glyphs.end(), [&](const Font::Glyph& g) { return g.index == a.glyph.index; });
        if (same != p.glyphs.end()) {
            p.place(a.code) = static_cast<std::uint32_t>(same - p.glyphs.begin()) + 1;
            continue;
        }
        if (!a.alpha.empty()) {
            const std::uint32_t w = a.glyph.box.width + 2 * PADDING, h = a.glyph.box.height + 2 * PADDING;
            std::uint32_t x = 0, y = 0;
            if (p.reserve(w, h, x, y)) {
                a.glyph.u = x + PADDING;
                a.glyph.v = y + PADDING;
                patches.push_back({(*f)->atlas(a.kind), p.size, x, y, w, h, std::move(a.alpha)});
            } else {
                a.glyph.box = {};
            }
        }
        p.glyphs.push_back(a.glyph);
        p.place(a.code) = static_cast<std::uint32_t>(p.glyphs.size());
    }
    taken_.clear();
    if (away_) return;
    for (const auto& f : fonts_) {
        if (f->complete_ || f->failed()) continue;
        f->complete_ = ask(*f, ALPHABET, Kind::Large, AHEAD) && ask(*f, ALPHABET, Kind::Small, AHEAD);
        if (!f->complete_) return;
    }
}

void Fonts::wait() {
    const std::size_t before = away_;
    if (before) {
        std::unique_lock hold(lock_);
        done_.wait(hold, [&] { return answers_.size() >= before; });
    }
    turn();
}

void Fonts::work() {
    std::vector<Lender> lenders;
    std::vector<float> cover;
    std::vector<Ask> asks;
    std::unique_lock hold(lock_);
    for (;;) {
        // What is only kept in case it is needed again goes after a while.
        while (!over_ && asks_.empty()) {
            if (lenders.empty() && cover.empty()) news_.wait(hold);
            else if (news_.wait_for(hold, std::chrono::seconds(10)) == std::cv_status::timeout) {
                lenders.clear();
                cover = {};
            }
        }
        if (over_) return;
        asks.swap(asks_);
        for (Ask& a : asks) {
            hold.unlock();
            Answer r = answer(a, lenders, cover);
            hold.lock();
            if (over_) return;
            answers_.push_back(std::move(r));
            done_.notify_one();
        }
        asks.clear();
    }
}

Fonts::Answer Fonts::answer(const Ask& a, std::vector<Lender>& lenders, std::vector<float>& cover) const {
    Answer r{.font = a.font, .letter = a.letter, .code = a.code, .kind = a.kind};
    if (!a.letter) {
        r.face = open_face(a.path);
        return r;
    }
    const Face* from = a.face.get();
    std::uint32_t glyph = from ? from->glyph_of(a.code) : 0;
    r.glyph.index = glyph;
    if (!glyph && (!from || a.code != ' ')) {
        for (const char* const name : lenders_of(a.code, a.kana)) {
            auto at = std::find_if(lenders.begin(), lenders.end(), [&](const Lender& l) { return l.name == std::string_view(name); });
            if (at == lenders.end()) {
                if (lenders.size() >= LENDERS) lenders.erase(lenders.begin());
                lenders.push_back({name, open_face(std::string("C:/Windows/Fonts/") + name)});
                at = lenders.end() - 1;
            }
            if (at->face && (glyph = at->face->glyph_of(a.code)) != 0) {
                from = at->face.get();
                r.glyph.index = BORROWED | a.code;
                break;
            }
        }
    }
    if (!from) return r;
    // A letter that cannot be read, or that is absurdly large, takes no room and shows nothing.
    try {
        const double scale = static_cast<double>(a.px) / from->upem();
        std::vector<Seg> segs;
        const std::uint32_t units = from->advance(glyph);
        from->outline(glyph, segs);
        const float exact = static_cast<float>(std::floor(units * scale * 64.0 + 0.5));
        const Box box = fit(segs, scale);
        // A damaged font would ask for gigabytes.
        if (box.width > 8 * a.px || box.height > 4 * a.px) return r;
        r.alpha = paint(segs, box, PADDING, cover);
        r.glyph.advance = std::floor(exact / 64.0f + 0.5f);
        r.glyph.rounding = r.glyph.advance * 64.0f - exact;
        r.glyph.box = box;
    } catch (const BadFont&) {
    }
    return r;
}

Setter::Setter(const Font& font, Kind kind, std::vector<Corner>& out) : font_(font), page_(font.pages_[static_cast<int>(kind)]), out_(out), from_(out.size()) {}

float Setter::kerning(std::uint32_t left, std::uint32_t right) const {
    if (!left || !right || !font_.face_) return 0;
    const Font::Glyph &a = page_.glyphs[left - 1], &b = page_.glyphs[right - 1];
    const std::int32_t units = (a.index | b.index) & BORROWED ? 0 : font_.face_->kerning(a.index, b.index);
    const float kern = static_cast<float>(std::floor(units * page_.scale * 64.0 + 0.5));
    return std::floor((kern - a.rounding + 32.0f) / 64.0f);
}

void Setter::add(std::string_view text) {
    const std::uint32_t blank = page_.slot(' ');
    if (!blank || blank == Font::ASKED) return;
    const float space = page_.glyphs[blank - 1].advance;
    for (std::size_t at = 0; at < text.size();) {
        const std::uint32_t c = plain(next_char(text, at));
        if (silent(c)) continue;
        if (moves(c)) {
            // This only pays back what rounding did to the last letter.
            x_ += kerning(before_, blank);
            before_ = blank;
            if (c == '\t') {
                x_ += space * 4;
            } else if (c == 11) {
                y_ += page_.line * 4;
            } else {
                y_ += page_.line;
                x_ = 0;
            }
            continue;
        }
        const std::uint32_t slot = page_.slot(c);
        if (!slot || slot == Font::ASKED) continue;
        const Font::Glyph& g = page_.glyphs[slot - 1];
        const Mark mark = mark_of(c);
        const float w = static_cast<float>(g.box.width), h = static_cast<float>(g.box.height);
        float x = x_ + static_cast<float>(g.box.left), y = y_ + static_cast<float>(g.box.top);
        if (mark == Mark::None || !before_) {
            const float kern = kerning(before_, slot);
            x += kern;
            x_ += kern;
            before_ = slot;
            if (c == ' ') {
                x_ += space;
                continue;
            }
            x_ += g.advance;
            on_left_ = x;
            on_right_ = x + w;
            on_top_ = y;
            on_bottom_ = y + h;
        } else {
            // Over the middle of the letter, clear of it and of the accents already there.
            const float gap = std::floor(page_.px / 24.0f);
            x = std::floor((on_left_ + on_right_ - w) / 2.0f + 0.5f);
            if (mark == Mark::Above) {
                on_top_ = y = on_top_ - gap - h;
            } else if (mark == Mark::Below) {
                y = on_bottom_ + gap;
                on_bottom_ = y + h;
            } else {
                y = std::floor((on_top_ + on_bottom_ - h) / 2.0f + 0.5f);
            }
        }
        left_ = std::min(left_, x);
        top_ = std::min(top_, y);
        right_ = std::max(right_, x + w);
        bottom_ = std::max(bottom_, y + h);
        if (!g.box.width) continue;
        const float u1 = static_cast<float>(g.u), v1 = static_cast<float>(g.v), u2 = u1 + w, v2 = v1 + h;
        out_.insert(out_.end(), {{x, y, u1, v1}, {x + w, y, u2, v1}, {x + w, y + h, u2, v2}, {x, y + h, u1, v2}});
    }
}

void Setter::centre(float down) {
    const float x = left_ + (right_ - left_) / 2.0f, y = top_ + (bottom_ - top_) / 2.0f;
    for (std::size_t i = from_; i < out_.size(); ++i) {
        out_[i].x -= x;
        out_[i].y = out_[i].y - y + down;
    }
}

}  // namespace glyphs
