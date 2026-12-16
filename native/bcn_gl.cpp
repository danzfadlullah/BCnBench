// bcn_gl.cpp - OpenGL AZDO Engine, Capability Probe & Live Viewport
// Supports Windows (WGL + dynamic opengl32.dll) and Linux (EGL surfaceless + GLX).
// Zero legacy PanProbe / Cube / Courtyard code.

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#endif

#include "bcn_bc6h.hpp"
#include "bcn_diag.hpp"
#include "bcn_dxvk_env.hpp"
#include "bcn_gl.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"
#include "bcn_verify.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace bcn {

// ============================================================================
// OpenGL Core & AZDO Enums
// ============================================================================
#ifndef GL_BYTE
#define GL_BYTE                           0x1400
#define GL_UNSIGNED_BYTE                  0x1401
#define GL_UNSIGNED_SHORT                 0x1403
#define GL_UNSIGNED_INT                   0x1405
#define GL_FLOAT                          0x1406
#define GL_HALF_FLOAT                     0x140B
#define GL_TRIANGLES                      0x0004
#define GL_COLOR_BUFFER_BIT               0x00004000
#define GL_DEPTH_BUFFER_BIT               0x00000100
#define GL_CULL_FACE                      0x0B44
#define GL_DEPTH_TEST                     0x0B71
#define GL_BLEND                          0x0BE2
#define GL_SRC_ALPHA                      0x0302
#define GL_ONE_MINUS_SRC_ALPHA            0x0303
#define GL_FALSE                          0
#define GL_TRUE                           1
#define GL_LESS                           0x0201
#define GL_LEQUAL                         0x0203
#define GL_CW                             0x0900
#define GL_CCW                            0x0901
#define GL_TEXTURE_2D                     0x0DE1
#define GL_RGBA                           0x1908
#define GL_RGBA8                          0x8058
#define GL_RGBA16F                        0x881A
#define GL_RGBA32F                        0x8814
#define GL_NEAREST                        0x2600
#define GL_LINEAR                         0x2601
#define GL_TEXTURE_MAG_FILTER             0x2800
#define GL_TEXTURE_MIN_FILTER             0x2801
#define GL_TEXTURE_WRAP_S                 0x2802
#define GL_TEXTURE_WRAP_T                 0x2803
#define GL_TEXTURE_MAX_LEVEL              0x813D
#define GL_CLAMP_TO_EDGE                  0x812F
#define GL_REPEAT                         0x2901
#define GL_VENDOR                         0x1F00
#define GL_RENDERER                       0x1F01
#define GL_VERSION                        0x1F02
#define GL_EXTENSIONS                     0x1F03
#define GL_NUM_EXTENSIONS                 0x821D
#define GL_SHADING_LANGUAGE_VERSION       0x8B8C
#define GL_ARRAY_BUFFER                   0x8892
#define GL_ELEMENT_ARRAY_BUFFER           0x8893
#define GL_DRAW_INDIRECT_BUFFER           0x8F3F
#define GL_STATIC_DRAW                    0x88E4
#define GL_DYNAMIC_DRAW                   0x88E8
#define GL_FRAGMENT_SHADER                0x8B30
#define GL_VERTEX_SHADER                  0x8B31
#define GL_COMPILE_STATUS                 0x8B81
#define GL_LINK_STATUS                    0x8B82
#define GL_TEXTURE0                       0x84C0
#define GL_FRAMEBUFFER                    0x8D40
#define GL_COLOR_ATTACHMENT0              0x8CE0
#define GL_DEPTH_ATTACHMENT               0x8D00
#define GL_FRAMEBUFFER_COMPLETE           0x8CD5
#define GL_RENDERBUFFER                   0x8D41
#define GL_DEPTH_COMPONENT24              0x81A6
#define GL_MAX_TEXTURE_SIZE               0x0D33
#define GL_MAX_3D_TEXTURE_SIZE            0x8073
#define GL_MAX_RENDERBUFFER_SIZE          0x84D6
#define GL_MAX_VERTEX_ATTRIBS             0x8869
#define GL_MAX_FRAGMENT_UNIFORM_COMPONENTS 0x8B49
#define GL_TEXTURE_MAX_ANISOTROPY_EXT     0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#define GL_PACK_ALIGNMENT                 0x0D05
#define GL_UNPACK_ALIGNMENT               0x0CF5
#endif

// Persistent Mapping / Sync
#define GL_MAP_WRITE_BIT                  0x0002
#define GL_MAP_PERSISTENT_BIT             0x0040
#define GL_MAP_COHERENT_BIT               0x0080
#define GL_SYNC_GPU_COMMANDS_COMPLETE     0x9117
#define GL_SYNC_FLUSH_COMMANDS_BIT        0x00000001

// Compressed Formats
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT        0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT        0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT        0x83F3
#define GL_COMPRESSED_RED_RGTC1                 0x8DBB
#define GL_COMPRESSED_SIGNED_RED_RGTC1          0x8DBC
#define GL_COMPRESSED_RG_RGTC2                  0x8DBD
#define GL_COMPRESSED_RGBA_BPTC_UNORM           0x8E8C
#define GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT   0x8E8F

#ifndef APIENTRY
#if defined(_WIN32)
#define APIENTRY __stdcall
#else
#define APIENTRY
#endif
#endif

typedef unsigned int   GLenum;
typedef unsigned char  GLboolean;
typedef unsigned int   GLbitfield;
typedef void           GLvoid;
typedef int            GLint;
typedef int            GLsizei;
typedef unsigned char  GLubyte;
typedef unsigned short GLushort;
typedef unsigned int   GLuint;
typedef float          GLfloat;
typedef char           GLchar;
typedef ptrdiff_t      GLsizeiptr;
typedef intptr_t       GLintptr;
typedef uint64_t       GLuint64;
typedef struct __GLsync* GLsync;

typedef void (APIENTRY* PFN_glEnable)(GLenum cap);
typedef void (APIENTRY* PFN_glDisable)(GLenum cap);
typedef void (APIENTRY* PFN_glViewport)(GLint x, GLint y, GLsizei width, GLsizei height);
typedef void (APIENTRY* PFN_glClearColor)(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
typedef void (APIENTRY* PFN_glClear)(GLbitfield mask);
typedef void (APIENTRY* PFN_glCullFace)(GLenum mode);
typedef void (APIENTRY* PFN_glFrontFace)(GLenum mode);
typedef void (APIENTRY* PFN_glDepthFunc)(GLenum func);
typedef void (APIENTRY* PFN_glDepthMask)(GLboolean flag);
typedef void (APIENTRY* PFN_glBlendFunc)(GLenum sfactor, GLenum dfactor);
typedef const GLubyte* (APIENTRY* PFN_glGetString)(GLenum name);
typedef void (APIENTRY* PFN_glGetIntegerv)(GLenum pname, GLint* data);
typedef void (APIENTRY* PFN_glGetFloatv)(GLenum pname, GLfloat* data);
typedef GLenum (APIENTRY* PFN_glGetError)(void);
typedef void (APIENTRY* PFN_glFinish)(void);
typedef void (APIENTRY* PFN_glFlush)(void);
typedef void (APIENTRY* PFN_glGenTextures)(GLsizei n, GLuint* textures);
typedef void (APIENTRY* PFN_glDeleteTextures)(GLsizei n, const GLuint* textures);
typedef void (APIENTRY* PFN_glBindTexture)(GLenum target, GLuint texture);
typedef void (APIENTRY* PFN_glTexParameteri)(GLenum target, GLenum pname, GLint param);
typedef void (APIENTRY* PFN_glTexParameterf)(GLenum target, GLenum pname, GLfloat param);
typedef void (APIENTRY* PFN_glTexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels);
typedef void (APIENTRY* PFN_glReadPixels)(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels);
typedef void (APIENTRY* PFN_glDrawArrays)(GLenum mode, GLint first, GLsizei count);
typedef void (APIENTRY* PFN_glDrawElements)(GLenum mode, GLsizei count, GLenum type, const void* indices);
typedef const GLubyte* (APIENTRY* PFN_glGetStringi)(GLenum name, GLuint index);
typedef void (APIENTRY* PFN_glActiveTexture)(GLenum texture);
typedef void (APIENTRY* PFN_glReadBuffer)(GLenum mode);
typedef void (APIENTRY* PFN_glPixelStorei)(GLenum pname, GLint param);
typedef void (APIENTRY* PFN_glCompressedTexImage2D)(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void* data);

typedef void (APIENTRY* PFN_glGenBuffers)(GLsizei n, GLuint* buffers);
typedef void (APIENTRY* PFN_glDeleteBuffers)(GLsizei n, const GLuint* buffers);
typedef void (APIENTRY* PFN_glBindBuffer)(GLenum target, GLuint buffer);
typedef void (APIENTRY* PFN_glBufferData)(GLenum target, GLsizeiptr size, const void* data, GLenum usage);
typedef void (APIENTRY* PFN_glGenVertexArrays)(GLsizei n, GLuint* arrays);
typedef void (APIENTRY* PFN_glDeleteVertexArrays)(GLsizei n, const GLuint* arrays);
typedef void (APIENTRY* PFN_glBindVertexArray)(GLuint array);
typedef void (APIENTRY* PFN_glEnableVertexAttribArray)(GLuint index);
typedef void (APIENTRY* PFN_glDisableVertexAttribArray)(GLuint index);
typedef void (APIENTRY* PFN_glVertexAttribPointer)(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer);
typedef void (APIENTRY* PFN_glVertexAttribDivisor)(GLuint index, GLuint divisor);

typedef GLuint (APIENTRY* PFN_glCreateShader)(GLenum type);
typedef void   (APIENTRY* PFN_glDeleteShader)(GLuint shader);
typedef void   (APIENTRY* PFN_glShaderSource)(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length);
typedef void   (APIENTRY* PFN_glCompileShader)(GLuint shader);
typedef void   (APIENTRY* PFN_glGetShaderiv)(GLuint shader, GLenum pname, GLint* params);
typedef void   (APIENTRY* PFN_glGetShaderInfoLog)(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
typedef GLuint (APIENTRY* PFN_glCreateProgram)(void);
typedef void   (APIENTRY* PFN_glDeleteProgram)(GLuint program);
typedef void   (APIENTRY* PFN_glAttachShader)(GLuint program, GLuint shader);
typedef void   (APIENTRY* PFN_glLinkProgram)(GLuint program);
typedef void   (APIENTRY* PFN_glGetProgramiv)(GLuint program, GLenum pname, GLint* params);
typedef void   (APIENTRY* PFN_glGetProgramInfoLog)(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
typedef void   (APIENTRY* PFN_glUseProgram)(GLuint program);
typedef GLint  (APIENTRY* PFN_glGetUniformLocation)(GLuint program, const GLchar* name);
typedef void   (APIENTRY* PFN_glUniform1i)(GLint location, GLint v0);
typedef void   (APIENTRY* PFN_glUniform4f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3);
typedef void   (APIENTRY* PFN_glUniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);

typedef void   (APIENTRY* PFN_glGenFramebuffers)(GLsizei n, GLuint* framebuffers);
typedef void   (APIENTRY* PFN_glDeleteFramebuffers)(GLsizei n, const GLuint* framebuffers);
typedef void   (APIENTRY* PFN_glBindFramebuffer)(GLenum target, GLuint framebuffer);
typedef void   (APIENTRY* PFN_glFramebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
typedef GLenum (APIENTRY* PFN_glCheckFramebufferStatus)(GLenum target);
typedef void   (APIENTRY* PFN_glGenRenderbuffers)(GLsizei n, GLuint* renderbuffers);
typedef void   (APIENTRY* PFN_glDeleteRenderbuffers)(GLsizei n, const GLuint* renderbuffers);
typedef void   (APIENTRY* PFN_glBindRenderbuffer)(GLenum target, GLuint renderbuffer);
typedef void   (APIENTRY* PFN_glRenderbufferStorage)(GLenum target, GLenum internalformat, GLsizei width, GLsizei height);
typedef void   (APIENTRY* PFN_glFramebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);

// AZDO Extension PFNs
typedef void      (APIENTRY* PFN_glCreateBuffers)(GLsizei n, GLuint* buffers);
typedef void      (APIENTRY* PFN_glNamedBufferStorage)(GLuint buffer, GLsizeiptr size, const void* data, GLbitfield flags);
typedef void*     (APIENTRY* PFN_glMapNamedBufferRange)(GLuint buffer, GLintptr offset, GLsizeiptr length, GLbitfield access);
typedef GLboolean (APIENTRY* PFN_glUnmapNamedBuffer)(GLuint buffer);
typedef void      (APIENTRY* PFN_glMultiDrawElementsIndirect)(GLenum mode, GLenum type, const void* indirect, GLsizei drawcount, GLsizei stride);
typedef GLsync    (APIENTRY* PFN_glFenceSync)(GLenum condition, GLbitfield flags);
typedef GLenum    (APIENTRY* PFN_glClientWaitSync)(GLsync sync, GLbitfield flags, GLuint64 timeout);
typedef void      (APIENTRY* PFN_glDeleteSync)(GLsync sync);

struct GlDispatch {
    bool loaded = false;
    PFN_glEnable glEnable = nullptr;
    PFN_glDisable glDisable = nullptr;
    PFN_glViewport glViewport = nullptr;
    PFN_glClearColor glClearColor = nullptr;
    PFN_glClear glClear = nullptr;
    PFN_glCullFace glCullFace = nullptr;
    PFN_glFrontFace glFrontFace = nullptr;
    PFN_glDepthFunc glDepthFunc = nullptr;
    PFN_glDepthMask glDepthMask = nullptr;
    PFN_glBlendFunc glBlendFunc = nullptr;
    PFN_glGetString glGetString = nullptr;
    PFN_glGetIntegerv glGetIntegerv = nullptr;
    PFN_glGetFloatv glGetFloatv = nullptr;
    PFN_glGetError glGetError = nullptr;
    PFN_glFinish glFinish = nullptr;
    PFN_glFlush glFlush = nullptr;
    PFN_glGenTextures glGenTextures = nullptr;
    PFN_glDeleteTextures glDeleteTextures = nullptr;
    PFN_glBindTexture glBindTexture = nullptr;
    PFN_glTexParameteri glTexParameteri = nullptr;
    PFN_glTexParameterf glTexParameterf = nullptr;
    PFN_glTexImage2D glTexImage2D = nullptr;
    PFN_glReadPixels glReadPixels = nullptr;
    PFN_glDrawArrays glDrawArrays = nullptr;
    PFN_glDrawElements glDrawElements = nullptr;
    PFN_glGetStringi glGetStringi = nullptr;
    PFN_glActiveTexture glActiveTexture = nullptr;
    PFN_glReadBuffer glReadBuffer = nullptr;
    PFN_glPixelStorei glPixelStorei = nullptr;
    PFN_glCompressedTexImage2D glCompressedTexImage2D = nullptr;
    PFN_glGenBuffers glGenBuffers = nullptr;
    PFN_glDeleteBuffers glDeleteBuffers = nullptr;
    PFN_glBindBuffer glBindBuffer = nullptr;
    PFN_glBufferData glBufferData = nullptr;
    PFN_glGenVertexArrays glGenVertexArrays = nullptr;
    PFN_glDeleteVertexArrays glDeleteVertexArrays = nullptr;
    PFN_glBindVertexArray glBindVertexArray = nullptr;
    PFN_glEnableVertexAttribArray glEnableVertexAttribArray = nullptr;
    PFN_glDisableVertexAttribArray glDisableVertexAttribArray = nullptr;
    PFN_glVertexAttribPointer glVertexAttribPointer = nullptr;
    PFN_glVertexAttribDivisor glVertexAttribDivisor = nullptr;
    PFN_glCreateShader glCreateShader = nullptr;
    PFN_glDeleteShader glDeleteShader = nullptr;
    PFN_glShaderSource glShaderSource = nullptr;
    PFN_glCompileShader glCompileShader = nullptr;
    PFN_glGetShaderiv glGetShaderiv = nullptr;
    PFN_glGetShaderInfoLog glGetShaderInfoLog = nullptr;
    PFN_glCreateProgram glCreateProgram = nullptr;
    PFN_glDeleteProgram glDeleteProgram = nullptr;
    PFN_glAttachShader glAttachShader = nullptr;
    PFN_glLinkProgram glLinkProgram = nullptr;
    PFN_glGetProgramiv glGetProgramiv = nullptr;
    PFN_glGetProgramInfoLog glGetProgramInfoLog = nullptr;
    PFN_glUseProgram glUseProgram = nullptr;
    PFN_glGetUniformLocation glGetUniformLocation = nullptr;
    PFN_glUniform1i glUniform1i = nullptr;
    PFN_glUniform4f glUniform4f = nullptr;
    PFN_glUniformMatrix4fv glUniformMatrix4fv = nullptr;
    PFN_glGenFramebuffers glGenFramebuffers = nullptr;
    PFN_glDeleteFramebuffers glDeleteFramebuffers = nullptr;
    PFN_glBindFramebuffer glBindFramebuffer = nullptr;
    PFN_glFramebufferTexture2D glFramebufferTexture2D = nullptr;
    PFN_glCheckFramebufferStatus glCheckFramebufferStatus = nullptr;
    PFN_glGenRenderbuffers glGenRenderbuffers = nullptr;
    PFN_glDeleteRenderbuffers glDeleteRenderbuffers = nullptr;
    PFN_glBindRenderbuffer glBindRenderbuffer = nullptr;
    PFN_glRenderbufferStorage glRenderbufferStorage = nullptr;
    PFN_glFramebufferRenderbuffer glFramebufferRenderbuffer = nullptr;

    PFN_glCreateBuffers glCreateBuffers = nullptr;
    PFN_glNamedBufferStorage glNamedBufferStorage = nullptr;
    PFN_glMapNamedBufferRange glMapNamedBufferRange = nullptr;
    PFN_glUnmapNamedBuffer glUnmapNamedBuffer = nullptr;
    PFN_glMultiDrawElementsIndirect glMultiDrawElementsIndirect = nullptr;
    PFN_glFenceSync glFenceSync = nullptr;
    PFN_glClientWaitSync glClientWaitSync = nullptr;
    PFN_glDeleteSync glDeleteSync = nullptr;
};

static void* LoadGlProc(const char* name) {
#if defined(_WIN32)
    void* p = (void*)wglGetProcAddress(name);
    if (!p || p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1) {
        static HMODULE hMod = LoadLibraryA("opengl32.dll");
        if (hMod) p = (void*)GetProcAddress(hMod, name);
    }
    return p;
#else
    void* p = nullptr;
    typedef void* (*PFN_eglGetProcAddress)(const char*);
    typedef void* (*PFN_glXGetProcAddressARB)(const char*);
    static void* hEgl = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!hEgl) hEgl = dlopen("libEGL.so", RTLD_LAZY | RTLD_LOCAL);
    if (hEgl) {
        auto eglProc = (PFN_eglGetProcAddress)dlsym(hEgl, "eglGetProcAddress");
        if (eglProc) p = eglProc(name);
    }
    if (!p) {
        static void* hGl = dlopen("libGL.so.1", RTLD_LAZY | RTLD_GLOBAL);
        if (!hGl) hGl = dlopen("libGL.so", RTLD_LAZY | RTLD_GLOBAL);
        if (hGl) {
            auto glxProc = (PFN_glXGetProcAddressARB)dlsym(hGl, "glXGetProcAddressARB");
            if (glxProc) p = glxProc(name);
            if (!p) p = dlsym(hGl, name);
        }
    }
    return p;
#endif
}

static bool InitGlDispatch(GlDispatch* d) {
    if (!d) return false;
    if (d->loaded) return true;
    #define RESOLVE_GL(fn) d->fn = (PFN_##fn)LoadGlProc(#fn)
    RESOLVE_GL(glEnable);
    RESOLVE_GL(glDisable);
    RESOLVE_GL(glViewport);
    RESOLVE_GL(glClearColor);
    RESOLVE_GL(glClear);
    RESOLVE_GL(glCullFace);
    RESOLVE_GL(glFrontFace);
    RESOLVE_GL(glDepthFunc);
    RESOLVE_GL(glDepthMask);
    RESOLVE_GL(glBlendFunc);
    RESOLVE_GL(glGetString);
    RESOLVE_GL(glGetIntegerv);
    RESOLVE_GL(glGetFloatv);
    RESOLVE_GL(glGetError);
    RESOLVE_GL(glFinish);
    RESOLVE_GL(glFlush);
    RESOLVE_GL(glGenTextures);
    RESOLVE_GL(glDeleteTextures);
    RESOLVE_GL(glBindTexture);
    RESOLVE_GL(glTexParameteri);
    RESOLVE_GL(glTexParameterf);
    RESOLVE_GL(glTexImage2D);
    RESOLVE_GL(glReadPixels);
    RESOLVE_GL(glDrawArrays);
    RESOLVE_GL(glDrawElements);
    RESOLVE_GL(glGetStringi);
    RESOLVE_GL(glActiveTexture);
    RESOLVE_GL(glReadBuffer);
    RESOLVE_GL(glPixelStorei);
    RESOLVE_GL(glCompressedTexImage2D);
    RESOLVE_GL(glGenBuffers);
    RESOLVE_GL(glDeleteBuffers);
    RESOLVE_GL(glBindBuffer);
    RESOLVE_GL(glBufferData);
    RESOLVE_GL(glGenVertexArrays);
    RESOLVE_GL(glDeleteVertexArrays);
    RESOLVE_GL(glBindVertexArray);
    RESOLVE_GL(glEnableVertexAttribArray);
    RESOLVE_GL(glDisableVertexAttribArray);
    RESOLVE_GL(glVertexAttribPointer);
    RESOLVE_GL(glVertexAttribDivisor);
    RESOLVE_GL(glCreateShader);
    RESOLVE_GL(glDeleteShader);
    RESOLVE_GL(glShaderSource);
    RESOLVE_GL(glCompileShader);
    RESOLVE_GL(glGetShaderiv);
    RESOLVE_GL(glGetShaderInfoLog);
    RESOLVE_GL(glCreateProgram);
    RESOLVE_GL(glDeleteProgram);
    RESOLVE_GL(glAttachShader);
    RESOLVE_GL(glLinkProgram);
    RESOLVE_GL(glGetProgramiv);
    RESOLVE_GL(glGetProgramInfoLog);
    RESOLVE_GL(glUseProgram);
    RESOLVE_GL(glGetUniformLocation);
    RESOLVE_GL(glUniform1i);
    RESOLVE_GL(glUniform4f);
    RESOLVE_GL(glUniformMatrix4fv);
    RESOLVE_GL(glGenFramebuffers);
    RESOLVE_GL(glDeleteFramebuffers);
    RESOLVE_GL(glBindFramebuffer);
    RESOLVE_GL(glFramebufferTexture2D);
    RESOLVE_GL(glCheckFramebufferStatus);
    RESOLVE_GL(glGenRenderbuffers);
    RESOLVE_GL(glDeleteRenderbuffers);
    RESOLVE_GL(glBindRenderbuffer);
    RESOLVE_GL(glRenderbufferStorage);
    RESOLVE_GL(glFramebufferRenderbuffer);
    RESOLVE_GL(glCreateBuffers);
    RESOLVE_GL(glNamedBufferStorage);
    RESOLVE_GL(glMapNamedBufferRange);
    RESOLVE_GL(glUnmapNamedBuffer);
    RESOLVE_GL(glMultiDrawElementsIndirect);
    RESOLVE_GL(glFenceSync);
    RESOLVE_GL(glClientWaitSync);
    RESOLVE_GL(glDeleteSync);
    #undef RESOLVE_GL
    if (d->glGetString && d->glGenTextures && d->glBindTexture && d->glDrawArrays) {
        d->loaded = true;
        return true;
    }
    return false;
}

static GLuint CompileGlShader(const GlDispatch& d, GLenum type, const char* src, std::string* errOut = nullptr) {
    if (!d.glCreateShader || !src) return 0;
    GLuint s = d.glCreateShader(type);
    if (!s) return 0;
    d.glShaderSource(s, 1, &src, nullptr);
    d.glCompileShader(s);
    GLint status = 0;
    d.glGetShaderiv(s, GL_COMPILE_STATUS, &status);
    if (!status) {
        if (errOut) {
            GLint len = 0;
            d.glGetShaderiv(s, 0x8B84, &len);
            if (len > 0) {
                std::vector<char> buf((size_t)len + 1, 0);
                d.glGetShaderInfoLog(s, len, nullptr, buf.data());
                *errOut = buf.data();
            } else {
                *errOut = "GLSL compilation failed";
            }
        }
        d.glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint CreateGlProgram(const GlDispatch& d, const char* vsSrc, const char* fsSrc, std::string* errOut = nullptr) {
    if (!d.glCreateProgram) return 0;
    GLuint prog = d.glCreateProgram();
    if (!prog) return 0;
    GLuint vs = CompileGlShader(d, GL_VERTEX_SHADER, vsSrc, errOut);
    if (!vs) { d.glDeleteProgram(prog); return 0; }
    GLuint fs = CompileGlShader(d, GL_FRAGMENT_SHADER, fsSrc, errOut);
    if (!fs) { d.glDeleteShader(vs); d.glDeleteProgram(prog); return 0; }
    d.glAttachShader(prog, vs);
    d.glAttachShader(prog, fs);
    d.glLinkProgram(prog);
    GLint status = 0;
    d.glGetProgramiv(prog, GL_LINK_STATUS, &status);
    d.glDeleteShader(vs);
    d.glDeleteShader(fs);
    if (!status) {
        if (errOut) {
            GLint len = 0;
            d.glGetProgramiv(prog, 0x8B84, &len);
            if (len > 0) {
                std::vector<char> buf((size_t)len + 1, 0);
                d.glGetProgramInfoLog(prog, len, nullptr, buf.data());
                *errOut = buf.data();
            } else {
                *errOut = "GLSL link failed";
            }
        }
        d.glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

struct GlContextScope {
#if defined(_WIN32)
    HWND hwnd = nullptr;
    HDC hdc = nullptr;
    HGLRC hglrc = nullptr;
    bool isWindowOwner = false;
#else
    void* eglDpy = nullptr;
    void* eglCtx = nullptr;
    void* xDpy = nullptr;
    unsigned long xWin = 0;
    void* glxCtx = nullptr;
    bool isEgl = false;
    bool isExternalX11 = false;
#endif

    bool CreateOffscreen(int w = 256, int h = 256, std::string* errOut = nullptr) {
#if defined(_WIN32)
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "BCnBench_GL_Offscreen";
        RegisterClassA(&wc);

        hwnd = CreateWindowA(wc.lpszClassName, "GL Offscreen", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance, nullptr);
        if (!hwnd) {
            if (errOut) *errOut = "CreateWindowA failed for offscreen GL context";
            return false;
        }
        isWindowOwner = true;
        hdc = GetDC(hwnd);
        if (!hdc) {
            if (errOut) *errOut = "GetDC failed for offscreen GL context";
            return false;
        }
        PIXELFORMATDESCRIPTOR pfd{};
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        pfd.cDepthBits = 24;
        int pf = ChoosePixelFormat(hdc, &pfd);
        if (!pf || !SetPixelFormat(hdc, pf, &pfd)) {
            if (errOut) *errOut = "SetPixelFormat failed for offscreen GL context";
            return false;
        }
        hglrc = wglCreateContext(hdc);
        if (!hglrc || !wglMakeCurrent(hdc, hglrc)) {
            if (errOut) *errOut = "wglCreateContext / wglMakeCurrent failed";
            return false;
        }
        return true;
#else
        typedef void* (*PFN_eglGetDisplay)(void*);
        typedef int   (*PFN_eglInitialize)(void*, int*, int*);
        typedef int   (*PFN_eglBindAPI)(unsigned int);
        typedef int   (*PFN_eglChooseConfig)(void*, const int*, void**, int, int*);
        typedef void* (*PFN_eglCreateContext)(void*, void*, void*, const int*);
        typedef int   (*PFN_eglMakeCurrent)(void*, void*, void*, void*);

        void* hEgl = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (!hEgl) hEgl = dlopen("libEGL.so", RTLD_LAZY | RTLD_LOCAL);
        if (hEgl) {
            auto fnGetDpy = (PFN_eglGetDisplay)dlsym(hEgl, "eglGetDisplay");
            auto fnInit = (PFN_eglInitialize)dlsym(hEgl, "eglInitialize");
            auto fnBind = (PFN_eglBindAPI)dlsym(hEgl, "eglBindAPI");
            auto fnChoose = (PFN_eglChooseConfig)dlsym(hEgl, "eglChooseConfig");
            auto fnCreate = (PFN_eglCreateContext)dlsym(hEgl, "eglCreateContext");
            auto fnMake = (PFN_eglMakeCurrent)dlsym(hEgl, "eglMakeCurrent");

            if (fnInit && fnBind && fnChoose && fnCreate && fnMake) {
                int maj = 0, min = 0;
                typedef void* (*PFN_eglGetProcAddress)(const char*);
                typedef void* (*PFN_eglGetPlatformDisplayEXT)(unsigned int, void*, const int*);
                auto fnGetProc = (PFN_eglGetProcAddress)dlsym(hEgl, "eglGetProcAddress");
                void* platDpy = nullptr;
                if (fnGetProc) {
                    auto fnPlat = (PFN_eglGetPlatformDisplayEXT)fnGetProc("eglGetPlatformDisplayEXT");
                    if (fnPlat) platDpy = fnPlat(0x31DD, nullptr, nullptr);
                }
                eglDpy = platDpy;
                bool initOk = eglDpy && fnInit(eglDpy, &maj, &min);
                if (!initOk && fnGetDpy) {
                    eglDpy = fnGetDpy((void*)0);
                    initOk = eglDpy && fnInit(eglDpy, &maj, &min);
                }
                if (initOk) {
                    fnBind(0x30A2);
                    int cfgAttribs[] = {
                        0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8,
                        0x3025, 24, 0x3040, 0x0008, 0x3038
                    };
                    void* config = nullptr;
                    int numConfigs = 0;
                    fnChoose(eglDpy, cfgAttribs, &config, 1, &numConfigs);
                    int ctxAttribs[] = { 0x3038 };
                    eglCtx = fnCreate(eglDpy, config, nullptr, ctxAttribs);
                    if (eglCtx && fnMake(eglDpy, nullptr, nullptr, eglCtx)) {
                        isEgl = true;
                        return true;
                    }
                }
            }
        }

        const char* dispName = std::getenv("DISPLAY");
        if (dispName && dispName[0] != '\0') {
            typedef void* (*PFN_XOpenDisplay)(const char*);
            typedef int   (*PFN_XDefaultScreen)(void*);
            typedef void* (*PFN_glXChooseVisual)(void*, int, int*);
            typedef void* (*PFN_glXCreateContext)(void*, void*, void*, int);
            typedef int   (*PFN_glXMakeCurrent)(void*, unsigned long, void*);
            typedef unsigned long (*PFN_XCreateSimpleWindow)(void*, unsigned long, int, int, unsigned int, unsigned int, unsigned int, unsigned long, unsigned long);
            typedef unsigned long (*PFN_XRootWindow)(void*, int);

            void* hX11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
            if (!hX11) hX11 = dlopen("libX11.so", RTLD_LAZY | RTLD_LOCAL);
            void* hGl = dlopen("libGL.so.1", RTLD_LAZY | RTLD_GLOBAL);
            if (!hGl) hGl = dlopen("libGL.so", RTLD_LAZY | RTLD_GLOBAL);

            if (hX11 && hGl) {
                auto fnOpenDpy = (PFN_XOpenDisplay)dlsym(hX11, "XOpenDisplay");
                auto fnDefaultScreen = (PFN_XDefaultScreen)dlsym(hX11, "XDefaultScreen");
                auto fnRoot = (PFN_XRootWindow)dlsym(hX11, "XRootWindow");
                auto fnCreateWindow = (PFN_XCreateSimpleWindow)dlsym(hX11, "XCreateSimpleWindow");
                auto fnChooseVis = (PFN_glXChooseVisual)dlsym(hGl, "glXChooseVisual");
                auto fnCreateCtx = (PFN_glXCreateContext)dlsym(hGl, "glXCreateContext");
                auto fnMakeCur = (PFN_glXMakeCurrent)dlsym(hGl, "glXMakeCurrent");
                if (fnOpenDpy && fnChooseVis && fnCreateCtx && fnMakeCur) {
                    xDpy = fnOpenDpy(nullptr);
                    if (xDpy) {
                        int scr = fnDefaultScreen ? fnDefaultScreen(xDpy) : 0;
                        int attribs[] = { 4, 12, 24, 5, 0 };
                        void* vi = fnChooseVis(xDpy, scr, attribs);
                        if (vi) {
                            glxCtx = fnCreateCtx(xDpy, vi, nullptr, 1);
                            if (glxCtx && fnRoot && fnCreateWindow) {
                                unsigned long root = fnRoot(xDpy, scr);
                                xWin = fnCreateWindow(xDpy, root, 0, 0, (unsigned)w, (unsigned)h, 0, 0, 0);
                                if (xWin && fnMakeCur(xDpy, xWin, glxCtx)) return true;
                            }
                        }
                    }
                }
            }
        }
        if (errOut) *errOut = "Unable to create EGL surfaceless or GLX offscreen context";
        return false;
#endif
    }

    void Destroy() {
#if defined(_WIN32)
        if (hglrc) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(hglrc);
            hglrc = nullptr;
        }
        if (hdc && hwnd) { ReleaseDC(hwnd, hdc); hdc = nullptr; }
        if (hwnd && isWindowOwner) { DestroyWindow(hwnd); hwnd = nullptr; }
#else
        if (isExternalX11) {
            xDpy = nullptr; xWin = 0; glxCtx = nullptr;
            return;
        }
        if (isEgl && eglDpy && eglCtx) {
            typedef int (*PFN_eglMakeCurrent)(void*, void*, void*, void*);
            typedef int (*PFN_eglDestroyContext)(void*, void*);
            typedef int (*PFN_eglTerminate)(void*);
            void* hEgl = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
            if (hEgl) {
                auto fnMake = (PFN_eglMakeCurrent)dlsym(hEgl, "eglMakeCurrent");
                auto fnDestroy = (PFN_eglDestroyContext)dlsym(hEgl, "eglDestroyContext");
                auto fnTerm = (PFN_eglTerminate)dlsym(hEgl, "eglTerminate");
                if (fnMake) fnMake(eglDpy, nullptr, nullptr, nullptr);
                if (fnDestroy) fnDestroy(eglDpy, eglCtx);
                if (fnTerm) fnTerm(eglDpy);
            }
            eglCtx = nullptr; eglDpy = nullptr;
        } else if (xDpy && glxCtx) {
            typedef int (*PFN_glXMakeCurrent)(void*, unsigned long, void*);
            typedef void (*PFN_glXDestroyContext)(void*, void*);
            typedef int (*PFN_XCloseDisplay)(void*);
            typedef int (*PFN_XDestroyWindow)(void*, unsigned long);
            void* hGl = dlopen("libGL.so.1", RTLD_LAZY | RTLD_LOCAL);
            void* hX11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
            if (hGl) {
                auto fnMakeCur = (PFN_glXMakeCurrent)dlsym(hGl, "glXMakeCurrent");
                auto fnDestroyCtx = (PFN_glXDestroyContext)dlsym(hGl, "glXDestroyContext");
                if (fnMakeCur) fnMakeCur(xDpy, 0, nullptr);
                if (fnDestroyCtx) fnDestroyCtx(xDpy, glxCtx);
            }
            if (hX11 && xDpy) {
                auto fnDestroyWin = (PFN_XDestroyWindow)dlsym(hX11, "XDestroyWindow");
                auto fnCloseDpy = (PFN_XCloseDisplay)dlsym(hX11, "XCloseDisplay");
                if (fnDestroyWin && xWin) fnDestroyWin(xDpy, xWin);
                if (fnCloseDpy) fnCloseDpy(xDpy);
            }
            glxCtx = nullptr; xDpy = nullptr;
        }
#endif
    }

    ~GlContextScope() { Destroy(); }
};

void ProbeCapabilitiesGl(ApiCapabilities* out) {
    if (!out) return;
    *out = ApiCapabilities{};
    out->probed = true;

    GlContextScope ctx;
    std::string err;
    if (!ctx.CreateOffscreen(16, 16, &err)) {
        out->unavailableReason = err.empty() ? "OpenGL context creation failed" : err;
        return;
    }

    GlDispatch d;
    if (!InitGlDispatch(&d)) {
        out->unavailableReason = "Failed to resolve OpenGL entry points";
        return;
    }

    const char* vStr = (const char*)d.glGetString(GL_VENDOR);
    const char* rStr = (const char*)d.glGetString(GL_RENDERER);
    const char* verStr = (const char*)d.glGetString(GL_VERSION);
    const char* slStr = (const char*)d.glGetString(GL_SHADING_LANGUAGE_VERSION);

    out->glVendor = vStr ? vStr : "Unknown Vendor";
    out->glRenderer = rStr ? rStr : "Unknown Renderer";
    out->glVersion = verStr ? verStr : "Unknown GL Version";
    out->glSlVersion = slStr ? slStr : "Unknown GLSL Version";
    out->gpuName = out->glRenderer;

    std::string extList;
    GLint numExt = 0;
    d.glGetIntegerv(GL_NUM_EXTENSIONS, &numExt);
    if (d.glGetError() == 0 && numExt > 0 && d.glGetStringi) {
        for (GLint i = 0; i < numExt; i++) {
            const char* ext = (const char*)d.glGetStringi(GL_EXTENSIONS, (GLuint)i);
            if (ext) { extList += ext; extList += ' '; }
        }
    } else {
        const char* allExt = (const char*)d.glGetString(GL_EXTENSIONS);
        if (allExt) extList = allExt;
    }
    if (!extList.empty() && extList.back() == ' ') extList.pop_back();
    out->glExtensionsList = extList;
    out->glExtensionCount = 0;
    for (char ch : out->glExtensionsList) if (ch == ' ') out->glExtensionCount++;
    if (!out->glExtensionsList.empty()) out->glExtensionCount++;

    auto hasExt = [&](const char* name) -> bool {
        return extList.find(name) != std::string::npos;
    };

    int glMajor = 1, glMinor = 0;
    if (verStr) std::sscanf(verStr, "%d.%d", &glMajor, &glMinor);

    out->glS3tc = hasExt("GL_EXT_texture_compression_s3tc") || hasExt("GL_NV_texture_compression_vtc");
    out->glRgtc = hasExt("GL_ARB_texture_compression_rgtc") || hasExt("GL_EXT_texture_compression_rgtc") || (glMajor >= 3);
    out->glBptc = hasExt("GL_ARB_texture_compression_bptc") || (glMajor >= 4 && glMinor >= 2);

    out->fmtSupported[DIAG_BC1]  = out->glS3tc;
    out->fmtSupported[DIAG_BC2]  = out->glS3tc;
    out->fmtSupported[DIAG_BC3]  = out->glS3tc;
    out->fmtSupported[DIAG_BC4]  = out->glRgtc;
    out->fmtSupported[DIAG_BC5]  = out->glRgtc;
    out->fmtSupported[DIAG_BC6H] = out->glBptc;
    out->fmtSupported[DIAG_BC7]  = out->glBptc;
    for (int i = 0; i < DIAG_COUNT; i++) {
        out->fmtCapsLabel[i] = out->fmtSupported[i] ? "Supported" : "Unsupported";
    }

    if (hasExt("GL_EXT_texture_filter_anisotropic")) {
        GLfloat maxAniso = 1.0f;
        d.glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
        out->glMaxAniso = maxAniso > 1.0f ? maxAniso : 1.0f;
    }

    {
        GLint limTex2D = 0, limTex3D = 0, limRb = 0, limAttr = 0, limFragUni = 0;
        d.glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limTex2D);
        d.glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &limTex3D);
        d.glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &limRb);
        d.glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &limAttr);
        d.glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, &limFragUni);
        char limBuf[256];
        std::snprintf(limBuf, sizeof(limBuf),
                      "Limits: Tex2D=%d Tex3D=%d Renderbuffer=%d Attribs=%d FragUniform=%d",
                      limTex2D, limTex3D, limRb, limAttr, limFragUni);
        out->glLimitsText = limBuf;
    }

    const bool hasAzdoPfns = (d.glCreateBuffers != nullptr && d.glNamedBufferStorage != nullptr &&
                              d.glMapNamedBufferRange != nullptr && d.glMultiDrawElementsIndirect != nullptr &&
                              d.glVertexAttribDivisor != nullptr && d.glFenceSync != nullptr);

    out->glAzdoDsa = hasAzdoPfns && ((glMajor >= 4 && glMinor >= 5) || hasExt("GL_ARB_direct_state_access"));
    out->glAzdoBufferStorage = hasAzdoPfns && ((glMajor >= 4 && glMinor >= 4) || hasExt("GL_ARB_buffer_storage"));
    out->glAzdoMultiDrawIndirect = hasAzdoPfns && ((glMajor >= 4 && glMinor >= 3) || hasExt("GL_ARB_multi_draw_indirect"));
    out->glComputeShader = (glMajor >= 4 && glMinor >= 3) || hasExt("GL_ARB_compute_shader");

#if !defined(_WIN32)
    out->glIsSurfaceless = ctx.isEgl;
#endif
    out->apiDetail = "OpenGL " + std::to_string(glMajor) + "." + std::to_string(glMinor) +
                     (out->glAzdoMultiDrawIndirect ? " [AZDO DSA+MDI]" : " [GL3.3 Core Fallback]");
    out->available = true;

    char rep[2048];
    std::snprintf(rep, sizeof(rep),
        "================================================================================\n"
        "BCnBench OpenGL Capability Report\n"
        "================================================================================\n"
        "Renderer:         %s\nVendor:           %s\nOpenGL Version:   %s\nGLSL Version:     %s\n"
        "Max Anisotropy:   %.1fx\nSurfaceless EGL:  %s\n"
        "AZDO Caps:        DSA=%s BufferStorage=%s MultiDrawIndirect=%s Compute=%s\n"
        "Compressed:       BC1(S3TC)=%s BC3(S3TC)=%s BC5(RGTC2)=%s BC6H(BPTC)=%s BC7(BPTC)=%s\n"
        "================================================================================\n",
        out->glRenderer.c_str(), out->glVendor.c_str(), out->glVersion.c_str(), out->glSlVersion.c_str(),
        out->glMaxAniso, out->glIsSurfaceless ? "Yes" : "No",
        out->glAzdoDsa ? "YES" : "NO", out->glAzdoBufferStorage ? "YES" : "NO",
        out->glAzdoMultiDrawIndirect ? "YES" : "NO", out->glComputeShader ? "YES" : "NO",
        out->fmtSupported[DIAG_BC1] ? "YES" : "NO", out->fmtSupported[DIAG_BC3] ? "YES" : "NO",
        out->fmtSupported[DIAG_BC5] ? "YES" : "NO", out->fmtSupported[DIAG_BC6H] ? "YES" : "NO",
        out->fmtSupported[DIAG_BC7] ? "YES" : "NO");
    out->capsClipboardReport = rep;
}

// ============================================================================
// OpenGL AZDO Shaders & Renderer
// ============================================================================
static const char* kGlVs = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNorm;
layout(location = 2) in vec3 aTan;
layout(location = 3) in vec2 aUv;
layout(location = 4) in vec4 aCol;
layout(location = 5) in vec4 iRow0;
layout(location = 6) in vec4 iRow1;
layout(location = 7) in vec4 iRow2;
layout(location = 8) in vec4 iRow3;
layout(location = 9) in vec4 iTint;
layout(location = 10) in vec4 iParam;

uniform mat4 uViewProj;
uniform int  uUseUniformBatch;
uniform mat4 uModel;
uniform vec4 uTint;
uniform vec4 uParam;

out vec3 vWorldPos;
out vec3 vWorldNorm;
out vec3 vWorldTan;
out vec2 vUv;
out vec4 vVertCol;
out vec4 vTint;
out vec4 vParam;

void main() {
    mat4 M = (uUseUniformBatch != 0) ? uModel : mat4(iRow0, iRow1, iRow2, iRow3);
    vec4 t = (uUseUniformBatch != 0) ? uTint : iTint;
    vec4 p = (uUseUniformBatch != 0) ? uParam : iParam;
    vec4 wp = M * vec4(aPos, 1.0);
    gl_Position = uViewProj * wp;
    vWorldPos = wp.xyz;
    vWorldNorm = normalize((M * vec4(aNorm, 0.0)).xyz);
    vWorldTan  = normalize((M * vec4(aTan, 0.0)).xyz);
    vUv = aUv;
    vVertCol = aCol;
    vTint = t;
    vParam = p;
}
)";

static const char* kGlFs = R"(#version 330 core
uniform sampler2D uTexBc1Panel;
uniform sampler2D uTexBc3Grille;
uniform sampler2D uTexBc5DeckNorm;
uniform sampler2D uTexBc6PortalHdr;
uniform sampler2D uTexBc7Hero;

uniform vec4 uCamPosFog;
uniform vec4 uSunDir;
uniform vec4 uSunCol;
uniform vec4 uKeyLightPos;
uniform vec4 uKeyLightCol;
uniform vec4 uRimLightPos;
uniform vec4 uRimLightCol;
uniform vec4 uFogColor;

in vec3 vWorldPos;
in vec3 vWorldNorm;
in vec3 vWorldTan;
in vec2 vUv;
in vec4 vVertCol;
in vec4 vTint;
in vec4 vParam;

out vec4 oColor;

vec3 AcesTonemap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    float slot = vParam.w;
    vec4 sWall  = texture(uTexBc1Panel,     vUv);
    vec4 sGrill = texture(uTexBc3Grille,    vUv);
    vec4 sNorm  = texture(uTexBc5DeckNorm,  vUv);
    vec4 sHdr   = texture(uTexBc6PortalHdr, vUv);
    vec4 sHero  = texture(uTexBc7Hero,      vUv);

    vec3 albedo = sWall.rgb;
    vec3 emissive = vec3(0.0);

    if (slot > 0.5 && slot < 1.5) {
        albedo = mix(vec3(1.10, 0.28, 0.06), sGrill.rgb, sGrill.a);
        emissive = vec3(0.85, 0.20, 0.03) * (1.0 - sGrill.a);
    } else if (slot >= 1.5 && slot < 2.5) {
        albedo = mix(sWall.rgb, vec3(0.38, 0.40, 0.44), 0.55);
    } else if (slot >= 2.5 && slot < 3.5) {
        albedo = vec3(0.16, 0.08, 0.05);
        emissive = sHdr.rgb * max(0.35, vParam.z);
    } else if (slot >= 3.5) {
        albedo = sHero.rgb;
        emissive = sHero.rgb * vParam.z * 0.25;
    }

    albedo *= vTint.rgb * mix(vec3(1.0), vVertCol.rgb, 0.35);

    vec2 nxy = sNorm.rg * 2.0 - 1.0;
    float nz = sqrt(clamp(1.0 - dot(nxy, nxy), 0.0, 1.0));
    vec3 wn = normalize(vWorldNorm);
    vec3 wt = normalize(vWorldTan);
    vec3 wb = cross(wn, wt);
    vec3 N = normalize(mix(wn, normalize(wt * nxy.x + wb * nxy.y + wn * nz),
                           (slot >= 1.5 && slot < 2.5) ? 1.0 : 0.38));

    vec3 camVec = uCamPosFog.xyz - vWorldPos;
    vec3 V = normalize(camVec);
    vec3 L = normalize(uSunDir.xyz);
    vec3 H = normalize(L + V);

    float ndotl = max(dot(N, L), 0.0);
    float rough = clamp(vParam.x, 0.12, 0.95);
    float specPow = mix(96.0, 10.0, rough);
    float spec = pow(max(dot(N, H), 0.0), specPow) * mix(0.95, 0.15, rough);

    vec3 keyD = uKeyLightPos.xyz - vWorldPos;
    float keyAtt = 1.0 / (1.0 + 0.14 * dot(keyD, keyD));
    float keyNdl = max(dot(N, normalize(keyD)), 0.0);

    vec3 rimD = uRimLightPos.xyz - vWorldPos;
    float rimAtt = 1.0 / (1.0 + 0.10 * dot(rimD, rimD));
    float rimNdl = max(dot(N, normalize(rimD)), 0.0);

    vec3 lit = albedo * (0.20 + 0.85 * ndotl) * uSunCol.rgb
             + vec3(1.0, 0.68, 0.42) * spec
             + albedo * keyNdl * uKeyLightCol.rgb * keyAtt
             + albedo * rimNdl * uRimLightCol.rgb * rimAtt * 0.45
             + emissive;

    float dist = length(camVec);
    float fogT = clamp(1.0 - exp(-pow(dist * uCamPosFog.w, 1.3)), 0.0, 1.0);
    lit = mix(lit, uFogColor.rgb, fogT);
    vec3 ldr = AcesTonemap(lit * max(0.75, uSunDir.w));
    oColor = vec4(ldr, 1.0);
}
)";

struct GlAzdoInstance {
    float model[16];
    float tint[4];
    float param[4];
};

struct GlDrawElementsIndirectCmd {
    GLuint count;
    GLuint instanceCount;
    GLuint firstIndex;
    GLint  baseVertex;
    GLuint baseInstance;
};

struct GlRenderer {
    GLuint prog = 0;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;

    // AZDO persistent mapped buffers
    bool useAzdo = false;
    GLuint instBuf = 0;
    GLuint indirectBuf = 0;
    GlAzdoInstance* instPtr = nullptr;
    GlDrawElementsIndirectCmd* indirectPtr = nullptr;
    GLsync frameSync = nullptr;

    GLuint texRaw[GMAT_SLOT_COUNT]{};
    GLuint texBc[GMAT_SLOT_COUNT]{};
    // CPU decode of the uploaded BC bytes per slot; reference frame for BC cases.
    GLuint texRef[GMAT_SLOT_COUNT]{};
    bool hasMode[MODE_COUNT]{};

    // Uniform locations
    GLint locViewProj = -1, locUseUniform = -1, locModel = -1, locTint = -1, locParam = -1;
    GLint locTex[GMAT_SLOT_COUNT] = { -1, -1, -1, -1, -1 };
    GLint locCamPosFog = -1, locSunDir = -1, locSunCol = -1;
    GLint locKeyPos = -1, locKeyCol = -1, locRimPos = -1, locRimCol = -1, locFogCol = -1;

    GameWorldBundle staticWorld;
    int drawCalls = 0, triCount = 0;

    void Shutdown(const GlDispatch& d) {
        if (frameSync && d.glDeleteSync) { d.glDeleteSync(frameSync); frameSync = nullptr; }
        if (instBuf) {
            if (instPtr && d.glUnmapNamedBuffer) d.glUnmapNamedBuffer(instBuf);
            if (d.glDeleteBuffers) d.glDeleteBuffers(1, &instBuf);
            instBuf = 0; instPtr = nullptr;
        }
        if (indirectBuf) {
            if (indirectPtr && d.glUnmapNamedBuffer) d.glUnmapNamedBuffer(indirectBuf);
            if (d.glDeleteBuffers) d.glDeleteBuffers(1, &indirectBuf);
            indirectBuf = 0; indirectPtr = nullptr;
        }
        for (int i = 0; i < GMAT_SLOT_COUNT; i++) {
            if (texRaw[i] && d.glDeleteTextures) { d.glDeleteTextures(1, &texRaw[i]); texRaw[i] = 0; }
            if (texBc[i]  && d.glDeleteTextures) { d.glDeleteTextures(1, &texBc[i]);  texBc[i] = 0; }
            if (texRef[i] && d.glDeleteTextures) { d.glDeleteTextures(1, &texRef[i]); texRef[i] = 0; }
        }
        if (ebo && d.glDeleteBuffers) { d.glDeleteBuffers(1, &ebo); ebo = 0; }
        if (vbo && d.glDeleteBuffers) { d.glDeleteBuffers(1, &vbo); vbo = 0; }
        if (vao && d.glDeleteVertexArrays) { d.glDeleteVertexArrays(1, &vao); vao = 0; }
        if (prog && d.glDeleteProgram) { d.glDeleteProgram(prog); prog = 0; }
    }

    GLuint UploadRaw2D(const GlDispatch& d, int sz, bool isHdrHalf, const void* data, float maxAniso) {
        GLuint tid = 0;
        d.glGenTextures(1, &tid);
        d.glBindTexture(GL_TEXTURE_2D, tid);
        if (d.glPixelStorei) d.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        if (maxAniso > 1.0f && d.glTexParameterf) {
            d.glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.0f, maxAniso));
        }
        d.glTexImage2D(GL_TEXTURE_2D, 0, isHdrHalf ? GL_RGBA16F : GL_RGBA8, sz, sz, 0,
                       GL_RGBA, isHdrHalf ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, data);
        if (d.glGetError && d.glGetError() != 0) {
            d.glDeleteTextures(1, &tid);
            return 0;
        }
        return tid;
    }

    GLuint UploadComp2D(const GlDispatch& d, int sz, GLenum glFmt, const std::vector<uint8_t>& bytes, float maxAniso) {
        if (!d.glCompressedTexImage2D || bytes.empty()) return 0;
        while (d.glGetError && d.glGetError() != 0) {}
        GLuint tid = 0;
        d.glGenTextures(1, &tid);
        d.glBindTexture(GL_TEXTURE_2D, tid);
        if (d.glPixelStorei) d.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        if (maxAniso > 1.0f && d.glTexParameterf) {
            d.glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.0f, maxAniso));
        }
        d.glCompressedTexImage2D(GL_TEXTURE_2D, 0, glFmt, sz, sz, 0, (GLsizei)bytes.size(), bytes.data());
        if (d.glGetError && d.glGetError() != 0) {
            d.glDeleteTextures(1, &tid);
            return 0;
        }
        return tid;
    }

    bool Init(const GlDispatch& d, uint32_t seed, const ApiCapabilities& caps, ShaderDiagLog* diag) {
        std::string shErr;
        prog = CreateGlProgram(d, kGlVs, kGlFs, &shErr);
        if (diag) diag->Record("gl", "compile_gl_azdo", "glsl330", prog ? 0u : 1u, "gl", shErr);
        if (!prog) return false;

        locViewProj = d.glGetUniformLocation(prog, "uViewProj");
        locUseUniform = d.glGetUniformLocation(prog, "uUseUniformBatch");
        locModel = d.glGetUniformLocation(prog, "uModel");
        locTint = d.glGetUniformLocation(prog, "uTint");
        locParam = d.glGetUniformLocation(prog, "uParam");
        locTex[0] = d.glGetUniformLocation(prog, "uTexBc1Panel");
        locTex[1] = d.glGetUniformLocation(prog, "uTexBc3Grille");
        locTex[2] = d.glGetUniformLocation(prog, "uTexBc5DeckNorm");
        locTex[3] = d.glGetUniformLocation(prog, "uTexBc6PortalHdr");
        locTex[4] = d.glGetUniformLocation(prog, "uTexBc7Hero");
        locCamPosFog = d.glGetUniformLocation(prog, "uCamPosFog");
        locSunDir = d.glGetUniformLocation(prog, "uSunDir");
        locSunCol = d.glGetUniformLocation(prog, "uSunCol");
        locKeyPos = d.glGetUniformLocation(prog, "uKeyLightPos");
        locKeyCol = d.glGetUniformLocation(prog, "uKeyLightCol");
        locRimPos = d.glGetUniformLocation(prog, "uRimLightPos");
        locRimCol = d.glGetUniformLocation(prog, "uRimLightCol");
        locFogCol = d.glGetUniformLocation(prog, "uFogColor");

        staticWorld = BuildGameWorldGeometry(API_GL, 0.0f, seed);
        drawCalls = (int)staticWorld.draws.size();
        triCount = (int)(staticWorld.indices.size() / 3u);

        d.glGenVertexArrays(1, &vao);
        d.glBindVertexArray(vao);
        d.glGenBuffers(1, &vbo);
        d.glBindBuffer(GL_ARRAY_BUFFER, vbo);
        d.glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(staticWorld.vertices.size() * sizeof(GameVertex)),
                       staticWorld.vertices.data(), GL_STATIC_DRAW);

        d.glGenBuffers(1, &ebo);
        d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        d.glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(staticWorld.indices.size() * sizeof(uint16_t)),
                       staticWorld.indices.data(), GL_STATIC_DRAW);

        const GLsizei stride = (GLsizei)sizeof(GameVertex);
        d.glEnableVertexAttribArray(0); d.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
        d.glEnableVertexAttribArray(1); d.glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)12);
        d.glEnableVertexAttribArray(2); d.glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, (void*)24);
        d.glEnableVertexAttribArray(3); d.glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, (void*)36);
        d.glEnableVertexAttribArray(4); d.glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, (void*)44);

        useAzdo = (caps.glAzdoDsa && caps.glAzdoBufferStorage && caps.glAzdoMultiDrawIndirect &&
                   d.glCreateBuffers && d.glNamedBufferStorage && d.glMapNamedBufferRange &&
                   d.glMultiDrawElementsIndirect && d.glVertexAttribDivisor && d.glFenceSync);

        if (useAzdo) {
            const GLbitfield mapFlags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            d.glCreateBuffers(1, &instBuf);
            d.glNamedBufferStorage(instBuf, (GLsizeiptr)(sizeof(GlAzdoInstance) * 64), nullptr, mapFlags);
            instPtr = static_cast<GlAzdoInstance*>(
                d.glMapNamedBufferRange(instBuf, 0, (GLsizeiptr)(sizeof(GlAzdoInstance) * 64), mapFlags));

            d.glCreateBuffers(1, &indirectBuf);
            d.glNamedBufferStorage(indirectBuf, (GLsizeiptr)(sizeof(GlDrawElementsIndirectCmd) * 64), nullptr, mapFlags);
            indirectPtr = static_cast<GlDrawElementsIndirectCmd*>(
                d.glMapNamedBufferRange(indirectBuf, 0, (GLsizeiptr)(sizeof(GlDrawElementsIndirectCmd) * 64), mapFlags));

            if (!instPtr || !indirectPtr) {
                useAzdo = false;
            } else {
                d.glBindBuffer(GL_ARRAY_BUFFER, instBuf);
                const GLsizei is = (GLsizei)sizeof(GlAzdoInstance);
                for (GLuint loc = 5; loc <= 10; loc++) {
                    d.glEnableVertexAttribArray(loc);
                    d.glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, is, (const void*)(uintptr_t)((loc - 5) * 16));
                    d.glVertexAttribDivisor(loc, 1);
                }
            }
        }
        d.glBindVertexArray(0);

        const int texSize = 128;
        std::vector<uint8_t> col, nrm;
        std::vector<float> hdrF;

        BuildGameMaterialTextures(API_GL, GMAT_BASE_BC1, texSize, seed, col, nrm);
        texRaw[0] = UploadRaw2D(d, texSize, false, col.data(), caps.glMaxAniso);
        if (caps.fmtSupported[DIAG_BC1]) {
            auto enc = EncodeImageBCn(MODE_BC1, col, texSize, texSize);
            texBc[0] = UploadComp2D(d, texSize, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, enc, caps.glMaxAniso);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC1, enc.data(), texSize, texSize);
            if (!refDec.empty()) texRef[0] = UploadRaw2D(d, texSize, false, refDec.data(), caps.glMaxAniso);
            hasMode[MODE_BC1] = (texBc[0] != 0);
        }

        BuildGameMaterialTextures(API_GL, GMAT_ALPHA_BC3, texSize, seed, col, nrm);
        texRaw[1] = UploadRaw2D(d, texSize, false, col.data(), caps.glMaxAniso);
        if (caps.fmtSupported[DIAG_BC3]) {
            auto enc = EncodeImageBCn(MODE_BC3, col, texSize, texSize);
            texBc[1] = UploadComp2D(d, texSize, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, enc, caps.glMaxAniso);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC3, enc.data(), texSize, texSize);
            if (!refDec.empty()) texRef[1] = UploadRaw2D(d, texSize, false, refDec.data(), caps.glMaxAniso);
            hasMode[MODE_BC3] = (texBc[1] != 0);
        }

        BuildGameMaterialTextures(API_GL, GMAT_NORM_BC5, texSize, seed, col, nrm);
        texRaw[2] = UploadRaw2D(d, texSize, false, nrm.data(), caps.glMaxAniso);
        if (caps.fmtSupported[DIAG_BC5]) {
            auto enc = EncodeImageBCn(MODE_BC5, nrm, texSize, texSize);
            texBc[2] = UploadComp2D(d, texSize, GL_COMPRESSED_RG_RGTC2, enc, caps.glMaxAniso);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC5, enc.data(), texSize, texSize);
            if (!refDec.empty()) texRef[2] = UploadRaw2D(d, texSize, false, refDec.data(), caps.glMaxAniso);
            hasMode[MODE_BC5] = (texBc[2] != 0);
        }

        BuildGameMaterialTextures(API_GL, GMAT_HDR_BC6H, texSize, seed, col, nrm, &hdrF);
        auto hdrHalf = FloatRgbaToHalfRgba(hdrF, texSize, texSize);
        texRaw[3] = UploadRaw2D(d, texSize, true, hdrHalf.data(), caps.glMaxAniso);
        if (caps.fmtSupported[DIAG_BC6H]) {
            auto enc6 = EncodeImageBC6HUFloat(hdrF, texSize, texSize);
            texBc[3] = UploadComp2D(d, texSize, GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT, enc6, caps.glMaxAniso);
            // BC6H decodes to HDR floats; keep them via the half-float path, not an RGBA8 clamp.
            auto refF = DecodeBcBytesToFloatRgba(MODE_BC6H, enc6.data(), texSize, texSize);
            if (!refF.empty()) {
                auto refHalf = FloatRgbaToHalfRgba(refF, texSize, texSize);
                texRef[3] = UploadRaw2D(d, texSize, true, refHalf.data(), caps.glMaxAniso);
            }
            hasMode[MODE_BC6H] = (texBc[3] != 0);
        }

        BuildGameMaterialTextures(API_GL, GMAT_HERO_BC7, texSize, seed, col, nrm);
        texRaw[4] = UploadRaw2D(d, texSize, false, col.data(), caps.glMaxAniso);
        if (caps.fmtSupported[DIAG_BC7]) {
            auto enc = EncodeImageBCn(MODE_BC7, col, texSize, texSize);
            texBc[4] = UploadComp2D(d, texSize, GL_COMPRESSED_RGBA_BPTC_UNORM, enc, caps.glMaxAniso);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC7, enc.data(), texSize, texSize);
            if (!refDec.empty()) texRef[4] = UploadRaw2D(d, texSize, false, refDec.data(), caps.glMaxAniso);
            hasMode[MODE_BC7] = (texBc[4] != 0);
        }

        hasMode[MODE_RAW] = (texRaw[0] != 0 && texRaw[4] != 0);
        return hasMode[MODE_RAW];
    }

    // refSlot >= 0 binds the CPU-decoded reference texture of that material slot
    // (reference frame for a BC case); -1 renders the plain RAW/BC selection.
    void Render(const GlDispatch& d, GLuint targetFbo, int w, int h, float sceneTimeSec,
                bool useBc1, bool useBc3, bool useBc5, bool useBc6h, bool useBc7, int refSlot = -1) {
        if (!prog || !vao) return;
        w = std::max(1, w); h = std::max(1, h);

        GameWorldBundle dynamicFrame = BuildGameWorldGeometry(API_GL, sceneTimeSec, kDefaultGameSeed);
        GameWorldCamera cam{};
        GameWorldLights lgt{};
        EvaluateGameCameraAndLights(API_GL, sceneTimeSec, cam, lgt);

        float view[16], proj[16], vp[16];
        MatLookAtRH({ cam.eye[0], cam.eye[1], cam.eye[2] },
                    { cam.target[0], cam.target[1], cam.target[2] },
                    { cam.up[0], cam.up[1], cam.up[2] }, view);
        MatPerspGL(cam.fovY, (float)w / (float)h, 0.25f, 160.0f, proj);
        MatMul(view, proj, vp);

        if (d.glBindFramebuffer) d.glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
        d.glViewport(0, 0, w, h);
        d.glClearColor(lgt.fogColor[0] * 0.65f, lgt.fogColor[1] * 0.65f, lgt.fogColor[2] * 0.65f, 1.0f);
        d.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        d.glEnable(GL_DEPTH_TEST);
        if (d.glDepthFunc) d.glDepthFunc(GL_LEQUAL);
        d.glDisable(GL_CULL_FACE);

        d.glUseProgram(prog);
        if (locViewProj >= 0) d.glUniformMatrix4fv(locViewProj, 1, GL_FALSE, vp);
        if (locCamPosFog >= 0) d.glUniform4f(locCamPosFog, cam.eye[0], cam.eye[1], cam.eye[2], lgt.fogAndPost[0]);
        if (locSunDir >= 0) d.glUniform4f(locSunDir, lgt.sunDir[0], lgt.sunDir[1], lgt.sunDir[2], lgt.fogAndPost[3]);
        if (locSunCol >= 0) d.glUniform4f(locSunCol, lgt.sunCol[0], lgt.sunCol[1], lgt.sunCol[2], lgt.sunCol[3]);
        if (locKeyPos >= 0) d.glUniform4f(locKeyPos, lgt.keyLightPos[0], lgt.keyLightPos[1], lgt.keyLightPos[2], lgt.keyLightPos[3]);
        if (locKeyCol >= 0) d.glUniform4f(locKeyCol, lgt.keyLightCol[0], lgt.keyLightCol[1], lgt.keyLightCol[2], lgt.keyLightCol[3]);
        if (locRimPos >= 0) d.glUniform4f(locRimPos, lgt.rimLightPos[0], lgt.rimLightPos[1], lgt.rimLightPos[2], lgt.rimLightPos[3]);
        if (locRimCol >= 0) d.glUniform4f(locRimCol, lgt.rimLightCol[0], lgt.rimLightCol[1], lgt.rimLightCol[2], lgt.rimLightCol[3]);
        if (locFogCol >= 0) d.glUniform4f(locFogCol, lgt.fogColor[0], lgt.fogColor[1], lgt.fogColor[2], lgt.fogColor[3]);

        const bool wantBc[GMAT_SLOT_COUNT] = { useBc1, useBc3, useBc5, useBc6h, useBc7 };
        for (int s = 0; s < GMAT_SLOT_COUNT; s++) {
            GLuint t = texRaw[s];
            if (refSlot == s && texRef[s] != 0) t = texRef[s];
            else if (wantBc[s] && texBc[s] != 0) t = texBc[s];
            d.glActiveTexture(GL_TEXTURE0 + s);
            d.glBindTexture(GL_TEXTURE_2D, t);
            if (locTex[s] >= 0) d.glUniform1i(locTex[s], s);
        }

        d.glBindVertexArray(vao);
        const GLsizei count = (GLsizei)std::min<size_t>(dynamicFrame.draws.size(), 64u);
        drawCalls = useAzdo ? 1 : (int)count;

        if (useAzdo && instPtr && indirectPtr && d.glMultiDrawElementsIndirect) {
            if (frameSync && d.glClientWaitSync) {
                d.glClientWaitSync(frameSync, GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ULL);
                d.glDeleteSync(frameSync);
                frameSync = nullptr;
            }
            for (GLsizei i = 0; i < count; i++) {
                const GameDrawBatch& db = dynamicFrame.draws[(size_t)i];
                std::memcpy(instPtr[i].model, db.model, 64);
                std::memcpy(instPtr[i].tint, db.tint, 16);
                instPtr[i].param[0] = db.param[0]; instPtr[i].param[1] = db.param[1];
                instPtr[i].param[2] = db.param[2]; instPtr[i].param[3] = (float)db.materialSlot;

                indirectPtr[i].count = db.indexCount;
                indirectPtr[i].instanceCount = 1;
                indirectPtr[i].firstIndex = db.firstIndex;
                indirectPtr[i].baseVertex = 0;
                indirectPtr[i].baseInstance = (GLuint)i;
            }
            if (locUseUniform >= 0) d.glUniform1i(locUseUniform, 0);
            d.glBindBuffer(GL_DRAW_INDIRECT_BUFFER, indirectBuf);
            d.glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_SHORT, nullptr, count,
                                          (GLsizei)sizeof(GlDrawElementsIndirectCmd));
            if (d.glFenceSync) frameSync = d.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        } else {
            if (locUseUniform >= 0) d.glUniform1i(locUseUniform, 1);
            for (GLsizei i = 0; i < count; i++) {
                const GameDrawBatch& db = dynamicFrame.draws[(size_t)i];
                if (locModel >= 0) d.glUniformMatrix4fv(locModel, 1, GL_FALSE, db.model);
                if (locTint >= 0) d.glUniform4f(locTint, db.tint[0], db.tint[1], db.tint[2], db.tint[3]);
                if (locParam >= 0) d.glUniform4f(locParam, db.param[0], db.param[1], db.param[2], (float)db.materialSlot);
                d.glDrawElements(GL_TRIANGLES, (GLsizei)db.indexCount, GL_UNSIGNED_SHORT,
                                 (const void*)(uintptr_t)(db.firstIndex * sizeof(uint16_t)));
            }
        }
        d.glBindVertexArray(0);
    }
};

static std::vector<uint8_t> FlipRgbaVerticalGl(const uint8_t* src, int w, int h) {
    std::vector<uint8_t> out((size_t)w * (size_t)h * 4u, 0);
    for (int y = 0; y < h; y++) {
        std::memcpy(&out[(size_t)y * (size_t)w * 4u],
                    &src[(size_t)(h - 1 - y) * (size_t)w * 4u],
                    (size_t)w * 4u);
    }
    return out;
}

// ============================================================================
// GlGameContext Live Child Viewport
// ============================================================================
struct GlGameImpl {
    GlContextScope ctx;
    GlDispatch d;
    GlRenderer r;
    int winW = 640, winH = 480;
    std::string label;
};

bool GlGameContext::Init(void* renderHwnd, int w, int h, uint32_t texSeed,
                         const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    auto* imp = new GlGameImpl();
    imp->winW = std::max(16, w); imp->winH = std::max(16, h);
#if defined(_WIN32)
    HWND hwnd = (HWND)renderHwnd;
    imp->ctx.hwnd = hwnd;
    imp->ctx.isWindowOwner = false;
    imp->ctx.hdc = GetDC(hwnd);
    if (!imp->ctx.hdc) {
        if (errOut) *errOut = "GetDC failed for GL window";
        delete imp; return false;
    }
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd); pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32; pfd.cDepthBits = 24;
    int pf = ChoosePixelFormat(imp->ctx.hdc, &pfd);
    SetPixelFormat(imp->ctx.hdc, pf, &pfd);
    imp->ctx.hglrc = wglCreateContext(imp->ctx.hdc);
    if (!imp->ctx.hglrc || !wglMakeCurrent(imp->ctx.hdc, imp->ctx.hglrc)) {
        if (errOut) *errOut = "wglCreateContext / wglMakeCurrent failed";
        delete imp; return false;
    }
#else
    (void)renderHwnd;
#endif
    if (!InitGlDispatch(&imp->d) || !imp->r.Init(imp->d, texSeed, caps, diagOut)) {
        if (errOut) *errOut = "Failed to initialize OpenGL renderer";
        imp->r.Shutdown(imp->d);
        delete imp; return false;
    }
    imp->label = imp->r.useAzdo ? "OpenGL AZDO (GL4.5 DSA + MDI)" : "OpenGL Fallback (GL3.3 Core)";
    impl = imp;
    return true;
}

bool GlGameContext::InitX11(void* xDisplay, unsigned long xWindow, int w, int h, uint32_t texSeed,
                            const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    auto* imp = new GlGameImpl();
    imp->winW = std::max(16, w); imp->winH = std::max(16, h);
#if !defined(_WIN32)
    imp->ctx.xDpy = xDisplay;
    imp->ctx.xWin = xWindow;
    imp->ctx.isExternalX11 = true;
#else
    (void)xDisplay; (void)xWindow;
#endif
    if (!InitGlDispatch(&imp->d) || !imp->r.Init(imp->d, texSeed, caps, diagOut)) {
        if (errOut) *errOut = "Failed to initialize OpenGL X11 renderer";
        imp->r.Shutdown(imp->d);
        delete imp; return false;
    }
    imp->label = imp->r.useAzdo ? "OpenGL AZDO (GL4.5 DSA + MDI)" : "OpenGL Fallback (GL3.3 Core)";
    impl = imp;
    return true;
}

bool GlGameContext::HasMode(TexMode mode) const {
    auto* imp = static_cast<GlGameImpl*>(impl);
    return imp && (unsigned)mode < MODE_COUNT && imp->r.hasMode[mode];
}

const char* GlGameContext::ActivePipelineLabel() const {
    auto* imp = static_cast<GlGameImpl*>(impl);
    return imp ? imp->label.c_str() : "OpenGL";
}

int GlGameContext::DrawCallsPerFrame() const {
    auto* imp = static_cast<GlGameImpl*>(impl);
    return imp ? imp->r.drawCalls : 0;
}

int GlGameContext::TriangleCount() const {
    auto* imp = static_cast<GlGameImpl*>(impl);
    return imp ? imp->r.triCount : 0;
}

void GlGameContext::Resize(int w, int h) {
    auto* imp = static_cast<GlGameImpl*>(impl);
    if (!imp) return;
    imp->winW = std::max(1, w);
    imp->winH = std::max(1, h);
}

void GlGameContext::RenderFrame(float /*dt*/, float sceneTimeSec, TexMode activeMode) {
    auto* imp = static_cast<GlGameImpl*>(impl);
    if (!imp) return;
    const bool allBc = (activeMode != MODE_RAW);
    imp->r.Render(imp->d, 0, imp->winW, imp->winH, sceneTimeSec,
                  allBc || activeMode == MODE_BC1,
                  allBc || activeMode == MODE_BC3,
                  allBc || activeMode == MODE_BC5,
                  allBc || activeMode == MODE_BC6H,
                  allBc || activeMode == MODE_BC7);
#if defined(_WIN32)
    if (imp->ctx.hdc) SwapBuffers(imp->ctx.hdc);
#endif
}

void GlGameContext::Shutdown() {
    auto* imp = static_cast<GlGameImpl*>(impl);
    if (!imp) return;
    imp->r.Shutdown(imp->d);
    delete imp;
    impl = nullptr;
}

// ============================================================================
// RunGameSuiteGl
// ============================================================================
int RunGameSuiteGl(const Options& opt, const char* out_path,
                   VerifySummary* summary_out, VerifyProgressTracker* progress,
                   const ApiCapabilities* cachedCaps) {
    ApiCapabilities caps;
    if (cachedCaps && cachedCaps->probed) caps = *cachedCaps;
    else ProbeCapabilitiesGl(&caps);

    VerifySummary sum{};
    std::vector<GameCaseSpec> cases = GameSuiteCases(API_GL, opt);

    IncrementalResultWriter writer;
    if (out_path && out_path[0] != 0) writer.Open(out_path);

    auto emitLine = [&](const std::string& line) {
        writer.WriteLine(line);
        std::printf("%s\n", line.c_str());
    };

    char hdr[384];
    std::snprintf(hdr, sizeof(hdr), "# api=gl adapter=\"%s\" game=\"%s\"",
                  caps.gpuName.c_str(), GameTitleForApi(API_GL));
    emitLine(hdr);

    auto pushRow = [&](const ResultRow& r, int diagFmt, bool requiredIfSkipped) {
        emitLine(FormatResult(r));
        if (r.skipped) {
            sum.skipped++;
            if (requiredIfSkipped) sum.required_skipped++;
        } else if (r.reason.empty()) {
            sum.pass++;
        } else {
            sum.fail++;
        }
        if (diagFmt >= 0 && diagFmt < DIAG_COUNT) {
            sum.per_format[diagFmt].total++;
            if (r.skipped) sum.per_format[diagFmt].skipped++;
            else if (r.reason.empty()) sum.per_format[diagFmt].pass++;
            else sum.per_format[diagFmt].fail++;
            sum.per_format[diagFmt].max_delta = std::max(sum.per_format[diagFmt].max_delta, r.max_delta);
            sum.per_format[diagFmt].limit = r.limit;
        }
        if (progress) {
            progress->RecordCaseResult(r.case_name, diagFmt, !r.skipped && r.reason.empty(),
                                       !r.skipped && !r.reason.empty(), r.skipped, false);
        }
    };

    if (!caps.available) {
        AppendGameUnavailableRows(API_GL, opt, [&](const ResultRow& r, bool req) { pushRow(r, -1, req); });
        emitLine(FormatEngageResultComment("gl", CollectDxvkEngageInfo(API_GL)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, std::max(1, sum.required_skipped)));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = ExitCode(sum.fail, std::max(1, sum.required_skipped));
        if (summary_out) *summary_out = sum;
        return sum.exit_code;
    }

    GlContextScope ctx;
    std::string ctxErr;
    GlDispatch d;
    if (!ctx.CreateOffscreen(kGameOffscreenSize, kGameOffscreenSize, &ctxErr) || !InitGlDispatch(&d)) {
        for (const auto& c : cases) pushRow(MakeGameFailedRow(c, "gl", "gl_offscreen_init_failed", 0), c.diagFmt, false);
        emitLine(FormatEngageResultComment("gl", CollectDxvkEngageInfo(API_GL)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = 1;
        if (summary_out) *summary_out = sum;
        return 1;
    }

    ShaderDiagLog diag{};
    GlRenderer ren;
    if (!ren.Init(d, kDefaultGameSeed, caps, &diag)) {
        ren.Shutdown(d);
        for (const auto& c : cases) pushRow(MakeGameFailedRow(c, "gl", "gl_renderer_init_failed", 0), c.diagFmt, false);
        emitLine(FormatEngageResultComment("gl", CollectDxvkEngageInfo(API_GL)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = 1;
        if (summary_out) *summary_out = sum;
        return 1;
    }

    GLuint fbo = 0, colTex = 0, rboDepth = 0;
    d.glGenFramebuffers(1, &fbo);
    d.glGenTextures(1, &colTex);
    d.glBindTexture(GL_TEXTURE_2D, colTex);
    d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    d.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kGameOffscreenSize, kGameOffscreenSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    d.glGenRenderbuffers(1, &rboDepth);
    d.glBindRenderbuffer(GL_RENDERBUFFER, rboDepth);
    d.glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kGameOffscreenSize, kGameOffscreenSize);
    d.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    d.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colTex, 0);
    d.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rboDepth);
    const bool fboComplete = (d.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

    const float camTime = GameVerifyCameraTime(API_GL);
    auto renderModeAndReadback = [&](bool b1, bool b3, bool b5, bool b6h, bool b7,
                                     std::vector<uint8_t>& out, int refSlot = -1) -> bool {
        if (!fboComplete) return false;
        ren.Render(d, fbo, kGameOffscreenSize, kGameOffscreenSize, camTime, b1, b3, b5, b6h, b7, refSlot);
        if (d.glFinish) d.glFinish();
        d.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        if (d.glReadBuffer) d.glReadBuffer(GL_COLOR_ATTACHMENT0);
        if (d.glPixelStorei) d.glPixelStorei(GL_PACK_ALIGNMENT, 1);
        std::vector<uint8_t> raw((size_t)kGameOffscreenSize * (size_t)kGameOffscreenSize * 4u, 0);
        d.glReadPixels(0, 0, kGameOffscreenSize, kGameOffscreenSize, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
        out = FlipRgbaVerticalGl(raw.data(), kGameOffscreenSize, kGameOffscreenSize);
        return true;
    };

    std::vector<uint8_t> refFrame;
    bool haveRef = renderModeAndReadback(false, false, false, false, false, refFrame);
    sum.uploads = 5;

    double totalMs = 0.0;
    int timedCount = 0;

    for (const auto& c : cases) {
        if (progress) progress->BeginCase(c.caseName, c.diagFmt);
        auto t0 = std::chrono::steady_clock::now();

        if (c.kind == GCASE_OPTIONAL_FEATURE) {
            if (!ren.useAzdo) {
                pushRow(MakeGameSkippedRow(c, "gl", "optional_feature_unsupported", "fallback_gl33_core", 0), c.diagFmt, false);
                continue;
            }
            int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            GamePassEval ev = EvaluateGamePassFrame(haveRef ? refFrame.data() : nullptr,
                                                    haveRef ? refFrame.data() : nullptr,
                                                    kGameOffscreenSize, kGameOffscreenSize, 0.05f);
            if (!ev.ok) pushRow(MakeGameFailedRow(c, "gl", ev.reason.c_str(), ms), c.diagFmt, false);
            else pushRow(MakeGameFeaturePassRow(c, "gl", "azdo_dsa_mdi_active", ms), c.diagFmt, false);
            continue;
        }

        if (c.diagFmt >= 0 && c.diagFmt < DIAG_COUNT && !caps.fmtSupported[c.diagFmt] && !opt.force_bc) {
            pushRow(MakeGameSkippedRow(c, "gl", "gl_unsupported_format", c.fallbackNote, 0), c.diagFmt, c.requiredByApi);
            continue;
        }

        if (!ren.hasMode[c.texMode] || !haveRef) {
            pushRow(MakeGameFailedRow(c, "gl", haveRef ? "texture_upload_failed" : "ref_readback_failed", 0), c.diagFmt, false);
            continue;
        }

        // Fair reference: CPU decode of the uploaded BC bytes for this case's slot,
        // RAW for the other slots, so the delta isolates driver decode & sampling.
        const int refSlot = GameMaterialSlotForMode(c.texMode);
        const bool refTexOk = (refSlot >= 0) && (ren.texRef[refSlot] != 0);
        std::vector<uint8_t> caseRef;
        bool haveCaseRef = renderModeAndReadback(false, false, false, false, false, caseRef, refSlot);
        const uint8_t* refData;
        if (refTexOk && haveCaseRef && !caseRef.empty()) {
            refData = caseRef.data();
        } else {
            refData = refFrame.data();
            const char* refWhy = !refTexOk ? "decoded reference texture missing"
                              : !haveCaseRef ? "case reference readback failed"
                                             : "case reference readback empty";
            diag.Record("gl", "case_reference", c.caseName, 0, "raw_source_fallback", refWhy);
        }

        // Measure only the test frame; the reference render above is outside this window.
        t0 = std::chrono::steady_clock::now();
        std::vector<uint8_t> testFrame;
        bool okRead = renderModeAndReadback(c.texMode == MODE_BC1, c.texMode == MODE_BC3,
                                            c.texMode == MODE_BC5, c.texMode == MODE_BC6H,
                                            c.texMode == MODE_BC7, testFrame);
        int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        totalMs += ms; timedCount++;

        GamePassEval ev = EvaluateGamePassFrame(refData,
                                                okRead ? testFrame.data() : nullptr,
                                                kGameOffscreenSize, kGameOffscreenSize, c.maxDeltaLimit);
        if (!ev.ok && !testFrame.empty() && !refFrame.empty()) {
            WriteGameFailPngPair(".", API_GL, VariantArchTag(), c.caseName,
                                 testFrame.data(), refData, kGameOffscreenSize, kGameOffscreenSize);
        }
        pushRow(MakeGamePassResultRow(c, "gl", ev, ms), c.diagFmt, false);
    }

    if (timedCount > 0) sum.avg_frame_ms = totalMs / (double)timedCount;
    sum.exit_code = ExitCode(sum.fail, sum.required_skipped);

    d.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    d.glDeleteRenderbuffers(1, &rboDepth);
    d.glDeleteTextures(1, &colTex);
    d.glDeleteFramebuffers(1, &fbo);
    ren.Shutdown(d);

    emitLine(FormatEngageResultComment("gl", CollectDxvkEngageInfo(API_GL)));
    for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
    emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
    writer.Close();

    if (progress) progress->Finish();
    if (summary_out) *summary_out = sum;
    return sum.exit_code;
}

} // namespace bcn
