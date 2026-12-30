// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#else
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif

using GlGenFramebuffers = void (*)(GLsizei, GLuint*);
using GlBindFramebuffer = void (*)(GLenum, GLuint);
using GlFramebufferTexture2D = void (*)(GLenum, GLenum, GLenum, GLuint, GLint);
using GlCheckFramebufferStatus = GLenum (*)(GLenum);
using GlDeleteFramebuffers = void (*)(GLsizei, const GLuint*);
using GlCreateShader = GLuint (*)(GLenum);
using GlShaderSource = void (*)(GLuint, GLsizei, const char* const*, const GLint*);
using GlCompileShader = void (*)(GLuint);
using GlGetShaderiv = void (*)(GLuint, GLenum, GLint*);
using GlGetShaderInfoLog = void (*)(GLuint, GLsizei, GLsizei*, char*);
using GlCreateProgram = GLuint (*)();
using GlAttachShader = void (*)(GLuint, GLuint);
using GlBindAttribLocation = void (*)(GLuint, GLuint, const char*);
using GlLinkProgram = void (*)(GLuint);
using GlGetProgramiv = void (*)(GLuint, GLenum, GLint*);
using GlGetProgramInfoLog = void (*)(GLuint, GLsizei, GLsizei*, char*);
using GlUseProgram = void (*)(GLuint);
using GlDeleteShader = void (*)(GLuint);
using GlDeleteProgram = void (*)(GLuint);
using GlGetUniformLocation = GLint (*)(GLuint, const char*);
using GlUniform1i = void (*)(GLint, GLint);
using GlUniform1f = void (*)(GLint, GLfloat);
using GlUniform2f = void (*)(GLint, GLfloat, GLfloat);
using GlUniform4f = void (*)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
using GlGenVertexArrays = void (*)(GLsizei, GLuint*);
using GlBindVertexArray = void (*)(GLuint);
using GlDeleteVertexArrays = void (*)(GLsizei, const GLuint*);
using GlGenBuffers = void (*)(GLsizei, GLuint*);
using GlBindBuffer = void (*)(GLenum, GLuint);
using GlBufferData = void (*)(GLenum, GLsizeiptr, const void*, GLenum);
using GlDeleteBuffers = void (*)(GLsizei, const GLuint*);
using GlEnableVertexAttribArray = void (*)(GLuint);
using GlVertexAttribPointer = void (*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
using GlGenerateMipmap = void (*)(GLenum);

extern GlGenFramebuffers glGenFramebuffers;
extern GlBindFramebuffer glBindFramebuffer;
extern GlFramebufferTexture2D glFramebufferTexture2D;
extern GlCheckFramebufferStatus glCheckFramebufferStatus;
extern GlDeleteFramebuffers glDeleteFramebuffers;
extern GlCreateShader glCreateShader;
extern GlShaderSource glShaderSource;
extern GlCompileShader glCompileShader;
extern GlGetShaderiv glGetShaderiv;
extern GlGetShaderInfoLog glGetShaderInfoLog;
extern GlCreateProgram glCreateProgram;
extern GlAttachShader glAttachShader;
extern GlBindAttribLocation glBindAttribLocation;
extern GlLinkProgram glLinkProgram;
extern GlGetProgramiv glGetProgramiv;
extern GlGetProgramInfoLog glGetProgramInfoLog;
extern GlUseProgram glUseProgram;
extern GlDeleteShader glDeleteShader;
extern GlDeleteProgram glDeleteProgram;
extern GlGetUniformLocation glGetUniformLocation;
extern GlUniform1i glUniform1i;
extern GlUniform1f glUniform1f;
extern GlUniform2f glUniform2f;
extern GlUniform4f glUniform4f;
extern GlGenVertexArrays glGenVertexArrays;
extern GlBindVertexArray glBindVertexArray;
extern GlDeleteVertexArrays glDeleteVertexArrays;
extern GlGenBuffers glGenBuffers;
extern GlBindBuffer glBindBuffer;
extern GlBufferData glBufferData;
extern GlDeleteBuffers glDeleteBuffers;
extern GlEnableVertexAttribArray glEnableVertexAttribArray;
extern GlVertexAttribPointer glVertexAttribPointer;
#endif

bool gl_api_load();
