// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "app.h"

#include "app_name.h"
#include "pen.h"
#include "probe.h"

#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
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

std::vector<StrokePoint> pen_trace;
std::vector<TouchDot> touch_dots;
bool stroking = false;

const char* kind_name(PointerKind kind) {
    if (kind == PointerKind::pen) return "pen";
    if (kind == PointerKind::touch) return "touch";
    return "mouse";
}

void format_event(char* out, int out_size, const PenEvent& e) {
    std::snprintf(out, static_cast<std::size_t>(out_size),
                  "%s id=%d phase=%d xy=%.1f,%.1f p=%.3f tilt=%.1f,%.1f alt=%.3f az=%.3f "
                  "twist=%.1f buttons=%d size=%.1fx%.1f coal=%d pred=%d",
                  kind_name(e.pointer_type), e.pointer_id, static_cast<int>(e.phase), e.x, e.y,
                  e.pressure, e.tilt_x, e.tilt_y, e.altitude, e.azimuth, e.twist, e.buttons,
                  e.width, e.height, e.coalesced, e.predicted);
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
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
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
    ok_ = true;
}

App::~App() {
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
    style.FramePadding = ImVec2(18, 14);
    style.ItemSpacing = ImVec2(14, 12);
    style.TouchExtraPadding = ImVec2(6, 6);
    style.FontSizeBase = 22;
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.98f, 0.96f, 0.93f, 0.94f);
    c[ImGuiCol_Button] = ImVec4(0.20f, 0.55f, 0.62f, 1);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.24f, 0.62f, 0.70f, 1);
    c[ImGuiCol_ButtonActive] = ImVec4(0.16f, 0.46f, 0.54f, 1);
    c[ImGuiCol_Text] = ImVec4(0.18f, 0.16f, 0.20f, 1);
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
        if (e.pointer_type == PointerKind::pen) {
            if (e.phase == PenPhase::hover) {
                hovering_ = true;
                hover_x_ = e.x;
                hover_y_ = e.y;
            } else if (e.phase == PenPhase::leave || e.phase == PenPhase::up) {
                hovering_ = e.phase != PenPhase::leave;
                stroking = false;
            }
            if (e.phase == PenPhase::down) {
                stroking = true;
                hovering_ = false;
                pen_trace.push_back({e.x, e.y, std::max(0.05f, e.pressure)});
            } else if (e.phase == PenPhase::move && stroking) {
                hovering_ = false;
                pen_trace.push_back({e.x, e.y, std::max(0.05f, e.pressure)});
            }
        } else if (e.pointer_type == PointerKind::touch &&
                   (e.phase == PenPhase::down || e.phase == PenPhase::move)) {
            touch_dots.push_back({e.x, e.y});
        }
    }
    pen_note_frame_events(n);
    if (pen_trace.size() > 4000) pen_trace.erase(pen_trace.begin(), pen_trace.begin() + 1000);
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
    const char* hint = "A quiet page for drawing. Brushes come later.";
    ImGui::SetCursorPosX((vp->WorkSize.x - ImGui::CalcTextSize(hint).x) * 0.5f);
    ImGui::TextUnformatted(hint);
    ImGui::Dummy(ImVec2(0, 28));
    const ImVec2 button(280, 64);
    ImGui::SetCursorPosX((vp->WorkSize.x - button.x) * 0.5f);
    if (ImGui::Button("Pen test", button)) test_mode_ = true;
    ImGui::Dummy(ImVec2(0, 24));
    const char* privacy = "Collects nothing. Sends nothing. Drawings stay on this device.";
    ImGui::SetCursorPosX((vp->WorkSize.x - ImGui::CalcTextSize(privacy).x) * 0.5f);
    ImGui::TextUnformatted(privacy);
    ImGui::End();
}

void App::draw_test() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled(vp->WorkPos, ImVec2(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y),
                        IM_COL32(252, 248, 240, 255));

    for (std::size_t i = 1; i < pen_trace.size(); ++i) {
        const StrokePoint& a = pen_trace[i - 1];
        const StrokePoint& b = pen_trace[i];
        const float width = 2.0f + 18.0f * b.pressure;
        draw->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, b.y), IM_COL32(40, 70, 120, 255), width);
    }
    for (const TouchDot& d : touch_dots) {
        draw->AddCircleFilled(ImVec2(d.x, d.y), 7.0f, IM_COL32(200, 90, 70, 200));
    }
    if (hovering_) {
        draw->AddCircle(ImVec2(hover_x_, hover_y_), 16.0f, IM_COL32(40, 140, 90, 255), 0, 2.5f);
        draw->AddCircleFilled(ImVec2(hover_x_, hover_y_), 3.0f, IM_COL32(40, 140, 90, 255));
    }

    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 12, vp->WorkPos.y + 12), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x - 24, 0), ImGuiCond_Always);
    ImGui::Begin("Pen test", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);
    if (ImGui::Button("Back", ImVec2(120, 48))) {
        test_mode_ = false;
        pen_trace.clear();
        touch_dots.clear();
        stroking = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear", ImVec2(120, 48))) {
        pen_trace.clear();
        touch_dots.clear();
    }
    ImGui::Text("Events/s: %.0f    total: %d", static_cast<double>(pen_event_rate()), pen_event_count());
    ImGui::Text("Hover: %s  (%.0f, %.0f)", hovering_ ? "yes" : "no", static_cast<double>(hover_x_),
                static_cast<double>(hover_y_));
    ImGui::Text("Pen draws a pressure-width line. Touch is dots only.");

    char line[384];
    format_event(line, sizeof(line), pen_last(PointerKind::pen));
    ImGui::TextWrapped("Last pen: %s", line);
    format_event(line, sizeof(line), pen_last(PointerKind::touch));
    ImGui::TextWrapped("Last touch: %s", line);
    format_event(line, sizeof(line), pen_last(PointerKind::mouse));
    ImGui::TextWrapped("Last mouse: %s", line);
    ImGui::Separator();
    ImGui::TextUnformatted("Display probe");
    ImGui::TextWrapped("%s", probe_text());
    ImGui::End();

    char pen_line[384], touch_line[384], mouse_line[384];
    format_event(pen_line, sizeof(pen_line), pen_last(PointerKind::pen));
    format_event(touch_line, sizeof(touch_line), pen_last(PointerKind::touch));
    format_event(mouse_line, sizeof(mouse_line), pen_last(PointerKind::mouse));
    std::snprintf(debug_, sizeof(debug_),
                  "test=1 hover=%d hx=%.1f hy=%.1f rate=%.1f pen_pts=%zu touch_pts=%zu\npen %s\ntouch %s\nmouse "
                  "%s\nprobe %s\n",
                  hovering_ ? 1 : 0, static_cast<double>(hover_x_), static_cast<double>(hover_y_),
                  static_cast<double>(pen_event_rate()), pen_trace.size(), touch_dots.size(), pen_line,
                  touch_line, mouse_line, probe_text());
}

bool App::frame() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        ImGui_ImplSDL3_ProcessEvent(&event);
        handle_sdl_pen(&event);
        if (event.type == SDL_EVENT_QUIT) return false;
        if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return false;
    }
    consume_pen();

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (test_mode_) draw_test();
    else {
        draw_home();
        std::snprintf(debug_, sizeof(debug_), "test=0 name=%s\n", kAppName);
    }
    ImGui::Render();

    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    glViewport(0, 0, w, h);
    glClearColor(0.98f, 0.96f, 0.93f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    SDL_GL_SwapWindow(window_);
    return true;
}
