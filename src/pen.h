// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <cstdint>

enum class PointerKind : int { mouse = 0, pen = 1, touch = 2 };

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

#ifdef __cplusplus
extern "C" {
#endif
void pen_on_event(int pointer_type, int pointer_id, float x, float y, float pressure,
                  float tilt_x, float tilt_y, float altitude, float azimuth, float twist,
                  int buttons, float width, float height, int coalesced, int predicted,
                  int phase);
#ifdef __cplusplus
}
#endif
