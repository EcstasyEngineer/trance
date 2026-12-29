#include "render/render.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "render/shaders.h"

namespace render {

namespace {

// Atlases there can be before a name has to be made while playing: two for each of eight fonts, and some that are growing.
constexpr GLsizei SPARE = 24;
// How much further than the view the tiles reach to the side, since an eye may look past its edge.
constexpr float SIDE = 1.0f / 16.0f;

void texture(GLuint name, GLenum format, GLenum kind, std::uint32_t w, std::uint32_t h) {
    glBindTexture(GL_TEXTURE_2D, name);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, stage::CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, stage::CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, kind, GL_UNSIGNED_BYTE, nullptr);
}

}  // namespace

Renderer::Renderer(std::string root, std::uint32_t height, std::string plain) : fonts_(std::move(root), height), plain_(std::move(plain)) {}

std::unique_ptr<Renderer> Renderer::open(std::string root, std::uint32_t height, std::string plain, std::string& why) {
    std::unique_ptr<Renderer> r(new Renderer(std::move(root), height, std::move(plain)));
    if (!r->build(why)) return nullptr;
    return r;
}

bool Renderer::build(std::string& why) {
    if (!gl_.load(why)) return false;
    const auto program = [&](Program& p, const char* vertex, const char* fragment) {
        p.id = gl_.program(vertex, fragment, why);
        if (p.id) p.u = gl_.GetUniformLocation(p.id, "u");
        return p.id != 0;
    };
    if (!program(picture_, shaders::PICTURE_VERTEX, shaders::PICTURE_FRAGMENT) || !program(planes_, shaders::PICTURE_VERTEX, shaders::PLANES_FRAGMENT)
        || !program(words_, shaders::WORDS_VERTEX, shaders::WORDS_FRAGMENT) || !program(spiral_, shaders::SPIRAL_VERTEX, shaders::SPIRAL_FRAGMENT))
        return false;
    if (!pictures_.open()) return why = "the graphics driver gives no second OpenGL", false;
    shapes_ = mesh(2);
    // A square of four corners, then one triangle that covers the view.
    const float shapes[] = {-1, -1, 1, -1, -1, 1, 1, 1, -1, -1, 3, -1, -1, 3};
    gl_.BufferData(stage::ARRAY_BUFFER, sizeof shapes, shapes, stage::STATIC_DRAW);
    for (Words* w : {&title_, &caption_, &notice_, &rows_[0], &rows_[1]}) w->mesh = mesh(4);
    gl_.BindVertexArray(0);
    spares_.resize(SPARE);
    glGenTextures(SPARE, spares_.data());
    gl_.GenFramebuffers(1, &copier_);
    gl_.GenBuffers(1, &staging_);
    gl_.GenFramebuffers(1, &shot_.framebuffer);
    glGenTextures(1, &shot_.texture);
    return true;
}

Renderer::~Renderer() {
    if (!gl_.DeleteProgram) return;
    for (const Atlas& a : atlases_) glDeleteTextures(1, &a.name);
    if (!spares_.empty()) glDeleteTextures(static_cast<GLsizei>(spares_.size()), spares_.data());
    drop(shot_);
    gl_.DeleteFramebuffers(1, &copier_);
    gl_.DeleteBuffers(1, &staging_);
    for (const Mesh& m : {shapes_, title_.mesh, caption_.mesh, notice_.mesh, rows_[0].mesh, rows_[1].mesh}) {
        gl_.DeleteVertexArrays(1, &m.array);
        gl_.DeleteBuffers(1, &m.buffer);
    }
    for (const Program& p : {picture_, planes_, words_, spiral_}) gl_.DeleteProgram(p.id);
}

Renderer::Mesh Renderer::mesh(int width) {
    Mesh m;
    gl_.GenVertexArrays(1, &m.array);
    gl_.GenBuffers(1, &m.buffer);
    gl_.BindVertexArray(m.array);
    gl_.BindBuffer(stage::ARRAY_BUFFER, m.buffer);
    gl_.EnableVertexAttribArray(0);
    gl_.VertexAttribPointer(0, width, GL_FLOAT, GL_FALSE, 0, nullptr);
    return m;
}

bool Renderer::has(std::uint64_t id) const {
    const auto* const t = pictures_.find(id);
    return t && t->whole();
}

void Renderer::move_to(std::string root) {
    pictures_.clear();
    fonts_.move_to(std::move(root));
    send_letters();
    for (Words* w : {&title_, &caption_, &notice_, &rows_[0], &rows_[1]}) {
        w->stamp.reset();
        w->count = 0;
        w->width = 0;
    }
    rows_ready_.reset();
    noticed_.clear();
}

GLuint Renderer::spare() {
    GLuint name = 0;
    if (spares_.empty()) {
        glGenTextures(1, &name);
        return name;
    }
    name = spares_.back();
    spares_.pop_back();
    return name;
}

// New letters go into their atlases. One that has grown is copied over on the graphics card, so only what is new is ever sent.
void Renderer::send_letters() {
    const auto put_away = [&](GLuint name) {
        // Its name is kept, and hardly any memory.
        texture(name, stage::R8, GL_RED, 1, 1);
        spares_.push_back(name);
    };
    for (const std::uint64_t id : fonts_.gone) {
        const auto at = std::find_if(atlases_.begin(), atlases_.end(), [&](const Atlas& a) { return a.id == id; });
        if (at == atlases_.end()) continue;
        put_away(at->name);
        atlases_.erase(at);
    }
    fonts_.gone.clear();
    if (fonts_.patches.empty()) return;
    // By way of a buffer: the driver may wait up to a whole refresh before it takes them from the program's own memory.
    staged_.clear();
    for (const glyphs::Patch& p : fonts_.patches) staged_.insert(staged_.end(), p.alpha.begin(), p.alpha.end());
    gl_.BindBuffer(stage::PIXEL_UNPACK_BUFFER, staging_);
    gl_.BufferData(stage::PIXEL_UNPACK_BUFFER, static_cast<std::ptrdiff_t>(staged_.size()), staged_.data(), stage::STREAM_DRAW);
    std::size_t from = 0;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (const glyphs::Patch& p : fonts_.patches) {
        auto at = std::find_if(atlases_.begin(), atlases_.end(), [&](const Atlas& a) { return a.id == p.atlas; });
        if (at == atlases_.end()) at = atlases_.insert(at, {p.atlas, 0, 0});
        if (at->size < p.size) {
            const GLuint name = spare();
            // Without this it would be filled from the buffer.
            gl_.BindBuffer(stage::PIXEL_UNPACK_BUFFER, 0);
            texture(name, stage::R8, GL_RED, p.size, p.size);
            if (at->size) {
                gl_.BindFramebuffer(stage::FRAMEBUFFER, copier_);
                gl_.FramebufferTexture2D(stage::FRAMEBUFFER, stage::COLOR_ATTACHMENT0, GL_TEXTURE_2D, at->name, 0);
                glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, static_cast<GLsizei>(at->size), static_cast<GLsizei>(at->size));
                gl_.BindFramebuffer(stage::FRAMEBUFFER, 0);
                put_away(at->name);
            }
            gl_.BindBuffer(stage::PIXEL_UNPACK_BUFFER, staging_);
            at->name = name;
            at->size = p.size;
        }
        glBindTexture(GL_TEXTURE_2D, at->name);
        glTexSubImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(p.x), static_cast<GLint>(p.y), static_cast<GLsizei>(p.w), static_cast<GLsizei>(p.h), GL_RED, GL_UNSIGNED_BYTE, reinterpret_cast<const void*>(from));
        from += p.alpha.size();
    }
    gl_.BindBuffer(stage::PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    fonts_.patches.clear();
}

void Renderer::fill(Words& w) {
    w.count = corners_.size();
    gl_.BindBuffer(stage::ARRAY_BUFFER, w.mesh.buffer);
    gl_.BufferData(stage::ARRAY_BUFFER, static_cast<std::ptrdiff_t>(corners_.size() * sizeof(glyphs::Corner)), corners_.data(), 0x88E8);
}

void Renderer::set(Words& w, const glyphs::Font& font, glyphs::Kind kind, std::string_view text) {
    corners_.clear();
    glyphs::Setter s(font, kind, corners_);
    s.add(text);
    s.centre();
    w.width = s.width();
    w.height = s.height();
    w.atlas = font.atlas(kind);
    fill(w);
}

bool Renderer::turn(const core::Frame& f, std::string_view notice) {
    using glyphs::Kind;
    bool news = false;
    fonts_.turn();
    settled_ = true;
    if (title_.stamp != f.title_stamp && !f.font.empty()) {
        const glyphs::Font* const font = fonts_.choose(f.font);
        if (font && fonts_.ready(*font, f.title, Kind::Large)) {
            set(title_, *font, Kind::Large, f.title);
            title_.stamp = f.title_stamp;
            news = true;
        } else {
            settled_ = false;
        }
    }
    if ((caption_.stamp != f.caption_stamp || rows_ready_ != f.rows_stamp) && !f.small_font.empty()) {
        const glyphs::Font* const font = fonts_.choose(f.small_font);
        if (font && caption_.stamp != f.caption_stamp && fonts_.ready(*font, f.caption, Kind::Small)) {
            set(caption_, *font, Kind::Small, f.caption);
            caption_.stamp = f.caption_stamp;
            news = true;
        }
        if (font && rows_ready_ != f.rows_stamp) {
            bool all = true;
            for (const std::string& row : f.rows) all = fonts_.ready(*font, row, Kind::Small) && all;
            if (all) {
                rows_ready_ = f.rows_stamp;
                news = true;
            }
        }
        settled_ = settled_ && caption_.stamp == f.caption_stamp && rows_ready_ == f.rows_stamp;
    }
    if (noticed_ != notice) {
        const glyphs::Font* const font = notice.empty() ? nullptr : fonts_.choose(plain_);
        if (notice.empty() || (font && fonts_.ready(*font, notice, Kind::Small))) {
            if (font) set(notice_, *font, Kind::Small, notice);
            else notice_.count = 0;
            noticed_ = notice;
            news = true;
        }
    }
    send_letters();
    return news;
}

void Renderer::settle(const core::Frame& f) {
    for (turn(f); !settled_; turn(f)) fonts_.wait();
}

bool Renderer::lacks(std::string_view path) {
    const glyphs::Font* const font = path.empty() ? nullptr : fonts_.choose(path);
    return font && font->failed();
}

// The rows, if they are new or this output has another size than they were set for.
void Renderer::set_rows(const core::Frame& f) {
    Words& w = rows_[view_.eye];
    if (rows_ready_ != f.rows_stamp || (w.stamp == f.rows_stamp && w.view == view_)) return;
    const glyphs::Font* const font = fonts_.choose(f.small_font);
    if (!font) return;
    w.rows = compose(*font, f.rows, view_, corners_);
    w.stamp = f.rows_stamp;
    w.view = view_;
    w.atlas = font->atlas(glyphs::Kind::Small);
    fill(w);
}

void Renderer::draw(const core::Frame& f, const Target& t) {
    target_ = t;
    view_ = {t.width, t.height, t.eye != 0};
    program_ = texture_ = array_ = 0;
    drawn_ = 0;
    gl_.BindFramebuffer(stage::FRAMEBUFFER, t.framebuffer);
    gl_.ActiveTexture(stage::TEXTURE0);
    // The shaders write bytes as they are to be shown.
    glDisable(stage::FRAMEBUFFER_SRGB);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, static_cast<GLsizei>(t.width), static_cast<GLsizei>(t.height));
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    if (t.width && t.height) {
        for (const core::Command& c : f.commands) {
            if (const auto* p = std::get_if<core::draw::Picture>(&c)) picture(*p);
            else if (const auto* s = std::get_if<core::draw::Spiral>(&c)) spiral(*s);
            else if (const auto* l = std::get_if<core::draw::Title>(&c)) title(*l);
            else if (const auto* m = std::get_if<core::draw::SmallSubtext>(&c)) caption(*m);
            else if (const auto* r = std::get_if<core::draw::Subtext>(&c)) {
                set_rows(f);
                rows(*r);
            }
        }
        if (notice_.count) {
            const float scale = std::min(0.8f * static_cast<float>(t.width) / notice_.width, static_cast<float>(t.height) / 24.0f / static_cast<float>(fonts_.pixels(glyphs::Kind::Small)));
            words(notice_, 0, notice_.count, {0.75f, 0.75f, 0.75f, 1}, scale, 0, 0, 0, 0);
        }
    }
    // As others who draw here expect it.
    gl_.UseProgram(0);
    gl_.BindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Renderer::use(const Program& p, GLuint array, GLuint texture, const float (*u)[4], int count) {
    if (program_ != p.id) gl_.UseProgram(program_ = p.id);
    if (array_ != array) gl_.BindVertexArray(array_ = array);
    if (texture && texture_ != texture) glBindTexture(GL_TEXTURE_2D, texture_ = texture);
    gl_.Uniform4fv(p.u, count, u[0]);
}

void Renderer::picture(const core::draw::Picture& d) {
    const core::Picture& p = d.picture;
    if (!p.width || !p.height || !(d.alpha > 0)) return;
    const float zoom = zoomed(d.origin, d.zoom, style.zoom);
    const auto [x, y] = tile_size(p, view_);
    const float c = cover(FAR_PLANE, d.origin, zoom);
    const float across = 2.0f * tiles(c * x, 1.0f + SIDE) - 1.0f, down = 2.0f * tiles(c * y, 1.0f) - 1.0f;
    const auto at = place(FAR_PLANE, target_.eye, d.origin, zoom, x * across, y * down, 0, 0);
    if (!at) return;
    const Pictures::Texture* const t = pictures_.find(p.id);
    if (!t || !t->whole()) {
        ++missing;
        return;
    }
    ++drawn_;
    if (t->layout == core::Layout::Rgba) {
        const float u[][4] = {{at->sx, at->sy, at->x, at->y}, {across / 2, down / 2, d.alpha, 0}};
        use(picture_, shapes_.array, t->name, u, 2);
    } else {
        const float w = static_cast<float>(t->picture.width), h = static_cast<float>(t->picture.height);
        const float half = std::ceil(w / 2), low = std::ceil(h / 2);
        const core::Colours& k = t->colours;
        const float u[][4] = {{at->sx, at->sy, at->x, at->y},
                              {across / 2, down / 2, d.alpha, 0},
                              {w, h, 1.0f / static_cast<float>(core::texels_across(t->picture, t->layout)), 1.0f / static_cast<float>(core::texels_down(t->picture, t->layout))},
                              {half, low, half, t->layout == core::Layout::PlanesAlpha ? h + low : 0},
                              {k.black, k.y, k.rv, k.gu},
                              {k.gv, k.bu, 0, 0}};
        use(planes_, shapes_.array, t->name, u, 6);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Renderer::spiral(const core::draw::Spiral& d) {
    const Colour &a = style.spiral_a, &b = style.spiral_b;
    if (!(a.a > 0) && !(b.a > 0)) return;
    const float u[][4] = {{FAR_PLANE, target_.eye, static_cast<float>(view_.width) / static_cast<float>(view_.height), static_cast<float>(d.width)},
                          {static_cast<float>(d.kind), d.phase, 0, 0},
                          {a.r, a.g, a.b, a.a},
                          {b.r, b.g, b.b, b.a}};
    use(spiral_, shapes_.array, 0, u, 4);
    glDrawArrays(GL_TRIANGLES, 4, 3);
}

void Renderer::title(const core::draw::Title& d) {
    if (title_.width == 0 || title_.height == 0) return;
    const float scale = title_scale(title_.width, title_.height, view_);
    words(title_, 0, title_.count, quantise(style.shadow, 1), 1.2f * scale, 0, 0, d.shadow_origin, zoomed(d.shadow_origin, d.shadow_zoom, style.zoom));
    words(title_, 0, title_.count, quantise(style.words, 1), scale, 0, 0, d.origin, zoomed(d.origin, d.zoom, style.zoom));
}

void Renderer::rows(const core::draw::Subtext& d) {
    const Words& w = rows_[view_.eye];
    const Colour colour = quantise(style.shadow, d.alpha);
    words(w, 0, w.rows.centre, colour, w.rows.scale, 0, 0, 0, 0);
    words(w, w.rows.centre, w.count - w.rows.centre, colour, w.rows.scale, 0, 0, d.origin, d.origin);
}

void Renderer::caption(const core::draw::SmallSubtext& d) {
    if (caption_.width == 0 || caption_.height == 0) return;
    const float scale = caption_height(view_) / (caption_.height / static_cast<float>(view_.height));
    words(caption_, 0, caption_.count, quantise(style.shadow, d.alpha), scale, d.x / 2, d.y / 2, d.origin, d.origin);
}

void Renderer::words(const Words& w, std::size_t first, std::size_t count, const Colour& c, float scale, float x, float y, float origin, float zoom) {
    if (!count || !(c.a > 0)) return;
    const auto at = place(FAR_PLANE, target_.eye, origin, zoom, 2.0f * scale / static_cast<float>(view_.width), -2.0f * scale / static_cast<float>(view_.height), x, y);
    if (!at) return;
    const auto atlas = std::find_if(atlases_.begin(), atlases_.end(), [&](const Atlas& a) { return a.id == w.atlas; });
    if (atlas == atlases_.end()) {
        ++missing;
        return;
    }
    const float texel = 1.0f / static_cast<float>(atlas->size);
    const float u[][4] = {{at->sx, at->sy, at->x, at->y}, {texel, texel, 0, 0}, {c.r, c.g, c.b, c.a}};
    use(words_, w.mesh.array, atlas->name, u, 3);
    glDrawArrays(GL_QUADS, static_cast<GLint>(first), static_cast<GLsizei>(count));
}

bool Renderer::photograph(const core::Frame& f, std::uint32_t w, std::uint32_t h, std::function<void(std::string)> got) {
    if (pictures_.busy()) return false;
    if (shot_width_ != w || shot_height_ != h) {
        canvas(shot_, w, h);
        shot_width_ = w;
        shot_height_ = h;
    }
    const int before = drawn_;
    draw(f, {.framebuffer = shot_.framebuffer, .width = w, .height = h});
    drawn_ = before;
    gl_.BindFramebuffer(stage::FRAMEBUFFER, 0);
    void* const drawn = gl_.FenceSync ? gl_.FenceSync(0x9117, 0) : nullptr;
    // Without this the other context might wait for ever.
    glFlush();
    pictures_.photograph(shot_.texture, w, h, drawn, std::move(got));
    return true;
}

void Renderer::canvas(Canvas& c, std::uint32_t width, std::uint32_t height) {
    if (!c.texture) glGenTextures(1, &c.texture);
    if (!c.framebuffer) gl_.GenFramebuffers(1, &c.framebuffer);
    texture(c.texture, GL_RGBA8, GL_RGBA, width, height);
    gl_.BindFramebuffer(stage::FRAMEBUFFER, c.framebuffer);
    gl_.FramebufferTexture2D(stage::FRAMEBUFFER, stage::COLOR_ATTACHMENT0, GL_TEXTURE_2D, c.texture, 0);
    gl_.BindFramebuffer(stage::FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Renderer::drop(Canvas& c) {
    if (c.framebuffer) gl_.DeleteFramebuffers(1, &c.framebuffer);
    if (c.texture) glDeleteTextures(1, &c.texture);
    c = {};
}

}  // namespace render
