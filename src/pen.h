// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <cstdint>

enum class PointerKind : int { mouse = 0, pen = 1, touch = 2, other = 3 };

enum class PenPhase : int { down = 0, move = 1, up = 2, hover = 3, leave = 4 };

struct PenEvent {
    PointerKind pointer_type = PointerKind::mouse;
    int pointer_id = 0;
    float x = 0;
    float y = 0;
    float pressure = 0;
    float tilt_x = 0;
    float tilt_y = 0;
    float altitude = 0;
    float azimuth = 0;
    float twist = 0;
    int buttons = 0;
    float width = 1;
    float height = 1;
    int coalesced = 1;
    int predicted = 0;
    PenPhase phase = PenPhase::move;
    int button = -1;
};

struct PenStats {
    bool have_pressure = false;
    float min_pressure = 0;
    float max_pressure = 0;
    int hover_moves = 0;
    float last_hover_x = 0;
    float last_hover_y = 0;
    int buttons_or_mouse = 0;
    int buttons_or_pen = 0;
    int buttons_or_touch = 0;
    int buttons_or_other = 0;
    bool eraser_seen = false;
    bool barrel_seen = false;
    bool quirk_seen = false;
    bool have_tilt = false;
    float min_tilt = 0;
    float max_tilt = 0;
    int coalesced_total = 0;
    int predicted_total = 0;
    float peak_rate = 0;
    bool seen_mouse = false;
    bool seen_pen = false;
    bool seen_touch = false;
    bool seen_other = false;
};

// Queue filled by the web Pointer Events bridge, or by SDL pen events on desktop.
void pen_push(const PenEvent& event);
bool pen_pop(PenEvent& event);
void pen_clear();

// Last sample of each pointer type, for the test page.
const PenEvent& pen_last(PointerKind kind);
int pen_event_count();
void pen_note_frame_events(int count);
float pen_event_rate();
const PenStats& pen_stats();
void pen_reset_stats();

#ifdef __cplusplus
extern "C" {
#endif
void pen_on_event(int pointer_type, int pointer_id, float x, float y, float pressure,
                  float tilt_x, float tilt_y, float altitude, float azimuth, float twist,
                  int buttons, float width, float height, int coalesced, int predicted,
                  int phase, int button);
#ifdef __cplusplus
}
#endif
