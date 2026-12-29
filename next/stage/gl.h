// OpenGL as the renderer uses it: what `gl.h` lacks is asked of the driver once, for the context that is current then.
#pragma once

#include <windows.h>
#include <GL/gl.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace stage {

// Functions newer than OpenGL 1.1: what they return, their name without `gl`, what they take. Without one of these there is no picture.
#define STAGE_GL_NEEDED(X)                                                                                  \
    X(GLuint, CreateShader, (GLenum))                                                                       \
    X(void, ShaderSource, (GLuint, GLsizei, const char* const*, const GLint*))                              \
    X(void, CompileShader, (GLuint))                                                                        \
    X(void, GetShaderiv, (GLuint, GLenum, GLint*))                                                          \
    X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei*, char*))                                           \
    X(void, DeleteShader, (GLuint))                                                                         \
    X(GLuint, CreateProgram, ())                                                                            \
    X(void, AttachShader, (GLuint, GLuint))                                                                 \
    X(void, BindAttribLocation, (GLuint, GLuint, const char*))                                              \
    X(void, LinkProgram, (GLuint))                                                                          \
    X(void, GetProgramiv, (GLuint, GLenum, GLint*))                                                         \
    X(void, GetProgramInfoLog, (GLuint, GLsizei, GLsizei*, char*))                                          \
    X(void, UseProgram, (GLuint))                                                                           \
    X(void, DeleteProgram, (GLuint))                                                                        \
    X(GLint, GetUniformLocation, (GLuint, const char*))                                                     \
    X(void, Uniform4fv, (GLint, GLsizei, const float*))                                                     \
    X(void, GenBuffers, (GLsizei, GLuint*))                                                                 \
    X(void, BindBuffer, (GLenum, GLuint))                                                                   \
    X(void, BufferData, (GLenum, std::ptrdiff_t, const void*, GLenum))                                      \
    X(void, GetBufferSubData, (GLenum, std::ptrdiff_t, std::ptrdiff_t, void*))                              \
    X(void, DeleteBuffers, (GLsizei, const GLuint*))                                                        \
    X(void, EnableVertexAttribArray, (GLuint))                                                              \
    X(void, VertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void*))                  \
    X(void, GenVertexArrays, (GLsizei, GLuint*))                                                            \
    X(void, BindVertexArray, (GLuint))                                                                      \
    X(void, DeleteVertexArrays, (GLsizei, const GLuint*))                                                   \
    X(void, ActiveTexture, (GLenum))                                                                        \
    X(void, GenFramebuffers, (GLsizei, GLuint*))                                                            \
    X(void, BindFramebuffer, (GLenum, GLuint))                                                              \
    X(void, FramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))                                  \
    X(GLenum, CheckFramebufferStatus, (GLenum))                                                             \
    X(void, DeleteFramebuffers, (GLsizei, const GLuint*))

// Null in an old driver. It works without them, only slower.
#define STAGE_GL_WISHED(X)                                                                                  \
    X(void*, FenceSync, (GLenum, GLbitfield))                                                               \
    X(GLenum, ClientWaitSync, (void*, GLbitfield, std::uint64_t))                                           \
    X(void, DeleteSync, (void*))                                                                            \
    X(void, BufferStorage, (GLenum, std::ptrdiff_t, const void*, GLbitfield))                               \
    X(void, TexStorage2D, (GLenum, GLsizei, GLenum, GLsizei, GLsizei))                                      \
    X(void*, MapBufferRange, (GLenum, std::ptrdiff_t, std::ptrdiff_t, GLbitfield))

struct Gl {
#define STAGE_GL_FIELD(result, name, takes) result(APIENTRY* name) takes = nullptr;
    STAGE_GL_NEEDED(STAGE_GL_FIELD)
    STAGE_GL_WISHED(STAGE_GL_FIELD)
#undef STAGE_GL_FIELD

    // False, and which one in `why`, if something that is needed is missing.
    bool load(std::string& why);
    // A program whose only attribute, at place 0, is `corner`. 0, and the driver's words in `why`, if it refuses.
    GLuint program(const char* vertex, const char* fragment, std::string& why) const;
};

inline constexpr GLenum ARRAY_BUFFER = 0x8892, PIXEL_UNPACK_BUFFER = 0x88EC, PIXEL_PACK_BUFFER = 0x88EB, STREAM_DRAW = 0x88E0, STATIC_DRAW = 0x88E4;
inline constexpr GLenum FRAMEBUFFER = 0x8D40, COLOR_ATTACHMENT0 = 0x8CE0, FRAMEBUFFER_COMPLETE = 0x8CD5;
inline constexpr GLenum TEXTURE0 = 0x84C0, CLAMP_TO_EDGE = 0x812F, R8 = 0x8229, FRAMEBUFFER_SRGB = 0x8DB9;

// A second context that shares textures and buffers with the current one, for a thread that sends pictures while this one draws.
class Second {
public:
    Second() = default;
    Second(const Second&) = delete;
    Second& operator=(const Second&) = delete;
    // The other thread must have left it.
    ~Second();
    // Leaves the caller's own context current. False where the driver cannot do it.
    bool open();
    // Makes it current on the thread that calls, until `leave`.
    bool enter() const;
    static void leave();

private:
    HDC dc_ = nullptr;
    HGLRC rc_ = nullptr;
};

// Memory that the graphics card has of its own, in bytes, or 0 if its driver does not say: only those of NVIDIA and AMD do. It asks
// OpenGL and so waits; for the start of a program.
std::uint64_t video_memory();

}  // namespace stage
