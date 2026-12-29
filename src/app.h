// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

struct SDL_Window;
struct SDL_GLContextState;
using SDL_GLContext = SDL_GLContextState*;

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
    void consume_pen();

    SDL_Window* window_ = nullptr;
    SDL_GLContext gl_ = nullptr;
    bool ok_ = false;
    bool test_mode_ = false;
    bool hovering_ = false;
    float hover_x_ = 0;
    float hover_y_ = 0;
    char debug_[2048]{};
};
