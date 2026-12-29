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
    if (start_in_test) begin_step(0);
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
    ImGui::SetWindowFontScale(1.0f);
    if (!profile_saved_) save_profile();
}

void App::save_profile() {
    const PenStats& s = pen_stats();
    const char* eraser = result_[4] == 1 ? "yes" : result_[4] == 2 ? "skipped" : "no";
    char json[384];
    std::snprintf(json, sizeof(json),
                  "{\"v\":1,\"pressureMin\":%.4f,\"pressureMax\":%.4f,\"tilt\":%s,\"hover\":%s,"
                  "\"sideButton\":%s,\"eraser\":\"%s\",\"touch\":%s}",
                  static_cast<double>(s.min_pressure), static_cast<double>(s.max_pressure),
                  result_[1] == 1 ? "true" : "false", result_[2] == 1 ? "true" : "false",
                  result_[3] == 1 ? "true" : "false", eraser, result_[5] == 1 ? "true" : "false");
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
    if (dark_button("Home", 88, btn_h)) {
        test_mode_ = false;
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
