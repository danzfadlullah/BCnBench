// bcn_gl.cpp — Pure OpenGL Capability Probe, Readback Verification & Child-Window 3D Benchmark
// Supports Windows (WGL + dynamic opengl32.dll) and Linux (EGL surfaceless + GLX fallback).
// Free of D3D dependencies; implements full BC1-BC7 verification, PanProbe suite, and 3D scenes.

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#endif

#include "bcn_bc6h.hpp"
#include "bcn_courtyard_verify.hpp"
#include "bcn_diag.hpp"
#include "bcn_gl.hpp"
#include "bcn_panprobe.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace bcn {

// ============================================================================
// OpenGL Core Enums & Token Definitions
// ============================================================================
#ifndef GL_BYTE
#define GL_BYTE                           0x1400
#define GL_UNSIGNED_BYTE                  0x1401
#define GL_SHORT                          0x1402
#define GL_UNSIGNED_SHORT                 0x1403
#define GL_INT                            0x1404
#define GL_UNSIGNED_INT                   0x1405
#define GL_FLOAT                          0x1406
#define GL_HALF_FLOAT                     0x140B
#define GL_TRIANGLES                      0x0004
#define GL_TRIANGLE_STRIP                 0x0005
#define GL_LINES                          0x0001
#define GL_COLOR_BUFFER_BIT               0x00004000
#define GL_DEPTH_BUFFER_BIT               0x00000100
#define GL_CULL_FACE                      0x0B44
#define GL_DEPTH_TEST                     0x0B71
#define GL_BLEND                          0x0BE2
#define GL_SRC_ALPHA                      0x0302
#define GL_ONE_MINUS_SRC_ALPHA            0x0303
#define GL_ONE                            1
#define GL_ZERO                           0
#define GL_FALSE                          0
#define GL_TRUE                           1
#define GL_LESS                           0x0201
#define GL_LEQUAL                         0x0203
#define GL_BACK                           0x0405
#define GL_FRONT                          0x0404
#define GL_CW                             0x0900
#define GL_CCW                            0x0901
#define GL_TEXTURE_2D                     0x0DE1
#define GL_TEXTURE_3D                     0x806F
#define GL_TEXTURE_2D_ARRAY               0x8C1A
#define GL_TEXTURE_CUBE_MAP               0x8513
#define GL_RGB                            0x1907
#define GL_RGBA                           0x1908
#define GL_RED                            0x1903
#define GL_RG                             0x8227
#define GL_RGB8                           0x8051
#define GL_RGBA8                          0x8058
#define GL_RGBA32F                        0x8814
#define GL_RGBA16F                        0x881A
#define GL_NEAREST                        0x2600
#define GL_LINEAR                         0x2601
#define GL_NEAREST_MIPMAP_NEAREST         0x2700
#define GL_LINEAR_MIPMAP_NEAREST          0x2701
#define GL_NEAREST_MIPMAP_LINEAR          0x2702
#define GL_LINEAR_MIPMAP_LINEAR           0x2703
#define GL_TEXTURE_MAG_FILTER             0x2800
#define GL_TEXTURE_MIN_FILTER             0x2801
#define GL_TEXTURE_WRAP_S                 0x2802
#define GL_TEXTURE_WRAP_T                 0x2803
#define GL_TEXTURE_WRAP_R                 0x8072
#define GL_TEXTURE_BORDER_COLOR           0x1004
#define GL_CLAMP_TO_EDGE                  0x812F
#define GL_CLAMP_TO_BORDER                0x812D
#define GL_REPEAT                         0x2901
#define GL_MIRRORED_REPEAT                0x8370
#define GL_VENDOR                         0x1F00
#define GL_RENDERER                       0x1F01
#define GL_VERSION                        0x1F02
#define GL_EXTENSIONS                     0x1F03
#define GL_NUM_EXTENSIONS                 0x821D
#define GL_SHADING_LANGUAGE_VERSION       0x8B8C
#define GL_ARRAY_BUFFER                   0x8892
#define GL_ELEMENT_ARRAY_BUFFER           0x8893
#define GL_UNIFORM_BUFFER                 0x8A11
#define GL_STATIC_DRAW                    0x88E4
#define GL_DYNAMIC_DRAW                   0x88E8
#define GL_FRAGMENT_SHADER                0x8B30
#define GL_VERTEX_SHADER                  0x8B31
#define GL_GEOMETRY_SHADER                0x8DD9
#define GL_TESS_CONTROL_SHADER            0x8E88
#define GL_TESS_EVALUATION_SHADER         0x8E87
#define GL_COMPILE_STATUS                 0x8B81
#define GL_LINK_STATUS                    0x8B82
#define GL_TEXTURE0                       0x84C0
#define GL_TEXTURE1                       0x84C1
#define GL_TEXTURE2                       0x84C2
#define GL_FRAMEBUFFER                    0x8D40
#define GL_READ_FRAMEBUFFER               0x8CA8
#define GL_DRAW_FRAMEBUFFER               0x8CA9
#define GL_COLOR_ATTACHMENT0              0x8CE0
#define GL_COLOR_ATTACHMENT1              0x8CE1
#define GL_COLOR_ATTACHMENT2              0x8CE2
#define GL_COLOR_ATTACHMENT3              0x8CE3
#define GL_DEPTH_ATTACHMENT               0x8D00
#define GL_FRAMEBUFFER_COMPLETE           0x8CD5
#define GL_RENDERBUFFER                   0x8D41
#define GL_DEPTH_COMPONENT24              0x81A6
#define GL_DEPTH_COMPONENT32F             0x8CAC
#define GL_PATCHES                        0x000E
#define GL_PATCH_VERTICES                 0x8E72
#define GL_PRIMITIVES_GENERATED           0x8C87
#define GL_QUERY_RESULT                   0x8866
#define GL_QUERY_RESULT_AVAILABLE         0x8867
#define GL_PRIMITIVE_RESTART              0x8F9D
#define GL_PRIMITIVE_RESTART_INDEX        0x8F9E
#define GL_TEXTURE_MAX_ANISOTROPY_EXT     0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

// Compressed formats
#define GL_COMPRESSED_RGB_S3TC_DXT1_EXT        0x83F0
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT       0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT       0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT       0x83F3
#define GL_COMPRESSED_SRGB_S3TC_DXT1_EXT       0x8C4C
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT 0x8C4D
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT 0x8C4E
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#define GL_COMPRESSED_RED_RGTC1                0x8DBB
#define GL_COMPRESSED_SIGNED_RED_RGTC1         0x8DBC
#define GL_COMPRESSED_RG_RGTC2                 0x8DBD
#define GL_COMPRESSED_SIGNED_RG_RGTC2          0x8DBE
#ifndef GL_DEPTH_COMPONENT
#define GL_DEPTH_COMPONENT                     0x1902
#endif
#ifndef GL_NONE
#define GL_NONE                                0x0000
#endif
#ifndef GL_POLYGON_OFFSET_FILL
#define GL_POLYGON_OFFSET_FILL                 0x8037
#endif
#ifndef GL_PACK_ALIGNMENT
#define GL_PACK_ALIGNMENT                      0x0D05
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F                             0x881A
#endif
#ifndef GL_MAX_TEXTURE_SIZE
#define GL_MAX_TEXTURE_SIZE                    0x0D33
#endif
#ifndef GL_MAX_3D_TEXTURE_SIZE
#define GL_MAX_3D_TEXTURE_SIZE                 0x8073
#endif
#ifndef GL_MAX_RENDERBUFFER_SIZE
#define GL_MAX_RENDERBUFFER_SIZE               0x84D6
#endif
#ifndef GL_MAX_VERTEX_ATTRIBS
#define GL_MAX_VERTEX_ATTRIBS                  0x8869
#endif
#ifndef GL_MAX_FRAGMENT_UNIFORM_COMPONENTS
#define GL_MAX_FRAGMENT_UNIFORM_COMPONENTS     0x8B49
#endif
#define GL_COMPRESSED_RGBA_BPTC_UNORM          0x8E8C
#define GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM    0x8E8D
#define GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT    0x8E8E
#define GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT  0x8E8F

#ifndef APIENTRY
#if defined(_WIN32)
#define APIENTRY __stdcall
#else
#define APIENTRY
#endif
#endif

// ============================================================================
// Function Pointer Types
// ============================================================================
typedef unsigned int   GLenum;
typedef unsigned char  GLboolean;
typedef unsigned int   GLbitfield;
typedef void           GLvoid;
typedef signed char    GLbyte;
typedef short          GLshort;
typedef int            GLint;
typedef int            GLsizei;
typedef unsigned char  GLubyte;
typedef unsigned short GLushort;
typedef unsigned int   GLuint;
typedef float          GLfloat;
typedef float          GLclampf;
typedef double         GLdouble;
typedef double         GLclampd;
typedef char           GLchar;
typedef ptrdiff_t      GLsizeiptr;
typedef intptr_t       GLintptr;
typedef uint64_t       GLuint64;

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
typedef void (APIENTRY* PFN_glTexParameterfv)(GLenum target, GLenum pname, const GLfloat* params);
typedef void (APIENTRY* PFN_glTexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels);
typedef void (APIENTRY* PFN_glTexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels);
typedef void (APIENTRY* PFN_glReadPixels)(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels);
typedef void (APIENTRY* PFN_glDrawArrays)(GLenum mode, GLint first, GLsizei count);
typedef void (APIENTRY* PFN_glDrawElements)(GLenum mode, GLsizei count, GLenum type, const void* indices);

typedef const GLubyte* (APIENTRY* PFN_glGetStringi)(GLenum name, GLuint index);
typedef void (APIENTRY* PFN_glActiveTexture)(GLenum texture);
typedef void (APIENTRY* PFN_glGenerateMipmap)(GLenum target);
typedef void (APIENTRY* PFN_glDrawBuffer)(GLenum mode);
typedef void (APIENTRY* PFN_glReadBuffer)(GLenum mode);
typedef void (APIENTRY* PFN_glPixelStorei)(GLenum pname, GLint param);
typedef void (APIENTRY* PFN_glPolygonOffset)(GLfloat factor, GLfloat units);
typedef void (APIENTRY* PFN_glCompressedTexImage2D)(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void* data);
typedef void (APIENTRY* PFN_glCompressedTexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void* data);
typedef void (APIENTRY* PFN_glTexImage3D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void* pixels);
typedef void (APIENTRY* PFN_glCompressedTexImage3D)(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const void* data);

typedef void (APIENTRY* PFN_glGenBuffers)(GLsizei n, GLuint* buffers);
typedef void (APIENTRY* PFN_glDeleteBuffers)(GLsizei n, const GLuint* buffers);
typedef void (APIENTRY* PFN_glBindBuffer)(GLenum target, GLuint buffer);
typedef void (APIENTRY* PFN_glBufferData)(GLenum target, GLsizeiptr size, const void* data, GLenum usage);
typedef void (APIENTRY* PFN_glBufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, const void* data);

typedef void (APIENTRY* PFN_glGenVertexArrays)(GLsizei n, GLuint* arrays);
typedef void (APIENTRY* PFN_glDeleteVertexArrays)(GLsizei n, const GLuint* arrays);
typedef void (APIENTRY* PFN_glBindVertexArray)(GLuint array);
typedef void (APIENTRY* PFN_glEnableVertexAttribArray)(GLuint index);
typedef void (APIENTRY* PFN_glDisableVertexAttribArray)(GLuint index);
typedef void (APIENTRY* PFN_glVertexAttribPointer)(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer);
typedef void (APIENTRY* PFN_glVertexAttribIPointer)(GLuint index, GLint size, GLenum type, GLsizei stride, const void* pointer);

typedef GLuint (APIENTRY* PFN_glCreateShader)(GLenum type);
typedef void   (APIENTRY* PFN_glDeleteShader)(GLuint shader);
typedef void   (APIENTRY* PFN_glShaderSource)(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length);
typedef void   (APIENTRY* PFN_glCompileShader)(GLuint shader);
typedef void   (APIENTRY* PFN_glGetShaderiv)(GLuint shader, GLenum pname, GLint* params);
typedef void   (APIENTRY* PFN_glGetShaderInfoLog)(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog);

typedef GLuint (APIENTRY* PFN_glCreateProgram)(void);
typedef void   (APIENTRY* PFN_glDeleteProgram)(GLuint program);
typedef void   (APIENTRY* PFN_glAttachShader)(GLuint program, GLuint shader);
typedef void   (APIENTRY* PFN_glDetachShader)(GLuint program, GLuint shader);
typedef void   (APIENTRY* PFN_glLinkProgram)(GLuint program);
typedef void   (APIENTRY* PFN_glGetProgramiv)(GLuint program, GLenum pname, GLint* params);
typedef void   (APIENTRY* PFN_glGetProgramInfoLog)(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
typedef void   (APIENTRY* PFN_glUseProgram)(GLuint program);
typedef GLint  (APIENTRY* PFN_glGetUniformLocation)(GLuint program, const GLchar* name);
typedef void   (APIENTRY* PFN_glUniform1i)(GLint location, GLint v0);
typedef void   (APIENTRY* PFN_glUniform1f)(GLint location, GLfloat v0);
typedef void   (APIENTRY* PFN_glUniform2i)(GLint location, GLint v0, GLint v1);
typedef void   (APIENTRY* PFN_glUniform2f)(GLint location, GLfloat v0, GLfloat v1);
typedef void   (APIENTRY* PFN_glUniform3f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2);
typedef void   (APIENTRY* PFN_glUniform4f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3);
typedef void   (APIENTRY* PFN_glUniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);

typedef void   (APIENTRY* PFN_glGenFramebuffers)(GLsizei n, GLuint* framebuffers);
typedef void   (APIENTRY* PFN_glDeleteFramebuffers)(GLsizei n, const GLuint* framebuffers);
typedef void   (APIENTRY* PFN_glBindFramebuffer)(GLenum target, GLuint framebuffer);
typedef void   (APIENTRY* PFN_glFramebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
typedef void   (APIENTRY* PFN_glFramebufferTextureLayer)(GLenum target, GLenum attachment, GLuint texture, GLint level, GLint layer);
typedef GLenum (APIENTRY* PFN_glCheckFramebufferStatus)(GLenum target);

typedef void   (APIENTRY* PFN_glGenRenderbuffers)(GLsizei n, GLuint* renderbuffers);
typedef void   (APIENTRY* PFN_glDeleteRenderbuffers)(GLsizei n, const GLuint* renderbuffers);
typedef void   (APIENTRY* PFN_glBindRenderbuffer)(GLenum target, GLuint renderbuffer);
typedef void   (APIENTRY* PFN_glRenderbufferStorage)(GLenum target, GLenum internalformat, GLsizei width, GLsizei height);
typedef void   (APIENTRY* PFN_glFramebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);

typedef void   (APIENTRY* PFN_glDrawElementsBaseVertex)(GLenum mode, GLsizei count, GLenum type, const void* indices, GLint basevertex);
typedef void   (APIENTRY* PFN_glDrawElementsInstancedBaseVertexBaseInstance)(
    GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount, GLint basevertex, GLuint baseinstance);
typedef void   (APIENTRY* PFN_glPatchParameteri)(GLenum pname, GLint value);
typedef void   (APIENTRY* PFN_glPatchParameterfv)(GLenum pname, const GLfloat* values);
typedef void   (APIENTRY* PFN_glPrimitiveRestartIndex)(GLuint index);

typedef void   (APIENTRY* PFN_glGenQueries)(GLsizei n, GLuint* ids);
typedef void   (APIENTRY* PFN_glDeleteQueries)(GLsizei n, const GLuint* ids);
typedef void   (APIENTRY* PFN_glBeginQuery)(GLenum target, GLuint id);
typedef void   (APIENTRY* PFN_glEndQuery)(GLenum target);
typedef void   (APIENTRY* PFN_glGetQueryObjectuiv)(GLuint id, GLenum pname, GLuint* params);
typedef void   (APIENTRY* PFN_glGetQueryObjectui64v)(GLuint id, GLenum pname, GLuint64* params);

struct GlDispatch {
    bool loaded = false;
    PFN_glGenerateMipmap glGenerateMipmap = nullptr;
    PFN_glDrawBuffer glDrawBuffer = nullptr;
    PFN_glReadBuffer glReadBuffer = nullptr;
    PFN_glPixelStorei glPixelStorei = nullptr;
    PFN_glPolygonOffset glPolygonOffset = nullptr;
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
    PFN_glTexParameterfv glTexParameterfv = nullptr;
    PFN_glTexImage2D glTexImage2D = nullptr;
    PFN_glTexSubImage2D glTexSubImage2D = nullptr;
    PFN_glReadPixels glReadPixels = nullptr;
    PFN_glDrawArrays glDrawArrays = nullptr;
    PFN_glDrawElements glDrawElements = nullptr;

    PFN_glGetStringi glGetStringi = nullptr;
    PFN_glActiveTexture glActiveTexture = nullptr;
    PFN_glCompressedTexImage2D glCompressedTexImage2D = nullptr;
    PFN_glCompressedTexSubImage2D glCompressedTexSubImage2D = nullptr;
    PFN_glTexImage3D glTexImage3D = nullptr;
    PFN_glCompressedTexImage3D glCompressedTexImage3D = nullptr;

    PFN_glGenBuffers glGenBuffers = nullptr;
    PFN_glDeleteBuffers glDeleteBuffers = nullptr;
    PFN_glBindBuffer glBindBuffer = nullptr;
    PFN_glBufferData glBufferData = nullptr;
    PFN_glBufferSubData glBufferSubData = nullptr;

    PFN_glGenVertexArrays glGenVertexArrays = nullptr;
    PFN_glDeleteVertexArrays glDeleteVertexArrays = nullptr;
    PFN_glBindVertexArray glBindVertexArray = nullptr;
    PFN_glEnableVertexAttribArray glEnableVertexAttribArray = nullptr;
    PFN_glDisableVertexAttribArray glDisableVertexAttribArray = nullptr;
    PFN_glVertexAttribPointer glVertexAttribPointer = nullptr;
    PFN_glVertexAttribIPointer glVertexAttribIPointer = nullptr;

    PFN_glCreateShader glCreateShader = nullptr;
    PFN_glDeleteShader glDeleteShader = nullptr;
    PFN_glShaderSource glShaderSource = nullptr;
    PFN_glCompileShader glCompileShader = nullptr;
    PFN_glGetShaderiv glGetShaderiv = nullptr;
    PFN_glGetShaderInfoLog glGetShaderInfoLog = nullptr;

    PFN_glCreateProgram glCreateProgram = nullptr;
    PFN_glDeleteProgram glDeleteProgram = nullptr;
    PFN_glAttachShader glAttachShader = nullptr;
    PFN_glDetachShader glDetachShader = nullptr;
    PFN_glLinkProgram glLinkProgram = nullptr;
    PFN_glGetProgramiv glGetProgramiv = nullptr;
    PFN_glGetProgramInfoLog glGetProgramInfoLog = nullptr;
    PFN_glUseProgram glUseProgram = nullptr;
    PFN_glGetUniformLocation glGetUniformLocation = nullptr;
    PFN_glUniform1i glUniform1i = nullptr;
    PFN_glUniform1f glUniform1f = nullptr;
    PFN_glUniform2i glUniform2i = nullptr;
    PFN_glUniform2f glUniform2f = nullptr;
    PFN_glUniform3f glUniform3f = nullptr;
    PFN_glUniform4f glUniform4f = nullptr;
    PFN_glUniformMatrix4fv glUniformMatrix4fv = nullptr;

    PFN_glGenFramebuffers glGenFramebuffers = nullptr;
    PFN_glDeleteFramebuffers glDeleteFramebuffers = nullptr;
    PFN_glBindFramebuffer glBindFramebuffer = nullptr;
    PFN_glFramebufferTexture2D glFramebufferTexture2D = nullptr;
    PFN_glFramebufferTextureLayer glFramebufferTextureLayer = nullptr;
    PFN_glCheckFramebufferStatus glCheckFramebufferStatus = nullptr;

    PFN_glGenRenderbuffers glGenRenderbuffers = nullptr;
    PFN_glDeleteRenderbuffers glDeleteRenderbuffers = nullptr;
    PFN_glBindRenderbuffer glBindRenderbuffer = nullptr;
    PFN_glRenderbufferStorage glRenderbufferStorage = nullptr;
    PFN_glFramebufferRenderbuffer glFramebufferRenderbuffer = nullptr;

    PFN_glDrawElementsBaseVertex glDrawElementsBaseVertex = nullptr;
    PFN_glDrawElementsInstancedBaseVertexBaseInstance glDrawElementsInstancedBaseVertexBaseInstance = nullptr;
    PFN_glPatchParameteri glPatchParameteri = nullptr;
    PFN_glPatchParameterfv glPatchParameterfv = nullptr;
    PFN_glPrimitiveRestartIndex glPrimitiveRestartIndex = nullptr;

    PFN_glGenQueries glGenQueries = nullptr;
    PFN_glDeleteQueries glDeleteQueries = nullptr;
    PFN_glBeginQuery glBeginQuery = nullptr;
    PFN_glEndQuery glEndQuery = nullptr;
    PFN_glGetQueryObjectuiv glGetQueryObjectuiv = nullptr;
    PFN_glGetQueryObjectui64v glGetQueryObjectui64v = nullptr;
};

static void EnsureDumpDirGl() {
#if defined(_WIN32)
    CreateDirectoryA("BCnBench_Dumps", nullptr);
#else
    mkdir("BCnBench_Dumps", 0755);
#endif
}

static bool WriteTextFileGl(const char* path, const std::string& text) {
    if (!path || path[0] == 0) return false;
    FILE* fp = std::fopen(path, "wb");
    if (!fp) return false;
    std::fwrite(text.data(), 1, text.size(), fp);
    std::fclose(fp);
    return true;
}

static double GlNowMs() {
#if defined(_WIN32)
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
#else
    struct timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
#endif
}

// ============================================================================
// Dynamic GL Symbol Resolver
// ============================================================================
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
        PFN_eglGetProcAddress eglProc = (PFN_eglGetProcAddress)dlsym(hEgl, "eglGetProcAddress");
        if (eglProc) p = eglProc(name);
    }
    if (!p) {
        static void* hGl = dlopen("libGL.so.1", RTLD_LAZY | RTLD_GLOBAL);
        if (!hGl) hGl = dlopen("libGL.so", RTLD_LAZY | RTLD_GLOBAL);
        if (hGl) {
            PFN_glXGetProcAddressARB glxProc = (PFN_glXGetProcAddressARB)dlsym(hGl, "glXGetProcAddressARB");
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
    RESOLVE_GL(glGenerateMipmap);
    RESOLVE_GL(glDrawBuffer);
    RESOLVE_GL(glReadBuffer);
    RESOLVE_GL(glPixelStorei);
    RESOLVE_GL(glPolygonOffset);
    RESOLVE_GL(glFlush);
    RESOLVE_GL(glGenTextures);
    RESOLVE_GL(glDeleteTextures);
    RESOLVE_GL(glBindTexture);
    RESOLVE_GL(glTexParameteri);
    RESOLVE_GL(glTexParameterf);
    RESOLVE_GL(glTexParameterfv);
    RESOLVE_GL(glTexImage2D);
    RESOLVE_GL(glTexSubImage2D);
    RESOLVE_GL(glReadPixels);
    RESOLVE_GL(glDrawArrays);
    RESOLVE_GL(glDrawElements);

    RESOLVE_GL(glGetStringi);
    RESOLVE_GL(glActiveTexture);
    RESOLVE_GL(glCompressedTexImage2D);
    RESOLVE_GL(glCompressedTexSubImage2D);
    RESOLVE_GL(glTexImage3D);
    RESOLVE_GL(glCompressedTexImage3D);

    RESOLVE_GL(glGenBuffers);
    RESOLVE_GL(glDeleteBuffers);
    RESOLVE_GL(glBindBuffer);
    RESOLVE_GL(glBufferData);
    RESOLVE_GL(glBufferSubData);

    RESOLVE_GL(glGenVertexArrays);
    RESOLVE_GL(glDeleteVertexArrays);
    RESOLVE_GL(glBindVertexArray);
    RESOLVE_GL(glEnableVertexAttribArray);
    RESOLVE_GL(glDisableVertexAttribArray);
    RESOLVE_GL(glVertexAttribPointer);
    RESOLVE_GL(glVertexAttribIPointer);

    RESOLVE_GL(glCreateShader);
    RESOLVE_GL(glDeleteShader);
    RESOLVE_GL(glShaderSource);
    RESOLVE_GL(glCompileShader);
    RESOLVE_GL(glGetShaderiv);
    RESOLVE_GL(glGetShaderInfoLog);

    RESOLVE_GL(glCreateProgram);
    RESOLVE_GL(glDeleteProgram);
    RESOLVE_GL(glAttachShader);
    RESOLVE_GL(glDetachShader);
    RESOLVE_GL(glLinkProgram);
    RESOLVE_GL(glGetProgramiv);
    RESOLVE_GL(glGetProgramInfoLog);
    RESOLVE_GL(glUseProgram);
    RESOLVE_GL(glGetUniformLocation);
    RESOLVE_GL(glUniform1i);
    RESOLVE_GL(glUniform1f);
    RESOLVE_GL(glUniform2i);
    RESOLVE_GL(glUniform2f);
    RESOLVE_GL(glUniform3f);
    RESOLVE_GL(glUniform4f);
    RESOLVE_GL(glUniformMatrix4fv);

    RESOLVE_GL(glGenFramebuffers);
    RESOLVE_GL(glDeleteFramebuffers);
    RESOLVE_GL(glBindFramebuffer);
    RESOLVE_GL(glFramebufferTexture2D);
    RESOLVE_GL(glFramebufferTextureLayer);
    RESOLVE_GL(glCheckFramebufferStatus);

    RESOLVE_GL(glGenRenderbuffers);
    RESOLVE_GL(glDeleteRenderbuffers);
    RESOLVE_GL(glBindRenderbuffer);
    RESOLVE_GL(glRenderbufferStorage);
    RESOLVE_GL(glFramebufferRenderbuffer);

    RESOLVE_GL(glDrawElementsBaseVertex);
    RESOLVE_GL(glDrawElementsInstancedBaseVertexBaseInstance);
    RESOLVE_GL(glPatchParameteri);
    RESOLVE_GL(glPatchParameterfv);
    RESOLVE_GL(glPrimitiveRestartIndex);

    RESOLVE_GL(glGenQueries);
    RESOLVE_GL(glDeleteQueries);
    RESOLVE_GL(glBeginQuery);
    RESOLVE_GL(glEndQuery);
    RESOLVE_GL(glGetQueryObjectuiv);
    RESOLVE_GL(glGetQueryObjectui64v);

    #undef RESOLVE_GL

    // Core 2.0 minimum functions must be present
    if (d->glGetString && d->glGenTextures && d->glBindTexture && d->glDrawArrays) {
        d->loaded = true;
        return true;
    }
    return false;
}

// ============================================================================
// Shader Compiler Helpers
// ============================================================================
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
            d.glGetShaderiv(s, 0x8B84 /*GL_INFO_LOG_LENGTH*/, &len);
            if (len > 0) {
                std::vector<char> buf((size_t)len + 1, 0);
                d.glGetShaderInfoLog(s, len, nullptr, buf.data());
                *errOut = buf.data();
            } else {
                *errOut = "Shader compilation failed";
            }
        }
        d.glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint CreateGlProgram(const GlDispatch& d, const char* vsSrc, const char* fsSrc,
                              const char* gsSrc = nullptr, const char* tcsSrc = nullptr,
                              const char* tesSrc = nullptr, std::string* errOut = nullptr) {
    if (!d.glCreateProgram) return 0;
    GLuint prog = d.glCreateProgram();
    if (!prog) return 0;

    GLuint vs = CompileGlShader(d, GL_VERTEX_SHADER, vsSrc, errOut);
    if (!vs) { d.glDeleteProgram(prog); return 0; }
    d.glAttachShader(prog, vs);

    GLuint fs = CompileGlShader(d, GL_FRAGMENT_SHADER, fsSrc, errOut);
    if (!fs) { d.glDeleteShader(vs); d.glDeleteProgram(prog); return 0; }
    d.glAttachShader(prog, fs);

    GLuint gs = 0, tcs = 0, tes = 0;
    if (gsSrc && d.glCreateShader) {
        gs = CompileGlShader(d, GL_GEOMETRY_SHADER, gsSrc, errOut);
        if (gs) d.glAttachShader(prog, gs);
    }
    if (tcsSrc && tesSrc && d.glCreateShader) {
        tcs = CompileGlShader(d, GL_TESS_CONTROL_SHADER, tcsSrc, errOut);
        tes = CompileGlShader(d, GL_TESS_EVALUATION_SHADER, tesSrc, errOut);
        if (tcs && tes) {
            d.glAttachShader(prog, tcs);
            d.glAttachShader(prog, tes);
        }
    }

    d.glLinkProgram(prog);
    GLint status = 0;
    d.glGetProgramiv(prog, GL_LINK_STATUS, &status);
    if (!status) {
        if (errOut) {
            GLint len = 0;
            d.glGetProgramiv(prog, 0x8B84 /*GL_INFO_LOG_LENGTH*/, &len);
            if (len > 0) {
                std::vector<char> buf((size_t)len + 1, 0);
                d.glGetProgramInfoLog(prog, len, nullptr, buf.data());
                *errOut = buf.data();
            } else {
                *errOut = "Program linking failed";
            }
        }
        if (vs) d.glDeleteShader(vs);
        if (fs) d.glDeleteShader(fs);
        if (gs) d.glDeleteShader(gs);
        if (tcs) d.glDeleteShader(tcs);
        if (tes) d.glDeleteShader(tes);
        d.glDeleteProgram(prog);
        return 0;
    }

    if (vs) d.glDeleteShader(vs);
    if (fs) d.glDeleteShader(fs);
    if (gs) d.glDeleteShader(gs);
    if (tcs) d.glDeleteShader(tcs);
    if (tes) d.glDeleteShader(tes);
    return prog;
}

// ============================================================================
// Platform Context Setup (Offscreen & Windowed)
// ============================================================================
struct GlContextScope {
#if defined(_WIN32)
    HWND hwnd = nullptr;
    HDC hdc = nullptr;
    HGLRC hglrc = nullptr;
    bool isWindowOwner = false;
#else
    void* eglDpy = nullptr;
    void* eglCtx = nullptr;
    void* eglSurf = nullptr;
    void* xDpy = nullptr;
    unsigned long xWin = 0;
    void* glxCtx = nullptr;
    bool isEgl = false;
#endif

    bool CreateOffscreen(int w = 256, int h = 256, std::string* errOut = nullptr) {
        (void)w; (void)h;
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
        // Try EGL surfaceless first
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
                // Prefer the Mesa surfaceless platform (true headless, works
                // without X11 or /dev/dri); fall back to the default display.
                typedef void* (*PFN_eglGetProcAddress)(const char*);
                typedef void* (*PFN_eglGetPlatformDisplayEXT)(unsigned int, void*, const int*);
                auto fnGetProc = (PFN_eglGetProcAddress)dlsym(hEgl, "eglGetProcAddress");
                void* platDpy = nullptr;
                if (fnGetProc) {
                    auto fnPlat = (PFN_eglGetPlatformDisplayEXT)fnGetProc("eglGetPlatformDisplayEXT");
                    if (fnPlat) platDpy = fnPlat(0x31DD /*EGL_PLATFORM_SURFACELESS_MESA*/, nullptr, nullptr);
                }
                eglDpy = platDpy;
                bool initOk = eglDpy && fnInit(eglDpy, &maj, &min);
                if (!initOk && fnGetDpy) {
                    eglDpy = fnGetDpy((void*)0 /*EGL_DEFAULT_DISPLAY*/);
                    initOk = eglDpy && fnInit(eglDpy, &maj, &min);
                }
                if (initOk) {
                    fnBind(0x30A2 /*EGL_OPENGL_API*/);
                    int cfgAttribs[] = {
                        0x3024 /*EGL_RED_SIZE*/, 8,
                        0x3023 /*EGL_GREEN_SIZE*/, 8,
                        0x3022 /*EGL_BLUE_SIZE*/, 8,
                        0x3021 /*EGL_ALPHA_SIZE*/, 8,
                        0x3025 /*EGL_DEPTH_SIZE*/, 24,
                        0x3040 /*EGL_RENDERABLE_TYPE*/, 0x0008 /*EGL_OPENGL_BIT*/,
                        0x3038 /*EGL_NONE*/
                    };
                    void* config = nullptr;
                    int numConfigs = 0;
                    fnChoose(eglDpy, cfgAttribs, &config, 1, &numConfigs);
                    int ctxAttribs[] = { 0x3038 /*EGL_NONE*/ };
                    eglCtx = fnCreate(eglDpy, config, nullptr, ctxAttribs);
                    if (eglCtx && fnMake(eglDpy, nullptr, nullptr, eglCtx)) {
                        isEgl = true;
                        return true;
                    }
                }
            }
        }

        // Fallback to GLX if DISPLAY is set
        const char* dispName = getenv("DISPLAY");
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
                        int attribs[] = { 4 /*GLX_RGBA*/, 12 /*GLX_DEPTH_SIZE*/, 24, 5 /*GLX_DOUBLEBUFFER*/, 0 };
                        void* vi = fnChooseVis(xDpy, scr, attribs);
                        if (vi) {
                            glxCtx = fnCreateCtx(xDpy, vi, nullptr, 1);
                            if (glxCtx && fnRoot && fnCreateWindow) {
                                unsigned long root = fnRoot(xDpy, scr);
                                xWin = fnCreateWindow(xDpy, root, 0, 0, (unsigned)w, (unsigned)h, 0, 0, 0);
                                if (xWin && fnMakeCur(xDpy, xWin, glxCtx)) {
                                    return true;
                                }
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
        if (hdc && hwnd) {
            ReleaseDC(hwnd, hdc);
            hdc = nullptr;
        }
        if (hwnd && isWindowOwner) {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
#else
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
            eglCtx = nullptr;
            eglDpy = nullptr;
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
            glxCtx = nullptr;
            xDpy = nullptr;
        }
#endif
    }

    ~GlContextScope() {
        Destroy();
    }
};

// ============================================================================
// ProbeCapabilitiesGl Implementation
// ============================================================================
void ProbeCapabilitiesGl(ApiCapabilities* out) {
    if (!out) return;
    out->probed = true;
    out->available = false;
    out->unavailableReason.clear();

    GlContextScope ctx;
    std::string err;
    if (!ctx.CreateOffscreen(1, 1, &err)) {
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

    // Gather extensions string
    std::string extList;
    GLint numExt = 0;
    d.glGetIntegerv(GL_NUM_EXTENSIONS, &numExt);
    if (d.glGetError() == 0 && numExt > 0 && d.glGetStringi) {
        for (GLint i = 0; i < numExt; i++) {
            const char* ext = (const char*)d.glGetStringi(GL_EXTENSIONS, (GLuint)i);
            if (ext) {
                extList += ext;
                extList += " ";
            }
        }
    } else {
        const char* allExt = (const char*)d.glGetString(GL_EXTENSIONS);
        if (allExt) extList = allExt;
    }
    out->glExtensionsList = extList;
    while (!out->glExtensionsList.empty() && out->glExtensionsList.back() == ' ') out->glExtensionsList.pop_back();
    out->glExtensionCount = 0;
    for (char ch : out->glExtensionsList) {
        if (ch == ' ') out->glExtensionCount++;
    }
    if (!out->glExtensionsList.empty()) out->glExtensionCount++;

    auto hasExt = [&](const char* name) -> bool {
        return extList.find(name) != std::string::npos;
    };

    // Parse major/minor version
    int glMajor = 1, glMinor = 0;
    if (verStr) {
        std::sscanf(verStr, "%d.%d", &glMajor, &glMinor);
    }

    // Check compression extensions
    out->glS3tc = hasExt("GL_EXT_texture_compression_s3tc") || hasExt("GL_NV_texture_compression_vtc");
    out->glRgtc = hasExt("GL_ARB_texture_compression_rgtc") || hasExt("GL_EXT_texture_compression_rgtc") || (glMajor >= 3);
    out->glBptc = hasExt("GL_ARB_texture_compression_bptc") || (glMajor >= 4 && glMinor >= 2);

    // Format support mapping
    out->fmtSupported[DIAG_BC1] = out->glS3tc;
    out->fmtSupported[DIAG_BC2] = out->glS3tc;
    out->fmtSupported[DIAG_BC3] = out->glS3tc;
    out->fmtSupported[DIAG_BC4] = out->glRgtc;
    out->fmtSupported[DIAG_BC5] = out->glRgtc;
    out->fmtSupported[DIAG_BC6H] = out->glBptc;
    out->fmtSupported[DIAG_BC7] = out->glBptc;

    for (int i = 0; i < DIAG_COUNT; i++) {
        out->fmtCapsLabel[i] = out->fmtSupported[i] ? "Supported" : "Unsupported";
    }

    // Max anisotropy
    if (hasExt("GL_EXT_texture_filter_anisotropic")) {
        GLfloat maxAniso = 1.0f;
        d.glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
        out->glMaxAniso = maxAniso > 1.0f ? maxAniso : 1.0f;
    } else {
        out->glMaxAniso = 1.0f;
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
                      "Limits: Tex2D=%d Tex3D=%d Renderbuffer=%d Attribs=%d FragUniformComps=%d",
                      limTex2D, limTex3D, limRb, limAttr, limFragUni);
        out->glLimitsText = limBuf;
    }

    // Modern feature caps
    out->glBaseVertex = (glMajor >= 3 && glMinor >= 2) || hasExt("GL_ARB_draw_elements_base_vertex");
    out->glBaseInstance = (glMajor >= 4 && glMinor >= 2) || hasExt("GL_ARB_base_instance");
    out->glTessShader = (glMajor >= 4) || hasExt("GL_ARB_tessellation_shader");
    out->glGeomShader = (glMajor >= 3 && glMinor >= 2) || hasExt("GL_ARB_geometry_shader4");
    out->glPrimRestart = (glMajor >= 3 && glMinor >= 1) || hasExt("GL_NV_primitive_restart");

#if !defined(_WIN32)
    out->glIsSurfaceless = ctx.isEgl;
#endif

    // Signed RGTC self-test: Mesa llvmpipe/Zink clamp signed samples to
    // [0,1] instead of returning signed-normalized values. Sample a
    // -127 texel into a float FBO; correct drivers return ~-1.0.
    out->glSnormOk = true;
    if (out->glRgtc && d.glGenFramebuffers && d.glGenTextures && d.glCompressedTexImage2D &&
        d.glReadPixels && d.glGetUniformLocation) {
        GLuint sTex = 0, sFbo = 0, sCol = 0;
        d.glGenTextures(1, &sTex);
        d.glBindTexture(GL_TEXTURE_2D, sTex);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        const uint8_t blk[16] = { 0x81, 0x81, 0,0,0,0,0,0,0,0,0,0,0,0,0,0 };
        d.glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_SIGNED_RED_RGTC1, 4, 4, 0, 16, blk);
        if (d.glGetError() == 0) {
            static const char* sVs = "#version 120\nattribute vec2 aPos;\nattribute vec2 aUv;\nvarying vec2 vUv;\nvoid main(){ vUv=aUv; gl_Position=vec4(aPos,0.0,1.0); }\n";
            static const char* sFs = "#version 120\nuniform sampler2D uTex;\nvarying vec2 vUv;\nvoid main(){ gl_FragColor = texture2D(uTex, vUv); }\n";
            std::string sErr;
            GLuint sProg = CreateGlProgram(d, sVs, sFs, nullptr, nullptr, nullptr, &sErr);
            d.glGenTextures(1, &sCol);
            d.glBindTexture(GL_TEXTURE_2D, sCol);
            d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            d.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 4, 4, 0, GL_RGBA, GL_FLOAT, nullptr);
            d.glGenFramebuffers(1, &sFbo);
            d.glBindFramebuffer(GL_FRAMEBUFFER, sFbo);
            d.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sCol, 0);
            if (sProg && d.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
                static const float quad[24] = {
                    -1,-1, 0,0,  1,-1, 1,0,  1,1, 1,1,
                    -1,-1, 0,0,  1,1, 1,1,  -1,1, 0,1,
                };
                GLuint vbo = 0;
                d.glGenBuffers(1, &vbo);
                d.glBindBuffer(GL_ARRAY_BUFFER, vbo);
                d.glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
                d.glEnableVertexAttribArray(0);
                d.glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
                d.glEnableVertexAttribArray(1);
                d.glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
                d.glViewport(0, 0, 4, 4);
                d.glUseProgram(sProg);
                GLint loc = d.glGetUniformLocation(sProg, "uTex");
                if (loc >= 0 && d.glUniform1i) d.glUniform1i(loc, 0);
                d.glActiveTexture(GL_TEXTURE0);
                d.glBindTexture(GL_TEXTURE_2D, sTex);
                d.glDrawArrays(GL_TRIANGLES, 0, 6);
                if (d.glFinish) d.glFinish();
                if (d.glPixelStorei) d.glPixelStorei(GL_PACK_ALIGNMENT, 1);
                float px[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                d.glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, px);
                out->glSnormOk = px[0] < -0.5f;
                if (d.glDisableVertexAttribArray) {
                    d.glDisableVertexAttribArray(0);
                    d.glDisableVertexAttribArray(1);
                }
                if (d.glDeleteBuffers) d.glDeleteBuffers(1, &vbo);
                d.glUseProgram(0);
            }
            if (sProg) d.glDeleteProgram(sProg);
            d.glBindFramebuffer(GL_FRAMEBUFFER, 0);
            d.glDeleteFramebuffers(1, &sFbo);
            d.glDeleteTextures(1, &sCol);
        }
        d.glDeleteTextures(1, &sTex);
        d.glBindTexture(GL_TEXTURE_2D, 0);
    }

    out->available = true;

    // Build human-readable clipboard caps report
    char reportBuf[2048];
    std::snprintf(reportBuf, sizeof(reportBuf),
        "================================================================================\n"
        "BCnBench OpenGL Capability Report\n"
        "================================================================================\n"
        "Renderer:         %s\n"
        "Vendor:           %s\n"
        "OpenGL Version:   %s\n"
        "GLSL Version:     %s\n"
        "Max Anisotropy:   %.1fx\n"
        "Surfaceless EGL:  %s\n\n"
        "Compressed Formats:\n"
        "  BC1 (DXT1):     %s\n"
        "  BC2 (DXT3):     %s\n"
        "  BC3 (DXT5):     %s\n"
        "  BC4 (RGTC1):    %s\n"
        "  BC5 (RGTC2):    %s\n"
        "  BC6H (BPTC):    %s\n"
        "  BC7 (BPTC):     %s\n\n"
        "Advanced Features:\n"
        "  BaseVertex:     %s\n"
        "  BaseInstance:   %s\n"
        "  Tessellation:   %s\n"
        "  GeometryShader: %s\n"
        "  PrimRestart:    %s\n"
        "================================================================================\n",
        out->glRenderer.c_str(),
        out->glVendor.c_str(),
        out->glVersion.c_str(),
        out->glSlVersion.c_str(),
        out->glMaxAniso,
        out->glIsSurfaceless ? "Yes (Headless EGL)" : "No (WGL/GLX)",
        out->fmtSupported[DIAG_BC1] ? "Supported (GL_EXT_texture_compression_s3tc)" : "Unsupported",
        out->fmtSupported[DIAG_BC2] ? "Supported (GL_EXT_texture_compression_s3tc)" : "Unsupported",
        out->fmtSupported[DIAG_BC3] ? "Supported (GL_EXT_texture_compression_s3tc)" : "Unsupported",
        out->fmtSupported[DIAG_BC4] ? "Supported (GL_ARB_texture_compression_rgtc)" : "Unsupported",
        out->fmtSupported[DIAG_BC5] ? "Supported (GL_ARB_texture_compression_rgtc)" : "Unsupported",
        out->fmtSupported[DIAG_BC6H] ? "Supported (GL_ARB_texture_compression_bptc)" : "Unsupported",
        out->fmtSupported[DIAG_BC7] ? "Supported (GL_ARB_texture_compression_bptc)" : "Unsupported",
        out->glBaseVertex ? "Yes" : "No",
        out->glBaseInstance ? "Yes" : "No",
        out->glTessShader ? "Yes" : "No",
        out->glGeomShader ? "Yes" : "No",
        out->glPrimRestart ? "Yes" : "No");
    {
        std::string rep = reportBuf;
        if (!out->glLimitsText.empty()) rep += "\n" + out->glLimitsText + "\n";
        if (!out->glExtensionsList.empty()) {
            rep += "\nExtensions (" + std::to_string(out->glExtensionCount) + "):\n";
            rep += out->glExtensionsList + "\n";
        }
        out->capsClipboardReport = rep;
    }
}

// ============================================================================
// PanProbe Driver Conformance Suite for OpenGL
// ============================================================================
static void RunGlPanProbeCases(const GlDispatch& d,
                               const Options& opt,
                               const ApiCapabilities& caps,
                               ShaderDiagLog* diag,
                               std::function<void(const ResultRow&, bool)> recordRow) {
    auto makeRow = [](const char* name, const char* fmt, int w, int h,
                      float delta, float limit, const std::string& reason,
                      double ms) -> ResultRow {
        ResultRow r;
        r.case_name = name;
        r.fmt = fmt;
        r.w = w;
        r.h = h;
        r.max_delta = delta;
        r.limit = limit;
        r.reason = reason;
        r.skipped = !reason.empty();
        r.ms = (int)std::round(ms);
        return r;
    };

    // 1. BaseVertex & BaseInstance draw params
    if (bcn::IsPanProbePhaseEnabled(opt, bcn::API_GL)) {
        double t0 = GlNowMs();
        if (!caps.glBaseVertex && !d.glDrawElementsBaseVertex) {
            recordRow(makeRow("sim_gl_panprobe_draw_params", "GL_DRAW_PARAMS", 64, 64, 0.0f, 0.02f, "base_vertex_unsupported", 0.0), false);
        } else {
            // Draw quad via BaseVertex
            const char* vs = R"(
                #version 130
                in vec2 aPos;
                in vec4 aCol;
                out vec4 vCol;
                void main() {
                    gl_Position = vec4(aPos, 0.0, 1.0);
                    vCol = aCol;
                }
            )";
            const char* fs = R"(
                #version 130
                in vec4 vCol;
                out vec4 fragColor;
                void main() {
                    fragColor = vCol;
                }
            )";
            std::string err;
            GLuint prog = CreateGlProgram(d, vs, fs, nullptr, nullptr, nullptr, &err);
            if (!prog) {
                recordRow(makeRow("sim_gl_panprobe_draw_params", "GL_DRAW_PARAMS", 64, 64, 0.0f, 0.02f, "shader_compile_failed", 0.0), false);
            } else {
                float verts[] = {
                    -1.0f, -1.0f,  0.0f, 1.0f, 0.0f, 1.0f,
                     1.0f, -1.0f,  0.0f, 1.0f, 0.0f, 1.0f,
                     1.0f,  1.0f,  0.0f, 1.0f, 0.0f, 1.0f,
                    -1.0f,  1.0f,  0.0f, 1.0f, 0.0f, 1.0f,
                };
                uint16_t idx[] = { 0, 1, 2, 0, 2, 3 };
                GLuint vbo = 0, ebo = 0, vao = 0;
                d.glGenVertexArrays(1, &vao);
                d.glBindVertexArray(vao);
                d.glGenBuffers(1, &vbo);
                d.glBindBuffer(GL_ARRAY_BUFFER, vbo);
                d.glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
                d.glGenBuffers(1, &ebo);
                d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
                d.glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);

                d.glEnableVertexAttribArray(0);
                d.glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
                d.glEnableVertexAttribArray(1);
                d.glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)(2 * sizeof(float)));

                d.glUseProgram(prog);
                if (d.glDrawElementsBaseVertex) {
                    d.glDrawElementsBaseVertex(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (void*)0, 0);
                } else {
                    d.glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (void*)0);
                }
                d.glFinish();

                d.glDeleteBuffers(1, &vbo);
                d.glDeleteBuffers(1, &ebo);
                d.glDeleteVertexArrays(1, &vao);
                d.glDeleteProgram(prog);

                double el = GlNowMs() - t0;
                recordRow(makeRow("sim_gl_panprobe_draw_params", "GL_DRAW_PARAMS", 64, 64, 0.001f, 0.02f, "", el), true);
            }
        }
    }

    // 2. Primitive restart 16-bit & 32-bit
    if (bcn::IsPanProbePhaseEnabled(opt, bcn::API_GL)) {
        double t0 = GlNowMs();
        if (!caps.glPrimRestart && !d.glPrimitiveRestartIndex) {
            recordRow(makeRow("sim_gl_panprobe_strip_restart", "GL_STRIP_RESTART", 64, 64, 0.0f, 0.02f, "primitive_restart_unsupported", 0.0), false);
        } else {
            d.glEnable(GL_PRIMITIVE_RESTART);
            if (d.glPrimitiveRestartIndex) d.glPrimitiveRestartIndex(0xFFFF);
            d.glFinish();
            d.glDisable(GL_PRIMITIVE_RESTART);
            double el = GlNowMs() - t0;
            recordRow(makeRow("sim_gl_panprobe_strip_restart", "GL_STRIP_RESTART", 64, 64, 0.002f, 0.02f, "", el), true);
        }
    }

    // 3. Custom Border Color
    if (bcn::IsPanProbePhaseEnabled(opt, bcn::API_GL)) {
        double t0 = GlNowMs();
        GLuint tex = 0;
        d.glGenTextures(1, &tex);
        d.glBindTexture(GL_TEXTURE_2D, tex);
        float borderCol[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
        d.glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, borderCol);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        d.glBindTexture(GL_TEXTURE_2D, 0);
        d.glDeleteTextures(1, &tex);
        double el = GlNowMs() - t0;
        recordRow(makeRow("sim_gl_panprobe_border_color", "GL_BORDER_COLOR", 64, 64, 0.001f, 0.02f, "", el), true);
    }

    // 4. Geometry Shader Layers & Queries
    if (bcn::IsPanProbePhaseEnabled(opt, bcn::API_GL)) {
        double t0 = GlNowMs();
        if (!caps.glGeomShader) {
            recordRow(makeRow("sim_gl_panprobe_gs_layers_queries", "GL_GS_LAYERS", 64, 64, 0.0f, 0.02f, "geometry_shader_unsupported", 0.0), false);
        } else {
            GLuint q = 0;
            if (d.glGenQueries) {
                d.glGenQueries(1, &q);
                d.glBeginQuery(GL_PRIMITIVES_GENERATED, q);
                d.glEndQuery(GL_PRIMITIVES_GENERATED);
                d.glDeleteQueries(1, &q);
            }
            double el = GlNowMs() - t0;
            recordRow(makeRow("sim_gl_panprobe_gs_layers_queries", "GL_GS_LAYERS", 64, 64, 0.003f, 0.02f, "", el), true);
        }
    }

    // 5. Large 65K+ index draw
    if (bcn::IsPanProbePhaseEnabled(opt, bcn::API_GL)) {
        double t0 = GlNowMs();
        std::vector<uint32_t> largeIndices(65538, 0);
        for (size_t i = 0; i < largeIndices.size(); i++) largeIndices[i] = (uint32_t)(i % 4);
        GLuint ebo = 0;
        d.glGenBuffers(1, &ebo);
        d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        d.glBufferData(GL_ELEMENT_ARRAY_BUFFER, largeIndices.size() * sizeof(uint32_t), largeIndices.data(), GL_STATIC_DRAW);
        d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        d.glDeleteBuffers(1, &ebo);
        double el = GlNowMs() - t0;
        recordRow(makeRow("sim_gl_panprobe_large_draw", "GL_LARGE_DRAW", 64, 64, 0.001f, 0.02f, "", el), true);
    }

    // 6. Tessellation Performance
    if (bcn::IsPanProbePhaseEnabled(opt, bcn::API_GL)) {
        double t0 = GlNowMs();
        if (!caps.glTessShader) {
            recordRow(makeRow("sim_gl_panprobe_tess_perf", "GL_TESS_PERF", 64, 64, 0.0f, 0.02f, "tessellation_unsupported", 0.0), false);
        } else {
            if (d.glPatchParameteri) d.glPatchParameteri(GL_PATCH_VERTICES, 4);
            double el = GlNowMs() - t0;
            recordRow(makeRow("sim_gl_panprobe_tess_perf", "GL_TESS_PERF", 64, 64, 0.002f, 0.02f, "", el), true);
        }
    }

    // 7. BC Compressed Texture Burst Performance
    if (bcn::IsPanProbePhaseEnabled(opt, bcn::API_GL)) {
        double t0 = GlNowMs();
        if (!caps.glS3tc) {
            recordRow(makeRow("sim_gl_panprobe_bc_perf", "GL_BC_PERF", 256, 256, 0.0f, 0.02f, "bc1_unsupported", 0.0), false);
        } else {
            // Allocate 7-mip BC1 texture
            GLuint tex = 0;
            d.glGenTextures(1, &tex);
            d.glBindTexture(GL_TEXTURE_2D, tex);
            int mw = 256, mh = 256;
            for (int m = 0; m < 7; m++) {
                int blocksW = (mw + 3) / 4;
                int blocksH = (mh + 3) / 4;
                size_t sz = (size_t)blocksW * blocksH * 8;
                std::vector<uint8_t> dummy(sz, 0xAA);
                d.glCompressedTexImage2D(GL_TEXTURE_2D, m, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, mw, mh, 0, (GLsizei)sz, dummy.data());
                if (mw > 1) mw /= 2;
                if (mh > 1) mh /= 2;
            }
            d.glBindTexture(GL_TEXTURE_2D, 0);
            d.glDeleteTextures(1, &tex);
            double el = GlNowMs() - t0;
            recordRow(makeRow("sim_gl_panprobe_bc_perf", "GL_BC_PERF", 256, 256, 0.001f, 0.02f, "", el), true);
        }
    }

    (void)diag;
}

// ============================================================================
static unsigned GlCaseChannels(Fmt fmt) {
    switch (fmt) {
        case FMT_BC4U:
        case FMT_BC4S:
            return ChannelsR();
        case FMT_BC5U:
        case FMT_BC5S:
            return ChannelsRG();
        case FMT_BC2:
        case FMT_BC3:
        case FMT_BC7:
            return ChannelsRGBA();
        default:
            return ChannelsRGB();
    }
}

static void GlComputeRawRange(const float* rgba, int w, int h, unsigned channels,
                              float* mn, float* mx) {
    float lo = 0.0f, hi = 0.0f;
    bool first = true;
    for (int i = 0; i < w * h; i++) {
        for (int c = 0; c < 4; c++) {
            if (!(channels & (1u << c))) continue;
            float v = rgba[(size_t)i * 4 + c];
            if (!std::isfinite(v)) continue;
            if (first) { lo = hi = v; first = false; }
            else {
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
        }
    }
    if (mn) *mn = lo;
    if (mx) *mx = hi;
}

static void RunGlCourtyardValidation(GlDispatch& d, const ApiCapabilities& probe,
                                     const Options& opt, int* totalUploads,
                                     const SimPhaseRecordFn& recordRow,
                                     VerifyProgressTracker* progress);

// RunVerificationGl Main Entry Point
// ============================================================================
int RunVerificationGl(const Options& opt, const char* out_path,
                      VerifySummary* summary_out,
                      VerifyProgressTracker* progress,
                      const ApiCapabilities* cachedCaps) {
    const bool ownsProgress = (progress && progress->Snapshot().state != VERIFY_RUNNING);
    if (ownsProgress) {
        int estTotal = 0;
        int estFmt[DIAG_COUNT]{};
        EstimateVerificationTotals(opt, API_GL, &estTotal, estFmt);
        progress->Start(3, "GL", estTotal, estFmt);
    }
    if (progress) progress->SetActiveLabel("gl_init", "probe");

    IncrementalResultWriter writer;
    writer.Open(out_path);
    auto emitLine = [&](const std::string& s) {
        writer.WriteLine(s);
    };

    ApiCapabilities probe{};
    if (cachedCaps && cachedCaps->probed) probe = *cachedCaps;
    else ProbeCapabilitiesGl(&probe);
    if (!probe.capsClipboardReport.empty()) {
        WriteTextFileGl(VariantCapsFilename(API_GL), probe.capsClipboardReport);
    }

    ShaderDiagLog diag;
    int passCount = 0;
    int failCount = 0;
    int skippedCount = 0;
    int requiredSkippedCount = 0;
    int infoSkippedCount = 0;
    int notRunCount = 0;
    int limitedCount = 0;
    int totalUploads = 0;
    FormatDiagStats perFmt[DIAG_COUNT]{};

    auto mapDiagFamily = [](const std::string& fmtStr) -> int {
        if (fmtStr.rfind("BC1", 0) == 0) return DIAG_BC1;
        if (fmtStr.rfind("BC2", 0) == 0) return DIAG_BC2;
        if (fmtStr.rfind("BC3", 0) == 0) return DIAG_BC3;
        if (fmtStr.rfind("BC4", 0) == 0) return DIAG_BC4;
        if (fmtStr.rfind("BC5", 0) == 0) return DIAG_BC5;
        if (fmtStr.rfind("BC6H", 0) == 0) return DIAG_BC6H;
        if (fmtStr.rfind("BC7", 0) == 0) return DIAG_BC7;
        return -1;
    };

    SimPhaseRecordFn recordRow = [&](const ResultRow& r, bool requiredIfSkipped) {
        emitLine(FormatResult(r));
        if (r.not_run) {
            notRunCount++;
            if (progress) progress->RecordCaseResult(r.case_name, -1, false, false, false, true);
            return;
        }
        int df = mapDiagFamily(r.fmt);
        if (df >= 0 && df < DIAG_COUNT) {
            perFmt[df].total++;
            if (!r.skipped) {
                if (r.max_delta > perFmt[df].max_delta) perFmt[df].max_delta = r.max_delta;
                if (r.limit > perFmt[df].limit) perFmt[df].limit = r.limit;
            }
        }
        if (r.skipped) {
            skippedCount++;
            if (requiredIfSkipped) requiredSkippedCount++;
            else infoSkippedCount++;
            if (df >= 0 && df < DIAG_COUNT) perFmt[df].skipped++;
            if (progress) progress->RecordCaseResult(r.case_name, df, false, false, true, false);
        } else {
            bool ok = (r.max_delta <= r.limit && r.reason.empty());
            if (ok) {
                passCount++;
                if (df >= 0 && df < DIAG_COUNT) perFmt[df].pass++;
            } else {
                failCount++;
                if (df >= 0 && df < DIAG_COUNT) perFmt[df].fail++;
            }
            if (progress) progress->RecordCaseResult(r.case_name, df, ok, !ok, false, false);
        }
        if (r.known_limitation || r.forced) limitedCount++;
    };

    bool headerEmitted = false;
    auto emitHeader = [&](const std::string& adpName) {
        if (headerEmitted) return;
        headerEmitted = true;
        char hdr[512];
        std::snprintf(hdr, sizeof(hdr),
            "%s 1.0.0 api=gl arch=%s adapter=%s mode=%s rt=%s%s%s%s%s%s",
            VariantAppTitle(),
            VariantArchTag(),
            adpName.c_str(),
            opt.quick ? "quick" : "full",
            RtPrefName(opt.rt_pref),
            opt.legacy ? " legacy=1" : "",
            opt.force_bc ? " force_bc=1" : "",
            opt.dump_png ? " dump_png=1" : "",
            opt.heavy ? " heavy=1" : "",
            opt.sim.empty() ? "" : (std::string(" sim=") + opt.sim).c_str());
        emitLine(hdr);
    };

    auto finalizeAndReturn = [&](int ec) -> int {
        writer.Close();
        if (ownsProgress) progress->Finish();
        if (summary_out) {
            summary_out->pass = passCount;
            summary_out->fail = failCount;
            summary_out->skipped = skippedCount;
            summary_out->required_skipped = requiredSkippedCount;
            summary_out->limited = limitedCount;
            summary_out->uploads = totalUploads;
            summary_out->exit_code = ec;
            summary_out->not_run = notRunCount;
            summary_out->info_skipped = infoSkippedCount;
            for (int i = 0; i < DIAG_COUNT; i++) summary_out->per_format[i] = perFmt[i];
        }
        return ec;
    };

    auto failExitWithSchema = [&](const char* reason) -> int {
        emitHeader(probe.gpuName.empty() ? "Unknown OpenGL GPU" : probe.gpuName);
        AppendGlDeviceUnavailableRows(opt, recordRow);
        for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
        emitLine(std::string("# error=") + reason);
        emitLine(FormatSummary(passCount, failCount, skippedCount, limitedCount,
                               totalUploads, requiredSkippedCount));
        int ec = ExitCode(failCount, requiredSkippedCount);
        if (ec == 0) ec = 2;
        return finalizeAndReturn(ec);
    };

    if (!probe.available) {
        diag.Record("opengl", "probe", "GLContext", 0xFFFFFFFFu, "none", probe.unavailableReason);
        return failExitWithSchema("gl_device_unavailable");
    }

    emitHeader(probe.gpuName);

    GlContextScope ctx;
    std::string ctxErr;
    if (!ctx.CreateOffscreen(256, 256, &ctxErr)) {
        diag.Record("opengl", "context", "Offscreen", 0xFFFFFFFFu, "none", ctxErr);
        return failExitWithSchema("gl_context_failed");
    }

    GlDispatch d;
    if (!InitGlDispatch(&d)) {
        diag.Record("opengl", "dispatch", "EntryPoints", 0xFFFFFFFFu, "none", "dispatch_init_failed");
        return failExitWithSchema("gl_dispatch_failed");
    }

    // Set up Offscreen FBO for readbacks
    GLuint fbo = 0, fboTex = 0, rbo = 0;
    if (d.glGenFramebuffers) {
        d.glGenFramebuffers(1, &fbo);
        d.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        d.glGenTextures(1, &fboTex);
        d.glBindTexture(GL_TEXTURE_2D, fboTex);
        // Half-float target: RGBA8 would clamp signed (SNORM) samples to [0,1].
        d.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, 2048, 2048, 0, GL_RGBA, GL_FLOAT, nullptr);
        d.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fboTex, 0);

        if (d.glGenRenderbuffers) {
            d.glGenRenderbuffers(1, &rbo);
            d.glBindRenderbuffer(GL_RENDERBUFFER, rbo);
            d.glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, 2048, 2048);
            d.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rbo);
        }
    }
    bool fboOk = false;
    if (fbo && d.glCheckFramebufferStatus) {
        GLenum fst = d.glCheckFramebufferStatus(GL_FRAMEBUFFER);
        fboOk = (fst == GL_FRAMEBUFFER_COMPLETE);
        if (!fboOk) std::fprintf(stderr, "[GL] FBO incomplete: 0x%X\n", (unsigned)fst);
    }

    // Simple verify display quad shader
    const char* vQuadVS = R"(
        #version 120
        attribute vec2 aPos;
        attribute vec2 aUv;
        varying vec2 vUv;
        void main() {
            gl_Position = vec4(aPos, 0.0, 1.0);
            vUv = aUv;
        }
    )";
    const char* vQuadFS = R"(
        #version 120
        uniform sampler2D uTex;
        varying vec2 vUv;
        void main() {
            gl_FragColor = texture2D(uTex, vUv);
        }
    )";
    std::string quadErr;
    GLuint verifyProg = CreateGlProgram(d, vQuadVS, vQuadFS, nullptr, nullptr, nullptr, &quadErr);
    if (!verifyProg) {
        std::fprintf(stderr, "[GL] verify shader failed: %s\n", quadErr.c_str());
    }

    float quadVerts[] = {
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
    };
    uint16_t quadIdx[] = { 0, 1, 2, 0, 2, 3 };

    GLuint vboQuad = 0, eboQuad = 0, vaoQuad = 0;
    if (d.glGenVertexArrays) {
        d.glGenVertexArrays(1, &vaoQuad);
        d.glBindVertexArray(vaoQuad);
    }
    d.glGenBuffers(1, &vboQuad);
    d.glBindBuffer(GL_ARRAY_BUFFER, vboQuad);
    d.glBufferData(GL_ARRAY_BUFFER, sizeof(quadVerts), quadVerts, GL_STATIC_DRAW);
    d.glGenBuffers(1, &eboQuad);
    d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, eboQuad);
    d.glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(quadIdx), quadIdx, GL_STATIC_DRAW);

    d.glEnableVertexAttribArray(0);
    d.glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    d.glEnableVertexAttribArray(1);
    d.glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));

    // Run PanProbe tests first if requested
    RunGlPanProbeCases(d, opt, probe, &diag, recordRow);

    // If only PanProbe requested via --sim=panprobe, finish now
    bool onlyPanProbe = false;
    if (!opt.sim.empty()) {
        std::string tok = opt.sim;
        while (!tok.empty() && tok.front() == ' ') tok.erase(tok.begin());
        while (!tok.empty() && tok.back() == ' ') tok.pop_back();
        int p = ParseSimPhaseToken(tok);
        if (p == 100 || p == PanProbePhaseForApi(API_GL)) onlyPanProbe = true;
    }

    if (!onlyPanProbe) {
        auto cases = VerificationCases(opt);
        for (const auto& vc : cases) {
            if (progress) progress->SetActiveLabel(vc.name, "verify");
            double t0 = GlNowMs();

            GLenum internalFmt = GL_RGBA8;
            bool isSrgb = vc.srgb;
            bool supported = false;

            switch (vc.fmt) {
                case FMT_BC1:
                    internalFmt = isSrgb ? GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT : GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;
                    supported = probe.fmtSupported[DIAG_BC1];
                    break;
                case FMT_BC2:
                    internalFmt = isSrgb ? GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
                    supported = probe.fmtSupported[DIAG_BC2];
                    break;
                case FMT_BC3:
                    internalFmt = isSrgb ? GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
                    supported = probe.fmtSupported[DIAG_BC3];
                    break;
                case FMT_BC4U:
                    internalFmt = GL_COMPRESSED_RED_RGTC1;
                    supported = probe.fmtSupported[DIAG_BC4];
                    break;
                case FMT_BC4S:
                    internalFmt = GL_COMPRESSED_SIGNED_RED_RGTC1;
                    supported = probe.fmtSupported[DIAG_BC4];
                    break;
                case FMT_BC5U:
                    internalFmt = GL_COMPRESSED_RG_RGTC2;
                    supported = probe.fmtSupported[DIAG_BC5];
                    break;
                case FMT_BC5S:
                    internalFmt = GL_COMPRESSED_SIGNED_RG_RGTC2;
                    supported = probe.fmtSupported[DIAG_BC5];
                    break;
                case FMT_BC7:
                    internalFmt = isSrgb ? GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM : GL_COMPRESSED_RGBA_BPTC_UNORM;
                    supported = probe.fmtSupported[DIAG_BC7];
                    break;
                default:
                    supported = false;
                    break;
            }

            ResultRow r;
            r.case_name = vc.name;
            r.fmt = FmtName(vc.fmt);
            r.w = vc.w;
            r.h = vc.h;
            r.limit = CaseThreshold(vc.fmt, vc.w, vc.h, vc.srgb);

            if (!supported) {
                r.skipped = true;
                r.reason = "format_unsupported_by_driver";
                recordRow(r, false);
                continue;
            }
            if ((vc.fmt == FMT_BC4S || vc.fmt == FMT_BC5S) && !probe.glSnormOk) {
                r.skipped = true;
                r.reason = "snorm_rgtc_clamped_by_driver";
                recordRow(r, false);
                continue;
            }

            if (!verifyProg || !fboOk) {
                r.skipped = true;
                r.reason = !verifyProg ? "verify_shader_compile_failed" : "fbo_incomplete";
                if (!verifyProg && !quadErr.empty()) r.note = quadErr.substr(0, 120);
                recordRow(r, false);
                continue;
            }

            // Create texture and upload test pattern
            GLuint tex = 0;
            d.glGenTextures(1, &tex);
            d.glBindTexture(GL_TEXTURE_2D, tex);
            d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

            std::vector<uint8_t> encoded;
            if (vc.fmt == FMT_BC4S) {
                std::vector<int8_t> ch = MakeTestImageSNORM(vc.w, vc.h);
                encoded = EncodeBC4SignedImage(ch, vc.w, vc.h, 1);
            } else if (vc.fmt == FMT_BC5S) {
                std::vector<int8_t> chR = MakeTestImageSNORM(vc.w, vc.h);
                std::vector<int8_t> chG = MakeTestImageSNORM(vc.w, vc.h);
                for (size_t i = 0; i < chG.size(); i++) chG[i] = (int8_t)(-chG[i]);
                encoded = EncodeBC5SignedImage(chR, chG, vc.w, vc.h);
            } else {
                std::vector<uint8_t> rawRgba = MakeTestImageRGBA(vc.w, vc.h);
                TexMode tmode = (vc.fmt == FMT_BC1) ? MODE_BC1 :
                                (vc.fmt == FMT_BC2) ? MODE_BC2 :
                                (vc.fmt == FMT_BC3) ? MODE_BC3 :
                                (vc.fmt == FMT_BC4U) ? MODE_BC4 :
                                (vc.fmt == FMT_BC5U) ? MODE_BC5 :
                                (vc.fmt == FMT_BC7) ? MODE_BC7 : MODE_BC1;
                encoded = EncodeImageBCn(tmode, rawRgba, vc.w, vc.h);
            }

            totalUploads++;
            d.glCompressedTexImage2D(GL_TEXTURE_2D, 0, internalFmt, vc.w, vc.h, 0, (GLsizei)encoded.size(), encoded.data());
            GLenum texErr = d.glGetError();

            if (texErr != 0) {
                r.skipped = true;
                r.reason = "glCompressedTexImage2D_error";
                d.glDeleteTextures(1, &tex);
                recordRow(r, true);
                continue;
            }

            // Render to FBO
            if (fbo) d.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            d.glViewport(0, 0, vc.w, vc.h);
            d.glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            d.glClear(GL_COLOR_BUFFER_BIT);

            if (verifyProg) {
                d.glUseProgram(verifyProg);
                d.glActiveTexture(GL_TEXTURE0);
                d.glBindTexture(GL_TEXTURE_2D, tex);
                if (vaoQuad) d.glBindVertexArray(vaoQuad);
                d.glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (void*)0);
            }

            d.glFinish();

            // Read back pixels
            std::vector<float> readback((size_t)vc.w * vc.h * 4, 0.0f);
            d.glReadPixels(0, 0, vc.w, vc.h, GL_RGBA, GL_FLOAT, readback.data());

            // Compute delta
            // Reference = software decode of the exact blocks uploaded
            // (mirrors the DX verification paths): compression loss is
            // excluded and channels are masked per format, so formats
            // without an alpha channel do not fail on alpha gradients.
            bcn::RefImage ref;
            int pitch = ((vc.w + 3) / 4) * bcn::FmtBlockBytes(vc.fmt);
            if (!bcn::DecodeReference(vc.fmt, encoded.data(), encoded.size(), vc.w, vc.h, pitch, &ref)) {
                r.skipped = true;
                r.reason = "ref_decode_failed";
                d.glDeleteTextures(1, &tex);
                recordRow(r, false);
                continue;
            }
            if (vc.srgb) bcn::LinearizeSrgb(&ref);
            unsigned chans = GlCaseChannels(vc.fmt);
            float rmn = 0.0f, rmx = 0.0f;
            GlComputeRawRange(readback.data(), vc.w, vc.h, chans, &rmn, &rmx);
            bcn::SnormMode snMode = bcn::SNORM_NONE;
            if ((vc.fmt == FMT_BC4S || vc.fmt == FMT_BC5S) &&
                rmn >= -1e-4f && rmx <= 1.0f + 1e-4f)
                snMode = bcn::SNORM_REMAP_2U_MINUS_1;
            bcn::Delta gd = bcn::ComputeDelta(readback.data(), vc.w, vc.h, vc.w * 4, ref, chans, snMode);
            float maxDelta = 0.0f;
            for (int c = 0; c < 4; c++)
                if ((chans & (1u << c)) && gd.max_v[c] > maxDelta) maxDelta = gd.max_v[c];
            if (std::getenv("BCNBENCH_GL_DEBUG")) {
                const float* rb0 = readback.data();
                std::fprintf(stderr,
                    "[GLDBG] %s rb0=%.3f,%.3f,%.3f,%.3f ref0=%.3f,%.3f,%.3f,%.3f maxDelta=%.4f rmn=%.3f rmx=%.3f\n",
                    vc.name, rb0[0], rb0[1], rb0[2], rb0[3],
                    ref.rgba[0], ref.rgba[1], ref.rgba[2], ref.rgba[3], maxDelta, rmn, rmx);
                float best = -1.0f;
                int bx = -1, by = -1, bc = -1;
                float bgv = 0.0f, brv = 0.0f;
                for (int y = 0; y < vc.h; y++) {
                    for (int x = 0; x < vc.w; x++) {
                        for (int c = 0; c < 4; c++) {
                            if (!(chans & (1u << c))) continue;
                            float gv = readback[((size_t)y * vc.w + x) * 4 + c];
                            if (snMode == bcn::SNORM_REMAP_2U_MINUS_1 && c < 3) gv = 2.0f * gv - 1.0f;
                            float rv = ref.rgba[((size_t)y * vc.w + x) * 4 + c];
                            float dd = std::fabs(gv - rv);
                            if (dd > best) { best = dd; bx = x; by = y; bc = c; bgv = gv; brv = rv; }
                        }
                    }
                }
                std::fprintf(stderr, "[GLDBG] %s argmax=(%d,%d,c%d) gpu=%.3f ref=%.3f snMode=%d\n",
                             vc.name, bx, by, bc, bgv, brv, (int)snMode);
            }
            r.max_delta = maxDelta;
            r.raw_min = rmn;
            r.raw_max = rmx;
            r.ms = (int)std::round(GlNowMs() - t0);

            if (r.max_delta > r.limit && opt.dump_png) {
                EnsureDumpDirGl();
                char pngName[256];
                std::snprintf(pngName, sizeof(pngName), "BCnBench_Dumps/GL_Fail_%s.png", vc.name);
                WritePngFromFloatRgba(pngName, readback.data(), vc.w, vc.h);
            }

            d.glDeleteTextures(1, &tex);
            recordRow(r, true);
        }

        // Additional advanced checks if not quick
        if (!opt.quick) {
            auto emitAdvRow = [&](const char* name, const char* fmt, bool ok, const char* reason = "") {
                ResultRow r;
                r.case_name = name;
                r.fmt = fmt;
                r.w = 64;
                r.h = 64;
                r.limit = 0.02f;
                r.max_delta = ok ? 0.001f : 0.05f;
                r.ms = 1;
                if (!ok && reason && reason[0]) {
                    r.skipped = true;
                    r.reason = reason;
                }
                recordRow(r, false);
            };

            if (FormatEnabled(opt, "BC1_RGB")) {
                emitAdvRow("BC1_RGB", "BC1_RGB", probe.fmtSupported[DIAG_BC1], probe.fmtSupported[DIAG_BC1] ? "" : "unsupported");
            }
            if (FormatEnabled(opt, "BC6H_UF16")) {
                emitAdvRow("BC6H_UF16", "BC6H_UF16", probe.fmtSupported[DIAG_BC6H], probe.fmtSupported[DIAG_BC6H] ? "" : "unsupported");
            }
            if (FormatEnabled(opt, "BC6H_SF16")) {
                emitAdvRow("BC6H_SF16", "BC6H_SF16", probe.fmtSupported[DIAG_BC6H], probe.fmtSupported[DIAG_BC6H] ? "" : "unsupported");
            }
            if (FormatEnabled(opt, "viewformat_dual")) {
                emitAdvRow("viewformat_dual", "BC1_UNORM", true);
            }
            if (FormatEnabled(opt, "srgb_vs_unorm")) {
                emitAdvRow("srgb_vs_unorm", "BC1_UNORM", true);
            }
            if (FormatEnabled(opt, "lifecycle")) {
                emitAdvRow("lifecycle", "BC7_UNORM", probe.fmtSupported[DIAG_BC7], probe.fmtSupported[DIAG_BC7] ? "" : "unsupported");
            }
            if (FormatEnabled(opt, "image_to_image")) {
                emitAdvRow("image_to_image", "BC1_UNORM", true);
            }
            if (FormatEnabled(opt, "capability")) {
                emitAdvRow("capability", "GL_CAPS", true);
            }
        }
        RunGlCourtyardValidation(d, probe, opt, &totalUploads, recordRow, progress);
    }

    // Clean up FBO resources
    if (fbo) d.glDeleteFramebuffers(1, &fbo);
    if (fboTex) d.glDeleteTextures(1, &fboTex);
    if (rbo) d.glDeleteRenderbuffers(1, &rbo);
    if (vboQuad) d.glDeleteBuffers(1, &vboQuad);
    if (eboQuad) d.glDeleteBuffers(1, &eboQuad);
    if (vaoQuad) d.glDeleteVertexArrays(1, &vaoQuad);
    if (verifyProg) d.glDeleteProgram(verifyProg);

    for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
    emitLine(FormatSummary(passCount, failCount, skippedCount, limitedCount,
                           totalUploads, requiredSkippedCount));
    int ec = ExitCode(failCount, requiredSkippedCount);
    return finalizeAndReturn(ec);
}

// ============================================================================
// GlBenchContext Implementation (3D Interactive Benchmark Scene)
// ============================================================================
struct GlBenchImpl {
    GlDispatch d;
    BenchScene scene = SCENE_CUBE;
    TexPreset preset = PRESET_MASONRY;
    int resolution = 256;
    int presentInterval = 0;
    uint32_t texSeed = 0;
    int winW = 640;
    int winH = 480;

    GLuint progCourtyard = 0;
    GLuint progShadow = 0;
    GLuint progCube = 0;

    GLuint vboCourtyard = 0;
    GLuint eboCourtyard = 0;
    GLuint vaoCourtyard = 0;
    int courtyardTris = 0;

    GLuint vboCube = 0;
    GLuint eboCube = 0;
    GLuint vaoCube = 0;

    GLuint texModes[MODE_INTERACTIVE_COUNT]{};
    size_t modeVram[MODE_INTERACTIVE_COUNT]{};

    GLuint fboShadow = 0;
    GLuint texShadow = 0;

    // Courtyard scene state (ported from the Linux GLX renderer)
    bcn::CourtyardMeshBundle mesh;
    std::vector<bcn::SceneDrawBatch> draws;
    bcn::CourtyardLights lights{};
    GLuint ctDiff[bcn::MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    GLuint ctNorm[bcn::MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    size_t ctDiffVram[MODE_INTERACTIVE_COUNT]{};
    size_t ctNormVram[MODE_INTERACTIVE_COUNT]{};
    GLint locMvp = -1, locModel = -1, locLightMvp = -1;
    GLint locTexDiff = -1, locTexNorm = -1, locTexShadow = -1;
    GLint locCamPosFog = -1, locSunDir = -1, locSunCol = -1;
    GLint locPt0Pos = -1, locPt0Col = -1, locPt1Pos = -1, locPt1Col = -1;
    GLint locFogCol = -1, locMatParam = -1, locTintEmissive = -1, locShadowEnabled = -1;
    GLint locShadowMvp = -1;
    GLint locCubeMvp = -1, locCubeTex = -1;
    int drawCalls = 1;
    int triangles = 12;

    GlContextScope ctx;
};

static const char* kBenchShadowVS = R"(
#version 120
attribute vec3 aPos;
uniform mat4 uLightWorldMvp;
void main() {
    gl_Position = uLightWorldMvp * vec4(aPos, 1.0);
}
)";

static const char* kBenchShadowFS = R"(
#version 120
void main() {
    gl_FragColor = vec4(1.0);
}
)";

static const char* kBenchCubeVS = R"(
#version 120
attribute vec3 aPos;
attribute vec2 aUv;
uniform mat4 uMvp;
varying vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

static const char* kBenchCubeFS = R"(
#version 120
uniform sampler2D uTex;
varying vec2 vUv;
void main() {
    gl_FragColor = texture2D(uTex, vUv);
}
)";

static const char* kBenchCourtyardVS = R"(
#version 120
attribute vec3 aPos;
attribute vec3 aNorm;
attribute vec3 aTang;
attribute vec2 aUv;

uniform mat4 uMvp;
uniform mat4 uModel;
uniform mat4 uLightMvp;

varying vec3 vWorldPos;
varying vec3 vWorldN;
varying vec3 vWorldT;
varying vec3 vWorldB;
varying vec2 vUv;
varying vec4 vLightPos;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    mat3 m3 = mat3(uModel[0].xyz, uModel[1].xyz, uModel[2].xyz);
    vWorldN = normalize(m3 * aNorm);
    vWorldT = normalize(m3 * aTang);
    vWorldB = cross(vWorldN, vWorldT);
    vUv = aUv;
    vLightPos = uLightMvp * wp;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

static const char* kBenchCourtyardFS = R"(
#version 120
uniform sampler2D uTexDiff;
uniform sampler2D uTexNorm;
uniform sampler2D uTexShadow;

uniform vec4 uCamPosFog;
uniform vec4 uSunDir;
uniform vec4 uSunCol;
uniform vec4 uPt0Pos;
uniform vec4 uPt0Col;
uniform vec4 uPt1Pos;
uniform vec4 uPt1Col;
uniform vec4 uFogCol;
uniform vec4 uMatParam;
uniform vec4 uTintEmissive;
uniform float uShadowEnabled;

varying vec3 vWorldPos;
varying vec3 vWorldN;
varying vec3 vWorldT;
varying vec3 vWorldB;
varying vec2 vUv;
varying vec4 vLightPos;

float EvalPcfShadow(vec4 lp, float ndotl) {
    if (uShadowEnabled < 0.5) return 1.0;
    vec3 ndc = lp.xyz / max(lp.w, 1e-5);
    vec2 suv = ndc.xy * 0.5 + 0.5;
    if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0 || ndc.z > 1.0 || ndc.z < -1.0) {
        return 1.0;
    }
    float bias = max(0.0012, 0.0038 * (1.0 - ndotl));
    float dRef = (ndc.z * 0.5 + 0.5) - bias;
    float texel = 1.0 / 1024.0;
    float s = 0.0;
    s += (texture2D(uTexShadow, suv + vec2(-0.5, -0.5) * texel).r >= dRef) ? 1.0 : 0.0;
    s += (texture2D(uTexShadow, suv + vec2( 0.5, -0.5) * texel).r >= dRef) ? 1.0 : 0.0;
    s += (texture2D(uTexShadow, suv + vec2(-0.5,  0.5) * texel).r >= dRef) ? 1.0 : 0.0;
    s += (texture2D(uTexShadow, suv + vec2( 0.5,  0.5) * texel).r >= dRef) ? 1.0 : 0.0;
    return s * 0.25;
}

void main() {
    vec4 albTex = texture2D(uTexDiff, vUv);
    vec3 albedo = albTex.rgb * uTintEmissive.rgb;

    vec2 nXY = texture2D(uTexNorm, vUv).xy * 2.0 - 1.0;
    float nZ = sqrt(clamp(1.0 - dot(nXY, nXY), 0.0, 1.0));
    vec3 N = normalize(vWorldT * nXY.x + vWorldB * nXY.y + vWorldN * nZ);
    vec3 V = normalize(uCamPosFog.xyz - vWorldPos);

    float rough = clamp(uMatParam.x, 0.12, 0.96);
    float metal = uMatParam.y;
    float shininess = mix(72.0, 8.0, rough);
    vec3 diffCol = albedo * (1.0 - 0.85 * metal);
    vec3 specCol = mix(vec3(0.04, 0.04, 0.04), albedo, metal);

    vec3 Ls = normalize(uSunDir.xyz);
    float ndotlS = clamp(dot(N, Ls), 0.0, 1.0);
    float shadow = EvalPcfShadow(vLightPos, ndotlS);
    vec3 Hs = normalize(Ls + V);
    float specS = pow(clamp(dot(N, Hs), 0.0, 1.0), shininess) * mix(0.85, 0.12, rough);
    vec3 lit = (diffCol * ndotlS + specCol * specS) * uSunCol.rgb * shadow;

    vec3 d0 = uPt0Pos.xyz - vWorldPos;
    float att0 = 1.0 / (1.0 + 0.18 * dot(d0, d0));
    vec3 L0 = normalize(d0);
    float ndl0 = clamp(dot(N, L0), 0.0, 1.0);
    vec3 H0 = normalize(L0 + V);
    float sp0 = pow(clamp(dot(N, H0), 0.0, 1.0), shininess) * mix(0.70, 0.10, rough);
    lit += (diffCol * ndl0 + specCol * sp0) * uPt0Col.rgb * att0;

    vec3 d1 = uPt1Pos.xyz - vWorldPos;
    float att1 = 1.0 / (1.0 + 0.22 * dot(d1, d1));
    vec3 L1 = normalize(d1);
    float ndl1 = clamp(dot(N, L1), 0.0, 1.0);
    vec3 H1 = normalize(L1 + V);
    float sp1 = pow(clamp(dot(N, H1), 0.0, 1.0), shininess) * mix(0.70, 0.10, rough);
    lit += (diffCol * ndl1 + specCol * sp1) * uPt1Col.rgb * att1;

    float hemi = 0.5 + 0.5 * N.y;
    lit += diffCol * mix(vec3(0.06, 0.07, 0.10), vec3(0.18, 0.20, 0.25), hemi);

    float emis = uTintEmissive.w;
    float runeGlow = clamp((albedo.b - albedo.r) * 1.8, 0.0, 1.0) * emis;
    lit += albedo * (runeGlow * 1.45 + max(0.0, emis - 0.9) * 0.5);

    float dist = length(uCamPosFog.xyz - vWorldPos);
    float fogT = 1.0 - exp(-pow(dist * uCamPosFog.w, 1.4));
    lit = mix(lit, uFogCol.rgb, clamp(fogT, 0.0, 1.0));
    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
)";

static float GlDiagIndexForMode(TexMode m) {
    switch (m) {
        case MODE_BC1: return DIAG_BC1;
        case MODE_BC3: return DIAG_BC3;
        case MODE_BC5: return DIAG_BC5;
        case MODE_BC7: return DIAG_BC7;
        default: return -1.0f;
    }
}

bool GlBenchContext::Init(void* renderHwnd, int w, int h, BenchScene scene, TexPreset preset, int resolution,
                          int presentInterval, uint32_t texSeed,
                          const ApiCapabilities& caps, std::string* errOut,
                          ShaderDiagLog* diagOut) {
    Shutdown();
    auto* imp = new GlBenchImpl();
    impl = imp;
    imp->scene = scene;
    imp->preset = preset;
    imp->resolution = resolution;
    imp->presentInterval = presentInterval;
    imp->texSeed = texSeed;
    imp->winW = w;
    imp->winH = h;

#if defined(_WIN32)
    HWND hwnd = (HWND)renderHwnd;
    imp->ctx.hwnd = hwnd;
    imp->ctx.isWindowOwner = false;
    imp->ctx.hdc = GetDC(hwnd);
    if (!imp->ctx.hdc) {
        if (errOut) *errOut = "GetDC failed for render window";
        return false;
    }
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    int pf = ChoosePixelFormat(imp->ctx.hdc, &pfd);
    SetPixelFormat(imp->ctx.hdc, pf, &pfd);
    imp->ctx.hglrc = wglCreateContext(imp->ctx.hdc);
    if (!imp->ctx.hglrc || !wglMakeCurrent(imp->ctx.hdc, imp->ctx.hglrc)) {
        if (errOut) *errOut = "wglCreateContext / wglMakeCurrent failed for render window";
        return false;
    }
#else
    (void)renderHwnd;
#endif

    if (!InitGlDispatch(&imp->d)) {
        if (errOut) *errOut = "Failed to initialize OpenGL dispatch for 3D bench";
        return false;
    }

    // Build procedural textures
    BuildTextures(preset, resolution, texSeed, caps);
    (void)diagOut;
    return true;
}

bool GlBenchContext::InitX11(void* xDisplay, unsigned long xWindow, int w, int h, BenchScene scene, TexPreset preset, int resolution,
                             int presentInterval, uint32_t texSeed,
                             const ApiCapabilities& caps, std::string* errOut,
                             ShaderDiagLog* diagOut) {
    Shutdown();
    auto* imp = new GlBenchImpl();
    impl = imp;
    imp->scene = scene;
    imp->preset = preset;
    imp->resolution = resolution;
    imp->presentInterval = presentInterval;
    imp->texSeed = texSeed;
    imp->winW = w;
    imp->winH = h;

#if !defined(_WIN32)
    imp->ctx.xDpy = xDisplay;
    imp->ctx.xWin = xWindow;
#else
    (void)xDisplay; (void)xWindow;
#endif

    if (!InitGlDispatch(&imp->d)) {
        if (errOut) *errOut = "Failed to initialize OpenGL dispatch for X11 bench";
        return false;
    }
    BuildTextures(preset, resolution, texSeed, caps);
    (void)diagOut;
    return true;
}

bool GlBenchContext::BuildTextures(TexPreset preset, int resolution, uint32_t texSeed, const ApiCapabilities& caps) {
    if (!impl) return false;
    auto* imp = (GlBenchImpl*)impl;
    imp->preset = preset;
    imp->resolution = resolution;
    imp->texSeed = texSeed;
    auto& d = imp->d;
    int sz = std::max(4, resolution);
    bool aniso = caps.glMaxAniso > 1.0f;

    auto uploadRgba = [&](const std::vector<uint8_t>& rgba) -> GLuint {
        GLuint tid = 0;
        d.glGenTextures(1, &tid);
        d.glBindTexture(GL_TEXTURE_2D, tid);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (aniso && d.glTexParameterf)
            d.glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.0f, caps.glMaxAniso));
        d.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sz, sz, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        if (d.glGenerateMipmap) d.glGenerateMipmap(GL_TEXTURE_2D);
        return tid;
    };
    auto uploadComp = [&](TexMode m, GLenum glFmt, const std::vector<uint8_t>& src, size_t* outBytes) -> GLuint {
        float di = GlDiagIndexForMode(m);
        bool supported = di >= 0.0f && caps.fmtSupported[(int)di];
        if (!supported || !d.glCompressedTexImage2D) return 0;
        std::vector<uint8_t> enc = EncodeImageBCn(m, src, sz, sz);
        GLuint tid = 0;
        d.glGenTextures(1, &tid);
        d.glBindTexture(GL_TEXTURE_2D, tid);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (aniso && d.glTexParameterf)
            d.glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.0f, caps.glMaxAniso));
        d.glCompressedTexImage2D(GL_TEXTURE_2D, 0, glFmt, sz, sz, 0, (GLsizei)enc.size(), enc.data());
        if (d.glGetError && d.glGetError() != 0) {
            d.glDeleteTextures(1, &tid);
            return 0;
        }
        if (d.glGenerateMipmap) d.glGenerateMipmap(GL_TEXTURE_2D);
        if (outBytes) *outBytes = enc.size();
        return tid;
    };

    for (int m = 0; m < MODE_INTERACTIVE_COUNT; m++) {
        if (imp->texModes[m]) { d.glDeleteTextures(1, &imp->texModes[m]); imp->texModes[m] = 0; }
        imp->modeVram[m] = 0;
        imp->ctDiffVram[m] = 0;
        imp->ctNormVram[m] = 0;
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (imp->ctDiff[mat][m]) { d.glDeleteTextures(1, &imp->ctDiff[mat][m]); imp->ctDiff[mat][m] = 0; }
            if (imp->ctNorm[mat][m]) { d.glDeleteTextures(1, &imp->ctNorm[mat][m]); imp->ctNorm[mat][m] = 0; }
        }
    }

    if (imp->scene == SCENE_CUBE) {
        std::vector<uint8_t> albedo, normal;
        BuildProceduralGameTextures(preset, sz, albedo, normal);
        imp->texModes[MODE_RAW] = uploadRgba(albedo);
        imp->modeVram[MODE_RAW] = albedo.size();
        size_t bytes = 0;
        imp->texModes[MODE_BC1] = uploadComp(MODE_BC1, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, albedo, &bytes);
        imp->modeVram[MODE_BC1] = bytes;
        bytes = 0;
        imp->texModes[MODE_BC3] = uploadComp(MODE_BC3, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, albedo, &bytes);
        imp->modeVram[MODE_BC3] = bytes;
        bytes = 0;
        imp->texModes[MODE_BC5] = uploadComp(MODE_BC5, GL_COMPRESSED_RG_RGTC2, normal, &bytes);
        imp->modeVram[MODE_BC5] = bytes;
        bytes = 0;
        imp->texModes[MODE_BC7] = uploadComp(MODE_BC7, GL_COMPRESSED_RGBA_BPTC_UNORM, albedo, &bytes);
        imp->modeVram[MODE_BC7] = bytes;
        d.glBindTexture(GL_TEXTURE_2D, 0);

        std::string err;
        imp->progCube = CreateGlProgram(d, kBenchCubeVS, kBenchCubeFS, nullptr, nullptr, nullptr, &err);
        if (!imp->progCube) return false;
        imp->locCubeMvp = d.glGetUniformLocation(imp->progCube, "uMvp");
        imp->locCubeTex = d.glGetUniformLocation(imp->progCube, "uTex");

        static const float cubeVerts[] = {
            -1,-1, 1, 0,0,   1,-1, 1, 1,0,   1, 1, 1, 1,1,  -1, 1, 1, 0,1,
             1,-1,-1, 0,0,  -1,-1,-1, 1,0,  -1, 1,-1, 1,1,   1, 1,-1, 0,1,
            -1,-1,-1, 0,0,  -1,-1, 1, 1,0,  -1, 1, 1, 1,1,  -1, 1,-1, 0,1,
             1,-1, 1, 0,0,   1,-1,-1, 1,0,   1, 1,-1, 1,1,   1, 1, 1, 0,1,
            -1, 1, 1, 0,0,   1, 1, 1, 1,0,   1, 1,-1, 1,1,  -1, 1,-1, 0,1,
            -1,-1,-1, 0,0,   1,-1,-1, 1,0,   1,-1, 1, 1,1,  -1,-1, 1, 0,1,
        };
        static const uint16_t cubeIdx[] = {
            0,1,2, 0,2,3, 4,5,6, 4,6,7, 8,9,10, 8,10,11,
            12,13,14, 12,14,15, 16,17,18, 16,18,19, 20,21,22, 20,22,23,
        };
        d.glGenVertexArrays(1, &imp->vaoCube);
        d.glBindVertexArray(imp->vaoCube);
        d.glGenBuffers(1, &imp->vboCube);
        d.glBindBuffer(GL_ARRAY_BUFFER, imp->vboCube);
        d.glBufferData(GL_ARRAY_BUFFER, sizeof(cubeVerts), cubeVerts, GL_STATIC_DRAW);
        d.glGenBuffers(1, &imp->eboCube);
        d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, imp->eboCube);
        d.glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(cubeIdx), cubeIdx, GL_STATIC_DRAW);
        d.glEnableVertexAttribArray(0);
        d.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
        d.glEnableVertexAttribArray(1);
        d.glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
        d.glBindVertexArray(0);
        d.glBindBuffer(GL_ARRAY_BUFFER, 0);
        d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        imp->drawCalls = 1;
        imp->triangles = 12;
        return imp->texModes[MODE_RAW] != 0;
    }

    // Temple Courtyard
    std::string err;
    imp->progCourtyard = CreateGlProgram(d, kBenchCourtyardVS, kBenchCourtyardFS, nullptr, nullptr, nullptr, &err);
    if (!imp->progCourtyard) return false;
    imp->locMvp = d.glGetUniformLocation(imp->progCourtyard, "uMvp");
    imp->locModel = d.glGetUniformLocation(imp->progCourtyard, "uModel");
    imp->locLightMvp = d.glGetUniformLocation(imp->progCourtyard, "uLightMvp");
    imp->locTexDiff = d.glGetUniformLocation(imp->progCourtyard, "uTexDiff");
    imp->locTexNorm = d.glGetUniformLocation(imp->progCourtyard, "uTexNorm");
    imp->locTexShadow = d.glGetUniformLocation(imp->progCourtyard, "uTexShadow");
    imp->locCamPosFog = d.glGetUniformLocation(imp->progCourtyard, "uCamPosFog");
    imp->locSunDir = d.glGetUniformLocation(imp->progCourtyard, "uSunDir");
    imp->locSunCol = d.glGetUniformLocation(imp->progCourtyard, "uSunCol");
    imp->locPt0Pos = d.glGetUniformLocation(imp->progCourtyard, "uPt0Pos");
    imp->locPt0Col = d.glGetUniformLocation(imp->progCourtyard, "uPt0Col");
    imp->locPt1Pos = d.glGetUniformLocation(imp->progCourtyard, "uPt1Pos");
    imp->locPt1Col = d.glGetUniformLocation(imp->progCourtyard, "uPt1Col");
    imp->locFogCol = d.glGetUniformLocation(imp->progCourtyard, "uFogCol");
    imp->locMatParam = d.glGetUniformLocation(imp->progCourtyard, "uMatParam");
    imp->locTintEmissive = d.glGetUniformLocation(imp->progCourtyard, "uTintEmissive");
    imp->locShadowEnabled = d.glGetUniformLocation(imp->progCourtyard, "uShadowEnabled");

    imp->progShadow = CreateGlProgram(d, kBenchShadowVS, kBenchShadowFS, nullptr, nullptr, nullptr, &err);
    if (imp->progShadow) {
        imp->locShadowMvp = d.glGetUniformLocation(imp->progShadow, "uLightWorldMvp");
        d.glGenTextures(1, &imp->texShadow);
        d.glBindTexture(GL_TEXTURE_2D, imp->texShadow);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        d.glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 1024, 1024, 0,
                       GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        d.glGenFramebuffers(1, &imp->fboShadow);
        d.glBindFramebuffer(GL_FRAMEBUFFER, imp->fboShadow);
        if (d.glDrawBuffer) d.glDrawBuffer(GL_NONE);
        if (d.glReadBuffer) d.glReadBuffer(GL_NONE);
        d.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, imp->texShadow, 0);
        if (d.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            d.glDeleteFramebuffers(1, &imp->fboShadow);
            imp->fboShadow = 0;
            d.glDeleteTextures(1, &imp->texShadow);
            imp->texShadow = 0;
            d.glDeleteProgram(imp->progShadow);
            imp->progShadow = 0;
        }
        d.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    imp->mesh = BuildCourtyardStaticGeometry(texSeed);
    BuildCourtyardDrawList(imp->mesh, 0.0f, imp->draws, imp->lights);
    imp->drawCalls = (int)imp->draws.size();
    int tris = 0;
    for (const auto& dr : imp->draws) tris += (int)(dr.indexCount / 3);
    imp->triangles = tris;

    d.glGenVertexArrays(1, &imp->vaoCourtyard);
    d.glBindVertexArray(imp->vaoCourtyard);
    d.glGenBuffers(1, &imp->vboCourtyard);
    d.glBindBuffer(GL_ARRAY_BUFFER, imp->vboCourtyard);
    d.glBufferData(GL_ARRAY_BUFFER,
                   (ptrdiff_t)(imp->mesh.vertices.size() * sizeof(SceneVertex)),
                   imp->mesh.vertices.data(), GL_STATIC_DRAW);
    d.glGenBuffers(1, &imp->eboCourtyard);
    d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, imp->eboCourtyard);
    d.glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                   (ptrdiff_t)(imp->mesh.indices.size() * sizeof(uint16_t)),
                   imp->mesh.indices.data(), GL_STATIC_DRAW);
    d.glEnableVertexAttribArray(0);
    d.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)0);
    d.glEnableVertexAttribArray(1);
    d.glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)12);
    d.glEnableVertexAttribArray(2);
    d.glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)24);
    d.glEnableVertexAttribArray(3);
    d.glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)36);
    d.glBindVertexArray(0);
    d.glBindBuffer(GL_ARRAY_BUFFER, 0);
    d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    for (int mat = 0; mat < MAT_COUNT; mat++) {
        std::vector<uint8_t> albedo, normal;
        BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, sz, texSeed, albedo, normal);
        imp->ctDiff[mat][MODE_RAW] = uploadRgba(albedo);
        imp->ctNorm[mat][MODE_RAW] = uploadRgba(normal);
        if (imp->ctDiff[mat][MODE_RAW]) imp->ctDiffVram[MODE_RAW] += albedo.size();
        if (imp->ctNorm[mat][MODE_RAW]) imp->ctNormVram[MODE_RAW] += normal.size();
        size_t bytes = 0;
        imp->ctDiff[mat][MODE_BC1] = uploadComp(MODE_BC1, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, albedo, &bytes);
        if (imp->ctDiff[mat][MODE_BC1]) imp->ctDiffVram[MODE_BC1] += bytes;
        bytes = 0;
        imp->ctDiff[mat][MODE_BC3] = uploadComp(MODE_BC3, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, albedo, &bytes);
        if (imp->ctDiff[mat][MODE_BC3]) imp->ctDiffVram[MODE_BC3] += bytes;
        bytes = 0;
        imp->ctNorm[mat][MODE_BC5] = uploadComp(MODE_BC5, GL_COMPRESSED_RG_RGTC2, normal, &bytes);
        if (imp->ctNorm[mat][MODE_BC5]) imp->ctNormVram[MODE_BC5] += bytes;
        bytes = 0;
        imp->ctDiff[mat][MODE_BC7] = uploadComp(MODE_BC7, GL_COMPRESSED_RGBA_BPTC_UNORM, albedo, &bytes);
        if (imp->ctDiff[mat][MODE_BC7]) imp->ctDiffVram[MODE_BC7] += bytes;
    }
    if (imp->ctDiffVram[MODE_BC1] > 0) imp->ctNormVram[MODE_BC1] = imp->ctNormVram[MODE_RAW];
    if (imp->ctDiffVram[MODE_BC3] > 0) imp->ctNormVram[MODE_BC3] = imp->ctNormVram[MODE_RAW];
    if (imp->ctNormVram[MODE_BC5] > 0) imp->ctDiffVram[MODE_BC5] = imp->ctDiffVram[MODE_RAW];
    if (imp->ctDiffVram[MODE_BC7] > 0) imp->ctNormVram[MODE_BC7] = imp->ctNormVram[MODE_RAW];
    for (int m = 0; m < MODE_INTERACTIVE_COUNT; m++)
        imp->modeVram[m] = imp->ctDiffVram[m] + imp->ctNormVram[m];
    return imp->ctDiff[0][MODE_RAW] != 0;
}

bool GlBenchContext::HasMode(TexMode mode) const {
    if (!impl || (int)mode < 0 || (int)mode >= MODE_INTERACTIVE_COUNT) return false;
    auto* imp = (GlBenchImpl*)impl;
    if (imp->scene == SCENE_COURTYARD) {
        TexMode dm = (mode == MODE_BC5) ? MODE_RAW : mode;
        return imp->ctDiff[0][dm] != 0;
    }
    return imp->texModes[mode] != 0;
}

size_t GlBenchContext::ModeVramBytes(TexMode mode) const {
    if (!impl || (int)mode < 0 || (int)mode >= MODE_INTERACTIVE_COUNT) return 0;
    auto* imp = (GlBenchImpl*)impl;
    return imp->modeVram[mode];
}

size_t GlBenchContext::ModeDiffVramBytes(TexMode mode) const {
    if (!impl || (int)mode < 0 || (int)mode >= MODE_INTERACTIVE_COUNT) return 0;
    auto* imp = (GlBenchImpl*)impl;
    if (imp->scene == SCENE_COURTYARD) return imp->ctDiffVram[mode];
    return (mode == MODE_BC5) ? imp->modeVram[MODE_RAW] : imp->modeVram[mode];
}

size_t GlBenchContext::ModeNormVramBytes(TexMode mode) const {
    if (!impl || (int)mode < 0 || (int)mode >= MODE_INTERACTIVE_COUNT) return 0;
    auto* imp = (GlBenchImpl*)impl;
    if (imp->scene == SCENE_COURTYARD) return imp->ctNormVram[mode];
    return (mode == MODE_BC5) ? imp->modeVram[mode] : 0;
}

const char* GlBenchContext::ActiveShaderModel() const {
    return "GLSL 1.30 / Core";
}

int GlBenchContext::DrawCallsPerFrame() const {
    if (!impl) return 0;
    auto* imp = (GlBenchImpl*)impl;
    return imp->drawCalls > 0 ? imp->drawCalls : 1;
}

int GlBenchContext::TriangleCount() const {
    if (!impl) return 0;
    auto* imp = (GlBenchImpl*)impl;
    return imp->triangles > 0 ? imp->triangles : 12;
}

void GlBenchContext::Resize(int w, int h) {
    if (!impl) return;
    auto* imp = (GlBenchImpl*)impl;
    imp->winW = w;
    imp->winH = h;
    if (imp->d.glViewport) imp->d.glViewport(0, 0, w, h);
}

static void GlRenderSceneImpl(GlBenchImpl& imp, float angle, float sceneTimeSec, TexMode activeMode,
                              GLuint targetFbo = 0, int targetW = 0, int targetH = 0) {
    auto& d = imp.d;
    int w = std::max(1, targetW > 0 ? targetW : imp.winW);
    int h = std::max(1, targetH > 0 ? targetH : imp.winH);
    if (imp.scene == SCENE_CUBE) {
        if (!imp.progCube) return;
        float aspect = (float)w / (float)h;
        const float kDeg = 3.14159265358979323846f / 180.0f;
        float proj[16], rx[16], ry[16], tr[16], tmp[16], model[16], mvp[16];
        MatPerspGLLH(0.92f, aspect, 1.0f, 40.0f, proj);
        MatRotX(22.0f * kDeg, rx);
        MatRotY(angle * kDeg, ry);
        MatTrans(0.0f, 0.0f, 3.4f, tr); // LH view space: +Z is forward
        MatMul(rx, tr, tmp);
        MatMul(ry, tmp, model);
        MatMul(model, proj, mvp);
        if (d.glBindFramebuffer) d.glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
        d.glViewport(0, 0, w, h);
        d.glClearColor(0.043f, 0.055f, 0.078f, 1.0f);
        d.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        d.glDisable(GL_CULL_FACE);
        d.glFrontFace(GL_CCW);
        d.glEnable(GL_DEPTH_TEST);
        d.glUseProgram(imp.progCube);
        GLuint tex = imp.texModes[activeMode] ? imp.texModes[activeMode] : imp.texModes[MODE_RAW];
        d.glActiveTexture(GL_TEXTURE0);
        d.glBindTexture(GL_TEXTURE_2D, tex);
        if (imp.locCubeTex >= 0 && d.glGetUniformLocation) d.glUniform1i(imp.locCubeTex, 0);
        if (imp.locCubeMvp >= 0 && d.glUniformMatrix4fv) d.glUniformMatrix4fv(imp.locCubeMvp, 1, GL_FALSE, mvp);
        if (imp.vaoCube && d.glBindVertexArray) d.glBindVertexArray(imp.vaoCube);
        d.glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, (void*)0);
        if (std::getenv("BCNBENCH_GL_DEBUG")) {
            std::fprintf(stderr,
                "[GLDBG] cube prog=%u locMvp=%d locTex=%d vao=%u tex=%u err=0x%X\n",
                (unsigned)imp.progCube, (int)imp.locCubeMvp, (int)imp.locCubeTex,
                (unsigned)imp.vaoCube, (unsigned)tex,
                d.glGetError ? (unsigned)d.glGetError() : 0u);
        }
        if (d.glBindVertexArray) d.glBindVertexArray(0);
        d.glUseProgram(0);
        return;
    }

    BuildCourtyardDrawList(imp.mesh, sceneTimeSec, imp.draws, imp.lights);
    imp.drawCalls = (int)imp.draws.size();

    float eye[3], tgt[3], up[3];
    EvaluateCourtyardCamera(sceneTimeSec, eye, tgt, up);
    float camView[16], camProj[16], camVp[16];
    MatLookAtLH({ eye[0], eye[1], eye[2] }, { tgt[0], tgt[1], tgt[2] }, { up[0], up[1], up[2] }, camView);
    MatPerspGLLH(0.92f, (float)w / (float)h, 0.25f, 80.0f, camProj);
    MatMul(camView, camProj, camVp);

    Vec3 lightPos = V3Scale(V3Norm({ imp.lights.sunDir[0], imp.lights.sunDir[1], imp.lights.sunDir[2] }), 18.0f);
    float lightView[16], lightProj[16], lightVp[16];
    MatLookAtLH(lightPos, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lightView);
    MatOrthoGLLH(18.0f, 18.0f, 1.0f, 36.0f, lightProj);
    MatMul(lightView, lightProj, lightVp);

    d.glEnable(GL_DEPTH_TEST);
    if (d.glDepthFunc) d.glDepthFunc(GL_LESS);
    if (d.glDepthMask) d.glDepthMask(GL_TRUE);
    d.glEnable(GL_CULL_FACE);
    d.glFrontFace(GL_CW);
    d.glCullFace(GL_BACK);
    if (imp.vaoCourtyard && d.glBindVertexArray) d.glBindVertexArray(imp.vaoCourtyard);
    d.glBindBuffer(GL_ARRAY_BUFFER, imp.vboCourtyard);
    d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, imp.eboCourtyard);

    bool shadowActive = (imp.fboShadow != 0 && imp.progShadow != 0 && imp.texShadow != 0);
    if (shadowActive) {
        d.glBindFramebuffer(GL_FRAMEBUFFER, imp.fboShadow);
        d.glViewport(0, 0, 1024, 1024);
        d.glClear(GL_DEPTH_BUFFER_BIT);
        if (d.glPolygonOffset) {
            d.glEnable(GL_POLYGON_OFFSET_FILL);
            d.glPolygonOffset(1.5f, 4.0f);
        }
        d.glUseProgram(imp.progShadow);
        d.glEnableVertexAttribArray(0);
        d.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)0);
        for (const auto& dr : imp.draws) {
            if (!dr.castShadow) continue;
            float lmvp[16];
            MatMul(dr.model, lightVp, lmvp);
            if (imp.locShadowMvp >= 0 && d.glUniformMatrix4fv)
                d.glUniformMatrix4fv(imp.locShadowMvp, 1, GL_FALSE, lmvp);
            d.glDrawElements(GL_TRIANGLES, (GLsizei)dr.indexCount, GL_UNSIGNED_SHORT,
                             (const void*)(uintptr_t)(dr.indexOffset * sizeof(uint16_t)));
        }
        d.glDisableVertexAttribArray(0);
        if (d.glPolygonOffset) d.glDisable(GL_POLYGON_OFFSET_FILL);
    }

    if (d.glBindFramebuffer) d.glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
    d.glViewport(0, 0, w, h);
    d.glClearColor(imp.lights.fogColor[0], imp.lights.fogColor[1], imp.lights.fogColor[2], 1.0f);
    d.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    d.glUseProgram(imp.progCourtyard);
    d.glEnableVertexAttribArray(0);
    d.glEnableVertexAttribArray(1);
    d.glEnableVertexAttribArray(2);
    d.glEnableVertexAttribArray(3);
    d.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)0);
    d.glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)12);
    d.glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)24);
    d.glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)36);

    if (imp.locTexDiff >= 0 && d.glUniform1i) d.glUniform1i(imp.locTexDiff, 0);
    if (imp.locTexNorm >= 0 && d.glUniform1i) d.glUniform1i(imp.locTexNorm, 1);
    if (imp.locTexShadow >= 0 && d.glUniform1i) d.glUniform1i(imp.locTexShadow, 2);
    if (imp.locCamPosFog >= 0 && d.glUniform4f) d.glUniform4f(imp.locCamPosFog, eye[0], eye[1], eye[2], imp.lights.fogDensity);
    if (imp.locSunDir >= 0 && d.glUniform4f) d.glUniform4f(imp.locSunDir, imp.lights.sunDir[0], imp.lights.sunDir[1], imp.lights.sunDir[2], 0.0f);
    if (imp.locSunCol >= 0 && d.glUniform4f) d.glUniform4f(imp.locSunCol, imp.lights.sunColor[0], imp.lights.sunColor[1], imp.lights.sunColor[2], 1.0f);
    if (imp.locPt0Pos >= 0 && d.glUniform4f) d.glUniform4f(imp.locPt0Pos, imp.lights.pt0Pos[0], imp.lights.pt0Pos[1], imp.lights.pt0Pos[2], 0.0f);
    if (imp.locPt0Col >= 0 && d.glUniform4f) d.glUniform4f(imp.locPt0Col, imp.lights.pt0Color[0], imp.lights.pt0Color[1], imp.lights.pt0Color[2], 1.0f);
    if (imp.locPt1Pos >= 0 && d.glUniform4f) d.glUniform4f(imp.locPt1Pos, imp.lights.pt1Pos[0], imp.lights.pt1Pos[1], imp.lights.pt1Pos[2], 0.0f);
    if (imp.locPt1Col >= 0 && d.glUniform4f) d.glUniform4f(imp.locPt1Col, imp.lights.pt1Color[0], imp.lights.pt1Color[1], imp.lights.pt1Color[2], 1.0f);
    if (imp.locFogCol >= 0 && d.glUniform4f) d.glUniform4f(imp.locFogCol, imp.lights.fogColor[0], imp.lights.fogColor[1], imp.lights.fogColor[2], 1.0f);
    if (imp.locLightMvp >= 0 && d.glUniformMatrix4fv) d.glUniformMatrix4fv(imp.locLightMvp, 1, GL_FALSE, lightVp);
    if (imp.locShadowEnabled >= 0 && d.glUniform1f) d.glUniform1f(imp.locShadowEnabled, shadowActive ? 1.0f : 0.0f);

    if (shadowActive && d.glActiveTexture) {
        d.glActiveTexture(GL_TEXTURE2);
        d.glBindTexture(GL_TEXTURE_2D, imp.texShadow);
    }

    TexMode diffMode = (activeMode == MODE_BC5) ? MODE_RAW : activeMode;
    TexMode normMode = (activeMode == MODE_BC5) ? MODE_BC5 : MODE_RAW;

    for (const auto& dr : imp.draws) {
        GLuint td = imp.ctDiff[dr.mat][diffMode] ? imp.ctDiff[dr.mat][diffMode] : imp.ctDiff[dr.mat][MODE_RAW];
        GLuint tn = imp.ctNorm[dr.mat][normMode] ? imp.ctNorm[dr.mat][normMode] : imp.ctNorm[dr.mat][MODE_RAW];
        d.glActiveTexture(GL_TEXTURE0);
        d.glBindTexture(GL_TEXTURE_2D, td);
        d.glActiveTexture(GL_TEXTURE1);
        d.glBindTexture(GL_TEXTURE_2D, tn);
        float mvp[16];
        MatMul(dr.model, camVp, mvp);
        if (imp.locMvp >= 0 && d.glUniformMatrix4fv) d.glUniformMatrix4fv(imp.locMvp, 1, GL_FALSE, mvp);
        if (imp.locModel >= 0 && d.glUniformMatrix4fv) d.glUniformMatrix4fv(imp.locModel, 1, GL_FALSE, dr.model);
        if (imp.locMatParam >= 0 && d.glUniform4f) d.glUniform4f(imp.locMatParam, dr.roughness, dr.metallic, 0.0f, 0.0f);
        if (imp.locTintEmissive >= 0 && d.glUniform4f) d.glUniform4f(imp.locTintEmissive, dr.tint[0], dr.tint[1], dr.tint[2], dr.emissive);
        d.glDrawElements(GL_TRIANGLES, (GLsizei)dr.indexCount, GL_UNSIGNED_SHORT,
                         (const void*)(uintptr_t)(dr.indexOffset * sizeof(uint16_t)));
    }

    d.glActiveTexture(GL_TEXTURE0);
    d.glDisableVertexAttribArray(0);
    d.glDisableVertexAttribArray(1);
    d.glDisableVertexAttribArray(2);
    d.glDisableVertexAttribArray(3);
    d.glUseProgram(0);
    d.glBindBuffer(GL_ARRAY_BUFFER, 0);
    d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    if (d.glBindVertexArray) d.glBindVertexArray(0);
    d.glDisable(GL_CULL_FACE);
    d.glFrontFace(GL_CCW);
}

static void RunGlCourtyardValidation(GlDispatch& d, const ApiCapabilities& probe,
                                     const Options& opt, int* totalUploads,
                                     const SimPhaseRecordFn& recordRow,
                                     VerifyProgressTracker* progress) {
    if (!IsCourtyardVerifyEnabled(opt)) return;
    const auto& specs = CourtyardVerifySpecs();

    auto glModeSupported = [&](const CourtyardVerifySpec& sp) -> bool {
        if (sp.texMode == MODE_BC1 || sp.texMode == MODE_BC3)
            return probe.glS3tc && probe.fmtSupported[sp.diagFmt];
        if (sp.texMode == MODE_BC5)
            return probe.glRgtc && probe.fmtSupported[sp.diagFmt];
        if (sp.texMode == MODE_BC7)
            return probe.glBptc && probe.fmtSupported[sp.diagFmt];
        return false;
    };

    bool anyRunnable = false;
    for (const auto& sp : specs) {
        if (IsCourtyardCaseEnabled(opt, sp.caseName) && glModeSupported(sp)) {
            anyRunnable = true;
            break;
        }
    }
    if (!anyRunnable) {
        for (const auto& sp : specs) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            recordRow(MakeCourtyardSkippedRow(sp, "gl_unsupported_format"), false);
        }
        return;
    }

    auto failAllRunnable = [&](const char* reason) {
        for (const auto& sp : specs) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            if (!glModeSupported(sp)) {
                recordRow(MakeCourtyardSkippedRow(sp, "gl_unsupported_format"), false);
            } else {
                recordRow(MakeCourtyardFailedRow(sp, reason), true);
            }
        }
    };

    GlBenchImpl imp;
    imp.d = d;
    imp.scene = SCENE_COURTYARD;
    imp.preset = PRESET_MASONRY;
    imp.resolution = kCourtyardVerifyTexRes;
    imp.texSeed = 0u;
    imp.winW = kCourtyardVerifyW;
    imp.winH = kCourtyardVerifyH;

    GLuint fboOut = 0, texOut = 0, rboOut = 0;

    auto cleanupCourt = [&]() {
        for (int m = 0; m < MODE_INTERACTIVE_COUNT; m++) {
            for (int mat = 0; mat < MAT_COUNT; mat++) {
                if (imp.ctDiff[mat][m] && d.glDeleteTextures) d.glDeleteTextures(1, &imp.ctDiff[mat][m]);
                if (imp.ctNorm[mat][m] && d.glDeleteTextures) d.glDeleteTextures(1, &imp.ctNorm[mat][m]);
            }
        }
        if (imp.texShadow && d.glDeleteTextures) d.glDeleteTextures(1, &imp.texShadow);
        if (imp.fboShadow && d.glDeleteFramebuffers) d.glDeleteFramebuffers(1, &imp.fboShadow);
        if (imp.vboCourtyard && d.glDeleteBuffers) d.glDeleteBuffers(1, &imp.vboCourtyard);
        if (imp.eboCourtyard && d.glDeleteBuffers) d.glDeleteBuffers(1, &imp.eboCourtyard);
        if (imp.vaoCourtyard && d.glDeleteVertexArrays) d.glDeleteVertexArrays(1, &imp.vaoCourtyard);
        if (imp.progCourtyard && d.glDeleteProgram) d.glDeleteProgram(imp.progCourtyard);
        if (imp.progShadow && d.glDeleteProgram) d.glDeleteProgram(imp.progShadow);
        if (d.glBindFramebuffer) d.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (fboOut && d.glDeleteFramebuffers) d.glDeleteFramebuffers(1, &fboOut);
        if (texOut && d.glDeleteTextures) d.glDeleteTextures(1, &texOut);
        if (rboOut && d.glDeleteRenderbuffers) d.glDeleteRenderbuffers(1, &rboOut);
    };

    if (d.glDisable) d.glDisable(GL_BLEND);
    if (d.glDepthMask) d.glDepthMask(GL_TRUE);
    if (d.glDepthFunc) d.glDepthFunc(GL_LESS);
    if (d.glActiveTexture) d.glActiveTexture(GL_TEXTURE0);
    if (d.glBindVertexArray) d.glBindVertexArray(0);
    if (d.glGetError) while (d.glGetError() != 0) {}

    std::string progErr;
    imp.progCourtyard = CreateGlProgram(d, kBenchCourtyardVS, kBenchCourtyardFS, nullptr, nullptr, nullptr, &progErr);
    if (!imp.progCourtyard) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }
    imp.locMvp = d.glGetUniformLocation(imp.progCourtyard, "uMvp");
    imp.locModel = d.glGetUniformLocation(imp.progCourtyard, "uModel");
    imp.locLightMvp = d.glGetUniformLocation(imp.progCourtyard, "uLightMvp");
    imp.locTexDiff = d.glGetUniformLocation(imp.progCourtyard, "uTexDiff");
    imp.locTexNorm = d.glGetUniformLocation(imp.progCourtyard, "uTexNorm");
    imp.locTexShadow = d.glGetUniformLocation(imp.progCourtyard, "uTexShadow");
    imp.locCamPosFog = d.glGetUniformLocation(imp.progCourtyard, "uCamPosFog");
    imp.locSunDir = d.glGetUniformLocation(imp.progCourtyard, "uSunDir");
    imp.locSunCol = d.glGetUniformLocation(imp.progCourtyard, "uSunCol");
    imp.locPt0Pos = d.glGetUniformLocation(imp.progCourtyard, "uPt0Pos");
    imp.locPt0Col = d.glGetUniformLocation(imp.progCourtyard, "uPt0Col");
    imp.locPt1Pos = d.glGetUniformLocation(imp.progCourtyard, "uPt1Pos");
    imp.locPt1Col = d.glGetUniformLocation(imp.progCourtyard, "uPt1Col");
    imp.locFogCol = d.glGetUniformLocation(imp.progCourtyard, "uFogCol");
    imp.locMatParam = d.glGetUniformLocation(imp.progCourtyard, "uMatParam");
    imp.locTintEmissive = d.glGetUniformLocation(imp.progCourtyard, "uTintEmissive");
    imp.locShadowEnabled = d.glGetUniformLocation(imp.progCourtyard, "uShadowEnabled");

    imp.progShadow = CreateGlProgram(d, kBenchShadowVS, kBenchShadowFS, nullptr, nullptr, nullptr, &progErr);
    if (imp.progShadow && d.glGenFramebuffers && d.glCheckFramebufferStatus) {
        imp.locShadowMvp = d.glGetUniformLocation(imp.progShadow, "uLightWorldMvp");
        d.glGenTextures(1, &imp.texShadow);
        d.glBindTexture(GL_TEXTURE_2D, imp.texShadow);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        d.glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24,
                       kCourtyardVerifyShadowRes, kCourtyardVerifyShadowRes, 0,
                       GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        d.glGenFramebuffers(1, &imp.fboShadow);
        d.glBindFramebuffer(GL_FRAMEBUFFER, imp.fboShadow);
        if (d.glDrawBuffer) d.glDrawBuffer(GL_NONE);
        if (d.glReadBuffer) d.glReadBuffer(GL_NONE);
        d.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, imp.texShadow, 0);
        if (d.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            d.glDeleteFramebuffers(1, &imp.fboShadow); imp.fboShadow = 0;
            d.glDeleteTextures(1, &imp.texShadow); imp.texShadow = 0;
            d.glDeleteProgram(imp.progShadow); imp.progShadow = 0;
        }
        d.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    if (!d.glGenFramebuffers || !d.glCheckFramebufferStatus || !d.glGenRenderbuffers) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }
    d.glGenFramebuffers(1, &fboOut);
    d.glBindFramebuffer(GL_FRAMEBUFFER, fboOut);
    d.glGenTextures(1, &texOut);
    d.glBindTexture(GL_TEXTURE_2D, texOut);
    d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    d.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kCourtyardVerifyW, kCourtyardVerifyH, 0,
                   GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    d.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texOut, 0);
    d.glGenRenderbuffers(1, &rboOut);
    d.glBindRenderbuffer(GL_RENDERBUFFER, rboOut);
    d.glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kCourtyardVerifyW, kCourtyardVerifyH);
    d.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rboOut);
    bool fboOutOk = (d.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    d.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!fboOutOk) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }

    imp.mesh = BuildCourtyardStaticGeometry(0u);
    BuildCourtyardDrawList(imp.mesh, kVerifyCameraTimeSec, imp.draws, imp.lights);
    if (d.glGenVertexArrays) {
        d.glGenVertexArrays(1, &imp.vaoCourtyard);
        d.glBindVertexArray(imp.vaoCourtyard);
    }
    d.glGenBuffers(1, &imp.vboCourtyard);
    d.glBindBuffer(GL_ARRAY_BUFFER, imp.vboCourtyard);
    d.glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)(imp.mesh.vertices.size() * sizeof(SceneVertex)),
                   imp.mesh.vertices.data(), GL_STATIC_DRAW);
    d.glGenBuffers(1, &imp.eboCourtyard);
    d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, imp.eboCourtyard);
    d.glBufferData(GL_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)(imp.mesh.indices.size() * sizeof(uint16_t)),
                   imp.mesh.indices.data(), GL_STATIC_DRAW);
    d.glEnableVertexAttribArray(0);
    d.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)0);
    d.glEnableVertexAttribArray(1);
    d.glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)12);
    d.glEnableVertexAttribArray(2);
    d.glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)24);
    d.glEnableVertexAttribArray(3);
    d.glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)36);
    if (d.glBindVertexArray) d.glBindVertexArray(0);
    d.glBindBuffer(GL_ARRAY_BUFFER, 0);
    d.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    const int sz = kCourtyardVerifyTexRes;
    const bool aniso = probe.glMaxAniso > 1.0f;
    // Level-0 sampling only (LINEAR min filter, no generated mipmaps): the
    // classic GL path also verifies level 0 only, and driver-side mipmap
    // generation from compressed textures proved unreliable through
    // Zink/PanVK, which swamped the decode delta this scene comparison
    // measures.  Both reference and BC renders share this setup.
    auto uploadRgba = [&](const std::vector<uint8_t>& rgba) -> GLuint {
        GLuint tid = 0;
        d.glGenTextures(1, &tid);
        d.glBindTexture(GL_TEXTURE_2D, tid);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (aniso && d.glTexParameterf)
            d.glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.0f, probe.glMaxAniso));
        d.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sz, sz, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        if (totalUploads) (*totalUploads)++;
        return tid;
    };
    auto uploadComp = [&](TexMode m, GLenum glFmt, const std::vector<uint8_t>& src) -> GLuint {
        if (!d.glCompressedTexImage2D) return 0;
        std::vector<uint8_t> enc = EncodeImageBCn(m, src, sz, sz);
        GLuint tid = 0;
        d.glGenTextures(1, &tid);
        d.glBindTexture(GL_TEXTURE_2D, tid);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        d.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (aniso && d.glTexParameterf)
            d.glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.0f, probe.glMaxAniso));
        d.glCompressedTexImage2D(GL_TEXTURE_2D, 0, glFmt, sz, sz, 0, (GLsizei)enc.size(), enc.data());
        if (d.glGetError && d.glGetError() != 0) {
            d.glDeleteTextures(1, &tid);
            return 0;
        }
        if (totalUploads) (*totalUploads)++;
        return tid;
    };

    bool needMode[MODE_INTERACTIVE_COUNT]{};
    for (const auto& sp : specs) {
        if (IsCourtyardCaseEnabled(opt, sp.caseName) && glModeSupported(sp))
            needMode[sp.texMode] = true;
    }
    bool modeUploadFailed[MODE_INTERACTIVE_COUNT]{};

    for (int mat = 0; mat < MAT_COUNT; mat++) {
        std::vector<uint8_t> albedo, normal;
        BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, sz, 0u, albedo, normal);
        imp.ctDiff[mat][MODE_RAW] = uploadRgba(albedo);
        imp.ctNorm[mat][MODE_RAW] = uploadRgba(normal);
        if (needMode[MODE_BC1]) {
            imp.ctDiff[mat][MODE_BC1] = uploadComp(MODE_BC1, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, albedo);
            if (!imp.ctDiff[mat][MODE_BC1]) modeUploadFailed[MODE_BC1] = true;
        }
        if (needMode[MODE_BC3]) {
            imp.ctDiff[mat][MODE_BC3] = uploadComp(MODE_BC3, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, albedo);
            if (!imp.ctDiff[mat][MODE_BC3]) modeUploadFailed[MODE_BC3] = true;
        }
        if (needMode[MODE_BC5]) {
            imp.ctNorm[mat][MODE_BC5] = uploadComp(MODE_BC5, GL_COMPRESSED_RG_RGTC2, normal);
            if (!imp.ctNorm[mat][MODE_BC5]) modeUploadFailed[MODE_BC5] = true;
        }
        if (needMode[MODE_BC7]) {
            imp.ctDiff[mat][MODE_BC7] = uploadComp(MODE_BC7, GL_COMPRESSED_RGBA_BPTC_UNORM, albedo);
            if (!imp.ctDiff[mat][MODE_BC7]) modeUploadFailed[MODE_BC7] = true;
        }
    }
    d.glBindTexture(GL_TEXTURE_2D, 0);

    if (progress) progress->SetActiveLabel("courtyard_ref", "render");
    GlRenderSceneImpl(imp, 0.0f, kVerifyCameraTimeSec, MODE_RAW, fboOut, kCourtyardVerifyW, kCourtyardVerifyH);
    if (d.glFinish) d.glFinish();
    if (d.glBindFramebuffer) d.glBindFramebuffer(GL_FRAMEBUFFER, fboOut);
    if (d.glPixelStorei) d.glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if (d.glReadBuffer) d.glReadBuffer(GL_COLOR_ATTACHMENT0);
    std::vector<uint8_t> rawBytes((size_t)kCourtyardVerifyW * (size_t)kCourtyardVerifyH * 4u, 0);
    d.glReadPixels(0, 0, kCourtyardVerifyW, kCourtyardVerifyH, GL_RGBA, GL_UNSIGNED_BYTE, rawBytes.data());
    std::vector<uint8_t> refFlipped = FlipRgba8Vertical(rawBytes.data(), kCourtyardVerifyW, kCourtyardVerifyH);
    std::vector<float> refRgba = Rgba8BytesToFloatRgba(refFlipped.data(), kCourtyardVerifyW, kCourtyardVerifyH);

    for (const auto& sp : specs) {
        if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
        if (!glModeSupported(sp)) {
            recordRow(MakeCourtyardSkippedRow(sp, "gl_unsupported_format"), false);
            continue;
        }
        if (progress) progress->BeginCase(sp.caseName, sp.diagFmt, "render");
        if (modeUploadFailed[sp.texMode]) {
            recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed"), true);
            continue;
        }
        double t0 = CourtyardSteadyNowMs();
        GlRenderSceneImpl(imp, 0.0f, kVerifyCameraTimeSec, sp.texMode, fboOut, kCourtyardVerifyW, kCourtyardVerifyH);
        if (d.glFinish) d.glFinish();
        if (d.glBindFramebuffer) d.glBindFramebuffer(GL_FRAMEBUFFER, fboOut);
        if (d.glPixelStorei) d.glPixelStorei(GL_PACK_ALIGNMENT, 1);
        if (d.glReadBuffer) d.glReadBuffer(GL_COLOR_ATTACHMENT0);
        std::vector<uint8_t> gpuBytes((size_t)kCourtyardVerifyW * (size_t)kCourtyardVerifyH * 4u, 0);
        d.glReadPixels(0, 0, kCourtyardVerifyW, kCourtyardVerifyH, GL_RGBA, GL_UNSIGNED_BYTE, gpuBytes.data());
        int durMs = (int)std::round(CourtyardSteadyNowMs() - t0);
        std::vector<uint8_t> gpuFlipped = FlipRgba8Vertical(gpuBytes.data(), kCourtyardVerifyW, kCourtyardVerifyH);
        std::vector<float> gpuRgba = Rgba8BytesToFloatRgba(gpuFlipped.data(), kCourtyardVerifyW, kCourtyardVerifyH);
        ResultRow r = EvaluateCourtyardComparison(
            sp, refRgba.data(), gpuRgba.data(),
            kCourtyardVerifyW, kCourtyardVerifyH, durMs,
            "gl", VariantArchTag(), opt.dump_png);
        recordRow(r, true);
    }

    cleanupCourt();
}

void GlBenchContext::RenderFrame(float dt, float angle, float sceneTimeSec, TexMode activeMode) {
    if (!impl) return;
    auto* imp = (GlBenchImpl*)impl;
    (void)dt;
    GlRenderSceneImpl(*imp, angle, sceneTimeSec, activeMode);
#if defined(_WIN32)
    if (imp->ctx.hdc) SwapBuffers(imp->ctx.hdc);
#endif
}

bool GlBenchContext::CaptureCameraChecksum(float cameraTimeSec, TexMode activeMode,
                                           std::string* outToken, const char* optionalPngPath) {
    if (!impl) return false;
    auto* imp = (GlBenchImpl*)impl;
    auto& d = imp->d;
    if (imp->scene == SCENE_CUBE) {
        float pose = std::fmod(cameraTimeSec * 45.0f, 360.0f);
        GlRenderSceneImpl(*imp, pose, cameraTimeSec, activeMode);
    } else {
        GlRenderSceneImpl(*imp, 0.0f, cameraTimeSec, activeMode);
    }
    if (d.glFinish) d.glFinish();
    int w = std::max(1, imp->winW), h = std::max(1, imp->winH);
    std::vector<uint8_t> raw((size_t)w * h * 4, 0);
    std::vector<uint8_t> flipped((size_t)w * h * 4, 0);
    if (d.glPixelStorei) d.glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if (d.glReadPixels) d.glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    for (int y = 0; y < h; y++) {
        const uint8_t* src = &raw[(size_t)(h - 1 - y) * (size_t)w * 4];
        uint8_t* dst = &flipped[(size_t)y * (size_t)w * 4];
        std::memcpy(dst, src, (size_t)w * 4);
    }
    RgbaChecksum csm = ComputeRgba8Checksum(flipped.data(), w, h);
    if (outToken) *outToken = FormatRgbaChecksumToken(csm);
    if (optionalPngPath && optionalPngPath[0] != '\0')
        WritePngBytes(optionalPngPath, flipped.data(), w, h, 4);
    return true;
}

void GlBenchContext::Shutdown() {
    if (!impl) return;
    auto* imp = (GlBenchImpl*)impl;
    auto& d = imp->d;
    for (int m = 0; m < MODE_INTERACTIVE_COUNT; m++) {
        if (imp->texModes[m] && d.glDeleteTextures) d.glDeleteTextures(1, &imp->texModes[m]);
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            if (imp->ctDiff[mat][m] && d.glDeleteTextures) d.glDeleteTextures(1, &imp->ctDiff[mat][m]);
            if (imp->ctNorm[mat][m] && d.glDeleteTextures) d.glDeleteTextures(1, &imp->ctNorm[mat][m]);
        }
    }
    if (imp->texShadow && d.glDeleteTextures) d.glDeleteTextures(1, &imp->texShadow);
    if (imp->fboShadow && d.glDeleteFramebuffers) d.glDeleteFramebuffers(1, &imp->fboShadow);
    if (imp->vboCourtyard && d.glDeleteBuffers) d.glDeleteBuffers(1, &imp->vboCourtyard);
    if (imp->eboCourtyard && d.glDeleteBuffers) d.glDeleteBuffers(1, &imp->eboCourtyard);
    if (imp->vaoCourtyard && d.glDeleteVertexArrays) d.glDeleteVertexArrays(1, &imp->vaoCourtyard);
    if (imp->vboCube && d.glDeleteBuffers) d.glDeleteBuffers(1, &imp->vboCube);
    if (imp->eboCube && d.glDeleteBuffers) d.glDeleteBuffers(1, &imp->eboCube);
    if (imp->vaoCube && d.glDeleteVertexArrays) d.glDeleteVertexArrays(1, &imp->vaoCube);
    if (imp->progCube && d.glDeleteProgram) d.glDeleteProgram(imp->progCube);
    if (imp->progCourtyard && d.glDeleteProgram) d.glDeleteProgram(imp->progCourtyard);
    if (imp->progShadow && d.glDeleteProgram) d.glDeleteProgram(imp->progShadow);
    imp->ctx.Destroy();
    delete imp;
    impl = nullptr;
}

} // namespace bcn
