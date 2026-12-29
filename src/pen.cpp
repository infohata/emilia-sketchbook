// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "pen.h"

#include <SDL3/SDL.h>

#include <deque>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define KEEP EMSCRIPTEN_KEEPALIVE
#else
#define KEEP
#endif

namespace {
std::deque<PenEvent> queue;
PenEvent last_mouse;
PenEvent last_pen;
PenEvent last_touch;
int total_events = 0;
int window_events = 0;
Uint64 window_started_ns = 0;
float rate_hz = 0;

PenEvent& slot(PointerKind kind) {
    if (kind == PointerKind::pen) return last_pen;
    if (kind == PointerKind::touch) return last_touch;
    return last_mouse;
}
}  // namespace

void pen_push(const PenEvent& event) {
    queue.push_back(event);
    slot(event.pointer_type) = event;
    ++total_events;
    ++window_events;
}

bool pen_pop(PenEvent& event) {
    if (queue.empty()) return false;
    event = queue.front();
    queue.pop_front();
    return true;
}

void pen_clear() { queue.clear(); }

const PenEvent& pen_last(PointerKind kind) { return slot(kind); }

int pen_event_count() { return total_events; }

void pen_note_frame_events(int count) {
    const Uint64 now = SDL_GetTicksNS();
    if (window_started_ns == 0) window_started_ns = now;
    window_events += count;
    const double elapsed = static_cast<double>(now - window_started_ns) / 1e9;
    if (elapsed >= 0.5) {
        rate_hz = static_cast<float>(static_cast<double>(window_events) / elapsed);
        window_events = 0;
        window_started_ns = now;
    }
}

float pen_event_rate() { return rate_hz; }

extern "C" KEEP void pen_on_event(int pointer_type, int pointer_id, float x, float y,
                                  float pressure, float tilt_x, float tilt_y, float altitude,
                                  float azimuth, float twist, int buttons, float width,
                                  float height, int coalesced, int predicted, int phase) {
    PenEvent event;
    event.pointer_type = static_cast<PointerKind>(pointer_type);
    event.pointer_id = pointer_id;
    event.x = x;
    event.y = y;
    event.pressure = pressure;
    event.tilt_x = tilt_x;
    event.tilt_y = tilt_y;
    event.altitude = altitude;
    event.azimuth = azimuth;
    event.twist = twist;
    event.buttons = buttons;
    event.width = width;
    event.height = height;
    event.coalesced = coalesced;
    event.predicted = predicted;
    event.phase = static_cast<PenPhase>(phase);
    pen_push(event);
}
