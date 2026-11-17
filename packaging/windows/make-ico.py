#!/usr/bin/env python3
"""Write packaging/windows/qmodem.ico from the rendered hicolor PNGs.

    packaging/windows/make-ico.py

An ICO file may hold PNG images (Windows Vista and later), so the PNGs that
tools/icons/render.sh renders go in as they are. Run it again after rendering.
"""
import os
import struct

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SIZES = (16, 24, 32, 48, 64, 128, 256)


def main():
    images = []
    for size in SIZES:
        with open(os.path.join(ROOT, "data", "icons", "hicolor", f"{size}x{size}", "apps", "qmodem.png"), "rb") as f:
            png = f.read()
        if png[:8] != b"\x89PNG\r\n\x1a\n":
            raise SystemExit(f"{size}x{size}: not a PNG")
        width, height = struct.unpack(">II", png[16:24])
        if (width, height) != (size, size):
            raise SystemExit(f"{size}x{size}: the PNG is {width}x{height}")
        images.append((size, png))

    header = struct.pack("<HHH", 0, 1, len(images))
    offset = len(header) + 16 * len(images)
    entries, data = b"", b""
    for size, png in images:
        # Width and height 0 stand for 256.
        entries += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(png), offset + len(data))
        data += png
    out = os.path.join(ROOT, "packaging", "windows", "qmodem.ico")
    with open(out, "wb") as f:
        f.write(header + entries + data)
    print(f"{out}: {len(images)} images, {os.path.getsize(out)} bytes")


if __name__ == "__main__":
    main()
