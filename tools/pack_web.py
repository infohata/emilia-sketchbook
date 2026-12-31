#!/usr/bin/env python3
"""Copy the PWA shell next to the Emscripten output and stamp the service worker."""

from __future__ import annotations

import hashlib
import pathlib
import shutil
import sys


ROOT = pathlib.Path(__file__).resolve().parents[1]
WEB = ROOT / "web"
RUNTIME = ("index.html", "index.js", "index.wasm", "index.data")
SHELL = ("pen_bridge.js", "probe.js", "profile.js", "store.js", "manifest.webmanifest", "notices.txt")


def main() -> int:
    if len(sys.argv) not in (2, 3):
        print("usage: pack_web.py BUILD_DIR [OUT_DIR]", file=sys.stderr)
        return 2
    build = pathlib.Path(sys.argv[1])
    dest = pathlib.Path(sys.argv[2]) if len(sys.argv) == 3 else build / "site"
    if dest.exists():
        shutil.rmtree(dest)
    dest.mkdir(parents=True)
    for name in RUNTIME:
        shutil.copy2(build / name, dest / name)
    for name in SHELL:
        shutil.copy2(WEB / name, dest / name)
    shutil.copy2(ROOT / "content" / "whats-new.json", dest / "whats-new.json")
    icons = dest / "icons"
    icons.mkdir()
    for icon in (WEB / "icons").glob("*.png"):
        shutil.copy2(icon, icons / icon.name)
    (dest / ".nojekyll").write_text("", encoding="utf-8")

    files = [
        "index.html",
        "index.js",
        "index.wasm",
        "index.data",
        "pen_bridge.js",
        "probe.js",
        "profile.js",
        "store.js",
        "whats-new.json",
        "manifest.webmanifest",
        "notices.txt",
        "icons/icon-192.png",
        "icons/icon-512.png",
        "sw.js",
    ]
    digest = hashlib.sha256()
    for name in files:
        path = dest / name
        if path.exists():
            digest.update(path.read_bytes())
    build_id = digest.hexdigest()[:12]
    precache = ", ".join(f"'{name}'" for name in files if name != "sw.js")
    sw = (WEB / "sw.js").read_text(encoding="utf-8")
    sw = sw.replace("sketchbook-BUILD_ID", f"sketchbook-{build_id}")
    sw = sw.replace("/* PRECACHE */", precache)
    (dest / "sw.js").write_text(sw, encoding="utf-8")
    print(f"packed {dest} cache sketchbook-{build_id}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
