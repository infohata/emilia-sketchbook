# Sketchbook

A sketchbook made just for Emilia. Working name: **Sketchbook** (kept in `src/app_name.h`).

This is a drawing app for a Samsung Galaxy Tab with S Pen, opened in Chrome and installed as a PWA from GitHub Pages.

Privacy: this app collects nothing, sends nothing, and keeps drawings on the device.

## Build

Native (needs SDL3):

```
make native
./build/native/sketchbook
./build/native/sketchbook --test
```

Web (needs Emscripten in `$EMSDK`, default `~/.local/share/emsdk`):

```
make web
python3 -m http.server 8377 --bind 127.0.0.1 --directory build/web/site
```

Then open `http://127.0.0.1:8377/` or `http://127.0.0.1:8377/?test`.

## Licences

- Program: MPL-2.0 (`LICENSE`)
- Future original educational content: CC BY-NC-SA 4.0 (`content/LICENSE`)
- Credit and commercial-use note: `NOTICE`
- Third-party notices shipped with the web build: `web/notices.txt`

## After the first merge

In the GitHub repository settings, set Pages source to **GitHub Actions**. The workflow builds on pull requests and deploys `main`.
