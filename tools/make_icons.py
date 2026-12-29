#!/usr/bin/env python3
"""Write simple PNG icons without third-party libraries."""

from __future__ import annotations

import pathlib
import struct
import zlib


def chunk(tag: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def write_png(path: pathlib.Path, size: int) -> None:
    raw = bytearray()
    cx = cy = size / 2
    for y in range(size):
        raw.append(0)
        for x in range(size):
            dx = (x + 0.5 - cx) / size
            dy = (y + 0.5 - cy) / size
            r = (dx * dx + dy * dy) ** 0.5
            if r > 0.48:
                raw.extend((0, 0, 0, 0))
            elif abs(dx + dy * 0.15) < 0.06 and dy > -0.22:
                raw.extend((52, 92, 140, 255))
            else:
                raw.extend((247, 241, 230, 255))
    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    path.write_bytes(png)


def main() -> None:
    out = pathlib.Path(__file__).resolve().parents[1] / "web" / "icons"
    out.mkdir(parents=True, exist_ok=True)
    write_png(out / "icon-192.png", 192)
    write_png(out / "icon-512.png", 512)


if __name__ == "__main__":
    main()
