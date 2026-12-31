// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "app.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace {
App* g_app = nullptr;

#ifdef __EMSCRIPTEN__
bool url_wants_setup() {
    const int yes = EM_ASM_INT({
        try {
            if (new URLSearchParams(location.search).has('test')) return 1;
            if (window.sketchHasProfile && !window.sketchHasProfile()) return 1;
            return 0;
        } catch (e) {
            return 1;
        }
    });
    return yes != 0;
}
#endif
}  // namespace

extern "C" {
#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
const char* sketch_debug() {
    return g_app ? g_app->debug_text() : "";
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_set_brush(int kind) {
    if (g_app) g_app->set_brush(kind);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_clear() {
    if (g_app) g_app->clear_canvas();
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_import_rgba(const unsigned char* rgba, int width, int height) {
    if (g_app) g_app->import_rgba(rgba, width, height);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_write_layer(int index, const unsigned char* rgba, int width, int height) {
    if (g_app) g_app->write_layer_rgba(index, rgba, width, height);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_set_layer_visible(int index, int visible) {
    if (g_app) g_app->set_layer_visible(index, visible != 0);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_set_layer_opacity(int index, float opacity) {
    if (g_app) g_app->set_layer_opacity(index, opacity);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_select_layer(int index) {
    if (g_app) g_app->select_layer(index);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_restore_done() {
    if (g_app) g_app->restore_done();
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_flush_save() {
    if (g_app) g_app->save_drawing();
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_show_layers(int open) {
    if (g_app) g_app->show_layers(open != 0);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_show_picker(int open) {
    if (g_app) g_app->show_picker(open != 0);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_show_more(int open) {
    if (g_app) g_app->show_more(open != 0);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_show_gallery(int open) {
    if (g_app) g_app->show_gallery(open != 0);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_reset_document() {
    if (g_app) g_app->reset_document();
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
int sketch_add_layer() {
    return g_app ? g_app->add_layer() : -1;
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
const char* sketch_debug_layout() {
    return g_app ? g_app->debug_layout() : "";
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_set_eyedropper(int on) {
    if (g_app) g_app->set_eyedropper(on != 0);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_set_bright(float bright) {
    if (g_app) g_app->set_bright(bright);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void sketch_set_rgb(float r, float g, float b) {
    if (g_app) g_app->set_rgb(r, g, b);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
int sketch_debug_pixel(int x, int y) {
    if (!g_app) return -1;
    return g_app->debug_pixel(x, y);
}
}

#ifdef __EMSCRIPTEN__
int main() try {
    static App app(url_wants_setup());
    // First launch and ?test open setup. A saved profile opens the drawing canvas.
    if (!app.ok()) throw std::runtime_error(std::string("No window: ") + SDL_GetError());
    g_app = &app;
    emscripten_set_main_loop([] { app.frame(); }, 0, false);
    return 0;
} catch (const std::exception& problem) {
    std::fprintf(stderr, "%s\n", problem.what());
    abort();
}
#else
int main(int count, char** arguments) try {
    bool test = false;
    for (int i = 1; i < count; ++i)
        if (std::strcmp(arguments[i], "--test") == 0) test = true;
    App app(test);
    if (!app.ok()) {
        std::fprintf(stderr, "No window: %s\n", SDL_GetError());
        return 1;
    }
    g_app = &app;
    if (count > 2 && std::strcmp(arguments[1], "picture") == 0) {
        for (int i = 0; i < 4; ++i) app.frame();
        return 0;
    }
    while (app.frame()) {}
    return 0;
} catch (const std::exception& problem) {
    std::fprintf(stderr, "%s\n", problem.what());
    return 1;
}
#endif
