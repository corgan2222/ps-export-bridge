"""Draws the integration's brand icon (homeassistant/custom_components/ps5_ha/brand/icon.png and icon@2x.png) without
any library: a rounded square in the web page's cyan-to-violet, and a white game controller on it. Our own
drawing, no console maker's logo.

    python tools/make_brand.py
"""

import math
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "homeassistant" / "custom_components" / "ps5_ha" / "brand"
CYAN, VIOLET, DARK = (0x38, 0xE1, 0xFF), (0x8B, 0x5C, 0xF6), (0x12, 0x18, 0x2C)


def rounded_box(x, y, cx, cy, hw, hh, r):
    """Signed distance to a rounded rectangle (negative inside)."""
    qx, qy = abs(x - cx) - hw + r, abs(y - cy) - hh + r
    return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r


def circle(x, y, cx, cy, r):
    return math.hypot(x - cx, y - cy) - r


def controller(x, y):
    """The controller in a 1x1 square: body, two grips; returns distance."""
    body = rounded_box(x, y, 0.5, 0.47, 0.30, 0.13, 0.11)
    left = circle(x, y, 0.29, 0.60, 0.12)
    right = circle(x, y, 0.71, 0.60, 0.12)
    return min(body, left, right)


def holes(x, y):
    """The d-pad and the four buttons, cut out of the controller."""
    dpad = min(rounded_box(x, y, 0.33, 0.48, 0.065, 0.02, 0.01), rounded_box(x, y, 0.33, 0.48, 0.02, 0.065, 0.01))
    buttons = min(circle(x, y, 0.67, 0.42, 0.022), circle(x, y, 0.67, 0.54, 0.022), circle(x, y, 0.61, 0.48, 0.022),
                  circle(x, y, 0.73, 0.48, 0.022))
    return min(dpad, buttons)


def pixel(x, y):
    """RGBA of one point of the 1x1 icon."""
    square = rounded_box(x, y, 0.5, 0.5, 0.5, 0.5, 0.22)
    if square > 0:
        return (0, 0, 0, 0)
    t = min(1.0, max(0.0, (x + y) / 2))
    bg = tuple(round(CYAN[i] + (VIOLET[i] - CYAN[i]) * t) for i in range(3))
    if controller(x, y) < 0 and holes(x, y) >= 0:
        return (255, 255, 255, 255)
    if controller(x, y) < 0:
        return DARK + (255,)
    return bg + (255,)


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
            n = samples * samples
            a = acc[3] / n
            row += bytes([round(acc[0] / acc[3]) if acc[3] else 0, round(acc[1] / acc[3]) if acc[3] else 0,
                          round(acc[2] / acc[3]) if acc[3] else 0, round(a)])
        rows.append(bytes(row))
    return b"".join(rows)


def png(size, raw):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for name, size in (("icon.png", 256), ("icon@2x.png", 512)):
        (OUT / name).write_bytes(png(size, render(size)))
        print(OUT / name)
