// Letters as the show has them: their pictures in atlases, and text set in them with the measures that SFML had. In pixels, y down.
//
// Text is UTF-8. A character that the font lacks is borrowed from one of Windows' own, and an accent that is a character of its own is set
// over or under the letter before it. What is not done: right-to-left order, joined or reordered letters, emoji of several characters.
//
// A thread of its own reads the files and draws the letters. What is left for the frame thread is to put letters side by side, which
// takes microseconds, so a new word is there in the frame that wants it if its letters have been drawn, as they mostly have: whole
// alphabets are drawn while nothing else is to be done.
#pragma once

#include <array>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "glyphs/face.h"

namespace glyphs {

// A corner of a letter: pixels, then texels in the atlas, which stay right when that grows.
struct Corner {
    float x, y, u, v;
    bool operator==(const Corner&) const = default;
};

// Letters for the renderer to put into atlas `atlas`, which is to be `size` texels square by now: a byte of alpha each, the top row first.
struct Patch {
    std::uint64_t atlas;
    std::uint32_t size, x, y, w, h;
    std::vector<std::uint8_t> alpha;
};

// For titles, a third of the height of the output; and for all the rest, a twelfth.
enum class Kind : std::uint8_t { Large, Small };

class Font;
struct Lender;

class Fonts {
public:
    // Paths are relative to the folder `root`, in UTF-8. `height` is that of the largest output.
    Fonts(std::string root, std::uint32_t height, std::size_t limit = 8);
    ~Fonts();
    Fonts(const Fonts&) = delete;
    Fonts& operator=(const Fonts&) = delete;

    // Once a frame: takes what has been drawn, and asks for more of the alphabets.
    void turn();
    // The font, or null while its file is being read: go on with what is there. One that cannot be read is a font too, `failed`, in which every
    // letter is borrowed. The one that was not asked for longest is dropped when there are too many.
    const Font* choose(std::string_view path);
    // Whether all letters of `text` are there. If not, they are drawn from now on.
    bool ready(const Font& font, std::string_view text, Kind kind);
    // Waits until all that was asked for is there, and takes it. For films.
    void wait();
    // Lets go of every font, for another show.
    void move_to(std::string root);

    // For the renderer, which empties them: new letters, and atlases that nobody needs any more.
    std::vector<Patch> patches;
    std::vector<std::uint64_t> gone;

    std::uint32_t pixels(Kind k) const { return px_[static_cast<int>(k)]; }

private:
    struct Ask {
        // A letter in this font, or else a font to read.
        std::shared_ptr<const Face> face;
        std::string path;
        std::uint64_t font;
        std::uint32_t px, code;
        Kind kind;
        bool letter, kana;
    };
    struct Answer;

    bool ask(Font& f, std::string_view text, Kind kind, int most);
    void work();
    Answer answer(const Ask& a, std::vector<Lender>& lenders, std::vector<float>& cover) const;

    std::string root_;
    std::array<std::uint32_t, 2> px_;
    std::size_t limit_;
    // The last one used first.
    std::vector<std::unique_ptr<Font>> fonts_;
    std::uint64_t next_ = 1;
    std::size_t away_ = 0;
    // Fonts being read, by path; and answers to asks from before `move_to`.
    std::vector<std::pair<std::string, std::uint64_t>> reading_;
    std::vector<Answer> taken_;

    std::mutex lock_;
    std::condition_variable news_, done_;
    std::vector<Ask> asks_;
    std::vector<Answer> answers_;
    bool over_ = false;
    std::thread thread_;
};

// A font with the letters drawn so far. It is `Fonts` that makes and changes it.
class Font {
public:
    bool failed() const { return !face_; }
    std::uint64_t atlas(Kind k) const { return id_ * 2 + static_cast<std::uint64_t>(k); }

private:
    friend class Fonts;
    friend class Setter;
    struct Glyph {
        std::uint32_t index;
        float advance = 0;
        // How far rounding moved the advance, in 64ths of a pixel. SFML pays it back through kerning.
        float rounding = 0;
        Box box;
        std::uint32_t u = 0, v = 0;
    };
    struct Shelf {
        std::uint32_t top, height, used;
    };
    struct Other {
        std::uint32_t code, slot;
    };
    // The letters of one size.
    struct Page {
        double scale = 0;
        float line = 0, px = 0;
        // For each character of ASCII, and then the others in order: its place in `glyphs` plus one, 0, or `ASKED`.
        std::array<std::uint32_t, 128> ascii{};
        std::vector<Other> others;
        std::vector<Glyph> glyphs;
        std::vector<Shelf> shelves;
        // The atlas's width and height. It doubles when it is full, and letters keep their places.
        std::uint32_t next = 0, size = 128;

        std::uint32_t slot(std::uint32_t code) const;
        std::uint32_t& place(std::uint32_t code);
        bool reserve(std::uint32_t w, std::uint32_t h, std::uint32_t& x, std::uint32_t& y);
    };
    static constexpr std::uint32_t ASKED = ~0u;

    std::string path_;
    std::uint64_t id_ = 0;
    std::shared_ptr<const Face> face_;
    std::array<Page, 2> pages_;
    // The whole alphabet is there.
    bool complete_ = false;
};

// Sets text whose letters are `ready`, adding four corners to `out` for each, clockwise from the top left.
class Setter {
public:
    Setter(const Font& font, Kind kind, std::vector<Corner>& out);
    // Goes on where the last text ended.
    void add(std::string_view text);
    // Of the box around the letters, not of how far they advance; 0 for text without ink.
    float width() const { return out_.size() == from_ ? 0 : right_ - left_; }
    float height() const { return out_.size() == from_ ? 0 : bottom_ - top_; }
    // Moves everything so that the middle of that box lies at 0, `down`.
    void centre(float down = 0);

private:
    float kerning(std::uint32_t left, std::uint32_t right) const;

    const Font& font_;
    const Font::Page& page_;
    std::vector<Corner>& out_;
    std::size_t from_;
    float x_ = 0, y_ = 0, left_ = 256, top_ = 256, right_ = -256, bottom_ = -256;
    // The slot of the letter before, and its box, on which an accent would go, accents and all.
    std::uint32_t before_ = 0;
    float on_left_ = 0, on_right_ = 0, on_top_ = 0, on_bottom_ = 0;
};

}  // namespace glyphs
