// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "canvas.h"

#include "gl_api.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#include <emscripten/emscripten.h>
#endif

namespace {
const char* kStampVs =
#ifdef __EMSCRIPTEN__
    "#version 300 es\n"
#else
    "#version 150\n"
#endif
    "in vec2 a_pos;\n"
    "uniform vec2 u_center;\n"
    "uniform vec2 u_radius;\n"
    "uniform vec2 u_view;\n"
    "uniform float u_rot;\n"
    "out vec2 v_local;\n"
    "void main() {\n"
    "  v_local = a_pos;\n"
    "  float c = cos(u_rot), s = sin(u_rot);\n"
    "  vec2 local = vec2(a_pos.x * u_radius.x, a_pos.y * u_radius.y);\n"
    "  vec2 spun = vec2(local.x * c - local.y * s, local.x * s + local.y * c);\n"
    "  vec2 px = u_center + spun;\n"
    "  vec2 clip = vec2(px.x / u_view.x * 2.0 - 1.0, 1.0 - px.y / u_view.y * 2.0);\n"
    "  gl_Position = vec4(clip, 0.0, 1.0);\n"
    "}\n";

const char* kStampFs =
#ifdef __EMSCRIPTEN__
    "#version 300 es\n"
    "precision highp float;\n"
#else
    "#version 150\n"
#endif
    "in vec2 v_local;\n"
    "uniform vec4 u_color;\n"
    "uniform float u_hardness;\n"
    "uniform float u_erase;\n"
    "out vec4 o_color;\n"
    "void main() {\n"
    "  float d = length(v_local);\n"
    "  float edge = max(0.001, 1.0 - u_hardness);\n"
    "  float a = 1.0 - smoothstep(u_hardness, 1.0, d);\n"
    "  if (d > 1.0) discard;\n"
    "  float alpha = u_color.a * a;\n"
    "  if (u_erase > 0.5) o_color = vec4(0.0, 0.0, 0.0, alpha);\n"
    "  else o_color = vec4(u_color.rgb * alpha, alpha);\n"
    "}\n";

const char* kBlitVs =
#ifdef __EMSCRIPTEN__
    "#version 300 es\n"
#else
    "#version 150\n"
#endif
    "in vec2 a_pos;\n"
    "uniform vec2 u_pan;\n"
    "uniform float u_zoom;\n"
    "uniform float u_rot;\n"
    "uniform vec2 u_view;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 screen = vec2((a_pos.x * 0.5 + 0.5) * u_view.x, (0.5 - a_pos.y * 0.5) * u_view.y);\n"
    "  vec2 mid = u_view * 0.5;\n"
    "  vec2 p = screen - mid - u_pan;\n"
    "  float c = cos(-u_rot), s = sin(-u_rot);\n"
    "  vec2 r = vec2(p.x * c - p.y * s, p.x * s + p.y * c) / max(u_zoom, 0.05);\n"
    "  vec2 canvas = r + mid;\n"
    "  v_uv = vec2(canvas.x / u_view.x, 1.0 - canvas.y / u_view.y);\n"
    "  gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "}\n";

const char* kBlitFs =
#ifdef __EMSCRIPTEN__
    "#version 300 es\n"
    "precision highp float;\n"
#else
    "#version 150\n"
#endif
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "uniform float u_opacity;\n"
    "uniform float u_paper;\n"
    "out vec4 o_color;\n"
    "float tone(float x) {\n"
    "  x = max(x, 0.0);\n"
    "  if (x <= 1.0) return x;\n"
    "  return 1.0;\n"
    "}\n"
    "void main() {\n"
    "  vec4 src = texture(u_tex, v_uv);\n"
    "  src *= u_opacity;\n"
    "  if (u_paper < 0.5) { o_color = src; return; }\n"
    "  vec3 paper = vec3(0.98, 0.96, 0.93);\n"
    "  vec3 rgb = src.rgb + paper * (1.0 - src.a);\n"
    "  rgb = vec3(tone(rgb.r), tone(rgb.g), tone(rgb.b));\n"
    "  o_color = vec4(rgb, 1.0);\n"
    "}\n";

unsigned compile_shader(unsigned type, const char* src) {
    const unsigned shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    int ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(shader, 512, nullptr, log);
        std::fprintf(stderr, "shader: %s\n", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

unsigned link_program(const char* vs, const char* fs) {
    const unsigned v = compile_shader(GL_VERTEX_SHADER, vs);
    const unsigned f = compile_shader(GL_FRAGMENT_SHADER, fs);
    if (v == 0 || f == 0) return 0;
    const unsigned prog = glCreateProgram();
    glAttachShader(prog, v);
    glAttachShader(prog, f);
    glBindAttribLocation(prog, 0, "a_pos");
    glLinkProgram(prog);
    glDeleteShader(v);
    glDeleteShader(f);
    int ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(prog, 512, nullptr, log);
        std::fprintf(stderr, "program: %s\n", log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}
}  // namespace

bool Canvas::init() {
    if (!gl_api_load()) return false;
    if (!compile()) return false;
    layers_.resize(1);
    ok_ = true;
    return true;
}

void Canvas::shutdown() {
    for (CanvasLayer& layer : layers_) destroy_target(layer);
    layers_.clear();
    if (scratch_fbo_) glDeleteFramebuffers(1, &scratch_fbo_);
    if (scratch_tex_) glDeleteTextures(1, &scratch_tex_);
    if (read_fbo_) glDeleteFramebuffers(1, &read_fbo_);
    if (read_tex_) glDeleteTextures(1, &read_tex_);
    scratch_fbo_ = scratch_tex_ = read_fbo_ = read_tex_ = 0;
    undo_.clear();
    redo_.clear();
    if (stamp_prog_) glDeleteProgram(stamp_prog_);
    if (blit_prog_) glDeleteProgram(blit_prog_);
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (vao_) glDeleteVertexArrays(1, &vao_);
    stamp_prog_ = blit_prog_ = vbo_ = vao_ = 0;
    ok_ = false;
}

bool Canvas::compile() {
    stamp_prog_ = link_program(kStampVs, kStampFs);
    blit_prog_ = link_program(kBlitVs, kBlitFs);
    if (!stamp_prog_ || !blit_prog_) return false;
    const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);
    return true;
}

bool Canvas::make_target(CanvasLayer& layer, int w, int h) {
    destroy_target(layer);
    glGenTextures(1, &layer.tex);
    glBindTexture(GL_TEXTURE_2D, layer.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    float16_ = true;
#ifdef __EMSCRIPTEN__
    const int float_ok = EM_ASM_INT({
        const canvas = Module.canvas;
        const gl = canvas && canvas.getContext('webgl2');
        return gl && gl.getExtension('EXT_color_buffer_float') && gl.getExtension('EXT_float_blend') ? 1 : 0;
    });
    if (!float_ok) float16_ = false;
#endif
    if (float16_) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }
    glGenFramebuffers(1, &layer.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, layer.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        if (!float16_) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
        float16_ = false;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.tex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
    }
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

void Canvas::destroy_target(CanvasLayer& layer) {
    if (layer.fbo) glDeleteFramebuffers(1, &layer.fbo);
    if (layer.tex) glDeleteTextures(1, &layer.tex);
    layer.fbo = 0;
    layer.tex = 0;
}

void Canvas::resize(int pixel_w, int pixel_h, float dpr, float css_w, float css_h) {
    dpr_ = std::max(1.0f, dpr);
    css_w_ = std::max(1.0f, css_w);
    css_h_ = std::max(1.0f, css_h);
    pixel_w = std::max(1, pixel_w);
    pixel_h = std::max(1, pixel_h);
    if (pixel_w == pixel_w_ && pixel_h == pixel_h_ && !layers_.empty() && layers_[0].fbo) return;
    const int old_w = pixel_w_;
    const int old_h = pixel_h_;
    std::vector<CanvasLayer> previous = layers_;
    pixel_w_ = pixel_w;
    pixel_h_ = pixel_h;
    layers_.assign(previous.empty() ? 1 : previous.size(), CanvasLayer{});
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        make_target(layers_[i], pixel_w_, pixel_h_);
        if (i < previous.size() && previous[i].tex && old_w > 0 && old_h > 0) {
            glBindFramebuffer(GL_FRAMEBUFFER, layers_[i].fbo);
            const int copy_w = std::min(old_w, pixel_w_);
            const int copy_h = std::min(old_h, pixel_h_);
            glViewport(0, 0, copy_w, copy_h);
            glDisable(GL_BLEND);
            glUseProgram(blit_prog_);
            glBindVertexArray(vao_);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, previous[i].tex);
            // The new target must not be drawn while its texture is still bound for sampling.
            glBindTexture(GL_TEXTURE_2D, previous[i].tex);
            glUniform1i(glGetUniformLocation(blit_prog_, "u_tex"), 0);
            glUniform2f(glGetUniformLocation(blit_prog_, "u_pan"), 0, 0);
            glUniform1f(glGetUniformLocation(blit_prog_, "u_zoom"), 1);
            glUniform1f(glGetUniformLocation(blit_prog_, "u_rot"), 0);
            glUniform2f(glGetUniformLocation(blit_prog_, "u_view"), static_cast<float>(copy_w),
                        static_cast<float>(copy_h));
            glUniform1f(glGetUniformLocation(blit_prog_, "u_opacity"), 1);
            glUniform1f(glGetUniformLocation(blit_prog_, "u_paper"), 0);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glBindVertexArray(0);
            glUseProgram(0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        if (i < previous.size()) {
            layers_[i].visible = previous[i].visible;
            layers_[i].opacity = previous[i].opacity;
            std::memcpy(layers_[i].name, previous[i].name, sizeof(layers_[i].name));
            destroy_target(previous[i]);
        }
    }
    if (scratch_fbo_) glDeleteFramebuffers(1, &scratch_fbo_);
    if (scratch_tex_) glDeleteTextures(1, &scratch_tex_);
    if (read_fbo_) glDeleteFramebuffers(1, &read_fbo_);
    if (read_tex_) glDeleteTextures(1, &read_tex_);
    scratch_fbo_ = scratch_tex_ = read_fbo_ = read_tex_ = 0;
}

void Canvas::clear() {
    if (!ok_ || layers_.empty()) return;
    begin_history();
    dirty_x0_ = 0;
    dirty_y0_ = 0;
    dirty_x1_ = pixel_w_;
    dirty_y1_ = pixel_h_;
    clear_layer(active_layer_);
    commit_history();
    stroking_ = false;
}

void Canvas::clear_layer(int index) {
    if (index < 0 || index >= static_cast<int>(layers_.size())) return;
    CanvasLayer& layer = layers_[static_cast<std::size_t>(index)];
    if (!layer.fbo) return;
    glBindFramebuffer(GL_FRAMEBUFFER, layer.fbo);
    glViewport(0, 0, pixel_w_, pixel_h_);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    dirty_save_ = true;
}

void Canvas::composite() {
    if (!ok_ || layers_.empty() || !layers_[0].tex) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, pixel_w_, pixel_h_);
    glDisable(GL_BLEND);
    glClearColor(0.98f, 0.96f, 0.93f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(blit_prog_);
    glBindVertexArray(vao_);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(glGetUniformLocation(blit_prog_, "u_tex"), 0);
    glUniform2f(glGetUniformLocation(blit_prog_, "u_pan"), pan_x_ * dpr_, pan_y_ * dpr_);
    glUniform1f(glGetUniformLocation(blit_prog_, "u_zoom"), zoom_);
    glUniform1f(glGetUniformLocation(blit_prog_, "u_rot"), rot_);
    glUniform2f(glGetUniformLocation(blit_prog_, "u_view"), static_cast<float>(pixel_w_),
                static_cast<float>(pixel_h_));
    glUniform1f(glGetUniformLocation(blit_prog_, "u_paper"), 0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (const CanvasLayer& layer : layers_) {
        if (!layer.visible || !layer.tex) continue;
        glBindTexture(GL_TEXTURE_2D, layer.tex);
        glUniform1f(glGetUniformLocation(blit_prog_, "u_opacity"), layer.opacity);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_BLEND);
}

void Canvas::set_pressure_range(float min_p, float max_p) {
    pressure_min_ = min_p;
    pressure_max_ = std::max(min_p + 0.05f, max_p);
}

float Canvas::norm_pressure(float pressure) const {
    const float span = std::max(0.05f, pressure_max_ - pressure_min_);
    return std::clamp((pressure - pressure_min_) / span, 0.0f, 1.0f);
}

BrushKind Canvas::active_brush(int buttons) const {
    if (brush_ == BrushKind::eraser) return BrushKind::eraser;
    if ((buttons & 32) != 0) return BrushKind::eraser;
    if (side_eraser_ && (buttons & 2) != 0) return BrushKind::eraser;
    return brush_;
}

void Canvas::screen_to_canvas(float sx, float sy, float* cx, float* cy) const {
    const float mx = css_w_ * 0.5f;
    const float my = css_h_ * 0.5f;
    const float px = sx - mx - pan_x_;
    const float py = sy - my - pan_y_;
    const float c = std::cos(-rot_);
    const float s = std::sin(-rot_);
    const float rx = (px * c - py * s) / std::max(zoom_, 0.05f);
    const float ry = (px * s + py * c) / std::max(zoom_, 0.05f);
    *cx = rx + mx;
    *cy = ry + my;
}

float Canvas::preview_radius() const { return std::max(2.0f, size_ * 0.5f); }

void Canvas::begin_stroke(float x, float y, float pressure, float tilt_x, float tilt_y, int buttons) {
    if (stroking_) end_stroke();
    float cx = 0, cy = 0;
    screen_to_canvas(x, y, &cx, &cy);
    begin_history();
    stroking_ = true;
    last_x_ = smooth_x_ = cx;
    last_y_ = smooth_y_ = cy;
    last_pressure_ = pressure;
    last_tilt_x_ = tilt_x;
    last_tilt_y_ = tilt_y;
    last_buttons_ = buttons;
    ++stroke_count_;
    stamp(cx, cy, pressure, tilt_x, tilt_y, buttons);
}

void Canvas::add_point(float x, float y, float pressure, float tilt_x, float tilt_y, int buttons) {
    if (!stroking_) {
        begin_stroke(x, y, pressure, tilt_x, tilt_y, buttons);
        return;
    }
    float cx = 0, cy = 0;
    screen_to_canvas(x, y, &cx, &cy);
    smooth_x_ = smooth_x_ * 0.35f + cx * 0.65f;
    smooth_y_ = smooth_y_ * 0.35f + cy * 0.65f;
    const float dx = smooth_x_ - last_x_;
    const float dy = smooth_y_ - last_y_;
    const float dist = std::hypot(dx, dy);
    const float spacing = std::max(0.8f, size_ * (brush_ == BrushKind::marker ? 0.28f : 0.18f));
    const int steps = std::max(1, static_cast<int>(dist / spacing));
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        stamp(last_x_ + dx * t, last_y_ + dy * t, pressure, tilt_x, tilt_y, buttons);
    }
    last_x_ = smooth_x_;
    last_y_ = smooth_y_;
    last_pressure_ = pressure;
    last_tilt_x_ = tilt_x;
    last_tilt_y_ = tilt_y;
    last_buttons_ = buttons;
}

void Canvas::end_stroke() {
    if (stroking_) commit_history();
    stroking_ = false;
}

void Canvas::airbrush_tick(float dt) {
    if (!stroking_ || active_brush(last_buttons_) != BrushKind::airbrush) return;
    stamp(last_x_, last_y_, last_pressure_ * std::clamp(dt * 8.0f, 0.2f, 1.0f), last_tilt_x_, last_tilt_y_,
          last_buttons_);
}

void Canvas::stamp(float x, float y, float pressure, float tilt_x, float tilt_y, int buttons) {
    if (!ok_ || layers_.empty() || !layers_[static_cast<std::size_t>(active_layer_)].fbo) return;
    const BrushKind kind = active_brush(buttons);
    const float p = std::max(0.04f, norm_pressure(pressure));
    float rx = size_ * 0.5f;
    float ry = rx;
    float hardness = 0.82f;
    float alpha = opacity_;
    float rot = 0;
    if (kind == BrushKind::pencil) {
        const float tilt = std::clamp(std::hypot(tilt_x, tilt_y) / 60.0f, 0.0f, 1.0f);
        rx = size_ * (0.28f + 0.18f * p) * (1.0f + tilt * 2.4f);
        ry = size_ * (0.28f + 0.18f * p) * (1.0f + tilt * 0.35f);
        hardness = 0.55f - tilt * 0.35f;
        alpha = opacity_ * (0.18f + 0.72f * p);
        rot = std::atan2(tilt_y, tilt_x);
    } else if (kind == BrushKind::ink) {
        rx = ry = size_ * (0.22f + 0.78f * p);
        hardness = 0.92f;
        alpha = opacity_;
    } else if (kind == BrushKind::marker) {
        rx = ry = size_ * 0.72f;
        hardness = 0.70f;
        alpha = opacity_ * 0.38f;
    } else if (kind == BrushKind::airbrush) {
        rx = ry = size_ * (0.9f + 0.5f * p);
        hardness = 0.08f;
        alpha = opacity_ * (0.05f + 0.10f * p);
    } else {
        rx = ry = size_ * 0.85f;
        hardness = 0.88f;
        alpha = 1.0f;
    }

    CanvasLayer& layer = layers_[static_cast<std::size_t>(active_layer_)];
    glBindFramebuffer(GL_FRAMEBUFFER, layer.fbo);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glViewport(0, 0, pixel_w_, pixel_h_);
    glEnable(GL_BLEND);
    if (kind == BrushKind::eraser) glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
    else glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(stamp_prog_);
    glBindVertexArray(vao_);
    glUniform2f(glGetUniformLocation(stamp_prog_, "u_center"), x * dpr_, y * dpr_);
    glUniform2f(glGetUniformLocation(stamp_prog_, "u_radius"), rx * dpr_, ry * dpr_);
    glUniform2f(glGetUniformLocation(stamp_prog_, "u_view"), static_cast<float>(pixel_w_),
                static_cast<float>(pixel_h_));
    glUniform1f(glGetUniformLocation(stamp_prog_, "u_rot"), rot);
    glUniform1f(glGetUniformLocation(stamp_prog_, "u_hardness"), hardness);
    glUniform1f(glGetUniformLocation(stamp_prog_, "u_erase"), kind == BrushKind::eraser ? 1.0f : 0.0f);
    glUniform4f(glGetUniformLocation(stamp_prog_, "u_color"), color_.r, color_.g, color_.b, alpha);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    expand_dirty(x * dpr_, y * dpr_, std::max(rx, ry) * dpr_ + 2.0f);
    ++stamp_count_;
}

void Canvas::pan_by(float dx, float dy) {
    pan_x_ += dx;
    pan_y_ += dy;
}

void Canvas::zoom_rotate(float factor, float radians, float cx, float cy) {
    const float old = zoom_;
    zoom_ = std::clamp(zoom_ * factor, 0.35f, 8.0f);
    rot_ += radians;
    const float scale = zoom_ / std::max(old, 0.05f);
    pan_x_ = cx - (cx - pan_x_) * scale;
    pan_y_ = cy - (cy - pan_y_) * scale;
}

void Canvas::reset_view() {
    pan_x_ = pan_y_ = rot_ = 0;
    zoom_ = 1;
}

void Canvas::ensure_scratch() {
    if (scratch_fbo_ || pixel_w_ <= 0) return;
    glGenTextures(1, &scratch_tex_);
    glBindTexture(GL_TEXTURE_2D, scratch_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, float16_ ? GL_RGBA16F : GL_RGBA, pixel_w_, pixel_h_, 0, GL_RGBA,
                 float16_ ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &scratch_fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, scratch_fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, scratch_tex_, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Canvas::expand_dirty(float x, float y, float radius) {
    const int x0 = std::max(0, static_cast<int>(std::floor(x - radius)));
    const int y0 = std::max(0, static_cast<int>(std::floor(y - radius)));
    const int x1 = std::min(pixel_w_, static_cast<int>(std::ceil(x + radius)));
    const int y1 = std::min(pixel_h_, static_cast<int>(std::ceil(y + radius)));
    if (!history_open_) return;
    dirty_x0_ = std::min(dirty_x0_, x0);
    dirty_y0_ = std::min(dirty_y0_, y0);
    dirty_x1_ = std::max(dirty_x1_, x1);
    dirty_y1_ = std::max(dirty_y1_, y1);
}

bool Canvas::read_rect(unsigned fbo, int x, int y, int w, int h, std::vector<unsigned char>& out) {
    if (w <= 0 || h <= 0) return false;
    out.assign(static_cast<std::size_t>(w * h * 4), 0);
    if (!read_fbo_) {
        glGenTextures(1, &read_tex_);
        glBindTexture(GL_TEXTURE_2D, read_tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pixel_w_, pixel_h_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &read_fbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, read_fbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, read_tex_, 0);
    }
    // WebGL cannot always read RGBA16F as bytes, so copy through an RGBA8 target.
    unsigned src_tex = 0;
    for (const CanvasLayer& layer : layers_)
        if (layer.fbo == fbo) src_tex = layer.tex;
    if (fbo == scratch_fbo_) src_tex = scratch_tex_;
    if (src_tex) {
        glBindFramebuffer(GL_FRAMEBUFFER, read_fbo_);
        glViewport(0, 0, pixel_w_, pixel_h_);
        glDisable(GL_BLEND);
        glUseProgram(blit_prog_);
        glBindVertexArray(vao_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, src_tex);
        glUniform1i(glGetUniformLocation(blit_prog_, "u_tex"), 0);
        glUniform2f(glGetUniformLocation(blit_prog_, "u_pan"), 0, 0);
        glUniform1f(glGetUniformLocation(blit_prog_, "u_zoom"), 1);
        glUniform1f(glGetUniformLocation(blit_prog_, "u_rot"), 0);
        glUniform2f(glGetUniformLocation(blit_prog_, "u_view"), static_cast<float>(pixel_w_),
                    static_cast<float>(pixel_h_));
        glUniform1f(glGetUniformLocation(blit_prog_, "u_opacity"), 1);
        glUniform1f(glGetUniformLocation(blit_prog_, "u_paper"), 0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);
        glUseProgram(0);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, src_tex ? read_fbo_ : fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    // GL origin is bottom-left; store rows top-down to match the canvas.
    std::vector<unsigned char> raw(out.size());
    glReadPixels(x, pixel_h_ - (y + h), w, h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    for (int row = 0; row < h; ++row) {
        const int src = (h - 1 - row) * w * 4;
        std::memcpy(out.data() + row * w * 4, raw.data() + src, static_cast<std::size_t>(w * 4));
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

void Canvas::write_rect(int layer, int x, int y, int w, int h, const std::vector<unsigned char>& rgba) {
    if (layer < 0 || layer >= static_cast<int>(layers_.size()) || w <= 0 || h <= 0) return;
    std::vector<unsigned char> raw(rgba.size());
    for (int row = 0; row < h; ++row) {
        const int dst = (h - 1 - row) * w * 4;
        std::memcpy(raw.data() + dst, rgba.data() + row * w * 4, static_cast<std::size_t>(w * 4));
    }
    glBindTexture(GL_TEXTURE_2D, layers_[static_cast<std::size_t>(layer)].tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (float16_) {
        std::vector<float> fp(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i) fp[i] = raw[i] / 255.0f;
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, pixel_h_ - (y + h), w, h, GL_RGBA, GL_FLOAT, fp.data());
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, pixel_h_ - (y + h), w, h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    }
}

void Canvas::begin_history() {
    if (!ok_ || layers_.empty() || history_open_) return;
    ensure_scratch();
    CanvasLayer& layer = layers_[static_cast<std::size_t>(active_layer_)];
    glBindFramebuffer(GL_FRAMEBUFFER, scratch_fbo_);
    glViewport(0, 0, pixel_w_, pixel_h_);
    glDisable(GL_BLEND);
    glUseProgram(blit_prog_);
    glBindVertexArray(vao_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, layer.tex);
    glUniform1i(glGetUniformLocation(blit_prog_, "u_tex"), 0);
    glUniform2f(glGetUniformLocation(blit_prog_, "u_pan"), 0, 0);
    glUniform1f(glGetUniformLocation(blit_prog_, "u_zoom"), 1);
    glUniform1f(glGetUniformLocation(blit_prog_, "u_rot"), 0);
    glUniform2f(glGetUniformLocation(blit_prog_, "u_view"), static_cast<float>(pixel_w_),
                static_cast<float>(pixel_h_));
    glUniform1f(glGetUniformLocation(blit_prog_, "u_opacity"), 1);
    glUniform1f(glGetUniformLocation(blit_prog_, "u_paper"), 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    history_open_ = true;
    dirty_x0_ = pixel_w_;
    dirty_y0_ = pixel_h_;
    dirty_x1_ = 0;
    dirty_y1_ = 0;
}

void Canvas::trim_history() {
    while ((!undo_.empty() && (undo_.size() > 40 || history_bytes_ > kHistoryBudget))) {
        history_bytes_ -= undo_.front().before.size() + undo_.front().after.size();
        undo_.erase(undo_.begin());
    }
}

void Canvas::commit_history() {
    if (!history_open_) return;
    history_open_ = false;
    if (dirty_x1_ <= dirty_x0_ || dirty_y1_ <= dirty_y0_) return;
    HistoryStep step;
    step.layer = active_layer_;
    step.x = dirty_x0_;
    step.y = dirty_y0_;
    step.w = dirty_x1_ - dirty_x0_;
    step.h = dirty_y1_ - dirty_y0_;
    read_rect(scratch_fbo_, step.x, step.y, step.w, step.h, step.before);
    read_rect(layers_[static_cast<std::size_t>(active_layer_)].fbo, step.x, step.y, step.w, step.h, step.after);
    history_bytes_ += step.before.size() + step.after.size();
    undo_.push_back(std::move(step));
    for (HistoryStep& old : redo_) history_bytes_ -= old.before.size() + old.after.size();
    redo_.clear();
    trim_history();
    dirty_save_ = true;
}

bool Canvas::undo() {
    if (undo_.empty()) return false;
    HistoryStep step = std::move(undo_.back());
    undo_.pop_back();
    write_rect(step.layer, step.x, step.y, step.w, step.h, step.before);
    redo_.push_back(std::move(step));
    dirty_save_ = true;
    return true;
}

bool Canvas::redo() {
    if (redo_.empty()) return false;
    HistoryStep step = std::move(redo_.back());
    redo_.pop_back();
    write_rect(step.layer, step.x, step.y, step.w, step.h, step.after);
    undo_.push_back(std::move(step));
    dirty_save_ = true;
    return true;
}

int Canvas::add_layer() {
    if (static_cast<int>(layers_.size()) >= kMaxLayers || pixel_w_ <= 0) return -1;
    CanvasLayer layer;
    std::snprintf(layer.name, sizeof(layer.name), "Layer %d", static_cast<int>(layers_.size()) + 1);
    if (!make_target(layer, pixel_w_, pixel_h_)) return -1;
    layers_.push_back(layer);
    active_layer_ = static_cast<int>(layers_.size()) - 1;
    dirty_save_ = true;
    return active_layer_;
}

bool Canvas::delete_layer(int index) {
    if (layers_.size() <= 1 || index < 0 || index >= static_cast<int>(layers_.size())) return false;
    destroy_target(layers_[static_cast<std::size_t>(index)]);
    layers_.erase(layers_.begin() + index);
    if (active_layer_ >= static_cast<int>(layers_.size())) active_layer_ = static_cast<int>(layers_.size()) - 1;
    dirty_save_ = true;
    return true;
}

bool Canvas::select_layer(int index) {
    if (index < 0 || index >= static_cast<int>(layers_.size())) return false;
    active_layer_ = index;
    return true;
}

bool Canvas::set_layer_visible(int index, bool visible) {
    if (index < 0 || index >= static_cast<int>(layers_.size())) return false;
    layers_[static_cast<std::size_t>(index)].visible = visible;
    dirty_save_ = true;
    return true;
}

bool Canvas::set_layer_opacity(int index, float opacity) {
    if (index < 0 || index >= static_cast<int>(layers_.size())) return false;
    layers_[static_cast<std::size_t>(index)].opacity = std::clamp(opacity, 0.0f, 1.0f);
    dirty_save_ = true;
    return true;
}

bool Canvas::move_layer(int index, int delta) {
    const int dest = index + delta;
    if (index < 0 || dest < 0 || index >= static_cast<int>(layers_.size()) ||
        dest >= static_cast<int>(layers_.size()))
        return false;
    std::swap(layers_[static_cast<std::size_t>(index)], layers_[static_cast<std::size_t>(dest)]);
    if (active_layer_ == index) active_layer_ = dest;
    else if (active_layer_ == dest) active_layer_ = index;
    dirty_save_ = true;
    return true;
}

bool Canvas::read_layer(int index, LayerPixels& out) {
    if (index < 0 || index >= static_cast<int>(layers_.size())) return false;
    out.width = pixel_w_;
    out.height = pixel_h_;
    return read_rect(layers_[static_cast<std::size_t>(index)].fbo, 0, 0, pixel_w_, pixel_h_, out.rgba);
}

bool Canvas::write_layer(int index, const LayerPixels& in) {
    if (index < 0 || index >= static_cast<int>(layers_.size())) return false;
    if (in.width <= 0 || in.height <= 0) return false;
    if (in.rgba.size() < static_cast<std::size_t>(in.width * in.height * 4)) return false;
    if (in.width == pixel_w_ && in.height == pixel_h_) {
        write_rect(index, 0, 0, pixel_w_, pixel_h_, in.rgba);
        dirty_save_ = true;
        return true;
    }
    // A drawing saved before a rotation has a different pixel size. Scale it
    // onto the current canvas so opening it does not leave a blank page.
    LayerPixels scaled;
    scaled.width = pixel_w_;
    scaled.height = pixel_h_;
    scaled.rgba.assign(static_cast<std::size_t>(pixel_w_ * pixel_h_ * 4), 0);
    for (int y = 0; y < pixel_h_; ++y) {
        const int sy = std::min(in.height - 1, y * in.height / pixel_h_);
        for (int x = 0; x < pixel_w_; ++x) {
            const int sx = std::min(in.width - 1, x * in.width / pixel_w_);
            const std::size_t src = static_cast<std::size_t>((sy * in.width + sx) * 4);
            const std::size_t dst = static_cast<std::size_t>((y * pixel_w_ + x) * 4);
            scaled.rgba[dst] = in.rgba[src];
            scaled.rgba[dst + 1] = in.rgba[src + 1];
            scaled.rgba[dst + 2] = in.rgba[src + 2];
            scaled.rgba[dst + 3] = in.rgba[src + 3];
        }
    }
    write_rect(index, 0, 0, pixel_w_, pixel_h_, scaled.rgba);
    dirty_save_ = true;
    return true;
}

void Canvas::reset_document() {
    if (!ok_ || pixel_w_ <= 0 || pixel_h_ <= 0) return;
    for (CanvasLayer& layer : layers_) destroy_target(layer);
    layers_.assign(1, CanvasLayer{});
    make_target(layers_[0], pixel_w_, pixel_h_);
    active_layer_ = 0;
    undo_.clear();
    redo_.clear();
    history_bytes_ = 0;
    stroke_count_ = 0;
    stamp_count_ = 0;
    reset_view();
    dirty_save_ = true;
}

bool Canvas::export_flat(LayerPixels& out8, std::vector<std::uint16_t>* out16) {
    if (!ok_ || pixel_w_ <= 0 || pixel_h_ <= 0 || layers_.empty()) return false;
    const int w = pixel_w_;
    const int h = pixel_h_;
    std::vector<float> acc(static_cast<std::size_t>(w * h * 4), 0.0f);
    for (int i = 0; i < w * h; ++i) {
        acc[static_cast<std::size_t>(i * 4 + 0)] = 0.98f;
        acc[static_cast<std::size_t>(i * 4 + 1)] = 0.96f;
        acc[static_cast<std::size_t>(i * 4 + 2)] = 0.93f;
        acc[static_cast<std::size_t>(i * 4 + 3)] = 1.0f;
    }
    for (int li = 0; li < static_cast<int>(layers_.size()); ++li) {
        const CanvasLayer& layer = layers_[static_cast<std::size_t>(li)];
        if (!layer.visible || !layer.fbo) continue;
        std::vector<float> src(static_cast<std::size_t>(w * h * 4), 0.0f);
        glBindFramebuffer(GL_FRAMEBUFFER, layer.fbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        std::vector<float> raw(src.size());
        while (glGetError() != GL_NO_ERROR) {
        }
        glReadPixels(0, 0, w, h, GL_RGBA, GL_FLOAT, raw.data());
        const bool float_ok = glGetError() == GL_NO_ERROR;
        if (float_ok) {
            for (int row = 0; row < h; ++row) {
                const int src_row = h - 1 - row;
                std::memcpy(src.data() + static_cast<std::size_t>(row * w * 4),
                            raw.data() + static_cast<std::size_t>(src_row * w * 4),
                            static_cast<std::size_t>(w * 4) * sizeof(float));
            }
        } else {
            LayerPixels bytes;
            if (!read_layer(li, bytes)) continue;
            for (std::size_t i = 0; i < src.size(); ++i) src[i] = bytes.rgba[i] / 255.0f;
        }
        const float opacity = layer.opacity;
        for (int i = 0; i < w * h; ++i) {
            const std::size_t o = static_cast<std::size_t>(i * 4);
            const float sa = std::clamp(src[o + 3] * opacity, 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c) {
                const float sc = src[o + static_cast<std::size_t>(c)] * opacity;
                acc[o + static_cast<std::size_t>(c)] = sc + acc[o + static_cast<std::size_t>(c)] * (1.0f - sa);
            }
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    out8.width = w;
    out8.height = h;
    out8.rgba.assign(static_cast<std::size_t>(w * h * 4), 255);
    if (out16) out16->assign(static_cast<std::size_t>(w * h * 4), 65535);
    for (int i = 0; i < w * h * 4; ++i) {
        float v = acc[static_cast<std::size_t>(i)];
        if ((i & 3) != 3) {
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;  // same clamp as the screen tone() function
        } else {
            v = 1.0f;
        }
        out8.rgba[static_cast<std::size_t>(i)] = static_cast<unsigned char>(v * 255.0f + 0.5f);
        if (out16) (*out16)[static_cast<std::size_t>(i)] = static_cast<std::uint16_t>(v * 65535.0f + 0.5f);
    }
    return true;
}

bool Canvas::export_png_rgba(LayerPixels& out) {
    return export_flat(out, nullptr);
}

bool Canvas::import_image(const unsigned char* rgba, int width, int height) {
    if (!rgba || width <= 0 || height <= 0) return false;
    const int index = add_layer();
    if (index < 0) return false;
    const float scale = std::min(static_cast<float>(pixel_w_) / static_cast<float>(width),
                                 static_cast<float>(pixel_h_) / static_cast<float>(height));
    const int dw = std::max(1, static_cast<int>(width * scale));
    const int dh = std::max(1, static_cast<int>(height * scale));
    const int ox = (pixel_w_ - dw) / 2;
    const int oy = (pixel_h_ - dh) / 2;
    std::vector<unsigned char> fitted(static_cast<std::size_t>(dw * dh * 4));
    for (int y = 0; y < dh; ++y) {
        const int sy = std::min(height - 1, static_cast<int>(y / scale));
        for (int x = 0; x < dw; ++x) {
            const int sx = std::min(width - 1, static_cast<int>(x / scale));
            std::memcpy(fitted.data() + (y * dw + x) * 4, rgba + (sy * width + sx) * 4, 4);
        }
    }
    write_rect(index, ox, oy, dw, dh, fitted);
    std::snprintf(layers_[static_cast<std::size_t>(index)].name,
                  sizeof(layers_[static_cast<std::size_t>(index)].name), "Picture");
    dirty_save_ = true;
    return true;
}

bool Canvas::sample_display(int pixel_x, int pixel_y, float* r, float* g, float* b) {
    if (pixel_w_ <= 0 || pixel_h_ <= 0 || !r || !g || !b) return false;
    pixel_x = std::clamp(pixel_x, 0, pixel_w_ - 1);
    pixel_y = std::clamp(pixel_y, 0, pixel_h_ - 1);
    unsigned char px[4] = {};
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(pixel_x, pixel_h_ - 1 - pixel_y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    *r = px[0] / 255.0f;
    *g = px[1] / 255.0f;
    *b = px[2] / 255.0f;
    return true;
}
