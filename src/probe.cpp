// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "probe.h"

#include <string>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace {
std::string text = "Display probe runs in the browser.";
}

void probe_set_text(const char* value) { text = value ? value : ""; }

const char* probe_text() { return text.c_str(); }

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE void probe_on_text(const char* value) { probe_set_text(value); }

void probe_run_web() {
    EM_ASM({
        if (typeof window.sketchProbe === 'function') window.sketchProbe();
    });
}
#else
void probe_run_web() {
    probe_set_text("Display probe is for the tablet browser. Native OpenGL is for debugging.");
}
#endif
