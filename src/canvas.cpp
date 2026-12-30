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
    "  if (u_erase > 0.5) o_color = vec4(0.98, 0.96, 0.93, alpha);\n"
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
    "  vec2 screen = (a_pos * 0.5 + 0.5) * u_view;\n"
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
    "  if (u_paper < 0.5) { o_color = src; return; }\n"
    "  vec3 paper = vec3(0.98, 0.96, 0.93);\n"
    "  vec3 rgb = src.rgb + paper * (1.0 - src.a);\n"
    "  rgb = vec3(tone(rgb.r), tone(rgb.g), tone(rgb.b));\n"
    "  o_color = vec4(rgb, 1.0) * u_opacity;\n"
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
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glGenFramebuffers(1, &layer.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, layer.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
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
        if (i < previous.size()) destroy_target(previous[i]);
    }
}

void Canvas::clear() {
    if (!ok_ || layers_.empty()) return;
    for (CanvasLayer& layer : layers_) {
        if (!layer.fbo) continue;
        glBindFramebuffer(GL_FRAMEBUFFER, layer.fbo);
        glViewport(0, 0, pixel_w_, pixel_h_);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    stroking_ = false;
}

void Canvas::composite() {
    if (!ok_ || layers_.empty() || !layers_[0].tex) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, pixel_w_, pixel_h_);
    glDisable(GL_BLEND);
    glUseProgram(blit_prog_);
    glBindVertexArray(vao_);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(glGetUniformLocation(blit_prog_, "u_tex"), 0);
    glUniform2f(glGetUniformLocation(blit_prog_, "u_pan"), pan_x_ * dpr_, pan_y_ * dpr_);
    glUniform1f(glGetUniformLocation(blit_prog_, "u_zoom"), zoom_);
    glUniform1f(glGetUniformLocation(blit_prog_, "u_rot"), rot_);
    glUniform2f(glGetUniformLocation(blit_prog_, "u_view"), static_cast<float>(pixel_w_),
                static_cast<float>(pixel_h_));
    for (const CanvasLayer& layer : layers_) {
        if (!layer.visible || !layer.tex) continue;
        glBindTexture(GL_TEXTURE_2D, layer.tex);
        glUniform1f(glGetUniformLocation(blit_prog_, "u_opacity"), layer.opacity);
        glUniform1f(glGetUniformLocation(blit_prog_, "u_paper"), 1);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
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
    float cx = 0, cy = 0;
    screen_to_canvas(x, y, &cx, &cy);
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

void Canvas::end_stroke() { stroking_ = false; }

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
    glViewport(0, 0, pixel_w_, pixel_h_);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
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
