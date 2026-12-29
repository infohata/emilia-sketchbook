// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

struct SDL_Window;
struct SDL_GLContextState;
using SDL_GLContext = SDL_GLContextState*;
struct ImDrawList;

class App {
public:
    explicit App(bool start_in_test);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool ok() const { return ok_; }
    bool frame();
    const char* debug_text() const { return debug_; }

private:
    void apply_theme();
    void handle_sdl_pen(const void* event);
    void draw_home();
    void draw_test();
    void draw_details();
    void draw_event_log();
    void draw_wizard();
    void draw_summary();
    void draw_mascot(ImDrawList* draw, float x, float y, int mood);
    void draw_confetti(ImDrawList* draw);
    void draw_mark(ImDrawList* draw, float x, float y, float size, int result);
    bool dark_button(const char* label, float width, float height);
    bool light_button(const char* label, float width, float height);
    void consume_pen();
    void begin_step(int step);
    void mark_pass();
    void mark_skip();
    bool step_passed() const;
    void save_profile();

    SDL_Window* window_ = nullptr;
    SDL_GLContext gl_ = nullptr;
    bool ok_ = false;
    bool test_mode_ = false;
    bool hovering_ = false;
    float hover_x_ = 0;
    float hover_y_ = 0;
    bool details_ = false;
    bool log_open_ = false;
    int step_ = 0;
    int result_[7]{};  // 0 open, 1 pass, 2 skip
    float cheer_ = 0;
    int touch_pen_pts_ = 0;
    bool profile_saved_ = false;
    char debug_[8192]{};
};
