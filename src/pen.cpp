// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "pen.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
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
PenEvent last_other;
PenStats stats;
int total_events = 0;
int window_events = 0;
Uint64 window_started_ns = 0;
float rate_hz = 0;

PenEvent& slot(PointerKind kind) {
    if (kind == PointerKind::pen) return last_pen;
    if (kind == PointerKind::touch) return last_touch;
    if (kind == PointerKind::other) return last_other;
    return last_mouse;
}

int& buttons_or(PointerKind kind) {
    if (kind == PointerKind::pen) return stats.buttons_or_pen;
    if (kind == PointerKind::touch) return stats.buttons_or_touch;
    if (kind == PointerKind::other) return stats.buttons_or_other;
    return stats.buttons_or_mouse;
}

void note_stats(const PenEvent& event) {
    if (event.pointer_type == PointerKind::pen) stats.seen_pen = true;
    else if (event.pointer_type == PointerKind::touch) stats.seen_touch = true;
    else if (event.pointer_type == PointerKind::other) {
        stats.seen_other = true;
        stats.quirk_seen = true;
    } else stats.seen_mouse = true;

    buttons_or(event.pointer_type) |= event.buttons;
    if ((event.buttons & 32) != 0) stats.eraser_seen = true;
    if ((event.buttons & 2) != 0 || event.button == 2 || event.button == 5) stats.barrel_seen = true;

    const bool contact = event.phase == PenPhase::down ||
                         (event.phase == PenPhase::move && (event.buttons & 1) != 0);
    if (contact && event.pressure > 0) {
        if (!stats.have_pressure) {
            stats.min_pressure = event.pressure;
            stats.max_pressure = event.pressure;
            stats.have_pressure = true;
        } else {
            stats.min_pressure = std::min(stats.min_pressure, event.pressure);
            stats.max_pressure = std::max(stats.max_pressure, event.pressure);
        }
    }

    // Tip not pressed: Samsung hover may keep a barrel bit set, so only the tip bit matters.
    if (event.pointer_type == PointerKind::pen && event.phase == PenPhase::hover &&
        (event.buttons & 1) == 0) {
        ++stats.hover_moves;
        stats.last_hover_x = event.x;
        stats.last_hover_y = event.y;
    }

    const float tilt = std::hypot(event.tilt_x, event.tilt_y);
    if (contact) {
        if (!stats.have_tilt) {
            stats.min_tilt = tilt;
            stats.max_tilt = tilt;
            stats.have_tilt = true;
        } else {
            stats.min_tilt = std::min(stats.min_tilt, tilt);
            stats.max_tilt = std::max(stats.max_tilt, tilt);
        }
    }
    stats.coalesced_total += std::max(0, event.coalesced);
    stats.predicted_total += std::max(0, event.predicted);
}
}  // namespace

void pen_push(const PenEvent& event) {
    queue.push_back(event);
    slot(event.pointer_type) = event;
    ++total_events;
    ++window_events;
    note_stats(event);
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
        stats.peak_rate = std::max(stats.peak_rate, rate_hz);
        window_events = 0;
        window_started_ns = now;
    }
}

float pen_event_rate() { return rate_hz; }

const PenStats& pen_stats() { return stats; }

void pen_reset_stats() { stats = PenStats{}; }

extern "C" KEEP void pen_on_event(int pointer_type, int pointer_id, float x, float y,
                                  float pressure, float tilt_x, float tilt_y, float altitude,
                                  float azimuth, float twist, int buttons, float width,
                                  float height, int coalesced, int predicted, int phase,
                                  int button) {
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
    event.button = button;
    pen_push(event);
}
