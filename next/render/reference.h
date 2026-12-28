// For tests: how the earlier C++ version drew, from its `Director::render_*` and `shaders.h`: every tile is a quad of its own, and the shader
// works out where each corner goes. What the renderer draws in another way has to look the same.
#pragma once

#include <cmath>
#include <string>
#include <vector>

#include "render/render.h"
#include "render/shaders.h"

namespace render {

inline constexpr const char* OLD_VERTEX = R"(
uniform float near_plane;
uniform float far_plane;
uniform float eye_offset;
uniform vec4 colour;
attribute vec4 corner;
attribute vec2 texture_coord;
varying vec2 out_texture_coord;
varying vec4 out_colour;
mat4 m_perspective = mat4(
    near_plane, 0., 0., 0.,
    0., near_plane, 0., 0.,
    0., 0., (near_plane + far_plane) / (near_plane - far_plane), -1.,
    0., 0., 2. * (near_plane * far_plane) / (near_plane - far_plane), 0.);
mat4 m_virtual = mat4(
    (1 - corner.w) * far_plane / near_plane + corner.w, 0., 0., 0.,
    0., (1 - corner.w) * far_plane / near_plane + corner.w, 0., 0.,
    0., 0., far_plane - near_plane, 0.,
    -eye_offset, 0., -far_plane, 1.);
void main()
{
  gl_Position = m_perspective * m_virtual * vec4(corner.xyz, 1.);
  out_texture_coord = texture_coord;
  out_colour = colour;
}
)";
inline constexpr const char* OLD_FRAGMENT = R"(
uniform sampler2D texture;
varying vec2 out_texture_coord;
varying vec4 out_colour;
void main() { gl_FragColor = out_colour * texture2D(texture, out_texture_coord); }
)";

class Reference {
public:
    explicit Reference(const Style& s) : style(s) {
        std::string why;
        gl.load(why);
        main_ = gl.program(OLD_VERTEX, OLD_FRAGMENT, why);
        // The same spiral, only that it always goes by way of the cone.
        std::string spiral = shaders::SPIRAL_FRAGMENT;
        const std::string shortcut = "if (u[0].y != 0.) ";
        const std::size_t at = spiral.find(shortcut);
        if (at != std::string::npos) spiral.erase(at, shortcut.size());
        spiral_ = gl.program(shaders::SPIRAL_VERTEX, spiral.c_str(), why);
        gl.GenBuffers(1, &buffer_);
        gl.GenVertexArrays(1, &array_);
    }
    ~Reference() {
        gl.DeleteProgram(main_);
        gl.DeleteProgram(spiral_);
        gl.DeleteBuffers(1, &buffer_);
        gl.DeleteVertexArrays(1, &array_);
    }

    void begin(const Target& t) {
        target = t;
        gl.BindFramebuffer(stage::FRAMEBUFFER, t.framebuffer);
        glViewport(0, 0, static_cast<GLsizei>(t.width), static_cast<GLsizei>(t.height));
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    void image(GLuint texture, const core::Picture& p, float alpha, float origin, float zoom) {
        const float x_scale = static_cast<float>(p.width) / static_cast<float>(target.width), y_scale = static_cast<float>(p.height) / static_cast<float>(target.height);
        const float shrink = target.eye != 0 ? 2.5f : 1.0f;
        const float w = std::min(1.0f, x_scale / y_scale) / shrink, h = std::min(1.0f, y_scale / x_scale) / shrink;
        float k = ((1 - origin) * FAR_PLANE + origin) / (FAR_PLANE - zoom * (FAR_PLANE - 1));
        k = std::max(1.0f / 16, std::min(1.0f, k));
        std::vector<float> v;
        const auto quad = [&](float x, float y, float tx, float ty) {
            const float left = std::fmod(tx, 2.0f) == 1 ? 1.0f : 0.0f, low = std::fmod(ty, 2.0f) == 1 ? 0.0f : 1.0f;
            for (const auto& [a, b] : {std::pair(-1.0f, -1.0f), std::pair(1.0f, -1.0f), std::pair(1.0f, 1.0f), std::pair(-1.0f, 1.0f)}) {
                const float s = a < 0 ? left : 1 - left, t = b < 0 ? low : 1 - low;
                v.insert(v.end(), {2 * x * w + a * w, 2 * y * h + b * h, zoom, origin, s * (255.0f / 256) + 1.0f / 512, t * (255.0f / 256) + 1.0f / 512});
            }
        };
        for (float x = 0; k * w * (2 * x - 1) < 1 + 1.0f / 16; ++x)
            for (float y = 0; k * h * (2 * y - 1) < 1; ++y) {
                quad(x, y, x, y);
                if (x > 0) quad(-x, y, x, y);
                if (y > 0) quad(x, -y, x, y);
                if (x > 0 && y > 0) quad(-x, -y, x, y);
            }
        draw(texture, v, {1, 1, 1, alpha});
    }

    // `size`: of the atlas, which has its letters in alpha.
    void text(GLuint atlas, float size, std::span<const glyphs::Corner> corners, const Colour& c, float scale, float x, float y, float origin, float zoom) {
        std::vector<float> v;
        for (const glyphs::Corner& at : corners)
            v.insert(v.end(), {x + 2 * scale * at.x / static_cast<float>(target.width), y - 2 * scale * at.y / static_cast<float>(target.height), zoom, origin, at.u / size, at.v / size});
        draw(atlas, v, c);
    }

    void spiral(const core::draw::Spiral& d) {
        const Colour &a = style.spiral_a, &b = style.spiral_b;
        const float u[][4] = {{FAR_PLANE, target.eye, static_cast<float>(target.width) / static_cast<float>(target.height), static_cast<float>(d.width)},
                              {static_cast<float>(d.kind), d.phase, 0, 0},
                              {a.r, a.g, a.b, a.a},
                              {b.r, b.g, b.b, b.a}};
        gl.UseProgram(spiral_);
        gl.Uniform4fv(gl.GetUniformLocation(spiral_, "u"), 4, u[0]);
        const float v[] = {-1, -1, 1, -1, 1, 1, -1, 1};
        load(v, sizeof v);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        glDrawArrays(GL_QUADS, 0, 4);
        gl.BindVertexArray(0);
    }

    stage::Gl gl;
    Style style;
    Target target;

private:
    void load(const void* data, std::size_t size) {
        gl.BindVertexArray(array_);
        gl.BindBuffer(stage::ARRAY_BUFFER, buffer_);
        gl.BufferData(stage::ARRAY_BUFFER, static_cast<std::ptrdiff_t>(size), data, stage::STREAM_DRAW);
        gl.EnableVertexAttribArray(0);
    }
    void number(const char* name, float x) {
        const auto put = reinterpret_cast<void(APIENTRY*)(GLint, float)>(wglGetProcAddress("glUniform1f"));
        put(gl.GetUniformLocation(main_, name), x);
    }
    void draw(GLuint texture, const std::vector<float>& v, const Colour& c) {
        gl.UseProgram(main_);
        number("near_plane", 1);
        number("far_plane", FAR_PLANE);
        number("eye_offset", target.eye);
        gl.Uniform4fv(gl.GetUniformLocation(main_, "colour"), 1, &c.r);
        glBindTexture(GL_TEXTURE_2D, texture);
        load(v.data(), v.size() * sizeof(float));
        const auto place = reinterpret_cast<GLint(APIENTRY*)(GLuint, const char*)>(wglGetProcAddress("glGetAttribLocation"));
        const GLuint coord = static_cast<GLuint>(place(main_, "texture_coord"));
        gl.EnableVertexAttribArray(coord);
        gl.VertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 24, nullptr);
        gl.VertexAttribPointer(coord, 2, GL_FLOAT, GL_FALSE, 24, reinterpret_cast<const void*>(16));
        glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(v.size() / 6));
        reinterpret_cast<void(APIENTRY*)(GLuint)>(wglGetProcAddress("glDisableVertexAttribArray"))(coord);
        gl.BindVertexArray(0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    GLuint main_ = 0, spiral_ = 0, buffer_ = 0, array_ = 0;
};

}  // namespace render
