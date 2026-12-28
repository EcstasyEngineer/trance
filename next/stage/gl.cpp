#include "stage/gl.h"

namespace stage {

namespace {

// Drivers report failure as 0, 1, 2, 3 or -1.
void* find(const char* name) {
    const auto at = reinterpret_cast<std::intptr_t>(wglGetProcAddress(name));
    return at >= -1 && at <= 3 ? nullptr : reinterpret_cast<void*>(at);
}

GLuint compile(const Gl& gl, GLenum kind, const char* source, std::string& why) {
    const GLuint id = gl.CreateShader(kind);
    // Strict drivers refuse GLSL that does not name its version.
    const char* const text[] = {"#version 120\n", source};
    gl.ShaderSource(id, 2, text, nullptr);
    gl.CompileShader(id);
    GLint ok = 0;
    gl.GetShaderiv(id, 0x8B81, &ok);
    if (ok) return id;
    why.resize(4096);
    GLsizei n = 0;
    gl.GetShaderInfoLog(id, 4096, &n, why.data());
    why.resize(static_cast<std::size_t>(n));
    gl.DeleteShader(id);
    return 0;
}

}  // namespace

bool Gl::load(std::string& why) {
    bool all = true;
#define STAGE_GL_FIND(result, name, takes) name = reinterpret_cast<result(APIENTRY*) takes>(find("gl" #name));
#define STAGE_GL_NEED(result, name, takes)       \
    STAGE_GL_FIND(result, name, takes)           \
    if (!name && all) {                          \
        why = "OpenGL has no gl" #name;          \
        all = false;                             \
    }
    STAGE_GL_NEEDED(STAGE_GL_NEED)
    STAGE_GL_WISHED(STAGE_GL_FIND)
#undef STAGE_GL_NEED
#undef STAGE_GL_FIND
    return all;
}

GLuint Gl::program(const char* vertex, const char* fragment, std::string& why) const {
    const GLuint a = compile(*this, 0x8B31, vertex, why), b = a ? compile(*this, 0x8B30, fragment, why) : 0;
    if (!b) return 0;
    const GLuint id = CreateProgram();
    AttachShader(id, a);
    AttachShader(id, b);
    BindAttribLocation(id, 0, "corner");
    LinkProgram(id);
    DeleteShader(a);
    DeleteShader(b);
    GLint ok = 0;
    GetProgramiv(id, 0x8B82, &ok);
    if (ok) return id;
    why.resize(4096);
    GLsizei n = 0;
    GetProgramInfoLog(id, 4096, &n, why.data());
    why.resize(static_cast<std::size_t>(n));
    DeleteProgram(id);
    return 0;
}

bool Second::open() {
    dc_ = wglGetCurrentDC();
    rc_ = wglCreateContext(dc_);
    return rc_ && wglShareLists(wglGetCurrentContext(), rc_);
}

Second::~Second() {
    if (rc_) wglDeleteContext(rc_);
}

bool Second::enter() const { return wglMakeCurrent(dc_, rc_); }
void Second::leave() { wglMakeCurrent(nullptr, nullptr); }

std::uint64_t video_memory() {
    // GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX, then GL_TEXTURE_FREE_MEMORY_ATI. An unknown name leaves zeroes and an error.
    for (const GLenum name : {0x9047u, 0x87FCu}) {
        GLint kb[4] = {};
        glGetIntegerv(name, kb);
        glGetError();
        if (kb[0] > 0) return static_cast<std::uint64_t>(kb[0]) << 10;
    }
    return 0;
}

}  // namespace stage
