# Sketchbook

C++20 / SDL3 / Dear ImGui drawing app, compiled to WebAssembly with Emscripten and installed as a PWA from GitHub Pages. A small JS pointer bridge (`web/pen_bridge.js`) carries S Pen pressure, tilt, and barrel buttons that SDL mouse events do not.

## Review focus

- Correctness of drawing, layers, undo, autosave, and the S Pen path (`src/`, `web/pen_bridge.js`, `web/store.js`).
- Memory and performance in the render loop (`App::frame`, canvas / GL).
- WASM size and Emscripten link flags (`CMakeLists.txt`, `Makefile`, `tools/pack_web.py`).
- Privacy: the app is for a 13-year-old. No analytics, trackers, CDNs, external fonts, or network calls. Drawings stay on the device.
- Offline / service-worker cache correctness (`web/sw.js`, precache list from `tools/pack_web.py`).
- Minimal dependencies. Do not add third-party services.
- Licensing: program MPL-2.0 (`LICENSE`); original educational content CC BY-NC-SA 4.0 (`content/LICENSE`); credit in `NOTICE`.

## Build

- Native: `make native`
- Web: `make web` (needs Emscripten)
