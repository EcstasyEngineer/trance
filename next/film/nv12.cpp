#include "film/nv12.h"

#include <windows.h>
#include <GL/gl.h>

namespace film {

namespace {

constexpr GLenum FRAGMENT_SHADER = 0x8B30, VERTEX_SHADER = 0x8B31, LINK_STATUS = 0x8B82, FRAMEBUFFER = 0x8D40, COLOR_ATTACHMENT0 = 0x8CE0,
                 FRAMEBUFFER_COMPLETE = 0x8CD5, PIXEL_PACK_BUFFER = 0x88EB, STREAM_READ = 0x88E1, TEXTURE0 = 0x84C0, FRAMEBUFFER_SRGB = 0x8DB9;
constexpr GLbitfield MAP_READ_BIT = 1;

// Two triangles would do as well as one that is too large.
const char* const VERTEX = "#version 130\nvoid main(){gl_Position=vec4(float(gl_VertexID&1)*4.-1.,float(gl_VertexID>>1)*4.-1.,0,1);}";

// Each texel of the target holds four bytes that follow each other in a row: luma for the first `size.w` rows, and below them blue and red
// in turn. `size` is the picture's own, and the last its height as stored.
const char* const FRAGMENT = R"(#version 130
uniform sampler2D drawn;
uniform ivec4 size;
out vec4 bytes;
vec3 at(int x,int y){return texelFetch(drawn,ivec2(clamp(x,0,size.x-1),size.y-1-min(y,size.y-1)),0).rgb;}
const vec3 k=vec3(.2126,.7152,.0722);
// Rounded here, because drivers do it less exactly.
float luma(int x,int y){return floor(16.5+219.*dot(at(x,y),k))/255.;}
vec2 chroma(int x,int y){
 vec3 c=((at(x,y)+at(x,y+1))*2.+at(x-1,y)+at(x+1,y)+at(x-1,y+1)+at(x+1,y+1))/8.;
 return floor(128.5+224.*(c.br-dot(c,k))/vec2(1.8556,1.5748))/255.;
}
void main(){
 ivec2 p=ivec2(gl_FragCoord.xy);
 int x=p.x*4;
 if(p.y<size.w)bytes=vec4(luma(x,p.y),luma(x+1,p.y),luma(x+2,p.y),luma(x+3,p.y));
 else{int y=(p.y-size.w)*2;bytes=vec4(chroma(x,y),chroma(x+2,y));}
}
)";

}  // namespace

#define FILM_GL(X)                                                                          \
    X(GLuint, CreateShader, (GLenum))                                                       \
    X(void, ShaderSource, (GLuint, GLsizei, const char* const*, const GLint*))              \
    X(void, CompileShader, (GLuint))                                                        \
    X(void, GetShaderiv, (GLuint, GLenum, GLint*))                                          \
    X(void, DeleteShader, (GLuint))                                                         \
    X(GLuint, CreateProgram, ())                                                            \
    X(void, AttachShader, (GLuint, GLuint))                                                 \
    X(void, LinkProgram, (GLuint))                                                          \
    X(void, GetProgramiv, (GLuint, GLenum, GLint*))                                         \
    X(void, UseProgram, (GLuint))                                                           \
    X(void, DeleteProgram, (GLuint))                                                        \
    X(GLint, GetUniformLocation, (GLuint, const char*))                                     \
    X(void, Uniform4i, (GLint, GLint, GLint, GLint, GLint))                                 \
    X(void, GenBuffers, (GLsizei, GLuint*))                                                 \
    X(void, BindBuffer, (GLenum, GLuint))                                                   \
    X(void, BufferData, (GLenum, std::ptrdiff_t, const void*, GLenum))                      \
    X(void*, MapBufferRange, (GLenum, std::ptrdiff_t, std::ptrdiff_t, GLbitfield))          \
    X(GLboolean, UnmapBuffer, (GLenum))                                                     \
    X(void, DeleteBuffers, (GLsizei, const GLuint*))                                        \
    X(void, GenVertexArrays, (GLsizei, GLuint*))                                            \
    X(void, BindVertexArray, (GLuint))                                                      \
    X(void, DeleteVertexArrays, (GLsizei, const GLuint*))                                   \
    X(void, ActiveTexture, (GLenum))                                                        \
    X(void, GenFramebuffers, (GLsizei, GLuint*))                                            \
    X(void, BindFramebuffer, (GLenum, GLuint))                                              \
    X(void, FramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))                  \
    X(GLenum, CheckFramebufferStatus, (GLenum))                                             \
    X(void, DeleteFramebuffers, (GLsizei, const GLuint*))

struct Planes::Gl {
#define FILM_GL_FIELD(result, name, takes) result(APIENTRY* name) takes = nullptr;
    FILM_GL(FILM_GL_FIELD)
#undef FILM_GL_FIELD

    bool load() {
        bool all = true;
#define FILM_GL_LOAD(result, name, takes) \
    all &= (name = reinterpret_cast<decltype(name)>(reinterpret_cast<void*>(wglGetProcAddress("gl" #name)))) != nullptr;
        FILM_GL(FILM_GL_LOAD)
#undef FILM_GL_LOAD
        return all;
    }
};

Planes::Planes(std::uint32_t width, std::uint32_t height)
    : gl_(std::make_unique<Gl>()), across_(width), down_(height), width_((width + 1) & ~1u), height_((height + 1) & ~1u) {}

std::unique_ptr<Planes> Planes::open(std::uint32_t width, std::uint32_t height, std::string& why) {
    std::unique_ptr<Planes> p(new Planes(width, height));
    if (!p->build(why)) return nullptr;
    return p;
}

bool Planes::build(std::string& why) {
    Gl& gl = *gl_;
    why = "The graphics driver cannot draw this: it lacks what trance needs of OpenGL.";
    if (!gl.load()) return false;
    program_ = gl.CreateProgram();
    for (const auto& [kind, text] : {std::pair{VERTEX_SHADER, VERTEX}, {FRAGMENT_SHADER, FRAGMENT}}) {
        const GLuint shader = gl.CreateShader(kind);
        gl.ShaderSource(shader, 1, &text, nullptr);
        gl.CompileShader(shader);
        gl.AttachShader(program_, shader);
        gl.DeleteShader(shader);
    }
    gl.LinkProgram(program_);
    GLint linked = 0;
    gl.GetProgramiv(program_, LINK_STATUS, &linked);
    if (!linked) return false;
    gl.GenVertexArrays(1, &array_);
    const GLsizei wide = static_cast<GLsizei>((width_ + 3) / 4);
    const GLsizei high = static_cast<GLsizei>(height_ + height_ / 2);
    glGenTextures(1, &target_);
    gl.ActiveTexture(TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, target_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, wide, high, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl.GenFramebuffers(1, &framebuffer_);
    gl.BindFramebuffer(FRAMEBUFFER, framebuffer_);
    gl.FramebufferTexture2D(FRAMEBUFFER, COLOR_ATTACHMENT0, GL_TEXTURE_2D, target_, 0);
    const bool whole = gl.CheckFramebufferStatus(FRAMEBUFFER) == FRAMEBUFFER_COMPLETE;
    gl.BindFramebuffer(FRAMEBUFFER, 0);
    gl.GenBuffers(static_cast<GLsizei>(DEPTH), buffers_);
    for (const GLuint b : buffers_) {
        gl.BindBuffer(PIXEL_PACK_BUFFER, b);
        gl.BufferData(PIXEL_PACK_BUFFER, std::ptrdiff_t{wide} * 4 * high, nullptr, STREAM_READ);
    }
    gl.BindBuffer(PIXEL_PACK_BUFFER, 0);
    if (!whole || glGetError() != GL_NO_ERROR) return false;
    why.clear();
    return true;
}

Planes::~Planes() {
    Gl& gl = *gl_;
    if (gl.DeleteFramebuffers) gl.DeleteFramebuffers(1, &framebuffer_);
    if (gl.DeleteBuffers) gl.DeleteBuffers(static_cast<GLsizei>(DEPTH), buffers_);
    if (gl.DeleteVertexArrays) gl.DeleteVertexArrays(1, &array_);
    if (gl.DeleteProgram) gl.DeleteProgram(program_);
    glDeleteTextures(1, &target_);
}

void Planes::put(unsigned texture) {
    Gl& gl = *gl_;
    const GLsizei wide = static_cast<GLsizei>((width_ + 3) / 4);
    const GLsizei high = static_cast<GLsizei>(height_ + height_ / 2);
    gl.BindFramebuffer(FRAMEBUFFER, framebuffer_);
    glViewport(0, 0, wide, high);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(FRAMEBUFFER_SRGB);
    gl.UseProgram(program_);
    gl.Uniform4i(gl.GetUniformLocation(program_, "size"), static_cast<GLint>(across_), static_cast<GLint>(down_), static_cast<GLint>(width_), static_cast<GLint>(height_));
    gl.BindVertexArray(array_);
    gl.ActiveTexture(TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    gl.BindBuffer(PIXEL_PACK_BUFFER, buffers_[(first_ + count_) % DEPTH]);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, wide, high, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gl.BindBuffer(PIXEL_PACK_BUFFER, 0);
    gl.BindFramebuffer(FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    // So that the card begins while the next picture is being thought of.
    glFlush();
    ++count_;
}

bool Planes::take(const std::function<bool(std::span<const std::uint8_t>, std::size_t)>& got) {
    Gl& gl = *gl_;
    if (count_ == 0) return false;
    const std::size_t stride = std::size_t{(width_ + 3) / 4} * 4;
    const std::size_t bytes = stride * (height_ + height_ / 2);
    gl.BindBuffer(PIXEL_PACK_BUFFER, buffers_[first_]);
    first_ = (first_ + 1) % DEPTH;
    --count_;
    const void* const from = gl.MapBufferRange(PIXEL_PACK_BUFFER, 0, static_cast<std::ptrdiff_t>(bytes), MAP_READ_BIT);
    const bool done = from && got({static_cast<const std::uint8_t*>(from), bytes}, stride);
    if (from) gl.UnmapBuffer(PIXEL_PACK_BUFFER);
    gl.BindBuffer(PIXEL_PACK_BUFFER, 0);
    return done;
}

}  // namespace film
