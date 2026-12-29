#!/usr/bin/env python3
"""Draws the window's small icons (white on transparent, 32x32) into assets/icons/*.png.

The shapes are the approved mockup's 16x16 line icons, redrawn here with a tiny anti-aliasing rasteriser (8x
supersampling) so the repository needs no image tool and no third party art. The window tints them with the
`image-color` style. Run:  python tools/gen_icons.py
"""
import math
import os
import struct
import zlib

SS = 8          # supersampling
SIZE = 32       # output pixels (the 16-unit icon at 2x)
SCALE = SIZE / 16.0


def png(path, w, h, rgba):
    raw = b"".join(b"\x00" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(data)


def seg_dist(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    l2 = dx * dx + dy * dy
    t = 0.0 if l2 == 0 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / l2))
    qx, qy = ax + t * dx, ay + t * dy
    return math.hypot(px - qx, py - qy)


def in_poly(px, py, pts):
    inside = False
    n = len(pts)
    for i in range(n):
        x1, y1 = pts[i]
        x2, y2 = pts[(i + 1) % n]
        if (y1 > py) != (y2 > py) and px < (x2 - x1) * (py - y1) / (y2 - y1) + x1:
            inside = not inside
    return inside


def arc(cx, cy, r, a0, a1, n=48):
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)), cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def draw(name, strokes=(), fills=(), width=1.3):
    """strokes: list of polylines in 16-unit space; fills: list of polygons."""
    n = SIZE * SS
    out = bytearray(SIZE * SIZE * 4)
    segs = []
    for pl in strokes:
        for a, b in zip(pl, pl[1:]):
            segs.append((a[0], a[1], b[0], b[1]))
    half = width / 2.0
    for y in range(SIZE):
        for x in range(SIZE):
            hit = 0
            for sy in range(SS):
                for sx in range(SS):
                    px = (x + (sx + 0.5) / SS) / SCALE
                    py = (y + (sy + 0.5) / SS) / SCALE
                    ok = False
                    for poly in fills:
                        if in_poly(px, py, poly):
                            ok = True
                            break
                    if not ok:
                        for s in segs:
                            if seg_dist(px, py, *s) <= half:
                                ok = True
                                break
                    hit += ok
            a = int(round(255 * hit / (SS * SS)))
            i = (y * SIZE + x) * 4
            out[i:i + 4] = bytes((255, 255, 255, a))
    here = os.path.dirname(os.path.abspath(__file__))
    d = os.path.join(here, "..", "assets", "icons")
    os.makedirs(d, exist_ok=True)
    png(os.path.join(d, name + ".png"), SIZE, SIZE, out)


def main():
    draw("plus", [[(8, 2), (8, 14)], [(2, 8), (14, 8)]], width=1.5)
    draw("refresh", [arc(8, 8, 5, 0, 314), [(13, 2.5), (13, 5.5), (10, 5.5)]], width=1.4)
    draw("update", [arc(8, 8, 6.2, 0, 360), [(8, 11.6), (8, 4.8)], [(5.1, 7.7), (8, 4.8), (10.9, 7.7)]], width=1.4)   # a newer version
    draw("search", [arc(7, 7, 4.5, 0, 360), [(10.5, 10.5), (14, 14)]], width=1.3)
    draw("down", [[(8, 2), (8, 11)], [(4, 7), (8, 11), (12, 7)], [(2, 14), (14, 14)]], width=1.4)
    draw("play", [], [[(4, 2.5), (4, 13.5), (13, 8)]])
    draw("check", [[(2.5, 8.5), (6, 12), (13.5, 4)]], width=1.7)
    draw("undo", [[(5, 4), (2, 7), (5, 10)], [(2, 7), (10, 7)], arc(10, 11, 4, -90, 90), [(10, 15), (7, 15)]], width=1.4)
    draw("trash", [[(3, 4), (13, 4)], [(6, 4), (6, 2.5), (10, 2.5), (10, 4)], [(4.5, 4), (5.2, 13.5), (10.8, 13.5), (11.5, 4)]], width=1.2)
    draw("folder", [[(1.5, 3.5), (5.5, 3.5), (7, 5), (14.5, 5), (14.5, 13), (1.5, 13), (1.5, 3.5)]], width=1.2)
    draw("flag", [[(3, 15), (3, 2)], [(3, 2), (12, 2), (10, 5), (12, 8), (3, 8)]], width=1.3)
    draw("lock", [arc(8, 6.5, 3, 180, 360) + [(11, 7)], [(5, 6.5), (5, 7)]], [[(3.5, 7), (12.5, 7), (12.5, 14), (3.5, 14)]], width=1.4)
    # the language: a Latin letter and a Chinese one
    draw("lang", [[(0.8, 14.5), (4, 6), (7.2, 14.5)], [(2, 11.6), (6, 11.6)], [(7.4, 3.2), (15.4, 3.2)], [(11.4, 1), (11.4, 3.2)], [(14, 3.2), (12.4, 7), (8.4, 11)], [(8.8, 3.2), (10.6, 7), (15, 11)]], width=1.2)
    # an external link / the web: a globe (a circle, its equator and two meridians)
    draw("globe", [arc(8, 8, 6, 0, 360), [(2, 8), (14, 8)], [(8, 2), (8, 14)], [(8 + 3.2 * math.cos(math.radians(a)), 8 + 6 * math.sin(math.radians(a))) for a in range(-90, 91, 10)],
                   [(8 - 3.2 * math.cos(math.radians(a)), 8 + 6 * math.sin(math.radians(a))) for a in range(-90, 91, 10)]], width=1.2)
    draw("shuffle", [[(1.5, 4.5), (4.5, 4.5), (10, 11.5), (14, 11.5)], [(1.5, 11.5), (4.5, 11.5), (10, 4.5), (14, 4.5)], [(12, 2.5), (14, 4.5), (12, 6.5)], [(12, 9.5), (14, 11.5), (12, 13.5)]], width=1.4)
    draw("share", [[(5.5, 7), (10.5, 4)], [(5.5, 9), (10.5, 12)], arc(3.8, 8, 2, 0, 360), arc(12.2, 3.3, 2, 0, 360), arc(12.2, 12.7, 2, 0, 360)], width=1.4)
    # the sort tabs and the categories in Explore
    star = [(8 + (6.6 if i % 2 == 0 else 2.8) * math.sin(math.radians(36 * i)), 8.5 - (6.6 if i % 2 == 0 else 2.8) * math.cos(math.radians(36 * i))) for i in range(11)]
    draw("star", [star], width=1.2)
    heart = [(8 + 0.4 * 16 * math.sin(math.radians(t)) ** 3 * 1.0, 7.6 - 0.4 * (13 * math.cos(math.radians(t)) - 5 * math.cos(math.radians(2 * t)) - 2 * math.cos(math.radians(3 * t)) - math.cos(math.radians(4 * t)))) for t in range(0, 361, 6)]
    draw("heart", [heart], width=1.3)
    draw("heart_on", [heart], [heart], width=1.3)
    draw("grid", [[(x, y), (x + 4.6, y), (x + 4.6, y + 4.6), (x, y + 4.6), (x, y)] for x in (2.2, 9.2) for y in (2.2, 9.2)], width=1.2)
    draw("eye", [[(1.4 + 13.2 * i / 24, 8 - 4.6 * math.sin(math.pi * i / 24)) for i in range(25)], [(1.4 + 13.2 * i / 24, 8 + 4.6 * math.sin(math.pi * i / 24)) for i in range(25)], arc(8, 8, 2.1, 0, 360)], width=1.2)
    draw("gamepad", [arc(4.6, 8, 3.6, 90, 270) + arc(11.4, 8, 3.6, -90, 90) + [(4.6, 11.6)], [(3, 8), (6.2, 8)], [(4.6, 6.4), (4.6, 9.6)]], [arc(10.2, 9, 0.9, 0, 360), arc(12.3, 7.1, 0.9, 0, 360)], width=1.2)
    draw("wrench", [[(2.6, 13.4), (8.8, 7.2)], arc(11, 5, 3.1, -10, 280)], width=1.7)
    draw("copy", [[(5.6, 5.6), (13.4, 5.6), (13.4, 13.6), (5.6, 13.6), (5.6, 5.6)], [(10.4, 5.4), (10.4, 2.4), (2.6, 2.4), (2.6, 10.4), (5.4, 10.4)]], width=1.3)
    draw("save", [[(2.4, 2.4), (10.8, 2.4), (13.6, 5.2), (13.6, 13.6), (2.4, 13.6), (2.4, 2.4)], [(5, 2.6), (5, 6), (10, 6), (10, 2.6)], [(4.6, 13.4), (4.6, 9), (11.4, 9), (11.4, 13.4)]], width=1.3)
    draw("dots", [], [arc(x, 8, 1.3, 0, 360) for x in (3.4, 8, 12.6)])
    # the Nexus window (drawn with GDI): go back, later, and the controller's own buttons
    draw("back", [[(13.5, 8), (3, 8)], [(7.2, 3.6), (2.8, 8), (7.2, 12.4)]], width=1.5)
    draw("clock", [arc(8, 8, 6, 0, 360), [(8, 4.4), (8, 8.2), (10.8, 9.8)]], width=1.3)
    draw("pad_disc", [], [arc(8, 8, 7.8, 0, 360)])
    draw("pad_cross", [[(4.8, 4.8), (11.2, 11.2)], [(11.2, 4.8), (4.8, 11.2)]], width=1.4)
    draw("pad_circle", [arc(8, 8, 3.7, 0, 360)], width=1.4)
    draw("pad_square", [[(4.9, 4.9), (11.1, 4.9), (11.1, 11.1), (4.9, 11.1), (4.9, 4.9)]], width=1.4)
    draw("pad_triangle", [[(8, 3.9), (12, 10.7), (4, 10.7), (8, 3.9)]], width=1.4)
    draw("x", [[(4, 4), (12, 12)], [(12, 4), (4, 12)]], width=1.6)
    draw("tri_up", [], [[(3, 11), (8, 4), (13, 11)]])
    draw("tri_left", [], [[(11, 3), (4, 8), (11, 13)]])
    draw("tri_right", [], [[(5, 3), (12, 8), (5, 13)]])
    # the right stick pushed up / down: the stick from above with its R, and an arrow
    for name, y, tri in (("stick_up", 10.0, [(5.4, 3.2), (8, 0.2), (10.6, 3.2)]), ("stick_down", 6.0, [(5.4, 12.8), (8, 15.8), (10.6, 12.8)])):
        r = [(6.7, y + 2.5), (6.7, y - 2.5), (8.4, y - 2.5), (9.4, y - 2.1), (9.6, y - 1.2), (9.4, y - 0.4), (8.4, y), (6.7, y)]
        draw(name, [arc(8, y, 5.1, 0, 360), r, [(8.3, y), (9.7, y + 2.5)]], [tri], width=1.1)
    draw("tri_down", [], [[(3, 5), (8, 12), (13, 5)]])
    # the thick arrow between the three steps of the first page; shown larger than the other icons, so it has twice their pixels
    global SIZE, SCALE
    SIZE, SCALE = 64, 4.0
    draw("arrow", [[(1.6, 8), (10.5, 8)]], [[(9, 3), (15.4, 8), (9, 13)]], width=2.6)
    # "move": the directional pad, four separate keys like the PlayStation's; up and down filled, left and right only outlined
    key = [(5.7, 0.9), (10.3, 0.9), (10.3, 4.9), (8, 7.2), (5.7, 4.9)]
    side = [(1.5, 6.3), (4.8, 6.3), (6.5, 8), (4.8, 9.7), (1.5, 9.7), (1.5, 6.3)]
    draw("dpad_ud", [side, [(16 - x, y) for x, y in side]], [key, [(x, 16 - y) for x, y in key]], width=0.9)
    SIZE, SCALE = 32, 2.0
    # the soft light behind "Play": a soft-edged box, tinted by the window
    w, h = 128, 64
    px = bytearray()
    for y in range(h):
        for x in range(w):
            dx = max(0.0, abs(x + 0.5 - w / 2) - w * 0.36) / (w * 0.14)   # full behind the button, gone at the edge
            dy = max(0.0, abs(y + 0.5 - h / 2) - h * 0.24) / (h * 0.26)
            px += bytes((255, 255, 255, int(255 * max(0.0, 1.0 - math.hypot(dx, dy)) ** 1.6)))
    png(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "icons", "glow.png"), w, h, px)


if __name__ == "__main__":
    main()
