// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "gl_api.h"

#ifdef __EMSCRIPTEN__
bool gl_api_load() { return true; }
#else
GlGenFramebuffers glGenFramebuffers = nullptr;
GlBindFramebuffer glBindFramebuffer = nullptr;
GlFramebufferTexture2D glFramebufferTexture2D = nullptr;
GlCheckFramebufferStatus glCheckFramebufferStatus = nullptr;
GlDeleteFramebuffers glDeleteFramebuffers = nullptr;
GlCreateShader glCreateShader = nullptr;
GlShaderSource glShaderSource = nullptr;
GlCompileShader glCompileShader = nullptr;
GlGetShaderiv glGetShaderiv = nullptr;
GlGetShaderInfoLog glGetShaderInfoLog = nullptr;
GlCreateProgram glCreateProgram = nullptr;
GlAttachShader glAttachShader = nullptr;
GlBindAttribLocation glBindAttribLocation = nullptr;
GlLinkProgram glLinkProgram = nullptr;
GlGetProgramiv glGetProgramiv = nullptr;
GlGetProgramInfoLog glGetProgramInfoLog = nullptr;
GlUseProgram glUseProgram = nullptr;
GlDeleteShader glDeleteShader = nullptr;
GlDeleteProgram glDeleteProgram = nullptr;
GlGetUniformLocation glGetUniformLocation = nullptr;
GlUniform1i glUniform1i = nullptr;
GlUniform1f glUniform1f = nullptr;
GlUniform2f glUniform2f = nullptr;
GlUniform4f glUniform4f = nullptr;
GlGenVertexArrays glGenVertexArrays = nullptr;
GlBindVertexArray glBindVertexArray = nullptr;
GlDeleteVertexArrays glDeleteVertexArrays = nullptr;
GlGenBuffers glGenBuffers = nullptr;
GlBindBuffer glBindBuffer = nullptr;
GlBufferData glBufferData = nullptr;
GlDeleteBuffers glDeleteBuffers = nullptr;
GlEnableVertexAttribArray glEnableVertexAttribArray = nullptr;
GlVertexAttribPointer glVertexAttribPointer = nullptr;

namespace {
template <typename T>
bool load(T& slot, const char* name) {
    slot = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
    return slot != nullptr;
}
}  // namespace

bool gl_api_load() {
    bool ok = true;
    ok = load(glGenFramebuffers, "glGenFramebuffers") && ok;
    ok = load(glBindFramebuffer, "glBindFramebuffer") && ok;
    ok = load(glFramebufferTexture2D, "glFramebufferTexture2D") && ok;
    ok = load(glCheckFramebufferStatus, "glCheckFramebufferStatus") && ok;
    ok = load(glDeleteFramebuffers, "glDeleteFramebuffers") && ok;
    ok = load(glCreateShader, "glCreateShader") && ok;
    ok = load(glShaderSource, "glShaderSource") && ok;
    ok = load(glCompileShader, "glCompileShader") && ok;
    ok = load(glGetShaderiv, "glGetShaderiv") && ok;
    ok = load(glGetShaderInfoLog, "glGetShaderInfoLog") && ok;
    ok = load(glCreateProgram, "glCreateProgram") && ok;
    ok = load(glAttachShader, "glAttachShader") && ok;
    ok = load(glBindAttribLocation, "glBindAttribLocation") && ok;
    ok = load(glLinkProgram, "glLinkProgram") && ok;
    ok = load(glGetProgramiv, "glGetProgramiv") && ok;
    ok = load(glGetProgramInfoLog, "glGetProgramInfoLog") && ok;
    ok = load(glUseProgram, "glUseProgram") && ok;
    ok = load(glDeleteShader, "glDeleteShader") && ok;
    ok = load(glDeleteProgram, "glDeleteProgram") && ok;
    ok = load(glGetUniformLocation, "glGetUniformLocation") && ok;
    ok = load(glUniform1i, "glUniform1i") && ok;
    ok = load(glUniform1f, "glUniform1f") && ok;
    ok = load(glUniform2f, "glUniform2f") && ok;
    ok = load(glUniform4f, "glUniform4f") && ok;
    ok = load(glGenVertexArrays, "glGenVertexArrays") && ok;
    ok = load(glBindVertexArray, "glBindVertexArray") && ok;
    ok = load(glDeleteVertexArrays, "glDeleteVertexArrays") && ok;
    ok = load(glGenBuffers, "glGenBuffers") && ok;
    ok = load(glBindBuffer, "glBindBuffer") && ok;
    ok = load(glBufferData, "glBufferData") && ok;
    ok = load(glDeleteBuffers, "glDeleteBuffers") && ok;
    ok = load(glEnableVertexAttribArray, "glEnableVertexAttribArray") && ok;
    ok = load(glVertexAttribPointer, "glVertexAttribPointer") && ok;
    return ok;
}
#endif
