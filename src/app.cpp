// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "app.h"

#include "app_name.h"
#include "canvas.h"
#include "gl_api.h"
#include "png_write.h"

#include <cmath>
#include "pen.h"
#include "probe.h"

#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace {
struct StrokePoint {
    float x;
    float y;
    float pressure;
};

struct TouchDot {
    float x;
    float y;
};

std::vector<std::vector<StrokePoint>> pen_strokes;
std::vector<TouchDot> touch_dots;
bool stroking = false;
int stroke_pointer_id = -1;
Uint64 last_contact_ms = 0;
constexpr Uint64 kStrokeGapMs = 800;

std::size_t pen_point_count() {
    std::size_t n = 0;
    for (const auto& stroke : pen_strokes) n += stroke.size();
    return n;
}

void end_stroke() {
    stroking = false;
    stroke_pointer_id = -1;
}

void start_stroke(const PenEvent& e, Uint64 now_ms) {
    end_stroke();
    pen_strokes.push_back({{e.x, e.y, std::max(0.05f, e.pressure)}});
    stroking = true;
    stroke_pointer_id = e.pointer_id;
    last_contact_ms = now_ms;
}

void trim_strokes() {
    std::size_t n = pen_point_count();
    while (n > 4000 && !pen_strokes.empty()) {
        n -= pen_strokes.front().size();
        pen_strokes.erase(pen_strokes.begin());
    }
}

const char* kind_name(PointerKind kind) {
    if (kind == PointerKind::pen) return "pen";
    if (kind == PointerKind::touch) return "touch";
    if (kind == PointerKind::other) return "other";
    return "mouse";
}

void format_event(char* out, int out_size, const PenEvent& e) {
    std::snprintf(out, static_cast<std::size_t>(out_size),
                  "%s id=%d phase=%d xy=%.1f,%.1f p=%.3f tilt=%.1f,%.1f alt=%.3f az=%.3f "
                  "twist=%.1f buttons=%d button=%d size=%.1fx%.1f coal=%d pred=%d",
                  kind_name(e.pointer_type), e.pointer_id, static_cast<int>(e.phase), e.x, e.y,
                  e.pressure, e.tilt_x, e.tilt_y, e.altitude, e.azimuth, e.twist, e.buttons,
                  e.button, e.width, e.height, e.coalesced, e.predicted);
}

void rgb_to_hsv(float r, float g, float b, float* h, float* s, float* v) {
    const float mx = std::max(r, std::max(g, b));
    const float mn = std::min(r, std::min(g, b));
    const float d = mx - mn;
    *v = mx;
    *s = mx <= 0.0001f ? 0.0f : d / mx;
    if (d <= 0.0001f) *h = 0;
    else if (mx == r) *h = std::fmod((g - b) / d, 6.0f);
    else if (mx == g) *h = (b - r) / d + 2.0f;
    else *h = (r - g) / d + 4.0f;
    *h /= 6.0f;
    if (*h < 0) *h += 1.0f;
}

CanvasColor hsv_to_rgb(float h, float s, float v) {
    h = h - std::floor(h);
    const float c = v * s;
    const float x = c * (1.0f - std::fabs(std::fmod(h * 6.0f, 2.0f) - 1.0f));
    const float m = v - c;
    float r = 0, g = 0, b = 0;
    const int sector = static_cast<int>(h * 6.0f) % 6;
    if (sector == 0) { r = c; g = x; }
    else if (sector == 1) { r = x; g = c; }
    else if (sector == 2) { g = c; b = x; }
    else if (sector == 3) { g = x; b = c; }
    else if (sector == 4) { r = x; b = c; }
    else { r = c; b = x; }
    return {r + m, g + m, b + m, 1};
}

void wrap_breaks(char* out, int out_size, const char* in) {
    int o = 0;
    for (int i = 0; in[i] && o + 2 < out_size; ++i) {
        const char ch = in[i];
        out[o++] = ch;
        const char next = in[i + 1];
        if ((ch == '/' || ch == ';' || ch == ')' || ch == ',' || ch == '|') && next && next != ' ' &&
            o + 1 < out_size) {
            out[o++] = ' ';
        }
    }
    out[o] = 0;
}
}  // namespace

App::App(bool start_in_test) : test_mode_(start_in_test) {
#ifndef __EMSCRIPTEN__
    // Some headless X11 setups have no GLX visual; EGL still works with Mesa.
    SDL_SetHint(SDL_HINT_VIDEO_FORCE_EGL, "1");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) return;

#ifdef __EMSCRIPTEN__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#ifdef __EMSCRIPTEN__
    flags |= SDL_WINDOW_FILL_DOCUMENT;
#endif
    window_ = SDL_CreateWindow(kAppName, 1280, 800, flags);
    if (window_ == nullptr) return;
    gl_ = SDL_GL_CreateContext(window_);
    if (gl_ == nullptr) return;
    SDL_GL_MakeCurrent(window_, gl_);
    SDL_GL_SetSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    apply_theme();
#ifdef __EMSCRIPTEN__
    const char* font = "/Roboto-Medium.ttf";
#else
    const std::string font_path = std::string(SDL_GetBasePath() ? SDL_GetBasePath() : "") + "Roboto-Medium.ttf";
    const char* font = font_path.c_str();
#endif
    if (SDL_GetPathInfo(font, nullptr)) ImGui::GetIO().Fonts->AddFontFromFileTTF(font);
    else ImGui::GetIO().Fonts->AddFontDefaultVector();

    ImGui_ImplSDL3_InitForOpenGL(window_, gl_);
#ifdef __EMSCRIPTEN__
    ImGui_ImplOpenGL3_Init("#version 300 es");
#else
    ImGui_ImplOpenGL3_Init("#version 130");
#endif
    probe_run_web();
    canvas_ = new Canvas();
    if (!canvas_->init()) {
        delete canvas_;
        canvas_ = nullptr;
        return;
    }
    load_profile();
    if (start_in_test) begin_step(0);
    else enter_draw();
    ok_ = true;
}

App::~App() {
    if (canvas_ != nullptr) {
        canvas_->shutdown();
        delete canvas_;
        canvas_ = nullptr;
    }
    if (ok_) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }
    if (gl_ != nullptr) SDL_GL_DestroyContext(gl_);
    if (window_ != nullptr) SDL_DestroyWindow(window_);
    SDL_Quit();
}

void App::apply_theme() {
    ImGui::StyleColorsLight();
    ImGuiStyle& style = ImGui::GetStyle();
    const float scale = std::max(1.0f, SDL_GetWindowDisplayScale(window_) /
                                          std::max(1.0f, SDL_GetWindowPixelDensity(window_)));
    style.WindowRounding = 16;
    style.FrameRounding = 14;
    style.GrabRounding = 12;
    style.WindowPadding = ImVec2(20, 18);
    style.FramePadding = ImVec2(16, 8);
    style.ItemSpacing = ImVec2(14, 12);
    style.TouchExtraPadding = ImVec2(6, 6);
    style.ButtonTextAlign = ImVec2(0.5f, 0.5f);
    style.FontSizeBase = 22;
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.98f, 0.96f, 0.93f, 0.94f);
    c[ImGuiCol_Button] = ImVec4(0.14f, 0.36f, 0.44f, 1);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.18f, 0.44f, 0.52f, 1);
    c[ImGuiCol_ButtonActive] = ImVec4(0.10f, 0.28f, 0.36f, 1);
    c[ImGuiCol_Text] = ImVec4(0.18f, 0.16f, 0.20f, 1);
}

bool App::dark_button(const char* label, float width, float height) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.36f, 0.44f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.44f, 0.52f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.10f, 0.28f, 0.36f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.98f, 0.97f, 0.94f, 1));
    const float pad_y = std::max(2.0f, (height - ImGui::GetFontSize()) * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.0f, pad_y));
    const bool pressed = ImGui::Button(label, ImVec2(width, height));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    return pressed;
}

bool App::light_button(const char* label, float width, float height) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.96f, 0.93f, 0.86f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.99f, 0.97f, 0.92f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.90f, 0.86f, 0.78f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.16f, 0.14f, 0.18f, 1));
    const float pad_y = std::max(2.0f, (height - ImGui::GetFontSize()) * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.0f, pad_y));
    const bool pressed = ImGui::Button(label, ImVec2(width, height));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    return pressed;
}

void App::handle_sdl_pen(const void* raw) {
#ifndef __EMSCRIPTEN__
    const SDL_Event& event = *static_cast<const SDL_Event*>(raw);
    static float pressure = 0, tilt_x = 0, tilt_y = 0, twist = 0;
    auto emit = [&](PenPhase phase, float x, float y, int buttons) {
        PenEvent e;
        e.pointer_type = PointerKind::pen;
        e.pointer_id = 1;
        e.x = x;
        e.y = y;
        e.pressure = pressure;
        e.tilt_x = tilt_x;
        e.tilt_y = tilt_y;
        e.twist = twist;
        e.buttons = buttons;
        e.phase = phase;
        pen_push(e);
    };
    if (event.type == SDL_EVENT_PEN_AXIS) {
        if (event.paxis.axis == SDL_PEN_AXIS_PRESSURE) pressure = event.paxis.value;
        if (event.paxis.axis == SDL_PEN_AXIS_XTILT) tilt_x = event.paxis.value;
        if (event.paxis.axis == SDL_PEN_AXIS_YTILT) tilt_y = event.paxis.value;
        if (event.paxis.axis == SDL_PEN_AXIS_ROTATION) twist = event.paxis.value;
    } else if (event.type == SDL_EVENT_PEN_DOWN) {
        emit(PenPhase::down, event.ptouch.x, event.ptouch.y, 1);
    } else if (event.type == SDL_EVENT_PEN_UP) {
        emit(PenPhase::up, event.ptouch.x, event.ptouch.y, 0);
    } else if (event.type == SDL_EVENT_PEN_MOTION) {
        const bool down = (event.pmotion.pen_state & SDL_PEN_INPUT_DOWN) != 0;
        emit(down ? PenPhase::move : PenPhase::hover, event.pmotion.x, event.pmotion.y, down ? 1 : 0);
    } else if (event.type == SDL_EVENT_PEN_PROXIMITY_OUT) {
        emit(PenPhase::leave, 0, 0, 0);
    } else if (event.type == SDL_EVENT_FINGER_DOWN || event.type == SDL_EVENT_FINGER_MOTION) {
        PenEvent e;
        e.pointer_type = PointerKind::touch;
        e.pointer_id = static_cast<int>(event.tfinger.fingerID);
        e.x = event.tfinger.x * ImGui::GetIO().DisplaySize.x;
        e.y = event.tfinger.y * ImGui::GetIO().DisplaySize.y;
        e.pressure = event.tfinger.pressure;
        e.phase = event.type == SDL_EVENT_FINGER_DOWN ? PenPhase::down : PenPhase::move;
        e.buttons = 1;
        pen_push(e);
    }
#else
    (void)raw;
#endif
}

void App::consume_pen() {
    PenEvent e;
    int n = 0;
    while (pen_pop(e)) {
        ++n;
        if (draw_mode_ && !test_mode_) {
            handle_draw_event(e);
            continue;
        }
        if (e.pointer_type == PointerKind::pen) {
            const Uint64 now_ms = SDL_GetTicks();
            if (e.phase == PenPhase::hover) {
                hovering_ = true;
                hover_x_ = e.x;
                hover_y_ = e.y;
                end_stroke();
            } else if (e.phase == PenPhase::leave || e.phase == PenPhase::up) {
                hovering_ = e.phase != PenPhase::leave;
                end_stroke();
            } else if (e.phase == PenPhase::down) {
                hovering_ = false;
                start_stroke(e, now_ms);
            } else if (e.phase == PenPhase::move) {
                const bool contact = (e.buttons & 1) != 0 && e.pressure > 0.0f;
                if (!contact) {
                    end_stroke();
                    hovering_ = true;
                    hover_x_ = e.x;
                    hover_y_ = e.y;
                } else if (!stroking || e.pointer_id != stroke_pointer_id ||
                           (last_contact_ms != 0 && now_ms - last_contact_ms > kStrokeGapMs)) {
                    // Missing pointerup, a new pointer, or a long pause starts a new polyline.
                    hovering_ = false;
                    start_stroke(e, now_ms);
                } else {
                    hovering_ = false;
                    pen_strokes.back().push_back({e.x, e.y, std::max(0.05f, e.pressure)});
                    last_contact_ms = now_ms;
                }
            }
        } else if (e.pointer_type == PointerKind::touch &&
                   (e.phase == PenPhase::down || e.phase == PenPhase::move)) {
            touch_dots.push_back({e.x, e.y});
        }
    }
    pen_note_frame_events(n);
    trim_strokes();
    if (touch_dots.size() > 400) touch_dots.erase(touch_dots.begin(), touch_dots.begin() + 100);
}

void App::draw_home() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("home", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::Dummy(ImVec2(0, vp->WorkSize.y * 0.18f));
    const float title_w = ImGui::CalcTextSize(kAppName).x;
    ImGui::SetCursorPosX((vp->WorkSize.x - title_w) * 0.5f);
    ImGui::TextUnformatted(kAppName);
    ImGui::Dummy(ImVec2(0, 12));
    const char* hint = "Let's set up your pen, then draw.";
    ImGui::SetCursorPosX((vp->WorkSize.x - ImGui::CalcTextSize(hint).x) * 0.5f);
    ImGui::TextUnformatted(hint);
    ImGui::Dummy(ImVec2(0, 28));
    const ImVec2 button(280, 64);
    ImGui::SetCursorPosX((vp->WorkSize.x - button.x) * 0.5f);
    if (dark_button("Set up my pen", button.x, button.y)) {
        test_mode_ = true;
        details_ = false;
        begin_step(0);
        pen_reset_stats();
        pen_strokes.clear();
        end_stroke();
        touch_dots.clear();
    }
    ImGui::Dummy(ImVec2(0, 24));
    const char* privacy = "Collects nothing. Sends nothing. Drawings stay on this device.";
    ImGui::SetCursorPosX((vp->WorkSize.x - ImGui::CalcTextSize(privacy).x) * 0.5f);
    ImGui::TextUnformatted(privacy);
    ImGui::End();
}

void App::begin_step(int step) {
    step_ = step;
    cheer_ = 0;
    log_open_ = (step == 2 || step == 3);
    if (step == 5) touch_pen_pts_ = static_cast<int>(pen_point_count());
}

void App::mark_pass() {
    if (step_ >= 0 && step_ < 7 && result_[step_] == 0) {
        result_[step_] = 1;
        cheer_ = 1.6f;
    }
}

void App::mark_skip() {
    if (step_ >= 0 && step_ < 7 && result_[step_] == 0) result_[step_] = 2;
    if (step_ < 6) begin_step(step_ + 1);
    else {
        step_ = 7;
        log_open_ = false;
    }
}

bool App::step_passed() const {
    const PenStats& s = pen_stats();
    if (step_ == 0) return s.have_pressure && (s.max_pressure - s.min_pressure) >= 0.15f;
    if (step_ == 1) return s.have_tilt && (s.max_tilt - s.min_tilt) >= 8.0f;
    if (step_ == 2) return s.hover_moves >= 3;
    if (step_ == 3) return s.barrel_seen;
    if (step_ == 4) return s.eraser_seen;
    if (step_ == 5) return s.seen_touch && static_cast<int>(pen_point_count()) == touch_pen_pts_;
    if (step_ == 6) return std::strstr(probe_text(), "WebGL2:") != nullptr;
    return false;
}

void App::draw_mark(ImDrawList* draw, float x, float y, float size, int result) {
    if (result == 1) {
        draw->AddCircleFilled(ImVec2(x, y), size, IM_COL32(46, 160, 96, 255));
        draw->AddLine(ImVec2(x - size * 0.42f, y), ImVec2(x - size * 0.08f, y + size * 0.38f),
                      IM_COL32(255, 255, 255, 255), size * 0.18f);
        draw->AddLine(ImVec2(x - size * 0.08f, y + size * 0.38f), ImVec2(x + size * 0.48f, y - size * 0.36f),
                      IM_COL32(255, 255, 255, 255), size * 0.18f);
    } else if (result == 2) {
        draw->AddCircleFilled(ImVec2(x, y), size, IM_COL32(168, 164, 172, 255));
        draw->AddLine(ImVec2(x - size * 0.4f, y), ImVec2(x + size * 0.4f, y), IM_COL32(255, 255, 255, 255),
                      size * 0.16f);
    } else {
        draw->AddCircleFilled(ImVec2(x, y), size, IM_COL32(196, 72, 78, 255));
        draw->AddLine(ImVec2(x - size * 0.34f, y - size * 0.34f), ImVec2(x + size * 0.34f, y + size * 0.34f),
                      IM_COL32(255, 255, 255, 255), size * 0.16f);
        draw->AddLine(ImVec2(x + size * 0.34f, y - size * 0.34f), ImVec2(x - size * 0.34f, y + size * 0.34f),
                      IM_COL32(255, 255, 255, 255), size * 0.16f);
    }
}

void App::draw_mascot(ImDrawList* draw, float x, float y, int mood) {
    const float r = mood > 0 ? 36.0f : 30.0f;
    draw->AddCircleFilled(ImVec2(x, y), r, IM_COL32(255, 214, 120, 255));
    if (mood > 0) {
        draw->AddLine(ImVec2(x - 14, y - 8), ImVec2(x - 4, y - 8), IM_COL32(40, 36, 48, 255), 3.0f);
        draw->AddCircleFilled(ImVec2(x + 10, y - 7), 4.5f, IM_COL32(40, 36, 48, 255));
        draw->AddBezierCubic(ImVec2(x - 16, y + 6), ImVec2(x - 6, y + 22), ImVec2(x + 6, y + 22),
                             ImVec2(x + 16, y + 6), IM_COL32(40, 36, 48, 255), 3.2f);
    } else {
        draw->AddCircleFilled(ImVec2(x - 10, y - 6), 4, IM_COL32(40, 36, 48, 255));
        draw->AddCircleFilled(ImVec2(x + 10, y - 6), 4, IM_COL32(40, 36, 48, 255));
        draw->AddBezierCubic(ImVec2(x - 12, y + 8), ImVec2(x - 4, y + 16), ImVec2(x + 4, y + 16),
                             ImVec2(x + 12, y + 8), IM_COL32(40, 36, 48, 255), 2.5f);
    }
}

void App::draw_confetti(ImDrawList* draw) {
    if (cheer_ <= 0) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    for (int i = 0; i < 28; ++i) {
        const float t = 1.6f - cheer_;
        const float px = vp->WorkPos.x + 40.0f + std::fmod(static_cast<float>(i * 97), vp->WorkSize.x - 80.0f);
        const float py = vp->WorkPos.y + 30.0f + t * (80.0f + static_cast<float>((i * 37) % 220));
        const ImU32 col = (i % 3 == 0) ? IM_COL32(232, 92, 112, 255)
                         : (i % 3 == 1) ? IM_COL32(64, 168, 176, 255)
                                        : IM_COL32(244, 188, 64, 255);
        draw->AddRectFilled(ImVec2(px, py), ImVec2(px + 8, py + 12), col, 2);
    }
}

void App::draw_event_log() {
    char event_log[4096];
#ifdef __EMSCRIPTEN__
    EM_ASM({
        const text = window.sketchEventLog ? window.sketchEventLog() : 'event log: unavailable';
        stringToUTF8(text, $0, 4096);
    }, event_log);
#else
    std::snprintf(event_log, sizeof(event_log), "event log: available in the tablet browser");
#endif
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float log_h = vp->WorkSize.y < 700.0f ? 112.0f : 156.0f;
    ImGui::SetWindowFontScale(0.62f);
    ImGui::TextUnformatted("Raw events (window, capture)");
    const char* src = event_log;
    if (std::strncmp(src, "stroke pairs:", 13) == 0) {
        char pairs[160];
        int n = 0;
        while (src[n] && src[n] != '\n' && n < 159) {
            pairs[n] = src[n];
            ++n;
        }
        pairs[n] = 0;
        ImGui::TextWrapped("%s", pairs);
        src += n;
        if (*src == '\n') ++src;
    }
    ImGui::BeginChild("event-log", ImVec2(0, log_h), ImGuiChildFlags_Borders);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
    while (*src) {
        char line[192];
        int n = 0;
        while (src[n] && src[n] != '\n' && n < 191) {
            line[n] = src[n];
            ++n;
        }
        line[n] = 0;
        ImGui::TextWrapped("%s", line);
        src += n;
        if (*src == '\n') ++src;
    }
    ImGui::PopTextWrapPos();
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    ImGui::SetWindowFontScale(1.0f);
}

void App::draw_details() {
    const PenStats& s = pen_stats();
    ImGui::Text("Events/s %.0f  peak %.0f  hover moves %d", static_cast<double>(pen_event_rate()),
                static_cast<double>(s.peak_rate), s.hover_moves);
    ImGui::Text("Pressure %.3f..%.3f  tilt %.1f..%.1f", static_cast<double>(s.min_pressure),
                static_cast<double>(s.max_pressure), static_cast<double>(s.min_tilt),
                static_cast<double>(s.max_tilt));
    ImGui::Text("Buttons pen=%d touch=%d  barrel %s  eraser %s", s.buttons_or_pen, s.buttons_or_touch,
                s.barrel_seen ? "yes" : "no", s.eraser_seen ? "yes" : "no");
    ImGui::Text("Coalesced %d  predicted %d", s.coalesced_total, s.predicted_total);
    char line[384];
    format_event(line, sizeof(line), pen_last(PointerKind::pen));
    ImGui::TextWrapped("Last pen: %s", line);
    ImGui::TextWrapped("%s", probe_text());
    if (dark_button(log_open_ ? "Hide event log" : "Event log", 180, 36)) log_open_ = !log_open_;
}

void App::draw_wizard() {
    static const char* titles[] = {
        "Soft, then strong",
        "Tip the pen",
        "Float above the page",
        "Side button",
        "Eraser end",
        "Finger tap",
        "Screen check",
    };
    static const char* hints[] = {
        "Draw a line. Press softly first, then press harder.",
        "Keep drawing and lean the pen to the side.",
        "Hold the pen just above the screen. Don't touch yet.",
        "Hold the side button and tap or draw.",
        "If your pen has an eraser end, flip it and touch the page.",
        "Tap with a finger. Fingers make dots, not a pen line.",
        "Looking at this screen's colours. Hang on a moment.",
    };

    if (result_[step_] == 0 && step_passed()) mark_pass();
    if (cheer_ > 0) {
        cheer_ -= ImGui::GetIO().DeltaTime;
        if (cheer_ <= 0 && step_ < 6) begin_step(step_ + 1);
        else if (cheer_ <= 0 && step_ == 6) {
            step_ = 7;
            log_open_ = false;
        }
    }

    ImGui::SetWindowFontScale(1.15f);
    const float width = ImGui::GetContentRegionAvail().x;
    const char* hello = "Let's set up your pen";
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - ImGui::CalcTextSize(hello).x) * 0.5f);
    ImGui::TextUnformatted(hello);

    ImDrawList* dots = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float dots_w = 7 * 22.0f;
    float dx = origin.x + (width - dots_w) * 0.5f + 8.0f;
    for (int i = 0; i < 7; ++i) {
        const ImU32 col = i < step_ || (i == step_ && result_[step_] != 0) ? IM_COL32(46, 160, 96, 255)
                         : i == step_ ? IM_COL32(52, 140, 158, 255)
                                      : IM_COL32(214, 206, 196, 255);
        dots->AddCircleFilled(ImVec2(dx + static_cast<float>(i) * 22.0f, origin.y + 10.0f), i == step_ ? 8.0f : 6.0f,
                              col);
    }
    ImGui::Dummy(ImVec2(width, 24));

    ImGui::SetWindowFontScale(1.9f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - ImGui::CalcTextSize(titles[step_]).x) * 0.5f);
    ImGui::TextUnformatted(titles[step_]);
    ImGui::SetWindowFontScale(1.55f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::TextWrapped("%s", hints[step_]);
    ImGui::PopTextWrapPos();

    if (result_[step_] != 0) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        draw_mark(ImGui::GetWindowDrawList(), p.x + width * 0.5f, p.y + 22.0f, 20.0f, result_[step_]);
        ImGui::Dummy(ImVec2(width, 48));
        ImGui::SetWindowFontScale(1.2f);
        const char* cheer = result_[step_] == 1 ? "You did it!" : "Skipped. That's okay.";
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - ImGui::CalcTextSize(cheer).x) * 0.5f);
        ImGui::TextUnformatted(cheer);
    }

    if (step_ < 6) {
        ImGui::Dummy(ImVec2(0, 8));
        ImGui::SetWindowFontScale(1.15f);
        const char* skip = step_ == 4 ? "Skip - my pen doesn't have this" : "Skip this step";
        const float skip_w = std::min(width, 420.0f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - skip_w) * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 28);
        if (light_button(skip, skip_w, 56)) mark_skip();
        ImGui::PopStyleVar();
    }
    ImGui::SetWindowFontScale(1.0f);
}

void App::draw_summary() {
    const PenStats& s = pen_stats();
    static const char* names[] = {"Pressure", "Tilt", "Hover", "Side button", "Eraser", "Finger", "Screen"};
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float width = ImGui::GetContentRegionAvail().x;
    const bool narrow = vp->WorkSize.x < 980.0f;
    const int cols = narrow ? 4 : 7;
    const float ui = std::clamp(vp->WorkSize.y / 720.0f, 0.78f, 1.0f);

    ImGui::SetWindowFontScale(1.15f * ui);
    const char* ready = "Your pen is ready!";
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - ImGui::CalcTextSize(ready).x) * 0.5f);
    ImGui::TextUnformatted(ready);

    const float cell = width / static_cast<float>(cols);
    ImDrawList* icons = ImGui::GetWindowDrawList();
    ImGui::SetWindowFontScale(0.78f * ui);
    for (int i = 0; i < 7; ++i) {
        const int col = i % cols;
        if (col != 0) ImGui::SameLine(col * cell);
        ImGui::BeginGroup();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        draw_mark(icons, p.x + cell * 0.5f, p.y + 11.0f, 9.0f * ui, result_[i] == 0 ? 3 : result_[i]);
        ImGui::Dummy(ImVec2(cell - 4.0f, 22.0f * ui));
        const float tw = ImGui::CalcTextSize(names[i]).x;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (cell - tw) * 0.5f));
        ImGui::TextUnformatted(names[i]);
        ImGui::EndGroup();
    }

    ImGui::SetWindowFontScale(0.9f * ui);
    ImGui::Text("Pressure %.2f to %.2f     Tilt %.0f to %.0f", static_cast<double>(s.min_pressure),
                static_cast<double>(s.max_pressure), static_cast<double>(s.min_tilt),
                static_cast<double>(s.max_tilt));
#ifdef __EMSCRIPTEN__
    char viewport[96] = "viewport: unavailable";
    EM_ASM({
        const text = window.sketchViewport ? window.sketchViewport() : 'viewport: unavailable';
        stringToUTF8(text, $0, 96);
    }, viewport);
    ImGui::SetWindowFontScale(0.7f * ui);
    ImGui::TextUnformatted(viewport);
#endif

    char lines[24][320];
    int line_count = 0;
    const char* src = probe_text();
    while (*src && line_count < 24) {
        int n = 0;
        while (src[n] && src[n] != '\n' && n < 319) {
            lines[line_count][n] = src[n];
            ++n;
        }
        lines[line_count][n] = 0;
        ++line_count;
        src += n;
        while (*src && *src != '\n') ++src;
        if (*src == '\n') ++src;
    }
    ImGui::SetWindowFontScale(0.58f * ui);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.38f, 0.36f, 0.40f, 1));
    int probe_count = 0;
    char ua_data[320] = "";
    char ua_line[640] = "";
    for (int i = 0; i < line_count; ++i) {
        if (std::strncmp(lines[i], "ua-data:", 8) == 0) {
            wrap_breaks(ua_data, sizeof(ua_data), lines[i]);
        } else if (std::strncmp(lines[i], "ua:", 3) == 0) {
            wrap_breaks(ua_line, sizeof(ua_line), lines[i]);
        } else {
            if (probe_count != i) std::memcpy(lines[probe_count], lines[i], sizeof(lines[i]));
            ++probe_count;
        }
    }
    const int rows = (probe_count + 1) / 2;
    ImGui::Columns(2, "probe", false);
    for (int r = 0; r < rows; ++r) ImGui::TextWrapped("%s", lines[r]);
    ImGui::NextColumn();
    for (int r = rows; r < probe_count; ++r) ImGui::TextWrapped("%s", lines[r]);
    ImGui::Columns(1);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    if (ua_data[0]) ImGui::TextWrapped("%s", ua_data);
    if (ua_line[0]) ImGui::TextWrapped("%s", ua_line);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();

    ImGui::SetWindowFontScale(1.05f * ui);
    const ImVec2 cam = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(cam.x + 2, cam.y + 6), ImVec2(cam.x + 26, cam.y + 22), IM_COL32(52, 140, 158, 255), 3);
    dl->AddRectFilled(ImVec2(cam.x + 8, cam.y + 3), ImVec2(cam.x + 18, cam.y + 8), IM_COL32(52, 140, 158, 255), 2);
    dl->AddCircleFilled(ImVec2(cam.x + 14, cam.y + 14), 4.5f, IM_COL32(252, 248, 240, 255));
    ImGui::Dummy(ImVec2(32, 24));
    ImGui::SameLine();
    ImGui::TextUnformatted("Send this screenshot to Dad");
    ImGui::Dummy(ImVec2(0, 6));
    if (dark_button("Let's draw!", 180, 40)) enter_draw();
    ImGui::SetWindowFontScale(1.0f);
    if (!profile_saved_) save_profile();
}

void App::save_profile() {
    const PenStats& s = pen_stats();
    const char* eraser = result_[4] == 1 ? "yes" : result_[4] == 2 ? "skipped" : "no";
    char json[448];
    std::snprintf(json, sizeof(json),
                  "{\"v\":1,\"pressureMin\":%.4f,\"pressureMax\":%.4f,\"tilt\":%s,\"hover\":%s,"
                  "\"sideButton\":%s,\"eraser\":\"%s\",\"touch\":%s,\"penSeen\":%s}",
                  static_cast<double>(s.min_pressure), static_cast<double>(s.max_pressure),
                  result_[1] == 1 ? "true" : "false", result_[2] == 1 ? "true" : "false",
                  result_[3] == 1 ? "true" : "false", eraser, result_[5] == 1 ? "true" : "false",
                  s.seen_pen ? "true" : "false");
#ifdef __EMSCRIPTEN__
    EM_ASM({
        if (window.sketchSaveProfile) window.sketchSaveProfile(UTF8ToString($0));
    }, json);
#endif
    profile_saved_ = true;
}

void App::draw_test() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled(vp->WorkPos, ImVec2(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y),
                        IM_COL32(252, 248, 240, 255));

    for (const auto& stroke : pen_strokes) {
        if (stroke.size() == 1) {
            const float width = 2.0f + 18.0f * stroke[0].pressure;
            draw->AddCircleFilled(ImVec2(stroke[0].x, stroke[0].y), std::max(2.0f, width * 0.5f),
                                  IM_COL32(18, 16, 22, 255));
            continue;
        }
        for (std::size_t i = 1; i < stroke.size(); ++i) {
            const StrokePoint& a = stroke[i - 1];
            const StrokePoint& b = stroke[i];
            const float width = 2.0f + 18.0f * b.pressure;
            draw->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, b.y), IM_COL32(18, 16, 22, 255), std::max(4.0f, width));
        }
    }
    for (const TouchDot& d : touch_dots) {
        draw->AddCircleFilled(ImVec2(d.x, d.y), 7.0f, IM_COL32(200, 90, 70, 200));
    }
    if (hovering_) {
        draw->AddCircle(ImVec2(hover_x_, hover_y_), 16.0f, IM_COL32(40, 140, 90, 255), 0, 2.5f);
        draw->AddCircleFilled(ImVec2(hover_x_, hover_y_), 3.0f, IM_COL32(40, 140, 90, 255));
    }
    draw_confetti(draw);
    draw_mascot(draw, vp->WorkPos.x + vp->WorkSize.x - 56, vp->WorkPos.y + 56, (cheer_ > 0 || step_ == 7) ? 1 : 0);

    const float want_w = step_ == 7 ? vp->WorkSize.x - 24.0f : (log_open_ ? 720.0f : 640.0f);
    const float card_w = std::min(want_w, vp->WorkSize.x - 24.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + (step_ == 7 ? 8.0f : 18.0f)),
                            ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    if (log_open_) ImGui::SetNextWindowSize(ImVec2(card_w, vp->WorkSize.y - 28.0f), ImGuiCond_Always);
    else ImGui::SetNextWindowSize(ImVec2(card_w, 0), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, step_ == 7 ? ImVec2(14, 8) : ImVec2(28, 22));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 28);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 22);
    ImGuiWindowFlags card_flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar;
    if (!log_open_) card_flags |= ImGuiWindowFlags_AlwaysAutoResize;
    ImGui::Begin("Pen setup", nullptr, card_flags);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 18);
    const float btn_h = step_ == 7 ? 32.0f : 40.0f;
    if (dark_button("Draw", 88, btn_h)) {
        enter_draw();
        stroking = false;
    }
    ImGui::SameLine();
    if (dark_button(details_ ? "Hide details" : "Details", 140, btn_h)) details_ = !details_;
    ImGui::SameLine();
    if (dark_button("Clear page", 120, btn_h)) {
        pen_strokes.clear();
        end_stroke();
        touch_dots.clear();
    }
    ImGui::PopStyleVar();

    if (step_ < 7) draw_wizard();
    else draw_summary();
    if (details_) {
        ImGui::Separator();
        draw_details();
    }
    if (log_open_) {
        ImGui::Separator();
        draw_event_log();
    }
    ImGui::End();
    ImGui::PopStyleVar(3);

    const PenStats& s = pen_stats();
    std::snprintf(debug_, sizeof(debug_),
                  "test=1 step=%d cheer=%.2f r0=%d r1=%d r2=%d r3=%d r4=%d r5=%d r6=%d "
                  "hover_moves=%d pmin=%.3f pmax=%.3f tmin=%.1f tmax=%.1f barrel=%d eraser=%d "
                  "buttons_pen=%d seen_touch=%d pen_pts=%zu strokes=%zu touch_pts=%zu log=%d\nprobe %s\n",
                  step_, static_cast<double>(cheer_), result_[0], result_[1], result_[2], result_[3],
                  result_[4], result_[5], result_[6], s.hover_moves, static_cast<double>(s.min_pressure),
                  static_cast<double>(s.max_pressure), static_cast<double>(s.min_tilt),
                  static_cast<double>(s.max_tilt), s.barrel_seen ? 1 : 0, s.eraser_seen ? 1 : 0,
                  s.buttons_or_pen, s.seen_touch ? 1 : 0, pen_point_count(), pen_strokes.size(),
                  touch_dots.size(), log_open_ ? 1 : 0, probe_text());
#ifdef __EMSCRIPTEN__
    if (profile_saved_) {
        const int n = EM_ASM_INT({
            const s = window.sketchLoadProfile ? window.sketchLoadProfile() : "";
            return s.length;
        });
        std::snprintf(debug_ + std::strlen(debug_), sizeof(debug_) - std::strlen(debug_), "profile_len=%d\n", n);
    }
#endif
}

void App::load_profile() {
    char json[512] = "";
#ifdef __EMSCRIPTEN__
    EM_ASM({
        const text = window.sketchLoadProfile ? window.sketchLoadProfile() : "";
        stringToUTF8(text, $0, 512);
    }, json);
#endif
    if (json[0] == 0) {
        finger_draws_ = true;
        return;
    }
    auto flag = [&](const char* key) {
        const char* at = std::strstr(json, key);
        return at != nullptr && std::strstr(at, "true") != nullptr &&
               std::strstr(at, "true") < at + 24;
    };
    const char* pmin = std::strstr(json, "\"pressureMin\":");
    const char* pmax = std::strstr(json, "\"pressureMax\":");
    if (pmin) pressure_min_ = std::strtof(pmin + 14, nullptr);
    if (pmax) pressure_max_ = std::strtof(pmax + 14, nullptr);
    profile_hover_ = flag("\"hover\":");
    profile_side_button_ = flag("\"sideButton\":");
    profile_pen_seen_ = flag("\"penSeen\":") || pressure_max_ > 0.0f;
    finger_draws_ = !profile_pen_seen_;
    if (canvas_) {
        canvas_->set_pressure_range(pressure_min_, pressure_max_ > 0 ? pressure_max_ : 1.0f);
        canvas_->set_side_eraser(profile_side_button_);
    }
}

void App::set_brush(int kind) {
    if (canvas_ && kind >= 0 && kind <= 4) canvas_->set_brush(static_cast<BrushKind>(kind));
}

void App::clear_canvas() {
    if (canvas_) canvas_->clear();
}

void App::undo() {
    if (canvas_ && canvas_->undo()) tour_did_undo_ = true;
}

void App::redo() {
    if (canvas_ && canvas_->redo()) tour_did_undo_ = true;
}

bool App::import_rgba(const unsigned char* rgba, int width, int height) {
    return canvas_ && canvas_->import_image(rgba, width, height);
}

bool App::write_layer_rgba(int index, const unsigned char* rgba, int width, int height) {
    if (!canvas_) return false;
    if (canvas_->stroke_count() > 0) return false;
    while (canvas_->layer_count() <= index) {
        if (canvas_->add_layer() < 0) return false;
    }
    LayerPixels pixels;
    pixels.width = width;
    pixels.height = height;
    pixels.rgba.assign(rgba, rgba + static_cast<std::size_t>(width * height * 4));
    return canvas_->write_layer(index, pixels);
}

void App::restore_done() { restore_pending_ = false; }

void App::set_layer_visible(int index, bool visible) {
    if (canvas_) canvas_->set_layer_visible(index, visible);
}

void App::set_layer_opacity(int index, float opacity) {
    if (canvas_) canvas_->set_layer_opacity(index, opacity);
}

void App::select_layer(int index) {
    if (canvas_) canvas_->select_layer(index);
}

void App::save_drawing() {
    if (!canvas_ || canvas_->layer_count() <= 0) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({
        if (window.sketchBeginSave) window.sketchBeginSave($0, $1, $2, $3);
    }, canvas_->active_layer(), static_cast<int>(canvas_->brush()), static_cast<double>(canvas_->size()),
       static_cast<double>(canvas_->opacity()));
    const int src_w = canvas_->pixel_width();
    const int src_h = canvas_->pixel_height();
    const int long_side = std::max(src_w, src_h);
    const float scale = long_side > 256 ? 256.0f / static_cast<float>(long_side) : 1.0f;
    const int tw = src_w > 0 ? std::max(1, static_cast<int>(src_w * scale)) : 0;
    const int th = src_h > 0 ? std::max(1, static_cast<int>(src_h * scale)) : 0;
    std::vector<unsigned char> small;
    if (tw > 0 && th > 0) {
        small.assign(static_cast<std::size_t>(tw * th * 4), 255);
        for (int i = 0; i < tw * th; ++i) {
            small[static_cast<std::size_t>(i * 4 + 0)] = 250;
            small[static_cast<std::size_t>(i * 4 + 1)] = 245;
            small[static_cast<std::size_t>(i * 4 + 2)] = 237;
        }
    }
    for (int i = 0; i < canvas_->layer_count(); ++i) {
        LayerPixels pixels;
        if (!canvas_->read_layer(i, pixels)) continue;
        const CanvasLayer& layer = canvas_->layer(i);
        EM_ASM({
            if (window.sketchPushSaveLayer)
                window.sketchPushSaveLayer($0, $1, $2, $3, $4, $5);
        }, pixels.rgba.data(), static_cast<int>(pixels.rgba.size()), pixels.width, pixels.height,
           layer.visible ? 1 : 0, static_cast<double>(layer.opacity));
        if (!small.empty() && layer.visible) blend_thumbnail(small, tw, th, pixels, layer);
    }
    if (!small.empty()) save_thumbnail(small, tw, th);
    EM_ASM({
        if (window.sketchFinishSave) window.sketchFinishSave();
    });
#endif
    save_soon_ = false;
}

void App::download_png() {
    if (!canvas_) return;
    LayerPixels pixels;
    if (!canvas_->export_flat(pixels, nullptr)) return;
    std::vector<unsigned char> png;
    if (!write_png_rgba8(pixels.width, pixels.height, pixels.rgba.data(), png)) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({
        const name = window.sketchPngName ? window.sketchPngName(false) : 'sketchbook.png';
        if (window.sketchDownloadBytes) window.sketchDownloadBytes($0, $1, name);
    }, png.data(), static_cast<int>(png.size()));
#endif
}

void App::download_png_sharp() {
    if (!canvas_) return;
    LayerPixels pixels;
    std::vector<std::uint16_t> wide;
    if (!canvas_->export_flat(pixels, &wide)) return;
    std::vector<unsigned char> png;
    if (!write_png_rgba16(pixels.width, pixels.height, wide.data(), png)) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({
        const name = window.sketchPngName ? window.sketchPngName(true) : 'sketchbook-sharp.png';
        if (window.sketchDownloadBytes) window.sketchDownloadBytes($0, $1, name);
    }, png.data(), static_cast<int>(png.size()));
#endif
}

void App::share_png() {
    if (!canvas_ || !share_ok_) return;
    LayerPixels pixels;
    if (!canvas_->export_flat(pixels, nullptr)) return;
    std::vector<unsigned char> png;
    if (!write_png_rgba8(pixels.width, pixels.height, pixels.rgba.data(), png)) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({
        const name = window.sketchPngName ? window.sketchPngName(false) : 'sketchbook.png';
        if (window.sketchShareBytes) window.sketchShareBytes($0, $1, name);
    }, png.data(), static_cast<int>(png.size()));
#endif
}

void App::reset_document() {
    if (canvas_) canvas_->reset_document();
}

int App::add_layer() {
    return canvas_ ? canvas_->add_layer() : -1;
}

void App::remember_colour(CanvasColor colour) {
    for (int i = 0; i < recent_count_; ++i) {
        if (std::fabs(recent_[i].r - colour.r) < 0.01f && std::fabs(recent_[i].g - colour.g) < 0.01f &&
            std::fabs(recent_[i].b - colour.b) < 0.01f) {
            const CanvasColor hit = recent_[i];
            for (int j = i; j > 0; --j) recent_[j] = recent_[j - 1];
            recent_[0] = hit;
            return;
        }
    }
    const int last = std::min(recent_count_, 7);
    for (int i = last; i > 0; --i) recent_[i] = recent_[i - 1];
    recent_[0] = colour;
    if (recent_count_ < 8) ++recent_count_;
#ifdef __EMSCRIPTEN__
    char json[512];
    int n = std::snprintf(json, sizeof(json), "[");
    for (int i = 0; i < recent_count_ && n > 0 && n < static_cast<int>(sizeof(json)) - 32; ++i) {
        n += std::snprintf(json + n, sizeof(json) - static_cast<std::size_t>(n), "%s[%.3f,%.3f,%.3f]",
                           i ? "," : "", static_cast<double>(recent_[i].r), static_cast<double>(recent_[i].g),
                           static_cast<double>(recent_[i].b));
    }
    if (n > 0 && n < static_cast<int>(sizeof(json)) - 2) std::snprintf(json + n, sizeof(json) - static_cast<std::size_t>(n), "]");
    EM_ASM({
        if (window.sketchSaveRecent) window.sketchSaveRecent(UTF8ToString($0));
    }, json);
#endif
}

void App::apply_colour(CanvasColor colour, bool remember) {
    if (canvas_) canvas_->set_color(colour);
    const float peak = std::max(colour.r, std::max(colour.g, colour.b));
    if (peak > 1.0f) picker_bright_ = peak;
    else if (remember) picker_bright_ = 1.0f;
    rgb_to_hsv(colour.r / std::max(picker_bright_, 0.001f), colour.g / std::max(picker_bright_, 0.001f),
               colour.b / std::max(picker_bright_, 0.001f), &picker_h_, &picker_s_, &picker_v_);
    std::snprintf(hex_buf_, sizeof(hex_buf_), "#%02X%02X%02X",
                  static_cast<int>(std::clamp(colour.r, 0.0f, 1.0f) * 255.0f + 0.5f),
                  static_cast<int>(std::clamp(colour.g, 0.0f, 1.0f) * 255.0f + 0.5f),
                  static_cast<int>(std::clamp(colour.b, 0.0f, 1.0f) * 255.0f + 0.5f));
    (void)remember;
    if (canvas_) canvas_->mark_dirty();
}

bool App::same_colour(CanvasColor a, CanvasColor b) const {
    return std::fabs(a.r - b.r) < 0.01f && std::fabs(a.g - b.g) < 0.01f && std::fabs(a.b - b.b) < 0.01f;
}

void App::load_favourites() {
    favourites_loaded_ = true;
    favourite_count_ = 0;
#ifdef __EMSCRIPTEN__
    char text[1024] = "";
    EM_ASM({
        const value = window.sketchLoadFavourites ? window.sketchLoadFavourites() : "[]";
        stringToUTF8(value, $0, 1024);
    }, text);
    const char* p = text;
    while (*p && favourite_count_ < 16) {
        float r = 0, g = 0, b = 0;
        if (std::sscanf(p, "[%f,%f,%f]", &r, &g, &b) == 3) favourites_[favourite_count_++] = {r, g, b, 1};
        const char* next = std::strchr(p + 1, '[');
        if (!next) break;
        p = next;
    }
#endif
}

void App::save_favourites() {
#ifdef __EMSCRIPTEN__
    char json[1024];
    int n = std::snprintf(json, sizeof(json), "[");
    for (int i = 0; i < favourite_count_ && n > 0 && n < static_cast<int>(sizeof(json)) - 40; ++i) {
        n += std::snprintf(json + n, sizeof(json) - static_cast<std::size_t>(n), "%s[%.3f,%.3f,%.3f]", i ? "," : "",
                           static_cast<double>(favourites_[i].r), static_cast<double>(favourites_[i].g),
                           static_cast<double>(favourites_[i].b));
    }
    if (n > 0 && n < static_cast<int>(sizeof(json)) - 2)
        std::snprintf(json + n, sizeof(json) - static_cast<std::size_t>(n), "]");
    EM_ASM({
        if (window.sketchSaveFavourites) window.sketchSaveFavourites(UTF8ToString($0));
    }, json);
#endif
}

void App::pin_favourite(CanvasColor colour) {
    for (int i = 0; i < favourite_count_; ++i)
        if (same_colour(favourites_[i], colour)) return;
    if (favourite_count_ >= 16) return;
    favourites_[favourite_count_++] = colour;
    save_favourites();
}

bool App::draw_colour_chip(const char* id, CanvasColor colour, float size) {
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(std::min(colour.r, 1.0f), std::min(colour.g, 1.0f), std::min(colour.b, 1.0f), 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(std::min(colour.r, 1.0f), std::min(colour.g, 1.0f), std::min(colour.b, 1.0f), 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(std::min(colour.r, 1.0f), std::min(colour.g, 1.0f), std::min(colour.b, 1.0f), 1));
    const bool picked = ImGui::Button("##chip", ImVec2(size, size));
    if (picked) apply_colour(colour, false);
    if (std::max(colour.r, std::max(colour.g, colour.b)) > 1.01f) {
        const ImVec2 a = ImGui::GetItemRectMin();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(a.x + size - 8.0f, a.y + 8.0f), 4.0f, IM_COL32(255, 236, 160, 255));
    }
    ImGui::PopStyleColor(3);
    ImGui::PopID();
    return picked;
}

namespace {
enum class Icon {
    drop, glow, lighter, darker, close, warm, cool,
    pencil, ink, marker, airbrush, eraser, clear, setup,
    undo, redo, layers, picture, more, add, up, down, trash, save, forget,
    gallery, share, heart, copy, open
};

void draw_icon(ImDrawList* draw, Icon icon, ImVec2 c, float s, ImU32 col) {
    if (icon == Icon::drop) {
        draw->AddLine(ImVec2(c.x - s * 0.15f, c.y - s * 0.35f), ImVec2(c.x + s * 0.28f, c.y + s * 0.05f), col, 2.4f);
        draw->AddCircleFilled(ImVec2(c.x - s * 0.22f, c.y + s * 0.22f), s * 0.16f, col);
    } else if (icon == Icon::glow) {
        draw->AddCircle(c, s * 0.28f, col, 0, 2.0f);
        draw->AddCircleFilled(c, s * 0.12f, col);
        draw->AddLine(ImVec2(c.x, c.y - s * 0.42f), ImVec2(c.x, c.y - s * 0.30f), col, 2.0f);
        draw->AddLine(ImVec2(c.x + s * 0.42f, c.y), ImVec2(c.x + s * 0.30f, c.y), col, 2.0f);
    } else if (icon == Icon::lighter) {
        draw->AddTriangleFilled(ImVec2(c.x, c.y - s * 0.28f), ImVec2(c.x - s * 0.22f, c.y + s * 0.18f),
                                ImVec2(c.x + s * 0.22f, c.y + s * 0.18f), col);
    } else if (icon == Icon::darker) {
        draw->AddTriangleFilled(ImVec2(c.x, c.y + s * 0.28f), ImVec2(c.x - s * 0.22f, c.y - s * 0.18f),
                                ImVec2(c.x + s * 0.22f, c.y - s * 0.18f), col);
    } else if (icon == Icon::close) {
        draw->AddLine(ImVec2(c.x - s * 0.22f, c.y - s * 0.22f), ImVec2(c.x + s * 0.22f, c.y + s * 0.22f), col, 2.6f);
        draw->AddLine(ImVec2(c.x + s * 0.22f, c.y - s * 0.22f), ImVec2(c.x - s * 0.22f, c.y + s * 0.22f), col, 2.6f);
    } else if (icon == Icon::warm) {
        draw->AddCircleFilled(c, s * 0.18f, col);
        draw->AddLine(ImVec2(c.x - s * 0.32f, c.y), ImVec2(c.x + s * 0.32f, c.y), col, 2.0f);
    } else if (icon == Icon::pencil) {
        draw->AddLine(ImVec2(c.x - s * 0.22f, c.y + s * 0.24f), ImVec2(c.x + s * 0.18f, c.y - s * 0.22f), col, 3.0f);
        draw->AddTriangleFilled(ImVec2(c.x - s * 0.28f, c.y + s * 0.30f), ImVec2(c.x - s * 0.16f, c.y + s * 0.18f),
                                ImVec2(c.x - s * 0.22f, c.y + s * 0.12f), col);
    } else if (icon == Icon::ink) {
        draw->AddLine(ImVec2(c.x - s * 0.06f, c.y - s * 0.28f), ImVec2(c.x + s * 0.10f, c.y + s * 0.08f), col, 3.0f);
        draw->AddCircleFilled(ImVec2(c.x + s * 0.12f, c.y + s * 0.18f), s * 0.12f, col);
    } else if (icon == Icon::marker) {
        draw->AddRectFilled(ImVec2(c.x - s * 0.10f, c.y - s * 0.28f), ImVec2(c.x + s * 0.10f, c.y + s * 0.10f), col, 3.0f);
        draw->AddTriangleFilled(ImVec2(c.x - s * 0.10f, c.y + s * 0.10f), ImVec2(c.x + s * 0.10f, c.y + s * 0.10f),
                                ImVec2(c.x, c.y + s * 0.30f), col);
    } else if (icon == Icon::airbrush) {
        draw->AddCircle(c, s * 0.10f, col, 0, 2.0f);
        draw->AddCircle(c, s * 0.20f, col, 0, 1.6f);
        draw->AddCircle(c, s * 0.30f, col, 0, 1.4f);
    } else if (icon == Icon::eraser) {
        draw->AddRectFilled(ImVec2(c.x - s * 0.24f, c.y - s * 0.12f), ImVec2(c.x + s * 0.24f, c.y + s * 0.16f), col, 4.0f);
        draw->AddLine(ImVec2(c.x - s * 0.24f, c.y + s * 0.22f), ImVec2(c.x + s * 0.24f, c.y + s * 0.22f), col, 2.0f);
    } else if (icon == Icon::clear) {
        draw->AddRect(ImVec2(c.x - s * 0.24f, c.y - s * 0.20f), ImVec2(c.x + s * 0.24f, c.y + s * 0.22f), col, 3.0f, 0, 2.0f);
        draw->AddLine(ImVec2(c.x - s * 0.12f, c.y), ImVec2(c.x + s * 0.12f, c.y), col, 2.0f);
    } else if (icon == Icon::setup) {
        draw->AddCircle(c, s * 0.16f, col, 0, 2.2f);
        draw->AddCircleFilled(c, s * 0.06f, col);
        for (int i = 0; i < 6; ++i) {
            const float a = static_cast<float>(i) * 1.0472f;
            draw->AddLine(ImVec2(c.x + std::cos(a) * s * 0.20f, c.y + std::sin(a) * s * 0.20f),
                          ImVec2(c.x + std::cos(a) * s * 0.32f, c.y + std::sin(a) * s * 0.32f), col, 2.2f);
        }
    } else if (icon == Icon::undo || icon == Icon::redo) {
        const float dir = icon == Icon::undo ? -1.0f : 1.0f;
        draw->PathArcTo(ImVec2(c.x - dir * s * 0.02f, c.y + s * 0.04f), s * 0.20f,
                        icon == Icon::undo ? 3.6f : -0.4f, icon == Icon::undo ? 6.4f : 2.4f, 12);
        draw->PathStroke(col, 0, 2.4f);
        const float tip = c.x + dir * s * 0.26f;
        draw->AddTriangleFilled(ImVec2(tip, c.y - s * 0.02f),
                                ImVec2(tip - dir * s * 0.16f, c.y - s * 0.16f),
                                ImVec2(tip - dir * s * 0.16f, c.y + s * 0.12f), col);
    } else if (icon == Icon::layers) {
        draw->AddRect(ImVec2(c.x - s * 0.22f, c.y - s * 0.06f), ImVec2(c.x + s * 0.16f, c.y + s * 0.24f), col, 2.0f, 0, 2.0f);
        draw->AddRect(ImVec2(c.x - s * 0.12f, c.y - s * 0.22f), ImVec2(c.x + s * 0.26f, c.y + s * 0.08f), col, 2.0f, 0, 2.0f);
    } else if (icon == Icon::picture) {
        draw->AddRect(ImVec2(c.x - s * 0.26f, c.y - s * 0.20f), ImVec2(c.x + s * 0.26f, c.y + s * 0.22f), col, 3.0f, 0, 2.0f);
        draw->AddCircleFilled(ImVec2(c.x - s * 0.10f, c.y - s * 0.06f), s * 0.05f, col);
        draw->AddTriangleFilled(ImVec2(c.x - s * 0.18f, c.y + s * 0.14f), ImVec2(c.x + s * 0.02f, c.y - s * 0.02f),
                                ImVec2(c.x + s * 0.20f, c.y + s * 0.14f), col);
    } else if (icon == Icon::more) {
        draw->AddCircleFilled(ImVec2(c.x - s * 0.18f, c.y), s * 0.05f, col);
        draw->AddCircleFilled(c, s * 0.05f, col);
        draw->AddCircleFilled(ImVec2(c.x + s * 0.18f, c.y), s * 0.05f, col);
    } else if (icon == Icon::add) {
        draw->AddLine(ImVec2(c.x - s * 0.20f, c.y), ImVec2(c.x + s * 0.20f, c.y), col, 2.6f);
        draw->AddLine(ImVec2(c.x, c.y - s * 0.20f), ImVec2(c.x, c.y + s * 0.20f), col, 2.6f);
    } else if (icon == Icon::up) {
        draw->AddTriangleFilled(ImVec2(c.x, c.y - s * 0.22f), ImVec2(c.x - s * 0.18f, c.y + s * 0.14f),
                                ImVec2(c.x + s * 0.18f, c.y + s * 0.14f), col);
    } else if (icon == Icon::down) {
        draw->AddTriangleFilled(ImVec2(c.x, c.y + s * 0.22f), ImVec2(c.x - s * 0.18f, c.y - s * 0.14f),
                                ImVec2(c.x + s * 0.18f, c.y - s * 0.14f), col);
    } else if (icon == Icon::trash) {
        draw->AddRect(ImVec2(c.x - s * 0.16f, c.y - s * 0.08f), ImVec2(c.x + s * 0.16f, c.y + s * 0.24f), col, 2.0f, 0, 2.0f);
        draw->AddLine(ImVec2(c.x - s * 0.22f, c.y - s * 0.12f), ImVec2(c.x + s * 0.22f, c.y - s * 0.12f), col, 2.2f);
    } else if (icon == Icon::gallery) {
        draw->AddRect(ImVec2(c.x - s * 0.26f, c.y - s * 0.18f), ImVec2(c.x + s * 0.10f, c.y + s * 0.22f), col, 2.0f, 0, 2.0f);
        draw->AddRect(ImVec2(c.x - s * 0.10f, c.y - s * 0.24f), ImVec2(c.x + s * 0.26f, c.y + s * 0.16f), col, 2.0f, 0, 2.0f);
    } else if (icon == Icon::share) {
        draw->AddCircleFilled(ImVec2(c.x - s * 0.16f, c.y), s * 0.07f, col);
        draw->AddCircleFilled(ImVec2(c.x + s * 0.16f, c.y - s * 0.16f), s * 0.07f, col);
        draw->AddCircleFilled(ImVec2(c.x + s * 0.16f, c.y + s * 0.16f), s * 0.07f, col);
        draw->AddLine(ImVec2(c.x - s * 0.10f, c.y - s * 0.04f), ImVec2(c.x + s * 0.10f, c.y - s * 0.14f), col, 2.0f);
        draw->AddLine(ImVec2(c.x - s * 0.10f, c.y + s * 0.04f), ImVec2(c.x + s * 0.10f, c.y + s * 0.14f), col, 2.0f);
    } else if (icon == Icon::heart) {
        draw->AddCircleFilled(ImVec2(c.x - s * 0.08f, c.y - s * 0.06f), s * 0.10f, col);
        draw->AddCircleFilled(ImVec2(c.x + s * 0.08f, c.y - s * 0.06f), s * 0.10f, col);
        draw->AddTriangleFilled(ImVec2(c.x - s * 0.18f, c.y - s * 0.02f), ImVec2(c.x + s * 0.18f, c.y - s * 0.02f),
                                ImVec2(c.x, c.y + s * 0.22f), col);
    } else if (icon == Icon::save) {
        draw->AddRect(ImVec2(c.x - s * 0.22f, c.y - s * 0.22f), ImVec2(c.x + s * 0.22f, c.y + s * 0.22f), col, 3.0f, 0, 2.0f);
        draw->AddRectFilled(ImVec2(c.x - s * 0.10f, c.y - s * 0.22f), ImVec2(c.x + s * 0.10f, c.y - s * 0.04f), col);
    } else if (icon == Icon::forget) {
        draw->AddCircle(c, s * 0.24f, col, 0, 2.2f);
        draw->AddLine(ImVec2(c.x - s * 0.12f, c.y - s * 0.12f), ImVec2(c.x + s * 0.12f, c.y + s * 0.12f), col, 2.4f);
        draw->AddLine(ImVec2(c.x + s * 0.12f, c.y - s * 0.12f), ImVec2(c.x - s * 0.12f, c.y + s * 0.12f), col, 2.4f);
    } else if (icon == Icon::copy) {
        draw->AddRect(ImVec2(c.x - s * 0.20f, c.y - s * 0.08f), ImVec2(c.x + s * 0.08f, c.y + s * 0.22f), col, 2.0f, 0, 2.0f);
        draw->AddRect(ImVec2(c.x - s * 0.08f, c.y - s * 0.22f), ImVec2(c.x + s * 0.20f, c.y + s * 0.08f), col, 2.0f, 0, 2.0f);
    } else if (icon == Icon::open) {
        draw->AddRect(ImVec2(c.x - s * 0.22f, c.y - s * 0.16f), ImVec2(c.x + s * 0.10f, c.y + s * 0.20f), col, 2.0f, 0, 2.0f);
        draw->AddLine(ImVec2(c.x - s * 0.02f, c.y), ImVec2(c.x + s * 0.24f, c.y), col, 2.2f);
        draw->AddLine(ImVec2(c.x + s * 0.10f, c.y - s * 0.12f), ImVec2(c.x + s * 0.24f, c.y), col, 2.2f);
        draw->AddLine(ImVec2(c.x + s * 0.10f, c.y + s * 0.12f), ImVec2(c.x + s * 0.24f, c.y), col, 2.2f);
    } else {
        draw->AddRect(ImVec2(c.x - s * 0.22f, c.y - s * 0.22f), ImVec2(c.x + s * 0.22f, c.y + s * 0.22f), col, 3.0f, 0,
                      2.0f);
    }
}

float toolbar_content_width(float view_w) {
    const ImGuiStyle& style = ImGui::GetStyle();
    return std::max(44.0f, view_w - 16.0f - style.WindowPadding.x * 2.0f);
}

int wrapped_rows(int count, float item_w, float content_w) {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const int per_row = std::max(1, static_cast<int>((content_w + spacing) / (item_w + spacing)));
    return (count + per_row - 1) / per_row;
}

float toolbar_height(float view_w) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float content_w = toolbar_content_width(view_w);
    const float btn = 44.0f;
    const int button_rows = wrapped_rows(16, btn, content_w);
    const float frame_h = ImGui::GetFrameHeight();
    const float size_w = std::min(220.0f, content_w * 0.45f) + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Size").x;
    const float opacity_w =
        std::min(220.0f, content_w * 0.7f) + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Opacity").x;
    const int slider_rows = size_w + style.ItemSpacing.x + opacity_w <= content_w ? 1 : 2;
    float height = style.WindowPadding.y * 2.0f;
    height += button_rows * btn + std::max(0, button_rows - 1) * style.ItemSpacing.y;
    height += style.ItemSpacing.y + slider_rows * frame_h + std::max(0, slider_rows - 1) * style.ItemSpacing.y;
    height += style.ItemSpacing.y + btn;
    return height;
}

void clamp_panel(float* x, float* y, float* w, float* h, const ImGuiViewport* vp, float bar_h) {
    const float margin = 8.0f;
    *w = std::min(*w, std::max(44.0f, vp->WorkSize.x - 16.0f));
    *h = std::min(*h, std::max(44.0f, vp->WorkSize.y - 16.0f));
    const float min_x = vp->WorkPos.x + margin;
    const float min_y = vp->WorkPos.y + margin;
    const float max_x = vp->WorkPos.x + vp->WorkSize.x - margin - *w;
    const float max_y = vp->WorkPos.y + vp->WorkSize.y - margin - *h;
    *x = std::clamp(*x, min_x, std::max(min_x, max_x));
    *y = std::clamp(*y, min_y, std::max(min_y, max_y));
    const float toolbar_top = vp->WorkPos.y + vp->WorkSize.y - bar_h - margin;
    if (*h <= toolbar_top - min_y && *y + *h > toolbar_top) *y = std::max(min_y, toolbar_top - *h);
}

bool flow_same_line(float width) {
    const float right = ImGui::GetItemRectMax().x;
    const float limit = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    if (right + ImGui::GetStyle().ItemSpacing.x + width <= limit + 0.5f) {
        ImGui::SameLine();
        return true;
    }
    return false;
}

bool labeled_icon_button(const char* id, Icon icon, const char* label, float width, bool danger, const char* tip) {
    ImGui::PushID(id);
    if (danger) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.28f, 0.30f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.80f, 0.34f, 0.36f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.62f, 0.22f, 0.24f, 1));
    }
    const float height = 64.0f;
    const bool pressed = ImGui::Button("##lab", ImVec2(width, height));
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    const ImU32 ink = danger ? IM_COL32(255, 246, 242, 255) : IM_COL32(250, 247, 240, 255);
    if (!danger) {
        ImGui::GetWindowDrawList()->AddRectFilled(a, b, IM_COL32(36, 92, 112, 255), 10.0f);
    }
    draw_icon(ImGui::GetWindowDrawList(), icon, ImVec2((a.x + b.x) * 0.5f, a.y + 22.0f), 36.0f, ink);
    const ImVec2 text = ImGui::CalcTextSize(label);
    ImGui::GetWindowDrawList()->PushClipRect(a, b, true);
    ImGui::GetWindowDrawList()->AddText(ImVec2((a.x + b.x - text.x) * 0.5f, b.y - text.y - 6.0f), ink, label);
    ImGui::GetWindowDrawList()->PopClipRect();
    if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    if (danger) ImGui::PopStyleColor(3);
    ImGui::PopID();
    return pressed;
}

bool icon_button(const char* id, Icon icon, float size, bool on, const char* tip = nullptr) {
    ImGui::PushID(id);
    const bool pressed = ImGui::Button("##i", ImVec2(size, size));
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    draw_icon(ImGui::GetWindowDrawList(), icon, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), size, IM_COL32(250, 247, 240, 255));
    if (on) ImGui::GetWindowDrawList()->AddRect(a, b, IM_COL32(232, 148, 48, 255), 12.0f, 0, 3.0f);
    if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    ImGui::PopID();
    return pressed;
}
}  // namespace

void App::show_picker(bool open) {
    picker_open_ = open;
    if (!open || !canvas_) return;
    picker_old_ = canvas_->color();
    const float peak = std::max(picker_old_.r, std::max(picker_old_.g, picker_old_.b));
    picker_bright_ = peak > 1.0f ? peak : 1.0f;
    rgb_to_hsv(picker_old_.r / picker_bright_, picker_old_.g / picker_bright_, picker_old_.b / picker_bright_,
               &picker_h_, &picker_s_, &picker_v_);
}

void App::note_layout(const char* name) {
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    const std::size_t used = std::strlen(layout_debug_);
    if (used + 80 >= sizeof(layout_debug_)) return;
    std::snprintf(layout_debug_ + used, sizeof(layout_debug_) - used, "%s=%.1f,%.1f,%.1f,%.1f\n", name, a.x, a.y,
                  b.x - a.x, b.y - a.y);
}

void App::note_window(const char* name) {
    const ImVec2 p = ImGui::GetWindowPos();
    const ImVec2 s = ImGui::GetWindowSize();
    const std::size_t used = std::strlen(layout_debug_);
    if (used + 80 >= sizeof(layout_debug_)) return;
    std::snprintf(layout_debug_ + used, sizeof(layout_debug_) - used, "%s=%.1f,%.1f,%.1f,%.1f\n", name, p.x, p.y, s.x,
                  s.y);
}

void App::load_panels() {
    panels_loaded_ = true;
#ifdef __EMSCRIPTEN__
    char text[256] = "";
    EM_ASM({
        const value = window.sketchLoadPanels ? window.sketchLoadPanels() : "";
        stringToUTF8(value, $0, 256);
    }, text);
    float x = 0, y = 0;
    if (std::sscanf(text, "layers=%f,%f", &x, &y) == 2 && (x != 0.0f || y != 0.0f)) {
        panel_x_[0] = x;
        panel_y_[0] = y;
        panel_set_[0] = true;
    }
    const char* more = std::strstr(text, "more=");
    if (more && std::sscanf(more, "more=%f,%f", &x, &y) == 2 && (x != 0.0f || y != 0.0f)) {
        panel_x_[1] = x;
        panel_y_[1] = y;
        panel_set_[1] = true;
    }
    const char* picker = std::strstr(text, "picker=");
    if (picker && std::sscanf(picker, "picker=%f,%f", &x, &y) == 2 && (x != 0.0f || y != 0.0f)) {
        panel_x_[2] = x;
        panel_y_[2] = y;
        panel_set_[2] = true;
    }
#endif
}

void App::save_panels() {
#ifdef __EMSCRIPTEN__
    char text[192];
    text[0] = 0;
    const char* names[] = {"layers", "more", "picker"};
    for (int i = 0; i < 3; ++i) {
        if (!panel_set_[i]) continue;
        const std::size_t used = std::strlen(text);
        std::snprintf(text + used, sizeof(text) - used, "%s%s=%.1f,%.1f", used ? ";" : "", names[i], panel_x_[i],
                      panel_y_[i]);
    }
    EM_ASM({
        if (window.sketchSavePanels) window.sketchSavePanels(UTF8ToString($0));
    }, text);
#endif
}

void App::remember_panel(int panel) {
    const ImVec2 p = ImGui::GetWindowPos();
    const ImVec2 s = ImGui::GetWindowSize();
    panel_x_[panel] = p.x;
    panel_y_[panel] = p.y;
    panel_w_[panel] = s.x;
    panel_h_[panel] = s.y;
    panel_drawn_[panel] = true;
}

bool App::pointer_on_panel(float x, float y) const {
    for (int i = 0; i < 3; ++i) {
        if (!panel_drawn_[i]) continue;
        if (x >= panel_x_[i] && y >= panel_y_[i] && x <= panel_x_[i] + panel_w_[i] && y <= panel_y_[i] + panel_h_[i])
            return true;
    }
    return false;
}

void App::draw_panel_grip(const char* id, const char* title, int panel, float* x, float* y) {
    const float width = std::max(44.0f, ImGui::GetContentRegionAvail().x);
    ImGui::InvisibleButton(id, ImVec2(width, 44.0f));
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(a, b, IM_COL32(232, 222, 206, 255), 10.0f);
    draw->AddText(ImVec2(a.x + 10.0f, a.y + (44.0f - ImGui::GetFontSize()) * 0.5f), IM_COL32(40, 36, 44, 255), title);
    const float gx = b.x - 30.0f;
    const float gy = (a.y + b.y) * 0.5f;
    for (int i = -1; i <= 1; ++i)
        draw->AddLine(ImVec2(gx, gy + static_cast<float>(i) * 6.0f), ImVec2(gx + 16.0f, gy + static_cast<float>(i) * 6.0f),
                      IM_COL32(70, 64, 72, 255), 2.2f);
    note_layout(id);

    if (ImGui::IsItemActivated()) {
        panel_drag_ = panel;
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const ImVec2 win = ImGui::GetWindowPos();
        panel_drag_dx_ = mouse.x - win.x;
        panel_drag_dy_ = mouse.y - win.y;
    }
    if (panel_drag_ == panel && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        *x = mouse.x - panel_drag_dx_;
        *y = mouse.y - panel_drag_dy_;
        panel_set_[panel] = true;
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        float w = ImGui::GetWindowSize().x;
        float h = ImGui::GetWindowSize().y;
        clamp_panel(x, y, &w, &h, vp, toolbar_height(vp->WorkSize.x));
        ImGui::SetWindowPos(ImVec2(*x, *y));
    }
    if (panel_drag_ == panel && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        panel_drag_ = -1;
        save_panels();
    }
}

int App::debug_pixel(int x, int y) {
    if (!canvas_) return -1;
    float r = 0, g = 0, b = 0;
    if (!canvas_->sample_display(x, y, &r, &g, &b)) return -2;
    return (static_cast<int>(r * 255.0f) << 16) | (static_cast<int>(g * 255.0f) << 8) | static_cast<int>(b * 255.0f);
}

void App::set_rgb(float r, float g, float b) {
    apply_colour({r, g, b, 1}, true);
}

void App::set_bright(float bright) {
    picker_bright_ = std::clamp(bright, 0.2f, 4.0f);
    CanvasColor rgb = hsv_to_rgb(picker_h_, picker_s_, picker_v_);
    apply_colour({rgb.r * picker_bright_, rgb.g * picker_bright_, rgb.b * picker_bright_, 1}, false);
    picker_bright_ = std::clamp(bright, 0.2f, 4.0f);
}

void App::draw_picker() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const bool short_view = vp->WorkSize.y < 700.0f;
    const float bar_h = toolbar_height(vp->WorkSize.x);
    float panel_w = std::min(vp->WorkSize.x - 16.0f, short_view ? 640.0f : 500.0f);
    float panel_h = std::min(std::max(240.0f, vp->WorkSize.y - bar_h - 24.0f), vp->WorkSize.y - 16.0f);
    if (!panel_set_[2]) {
        panel_x_[2] = vp->WorkPos.x + 8.0f;
        panel_y_[2] = vp->WorkPos.y + 8.0f;
    }
    clamp_panel(&panel_x_[2], &panel_y_[2], &panel_w, &panel_h, vp, bar_h);
    ImGui::SetNextWindowPos(ImVec2(panel_x_[2], panel_y_[2]));
    ImGui::SetNextWindowSize(ImVec2(panel_w, panel_h));
    ImGui::Begin("colours", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar);
    draw_panel_grip("pickergrip", "Pick a colour", 2, &panel_x_[2], &panel_y_[2]);
    if (icon_button("close", Icon::close, 44, false)) picker_open_ = false;

    const CanvasColor now = canvas_ ? canvas_->color() : CanvasColor{};
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(std::min(picker_old_.r, 1.0f), std::min(picker_old_.g, 1.0f),
                                                 std::min(picker_old_.b, 1.0f), 1));
    ImGui::Button("##old", ImVec2(64, 44));
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(std::min(now.r, 1.0f), std::min(now.g, 1.0f), std::min(now.b, 1.0f), 1));
    ImGui::Button("##new", ImVec2(64, 44));
    ImGui::PopStyleColor();

    const float wheel = short_view ? 112.0f : 132.0f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 center(origin.x + wheel * 0.5f, origin.y + wheel * 0.5f);
    for (int i = 0; i < 48; ++i) {
        const float a0 = static_cast<float>(i) / 48.0f * 6.2831853f;
        const float a1 = static_cast<float>(i + 1) / 48.0f * 6.2831853f;
        const CanvasColor hc = hsv_to_rgb(static_cast<float>(i) / 48.0f, 1, 1);
        draw->PathArcTo(center, wheel * 0.42f, a0, a1, 4);
        draw->PathStroke(IM_COL32(int(hc.r * 255), int(hc.g * 255), int(hc.b * 255), 255), 0, 16.0f);
    }
    ImGui::InvisibleButton("##wheel", ImVec2(wheel, wheel));
    if (ImGui::IsItemActive()) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        picker_h_ = std::atan2(m.y - center.y, m.x - center.x) / 6.2831853f;
        if (picker_h_ < 0) picker_h_ += 1.0f;
        CanvasColor rgb = hsv_to_rgb(picker_h_, picker_s_, picker_v_);
        apply_colour({rgb.r * picker_bright_, rgb.g * picker_bright_, rgb.b * picker_bright_, 1}, false);
    }
    const float hx = center.x + std::cos(picker_h_ * 6.2831853f) * wheel * 0.42f;
    const float hy = center.y + std::sin(picker_h_ * 6.2831853f) * wheel * 0.42f;
    draw->AddCircle(ImVec2(hx, hy), 8.0f, IM_COL32(30, 28, 34, 255), 0, 2.0f);

    ImGui::SameLine();
    const ImVec2 sv = ImGui::GetCursorScreenPos();
    const float box = wheel;
    for (int y = 0; y < 12; ++y) {
        for (int x = 0; x < 12; ++x) {
            const CanvasColor c = hsv_to_rgb(picker_h_, x / 11.0f, 1.0f - y / 11.0f);
            draw->AddRectFilled(ImVec2(sv.x + x * box / 12.0f, sv.y + y * box / 12.0f),
                                ImVec2(sv.x + (x + 1) * box / 12.0f, sv.y + (y + 1) * box / 12.0f),
                                IM_COL32(int(c.r * 255), int(c.g * 255), int(c.b * 255), 255));
        }
    }
    ImGui::InvisibleButton("##sv", ImVec2(box, box));
    if (ImGui::IsItemActive()) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        picker_s_ = std::clamp((m.x - sv.x) / box, 0.0f, 1.0f);
        picker_v_ = std::clamp(1.0f - (m.y - sv.y) / box, 0.0f, 1.0f);
        CanvasColor rgb = hsv_to_rgb(picker_h_, picker_s_, picker_v_);
        apply_colour({rgb.r * picker_bright_, rgb.g * picker_bright_, rgb.b * picker_bright_, 1}, false);
    }

    ImGui::SetNextItemWidth(140);
    if (ImGui::InputText("Hex", hex_buf_, sizeof(hex_buf_))) {
        unsigned r = 0, g = 0, b = 0;
        if (std::sscanf(hex_buf_, "#%02x%02x%02x", &r, &g, &b) == 3 || std::sscanf(hex_buf_, "%02x%02x%02x", &r, &g, &b) == 3)
            apply_colour({r / 255.0f, g / 255.0f, b / 255.0f, 1}, false);
    }
    int rgb8[3] = {static_cast<int>(std::clamp(now.r, 0.0f, 1.0f) * 255.0f + 0.5f),
                   static_cast<int>(std::clamp(now.g, 0.0f, 1.0f) * 255.0f + 0.5f),
                   static_cast<int>(std::clamp(now.b, 0.0f, 1.0f) * 255.0f + 0.5f)};
    ImGui::SetNextItemWidth(panel_w - 36.0f);
    if (ImGui::SliderInt("##red", &rgb8[0], 0, 255, "Red %d")) apply_colour({rgb8[0] / 255.0f, now.g, now.b, 1}, false);
    ImGui::SetNextItemWidth(panel_w - 36.0f);
    if (ImGui::SliderInt("##green", &rgb8[1], 0, 255, "Green %d")) apply_colour({now.r, rgb8[1] / 255.0f, now.b, 1}, false);
    ImGui::SetNextItemWidth(panel_w - 36.0f);
    if (ImGui::SliderInt("##blue", &rgb8[2], 0, 255, "Blue %d")) apply_colour({now.r, now.g, rgb8[2] / 255.0f, 1}, false);

    ImGui::TextUnformatted("Lighter and darker");
    for (int i = 0; i < 9; ++i) {
        if (i) ImGui::SameLine();
        const float t = (i - 4) / 4.0f;
        CanvasColor shade = hsv_to_rgb(picker_h_, picker_s_, std::clamp(picker_v_ + t * 0.45f, 0.05f, 1.0f));
        shade.r *= picker_bright_;
        shade.g *= picker_bright_;
        shade.b *= picker_bright_;
        ImGui::PushID(100 + i);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(std::min(shade.r, 1.0f), std::min(shade.g, 1.0f), std::min(shade.b, 1.0f), 1));
        if (ImGui::Button("##sh", ImVec2(44, 44))) apply_colour(shade, true);
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
    if (icon_button("lighter", Icon::lighter, 44, false)) {
        picker_v_ = std::min(1.0f, picker_v_ + 0.08f);
        CanvasColor rgb = hsv_to_rgb(picker_h_, picker_s_, picker_v_);
        apply_colour({rgb.r * picker_bright_, rgb.g * picker_bright_, rgb.b * picker_bright_, 1}, true);
    }
    ImGui::SameLine();
    if (icon_button("darker", Icon::darker, 44, false)) {
        picker_v_ = std::max(0.05f, picker_v_ - 0.08f);
        CanvasColor rgb = hsv_to_rgb(picker_h_, picker_s_, picker_v_);
        apply_colour({rgb.r * picker_bright_, rgb.g * picker_bright_, rgb.b * picker_bright_, 1}, true);
    }

    ImGui::TextUnformatted("Softer and stronger");
    for (int i = 0; i < 7; ++i) {
        if (i) ImGui::SameLine();
        const float sat = std::clamp(picker_s_ + (i - 3) * 0.12f, 0.0f, 1.0f);
        CanvasColor shade = hsv_to_rgb(picker_h_, sat, picker_v_);
        shade.r *= picker_bright_;
        shade.g *= picker_bright_;
        shade.b *= picker_bright_;
        ImGui::PushID(200 + i);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(std::min(shade.r, 1.0f), std::min(shade.g, 1.0f), std::min(shade.b, 1.0f), 1));
        if (ImGui::Button("##sat", ImVec2(44, 44))) apply_colour(shade, true);
        ImGui::PopStyleColor();
        ImGui::PopID();
    }

    ImGui::SetNextItemWidth(panel_w - 90.0f);
    if (ImGui::SliderFloat("Glow", &picker_bright_, 0.2f, 4.0f, "%.2f")) {
        CanvasColor rgb = hsv_to_rgb(picker_h_, picker_s_, picker_v_);
        apply_colour({rgb.r * picker_bright_, rgb.g * picker_bright_, rgb.b * picker_bright_, 1}, false);
    }
    ImGui::SameLine();
    icon_button("glow", Icon::glow, 44, picker_bright_ > 1.0f);
    if (picker_bright_ > 1.0f) ImGui::TextUnformatted("Glow zone: brighter than the screen");

    ImGui::TextUnformatted("Crayons");
    static const CanvasColor crayons[] = {
        {0.12f, 0.11f, 0.14f, 1}, {0.45f, 0.45f, 0.48f, 1}, {0.86f, 0.22f, 0.24f, 1},
        {0.93f, 0.52f, 0.16f, 1}, {0.95f, 0.80f, 0.18f, 1}, {0.28f, 0.66f, 0.32f, 1},
        {0.16f, 0.58f, 0.62f, 1}, {0.22f, 0.40f, 0.82f, 1}, {0.52f, 0.30f, 0.74f, 1},
        {0.55f, 0.34f, 0.20f, 1},
    };
    for (int i = 0; i < 10; ++i) {
        if (i) flow_same_line(44.0f);
        char id[16];
        std::snprintf(id, sizeof(id), "swatch%d", i);
        draw_colour_chip(id, crayons[i], 44.0f);
        note_layout(id);
    }
    if (icon_button("heart", Icon::heart, 44, false, "Keep this colour")) pin_favourite(canvas_ ? canvas_->color() : CanvasColor{});
    ImGui::SameLine();
    ImGui::TextUnformatted("Keep this colour");
    if (favourite_count_ > 0) {
        ImGui::TextUnformatted("My colours");
        for (int i = 0; i < favourite_count_; ++i) {
            if (i) flow_same_line(44.0f);
            char id[16];
            std::snprintf(id, sizeof(id), "fav%d", i);
            draw_colour_chip(id, favourites_[i], 44.0f);
            note_layout(id);
            if (ImGui::IsItemHovered() && ImGui::GetIO().MouseDownDuration[0] > 0.55f) fav_remove_ = i;
        }
    }

    ImGui::TextUnformatted("Recent");
    for (int i = 0; i < recent_count_; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(300 + i);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(std::min(recent_[i].r, 1.0f), std::min(recent_[i].g, 1.0f),
                                                     std::min(recent_[i].b, 1.0f), 1));
        if (ImGui::Button("##r", ImVec2(44, 44))) apply_colour(recent_[i], true);
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
    if (dark_button("Use this colour", 180, 44)) picker_open_ = false;
    remember_panel(2);
    note_window("picker");
    ImGui::End();
}

void App::enter_draw() {
    test_mode_ = false;
    draw_mode_ = true;
    clear_confirm_ = false;
    load_profile();
#ifdef __EMSCRIPTEN__
    char recent[512] = "";
    EM_ASM({
        const text = window.sketchLoadRecent ? window.sketchLoadRecent() : "[]";
        stringToUTF8(text, $0, 512);
    }, recent);
    maybe_start_tour();
    recent_count_ = 0;
    const char* p = recent;
    while (*p && recent_count_ < 8) {
        float r = 0, g = 0, b = 0;
        if (std::sscanf(p, "[%f,%f,%f]", &r, &g, &b) == 3) {
            recent_[recent_count_++] = {r, g, b, 1};
        }
        const char* next = std::strchr(p + 1, '[');
        if (!next) break;
        p = next;
    }
#endif
}

void App::handle_draw_event(const PenEvent& e) {
    if (canvas_ == nullptr) return;
    const bool ui = ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse;
    const bool blocked = ui || pointer_on_panel(e.x, e.y) || panel_drag_ >= 0;
    if (gallery_open_ && (e.pointer_type == PointerKind::pen || e.pointer_type == PointerKind::touch)) {
        if (e.phase == PenPhase::hover) {
            hovering_ = profile_hover_;
            hover_x_ = e.x;
            hover_y_ = e.y;
            return;
        }
        if (e.phase == PenPhase::down) {
            if (gallery_drag_) return;
            gallery_drag_ = true;
            gallery_drag_id_ = e.pointer_id;
            gallery_drag_moved_ = false;
            gallery_drag_start_x_ = e.x;
            gallery_drag_start_y_ = e.y;
            gallery_drag_y_ = e.y;
            hovering_ = false;
        } else if (e.phase == PenPhase::move && gallery_drag_ && e.pointer_id == gallery_drag_id_) {
            const float dx = e.x - gallery_drag_start_x_;
            const float from_start = e.y - gallery_drag_start_y_;
            if (!gallery_drag_moved_ && dx * dx + from_start * from_start >= 64.0f) gallery_drag_moved_ = true;
            const float dy = e.y - gallery_drag_y_;
            if (gallery_drag_moved_) gallery_scroll_drag_ += dy;
            gallery_drag_y_ = e.y;
        } else if ((e.phase == PenPhase::up || e.phase == PenPhase::leave) && e.pointer_id == gallery_drag_id_) {
            gallery_drag_ = false;
            hovering_ = false;
        }
        return;
    }
    if (e.pointer_type == PointerKind::pen || (finger_draws_ && e.pointer_type == PointerKind::touch)) {
        if (e.pointer_type == PointerKind::pen) profile_pen_seen_ = true;
        if (e.phase == PenPhase::hover) {
            hovering_ = profile_hover_;
            hover_x_ = e.x;
            hover_y_ = e.y;
            return;
        }
        if (e.phase == PenPhase::leave || e.phase == PenPhase::up) {
            hovering_ = false;
            const bool drew = canvas_->stroking();
            canvas_->end_stroke();
            if (drew && canvas_) remember_colour(canvas_->color());
            return;
        }
        if (eyedropper_ && e.phase == PenPhase::down) {
            sample_pending_ = true;
            sample_x_ = e.x;
            sample_y_ = e.y;
            return;
        }
        if (blocked && e.phase == PenPhase::down) return;
        if (eyedropper_) return;
        const bool tip = (e.buttons & 1) != 0 || (e.buttons & 32) != 0 || e.button == 5;
        const float pressure = e.pressure > 0 ? e.pressure : (tip ? 0.5f : 0.0f);
        if (e.phase == PenPhase::down) {
            hovering_ = false;
            finger_hold_ = false;
            canvas_->begin_stroke(e.x, e.y, pressure, e.tilt_x, e.tilt_y, e.buttons);
            if (canvas_->brush() == BrushKind::eraser || (e.buttons & 32) != 0 || e.button == 5 ||
                (profile_side_button_ && (e.buttons & 2) != 0))
                tour_did_erase_ = true;
        } else if (e.phase == PenPhase::move) {
            const bool contact = tip && pressure > 0.0f;
            if (!contact) {
                canvas_->end_stroke();
                hovering_ = profile_hover_;
                hover_x_ = e.x;
                hover_y_ = e.y;
            } else if (blocked && !canvas_->stroking()) {
                return;
            } else if (!canvas_->stroking()) {
                canvas_->begin_stroke(e.x, e.y, pressure, e.tilt_x, e.tilt_y, e.buttons);
                if (canvas_->brush() == BrushKind::eraser || (e.buttons & 32) != 0 || e.button == 5 ||
                    (profile_side_button_ && (e.buttons & 2) != 0))
                    tour_did_erase_ = true;
            } else {
                canvas_->add_point(e.x, e.y, pressure, e.tilt_x, e.tilt_y, e.buttons);
                if (canvas_->brush() == BrushKind::eraser || (e.buttons & 32) != 0 || e.button == 5 ||
                    (profile_side_button_ && (e.buttons & 2) != 0))
                    tour_did_erase_ = true;
            }
        }
        return;
    }
    if (eyedropper_ && e.pointer_type == PointerKind::touch && e.phase == PenPhase::down) {
        sample_pending_ = true;
        sample_x_ = e.x;
        sample_y_ = e.y;
        return;
    }
    if (e.pointer_type != PointerKind::touch) return;
    int slot = -1;
    for (int i = 0; i < 4; ++i)
        if (touch_ids_[i] == e.pointer_id) slot = i;
    if (e.phase == PenPhase::down) {
        if (gallery_open_ || quick_open_ || pointer_on_panel(e.x, e.y) || panel_drag_ >= 0) return;
        if (slot < 0) {
            for (int i = 0; i < 4; ++i) {
                if (touch_ids_[i] < 0) {
                    slot = i;
                    break;
                }
            }
        }
        if (slot < 0) return;
        if (gesture_fingers_ == 0) {
            gesture_started_ = ImGui::GetTime();
            gesture_moved_ = false;
            gesture_travel_ = 0;
            gesture_peak_ = 0;
        }
        touch_ids_[slot] = e.pointer_id;
        touch_x_[slot] = touch_sx_[slot] = e.x;
        touch_y_[slot] = touch_sy_[slot] = e.y;
        if (gesture_fingers_ == 0 && !blocked && !quick_open_) {
            finger_hold_ = true;
            finger_hold_at_ = ImGui::GetTime();
            finger_hold_x_ = e.x;
            finger_hold_y_ = e.y;
        }
        gesture_fingers_ = 0;
        for (int i = 0; i < 4; ++i)
            if (touch_ids_[i] >= 0) ++gesture_fingers_;
        gesture_peak_ = std::max(gesture_peak_, gesture_fingers_);
        if (gesture_fingers_ > 1) finger_hold_ = false;
        finger_id_ = touch_ids_[0];
        finger2_id_ = touch_ids_[1];
        finger_x_ = touch_x_[0];
        finger_y_ = touch_y_[0];
        finger2_x_ = touch_x_[1];
        finger2_y_ = touch_y_[1];
    } else if (e.phase == PenPhase::move && slot >= 0) {
        const float dx = e.x - touch_sx_[slot];
        const float dy = e.y - touch_sy_[slot];
        gesture_travel_ = std::max(gesture_travel_, std::hypot(e.x - touch_sx_[slot], e.y - touch_sy_[slot]));
        if (std::hypot(dx, dy) > 14.0f) gesture_moved_ = true;
        if (std::hypot(e.x - finger_hold_x_, e.y - finger_hold_y_) > 12.0f) finger_hold_ = false;
        const float ox = touch_x_[0], oy = touch_y_[0], px = touch_x_[1], py = touch_y_[1];
        touch_x_[slot] = e.x;
        touch_y_[slot] = e.y;
        const bool tap_still_possible = gesture_travel_ < 32.0f && ImGui::GetTime() - gesture_started_ < 0.80;
        if (!tap_still_possible && gesture_moved_ && gesture_peak_ >= 2 && touch_ids_[0] >= 0 && touch_ids_[1] >= 0) {
            const float old_d = std::hypot(px - ox, py - oy);
            const float new_d = std::hypot(touch_x_[1] - touch_x_[0], touch_y_[1] - touch_y_[0]);
            const float old_a = std::atan2(py - oy, px - ox);
            const float new_a = std::atan2(touch_y_[1] - touch_y_[0], touch_x_[1] - touch_x_[0]);
            const float cx = (touch_x_[0] + touch_x_[1]) * 0.5f;
            const float cy = (touch_y_[0] + touch_y_[1]) * 0.5f;
            if (old_d > 8.0f) canvas_->zoom_rotate(new_d / old_d, new_a - old_a, cx, cy);
        } else if (!quick_open_ && gesture_moved_ && gesture_peak_ == 1 && slot == 0) {
            canvas_->pan_by(e.x - ox, e.y - oy);
        }
    } else if ((e.phase == PenPhase::up || e.phase == PenPhase::leave) && slot >= 0) {
        finger_hold_ = false;
        touch_ids_[slot] = -1;
        gesture_fingers_ = 0;
        for (int i = 0; i < 4; ++i)
            if (touch_ids_[i] >= 0) ++gesture_fingers_;
        if (gesture_fingers_ == 0) {
            const double held = ImGui::GetTime() - gesture_started_;
            // Fingers wobble more than the pan threshold, and a tablet tap can last
            // longer than a mouse click. Treat a short, small two- or three-finger
            // contact as undo/redo even if it crossed the pan slop.
            if (gesture_travel_ < 32.0f && held < 0.80) {
                if (gesture_peak_ == 2) undo();
                else if (gesture_peak_ >= 3) redo();
            }
            gesture_peak_ = 0;
        }
    }
}

void App::draw_canvas_ui() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const bool short_view = vp->WorkSize.y < 700.0f;
    const float bar_h = toolbar_height(vp->WorkSize.x);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 8.0f, vp->WorkPos.y + vp->WorkSize.y - bar_h - 8.0f));
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x - 16.0f, bar_h));
    ImGui::Begin("tools", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    const Icon brushes[] = {Icon::pencil, Icon::ink, Icon::marker, Icon::airbrush, Icon::eraser};
    const char* brush_tips[] = {"Pencil", "Ink", "Marker", "Airbrush", "Eraser"};
    const float btn_h = 44.0f;
    bool placed_button = false;
    auto place_button = [&]() {
        if (placed_button) flow_same_line(btn_h);
        placed_button = true;
    };
    for (int i = 0; i < 5; ++i) {
        place_button();
        const bool on = canvas_ && static_cast<int>(canvas_->brush()) == i;
        char id[16];
        std::snprintf(id, sizeof(id), "brush%d", i);
        if (icon_button(id, brushes[i], btn_h, on, brush_tips[i]) && canvas_)
            canvas_->set_brush(static_cast<BrushKind>(i));
        if (i == 4) note_layout("eraser");
    }
    place_button();
    if (icon_button("clear", Icon::clear, btn_h, false, "Clear page")) clear_confirm_ = true;
    place_button();
    if (icon_button("setup", Icon::setup, btn_h, false, "Pen setup")) {
        test_mode_ = true;
        draw_mode_ = false;
        begin_step(0);
        pen_reset_stats();
    }
    note_layout("setup");
    place_button();
    if (icon_button("undo", Icon::undo, btn_h, false, "Undo")) undo();
    note_layout("undo");
    place_button();
    if (icon_button("redo", Icon::redo, btn_h, false, "Redo")) redo();
    note_layout("redo");
    place_button();
    if (icon_button("layers", Icon::layers, btn_h, layers_open_, "Layers")) layers_open_ = !layers_open_;
    note_layout("layers");
    place_button();
    if (icon_button("picture", Icon::picture, btn_h, false, "Add a picture")) {
#ifdef __EMSCRIPTEN__
        EM_ASM({ if (window.sketchPickImage) window.sketchPickImage(); });
#endif
    }
    place_button();
    if (icon_button("more", Icon::more, btn_h, settings_open_, "More")) settings_open_ = !settings_open_;
    note_layout("more");
    place_button();
    if (icon_button("drop", Icon::drop, 44, eyedropper_, "Pick a colour from the page")) eyedropper_ = !eyedropper_;
    place_button();
    if (icon_button("save", Icon::save, btn_h, false, "Save a picture")) download_png();
    note_layout("save");
    place_button();
    if (icon_button("gallery", Icon::gallery, btn_h, gallery_open_, "My drawings")) {
        save_drawing();
        gallery_open_ = true;
        clear_gallery_drag();
        for (int i = 0; i < thumb_count_; ++i)
            if (thumbs_[i].tex) glDeleteTextures(1, &thumbs_[i].tex);
        thumb_count_ = 0;
#ifdef __EMSCRIPTEN__
        EM_ASM({ if (window.sketchGalleryRefresh) window.sketchGalleryRefresh(); });
#endif
    }
    note_layout("gallery");
    if (share_ok_) {
        place_button();
        if (icon_button("share", Icon::share, btn_h, false, "Share my drawing")) share_png();
        note_layout("share");
    }
    if (eyedropper_) {
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                            IM_COL32(232, 148, 48, 255), 12.0f, 0, 3.0f);
    }

    float size = canvas_ ? canvas_->size() : 10.0f;
    float opacity = canvas_ ? canvas_->opacity() : 1.0f;
    ImGui::SetNextItemWidth(std::min(220.0f, ImGui::GetContentRegionAvail().x * 0.45f));
    if (ImGui::SliderFloat("Size", &size, 2.0f, 48.0f, "%.0f") && canvas_) canvas_->set_size(size);
    const float opacity_w =
        std::min(220.0f, ImGui::GetContentRegionAvail().x * 0.7f) + ImGui::GetStyle().ItemInnerSpacing.x +
        ImGui::CalcTextSize("Opacity").x;
    flow_same_line(opacity_w);
    ImGui::SetNextItemWidth(std::min(220.0f, ImGui::GetContentRegionAvail().x * 0.7f));
    if (ImGui::SliderFloat("Opacity", &opacity, 0.1f, 1.0f, "%.2f") && canvas_) canvas_->set_opacity(opacity);

    const CanvasColor chip = canvas_ ? canvas_->color() : CanvasColor{};
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(std::min(chip.r, 1.0f), std::min(chip.g, 1.0f), std::min(chip.b, 1.0f), 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(std::min(chip.r, 1.0f), std::min(chip.g, 1.0f), std::min(chip.b, 1.0f), 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(std::min(chip.r, 1.0f), std::min(chip.g, 1.0f), std::min(chip.b, 1.0f), 1));
    if (ImGui::Button("##now", ImVec2(52, 44))) {
        picker_open_ = !picker_open_;
        picker_old_ = chip;
        const float peak = std::max(chip.r, std::max(chip.g, chip.b));
        picker_bright_ = peak > 1.0f ? peak : 1.0f;
        rgb_to_hsv(chip.r / picker_bright_, chip.g / picker_bright_, chip.b / picker_bright_, &picker_h_, &picker_s_,
                   &picker_v_);
    }
    ImGui::PopStyleColor(3);
    note_layout("chip");
    for (int i = 0; i < recent_count_ && i < 8; ++i) {
        ImGui::SameLine();
        char id[16];
        std::snprintf(id, sizeof(id), "recent%d", i);
        draw_colour_chip(id, recent_[i], 44.0f);
        note_layout(id);
        if (ImGui::IsItemHovered() && ImGui::GetIO().MouseDownDuration[0] > 0.55f) pin_favourite(recent_[i]);
    }
    ImGui::End();
    if (picker_open_) draw_picker();

    if (layers_open_ && canvas_) {
        float panel_w = std::min(360.0f, vp->WorkSize.x - 16.0f);
        float panel_h = std::min(short_view ? 420.0f : 400.0f, vp->WorkSize.y - 16.0f);
        if (!panel_set_[0]) {
            panel_x_[0] = vp->WorkPos.x + 8.0f;
            panel_y_[0] = vp->WorkPos.y + 8.0f;
        }
        clamp_panel(&panel_x_[0], &panel_y_[0], &panel_w, &panel_h, vp, bar_h);
        ImGui::SetNextWindowPos(ImVec2(panel_x_[0], panel_y_[0]));
        ImGui::SetNextWindowSize(ImVec2(panel_w, panel_h));
        ImGui::Begin("layers", nullptr,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar);
        draw_panel_grip("layersgrip", "Layers", 0, &panel_x_[0], &panel_y_[0]);
        if (icon_button("add-layer", Icon::add, 44, false, "Add layer") && canvas_->layer_count() < 10) canvas_->add_layer();
        note_layout("addlayer");
        ImGui::SameLine();
        if (icon_button("hide-layers", Icon::close, 44, false, "Close layers")) layers_open_ = false;
        for (int i = canvas_->layer_count() - 1; i >= 0; --i) {
            ImGui::PushID(i);
            const bool active = canvas_->active_layer() == i;
            char label[32];
            std::snprintf(label, sizeof(label), "%s %d", active ? ">" : " ", i + 1);
            if (dark_button(label, 64, 44)) canvas_->select_layer(i);
            ImGui::SameLine();
            bool visible = canvas_->layer(i).visible;
            if (ImGui::Checkbox("##v", &visible)) canvas_->set_layer_visible(i, visible);
            ImGui::SameLine();
            float opacity = canvas_->layer(i).opacity;
            ImGui::SetNextItemWidth(70);
            if (ImGui::SliderFloat("##o", &opacity, 0.1f, 1.0f, "")) canvas_->set_layer_opacity(i, opacity);
            if (icon_button("up", Icon::up, 44, false, "Move layer up")) canvas_->move_layer(i, 1);
            if (i == 0) note_layout("layerup0");
            ImGui::SameLine();
            if (icon_button("down", Icon::down, 44, false, "Move layer down")) canvas_->move_layer(i, -1);
            if (i == 0) note_layout("layerdown0");
            ImGui::SameLine();
            if (icon_button("del", Icon::trash, 44, false, "Delete layer")) canvas_->delete_layer(i);
            if (i == 0) note_layout("layerdel0");
            ImGui::PopID();
        }
        remember_panel(0);
        note_window("layers");
        ImGui::End();
    }

    if (settings_open_) {
        float panel_w = 300.0f;
        float panel_h = 400.0f;
        if (!panel_set_[1]) {
            panel_x_[1] = vp->WorkPos.x + vp->WorkSize.x - 8.0f - panel_w;
            panel_y_[1] = vp->WorkPos.y + 8.0f;
        }
        clamp_panel(&panel_x_[1], &panel_y_[1], &panel_w, &panel_h, vp, bar_h);
        ImGui::SetNextWindowPos(ImVec2(panel_x_[1], panel_y_[1]));
        ImGui::SetNextWindowSize(ImVec2(panel_w, panel_h));
        ImGui::Begin("more", nullptr,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar);
        draw_panel_grip("moregrip", "More", 1, &panel_x_[1], &panel_y_[1]);
        ImGui::TextUnformatted("Sketchbook stays on this device.");
        if (icon_button("save", Icon::save, 44, false, "Save my drawing")) download_png();
        ImGui::SameLine();
        ImGui::TextUnformatted("Save");
        if (icon_button("sharp", Icon::save, 44, false, "Extra-sharp PNG")) download_png_sharp();
        note_layout("sharp");
        ImGui::SameLine();
        ImGui::TextUnformatted("Extra-sharp PNG");
        if (icon_button("forget", Icon::forget, 44, false, "Forget me")) forget_confirm_ = true;
        note_layout("forget");
        ImGui::SameLine();
        ImGui::TextUnformatted("Forget me");
        if (dark_button("Show me around", 180, 44)) {
            settings_open_ = false;
            tour_active_ = true;
            set_tour_step(0);
        }
        note_layout("showtour");
        if (icon_button("close-more", Icon::close, 44, false, "Close")) settings_open_ = false;
        note_layout("close");
        remember_panel(1);
        note_window("more");
        ImGui::End();
    }

    if (forget_confirm_) {
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.4f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("forget", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);
        ImGui::TextUnformatted("Forget everything on this device?");
        if (dark_button("Save my drawing", 180, 36)) download_png();
        if (dark_button("Yes, forget me", 180, 36)) {
#ifdef __EMSCRIPTEN__
            EM_ASM({ if (window.sketchForgetMe) window.sketchForgetMe(); });
#endif
            forget_confirm_ = false;
        }
        ImGui::SameLine();
        if (light_button("Keep", 100, 36)) forget_confirm_ = false;
        ImGui::End();
    }

    if (clear_confirm_) {
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.4f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("clear-confirm", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);
        ImGui::TextUnformatted("Clear the whole page?");
        if (dark_button("Yes, clear", 140, 40) && canvas_) {
            canvas_->clear();
            clear_confirm_ = false;
        }
        ImGui::SameLine();
        if (light_button("Keep drawing", 160, 40)) clear_confirm_ = false;
        ImGui::End();
    }

    if (finger_hold_ && !gesture_moved_ && ImGui::GetTime() - finger_hold_at_ > 0.55) {
        quick_open_ = true;
        quick_x_ = finger_hold_x_;
        quick_y_ = finger_hold_y_;
        finger_hold_ = false;
    }
    if (gallery_open_) draw_gallery();
    if (quick_open_) draw_quick_palette();
    if (tour_active_) draw_tour();
    else draw_whats_new();
    if (fav_remove_ >= 0) {
        const ImGuiViewport* confirm_vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(confirm_vp->WorkPos.x + confirm_vp->WorkSize.x * 0.5f,
                                       confirm_vp->WorkPos.y + confirm_vp->WorkSize.y * 0.4f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("fav-confirm", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);
        ImGui::TextUnformatted("Take this colour off My colours?");
        if (dark_button("Yes, take it off", 180, 44) && fav_remove_ < favourite_count_) {
            for (int i = fav_remove_; i + 1 < favourite_count_; ++i) favourites_[i] = favourites_[i + 1];
            --favourite_count_;
            save_favourites();
            fav_remove_ = -1;
        }
        ImGui::SameLine();
        if (light_button("Keep it", 120, 44)) fav_remove_ = -1;
        ImGui::End();
    }

    if (profile_hover_ && hovering_) {
        ImDrawList* draw = ImGui::GetForegroundDrawList();
        const float r = canvas_ ? canvas_->preview_radius() : 8.0f;
        draw->AddCircle(ImVec2(hover_x_, hover_y_), r, IM_COL32(40, 90, 110, 180), 0, 2.0f);
    }
}

void App::draw_gallery() {
    ++thumb_frame_;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.98f, 0.96f, 0.93f, 1.0f));
    ImGui::Begin("gallery", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
    if (gallery_drag_moved_) {
        // The list moves with the finger, so a button can stay under it. Cancel the press
        // before the buttons are submitted, including on the release frame.
        ImGui::ClearActiveID();
    }
    if (gallery_scroll_drag_ != 0.0f) {
        // Finger and pen drags do not always arrive as mouse-wheel events.
        ImGui::SetScrollY(ImGui::GetScrollY() - gallery_scroll_drag_);
        gallery_scroll_drag_ = 0.0f;
    }
    ImGui::TextUnformatted("My drawings");
    const float header_w = std::max(72.0f, ImGui::CalcTextSize("Back").x + 24.0f);
    if (labeled_icon_button("newdraw", Icon::add, "New", header_w, false, "Start a new drawing")) {
#ifdef __EMSCRIPTEN__
        EM_ASM({
            if (!window.sketchGalleryNew) return;
            window.sketchGalleryNew().then(function (drawing) {
                if (window.sketchApplyDrawing) window.sketchApplyDrawing(drawing);
            });
        });
#endif
        gallery_open_ = false;
        clear_gallery_drag();
    }
    note_layout("newdraw");
    {
        const std::size_t fit_used = std::strlen(layout_debug_);
        if (fit_used + 80 < sizeof(layout_debug_)) {
            std::snprintf(layout_debug_ + fit_used, sizeof(layout_debug_) - fit_used, "newfit=%.1f,%.1f\n",
                          ImGui::CalcTextSize("New").x, header_w - 8.0f);
        }
    }
    ImGui::SameLine();
    if (labeled_icon_button("closegallery", Icon::close, "Back", header_w, false, "Back to drawing")) {
        gallery_open_ = false;
        clear_gallery_drag();
#ifdef __EMSCRIPTEN__
        EM_ASM({ window.sketchGalleryPendingDelete = null; });
#endif
    }
    {
        const std::size_t fit_used = std::strlen(layout_debug_);
        if (fit_used + 80 < sizeof(layout_debug_)) {
            std::snprintf(layout_debug_ + fit_used, sizeof(layout_debug_) - fit_used, "backfit=%.1f,%.1f\n",
                          ImGui::CalcTextSize("Back").x, header_w - 8.0f);
        }
    }
#ifdef __EMSCRIPTEN__
    const int count = EM_ASM_INT({
        return window.sketchGalleryCache ? window.sketchGalleryCache.length : 0;
    });
    const float gap = 12.0f;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float min_btn = std::max(52.0f, ImGui::CalcTextSize("Delete").x + 20.0f);
    const float pad_x = ImGui::GetStyle().WindowPadding.x * 2.0f;
    const float min_card = min_btn * 3.0f + spacing * 2.0f + pad_x;
    int cols = std::max(1, static_cast<int>((avail + gap) / (min_card + gap)));
    if (count > 0 && count < cols) cols = count;
    const float card_w = (avail - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    const float list_h = ImGui::GetContentRegionAvail().y;
    for (int i = 0; i < count; ++i) {
        char id[32] = "";
        char title[48] = "My drawing";
        EM_ASM({
            const row = window.sketchGalleryCache && window.sketchGalleryCache[$0];
            stringToUTF8(row ? row.id : "", $1, 32);
            stringToUTF8(row ? (row.title || "My drawing") : "", $2, 48);
        }, i, id, title);
        ImGui::PushID(i);
        const ImGuiStyle& style = ImGui::GetStyle();
        const float inner = std::max(44.0f, card_w - style.WindowPadding.x * 2.0f);
        float aspect = 0.72f;
        if (canvas_ && canvas_->pixel_width() > 0)
            aspect = static_cast<float>(canvas_->pixel_height()) / static_cast<float>(canvas_->pixel_width());
        const double stored = EM_ASM_DOUBLE({
            const row = window.sketchGalleryCache && window.sketchGalleryCache[$0];
            if (row && row.thumb && row.thumb.w > 0 && row.thumb.h > 0) return row.thumb.h / row.thumb.w;
            return 0;
        }, i);
        if (stored > 0.0) aspect = static_cast<float>(stored);
        float thumb_w = inner;
        float thumb_h = std::max(48.0f, inner * aspect);
        const float chrome = style.WindowPadding.y * 2.0f + style.ItemSpacing.y + ImGui::GetTextLineHeight() +
                             style.ItemSpacing.y + 64.0f + 16.0f;
        const float max_thumb = std::max(48.0f, list_h - chrome - 72.0f);
        if (thumb_h > max_thumb && aspect > 0.0f) {
            thumb_h = max_thumb;
            thumb_w = std::max(44.0f, thumb_h / aspect);
            if (thumb_w > inner) thumb_w = inner;
        }
        const float card_h = chrome + thumb_h;
        ImGui::BeginChild(id, ImVec2(card_w, card_h), true,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const bool shown = ImGui::IsRectVisible(ImVec2(thumb_w, thumb_h));
        const unsigned tex = shown ? thumb_texture(i) : 0;
        if (thumb_w < inner) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (inner - thumb_w) * 0.5f);
        if (tex) {
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(tex)), ImVec2(thumb_w, thumb_h));
        } else {
            ImGui::Dummy(ImVec2(thumb_w, thumb_h));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - thumb_h + 8.0f);
            ImGui::TextUnformatted("Picture coming soon");
            ImGui::Dummy(ImVec2(thumb_w, std::max(0.0f, thumb_h - ImGui::GetTextLineHeight() - 16.0f)));
        }
        ImGui::TextUnformatted(title);
        const float row = std::max(min_card - pad_x, card_w - style.WindowPadding.x * 2.0f);
        const float btn_w = std::max(min_btn, (row - spacing * 2.0f) / 3.0f);
        char open_id[16];
        char copy_id[16];
        char delete_id[16];
        char scroll_id[16];
        std::snprintf(open_id, sizeof(open_id), "g%dopen", i);
        std::snprintf(copy_id, sizeof(copy_id), "g%dcopy", i);
        std::snprintf(delete_id, sizeof(delete_id), "g%ddelete", i);
        std::snprintf(scroll_id, sizeof(scroll_id), "g%dscroll", i);
        if (labeled_icon_button("open", Icon::open, "Open", btn_w, false, "Open this drawing")) {
            EM_ASM({
                const row = window.sketchGalleryCache && window.sketchGalleryCache[$0];
                if (!row || !window.sketchGalleryOpen) return;
                window.sketchGalleryOpen(row.id).then(function (drawing) {
                    if (window.sketchApplyDrawing) window.sketchApplyDrawing(drawing);
                });
            }, i);
            gallery_open_ = false;
            clear_gallery_drag();
        }
        note_layout(open_id);
        ImGui::SameLine();
        if (labeled_icon_button("copy", Icon::copy, "Copy", btn_w, false, "Make a copy")) {
            EM_ASM({
                const row = window.sketchGalleryCache && window.sketchGalleryCache[$0];
                if (row && window.sketchGalleryDuplicate) window.sketchGalleryDuplicate(row.id).then(function () {
                    if (window.sketchGalleryRefresh) window.sketchGalleryRefresh();
                });
            }, i);
        }
        note_layout(copy_id);
        ImGui::SameLine();
        if (labeled_icon_button("delete", Icon::trash, "Delete", btn_w, true, "Delete this drawing")) {
            EM_ASM({
                const row = window.sketchGalleryCache && window.sketchGalleryCache[$0];
                window.sketchGalleryPendingDelete = row ? row.id : null;
            }, i);
        }
        note_layout(delete_id);
        const char* fit_names[] = {"g%dopenfit", "g%dcopyfit", "g%ddelfit"};
        const char* fit_labels[] = {"Open", "Copy", "Delete"};
        for (int f = 0; f < 3; ++f) {
            char fit_id[16];
            std::snprintf(fit_id, sizeof(fit_id), fit_names[f], i);
            const std::size_t fit_used = std::strlen(layout_debug_);
            if (fit_used + 80 < sizeof(layout_debug_)) {
                std::snprintf(layout_debug_ + fit_used, sizeof(layout_debug_) - fit_used, "%s=%.1f,%.1f\n", fit_id,
                              ImGui::CalcTextSize(fit_labels[f]).x, btn_w - 8.0f);
            }
        }
        const float client_h = ImGui::GetWindowSize().y;
        const float scroll_h = client_h + ImGui::GetScrollMaxY();
        const std::size_t used = std::strlen(layout_debug_);
        if (used + 80 < sizeof(layout_debug_)) {
            std::snprintf(layout_debug_ + used, sizeof(layout_debug_) - used, "%s=%.1f,%.1f\n", scroll_id, scroll_h,
                          client_h);
        }
        ImGui::EndChild();
        ImGui::PopID();
        if ((i + 1) % cols != 0) ImGui::SameLine(0.0f, gap);
    }
    const int pending = EM_ASM_INT({ return window.sketchGalleryPendingDelete ? 1 : 0; });
    if (pending) {
        ImGui::TextUnformatted("Send this drawing away?");
        if (dark_button("Yes, delete", 140, 44)) {
            EM_ASM({
                const id = window.sketchGalleryPendingDelete;
                window.sketchGalleryPendingDelete = null;
                if (id && window.sketchGalleryDelete) window.sketchGalleryDelete(id).then(function (drawing) {
                    if (drawing && window.sketchApplyDrawing) window.sketchApplyDrawing(drawing);
                    if (window.sketchGalleryRefresh) window.sketchGalleryRefresh();
                });
            });
        }
        note_layout("gdelconfirm");
        ImGui::SameLine();
        if (light_button("Keep it", 100, 44)) {
            EM_ASM({ window.sketchGalleryPendingDelete = null; });
        }
        note_layout("gdelkeep");
    }
#endif
    if (!gallery_drag_moved_ && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left, 10.0f) && !ImGui::IsAnyItemActive()) {
        ImGui::SetScrollY(ImGui::GetScrollY() - ImGui::GetIO().MouseDelta.y);
    }
    if (!gallery_drag_ && ImGui::GetCurrentContext() && ImGui::GetCurrentContext()->InputEventsQueue.empty())
        gallery_drag_moved_ = false;
    ImGui::End();
    ImGui::PopStyleColor();
}

void App::draw_quick_palette() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    float x = std::clamp(quick_x_, vp->WorkPos.x + 8.0f, vp->WorkPos.x + vp->WorkSize.x - 220.0f);
    float y = std::clamp(quick_y_, vp->WorkPos.y + 8.0f, vp->WorkPos.y + vp->WorkSize.y - 180.0f);
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::Begin("quick-colours", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);
    ImGui::TextUnformatted("Pick a colour");
    for (int i = 0; i < favourite_count_; ++i) {
        if (i) ImGui::SameLine();
        char id[16];
        std::snprintf(id, sizeof(id), "qfav%d", i);
        if (draw_colour_chip(id, favourites_[i], 44.0f)) quick_open_ = false;
    }
    for (int i = 0; i < recent_count_; ++i) {
        if (i || favourite_count_) ImGui::SameLine();
        char id[16];
        std::snprintf(id, sizeof(id), "qrec%d", i);
        if (draw_colour_chip(id, recent_[i], 44.0f)) quick_open_ = false;
        note_layout(id);
    }
    note_window("quick");
    const ImVec2 p = ImGui::GetWindowPos();
    const ImVec2 s = ImGui::GetWindowSize();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (ImGui::IsMouseClicked(0) && (mouse.x < p.x || mouse.y < p.y || mouse.x > p.x + s.x || mouse.y > p.y + s.y))
        quick_open_ = false;
    ImGui::End();
}

bool App::frame() {
    const Uint64 started = SDL_GetTicksNS();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        ImGui_ImplSDL3_ProcessEvent(&event);
        handle_sdl_pen(&event);
        if (event.type == SDL_EVENT_QUIT) return false;
        if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return false;
    }
    consume_pen();
    if (draw_mode_ && canvas_) canvas_->airbrush_tick(ImGui::GetIO().DeltaTime > 0 ? ImGui::GetIO().DeltaTime : 0.016f);

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (test_mode_) draw_test();
    else {
        draw_mode_ = true;
        layout_debug_[0] = 0;
        panel_drawn_[0] = panel_drawn_[1] = panel_drawn_[2] = false;
        if (!panels_loaded_) load_panels();
        if (!favourites_loaded_) load_favourites();
#ifdef __EMSCRIPTEN__
        share_ok_ = EM_ASM_INT({ return window.sketchCanShareFiles && window.sketchCanShareFiles() ? 1 : 0; }) != 0;
#endif
        draw_canvas_ui();
        const ImGuiViewport* layout_vp = ImGui::GetMainViewport();
        std::snprintf(layout_debug_ + std::strlen(layout_debug_), sizeof(layout_debug_) - std::strlen(layout_debug_),
                      "view=%.1f,%.1f\n", layout_vp->WorkSize.x, layout_vp->WorkSize.y);
        std::snprintf(debug_, sizeof(debug_),
                      "draw=1 brush=%d size=%.1f opacity=%.2f strokes=%d stamps=%d layers=%d "
                      "float16=%d zoom=%.2f frame_ms=%.2f hover_preview=%d finger_draws=%d "
                      "active=%d undo=%d redo=%d picker=%d drop=%d sample=%d bright=%.2f "
                      "cr=%.3f cg=%.3f cb=%.3f recent=%d\n",
                      canvas_ ? static_cast<int>(canvas_->brush()) : -1, canvas_ ? canvas_->size() : 0.0f,
                      canvas_ ? canvas_->opacity() : 0.0f, canvas_ ? canvas_->stroke_count() : 0,
                      canvas_ ? canvas_->stamp_count() : 0, canvas_ ? canvas_->layer_count() : 0,
                      canvas_ && canvas_->float16() ? 1 : 0, canvas_ ? canvas_->zoom() : 1.0f,
                      static_cast<double>(frame_ms_), profile_hover_ ? 1 : 0, finger_draws_ ? 1 : 0,
                      canvas_ ? canvas_->active_layer() : 0, canvas_ ? canvas_->undo_count() : 0,
                      canvas_ ? canvas_->redo_count() : 0, picker_open_ ? 1 : 0, eyedropper_ ? 1 : 0,
                      sample_pending_ ? 1 : 0,
                      static_cast<double>(picker_bright_),
                      canvas_ ? canvas_->color().r : 0.0, canvas_ ? canvas_->color().g : 0.0,
                      canvas_ ? canvas_->color().b : 0.0, recent_count_);
        std::snprintf(debug_ + std::strlen(debug_), sizeof(debug_) - std::strlen(debug_), "tour=%d step=%d whats=%d\n",
                      tour_active_ ? 1 : 0, tour_step_, whats_open_ ? 1 : 0);
    }
    ImGui::Render();

    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    int css_w = 0, css_h = 0;
    SDL_GetWindowSize(window_, &css_w, &css_h);
    const float dpr = css_w > 0 ? static_cast<float>(w) / static_cast<float>(css_w) : 1.0f;
    if (canvas_) canvas_->resize(w, h, dpr, static_cast<float>(css_w), static_cast<float>(css_h));
    if (restore_pending_ && !restore_started_ && canvas_ && !test_mode_ && w > 0) {
        restore_started_ = true;
#ifdef __EMSCRIPTEN__
        EM_ASM({
            if (!window.sketchStoreLoad || !Module._sketch_write_layer) {
                if (Module._sketch_restore_done) Module._sketch_restore_done();
                return;
            }
            window.sketchStoreLoad().then(function (drawing) {
                if (window.sketchApplyDrawing) window.sketchApplyDrawing(drawing);
                Module._sketch_restore_done();
            }).catch(function () { Module._sketch_restore_done(); });
        });
#else
        restore_pending_ = false;
#endif
    }
    if (canvas_ && canvas_->take_dirty()) {
        save_soon_ = true;
        save_at_ = ImGui::GetTime() + 0.6;
    }
    if (save_soon_ && ImGui::GetTime() >= save_at_) save_drawing();
    glViewport(0, 0, w, h);
    glClearColor(0.98f, 0.96f, 0.93f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!test_mode_ && canvas_) canvas_->composite();
    if (sample_pending_ && canvas_) {
        float r = 0, g = 0, b = 0;
        const float dpr = css_w > 0 ? static_cast<float>(w) / static_cast<float>(css_w) : 1.0f;
        canvas_->sample_display(static_cast<int>(sample_x_ * dpr), static_cast<int>(sample_y_ * dpr), &r, &g, &b);
        apply_colour({r, g, b, 1}, true);
        eyedropper_ = false;
        sample_pending_ = false;
    }
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    SDL_GL_SwapWindow(window_);
    frame_ms_ = static_cast<float>(SDL_GetTicksNS() - started) / 1.0e6f;
    return true;
}

bool App::layout_rect(const char* name, float* x, float* y, float* w, float* h) const {
    const char* at = std::strstr(layout_debug_, name);
    if (!at) return false;
    at += std::strlen(name);
    if (*at != '=') return false;
    return std::sscanf(at + 1, "%f,%f,%f,%f", x, y, w, h) == 4;
}

void App::maybe_start_tour() {
#ifdef __EMSCRIPTEN__
    const int seen = EM_ASM_INT({
        try { return localStorage.getItem('sketchbook.tourSeen') ? 1 : 0; } catch (e) { return 1; }
    });
    if (seen) return;
#endif
    tour_active_ = true;
    set_tour_step(0);
}

void App::clear_gallery_drag() {
    gallery_drag_ = false;
    gallery_drag_moved_ = false;
    gallery_drag_id_ = -1;
    gallery_scroll_drag_ = 0;
}

void App::restore_tour_brush() {
    if (tour_step_ == 3 && canvas_) canvas_->set_brush(static_cast<BrushKind>(tour_brush_before_erase_));
}

void App::finish_tour() {
    restore_tour_brush();
    tour_step_ = 0;
    tour_active_ = false;
#ifdef __EMSCRIPTEN__
    EM_ASM({ try { localStorage.setItem('sketchbook.tourSeen', '1'); } catch (e) {} });
#endif
}

void App::set_tour_step(int step) {
    if (tour_step_ == 3 && step != 3) restore_tour_brush();
    if (step == 3 && canvas_) tour_brush_before_erase_ = static_cast<int>(canvas_->brush());
    tour_step_ = step;
    tour_did_undo_ = false;
    tour_did_erase_ = false;
    tour_strokes_at_ = canvas_ ? canvas_->stroke_count() : 0;
    tour_zoom_at_ = canvas_ ? canvas_->zoom() : 1.0f;
}

void App::blend_thumbnail(std::vector<unsigned char>& small, int tw, int th, const LayerPixels& pixels,
                          const CanvasLayer& layer) const {
    if (tw <= 0 || th <= 0 || pixels.width <= 0 || pixels.height <= 0) return;
    for (int y = 0; y < th; ++y) {
        const int sy = std::min(pixels.height - 1, y * pixels.height / th);
        for (int x = 0; x < tw; ++x) {
            const int sx = std::min(pixels.width - 1, x * pixels.width / tw);
            const std::size_t src = static_cast<std::size_t>((sy * pixels.width + sx) * 4);
            const std::size_t dst = static_cast<std::size_t>((y * tw + x) * 4);
            const float sa = (pixels.rgba[src + 3] / 255.0f) * layer.opacity;
            for (int c = 0; c < 3; ++c) {
                const float sc = pixels.rgba[src + static_cast<std::size_t>(c)] * layer.opacity;
                small[dst + static_cast<std::size_t>(c)] = static_cast<unsigned char>(
                    std::clamp(sc + small[dst + static_cast<std::size_t>(c)] * (1.0f - sa), 0.0f, 255.0f));
            }
            small[dst + 3] = 255;
        }
    }
}

void App::save_thumbnail(const std::vector<unsigned char>& small, int tw, int th) {
    if (tw <= 0 || th <= 0 || small.size() < static_cast<std::size_t>(tw * th * 4)) return;
    std::vector<unsigned char> png;
    if (!write_png_rgba8(tw, th, small.data(), png)) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({
        if (window.sketchSetThumb) window.sketchSetThumb($0, $1, $2, $3);
    }, png.data(), static_cast<int>(png.size()), tw, th);
#endif
}

unsigned App::thumb_texture(int index) {
#ifdef __EMSCRIPTEN__
    char id[32] = "";
    double updated = 0;
    const int nbytes = EM_ASM_INT({
        const row = window.sketchGalleryCache && window.sketchGalleryCache[$0];
        stringToUTF8(row ? row.id : "", $1, 32);
        return row && row.thumb && row.thumb.bytes ? row.thumb.bytes.length : 0;
    }, index, id);
    updated = EM_ASM_DOUBLE({
        const row = window.sketchGalleryCache && window.sketchGalleryCache[$0];
        return row ? (row.updated || 0) : 0;
    }, index);
    if (nbytes <= 0 || id[0] == 0) return 0;
    for (int i = 0; i < thumb_count_; ++i) {
        if (std::strcmp(thumbs_[i].id, id) != 0) continue;
        if (thumbs_[i].updated == updated) {
            thumbs_[i].used = thumb_frame_;
            return thumbs_[i].tex;
        }
        if (thumbs_[i].tex) glDeleteTextures(1, &thumbs_[i].tex);
        thumbs_[i] = thumbs_[--thumb_count_];
        break;
    }
    if (thumb_count_ >= 64) {
        int evict = -1;
        for (int i = 0; i < thumb_count_; ++i) {
            if (thumbs_[i].used != thumb_frame_) {
                evict = i;
                break;
            }
        }
        if (evict < 0) return 0;
        if (thumbs_[evict].tex) glDeleteTextures(1, &thumbs_[evict].tex);
        thumbs_[evict] = thumbs_[--thumb_count_];
    }
    std::vector<unsigned char> png(static_cast<std::size_t>(nbytes));
    EM_ASM({
        const row = window.sketchGalleryCache && window.sketchGalleryCache[$0];
        if (!row || !row.thumb || !row.thumb.bytes) return;
        HEAPU8.set(row.thumb.bytes, $1);
    }, index, png.data());
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;
    if (!read_png_rgba8(png.data(), png.size(), w, h, rgba)) return 0;
    unsigned tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    ThumbTex& slot = thumbs_[thumb_count_++];
    std::snprintf(slot.id, sizeof(slot.id), "%s", id);
    slot.tex = tex;
    slot.w = w;
    slot.h = h;
    slot.updated = updated;
    slot.used = thumb_frame_;
    return tex;
#else
    (void)index;
    return 0;
#endif
}

void App::draw_tour() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const char* lines[] = {
        "Pen draws. Fingers move the page. Your turn: draw a little line, or tap Next.",
        "Pinch to zoom, and twist to turn the page. Try it, or tap Next.",
        "Your turn! Tap with two fingers to undo. Three fingers redo. Or tap Next.",
        profile_side_button_ ? "Hold the side button to erase. Try it, or tap Next."
                             : "Tap the eraser, then rub something out. Or tap Next.",
        "Tap a colour on the dock. Long-press the page for more colours, and pin a favourite.",
        "Open Layers, then drag the panel by its title.",
        "Save keeps a picture. Gallery holds your drawings. Share shows up when the tablet can.",
    };
    const int steps = 7;
    if (tour_step_ < 0) tour_step_ = 0;
    if (tour_step_ >= steps) {
        finish_tour();
        return;
    }
    if (tour_step_ == 0 && canvas_ && canvas_->stroke_count() > tour_strokes_at_) set_tour_step(1);
    else if (tour_step_ == 1 && canvas_ && std::fabs(canvas_->zoom() - tour_zoom_at_) > 0.05f) set_tour_step(2);
    else if (tour_step_ == 2 && tour_did_undo_) set_tour_step(3);
    else if (tour_step_ == 3 && tour_did_erase_ && !(canvas_ && canvas_->stroking())) set_tour_step(4);

    float sx = vp->WorkPos.x + vp->WorkSize.x * 0.5f - 70.0f;
    float sy = vp->WorkPos.y + vp->WorkSize.y * 0.28f;
    float sw = 140.0f, sh = 90.0f;
    if (tour_step_ >= 3) {
        const char* spot = tour_step_ == 3 ? "eraser" : tour_step_ == 4 ? "chip" : tour_step_ == 5 ? "layers" : "save";
        layout_rect(spot, &sx, &sy, &sw, &sh);
    }

    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("tour-dim", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 dim = IM_COL32(30, 24, 28, 150);
    const float x0 = vp->WorkPos.x, y0 = vp->WorkPos.y;
    const float x1 = x0 + vp->WorkSize.x, y1 = y0 + vp->WorkSize.y;
    draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, sy), dim);
    draw->AddRectFilled(ImVec2(x0, sy + sh), ImVec2(x1, y1), dim);
    draw->AddRectFilled(ImVec2(x0, sy), ImVec2(sx, sy + sh), dim);
    draw->AddRectFilled(ImVec2(sx + sw, sy), ImVec2(x1, sy + sh), dim);
    draw->AddRect(ImVec2(sx - 4, sy - 4), ImVec2(sx + sw + 4, sy + sh + 4), IM_COL32(255, 214, 120, 255), 12.0f, 0, 3.0f);
    ImGui::End();
    ImGui::PopStyleVar();

    const float bubble_w = std::min(420.0f, vp->WorkSize.x - 24.0f);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float wrap_w = std::max(40.0f, bubble_w - style.WindowPadding.x * 2.0f);
    const ImVec2 text = ImGui::CalcTextSize(lines[tour_step_], nullptr, false, wrap_w);
    // AlwaysAutoResize uses the previous frame, so the first frame is too short for Next/Skip.
    // NoNav keeps keyboard focus from landing on Next as the bubble appears; a mouse click
    // on that frame would otherwise be treated as a cancelled nav activation and ignored.
    const float bubble_h = style.WindowPadding.y * 2.0f + text.y + style.ItemSpacing.y + 22.0f +
                           style.ItemSpacing.y + 44.0f;
    float bx = std::clamp(sx, vp->WorkPos.x + 12.0f, vp->WorkPos.x + vp->WorkSize.x - bubble_w - 12.0f);
    float by = sy + sh + 12.0f;
    if (by + bubble_h > vp->WorkPos.y + vp->WorkSize.y - 8.0f)
        by = std::max(vp->WorkPos.y + 8.0f, sy - bubble_h - 12.0f);
    ImGui::SetNextWindowPos(ImVec2(bx, by));
    ImGui::SetNextWindowSize(ImVec2(bubble_w, bubble_h));
    ImGui::Begin("tour", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav);
    ImGui::PushTextWrapPos(bubble_w - 24.0f);
    ImGui::TextUnformatted(lines[tour_step_]);
    ImGui::PopTextWrapPos();
    const ImVec2 dots = ImGui::GetCursorScreenPos();
    for (int i = 0; i < steps; ++i) {
        const ImVec2 c(dots.x + 10.0f + i * 18.0f, dots.y + 10.0f);
        ImGui::GetWindowDrawList()->AddCircleFilled(c, i == tour_step_ ? 5.0f : 3.5f,
                                                    i == tour_step_ ? IM_COL32(52, 110, 128, 255) : IM_COL32(180, 168, 150, 255));
    }
    ImGui::Dummy(ImVec2(steps * 18.0f, 22.0f));
    if (dark_button(tour_step_ == steps - 1 ? "Done" : "Next", 100, 44)) {
        if (tour_step_ == steps - 1) finish_tour();
        else {
            set_tour_step(tour_step_ + 1);
        }
    }
    note_layout("tournext");
    ImGui::SameLine();
    if (light_button("Skip", 100, 44)) finish_tour();
    note_layout("tourskip");
    note_window("tour");
    ImGui::End();
    if (ImGuiWindow* dim = ImGui::FindWindowByName("tour-dim")) ImGui::BringWindowToDisplayFront(dim);
    if (ImGuiWindow* bubble = ImGui::FindWindowByName("tour")) ImGui::BringWindowToDisplayFront(bubble);
}

void App::draw_whats_new() {
    if (!whats_loaded_) {
        whats_loaded_ = true;
#ifdef __EMSCRIPTEN__
        EM_ASM({
            if (window.sketchLoadWhatsNew) window.sketchLoadWhatsNew();
        });
        const char* seen = nullptr;
        char seen_buf[24] = "";
        EM_ASM({
            const text = window.sketchWhatsNewSeen ? window.sketchWhatsNewSeen() : "";
            stringToUTF8(text, $0, 24);
        }, seen_buf);
        seen = seen_buf;
        EM_ASM({
            const text = window.sketchWhatsNewVersion ? window.sketchWhatsNewVersion() : "";
            stringToUTF8(text, $0, 24);
        }, whats_version_);
        const int n = EM_ASM_INT({ return window.sketchWhatsNewCount ? window.sketchWhatsNewCount() : 0; });
        whats_count_ = 0;
        for (int i = 0; i < n && whats_count_ < 12; ++i) {
            WhatsEntry entry{};
            EM_ASM({
                const row = window.sketchWhatsNewEntry ? window.sketchWhatsNewEntry($0) : null;
                stringToUTF8(row ? row.version : "", $1, 24);
                stringToUTF8(row ? row.title : "", $2, 80);
                stringToUTF8(row ? row.text : "", $3, 180);
                stringToUTF8(row && row.credit ? row.credit : "", $4, 64);
            }, i, entry.version, entry.title, entry.text, entry.credit);
            entry.tour_step = EM_ASM_INT({
                const row = window.sketchWhatsNewEntry ? window.sketchWhatsNewEntry($0) : null;
                return row && row.tourStep != null ? row.tourStep : -1;
            }, i);
            if (seen[0] && std::strcmp(entry.version, seen) <= 0) continue;
            whats_[whats_count_++] = entry;
        }
        whats_open_ = whats_count_ > 0;
#endif
    }
    if (!whats_open_ || whats_count_ <= 0) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float card_w = std::min(440.0f, vp->WorkSize.x - 24.0f);
    const float card_h = std::min(520.0f, vp->WorkSize.y - 24.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 12.0f, vp->WorkPos.y + 12.0f));
    ImGui::SetNextWindowSize(ImVec2(card_w, card_h));
    ImGui::Begin("whats-new", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
    ImGui::TextUnformatted("What's new");
    ImGui::BeginChild("whats-list", ImVec2(0, card_h - 110.0f), false);
    for (int i = 0; i < whats_count_; ++i) {
        ImGui::PushID(i);
        ImGui::TextUnformatted(whats_[i].title);
        ImGui::PushTextWrapPos(card_w - 36.0f);
        ImGui::TextUnformatted(whats_[i].text);
        ImGui::PopTextWrapPos();
        if (whats_[i].credit[0]) ImGui::Text("Idea by %s", whats_[i].credit);
        if (whats_[i].tour_step >= 0 && light_button("Show me", 120, 44)) {
            whats_open_ = false;
            tour_active_ = true;
            set_tour_step(whats_[i].tour_step);
#ifdef __EMSCRIPTEN__
            EM_ASM({ if (window.sketchMarkWhatsNewSeen) window.sketchMarkWhatsNewSeen(); });
#endif
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (dark_button("Got it", 120, 44)) {
        whats_open_ = false;
#ifdef __EMSCRIPTEN__
        EM_ASM({
            if (window.sketchMarkWhatsNewSeen) window.sketchMarkWhatsNewSeen();
        });
#endif
    }
    note_layout("whatsgot");
    note_window("whats");
    ImGui::End();
}
