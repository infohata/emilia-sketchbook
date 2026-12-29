// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// Filled by the web page after it probes the display. Native builds leave a short note.
void probe_set_text(const char* text);
const char* probe_text();
void probe_run_web();
