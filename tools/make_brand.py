"""Draws the integration's brand images (homeassistant/custom_components/ha_ps5/brand/icon.png, logo.png and their
@2x) without any library: the same mark as the favicon of ps5-ha's web page (web/index.html), a cyan-to-violet
chevron and dot on a dark rounded square. Our own drawing, no console maker's logo.

    python tools/make_brand.py
"""

import math
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "homeassistant" / "custom_components" / "ha_ps5" / "brand"
CYAN, VIOLET, DARK = (0x38, 0xE1, 0xFF), (0x8B, 0x5C, 0xF6), (0x0B, 0x10, 0x20)
U = 1 / 64  # the favicon's viewBox is 64 x 64


def rounded_box(x, y, cx, cy, hw, hh, r):
    """Signed distance to a rounded rectangle (negative inside)."""
    qx, qy = abs(x - cx) - hw + r, abs(y - cy) - hh + r
    return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r


def segment(x, y, ax, ay, bx, by):
    """Distance to the segment a-b."""
    dx, dy = bx - ax, by - ay
    t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
    return math.hypot(x - ax - t * dx, y - ay - t * dy)


def gradient(x, y, x0, y0, x1, y1):
    """The diagonal gradient over one shape's box, as SVG's objectBoundingBox draws it."""
    t = min(1.0, max(0.0, ((x - x0) / (x1 - x0) + (y - y0) / (y1 - y0)) / 2))
    return tuple(round(CYAN[i] + (VIOLET[i] - CYAN[i]) * t) for i in range(3))


def pixel(x, y):
    """RGBA of one point of the 1 x 1 image."""
    if rounded_box(x, y, 0.5, 0.5, 0.5, 0.5, 16 * U) > 0:
        return (0, 0, 0, 0)
    # path M18 40 L32 20 L46 40, stroke 6, round caps and joins
    chevron = min(segment(x, y, 18 * U, 40 * U, 32 * U, 20 * U), segment(x, y, 32 * U, 20 * U, 46 * U, 40 * U)) - 3 * U
    if chevron < 0:
        return gradient(x, y, 18 * U, 20 * U, 46 * U, 40 * U) + (255,)
    if math.hypot(x - 32 * U, y - 44 * U) < 4 * U:
        return gradient(x, y, 28 * U, 40 * U, 36 * U, 48 * U) + (255,)
    return DARK + (255,)


def render(size, samples=4):
    rows = []
    for py in range(size):
        row = bytearray([0])
        for px in range(size):
            acc = [0, 0, 0, 0]
            for sy in range(samples):
                for sx in range(samples):
                    r, g, b, a = pixel((px + (sx + 0.5) / samples) / size, (py + (sy + 0.5) / samples) / size)
                    acc[0] += r * a; acc[1] += g * a; acc[2] += b * a; acc[3] += a
            a = acc[3] / (samples * samples)
            row += bytes([round(acc[i] / acc[3]) if acc[3] else 0 for i in range(3)] + [round(a)])
        rows.append(bytes(row))
    return b"".join(rows)


def png(size, raw):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for size, suffix in ((256, ""), (512, "@2x")):
        image = png(size, render(size))
        for kind in ("icon", "logo"):  # the mark is square, so the logo is the same picture
            (OUT / f"{kind}{suffix}.png").write_bytes(image)
            print(OUT / f"{kind}{suffix}.png")
