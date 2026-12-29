// Draws a `core::Frame` in as many outputs as there are.
//
// In every frame: `trade`, so that pictures get there; `turn` once the engine has written the frame down; then `draw` for each output. All of it
// belongs to the thread, and the OpenGL context, of `open`. None of it waits for the display, the files or the bank.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/scene.h"
#include "glyphs/fonts.h"
#include "render/pictures.h"
#include "render/place.h"
#include "stage/gl.h"

namespace render {

struct Target {
    // 0 is the window.
    GLuint framebuffer = 0;
    std::uint32_t width = 0, height = 0;
    // How far the eye is to the side, for a headset: `xr::EYE_OFFSET`, and less than 0 for the left one. 0 is a display.
    float eye = 0;
};

// A picture to draw into and read from, for tests and measurements.
struct Canvas {
    GLuint framebuffer = 0, texture = 0;
};

class Renderer {
public:
    // `root` is the show's folder and `height` that of the largest output, both for the letters. `plain` is the font for a notice. Null, and
    // the reason in `why`, if the driver cannot do it.
    static std::unique_ptr<Renderer> open(std::string root, std::uint32_t height, std::string plain, std::string& why);
    // Gives back everything that was lent, so whoever lent it has to outlive this.
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    Style style;

    // Gives back pictures that have been sent and takes more. At the start of a frame, and again before drawing, to take what has come since:
    // a frame of a film gets there a refresh sooner.
    void trade(core::Lender& lender) { pictures_.trade(lender); }
    // Before another lender, or another show: takes nothing new, and is true once everything is given back, which takes a frame or two.
    bool reclaim() { return pictures_.reclaim(); }
    // Then this lets go of all pictures and fonts.
    void move_to(std::string root);
    // Frees a picture, there or not.
    void drop(std::uint64_t id) { pictures_.drop(id); }
    // All of a picture is there.
    bool has(std::uint64_t id) const;
    std::size_t texture_bytes() const { return pictures_.bytes(); }

    // Once a frame, before it is drawn, also while the show is paused: sets new words as soon as their letters are there; until then the ones
    // before them stay. `notice` is said across the middle, over everything. True when something changed that is on screen.
    bool turn(const core::Frame& frame, std::string_view notice = {});
    // The words of the frame and the notice are all as `turn` was asked for. A film waits until they are: `settle`.
    bool settled() const { return settled_; }
    void settle(const core::Frame& frame);
    // The font at `path` has been read, and is none.
    bool lacks(std::string_view path);
    // The notice on screen.
    const std::string& noticed() const { return noticed_; }

    void draw(const core::Frame& frame, const Target& target);
    // Draws the frame once more, as large as that, and gives a PNG of it to `got` on another thread, some refreshes later. False while the one
    // before is not done. An empty one means that it could not be.
    bool photograph(const core::Frame& frame, std::uint32_t width, std::uint32_t height, std::function<void(std::string)> got);

    // Pictures drawn into the last output. 0 while the first ones are still coming.
    int drawn() const { return drawn_; }
    // Draws left out because a picture or its letters were not there. More than 0 is a mistake of whoever calls.
    std::uint64_t missing = 0;

    // Makes one, or changes its size. Leaves the window as the output.
    void canvas(Canvas& c, std::uint32_t width, std::uint32_t height);
    void drop(Canvas& c);

private:
    struct Program {
        GLuint id = 0;
        GLint u = -1;
    };
    struct Mesh {
        GLuint array = 0, buffer = 0;
    };
    // Words on the graphics card.
    struct Words {
        Mesh mesh;
        std::optional<std::uint64_t> stamp;
        std::uint64_t atlas = 0;
        float width = 0, height = 0;
        std::size_t count = 0;
        View view;
        Rows rows;
    };
    struct Atlas {
        std::uint64_t id;
        GLuint name;
        std::uint32_t size;
    };

    Renderer(std::string root, std::uint32_t height, std::string plain);
    bool build(std::string& why);
    Mesh mesh(int width);
    void fill(Words& w);
    void set(Words& w, const glyphs::Font& font, glyphs::Kind kind, std::string_view text);
    void set_rows(const core::Frame& frame);
    void send_letters();
    GLuint spare();

    void use(const Program& p, GLuint array, GLuint texture, const float (*u)[4], int count);
    void picture(const core::draw::Picture& d);
    void spiral(const core::draw::Spiral& d);
    void title(const core::draw::Title& d);
    void rows(const core::draw::Subtext& d);
    void caption(const core::draw::SmallSubtext& d);
    void words(const Words& w, std::size_t first, std::size_t count, const Colour& colour, float scale, float x, float y, float origin, float zoom);

    stage::Gl gl_;
    Pictures pictures_{gl_};
    glyphs::Fonts fonts_;
    std::string plain_;
    Program picture_, planes_, words_, spiral_;
    Mesh shapes_;
    Words title_, caption_, notice_, rows_[2];
    // What the rows can be set in now.
    std::optional<std::uint64_t> rows_ready_;
    std::string noticed_;
    bool settled_ = false;
    std::vector<glyphs::Corner> corners_;
    std::vector<Atlas> atlases_;
    // Names of textures for atlases to come, made at the start, because making one asks OpenGL. And a framebuffer to copy from.
    std::vector<GLuint> spares_;
    GLuint copier_ = 0;
    // Letters on their way.
    GLuint staging_ = 0;
    std::vector<std::uint8_t> staged_;
    Canvas shot_;
    std::uint32_t shot_width_ = 0, shot_height_ = 0;

    // The output being drawn, and what the context holds, so that it is not told twice.
    Target target_;
    View view_;
    GLuint program_ = 0, texture_ = 0, array_ = 0;
    int drawn_ = 0;
};

}  // namespace render
