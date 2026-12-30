// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <cstdint>
#include <vector>

static constexpr int kMaxLayers = 10;
static constexpr std::size_t kHistoryBudget = 48u * 1024u * 1024u;

enum class BrushKind : int { pencil = 0, ink = 1, marker = 2, airbrush = 3, eraser = 4 };

struct CanvasColor {
    float r = 0.12f;
    float g = 0.11f;
    float b = 0.14f;
    float a = 1.0f;
};

// One paint layer. Extra layers can be added later without changing stroke code.
struct CanvasLayer {
    unsigned tex = 0;
    unsigned fbo = 0;
    bool visible = true;
    float opacity = 1.0f;
    char name[24] = "Layer";
};

struct LayerPixels {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;
};

class Canvas {
public:
    bool init();
    void shutdown();
    bool ok() const { return ok_; }
    bool float16() const { return float16_; }

    void resize(int pixel_w, int pixel_h, float dpr, float css_w, float css_h);
    void clear();
    void clear_layer(int index);
    void composite();
    bool export_png_rgba(LayerPixels& out);
    bool export_flat(LayerPixels& out8, std::vector<std::uint16_t>* out16);
    void reset_document();
    int pixel_width() const { return pixel_w_; }
    int pixel_height() const { return pixel_h_; }
    bool sample_display(int pixel_x, int pixel_y, float* r, float* g, float* b);
    bool read_layer(int index, LayerPixels& out);
    bool write_layer(int index, const LayerPixels& in);
    bool import_image(const unsigned char* rgba, int width, int height);

    int add_layer();
    bool delete_layer(int index);
    bool select_layer(int index);
    int active_layer() const { return active_layer_; }
    bool set_layer_visible(int index, bool visible);
    bool set_layer_opacity(int index, float opacity);
    bool move_layer(int index, int delta);
    const CanvasLayer& layer(int index) const { return layers_[static_cast<std::size_t>(index)]; }

    bool undo();
    bool redo();
    int undo_count() const { return static_cast<int>(undo_.size()); }
    int redo_count() const { return static_cast<int>(redo_.size()); }
    void mark_dirty() { dirty_save_ = true; }
    bool take_dirty() {
        const bool dirty = dirty_save_;
        dirty_save_ = false;
        return dirty;
    }

    void set_brush(BrushKind kind) { brush_ = kind; }
    BrushKind brush() const { return brush_; }
    void set_size(float size) { size_ = size; }
    float size() const { return size_; }
    void set_opacity(float opacity) { opacity_ = opacity; }
    float opacity() const { return opacity_; }
    void set_color(CanvasColor color) { color_ = color; }
    CanvasColor color() const { return color_; }
    void set_pressure_range(float min_p, float max_p);
    void set_side_eraser(bool enabled) { side_eraser_ = enabled; }

    void begin_stroke(float x, float y, float pressure, float tilt_x, float tilt_y, int buttons);
    void add_point(float x, float y, float pressure, float tilt_x, float tilt_y, int buttons);
    void end_stroke();
    void airbrush_tick(float dt);
    bool stroking() const { return stroking_; }

    void pan_by(float dx, float dy);
    void zoom_rotate(float factor, float radians, float cx, float cy);
    void reset_view();
    float zoom() const { return zoom_; }

    void screen_to_canvas(float sx, float sy, float* cx, float* cy) const;
    float preview_radius() const;

    int stroke_count() const { return stroke_count_; }
    int stamp_count() const { return stamp_count_; }
    int layer_count() const { return static_cast<int>(layers_.size()); }

private:
    bool make_target(CanvasLayer& layer, int w, int h);
    void destroy_target(CanvasLayer& layer);
    bool compile();
    void stamp(float x, float y, float pressure, float tilt_x, float tilt_y, int buttons);
    float norm_pressure(float pressure) const;
    BrushKind active_brush(int buttons) const;
    void begin_history();
    void commit_history();
    void expand_dirty(float x, float y, float radius);
    bool read_rect(unsigned fbo, int x, int y, int w, int h, std::vector<unsigned char>& out);
    void write_rect(int layer, int x, int y, int w, int h, const std::vector<unsigned char>& rgba);
    void trim_history();
    void ensure_scratch();

    bool ok_ = false;
    bool float16_ = false;
    int pixel_w_ = 0;
    int pixel_h_ = 0;
    float dpr_ = 1.0f;
    float css_w_ = 1.0f;
    float css_h_ = 1.0f;
    std::vector<CanvasLayer> layers_;
    int active_layer_ = 0;
    unsigned stamp_prog_ = 0;
    unsigned blit_prog_ = 0;
    unsigned vao_ = 0;
    unsigned vbo_ = 0;
    unsigned scratch_tex_ = 0;
    unsigned scratch_fbo_ = 0;
    unsigned read_tex_ = 0;
    unsigned read_fbo_ = 0;
    BrushKind brush_ = BrushKind::ink;
    float size_ = 10.0f;
    float opacity_ = 1.0f;
    CanvasColor color_{};
    float pressure_min_ = 0.0f;
    float pressure_max_ = 1.0f;
    bool side_eraser_ = false;
    bool stroking_ = false;
    float last_x_ = 0;
    float last_y_ = 0;
    float smooth_x_ = 0;
    float smooth_y_ = 0;
    float last_pressure_ = 0.5f;
    float last_tilt_x_ = 0;
    float last_tilt_y_ = 0;
    int last_buttons_ = 0;
    float pan_x_ = 0;
    float pan_y_ = 0;
    float zoom_ = 1.0f;
    float rot_ = 0;
    int stroke_count_ = 0;
    int stamp_count_ = 0;
    bool dirty_save_ = false;
    bool history_open_ = false;
    int dirty_x0_ = 0;
    int dirty_y0_ = 0;
    int dirty_x1_ = 0;
    int dirty_y1_ = 0;
    struct HistoryStep {
        int layer = 0;
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        std::vector<unsigned char> before;
        std::vector<unsigned char> after;
    };
    std::vector<HistoryStep> undo_;
    std::vector<HistoryStep> redo_;
    std::size_t history_bytes_ = 0;
};
