// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

struct SDL_Window;
struct SDL_GLContextState;
using SDL_GLContext = SDL_GLContextState*;
struct ImDrawList;
#include "canvas.h"

class App {
public:
    explicit App(bool start_in_test);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool ok() const { return ok_; }
    bool frame();
    const char* debug_text() const { return debug_; }
    void set_brush(int kind);
    void clear_canvas();
    void undo();
    void redo();
    bool import_rgba(const unsigned char* rgba, int width, int height);
    bool write_layer_rgba(int index, const unsigned char* rgba, int width, int height);
    void set_layer_visible(int index, bool visible);
    void set_layer_opacity(int index, float opacity);
    void select_layer(int index);
    void restore_done();
    void save_drawing();
    void download_png();
    void download_png_sharp();
    void share_png();
    void show_gallery(bool open) {
        gallery_open_ = open;
        clear_gallery_drag();
    }
    void reset_document();
    int add_layer();
    void show_layers(bool open) { layers_open_ = open; }
    void show_picker(bool open);
    void show_more(bool open) { settings_open_ = open; }
    void set_eyedropper(bool on) { eyedropper_ = on; }
    void set_bright(float bright);
    void set_rgb(float r, float g, float b);
    int debug_pixel(int x, int y);
    const char* debug_layout() const { return layout_debug_; }

private:
    void apply_theme();
    void handle_sdl_pen(const void* event);
    void draw_home();
    void draw_canvas_ui();
    void draw_picker();
    void apply_colour(CanvasColor colour, bool remember);
    void remember_colour(CanvasColor colour);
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
    void load_profile();
    void enter_draw();
    void handle_draw_event(const struct PenEvent& event);

    SDL_Window* window_ = nullptr;
    SDL_GLContext gl_ = nullptr;
    Canvas* canvas_ = nullptr;
    bool ok_ = false;
    bool test_mode_ = false;
    bool draw_mode_ = false;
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
    bool profile_hover_ = false;
    bool profile_side_button_ = false;
    bool profile_pen_seen_ = false;
    bool finger_draws_ = false;
    bool clear_confirm_ = false;
    bool layers_open_ = false;
    bool settings_open_ = false;
    bool forget_confirm_ = false;
    bool restore_pending_ = true;
    bool restore_started_ = false;
    bool save_soon_ = false;
    double save_at_ = 0;
    int gesture_fingers_ = 0;
    int gesture_peak_ = 0;
    bool gesture_moved_ = false;
    float gesture_travel_ = 0;
    double gesture_started_ = 0;
    int touch_ids_[4] = {-1, -1, -1, -1};
    float touch_x_[4]{};
    float touch_y_[4]{};
    float touch_sx_[4]{};
    float touch_sy_[4]{};
    float frame_ms_ = 0;
    float pressure_min_ = 0;
    float pressure_max_ = 1;
    int finger_id_ = -1;
    int finger2_id_ = -1;
    float finger_x_ = 0;
    float finger_y_ = 0;
    float finger2_x_ = 0;
    float finger2_y_ = 0;
    bool picker_open_ = false;
    bool eyedropper_ = false;
    bool sample_pending_ = false;
    float sample_x_ = 0;
    float sample_y_ = 0;
    CanvasColor picker_old_{};
    float picker_h_ = 0;
    float picker_s_ = 0;
    float picker_v_ = 1;
    float picker_bright_ = 1;
    char hex_buf_[16] = "#1F1C24";
    CanvasColor recent_[10]{};
    int recent_count_ = 0;
    char debug_[8192]{};
    char layout_debug_[32768]{};
    void note_layout(const char* name);
    void load_panels();
    void save_panels();
    void note_window(const char* name);
    void draw_panel_grip(const char* id, const char* title, int panel, float* x, float* y);
    void remember_panel(int panel);
    bool pointer_on_panel(float x, float y) const;
    float panel_x_[3]{};
    float panel_y_[3]{};
    float panel_w_[3]{};
    float panel_h_[3]{};
    bool panel_set_[3]{};
    bool panel_drawn_[3]{};
    int panel_drag_ = -1;
    float panel_drag_dx_ = 0;
    float panel_drag_dy_ = 0;
    bool panels_loaded_ = false;
    bool gallery_open_ = false;
    bool gallery_drag_ = false;
    bool gallery_drag_moved_ = false;
    int gallery_drag_id_ = -1;
    float gallery_drag_start_x_ = 0;
    float gallery_drag_start_y_ = 0;
    float gallery_drag_y_ = 0;
    float gallery_scroll_drag_ = 0;
    bool share_ok_ = false;
    bool quick_open_ = false;
    float quick_x_ = 0;
    float quick_y_ = 0;
    bool finger_hold_ = false;
    double finger_hold_at_ = 0;
    float finger_hold_x_ = 0;
    float finger_hold_y_ = 0;
    CanvasColor favourites_[16]{};
    int favourite_count_ = 0;
    int fav_remove_ = -1;
    bool favourites_loaded_ = false;
    bool tour_active_ = false;
    int tour_step_ = 0;
    bool tour_did_undo_ = false;
    bool tour_did_erase_ = false;
    int tour_brush_before_erase_ = 1;
    int tour_strokes_at_ = 0;
    float tour_zoom_at_ = 1;
    bool whats_open_ = false;
    bool whats_loaded_ = false;
    char whats_version_[24]{};
    struct WhatsEntry {
        char version[24];
        char title[80];
        char text[180];
        char credit[64];
        int tour_step = -1;
    };
    WhatsEntry whats_[12]{};
    int whats_count_ = 0;
    struct ThumbTex {
        char id[32];
        unsigned tex = 0;
        int w = 0;
        int h = 0;
        double updated = 0;
        int used = 0;
    };
    ThumbTex thumbs_[64]{};
    int thumb_count_ = 0;
    int thumb_frame_ = 0;
    void load_favourites();
    void save_favourites();
    void pin_favourite(CanvasColor colour);
    void draw_gallery();
    void draw_quick_palette();
    void draw_tour();
    void draw_whats_new();
    void maybe_start_tour();
    void finish_tour();
    void restore_tour_brush();
    void clear_gallery_drag();
    void set_tour_step(int step);
    void blend_thumbnail(std::vector<unsigned char>& small, int tw, int th, const LayerPixels& pixels,
                         const CanvasLayer& layer) const;
    void save_thumbnail(const std::vector<unsigned char>& small, int tw, int th);
    unsigned thumb_texture(int index);
    bool layout_rect(const char* name, float* x, float* y, float* w, float* h) const;
    bool draw_colour_chip(const char* id, CanvasColor colour, float size);
    bool same_colour(CanvasColor a, CanvasColor b) const;
};
